APP = rv32

INSTALL_HOOK = \
	$(FATMAN) $(VHD) delete /linux.image || true; \
	$(FATMAN) $(VHD) import linux-6.8-rc1-rv32nommu-img /linux.image

include ../../mlibc_app.mk