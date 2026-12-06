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

#include "tuya-socket.h"

#include <string.h>

#include "tuya-aes.h"

#define LOGD(msg...) g_log ("tuya-socket", G_LOG_LEVEL_DEBUG, msg)
#define LOGI(msg...) g_log ("tuya-socket", G_LOG_LEVEL_INFO, msg)
#define LOGE(msg...) g_log ("tuya-socket", G_LOG_LEVEL_CRITICAL, msg)

#define RECONNECT_MIN_MS 500
#define RECONNECT_MAX_MS 30000
#define AUTO_DETECT_TIMEOUT_MS 2000
#define STATUS_QUERY_RETRIES 3

typedef enum
{
  TUYA_CONN_IDLE = 0,
  TUYA_CONN_CONNECTING,
  TUYA_CONN_AUTODETECT,
  TUYA_CONN_READY,
  TUYA_CONN_RECONNECT_WAIT
} TuyaConnState;

typedef enum
{
  TUYA_AD_NONE = 0,
  TUYA_AD_TRY_34,
  TUYA_AD_TRY_33,
  TUYA_AD_TRY_32,
  TUYA_AD_TRY_31,
  TUYA_AD_DONE
} TuyaAutoStep;

struct TuyaSocketMember
{
  TuyaSocketGroup *group;
  TuyaMode mode;
  TuyaSocketDpsFunc on_dps;
  gpointer dps_user_data;
};

struct TuyaSocketGroup
{
  gchar *group_id;
  TuyaSocketConfig cfg;
  guint8 local_key[16];
  gsize local_key_len;

  guint8 session_key[16];
  gboolean have_session_key;
  guint8 real_local_key[16];
  guint8 local_nonce[16];
  guint8 remote_nonce[16];

  TuyaProtoVersion active_version;
  guint32 seqno;
  guint status_cmd;		/* 10 or 13 after learn */
  gboolean status_cmd_learned;

  TuyaConnState state;
  GSocketConnection *connection;
  GCancellable *cancellable;
  GByteArray *rx_buf;
  GMutex write_mutex;

  GList *members;		/* TuyaSocketMember* */
  guint refcount_members;

  guint reconnect_source_id;
  guint reconnect_delay_ms;
  guint heartbeat_source_id;
  guint stale_source_id;
  guint autod_timeout_source_id;
  gint64 last_dps_monotonic_us;

  TuyaAutoStep auto_step;
  gboolean shutting_down;

  /* pending write-op callbacks */
  guint64 pending_op_id;
  TuyaSocketWriteDoneFunc pending_done;
  gpointer pending_done_data;
  gboolean have_pending_op;
};

static GHashTable *tuya_groups = NULL;	/* group_id → TuyaSocketGroup* */
static GMutex tuya_groups_mutex;

void
tuya_socket_config_clear (TuyaSocketConfig * cfg)
{
  if (cfg == NULL)
    return;
  g_clear_pointer (&cfg->group_id, g_free);
  g_clear_pointer (&cfg->host, g_free);
  g_clear_pointer (&cfg->local_key, g_free);
  g_clear_pointer (&cfg->device_id, g_free);
  g_clear_pointer (&cfg->gateway_id, g_free);
  g_clear_pointer (&cfg->cid, g_free);
  memset (cfg, 0, sizeof (*cfg));
}

static void tuya_group_try_connect (TuyaSocketGroup * g);
static void tuya_group_schedule_reconnect (TuyaSocketGroup * g,
					   const gchar * why);
static void tuya_group_start_read_loop (TuyaSocketGroup * g);
static void tuya_group_on_ready (TuyaSocketGroup * g);
static void tuya_group_send_status_query (TuyaSocketGroup * g);
static gboolean tuya_group_send_raw (TuyaSocketGroup * g, GBytes * frame,
				     GError ** error);
static void tuya_group_autodetect_start (TuyaSocketGroup * g);
static void tuya_group_process_buffer (TuyaSocketGroup * g);

static gchar *
effective_group_id (const TuyaSocketConfig * cfg)
{
  static guint private_seq = 0;

  if (cfg->group_id != NULL && cfg->group_id[0] != '\0')
    return g_strdup (cfg->group_id);
  /* omit socket-group → dedicated private TCP (never auto-share) */
  return g_strdup_printf ("__private_%u", ++private_seq);
}

static gboolean
config_matches (const TuyaSocketGroup * g, const TuyaSocketConfig * cfg,
		GError ** error)
{
  if (g->cfg.kind != cfg->kind)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		   "socket-group `%s' kind mismatch", g->group_id);
      return FALSE;
    }
  if (g_strcmp0 (g->cfg.host, cfg->host) != 0
      || g->cfg.port != cfg->port
      || g_strcmp0 (g->cfg.local_key, cfg->local_key) != 0
      || g_strcmp0 (g->cfg.device_id, cfg->device_id) != 0
      || g_strcmp0 (g->cfg.gateway_id, cfg->gateway_id) != 0
      || g_strcmp0 (g->cfg.cid, cfg->cid) != 0
      || g->cfg.protocol_version != cfg->protocol_version
      || g->cfg.heartbeat_s != cfg->heartbeat_s
      || g->cfg.status_on_connect != cfg->status_on_connect
      || g->cfg.stale_timeout_s != cfg->stale_timeout_s)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		   "socket-group `%s' config mismatch between transport instances",
		   g->group_id);
      return FALSE;
    }
  return TRUE;
}

