APP      = harp
SYSROOT  ?= ../../sysroot
MLIBC_SYSROOT := $(abspath $(SYSROOT))
MLIBC_USR := $(MLIBC_SYSROOT)/usr
VHD_MAN   ?= ../../../vhd_man
VHD      ?= ../../../ZenOS.vhd
INSTALL_PATH ?= /bin/$(APP)

CC  := clang
LD  := ld.lld

SRCS = harp_main.c harp_wm.c harp_draw.c harp_anim.c harp_menu.c harp_input.c harp_desktop.c harp_ctx.c harp_lock.c harp_stb_image_impl.c harp_stb_image_write_impl.c
OBJS = $(SRCS:.c=.o)

COMMON_CPPFLAGS := \
	--sysroot=$(MLIBC_SYSROOT) \
	-isystem $(MLIBC_USR)/include \
	-I ../.. -I . -I ../../include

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
		$(MLIBC_USR)/lib/libzicon.a \
		$(MLIBC_USR)/lib/libfont.a \
		$(MLIBC_USR)/lib/libfreetype.a \
		$(MLIBC_USR)/lib/crtn.o -o $(APP).elf

install: $(APP)
	$(VHD_MAN) $(VHD) mkdir /bin || true
	$(VHD_MAN) $(VHD) delete $(INSTALL_PATH) || true
	$(VHD_MAN) $(VHD) import $(APP).elf $(INSTALL_PATH)
	$(VHD_MAN) $(VHD) mkdir /lib || true
	$(VHD_MAN) $(VHD) mkdir /lib/harp || true
	$(VHD_MAN) $(VHD) mkdir /lib/harp/scrshot || true
	$(VHD_MAN) $(VHD) mkdir /lib/fonts || true
	$(VHD_MAN) $(VHD) delete /lib/fonts/default.ttf || true
	$(VHD_MAN) $(VHD) import assets/fonts/default.ttf /lib/fonts/default.ttf
	$(VHD_MAN) $(VHD) delete /lib/fonts/clock.ttf || true
	$(VHD_MAN) $(VHD) import assets/fonts/clock.ttf /lib/fonts/clock.ttf
	$(VHD_MAN) $(VHD) import assets/bg/bg1.jpg /lib/harp/bg1.jpg
	$(VHD_MAN) $(VHD) import assets/bg/bg2.jpg /lib/harp/bg2.jpg
	$(VHD_MAN) $(VHD) import assets/bg/bg3.jpg /lib/harp/bg3.jpg
	$(VHD_MAN) $(VHD) import assets/bg/bg4.jpg /lib/harp/bg4.jpg
	$(VHD_MAN) $(VHD) import assets/bg/bg5.jpg /lib/harp/bg5.jpg
	$(VHD_MAN) $(VHD) import assets/bg/bg6.jpg /lib/harp/bg6.jpg
	$(VHD_MAN) $(VHD) import assets/bg/bg7.jpg /lib/harp/bg7.jpg
	$(VHD_MAN) $(VHD) mkdir sys/crash
	$(VHD_MAN) $(VHD) import assets/crash/AC.tga sys/crash/AC.tga
	$(VHD_MAN) $(VHD) import assets/crash/DF.tga sys/crash/DF.tga
	$(VHD_MAN) $(VHD) import assets/crash/DIV0.tga sys/crash/DIV0.tga
	$(VHD_MAN) $(VHD) import assets/crash/EXCEPTION.tga sys/crash/EXCEPTION.tga
	$(VHD_MAN) $(VHD) import assets/crash/GPF.tga sys/crash/GPF.tga
	$(VHD_MAN) $(VHD) import assets/crash/MC.tga sys/crash/MC.tga
	$(VHD_MAN) $(VHD) import assets/crash/PF.tga sys/crash/PF.tga
	$(VHD_MAN) $(VHD) import assets/crash/SIMD.tga sys/crash/SIMD.tga
	$(VHD_MAN) $(VHD) import assets/crash/SNP.tga sys/crash/SNP.tga
	$(VHD_MAN) $(VHD) import assets/crash/SS.tga sys/crash/SS.tga
	$(VHD_MAN) $(VHD) import assets/crash/TSS.tga sys/crash/TSS.tga
	$(VHD_MAN) $(VHD) import assets/crash/UD.tga sys/crash/UD.tga
	$(VHD_MAN) $(VHD) mkdir /lib/harp/icons || true
	$(VHD_MAN) $(VHD) mkdir /lib/harp/other || true
	for d in assets/icons/*/; do \
		n=$$(basename "$$d"); \
		f="$$d$${n}_256x256x32.png"; \
		t=$$(echo "$$n" | tr ' ' '_'); \
		if [ -f "$$f" ]; then \
			$(VHD_MAN) $(VHD) delete "/lib/harp/icons/$$t.png" || true; \
			$(VHD_MAN) $(VHD) import "$$f" "/lib/harp/icons/$$t.png"; \
		fi; \
	done
	$(VHD_MAN) $(VHD) mkdir /lib/harp/desktop || true
	$(VHD_MAN) $(VHD) mkdir /root || true
	$(VHD_MAN) $(VHD) mkdir /root/Desktop || true
	$(VHD_MAN) $(VHD) mkdir /lib/harp/skel || true
	for f in assets/desktop/*.png assets/desktop/LICENSE; do \
		$(VHD_MAN) $(VHD) delete "/lib/harp/desktop/$${f##*/}" || true; \
		$(VHD_MAN) $(VHD) import "$$f" "/lib/harp/desktop/$${f##*/}"; \
	done
	for f in assets/shortcuts/*.app; do \
		$(VHD_MAN) $(VHD) delete "/root/Desktop/$${f##*/}" || true; \
		$(VHD_MAN) $(VHD) import "$$f" "/root/Desktop/$${f##*/}"; \
		$(VHD_MAN) $(VHD) delete "/lib/harp/skel/$${f##*/}" || true; \
		$(VHD_MAN) $(VHD) import "$$f" "/lib/harp/skel/$${f##*/}"; \
	done
	for o in power restart network; do \
		$(VHD_MAN) $(VHD) delete /lib/harp/other/$$o.png || true; \
		$(VHD_MAN) $(VHD) import assets/other/$$o.png /lib/harp/other/$$o.png; \
	done
	$(VHD_MAN) $(VHD) mkdir /usr || true; \
	$(VHD_MAN) $(VHD) mkdir /usr/include || true; \
	$(VHD_MAN) $(VHD) import ../../include/harp_api.h usr/include/harp_api.h
	$(VHD_MAN) $(VHD) import ../../include/nk_harp.h usr/include/nk_harp.h
	$(VHD_MAN) $(VHD) import ../../include/nuklear.h usr/include/nuklear.h

clean:
	rm -f $(OBJS) $(APP).elf
