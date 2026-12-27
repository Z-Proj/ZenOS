USERLAND := $(abspath ../..)
SYSROOT ?= $(USERLAND)/sysroot
WORK := $(USERLAND)/temp/$(APP)
TOOLCHAIN ?= $(USERLAND)/toolchain/zenos.cmake
VHD_MAN ?= ../../../vhd_man
VHD ?= ../../../ZenOS.vhd
GL_LIBS ?= $(SYSROOT)/usr/lib/libEGL.so $(SYSROOT)/usr/lib/libGLESv2.so
JOBS ?= $(shell nproc 2>/dev/null || echo 4)

export PKG_CONFIG_LIBDIR ?= $(SYSROOT)/usr/lib/pkgconfig

include $(USERLAND)/sdl2_harp.mk

.DEFAULT_GOAL := all

CMAKE_APP = cmake -G Ninja -DCMAKE_TOOLCHAIN_FILE=$(TOOLCHAIN) -DCMAKE_BUILD_TYPE=Release \
	-DCMAKE_INSTALL_PREFIX=/ -DCMAKE_INSTALL_LIBDIR=usr/lib \
	-DSDL2_DIR=$(SDL_PREFIX)/lib/cmake/SDL2

define checkout
	mkdir -p $(1)
	git -C $(1) init -q
	git -C $(1) fetch -q --depth 1 $(2) $(3)
	git -C $(1) checkout -q -f FETCH_HEAD
endef

define import_tree
	cd $(1) && find . -mindepth 1 -type d | sort | while read d; do \
		$(abspath $(VHD_MAN)) $(abspath $(VHD)) mkdir $(2)/$${d#./} >/dev/null 2>&1 || true; done
	cd $(1) && find -L . -type f | while read f; do \
		$(abspath $(VHD_MAN)) $(abspath $(VHD)) delete $(2)/$${f#./} >/dev/null 2>&1 || true; \
		$(abspath $(VHD_MAN)) $(abspath $(VHD)) import "$$f" "$(2)/$${f#./}" || exit 1; done
endef
