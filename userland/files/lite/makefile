APP      = lite
SYSROOT  ?= ../../sysroot
MLIBC_SYSROOT := $(abspath $(SYSROOT))
MLIBC_USR := $(MLIBC_SYSROOT)/usr
FATMAN   ?= ../../../fat_man
VHD      ?= ../../../ZenOS.vhd
INSTALL_PATH ?= /bin/$(APP)
DATA_PATH ?= /lib/lite

CC  := clang
LD  := ld.lld

SRCS := $(wildcard src/*.c) $(wildcard src/api/*.c) $(wildcard src/lib/lua52/*.c) \
	src/lib/stb/stb_truetype.c zen/zen_sdl.c
OBJS := $(SRCS:.c=.o)

COMMON_CPPFLAGS := \
	--sysroot=$(MLIBC_SYSROOT) \
	-isystem $(MLIBC_USR)/include \
	-I ../.. -I src -I zen

COMMON_CFLAGS := \
	-m64 -O2 -fPIE -std=gnu11 -DLUA_USE_POSIX \
	-fno-stack-protector -mno-red-zone -nostdlib -fno-strict-aliasing \
	-Wno-implicit-function-declaration -Wno-int-conversion \
	-Wno-incompatible-pointer-types -Wno-deprecated-non-prototype

COMMON_LDFLAGS := \
	-m elf_x86_64 -pie -e _start \
	-z max-page-size=0x1000 \
	-dynamic-linker /usr/lib/ld.so \
	-rpath /usr/lib \
	-L$(MLIBC_USR)/lib

all: $(APP)

%.o: %.c
	$(CC) $(COMMON_CPPFLAGS) $(COMMON_CFLAGS) -c $< -o $@

$(APP): $(OBJS)
	$(LD) $(COMMON_LDFLAGS) \
		$(MLIBC_USR)/lib/crti.o $(MLIBC_USR)/lib/crt0.o \
		$(OBJS) -l:libc.so -l:libm.so \
		$(MLIBC_USR)/lib/crtn.o -o $(APP).elf

install: $(APP)
	$(FATMAN) $(VHD) mkdir /bin || true
	$(FATMAN) $(VHD) delete $(INSTALL_PATH) || true
	$(FATMAN) $(VHD) import $(APP).elf $(INSTALL_PATH)
	$(FATMAN) $(VHD) mkdir /lib || true
	$(FATMAN) $(VHD) mkdir $(DATA_PATH) || true
	cd . && find data -type d | sort | while read d; do \
		$(FATMAN) $(VHD) mkdir $(DATA_PATH)/$$d >/dev/null 2>&1 || true; \
	done
	cd . && find data -type f | while read f; do \
		$(FATMAN) $(VHD) delete $(DATA_PATH)/$$f >/dev/null 2>&1 || true; \
		$(FATMAN) $(VHD) import $$f $(DATA_PATH)/$$f || exit 1; \
	done

clean:
	rm -f $(OBJS) $(APP).elf
