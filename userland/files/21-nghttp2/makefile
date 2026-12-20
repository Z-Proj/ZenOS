NAME := nghttp2
include ../../toolchain/deplib.mk

NGHTTP2_VER ?= 1.64.0
LIB := $(USR)/lib/libnghttp2.a

all: $(LIB)

$(eval $(call fetch,nghttp2/nghttp2,v$(NGHTTP2_VER)))

$(LIB): $(WORK)/.src
	$(call cmake_build,-DENABLE_LIB_ONLY=ON -DBUILD_STATIC_LIBS=ON -DBUILD_SHARED_LIBS=OFF -DENABLE_DOC=OFF -DENABLE_FAILMALLOC=OFF -DBUILD_TESTING=OFF)
