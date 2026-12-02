// SPDX-License-Identifier: GPL-2.0-only
/* Send an SMS (GSM-7 or UCS-2) via native Quectel RIL MIPC PDU (0x605)
 * with standard 3GPP AT+CMGS PDU fallback over atcid.
 */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum {
	QL_SMS_IPC_MODE_DEFAULT = 0,
	QL_SMS_IPC_MODE_UBUS = 1,
	QL_SMS_FORMAT_PDU_3GPP = 6,
	QL_SMS_PDU_MAX_SIZE = 256,
};

struct ql_sms_pdu {
	int32_t format;
	int32_t reserved;
	int32_t content_size;
	uint8_t content[QL_SMS_PDU_MAX_SIZE];
};

extern int ql_sms_init(int ipc_mode);
extern int ql_sms_release(void);
extern int ql_sms_send_pdu(struct ql_sms_pdu *pdu);

_Static_assert(sizeof(struct ql_sms_pdu) == 268, "qlril PDU ABI size");
_Static_assert(offsetof(struct ql_sms_pdu, content_size) == 8,
	       "qlril PDU ABI length offset");
_Static_assert(offsetof(struct ql_sms_pdu, content) == 12,
	       "qlril PDU ABI content offset");

#define ATCID_PORT 17171
#define CONTROL_LOCK "/var/lock/air6-atcid.lock"
#define LOCK_WAIT_MS 5000
#define AT_TIMEOUT_MS 8000
#define CMGS_TIMEOUT_MS 20000

/* Map ASCII byte to single-septet 3GPP TS 23.038 GSM-7 code, or -1 if not
 * representable as a single default-alphabet septet (falls back to UCS-2).
 */
static int ascii_to_gsm7_single(uint8_t c)
{
	if (c == '@')
		return 0x00;
	if (c == '$')
		return 0x02;
	if (c == '\n')
		return 0x0a;
	if (c == '\r')
		return 0x0d;
	if (c == '_')
		return 0x11;
	if (c == ' ' || (c >= '!' && c <= '#') || (c >= '%' && c <= '?') ||
	    (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))
		return (int)c;
	return -1;
}

static int encode_gsm7_septets(const uint8_t *src, size_t len,
			       uint8_t *septets, size_t max_septets)
{
	if (len > max_septets)
		return -1;
	for (size_t i = 0; i < len; i++) {
		int v = ascii_to_gsm7_single(src[i]);
		if (v < 0)
			return -1;
		septets[i] = (uint8_t)v;
	}
	return (int)len;
}

static size_t pack_gsm7(const uint8_t *septets, size_t count, uint8_t *dst)
{
	size_t bit_pos = 0;
	size_t byte_len = (count * 7 + 7) / 8;

	memset(dst, 0, byte_len);
	for (size_t i = 0; i < count; i++) {
		uint8_t v = septets[i] & 0x7f;
		size_t byte_idx = bit_pos / 8;
		unsigned int shift = (unsigned int)(bit_pos % 8);

		dst[byte_idx] |= (uint8_t)(v << shift);
		if (shift > 1)
			dst[byte_idx + 1] |= (uint8_t)(v >> (8 - shift));
		bit_pos += 7;
	}
	return byte_len;
}

/* Encode UTF-8 into big-endian UCS-2 (BMP codepoints, max 70 chars = 140B). */
static int utf8_to_ucs2be(const uint8_t *src, size_t len,
			  uint8_t *dst, size_t dst_cap)
{
	size_t i = 0, out = 0;

	while (i < len) {
		uint32_t cp;
		uint8_t b0 = src[i];

		if (b0 < 0x80) {
			cp = b0;
			i += 1;
		} else if ((b0 & 0xe0) == 0xc0) {
			if (i + 1 >= len || (src[i + 1] & 0xc0) != 0x80)
				return -1;
			cp = ((uint32_t)(b0 & 0x1f) << 6) |
			     (uint32_t)(src[i + 1] & 0x3f);
			if (cp < 0x80)
				return -1;
			i += 2;
		} else if ((b0 & 0xf0) == 0xe0) {
			if (i + 2 >= len ||
			    (src[i + 1] & 0xc0) != 0x80 ||
			    (src[i + 2] & 0xc0) != 0x80)
				return -1;
			cp = ((uint32_t)(b0 & 0x0f) << 12) |
			     ((uint32_t)(src[i + 1] & 0x3f) << 6) |
			     (uint32_t)(src[i + 2] & 0x3f);
			if (cp < 0x800 || (cp >= 0xd800 && cp <= 0xdfff))
				return -1;
			i += 3;
		} else {
			return -1;
		}

		if (out + 2 > dst_cap)
			return -1;
		dst[out++] = (uint8_t)((cp >> 8) & 0xff);
		dst[out++] = (uint8_t)(cp & 0xff);
	}
	return (int)out;
}

