NAME := mesa
include ../../toolchain/deplib.mk

MESA_VER ?= 26.3.3
LIB := $(USR)/lib/libEGL.so
VHD_MAN ?= $(ROOT)/vhd_man
VHD ?= $(ROOT)/ZenOS.vhd

all: $(LIB)

$(eval $(call fetch,chaotic-cx/mesa-mirror,mesa-$(MESA_VER)))

PATCHES := $(sort $(wildcard $(CURDIR)/patches/*.patch))

$(WORK)/.patched: $(WORK)/.src $(PATCHES)
	for p in $(PATCHES); do \
		patch -d $(WORK) -p1 -R -f -s --dry-run < $$p >/dev/null 2>&1 || \
		patch -d $(WORK) -p1 -N < $$p || exit 1; \
	done
	touch $@

$(WORK)/llvm-config: llvm-config.in makefile
	mkdir -p $(WORK)
	sed 's|@USR@|$(USR)|g' $< > $@
	chmod +x $@

$(WORK)/cross.ini: cross.ini.in makefile
	mkdir -p $(WORK)
	sed -e 's|@TC@|$(TC)|g' -e 's|@USR@|$(USR)|g' -e 's|@CONFIG@|$(WORK)/llvm-config|g' $< > $@

$(LIB): $(WORK)/.patched $(WORK)/cross.ini $(WORK)/llvm-config $(USR)/lib/libdrm.a $(USR)/lib/libz.a $(USR)/llvm/lib/libLLVMall.a
	rm -rf $(WORK)/build
	cd $(WORK) && meson setup build --cross-file $(WORK)/cross.ini \
		--prefix=$(USR) --buildtype=release --wrap-mode=nofallback \
		-Dgallium-drivers=llvmpipe -Dvulkan-drivers= -Dplatforms= \
		-Dllvm=enabled -Dshared-llvm=disabled -Ddraw-use-llvm=true \
		-Degl=enabled -Dgles1=disabled -Dgles2=enabled -Dopengl=true \
		-Dglx=disabled -Dgbm=disabled -Dglvnd=disabled -Dexpat=disabled -Dxmlconfig=disabled \
		-Dzstd=disabled -Dshader-cache=disabled -Dvalgrind=disabled -Dlibunwind=disabled \
		-Dlmsensors=disabled -Dbuild-tests=false
	ninja -C $(WORK)/build -j$(JOBS)
	ninja -C $(WORK)/build install

$(USR)/lib/libdrm.a:
	$(MAKE) -C $(FILES)/27-libdrm install

$(USR)/lib/libz.a:
	$(MAKE) -C $(FILES)/07-glib zlib

$(USR)/llvm/lib/libLLVMall.a:
	$(MAKE) -C $(FILES)/28-llvm-jit install

install: all
	$(VHD_MAN) $(VHD) mkdir /usr || true
	$(VHD_MAN) $(VHD) mkdir /usr/lib || true
	for f in $(USR)/lib/libEGL.so.1 $(USR)/lib/libGLESv2.so.2 $(USR)/lib/libgallium-*.so; do \
		n=$$(basename $$f); \
		llvm-strip -o $(WORK)/$$n $$f || exit 1; \
		$(VHD_MAN) $(VHD) delete /usr/lib/$$n || true; \
		$(VHD_MAN) $(VHD) import $(WORK)/$$n /usr/lib/$$n || exit 1; \
	done
