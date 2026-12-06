/*
 * starter-configurable-service - test-cron.c
 *
 * Unit tests for STCSCron parse / next-fire helpers.
 *
 * Copyright (C) 2026 Christian Brunello <brncrs@gmail.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include <glib.h>
#include <starter/configurable-service/cron.h>

static void
test_cron_parse_star (void)
{
  STCSCron *cron;
  GError *error = NULL;

  cron = stcs_cron_new ();
  g_assert_nonnull (cron);
  g_assert_false (stcs_cron_is_parsed (cron));

  g_assert_true (stcs_cron_parse (cron, "0 * * * * *", &error));
  g_assert_no_error (error);
  g_assert_true (stcs_cron_is_parsed (cron));
  g_assert_cmpstr (stcs_cron_get_expression (cron), ==, "0 * * * * *");

  g_object_unref (cron);
}

static void
test_cron_parse_lists_ranges_steps (void)
{
  STCSCron *cron;
  GError *error = NULL;

  cron = stcs_cron_new ();

  g_assert_true (stcs_cron_parse
		 (cron, "0,500 0-5/2 */15 8-18 1,15 * 1-5", &error));
  g_assert_no_error (error);
  g_assert_true (stcs_cron_is_parsed (cron));

  g_object_unref (cron);
}

static void
test_cron_parse_optional_dow (void)
{
  STCSCron *cron;
  GError *error = NULL;

  cron = stcs_cron_new ();

  /* Six fields: DOW defaults to *. */
  g_assert_true (stcs_cron_parse (cron, "0 0 0 * * *", &error));
  g_assert_no_error (error);

  /* Seven fields with Sunday as 0 and 7. */
  g_assert_true (stcs_cron_parse (cron, "0 0 0 * * * 0,7", &error));
  g_assert_no_error (error);

  g_object_unref (cron);
}

static void
test_cron_parse_fail_leaves_previous (void)
{
  STCSCron *cron;
  GError *error = NULL;

  cron = stcs_cron_new ();

  g_assert_true (stcs_cron_parse (cron, "0 */2 * * * *", &error));
  g_assert_no_error (error);
  g_assert_cmpstr (stcs_cron_get_expression (cron), ==, "0 */2 * * * *");

  g_assert_false (stcs_cron_parse (cron, "not-a-cron", &error));
  g_assert_nonnull (error);
  g_clear_error (&error);

  g_assert_true (stcs_cron_is_parsed (cron));
  g_assert_cmpstr (stcs_cron_get_expression (cron), ==, "0 */2 * * * *");

  g_assert_false (stcs_cron_parse (cron, "0 0 0 25 1 *", &error));	/* hour 25 */
  g_assert_nonnull (error);
  g_clear_error (&error);
  g_assert_cmpstr (stcs_cron_get_expression (cron), ==, "0 */2 * * * *");

  g_object_unref (cron);
}

static void
test_cron_parse_reject_empty (void)
{
  STCSCron *cron;
  GError *error = NULL;

  cron = stcs_cron_new ();

  g_assert_false (stcs_cron_parse (cron, "", &error));
  g_assert_nonnull (error);
  g_clear_error (&error);

  g_assert_false (stcs_cron_parse (cron, "   ", &error));
  g_assert_nonnull (error);
  g_clear_error (&error);

  g_assert_false (stcs_cron_is_parsed (cron));
  g_object_unref (cron);
}

static void
test_cron_ms_until_next (void)
{
  STCSCron *cron;
  GError *error = NULL;
  gint64 delay;

  cron = stcs_cron_new ();

  g_assert_cmpint (stcs_cron_ms_until_next (cron), ==, -1);

  /* Every 2 seconds at ms=0 — next fire is in (0, 2000] ms. */
  g_assert_true (stcs_cron_parse (cron, "0 */2 * * * *", &error));
  g_assert_no_error (error);

  delay = stcs_cron_ms_until_next (cron);
  g_assert_cmpint (delay, >, 0);
  g_assert_cmpint (delay, <=, 2000);

  g_object_unref (cron);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/stcs/cron/parse-star", test_cron_parse_star);
  g_test_add_func ("/stcs/cron/parse-lists-ranges-steps",
		   test_cron_parse_lists_ranges_steps);
  g_test_add_func ("/stcs/cron/parse-optional-dow",
		   test_cron_parse_optional_dow);
  g_test_add_func ("/stcs/cron/parse-fail-leaves-previous",
		   test_cron_parse_fail_leaves_previous);
  g_test_add_func ("/stcs/cron/parse-reject-empty",
		   test_cron_parse_reject_empty);
  g_test_add_func ("/stcs/cron/ms-until-next", test_cron_ms_until_next);

  return g_test_run ();
}
