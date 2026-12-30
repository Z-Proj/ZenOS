APP      = glance
SYSROOT  ?= ../../sysroot
MLIBC_SYSROOT := $(abspath $(SYSROOT))
MLIBC_USR := $(MLIBC_SYSROOT)/usr
VHD_MAN   ?= ../../../vhd_man
VHD      ?= ../../../ZenOS.vhd
INSTALL_PATH ?= /bin/$(APP)

CC  := clang
LD  := ld.lld

SRCS = glance.c
OBJS = $(SRCS:.c=.o)

COMMON_CPPFLAGS := \
	--sysroot=$(MLIBC_SYSROOT) \
	-isystem $(MLIBC_USR)/include \
	-I ../.. -I ../../include

COMMON_CFLAGS := \
	-m64 -O2 -fno-pic -fno-pie -fomit-frame-pointer \
	-fno-stack-protector -mno-red-zone -nostdlib \
	-fvisibility=hidden

COMMON_LDFLAGS := \
	-m elf_x86_64 -e _start \
	-z max-page-size=0x1000 \
	-dynamic-linker /usr/lib/ld.so \
	-rpath /usr/lib \
	-L$(MLIBC_USR)/lib

all: $(APP)

%.o: %.c
	$(CC) $(COMMON_CPPFLAGS) $(COMMON_CFLAGS) -c $< -o $@

%.o: %.sfn
	objcopy -I binary -O elf64-x86-64 -B i386:x86-64 $< $@

$(APP): $(OBJS)
	$(LD) $(COMMON_LDFLAGS) \
		$(MLIBC_USR)/lib/crti.o $(MLIBC_USR)/lib/crt0.o \
		$(OBJS) -l:libc.so -l:libm.so \
		$(MLIBC_USR)/lib/crtn.o -o $(APP).elf

install: $(APP)
	$(VHD_MAN) $(VHD) mkdir /bin || true
	$(VHD_MAN) $(VHD) delete $(INSTALL_PATH) || true
	$(VHD_MAN) $(VHD) import $(APP).elf $(INSTALL_PATH)

clean:
	rm -f $(OBJS) $(APP).elf
