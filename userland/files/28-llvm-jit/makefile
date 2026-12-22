NAME := llvm-jit
include ../../toolchain/deplib.mk
include ../../toolchain/llvm-source.mk

PREFIX := $(USR)/llvm
LIB := $(PREFIX)/lib/libLLVMall.a
LINK_JOBS ?= 1

all: $(LIB)

$(LIB): $(LLVM_PATCH_STAMP) $(TC)/zenos.cmake $(TC)/llvm-cpuset.h $(USR)/lib/libc++.a makefile
	cmake -S $(LLVM_SRC)/llvm -B $(WORK)/build -G Ninja \
		-DCMAKE_TOOLCHAIN_FILE=$(TC)/zenos.cmake -DCMAKE_BUILD_TYPE=MinSizeRel \
		-DCMAKE_INSTALL_PREFIX=$(PREFIX) -DCMAKE_CXX_FLAGS="-include $(TC)/llvm-cpuset.h" -DLLVM_TARGETS_TO_BUILD=X86 \
		-DLLVM_HOST_TRIPLE=x86_64-unknown-linux-gnu -DLLVM_DEFAULT_TARGET_TRIPLE=x86_64-unknown-linux-gnu \
		-DLLVM_ENABLE_PIC=ON -DLLVM_ENABLE_THREADS=ON -DLLVM_ENABLE_RTTI=OFF \
		-DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF \
		-DLLVM_ENABLE_LIBEDIT=OFF -DLLVM_ENABLE_TERMINFO=OFF -DLLVM_ENABLE_PLUGINS=OFF \
		-DLLVM_BUILD_TOOLS=OFF -DLLVM_INCLUDE_TOOLS=OFF -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF \
		-DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_PARALLEL_LINK_JOBS=$(LINK_JOBS)
	ninja -C $(WORK)/build -j$(JOBS) install-llvm-libraries install-llvm-headers
	rm -f $@
	cd $(PREFIX)/lib && { echo "create libLLVMall.a"; for a in libLLVM[A-Z]*.a; do [ "$$a" = libLLVMall.a ] || echo "addlib $$a"; done; echo save; echo end; } | llvm-ar -M

$(USR)/lib/libc++.a:
	$(MAKE) -C $(FILES)/06-libcxx install
