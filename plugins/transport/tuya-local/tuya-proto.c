/*
 * Tuya local protocol helpers.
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

#include "tuya-proto.h"

#include <string.h>
#include <time.h>

#include <json-glib/json-glib.h>

#include "tuya-aes.h"


void
tuya_frame_clear (TuyaFrame * frame)
{
  if (frame == NULL)
    return;
  g_clear_pointer (&frame->payload, g_bytes_unref);
  memset (frame, 0, sizeof (*frame));
}

TuyaProtoVersion
tuya_proto_version_from_string (const gchar * s, gboolean * ok)
{
  if (ok)
    *ok = TRUE;
  if (s == NULL || *s == '\0' || g_strcmp0 (s, "auto") == 0)
    return TUYA_PROTO_AUTO;
  if (g_strcmp0 (s, "3.1") == 0)
    return TUYA_PROTO_31;
  if (g_strcmp0 (s, "3.2") == 0)
    return TUYA_PROTO_32;
  if (g_strcmp0 (s, "3.3") == 0)
    return TUYA_PROTO_33;
  if (g_strcmp0 (s, "3.4") == 0)
    return TUYA_PROTO_34;
  if (g_strcmp0 (s, "3.5") == 0)
    return TUYA_PROTO_35;
  if (ok)
    *ok = FALSE;
  return TUYA_PROTO_AUTO;
}

const gchar *
tuya_proto_version_to_string (TuyaProtoVersion v)
{
  switch (v)
    {
    case TUYA_PROTO_31:
      return "3.1";
    case TUYA_PROTO_32:
      return "3.2";
    case TUYA_PROTO_33:
      return "3.3";
    case TUYA_PROTO_34:
      return "3.4";
    case TUYA_PROTO_35:
      return "3.5";
    case TUYA_PROTO_AUTO:
    default:
      return "auto";
    }
}

static gboolean
cmd_no_version_header (guint32 cmd)
{
  switch (cmd)
    {
    case TUYA_CMD_DP_QUERY:
    case TUYA_CMD_HEART_BEAT:
    case TUYA_CMD_SESS_KEY_NEG_START:
    case TUYA_CMD_SESS_KEY_NEG_RESP:
    case TUYA_CMD_SESS_KEY_NEG_FINISH:
    case 16:			/* DP_QUERY_NEW */
    case 18:			/* UPDATEDPS */
      return TRUE;
    default:
      return FALSE;
    }
}

static const guint8 *
version_header_bytes (TuyaProtoVersion version, gsize * out_len)
{
  static guint8 hdr31[15];
  static guint8 hdr32[15];
  static guint8 hdr33[15];
  static guint8 hdr34[15];
  static gboolean init = FALSE;

  if (!init)
    {
      memcpy (hdr31, "3.1", 3);
      memset (hdr31 + 3, 0, 12);
      memcpy (hdr32, "3.2", 3);
      memset (hdr32 + 3, 0, 12);
      memcpy (hdr33, "3.3", 3);
      memset (hdr33 + 3, 0, 12);
      memcpy (hdr34, "3.4", 3);
      memset (hdr34 + 3, 0, 12);
      init = TRUE;
    }

  *out_len = 15;
  switch (version)
    {
    case TUYA_PROTO_31:
      return hdr31;
    case TUYA_PROTO_32:
      return hdr32;
    case TUYA_PROTO_33:
      return hdr33;
    case TUYA_PROTO_34:
    case TUYA_PROTO_35:
      return hdr34;
    default:
      return hdr33;
    }
}

GBytes *
tuya_aes_ecb_encrypt (const guint8 * key,
		      gsize key_len,
		      const guint8 * plain,
		      gsize plain_len, gboolean pkcs7_pad, GError ** error)
{
  if (key_len != 16)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		   "AES key must be 16 bytes");
      return NULL;
    }
  return tuya_aes128_ecb_encrypt (key, plain, plain_len, pkcs7_pad, error);
}

GBytes *
tuya_aes_ecb_decrypt (const guint8 * key,
		      gsize key_len,
		      const guint8 * cipher,
		      gsize cipher_len, gboolean pkcs7_unpad, GError ** error)
{
  if (key_len != 16)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		   "AES key must be 16 bytes");
      return NULL;
    }
  return tuya_aes128_ecb_decrypt (key, cipher, cipher_len, pkcs7_unpad,
				  error);
}

