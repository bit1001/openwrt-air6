// SPDX-License-Identifier: GPL-2.0-only
/* Send single or multi-part concatenated 3GPP TS 23.040 SMS (GSM-7 & UTF-16BE)
 * via native Quectel RIL MIPC PDU (0x605) with AT+CMGS PDU fallback over atcid.
 */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum {
	QL_SMS_IPC_MODE_DEFAULT = 0,
	QL_SMS_IPC_MODE_UBUS = 1,
	QL_SMS_FORMAT_PDU_3GPP = 6,
	QL_SMS_PDU_MAX_SIZE = 256,
	SMS_MAX_SEGMENTS = 10,
	SMS_MAX_GSM7_SINGLE = 160,
	SMS_MAX_GSM7_SEG = 153,
	SMS_MAX_GSM7_TOTAL = SMS_MAX_GSM7_SEG * SMS_MAX_SEGMENTS,
	SMS_MAX_U16_SINGLE = 70,
	SMS_MAX_U16_SEG = 67,
	SMS_MAX_U16_TOTAL = SMS_MAX_U16_SEG * SMS_MAX_SEGMENTS,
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
#define REF_SEQ_PRIMARY "/etc/air6-fullband/sms_ref.seq"
#define REF_SEQ_FALLBACK "/tmp/air6-sms-ref.seq"
#define LOCK_WAIT_MS 5000
#define AT_TIMEOUT_MS 8000
#define CMGS_TIMEOUT_MS 20000

static uint8_t next_concat_ref(void)
{
	const char *path = REF_SEQ_PRIMARY;
	struct stat st;
	unsigned int cur = 0;
	FILE *fp;

	if (stat("/etc/air6-fullband", &st) != 0 || !S_ISDIR(st.st_mode))
		path = REF_SEQ_FALLBACK;

	fp = fopen(path, "r");
	if (fp) {
		if (fscanf(fp, "%u", &cur) != 1)
			cur = 0;
		fclose(fp);
	}
	if (cur == 0 || cur > 254)
		cur = (unsigned int)(time(NULL) % 240) + 1;
	cur = (cur % 254) + 1;

	fp = fopen(path, "w");
	if (fp) {
		fprintf(fp, "%u\n", cur);
		fclose(fp);
	}
	return (uint8_t)cur;
}

/* Map ASCII byte to single-septet 3GPP TS 23.038 GSM-7 code, or -1 if not
 * representable as a single default-alphabet septet (falls back to UTF-16BE).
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
	if (!len || len > max_septets)
		return -1;
	for (size_t i = 0; i < len; i++) {
		int v = ascii_to_gsm7_single(src[i]);
		if (v < 0)
			return -1;
		septets[i] = (uint8_t)v;
	}
	return (int)len;
}

/* Pack GSM-7 septets starting at an arbitrary bit offset (0 for normal,
 * 49 when preceded by a 6-byte = 48-bit UDH + 1 fill bit per TS 23.040).
 */
static size_t pack_gsm7_at_bit(const uint8_t *septets, size_t count,
			       size_t start_bit, uint8_t *dst)
{
	size_t bit_pos = start_bit;
	size_t total_bits = start_bit + count * 7;
	size_t total_bytes = (total_bits + 7) / 8;
	size_t hdr_bytes = start_bit / 8;

	if (total_bytes > hdr_bytes)
		memset(dst + hdr_bytes, 0, total_bytes - hdr_bytes);

	for (size_t i = 0; i < count; i++) {
		uint8_t v = septets[i] & 0x7f;
		size_t byte_idx = bit_pos / 8;
		unsigned int shift = (unsigned int)(bit_pos % 8);

		dst[byte_idx] |= (uint8_t)(v << shift);
		if (shift > 1)
			dst[byte_idx + 1] |= (uint8_t)(v >> (8 - shift));
		bit_pos += 7;
	}
	return total_bytes;
}

/* Encode UTF-8 into UTF-16 code units (BMP + surrogate pairs for emoji). */
static int utf8_to_u16(const uint8_t *src, size_t len,
		       uint16_t *units, size_t max_units)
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
		} else if ((b0 & 0xf8) == 0xf0) {
			if (i + 3 >= len ||
			    (src[i + 1] & 0xc0) != 0x80 ||
			    (src[i + 2] & 0xc0) != 0x80 ||
			    (src[i + 3] & 0xc0) != 0x80)
				return -1;
			cp = ((uint32_t)(b0 & 0x07) << 18) |
			     ((uint32_t)(src[i + 1] & 0x3f) << 12) |
			     ((uint32_t)(src[i + 2] & 0x3f) << 6) |
			     (uint32_t)(src[i + 3] & 0x3f);
			if (cp < 0x10000 || cp > 0x10ffff)
				return -1;
			if (out + 2 > max_units)
				return -2;
			cp -= 0x10000;
			units[out++] = (uint16_t)(0xd800 + (cp >> 10));
			units[out++] = (uint16_t)(0xdc00 + (cp & 0x3ff));
			i += 4;
			continue;
		} else {
			return -1;
		}

		if (out + 1 > max_units)
			return -2;
		units[out++] = (uint16_t)cp;
	}
	return out > 0 ? (int)out : -1;
}

