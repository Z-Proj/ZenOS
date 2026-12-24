NAME := glib-networking
include ../../toolchain/deplib.mk

GN_VER ?= 2.80.1
LIB := $(USR)/lib/gio/modules/libgioopenssl.so
FATMAN ?= $(ROOT)/fat_man
VHD ?= $(ROOT)/ZenOS.vhd
CABUNDLE := ../../temp/ca-bundle.pem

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
	cp $(WORK)/build/tls/openssl/libgioopenssl.so $(LIB)

install: all
	{ [ -s $(CABUNDLE) ] || curl -fsSL -o $(CABUNDLE) https://curl.se/ca/cacert.pem; }
	for d in /usr /usr/lib /usr/lib/gio /usr/lib/gio/modules /certs; do $(FATMAN) $(VHD) mkdir $$d >/dev/null 2>&1 || true; done
	llvm-strip -o $(WORK)/stripped $(LIB)
	$(FATMAN) $(VHD) delete /usr/lib/gio/modules/libgioopenssl.so >/dev/null 2>&1 || true
	$(FATMAN) $(VHD) import $(WORK)/stripped /usr/lib/gio/modules/libgioopenssl.so
	$(FATMAN) $(VHD) delete /certs/cert.pem >/dev/null 2>&1 || true
	$(FATMAN) $(VHD) import $(CABUNDLE) /certs/cert.pem

$(USR)/lib/libglib-2.0.so:
	$(MAKE) -C $(FILES)/07-glib install

$(USR)/lib/libssl.a:
	$(MAKE) -C $(FILES)/22-openssl install
