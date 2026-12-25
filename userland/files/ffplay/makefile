NAME := ffplay
include ../../toolchain/deplib.mk

FF_VER ?= n7.1.6
SDL_VER ?= release-2.30.11
FATMAN ?= $(ROOT)/fat_man
VHD ?= $(ROOT)/ZenOS.vhd
FF := $(WORK)/ffmpeg
SDL := $(WORK)/sdl
SDLB := $(WORK)/sdlb
SDLP := $(WORK)/sdlp
HARPVIDEO := $(FILES)/lite-xl/zen/harpvideo.c
BINS := ffmpeg ffprobe ffplay
SDL_OFF := JOYSTICK HAPTIC HIDAPI SENSOR OPENGL OPENGLES VULKAN X11 WAYLAND KMSDRM DBUS IBUS LIBUDEV OFFSCREEN \
	SYSTEM_ICONV LIBICONV OSS ALSA PULSEAUDIO PIPEWIRE JACK SNDIO NAS

all: $(FF)/.built

$(WORK)/.src:
	mkdir -p $(FF) $(SDL)
	curl -fsSL $(GH)/FFmpeg/FFmpeg/archive/refs/tags/$(FF_VER).tar.gz | tar -xz -C $(FF) --strip-components=1
	curl -fsSL $(GH)/libsdl-org/SDL/archive/refs/tags/$(SDL_VER).tar.gz | tar -xz -C $(SDL) --strip-components=1
	sed -i '/if (SDL_Init *(flags))/i\    SDL_setenv("SDL_AUDIODRIVER", "disk", 0);\n    SDL_setenv("SDL_DISKAUDIOFILE", "/dev/dsp", 0);\n    SDL_setenv("SDL_DISKAUDIODELAY", "0", 0);\n    if (!afilters)\n        afilters = av_strdup("aresample=48000,aformat=channel_layouts=stereo");' $(FF)/fftools/ffplay.c
	touch $@

$(SDLP)/lib/libSDL2.a: $(WORK)/.src $(HARPVIDEO)
	cp $(HARPVIDEO) $(SDL)/src/video/dummy/SDL_nullvideo.c
	echo > $(SDL)/src/video/dummy/SDL_nullevents.c
	echo > $(SDL)/src/video/dummy/SDL_nullframebuffer.c
	cmake -S $(SDL) -B $(SDLB) -DCMAKE_TOOLCHAIN_FILE=$(TC)/zenos.cmake -DCMAKE_BUILD_TYPE=Release \
		-DCMAKE_INSTALL_PREFIX=$(SDLP) -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_C_FLAGS="-I$(USERLAND_DIR)/include" \
		-DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF -DSDL_AUDIO=ON -DSDL_DISKAUDIO=ON \
		$(foreach o,$(SDL_OFF),-DSDL_$(o)=OFF)
	cmake --build $(SDLB) -j$(JOBS)
	cmake --install $(SDLB)

$(FF)/.built: $(SDLP)/lib/libSDL2.a
	cd $(FF) && PKG_CONFIG_LIBDIR=$(SDLP)/lib/pkgconfig ./configure --enable-cross-compile \
		--target-os=linux --arch=x86_64 --cc=$(TC)/zenos-cc --cxx=$(TC)/zenos-c++ \
		--ar=llvm-ar --ranlib=llvm-ranlib --nm=llvm-nm --strip=llvm-strip \
		--pkg-config=pkg-config --pkg-config-flags=--static \
		--enable-static --disable-shared --enable-pic --disable-doc --disable-network --disable-autodetect \
		--enable-pthreads --enable-sdl2 --enable-ffplay --extra-cflags=-D_DEFAULT_SOURCE --disable-indev=fbdev --disable-outdev=fbdev
	$(MAKE) -C $(FF) -j$(JOBS)
	touch $@

install: all
	$(FATMAN) $(VHD) mkdir /bin || true
	for b in $(BINS); do \
		llvm-strip -o $(WORK)/stripped $(FF)/$$b || exit 1; \
		$(FATMAN) $(VHD) delete /bin/$$b || true; \
		$(FATMAN) $(VHD) import $(WORK)/stripped /bin/$$b || exit 1; \
	done