static void
tuya_group_copy_config (TuyaSocketGroup * g, const TuyaSocketConfig * cfg)
{
  g->cfg.group_id = g_strdup (cfg->group_id);
  g->cfg.host = g_strdup (cfg->host);
  g->cfg.port = cfg->port ? cfg->port : TUYA_DEFAULT_PORT;
  g->cfg.local_key = g_strdup (cfg->local_key);
  g->cfg.device_id = g_strdup (cfg->device_id);
  g->cfg.gateway_id = g_strdup (cfg->gateway_id);
  g->cfg.cid = g_strdup (cfg->cid);
  g->cfg.kind = cfg->kind;
  g->cfg.protocol_version = cfg->protocol_version;
  g->cfg.heartbeat_s = cfg->heartbeat_s ? cfg->heartbeat_s : 9;
  g->cfg.status_on_connect = cfg->status_on_connect;
  g->cfg.stale_timeout_s = cfg->stale_timeout_s;

  g->local_key_len = 0;
  if (cfg->local_key && strlen (cfg->local_key) == 16)
    {
      memcpy (g->local_key, cfg->local_key, 16);
      memcpy (g->real_local_key, cfg->local_key, 16);
      g->local_key_len = 16;
    }
}

static const gchar *
gw_id_for (TuyaSocketGroup * g)
{
  if (g->cfg.kind == TUYA_KIND_GATEWAY && g->cfg.gateway_id)
    return g->cfg.gateway_id;
  return g->cfg.device_id;
}

static const gchar *
cid_for (TuyaSocketGroup * g)
{
  if (g->cfg.kind == TUYA_KIND_GATEWAY)
    return g->cfg.cid;
  return NULL;
}

static gboolean
tuya_group_send_raw (TuyaSocketGroup * g, GBytes * frame, GError ** error)
{
  GOutputStream *out;
  const guint8 *data;
  gsize len = 0, written = 0;
  gboolean ok;

  if (g->connection == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED,
		   "not connected");
      return FALSE;
    }
  out = g_io_stream_get_output_stream (G_IO_STREAM (g->connection));
  data = g_bytes_get_data (frame, &len);
  g_mutex_lock (&g->write_mutex);
  ok =
    g_output_stream_write_all (out, data, len, &written, g->cancellable,
			       error);
  g_mutex_unlock (&g->write_mutex);
  return ok;
}

static GBytes *
tuya_group_pack (TuyaSocketGroup * g, guint32 cmd, const guint8 * payload,
		 gsize len, GError ** error)
{
  const guint8 *sess = g->have_session_key ? g->session_key : NULL;
  gsize sess_len = g->have_session_key ? 16 : 0;
  guint32 seq = g->seqno++;
  return tuya_proto_pack (g->active_version, seq, cmd, payload, len,
			  g->real_local_key, 16, sess, sess_len, error);
}

static void
tuya_group_fanout_dps (TuyaSocketGroup * g, const gchar * dps_json)
{
  GList *l;
  g->last_dps_monotonic_us = g_get_monotonic_time ();
  for (l = g->members; l != NULL; l = l->next)
    {
      TuyaSocketMember *m = l->data;
      if (m->mode == TUYA_MODE_READ && m->on_dps)
	m->on_dps (m->dps_user_data, dps_json);
    }
}

static void
tuya_group_stop_timers (TuyaSocketGroup * g)
{
  if (g->heartbeat_source_id)
    {
      g_source_remove (g->heartbeat_source_id);
      g->heartbeat_source_id = 0;
    }
  if (g->stale_source_id)
    {
      g_source_remove (g->stale_source_id);
      g->stale_source_id = 0;
    }
  if (g->autod_timeout_source_id)
    {
      g_source_remove (g->autod_timeout_source_id);
      g->autod_timeout_source_id = 0;
    }
}

static void
tuya_group_close_connection (TuyaSocketGroup * g)
{
  tuya_group_stop_timers (g);
  if (g->cancellable)
    g_cancellable_cancel (g->cancellable);
  g_clear_object (&g->cancellable);
  if (g->connection)
    {
      g_io_stream_close (G_IO_STREAM (g->connection), NULL, NULL);
      g_clear_object (&g->connection);
    }
  if (g->rx_buf)
    g_byte_array_set_size (g->rx_buf, 0);
  g->have_session_key = FALSE;
  g->state = TUYA_CONN_IDLE;
}

static gboolean
heartbeat_cb (gpointer data)
{
  TuyaSocketGroup *g = data;
  gchar *json;
  GBytes *frame;
  GError *err = NULL;

  if (g->state != TUYA_CONN_READY || g->connection == NULL)
    return G_SOURCE_CONTINUE;

  json = tuya_proto_json_heartbeat (gw_id_for (g), g->cfg.device_id);
  frame = tuya_group_pack (g, TUYA_CMD_HEART_BEAT,
			   (const guint8 *) json, strlen (json), &err);
  g_free (json);
  if (frame == NULL)
    {
      LOGE ("group=%s heartbeat pack failed: %s", g->group_id, err->message);
      g_clear_error (&err);
      return G_SOURCE_CONTINUE;
    }
  if (!tuya_group_send_raw (g, frame, &err))
    {
      LOGE ("group=%s heartbeat send failed: %s", g->group_id, err->message);
      g_bytes_unref (frame);
      g_clear_error (&err);
      tuya_group_schedule_reconnect (g, "heartbeat send failed");
      return G_SOURCE_CONTINUE;
    }
  g_bytes_unref (frame);
  return G_SOURCE_CONTINUE;
}

