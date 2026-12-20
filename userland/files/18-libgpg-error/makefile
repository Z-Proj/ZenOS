NAME := libgpg-error
include ../../toolchain/deplib.mk

GPGERR_VER ?= 1.51
LIB := $(USR)/lib/libgpg-error.a

all: $(LIB)

$(eval $(call fetch_tar,https://gnupg.org/ftp/gcrypt/libgpg-error/libgpg-error-$(GPGERR_VER).tar.bz2,j))

$(LIB): $(WORK)/.src
	$(call autotools_build,--disable-nls --disable-doc --disable-tests --disable-languages --disable-threads)
