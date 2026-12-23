NAME := wpewebkit
include ../../toolchain/deplib.mk

WPE_VER ?= 2.54.5
LIB := $(USR)/lib/libWPEWebKit-2.0.so
FATMAN ?= $(ROOT)/fat_man
VHD ?= $(ROOT)/ZenOS.vhd
LINK_JOBS ?= 1
DEPS := 07-glib 08-icu 09-libpng 10-libjpeg 11-libwebp 13-woff2 14-libxml2 15-libxslt \
	16-harfbuzz 17-libtasn1 19-libgcrypt 20-libpsl 23-sqlite 24-libsoup 25-glib-networking \
	29-mesa 30-libepoxy 31-libxkbcommon 32-fontconfig

OFF := ENABLE_WPE_LEGACY_API ENABLE_WPE_PLATFORM_DRM ENABLE_WPE_PLATFORM_WAYLAND ENABLE_WPE_QT_API \
	USE_GBM USE_LIBDRM ENABLE_GPU_PROCESS ENABLE_JIT ENABLE_DFG_JIT ENABLE_FTL_JIT ENABLE_WEBASSEMBLY \
	ENABLE_SAMPLING_PROFILER ENABLE_VIDEO ENABLE_WEB_AUDIO ENABLE_WEB_CODECS ENABLE_MEDIA_STREAM \
	ENABLE_MEDIA_RECORDER ENABLE_MEDIA_SESSION ENABLE_WEB_RTC ENABLE_ENCRYPTED_MEDIA ENABLE_GAMEPAD \
	ENABLE_SPEECH_SYNTHESIS ENABLE_SPELLCHECK ENABLE_WEBDRIVER ENABLE_WEBXR ENABLE_BUBBLEWRAP_SANDBOX \
	ENABLE_JOURNALD_LOG ENABLE_INTROSPECTION ENABLE_DOCUMENTATION ENABLE_MINIBROWSER ENABLE_API_TESTS \
	ENABLE_PDFJS ENABLE_LAYOUT_TESTS USE_GSTREAMER USE_MIMALLOC USE_ATK USE_AVIF USE_JPEGXL USE_LCMS USE_LIBHYPHEN USE_LIBBACKTRACE USE_FLITE \
	USE_SPIEL USE_SYSPROF_CAPTURE

all: $(LIB)

$(eval $(call fetch_tar,https://wpewebkit.org/releases/wpewebkit-$(WPE_VER).tar.xz,J))

PATCHES := $(sort $(wildcard $(CURDIR)/patches/*.patch))

$(WORK)/.patched: $(WORK)/.src $(PATCHES)
	for p in $(PATCHES); do patch -d $(WORK) -p1 -N < $$p || exit 1; done
	touch $@

deps:
	for d in $(DEPS); do $(MAKE) -C $(FILES)/$$d install || exit 1; done

$(LIB): $(WORK)/.patched makefile | deps
	$(CMAKE) -S $(WORK) -B $(WORK)/build -DPORT=WPE -DCMAKE_INSTALL_PREFIX=/usr -DBUILD_SHARED_LIBS=ON \
		-DENABLE_WPE_PLATFORM=ON -DENABLE_WPE_PLATFORM_HEADLESS=ON -DENABLE_C_LOOP=ON -DUSE_SYSTEM_MALLOC=ON \
		$(foreach o,$(OFF),-D$(o)=OFF) -DCMAKE_JOB_POOLS=link=$(LINK_JOBS) -DCMAKE_JOB_POOL_LINK=link
	ninja -C $(WORK)/build -j$(JOBS)
	DESTDIR=$(patsubst %/usr,%,$(USR)) ninja -C $(WORK)/build install

install: all
	$(FATMAN) $(VHD) mkdir /usr || true
	$(FATMAN) $(VHD) mkdir /usr/lib || true
	$(FATMAN) $(VHD) mkdir /usr/libexec || true
	$(FATMAN) $(VHD) mkdir /usr/libexec/wpe-webkit-2.0 || true
	for f in $(USR)/lib/libWPEWebKit-2.0.so.1 $(USR)/lib/libWPEPlatform-2.0.so.1 $(USR)/libexec/wpe-webkit-2.0/WPE*Process; do \
		n=$${f#$(USR)/}; \
		llvm-strip -o $(WORK)/stripped $$f || exit 1; \
		$(FATMAN) $(VHD) delete /usr/$$n || true; \
		$(FATMAN) $(VHD) import $(WORK)/stripped /usr/$$n || exit 1; \
	done

.PHONY: deps
