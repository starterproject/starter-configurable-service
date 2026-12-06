/*
 * Shared Tuya TCP socket-group registry.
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

#ifndef TUYA_SOCKET_H_INCLUDED
#define TUYA_SOCKET_H_INCLUDED

#include <glib.h>
#include <gio/gio.h>

#include "tuya-proto.h"

G_BEGIN_DECLS typedef enum
{
  TUYA_KIND_DIRECT = 0,
  TUYA_KIND_GATEWAY
} TuyaKind;

typedef enum
{
  TUYA_MODE_READ = 0,
  TUYA_MODE_WRITE
} TuyaMode;

typedef struct TuyaSocketGroup TuyaSocketGroup;
typedef struct TuyaSocketMember TuyaSocketMember;

typedef struct
{
  gchar *group_id;		/* may be NULL → private ephemeral */
  gchar *host;
  guint port;
  gchar *local_key;		/* 16-char typical */
  gchar *device_id;
  gchar *gateway_id;		/* gateway plugin */
  gchar *cid;			/* gateway plugin */
  TuyaKind kind;
  TuyaProtoVersion protocol_version;	/* AUTO or forced */
  guint heartbeat_s;		/* default 9 */
  gboolean status_on_connect;	/* default TRUE */
  guint stale_timeout_s;	/* default 120; 0=off */
} TuyaSocketConfig;

void tuya_socket_config_clear (TuyaSocketConfig * cfg);

typedef void (*TuyaSocketDpsFunc) (gpointer user_data,
				   const gchar * dps_json);
typedef void (*TuyaSocketWriteDoneFunc) (gpointer user_data, guint64 op_id,
					 gboolean ok, GError * error);

/*
 * Join (or create) a socket group. @mode selects read/write fan-out.
 * On config mismatch with an existing group, returns NULL and sets @error.
 * Takes ownership of nothing; copies config fields.
 */
TuyaSocketMember *tuya_socket_group_join (const TuyaSocketConfig * cfg,
					  TuyaMode mode,
					  TuyaSocketDpsFunc on_dps,
					  gpointer dps_user_data,
					  GError ** error);

void tuya_socket_member_leave (TuyaSocketMember * member);

TuyaSocketGroup *tuya_socket_member_get_group (TuyaSocketMember * member);
TuyaMode tuya_socket_member_get_mode (TuyaSocketMember * member);

/* Fire-and-forget CONTROL with DPS JSON object text {"1":true,...}. */
gboolean tuya_socket_group_send_dps (TuyaSocketGroup * group,
				     const gchar * dps_json, GError ** error);

/* Async write of raw frame; used by transport start_write path. */
void tuya_socket_group_send_dps_for_op (TuyaSocketGroup * group,
					const gchar * dps_json,
					guint64 op_id,
					TuyaSocketWriteDoneFunc done,
					gpointer user_data);

gboolean tuya_socket_group_is_connected (TuyaSocketGroup * group);

G_END_DECLS
#endif /* TUYA_SOCKET_H_INCLUDED */
