NAME := libxslt
include ../../toolchain/deplib.mk

XSLT_VER ?= 1.1.45
LIB := $(USR)/lib/libxslt.a

all: $(LIB)

$(eval $(call fetch,GNOME/libxslt,v$(XSLT_VER)))

$(LIB): $(WORK)/.src $(USR)/lib/libxml2.a
	$(call cmake_build,-DLIBXSLT_WITH_PYTHON=OFF -DLIBXSLT_WITH_PROGRAMS=OFF -DLIBXSLT_WITH_TESTS=OFF -DLIBXSLT_WITH_CRYPTO=OFF -DLIBXSLT_WITH_MODULES=OFF)
	$(PCFIX) $(USR)/lib/pkgconfig/libxslt.pc $(USR)/lib/pkgconfig/libexslt.pc

$(USR)/lib/libxml2.a:
	$(MAKE) -C $(FILES)/14-libxml2 install
