NAME := libepoxy
include ../../toolchain/deplib.mk

EPOXY_VER ?= 1.5.10
LIB := $(USR)/lib/libepoxy.a

all: $(LIB)

$(eval $(call fetch,anholt/libepoxy,$(EPOXY_VER)))

$(WORK)/cross.ini: cross.ini.in makefile
	mkdir -p $(WORK)
	sed -e 's|@TC@|$(TC)|g' -e 's|@USR@|$(USR)|g' $< > $@

$(LIB): $(WORK)/.src $(WORK)/cross.ini $(USR)/lib/libEGL.so
	rm -rf $(WORK)/build
	cd $(WORK) && meson setup build --cross-file $(WORK)/cross.ini \
		--prefix=$(USR) --buildtype=release --wrap-mode=nofallback \
		-Dglx=no -Degl=yes -Dx11=false -Dtests=false -Ddocs=false
	ninja -C $(WORK)/build -j$(JOBS)
	ninja -C $(WORK)/build install

$(USR)/lib/libEGL.so:
	$(MAKE) -C $(FILES)/29-mesa all
