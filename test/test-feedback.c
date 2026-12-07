/*
 * starter-configurable-service - test-feedback.c
 *
 * Feedback bind: startup align, MANUAL_OVERRIDE, settle-delay.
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
#include <unistd.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <starter/output.h>
#include <starter/defs.h>
#include <starter/configurable-service/datapoint.h>

#include "internals.h"

#ifndef STCS_TEST_BUILDDIR
#error STCS_TEST_BUILDDIR must be defined
#endif

typedef struct
{
  STCSContext ctx;
  gchar *tmpdir;
  gchar *config_path;
} FeedbackFixture;

static gchar *suite_plugin_dir;
static gchar *suite_tmpdir;
static GHashTable *suite_plugins;

static void
symlink_plugin (const gchar * plugin_dir, const gchar * rel_so,
		const gchar * name)
{
  gchar *src = g_build_filename (STCS_TEST_BUILDDIR, rel_so, NULL);
  gchar *dst = g_build_filename (plugin_dir, name, NULL);

  g_assert_true (g_file_test (src, G_FILE_TEST_EXISTS));
  (void) g_unlink (dst);
  g_assert_cmpint (symlink (src, dst), ==, 0);
  g_free (src);
  g_free (dst);
}

static void
suite_plugins_init (void)
{
  STCSContext tmp;
  GError *error = NULL;

  if (suite_plugins != NULL)
    return;

  suite_tmpdir = g_dir_make_tmp ("stcs-fb-plug-XXXXXX", &error);
  g_assert_no_error (error);
  suite_plugin_dir = g_build_filename (suite_tmpdir, "plugins", NULL);
  g_assert_cmpint (g_mkdir (suite_plugin_dir, 0700), ==, 0);

  /* No plugins required for feedback-only configs, but scan keeps parity. */
  symlink_plugin (suite_plugin_dir,
		  "plugins/transport/file-transport/.libs/file-transport.so",
		  "file-transport.so");

  stcs_internals_context_initialize (&tmp);
  stcs_internals_runlevel_initialize (&tmp);
  tmp.options.plugin_dir = g_strdup (suite_plugin_dir);
  g_assert_true (stcs_internals_scan_plugins (&tmp, &error));
  g_assert_no_error (error);

  suite_plugins = tmp.plugins;
  tmp.plugins =
    g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_object_unref);
  stcs_internals_context_finalize (&tmp);
}

static void
wire_to_runlevel_2 (FeedbackFixture * f, const gchar * xml)
{
  GError *error = NULL;

  g_assert_true (g_file_set_contents (f->config_path, xml, -1, &error));
  g_assert_no_error (error);

  g_assert_true (stcs_internals_config_parse
		 (&f->ctx, f->config_path, &error));
  g_assert_no_error (error);

  /* Skip scan+parse runlevels; enter binding wire only. */
  f->ctx.runlevel.current = 1;
  g_assert_cmpint (stcs_internals_runlevel_up (&f->ctx, &error), ==, 0);
  g_assert_no_error (error);
  g_assert_cmpint (f->ctx.runlevel.current, ==, 2);
}

static void
fixture_setup (FeedbackFixture * f, gconstpointer unused)
{
  GError *error = NULL;

  (void) unused;
  memset (f, 0, sizeof (*f));
  suite_plugins_init ();

  stcs_internals_context_initialize (&f->ctx);
  stcs_internals_runlevel_initialize (&f->ctx);
  g_hash_table_unref (f->ctx.plugins);
  f->ctx.plugins = g_hash_table_ref (suite_plugins);
  f->ctx.options.plugin_dir = g_strdup (suite_plugin_dir);

  f->tmpdir = g_dir_make_tmp ("stcs-fb-XXXXXX", &error);
  g_assert_no_error (error);
  f->config_path = g_build_filename (f->tmpdir, "service.xml", NULL);
}

static void
fixture_teardown (FeedbackFixture * f, gconstpointer unused)
{
  (void) unused;
  while (f->ctx.runlevel.current >= 0)
    {
      GError *error = NULL;

      stcs_internals_runlevel_down (&f->ctx, &error);
      g_clear_error (&error);
    }
  stcs_internals_context_finalize (&f->ctx);
  if (f->config_path)
    g_unlink (f->config_path);
  if (f->tmpdir)
    g_rmdir (f->tmpdir);
  g_free (f->config_path);
  g_free (f->tmpdir);
}

