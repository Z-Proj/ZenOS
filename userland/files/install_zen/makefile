APP = install_zen
FATFS = ../../../src/drv/disk/fatfs
OBJS = install.o tfs.o ff_u.o ffu_u.o
CPPFLAGS += -I$(FATFS)

include ../../mlibc_app.mk

ff_u.o: $(FATFS)/ff.c
	$(CC) $(COMMON_CPPFLAGS) $(CPPFLAGS) $(COMMON_CFLAGS) $(CFLAGS) -c $< -o $@

ffu_u.o: $(FATFS)/ffunicode.c
	$(CC) $(COMMON_CPPFLAGS) $(CPPFLAGS) $(COMMON_CFLAGS) $(CFLAGS) -c $< -o $@
