APP = install_zen
FATFS = ../../../src/drv/disk/fatfs
LWEXT4 = ../../../src/drv/disk/ext/lwext4
EXT_OBJS = $(patsubst $(LWEXT4)/src/%.c,lw_%.o,$(wildcard $(LWEXT4)/src/*.c))
OBJS = install.o tfs.o ff_u.o ffu_u.o extfs_u.o $(EXT_OBJS)
CPPFLAGS += -I$(FATFS) -I$(LWEXT4)/include -I../../../tools -I../../include

include ../../mlibc_app.mk

ff_u.o: $(FATFS)/ff.c
	$(CC) $(COMMON_CPPFLAGS) $(CPPFLAGS) $(COMMON_CFLAGS) $(CFLAGS) -c $< -o $@

ffu_u.o: $(FATFS)/ffunicode.c
	$(CC) $(COMMON_CPPFLAGS) $(CPPFLAGS) $(COMMON_CFLAGS) $(CFLAGS) -c $< -o $@

extfs_u.o: ../../../tools/extfs.c
	$(CC) $(COMMON_CPPFLAGS) $(CPPFLAGS) $(COMMON_CFLAGS) $(CFLAGS) -c $< -o $@

lw_%.o: $(LWEXT4)/src/%.c
	$(CC) $(COMMON_CPPFLAGS) $(CPPFLAGS) $(COMMON_CFLAGS) $(CFLAGS) -w -c $< -o $@
