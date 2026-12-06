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

#include "tuya-local-common.h"

#include <stdlib.h>
#include <string.h>

#include <json-glib/json-glib.h>

#define LOGE(msg...) g_log ("tuya-local", G_LOG_LEVEL_CRITICAL, msg)

static gboolean
parse_string (xmlNodePtr node, gchar ** out, GError ** error)
{
  xmlChar *content = xmlNodeGetContent (node);
  if (content == NULL || *content == '\0')
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "element <%s> has empty content",
		   (const char *) node->name);
      xmlFree (content);
      return FALSE;
    }
  g_free (*out);
  *out = g_strdup ((const char *) content);
  xmlFree (content);
  return TRUE;
}

static gboolean
parse_uint (xmlNodePtr node, guint * out, GError ** error)
{
  gchar *s = NULL;
  char *end = NULL;
  unsigned long v;

  if (!parse_string (node, &s, error))
    return FALSE;
  v = strtoul (s, &end, 10);
  if (end == s || *end != '\0')
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "invalid integer in <%s>: %s", (const char *) node->name,
		   s);
      g_free (s);
      return FALSE;
    }
  *out = (guint) v;
  g_free (s);
  return TRUE;
}

static gboolean
parse_bool (xmlNodePtr node, gboolean * out, GError ** error)
{
  gchar *s = NULL;
  if (!parse_string (node, &s, error))
    return FALSE;
  if (g_strcmp0 (s, "true") == 0 || g_strcmp0 (s, "1") == 0)
    *out = TRUE;
  else if (g_strcmp0 (s, "false") == 0 || g_strcmp0 (s, "0") == 0)
    *out = FALSE;
  else
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "invalid boolean in <%s>: %s", (const char *) node->name,
		   s);
      g_free (s);
      return FALSE;
    }
  g_free (s);
  return TRUE;
}

void
tuya_local_priv_clear (TuyaLocalPriv * priv)
{
  if (priv == NULL)
    return;
  tuya_local_leave (priv);
  tuya_socket_config_clear (&priv->cfg);
  memset (priv, 0, sizeof (*priv));
}

gboolean
tuya_local_parse_configure (TuyaLocalPriv * priv,
			    xmlNodePtr node, TuyaKind kind, GError ** error)
{
  xmlNodePtr child;
  gboolean have_mode = FALSE;
  gboolean have_status_on_connect = FALSE;
  gboolean ok_ver = TRUE;

  tuya_socket_config_clear (&priv->cfg);
  priv->kind = kind;
  priv->cfg.kind = kind;
  priv->cfg.port = TUYA_DEFAULT_PORT;
  priv->cfg.heartbeat_s = 9;
  priv->cfg.status_on_connect = TRUE;
  priv->cfg.stale_timeout_s = 120;
  priv->cfg.protocol_version = TUYA_PROTO_AUTO;

  for (child = node->children; child != NULL; child = child->next)
    {
      if (child->type != XML_ELEMENT_NODE)
	continue;

      if (xmlStrEqual (child->name, (const xmlChar *) "socket-group"))
	{
	  if (!parse_string (child, &priv->cfg.group_id, error))
	    return FALSE;
	}
      else if (xmlStrEqual (child->name, (const xmlChar *) "host"))
	{
	  if (!parse_string (child, &priv->cfg.host, error))
	    return FALSE;
	}
      else if (xmlStrEqual (child->name, (const xmlChar *) "port"))
	{
	  if (!parse_uint (child, &priv->cfg.port, error))
	    return FALSE;
	}
      else if (xmlStrEqual (child->name, (const xmlChar *) "local-key"))
	{
	  if (!parse_string (child, &priv->cfg.local_key, error))
	    return FALSE;
	}
      else if (xmlStrEqual (child->name, (const xmlChar *) "device-id"))
	{
	  if (!parse_string (child, &priv->cfg.device_id, error))
	    return FALSE;
	}
      else if (xmlStrEqual (child->name, (const xmlChar *) "gateway-id"))
	{
	  if (kind != TUYA_KIND_GATEWAY)
	    {
	      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
			   "<gateway-id> only valid for tuya-gateway");
	      return FALSE;
	    }
	  if (!parse_string (child, &priv->cfg.gateway_id, error))
	    return FALSE;
	}
      else if (xmlStrEqual (child->name, (const xmlChar *) "cid"))
	{
	  if (kind != TUYA_KIND_GATEWAY)
	    {
	      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
			   "<cid> only valid for tuya-gateway");
	      return FALSE;
	    }
	  if (!parse_string (child, &priv->cfg.cid, error))
	    return FALSE;
	}
      else if (xmlStrEqual (child->name, (const xmlChar *) "mode"))
	{
	  gchar *mode = NULL;
	  if (!parse_string (child, &mode, error))
	    return FALSE;
	  if (g_strcmp0 (mode, "read") == 0)
	    priv->mode = TUYA_MODE_READ;
	  else if (g_strcmp0 (mode, "write") == 0)
	    priv->mode = TUYA_MODE_WRITE;
	  else
	    {
	      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
			   "mode must be read|write (got %s)", mode);
	      g_free (mode);
	      return FALSE;
	    }
	  g_free (mode);
	  have_mode = TRUE;
	}
      else
	if (xmlStrEqual (child->name, (const xmlChar *) "protocol-version"))
	{
	  gchar *ver = NULL;
	  if (!parse_string (child, &ver, error))
	    return FALSE;
	  priv->cfg.protocol_version =
	    tuya_proto_version_from_string (ver, &ok_ver);
	  if (!ok_ver)
	    {
	      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
			   "invalid protocol-version `%s'", ver);
	      g_free (ver);
	      return FALSE;
	    }
	  g_free (ver);
	}
      else if (xmlStrEqual (child->name, (const xmlChar *) "heartbeat-s"))
	{
	  if (!parse_uint (child, &priv->cfg.heartbeat_s, error))
	    return FALSE;
	}
      else
	if (xmlStrEqual (child->name, (const xmlChar *) "status-on-connect"))
	{
	  if (!parse_bool (child, &priv->cfg.status_on_connect, error))
	    return FALSE;
	  have_status_on_connect = TRUE;
	}
      else if (xmlStrEqual (child->name, (const xmlChar *) "stale-timeout-s"))
	{
	  if (!parse_uint (child, &priv->cfg.stale_timeout_s, error))
	    return FALSE;
	}
      else
	{
	  g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		       "unexpected element <%s> in tuya transport",
		       (const char *) child->name);
	  return FALSE;
	}
    }

  (void) have_status_on_connect;

  if (!have_mode)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "tuya transport requires <mode>read|write</mode>");
      return FALSE;
    }
  if (priv->cfg.host == NULL || priv->cfg.local_key == NULL
      || priv->cfg.device_id == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "tuya transport requires <host>, <local-key>, <device-id>");
      return FALSE;
    }
  if (strlen (priv->cfg.local_key) != 16)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "<local-key> must be exactly 16 characters");
      return FALSE;
    }
  if (kind == TUYA_KIND_GATEWAY)
    {
      if (priv->cfg.gateway_id == NULL || priv->cfg.cid == NULL)
	{
	  g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		       "tuya-gateway requires <gateway-id> and <cid>");
	  return FALSE;
	}
    }

  return TRUE;
}