/* Build complete 3GPP TS 23.040 SMS-SUBMIT PDU (with leading 0x00 default SCA). */
static int build_sms_submit_pdu(const char *number, const uint8_t *text,
				size_t text_len, uint8_t *pdu, size_t pdu_cap)
{
	bool is_intl = false;
	size_t digits_len;
	size_t pos = 0;
	uint8_t septets[160];
	int n_septets;

	if (!number || !*number || !text_len || pdu_cap < 200)
		return -1;

	if (number[0] == '+') {
		is_intl = true;
		number++;
	}
	digits_len = strlen(number);
	if (digits_len < 1 || digits_len > 20)
		return -1;
	for (size_t i = 0; i < digits_len; i++) {
		if (number[i] < '0' || number[i] > '9')
			return -1;
	}

	pdu[pos++] = 0x00; /* SCA length = 0: use default SIM SMSC */
	pdu[pos++] = 0x01; /* PDU-Type: SMS-SUBMIT, no VP */
	pdu[pos++] = 0x00; /* TP-MR: 0 */
	pdu[pos++] = (uint8_t)digits_len; /* TP-DA length in digits */
	pdu[pos++] = is_intl ? 0x91 : 0x81; /* TOA */

	for (size_t i = 0; i < digits_len; i += 2) {
		uint8_t lo = (uint8_t)(number[i] - '0');
		uint8_t hi = (i + 1 < digits_len) ?
			     (uint8_t)(number[i + 1] - '0') : 0x0f;
		pdu[pos++] = (uint8_t)((hi << 4) | lo);
	}

	pdu[pos++] = 0x00; /* TP-PID */

	n_septets = encode_gsm7_septets(text, text_len, septets, sizeof(septets));
	if (n_septets > 0) {
		pdu[pos++] = 0x00; /* TP-DCS: GSM 7-bit */
		pdu[pos++] = (uint8_t)n_septets; /* TP-UDL: septet count */
		pos += pack_gsm7(septets, (size_t)n_septets, pdu + pos);
	} else {
		uint8_t ucs2[140];
		int ucs2_len = utf8_to_ucs2be(text, text_len, ucs2, sizeof(ucs2));

		if (ucs2_len <= 0)
			return -2;
		pdu[pos++] = 0x08; /* TP-DCS: UCS-2 */
		pdu[pos++] = (uint8_t)ucs2_len; /* TP-UDL: byte count */
		memcpy(pdu + pos, ucs2, (size_t)ucs2_len);
		pos += (size_t)ucs2_len;
	}

	return (int)pos;
}

static int write_all(int fd, const void *data, size_t len)
{
	const char *p = data;

	while (len) {
		ssize_t n = write(fd, p, len);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		p += n;
		len -= n;
	}
	return 0;
}

static bool terminal_response(const char *s)
{
	return strstr(s, "\r\nOK") || strstr(s, "\r\nERROR") ||
	       strstr(s, "+CME ERROR:") || strstr(s, "+CMS ERROR:");
}

static int at_exec_locked(int fd, const char *cmd, const char *body,
			  int timeout_ms, char *out, size_t out_cap)
{
	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	size_t used = 0;
	bool body_sent = (body == NULL);

	memset(out, 0, out_cap);
	if (poll(&pfd, 1, 20) > 0)
		(void)read(fd, out, out_cap - 1);
	memset(out, 0, out_cap);

	if (write_all(fd, cmd, strlen(cmd)) || write_all(fd, "\r", 1))
		return -1;

	for (;;) {
		int r = poll(&pfd, 1, timeout_ms);
		if (r <= 0) {
			if (!body_sent)
				(void)write_all(fd, "\x1b\r", 2);
			return -1;
		}
		r = (int)read(fd, out + used, out_cap - used - 1);
		if (r <= 0)
			break;
		used += (size_t)r;
		out[used] = '\0';

		if (!body_sent && strchr(out, '>')) {
			if (write_all(fd, body, strlen(body)) ||
			    write_all(fd, "\x1a\r", 2)) {
				(void)write_all(fd, "\x1b\r", 2);
				return -1;
			}
			body_sent = true;
		}
		if (terminal_response(out))
			break;
		if (used >= out_cap - 1)
			break;
	}
	return (terminal_response(out) && !strstr(out, "ERROR")) ? 0 : -1;
}

