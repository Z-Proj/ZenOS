NAME := libpng
include ../../toolchain/deplib.mk

PNG_VER ?= 1.6.59
LIB := $(USR)/lib/libpng16.a

all: $(LIB)

$(eval $(call fetch,pnggroup/libpng,v$(PNG_VER)))

$(LIB): $(WORK)/.src $(USR)/lib/libz.a
	$(call cmake_build,-DPNG_SHARED=OFF -DPNG_STATIC=ON -DPNG_TESTS=OFF -DPNG_TOOLS=OFF)
	$(PCFIX) $(USR)/lib/pkgconfig/libpng*.pc

$(USR)/lib/libz.a:
	$(MAKE) -C $(FILES)/07-glib zlib
