APP = rv32

INSTALL_HOOK = \
	$(VHD_MAN) $(VHD) delete /linux.image || true; \
	$(VHD_MAN) $(VHD) delete /doomlinux.image || true; \
	$(VHD_MAN) $(VHD) import linux-6.8-rc1-rv32nommu-img /linux.image || true; \
	$(VHD_MAN) $(VHD) import linux-5.19-emdoom-img /doomlinux.image

include ../../mlibc_app.mk