guint32
tuya_crc32 (const guint8 * data, gsize len)
{
  /* IEEE Ethernet CRC-32 (poly 0xEDB88320), same as binascii.crc32 */
  static guint32 table[256];
  static gboolean init = FALSE;
  guint32 crc;
  gsize i;

  if (!init)
    {
      guint32 n, k;
      for (n = 0; n < 256; n++)
	{
	  guint32 c = n;
	  for (k = 0; k < 8; k++)
	    c = (c & 1) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
	  table[n] = c;
	}
      init = TRUE;
    }

  crc = 0xffffffffu;
  for (i = 0; i < len; i++)
    crc = table[(crc ^ data[i]) & 0xff] ^ (crc >> 8);
  return crc ^ 0xffffffffu;
}

static gboolean
tuya_hmac_sha256 (const guint8 * key,
		  gsize key_len,
		  const guint8 * data,
		  gsize data_len, guint8 out[32], GError ** error)
{
  GHmac *hmac;
  gsize digest_len = 32;

  hmac = g_hmac_new (G_CHECKSUM_SHA256, key, key_len);
  if (hmac == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "HMAC init failed");
      return FALSE;
    }
  g_hmac_update (hmac, data, data_len);
  g_hmac_get_digest (hmac, out, &digest_len);
  g_hmac_unref (hmac);
  if (digest_len != 32)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
		   "HMAC length mismatch");
      return FALSE;
    }
  return TRUE;
}

static void
store_be32 (guint8 * p, guint32 v)
{
  p[0] = (guint8) ((v >> 24) & 0xff);
  p[1] = (guint8) ((v >> 16) & 0xff);
  p[2] = (guint8) ((v >> 8) & 0xff);
  p[3] = (guint8) (v & 0xff);
}

static guint32
load_be32 (const guint8 * p)
{
  return ((guint32) p[0] << 24) | ((guint32) p[1] << 16)
    | ((guint32) p[2] << 8) | (guint32) p[3];
}

