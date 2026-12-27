NAME := wpewebkit
include ../../toolchain/deplib.mk

WPE_VER ?= 2.54.5
LIB := $(USR)/lib/libWPEWebKit-2.0.so
VHD_MAN ?= $(ROOT)/vhd_man
VHD ?= $(ROOT)/ZenOS.vhd
LINK_JOBS ?= 1
DEPS := 07-glib 08-icu 09-libpng 10-libjpeg 11-libwebp 13-woff2 14-libxml2 15-libxslt \
	16-harfbuzz 17-libtasn1 19-libgcrypt 20-libpsl 23-sqlite 24-libsoup 25-glib-networking \
	29-mesa 30-libepoxy 31-libxkbcommon 32-fontconfig 33-gstreamer

OFF := ENABLE_WPE_LEGACY_API ENABLE_WPE_PLATFORM_DRM ENABLE_WPE_PLATFORM_WAYLAND ENABLE_WPE_QT_API \
	USE_GBM USE_LIBDRM ENABLE_GPU_PROCESS \
	ENABLE_SAMPLING_PROFILER ENABLE_WEB_CODECS ENABLE_MEDIA_STREAM \
	ENABLE_MEDIA_RECORDER ENABLE_MEDIA_SESSION ENABLE_WEB_RTC ENABLE_ENCRYPTED_MEDIA ENABLE_GAMEPAD \
	ENABLE_SPEECH_SYNTHESIS ENABLE_SPELLCHECK ENABLE_WEBDRIVER ENABLE_WEBXR ENABLE_BUBBLEWRAP_SANDBOX \
	ENABLE_JOURNALD_LOG ENABLE_INTROSPECTION ENABLE_DOCUMENTATION ENABLE_MINIBROWSER ENABLE_API_TESTS \
	ENABLE_LAYOUT_TESTS USE_MIMALLOC USE_ATK USE_AVIF USE_JPEGXL USE_LCMS USE_LIBHYPHEN USE_LIBBACKTRACE USE_FLITE \
	USE_SPIEL USE_SYSPROF_CAPTURE

PC := glib-2.0 gobject-2.0 gio-2.0 gio-unix-2.0 gmodule-2.0 gthread-2.0 libffi libpcre2-8 zlib \
	libxml-2.0 libxslt libsoup-3.0 libnghttp2 libpsl sqlite3 libtasn1 libgcrypt gpg-error \
	harfbuzz harfbuzz-icu fontconfig freetype2 expat libpng libjpeg libwebp libwebpdemux \
	libwoff2dec icu-uc icu-i18n epoxy xkbcommon
PCLIBS = $(foreach p,$(PC),$(shell PKG_CONFIG_LIBDIR=$(USR)/lib/pkgconfig pkg-config --static --libs-only-l $(p) 2>/dev/null))
EXTRA = $(foreach l,intl iconv,$(if $(wildcard $(USR)/lib/lib$(l).a $(USR)/lib/lib$(l).so),-l$(l)))
STATIC_LIBS = $(filter-out -lc -lm -ldl -lrt -lpthread -lstdc++,$(PCLIBS)) $(EXTRA) $(shell gcc -print-libgcc-file-name)

ATOMIC := $(USR)/lib/libatomic.so.1
RT_URL := https://raw.githubusercontent.com/llvm/llvm-project/llvmorg-19.1.0/compiler-rt/lib/builtins

all: $(LIB) $(ATOMIC)

$(ATOMIC):
	mkdir -p $(WORK)-atomic
	curl -fsSL -o $(WORK)-atomic/atomic.c $(RT_URL)/atomic.c
	curl -fsSL -o $(WORK)-atomic/assembly.h $(RT_URL)/assembly.h
	$(TC)/zenos-cc -shared -O2 -mcx16 -Wl,-soname,libatomic.so.1 $(WORK)-atomic/atomic.c -o $@