gboolean
tuya_local_join (TuyaLocalPriv * priv,
		 TuyaSocketDpsFunc on_dps,
		 gpointer dps_user_data, GError ** error)
{
  priv->member = tuya_socket_group_join (&priv->cfg, priv->mode, on_dps,
					 dps_user_data, error);
  priv->configured = (priv->member != NULL);
  return priv->configured;
}

void
tuya_local_leave (TuyaLocalPriv * priv)
{
  if (priv->member)
    {
      tuya_socket_member_leave (priv->member);
      priv->member = NULL;
    }
  priv->configured = FALSE;
}

static gchar *
dps_object_from_write_body (const gchar * body, gsize len, GError ** error)
{
  JsonParser *parser;
  JsonNode *root;
  JsonGenerator *gen;
  gchar *out;

  parser = json_parser_new ();
  if (!json_parser_load_from_data
      (parser, body ? body : "", (gssize) len, error))
    {
      g_object_unref (parser);
      return NULL;
    }
  root = json_parser_get_root (parser);
  if (root == NULL || !JSON_NODE_HOLDS_OBJECT (root))
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		   "write body must be a JSON object of DPS");
      g_object_unref (parser);
      return NULL;
    }
  gen = json_generator_new ();
  json_generator_set_root (gen, root);
  out = json_generator_to_data (gen, NULL);
  g_object_unref (gen);
  g_object_unref (parser);
  return out;
}

typedef struct
{
  STCSTransport *transport;
  guint64 op_id;
  gsize nbytes;
} TuyaWriteCtx;

static void
write_done_cb (gpointer user_data, guint64 op_id, gboolean ok, GError * error)
{
  TuyaWriteCtx *ctx = user_data;
  if (ok)
    stcs_transport_finish_write (ctx->transport, op_id, ctx->nbytes);
  else
    {
      GError *copy = error ? g_error_copy (error)
	: g_error_new (G_IO_ERROR, G_IO_ERROR_FAILED, "tuya write failed");
      stcs_transport_finish_write_error (ctx->transport, op_id, copy);
      g_error_free (copy);
    }
  g_free (ctx);
}

void
tuya_local_start_write (STCSTransport * transport,
			TuyaLocalPriv * priv, guint64 op_id, GBytes * data)
{
  const gchar *body;
  gsize len = 0;
  gchar *dps = NULL;
  GError *error = NULL;
  TuyaWriteCtx *ctx;
  TuyaSocketGroup *group;

  if (priv->mode != TUYA_MODE_WRITE)
    {
      g_set_error (&error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
		   "tuya transport mode=read cannot write");
      stcs_transport_finish_write_error (transport, op_id, error);
      g_clear_error (&error);
      return;
    }

  if (priv->member == NULL)
    {
      g_set_error (&error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED,
		   "tuya not joined");
      stcs_transport_finish_write_error (transport, op_id, error);
      g_clear_error (&error);
      return;
    }

  group = tuya_socket_member_get_group (priv->member);
  body = g_bytes_get_data (data, &len);
  dps = dps_object_from_write_body (body, len, &error);
  if (dps == NULL)
    {
      stcs_transport_finish_write_error (transport, op_id, error);
      g_clear_error (&error);
      return;
    }

  ctx = g_new0 (TuyaWriteCtx, 1);
  ctx->transport = transport;
  ctx->op_id = op_id;
  ctx->nbytes = len;
  tuya_socket_group_send_dps_for_op (group, dps, op_id, write_done_cb, ctx);
  g_free (dps);
}
