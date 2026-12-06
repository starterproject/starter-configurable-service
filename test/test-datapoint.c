/*
 * starter-configurable-service - test-datapoint.c
 *
 * Unit tests for STCSDatapoint push / transform pipeline.
 *
 * Copyright (C) 2026 Christian Brunello <brncrs@gmail.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include <glib.h>
#include <gio/gio.h>
#include <starter/configurable-service/datapoint.h>
#include <starter/configurable-service/transform.h>

/* --- mock transform: out = in * factor --- */

#define TEST_TYPE_SCALE_TRANSFORM (test_scale_transform_get_type ())
G_DECLARE_FINAL_TYPE (TestScaleTransform, test_scale_transform, TEST,
		      SCALE_TRANSFORM, STCSTransform)

struct _TestScaleTransform
{
  STCSTransform parent_instance;
  gdouble factor;
};

G_DEFINE_TYPE (TestScaleTransform, test_scale_transform, STCS_TYPE_TRANSFORM)

static gboolean
test_scale_transform_process (STCSTransform * self, gdouble in, gdouble * out,
			      GError ** error)
{
  TestScaleTransform *scale = TEST_SCALE_TRANSFORM (self);

  (void) error;
  *out = in * scale->factor;
  return TRUE;
}

static void
test_scale_transform_class_init (TestScaleTransformClass * klass)
{
  STCSTransformClass *transform_class = STCS_TRANSFORM_CLASS (klass);

  transform_class->process = test_scale_transform_process;
}

static void
test_scale_transform_init (TestScaleTransform * self)
{
  self->factor = 1.0;
}

static TestScaleTransform *
test_scale_transform_new (gdouble factor)
{
  TestScaleTransform *self;

  self = g_object_new (TEST_TYPE_SCALE_TRANSFORM, NULL);
  self->factor = factor;
  return self;
}

/* --- failing transform --- */

#define TEST_TYPE_FAIL_TRANSFORM (test_fail_transform_get_type ())
G_DECLARE_FINAL_TYPE (TestFailTransform, test_fail_transform, TEST,
		      FAIL_TRANSFORM, STCSTransform)

struct _TestFailTransform
{
  STCSTransform parent_instance;
};

G_DEFINE_TYPE (TestFailTransform, test_fail_transform, STCS_TYPE_TRANSFORM)

static gboolean
test_fail_transform_process (STCSTransform * self, gdouble in, gdouble * out,
			     GError ** error)
{
  (void) self;
  (void) in;
  (void) out;
  g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "mock transform fail");
  return FALSE;
}

static void
test_fail_transform_class_init (TestFailTransformClass * klass)
{
  STCSTransformClass *transform_class = STCS_TRANSFORM_CLASS (klass);

  transform_class->process = test_fail_transform_process;
}

static void
test_fail_transform_init (TestFailTransform * self)
{
  (void) self;
}

/* --- signal helper --- */

typedef struct
{
  guint count;
  gdouble last;
} EmitTracker;

static void
on_value_changed (STCSDatapoint * dp, gdouble value, gpointer user_data)
{
  EmitTracker *t = user_data;

  (void) dp;
  t->count++;
  t->last = value;
}

static void
test_datapoint_basic (void)
{
  STCSDatapoint *dp;
  EmitTracker tracker = { 0, 0.0 };
  gdouble v = -1.0;
  GError *error = NULL;

  dp = stcs_datapoint_new ("probe");
  g_assert_nonnull (dp);
  g_assert_cmpstr (stcs_datapoint_get_id (dp), ==, "probe");
  g_assert_false (stcs_datapoint_get_value (dp, &v));

  g_signal_connect (dp, "value-changed", G_CALLBACK (on_value_changed),
		    &tracker);

  g_assert_true (stcs_datapoint_push (dp, 42.5, &error));
  g_assert_no_error (error);
  g_assert_cmpuint (tracker.count, ==, 1);
  g_assert_cmpfloat (tracker.last, ==, 42.5);
  g_assert_true (stcs_datapoint_get_value (dp, &v));
  g_assert_cmpfloat (v, ==, 42.5);

  /* Unchanged → no emit. */
  g_assert_true (stcs_datapoint_push (dp, 42.5, &error));
  g_assert_no_error (error);
  g_assert_cmpuint (tracker.count, ==, 1);

  g_assert_true (stcs_datapoint_push (dp, 43.0, &error));
  g_assert_no_error (error);
  g_assert_cmpuint (tracker.count, ==, 2);
  g_assert_cmpfloat (tracker.last, ==, 43.0);

  g_object_unref (dp);
}

