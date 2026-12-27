U := ../userland
H := $(U)/files/harp
B := build
T := $(B)/tree/userland
R := $(B)/root
CC ?= cc

CFLAGS := -O2 -g -U_FORTIFY_SOURCE -D_GNU_SOURCE -I. -I$(T)/include -I$(U)/include \
	-I$(U)/files/02-libfont -I$(H) $(shell pkg-config --cflags sdl2 freetype2)
LIBS := $(shell pkg-config --libs freetype2) -lm -lrt
WRAP := -Wl,--wrap=fopen,--wrap=stat,--wrap=open,--wrap=opendir,--wrap=mkdir,--wrap=rmdir,--wrap=unlink

HARP := harp_main harp_wm harp_draw harp_anim harp_menu harp_input harp_desktop harp_ctx harp_stb_image_impl harp_stb_image_write_impl

all: $(R)/bin/harp $(R)/bin/harpx assets

$(B)/tree: userlib.h
	mkdir -p $(T)/include $(T)/files/harp
	ln -sf $(abspath userlib.h) $(T)/userlib.h
	ln -sf $(abspath $(U)/include/harp_api.h $(U)/include/shelf_dialog.h) $(T)/include/
	ln -sf $(abspath $(wildcard $(H)/*.c $(H)/*.h)) $(T)/files/harp/

$(R)/bin/harp: $(B)/tree zl_common.c zl_server.c
	mkdir -p $(R)/bin
	$(CC) $(CFLAGS) -DHARP_SERVER -include userlib.h $(HARP:%=$(T)/files/harp/%.c) \
		$(U)/files/02-libfont/libfont.c $(U)/files/05-zicon/zicon.c zl_common.c zl_server.c \
		$(WRAP),--wrap=getcwd $(shell pkg-config --libs sdl2) $(LIBS) -o $@

$(R)/bin/harpx: $(B)/tree zl_common.c harpx.c
	mkdir -p $(R)/bin
	$(CC) $(CFLAGS) -I$(T)/include -include userlib.h harpx.c zl_common.c $(WRAP) -lX11 -lXext -lXtst -lrt -o $@

assets:
	mkdir -p $(R)/root/Desktop $(R)/lib/harp/desktop $(R)/lib/harp/icons $(R)/lib/harp/other $(R)/lib/harp/scrshot $(R)/lib/fonts $(R)/usr/share/icons/zenicons
	cp $(H)/assets/fonts/default.ttf $(R)/lib/fonts/
	cp $(H)/assets/bg/*.jpg $(R)/lib/harp/
	cp $(H)/assets/other/*.png $(R)/lib/harp/other/
	cp $(H)/assets/desktop/* $(R)/lib/harp/desktop/
	cp -n $(H)/assets/shortcuts/*.app $(R)/root/Desktop/
	for d in $(H)/assets/icons/*/; do n=$$(basename "$$d"); \
		f="$$d$${n}_256x256x32.png"; [ ! -f "$$f" ] || cp "$$f" "$(R)/lib/harp/icons/$$(echo "$$n" | tr ' ' '_').png"; done
	python3 $(U)/files/05-zicon/zicon_pack.py $(H)/assets/ui $(R)/usr/share/icons/zenicons/icons.zpk
	[ -f $(R)/lib/harp/harp.cfg ] || cp harp.cfg $(R)/lib/harp/harp.cfg

run: all
	rm -rf /tmp/harp-$$(id -u)
	HARP_ROOT=$(abspath $(R)) ./$(R)/bin/harp

clean:
	rm -rf $(B)

.PHONY: all assets run clean
