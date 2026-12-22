NAME := expat
include ../../toolchain/deplib.mk

EXPAT_TAG ?= R_2_7_1
LIB := $(USR)/lib/libexpat.a

all: $(LIB)

$(eval $(call fetch,libexpat/libexpat,$(EXPAT_TAG)))

$(LIB): $(WORK)/.src
	rm -rf $(WORK)/build
	$(CMAKE) -S $(WORK)/expat -B $(WORK)/build -DEXPAT_SHARED_LIBS=OFF -DCMAKE_C_FLAGS="-O2 -D_DEFAULT_SOURCE" -DEXPAT_BUILD_TOOLS=OFF \
		-DEXPAT_BUILD_EXAMPLES=OFF -DEXPAT_BUILD_TESTS=OFF -DEXPAT_BUILD_DOCS=OFF
	ninja -C $(WORK)/build
	ninja -C $(WORK)/build install
