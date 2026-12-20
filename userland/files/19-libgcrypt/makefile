NAME := libgcrypt
include ../../toolchain/deplib.mk

GCRYPT_VER ?= 1.11.0
LIB := $(USR)/lib/libgcrypt.a

all: $(LIB)

$(eval $(call fetch_tar,https://gnupg.org/ftp/gcrypt/libgcrypt/libgcrypt-$(GCRYPT_VER).tar.bz2,j))

$(LIB): $(WORK)/.src $(USR)/lib/libgpg-error.a
	$(call autotools_build,--disable-doc --disable-asm --disable-padlock-support --with-libgpg-error-prefix=$(USR))

$(USR)/lib/libgpg-error.a:
	$(MAKE) -C $(FILES)/18-libgpg-error install
