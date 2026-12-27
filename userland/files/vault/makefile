APP      = vault
SYSROOT  ?= ../../sysroot
MLIBC_SYSROOT := $(abspath $(SYSROOT))
MLIBC_USR := $(MLIBC_SYSROOT)/usr
VHD_MAN   ?= ../../../vhd_man
VHD      ?= ../../../ZenOS.vhd
INSTALL_PATH ?= /bin/$(APP)

CC  := clang
LD  := ld.lld

SRCS = vault.c vault_core.c miniz/miniz.c miniz/miniz_tdef.c miniz/miniz_tinfl.c miniz/miniz_zip.c
OBJS = $(SRCS:.c=.o)

COMMON_CPPFLAGS := \
	--sysroot=$(MLIBC_SYSROOT) \
	-isystem $(MLIBC_USR)/include \
	-I ../.. -I . -I ../../include

COMMON_CFLAGS := \
	-m64 -O2 -fPIE -fomit-frame-pointer -ffast-math \
	-fno-stack-protector -mno-red-zone -nostdlib \
	-fvisibility=hidden -g0 -DMINIZ_NO_TIME \
	-fno-unwind-tables -fno-asynchronous-unwind-tables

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
		$(OBJS) -l:libnuklear.so -l:libc.so -l:libm.so \
		$(MLIBC_USR)/lib/libzicon.a \
		$(MLIBC_USR)/lib/libfont.a \
		$(MLIBC_USR)/lib/libfreetype.a \
		$(MLIBC_USR)/lib/crtn.o -o $(APP).elf

install: $(APP)
	$(VHD_MAN) $(VHD) mkdir /bin || true
	$(VHD_MAN) $(VHD) delete $(INSTALL_PATH) || true
	$(VHD_MAN) $(VHD) import $(APP).elf $(INSTALL_PATH)

clean:
	rm -f $(OBJS) $(APP).elf
