APP = puzzles
SRCS := $(wildcard src/*.c) zen/zen_fe.c zen/gamelist.c zen/stb.c
OBJS := $(SRCS:.c=.o)
CPPFLAGS := -DCOMBINED -I src -I zen
CFLAGS := -std=gnu11 -w
DATA_PATH := /lib/puzzles
INSTALL_HOOK = $(FATMAN) $(VHD) mkdir /lib || true; \
	$(FATMAN) $(VHD) mkdir $(DATA_PATH) || true; \
	$(FATMAN) $(VHD) delete $(DATA_PATH)/font.ttf || true; \
	$(FATMAN) $(VHD) import font.ttf $(DATA_PATH)/font.ttf
include ../../mlibc_app.mk
