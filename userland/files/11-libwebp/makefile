NAME := libwebp
include ../../toolchain/deplib.mk

WEBP_VER ?= 1.6.0
LIB := $(USR)/lib/libwebp.a

all: $(LIB)

$(eval $(call fetch,webmproject/libwebp,v$(WEBP_VER)))

$(LIB): $(WORK)/.src
	$(call cmake_build,-DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF -DWEBP_BUILD_GIF2WEBP=OFF -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_WEBPMUX=OFF -DWEBP_BUILD_EXTRAS=OFF)
	$(PCFIX) $(USR)/lib/pkgconfig/libwebp*.pc $(USR)/lib/pkgconfig/libsharpyuv.pc