static int normalize_recipient(const char *raw, char *digits, size_t cap,
			       bool *is_intl)
{
	size_t dlen = 0;
	bool intl = false;

	if (!raw)
		return -1;
	while (*raw == ' ' || *raw == '\t')
		raw++;
	if (*raw == '+') {
		intl = true;
		raw++;
	}
	for (; *raw; raw++) {
		if (*raw == ' ' || *raw == '-')
			continue;
		if (*raw < '0' || *raw > '9')
			return -1;
		if (dlen + 1 >= cap)
			return -1;
		digits[dlen++] = *raw;
	}
	digits[dlen] = '\0';

	/* Strip accidental +86 prefix on carrier short service codes (+8610086 -> 10086). */
	if (intl && dlen >= 5 && dlen <= 9 &&
	    digits[0] == '8' && digits[1] == '6') {
		memmove(digits, digits + 2, dlen - 1);
		dlen -= 2;
		intl = false;
	}

	if (dlen < 3 || dlen > 20)
		return -1;
	*is_intl = intl;
	return (int)dlen;
}

static size_t write_pdu_header(uint8_t *pdu, uint8_t first_octet, uint8_t mr,
			       const char *digits, size_t dlen, bool is_intl,
			       uint8_t dcs)
{
	size_t pos = 0;

	pdu[pos++] = 0x00; /* SCA = 0 (use SIM default SMSC) */
	pdu[pos++] = first_octet;
	pdu[pos++] = mr;
	pdu[pos++] = (uint8_t)dlen;
	pdu[pos++] = is_intl ? 0x91 : 0x81;

	for (size_t i = 0; i < dlen; i += 2) {
		uint8_t lo = (uint8_t)(digits[i] - '0');
		uint8_t hi = (i + 1 < dlen) ?
			     (uint8_t)(digits[i + 1] - '0') : 0x0f;
		pdu[pos++] = (uint8_t)((hi << 4) | lo);
	}

	pdu[pos++] = 0x00; /* TP-PID */
	pdu[pos++] = dcs;  /* TP-DCS */
	pdu[pos++] = 0xaa; /* TP-VP: 4 days relative */
	return pos;
}

