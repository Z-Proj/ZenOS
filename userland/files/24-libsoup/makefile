NAME := libsoup
include ../../toolchain/deplib.mk

SOUP_VER ?= 3.6.5
LIB := $(USR)/lib/libsoup-3.0.a

all: $(LIB)

$(eval $(call fetch,GNOME/libsoup,$(SOUP_VER)))

$(WORK)/cross.ini: $(FILES)/07-glib/cross.ini.in makefile
	mkdir -p $(WORK)
	sed -e 's|@WRAP@|$(TC)/zenos-cc|g' -e 's|@USR@|$(USR)|g' $< > $@

$(LIB): $(WORK)/.src $(WORK)/cross.ini $(USR)/lib/libglib-2.0.so $(USR)/lib/libsqlite3.a $(USR)/lib/libpsl.a $(USR)/lib/libnghttp2.a
	sed -i '/^Libs:/{/icuuc/!s/$$/ -licuuc -licudata -lc++ -lc++abi -lunwind/}' $(USR)/lib/pkgconfig/libpsl.pc
	rm -rf $(WORK)/build
	cd $(WORK) && meson setup build --cross-file $(WORK)/cross.ini \
		--prefix=$(USR) --buildtype=release --wrap-mode=nofallback \
		-Dgssapi=disabled -Dntlm=disabled -Dbrotli=enabled -Dtls_check=false \
		-Dintrospection=disabled -Dvapi=disabled -Ddocs=disabled -Ddoc_tests=false \
		-Dtests=false -Dautobahn=disabled -Dinstalled_tests=false -Dsysprof=disabled \
		-Dfuzzing=disabled -Dpkcs11_tests=disabled
	ninja -C $(WORK)/build
	ninja -C $(WORK)/build install

$(USR)/lib/libglib-2.0.so:
	$(MAKE) -C $(FILES)/07-glib install

$(USR)/lib/libsqlite3.a:
	$(MAKE) -C $(FILES)/23-sqlite install

$(USR)/lib/libpsl.a:
	$(MAKE) -C $(FILES)/20-libpsl install

$(USR)/lib/libnghttp2.a:
	$(MAKE) -C $(FILES)/21-nghttp2 install