static gboolean
stale_cb (gpointer data)
{
  TuyaSocketGroup *g = data;
  gint64 now;
  gint64 limit_us;

  if (g->state != TUYA_CONN_READY || g->cfg.stale_timeout_s == 0)
    return G_SOURCE_CONTINUE;

  now = g_get_monotonic_time ();
  limit_us = (gint64) g->cfg.stale_timeout_s * G_USEC_PER_SEC;
  if (g->last_dps_monotonic_us == 0)
    g->last_dps_monotonic_us = now;
  if (now - g->last_dps_monotonic_us >= limit_us)
    {
      LOGI ("group=%s stale-timeout %us — forcing status query",
	    g->group_id, g->cfg.stale_timeout_s);
      /* push last_dps forward so we don't spam every second */
      g->last_dps_monotonic_us = now;
      tuya_group_send_status_query (g);
    }
  return G_SOURCE_CONTINUE;
}

static void
tuya_group_on_ready (TuyaSocketGroup * g)
{
  g->state = TUYA_CONN_READY;
  g->reconnect_delay_ms = RECONNECT_MIN_MS;
  LOGI ("group=%s ready version=%s", g->group_id,
	tuya_proto_version_to_string (g->active_version));

  if (g->heartbeat_source_id == 0 && g->cfg.heartbeat_s > 0)
    g->heartbeat_source_id =
      g_timeout_add_seconds (g->cfg.heartbeat_s, heartbeat_cb, g);

  if (g->stale_source_id == 0 && g->cfg.stale_timeout_s > 0)
    g->stale_source_id = g_timeout_add_seconds (1, stale_cb, g);

  g->last_dps_monotonic_us = g_get_monotonic_time ();

  if (g->cfg.status_on_connect)
    tuya_group_send_status_query (g);
}

static void
tuya_group_send_status_query (TuyaSocketGroup * g)
{
  guint attempt;
  guint cmd;
  gboolean switched = FALSE;

  if (g->connection == NULL || g->state != TUYA_CONN_READY)
    return;

  cmd = g->status_cmd_learned ? g->status_cmd : TUYA_CMD_DP_QUERY;

  for (attempt = 0; attempt < STATUS_QUERY_RETRIES; attempt++)
    {
      gchar *json;
      GBytes *frame;
      GError *err = NULL;

      if (cmd == TUYA_CMD_DP_QUERY)
	json = tuya_proto_json_dp_query (gw_id_for (g), g->cfg.device_id,
					 g->cfg.device_id, cid_for (g));
      else
	json = tuya_proto_json_control_new_query (g->cfg.device_id,
						  g->cfg.device_id,
						  cid_for (g));

      LOGD ("group=%s status-query cmd=%u attempt=%u", g->group_id, cmd,
	    attempt);
      frame =
	tuya_group_pack (g, cmd, (const guint8 *) json, strlen (json), &err);
      g_free (json);
      if (frame == NULL)
	{
	  LOGE ("group=%s status pack failed: %s", g->group_id, err->message);
	  g_clear_error (&err);
	  return;
	}
      if (!tuya_group_send_raw (g, frame, &err))
	{
	  LOGE ("group=%s status send failed: %s", g->group_id, err->message);
	  g_bytes_unref (frame);
	  g_clear_error (&err);
	  tuya_group_schedule_reconnect (g, "status send failed");
	  return;
	}
      g_bytes_unref (frame);
      /* We cannot synchronously wait for reply (async design). Retries of cmd 10
         happen only when we observe error JSON in the read path; here we send once
         with the preferred cmd. Learning 10→13 happens in process_buffer. */
      return;
    }

  (void) switched;
}

/* Called when a decrypted JSON looks like DP_QUERY failure → try CONTROL_NEW once */
static void
tuya_group_try_status_fallback_13 (TuyaSocketGroup * g)
{
  gchar *json;
  GBytes *frame;
  GError *err = NULL;

  if (g->status_cmd_learned && g->status_cmd == TUYA_CMD_CONTROL_NEW)
    return;

  LOGI ("status-query group=%s switched 10→13", g->group_id);
  g->status_cmd = TUYA_CMD_CONTROL_NEW;
  g->status_cmd_learned = TRUE;

  json =
    tuya_proto_json_control_new_query (g->cfg.device_id, g->cfg.device_id,
				       cid_for (g));
  frame =
    tuya_group_pack (g, TUYA_CMD_CONTROL_NEW, (const guint8 *) json,
		     strlen (json), &err);
  g_free (json);
  if (frame == NULL)
    {
      LOGE ("group=%s CONTROL_NEW pack failed: %s", g->group_id,
	    err->message);
      g_clear_error (&err);
      return;
    }
  if (!tuya_group_send_raw (g, frame, &err))
    {
      LOGE ("group=%s CONTROL_NEW send failed: %s", g->group_id,
	    err->message);
      g_clear_error (&err);
    }
  g_bytes_unref (frame);
}

