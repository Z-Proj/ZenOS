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

install: all

clean:
	rm -rf $(WORK)

.PHONY: all install clean
