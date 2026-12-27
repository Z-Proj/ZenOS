SDL_USERLAND := $(dir $(lastword $(MAKEFILE_LIST)))
SDL_USERLAND := $(abspath $(SDL_USERLAND))
SDL_DIR := $(SDL_USERLAND)/temp/sdl2-gles
SDL_PREFIX := $(SDL_DIR)/prefix
SDL_LIB := $(SDL_PREFIX)/lib/libSDL2.a
SDL_TOOLCHAIN ?= $(SDL_USERLAND)/toolchain/zenos.cmake

$(SDL_LIB): $(SDL_USERLAND)/files/lite-xl/zen/harpvideo.c $(SDL_USERLAND)/files/lite-xl/zen/harpaudio.c $(SDL_USERLAND)/include/harp_api.h
	rm -rf $(SDL_DIR)
	git clone -q --depth 1 -b release-2.30.11 https://github.com/libsdl-org/SDL $(SDL_DIR)/src
	cp $< $(SDL_DIR)/src/src/video/dummy/SDL_nullvideo.c
	cp $(word 2,$^) $(SDL_DIR)/src/src/audio/dummy/SDL_dummyaudio.c
	echo > $(SDL_DIR)/src/src/video/dummy/SDL_nullevents.c
	echo > $(SDL_DIR)/src/src/video/dummy/SDL_nullframebuffer.c
	cmake -S $(SDL_DIR)/src -B $(SDL_DIR)/build -DCMAKE_TOOLCHAIN_FILE=$(SDL_TOOLCHAIN) -DCMAKE_BUILD_TYPE=Release \
		-DCMAKE_INSTALL_PREFIX=$(SDL_PREFIX) -DCMAKE_INSTALL_LIBDIR=lib \
		-DCMAKE_C_FLAGS="-I$(SDL_USERLAND)/include -DHARP_GLES -DSDL_VIDEO_OPENGL_ES2=1" \
		-DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF -DSDL_AUDIO=ON -DSDL_ALSA=OFF -DSDL_OSS=OFF -DSDL_JACK=OFF -DSDL_PIPEWIRE=OFF -DSDL_PULSEAUDIO=OFF \
		-DSDL_SNDIO=OFF -DSDL_DISKAUDIO=OFF -DSDL_DUMMYAUDIO=ON -DSDL_PTHREADS=ON -DSDL_JOYSTICK=OFF -DSDL_HAPTIC=OFF \
		-DSDL_HIDAPI=OFF -DSDL_SENSOR=OFF -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF -DSDL_VULKAN=OFF -DSDL_X11=OFF \
		-DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF -DSDL_DBUS=OFF -DSDL_IBUS=OFF -DSDL_LIBUDEV=OFF -DSDL_OFFSCREEN=OFF \
		-DSDL_SYSTEM_ICONV=OFF -DSDL_LIBICONV=OFF
	cmake --build $(SDL_DIR)/build --parallel
	cmake --install $(SDL_DIR)/build
