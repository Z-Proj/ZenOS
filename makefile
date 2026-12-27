# 
# @file : /makefile
# @brief : ZenOS build system - compiles kernel, userspace, mlibc, and creates bootable ISO.
# 
# This file is a part of the Zen (ZenOS)
# Operating System build process, and is
# released under the terms of the MIT
# Licensing : Read LICENSE at the root of
# the repository.
# 
# @copyright (c) 2026
# @author : Rishies2010
# 

ifeq ($(origin CC), default)
CC := clang
endif
ifeq ($(origin LD), undefined)
LD := ld.lld
endif
KERNEL_OPT ?= -O3

CFLAGS = -fno-omit-frame-pointer -Isrc/cpu/uACPI/include -Isrc/drv/net/lwip/include -mcmodel=kernel -m64 \
         -march=x86-64 -mtune=generic \
         -ffreestanding -fno-stack-protector \
         -fno-pie -fno-pic \
         -mno-red-zone \
         -mno-sse -mno-sse2 -mno-mmx -mno-avx \
         -fno-vectorize -fno-slp-vectorize -fno-tree-vectorize \
         -fomit-frame-pointer \
         -DFLANTERM_FB_DISABLE_BUMP_ALLOC \
         -fno-unwind-tables -fno-asynchronous-unwind-tables \
         -Wall -Wextra -Wno-missing-braces \
         $(KERNEL_OPT) -MMD -MP

LDFLAGS = -Wl,-T,linker.ld -fuse-ld=lld \
          -nostdlib -static -Wl,--gc-sections

ASFLAGS = -f elf64

SRC_DIR = src
BUILD_DIR = build
ISO_DIR = iso
USER_DIR = userland
DISK_TOOL = qemu-img
FS ?=
NBD = /dev/nbd0
SUDO = sudo

LIMINE_DIR = limine
LIMINE_BINARIES = $(LIMINE_DIR)/limine-bios.sys $(LIMINE_DIR)/limine-bios-cd.bin $(LIMINE_DIR)/limine-bios-hdd.bin $(LIMINE_DIR)/limine-uefi-cd.bin
LIMINE_EFI = $(LIMINE_DIR)/BOOTX64.EFI
OVMF ?= $(firstword $(wildcard /usr/share/OVMF/OVMF.fd /usr/share/ovmf/OVMF.fd /usr/share/qemu/OVMF.fd /usr/share/OVMF/OVMF_CODE_4M.fd /usr/share/OVMF/OVMF_CODE.fd /usr/share/edk2/ovmf/OVMF_CODE.fd /usr/share/edk2/x64/OVMF_CODE.4m.fd))
QEMU_FW ?=

C_SOURCES = $(shell find $(SRC_DIR) -name "*.c")
ASM_SOURCES = $(shell find $(SRC_DIR) -name "*.asm")

OBJ = $(C_SOURCES:.c=.o) $(ASM_SOURCES:.asm=.o)
DEPS = $(C_SOURCES:.c=.d)

KERNEL = $(BUILD_DIR)/kernel.bin

ISO_IMAGE = ZenOS.iso

all: deps apps vhdman disks $(ISO_IMAGE) mlibc init user

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

%.o: %.asm
	nasm $(ASFLAGS) $< -o $@

$(KERNEL): $(OBJ)
	@mkdir -p $(BUILD_DIR)
	$(CC) $(LDFLAGS) $(OBJ) -o $@

$(ISO_IMAGE): $(KERNEL) $(LIMINE_BINARIES) $(LIMINE_EFI)
	@mkdir -p $(ISO_DIR)/boot $(ISO_DIR)/EFI/BOOT
	cp $(LIMINE_EFI) $(ISO_DIR)/EFI/BOOT/
	cp $(KERNEL) $(ISO_DIR)/boot/
	cp $(SRC_DIR)/boot/limine.conf $(ISO_DIR)/boot/
	cp $(LIMINE_BINARIES) $(ISO_DIR)/boot/
	xorriso -as mkisofs \
		-b boot/limine-bios-cd.bin \
		-R -no-emul-boot -boot-load-size 4 -boot-info-table \
		--efi-boot boot/limine-uefi-cd.bin -efi-boot-part --efi-boot-image \
		--protective-msdos-label \
		-o $(ISO_IMAGE) $(ISO_DIR)
	$(LIMINE_DIR)/limine bios-install $(ISO_IMAGE)

