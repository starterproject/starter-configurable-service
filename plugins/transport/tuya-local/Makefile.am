#
# starter-configurable-service - tuya-local transports
#
# Copyright (C) 2026 Christian Brunello <brncrs@gmail.com>
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.

plugindir = $(libdir)/starter/configurable-service/plugins
plugin_LTLIBRARIES = tuya-direct.la tuya-gateway.la

tuya_common_sources = \
	tuya-aes.c \
	tuya-aes.h \
	tuya-proto.c \
	tuya-proto.h \
	tuya-socket.c \
	tuya-socket.h \
	tuya-local-common.c \
	tuya-local-common.h

tuya_direct_la_SOURCES = tuya-direct.c $(tuya_common_sources)
tuya_gateway_la_SOURCES = tuya-gateway.c $(tuya_common_sources)

tuya_cppflags = \
	$(AM_CPPFLAGS) $(STCS_CFLAGS) $(JSON_GLIB_CFLAGS) \
	-I$(top_srcdir)/include \
	-I$(top_srcdir)/include/starter/configurable-service \
	-I$(srcdir)

tuya_libadd = \
	$(top_builddir)/lib/libstarter-configurable-service.la \
	$(STCS_LIBS) \
	$(JSON_GLIB_LIBS)

tuya_direct_la_CPPFLAGS = $(tuya_cppflags)
tuya_gateway_la_CPPFLAGS = $(tuya_cppflags)

tuya_direct_la_LIBADD = $(tuya_libadd)
tuya_gateway_la_LIBADD = $(tuya_libadd)

tuya_direct_la_LDFLAGS = -module -avoid-version -no-undefined
tuya_gateway_la_LDFLAGS = -module -avoid-version -no-undefined
