APP = goxel

include ../../gui_app.mk

GOXEL_REV := 33be5c8ed826105ab35746f893065e9ef00d3134
IMGUI_VER := v1.91.4
SRC := $(WORK)/src
CC_APP ?= $(USERLAND)/toolchain/zenos-cc
CXX_APP ?= $(USERLAND)/toolchain/zenos-c++
FLAGS = -O2 -include $(SRC)/src/config.h -I$(SRC)/src -I$(SRC) -I$(SRC)/ext_src -I$(SRC)/ext_src/uthash \
	-I$(SRC)/ext_src/stb -I$(SRC)/ext_src/xxhash -I$(SRC)/ext_src/meshoptimizer -I$(SRC)/ext_src/imgui \
	-I$(WORK)/imgui/backends $(shell $(SDL_PREFIX)/bin/sdl2-config --cflags) \
	-DGLES2 -DNDEBUG -DHAVE_LIBPNG=1 -DIMGUI_IMPL_OPENGL_ES2 -D_GNU_SOURCE

all: $(APP).elf

$(WORK)/.src:
	rm -rf $(SRC) $(WORK)/imgui
	$(call checkout,$(SRC),https://github.com/guillaumechereau/goxel,$(GOXEL_REV))
	git clone -q --depth 1 -b $(IMGUI_VER) https://github.com/ocornut/imgui $(WORK)/imgui
	touch $@

$(APP).elf: main_sdl.c dialog.cpp $(SDL_LIB) $(WORK)/.src
	$(MAKE) link

link:
	rm -rf $(WORK)/obj
	mkdir -p $(WORK)/obj
	$(MAKE) -j$(JOBS) objects
	$(CXX_APP) $(WORK)/obj/*.o $(SDL_LIB) -lpng -lz $(subst ;, ,$(GL_LIBS)) -lpthread -ldl -lm -o $(APP).elf

SOURCES = $(filter-out $(SRC)/src/main.c,$(shell find $(SRC)/src -name '*.c' -o -name '*.cpp')) \
	$(CURDIR)/main_sdl.c $(CURDIR)/dialog.cpp \
	$(WORK)/imgui/backends/imgui_impl_sdl2.cpp $(WORK)/imgui/backends/imgui_impl_opengl3.cpp

objects: $(foreach s,$(SOURCES),$(WORK)/obj/$(subst /,_,$(patsubst $(WORK)/%,%,$(patsubst $(CURDIR)/%,%,$(s)))).o)

define compile
$(WORK)/obj/$(subst /,_,$(patsubst $(WORK)/%,%,$(patsubst $(CURDIR)/%,%,$(1)))).o: $(1)
	$(if $(filter %.cpp,$(1)),$$(CXX_APP) -std=gnu++17,$$(CC_APP) -std=gnu99) $$(FLAGS) -c $$< -o $$@
endef

$(foreach s,$(SOURCES),$(eval $(call compile,$(s))))

install: all
	$(VHD_MAN) $(VHD) delete /bin/$(APP) || true
	$(VHD_MAN) $(VHD) import $(APP).elf /bin/$(APP)

clean:
	rm -rf $(APP).elf $(WORK)

.PHONY: all install clean link objects
