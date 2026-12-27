LIB       = build/libzicon.a
BUILD_DIR = build
SYSROOT  ?= ../../sysroot
MLIBC_SYSROOT := $(abspath $(SYSROOT))
MLIBC_USR := $(MLIBC_SYSROOT)/usr
VHD_MAN   ?= ../../../vhd_man
VHD      ?= ../../../ZenOS.vhd
PACKER   ?= zicon_pack.py
ASSETS   ?= ../harp/assets/ui
AR       := $(shell command -v llvm-ar 2>/dev/null || command -v ar)

ifeq ($(origin CC), default)
CC := clang
endif

SRCS = zicon.c
OBJS = $(patsubst %.c,$(BUILD_DIR)/%.o,$(SRCS))

COMMON_CPPFLAGS := \
	--sysroot=$(MLIBC_SYSROOT) \
	-isystem $(MLIBC_USR)/include \
	-I ../../include \
	-I ../harp

COMMON_CFLAGS := \
	-m64 -O3 -fPIE \
	-fomit-frame-pointer \
	-flto \
	-fno-stack-protector \
	-mno-red-zone \
	-nostdlib \
	-fvisibility=hidden \
	-fno-unwind-tables \
	-fno-asynchronous-unwind-tables

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(BUILD_DIR)
	$(CC) $(COMMON_CPPFLAGS) $(COMMON_CFLAGS) -c $< -o $@

$(LIB): $(OBJS)
	@mkdir -p $(BUILD_DIR)
	$(AR) rcs $@ $^
	@echo "[zicon] built $@"

$(BUILD_DIR)/icons.zpk: $(PACKER) $(shell find $(ASSETS)/png -name '*.png' 2>/dev/null)
	@mkdir -p $(BUILD_DIR)
	python3 $(PACKER) $(ASSETS) $@

install: $(LIB) $(BUILD_DIR)/icons.zpk
	@mkdir -p $(MLIBC_USR)/lib $(MLIBC_USR)/include
	cp $(LIB) $(MLIBC_USR)/lib/libzicon.a
	cp ../../include/zicon.h $(MLIBC_USR)/include/zicon.h
	cp ../../include/zicon_nk.h $(MLIBC_USR)/include/zicon_nk.h
	$(VHD_MAN) $(VHD) mkdir /usr || true
	$(VHD_MAN) $(VHD) mkdir /usr/share || true
	$(VHD_MAN) $(VHD) mkdir /usr/share/icons || true
	$(VHD_MAN) $(VHD) mkdir /usr/share/icons/zenicons || true
	$(VHD_MAN) $(VHD) delete /usr/share/icons/zenicons/icons.zpk || true
	$(VHD_MAN) $(VHD) import $(BUILD_DIR)/icons.zpk /usr/share/icons/zenicons/icons.zpk
	@echo "[zicon] installed"

clean:
	rm -rf $(BUILD_DIR)

all: $(LIB)
