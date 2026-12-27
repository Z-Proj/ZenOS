NAME := ffplay
include ../../toolchain/deplib.mk

SDL_VER ?= release-2.30.11
VHD_MAN ?= $(ROOT)/vhd_man
VHD ?= $(ROOT)/ZenOS.vhd
FF := $(USERLAND_DIR)/temp/ffmpeg
SDL := $(WORK)/sdl
SDLB := $(WORK)/sdlb
SDLP := $(WORK)/sdlp
HARPVIDEO := $(FILES)/lite-xl/zen/harpvideo.c
BINS := ffmpeg ffprobe ffplay
SDL_OFF := JOYSTICK HAPTIC HIDAPI SENSOR OPENGL OPENGLES VULKAN X11 WAYLAND KMSDRM DBUS IBUS LIBUDEV OFFSCREEN \
	SYSTEM_ICONV LIBICONV OSS ALSA PULSEAUDIO PIPEWIRE JACK SNDIO NAS

all:
	$(MAKE) -C $(FILES)/35-ffmpeg

$(WORK)/.src:
	mkdir -p $(SDL)
	curl -fsSL $(GH)/libsdl-org/SDL/archive/refs/tags/$(SDL_VER).tar.gz | tar -xz -C $(SDL) --strip-components=1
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

install: all
	$(MAKE) -C $(FILES)/35-ffmpeg install
	$(VHD_MAN) $(VHD) mkdir /bin || true
	for b in $(BINS); do \
		llvm-strip -o $(WORK)/stripped $(FF)/$$b || exit 1; \
		$(VHD_MAN) $(VHD) delete /bin/$$b || true; \
		$(VHD_MAN) $(VHD) import $(WORK)/stripped /bin/$$b || exit 1; \
	done
