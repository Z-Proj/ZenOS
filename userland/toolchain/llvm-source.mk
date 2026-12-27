TOOLCHAIN_DIR := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
USERLAND_DIR := $(abspath $(TOOLCHAIN_DIR)/..)
ROOT := $(abspath $(USERLAND_DIR)/..)
SYSROOT := $(USERLAND_DIR)/sysroot
VHD_MAN ?= $(ROOT)/vhd_man
VHD ?= $(ROOT)/ZenOS.vhd
LLVM_URL ?= https://github.com/llvm/llvm-project
LLVM_COMMIT ?= 87f0227cb60147a26a1eeb4fb06e3b505e9c7261
LLVM_SRC ?= $(USERLAND_DIR)/temp/llvm-project
LLVM_DIRS ?= llvm clang lld cmake third-party runtimes libc libcxx libcxxabi libunwind
LLVM_STAMP := $(LLVM_SRC)/.zenos-fetched

$(LLVM_STAMP):
	mkdir -p $(LLVM_SRC)
	git -C $(LLVM_SRC) init -q
	git -C $(LLVM_SRC) fetch --progress --depth 1 --filter=blob:none $(LLVM_URL) $(LLVM_COMMIT)
	git -C $(LLVM_SRC) sparse-checkout set --cone $(LLVM_DIRS)
	git -C $(LLVM_SRC) -c advice.detachedHead=false checkout FETCH_HEAD
	touch $@

LLVM_PATCHES := $(sort $(wildcard $(TOOLCHAIN_DIR)/llvm-patches/*.patch))
LLVM_PATCH_STAMP := $(LLVM_SRC)/.zenos-patched

$(LLVM_PATCH_STAMP): $(LLVM_STAMP) $(LLVM_PATCHES)
	git -C $(LLVM_SRC) checkout -q -- .
	for p in $(LLVM_PATCHES); do git -C $(LLVM_SRC) apply $$p || exit 1; done
	touch $@
