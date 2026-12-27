APP = git.elf
HERE := $(abspath .)
ROOT := $(abspath ../../..)

GIT_VER ?= 2.51.0
GIT_URL ?= https://github.com/git/git/archive/refs/tags/v$(GIT_VER).tar.gz
GIT_WORK ?= $(ROOT)/userland/temp/gitwork
SRC_DIR := $(GIT_WORK)/git-$(GIT_VER)
TARBALL := $(GIT_WORK)/git-$(GIT_VER).tar.gz
CC_WRAPPER = $(HERE)/../make/zenos-clang
SYSROOT_LIB := $(ROOT)/userland/sysroot/usr/lib
LIBCURL := $(SYSROOT_LIB)/libcurl.a
CABUNDLE := $(ROOT)/userland/temp/ca-bundle.pem
VHD_MAN ?= ../../../vhd_man
VHD ?= ../../../ZenOS.vhd

GIT_FLAGS = uname_S=ZenOS uname_M=x86_64 uname_O=ZenOS uname_R=1 \
	CC="$(CC_WRAPPER)" HOST_CPU=x86_64 \
	CFLAGS="-O2" prefix=/usr sysconfdir=/etc \
	NO_GETTEXT=1 NO_TCLTK=1 NO_PERL=1 NO_PYTHON=1 NO_EXPAT=1 \
	CURL_CONFIG=true CURL_CFLAGS="-DCURL_STATICLIB" \
	CURL_LDFLAGS="-lcurl -lssl -lcrypto -lz" \
	NO_OPENSSL=1 NO_ICONV=1 NO_RUST=1 CSPRNG_METHOD=urandom \
	DEFAULT_PAGER=cat DEFAULT_EDITOR=kilo

all: $(APP)

$(TARBALL):
	mkdir -p $(GIT_WORK)
	curl -fL $(GIT_URL) -o $@.part
	mv $@.part $@

$(SRC_DIR)/Makefile: $(TARBALL)
	tar -xzf $(TARBALL) -C $(GIT_WORK)
	touch $@

$(LIBCURL):
	$(MAKE) -C ../36-libcurl

$(APP): $(LIBCURL) $(SRC_DIR)/Makefile $(CC_WRAPPER) makefile
	$(MAKE) -C $(SRC_DIR) $(GIT_FLAGS) git git-remote-http
	llvm-strip -o $@ $(SRC_DIR)/git
	llvm-strip -o git-remote-https.elf $(SRC_DIR)/git-remote-http

install: $(APP)
	$(VHD_MAN) $(VHD) mkdir /bin || true
	$(VHD_MAN) $(VHD) delete /bin/git || true
	$(VHD_MAN) $(VHD) import $(APP) /bin/git
	for n in git-upload-pack git-receive-pack; do \
		$(VHD_MAN) $(VHD) delete /bin/$$n || true; \
		$(VHD_MAN) $(VHD) import $(APP) /bin/$$n || exit 1; done
	$(VHD_MAN) $(VHD) delete /bin/git-remote-https || true
	$(VHD_MAN) $(VHD) import git-remote-https.elf /bin/git-remote-https
	[ -s $(CABUNDLE) ] || curl -fsSL -o $(CABUNDLE) https://curl.se/ca/cacert.pem
	$(VHD_MAN) $(VHD) mkdir /certs >/dev/null 2>&1 || true
	$(VHD_MAN) $(VHD) delete /certs/ca-bundle.pem >/dev/null 2>&1 || true
	$(VHD_MAN) $(VHD) import $(CABUNDLE) /certs/ca-bundle.pem
	$(VHD_MAN) $(VHD) mkdir /etc || true
	$(VHD_MAN) $(VHD) delete /etc/gitconfig || true
	$(VHD_MAN) $(VHD) import gitconfig /etc/gitconfig
	$(VHD_MAN) $(VHD) mkdir /usr/share || true
	$(VHD_MAN) $(VHD) mkdir /usr/share/git-core || true
	$(VHD_MAN) $(VHD) mkdir /usr/share/git-core/templates || true

clean:
	rm -f $(APP) git-remote-https.elf
	rm -rf $(GIT_WORK)

.PHONY: all install clean
