NAME := ffmpeg
include ../../toolchain/deplib.mk

FF_VER ?= n6.1.3
VHD_MAN ?= $(ROOT)/vhd_man
VHD ?= $(ROOT)/ZenOS.vhd
SDLP := $(USERLAND_DIR)/temp/ffplay/sdlp

all: $(WORK)/.built

$(WORK)/.src:
	mkdir -p $(WORK)
	curl -fsSL $(GH)/FFmpeg/FFmpeg/archive/refs/tags/$(FF_VER).tar.gz | tar -xz -C $(WORK) --strip-components=1
	sed -i '/if (SDL_Init *(flags))/i\    SDL_setenv("SDL_AUDIODRIVER", "disk", 0);\n    SDL_setenv("SDL_DISKAUDIOFILE", "/dev/dsp", 0);\n    SDL_setenv("SDL_DISKAUDIODELAY", "0", 0);\n    if (!afilters)\n        afilters = av_strdup("aresample=48000,aformat=channel_layouts=stereo");' $(WORK)/fftools/ffplay.c
	touch $@

$(SDLP)/lib/libSDL2.a:
	$(MAKE) -C $(FILES)/ffplay $@

$(WORK)/.built: $(WORK)/.src $(SDLP)/lib/libSDL2.a makefile
	cd $(WORK) && PKG_CONFIG_LIBDIR=$(SDLP)/lib/pkgconfig ./configure --enable-cross-compile \
		--prefix=$(USR) --libdir=$(USR)/lib \
		--target-os=linux --arch=x86_64 --cc=$(TC)/zenos-cc --cxx=$(TC)/zenos-c++ \
		--ar=llvm-ar --ranlib=llvm-ranlib --nm=llvm-nm --strip=llvm-strip \
		--pkg-config=pkg-config --pkg-config-flags=--static \
		--enable-shared --disable-static --enable-pic --disable-doc --disable-network --disable-autodetect \
		--disable-postproc --enable-pthreads --enable-sdl2 --enable-ffplay --extra-cflags=-D_DEFAULT_SOURCE \
		--disable-indev=fbdev --disable-outdev=fbdev --disable-outdev=sdl2
	$(MAKE) -C $(WORK) -j$(JOBS)
	$(MAKE) -C $(WORK) install
	touch $@

install: all
	$(VHD_MAN) $(VHD) mkdir /usr || true
	$(VHD_MAN) $(VHD) mkdir /usr/lib || true
	mkdir -p $(WORK)
	for f in $(USR)/lib/libav*.so.[0-9][0-9] $(USR)/lib/libsw*.so.[0-9] $(USR)/lib/libsw*.so.[0-9][0-9]; do \
		[ -e $$f ] || continue; \
		n=$${f##*/}; \
		llvm-strip -o $(WORK)/stripped $$f || exit 1; \
		$(VHD_MAN) $(VHD) delete /usr/lib/$$n || true; \
		$(VHD_MAN) $(VHD) import $(WORK)/stripped /usr/lib/$$n || exit 1; \
	done
