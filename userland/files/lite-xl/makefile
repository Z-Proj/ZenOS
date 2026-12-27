APP = lite-xl
USERLAND := $(abspath ../..)
SYSROOT := $(USERLAND)/sysroot
T := $(USERLAND)/temp/lite-xl
VHD_MAN ?= ../../../vhd_man
VHD ?= ../../../ZenOS.vhd

CC := clang
HARP_INC := $(USERLAND)/include
TARGET := --sysroot=$(SYSROOT) -isystem $(SYSROOT)/usr/include -m64 -fPIE -mno-red-zone -fno-stack-protector
SDL_CMAKE := -DCMAKE_TOOLCHAIN_FILE=$(USERLAND)/toolchain/zenos.cmake
FT_INC := $(SYSROOT)/usr/include
CFLAGS := $(TARGET) -O2 -w -std=gnu11 -DPCRE2_CODE_UNIT_WIDTH=8 -DPCRE2_STATIC -DHAVE_CONFIG_H \
	-DSUPPORT_UNICODE -DSUPPORT_PCRE2_8 -DLUA_USE_POSIX -DLITE_ARCH_TUPLE=\"x86_64-linux\" \
	-I$(FT_INC) -I$(T)/sdl/include -I$(T)/sdlb/include -I$(T)/sdlb/include-config-/SDL2 -I$(T)/lua \
	-I$(T)/pcre2/src -I$(T)/xl/src

PCRE := auto_possess chartables chkdint compile config context convert dfa_match error extuni find_bracket \
	jit_compile maketables match match_data newline ord2utf pattern_info script_run serialize string_utils \
	study substitute substring tables ucd valid_utf xclass

all: $(APP).elf

define fetch
	git clone -q --depth 1 -b $(3) $(2) $(1)
endef

$(T)/.fetched:
	rm -rf $(T)
	mkdir -p $(T)
	$(call fetch,$(T)/xl,https://github.com/lite-xl/lite-xl,v2.1.7)
	$(call fetch,$(T)/sdl,https://github.com/libsdl-org/SDL,release-2.30.11)
	$(call fetch,$(T)/lua,https://github.com/lua/lua,v5.4.7)
	$(call fetch,$(T)/pcre2,https://github.com/PCRE2Project/pcre2,pcre2-10.44)
	cp $(T)/pcre2/src/config.h.generic $(T)/pcre2/src/config.h
	cp $(T)/pcre2/src/pcre2.h.generic $(T)/pcre2/src/pcre2.h
	cp $(T)/pcre2/src/pcre2_chartables.c.dist $(T)/pcre2/src/pcre2_chartables.c
	sed -i 's|"^(.+)\[/\\\\\]bin$$"|"^(.*)[/\\\\]bin$$"|' $(T)/xl/data/core/start.lua
	sed -i "s/@PROJECT_VERSION@/2.1.7/" $(T)/xl/data/core/start.lua
	touch $@

$(T)/sdlb/libSDL2.a: $(T)/.fetched zen/harpvideo.c
	cp zen/harpvideo.c $(T)/sdl/src/video/dummy/SDL_nullvideo.c
	echo > $(T)/sdl/src/video/dummy/SDL_nullevents.c
	echo > $(T)/sdl/src/video/dummy/SDL_nullframebuffer.c
	cmake -S $(T)/sdl -B $(T)/sdlb $(SDL_CMAKE) -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS="-I$(HARP_INC)" \
		-DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF -DSDL_AUDIO=OFF -DSDL_JOYSTICK=OFF -DSDL_HAPTIC=OFF \
		-DSDL_HIDAPI=OFF -DSDL_SENSOR=OFF -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF -DSDL_VULKAN=OFF -DSDL_X11=OFF \
		-DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF -DSDL_DBUS=OFF -DSDL_IBUS=OFF -DSDL_LIBUDEV=OFF -DSDL_OFFSCREEN=OFF \
		-DSDL_SYSTEM_ICONV=OFF -DSDL_LIBICONV=OFF
	cmake --build $(T)/sdlb --parallel

$(APP).elf: $(T)/sdlb/libSDL2.a
	rm -rf $(T)/obj && mkdir -p $(T)/obj
	set -e; n=0; for f in $(T)/xl/src/*.c $(filter-out %/dirmonitor.c,$(wildcard $(T)/xl/src/api/*.c)) \
		$(T)/xl/src/api/dirmonitor.c $(T)/xl/src/api/dirmonitor/dummy.c \
		$(filter-out %/lua.c %/onelua.c %/ltests.c,$(wildcard $(T)/lua/*.c)) \
		$(foreach p,$(PCRE),$(wildcard $(T)/pcre2/src/pcre2_$(p).c)); do \
		n=$$((n+1)); $(CC) $(CFLAGS) -c $$f -o $(T)/obj/$$n.o; done
	ld.lld -m elf_x86_64 -pie -e _start -z max-page-size=0x1000 \
		-dynamic-linker /usr/lib/ld.so -rpath /usr/lib -L$(SYSROOT)/usr/lib \
		$(SYSROOT)/usr/lib/crti.o $(SYSROOT)/usr/lib/crt0.o $(T)/obj/*.o \
		--start-group $(T)/sdlb/libSDL2.a $(SYSROOT)/usr/lib/libfreetype.a --end-group \
		-l:libc.so -l:libm.so $(SYSROOT)/usr/lib/crtn.o -o $@

install: all
	$(VHD_MAN) $(VHD) delete /bin/$(APP) || true
	$(VHD_MAN) $(VHD) import $(APP).elf /bin/$(APP)
	$(VHD_MAN) $(VHD) mkdir /share || true
	$(VHD_MAN) $(VHD) mkdir /share/lite-xl || true
	cp zen/zenos_shelf.lua $(T)/xl/data/plugins/
	cd $(T)/xl/data && find . -mindepth 1 -type d | sort | while read d; do \
		$(abspath $(VHD_MAN)) $(abspath $(VHD)) mkdir /share/lite-xl/$${d#./} >/dev/null 2>&1 || true; done
	cd $(T)/xl/data && find . -type f | while read f; do \
		$(abspath $(VHD_MAN)) $(abspath $(VHD)) delete /share/lite-xl/$${f#./} >/dev/null 2>&1 || true; \
		$(abspath $(VHD_MAN)) $(abspath $(VHD)) import $$f /share/lite-xl/$${f#./} || exit 1; done

clean:
	rm -rf $(APP).elf $(T)/obj $(T)/sdlb
