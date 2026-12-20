ROOT := $(abspath ../../..)
USERLAND_DIR := $(ROOT)/userland
TC := $(USERLAND_DIR)/toolchain
FILES := $(USERLAND_DIR)/files
USR := $(USERLAND_DIR)/sysroot/usr
WORK := $(USERLAND_DIR)/temp/$(NAME)
GH := https://github.com

export PATH := $(TC)/bin:$(PATH)
export PKG_CONFIG_LIBDIR := $(USR)/lib/pkgconfig
export PKG_CONFIG_PATH :=

.DEFAULT_GOAL := all

CMAKE = cmake -G Ninja -DCMAKE_TOOLCHAIN_FILE=$(TC)/zenos.cmake \
	-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$(USR) \
	-DCMAKE_PREFIX_PATH=$(USR) -DBUILD_SHARED_LIBS=OFF \
	-DCMAKE_POSITION_INDEPENDENT_CODE=ON \
	-DCMAKE_C_FLAGS="-O2" -DCMAKE_CXX_FLAGS="-O2"

define fetch
$(WORK)/.src:
	mkdir -p $(WORK)
	curl -fsSL $(GH)/$(1)/archive/refs/tags/$(2).tar.gz | tar -xz -C $(WORK) --strip-components=1
	touch $$@
endef

define cmake_build
	rm -rf $(WORK)/build
	$(CMAKE) -S $(WORK) -B $(WORK)/build $(1)
	ninja -C $(WORK)/build
	ninja -C $(WORK)/build install
endef

JOBS ?= $(shell nproc 2>/dev/null || echo 4)
CROSS_ENV := CC="$(TC)/zenos-cc" CXX="$(TC)/zenos-c++" AR=llvm-ar RANLIB=llvm-ranlib STRIP=llvm-strip

define fetch_tar
$(WORK)/.src:
	mkdir -p $(WORK)
	curl -fsSL $(1) | tar -x$(2) -C $(WORK) --strip-components=1
	touch $$@
endef

define autotools_build
	cd $(WORK) && $(CROSS_ENV) CFLAGS="-O2 -fPIC" ./configure --build=x86_64-pc-linux-gnu \
		--host=x86_64-unknown-linux-gnu --prefix=$(USR) --libdir=$(USR)/lib \
		--disable-shared --enable-static $(1)
	$(MAKE) -C $(WORK) -j$(JOBS)
	$(MAKE) -C $(WORK) install
endef

install: all

clean:
	rm -rf $(WORK)

.PHONY: all install clean
