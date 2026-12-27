include ../../toolchain/llvm-source.mk

BUILD := $(USERLAND_DIR)/temp/llvm-build
VER := 20
TOOLS := llvm-ar llvm-nm llvm-objcopy llvm-objdump llvm-readobj
STUBS := clang++=clang llvm-ranlib=llvm-ar llvm-strip=llvm-objcopy llvm-readelf=llvm-readobj \
	cc=clang c++=clang ar=llvm-ar ranlib=llvm-ar nm=llvm-nm strip=llvm-objcopy \
	objcopy=llvm-objcopy objdump=llvm-objdump ld=ld.lld
STUB_ELFS := $(foreach s,$(STUBS),$(firstword $(subst =, ,$(s))).elf)

all: $(BUILD)/build.ninja $(STUB_ELFS)
	ninja -C $(BUILD) clang lld clang-resource-headers $(TOOLS)

$(BUILD)/build.ninja: $(LLVM_PATCH_STAMP) $(TOOLCHAIN_DIR)/zenos.cmake makefile
	cmake -S $(LLVM_SRC)/llvm -B $(BUILD) -G Ninja \
		-DCMAKE_TOOLCHAIN_FILE=$(TOOLCHAIN_DIR)/zenos.cmake \
		-DCMAKE_BUILD_TYPE=MinSizeRel \
		-DLLVM_ENABLE_PROJECTS="clang;lld" \
		-DLLVM_TARGETS_TO_BUILD=X86 \
		-DLLVM_HOST_TRIPLE=x86_64-unknown-linux-gnu \
		-DLLVM_DEFAULT_TARGET_TRIPLE=x86_64-unknown-linux-gnu \
		-DLLVM_ENABLE_THREADS=OFF \
		-DLLVM_ENABLE_ZLIB=OFF \
		-DLLVM_ENABLE_ZSTD=OFF \
		-DLLVM_ENABLE_LIBXML2=OFF \
		-DLLVM_ENABLE_LIBEDIT=OFF \
		-DLLVM_ENABLE_TERMINFO=OFF \
		-DLLVM_ENABLE_PLUGINS=OFF \
		-DLLVM_INCLUDE_TESTS=OFF \
		-DLLVM_INCLUDE_EXAMPLES=OFF \
		-DLLVM_INCLUDE_BENCHMARKS=OFF \
		-DCLANG_ENABLE_ARCMT=OFF \
		-DCLANG_ENABLE_STATIC_ANALYZER=OFF \
		-DCLANG_SPAWN_CC1=OFF \
		-DCLANG_DEFAULT_LINKER=lld \
		-DCLANG_CONFIG_FILE_SYSTEM_DIR=/etc/clang

$(STUB_ELFS): %.elf: launcher.c $(TOOLCHAIN_DIR)/zenos-cc makefile
	$(TOOLCHAIN_DIR)/zenos-cc -Os -DTARGET='"/bin/$(patsubst $*=%,%,$(filter $*=%,$(STUBS)))"' $(if $(filter cc,$*),-DARGV0='"clang"') $(if $(filter c++,$*),-DARGV0='"clang++"') $< -o $@

install: all
	for t in clang lld $(TOOLS); do llvm-strip -o $(BUILD)/$$t.stripped $(BUILD)/bin/$$t || exit 1; done
	for d in /tmp /bin /etc /etc/clang /lib /lib/clang /lib/clang/$(VER) /lib/clang/$(VER)/include; do \
		$(VHD_MAN) $(VHD) mkdir $$d || true; \
	done
	for p in $(BUILD)/clang.stripped:/bin/clang $(BUILD)/lld.stripped:/bin/ld.lld $(foreach s,$(STUB_ELFS),$(s):/bin/$(basename $(s))) \
		$(foreach t,$(TOOLS),$(BUILD)/$(t).stripped:/bin/$(t)) \
		clang.cfg:/etc/clang/clang.cfg clang++.cfg:/etc/clang/clang++.cfg; do \
		$(VHD_MAN) $(VHD) delete $${p#*:} || true; \
		$(VHD_MAN) $(VHD) import $${p%%:*} $${p#*:} || exit 1; \
	done
	cd $(BUILD)/lib/clang/$(VER)/include && \
		find . -mindepth 1 -type d | sed 's|^\./||' | while read -r d; do \
			$(VHD_MAN) $(VHD) mkdir "/lib/clang/$(VER)/include/$$d" >/dev/null 2>&1 || true; \
		done; \
		find . -type f | sed 's|^\./||' | while read -r f; do \
			$(VHD_MAN) $(VHD) import "$$f" "/lib/clang/$(VER)/include/$$f" >/dev/null || echo "failed: $$f"; \
		done
	$(MAKE) kernel-src

kernel-src:
	cd $(abspath ../../..) && for d in /ZenOS $$(find src -type d | sed 's|^|/ZenOS/|'); do \
		$(abspath $(VHD_MAN)) $(abspath $(VHD)) mkdir $$d >/dev/null 2>&1 || true; \
	done && for f in linker.ld $$(find src -type f ! -name '*.o' ! -name '*.d'); do \
		$(abspath $(VHD_MAN)) $(abspath $(VHD)) delete /ZenOS/$$f >/dev/null 2>&1 || true; \
		$(abspath $(VHD_MAN)) $(abspath $(VHD)) import $$f /ZenOS/$$f >/dev/null || exit 1; \
	done && \
	{ $(abspath $(VHD_MAN)) $(abspath $(VHD)) delete /ZenOS/makefile >/dev/null 2>&1 || true; } && \
	$(abspath $(VHD_MAN)) $(abspath $(VHD)) import makefile.zenos /ZenOS/makefile >/dev/null

clean:
	rm -rf $(BUILD) $(STUB_ELFS)

.PHONY: all install clean kernel-src
