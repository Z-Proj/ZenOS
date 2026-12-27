APP = qemu

include ../../gui_app.mk

QEMU_REV := ae35f033b874c627d81d51070187fbf55f0bf1a7
KEYMAP_REV := f5772a62ec52591ff6870b7e8ef32482371f22c6
SRC := $(WORK)/src
BUILD := $(WORK)/build
BIN := qemu-system-x86_64
FIRMWARE := bios-256k.bin vgabios-stdvga.bin vgabios-virtio.bin kvmvapic.bin linuxboot_dma.bin multiboot_dma.bin efi-e1000.rom

QEMU_CROSS ?= --cross-prefix=llvm- --cc=$(USERLAND)/toolchain/zenos-cc --cxx=$(USERLAND)/toolchain/zenos-c++
QEMU_LDFLAGS ?= $(subst ;, ,$(GL_LIBS))

all: $(APP).elf

$(WORK)/.src: makefile
	rm -rf $(SRC)
	$(call checkout,$(SRC),https://github.com/qemu/qemu,$(QEMU_REV))
	$(call checkout,$(SRC)/subprojects/keycodemapdb,https://github.com/qemu/keycodemapdb,$(KEYMAP_REV))
	sed -i "/subdir('fp')/d" $(SRC)/tests/meson.build
	sed -i "s/^host_os = .*/host_os = 'zenos'\\nadd_project_arguments('-U__linux__', '-U__linux', '-Ulinux', native: false, language: 'c')/" $(SRC)/meson.build
	sed -i 's/#if defined(__linux__)$$/#if 1/' $(SRC)/util/oslib-posix.c
	sed -i '/#include "qemu\/osdep.h"/a #include <sys/syscall.h>' $(SRC)/util/oslib-posix.c
	sed -i '/#include "qemu\/osdep.h"/a #include <sys/ioctl.h>' $(SRC)/block/file-posix.c
	sed -i 's/^#ifdef CONFIG_LINUX$$/#if defined(CONFIG_LINUX) || defined(CONFIG_MEMFD)/' $(SRC)/util/memfd.c
	touch $@

$(APP).elf: $(SDL_LIB) $(WORK)/.src
	rm -rf $(BUILD)
	mkdir -p $(BUILD)
	cd $(BUILD) && PKG_CONFIG=pkg-config PKG_CONFIG_LIBDIR=$(SDL_PREFIX)/lib/pkgconfig:$(PKG_CONFIG_LIBDIR) $(SRC)/configure $(QEMU_CROSS) \
		--prefix=/usr --target-list=x86_64-softmmu --without-default-features --disable-download \
		--disable-relocatable --disable-werror --enable-system --enable-tcg --enable-sdl --enable-pixman --enable-tools \
		--with-coroutine=sigaltstack --disable-stack-protector -Doptimization=3 --extra-ldflags="$(QEMU_LDFLAGS)"
	ninja -C $(BUILD) -j$(JOBS) $(BIN) qemu-img
	llvm-strip -o $@ $(BUILD)/$(BIN)

install: all
	$(VHD_MAN) $(VHD) delete /bin/$(APP) || true
	$(VHD_MAN) $(VHD) import $(APP).elf /bin/$(APP)
	llvm-strip $(BUILD)/qemu-img
	$(VHD_MAN) $(VHD) delete /bin/qemu-img || true
	$(VHD_MAN) $(VHD) import $(BUILD)/qemu-img /bin/qemu-img
	$(VHD_MAN) $(VHD) mkdir /usr/share || true
	$(VHD_MAN) $(VHD) mkdir /usr/share/qemu || true
	for f in $(FIRMWARE); do \
		$(VHD_MAN) $(VHD) delete /usr/share/qemu/$$f >/dev/null 2>&1 || true; \
		$(VHD_MAN) $(VHD) import $(SRC)/pc-bios/$$f /usr/share/qemu/$$f || exit 1; done

clean:
	rm -rf $(APP).elf $(WORK)

.PHONY: all install clean
