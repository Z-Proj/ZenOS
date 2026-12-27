APP      = zauth
SYSROOT  ?= ../../sysroot
MLIBC_SYSROOT := $(abspath $(SYSROOT))
MLIBC_USR := $(MLIBC_SYSROOT)/usr
VHD_MAN   ?= ../../../vhd_man
VHD      ?= ../../../ZenOS.vhd
INSTALL_PATH ?= /bin/$(APP)

CC  := clang
LD  := ld.lld

SRCS = zauth.c
OBJS = $(SRCS:.c=.o)

COMMON_CPPFLAGS := \
	--sysroot=$(MLIBC_SYSROOT) \
	-isystem $(MLIBC_USR)/include \
	-I ../.. -I ../../include -DZAUTH_FOCUS

COMMON_CFLAGS := \
	-m64 -Os -fomit-frame-pointer -flto \
	-fno-stack-protector -mno-red-zone -nostdlib \
	-ffunction-sections -fdata-sections \
	-fno-unwind-tables -fno-asynchronous-unwind-tables \
	-fvisibility=hidden

COMMON_LDFLAGS := \
	-m elf_x86_64 -static -e _start -s \
	--gc-sections \
	-z max-page-size=0x1000 \
	-L$(MLIBC_USR)/lib

all: $(APP)

%.o: %.c
	$(CC) $(COMMON_CPPFLAGS) $(COMMON_CFLAGS) -c $< -o $@

$(APP): $(OBJS)
	$(LD) $(COMMON_LDFLAGS) \
		$(MLIBC_USR)/lib/crti.o $(MLIBC_USR)/lib/crt0.o \
		$(OBJS) -l:libc.a \
		$(MLIBC_USR)/lib/crtn.o -o $(APP).elf

NAMES = login checkpass sudo pls su passwd useradd userdel usermod groupadd groupdel

install: $(APP)
	$(VHD_MAN) $(VHD) mkdir /bin || true
	for n in $(NAMES); do \
		$(VHD_MAN) $(VHD) delete /bin/$$n || true; \
		$(VHD_MAN) $(VHD) import $(APP).elf /bin/$$n || exit 1; \
	done

clean:
	rm -f $(OBJS) $(APP).elf
