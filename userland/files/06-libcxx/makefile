include ../../toolchain/llvm-source.mk

BUILD := $(USERLAND_DIR)/temp/libcxx-build

all: $(BUILD)/build.ninja
	ninja -C $(BUILD) cxx cxxabi unwind

$(BUILD)/build.ninja: $(LLVM_PATCH_STAMP) $(TOOLCHAIN_DIR)/zenos.cmake makefile
	cmake -S $(LLVM_SRC)/runtimes -B $(BUILD) -G Ninja \
		-DCMAKE_TOOLCHAIN_FILE=$(TOOLCHAIN_DIR)/zenos.cmake \
		-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
		-DCMAKE_BUILD_TYPE=MinSizeRel \
		-DCMAKE_POSITION_INDEPENDENT_CODE=ON \
		-DCMAKE_INSTALL_PREFIX=$(SYSROOT)/usr \
		-DLLVM_ENABLE_RUNTIMES="libcxx;libcxxabi;libunwind" \
		-DLLVM_INCLUDE_TESTS=OFF \
		-DLIBCXX_ENABLE_SHARED=OFF \
		-DLIBCXXABI_ENABLE_SHARED=OFF \
		-DLIBUNWIND_ENABLE_SHARED=OFF \
		-DLIBCXXABI_USE_LLVM_UNWINDER=ON \
		-DLIBCXX_HAS_PTHREAD_API=ON \
		-DLIBCXX_EXTRA_SITE_DEFINES=_LIBCPP_PROVIDES_DEFAULT_RUNE_TABLE \
		-DLIBCXXABI_HAS_PTHREAD_API=ON \
		-DLIBCXX_INCLUDE_BENCHMARKS=OFF

install: all
	ninja -C $(BUILD) install-cxx install-cxxabi install-unwind

clean:
	rm -rf $(BUILD)

.PHONY: all install clean
