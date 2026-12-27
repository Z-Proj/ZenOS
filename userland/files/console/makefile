APP  = console
SRCS = console.c

USER_OPT = -O3
CPPFLAGS += -I ../02-libfont -I ../01-freetype/freetype/include -I ../01-freetype/freetype/include/freetype/config
CFLAGS += -flto -ffast-math -fvisibility=hidden -finline-functions -fmerge-all-constants \
	-fno-unwind-tables -fno-asynchronous-unwind-tables
LDFLAGS += -s
LDLIBS += $(MLIBC_USR)/lib/libfont.a $(MLIBC_USR)/lib/libfreetype.a
INSTALL_HOOK = \
	$(VHD_MAN) $(VHD) mkdir /lib || true; \
	$(VHD_MAN) $(VHD) mkdir /lib/fonts || true; \
	$(VHD_MAN) $(VHD) delete /lib/fonts/monospace.ttf || true; \
	$(VHD_MAN) $(VHD) import monospace.ttf /lib/fonts/monospace.ttf

include ../../mlibc_app.mk
