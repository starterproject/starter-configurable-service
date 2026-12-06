/*
 * starter-configurable-service - test-config.c
 *
 * Unit tests for stcs_internals_config_parse (XML + plugin wiring).
 *
 * Plugins stay loaded for the whole process: unloading/reloading a module
 * re-runs G_DEFINE_TYPE and aborts.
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

#include "internals.h"

#ifndef STCS_TEST_BUILDDIR
#error STCS_TEST_BUILDDIR must be defined
#endif

typedef struct
{
  STCSContext ctx;
  gchar *tmpdir;
  gchar *payload;
  gchar *config_path;
} ConfigFixture;

/* Process-wide plugin dir + table (modules stay open). */
static gchar *suite_plugin_dir;
static gchar *suite_tmpdir;
static GHashTable *suite_plugins;

static void
symlink_plugin (const gchar * plugin_dir, const gchar * rel_so,
		const gchar * name)
{
  gchar *src;
  gchar *dst;

  src = g_build_filename (STCS_TEST_BUILDDIR, rel_so, NULL);
  dst = g_build_filename (plugin_dir, name, NULL);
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

  suite_tmpdir = g_dir_make_tmp ("stcs-cfg-plug-XXXXXX", &error);
  g_assert_no_error (error);
  suite_plugin_dir = g_build_filename (suite_tmpdir, "plugins", NULL);
  g_assert_cmpint (g_mkdir (suite_plugin_dir, 0700), ==, 0);

  symlink_plugin (suite_plugin_dir,
		  "plugins/transport/file-transport/.libs/file-transport.so",
		  "file-transport.so");
  symlink_plugin (suite_plugin_dir,
		  "plugins/reader/json-reader/.libs/json-reader.so",
		  "json-reader.so");
  symlink_plugin (suite_plugin_dir,
		  "plugins/writer/json-writer/.libs/json-writer.so",
		  "json-writer.so");

  stcs_internals_context_initialize (&tmp);
  stcs_internals_runlevel_initialize (&tmp);
  tmp.options.plugin_dir = g_strdup (suite_plugin_dir);
  g_assert_true (stcs_internals_scan_plugins (&tmp, &error));
  g_assert_no_error (error);

  /* Steal the plugins table so modules survive finalize. */
  suite_plugins = tmp.plugins;
  tmp.plugins = g_hash_table_new_full (g_str_hash, g_str_equal, g_free,
				       g_object_unref);
  stcs_internals_context_finalize (&tmp);
}

static void
fixture_setup (ConfigFixture * f, gconstpointer unused)
{
  GError *error = NULL;

  (void) unused;
  memset (f, 0, sizeof (*f));
  suite_plugins_init ();

  stcs_internals_context_initialize (&f->ctx);
  stcs_internals_runlevel_initialize (&f->ctx);

  /* Replace empty plugins table with a ref to the suite table. */
  g_hash_table_unref (f->ctx.plugins);
  f->ctx.plugins = g_hash_table_ref (suite_plugins);
  f->ctx.options.plugin_dir = g_strdup (suite_plugin_dir);

  f->tmpdir = g_dir_make_tmp ("stcs-cfg-XXXXXX", &error);
  g_assert_no_error (error);
  f->payload = g_build_filename (f->tmpdir, "peer-value.json", NULL);
  g_assert_true (g_file_set_contents
		 (f->payload, "{\"val\": 1}\n", -1, &error));
  g_assert_no_error (error);
}

static void
fixture_teardown (ConfigFixture * f, gconstpointer unused)
{
  (void) unused;
  stcs_internals_context_finalize (&f->ctx);

  if (f->config_path)
    g_unlink (f->config_path);
  if (f->payload)
    g_unlink (f->payload);
  if (f->tmpdir)
    g_rmdir (f->tmpdir);

  g_free (f->config_path);
  g_free (f->payload);
  g_free (f->tmpdir);
}

static gchar *
write_config (ConfigFixture * f, const gchar * body)
{
  GError *error = NULL;
  gchar *path = g_build_filename (f->tmpdir, "service.xml", NULL);

  g_assert_true (g_file_set_contents (path, body, -1, &error));
  g_assert_no_error (error);
  g_free (f->config_path);
  f->config_path = path;
  return path;
}

