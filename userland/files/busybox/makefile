APP = busybox.elf
BIN = busybox
HERE := $(abspath .)
ROOT := $(abspath ../../..)
BB_URL ?= https://github.com/mirror/busybox
BB_COMMIT ?= 371fe9f71d445d18be28c82a2a6d82115c8af19d
BB_WORK ?= $(ROOT)/userland/temp/bbwork
SRC_DIR := $(BB_WORK)/busybox
PATCH_STAMP := $(BB_WORK)/.patched
PATCHES := $(sort $(wildcard $(HERE)/patches/*.patch))
CONFIG_SRC = zenos.config
CC_WRAPPER = zenos-clang
CONFIG_MERGER = merge-config.sh
USERLAND_DIR := $(abspath ../..)
MLIBC_SYSROOT := $(USERLAND_DIR)/sysroot
MLIBC_USR := $(MLIBC_SYSROOT)/usr
VHD_MAN ?= ../../../vhd_man
CLANG ?= clang
STUB = applet_stub.elf
APPLET_TABLE := $(SRC_DIR)/include/applet_tables.h
STUB_EXCLUDE ?= busybox ps wget killall
VHD ?= ../../../ZenOS.vhd

all: $(APP)

$(SRC_DIR)/Makefile:
	mkdir -p $(SRC_DIR)
	git -C $(SRC_DIR) init -q
	git -C $(SRC_DIR) remote add origin $(BB_URL)
	git -C $(SRC_DIR) -c advice.detachedHead=false fetch -q --depth 1 origin $(BB_COMMIT)
	git -C $(SRC_DIR) -c advice.detachedHead=false checkout -q FETCH_HEAD

$(PATCH_STAMP): $(SRC_DIR)/Makefile $(PATCHES)
	git -C $(SRC_DIR) checkout -q -- .
	for p in $(PATCHES); do git -C $(SRC_DIR) apply $$p || exit 1; done
	rm -f $(SRC_DIR)/.config
	touch $@

$(SRC_DIR)/.config: $(PATCH_STAMP) $(CONFIG_SRC) $(CONFIG_MERGER)
	yes "" | $(MAKE) -C $(SRC_DIR) allnoconfig >/dev/null
	./$(CONFIG_MERGER) $(SRC_DIR)/.config $(CONFIG_SRC)
	$(MAKE) -C $(SRC_DIR) silentoldconfig

config: $(SRC_DIR)/.config

$(APP): $(SRC_DIR)/.config $(CC_WRAPPER)
	$(MAKE) -C $(SRC_DIR) CC=$(abspath $(CC_WRAPPER)) SKIP_STRIP=y $(BIN)
	cp $(SRC_DIR)/$(BIN) $(APP)
	strip -R .comment -R .note -R .debug_info -R .debug_abbrev \
	      -R .debug_line -R .debug_str -R .debug_ranges $(APP) 2>/dev/null || true

$(STUB): applet_stub.c
	$(CLANG) -m64 -Os -ffreestanding -mno-red-zone -fno-stack-protector -fno-pic -fno-pie \
	        -fno-asynchronous-unwind-tables -fno-unwind-tables -nostdlib -static \
	        -fuse-ld=lld -Wl,-e,_start -Wl,-z,max-page-size=0x1000 -Wl,--build-id=none \
	        -Wl,--gc-sections $< -o $@
	strip -s $@ 2>/dev/null || true

install: $(APP) $(STUB)
	$(VHD_MAN) $(VHD) mkdir /bin || true
	$(VHD_MAN) $(VHD) delete /bin/busybox || true
	$(VHD_MAN) $(VHD) import $(APP) /bin/busybox
	./install-applets.sh $(VHD_MAN) $(VHD) $(STUB) $(APPLET_TABLE) "$(STUB_EXCLUDE)"

clean:
	[ ! -f $(SRC_DIR)/Makefile ] || $(MAKE) -C $(SRC_DIR) clean
	rm -f $(APP) $(STUB)

.PHONY: all config install clean
