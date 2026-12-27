APP = curl
LDLIBS = -lssl -lcrypto

CABUNDLE := ../../temp/ca-bundle.pem

INSTALL_HOOK = mkdir -p ../../temp && \
	{ [ -s $(CABUNDLE) ] || curl -fsSL -o $(CABUNDLE) https://curl.se/ca/cacert.pem; } && \
	{ $(VHD_MAN) $(VHD) mkdir /certs >/dev/null 2>&1 || true; } && \
	{ $(VHD_MAN) $(VHD) delete /certs/ca-bundle.pem >/dev/null 2>&1 || true; } && \
	$(VHD_MAN) $(VHD) import $(CABUNDLE) /certs/ca-bundle.pem

include ../../mlibc_app.mk

$(APP).o: $(MLIBC_USR)/include/openssl/ssl.h

$(MLIBC_USR)/include/openssl/ssl.h:
	$(MAKE) -C ../22-openssl install
