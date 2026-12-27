APP      = netsurf
HERE    := $(abspath .)
ROOT    := $(abspath ../../..)
SYSROOT ?= $(ROOT)/userland/sysroot
NS_PREFIX ?= $(ROOT)/userland/temp/nsprefix
NS_WORK ?= $(ROOT)/userland/temp/nswork
VHD_MAN  ?= $(ROOT)/vhd_man
VHD     ?= $(ROOT)/ZenOS.vhd
NS_SRC  := $(NS_WORK)/netsurf
STAGE   := $(NS_WORK)/stage
CABUNDLE := $(NS_WORK)/ca-bundle.pem
DEPS_STAMP := $(NS_WORK)/.deps-stamp
ZLIB_STAMP := $(NS_PREFIX)/lib/libz.a
CURL_STAMP := $(SYSROOT)/usr/lib/libcurl.a
FT_STAMP := $(NS_PREFIX)/lib/pkgconfig/freetype2.pc
NSGB_STAMP := $(NS_WORK)/hosttools/bin/nsgenbind
NS_JS ?= YES
NS_REAL_IMG ?= YES
export NS_REAL_IMG
WEBDEPS_STAMP := $(addprefix $(SYSROOT)/usr/lib/,libpng16.a libjpeg.a libwebp.a)
NS_SVG ?= YES
export NS_SVG
export NS_DEPS_STAMP := $(DEPS_STAMP)
export PATH := $(NS_WORK)/hosttools/bin:$(PATH)
FONT_SANS := $(ROOT)/userland/files/harp/assets/fonts/default.ttf
FONT_MONO := $(ROOT)/userland/files/console/monospace.ttf

export SYSROOT NS_PREFIX NS_WORK
export PATH := $(ROOT)/userland/toolchain/bin:$(PATH)
export ZEN_USR := $(SYSROOT)/usr
export ZEN_SYSROOT := $(SYSROOT)
export ZEN_PREFIX := $(NS_PREFIX)
export PKG_CONFIG_PATH := $(NS_PREFIX)/lib/pkgconfig
export PKG_CONFIG_LIBDIR := $(NS_PREFIX)/lib/pkgconfig:$(SYSROOT)/usr/lib/pkgconfig

NS_OPTS := TARGET=framebuffer HOST=linux PREFIX=/netsurf DESTDIR=$(STAGE) \
	CC=$(HERE)/zcc BUILD_CC=cc \
	NETSURF_FB_FONTLIB=freetype NETSURF_FB_FONTPATH=/netsurf/share/fonts \
	NETSURF_FB_FONT_SANS_SERIF=sans.ttf NETSURF_FB_FONT_SANS_SERIF_BOLD=sans.ttf \
	NETSURF_FB_FONT_SANS_SERIF_ITALIC=sans.ttf NETSURF_FB_FONT_SANS_SERIF_ITALIC_BOLD=sans.ttf \
	NETSURF_FB_FONT_SERIF=sans.ttf NETSURF_FB_FONT_SERIF_BOLD=sans.ttf \
	NETSURF_FB_FONT_MONOSPACE=mono.ttf NETSURF_FB_FONT_MONOSPACE_BOLD=mono.ttf \
	NETSURF_FB_FONT_CURSIVE=sans.ttf NETSURF_FB_FONT_FANTASY=sans.ttf NETSURF_FB_RESPATH=/netsurf/share/netsurf/ \
	NETSURF_USE_CURL=YES NETSURF_USE_OPENSSL=NO NETSURF_USE_JPEG=$(NS_REAL_IMG) NETSURF_USE_JPEGXL=NO \
	NETSURF_USE_PNG=$(NS_REAL_IMG) NETSURF_USE_WEBP=$(NS_REAL_IMG) NETSURF_USE_DUKTAPE=$(NS_JS) NETSURF_USE_VIDEO=NO \
	NETSURF_USE_HARU_PDF=NO NETSURF_USE_NSSVG=$(NS_SVG) NETSURF_USE_ROSPRITE=NO \
	NETSURF_USE_BMP=YES NETSURF_USE_GIF=YES NETSURF_USE_NSPSL=YES NETSURF_USE_NSLOG=YES \
	NETSURF_USE_LIBICONV_PLUG=YES NETSURF_USE_UTF8PROC=NO NETSURF_LOG_LEVEL=WARNING \
	NETSURF_FS_BACKING_STORE=YES

