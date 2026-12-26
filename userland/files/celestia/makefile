APP = celestia

include ../../gui_app.mk

CEL_REV := 5d3e21543f7bfaa587c628e2eaeb39745d8baf5a
CONTENT_REV := b361bb6d993a48a6e3cbe0284c71585d8de9e5f9
EIGEN_VER := 3.4.0
FMT_VER := 11.0.2
BOOST_VER := 1.83.0
DEPS := $(WORK)/deps
STAGE := $(WORK)/stage

all: $(APP).elf

$(WORK)/.deps:
	rm -rf $(WORK)/eigen $(WORK)/fmt $(WORK)/boost
	git clone -q --depth 1 -b $(EIGEN_VER) https://gitlab.com/libeigen/eigen.git $(WORK)/eigen
	git clone -q --depth 1 -b $(FMT_VER) https://github.com/fmtlib/fmt $(WORK)/fmt
	mkdir -p $(WORK)/boost
	curl -fsSL https://archives.boost.io/release/$(BOOST_VER)/source/boost_$(subst .,_,$(BOOST_VER)).tar.gz | \
		tar -xz -C $(WORK)/boost --strip-components=1
	cmake -S $(WORK)/eigen -B $(WORK)/eigen/build -DCMAKE_INSTALL_PREFIX=$(DEPS) -DBUILD_TESTING=OFF
	cmake --install $(WORK)/eigen/build
	cmake -S $(WORK)/fmt -B $(WORK)/fmt/build -G Ninja -DCMAKE_TOOLCHAIN_FILE=$(TOOLCHAIN) -DCMAKE_BUILD_TYPE=Release \
		-DCMAKE_INSTALL_PREFIX=$(DEPS) -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DFMT_TEST=OFF -DFMT_DOC=OFF
	cmake --build $(WORK)/fmt/build -j$(JOBS)
	cmake --install $(WORK)/fmt/build
	touch $@

$(WORK)/.src: zenos.patch
	rm -rf $(WORK)/src $(WORK)/content
	$(call checkout,$(WORK)/src,https://github.com/CelestiaProject/Celestia,$(CEL_REV))
	git -C $(WORK)/src submodule update -q --init --depth 1
	git -C $(WORK)/src apply $(abspath zenos.patch)
	$(call checkout,$(WORK)/content,https://github.com/CelestiaProject/CelestiaContent,$(CONTENT_REV))
	touch $@

$(APP).elf: $(SDL_LIB) $(WORK)/.deps $(WORK)/.src
	$(CMAKE_APP) -S $(WORK)/src -B $(WORK)/build -DENABLE_SDL=ON -DENABLE_GLES=ON -DENABLE_NLS=OFF -DENABLE_CELX=OFF \
		-DEigen3_DIR=$(DEPS)/share/eigen3/cmake -Dfmt_DIR=$(DEPS)/lib/cmake/fmt \
		-DBoost_INCLUDE_DIR=$(WORK)/boost -DBoost_NO_BOOST_CMAKE=ON -DCMAKE_POLICY_DEFAULT_CMP0167=OLD \
		-DCMAKE_CXX_STANDARD_LIBRARIES="$(GL_LIBS)"
	cmake --build $(WORK)/build -j$(JOBS)
	rm -rf $(STAGE)
	DESTDIR=$(STAGE) cmake --install $(WORK)/build
	cmake -S $(WORK)/content -B $(WORK)/content/build -DCMAKE_INSTALL_PREFIX=/
	cmake --build $(WORK)/content/build -j$(JOBS)
	DESTDIR=$(STAGE) cmake --install $(WORK)/content/build
	cp $(STAGE)/usr/bin/celestia-sdl $@

install: all
	$(FATMAN) $(VHD) delete /bin/$(APP) || true
	$(FATMAN) $(VHD) import $(APP).elf /bin/$(APP)
	$(FATMAN) $(VHD) mkdir /usr/share || true
	$(FATMAN) $(VHD) mkdir /usr/share/celestia || true
	$(call import_tree,$(STAGE)/usr/share/celestia,/usr/share/celestia)
	$(call import_tree,$(STAGE)/usr/lib,/usr/lib)

clean:
	rm -rf $(APP).elf $(WORK)

.PHONY: all install clean
