ROOT := $(abspath ../../..)
USERLAND_DIR := $(ROOT)/userland
TC := $(USERLAND_DIR)/toolchain
USR := $(USERLAND_DIR)/sysroot/usr
WORK := $(USERLAND_DIR)/temp/icu

ICU_VER ?= 78.3
ICU_URL := https://github.com/unicode-org/icu/releases/download/release-$(ICU_VER)/icu4c-$(ICU_VER)-sources.tgz
SRC := $(WORK)/icu/source
JOBS := $(shell nproc 2>/dev/null || echo 4)

BUILD_TRIPLE := x86_64-pc-linux-gnu
HOST_TRIPLE := x86_64-unknown-linux-gnu

all: $(USR)/lib/libicuuc.a

$(SRC)/configure:
	mkdir -p $(WORK)
	curl -fsSL $(ICU_URL) | tar -xz -C $(WORK)

$(WORK)/.native: $(SRC)/configure
	rm -rf $(WORK)/native
	mkdir -p $(WORK)/native
	cd $(WORK)/native && CC=cc CXX=c++ $(SRC)/configure \
		--disable-shared --enable-static --disable-tests --disable-samples \
		--disable-extras --disable-layoutex
	$(MAKE) -C $(WORK)/native -j$(JOBS)
	touch $@

$(WORK)/.cross: $(WORK)/.native
	rm -rf $(WORK)/cross
	mkdir -p $(WORK)/cross
	cd $(WORK)/cross && CC=$(TC)/zenos-cc CXX=$(TC)/zenos-c++ \
		CFLAGS="-O2 -fPIC" CXXFLAGS="-O2 -fPIC -std=c++17" $(SRC)/configure \
		--build=$(BUILD_TRIPLE) --host=$(HOST_TRIPLE) \
		--with-cross-build=$(WORK)/native --prefix=$(USR) \
		--disable-shared --enable-static --disable-tools --disable-tests \
		--disable-samples --disable-extras --disable-layoutex --disable-icuio \
		--disable-dyload --with-data-packaging=static
	$(MAKE) -C $(WORK)/cross -j$(JOBS)
	touch $@

$(USR)/lib/libicuuc.a: $(WORK)/.cross
	$(MAKE) -C $(WORK)/cross install
	sed -i 's| -lstdc++| -lc++ -lc++abi|g' $(USR)/lib/pkgconfig/icu-*.pc

install: all

clean:
	rm -rf $(WORK)

.PHONY: all install clean
