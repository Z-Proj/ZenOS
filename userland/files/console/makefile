NAME := console
include ../../toolchain/deplib.mk

QTERMINAL_VER ?= 2.5.0
QTERMWIDGET_VER ?= 2.5.0
BIN := $(WORK)/build/console
VHD_MAN ?= $(ROOT)/vhd_man
VHD ?= $(ROOT)/ZenOS.vhd

all: $(BIN)

$(eval $(call fetch,lxqt/qterminal,$(QTERMINAL_VER)))

$(WORK)/qtermwidget/.src:
	mkdir -p $(WORK)/qtermwidget
	curl -fsSL $(GH)/lxqt/qtermwidget/archive/refs/tags/$(QTERMWIDGET_VER).tar.gz | tar -xz -C $(WORK)/qtermwidget --strip-components=1
	touch $@

$(WORK)/.patched: $(WORK)/.src $(WORK)/qtermwidget/.src prepare.py
	python3 -I prepare.py $(WORK) $(WORK)/qtermwidget
	touch $@

$(BIN): $(WORK)/.patched CMakeLists.txt qxtglobalshortcut_zenos.cpp $(USR)/lib/libQt6Widgets.a
	rm -rf $(WORK)/build
	$(USR)/bin/qt-cmake -G Ninja -S . -B $(WORK)/build \
		-DQTERMINAL_SRC=$(WORK) \
		-DQTERMWIDGET_SRC=$(WORK)/qtermwidget \
		-DZENOS=ON \
		-DQT_HOST_PATH=$(USERLAND_DIR)/temp/qtbase/host/prefix \
		-DCMAKE_BUILD_TYPE=Release
	cmake --build $(WORK)/build --parallel $(JOBS)

install: all
	llvm-strip -o $(WORK)/console $(BIN)
	$(VHD_MAN) $(VHD) delete /bin/console || true
	$(VHD_MAN) $(VHD) import $(WORK)/console /bin/console
	$(VHD_MAN) $(VHD) mkdir /lib || true
	$(VHD_MAN) $(VHD) mkdir /lib/fonts || true
	$(VHD_MAN) $(VHD) delete /lib/fonts/monospace.ttf || true
	$(VHD_MAN) $(VHD) import monospace.ttf /lib/fonts/monospace.ttf
	$(VHD_MAN) $(VHD) mkdir /usr || true
	$(VHD_MAN) $(VHD) mkdir /usr/lib || true
	for n in libglib-2.0.so.0 libgthread-2.0.so.0 libintl.so.8; do \
		llvm-strip -o $(WORK)/stripped $(USR)/lib/$$n || exit 1; \
		$(VHD_MAN) $(VHD) delete /usr/lib/$$n || exit 1; \
		$(VHD_MAN) $(VHD) import $(WORK)/stripped /usr/lib/$$n || exit 1; \
	done
