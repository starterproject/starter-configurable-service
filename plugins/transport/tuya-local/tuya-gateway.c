/*
 * tuya-gateway — STCS transport for Tuya sub-devices via a LAN hub.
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

#include <string.h>

#include <glib-object.h>
#include <gmodule.h>

#include "plugin.h"
#include "starter/configurable-service/transport.h"
#include "tuya-local-common.h"

#define LOGD(msg...) g_log ("tuya-gateway", G_LOG_LEVEL_DEBUG, msg)

#define STCS_TYPE_TUYA_GATEWAY_TRANSPORT (stcs_tuya_gateway_transport_get_type ())
G_DECLARE_FINAL_TYPE (STCSTuyaGatewayTransport, stcs_tuya_gateway_transport,
		      STCS, TUYA_GATEWAY_TRANSPORT, STCSTransport)
     struct _STCSTuyaGatewayTransport
     {
       STCSTransport parent_instance;
       TuyaLocalPriv priv;
     };

G_DEFINE_TYPE (STCSTuyaGatewayTransport, stcs_tuya_gateway_transport,
	       STCS_TYPE_TRANSPORT)
     static void on_dps (gpointer user_data, const gchar * dps_json)
{
  STCSTuyaGatewayTransport *self = user_data;
  GBytes *bytes;

  if (dps_json == NULL)
    return;
  LOGD ("emit dps=%s", dps_json);
  bytes = g_bytes_new (dps_json, strlen (dps_json));
  stcs_transport_emit_data_ready (STCS_TRANSPORT (self), bytes);
  g_bytes_unref (bytes);
}

static gboolean
stcs_tuya_gateway_transport_configure (STCSTransport * transport,
				       xmlNodePtr node, GError ** error)
{
  STCSTuyaGatewayTransport *self = STCS_TUYA_GATEWAY_TRANSPORT (transport);

  if (!tuya_local_parse_configure
      (&self->priv, node, TUYA_KIND_GATEWAY, error))
    return FALSE;
  return tuya_local_join (&self->priv, on_dps, self, error);
}

static void
stcs_tuya_gateway_transport_start_write (STCSTransport * transport,
					 guint64 op_id, GBytes * data)
{
  STCSTuyaGatewayTransport *self = STCS_TUYA_GATEWAY_TRANSPORT (transport);
  tuya_local_start_write (transport, &self->priv, op_id, data);
}

static void
stcs_tuya_gateway_transport_dispose (GObject * object)
{
  STCSTuyaGatewayTransport *self = STCS_TUYA_GATEWAY_TRANSPORT (object);
  tuya_local_leave (&self->priv);
  tuya_socket_config_clear (&self->priv.cfg);
  G_OBJECT_CLASS (stcs_tuya_gateway_transport_parent_class)->dispose (object);
}

static void
stcs_tuya_gateway_transport_class_init (STCSTuyaGatewayTransportClass * klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  STCSTransportClass *transport_class = STCS_TRANSPORT_CLASS (klass);

  object_class->dispose = stcs_tuya_gateway_transport_dispose;
  transport_class->configure = stcs_tuya_gateway_transport_configure;
  transport_class->start_write = stcs_tuya_gateway_transport_start_write;
}

static void
stcs_tuya_gateway_transport_init (STCSTuyaGatewayTransport * self)
{
  memset (&self->priv, 0, sizeof (self->priv));
}

G_MODULE_EXPORT STCSPluginInfo *
stcs_plugin_get_info (void)
{
  return stcs_plugin_info_new ("tuya-gateway",
			       STCS_PLUGIN_CATEGORY_TRANSPORT, "0.1.0");
}

G_MODULE_EXPORT GObject *
stcs_plugin_create (void)
{
  return g_object_new (STCS_TYPE_TUYA_GATEWAY_TRANSPORT, NULL);
}