static const gchar *FEEDBACK_XML =
  "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
  "<stcs version=\"1\">\n"
  "  <global>\n"
  "    <service-name>TEST:Fb</service-name>\n"
  "    <service-version>0.0.1</service-version>\n"
  "  </global>\n"
  "  <datapoints><datapoint id=\"fb\"/></datapoints>\n"
  "  <outputs>\n"
  "    <output name=\"OUT\" description=\"cmd\" unit=\"null\"\n"
  "            min=\"0\" max=\"100\" step=\"0.01\" val=\"10\">\n"
  "      <override-timeout>80ms</override-timeout>\n"
  "    </output>\n"
  "  </outputs>\n"
  "  <bindings>\n"
  "    <bind datapoint=\"fb\" output=\"OUT\" role=\"feedback\"\n"
  "          settle-delay=\"60ms\"/>\n" "  </bindings>\n" "</stcs>\n";

static void
push_feedback (FeedbackFixture * f, gdouble value)
{
  STCSDatapoint *dp;
  STCSOutputRuntime *rt;
  GError *error = NULL;

  dp = g_hash_table_lookup (f->ctx.datapoints, "fb");
  rt = stcs_context_lookup_output_runtime (&f->ctx, "OUT");
  g_assert_nonnull (dp);
  g_assert_nonnull (rt);

  stcs_output_runtime_sync_begin (rt);
  g_assert_true (stcs_datapoint_push (dp, value, &error));
  g_assert_no_error (error);
  stcs_output_runtime_sync_end (rt);
}

static void
test_feedback_startup_align (FeedbackFixture * f, gconstpointer unused)
{
  STOutput *out;
  STCSOutputRuntime *rt;

  (void) unused;
  wire_to_runlevel_2 (f, FEEDBACK_XML);
  /* runlevel 2 < 3 → startup align, no MANUAL_OVERRIDE */
  g_assert_cmpint (f->ctx.runlevel.current, ==, 2);

  out = g_ptr_array_index (f->ctx.outputs, 0);
  g_assert_cmpfloat (st_output_get_val (out), ==, 10.0);

  push_feedback (f, 42.0);
  g_assert_cmpfloat (st_output_get_val (out), ==, 42.0);
  g_assert_cmpuint (st_output_get_flags (out) & ST_IO_FLAG_MANUAL_OVERRIDE,
		    ==, 0);

  rt = stcs_context_lookup_output_runtime (&f->ctx, "OUT");
  g_assert_cmpuint (rt->settle_delay_ms, ==, 60);
}

static void
test_feedback_manual_override (FeedbackFixture * f, gconstpointer unused)
{
  STOutput *out;

  (void) unused;
  wire_to_runlevel_2 (f, FEEDBACK_XML);
  /* Pretend STServer is up so mismatch → MANUAL_OVERRIDE. */
  f->ctx.runlevel.current = 3;

  out = g_ptr_array_index (f->ctx.outputs, 0);
  push_feedback (f, 55.0);

  g_assert_cmpfloat (st_output_get_val (out), ==, 55.0);
  g_assert_cmpuint (st_output_get_flags (out) & ST_IO_FLAG_MANUAL_OVERRIDE,
		    ==, ST_IO_FLAG_MANUAL_OVERRIDE);
}

