APP      = harp
SYSROOT  ?= ../../sysroot
MLIBC_SYSROOT := $(abspath $(SYSROOT))
MLIBC_USR := $(MLIBC_SYSROOT)/usr
FATMAN   ?= ../../../fat_man
VHD      ?= ../../../ZenOS.vhd
INSTALL_PATH ?= /bin/$(APP)

CC  := clang
LD  := ld.lld

SRCS = harp_main.c harp_wm.c harp_draw.c harp_anim.c harp_menu.c harp_input.c harp_stb_image_impl.c harp_stb_image_write_impl.c
OBJS = $(SRCS:.c=.o)

COMMON_CPPFLAGS := \
	--sysroot=$(MLIBC_SYSROOT) \
	-isystem $(MLIBC_USR)/include \
	-I ../.. -I .

COMMON_CFLAGS := \
	-m64 -O3 -fPIE -fomit-frame-pointer -flto -ffast-math \
	-fno-stack-protector -mno-red-zone -nostdlib -finline-functions \
	-fvisibility=hidden \
	-fmerge-all-constants \
	-fno-unwind-tables \
	-fno-asynchronous-unwind-tables

COMMON_LDFLAGS := \
	-m elf_x86_64 -pie -e _start -s \
	-z max-page-size=0x1000 \
	-dynamic-linker /usr/lib/ld.so \
	-rpath /usr/lib \
	-L$(MLIBC_USR)/lib

all: $(APP)

%.o: %.c
	$(CC) $(COMMON_CPPFLAGS) $(COMMON_CFLAGS) -c $< -o $@

$(APP): $(OBJS)
	$(LD) $(COMMON_LDFLAGS) \
		$(MLIBC_USR)/lib/crti.o $(MLIBC_USR)/lib/crt0.o \
		$(OBJS) -l:libc.so -l:libm.so \
		$(MLIBC_USR)/lib/libfont.a \
		$(MLIBC_USR)/lib/libfreetype.a \
		$(MLIBC_USR)/lib/crtn.o -o $(APP).elf

install: $(APP)
	$(FATMAN) $(VHD) mkdir /bin || true
	$(FATMAN) $(VHD) delete $(INSTALL_PATH) || true
	$(FATMAN) $(VHD) import $(APP).elf $(INSTALL_PATH)
	$(FATMAN) $(VHD) mkdir /lib || true
	$(FATMAN) $(VHD) mkdir /lib/harp || true
	$(FATMAN) $(VHD) mkdir /lib/harp/scrshot || true
	$(FATMAN) $(VHD) mkdir /lib/fonts || true
	$(FATMAN) $(VHD) delete /lib/fonts/default.ttf || true
	$(FATMAN) $(VHD) import assets/fonts/default.ttf /lib/fonts/default.ttf
	$(FATMAN) $(VHD) import assets/bg/bg1.jpg /lib/harp/bg1.jpg
	$(FATMAN) $(VHD) import assets/bg/bg2.jpg /lib/harp/bg2.jpg
	$(FATMAN) $(VHD) import assets/bg/bg3.jpg /lib/harp/bg3.jpg
	$(FATMAN) $(VHD) import assets/bg/bg4.jpg /lib/harp/bg4.jpg
	$(FATMAN) $(VHD) import assets/bg/bg5.jpg /lib/harp/bg5.jpg
	$(FATMAN) $(VHD) import assets/bg/bg6.jpg /lib/harp/bg6.jpg
	$(FATMAN) $(VHD) import assets/bg/bg7.jpg /lib/harp/bg7.jpg
	$(FATMAN) $(VHD) import assets/bg/bg8.jpg /lib/harp/bg8.jpg
	$(FATMAN) $(VHD) import assets/bg/bg9.jpg /lib/harp/bg9.jpg
	$(FATMAN) $(VHD) import assets/other/splash.tga /sys/splash.tga
	$(FATMAN) $(VHD) mkdir sys/crash
	$(FATMAN) $(VHD) import assets/crash/AC.tga sys/crash/AC.tga
	$(FATMAN) $(VHD) import assets/crash/DF.tga sys/crash/DF.tga
	$(FATMAN) $(VHD) import assets/crash/DIV0.tga sys/crash/DIV0.tga
	$(FATMAN) $(VHD) import assets/crash/EXCEPTION.tga sys/crash/EXCEPTION.tga
	$(FATMAN) $(VHD) import assets/crash/GPF.tga sys/crash/GPF.tga
	$(FATMAN) $(VHD) import assets/crash/MC.tga sys/crash/MC.tga
	$(FATMAN) $(VHD) import assets/crash/PF.tga sys/crash/PF.tga
	$(FATMAN) $(VHD) import assets/crash/SIMD.tga sys/crash/SIMD.tga
	$(FATMAN) $(VHD) import assets/crash/SNP.tga sys/crash/SNP.tga
	$(FATMAN) $(VHD) import assets/crash/SS.tga sys/crash/SS.tga
	$(FATMAN) $(VHD) import assets/crash/TSS.tga sys/crash/TSS.tga
	$(FATMAN) $(VHD) import assets/crash/UD.tga sys/crash/UD.tga
	$(FATMAN) $(VHD) mkdir /lib/harp/icons || true
	$(FATMAN) $(VHD) mkdir /lib/harp/other || true
	for d in assets/icons/*/; do \
		n=$$(basename "$$d"); \
		f="$$d$${n}_256x256x32.png"; \
		t=$$(echo "$$n" | tr ' ' '_'); \
		if [ -f "$$f" ]; then \
			$(FATMAN) $(VHD) delete "/lib/harp/icons/$$t.png" || true; \
			$(FATMAN) $(VHD) import "$$f" "/lib/harp/icons/$$t.png"; \
		fi; \
	done
	for o in power restart network; do \
		$(FATMAN) $(VHD) delete /lib/harp/other/$$o.png || true; \
		$(FATMAN) $(VHD) import assets/other/$$o.png /lib/harp/other/$$o.png; \
	done
	$(FATMAN) $(VHD) mkdir /usr || true; \
	$(FATMAN) $(VHD) mkdir /usr/include || true; \
	$(FATMAN) $(VHD) import ../../include/harp_api.h usr/include/harp_api.h
	$(FATMAN) $(VHD) import ../../include/nk_harp.h usr/include/nk_harp.h
	$(FATMAN) $(VHD) import ../../include/nuklear.h usr/include/nuklear.h

clean:
	rm -f $(OBJS) $(APP).elf