$(eval $(call fetch_tar,https://wpewebkit.org/releases/wpewebkit-$(WPE_VER).tar.xz,J))

PATCHES := $(sort $(wildcard $(CURDIR)/patches/*.patch))

$(WORK)/.patched: $(WORK)/.src $(PATCHES)
	for p in $(PATCHES); do \
		patch -d $(WORK) -p1 -R -f -s --dry-run < $$p >/dev/null 2>&1 || \
		patch -d $(WORK) -p1 -N < $$p || exit 1; \
	done
	touch $@

deps:
	for d in $(DEPS); do $(MAKE) -C $(FILES)/$$d install || exit 1; done

$(LIB): $(WORK)/.patched makefile | deps
	cp -u $(USR)/include/gio-unix-2.0/gio/*.h $(USR)/include/glib-2.0/gio/
	if grep -qs 'libglib-2\.0\.a' $(WORK)/build/CMakeCache.txt; then rm -f $(WORK)/build/CMakeCache.txt; fi
	$(CMAKE) -S $(WORK) -B $(WORK)/build -DPORT=WPE \
		-DCMAKE_C_STANDARD_LIBRARIES="$(STATIC_LIBS)" -DCMAKE_CXX_STANDARD_LIBRARIES="$(STATIC_LIBS)" \
		-DCMAKE_EXE_LINKER_FLAGS=-Wl,--error-limit=0 -DCMAKE_SHARED_LINKER_FLAGS=-Wl,--error-limit=0 \
		-DCMAKE_INSTALL_PREFIX=/usr \
		-DGLIB_COMPILE_RESOURCES_EXECUTABLE=$(shell command -v glib-compile-resources) -DBUILD_SHARED_LIBS=ON \
		-DENABLE_WPE_PLATFORM=ON -DENABLE_WPE_PLATFORM_HEADLESS=ON -DENABLE_C_LOOP=OFF -DENABLE_JIT=ON -DENABLE_DFG_JIT=ON -DENABLE_FTL_JIT=ON -DENABLE_WEBASSEMBLY=ON -DENABLE_WEBASSEMBLY_BBQJIT=ON -DENABLE_WEBASSEMBLY_OMGJIT=ON -DENABLE_PDFJS=ON -DENABLE_VIDEO=ON -DENABLE_WEB_AUDIO=ON -DENABLE_MEDIA_SOURCE=ON \
		-DUSE_GSTREAMER=ON -DUSE_GSTREAMER_GL=OFF -DUSE_GSTREAMER_TRANSCODER=OFF -DUSE_GSTREAMER_WEBRTC=OFF -DUSE_SYSTEM_MALLOC=ON \
		$(foreach o,$(OFF),-D$(o)=OFF) -DCMAKE_JOB_POOLS=link=$(LINK_JOBS) -DCMAKE_JOB_POOL_LINK=link
	ninja -C $(WORK)/build -j$(JOBS)
	DESTDIR=$(patsubst %/usr,%,$(USR)) ninja -C $(WORK)/build install

install: all
	$(VHD_MAN) $(VHD) mkdir /usr || true
	$(VHD_MAN) $(VHD) mkdir /usr/lib || true
	$(VHD_MAN) $(VHD) mkdir /usr/libexec || true
	$(VHD_MAN) $(VHD) mkdir /usr/libexec/wpe-webkit-2.0 || true
	$(VHD_MAN) $(VHD) mkdir /usr/lib/wpe-webkit-2.0 || true
	$(VHD_MAN) $(VHD) mkdir /usr/lib/wpe-webkit-2.0/injected-bundle || true
	for f in $(USR)/lib/libWPEWebKit-2.0.so.1 $(USR)/libexec/wpe-webkit-2.0/WPE*Process $(USR)/lib/wpe-webkit-2.0/injected-bundle/libWPEInjectedBundle.so \
		$(addprefix $(USR)/lib/,libglib-2.0.so.0 libgobject-2.0.so.0 libgio-2.0.so.0 libgmodule-2.0.so.0 libgthread-2.0.so.0 libintl.so.8 libatomic.so.1); do \
		n=$${f#$(USR)/}; \
		llvm-strip -o $(WORK)/stripped $$f || exit 1; \
		$(VHD_MAN) $(VHD) delete /usr/$$n || true; \
		$(VHD_MAN) $(VHD) import $(WORK)/stripped /usr/$$n || exit 1; \
	done

.PHONY: deps
