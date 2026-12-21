APP = tcc
SRCS = tcc.c

CLANG_RES := $(shell clang -print-resource-dir 2>/dev/null)/include
GCC_RES := $(shell gcc -print-file-name=include 2>/dev/null)
COMPILER_INC := $(if $(wildcard $(CLANG_RES)/stdarg.h),$(CLANG_RES),$(GCC_RES))
CC_HOST := $(shell which clang 2>/dev/null || which gcc)

CC := $(CC_HOST)
CFLAGS += -nostdinc -I $(COMPILER_INC) -DONE_SOURCE=1 -DTCC_TARGET_X86_64=1 \
	-DTCC_TARGET_ZENOS=1 -DCONFIG_TCC_STATIC=1 -Wno-unused-function \
	-Wno-unused-variable -Wno-implicit-function-declaration

libtcc1.a: lib/libtcc1.c
	$(CC) $(COMMON_CPPFLAGS) $(CPPFLAGS) $(COMMON_CFLAGS) $(CFLAGS) -fno-lto -c lib/libtcc1.c -o libtcc1.o
	llvm-ar rcs libtcc1.a libtcc1.o

$(APP): libtcc1.a

INSTALL_HOOK = $(FATMAN) $(VHD) mkdir /lib || true; \
	$(FATMAN) $(VHD) mkdir /lib/tcc || true; \
	$(FATMAN) $(VHD) mkdir /lib/tcc/include || true; \
	$(FATMAN) $(VHD) import ../../userlib.h usr/userlib.h || true; \
	if [ -f libtcc1.a ]; then $(FATMAN) $(VHD) import libtcc1.a /lib/tcc/libtcc1.a || true; fi; \
	for hdr in include/*; do \
		$(FATMAN) $(VHD) import $$hdr /lib/tcc/include/$$(basename $$hdr) || true; \
	done

include ../../mlibc_app.mk