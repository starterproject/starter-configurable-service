/*
 * Tuya local protocol helpers (v3.1–v3.4 framing; v3.5 negotiate probe).
 *
 * Copyright (C) 2026 Christian Brunello <brncrs@gmail.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
*/

#ifndef TUYA_PROTO_H_INCLUDED
#define TUYA_PROTO_H_INCLUDED

#include <glib.h>

G_BEGIN_DECLS
#define TUYA_PREFIX_55AA 0x000055AAu
#define TUYA_SUFFIX_55AA 0x0000AA55u
#define TUYA_DEFAULT_PORT 6668
#define TUYA_CMD_SESS_KEY_NEG_START 3
#define TUYA_CMD_SESS_KEY_NEG_RESP  4
#define TUYA_CMD_SESS_KEY_NEG_FINISH 5
#define TUYA_CMD_CONTROL            7
#define TUYA_CMD_STATUS             8
#define TUYA_CMD_HEART_BEAT         9
#define TUYA_CMD_DP_QUERY           10
#define TUYA_CMD_CONTROL_NEW        13
  typedef enum
{
  TUYA_PROTO_AUTO = 0,
  TUYA_PROTO_31 = 31,
  TUYA_PROTO_32 = 32,
  TUYA_PROTO_33 = 33,
  TUYA_PROTO_34 = 34,
  TUYA_PROTO_35 = 35
} TuyaProtoVersion;

typedef struct
{
  guint32 seqno;
  guint32 cmd;
  guint32 retcode;
  GBytes *payload;		/* decrypted plaintext JSON or raw negotiation bytes */
  gboolean has_retcode;
  gboolean crc_ok;
} TuyaFrame;

void tuya_frame_clear (TuyaFrame * frame);

TuyaProtoVersion tuya_proto_version_from_string (const gchar * s,
						 gboolean * ok);
const gchar *tuya_proto_version_to_string (TuyaProtoVersion v);

/* AES-128-ECB + PKCS7. key must be 16 bytes. */
GBytes *tuya_aes_ecb_encrypt (const guint8 * key,
			      gsize key_len,
			      const guint8 * plain,
			      gsize plain_len,
			      gboolean pkcs7_pad, GError ** error);
GBytes *tuya_aes_ecb_decrypt (const guint8 * key,
			      gsize key_len,
			      const guint8 * cipher,
			      gsize cipher_len,
			      gboolean pkcs7_unpad, GError ** error);

guint32 tuya_crc32 (const guint8 * data, gsize len);

/*
 * Pack an outgoing 55AA frame. For v3.3 CONTROL, version header is prepended
 * to ciphertext. For v3.4+, @session_key is used for AES and HMAC-SHA256.
 * @local_key is the device local key (always 16 bytes for 3.x).
 */
GBytes *tuya_proto_pack (TuyaProtoVersion version,
			 guint32 seqno,
			 guint32 cmd,
			 const guint8 * payload,
			 gsize payload_len,
			 const guint8 * local_key,
			 gsize local_key_len,
			 const guint8 * session_key,
			 gsize session_key_len, GError ** error);

/*
 * Try to extract one complete frame from @buf. On success removes it from
 * @buf and fills @out (payload still encrypted/raw). Returns FALSE if more
 * data needed; sets error on hard framing errors (bad CRC after full frame).
 */
gboolean tuya_proto_try_unpack (GByteArray * buf,
				TuyaProtoVersion version,
				const guint8 * session_or_local_key,
				gsize key_len,
				gboolean expect_hmac,
				TuyaFrame * out, GError ** error);

/* Decrypt frame payload to plaintext bytes (JSON or negotiation). */
GBytes *tuya_proto_decrypt_payload (TuyaProtoVersion version,
				    guint32 cmd,
				    GBytes * raw_payload,
				    const guint8 * local_key,
				    gsize local_key_len,
				    const guint8 * session_key,
				    gsize session_key_len, GError ** error);

/* Build JSON bodies (compact, no spaces). */
gchar *tuya_proto_json_heartbeat (const gchar * gw_id, const gchar * dev_id);
gchar *tuya_proto_json_dp_query (const gchar * gw_id,
				 const gchar * dev_id,
				 const gchar * uid, const gchar * cid);
gchar *tuya_proto_json_control (const gchar * dev_id,
				const gchar * uid,
				const gchar * cid,
				const gchar * dps_object_json);
gchar *tuya_proto_json_control_new_query (const gchar * dev_id,
					  const gchar * uid,
					  const gchar * cid);

/* Extract {"dps":{...}} object text from a status JSON document. */
gchar *tuya_proto_extract_dps_json (const gchar * json_text,
				    gsize len, GError ** error);

gboolean tuya_proto_json_looks_like_error (const gchar * json_text);

G_END_DECLS
#endif /* TUYA_PROTO_H_INCLUDED */
