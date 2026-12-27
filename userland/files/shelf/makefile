APP = shelf
LDLIBS = -l:libnuklear.so ../../sysroot/usr/lib/libzicon.a ../../sysroot/usr/lib/libfont.a ../../sysroot/usr/lib/libfreetype.a
CPPFLAGS = -I ../../include

INSTALL_HOOK = \
	$(VHD_MAN) $(VHD) mkdir /usr || true; \
	$(VHD_MAN) $(VHD) mkdir /usr/include || true; \
	$(VHD_MAN) $(VHD) mkdir /usr/include/shelf || true; \
	$(VHD_MAN) $(VHD) import ../../include/shelf_dialog.h usr/include/shelf/shelf_dialog.h

include ../../mlibc_app.mk
