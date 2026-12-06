/*
 * starter-configurable-service - test-plugin-util.c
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

#include "test-plugin-util.h"

#include <string.h>
#include <gio/gio.h>

#ifndef STCS_TEST_BUILDDIR
#error STCS_TEST_BUILDDIR must be defined (abs_top_builddir)
#endif

gboolean
stcs_test_plugin_open (STCSTestPlugin * out, const gchar * relpath,
			GError ** error)
{
  gchar *path;
  GModule *module;
  gpointer sym;

  g_return_val_if_fail (out != NULL, FALSE);
  g_return_val_if_fail (relpath != NULL, FALSE);

  memset (out, 0, sizeof (*out));

  path = g_build_filename (STCS_TEST_BUILDDIR, relpath, NULL);
  module = g_module_open (path, G_MODULE_BIND_LAZY);
  if (module == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
		   "g_module_open(%s): %s", path, g_module_error ());
      g_free (path);
      return FALSE;
    }
  g_free (path);

  if (!g_module_symbol (module, "stcs_plugin_create", &sym) || sym == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
		   "missing stcs_plugin_create in %s: %s", relpath,
		   g_module_error ());
      g_module_close (module);
      return FALSE;
    }

  out->module = module;
  out->create = (STCSPluginCreateFunc) sym;
  return TRUE;
}

GObject *
stcs_test_plugin_create (STCSTestPlugin * plugin, GError ** error)
{
  GObject *obj;

  g_return_val_if_fail (plugin != NULL, NULL);
  g_return_val_if_fail (plugin->create != NULL, NULL);

  obj = plugin->create ();
  if (obj == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
		   "stcs_plugin_create returned NULL");
      return NULL;
    }

  return obj;
}

void
stcs_test_plugin_close (STCSTestPlugin * plugin)
{
  if (plugin == NULL)
    return;

  if (plugin->module != NULL)
    {
      g_module_close (plugin->module);
      plugin->module = NULL;
    }
  plugin->create = NULL;
}
