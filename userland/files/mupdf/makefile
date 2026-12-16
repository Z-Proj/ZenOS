APP = mupdf
USERLAND := $(abspath ../..)
SYSROOT := $(USERLAND)/sysroot
MU_VER := 1.26.9
MU := $(USERLAND)/temp/mupdf-$(MU_VER)
OUT := $(MU)/build/zenos
FATMAN ?= ../../../fat_man
VHD ?= ../../../ZenOS.vhd
INSTALL_PATH ?= /bin/$(APP)

CC := clang
TARGET := --sysroot=$(SYSROOT) -isystem $(SYSROOT)/usr/include -m64 -fPIE -mno-red-zone -fno-stack-protector
DEFS := -DTOFU -DTOFU_CJK -DFZ_ENABLE_JS=0
MODS := freetype harfbuzz jbig2dec openjpeg libjpeg zlib mujs gumbo-parser lcms2 brotli extract

all: $(APP).elf

$(MU)/.fetched:
	rm -rf $(MU)
	git clone --depth 1 -b $(MU_VER) https://github.com/ArtifexSoftware/mupdf $(MU)
	git -C $(MU) submodule update --init --depth 1 $(addprefix thirdparty/,$(MODS))
	touch $@

$(SYSROOT)/usr/include/c++/v1/cassert:
	@echo "mupdf needs libc++: build userland/files/06-libcxx install first" && false

$(OUT)/libmupdf.a: $(MU)/.fetched | $(SYSROOT)/usr/include/c++/v1/cassert
	$(MAKE) -C $(MU) build=release OUT=$(OUT) CC="$(CC) $(TARGET)" CXX="$(USERLAND)/toolchain/zenos-c++" \
		AR=llvm-ar RANLIB=llvm-ranlib HAVE_X11=no HAVE_GLUT=no HAVE_LIBCRYPTO=no HAVE_OBJCOPY=no \
		XCFLAGS="$(DEFS)" libs

$(APP).elf: $(OUT)/libmupdf.a zen/zen_main.c
	$(CC) $(TARGET) $(DEFS) -O2 -I ../.. -I $(MU)/include -I $(MU)/platform/x11 -c zen/zen_main.c -o zen/zen_main.o
	$(CC) $(TARGET) $(DEFS) -O2 -I $(MU)/include -c $(MU)/platform/x11/pdfapp.c -o zen/pdfapp.o
	ld.lld -m elf_x86_64 -pie -e _start -z max-page-size=0x1000 \
		-dynamic-linker /usr/lib/ld.so -rpath /usr/lib -L$(SYSROOT)/usr/lib \
		$(SYSROOT)/usr/lib/crti.o $(SYSROOT)/usr/lib/crt0.o \
		zen/zen_main.o zen/pdfapp.o --start-group $(OUT)/libmupdf.a $(OUT)/libmupdf-third.a $(wildcard $(SYSROOT)/usr/lib/libc++.a $(SYSROOT)/usr/lib/libc++abi.a $(SYSROOT)/usr/lib/libunwind.a) --end-group \
		-l:libc.so -l:libm.so $(SYSROOT)/usr/lib/crtn.o -o $@

install: all
	$(FATMAN) $(VHD) delete $(INSTALL_PATH) || true
	$(FATMAN) $(VHD) import $(APP).elf $(INSTALL_PATH) || true
	$(FATMAN) $(VHD) import example.pdf example.pdf

clean:
	rm -f zen/*.o $(APP).elf
	rm -rf $(OUT)
