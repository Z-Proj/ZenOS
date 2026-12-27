APP      = surf
SYSROOT  ?= ../../sysroot
MLIBC_SYSROOT := $(abspath $(SYSROOT))
MLIBC_USR := $(MLIBC_SYSROOT)/usr
VHD_MAN   ?= ../../../vhd_man
VHD      ?= ../../../ZenOS.vhd
INSTALL_PATH ?= /bin/$(APP)

CC  := clang
LD  := ld.lld

PKG = PKG_CONFIG_LIBDIR=$(MLIBC_USR)/lib/pkgconfig PKG_CONFIG_SYSROOT_DIR=$(MLIBC_SYSROOT) pkg-config

CFLAGS = --sysroot=$(MLIBC_SYSROOT) -isystem $(MLIBC_USR)/include \
	-I ../.. -I . -I ../../include \
	-I $(MLIBC_USR)/include/wpe-webkit-2.0 -I $(MLIBC_USR)/include/wpe-webkit-2.0/wpe-platform \
	$(shell $(PKG) --cflags glib-2.0 gobject-2.0 gio-2.0 libsoup-3.0) \
	-m64 -O2 -fPIE -fno-stack-protector -mno-red-zone -g0

LDFLAGS := -m elf_x86_64 -pie -e _start -z max-page-size=0x1000 \
	-dynamic-linker /usr/lib/ld.so -rpath /usr/lib -L$(MLIBC_USR)/lib \
	--allow-shlib-undefined

all: $(APP)

surf.o: surf.c
	$(CC) $(CFLAGS) -c $< -o $@

$(APP): surf.o
	$(LD) $(LDFLAGS) \
		$(MLIBC_USR)/lib/crti.o $(MLIBC_USR)/lib/crt0.o \
		surf.o -l:libWPEWebKit-2.0.so -l:libgio-2.0.so -l:libgobject-2.0.so -l:libglib-2.0.so \
		-l:libnuklear.so -l:libc.so -l:libm.so \
		$(MLIBC_USR)/lib/libsqlite3.a \
		$(MLIBC_USR)/lib/libzicon.a \
		$(MLIBC_USR)/lib/libfont.a \
		$(MLIBC_USR)/lib/libfreetype.a \
		$(MLIBC_USR)/lib/crtn.o -o $(APP).elf

install: $(APP)
	$(VHD_MAN) $(VHD) mkdir /bin || true
	$(VHD_MAN) $(VHD) delete $(INSTALL_PATH) || true
	$(VHD_MAN) $(VHD) import $(APP).elf $(INSTALL_PATH)

clean:
	rm -f surf.o $(APP).elf
