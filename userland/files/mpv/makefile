NAME := mpv
include ../../toolchain/deplib.mk

MPV_VER ?= v0.35.1
ASS_VER ?= 0.17.4
FRIBIDI_VER ?= v1.0.16
FATMAN ?= $(ROOT)/fat_man
VHD ?= $(ROOT)/ZenOS.vhd
MPV := $(WORK)/mpv
ASS := $(WORK)/libass
FRIBIDI := $(WORK)/fribidi
PFX := $(WORK)/prefix
SDLP := $(USERLAND_DIR)/temp/ffplay/sdlp
CROSS := $(WORK)/cross.ini
PC := $(PFX)/lib/pkgconfig:$(SDLP)/lib/pkgconfig:$(USR)/lib/pkgconfig
MESON := PKG_CONFIG_LIBDIR=$(PC) meson setup --cross-file $(CROSS) --buildtype=release \
	--default-library=static --wrap-mode=nofallback -Dprefer_static=true

get = mkdir -p $(2) && curl -fsSL $(GH)/$(1)/archive/refs/tags/$(3).tar.gz | tar -xz -C $(2) --strip-components=1

all: $(MPV)/build/mpv

$(WORK)/.src:
	$(call get,mpv-player/mpv,$(MPV),$(MPV_VER))
	$(call get,libass/libass,$(ASS),$(ASS_VER))
	$(call get,fribidi/fribidi,$(FRIBIDI),$(FRIBIDI_VER))
	sed -i '/if (SDL_InitSubSystem(SDL_INIT_AUDIO))/i\    SDL_setenv("SDL_AUDIODRIVER", "disk", 0);\n    SDL_setenv("SDL_DISKAUDIOFILE", "/dev/dsp", 0);\n    SDL_setenv("SDL_DISKAUDIODELAY", "0", 0);' $(MPV)/audio/out/ao_sdl.c
	touch $@

$(CROSS): ../16-harfbuzz/cross.ini.in $(WORK)/.src
	sed -e 's|@CC@|$(TC)/zenos-cc|g' -e 's|@CXX@|$(TC)/zenos-c++|g' -e 's|@USR@|$(USR)|g' $< > $@
	sed -i "s|^pkg_config_libdir = .*|pkg_config_libdir = ['$(PFX)/lib/pkgconfig', '$(SDLP)/lib/pkgconfig', '$(USR)/lib/pkgconfig']|" $@

$(USR)/lib/libharfbuzz.a:
	$(MAKE) -C $(FILES)/16-harfbuzz

$(USR)/lib/libz.a:
	$(MAKE) -C $(FILES)/07-glib zlib

$(SDLP)/lib/libSDL2.a:
	$(MAKE) -C $(FILES)/ffplay $@

$(USR)/lib/libavcodec.so:
	$(MAKE) -C $(FILES)/35-ffmpeg

$(PFX)/lib/libfribidi.a: $(CROSS)
	rm -rf $(FRIBIDI)/build
	$(MESON) --prefix=$(PFX) --libdir=lib -Ddocs=false -Dtests=false -Dbin=false $(FRIBIDI)/build $(FRIBIDI)
	ninja -C $(FRIBIDI)/build install

$(PFX)/lib/libass.a: $(PFX)/lib/libfribidi.a $(USR)/lib/libharfbuzz.a
	rm -rf $(ASS)/build
	$(MESON) --prefix=$(PFX) --libdir=lib -Dfontconfig=disabled -Drequire-system-font-provider=false \
		-Dasm=disabled -Dtest=disabled -Dcompare=disabled -Dprofile=disabled -Dfuzz=disabled \
		-Dcheckasm=disabled -Dlibunibreak=disabled $(ASS)/build $(ASS)
	ninja -C $(ASS)/build install

$(MPV)/build/mpv: $(USR)/lib/libavcodec.so $(PFX)/lib/libass.a $(SDLP)/lib/libSDL2.a $(USR)/lib/libz.a zen_main.c makefile
	rm -rf $(MPV)/build
	cp zen_main.c $(MPV)/osdep/main-fn-unix.c
	$(MESON) --prefix=/usr --sysconfdir=/etc -Dc_args="-D_DEFAULT_SOURCE -I$(USERLAND_DIR)/include" \
		-Dc_link_args="-L$(USR)/lib -Wl,--start-group,-lc++,-lc++abi,-lunwind,--end-group" \
		-Dsdl2=enabled -Dsdl2-video=enabled -Dsdl2-audio=enabled -Dsdl2-gamepad=disabled \
		-Dgl=disabled -Dlua=disabled -Djavascript=disabled -Dx11=disabled -Dwayland=disabled \
		-Ddrm=disabled -Dvulkan=disabled -Dlibplacebo=disabled -Dalsa=disabled -Diconv=disabled \
		-Duchardet=disabled -Dlibarchive=disabled -Dlcms2=disabled -Djpeg=disabled \
		-Dmanpage-build=disabled $(MPV)/build $(MPV)
	ninja -C $(MPV)/build

install: all
	$(MAKE) -C $(FILES)/35-ffmpeg install
	llvm-strip -o $(WORK)/stripped $(MPV)/build/mpv
	$(FATMAN) $(VHD) mkdir /bin || true
	$(FATMAN) $(VHD) mkdir /etc || true
	$(FATMAN) $(VHD) mkdir /etc/mpv || true
	$(FATMAN) $(VHD) delete /bin/mpv || true
	$(FATMAN) $(VHD) import $(WORK)/stripped /bin/mpv
	$(FATMAN) $(VHD) delete /etc/mpv/mpv.conf || true
	$(FATMAN) $(VHD) import mpv.conf /etc/mpv/mpv.conf
	$(FATMAN) $(VHD) delete /etc/mpv/subfont.ttf || true
	$(FATMAN) $(VHD) import $(FILES)/harp/assets/fonts/default.ttf /etc/mpv/subfont.ttf
