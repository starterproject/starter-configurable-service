/*
 * starter-configurable-service - test-file-json.c
 *
 * file-transport + json-reader: read JSON file into a datapoint.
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
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <libxml/parser.h>
#include <libxml/tree.h>

#include <starter/configurable-service/datapoint.h>
#include <starter/configurable-service/reader.h>
#include <starter/configurable-service/transport.h>

#include "test-plugin-util.h"

static xmlDocPtr
parse_fragment (const gchar * xml)
{
  xmlDocPtr doc = xmlReadMemory (xml, (int) strlen (xml), "x.xml", NULL, 0);

  g_assert_nonnull (doc);
  return doc;
}

static STCSDatapoint *
lookup_one (const gchar * id, gpointer user_data)
{
  STCSDatapoint *dp = user_data;

  if (g_strcmp0 (id, stcs_datapoint_get_id (dp)) == 0)
    return dp;
  return NULL;
}

static void
test_file_json_read_into_datapoint (void)
{
  STCSTestPlugin file_plug = { 0 };
  STCSTestPlugin json_plug = { 0 };
  GError *error = NULL;
  gchar *tmpdir;
  gchar *payload;
  gchar *transport_xml;
  xmlDocPtr tdoc;
  xmlDocPtr rdoc;
  STCSTransport *transport;
  STCSReader *reader;
  STCSDatapoint *dp;
  gdouble v = -1.0;

  g_assert_true (stcs_test_plugin_open
		 (&file_plug,
		  "plugins/transport/file-transport/.libs/file-transport.so",
		  &error));
  g_assert_no_error (error);
  g_assert_true (stcs_test_plugin_open
		 (&json_plug,
		  "plugins/reader/json-reader/.libs/json-reader.so", &error));
  g_assert_no_error (error);

  tmpdir = g_dir_make_tmp ("stcs-test-XXXXXX", &error);
  g_assert_no_error (error);
  payload = g_build_filename (tmpdir, "peer-value.json", NULL);
  g_assert_true (g_file_set_contents
		 (payload, "{\"val\": 12.5}\n", -1, &error));
  g_assert_no_error (error);

  transport =
    STCS_TRANSPORT (stcs_test_plugin_create (&file_plug, &error));
  g_assert_no_error (error);
  reader = STCS_READER (stcs_test_plugin_create (&json_plug, &error));
  g_assert_no_error (error);
  dp = stcs_datapoint_new ("val");

  rdoc =
    parse_fragment ("<reader id=\"json\" plugin=\"json-reader\">"
		    "<map datapoint=\"val\" path=\"$.val\"/>" "</reader>");
  g_assert_true (stcs_reader_configure
		 (reader, xmlDocGetRootElement (rdoc), lookup_one, dp,
		  &error));
  g_assert_no_error (error);
  g_assert_true (stcs_reader_set_transport (reader, transport, &error));
  g_assert_no_error (error);

  transport_xml =
    g_strdup_printf ("<transport id=\"file-in\" plugin=\"file-transport\">"
		     "<path>%s</path>"
		     "<mode>read</mode>"
		     "<read-mode>stream</read-mode>"
		     "</transport>", payload);
  tdoc = parse_fragment (transport_xml);
  /* configure triggers initial fetch → data-ready → json parse → push */
  g_assert_true (stcs_transport_configure
		 (transport, xmlDocGetRootElement (tdoc), &error));
  g_assert_no_error (error);

  g_assert_true (stcs_datapoint_get_value (dp, &v));
  g_assert_cmpfloat (v, ==, 12.5);

  g_object_unref (dp);
  g_object_unref (reader);
  g_object_unref (transport);
  xmlFreeDoc (tdoc);
  xmlFreeDoc (rdoc);
  g_free (transport_xml);
  g_assert_cmpint (g_unlink (payload), ==, 0);
  g_assert_cmpint (g_rmdir (tmpdir), ==, 0);
  g_free (payload);
  g_free (tmpdir);
  stcs_test_plugin_close (&json_plug);
  stcs_test_plugin_close (&file_plug);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  xmlInitParser ();

  g_test_add_func ("/stcs/plugins/file-json-read",
		   test_file_json_read_into_datapoint);

  return g_test_run ();
}
