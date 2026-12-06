/*
 * Compact AES-128 ECB based on public-domain reference implementations.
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

#ifndef TUYA_AES_H_INCLUDED
#define TUYA_AES_H_INCLUDED

#include <glib.h>

G_BEGIN_DECLS
  GBytes * tuya_aes128_ecb_encrypt (const guint8 key[16],
				    const guint8 * plain,
				    gsize plain_len,
				    gboolean pkcs7_pad, GError ** error);

GBytes *tuya_aes128_ecb_decrypt (const guint8 key[16],
				 const guint8 * cipher,
				 gsize cipher_len,
				 gboolean pkcs7_unpad, GError ** error);

gboolean tuya_random_bytes (guint8 * buf, gsize len, GError ** error);

G_END_DECLS
#endif
