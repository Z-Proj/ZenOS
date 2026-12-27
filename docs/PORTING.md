# Porting software to ZenOS

Programs on ZenOS are x86_64 ELF executables linked against [mlibc](https://github.com/managarm/mlibc). The kernel has its own syscall interface and mlibc has a ZenOS sysdep (`mlibc/sysdeps/zenos`) that maps onto it. If a program already builds against a POSIX libc, porting it mostly means getting clang to build it with the right flags and finding out which libc calls it uses that the sysdep does not have yet.

Read [BUILDING.md](BUILDING.md) first. This file assumes `make mlibc` has been run and `userland/sysroot` exists.

## What you are building against

- mlibc with the `posix`, `glibc` and `bsd` options (no `linux` option as of now)
- Dynamic linking by default. Programs are PIE, the interpreter is `/usr/lib/ld.so` and `rpath` is `/usr/lib`. A static `libc.a` is built too, for libraries that want one.
- clang and lld; the flags live in `userland/mlibc_app.mk` and in a few wrapper scripts.
- No permissions, symlinks, hard links support as of now.

mlibc builds fine when a sysdep is missing. The libc function just fails with `ENOSYS` at runtime and logs that the sysdep is missing. So a port that links can still die the first time it reaches something unimplemented.

The kernel side of the syscall list is `mlibc/sysdeps/zenos/generic/syscall.h`. Skim it before you start. If the program wants `epoll`, `inotify` or `eventfd` and none of them are in there, you can implement it in the kernel or the program should be patched.

## Creating apps

Make a directory under `userland/files` with the source files and a makefile:

```
userland/files/hello/
    hello.c
    makefile
```

```make
APP = hello

include ../../mlibc_app.mk
```

Will be compiled to `/bin/hello` on the disk upon `make user`, or direct execution of the makefile. App name in the makefile is the binary name.

What you can set before the `include`:

| variable | default | |
| --- | --- | --- |
| `APP` | none | output name |
| `SRCS` | `$(APP).c` | source files |
| `LDLIBS` | empty | extra libraries, e.g. `-lm` or a path to a `.a` in the sysroot |
| `CPPFLAGS`, `CFLAGS`, `LDFLAGS` | empty | added to the defaults |
| `INSTALL_PATH` | `/bin/$(APP)` | where it lands on the disk |
| `INSTALL_HOOK` | none | a shell command run after the import, for extra files |

Shelf uses the hook to install a header, which is a decent example: `userland/files/shelf/makefile`.

## Someone else's program

Three patterns exist in the tree. Pick the one that matches how the project builds.

### Compile it yourself

For small projects with a flat set of sources, skip their build system. `userland/files/lua/build.sh` is about as short as this gets: one clang command line listing every source file, the three crt objects, and the link flags.

The flags you need for any program that links against mlibc:

```
clang --sysroot=$SYSROOT -isystem $SYSROOT/usr/include \
    -m64 -ffreestanding -mno-red-zone -fPIE -nostdlib \
    ... sources ... \
    $SYSROOT/usr/lib/crti.o $SYSROOT/usr/lib/crt0.o $SYSROOT/usr/lib/crtn.o \
    -fuse-ld=lld -Wl,-pie -Wl,-e,_start -Wl,-z,max-page-size=0x1000 \
    -Wl,-dynamic-linker,/usr/lib/ld.so -Wl,-rpath,/usr/lib \
    -L$SYSROOT/usr/lib -lc
```

Keep `-z max-page-size=0x1000`. Every program in the tree passes it, including `mlibc_app.mk` and the BusyBox wrapper.

Then `vhd_man ZenOS.vhd import <elf> /bin/<name>`, or use `mlibc_app.mk` and let it do that for you.

### Give their build system a compiler

BusyBox does it this way and it is the one to copy for anything that has a `configure` script or a real makefile. `userland/files/busybox/zenos-clang` is a shell wrapper around clang that adds the sysroot, the crt files and the link flags above, and passes everything else through. The port's makefile then runs the upstream build with `CC=zenos-clang`.

It also shows how to keep upstream out of the repository:

- The makefile fetches one pinned commit (`BB_COMMIT`) into `userland/temp`.
- `patches/NNNN-description.patch` are applied in sorted order with `git apply`.
- `zenos.config` is merged over an `allnoconfig`, so the port only has to list what it turns on.

Keep patches small and each about one thing. `0003-wget-optional-ftp.patch` is the right size. When you move to a newer upstream commit, they either apply or tell you exactly what changed.

### Vendor it

When a project is small, abandoned, or needs enough changes that patches would be noise, the source goes into the tree and the makefile compiles it directly. `doom` (doomgeneric), `kilo` and `lua` are like this.

doomgeneric is designed for it. You write one file that provides the platform hooks (`DG_DrawFrame`, `DG_GetKey` and friends), and here that file is `doomgeneric_zenos.c`. Check whether the project you are porting has a similar split before you start editing its internals.

## Anything with dependencies

NetSurf is the extreme case. `userland/files/netsurf` has one script per dependency (`build-zlib.sh`, `build-expat.sh`, `build-deps.sh` for the netsurf libraries), each of which clones the project (a pinned tag for zlib and expat), builds it against the sysroot and installs it into a private prefix, `userland/temp/nsprefix`. libcurl is shared with other programs and comes from `userland/files/36-libcurl`. That is the usual shape of a GUI port: everything up to the drawing layer comes from upstream, and a small backend talks to Harp.

## Libraries

A library is built into the sysroot, and then copied to the disk. Look at `04-bearssl/makefile`:

```make
install: $(LIB)
	cp $(LIB) $(MLIBC_USR)/lib/libbearssl.a
	cp $(INC_DIR)/*.h $(MLIBC_USR)/include/bearssl/
	$(VHD_MAN) $(VHD) import $(LIB) /usr/lib/libbearssl.a
	...
```

The first two lines are the important ones. Programs compile against `userland/sysroot`, and `sync_vhd` rebuilds `/usr/lib` and `/usr/include` on the disk from it every time `make user` runs, so a file that only exists on the disk disappears.

Static libraries (`.a`) are linked into the program, so only the sysroot copy matters at build time. Shared ones (`libnuklear.so`) have to be on the disk at run time in `/usr/lib`.

Library directories are numbered (`00-pixman`, `01-freetype`, `05-zicon`) because `make user` builds directories in alphabetical order. A library that something else links against needs a lower number than its users.

Don't forget two things when you add a third party library or program:

- add it to `docs/CREDITS.md`
- keep its license file next to the sources

## GUI programs

A graphical program is a client of Harp, the compositor. The protocol is in `userland/files/harp/harp_proto.h`. Most programs do not speak it directly:

- Nuklear programs use `userland/include/nk_harp.h`, which opens the window, feeds input to Nuklear and renders its command buffer. `calculator` and `sysinfo` are the smallest examples.
- Icons come from the theme library, see [ICONS.md](ICONS.md).
- A framebuffer program that wants a window can use `harp_api.h` directly.

## When the syscall you need doesn't exist

Adding one touches three places:

1. The kernel: define the number in `src/libk/core/syscall.h` and handle it in `syscall_dispatch` in `src/libk/core/syscall.c`.
2. mlibc: give it the same number in `mlibc/sysdeps/zenos/generic/syscall.h` as `ZENOS_SYSCALL_*`.
3. mlibc again: implement the sysdep in `mlibc/sysdeps/zenos/generic/generic.cpp`, using `zenos_do_syscall0` to `zenos_do_syscall5`. Look at `Sysdeps<Openat>` for the pattern.

Then `make ZenOS.iso`, `make mlibc` and `make user`.

## Checklist

- It builds from a clean checkout with `make -C userland/files/<name> install`
- It's listed in `docs/CREDITS.md` if it isn't yours
- Patches against upstream are separate files, not edits in a vendored copy, where upstream is fetched
- Anything you installed by hand into `/usr/lib` or `/usr/include` on the disk is also in the sysroot
- You ran it, and it exits when it should

## Adding you app / port to the main repo

- Submit a pull request with your app after you confirm it is working as expected and does not have any drastic issues.
- It will be reviewed and accepted if good.