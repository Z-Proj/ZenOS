APP = mupdf
USERLAND := $(abspath ../..)
SYSROOT := $(USERLAND)/sysroot
MU_VER := 1.26.9
MU := $(USERLAND)/temp/mupdf-$(MU_VER)
OUT := $(MU)/build/zenos
VHD_MAN ?= ../../../vhd_man
VHD ?= ../../../ZenOS.vhd
INSTALL_PATH ?= /bin/$(APP)

CC := clang
TARGET := --sysroot=$(SYSROOT) -isystem $(SYSROOT)/usr/include -m64 -fPIE -mno-red-zone -fno-stack-protector
DEFS := -DTOFU -DTOFU_CJK -DFZ_ENABLE_JS=0
MODS := jbig2dec openjpeg mujs gumbo-parser lcms2 extract
SYSPC := $(SYSROOT)/usr/lib/pkgconfig
MU_SYS := USE_SYSTEM_FREETYPE=yes USE_SYSTEM_HARFBUZZ=yes USE_SYSTEM_LIBJPEG=yes USE_SYSTEM_ZLIB=yes USE_SYSTEM_BROTLI=yes
export PATH := $(USERLAND)/toolchain/bin:$(PATH)
SYS_LIBS = $(filter-out -pthread,$(shell PKG_CONFIG_LIBDIR=$(SYSPC) $(USERLAND)/toolchain/bin/pkg-config --libs harfbuzz freetype2 libjpeg zlib libbrotlidec libbrotlienc))

all: $(APP).elf

$(MU)/.fetched:
	rm -rf $(MU)
	git clone --depth 1 -b $(MU_VER) https://github.com/ArtifexSoftware/mupdf $(MU)
	git -C $(MU) submodule update --init --depth 1 $(addprefix thirdparty/,$(MODS))
	touch $@

$(SYSROOT)/usr/include/c++/v1/cassert:
	@echo "mupdf needs libc++: build userland/files/06-libcxx install first" && false

$(SYSROOT)/usr/lib/libz.a:
	$(MAKE) -C ../07-glib zlib

$(SYSROOT)/usr/lib/libjpeg.a:
	$(MAKE) -C ../10-libjpeg install

$(SYSROOT)/usr/lib/libbrotlidec.a:
	$(MAKE) -C ../12-brotli install

$(SYSROOT)/usr/lib/libharfbuzz.a:
	$(MAKE) -C ../16-harfbuzz install

$(OUT)/libmupdf.a: $(MU)/.fetched | $(SYSROOT)/usr/include/c++/v1/cassert $(addprefix $(SYSROOT)/usr/lib/,libz.a libjpeg.a libbrotlidec.a libharfbuzz.a)
	PKG_CONFIG_LIBDIR=$(SYSPC) $(MAKE) -C $(MU) $(MU_SYS) build=release OUT=$(OUT) CC="$(CC) $(TARGET)" CXX="$(USERLAND)/toolchain/zenos-c++" \
		AR=llvm-ar RANLIB=llvm-ranlib HAVE_X11=no HAVE_GLUT=no HAVE_LIBCRYPTO=no HAVE_OBJCOPY=no \
		XCFLAGS="$(DEFS)" libs

$(APP).elf: $(OUT)/libmupdf.a zen/zen_main.c
	$(CC) $(TARGET) $(DEFS) -O2 -I ../.. -I $(MU)/include -I $(MU)/platform/x11 -c zen/zen_main.c -o zen/zen_main.o
	$(CC) $(TARGET) $(DEFS) -O2 -I $(MU)/include -c $(MU)/platform/x11/pdfapp.c -o zen/pdfapp.o
	ld.lld -m elf_x86_64 -pie -e _start -z max-page-size=0x1000 \
		-dynamic-linker /usr/lib/ld.so -rpath /usr/lib -L$(SYSROOT)/usr/lib \
		$(SYSROOT)/usr/lib/crti.o $(SYSROOT)/usr/lib/crt0.o \
		zen/zen_main.o zen/pdfapp.o --start-group $(OUT)/libmupdf.a $(OUT)/libmupdf-third.a $(SYS_LIBS) $(wildcard $(SYSROOT)/usr/lib/libc++.a $(SYSROOT)/usr/lib/libc++abi.a $(SYSROOT)/usr/lib/libunwind.a) --end-group \
		-l:libc.so -l:libm.so $(SYSROOT)/usr/lib/crtn.o -o $@

install: all
	$(VHD_MAN) $(VHD) delete $(INSTALL_PATH) || true
	$(VHD_MAN) $(VHD) import $(APP).elf $(INSTALL_PATH)

clean:
	rm -f zen/*.o $(APP).elf
	rm -rf $(OUT)