static gboolean
tuya_group_try_sess_34 (TuyaSocketGroup * g, GError ** error)
{
  GBytes *frame;
  GError *err = NULL;

  g->active_version = TUYA_PROTO_34;
  g->have_session_key = FALSE;
  memcpy (g->local_key, g->real_local_key, 16);
  if (!tuya_random_bytes (g->local_nonce, 16, error))
    return FALSE;

  /* During negotiation HMAC/AES use real local key */
  frame =
    tuya_proto_pack (TUYA_PROTO_34, g->seqno++, TUYA_CMD_SESS_KEY_NEG_START,
		     g->local_nonce, 16, g->real_local_key, 16, NULL, 0,
		     &err);
  if (frame == NULL)
    {
      g_propagate_error (error, err);
      return FALSE;
    }
  if (!tuya_group_send_raw (g, frame, &err))
    {
      g_bytes_unref (frame);
      g_propagate_error (error, err);
      return FALSE;
    }
  g_bytes_unref (frame);
  return TRUE;
}

static gboolean
autodetect_timeout_cb (gpointer data)
{
  TuyaSocketGroup *g = data;
  g->autod_timeout_source_id = 0;

  if (g->state != TUYA_CONN_AUTODETECT)
    return G_SOURCE_REMOVE;

  LOGI
    ("auto-detect group=%s step=timeout version_try=%s result=fail reason=timeout",
     g->group_id, tuya_proto_version_to_string (g->active_version));

  /* advance */
  if (g->cfg.protocol_version != TUYA_PROTO_AUTO)
    {
      LOGE ("group=%s forced protocol failed", g->group_id);
      tuya_group_schedule_reconnect (g, "forced protocol failed");
      return G_SOURCE_REMOVE;
    }

  if (g->auto_step == TUYA_AD_TRY_34)
    {
      g->auto_step = TUYA_AD_TRY_33;
      g->active_version = TUYA_PROTO_33;
      {
	gchar *json =
	  tuya_proto_json_heartbeat (gw_id_for (g), g->cfg.device_id);
	GBytes *frame;
	GError *err = NULL;
	LOGI ("auto-detect group=%s step=try-3.3 result=start", g->group_id);
	frame = tuya_group_pack (g, TUYA_CMD_HEART_BEAT,
				 (const guint8 *) json, strlen (json), &err);
	g_free (json);
	if (frame && tuya_group_send_raw (g, frame, &err))
	  {
	    g_bytes_unref (frame);
	    g->autod_timeout_source_id =
	      g_timeout_add (AUTO_DETECT_TIMEOUT_MS, autodetect_timeout_cb,
			     g);
	  }
	else
	  {
	    if (frame)
	      g_bytes_unref (frame);
	    g_clear_error (&err);
	    tuya_group_schedule_reconnect (g, "autodetect 3.3 send failed");
	  }
      }
    }
  else if (g->auto_step == TUYA_AD_TRY_33)
    {
      g->auto_step = TUYA_AD_TRY_32;
      g->active_version = TUYA_PROTO_32;
      LOGI ("auto-detect group=%s step=try-3.2 result=start", g->group_id);
      {
	gchar *json =
	  tuya_proto_json_heartbeat (gw_id_for (g), g->cfg.device_id);
	GBytes *frame;
	GError *err = NULL;
	frame = tuya_group_pack (g, TUYA_CMD_HEART_BEAT,
				 (const guint8 *) json, strlen (json), &err);
	g_free (json);
	if (frame && tuya_group_send_raw (g, frame, &err))
	  {
	    g_bytes_unref (frame);
	    g->autod_timeout_source_id =
	      g_timeout_add (AUTO_DETECT_TIMEOUT_MS, autodetect_timeout_cb,
			     g);
	  }
	else
	  {
	    if (frame)
	      g_bytes_unref (frame);
	    g_clear_error (&err);
	    g->auto_step = TUYA_AD_TRY_31;
	    g->active_version = TUYA_PROTO_31;
	    LOGI ("auto-detect group=%s step=try-3.1 result=start",
		  g->group_id);
	    json =
	      tuya_proto_json_heartbeat (gw_id_for (g), g->cfg.device_id);
	    frame =
	      tuya_group_pack (g, TUYA_CMD_HEART_BEAT, (const guint8 *) json,
			       strlen (json), &err);
	    g_free (json);
	    if (frame && tuya_group_send_raw (g, frame, &err))
	      {
		g_bytes_unref (frame);
		g->autod_timeout_source_id =
		  g_timeout_add (AUTO_DETECT_TIMEOUT_MS,
				 autodetect_timeout_cb, g);
	      }
	    else
	      {
		if (frame)
		  g_bytes_unref (frame);
		g_clear_error (&err);
		LOGE ("group=%s auto-detect exhausted", g->group_id);
		tuya_group_schedule_reconnect (g, "auto-detect failed");
	      }
	  }
      }
    }
  else
    {
      LOGE ("group=%s auto-detect exhausted", g->group_id);
      tuya_group_schedule_reconnect (g, "auto-detect failed");
    }
  return G_SOURCE_REMOVE;
}