static void
test_config_parse_minimal_peer (ConfigFixture * f, gconstpointer unused)
{
  GError *error = NULL;
  gchar *xml;

  (void) unused;
  xml = g_strdup_printf
    ("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
     "<stcs version=\"1\">\n"
     "  <global>\n"
     "    <service-name>TEST:Peer</service-name>\n"
     "    <service-version>0.0.1</service-version>\n"
     "  </global>\n"
     "  <transports>\n"
     "    <transport id=\"file-in\" plugin=\"file-transport\">\n"
     "      <path>%s</path>\n"
     "      <mode>read</mode>\n"
     "      <read-mode>stream</read-mode>\n"
     "    </transport>\n"
     "  </transports>\n"
     "  <datapoints>\n"
     "    <datapoint id=\"val\"/>\n"
     "  </datapoints>\n"
     "  <readers>\n"
     "    <reader id=\"json\" plugin=\"json-reader\" transport=\"file-in\">\n"
     "      <map datapoint=\"val\" path=\"$.val\"/>\n"
     "    </reader>\n"
     "  </readers>\n"
     "  <inputs>\n"
     "    <input name=\"ITEST:probe\" description=\"probe\"\n"
     "           unit=\"null\" min=\"0\" max=\"100\" step=\"0.01\" val=\"0\"/>\n"
     "  </inputs>\n"
     "  <bindings>\n"
     "    <bind datapoint=\"val\" input=\"ITEST:probe\"/>\n"
     "  </bindings>\n"
     "</stcs>\n", f->payload);

  write_config (f, xml);
  g_free (xml);

  g_assert_true (stcs_internals_config_parse
		 (&f->ctx, f->config_path, &error));
  g_assert_no_error (error);

  g_assert_cmpstr (f->ctx.options.service_name, ==, "TEST:Peer");
  g_assert_cmpuint (g_hash_table_size (f->ctx.transports), ==, 1);
  g_assert_cmpuint (g_hash_table_size (f->ctx.datapoints), ==, 1);
  g_assert_cmpuint (g_hash_table_size (f->ctx.readers), ==, 1);
  g_assert_cmpuint (f->ctx.inputs->len, ==, 1);
  g_assert_cmpuint (f->ctx.bindings->len, ==, 1);
}

static void
test_config_reject_shared_transport (ConfigFixture * f, gconstpointer unused)
{
  GError *error = NULL;
  gchar *xml;

  (void) unused;
  xml = g_strdup_printf
    ("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
     "<stcs version=\"1\">\n"
     "  <global>\n"
     "    <service-name>TEST:Bad</service-name>\n"
     "    <service-version>0.0.1</service-version>\n"
     "  </global>\n"
     "  <transports>\n"
     "    <transport id=\"shared\" plugin=\"file-transport\">\n"
     "      <path>%s</path>\n"
     "      <mode>read</mode>\n"
     "      <read-mode>stream</read-mode>\n"
     "    </transport>\n"
     "  </transports>\n"
     "  <datapoints><datapoint id=\"v\"/></datapoints>\n"
     "  <readers>\n"
     "    <reader id=\"r\" plugin=\"json-reader\" transport=\"shared\">\n"
     "      <map datapoint=\"v\" path=\"$.val\"/>\n"
     "    </reader>\n"
     "  </readers>\n"
     "  <writers>\n"
     "    <writer id=\"w\" plugin=\"json-writer\" transport=\"shared\">\n"
     "      <map datapoint=\"v\" path=\"$.val\"/>\n"
     "    </writer>\n"
     "  </writers>\n"
     "</stcs>\n", f->payload);

  write_config (f, xml);
  g_free (xml);

  g_assert_false (stcs_internals_config_parse
		  (&f->ctx, f->config_path, &error));
  g_assert_nonnull (error);
  g_assert_true (strstr (error->message, "already bound") != NULL
		 || strstr (error->message, "only one") != NULL);
  g_clear_error (&error);
}

static void
test_config_reject_feedback_without_output (ConfigFixture * f,
					    gconstpointer unused)
{
  GError *error = NULL;
  const gchar *xml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<stcs version=\"1\">\n"
    "  <global>\n"
    "    <service-name>TEST:Fb</service-name>\n"
    "    <service-version>0.0.1</service-version>\n"
    "  </global>\n"
    "  <datapoints><datapoint id=\"v\"/></datapoints>\n"
    "  <inputs>\n"
    "    <input name=\"X\" description=\"x\" unit=\"null\"\n"
    "           min=\"0\" max=\"1\" step=\"1\" val=\"0\"/>\n"
    "  </inputs>\n"
    "  <bindings>\n"
    "    <bind datapoint=\"v\" input=\"X\" role=\"feedback\"/>\n"
    "  </bindings>\n"
    "</stcs>\n";

  (void) unused;
  write_config (f, xml);

  g_assert_false (stcs_internals_config_parse
		  (&f->ctx, f->config_path, &error));
  g_assert_nonnull (error);
  g_assert_true (strstr (error->message, "role=feedback requires output=")
		 != NULL);
  g_clear_error (&error);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_log_set_always_fatal (G_LOG_LEVEL_ERROR);

  g_test_add ("/stcs/config/parse-minimal-peer", ConfigFixture, NULL,
	      fixture_setup, test_config_parse_minimal_peer, fixture_teardown);
  g_test_add ("/stcs/config/reject-shared-transport", ConfigFixture, NULL,
	      fixture_setup, test_config_reject_shared_transport,
	      fixture_teardown);
  g_test_add ("/stcs/config/reject-feedback-without-output", ConfigFixture,
	      NULL, fixture_setup, test_config_reject_feedback_without_output,
	      fixture_teardown);

  return g_test_run ();
}
