APP = solvespace

include ../../gui_app.mk

SS_REV := 1afc496f30933c004e023fff542ec4d10f5d3d48
IMGUI_VER := v1.91.5
STAGE := $(WORK)/stage

all: $(APP).elf

$(WORK)/.src: zenos.patch
	rm -rf $(WORK)/src $(WORK)/imgui
	$(call checkout,$(WORK)/src,https://github.com/solvespace/solvespace,$(SS_REV))
	git -C $(WORK)/src submodule update -q --init --depth 1 extlib/libdxfrw extlib/mimalloc extlib/eigen
	git -C $(WORK)/src apply $(abspath zenos.patch)
	git clone -q --depth 1 -b $(IMGUI_VER) https://github.com/ocornut/imgui $(WORK)/imgui
	touch $@

$(APP).elf: $(SDL_LIB) $(WORK)/.src
	$(CMAKE_APP) -S $(WORK)/src -B $(WORK)/build -DUSE_HARP_GUI=ON -DIMGUI_DIR=$(WORK)/imgui \
		-DENABLE_CLI=OFF -DENABLE_TESTS=OFF -DENABLE_OPENMP=OFF -DENABLE_LTO=OFF \
		-DFORCE_VENDORED_Eigen3=ON -DCMAKE_CXX_FLAGS=-DSOLVESPACE_GLES
	cmake --build $(WORK)/build -j$(JOBS) --target solvespace
	rm -rf $(STAGE)
	mkdir -p $(STAGE)/usr/share
	cp -r $(WORK)/src/res $(STAGE)/usr/share/solvespace
	cp $(WORK)/build/bin/solvespace $@

install: all
	$(VHD_MAN) $(VHD) delete /bin/$(APP) || true
	$(VHD_MAN) $(VHD) import $(APP).elf /bin/$(APP)
	$(VHD_MAN) $(VHD) mkdir /usr/share || true
	$(VHD_MAN) $(VHD) mkdir /usr/share/solvespace || true
	$(call import_tree,$(STAGE)/usr/share/solvespace,/usr/share/solvespace)

clean:
	rm -rf $(APP).elf $(WORK)

.PHONY: all install clean
