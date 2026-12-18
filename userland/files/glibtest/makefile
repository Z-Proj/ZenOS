APP = glibtest

SYS := $(abspath ../../sysroot)/usr

CPPFLAGS = -I$(SYS)/include/glib-2.0 -I$(SYS)/lib/glib-2.0/include
LDLIBS = --start-group -lgio-2.0 -lgobject-2.0 -lgmodule-2.0 -lglib-2.0 \
	$(if $(wildcard $(SYS)/lib/libintl.a),-lintl) $(if $(wildcard $(SYS)/lib/libiconv.a),-liconv) -lpcre2-8 -lffi -lz --end-group

include ../../mlibc_app.mk
