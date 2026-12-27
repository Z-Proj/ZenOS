LIB       = build/libbearssl.a
BUILD_DIR = build
SYSROOT  ?= ../../sysroot
MLIBC_SYSROOT := $(abspath $(SYSROOT))
MLIBC_USR := $(MLIBC_SYSROOT)/usr
VHD_MAN   ?= ../../../vhd_man
VHD      ?= ../../../ZenOS.vhd
AR       := $(shell command -v llvm-ar 2>/dev/null || command -v ar)
.DEFAULT_GOAL := all

ifeq ($(origin CC), default)
CC := clang
endif

SRC_DIR := bearssl/src
INC_DIR := bearssl/inc

SRCS := $(shell find $(SRC_DIR) -name '*.c' | sort)
OBJS := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(SRCS))

COMMON_CPPFLAGS := \
	--sysroot=$(MLIBC_SYSROOT) \
	-isystem $(MLIBC_USR)/include \
	-I $(SRC_DIR) \
	-I $(INC_DIR) \
	-DBR_USE_UNIX_TIME=1 \
	-DBR_USE_URANDOM=1 \
	-DBR_USE_GETENTROPY=0

COMMON_CFLAGS := \
	-m64 -O2 -fPIE -fomit-frame-pointer \
	-fno-stack-protector -mno-red-zone -nostdlib \
	-fvisibility=hidden -ffunction-sections -fdata-sections \
	-std=gnu99 -w

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON_CPPFLAGS) $(COMMON_CFLAGS) -c $< -o $@

$(LIB): $(OBJS)
	@mkdir -p $(BUILD_DIR)
	$(AR) rcs $@ $^

install: $(LIB)
	@mkdir -p $(MLIBC_USR)/lib $(MLIBC_USR)/include/bearssl
	cp $(LIB) $(MLIBC_USR)/lib/libbearssl.a
	cp $(INC_DIR)/*.h $(MLIBC_USR)/include/bearssl/
	$(VHD_MAN) $(VHD) mkdir /usr/lib
	$(VHD_MAN) $(VHD) mkdir /usr/include/bearssl
	$(VHD_MAN) $(VHD) import $(LIB) /usr/lib/libbearssl.a
	for h in $(INC_DIR)/*.h; do $(VHD_MAN) $(VHD) import $$h /usr/include/bearssl/$$(basename $$h); done

clean:
	rm -rf $(BUILD_DIR)

all: $(LIB)