all: $(APP)

$(SYSROOT)/usr/lib/libpng16.a:
	$(MAKE) -C $(HERE)/../09-libpng install

$(SYSROOT)/usr/lib/libjpeg.a:
	$(MAKE) -C $(HERE)/../10-libjpeg install

$(SYSROOT)/usr/lib/libwebp.a:
	$(MAKE) -C $(HERE)/../11-libwebp install

$(ZLIB_STAMP): $(if $(filter YES,$(NS_REAL_IMG)),$(WEBDEPS_STAMP))
	$(HERE)/build-zlib.sh

$(FT_STAMP):
	$(HERE)/build-freetype.sh

$(DEPS_STAMP): $(ZLIB_STAMP) $(FT_STAMP)
	$(HERE)/build-deps.sh

$(CURL_STAMP):
	$(MAKE) -C $(HERE)/../36-libcurl

$(NSGB_STAMP): $(DEPS_STAMP)
	$(HERE)/build-nsgenbind.sh

$(NS_SRC)/Makefile:
	mkdir -p $(NS_WORK)
	[ -d $(NS_SRC)/.git ] || git -c advice.detachedHead=false clone -q --depth 1 https://github.com/netsurf-browser/netsurf $(NS_SRC)

$(CABUNDLE):
	mkdir -p $(NS_WORK)
	[ -f $@ ] || curl -fsSL -o $@ https://curl.se/ca/cacert.pem

$(APP): $(DEPS_STAMP) $(CURL_STAMP) $(if $(filter YES,$(NS_JS)),$(NSGB_STAMP)) $(NS_SRC)/Makefile $(CABUNDLE)
	$(HERE)/apply-ns.sh $(NS_SRC)
	rm -rf $(STAGE)
	$(MAKE) -C $(NS_SRC) $(NS_OPTS) -j$$(nproc)
	$(MAKE) -C $(NS_SRC) $(NS_OPTS) install

install: $(APP)
	$(VHD_MAN) $(VHD) mkdir /bin || true
	$(VHD_MAN) $(VHD) mkdir /certs || true
	$(VHD_MAN) $(VHD) mkdir /netsurf || true
	cd $(STAGE)/netsurf && find . -type d ! -name . | sort | while read d; do \
		$(VHD_MAN) $(VHD) mkdir "/netsurf/$${d#./}" || true; done
	cd $(STAGE)/netsurf && find share -type f | while read f; do \
		$(VHD_MAN) $(VHD) delete "/netsurf/$$f" || true; \
		$(VHD_MAN) $(VHD) import "$$f" "/netsurf/$$f"; done
	$(VHD_MAN) $(VHD) delete /netsurf/share/netsurf/welcome.html || true
	$(VHD_MAN) $(VHD) import ZenOS_welcome.html /netsurf/share/netsurf/welcome.html || true
	$(VHD_MAN) $(VHD) mkdir /netsurf/data || true
	$(VHD_MAN) $(VHD) mkdir /netsurf/cache || true
	$(VHD_MAN) $(VHD) mkdir /netsurf/share/fonts || true
	$(VHD_MAN) $(VHD) delete /netsurf/share/fonts/sans.ttf || true
	$(VHD_MAN) $(VHD) import $(FONT_SANS) /netsurf/share/fonts/sans.ttf
	$(VHD_MAN) $(VHD) delete /netsurf/share/fonts/mono.ttf || true
	$(VHD_MAN) $(VHD) import $(FONT_MONO) /netsurf/share/fonts/mono.ttf
	$(VHD_MAN) $(VHD) delete /netsurf/share/netsurf/Choices || true
	$(VHD_MAN) $(VHD) import $(HERE)/Choices /netsurf/share/netsurf/Choices
	$(VHD_MAN) $(VHD) delete /bin/netsurf || true
	$(VHD_MAN) $(VHD) import $(STAGE)/netsurf/bin/netsurf-fb /bin/netsurf
	$(VHD_MAN) $(VHD) delete /certs/ca-bundle.pem || true
	$(VHD_MAN) $(VHD) import $(CABUNDLE) /certs/ca-bundle.pem

clean:
	rm -rf $(STAGE) $(NS_SRC)/build $(DEPS_STAMP) $(NSGB_STAMP)

.PHONY: all install clean $(APP)