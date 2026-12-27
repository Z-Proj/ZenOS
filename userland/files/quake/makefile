APP      = quake
SYSROOT  ?= ../../sysroot
MLIBC_SYSROOT := $(abspath $(SYSROOT))
MLIBC_USR := $(MLIBC_SYSROOT)/usr
VHD_MAN   ?= ../../../vhd_man
VHD      ?= ../../../ZenOS.vhd
INSTALL_PATH ?= /bin/$(APP)

CC  := clang
LD  := ld.lld

SRC_DIR = src

CORE := chase cl_demo cl_input cl_main cl_parse cl_tent cmd common console crc cvar \
	d_edge d_fill d_init d_modech d_part d_polyse d_scan d_sky d_sprite d_surf d_vars d_zpoint \
	draw host host_cmd keys mathlib menu model net_loop net_main net_none net_vcr nonintel \
	pr_cmds pr_edict pr_exec r_aclip r_alias r_bsp r_draw r_edge r_efrag r_light r_main r_misc \
	r_part r_sky r_sprite r_surf r_vars sbar screen snd_dma snd_mem snd_mix sv_main sv_move \
	sv_phys sv_user view wad world zone cd_null sys_zenos vid_zenos snd_zenos

SRCS := $(addprefix $(SRC_DIR)/,$(addsuffix .c,$(CORE)))
OBJS := $(SRCS:.c=.o)

COMMON_CPPFLAGS := \
	--sysroot=$(MLIBC_SYSROOT) \
	-isystem $(MLIBC_USR)/include \
	-I ../.. \
	-I $(SRC_DIR)

COMMON_CFLAGS := \
	-m64 -O2 -fPIE -std=gnu99 \
	-fno-stack-protector -mno-red-zone -nostdlib -fwrapv -fcommon -fno-strict-aliasing \
	-D_DEFAULT_SOURCE \
	-Wno-implicit-function-declaration \
	-Wno-implicit-int \
	-Wno-int-conversion \
	-Wno-pointer-sign \
	-Wno-incompatible-pointer-types \
	-Wno-unused-function \
	-Wno-unused-variable \
	-Wno-deprecated-non-prototype \
	-Wno-unused-but-set-variable \
	-Wno-parentheses \
	-Wno-pointer-to-int-cast \
	-Wno-int-to-pointer-cast

COMMON_LDFLAGS := \
	-m elf_x86_64 -pie -e _start \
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
		$(MLIBC_USR)/lib/crtn.o -o $(APP).elf

install: $(APP)
	$(VHD_MAN) $(VHD) mkdir /bin || true
	$(VHD_MAN) $(VHD) delete $(INSTALL_PATH) || true
	$(VHD_MAN) $(VHD) import $(APP).elf $(INSTALL_PATH)
	$(VHD_MAN) $(VHD) mkdir /id1 || true
	if [ -f id1/pak0.pak ]; then \
		$(VHD_MAN) $(VHD) delete /id1/pak0.pak || true; \
		$(VHD_MAN) $(VHD) import id1/pak0.pak id1/pak0.pak; \
	fi
	if [ -f id1/pak1.pak ]; then \
		$(VHD_MAN) $(VHD) delete /id1/pak1.pak || true; \
		$(VHD_MAN) $(VHD) import id1/pak1.pak id1/pak1.pak; \
	fi

clean:
	rm -f $(OBJS) $(APP).elf
