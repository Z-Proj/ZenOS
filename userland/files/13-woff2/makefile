NAME := woff2
include ../../toolchain/deplib.mk

WOFF2_VER ?= 1.0.3
LIB := $(USR)/lib/libwoff2dec.a
BROTLI_COMMON := $(USR)/lib/libbrotlicommon.a

all: $(LIB)

$(eval $(call fetch,google/woff2,v$(WOFF2_VER)))

$(LIB): $(WORK)/.src $(USR)/lib/libbrotlidec.a
	$(call cmake_build,-DNOISY_LOGGING=OFF "-DBROTLIDEC_LIBRARIES=$(USR)/lib/libbrotlidec.a;$(BROTLI_COMMON)" "-DBROTLIENC_LIBRARIES=$(USR)/lib/libbrotlienc.a;$(BROTLI_COMMON)")
	$(PCFIX) $(USR)/lib/pkgconfig/libwoff2*.pc

$(USR)/lib/libbrotlidec.a:
	$(MAKE) -C $(FILES)/12-brotli install
