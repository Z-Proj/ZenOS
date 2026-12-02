APP = rv32

INSTALL_HOOK = \
	$(FATMAN) ../../../NqModels.vhd delete /linux.image || true; \
	$(FATMAN) ../../../NqModels.vhd import linux-6.8-rc1-rv32nommu-img /linux.image

include ../../mlibc_app.mk