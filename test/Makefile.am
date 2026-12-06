#
# starter-configurable-service - test/Makefile.am
#
# Copyright (C) 2026 Christian Brunello <brncrs@gmail.com>
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

AM_CFLAGS = $(STCS_CFLAGS) -I$(top_srcdir)/include \
	-I$(top_srcdir)/include/starter/configurable-service \
	-I$(top_srcdir)/test \
	-DSTCS_TEST_BUILDDIR=\"$(abs_top_builddir)\"
AM_LDFLAGS = $(STCS_LIBS) $(top_builddir)/lib/libstarter-configurable-service.la

TESTS = test-cron test-datapoint test-text-conversions \
	test-file-json test-writer-retry test-config test-feedback
check_PROGRAMS = $(TESTS)

# Daemon internals (config / runlevel / plugin scan) live in src/.
SRC_CONFIG_OBJS = \
	$(top_builddir)/src/starter_configurable_service-config.o \
	$(top_builddir)/src/starter_configurable_service-internals.o \
	$(top_builddir)/src/starter_configurable_service-plugin-entry.o \
	$(top_builddir)/src/starter_configurable_service-runlevel.o \
	$(top_builddir)/src/starter_configurable_service-glib-compat.o \
	$(top_builddir)/src/starter_configurable_service-log.o

test_cron_SOURCES = test-cron.c
test_cron_CFLAGS = $(AM_CFLAGS)
test_cron_LDADD = $(AM_LDFLAGS)

test_datapoint_SOURCES = test-datapoint.c
test_datapoint_CFLAGS = $(AM_CFLAGS)
test_datapoint_LDADD = $(AM_LDFLAGS)

test_text_conversions_SOURCES = test-text-conversions.c
test_text_conversions_CFLAGS = $(AM_CFLAGS)
test_text_conversions_LDADD = $(AM_LDFLAGS)

test_file_json_SOURCES = test-file-json.c test-plugin-util.c test-plugin-util.h
test_file_json_CFLAGS = $(AM_CFLAGS)
test_file_json_LDADD = $(AM_LDFLAGS) $(GLIB_LIBS)
# Ensure plugins exist before running this test binary.
test_file_json_DEPENDENCIES = \
	$(top_builddir)/lib/libstarter-configurable-service.la \
	$(top_builddir)/plugins/transport/file-transport/file-transport.la \
	$(top_builddir)/plugins/reader/json-reader/json-reader.la

test_writer_retry_SOURCES = test-writer-retry.c
test_writer_retry_CFLAGS = $(AM_CFLAGS)
test_writer_retry_LDADD = $(AM_LDFLAGS)

test_config_SOURCES = test-config.c
test_config_CFLAGS = $(AM_CFLAGS) -I$(top_srcdir)/src
test_config_LDADD = $(SRC_CONFIG_OBJS) $(AM_LDFLAGS)
test_config_DEPENDENCIES = $(SRC_CONFIG_OBJS) \
	$(top_builddir)/plugins/transport/file-transport/file-transport.la \
	$(top_builddir)/plugins/reader/json-reader/json-reader.la \
	$(top_builddir)/plugins/writer/json-writer/json-writer.la

test_feedback_SOURCES = test-feedback.c
test_feedback_CFLAGS = $(AM_CFLAGS) -I$(top_srcdir)/src
test_feedback_LDADD = $(SRC_CONFIG_OBJS) $(AM_LDFLAGS)
test_feedback_DEPENDENCIES = $(SRC_CONFIG_OBJS) \
	$(top_builddir)/plugins/transport/file-transport/file-transport.la

$(SRC_CONFIG_OBJS):
	$(MAKE) -C $(top_builddir)/src

$(top_builddir)/plugins/transport/file-transport/file-transport.la \
$(top_builddir)/plugins/reader/json-reader/json-reader.la \
$(top_builddir)/plugins/writer/json-writer/json-writer.la:
	$(MAKE) -C $(top_builddir)/plugins
