/*
 * starter-configurable-service - test-text-conversions.c
 *
 * Unit tests for text-to-value / value-to-text (map + date).
 *
 * Copyright (C) 2026 Christian Brunello <brncrs@gmail.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include <string.h>
#include <glib.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <starter/configurable-service/text-to-value.h>
#include <starter/configurable-service/value-to-text.h>

static xmlDocPtr
parse_fragment (const gchar * xml)
{
  xmlDocPtr doc;

  doc = xmlReadMemory (xml, (int) strlen (xml), "fragment.xml", NULL, 0);
  g_assert_nonnull (doc);
  g_assert_nonnull (xmlDocGetRootElement (doc));
  return doc;
}

static void
test_map_text_to_value (void)
{
  const gchar *xml =
    "<text-to-value type=\"map\">"
    "<item text=\"on\" value=\"1\"/>"
    "<item text=\"off\" value=\"0\"/>"
    "<default value=\"-1\"/>" "</text-to-value>";
  xmlDocPtr doc;
  STCSTextToValue *conv;
  GError *error = NULL;
  gdouble v = 99.0;

  doc = parse_fragment (xml);
  conv = stcs_text_to_value_new_from_node (xmlDocGetRootElement (doc),
					   &error);
  g_assert_no_error (error);
  g_assert_nonnull (conv);

  g_assert_true (stcs_text_to_value_apply (conv, "ON", &v, &error));
  g_assert_no_error (error);
  g_assert_cmpfloat (v, ==, 1.0);

  g_assert_true (stcs_text_to_value_apply (conv, " Off ", &v, &error));
  g_assert_no_error (error);
  g_assert_cmpfloat (v, ==, 0.0);

  g_assert_true (stcs_text_to_value_apply (conv, "maybe", &v, &error));
  g_assert_no_error (error);
  g_assert_cmpfloat (v, ==, -1.0);

  stcs_text_to_value_free (conv);
  xmlFreeDoc (doc);
}

static void
test_map_text_to_value_no_default (void)
{
  const gchar *xml =
    "<text-to-value type=\"map\">"
    "<item text=\"yes\" value=\"1\"/>" "</text-to-value>";
  xmlDocPtr doc;
  STCSTextToValue *conv;
  GError *error = NULL;
  gdouble v = 0.0;

  doc = parse_fragment (xml);
  conv = stcs_text_to_value_new_from_node (xmlDocGetRootElement (doc),
					   &error);
  g_assert_no_error (error);
  g_assert_nonnull (conv);

  g_test_expect_message ("map-text-to-value", G_LOG_LEVEL_WARNING,
			 "*no match for text*`no'*");
  g_test_expect_message ("text-to-value", G_LOG_LEVEL_WARNING,
			 "*apply type=`map' failed*");
  g_assert_false (stcs_text_to_value_apply (conv, "no", &v, &error));
  g_test_assert_expected_messages ();
  g_assert_nonnull (error);
  g_clear_error (&error);

  stcs_text_to_value_free (conv);
  xmlFreeDoc (doc);
}

static void
test_map_value_to_text (void)
{
  const gchar *xml =
    "<value-to-text type=\"map\">"
    "<item value=\"1\" text=\"ON\"/>"
    "<item value=\"0\" text=\"OFF\"/>"
    "<default text=\"UNKNOWN\"/>" "</value-to-text>";
  xmlDocPtr doc;
  STCSValueToText *conv;
  GError *error = NULL;
  gchar *text = NULL;

  doc = parse_fragment (xml);
  conv =
    stcs_value_to_text_new_from_node (xmlDocGetRootElement (doc), &error);
  g_assert_no_error (error);
  g_assert_nonnull (conv);

  g_assert_true (stcs_value_to_text_apply (conv, 1.0, &text, &error));
  g_assert_no_error (error);
  g_assert_cmpstr (text, ==, "ON");
  g_free (text);

  g_assert_true (stcs_value_to_text_apply (conv, 0.0, &text, &error));
  g_assert_no_error (error);
  g_assert_cmpstr (text, ==, "OFF");
  g_free (text);

  g_assert_true (stcs_value_to_text_apply (conv, 2.0, &text, &error));
  g_assert_no_error (error);
  g_assert_cmpstr (text, ==, "UNKNOWN");
  g_free (text);

  stcs_value_to_text_free (conv);
  xmlFreeDoc (doc);
}

static void
test_date_text_to_value_unix (void)
{
  const gchar *xml =
    "<text-to-value type=\"date\">"
    "<format>iso8601</format>"
    "<timezone>UTC</timezone>"
    "<value>unix</value>" "</text-to-value>";
  xmlDocPtr doc;
  STCSTextToValue *conv;
  GError *error = NULL;
  gdouble v = 0.0;

  doc = parse_fragment (xml);
  conv = stcs_text_to_value_new_from_node (xmlDocGetRootElement (doc),
					   &error);
  g_assert_no_error (error);
  g_assert_nonnull (conv);

  /* 2020-01-01T00:00:00Z */
  g_assert_true (stcs_text_to_value_apply
		 (conv, "2020-01-01T00:00:00Z", &v, &error));
  g_assert_no_error (error);
  g_assert_cmpfloat (v, ==, 1577836800.0);

  stcs_text_to_value_free (conv);
  xmlFreeDoc (doc);
}