static int build_sms_pdus(const char *raw_number, const uint8_t *text,
			  size_t text_len, struct ql_sms_pdu *pdus,
			  size_t max_pdus)
{
	char digits[24];
	bool is_intl = false;
	int dlen;
	uint8_t septets[SMS_MAX_GSM7_TOTAL];
	int n_septets;

	if (!text_len || max_pdus < SMS_MAX_SEGMENTS)
		return -1;
	dlen = normalize_recipient(raw_number, digits, sizeof(digits), &is_intl);
	if (dlen < 0)
		return -1;

	n_septets = encode_gsm7_septets(text, text_len, septets, sizeof(septets));
	if (n_septets > 0) {
		if (n_septets <= SMS_MAX_GSM7_SINGLE) {
			uint8_t *p = pdus[0].content;
			size_t pos = write_pdu_header(p, 0x11, 0x00, digits,
						      (size_t)dlen, is_intl, 0x00);
			p[pos++] = (uint8_t)n_septets;
			pos += pack_gsm7_at_bit(septets, (size_t)n_septets, 0, p + pos);
			pdus[0].format = QL_SMS_FORMAT_PDU_3GPP;
			pdus[0].content_size = (int32_t)pos;
			return 1;
		} else {
			size_t total = ((size_t)n_septets + SMS_MAX_GSM7_SEG - 1) /
				       SMS_MAX_GSM7_SEG;
			uint8_t ref = next_concat_ref();

			for (size_t s = 0; s < total; s++) {
				size_t off = s * SMS_MAX_GSM7_SEG;
				size_t cnt = (size_t)n_septets - off;
				uint8_t *p = pdus[s].content;
				size_t pos;
				uint8_t *ud;

				if (cnt > SMS_MAX_GSM7_SEG)
					cnt = SMS_MAX_GSM7_SEG;
				pos = write_pdu_header(p, 0x51, (uint8_t)s, digits,
						       (size_t)dlen, is_intl, 0x00);
				p[pos++] = (uint8_t)(7 + cnt); /* 7 UDH septets + text */
				ud = p + pos;
				ud[0] = 0x05;
				ud[1] = 0x00;
				ud[2] = 0x03;
				ud[3] = ref;
				ud[4] = (uint8_t)total;
				ud[5] = (uint8_t)(s + 1);
				ud[6] = 0x00;
				pos += pack_gsm7_at_bit(septets + off, cnt, 49, ud);
				pdus[s].format = QL_SMS_FORMAT_PDU_3GPP;
				pdus[s].content_size = (int32_t)pos;
			}
			return (int)total;
		}
	} else {
		uint16_t units[SMS_MAX_U16_TOTAL];
		int n_units = utf8_to_u16(text, text_len, units, SMS_MAX_U16_TOTAL);

		if (n_units < 0)
			return -2;
		if (n_units <= SMS_MAX_U16_SINGLE) {
			uint8_t *p = pdus[0].content;
			size_t pos = write_pdu_header(p, 0x11, 0x00, digits,
						      (size_t)dlen, is_intl, 0x08);
			p[pos++] = (uint8_t)(n_units * 2);
			for (int i = 0; i < n_units; i++) {
				p[pos++] = (uint8_t)(units[i] >> 8);
				p[pos++] = (uint8_t)(units[i] & 0xff);
			}
			pdus[0].format = QL_SMS_FORMAT_PDU_3GPP;
			pdus[0].content_size = (int32_t)pos;
			return 1;
		} else {
			size_t total = ((size_t)n_units + SMS_MAX_U16_SEG - 1) /
				       SMS_MAX_U16_SEG;
			uint8_t ref = next_concat_ref();

			/* Avoid splitting a UTF-16 surrogate pair across segment boundary */
			size_t idx = 0, seg = 0;
			size_t seg_starts[SMS_MAX_SEGMENTS + 1];
			size_t seg_counts[SMS_MAX_SEGMENTS + 1];

			while (idx < (size_t)n_units) {
				if (seg >= SMS_MAX_SEGMENTS)
					return -2;
				size_t cnt = (size_t)n_units - idx;
				if (cnt > SMS_MAX_U16_SEG) {
					cnt = SMS_MAX_U16_SEG;
					if (units[idx + cnt - 1] >= 0xd800 &&
					    units[idx + cnt - 1] <= 0xdbff)
						cnt--;
				}
				seg_starts[seg] = idx;
				seg_counts[seg] = cnt;
				idx += cnt;
				seg++;
			}
			total = seg;

			for (size_t s = 0; s < total; s++) {
				size_t off = seg_starts[s];
				size_t cnt = seg_counts[s];
				uint8_t *p = pdus[s].content;
				size_t pos = write_pdu_header(p, 0x51, (uint8_t)s,
							      digits, (size_t)dlen,
							      is_intl, 0x08);
				p[pos++] = (uint8_t)(6 + cnt * 2);
				p[pos++] = 0x05;
				p[pos++] = 0x00;
				p[pos++] = 0x03;
				p[pos++] = ref;
				p[pos++] = (uint8_t)total;
				p[pos++] = (uint8_t)(s + 1);
				for (size_t k = 0; k < cnt; k++) {
					p[pos++] = (uint8_t)(units[off + k] >> 8);
					p[pos++] = (uint8_t)(units[off + k] & 0xff);
				}
				pdus[s].format = QL_SMS_FORMAT_PDU_3GPP;
				pdus[s].content_size = (int32_t)pos;
			}
			return (int)total;
		}
	}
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

static int send_pdus_via_atcid(const struct ql_sms_pdu *pdus, int start_idx,
			       int total_segs)
{
	struct timespec delay = { .tv_sec = 0, .tv_nsec = 100000000 };
	struct timespec seg_gap = { .tv_sec = 0, .tv_nsec = 250000000 };
	struct sockaddr_in addr = {
		.sin_family = AF_INET,
		.sin_port = htons(ATCID_PORT),
		.sin_addr.s_addr = htonl(INADDR_LOOPBACK),
	};
	char hex[QL_SMS_PDU_MAX_SIZE * 2 + 4];
	char cmd[64];
	char resp[2048];
	int waited = 0, lockfd, fd, rc = -1;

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
				   resp, sizeof(resp)) == 0) {
			rc = 0;
			for (int s = start_idx; s < total_segs; s++) {
				size_t plen = (size_t)pdus[s].content_size;

				for (size_t i = 0; i < plen; i++)
					snprintf(hex + i * 2, 3, "%02X",
						 pdus[s].content[i]);
				hex[plen * 2] = '\0';
				snprintf(cmd, sizeof(cmd), "AT+CMGS=%zu", plen - 1);
				if (at_exec_locked(fd, cmd, hex, CMGS_TIMEOUT_MS,
						   resp, sizeof(resp)) != 0) {
					rc = -1;
					break;
				}
				if (s + 1 < total_segs)
					nanosleep(&seg_gap, NULL);
			}
		}
	}
	if (fd >= 0)
		close(fd);
	close(lockfd);
	return rc;
}

