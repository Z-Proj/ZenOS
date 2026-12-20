NAME := openssl
include ../../toolchain/deplib.mk

SSL_VER ?= 3.4.1
LIB := $(USR)/lib/libssl.a

all: $(LIB)

$(eval $(call fetch_tar,$(GH)/openssl/openssl/releases/download/openssl-$(SSL_VER)/openssl-$(SSL_VER).tar.gz,z))

$(LIB): $(WORK)/.src
	cd $(WORK) && ./Configure linux-x86_64 CC=$(TC)/zenos-cc AR=llvm-ar RANLIB=llvm-ranlib \
		no-shared no-asm no-tests no-docs no-async no-dso no-engine no-afalgeng no-ktls no-ui-console \
		-fPIC -O2 --prefix=$(USR) --openssldir=/certs --libdir=lib
	$(MAKE) -C $(WORK) -j$(JOBS) build_libs
	$(MAKE) -C $(WORK) install_dev
