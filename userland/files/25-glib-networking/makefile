NAME := glib-networking
include ../../toolchain/deplib.mk

GN_VER ?= 2.80.1
LIB := $(USR)/lib/gio/modules/libgioopenssl.a

all: $(LIB)

$(eval $(call fetch,GNOME/glib-networking,$(GN_VER)))

$(WORK)/cross.ini: $(FILES)/07-glib/cross.ini.in makefile
	mkdir -p $(WORK)
	sed -e 's|@WRAP@|$(TC)/zenos-cc|g' -e 's|@USR@|$(USR)|g' $< > $@

$(LIB): $(WORK)/.src $(WORK)/cross.ini $(USR)/lib/libglib-2.0.so $(USR)/lib/libssl.a
	rm -rf $(WORK)/build
	cd $(WORK) && meson setup build --cross-file $(WORK)/cross.ini \
		--prefix=$(USR) --buildtype=release --wrap-mode=nofallback \
		-Dgnutls=disabled -Dopenssl=enabled -Dlibproxy=disabled -Dgnome_proxy=disabled \
		-Denvironment_proxy=disabled -Dinstalled_tests=false
	ninja -C $(WORK)/build
	mkdir -p $(dir $(LIB))
	cp $(WORK)/build/tls/openssl/libgioopenssl.a $(LIB)

$(USR)/lib/libglib-2.0.so:
	$(MAKE) -C $(FILES)/07-glib install

$(USR)/lib/libssl.a:
	$(MAKE) -C $(FILES)/22-openssl install
