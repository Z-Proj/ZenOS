NAME := harfbuzz
include ../../toolchain/deplib.mk

HB_VER ?= 15.2.0
LIB := $(USR)/lib/libharfbuzz.a
FT_PC := $(USR)/lib/pkgconfig/freetype2.pc

all: $(LIB)

$(eval $(call fetch,harfbuzz/harfbuzz,$(HB_VER)))

$(WORK)/cross.ini: cross.ini.in makefile
	mkdir -p $(WORK)
	sed -e 's|@CC@|$(TC)/zenos-cc|g' -e 's|@CXX@|$(TC)/zenos-c++|g' -e 's|@USR@|$(USR)|g' $< > $@

$(FT_PC): $(USR)/lib/libfreetype.a
	mkdir -p $(USR)/lib/pkgconfig
	printf 'prefix=$(USR)\nlibdir=$${prefix}/lib\nincludedir=$${prefix}/include\n\nName: FreeType 2\nDescription: Font rendering library\nVersion: 26.1.20\nLibs: -L$${libdir} -lfreetype\nCflags: -I$${includedir}\n' > $@

$(LIB): $(WORK)/.src $(WORK)/cross.ini $(FT_PC) $(USR)/lib/libicuuc.a
	rm -rf $(WORK)/build
	cd $(WORK) && meson setup build --cross-file $(WORK)/cross.ini \
		--prefix=$(USR) --buildtype=release --wrap-mode=nofallback \
		-Dglib=disabled -Dgobject=disabled -Dcairo=disabled -Dchafa=disabled \
		-Dpng=disabled -Dicu=enabled -Dfreetype=enabled -Dtests=disabled \
		-Dintrospection=disabled -Ddocs=disabled -Dutilities=disabled \
		-Dbenchmark=disabled
	ninja -C $(WORK)/build
	ninja -C $(WORK)/build install
	$(PCFIX) $(USR)/lib/pkgconfig/harfbuzz*.pc

$(USR)/lib/libfreetype.a:
	$(MAKE) -C $(FILES)/01-freetype install

$(USR)/lib/libicuuc.a:
	$(MAKE) -C $(FILES)/08-icu install
