APP = milkytracker

include ../../gui_app.mk

MILKY_REV := e3ceb05105e8c5bdc907d6451245bf5a1926b1f9

all: $(APP).elf

$(WORK)/.src:
	rm -rf $(WORK)/src
	$(call checkout,$(WORK)/src,https://github.com/milkytracker/MilkyTracker,$(MILKY_REV))
	touch $@

$(APP).elf: $(SDL_LIB) $(WORK)/.src
	$(CMAKE_APP) -S $(WORK)/src -B $(WORK)/build -DFORCESDL=ON -DCMAKE_CXX_STANDARD_LIBRARIES="$(GL_LIBS)" \
		-DCMAKE_DISABLE_FIND_PACKAGE_ALSA=ON -DCMAKE_DISABLE_FIND_PACKAGE_JACK=ON \
		-DCMAKE_DISABLE_FIND_PACKAGE_RTMIDI=ON -DCMAKE_DISABLE_FIND_PACKAGE_LHASA=ON \
		-DCMAKE_DISABLE_FIND_PACKAGE_ZZIPLIB=ON
	cmake --build $(WORK)/build -j$(JOBS)
	cp $(WORK)/build/src/tracker/milkytracker $@

install: all
	$(VHD_MAN) $(VHD) delete /bin/$(APP) || true
	$(VHD_MAN) $(VHD) import $(APP).elf /bin/$(APP)

clean:
	rm -rf $(APP).elf $(WORK)

.PHONY: all install clean
