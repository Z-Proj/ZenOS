APP = make.elf
BIN = make
HERE := $(abspath .)
ROOT := $(abspath ../../..)

MK_VER ?= 4.4.1
MK_URL ?= https://ftp.gnu.org/gnu/make/make-$(MK_VER).tar.gz
MK_WORK ?= $(ROOT)/userland/temp/mkwork
SRC_DIR := $(MK_WORK)/make-$(MK_VER)

PATCH_STAMP := $(MK_WORK)/.patched
CC_WRAPPER = zenos-clang
USERLAND_DIR := $(abspath ../..)
FATMAN ?= ../../../fat_man
VHD ?= ../../../ZenOS.vhd

all: $(APP)

$(SRC_DIR)/Makefile:
	mkdir -p $(MK_WORK)
	cd $(MK_WORK) && curl -L $(MK_URL) | tar -xz

$(PATCH_STAMP): $(SRC_DIR)/Makefile
	sed -i 's/pikeos/zenos/g' $(SRC_DIR)/build-aux/config.sub
	sed -i 's/[[:space:]]*src\/getopt\.$$(OBJEXT)//g' $(SRC_DIR)/Makefile.in
	sed -i 's/[[:space:]]*src\/getopt1\.$$(OBJEXT)//g' $(SRC_DIR)/Makefile.in
	touch $@

$(APP): $(PATCH_STAMP)
	cd $(SRC_DIR) && ./configure \
		--build=$$(gcc -dumpmachine) \
		--host=x86_64-zenos \
		--prefix=/usr \
		CC="$(abspath $(HERE)/$(CC_WRAPPER))" \
		CFLAGS="-O2 -Wno-incompatible-pointer-types" \
		LDFLAGS="-static" \
		--disable-posix-spawn
	$(MAKE) -C $(SRC_DIR) 
	cp $(SRC_DIR)/$(BIN) $(APP)
	strip -R .comment -R .note -R .debug_info -R .debug_abbrev \
	      -R .debug_line -R .debug_str -R .debug_ranges $(APP) 2>/dev/null || true

install: $(APP)
	$(FATMAN) $(VHD) mkdir /bin || true
	$(FATMAN) $(VHD) delete /bin/make || true
	$(FATMAN) $(VHD) import $(APP) /bin/make

clean:
	[ ! -d $(SRC_DIR) ] || $(MAKE) -C $(SRC_DIR) clean
	rm -f $(APP)

.PHONY: all install clean