static int send_pdu_via_atcid(const uint8_t *pdu, size_t pdu_len)
{
	struct timespec delay = { .tv_sec = 0, .tv_nsec = 100000000 };
	struct sockaddr_in addr = {
		.sin_family = AF_INET,
		.sin_port = htons(ATCID_PORT),
		.sin_addr.s_addr = htonl(INADDR_LOOPBACK),
	};
	char hex[QL_SMS_PDU_MAX_SIZE * 2 + 4];
	char cmd[64];
	char resp[2048];
	int waited = 0, lockfd, fd, rc = -1;

	if (pdu_len < 2 || pdu_len > QL_SMS_PDU_MAX_SIZE)
		return -1;

	for (size_t i = 0; i < pdu_len; i++)
		snprintf(hex + i * 2, 3, "%02X", pdu[i]);
	hex[pdu_len * 2] = '\0';
	snprintf(cmd, sizeof(cmd), "AT+CMGS=%zu", pdu_len - 1);

	lockfd = open(CONTROL_LOCK, O_CREAT | O_CLOEXEC | O_RDWR, 0600);
	if (lockfd < 0)
		return -1;
	while (flock(lockfd, LOCK_EX | LOCK_NB)) {
		if ((errno != EWOULDBLOCK && errno != EAGAIN) ||
		    waited >= LOCK_WAIT_MS) {
			close(lockfd);
			return -1;
		}
		nanosleep(&delay, NULL);
		waited += 100;
	}

	fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd >= 0 && connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
		if (at_exec_locked(fd, "AT+CMGF=0", NULL, AT_TIMEOUT_MS,
				   resp, sizeof(resp)) == 0 &&
		    at_exec_locked(fd, cmd, hex, CMGS_TIMEOUT_MS,
				   resp, sizeof(resp)) == 0) {
			rc = 0;
		}
		(void)at_exec_locked(fd, "AT+CMGF=1", NULL, AT_TIMEOUT_MS,
				     resp, sizeof(resp));
	}
	if (fd >= 0)
		close(fd);
	close(lockfd);
	return rc;
}

int main(int argc, char **argv)
{
	struct ql_sms_pdu pdu;
	int pdu_len, init_ret, send_ret = -1;

	if (argc != 3) {
		fprintf(stderr, "usage: %s NUMBER TEXT\n", argv[0]);
		return 2;
	}

	memset(&pdu, 0, sizeof(pdu));
	pdu.format = QL_SMS_FORMAT_PDU_3GPP;
	pdu_len = build_sms_submit_pdu(argv[1], (const uint8_t *)argv[2],
				       strlen(argv[2]), pdu.content,
				       sizeof(pdu.content) - 1);
	if (pdu_len < 0) {
		if (pdu_len == -2)
			fprintf(stderr,
				"SMS text must be 1-160 GSM-7 or 1-70 Unicode BMP characters\n");
		else
			fprintf(stderr, "invalid SMS number or text\n");
		return 2;
	}
	pdu.content_size = pdu_len;

	init_ret = ql_sms_init(QL_SMS_IPC_MODE_UBUS);
	if (init_ret)
		init_ret = ql_sms_init(QL_SMS_IPC_MODE_DEFAULT);
	if (init_ret == 0) {
		send_ret = ql_sms_send_pdu(&pdu);
		(void)ql_sms_release();
		if (send_ret == 0) {
			puts("SMS submitted through official qlril PDU API");
			return 0;
		}
	}

	if (send_pdu_via_atcid(pdu.content, (size_t)pdu_len) == 0) {
		puts("SMS submitted through qlril/AT PDU fallback");
		return 0;
	}

	if (init_ret)
		fprintf(stderr, "ql_sms_init failed: 0x%08x\n", init_ret);
	else if ((send_ret & 0xffff) == 0x014b)
		fprintf(stderr,
			"CMS ERROR 331 (0x%08x): 无可用短信承载（当前仅驻留 5G SA 但 SIM 卡未开通/未获批 IMS VoNR 且无 5G NAS 短信承载，同时当前环境无可用 4G LTE B1/B3/B8/B41 覆盖）\n",
			send_ret);
	else
		fprintf(stderr, "ql_sms_send_pdu failed: 0x%08x\n", send_ret);
	return 4;
}
