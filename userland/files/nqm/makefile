
APP = nqm

NQM_DIR ?= $(abspath ./NqM)
# Hardware-float target. x86_64-unknown-none is SOFT-FLOAT without SSE: every f32 operation becomes a software
# routine (that is what made nqm ~100x slower than on Linux) and it cannot compile SIMD code. The linux-gnu
# target only provides the precompiled core/alloc with SSE2; nothing Linux-specific is used, `--cfg=zenos`
# selects the ZenOS code paths and the link line below is still your own mlibc sysroot.
TARGET = x86_64-unknown-linux-gnu

SYSROOT = $(abspath ../../sysroot)
LIBDIR = $(SYSROOT)/usr/lib
TARGET_DIR = $(NQM_DIR)/target/$(TARGET)/release

# Add NQM_FEATURES=zenos-threads once ZenOS mlibc has pthread_create/sched_yield/nanosleep.
NQM_FEATURES ?=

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
	cd $(NQM_DIR) && RUSTFLAGS="$(RUSTFLAGS)" cargo build --release --target $(TARGET) --bin nqm-run $(if $(NQM_FEATURES),--features $(NQM_FEATURES))
	cp $(TARGET_DIR)/nqm-run $(APP).elf

install: all
	../../../fat_man ../../../ZenOS.vhd delete /bin/$(APP) || true
	../../../fat_man ../../../ZenOS.vhd import $(APP).elf /bin/$(APP)

clean:
	rm -f $(APP).elf
	cd $(NQM_DIR) && cargo clean --release

.PHONY: all install clean
