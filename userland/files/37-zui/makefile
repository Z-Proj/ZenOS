LIB      = build/libzui.so
SYSROOT  ?= ../../sysroot
MLIBC_SYSROOT := $(abspath $(SYSROOT))
MLIBC_USR := $(MLIBC_SYSROOT)/usr
VHD_MAN   ?= ../../../vhd_man
VHD      ?= ../../../ZenOS.vhd

ifeq ($(origin CC), default)
CC := clang
endif
LD := ld.lld

CPPFLAGS = --sysroot=$(MLIBC_SYSROOT) -isystem $(MLIBC_USR)/include \
	-I ../../include -I ../.. -I ../harp -I ../02-libfont \
	-I ../01-freetype/freetype/include
CFLAGS = -m64 -O3 -fPIC -ffast-math -fomit-frame-pointer -fno-stack-protector \
	-mno-red-zone -nostdlib -g0 -fno-unwind-tables -fno-asynchronous-unwind-tables

OBJS = build/zui.o build/zicon.o build/libfont.o
HDRS = ../../include/nk_harp.h ../../include/zicon_nk.h ../../include/nk_tip.h

all: $(LIB)

build/zui.o: zui.c $(HDRS)
build/zicon.o: ../05-zicon/zicon.c ../../include/zicon.h
build/libfont.o: ../02-libfont/libfont.c ../02-libfont/libfont.h

$(OBJS):
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(LIB): $(OBJS)
	$(LD) -m elf_x86_64 -shared -soname libzui.so -z max-page-size=0x1000 -s \
		--exclude-libs=libfreetype.a -L$(MLIBC_USR)/lib $(OBJS) \
		$(MLIBC_USR)/lib/libfreetype.a -l:libnuklear.so -l:libc.so -l:libm.so -o $@

install: $(LIB)
	cp $(LIB) $(MLIBC_USR)/lib/libzui.so
	$(VHD_MAN) $(VHD) mkdir /usr || true
	$(VHD_MAN) $(VHD) mkdir /usr/lib || true
	$(VHD_MAN) $(VHD) delete /usr/lib/libzui.so || true
	$(VHD_MAN) $(VHD) import $(LIB) /usr/lib/libzui.so

clean:
	rm -rf build
