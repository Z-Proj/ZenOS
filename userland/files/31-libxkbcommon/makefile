NAME := libxkbcommon
include ../../toolchain/deplib.mk

XKB_VER ?= 1.11.0
LIB := $(USR)/lib/libxkbcommon.a

all: $(LIB)

$(eval $(call fetch,xkbcommon/libxkbcommon,xkbcommon-$(XKB_VER)))

$(WORK)/cross.ini: cross.ini.in makefile
	mkdir -p $(WORK)
	sed -e 's|@TC@|$(TC)|g' -e 's|@USR@|$(USR)|g' $< > $@

$(LIB): $(WORK)/.src $(WORK)/cross.ini 
	rm -rf $(WORK)/build
	cd $(WORK) && meson setup build --cross-file $(WORK)/cross.ini \
		--prefix=$(USR) --buildtype=release --wrap-mode=nofallback \
		-Denable-x11=false -Denable-wayland=false -Denable-tools=false -Denable-docs=false -Denable-xkbregistry=false -Dxkb-config-root=/usr/share/X11/xkb -Dx-locale-root=/usr/share/X11/locale
	ninja -C $(WORK)/build -j$(JOBS) libxkbcommon.a
	meson install -C $(WORK)/build --no-rebuild
