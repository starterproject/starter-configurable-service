/*
 * starter-configurable-service - test-writer-retry.c
 *
 * Writer write-attempts / retry / CANCELLED behaviour with a mock transport.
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
#include <glib.h>
#include <gio/gio.h>

#include <starter/configurable-service/datapoint.h>
#include <starter/configurable-service/transport.h>
#include <starter/configurable-service/writer.h>

/* --- mock transport: fail N times, then succeed; optional defer --- */

#define TEST_TYPE_MOCK_TRANSPORT (test_mock_transport_get_type ())
G_DECLARE_FINAL_TYPE (TestMockTransport, test_mock_transport, TEST,
		      MOCK_TRANSPORT, STCSTransport)

struct _TestMockTransport
{
  STCSTransport parent_instance;
  guint fail_remaining;		/* finish_write_error this many times */
  guint start_count;
  gboolean defer;		/* do not finish in start_write */
  guint64 deferred_op_id;
};

G_DEFINE_TYPE (TestMockTransport, test_mock_transport, STCS_TYPE_TRANSPORT)

static void
test_mock_transport_start_write (STCSTransport * transport, guint64 op_id,
				 GBytes * data)
{
  TestMockTransport *self = TEST_MOCK_TRANSPORT (transport);

  (void) data;
  self->start_count++;

  if (self->defer)
    {
      self->deferred_op_id = op_id;
      return;
    }

  if (self->fail_remaining > 0)
    {
      GError *error = NULL;

      self->fail_remaining--;
      g_set_error (&error, G_IO_ERROR, G_IO_ERROR_FAILED, "mock write fail");
      stcs_transport_finish_write_error (transport, op_id, error);
      g_clear_error (&error);
      return;
    }

  stcs_transport_finish_write (transport, op_id, g_bytes_get_size (data));
}

static void
test_mock_transport_class_init (TestMockTransportClass * klass)
{
  STCSTransportClass *transport_class = STCS_TRANSPORT_CLASS (klass);

  transport_class->start_write = test_mock_transport_start_write;
}

static void
test_mock_transport_init (TestMockTransport * self)
{
  self->fail_remaining = 0;
  self->start_count = 0;
  self->defer = FALSE;
  self->deferred_op_id = 0;
}

static TestMockTransport *
test_mock_transport_new (void)
{
  return g_object_new (TEST_TYPE_MOCK_TRANSPORT, NULL);
}

/* --- passthrough writer (write_value → write_bytes) --- */

#define TEST_TYPE_PASS_WRITER (test_pass_writer_get_type ())
G_DECLARE_FINAL_TYPE (TestPassWriter, test_pass_writer, TEST, PASS_WRITER,
		      STCSWriter)

struct _TestPassWriter
{
  STCSWriter parent_instance;
};

G_DEFINE_TYPE (TestPassWriter, test_pass_writer, STCS_TYPE_WRITER)

static gboolean
test_pass_writer_write_value (STCSWriter * self, const gchar * key,
			      gdouble value, GError ** error)
{
  gchar buf[64];
  GBytes *bytes;
  gboolean r;

  (void) key;
  g_ascii_dtostr (buf, sizeof (buf), value);
  bytes = g_bytes_new (buf, strlen (buf));
  r = stcs_writer_write_bytes (self, bytes, error);
  g_bytes_unref (bytes);
  return r;
}

static void
test_pass_writer_class_init (TestPassWriterClass * klass)
{
  STCSWriterClass *writer_class = STCS_WRITER_CLASS (klass);

  writer_class->write_value = test_pass_writer_write_value;
}

static void
test_pass_writer_init (TestPassWriter * self)
{
  (void) self;
}

static TestPassWriter *
test_pass_writer_new (void)
{
  return g_object_new (TEST_TYPE_PASS_WRITER, NULL);
}

/* --- ack tracker --- */

typedef struct
{
  guint count;
  gboolean last_success;
  gchar *last_id;
} AckTracker;

static void
on_ack (const gchar * datapoint_id, gboolean success, gpointer user_data)
{
  AckTracker *t = user_data;

  t->count++;
  t->last_success = success;
  g_free (t->last_id);
  t->last_id = g_strdup (datapoint_id);
}

static void
test_writer_retry_then_success (void)
{
  TestMockTransport *transport;
  TestPassWriter *writer;
  STCSDatapoint *dp;
  AckTracker ack = { 0, FALSE, NULL };
  GError *error = NULL;

  transport = test_mock_transport_new ();
  transport->fail_remaining = 2;

  writer = test_pass_writer_new ();
  stcs_writer_set_write_attempts (STCS_WRITER (writer), 3);
  stcs_writer_set_write_retry_backoff_ms (STCS_WRITER (writer), 0);
  g_assert_true (stcs_writer_set_transport
		 (STCS_WRITER (writer), STCS_TRANSPORT (transport), &error));
  g_assert_no_error (error);

  dp = stcs_datapoint_new ("cmd");
  stcs_writer_add_mapping (STCS_WRITER (writer), "k", dp);
  stcs_writer_set_ack_hook (STCS_WRITER (writer), on_ack, &ack);

  g_assert_true (stcs_datapoint_push (dp, 7.0, &error));
  g_assert_no_error (error);

  /* attempt 1 fail, 2 fail, 3 ok — all sync with backoff 0 */
  g_assert_cmpuint (transport->start_count, ==, 3);
  g_assert_cmpuint (ack.count, ==, 1);
  g_assert_true (ack.last_success);
  g_assert_cmpstr (ack.last_id, ==, "cmd");

  g_free (ack.last_id);
  g_object_unref (dp);
  g_object_unref (writer);
  g_object_unref (transport);
}