$(LIMINE_DIR)/limine-bios-hdd.bin: $(LIMINE_DIR)/limine tools/limine_hdd.py
	python3 tools/limine_hdd.py $< $@

apps:
	@bash $(USER_DIR)/gen_apps.sh

user:
	@status=0; \
	bash $(USER_DIR)/build_elf.sh || status=1; \
	echo "Syncing files to VHD..."; \
	$(MAKE) sync_vhd || status=1; \
	exit $$status

app:
	@test -n "$(APP)" || { echo "Usage: make app APP=name"; exit 1; }
	bash $(USER_DIR)/build_elf.sh $(APP)

interactive:
	@set -e; \
	ask() { \
		printf '%s [%s]: ' "$$1" "$$2"; \
		read -r ans || ans=; \
		ans=$${ans:-$$2}; \
		case "$$ans" in [yY]*) return 0;; *) return 1;; esac; \
	}; \
	echo "Kernel ISO is always built."; \
	check=0; disk=0; libc=0; ini=0; sync=0; apps=; \
	if ask "Check host dependencies?" n; then check=1; fi; \
	if ask "Create missing disk images?" y; then disk=1; fi; \
	if ask "Build mlibc?" y; then libc=1; fi; \
	if ask "Install init.run?" y; then ini=1; fi; \
	bash $(USER_DIR)/gen_apps.sh; \
	list=$$(sed -n 's/^\([^0-9=][^=]*\)=[yn]$$/\1/p' $(USER_DIR)/apps.sel); \
	i=0; for a in $$list; do i=$$((i+1)); printf '%3d) %-14s' $$i $$a; [ $$((i%4)) -ne 0 ] || echo; done; echo; \
	printf 'Apps: numbers or names, "all" (enabled ones), or empty for none: '; \
	read -r pick || pick=; \
	if [ "$$pick" = all ]; then \
		apps=$$(sed -n 's/=y$$//p' $(USER_DIR)/apps.sel); \
	else \
		for p in $$pick; do \
			case "$$p" in \
				*[!0-9]*) n=$$p;; \
				*) n=$$(echo "$$list" | sed -n "$${p}p");; \
			esac; \
			[ -n "$$n" ] && [ -f "$(USER_DIR)/files/$$n/makefile" ] || { echo "Unknown app: $$p"; exit 1; }; \
			apps="$$apps $$n"; \
		done; \
	fi; \
	if ask "Sync sysroot to VHD?" y; then sync=1; fi; \
	if [ -n "$$apps" ] && [ ! -e $(USER_DIR)/sysroot/usr/lib/libc.so ]; then libc=1; fi; \
	if [ -n "$$apps" ] || [ $$libc = 1 ] || [ $$ini = 1 ] || [ $$sync = 1 ]; then \
		vhd=1; [ -f ZenOS.vhd ] || disk=1; \
	else vhd=0; fi; \
	[ $$check = 0 ] || $(MAKE) deps; \
	[ $$vhd = 0 ] || $(MAKE) vhdman; \
	[ $$disk = 0 ] || $(MAKE) disks; \
	$(MAKE) $(ISO_IMAGE); \
	[ $$libc = 0 ] || $(MAKE) mlibc; \
	[ $$ini = 0 ] || $(MAKE) init; \
	status=0; \
	[ -z "$$apps" ] || bash $(USER_DIR)/build_elf.sh $$apps || status=1; \
	[ $$sync = 0 ] || $(MAKE) sync_vhd || status=1; \
	exit $$status

init:
	@printf "/bin/harp\n/bin/welcome\n# /bin/ash" > init.run
	./vhd_man ZenOS.vhd mkdir /sys
	./vhd_man ZenOS.vhd import init.run /sys/init.run
	@rm init.run
	@echo "init.run imported successfully."