static void
tuya_group_autodetect_start (TuyaSocketGroup * g)
{
  GError *err = NULL;

  g->state = TUYA_CONN_AUTODETECT;
  g->have_session_key = FALSE;

  if (g->cfg.protocol_version == TUYA_PROTO_35)
    {
      LOGI
	("auto-detect group=%s step=try-3.5 result=fail reason=not-implemented",
	 g->group_id);
      LOGE ("group=%s protocol 3.5 not fully implemented", g->group_id);
      tuya_group_schedule_reconnect (g, "3.5 not implemented");
      return;
    }

  if (g->cfg.protocol_version == TUYA_PROTO_34
      || g->cfg.protocol_version == TUYA_PROTO_AUTO)
    {
      g->auto_step = TUYA_AD_TRY_34;
      LOGI ("auto-detect group=%s step=try-3.4 result=start", g->group_id);
      if (!tuya_group_try_sess_34 (g, &err))
	{
	  LOGI ("auto-detect group=%s step=try-3.4 result=fail reason=%s",
		g->group_id, err ? err->message : "unknown");
	  g_clear_error (&err);
	  if (g->cfg.protocol_version == TUYA_PROTO_34)
	    {
	      tuya_group_schedule_reconnect (g, "3.4 negotiate send failed");
	      return;
	    }
	  /* fall through to 3.3 */
	  g->auto_step = TUYA_AD_TRY_33;
	  g->active_version = TUYA_PROTO_33;
	}
      else
	{
	  g->autod_timeout_source_id =
	    g_timeout_add (AUTO_DETECT_TIMEOUT_MS, autodetect_timeout_cb, g);
	  return;
	}
    }

  if (g->cfg.protocol_version == TUYA_PROTO_33
      || g->cfg.protocol_version == TUYA_PROTO_32
      || g->cfg.protocol_version == TUYA_PROTO_31
      || g->auto_step == TUYA_AD_TRY_33)
    {
      TuyaProtoVersion v = g->cfg.protocol_version;
      if (v == TUYA_PROTO_AUTO)
	v = TUYA_PROTO_33;
      g->active_version = v;
      g->auto_step = (v == TUYA_PROTO_33) ? TUYA_AD_TRY_33
	: (v == TUYA_PROTO_32) ? TUYA_AD_TRY_32 : TUYA_AD_TRY_31;
      LOGI ("auto-detect group=%s step=try-%s result=start%s",
	    g->group_id, tuya_proto_version_to_string (v),
	    g->cfg.protocol_version != TUYA_PROTO_AUTO ? " (forced)" : "");
      {
	gchar *json =
	  tuya_proto_json_heartbeat (gw_id_for (g), g->cfg.device_id);
	GBytes *frame = tuya_group_pack (g, TUYA_CMD_HEART_BEAT,
					 (const guint8 *) json, strlen (json),
					 &err);
	g_free (json);
	if (frame == NULL || !tuya_group_send_raw (g, frame, &err))
	  {
	    LOGE ("group=%s HB probe failed: %s", g->group_id,
		  err ? err->message : "unknown");
	    if (frame)
	      g_bytes_unref (frame);
	    g_clear_error (&err);
	    tuya_group_schedule_reconnect (g, "HB probe failed");
	    return;
	  }
	g_bytes_unref (frame);
	g->autod_timeout_source_id =
	  g_timeout_add (AUTO_DETECT_TIMEOUT_MS, autodetect_timeout_cb, g);
      }
    }
}

static void
tuya_group_handle_session_resp (TuyaSocketGroup * g, GBytes * payload)
{
  const guint8 *p;
  gsize len = 0;
  GBytes *dec;
  GError *err = NULL;
  guint8 hmac_out[32];
  guint hmac_len = 0;
  GBytes *frame;
  guint8 session_xor[16];
  GBytes *enc_sess;
  guint i;

  dec = tuya_aes_ecb_decrypt (g->real_local_key, 16,
			      g_bytes_get_data (payload, &len), len, TRUE,
			      &err);
  if (dec == NULL)
    {
      LOGI ("auto-detect group=%s step=try-3.4 result=fail reason=decrypt",
	    g->group_id);
      g_clear_error (&err);
      return;
    }
  p = g_bytes_get_data (dec, &len);
  if (len < 48)
    {
      LOGI ("auto-detect group=%s step=try-3.4 result=fail reason=short-resp",
	    g->group_id);
      g_bytes_unref (dec);
      return;
    }
  memcpy (g->remote_nonce, p, 16);
  {
    GHmac *hm = g_hmac_new (G_CHECKSUM_SHA256, g->real_local_key, 16);
    gsize dlen = 32;
    g_hmac_update (hm, g->local_nonce, 16);
    g_hmac_get_digest (hm, hmac_out, &dlen);
    g_hmac_unref (hm);
    hmac_len = (guint) dlen;
  }
  if (hmac_len != 32 || memcmp (hmac_out, p + 16, 32) != 0)
    {
      LOGI ("auto-detect group=%s step=try-3.4 result=fail reason=hmac-check",
	    g->group_id);
      g_bytes_unref (dec);
      return;
    }
  g_bytes_unref (dec);

  {
    GHmac *hm = g_hmac_new (G_CHECKSUM_SHA256, g->real_local_key, 16);
    gsize dlen = 32;
    g_hmac_update (hm, g->remote_nonce, 16);
    g_hmac_get_digest (hm, hmac_out, &dlen);
    g_hmac_unref (hm);
    hmac_len = (guint) dlen;
  }
  frame =
    tuya_proto_pack (TUYA_PROTO_34, g->seqno++, TUYA_CMD_SESS_KEY_NEG_FINISH,
		     hmac_out, 32, g->real_local_key, 16, NULL, 0, &err);
  if (frame == NULL || !tuya_group_send_raw (g, frame, &err))
    {
      LOGI
	("auto-detect group=%s step=try-3.4 result=fail reason=finish-send",
	 g->group_id);
      if (frame)
	g_bytes_unref (frame);
      g_clear_error (&err);
      return;
    }
  g_bytes_unref (frame);

  for (i = 0; i < 16; i++)
    session_xor[i] = (guint8) (g->local_nonce[i] ^ g->remote_nonce[i]);
  enc_sess =
    tuya_aes_ecb_encrypt (g->real_local_key, 16, session_xor, 16, FALSE,
			  &err);
  if (enc_sess == NULL || g_bytes_get_size (enc_sess) < 16)
    {
      LOGI
	("auto-detect group=%s step=try-3.4 result=fail reason=session-key",
	 g->group_id);
      if (enc_sess)
	g_bytes_unref (enc_sess);
      g_clear_error (&err);
      return;
    }
  memcpy (g->session_key, g_bytes_get_data (enc_sess, NULL), 16);
  g_bytes_unref (enc_sess);
  g->have_session_key = TRUE;
  g->active_version = TUYA_PROTO_34;

  if (g->autod_timeout_source_id)
    {
      g_source_remove (g->autod_timeout_source_id);
      g->autod_timeout_source_id = 0;
    }
  LOGI ("auto-detect group=%s step=try-3.4 result=ok", g->group_id);
  LOGI ("auto-detect group=%s selected=3.4", g->group_id);
  tuya_group_on_ready (g);
}

