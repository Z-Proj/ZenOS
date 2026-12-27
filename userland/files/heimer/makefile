NAME := heimer
include ../../toolchain/deplib.mk

HEIMER_VER ?= 4.5.0
BIN := $(WORK)/build/heimer
VHD_MAN ?= $(ROOT)/vhd_man
VHD ?= $(ROOT)/ZenOS.vhd

all: $(BIN)

$(eval $(call fetch,juzzlin/Heimer,$(HEIMER_VER)))

$(WORK)/.patched: $(WORK)/.src prepare.py
	python3 -I prepare.py $(WORK)
	touch $@

$(BIN): $(WORK)/.patched CMakeLists.txt $(USR)/lib/libQt6Widgets.a $(USR)/lib/libQt6Svg.a
	rm -rf $(WORK)/build
	$(USR)/bin/qt-cmake -G Ninja -S . -B $(WORK)/build -DHEIMER_SRC=$(WORK) -DZENOS=ON \
		-DQT_HOST_PATH=$(USERLAND_DIR)/temp/qtbase/host/prefix -DCMAKE_BUILD_TYPE=Release
	cmake --build $(WORK)/build --parallel $(JOBS)

install: all
	llvm-strip -o $(WORK)/heimer $(BIN)
	$(VHD_MAN) $(VHD) delete /bin/heimer || true
	$(VHD_MAN) $(VHD) import $(WORK)/heimer /bin/heimer
