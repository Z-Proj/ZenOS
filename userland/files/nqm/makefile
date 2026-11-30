
APP = nqm

NQM_DIR ?= $(abspath ./NqM)
TARGET = x86_64-unknown-linux-gnu

SYSROOT = $(abspath ../../sysroot)
LIBDIR = $(SYSROOT)/usr/lib
TARGET_DIR = $(NQM_DIR)/target/$(TARGET)/release

RUSTFLAGS = --cfg=zenos --check-cfg=cfg(zenos) \
	    -C no-redzone=yes \
	    -C linker=ld.lld \
	    -C linker-flavor=ld.lld \
            -C relocation-model=pic \
            -C link-arg=-m \
            -C link-arg=elf_x86_64 \
            -C link-arg=-pie \
            -C link-arg=-e \
            -C link-arg=_start \
            -C link-arg=-z \
            -C link-arg=max-page-size=0x1000 \
            -C link-arg=--dynamic-linker=/mnt/drv0/usr/lib/ld.so \
            -C link-arg=-rpath \
            -C link-arg=/mnt/drv0/usr/lib \
            -C link-arg=--sysroot=$(SYSROOT) \
            -C link-arg=-L$(LIBDIR) \
            -C link-arg=$(LIBDIR)/crti.o \
            -C link-arg=$(LIBDIR)/crt0.o \
            -C link-arg=-l:libc.so \
            -C link-arg=-l:libm.so \
            -C link-arg=$(LIBDIR)/crtn.o \
            -C link-arg=-z \
            -C link-arg=now \
            -C link-arg=-z \
            -C link-arg=relro

all:
	cd $(NQM_DIR) && RUSTFLAGS="$(RUSTFLAGS)" cargo build --release --target $(TARGET) --bin nqm-run
	cp $(TARGET_DIR)/nqm-run $(APP).elf

install: all
	../../../fat_man ../../../ZenOS.vhd delete /bin/$(APP) || true
	../../../fat_man ../../../ZenOS.vhd import $(APP).elf /bin/$(APP)

clean:
	rm -f $(APP).elf
	cd $(NQM_DIR) && cargo clean --release

.PHONY: all install clean
