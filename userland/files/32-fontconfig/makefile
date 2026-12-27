NAME := fontconfig
include ../../toolchain/deplib.mk

FC_VER ?= 2.15.0
LIB := $(USR)/lib/libfontconfig.a
VHD_MAN ?= $(ROOT)/vhd_man
VHD ?= $(ROOT)/ZenOS.vhd

all: $(LIB)

$(eval $(call fetch_tar,https://www.freedesktop.org/software/fontconfig/release/fontconfig-$(FC_VER).tar.xz,J))

$(WORK)/cross.ini: cross.ini.in makefile
	mkdir -p $(WORK)
	sed -e 's|@TC@|$(TC)|g' -e 's|@USR@|$(USR)|g' $< > $@

$(LIB): $(WORK)/.src $(WORK)/cross.ini $(USR)/lib/libfreetype.a $(USR)/lib/libexpat.a $(USR)/lib/pkgconfig/freetype2.pc
	rm -rf $(WORK)/build
	cd $(WORK) && meson setup build --cross-file $(WORK)/cross.ini \
		--prefix=$(USR) --buildtype=release --wrap-mode=nofallback \
		-Dtests=disabled -Dtools=disabled -Ddoc=disabled -Dnls=disabled -Dcache-build=disabled -Ddefault-fonts-dirs=/lib/fonts -Dsysconfdir=/etc -Dlocalstatedir=/var
	ninja -C $(WORK)/build -j$(JOBS)
	meson install -C $(WORK)/build --no-rebuild --tags devel

$(USR)/lib/libfreetype.a:
	$(MAKE) -C $(FILES)/01-freetype install

$(USR)/lib/libexpat.a:
	$(MAKE) -C $(FILES)/26-expat install

$(USR)/lib/pkgconfig/freetype2.pc:
	$(MAKE) -C $(FILES)/16-harfbuzz $@

install: all
	$(VHD_MAN) $(VHD) mkdir /etc || true
	$(VHD_MAN) $(VHD) mkdir /etc/fonts || true
	$(VHD_MAN) $(VHD) delete /etc/fonts/fonts.conf || true
	$(VHD_MAN) $(VHD) import fonts.conf /etc/fonts/fonts.conf
