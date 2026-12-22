NAME := libdrm
include ../../toolchain/deplib.mk

DRM_VER ?= 2.4.124
LIB := $(USR)/lib/libdrm.a

all: $(LIB)

$(eval $(call fetch_tar,https://dri.freedesktop.org/libdrm/libdrm-$(DRM_VER).tar.xz,J))

$(WORK)/cross.ini: $(FILES)/07-glib/cross.ini.in makefile
	mkdir -p $(WORK)
	sed -e 's|@WRAP@|$(TC)/zenos-cc|g' -e 's|@USR@|$(USR)|g' $< > $@

$(LIB): $(WORK)/.src $(WORK)/cross.ini
	rm -rf $(WORK)/build
	cd $(WORK) && meson setup build --cross-file $(WORK)/cross.ini \
		--prefix=$(USR) --buildtype=release --wrap-mode=nofallback \
		-Dintel=disabled -Dradeon=disabled -Damdgpu=disabled -Dnouveau=disabled \
		-Dvmwgfx=disabled -Dcairo-tests=disabled -Dman-pages=disabled \
		-Dvalgrind=disabled -Dtests=false -Dudev=false
	ninja -C $(WORK)/build
	ninja -C $(WORK)/build install