int main(int argc, char **argv)
{
	struct ql_sms_pdu pdus[SMS_MAX_SEGMENTS];
	struct timespec seg_gap = { .tv_sec = 0, .tv_nsec = 250000000 };
	int total_segs, sent_segs = 0, init_ret, send_ret = -1;

	if (argc != 3) {
		fprintf(stderr, "usage: %s NUMBER TEXT\n", argv[0]);
		return 2;
	}

	memset(pdus, 0, sizeof(pdus));
	total_segs = build_sms_pdus(argv[1], (const uint8_t *)argv[2],
				    strlen(argv[2]), pdus, SMS_MAX_SEGMENTS);
	if (total_segs <= 0) {
		if (total_segs == -2)
			fprintf(stderr,
				"SMS text exceeds maximum length (up to 1530 ASCII or 670 Unicode characters)\n");
		else
			fprintf(stderr, "invalid SMS recipient number or empty text\n");
		return 2;
	}

	init_ret = ql_sms_init(QL_SMS_IPC_MODE_UBUS);
	if (init_ret)
		init_ret = ql_sms_init(QL_SMS_IPC_MODE_DEFAULT);
	if (init_ret == 0) {
		send_ret = 0;
		for (int s = 0; s < total_segs; s++) {
			send_ret = ql_sms_send_pdu(&pdus[s]);
			if (send_ret != 0)
				break;
			sent_segs++;
			if (s + 1 < total_segs)
				nanosleep(&seg_gap, NULL);
		}
		(void)ql_sms_release();
		if (sent_segs == total_segs) {
			printf("SMS submitted through official qlril PDU API (%d segment%s)\n",
			       total_segs, total_segs > 1 ? "s" : "");
			return 0;
		}
	}

	/* Skip redundant AT+CMGS retry when MIPC already reported CMS ERROR 331 (no SMS bearer on current RAT). */
	if (!(init_ret == 0 && sent_segs == 0 && (send_ret & 0xffff) == 0x014b)) {
		if (send_pdus_via_atcid(pdus, sent_segs, total_segs) == 0) {
			printf("SMS submitted through qlril/AT PDU fallback (%d segment%s)\n",
			       total_segs, total_segs > 1 ? "s" : "");
			return 0;
		}
	}

	if (init_ret)
		fprintf(stderr, "ql_sms_init failed: 0x%08x\n", init_ret);
	else if ((send_ret & 0xffff) == 0x014b)
		fprintf(stderr,
			"CMS ERROR 331 (0x%08x): 当前驻留制式无可用短信承载（5G SA 未开通/未获批 IMS VoNR 且无 5G NAS 短信通道）\n",
			send_ret);
	else
		fprintf(stderr, "ql_sms_send_pdu failed: 0x%08x\n", send_ret);
	return 4;
}