static void
test_feedback_settle_then_override (FeedbackFixture * f, gconstpointer unused)
{
  STOutput *out;
  STCSOutputRuntime *rt;

  (void) unused;
  wire_to_runlevel_2 (f, FEEDBACK_XML);
  f->ctx.runlevel.current = 3;

  out = g_ptr_array_index (f->ctx.outputs, 0);
  rt = stcs_context_lookup_output_runtime (&f->ctx, "OUT");

  /* Simulate command write: pending + settle window. */
  stcs_output_runtime_note_write_pending (rt);
  stcs_output_runtime_note_write_ack (rt, TRUE);	/* idle, settle still armed */

  push_feedback (f, 70.0);
  /* During settle: mismatch ignored — val stays 10, no override. */
  g_assert_cmpfloat (st_output_get_val (out), ==, 10.0);
  g_assert_cmpuint (st_output_get_flags (out) & ST_IO_FLAG_MANUAL_OVERRIDE,
		    ==, 0);

  g_usleep (70 * 1000);		/* past settle-delay 60ms */

  /* New value (datapoint already holds 70 from the ignored push). */
  push_feedback (f, 71.0);
  g_assert_cmpfloat (st_output_get_val (out), ==, 71.0);
  g_assert_cmpuint (st_output_get_flags (out) & ST_IO_FLAG_MANUAL_OVERRIDE,
		    ==, ST_IO_FLAG_MANUAL_OVERRIDE);
}

static void
test_feedback_write_fail_reconciles (FeedbackFixture * f,
				     gconstpointer unused)
{
  STOutput *out;
  STCSOutputRuntime *rt;

  (void) unused;
  wire_to_runlevel_2 (f, FEEDBACK_XML);
  f->ctx.runlevel.current = 3;

  out = g_ptr_array_index (f->ctx.outputs, 0);
  rt = stcs_context_lookup_output_runtime (&f->ctx, "OUT");

  /* Command in flight; device reports a different value (ignored). */
  stcs_output_runtime_note_write_pending (rt);
  push_feedback (f, 0.0);
  g_assert_cmpfloat (st_output_get_val (out), ==, 10.0);

  /* Transport failed: align to last feedback without MANUAL_OVERRIDE. */
  stcs_output_runtime_clear_settle_timer (rt);
  rt->feedback_ignore_until_us = 0;
  stcs_output_runtime_note_write_ack (rt, FALSE);
  stcs_output_runtime_reconcile_feedback (rt);

  g_assert_cmpfloat (st_output_get_val (out), ==, 0.0);
  g_assert_cmpuint (st_output_get_flags (out) & ST_IO_FLAG_MANUAL_OVERRIDE,
		    ==, 0);
  g_assert_cmpint (rt->write_state, ==, STCS_OUTPUT_WRITE_IDLE);
}

static void
test_feedback_override_timeout_clears (FeedbackFixture * f,
				       gconstpointer unused)
{
  STOutput *out;
  gint64 deadline;

  (void) unused;
  wire_to_runlevel_2 (f, FEEDBACK_XML);
  f->ctx.runlevel.current = 3;

  out = g_ptr_array_index (f->ctx.outputs, 0);
  push_feedback (f, 33.0);
  g_assert_cmpuint (st_output_get_flags (out) & ST_IO_FLAG_MANUAL_OVERRIDE,
		    ==, ST_IO_FLAG_MANUAL_OVERRIDE);

  deadline = g_get_monotonic_time () + 500 * 1000;
  while ((st_output_get_flags (out) & ST_IO_FLAG_MANUAL_OVERRIDE) != 0
	 && g_get_monotonic_time () < deadline)
    {
      g_main_context_iteration (NULL, FALSE);
      g_usleep (5 * 1000);
    }

  g_assert_cmpuint (st_output_get_flags (out) & ST_IO_FLAG_MANUAL_OVERRIDE,
		    ==, 0);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_log_set_always_fatal (G_LOG_LEVEL_ERROR);

  g_test_add ("/stcs/feedback/startup-align", FeedbackFixture, NULL,
	      fixture_setup, test_feedback_startup_align, fixture_teardown);
  g_test_add ("/stcs/feedback/manual-override", FeedbackFixture, NULL,
	      fixture_setup, test_feedback_manual_override, fixture_teardown);
  g_test_add ("/stcs/feedback/settle-then-override", FeedbackFixture, NULL,
	      fixture_setup, test_feedback_settle_then_override,
	      fixture_teardown);
  g_test_add ("/stcs/feedback/write-fail-reconciles", FeedbackFixture, NULL,
	      fixture_setup, test_feedback_write_fail_reconciles,
	      fixture_teardown);
  g_test_add ("/stcs/feedback/override-timeout-clears", FeedbackFixture, NULL,
	      fixture_setup, test_feedback_override_timeout_clears,
	      fixture_teardown);

  return g_test_run ();
}
