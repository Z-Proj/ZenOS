ROOT := $(abspath ../../..)
USERLAND_DIR := $(ROOT)/userland
TC := $(USERLAND_DIR)/toolchain
USR := $(USERLAND_DIR)/sysroot/usr
WORK := $(USERLAND_DIR)/temp/webdeps
GH := https://github.com
.DEFAULT_GOAL := all
SUB := $(abspath ..)

XML_VER ?= 2.15.4
XSLT_VER ?= 1.1.45
JPEG_VER ?= 3.2.1
PNG_VER ?= 1.6.59
WEBP_VER ?= 1.6.0
BROTLI_VER ?= 1.2.1
WOFF2_VER ?= 1.0.3
HB_VER ?= 15.2.0
JPEG_SIMD ?= ON

export PKG_CONFIG_LIBDIR := $(USR)/lib/pkgconfig
export PKG_CONFIG_PATH :=

CMAKE = cmake -G Ninja -DCMAKE_TOOLCHAIN_FILE=$(TC)/zenos.cmake \
	-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$(USR) \
	-DCMAKE_PREFIX_PATH=$(USR) -DBUILD_SHARED_LIBS=OFF \
	-DCMAKE_POSITION_INDEPENDENT_CODE=ON \
	-DCMAKE_C_FLAGS="-O2" -DCMAKE_CXX_FLAGS="-O2"

define fetch
$(WORK)/$(1)/.src:
	mkdir -p $(WORK)/$(1)
	curl -fsSL $(GH)/$(2)/archive/refs/tags/$(3).tar.gz | tar -xz -C $(WORK)/$(1) --strip-components=1
	touch $$@
endef

define cmake_lib
$(4): $(WORK)/$(1)/.src $(3)
	rm -rf $(WORK)/$(1)/build
	$(CMAKE) -S $(WORK)/$(1) -B $(WORK)/$(1)/build $(2)
	ninja -C $(WORK)/$(1)/build
	ninja -C $(WORK)/$(1)/build install
endef

$(eval $(call fetch,libpng,pnggroup/libpng,v$(PNG_VER)))
$(eval $(call fetch,libjpeg,libjpeg-turbo/libjpeg-turbo,$(JPEG_VER)))
$(eval $(call fetch,libwebp,webmproject/libwebp,v$(WEBP_VER)))
$(eval $(call fetch,brotli,google/brotli,v$(BROTLI_VER)))
$(eval $(call fetch,woff2,google/woff2,v$(WOFF2_VER)))
$(eval $(call fetch,libxml2,GNOME/libxml2,v$(XML_VER)))
$(eval $(call fetch,libxslt,GNOME/libxslt,v$(XSLT_VER)))
$(eval $(call fetch,harfbuzz,harfbuzz/harfbuzz,$(HB_VER)))

$(eval $(call cmake_lib,libpng,-DPNG_SHARED=OFF -DPNG_STATIC=ON -DPNG_TESTS=OFF -DPNG_TOOLS=OFF,$(USR)/lib/libz.a,$(USR)/lib/libpng16.a))
$(eval $(call cmake_lib,libjpeg,-DENABLE_SHARED=FALSE -DENABLE_STATIC=TRUE -DWITH_TURBOJPEG=OFF -DWITH_TOOLS=OFF -DWITH_TESTS=OFF -DWITH_SIMD=$(JPEG_SIMD),,$(USR)/lib/libjpeg.a))
$(eval $(call cmake_lib,libwebp,-DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF -DWEBP_BUILD_GIF2WEBP=OFF -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_WEBPMUX=OFF -DWEBP_BUILD_EXTRAS=OFF,,$(USR)/lib/libwebp.a))
$(eval $(call cmake_lib,brotli,-DBROTLI_DISABLE_TESTS=ON -DBROTLI_BUILD_TOOLS=OFF,,$(USR)/lib/libbrotlidec.a))
$(eval $(call cmake_lib,woff2,-DNOISY_LOGGING=OFF,$(USR)/lib/libbrotlidec.a,$(USR)/lib/libwoff2dec.a))
$(eval $(call cmake_lib,libxml2,-DLIBXML2_WITH_PYTHON=OFF -DLIBXML2_WITH_PROGRAMS=OFF -DLIBXML2_WITH_TESTS=OFF -DLIBXML2_WITH_ICONV=OFF -DLIBXML2_WITH_LZMA=OFF -DLIBXML2_WITH_ZLIB=ON -DLIBXML2_WITH_HTTP=OFF -DLIBXML2_WITH_MODULES=OFF -DLIBXML2_WITH_ICU=ON -DLIBXML2_WITH_THREADS=ON,$(USR)/lib/libz.a $(USR)/lib/libicuuc.a,$(USR)/lib/libxml2.a))
$(eval $(call cmake_lib,libxslt,-DLIBXSLT_WITH_PYTHON=OFF -DLIBXSLT_WITH_PROGRAMS=OFF -DLIBXSLT_WITH_TESTS=OFF -DLIBXSLT_WITH_CRYPTO=OFF -DLIBXSLT_WITH_MODULES=OFF,$(USR)/lib/libxml2.a,$(USR)/lib/libxslt.a))

