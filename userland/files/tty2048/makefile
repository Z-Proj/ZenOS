APP = 2048
REV = 6e6255cb27a3bc296f8bb418bb80bf6fce625525
SRCS = ../../temp/tty2048/2048.c

include ../../mlibc_app.mk

$(SRCS): makefile
	mkdir -p $(@D)
	curl -fsSL -o $@.part https://raw.githubusercontent.com/mevdschee/2048.c/$(REV)/2048.c
	sed -i 's/·/./g; s/←,↑,→,↓/arrows/g' $@.part
	mv $@.part $@
