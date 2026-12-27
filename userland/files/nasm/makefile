USERLAND_DIR := $(abspath ../..)
ROOT := $(abspath $(USERLAND_DIR)/..)
VHD_MAN ?= $(ROOT)/vhd_man
VHD ?= $(ROOT)/ZenOS.vhd
NASM_URL ?= https://github.com/netwide-assembler/nasm
NASM_COMMIT ?= cd37b81b320ead83ca5a6bbce5da0a6456663bc6
SRC := $(USERLAND_DIR)/temp/nasm
CC_WRAPPER := $(USERLAND_DIR)/toolchain/zenos-cc

all: $(SRC)/nasm

$(SRC)/autogen.sh:
	mkdir -p $(SRC)
	git -C $(SRC) init -q
	git -C $(SRC) fetch -q --depth 1 $(NASM_URL) $(NASM_COMMIT)
	git -C $(SRC) -c advice.detachedHead=false checkout -q FETCH_HEAD

$(SRC)/Makefile: $(SRC)/autogen.sh
	cd $(SRC) && ./autogen.sh && ./configure --build=x86_64-pc-linux-gnu --host=x86_64-zenos-linux-gnu \
		CC=$(CC_WRAPPER) AR=llvm-ar RANLIB=llvm-ranlib CFLAGS=-O2

$(SRC)/nasm: $(SRC)/Makefile $(CC_WRAPPER)
	$(MAKE) -C $(SRC) nasm ndisasm

install: all
	llvm-strip $(SRC)/nasm $(SRC)/ndisasm
	$(VHD_MAN) $(VHD) mkdir /bin || true
	for t in nasm ndisasm; do \
		$(VHD_MAN) $(VHD) delete /bin/$$t || true; \
		$(VHD_MAN) $(VHD) import $(SRC)/$$t /bin/$$t || exit 1; \
	done

clean:
	[ ! -f $(SRC)/Makefile ] || $(MAKE) -C $(SRC) clean

.PHONY: all install clean