GBytes *
tuya_proto_pack (TuyaProtoVersion version,
		 guint32 seqno,
		 guint32 cmd,
		 const guint8 * payload,
		 gsize payload_len,
		 const guint8 * local_key,
		 gsize local_key_len,
		 const guint8 * session_key,
		 gsize session_key_len, GError ** error)
{
  const guint8 *aes_key;
  gsize aes_key_len;
  GBytes *encrypted = NULL;
  GByteArray *body;
  const guint8 *enc;
  gsize enc_len = 0;
  guint8 header[16];
  guint32 length_field;
  gboolean use_hmac = (version >= TUYA_PROTO_34);
  guint8 trailer[36];
  gsize trailer_len;
  GByteArray *packet;

  aes_key = (version >= TUYA_PROTO_34
	     && session_key != NULL) ? session_key : local_key;
  aes_key_len = (version >= TUYA_PROTO_34
		 && session_key != NULL) ? session_key_len : local_key_len;

  if (aes_key == NULL || aes_key_len != 16)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		   "missing AES key");
      return NULL;
    }

  if (version == TUYA_PROTO_35)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
		   "protocol 3.5 wire format not fully implemented");
      return NULL;
    }

  if (version == TUYA_PROTO_31 && cmd == TUYA_CMD_CONTROL)
    {
      /* 3.1 CONTROL: base64-ish path with MD5 — encrypt then wrap */
      GBytes *enc_raw;
      gchar hex[33];
      GByteArray *wrapped;
      guint i;
      GString *pre;
      gchar *md5hex;
      gchar *b64;
      const guint8 *raw;

      enc_raw =
	tuya_aes_ecb_encrypt (aes_key, aes_key_len, payload, payload_len,
			      TRUE, error);
      if (enc_raw == NULL)
	return NULL;
      raw = g_bytes_get_data (enc_raw, &enc_len);
      b64 = g_base64_encode (raw, enc_len);
      g_bytes_unref (enc_raw);
      pre = g_string_new ("data=");
      g_string_append (pre, b64);
      g_string_append (pre, "||lpv=3.1||");
      g_string_append_len (pre, (const gchar *) local_key,
			   (gssize) local_key_len);
      md5hex =
	g_compute_checksum_for_string (G_CHECKSUM_MD5, pre->str, pre->len);
      g_string_free (pre, TRUE);
      if (md5hex == NULL || strlen (md5hex) < 24)
	{
	  g_free (b64);
	  g_free (md5hex);
	  g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "MD5 failed");
	  return NULL;
	}
      for (i = 0; i < 32 && md5hex[i]; i++)
	hex[i] = md5hex[i];
      hex[32] = '\0';
      g_free (md5hex);
      wrapped = g_byte_array_new ();
      g_byte_array_append (wrapped, (const guint8 *) "3.1", 3);
      g_byte_array_append (wrapped, (const guint8 *) (hex + 8), 16);
      g_byte_array_append (wrapped, (const guint8 *) b64,
			   (guint) strlen (b64));
      g_free (b64);
      encrypted = g_byte_array_free_to_bytes (wrapped);
    }
  else if (cmd == TUYA_CMD_SESS_KEY_NEG_START
	   || cmd == TUYA_CMD_SESS_KEY_NEG_FINISH)
    {
      /* negotiation payloads are sent as-is (step1) or as raw hmac (step3);
         step3 for 3.4 is plaintext hmac in payload then encrypted below for 3.4? 
         tinytuya: MessagePayload with raw bytes, then _encode_message encrypts for >=3.4 */
      encrypted = tuya_aes_ecb_encrypt (aes_key, aes_key_len,
					payload, payload_len, TRUE, error);
      if (encrypted == NULL && version < TUYA_PROTO_34)
	{
	  /* 3.3 shouldn't negotiate; for step1 local_nonce may need no encrypt on some paths.
	     tinytuya encrypts all >=3.4 payloads. For start, payload is 16-byte nonce. */
	  encrypted = g_bytes_new (payload, payload_len);
	}
      if (encrypted == NULL)
	return NULL;
    }
  else
    {
      GByteArray *to_enc = g_byte_array_new ();

      if (version >= TUYA_PROTO_34 && !cmd_no_version_header (cmd))
	{
	  gsize vh_len = 0;
	  const guint8 *vh = version_header_bytes (version, &vh_len);
	  g_byte_array_append (to_enc, vh, (guint) vh_len);
	}
      g_byte_array_append (to_enc, payload, (guint) payload_len);

      if (version >= TUYA_PROTO_32)
	{
	  encrypted = tuya_aes_ecb_encrypt (aes_key, aes_key_len,
					    to_enc->data, to_enc->len, TRUE,
					    error);
	  g_byte_array_unref (to_enc);
	  if (encrypted == NULL)
	    return NULL;
	  if (version < TUYA_PROTO_34 && !cmd_no_version_header (cmd))
	    {
	      /* 3.2/3.3: encrypt first, then prepend version header to ciphertext */
	      gsize vh_len = 0;
	      const guint8 *vh = version_header_bytes (version, &vh_len);
	      GByteArray *wrap = g_byte_array_new ();
	      const guint8 *c;
	      gsize cl = 0;
	      c = g_bytes_get_data (encrypted, &cl);
	      g_byte_array_append (wrap, vh, (guint) vh_len);
	      g_byte_array_append (wrap, c, (guint) cl);
	      g_bytes_unref (encrypted);
	      encrypted = g_byte_array_free_to_bytes (wrap);
	    }
	}
      else
	{
	  /* 3.1 non-CONTROL: often clear or similar — treat as encrypted body empty path */
	  encrypted = g_byte_array_free_to_bytes (to_enc);
	}
    }

  /* Fix 3.4 path: we may have double-applied header. Re-do 3.2/3.3 carefully.
     For version >= 34 the code above prepended header then encrypted — correct per tinytuya.
     For 32/33 we encrypted plaintext then prepended — but also wrongly prepended before
     encrypt in the >=34 branch only. Good.

     Wait: for 32/33 I still built to_enc with only payload (since >=34 check failed),
     encrypted, then prepended. Good. */

  enc = g_bytes_get_data (encrypted, &enc_len);

  trailer_len = use_hmac ? 36 : 8;	/* hmac32+suffix4 or crc4+suffix4 */
  length_field = (guint32) (enc_len + trailer_len);
  /* outgoing messages have no retcode in length */

  store_be32 (header + 0, TUYA_PREFIX_55AA);
  store_be32 (header + 4, seqno);
  store_be32 (header + 8, cmd);
  store_be32 (header + 12, length_field);

  body = g_byte_array_new ();
  g_byte_array_append (body, header, 16);
  g_byte_array_append (body, enc, (guint) enc_len);

  if (use_hmac)
    {
      guint8 hmac_out[32];
      if (!tuya_hmac_sha256 (aes_key, aes_key_len, body->data, body->len,
			     hmac_out, error))
	{
	  g_byte_array_unref (body);
	  g_bytes_unref (encrypted);
	  return NULL;
	}
      memcpy (trailer, hmac_out, 32);
      store_be32 (trailer + 32, TUYA_SUFFIX_55AA);
      trailer_len = 36;
    }
  else
    {
      guint32 crc = tuya_crc32 (body->data, body->len);
      store_be32 (trailer, crc);
      store_be32 (trailer + 4, TUYA_SUFFIX_55AA);
      trailer_len = 8;
    }

  g_byte_array_append (body, trailer, (guint) trailer_len);
  g_bytes_unref (encrypted);
  packet = body;
  return g_byte_array_free_to_bytes (packet);
}

