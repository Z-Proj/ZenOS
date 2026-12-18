NAME := libxml2
include ../../toolchain/deplib.mk

XML_VER ?= 2.15.4
LIB := $(USR)/lib/libxml2.a

all: $(LIB)

$(eval $(call fetch,GNOME/libxml2,v$(XML_VER)))

$(LIB): $(WORK)/.src $(USR)/lib/libz.a $(USR)/lib/libicuuc.a
	$(call cmake_build,-DLIBXML2_WITH_PYTHON=OFF -DLIBXML2_WITH_PROGRAMS=OFF -DLIBXML2_WITH_TESTS=OFF -DLIBXML2_WITH_ICONV=OFF -DLIBXML2_WITH_LZMA=OFF -DLIBXML2_WITH_ZLIB=ON -DLIBXML2_WITH_HTTP=OFF -DLIBXML2_WITH_MODULES=OFF -DLIBXML2_WITH_ICU=ON -DLIBXML2_WITH_THREADS=ON)
	$(PCFIX) $(USR)/lib/pkgconfig/libxml-2.0.pc

$(USR)/lib/libz.a:
	$(MAKE) -C $(FILES)/07-glib zlib

$(USR)/lib/libicuuc.a:
	$(MAKE) -C $(FILES)/08-icu install
