APP = zen
LDLIBS = -lssl -lcrypto

INSTALL_HOOK = { [ -s ../../temp/ca-bundle.pem ] && { $(VHD_MAN) $(VHD) mkdir /certs >/dev/null 2>&1 || true; $(VHD_MAN) $(VHD) delete /certs/ca-bundle.pem >/dev/null 2>&1 || true; $(VHD_MAN) $(VHD) import ../../temp/ca-bundle.pem /certs/ca-bundle.pem; } || true; }

include ../../mlibc_app.mk

$(APP).o: $(MLIBC_USR)/include/openssl/ssl.h

$(MLIBC_USR)/include/openssl/ssl.h:
	$(MAKE) -C ../22-openssl install