static void
tuya_group_process_frame (TuyaSocketGroup * g, TuyaFrame * fr)
{
  GBytes *plain = NULL;
  GError *err = NULL;
  const guint8 *text;
  gsize tlen = 0;
  gchar *dps;
  const guint8 *key;
  gsize key_len;

  LOGD ("group=%s rx cmd=%u seq=%u retcode=%u payload_len=%" G_GSIZE_FORMAT,
	g->group_id, fr->cmd, fr->seqno, fr->retcode,
	fr->payload ? g_bytes_get_size (fr->payload) : 0);

  if (fr->retcode != 0)
    LOGE ("group=%s device retcode=%u cmd=%u", g->group_id, fr->retcode,
	  fr->cmd);

  if (fr->payload == NULL || g_bytes_get_size (fr->payload) == 0)
    {
      LOGD ("group=%s ACK empty cmd=%u", g->group_id, fr->cmd);
      if (g->state == TUYA_CONN_AUTODETECT
	  && (fr->cmd == TUYA_CMD_HEART_BEAT || fr->cmd == TUYA_CMD_STATUS
	      || fr->cmd == TUYA_CMD_DP_QUERY || fr->cmd == TUYA_CMD_CONTROL))
	{
	  if (g->autod_timeout_source_id)
	    {
	      g_source_remove (g->autod_timeout_source_id);
	      g->autod_timeout_source_id = 0;
	    }
	  LOGI ("auto-detect group=%s step=try-%s result=ok reason=ack",
		g->group_id,
		tuya_proto_version_to_string (g->active_version));
	  LOGI ("auto-detect group=%s selected=%s", g->group_id,
		tuya_proto_version_to_string (g->active_version));
	  tuya_group_on_ready (g);
	}
      return;
    }

  if (g->state == TUYA_CONN_AUTODETECT
      && fr->cmd == TUYA_CMD_SESS_KEY_NEG_RESP)
    {
      tuya_group_handle_session_resp (g, fr->payload);
      return;
    }

  key = g->have_session_key ? g->session_key : g->real_local_key;
  key_len = 16;
  plain = tuya_proto_decrypt_payload (g->active_version, fr->cmd, fr->payload,
				      g->real_local_key, 16,
				      g->have_session_key ? g->
				      session_key : NULL,
				      g->have_session_key ? 16 : 0, &err);
  if (plain == NULL)
    {
      LOGE ("group=%s decrypt failed: %s", g->group_id,
	    err ? err->message : "unknown");
      g_clear_error (&err);
      return;
    }

  text = g_bytes_get_data (plain, &tlen);
  if (tlen > 0)
    {
      gchar *preview = g_strndup ((const gchar *) text, MIN (tlen, 256));
      LOGD ("group=%s rx plaintext=%s", g->group_id, preview);
      g_free (preview);
    }

  if (g->state == TUYA_CONN_AUTODETECT && tlen > 0)
    {
      if (g->autod_timeout_source_id)
	{
	  g_source_remove (g->autod_timeout_source_id);
	  g->autod_timeout_source_id = 0;
	}
      LOGI ("auto-detect group=%s step=try-%s result=ok reason=payload",
	    g->group_id, tuya_proto_version_to_string (g->active_version));
      LOGI ("auto-detect group=%s selected=%s",
	    g->group_id, tuya_proto_version_to_string (g->active_version));
      tuya_group_on_ready (g);
    }

  if (tlen == 0)
    {
      g_bytes_unref (plain);
      return;
    }

  if (tuya_proto_json_looks_like_error ((const gchar *) text))
    {
      LOGE ("group=%s device json error: %.*s", g->group_id,
	    (int) MIN (tlen, 120), (const gchar *) text);
      if (!g->status_cmd_learned || g->status_cmd == TUYA_CMD_DP_QUERY)
	tuya_group_try_status_fallback_13 (g);
      g_bytes_unref (plain);
      return;
    }

  dps = tuya_proto_extract_dps_json ((const gchar *) text, tlen, &err);
  if (dps == NULL)
    {
      g_clear_error (&err);
      g_bytes_unref (plain);
      return;
    }

  if (g->status_cmd_learned == FALSE && fr->cmd == TUYA_CMD_STATUS)
    {
      /* successful status path; keep cmd preference if any */
    }

  tuya_group_fanout_dps (g, dps);
  g_free (dps);
  g_bytes_unref (plain);
  (void) key;
  (void) key_len;
}