static void
test_date_value_to_text_unix (void)
{
  const gchar *xml =
    "<value-to-text type=\"date\">"
    "<format>iso8601</format>"
    "<timezone>UTC</timezone>"
    "<value>unix</value>" "</value-to-text>";
  xmlDocPtr doc;
  STCSValueToText *conv;
  GError *error = NULL;
  gchar *text = NULL;

  doc = parse_fragment (xml);
  conv =
    stcs_value_to_text_new_from_node (xmlDocGetRootElement (doc), &error);
  g_assert_no_error (error);
  g_assert_nonnull (conv);

  g_assert_true (stcs_value_to_text_apply
		 (conv, 1577836800.0, &text, &error));
  g_assert_no_error (error);
  g_assert_nonnull (text);
  /* GLib ISO-8601 may use +00:00 or Z; accept either for midnight UTC. */
  g_assert_true (g_str_has_prefix (text, "2020-01-01T00:00:00"));
  g_free (text);

  stcs_value_to_text_free (conv);
  xmlFreeDoc (doc);
}

static void
test_date_day_minutes (void)
{
  const gchar *xml =
    "<text-to-value type=\"date\">"
    "<format>iso8601</format>"
    "<timezone>UTC</timezone>"
    "<local-timezone>UTC</local-timezone>"
    "<value>day-minutes</value>" "</text-to-value>";
  xmlDocPtr doc;
  STCSTextToValue *conv;
  GError *error = NULL;
  gdouble v = -1.0;

  doc = parse_fragment (xml);
  conv = stcs_text_to_value_new_from_node (xmlDocGetRootElement (doc),
					   &error);
  g_assert_no_error (error);
  g_assert_nonnull (conv);

  g_assert_true (stcs_text_to_value_apply
		 (conv, "2020-01-01T01:30:00Z", &v, &error));
  g_assert_no_error (error);
  g_assert_cmpfloat (v, ==, 90.0);

  stcs_text_to_value_free (conv);
  xmlFreeDoc (doc);
}

static void
test_unknown_type (void)
{
  const gchar *xml = "<text-to-value type=\"nope\"/>";
  xmlDocPtr doc;
  STCSTextToValue *conv;
  GError *error = NULL;

  doc = parse_fragment (xml);
  g_test_expect_message ("text-to-value", G_LOG_LEVEL_WARNING,
			 "*unknown type `nope'*");
  conv = stcs_text_to_value_new_from_node (xmlDocGetRootElement (doc),
					   &error);
  g_test_assert_expected_messages ();
  g_assert_null (conv);
  g_assert_nonnull (error);
  g_clear_error (&error);
  xmlFreeDoc (doc);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  xmlInitParser ();

  g_test_add_func ("/stcs/text/map-text-to-value", test_map_text_to_value);
  g_test_add_func ("/stcs/text/map-text-to-value-no-default",
		   test_map_text_to_value_no_default);
  g_test_add_func ("/stcs/text/map-value-to-text", test_map_value_to_text);
  g_test_add_func ("/stcs/text/date-text-to-value-unix",
		   test_date_text_to_value_unix);
  g_test_add_func ("/stcs/text/date-value-to-text-unix",
		   test_date_value_to_text_unix);
  g_test_add_func ("/stcs/text/date-day-minutes", test_date_day_minutes);
  g_test_add_func ("/stcs/text/unknown-type", test_unknown_type);

  return g_test_run ();
}
