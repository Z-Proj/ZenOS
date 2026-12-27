NAME := qtfm
include ../../toolchain/deplib.mk

QTFM_VER ?= 6.2.1
ICON_VER ?= 2026-07-27
BIN := $(WORK)/build/qtfm
VHD_MAN ?= $(ROOT)/vhd_man
VHD ?= $(ROOT)/ZenOS.vhd

all: $(BIN)

$(eval $(call fetch,rodlie/qtfm,$(QTFM_VER)))

$(WORK)/icons/.src:
	mkdir -p $(WORK)/icons
	curl -fsSL $(GH)/vinceliuice/Fluent-icon-theme/archive/refs/tags/$(ICON_VER).tar.gz | tar -xz -C $(WORK)/icons --strip-components=1
	touch $@

$(WORK)/.patched: $(WORK)/.src $(WORK)/icons/.src prepare.py
	python3 -I prepare.py $(WORK) $(WORK)/icons
	touch $@

$(BIN): $(WORK)/.patched CMakeLists.txt zendialog.cpp win11.qss $(USR)/lib/libQt6Widgets.a $(USR)/lib/libQt6Svg.a
	rm -rf $(WORK)/build
	$(USR)/bin/qt-cmake -G Ninja -S . -B $(WORK)/build -DQTFM_SRC=$(WORK) -DZENOS=ON \
		-DQT_HOST_PATH=$(USERLAND_DIR)/temp/qtbase/host/prefix -DCMAKE_BUILD_TYPE=Release
	cmake --build $(WORK)/build --parallel $(JOBS)

install: all
	llvm-strip -o $(WORK)/qtfm $(BIN)
	$(VHD_MAN) $(VHD) delete /bin/qtfm || true
	$(VHD_MAN) $(VHD) import $(WORK)/qtfm /bin/qtfm
	$(VHD_MAN) $(VHD) mkdir /usr || true
	$(VHD_MAN) $(VHD) mkdir /usr/lib || true
	for n in libglib-2.0.so.0 libgthread-2.0.so.0 libintl.so.8; do \
		llvm-strip -o $(WORK)/stripped $(USR)/lib/$$n || exit 1; \
		$(VHD_MAN) $(VHD) delete /usr/lib/$$n || true; \
		$(VHD_MAN) $(VHD) import $(WORK)/stripped /usr/lib/$$n || exit 1; \
	done