static void
tuya_group_process_buffer (TuyaSocketGroup * g)
{
  for (;;)
    {
      TuyaFrame fr;
      GError *err = NULL;
      gboolean expect_hmac = (g->active_version >= TUYA_PROTO_34);
      const guint8 *key =
	g->have_session_key ? g->session_key : g->real_local_key;

      memset (&fr, 0, sizeof (fr));
      if (!tuya_proto_try_unpack (g->rx_buf, g->active_version, key, 16,
				  expect_hmac, &fr, &err))
	{
	  if (err)
	    {
	      LOGE ("group=%s frame error: %s", g->group_id, err->message);
	      g_clear_error (&err);
	      continue;		/* try resync */
	    }
	  break;		/* need more data */
	}
      tuya_group_process_frame (g, &fr);
      tuya_frame_clear (&fr);
    }
}

static void
read_ready_cb (GObject * source, GAsyncResult * res, gpointer user_data)
{
  TuyaSocketGroup *g = user_data;
  GError *err = NULL;
  GBytes *bytes;
  GInputStream *in = G_INPUT_STREAM (source);
  const guint8 *data;
  gsize len = 0;

  bytes = g_input_stream_read_bytes_finish (in, res, &err);
  if (g->shutting_down)
    {
      if (bytes)
	g_bytes_unref (bytes);
      g_clear_error (&err);
      return;
    }
  if (bytes == NULL || g_bytes_get_size (bytes) == 0)
    {
      LOGE ("group=%s connection closed: %s", g->group_id,
	    err ? err->message : "EOF");
      g_clear_error (&err);
      if (bytes)
	g_bytes_unref (bytes);
      tuya_group_schedule_reconnect (g, "connection closed");
      return;
    }

  data = g_bytes_get_data (bytes, &len);
  g_byte_array_append (g->rx_buf, data, (guint) len);
  g_bytes_unref (bytes);
  tuya_group_process_buffer (g);

  if (g->connection != NULL && !g->shutting_down)
    {
      GInputStream *in2 =
	g_io_stream_get_input_stream (G_IO_STREAM (g->connection));
      g_input_stream_read_bytes_async (in2, 4096, G_PRIORITY_DEFAULT,
				       g->cancellable, read_ready_cb, g);
    }
}

static void
tuya_group_start_read_loop (TuyaSocketGroup * g)
{
  GInputStream *in;
  if (g->connection == NULL)
    return;
  in = g_io_stream_get_input_stream (G_IO_STREAM (g->connection));
  g_input_stream_read_bytes_async (in, 4096, G_PRIORITY_DEFAULT,
				   g->cancellable, read_ready_cb, g);
}

static void
connect_ready_cb (GObject * source, GAsyncResult * res, gpointer user_data)
{
  TuyaSocketGroup *g = user_data;
  GError *err = NULL;
  GSocketClient *client = G_SOCKET_CLIENT (source);

  g->connection = g_socket_client_connect_to_host_finish (client, res, &err);
  if (g->shutting_down)
    {
      g_clear_object (&g->connection);
      g_clear_error (&err);
      return;
    }
  if (g->connection == NULL)
    {
      LOGE ("group=%s connect failed: %s", g->group_id,
	    err ? err->message : "unknown");
      g_clear_error (&err);
      tuya_group_schedule_reconnect (g, "connect failed");
      return;
    }

  LOGI ("group=%s connected to %s:%u", g->group_id, g->cfg.host, g->cfg.port);
  g->cancellable = g_cancellable_new ();
  if (g->rx_buf == NULL)
    g->rx_buf = g_byte_array_new ();
  else
    g_byte_array_set_size (g->rx_buf, 0);

  tuya_group_start_read_loop (g);

  if (g->cfg.protocol_version != TUYA_PROTO_AUTO)
    LOGI ("protocol-version forced=%s",
	  tuya_proto_version_to_string (g->cfg.protocol_version));

  tuya_group_autodetect_start (g);
}

static void
tuya_group_try_connect (TuyaSocketGroup * g)
{
  GSocketClient *client;

  if (g->shutting_down || g->connection != NULL
      || g->state == TUYA_CONN_CONNECTING)
    return;

  g->state = TUYA_CONN_CONNECTING;
  client = g_socket_client_new ();
  g_socket_client_set_timeout (client, 10);
  LOGI ("group=%s connecting to %s:%u", g->group_id, g->cfg.host,
	g->cfg.port);
  g_socket_client_connect_to_host_async (client, g->cfg.host,
					 (guint16) g->cfg.port, NULL,
					 connect_ready_cb, g);
  g_object_unref (client);
}

static gboolean
reconnect_cb (gpointer data)
{
  TuyaSocketGroup *g = data;
  g->reconnect_source_id = 0;
  tuya_group_try_connect (g);
  return G_SOURCE_REMOVE;
}

