/*
 * starter-configurable-service - test-plugin-util.h
 *
 * Shared helpers to dlopen in-tree plugins from the build tree.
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

#ifndef STCS_TEST_PLUGIN_UTIL_H
#define STCS_TEST_PLUGIN_UTIL_H

#include <glib.h>
#include <gmodule.h>
#include <starter/configurable-service/plugin.h>

G_BEGIN_DECLS

typedef struct
{
  GModule *module;
  STCSPluginCreateFunc create;
} STCSTestPlugin;

/*
 * Load @relpath under STCS_TEST_BUILDDIR (e.g.
 * "plugins/transport/file-transport/.libs/file-transport.so").
 * On failure returns FALSE and sets @error.
 */
gboolean stcs_test_plugin_open (STCSTestPlugin * out,
				const gchar * relpath, GError ** error);

GObject *stcs_test_plugin_create (STCSTestPlugin * plugin, GError ** error);

void stcs_test_plugin_close (STCSTestPlugin * plugin);

G_END_DECLS
#endif /* STCS_TEST_PLUGIN_UTIL_H */
