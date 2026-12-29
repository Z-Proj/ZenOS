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

$(WORK)/.plugin: $(WORK)/.src $(wildcard harp/*) makefile
	sed -i 's/^#elif defined(Q_OS_LINUX) && !defined(QT_LINUXBASE)$$/#elif 0/' $(WORK)/src/corelib/thread/qfutex_p.h
	sed -i 's/^#elif defined(__linux__)$$/#elif 0/' $(WORK)/src/3rdparty/forkfd/forkfd.c
	sed -i 's/^#elif (defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)) || defined(Q_OS_FREEBSD)$$/#elif defined(Q_OS_FREEBSD)/' $(WORK)/src/corelib/thread/qthread_unix.cpp
	rm -rf $(WORK)/src/plugins/platforms/harp
	cp -r harp $(WORK)/src/plugins/platforms/harp
	grep -q "add_subdirectory(harp)" $(WORK)/src/plugins/platforms/CMakeLists.txt || \
		echo "add_subdirectory(harp)" >> $(WORK)/src/plugins/platforms/CMakeLists.txt
	touch $@

$(HOST)/.done: $(WORK)/.src
	env -u PKG_CONFIG_LIBDIR -u PKG_CONFIG_PATH cmake --fresh -G Ninja -S $(WORK) -B $(HOST)/build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$(HOST)/prefix \
		-DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF -DFEATURE_dbus=OFF -DFEATURE_sql=OFF \
		-DFEATURE_network=OFF -DFEATURE_opengl=OFF -DINPUT_opengl=no -DFEATURE_xcb=OFF -DFEATURE_glib=OFF
	env -u PKG_CONFIG_LIBDIR -u PKG_CONFIG_PATH cmake --build $(HOST)/build --parallel $(JOBS)
	cmake --install $(HOST)/build
	touch $@

$(LIB): $(WORK)/.plugin $(HOST)/.done $(USR)/lib/libEGL.so $(USR)/lib/libglib-2.0.so
	sed -i 's/^#elif defined(__linux__)$$/#elif 0/' $(WORK)/src/3rdparty/forkfd/forkfd.c
	sed -i '/^#define QT_USE_XOPEN_LFS_EXTENSIONS$$/d' $(WORK)/mkspecs/linux-clang/qplatformdefs.h
	sed -i 's/defined *(Q_OS_LINUX)/0/g;s/defined Q_OS_LINUX/0/g;s/^\( *# *\)ifdef Q_OS_LINUX/\1if 0/' $(addprefix $(WORK)/src/corelib/,io/qfilesystemengine_unix.cpp thread/qfutex_p.h thread/qthread_unix.cpp)
	$(CMAKE) --fresh -S $(WORK) -B $(WORK)/build -DQT_HOST_PATH=$(HOST)/prefix \
		-DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF -DQT_QPA_DEFAULT_PLATFORM=harp \
		-DHARP_USERLAND=$(USERLAND_DIR) \
		-DFEATURE_opengl=ON -DFEATURE_opengles2=ON -DFEATURE_egl=ON \
		-DFEATURE_freetype=ON -DFEATURE_system_freetype=OFF -DFEATURE_system_harfbuzz=OFF \
		-DFEATURE_system_pcre2=OFF -DFEATURE_system_png=OFF -DFEATURE_system_jpeg=OFF \
		-DFEATURE_fontconfig=OFF -DFEATURE_dbus=OFF -DFEATURE_network=OFF -DFEATURE_sql=OFF \
		-DFEATURE_glib=ON -DFEATURE_icu=OFF -DFEATURE_xcb=OFF -DFEATURE_evdev=OFF \
		-DFEATURE_libinput=OFF -DFEATURE_libudev=OFF -DFEATURE_vulkan=OFF -DFEATURE_largefile=OFF -DFEATURE_testlib=OFF
	cmake --build $(WORK)/build --parallel $(JOBS)
	cmake --install $(WORK)/build

$(USR)/lib/libQt6Svg.a: $(LIB) $(SVG)/.src
	rm -rf $(SVG)/build
	$(USR)/bin/qt-cmake -G Ninja -S $(SVG) -B $(SVG)/build -DQT_HOST_PATH=$(HOST)/prefix -DCMAKE_BUILD_TYPE=Release
	cmake --build $(SVG)/build --parallel $(JOBS)
	cmake --install $(SVG)/build
