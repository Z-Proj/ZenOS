APP = zen
LDLIBS = -lbearssl

INSTALL_HOOK = { [ -s ../../temp/ca-bundle.pem ] && { $(FATMAN) $(VHD) mkdir /certs >/dev/null 2>&1 || true; $(FATMAN) $(VHD) delete /certs/ca-bundle.pem >/dev/null 2>&1 || true; $(FATMAN) $(VHD) import ../../temp/ca-bundle.pem /certs/ca-bundle.pem; } || true; }

include ../../mlibc_app.mk

$(APP).o: $(MLIBC_USR)/include/bearssl/bearssl.h

$(MLIBC_USR)/include/bearssl/bearssl.h:
	$(MAKE) -C ../04-bearssl install
