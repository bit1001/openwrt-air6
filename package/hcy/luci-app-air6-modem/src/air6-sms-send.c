// SPDX-License-Identifier: GPL-2.0-only
/* Send an SMS (GSM-7 ASCII or UCS-2 Unicode) through the Quectel RIL API. */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
	QL_SMS_IPC_MODE_DEFAULT = 0,
	QL_SMS_IPC_MODE_UBUS = 1,
	QL_SMS_FORMAT_GSM7 = 0,
	QL_SMS_FORMAT_UCS2 = 2,
	QL_SMS_PHONE_SIZE = 256,
	QL_SMS_CONTENT_SIZE = 1440,
};

struct ql_sms_message {
	int32_t format;
	char phone_number[QL_SMS_PHONE_SIZE];
	int32_t content_length;
	uint8_t content[QL_SMS_CONTENT_SIZE];
};

extern int ql_sms_init(int ipc_mode);
extern int ql_sms_release(void);
extern int ql_sms_send_msg(struct ql_sms_message *message);

_Static_assert(sizeof(struct ql_sms_message) == 1704, "qlril SMS ABI size");
_Static_assert(offsetof(struct ql_sms_message, content_length) == 260,
	       "qlril SMS ABI length offset");
_Static_assert(offsetof(struct ql_sms_message, content) == 264,
	       "qlril SMS ABI content offset");

static int is_gsm7_ascii(const uint8_t *s, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		uint8_t c = s[i];
		if ((c < 0x20 || c > 0x7e) && c != '\n' && c != '\r')
			return 0;
	}
	return 1;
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
			/* Non-BMP (4-byte UTF-8) not supported in single UCS-2 SMS */
			return -1;
		}

		if (out + 2 > dst_cap)
			return -1;
		dst[out++] = (uint8_t)((cp >> 8) & 0xff);
		dst[out++] = (uint8_t)(cp & 0xff);
	}
	return (int)out;
}

int main(int argc, char **argv)
{
	struct ql_sms_message message;
	size_t number_len, content_len;
	int init_ret, send_ret, release_ret;

	memset(&message, 0, sizeof(message));

	if (argc != 3) {
		fprintf(stderr, "usage: %s NUMBER TEXT\n", argv[0]);
		return 2;
	}

	number_len = strlen(argv[1]);
	content_len = strlen(argv[2]);
	if (!number_len || number_len >= sizeof(message.phone_number) ||
	    !content_len) {
		fprintf(stderr, "invalid SMS number or empty text\n");
		return 2;
	}

	memcpy(message.phone_number, argv[1], number_len + 1);

	if (is_gsm7_ascii((const uint8_t *)argv[2], content_len)) {
		if (content_len > 160) {
			fprintf(stderr, "ASCII SMS exceeds 160 characters\n");
			return 2;
		}
		message.format = QL_SMS_FORMAT_GSM7;
		memcpy(message.content, argv[2], content_len);
		message.content_length = (int32_t)content_len;
	} else {
		int ucs2_len = utf8_to_ucs2be((const uint8_t *)argv[2],
					      content_len, message.content,
					      140);
		if (ucs2_len <= 0) {
			fprintf(stderr,
				"Unicode SMS must be 1-70 valid BMP characters\n");
			return 2;
		}
		message.format = QL_SMS_FORMAT_UCS2;
		message.content_length = ucs2_len;
	}

	init_ret = ql_sms_init(QL_SMS_IPC_MODE_UBUS);
	if (init_ret)
		init_ret = ql_sms_init(QL_SMS_IPC_MODE_DEFAULT);
	if (init_ret) {
		fprintf(stderr, "ql_sms_init failed: 0x%08x\n", init_ret);
		return 3;
	}

	send_ret = ql_sms_send_msg(&message);
	release_ret = ql_sms_release();
	if (send_ret) {
		fprintf(stderr, "ql_sms_send_msg failed: 0x%08x\n", send_ret);
		return 4;
	}
	if (release_ret) {
		fprintf(stderr, "ql_sms_release failed: 0x%08x\n", release_ret);
		return 5;
	}

	puts("SMS submitted through official qlril API");
	return 0;
}