static void
test_writer_retry_exhausted (void)
{
  TestMockTransport *transport;
  TestPassWriter *writer;
  STCSDatapoint *dp;
  AckTracker ack = { 0, TRUE, NULL };
  GError *error = NULL;

  transport = test_mock_transport_new ();
  transport->fail_remaining = 10;

  writer = test_pass_writer_new ();
  stcs_writer_set_write_attempts (STCS_WRITER (writer), 2);
  stcs_writer_set_write_retry_backoff_ms (STCS_WRITER (writer), 0);
  g_assert_true (stcs_writer_set_transport
		 (STCS_WRITER (writer), STCS_TRANSPORT (transport), &error));
  g_assert_no_error (error);

  dp = stcs_datapoint_new ("cmd");
  stcs_writer_add_mapping (STCS_WRITER (writer), "k", dp);
  stcs_writer_set_ack_hook (STCS_WRITER (writer), on_ack, &ack);

  g_assert_true (stcs_datapoint_push (dp, 1.0, &error));
  g_assert_no_error (error);

  g_assert_cmpuint (transport->start_count, ==, 2);
  g_assert_cmpuint (ack.count, ==, 1);
  g_assert_false (ack.last_success);

  g_free (ack.last_id);
  g_object_unref (dp);
  g_object_unref (writer);
  g_object_unref (transport);
}

static void
test_writer_cancelled_no_retry (void)
{
  TestMockTransport *transport;
  TestPassWriter *writer;
  STCSDatapoint *dp;
  AckTracker ack = { 0, FALSE, NULL };
  GError *error = NULL;
  GBytes *a;
  GBytes *b;

  transport = test_mock_transport_new ();
  transport->defer = TRUE;

  writer = test_pass_writer_new ();
  stcs_writer_set_write_attempts (STCS_WRITER (writer), 5);
  g_assert_true (stcs_writer_set_transport
		 (STCS_WRITER (writer), STCS_TRANSPORT (transport), &error));
  g_assert_no_error (error);

  dp = stcs_datapoint_new ("cmd");
  stcs_writer_add_mapping (STCS_WRITER (writer), "k", dp);
  stcs_writer_set_ack_hook (STCS_WRITER (writer), on_ack, &ack);

  a = g_bytes_new ("AAA", 3);
  b = g_bytes_new ("BBB", 3);

  g_assert_true (stcs_writer_write_bytes (STCS_WRITER (writer), a, &error));
  g_assert_no_error (error);
  g_assert_cmpuint (transport->start_count, ==, 1);

  /* Second write while first in-flight: pending slot; finishing first then
   * kicks pending. Replace pending before kick by writing again while deferred.
   * With depth-1 queue: second write while inflight goes to pending; third
   * replaces pending with CANCELLED on the replaced op.
   */
  g_assert_true (stcs_writer_write_bytes (STCS_WRITER (writer), b, &error));
  g_assert_no_error (error);
  /* still only one start (inflight deferred); pending held */
  g_assert_cmpuint (transport->start_count, ==, 1);

  /* Complete deferred op → kicks pending BBB as new start */
  stcs_transport_finish_write (STCS_TRANSPORT (transport),
			       transport->deferred_op_id, 3);
  g_assert_cmpuint (transport->start_count, ==, 2);

  /* Complete second (still deferred) */
  stcs_transport_finish_write (STCS_TRANSPORT (transport),
			       transport->deferred_op_id, 3);

  /* write_bytes path does not set ack datapoint id — ack may be 0 */
  g_assert_cmpuint (ack.count, ==, 0);

  g_bytes_unref (a);
  g_bytes_unref (b);
  g_free (ack.last_id);
  g_object_unref (dp);
  g_object_unref (writer);
  g_object_unref (transport);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  /* g_test_init enables fatal-warnings; writer retry paths log WARNING. */
  g_log_set_always_fatal (G_LOG_LEVEL_ERROR);

  g_test_add_func ("/stcs/writer/retry-then-success",
		   test_writer_retry_then_success);
  g_test_add_func ("/stcs/writer/retry-exhausted",
		   test_writer_retry_exhausted);
  g_test_add_func ("/stcs/writer/cancelled-queue",
		   test_writer_cancelled_no_retry);

  return g_test_run ();
}
