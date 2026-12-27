NAME := qtbase
include ../../toolchain/deplib.mk

QT_VER ?= v6.8.6-lts-lgpl
HOST := $(WORK)/host
SVG := $(WORK)/svg
LIB := $(USR)/lib/libQt6Widgets.a

all: $(LIB) $(USR)/lib/libQt6Svg.a

$(eval $(call fetch,qt/qtbase,$(QT_VER)))

$(SVG)/.src:
	mkdir -p $(SVG)
	curl -fsSL $(GH)/qt/qtsvg/archive/refs/tags/$(QT_VER).tar.gz | tar -xz -C $(SVG) --strip-components=1
	touch $@

$(WORK)/.plugin: $(WORK)/.src $(wildcard harp/*)
	rm -rf $(WORK)/src/plugins/platforms/harp
	cp -r harp $(WORK)/src/plugins/platforms/harp
	grep -q "add_subdirectory(harp)" $(WORK)/src/plugins/platforms/CMakeLists.txt || \
		echo "add_subdirectory(harp)" >> $(WORK)/src/plugins/platforms/CMakeLists.txt
	touch $@

$(HOST)/.done: $(WORK)/.src
	cmake -G Ninja -S $(WORK) -B $(HOST)/build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$(HOST)/prefix \
		-DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF -DFEATURE_dbus=OFF -DFEATURE_sql=OFF \
		-DFEATURE_network=OFF -DFEATURE_opengl=OFF -DFEATURE_xcb=OFF
	cmake --build $(HOST)/build --parallel $(JOBS)
	cmake --install $(HOST)/build
	touch $@

$(LIB): $(WORK)/.plugin $(HOST)/.done $(USR)/lib/libEGL.so
	rm -rf $(WORK)/build
	$(CMAKE) -S $(WORK) -B $(WORK)/build -DQT_HOST_PATH=$(HOST)/prefix \
		-DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF -DQT_QPA_DEFAULT_PLATFORM=harp \
		-DHARP_USERLAND=$(USERLAND_DIR) -DFEATURE_linuxfb=ON \
		-DFEATURE_opengl=ON -DFEATURE_opengles2=ON -DFEATURE_egl=ON \
		-DFEATURE_freetype=ON -DFEATURE_system_freetype=OFF -DFEATURE_system_harfbuzz=OFF \
		-DFEATURE_system_pcre2=OFF -DFEATURE_system_png=OFF -DFEATURE_system_jpeg=OFF \
		-DFEATURE_fontconfig=OFF -DFEATURE_dbus=OFF -DFEATURE_network=OFF -DFEATURE_sql=OFF \
		-DFEATURE_glib=OFF -DFEATURE_icu=OFF -DFEATURE_xcb=OFF -DFEATURE_evdev=OFF \
		-DFEATURE_libinput=OFF -DFEATURE_libudev=OFF -DFEATURE_vulkan=OFF
	cmake --build $(WORK)/build --parallel $(JOBS)
	cmake --install $(WORK)/build

$(USR)/lib/libQt6Svg.a: $(LIB) $(SVG)/.src
	rm -rf $(SVG)/build
	$(USR)/bin/qt-cmake -G Ninja -S $(SVG) -B $(SVG)/build -DQT_HOST_PATH=$(HOST)/prefix -DCMAKE_BUILD_TYPE=Release
	cmake --build $(SVG)/build --parallel $(JOBS)
	cmake --install $(SVG)/build
