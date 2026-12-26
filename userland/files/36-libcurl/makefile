NAME := libcurl
include ../../toolchain/deplib.mk

CURL_VER ?= 8.11.1
CURL_TAG ?= curl-8_11_1
LIB := $(USR)/lib/libcurl.a
OBJ = $(WORK)/obj
SRCS = $(shell find $(WORK)/lib -name '*.c')

all: $(LIB)

$(eval $(call fetch,curl/curl,$(CURL_TAG)))

$(USR)/lib/libssl.a:
	$(MAKE) -C ../22-openssl

$(USR)/lib/libz.a:
	$(MAKE) -C ../07-glib zlib

$(LIB): $(WORK)/.src $(USR)/lib/libssl.a $(USR)/lib/libz.a curl_config.h makefile
	rm -rf $(OBJ) && mkdir -p $(OBJ) $(USR)/include/curl $(USR)/lib/pkgconfig
	cp curl_config.h $(WORK)/lib/curl_config.h
	find $(WORK)/lib -name '*.c' | xargs -P $(JOBS) -I{} sh -c '$(TC)/zenos-cc -O2 -fPIC -fno-stack-protector -D_GNU_SOURCE -DHAVE_CONFIG_H -DBUILDING_LIBCURL -DCURL_STATICLIB -I$(WORK)/include -I$(WORK)/lib -w -c "$$1" -o "$(OBJ)/$$(echo "$$1" | tr / _).o"' _ {}
	rm -f $@
	llvm-ar rcs $@ $(OBJ)/*.o
	cp $(WORK)/include/curl/*.h $(USR)/include/curl/
	printf '%s\n' 'prefix=$(USR)' 'libdir=$${prefix}/lib' 'includedir=$${prefix}/include' 'Name: libcurl' 'Description: libcurl' 'Version: $(CURL_VER)' 'Libs: -L$${libdir} -lcurl -lssl -lcrypto -lz' 'Cflags: -I$${includedir} -DCURL_STATICLIB' > $(USR)/lib/pkgconfig/libcurl.pc
