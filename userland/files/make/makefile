APP = make.elf
BIN = make
HERE := $(abspath .)
ROOT := $(abspath ../../..)

MK_VER ?= 4.4.1
MK_URL ?= https://ftp.gnu.org/gnu/make/make-$(MK_VER).tar.gz
MK_WORK ?= $(ROOT)/userland/temp/mkwork
SRC_DIR := $(MK_WORK)/make-$(MK_VER)
MK_TARBALL := $(MK_WORK)/make-$(MK_VER).tar.gz

MK_CONFIGURE_EXTRA ?=

PATCH_STAMP := $(MK_WORK)/.patched
CONFIG_STAMP := $(MK_WORK)/.configured
CC_WRAPPER = $(HERE)/zenos-clang
VHD_MAN ?= ../../../vhd_man
VHD ?= ../../../ZenOS.vhd

all: $(APP)

$(MK_TARBALL):
	mkdir -p $(MK_WORK)
	curl -fL $(MK_URL) -o $@.part
	mv $@.part $@

$(SRC_DIR)/Makefile.in: $(MK_TARBALL)
	tar -xzf $(MK_TARBALL) -C $(MK_WORK)
	touch $@

$(PATCH_STAMP): $(SRC_DIR)/Makefile.in
	sed -i 's/pikeos/zenos/g' $(SRC_DIR)/build-aux/config.sub
	sed -i 's/[[:space:]]*src\/getopt\.$$(OBJEXT)//g' $(SRC_DIR)/Makefile.in
	sed -i 's/[[:space:]]*src\/getopt1\.$$(OBJEXT)//g' $(SRC_DIR)/Makefile.in
	touch $@

$(CONFIG_STAMP): $(PATCH_STAMP) $(CC_WRAPPER) makefile
	cd $(SRC_DIR) && ./configure \
		--build=$$(gcc -dumpmachine) \
		--host=x86_64-zenos \
		--prefix=/usr \
		CC="$(CC_WRAPPER)" \
		CFLAGS="-O2 -Wno-incompatible-pointer-types" \
		$(MK_CONFIGURE_EXTRA)
	touch $@

$(APP): $(CONFIG_STAMP)
	$(MAKE) -C $(SRC_DIR)
	cp $(SRC_DIR)/$(BIN) $(APP)
	strip -R .comment -R .note -R .debug_info -R .debug_abbrev \
	      -R .debug_line -R .debug_str -R .debug_ranges $(APP) 2>/dev/null || true

install: $(APP)
	$(VHD_MAN) $(VHD) mkdir /bin || true
	$(VHD_MAN) $(VHD) delete /bin/make || true
	$(VHD_MAN) $(VHD) import $(APP) /bin/make

clean:
	rm -f $(APP) $(CONFIG_STAMP)
	[ ! -d $(SRC_DIR) ] || $(MAKE) -C $(SRC_DIR) clean

distclean:
	rm -rf $(MK_WORK) $(APP)

.PHONY: all install clean distclean