gboolean
tuya_proto_try_unpack (GByteArray * buf,
		       TuyaProtoVersion version,
		       const guint8 * session_or_local_key,
		       gsize key_len,
		       gboolean expect_hmac, TuyaFrame * out, GError ** error)
{
  guint offset = 0;
  guint32 prefix, seqno, cmd, length_field;
  gsize header_len = 16;
  gsize total;
  gsize end_len;
  const guint8 *data;
  guint32 retcode = 0;
  gboolean has_retcode = TRUE;
  gsize payload_len;
  const guint8 *payload_start;
  guint32 suffix;
  gboolean crc_ok = FALSE;

  g_return_val_if_fail (buf != NULL, FALSE);
  g_return_val_if_fail (out != NULL, FALSE);
  tuya_frame_clear (out);

  (void) version;

  /* find 55AA prefix */
  while (offset + 4 <= buf->len)
    {
      if (load_be32 (buf->data + offset) == TUYA_PREFIX_55AA)
	break;
      offset++;
    }
  if (offset > 0)
    g_byte_array_remove_range (buf, 0, offset);
  if (buf->len < header_len)
    return FALSE;

  data = buf->data;
  prefix = load_be32 (data + 0);
  seqno = load_be32 (data + 4);
  cmd = load_be32 (data + 8);
  length_field = load_be32 (data + 12);
  (void) prefix;

  if (length_field > 0x10000)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "frame length too large (%u)", length_field);
      g_byte_array_remove_range (buf, 0, 1);
      return FALSE;
    }

  total = header_len + length_field;
  if (buf->len < total)
    return FALSE;

  end_len = expect_hmac ? 36 : 8;
  if (length_field < end_len)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "frame too short");
      g_byte_array_remove_range (buf, 0, (guint) total);
      return FALSE;
    }

  /* Incoming frames include retcode in the length region */
  if (length_field >= 4 + end_len)
    {
      retcode = load_be32 (data + header_len);
      payload_start = data + header_len + 4;
      payload_len = length_field - 4 - end_len;
      has_retcode = TRUE;
    }
  else
    {
      payload_start = data + header_len;
      payload_len = length_field - end_len;
      has_retcode = FALSE;
    }

  suffix = load_be32 (data + total - 4);
  if (suffix != TUYA_SUFFIX_55AA)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "bad frame suffix");
      g_byte_array_remove_range (buf, 0, (guint) total);
      return FALSE;
    }

  if (expect_hmac && session_or_local_key != NULL && key_len == 16)
    {
      guint8 hmac_out[32];
      const guint8 *want = data + total - end_len;
      GError *hmac_err = NULL;
      if (!tuya_hmac_sha256 (session_or_local_key, key_len,
			     data, total - end_len, hmac_out, &hmac_err))
	{
	  g_clear_error (&hmac_err);
	  crc_ok = FALSE;
	}
      else
	crc_ok = (memcmp (hmac_out, want, 32) == 0);
    }
  else
    {
      guint32 crc = load_be32 (data + total - 8);
      guint32 have = tuya_crc32 (data, total - 8);
      crc_ok = (crc == have);
    }

  if (!crc_ok)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "CRC/HMAC mismatch");
      g_byte_array_remove_range (buf, 0, (guint) total);
      return FALSE;
    }

  out->seqno = seqno;
  out->cmd = cmd;
  out->retcode = retcode;
  out->has_retcode = has_retcode;
  out->crc_ok = TRUE;
  out->payload = g_bytes_new (payload_start, payload_len);
  g_byte_array_remove_range (buf, 0, (guint) total);
  return TRUE;
}

