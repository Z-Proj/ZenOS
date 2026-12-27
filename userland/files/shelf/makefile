APP = shelf
LDLIBS = -l:libzui.so -l:libnuklear.so
CPPFLAGS = -I ../../include

INSTALL_HOOK = \
	$(VHD_MAN) $(VHD) mkdir /usr || true; \
	$(VHD_MAN) $(VHD) mkdir /usr/include || true; \
	$(VHD_MAN) $(VHD) mkdir /usr/include/shelf

include ../../mlibc_app.mk