sync_vhd:
	@bash $(USER_DIR)/sync_vhd.sh

help:
	@echo "The ZenOS Project - Makefile Help Menu"
	@echo "Available commands:"
	@echo "  make all       : Build the entire OS, userspace and initialize."
	@echo "  make $(ISO_IMAGE) : Build just the kernel."
	@echo "  make user      : Build userspace and import to disk."
	@echo "  make app APP=x : Build one app and its dependencies."
	@echo "  make interactive : Choose what to build."
	@echo "  make sync_vhd  : Sync the local sysroot to ZenOS.vhd."
	@echo "  make qemu      : Run the OS in QEMU (BIOS)."
	@echo "  make qemu-uefi : Run the OS in QEMU with OVMF (UEFI)."
	@echo "  make run       : Run in VBox (Requires you to set up a VM called ZenOS in VBox)."
	@echo "  make clean     : Clean all build files (Doesn't affect $(ISO_IMAGE) / ZenOS.vhd)."
	@echo "  make funcs     : Generate a text file with all the functions defined in ZenOS"
	@echo "  make deps      : Check whether you have tools required to build ZenOS"
	@echo "  make mlibc     : Build mlibc and install into sysroot + VHD."

funcs:
	@ctags -R --languages=C --c-kinds=f src && \
	sed -n 's@^[^\t]*\t[^\t]*\t/\^\(.*\)\$$/;".*@\1;@p' tags | \
	grep -v '^static ' | \
	sed -E 's/\s*\{\s*;$$/;/; s/\s*\{$$/;/; s/^\s*([^;]+)\($$/\1;/;' | \
	sort -u > funcs.txt
	rm tags
	@echo "✓ Generated funcs.txt"

