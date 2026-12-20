NAME := libpsl
include ../../toolchain/deplib.mk

PSL_VER ?= 0.21.5
LIB := $(USR)/lib/libpsl.a
COMMA := ,

all: $(LIB)

$(eval $(call fetch_tar,$(GH)/rockdaboot/libpsl/releases/download/$(PSL_VER)/libpsl-$(PSL_VER).tar.gz,z))

$(LIB): $(WORK)/.src $(USR)/lib/libicuuc.a
	$(call autotools_build,--disable-man --disable-gtk-doc --enable-runtime=libicu --enable-builtin LIBS="-Wl$(COMMA)--start-group -lc++ -lc++abi -lunwind -Wl$(COMMA)--end-group")

$(USR)/lib/libicuuc.a:
	$(MAKE) -C $(FILES)/08-icu install
