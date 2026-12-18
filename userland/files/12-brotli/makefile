NAME := brotli
include ../../toolchain/deplib.mk

BROTLI_VER ?= 1.2.1
LIB := $(USR)/lib/libbrotlidec.a

all: $(LIB)

$(eval $(call fetch,google/brotli,v$(BROTLI_VER)))

$(LIB): $(WORK)/.src
	$(call cmake_build,-DBROTLI_DISABLE_TESTS=ON -DBROTLI_BUILD_TOOLS=OFF)
	$(PCFIX) $(USR)/lib/pkgconfig/libbrotli*.pc