vhdman:
	$(CC) -O2 vhd_man.c \
	src/drv/disk/fatfs/ff.c \
	src/drv/disk/fatfs/ffunicode.c \
	-Isrc/drv/disk/fatfs \
	-DFF_FS_REENTRANT=0 \
	-DFF_USE_LFN=2 \
	-DFF_MAX_LFN=255 \
	tools/extfs.c src/drv/disk/ext/lwext4/src/*.c \
	-Isrc/drv/disk/ext/lwext4/include \
	-w -o vhd_man 2>&1

disks:
	@set -e; \
	create_disk() { \
		file="$$1"; size="$$2"; label="$$3"; fs="$$4"; \
		if [ -f "$$file" ]; then \
			echo "$$file already exists. Skipping."; \
			return; \
		fi; \
		if [ -z "$$fs" ]; then \
			printf 'Filesystem for %s [ext4/fat] (ext4): ' "$$file"; \
			read -r fs || fs=; fs=$${fs:-ext4}; \
		fi; \
		case "$$fs" in ext4|fat) ;; *) echo "Unknown filesystem: $$fs"; exit 1;; esac; \
		echo "Creating $$file ($$size)..."; \
		tmp="$$file.tmp"; \
		rm -f "$$tmp"; \
		$(DISK_TOOL) create -f vpc "$$tmp" "$$size"; \
		$(SUDO) qemu-nbd --connect=$(NBD) "$$tmp"; \
		trap '$(SUDO) qemu-nbd --disconnect $(NBD) >/dev/null 2>&1 || true; rm -f "$$tmp"' EXIT; \
		$(SUDO) wipefs -a $(NBD); \
		if [ "$$fs" = ext4 ]; then \
			$(SUDO) mkfs.ext4 -F -q -O '^metadata_csum,^metadata_csum_seed,^orphan_file' -L "$$label" $(NBD); \
		else \
			$(SUDO) mkfs.fat -F 32 -I -n "$$label" $(NBD); \
		fi; \
		$(SUDO) qemu-nbd --disconnect $(NBD); \
		trap - EXIT; \
		mv "$$tmp" "$$file"; \
		echo "$$file created successfully."; \
	}; \
	if [ ! -f ZenOS.vhd ] || [ ! -f Storage.vhd ]; then \
		$(SUDO) modprobe nbd; \
	fi; \
	create_disk ZenOS.vhd 8G ZENOS "$(FS)"; \
	create_disk Storage.vhd 16G STORAGE "$(FS)"

clean:
	rm -rf $(OBJ) $(DEPS) $(KERNEL) $(ISO_IMAGE) $(ISO_DIR) $(BUILD_DIR) src/cpu/ap.bin

deps:
	@echo "Checking ZenOS build dependencies..."
	@missing=0; \
	check() { \
		if command -v $$1 >/dev/null 2>&1; then \
			printf "  [OK]      %s\n" $$1; \
		else \
			printf "  [NO] %s\n" $$1; \
			missing=1; \
		fi; \
	}; \
	check clang; \
	check ld.lld; \
	check nasm; \
	check xorriso; \
	check qemu-system-x86_64; \
	check gdb; \
	check socat; \
	check basename; \
	check ninja; \
	check meson; \
	check rm; \
	check cargo; \
	check python3; \
	check bison; \
	check flex; \
	check gperf; \
	check make; \
	check cc; \
	check git; \
	check curl; \
	check perl; \
	check patch; \
	check strip; \
	check objcopy; \
	check llvm-ar; \
	check pkg-config; \
	check cmake; \
	check ruby; \
	check unifdef; \
	check glib-compile-resources; \
	check glib-genmarshal; \
	check glib-mkenums; \
	check llvm-ranlib; \
	check llvm-strip; \
	check tar; \
	check xz; \
	check bzip2; \
	check magick; \
	check convert; \
	check identify; \
	checklib() { \
		if pkg-config --exists $$1 >/dev/null 2>&1; then \
			printf "  [OK]      %s (dev headers)\n" $$1; \
		else \
			printf "  [NO] %s (dev headers)\n" $$1; \
			missing=1; \
		fi; \
	}; \
	checkpy() { \
		if python3 -c "import $$1" >/dev/null 2>&1; then \
			printf "  [OK]      %s (python module)\n" $$1; \
		else \
			printf "  [NO] %s (python module)\n" $$1; \
			missing=1; \
		fi; \
	}; \
	checkpm() { \
		if perl -M$$1 -e1 >/dev/null 2>&1; then \
			printf "  [OK]      %s (perl module)\n" $$1; \
		else \
			printf "  [NO] %s (perl module)\n" $$1; \
			missing=1; \
		fi; \
	}; \
	for m in bigint English FindBin Class::Struct Data::Dumper File::Basename File::Path File::Spec \
		Getopt::Long IO::File IPC::Open2 IPC::Open3 List::Util Storable Symbol Text::ParseWords; do \
		checkpm $$m; \
	done; \
	checkpy mako; \
	checkpy yaml; \
	checkpy packaging; \
	checkpy distlib; \
	checklib libpng; \
	checklib zlib; \
	if [ $$missing -ne 0 ]; then \
		echo ""; \
		echo "Some dependencies are missing."; \
		echo "Please install them before building ZenOS."; \
		exit 1; \
	else \
		echo ""; \
		echo "All dependencies satisfied."; \
	fi

qemu:
	qemu-system-x86_64 \
	$(QEMU_FW) \
	-cdrom ZenOS.iso \
	-audiodev pa,id=snd0 \
	-machine pcspk-audiodev=snd0 \
	-m 4G \
	-drive file=ZenOS.vhd,if=ide,index=0 \
	-drive file=Storage.vhd,if=ide,index=1 \
	-boot d \
	-smp 4 \
	-serial stdio \
	-netdev user,id=net0 \
	-display sdl,grab-mod=rctrl \
	-device e1000,netdev=net0 \
	-enable-kvm \
	-cpu host \
	-device qemu-xhci,id=xhci \
	-device sb16,audiodev=snd0 \
	-device usb-kbd,bus=xhci.0 \
	-device usb-mouse,bus=xhci.0

qemu-uefi:
	@test -n "$(OVMF)" || { echo "OVMF firmware not found, set OVMF=pathtoOVMF.fd"; exit 1; }
	$(MAKE) qemu QEMU_FW="-bios $(OVMF)"

qemuExtended:
	qemu-system-x86_64 \
	-cdrom ZenOS.iso \
	-audiodev pa,id=snd0 \
	-machine pcspk-audiodev=snd0 \
	-m 8192M \
	-drive file=ZenOS.vhd,if=ide,index=0 \
	-drive file=Storage.vhd,if=ide,index=1 \
	-boot d \
	-smp 8 \
	-serial stdio \
	-netdev user,id=net0 \
	-display sdl,grab-mod=rctrl \
	-device e1000,netdev=net0 \
	-enable-kvm \
	-cpu host \
	-device qemu-xhci,id=xhci \
	-device sb16,audiodev=snd0 \
	-device ac97,audiodev=snd0 \
	-device usb-kbd,bus=xhci.0 \
	-device usb-mouse,bus=xhci.0


qemuUltra:
	qemu-system-x86_64 \
	-cdrom ZenOS.iso \
	-audiodev pa,id=snd0 \
	-machine pcspk-audiodev=snd0 \
	-m 16384M \
	-drive file=ZenOS.vhd,if=ide,index=0 \
	-drive file=Storage.vhd,if=ide,index=1 \
	-boot d \
	-smp 16 \
	-serial stdio \
	-netdev user,id=net0 \
	-display sdl,grab-mod=rctrl \
	-device e1000,netdev=net0 \
	-enable-kvm \
	-cpu host \
	-device qemu-xhci,id=xhci \
	-device sb16,audiodev=snd0 \
	-device ac97,audiodev=snd0 \
	-device usb-kbd,bus=xhci.0 \
	-device usb-mouse,bus=xhci.0 \
	-vga none -device VGA,edid=on,xres=3840,yres=2160,vgamem_mb=64

stop:
	VBoxManage controlvm "ZenOS" poweroff

vbox:
	virtualboxvm --startvm "ZenOS" & sleep 3 && socat - UNIX-CONNECT:/tmp/zenos

gdb:
	gdb build/kernel.bin

mlibc:
	@echo "Building mlibc (shared)..."
	@if [ ! -d mlibc-build-zenos-shared ]; then \
		meson setup mlibc-build-zenos-shared mlibc \
			--cross-file mlibc/cross-zenos-x86_64.ini \
			-Ddefault_library=shared \
			-Dno_headers=false \
			-Dlinux_kernel_headers=true \
			-Dlinux_option=disabled \
			-Dposix_option=enabled \
			-Dglibc_option=enabled \
			-Dbsd_option=enabled \
			"-Ddefault_library_paths=['/lib','/usr/lib']"; \
	fi
	meson configure mlibc-build-zenos-shared -Dglibc_option=enabled -Dbsd_option=enabled >/dev/null
	ninja -C mlibc-build-zenos-shared
	@echo "Building mlibc (static)..."
	@if [ ! -d mlibc-build-zenos-static ]; then \
		meson setup mlibc-build-zenos-static mlibc \
			--cross-file mlibc/cross-zenos-x86_64.ini \
			-Ddefault_library=static \
			-Dno_headers=false \
			-Dlinux_kernel_headers=true \
			-Dlinux_option=disabled \
			-Dposix_option=enabled \
			-Dglibc_option=enabled \
			-Dbsd_option=enabled \
			"-Ddefault_library_paths=['/lib','/usr/lib']"; \
	fi
	meson configure mlibc-build-zenos-static -Dglibc_option=enabled -Dbsd_option=enabled >/dev/null
	ninja -C mlibc-build-zenos-static
	$(USER_DIR)/install_mlibc.sh

.PHONY: user app interactive apps all clean run qemu qemu-uefi out stop gdb vhdman funcs mlibc disks vbox qemuExtended help deps init sync_vhd

src/drv/disk/ext/%.o: CFLAGS += -w -Isrc/drv/disk/ext/lwext4/include -Isrc/drv/disk/ext/compat

src/libk/string.o: CFLAGS += -fno-builtin-memcpy -fno-builtin-memmove -fno-builtin-memset -fno-builtin-memcmp -fno-builtin-memchr

-include $(DEPS)
