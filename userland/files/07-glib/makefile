ROOT := $(abspath ../../..)
USERLAND_DIR := $(ROOT)/userland
SYSROOT := $(USERLAND_DIR)/sysroot
USR := $(SYSROOT)/usr
WORK := $(USERLAND_DIR)/temp/glibdeps
WRAP := $(USERLAND_DIR)/toolchain/zenos-cc

ZLIB_VER ?= 1.3.1
FFI_VER ?= 3.4.8
PCRE2_VER ?= 10.47
GLIB_VER ?= 2.88.4
ICONV_VER ?= 1.18

ZLIB_URL := https://github.com/madler/zlib/releases/download/v$(ZLIB_VER)/zlib-$(ZLIB_VER).tar.gz
FFI_URL := https://github.com/libffi/libffi/releases/download/v$(FFI_VER)/libffi-$(FFI_VER).tar.gz
PCRE2_URL := https://github.com/PCRE2Project/pcre2/releases/download/pcre2-$(PCRE2_VER)/pcre2-$(PCRE2_VER).tar.gz
ICONV_URL := https://ftpmirror.gnu.org/libiconv/libiconv-$(ICONV_VER).tar.gz
GLIB_SERIES := $(basename $(GLIB_VER))
GLIB_URL := https://download.gnome.org/sources/glib/$(GLIB_SERIES)/glib-$(GLIB_VER).tar.xz

JOBS := $(shell nproc 2>/dev/null || echo 4)

export PKG_CONFIG_LIBDIR := $(USR)/lib/pkgconfig
export PKG_CONFIG_PATH :=

CROSS_ENV := CC="$(WRAP)" AR=llvm-ar RANLIB=llvm-ranlib STRIP=llvm-strip

.DEFAULT_GOAL := all

all: $(USR)/lib/libglib-2.0.so

zlib: $(USR)/lib/libz.a

iconv: $(USR)/lib/libiconv.a

$(WORK)/zlib-$(ZLIB_VER)/configure:
	mkdir -p $(WORK)
	curl -fsSL $(ZLIB_URL) | tar -xz -C $(WORK)

$(USR)/lib/libz.a: $(WORK)/zlib-$(ZLIB_VER)/configure
	cd $(WORK)/zlib-$(ZLIB_VER) && $(CROSS_ENV) CFLAGS="-O2 -fPIC" ./configure --static --prefix=$(USR)
	$(MAKE) -C $(WORK)/zlib-$(ZLIB_VER) libz.a
	$(MAKE) -C $(WORK)/zlib-$(ZLIB_VER) install

$(WORK)/libffi-$(FFI_VER)/configure:
	mkdir -p $(WORK)
	curl -fsSL $(FFI_URL) | tar -xz -C $(WORK)

$(USR)/lib/libffi.a: $(WORK)/libffi-$(FFI_VER)/configure
	cd $(WORK)/libffi-$(FFI_VER) && $(CROSS_ENV) CFLAGS="-O2 -fPIC" ./configure \
		--build=x86_64-pc-linux-gnu --host=x86_64-unknown-linux-gnu --prefix=$(USR) --libdir=$(USR)/lib \
		--disable-shared --enable-static --disable-docs \
		--disable-exec-static-tramp --disable-multi-os-directory
	$(MAKE) -C $(WORK)/libffi-$(FFI_VER) -j$(JOBS)
	$(MAKE) -C $(WORK)/libffi-$(FFI_VER) install

$(WORK)/pcre2-$(PCRE2_VER)/configure:
	mkdir -p $(WORK)
	curl -fsSL $(PCRE2_URL) | tar -xz -C $(WORK)

$(USR)/lib/libpcre2-8.a: $(WORK)/pcre2-$(PCRE2_VER)/configure
	cd $(WORK)/pcre2-$(PCRE2_VER) && $(CROSS_ENV) CFLAGS="-O2 -fPIC" ./configure \
		--build=x86_64-pc-linux-gnu --host=x86_64-unknown-linux-gnu --prefix=$(USR) --libdir=$(USR)/lib \
		--disable-shared --enable-static --disable-jit --disable-pcre2grep-jit \
		--enable-unicode
	$(MAKE) -C $(WORK)/pcre2-$(PCRE2_VER) -j$(JOBS) bin_PROGRAMS=
	$(MAKE) -C $(WORK)/pcre2-$(PCRE2_VER) bin_PROGRAMS= dist_bin_SCRIPTS= install

$(WORK)/libiconv-$(ICONV_VER)/configure:
	mkdir -p $(WORK)
	curl -fsSL $(ICONV_URL) | tar -xz -C $(WORK)

$(USR)/lib/libiconv.a: $(WORK)/libiconv-$(ICONV_VER)/configure
	cd $(WORK)/libiconv-$(ICONV_VER) && $(CROSS_ENV) CFLAGS="-O2 -fPIC" ./configure \
		--build=x86_64-pc-linux-gnu --host=x86_64-unknown-linux-gnu --prefix=$(USR) --libdir=$(USR)/lib \
		--disable-shared --enable-static --disable-nls --disable-rpath
	$(MAKE) -C $(WORK)/libiconv-$(ICONV_VER) -j$(JOBS)
	$(MAKE) -C $(WORK)/libiconv-$(ICONV_VER) install

$(WORK)/glib-$(GLIB_VER)/meson.build:
	mkdir -p $(WORK)
	curl -fsSL $(GLIB_URL) | tar -xJ -C $(WORK)

$(WORK)/cross.ini: cross.ini.in makefile
	mkdir -p $(WORK)
	sed -e 's|@WRAP@|$(WRAP)|g' -e 's|@USR@|$(USR)|g' $< > $@

$(WORK)/glib-build/build.ninja: makefile $(WORK)/glib-$(GLIB_VER)/meson.build $(WORK)/cross.ini $(USR)/lib/libz.a $(USR)/lib/libffi.a $(USR)/lib/libpcre2-8.a $(USR)/lib/libiconv.a
	rm -rf $(WORK)/glib-build
	rm -f $(addprefix $(USR)/lib/lib,glib-2.0.a gobject-2.0.a gio-2.0.a gmodule-2.0.a gthread-2.0.a girepository-2.0.a intl.a)
	sed -i "s|format(glib_giomodulesdir)|format('/usr/lib/gio/modules')|" $(WORK)/glib-$(GLIB_VER)/gio/meson.build
	cd $(WORK)/glib-$(GLIB_VER) && meson setup $(WORK)/glib-build \
		--cross-file $(WORK)/cross.ini --prefix=$(USR) --buildtype=release \
		-Dtests=false -Dinstalled_tests=false -Dnls=disabled \
		-Dselinux=disabled -Dxattr=false -Dlibmount=disabled -Dlibelf=disabled \
		-Dsysprof=disabled -Dintrospection=disabled -Dman-pages=disabled \
		-Ddocumentation=false -Dglib_debug=disabled -Dglib_assert=false \
		-Dglib_checks=false -Dbsymbolic_functions=false -Ddefault_library=shared

$(USR)/lib/libglib-2.0.so: $(WORK)/glib-build/build.ninja
	ninja -C $(WORK)/glib-build
	ninja -C $(WORK)/glib-build install
	for f in $$(find $(WORK)/glib-$(GLIB_VER)/subprojects -name 'libintl.h' | head -n1); do cp $$f $(USR)/include/libintl.h; done

install: all

clean:
	rm -rf $(WORK)

.PHONY: all install clean
