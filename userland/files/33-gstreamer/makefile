NAME := gstreamer
include ../../toolchain/deplib.mk

GST_VER ?= 1.26.10
FF_VER ?= n7.1.6
LIB := $(USR)/lib/gstreamer-1.0/libgstzenos.so
FATMAN ?= $(ROOT)/fat_man
VHD ?= $(ROOT)/ZenOS.vhd
FF := $(WORK)-ffmpeg

MESON = meson setup $(WORK)/build-$(1) $(WORK)/subprojects/$(1) --cross-file $(WORK)/cross.ini \
	--prefix=$(USR) --buildtype=release --wrap-mode=nofallback -Ddefault_library=shared -Dauto_features=disabled

define meson_go
	rm -rf $(WORK)/build-$(1)
	$(MESON) $(2)
	ninja -C $(WORK)/build-$(1) -j$(JOBS)
	ninja -C $(WORK)/build-$(1) install
endef

all: $(LIB)

$(eval $(call fetch,GStreamer/gstreamer,$(GST_VER)))

$(WORK)/cross.ini: cross.ini.in makefile | $(WORK)/.src
	sed -e 's|@TC@|$(TC)|g' -e 's|@USR@|$(USR)|g' $< > $@

$(FF)/.src:
	mkdir -p $(FF)
	curl -fsSL $(GH)/FFmpeg/FFmpeg/archive/refs/tags/$(FF_VER).tar.gz | tar -xz -C $(FF) --strip-components=1
	touch $@

$(USR)/lib/libavcodec.so: $(FF)/.src
	cd $(FF) && ./configure --prefix=$(USR) --libdir=$(USR)/lib --enable-cross-compile \
		--target-os=linux --arch=x86_64 --cc=$(TC)/zenos-cc --cxx=$(TC)/zenos-c++ \
		--ar=llvm-ar --ranlib=llvm-ranlib --nm=llvm-nm --strip=llvm-strip \
		--enable-shared --disable-static --enable-pic --disable-programs --disable-doc \
		--disable-avdevice --disable-postproc --disable-network --disable-autodetect \
		--disable-encoders --disable-muxers --enable-pthreads --extra-cflags=-D_DEFAULT_SOURCE
	$(MAKE) -C $(FF) -j$(JOBS)
	$(MAKE) -C $(FF) install

$(LIB): $(WORK)/.src $(WORK)/cross.ini $(USR)/lib/libavcodec.so zenossink.c makefile | deps
	$(call meson_go,gstreamer,-Dtools=disabled -Dtests=disabled -Dexamples=disabled)
	$(call meson_go,gst-plugins-base,-Dapp=enabled -Daudioconvert=enabled -Daudioresample=enabled \
		-Dplayback=enabled -Dtypefind=enabled -Dvideoconvertscale=enabled -Dvolume=enabled \
		-Dgl=enabled -Dgl_api=gles2 -Dgl_platform=egl -Dgl_winsys=surfaceless \
		-Daudiomixer=enabled -Daudiorate=enabled -Dvideorate=enabled -Dsubparse=enabled -Dgio=enabled)
	$(call meson_go,gst-plugins-good,-Daudioparsers=enabled -Dautodetect=enabled -Disomp4=enabled \
		-Dmatroska=enabled -Dwavparse=enabled -Did3demux=enabled -Dinterleave=enabled -Ddeinterlace=enabled -Daudiofx=enabled)
	$(call meson_go,gst-plugins-bad,-Dvideoparsers=enabled -Dsubenc=enabled -Dmpegtsdemux=enabled)
	$(call meson_go,gst-libav,)
	$(TC)/zenos-cc -shared -O2 -fPIC zenossink.c -o $@ \
		$$(pkg-config --cflags --libs gstreamer-audio-1.0)

deps:
	for d in 07-glib 29-mesa 30-libepoxy; do $(MAKE) -C $(FILES)/$$d install || exit 1; done

.PHONY: deps

install: all
	$(FATMAN) $(VHD) mkdir /usr || true
	$(FATMAN) $(VHD) mkdir /usr/lib || true
	$(FATMAN) $(VHD) mkdir /usr/lib/gstreamer-1.0 || true
	for f in $(USR)/lib/libgst*.so.0 $(USR)/lib/libgstreamer-1.0.so.0 $(USR)/lib/gstreamer-1.0/*.so \
		$(USR)/lib/libav*.so.[0-9][0-9] $(USR)/lib/libav*.so.[0-9] $(USR)/lib/libsw*.so.[0-9] \
		$(USR)/lib/libsw*.so.[0-9][0-9]; do \
		[ -e $$f ] || continue; \
		n=$${f#$(USR)/}; \
		llvm-strip -o $(WORK)/stripped $$f || exit 1; \
		$(FATMAN) $(VHD) delete /usr/$$n || true; \
		$(FATMAN) $(VHD) import $(WORK)/stripped /usr/$$n || exit 1; \
	done