static void
tuya_group_schedule_reconnect (TuyaSocketGroup * g, const gchar * why)
{
  if (g->shutting_down)
    return;

  LOGE ("group=%s reconnect scheduled (%s) in %u ms",
	g->group_id, why ? why : "?", g->reconnect_delay_ms);

  tuya_group_close_connection (g);
  g->state = TUYA_CONN_RECONNECT_WAIT;

  if (g->reconnect_source_id != 0)
    return;

  g->reconnect_source_id =
    g_timeout_add (g->reconnect_delay_ms, reconnect_cb, g);
  g->reconnect_delay_ms = MIN (g->reconnect_delay_ms * 2, RECONNECT_MAX_MS);
}

TuyaSocketMember *
tuya_socket_group_join (const TuyaSocketConfig * cfg,
			TuyaMode mode,
			TuyaSocketDpsFunc on_dps,
			gpointer dps_user_data, GError ** error)
{
  gchar *gid;
  TuyaSocketGroup *g;
  TuyaSocketMember *member;
  gboolean created = FALSE;

  if (cfg == NULL || cfg->host == NULL || cfg->device_id == NULL
      || cfg->local_key == NULL || strlen (cfg->local_key) != 16)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		   "tuya socket join requires host, device-id, 16-char local-key");
      return NULL;
    }

  gid = effective_group_id (cfg);

  g_mutex_lock (&tuya_groups_mutex);
  if (tuya_groups == NULL)
    tuya_groups =
      g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

  g = g_hash_table_lookup (tuya_groups, gid);
  if (g == NULL)
    {
      g = g_new0 (TuyaSocketGroup, 1);
      g->group_id = g_strdup (gid);
      tuya_group_copy_config (g, cfg);
      /* if caller passed NULL group_id, store ephemeral as group_id only */
      g_mutex_init (&g->write_mutex);
      g->reconnect_delay_ms = RECONNECT_MIN_MS;
      g->seqno = 1;
      g->status_cmd = TUYA_CMD_DP_QUERY;
      g_hash_table_insert (tuya_groups, g_strdup (gid), g);
      created = TRUE;
    }
  else if (!config_matches (g, cfg, error))
    {
      g_mutex_unlock (&tuya_groups_mutex);
      g_free (gid);
      return NULL;
    }
  g_mutex_unlock (&tuya_groups_mutex);
  g_free (gid);

  member = g_new0 (TuyaSocketMember, 1);
  member->group = g;
  member->mode = mode;
  member->on_dps = on_dps;
  member->dps_user_data = dps_user_data;
  g->members = g_list_append (g->members, member);
  g->refcount_members++;

  if (created)
    tuya_group_try_connect (g);

  return member;
}

void
tuya_socket_member_leave (TuyaSocketMember * member)
{
  TuyaSocketGroup *g;
  if (member == NULL)
    return;
  g = member->group;
  g->members = g_list_remove (g->members, member);
  g->refcount_members--;
  g_free (member);

  if (g->refcount_members == 0)
    {
      g->shutting_down = TRUE;
      if (g->reconnect_source_id)
	{
	  g_source_remove (g->reconnect_source_id);
	  g->reconnect_source_id = 0;
	}
      tuya_group_close_connection (g);
      g_mutex_lock (&tuya_groups_mutex);
      g_hash_table_remove (tuya_groups, g->group_id);
      g_mutex_unlock (&tuya_groups_mutex);
      tuya_socket_config_clear (&g->cfg);
      g_clear_pointer (&g->group_id, g_free);
      g_clear_pointer (&g->rx_buf, g_byte_array_unref);
      g_mutex_clear (&g->write_mutex);
      g_free (g);
    }
}

TuyaSocketGroup *
tuya_socket_member_get_group (TuyaSocketMember * member)
{
  return member ? member->group : NULL;
}

TuyaMode
tuya_socket_member_get_mode (TuyaSocketMember * member)
{
  return member ? member->mode : TUYA_MODE_READ;
}

gboolean
tuya_socket_group_is_connected (TuyaSocketGroup * group)
{
  return group && group->state == TUYA_CONN_READY
    && group->connection != NULL;
}

gboolean
tuya_socket_group_send_dps (TuyaSocketGroup * group,
			    const gchar * dps_json, GError ** error)
{
  gchar *json;
  GBytes *frame;
  gboolean ok;

  if (!tuya_socket_group_is_connected (group))
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED,
		   "tuya not ready");
      return FALSE;
    }
  json = tuya_proto_json_control (group->cfg.device_id, group->cfg.device_id,
				  cid_for (group), dps_json);
  frame = tuya_group_pack (group, TUYA_CMD_CONTROL,
			   (const guint8 *) json, strlen (json), error);
  g_free (json);
  if (frame == NULL)
    return FALSE;
  ok = tuya_group_send_raw (group, frame, error);
  g_bytes_unref (frame);
  return ok;
}

void
tuya_socket_group_send_dps_for_op (TuyaSocketGroup * group,
				   const gchar * dps_json,
				   guint64 op_id,
				   TuyaSocketWriteDoneFunc done,
				   gpointer user_data)
{
  GError *err = NULL;
  if (!tuya_socket_group_send_dps (group, dps_json, &err))
    {
      if (done)
	done (user_data, op_id, FALSE, err);
      g_clear_error (&err);
      return;
    }
  if (done)
    done (user_data, op_id, TRUE, NULL);
}
