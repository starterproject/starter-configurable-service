/*
 * Shared STCS transport glue for tuya-direct / tuya-gateway.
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

#ifndef TUYA_LOCAL_COMMON_H_INCLUDED
#define TUYA_LOCAL_COMMON_H_INCLUDED

#include <glib-object.h>
#include <libxml/tree.h>

#include "starter/configurable-service/transport.h"
#include "tuya-socket.h"

G_BEGIN_DECLS typedef struct
{
  TuyaKind kind;
  TuyaMode mode;
  TuyaSocketConfig cfg;
  TuyaSocketMember *member;
  gboolean configured;
} TuyaLocalPriv;

gboolean tuya_local_parse_configure (TuyaLocalPriv * priv,
				     xmlNodePtr node,
				     TuyaKind kind, GError ** error);

gboolean tuya_local_join (TuyaLocalPriv * priv,
			  TuyaSocketDpsFunc on_dps,
			  gpointer dps_user_data, GError ** error);

void tuya_local_leave (TuyaLocalPriv * priv);

void tuya_local_start_write (STCSTransport * transport,
			     TuyaLocalPriv * priv,
			     guint64 op_id, GBytes * data);

void tuya_local_priv_clear (TuyaLocalPriv * priv);

G_END_DECLS
#endif /* TUYA_LOCAL_COMMON_H_INCLUDED */