GBytes *
tuya_proto_decrypt_payload (TuyaProtoVersion version,
			    guint32 cmd,
			    GBytes * raw_payload,
			    const guint8 * local_key,
			    gsize local_key_len,
			    const guint8 * session_key,
			    gsize session_key_len, GError ** error)
{
  const guint8 *raw;
  gsize raw_len = 0;
  const guint8 *aes_key;
  gsize aes_key_len;
  const guint8 *p;
  gsize plen;
  gsize vh_len = 0;
  const guint8 *vh;

  (void) cmd;
  if (raw_payload == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "null payload");
      return NULL;
    }
  raw = g_bytes_get_data (raw_payload, &raw_len);
  if (raw_len == 0)
    return g_bytes_new (NULL, 0);

  aes_key = (version >= TUYA_PROTO_34
	     && session_key != NULL) ? session_key : local_key;
  aes_key_len = (version >= TUYA_PROTO_34
		 && session_key != NULL) ? session_key_len : local_key_len;
  if (aes_key == NULL || aes_key_len != 16)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		   "missing key");
      return NULL;
    }

  p = raw;
  plen = raw_len;

  if (version >= TUYA_PROTO_34)
    {
      GBytes *dec =
	tuya_aes_ecb_decrypt (aes_key, aes_key_len, p, plen, TRUE, error);
      const guint8 *d;
      gsize dlen = 0;
      if (dec == NULL)
	return NULL;
      d = g_bytes_get_data (dec, &dlen);
      vh = version_header_bytes (version, &vh_len);
      if (dlen >= vh_len && memcmp (d, vh, 3) == 0)
	{
	  GBytes *stripped = g_bytes_new (d + vh_len, dlen - vh_len);
	  g_bytes_unref (dec);
	  return stripped;
	}
      return dec;
    }

  vh = version_header_bytes (version, &vh_len);
  if (plen >= 3 && (memcmp (p, "3.1", 3) == 0 || memcmp (p, "3.2", 3) == 0
		    || memcmp (p, "3.3", 3) == 0
		    || memcmp (p, "3.4", 3) == 0))
    {
      if (memcmp (p, "3.1", 3) == 0 && plen > 19)
	{
	  /* 3.1: version + 16 md5 ascii + rest (often base64) */
	  gsize b64_len = 0;
	  guchar *decoded;
	  GBytes *inner;
	  p += 3 + 16;
	  plen -= 19;
	  decoded = g_base64_decode ((const gchar *) p, &b64_len);
	  if (decoded == NULL)
	    {
	      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
			   "3.1 base64 decode failed");
	      return NULL;
	    }
	  inner =
	    tuya_aes_ecb_decrypt (aes_key, aes_key_len, decoded, b64_len,
				  TRUE, error);
	  g_free (decoded);
	  return inner;
	}
      if (plen >= vh_len)
	{
	  p += vh_len;
	  plen -= vh_len;
	}
    }

  if (plen > 0 && p[0] == '{')
    return g_bytes_new (p, plen);

  return tuya_aes_ecb_decrypt (aes_key, aes_key_len, p, plen, TRUE, error);
}

