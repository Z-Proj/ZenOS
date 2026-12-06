APP      = netsurf
HERE    := $(abspath .)
ROOT    := $(abspath ../../..)
SYSROOT ?= $(ROOT)/userland/sysroot
NS_PREFIX ?= $(ROOT)/userland/nsprefix
NS_WORK ?= $(ROOT)/userland/nswork
FATMAN  ?= $(ROOT)/fat_man
VHD     ?= $(ROOT)/ZenOS.vhd
NS_SRC  := $(NS_WORK)/netsurf
STAGE   := $(NS_WORK)/stage
CABUNDLE := $(NS_WORK)/ca-bundle.pem
CURL_STAMP := $(NS_PREFIX)/lib/libcurl.a
ZLIB_STAMP := $(NS_PREFIX)/lib/libz.a
DEPS_STAMP := $(NS_PREFIX)/lib/libnsfb.a

export SYSROOT NS_PREFIX NS_WORK
export ZEN_USR := $(SYSROOT)/usr
export ZEN_SYSROOT := $(SYSROOT)
export ZEN_PREFIX := $(NS_PREFIX)
export PKG_CONFIG_PATH := $(NS_PREFIX)/lib/pkgconfig
export PKG_CONFIG_LIBDIR := $(NS_PREFIX)/lib/pkgconfig

NS_OPTS := TARGET=framebuffer HOST=linux PREFIX=/netsurf DESTDIR=$(STAGE) \
	CC=$(HERE)/zcc BUILD_CC=cc \
	NETSURF_FB_FONTLIB=internal NETSURF_FB_RESPATH=/netsurf/share/netsurf/ \
	NETSURF_USE_CURL=YES NETSURF_USE_OPENSSL=NO NETSURF_USE_JPEG=NO NETSURF_USE_JPEGXL=NO \
	NETSURF_USE_PNG=NO NETSURF_USE_WEBP=NO NETSURF_USE_DUKTAPE=NO NETSURF_USE_VIDEO=NO \
	NETSURF_USE_HARU_PDF=NO NETSURF_USE_NSSVG=NO NETSURF_USE_ROSPRITE=NO \
	NETSURF_USE_BMP=YES NETSURF_USE_GIF=YES NETSURF_USE_NSPSL=YES NETSURF_USE_NSLOG=YES \
	NETSURF_USE_LIBICONV_PLUG=YES NETSURF_USE_UTF8PROC=NO NETSURF_LOG_LEVEL=WARNING \
	NETSURF_FS_BACKING_STORE=NO

all: $(APP)

$(DEPS_STAMP):
	$(HERE)/build-deps.sh

$(ZLIB_STAMP):
	$(HERE)/build-zlib.sh

$(CURL_STAMP): $(DEPS_STAMP) $(ZLIB_STAMP) $(HERE)/build-curl.sh $(HERE)/curl_config.h $(HERE)/compat/zenres.c
	$(HERE)/build-curl.sh

$(NS_SRC)/Makefile:
	mkdir -p $(NS_WORK)
	git clone -q --depth 1 https://github.com/netsurf-browser/netsurf $(NS_SRC)

$(CABUNDLE):
	mkdir -p $(NS_WORK)
	curl -fsSL -o $@ https://curl.se/ca/cacert.pem

$(APP): $(CURL_STAMP) $(NS_SRC)/Makefile $(CABUNDLE)
	$(HERE)/apply-ns.sh $(NS_SRC)
	rm -rf $(STAGE)
	$(MAKE) -C $(NS_SRC) $(NS_OPTS) -j$$(nproc)
	$(MAKE) -C $(NS_SRC) $(NS_OPTS) install

install: $(APP)
	$(FATMAN) $(VHD) mkdir /bin || true
	$(FATMAN) $(VHD) mkdir /certs || true
	$(FATMAN) $(VHD) mkdir /netsurf || true
	cd $(STAGE)/netsurf && find . -type d ! -name . | sort | while read d; do \
		$(FATMAN) $(VHD) mkdir "/netsurf/$${d#./}" || true; done
	cd $(STAGE)/netsurf && find share -type f | while read f; do \
		$(FATMAN) $(VHD) delete "/netsurf/$$f" || true; \
		$(FATMAN) $(VHD) import "$$f" "/netsurf/$$f"; done
	$(FATMAN) $(VHD) delete /bin/netsurf || true
	$(FATMAN) $(VHD) import $(STAGE)/netsurf/bin/netsurf-fb /bin/netsurf
	$(FATMAN) $(VHD) delete /certs/ca-bundle.pem || true
	$(FATMAN) $(VHD) import $(CABUNDLE) /certs/ca-bundle.pem

clean:
	rm -rf $(STAGE) $(NS_SRC)/build

.PHONY: all install clean $(APP)