static void
test_datapoint_transform_pipeline (void)
{
  STCSDatapoint *dp;
  TestScaleTransform *t1;
  TestScaleTransform *t2;
  EmitTracker tracker = { 0, 0.0 };
  gdouble v = 0.0;
  GError *error = NULL;

  dp = stcs_datapoint_new ("scaled");
  t1 = test_scale_transform_new (2.0);
  t2 = test_scale_transform_new (10.0);
  stcs_datapoint_add_transform (dp, STCS_TRANSFORM (t1));
  stcs_datapoint_add_transform (dp, STCS_TRANSFORM (t2));
  g_object_unref (t1);
  g_object_unref (t2);

  g_signal_connect (dp, "value-changed", G_CALLBACK (on_value_changed),
		    &tracker);

  g_assert_true (stcs_datapoint_push (dp, 3.0, &error));
  g_assert_no_error (error);
  g_assert_cmpuint (tracker.count, ==, 1);
  g_assert_cmpfloat (tracker.last, ==, 60.0);	/* 3 * 2 * 10 */
  g_assert_true (stcs_datapoint_get_value (dp, &v));
  g_assert_cmpfloat (v, ==, 60.0);

  g_object_unref (dp);
}

static void
test_datapoint_transform_fail (void)
{
  STCSDatapoint *dp;
  TestFailTransform *fail;
  EmitTracker tracker = { 0, 0.0 };
  gdouble v = 0.0;
  GError *error = NULL;

  dp = stcs_datapoint_new ("broken");
  fail = g_object_new (TEST_TYPE_FAIL_TRANSFORM, NULL);
  stcs_datapoint_add_transform (dp, STCS_TRANSFORM (fail));
  g_object_unref (fail);

  g_signal_connect (dp, "value-changed", G_CALLBACK (on_value_changed),
		    &tracker);

  g_test_expect_message ("datapoint", G_LOG_LEVEL_WARNING,
			 "*transform[0] failed*");
  g_assert_false (stcs_datapoint_push (dp, 1.0, &error));
  g_test_assert_expected_messages ();
  g_assert_nonnull (error);
  g_clear_error (&error);
  g_assert_cmpuint (tracker.count, ==, 0);
  g_assert_false (stcs_datapoint_get_value (dp, &v));

  g_object_unref (dp);
}

static void
test_datapoint_reject_empty_id (void)
{
  if (g_test_subprocess ())
    {
      /* g_return_val_if_fail → critical; make it fatal so the trap fails. */
      g_log_set_always_fatal (G_LOG_LEVEL_ERROR | G_LOG_LEVEL_CRITICAL);
      (void) stcs_datapoint_new ("");
      return;
    }

  g_test_trap_subprocess (NULL, 0, 0);
  g_test_trap_assert_failed ();
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/stcs/datapoint/basic", test_datapoint_basic);
  g_test_add_func ("/stcs/datapoint/transform-pipeline",
		   test_datapoint_transform_pipeline);
  g_test_add_func ("/stcs/datapoint/transform-fail",
		   test_datapoint_transform_fail);
  g_test_add_func ("/stcs/datapoint/reject-empty-id",
		   test_datapoint_reject_empty_id);

  return g_test_run ();
}
