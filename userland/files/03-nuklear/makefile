LIB      = build/libnuklear.so
SYSROOT  ?= ../../sysroot
MLIBC_SYSROOT := $(abspath $(SYSROOT))
MLIBC_USR := $(MLIBC_SYSROOT)/usr
VHD_MAN   ?= ../../../vhd_man
VHD      ?= ../../../ZenOS.vhd

ifeq ($(origin CC), default)
CC := clang
endif
LD := ld.lld

CFLAGS = --sysroot=$(MLIBC_SYSROOT) -isystem $(MLIBC_USR)/include \
	-m64 -O3 -fPIC -ffast-math -fomit-frame-pointer -fno-stack-protector \
	-mno-red-zone -nostdlib -g0 -fno-unwind-tables -fno-asynchronous-unwind-tables

all: $(LIB)

build/nuklear.o: nuklear.c ../../include/nuklear.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

$(LIB): build/nuklear.o
	$(LD) -m elf_x86_64 -shared -soname libnuklear.so -z max-page-size=0x1000 \
		-L$(MLIBC_USR)/lib $< -l:libc.so -o $@

install: $(LIB)
	cp $(LIB) $(MLIBC_USR)/lib/libnuklear.so
	$(VHD_MAN) $(VHD) mkdir /usr || true
	$(VHD_MAN) $(VHD) mkdir /usr/lib || true
	$(VHD_MAN) $(VHD) delete /usr/lib/libnuklear.so || true
	$(VHD_MAN) $(VHD) import $(LIB) /usr/lib/libnuklear.so

clean:
	rm -rf build