static gchar *
json_compact_printf (const gchar * fmt, ...)
{
  va_list ap;
  gchar *s;
  va_start (ap, fmt);
  s = g_strdup_vprintf (fmt, ap);
  va_end (ap);
  return s;
}

gchar *
tuya_proto_json_heartbeat (const gchar * gw_id, const gchar * dev_id)
{
  return json_compact_printf ("{\"gwId\":\"%s\",\"devId\":\"%s\"}",
			      gw_id ? gw_id : "", dev_id ? dev_id : "");
}

gchar *
tuya_proto_json_dp_query (const gchar * gw_id,
			  const gchar * dev_id,
			  const gchar * uid, const gchar * cid)
{
  time_t now = time (NULL);
  if (cid != NULL && *cid != '\0')
    return
      json_compact_printf
      ("{\"gwId\":\"%s\",\"devId\":\"%s\",\"uid\":\"%s\",\"t\":\"%ld\",\"cid\":\"%s\"}",
       gw_id ? gw_id : "", dev_id ? dev_id : "", uid ? uid : "", (long) now,
       cid);
  return
    json_compact_printf
    ("{\"gwId\":\"%s\",\"devId\":\"%s\",\"uid\":\"%s\",\"t\":\"%ld\"}",
     gw_id ? gw_id : "", dev_id ? dev_id : "", uid ? uid : "", (long) now);
}

gchar *
tuya_proto_json_control (const gchar * dev_id,
			 const gchar * uid,
			 const gchar * cid, const gchar * dps_object_json)
{
  time_t now = time (NULL);
  if (cid != NULL && *cid != '\0')
    return
      json_compact_printf
      ("{\"devId\":\"%s\",\"uid\":\"%s\",\"t\":\"%ld\",\"cid\":\"%s\",\"dps\":%s}",
       dev_id ? dev_id : "", uid ? uid : "", (long) now, cid,
       dps_object_json ? dps_object_json : "{}");
  return
    json_compact_printf
    ("{\"devId\":\"%s\",\"uid\":\"%s\",\"t\":\"%ld\",\"dps\":%s}",
     dev_id ? dev_id : "", uid ? uid : "", (long) now,
     dps_object_json ? dps_object_json : "{}");
}

gchar *
tuya_proto_json_control_new_query (const gchar * dev_id,
				   const gchar * uid, const gchar * cid)
{
  return tuya_proto_json_control (dev_id, uid, cid, "{\"1\":null}");
}

gchar *
tuya_proto_extract_dps_json (const gchar * json_text, gsize len,
			     GError ** error)
{
  JsonParser *parser;
  JsonNode *root;
  JsonObject *obj;
  JsonNode *dps_node = NULL;
  JsonGenerator *gen;
  gchar *out;

  if (json_text == NULL || len == 0)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "empty json");
      return NULL;
    }

  parser = json_parser_new ();
  if (!json_parser_load_from_data (parser, json_text, (gssize) len, error))
    {
      g_object_unref (parser);
      return NULL;
    }
  root = json_parser_get_root (parser);
  if (root == NULL || !JSON_NODE_HOLDS_OBJECT (root))
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "json root not object");
      g_object_unref (parser);
      return NULL;
    }
  obj = json_node_get_object (root);
  if (json_object_has_member (obj, "dps"))
    dps_node = json_object_get_member (obj, "dps");
  else if (json_object_has_member (obj, "data"))
    {
      JsonObject *data = json_object_get_object_member (obj, "data");
      if (data != NULL && json_object_has_member (data, "dps"))
	dps_node = json_object_get_member (data, "dps");
    }

  if (dps_node == NULL || !JSON_NODE_HOLDS_OBJECT (dps_node))
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "no dps object");
      g_object_unref (parser);
      return NULL;
    }

  gen = json_generator_new ();
  json_generator_set_root (gen, dps_node);
  out = json_generator_to_data (gen, NULL);
  g_object_unref (gen);
  g_object_unref (parser);
  return out;
}

gboolean
tuya_proto_json_looks_like_error (const gchar * json_text)
{
  if (json_text == NULL)
    return FALSE;
  if (strstr (json_text, "unvalid") != NULL)
    return TRUE;
  if (strstr (json_text, "data invalid") != NULL)
    return TRUE;
  return FALSE;
}
