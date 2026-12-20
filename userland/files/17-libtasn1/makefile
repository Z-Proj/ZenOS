NAME := libtasn1
include ../../toolchain/deplib.mk

TASN1_VER ?= 4.20.0
LIB := $(USR)/lib/libtasn1.a

all: $(LIB)

$(eval $(call fetch_tar,https://ftpmirror.gnu.org/libtasn1/libtasn1-$(TASN1_VER).tar.gz,z))

$(LIB): $(WORK)/.src
	$(call autotools_build,--disable-doc --disable-gcc-warnings --disable-gtk-doc)
