NAME := libjpeg
include ../../toolchain/deplib.mk

JPEG_VER ?= 3.2.1
JPEG_SIMD ?= ON
LIB := $(USR)/lib/libjpeg.a

all: $(LIB)

$(eval $(call fetch,libjpeg-turbo/libjpeg-turbo,$(JPEG_VER)))

$(LIB): $(WORK)/.src
	$(call cmake_build,-DENABLE_SHARED=FALSE -DENABLE_STATIC=TRUE -DWITH_TURBOJPEG=OFF -DWITH_TOOLS=OFF -DWITH_TESTS=OFF -DWITH_SIMD=$(JPEG_SIMD))
	$(PCFIX) $(USR)/lib/pkgconfig/libjpeg.pc
