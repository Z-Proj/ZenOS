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
FATMAN ?= ../../../fat_man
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

install: $(APP)
	$(FATMAN) $(VHD) mkdir /bin || true
	$(FATMAN) $(VHD) delete /bin/busybox || true
	$(FATMAN) $(VHD) delete /bin/sh || true
	$(FATMAN) $(VHD) delete /bin/ash || true
	$(FATMAN) $(VHD) import $(APP) /bin/busybox
	$(FATMAN) $(VHD) import $(APP) /bin/sh
	$(FATMAN) $(VHD) import $(APP) /bin/ash

clean:
	[ ! -f $(SRC_DIR)/Makefile ] || $(MAKE) -C $(SRC_DIR) clean
	rm -f $(APP)

.PHONY: all config install clean