$(USR)/lib/libz.a:
	$(MAKE) -C $(SUB)/07-glib zlib

$(USR)/lib/libicuuc.a:
	$(MAKE) -C $(SUB)/08-icu install

$(WORK)/cross.ini: cross.ini.in makefile
	mkdir -p $(WORK)
	sed -e 's|@CC@|$(TC)/zenos-cc|g' -e 's|@CXX@|$(TC)/zenos-c++|g' -e 's|@USR@|$(USR)|g' $< > $@

$(USR)/lib/pkgconfig/freetype2.pc:
	mkdir -p $(USR)/lib/pkgconfig
	printf 'prefix=$(USR)\nlibdir=$${prefix}/lib\nincludedir=$${prefix}/include\n\nName: FreeType 2\nDescription: Font rendering library\nVersion: 26.1.20\nLibs: -L$${libdir} -lfreetype\nCflags: -I$${includedir}\n' > $(USR)/lib/pkgconfig/freetype2.pc

$(USR)/lib/libharfbuzz.a: $(WORK)/harfbuzz/.src $(WORK)/cross.ini $(USR)/lib/pkgconfig/freetype2.pc $(USR)/lib/libicuuc.a
	sed -i -e 's| -ldl||g' -e 's| -lstdc++||g' $(USR)/lib/pkgconfig/icu-*.pc
	rm -rf $(WORK)/harfbuzz/build
	cd $(WORK)/harfbuzz && meson setup build --cross-file $(WORK)/cross.ini \
		--prefix=$(USR) --buildtype=release --wrap-mode=nofallback \
		-Dglib=disabled -Dgobject=disabled -Dcairo=disabled -Dchafa=disabled \
		-Dpng=disabled -Dicu=enabled -Dfreetype=enabled -Dtests=disabled \
		-Dintrospection=disabled -Ddocs=disabled -Dutilities=disabled \
		-Dbenchmark=disabled
	ninja -C $(WORK)/harfbuzz/build
	ninja -C $(WORK)/harfbuzz/build install

$(WORK)/.pcfix: $(foreach l,libpng16 libjpeg libwebp libwoff2dec libxslt libharfbuzz,$(USR)/lib/$(l).a)
	for f in $(USR)/lib/pkgconfig/*.pc; do \
		sed -i -e 's| -ldl||g' -e 's| -lstdc++||g' $$f; \
		awk '/^Libs.private:/{sub(/^Libs.private:/,"");pv=pv $$0;next} /^Requires.private:/{sub(/^Requires.private:/,"");rq=rq $$0;next} {a[++n]=$$0} END{for(i=1;i<=n;i++){l=a[i];if(l ~ /^Libs:/ && pv!="")l=l pv;if(l ~ /^Requires:/ && rq!=""){l=l "," rq;hr=1};print l};if(rq!="" && !hr)print "Requires: " rq}' $$f > $$f.tmp && mv $$f.tmp $$f; \
	done
	touch $$@

all: $(WORK)/.pcfix

install: all

clean:
	rm -rf $(WORK)

.PHONY: all install clean
