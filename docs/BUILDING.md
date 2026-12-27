# Building ZenOS

Building requires a Linux host, or you can use WSL on Windows.

## Dependencies

On Debian or Ubuntu:

```
sudo apt install lld clang nasm xorriso meson ninja-build llvm llvm-dev \
    g++-14 libstdc++-14-dev build-essential python3 python3-pip python3-venv \
    python3-numpy zip gperf flex bison pkg-config libpng-dev zlib1g-dev \
    qemu-system-x86 qemu-utils qemu-block-extra dosfstools \
    gdb socat cargo git curl perl patch
```

Check what you have with:

```
make deps
```

You can install all the missing tools reported by it to continue.

## Build

From the repository root:

```
make all
```

Network connection is required during the compilation process.

`make all` runs these in order, and each one can be run on its own:

| target | what it does |
| --- | --- |
| `deps` | checks the host tools, see above |
| `vhdman` | builds `vhd_man`, the host tool that edits FAT and ext images without mounting them |
| `disks` | creates `ZenOS.vhd` (512 MB) and `Storage.vhd` (4 GB), FAT32. Skipped if they exist. Uses sudo |
| `ZenOS.iso` | the kernel, plus an ISO with Limine for BIOS and UEFI |
| `mlibc` | builds mlibc twice (shared and static) and stages it into `userland/sysroot` |
| `init` | writes `/sys/init.run` on the disk, which starts `/bin/harp` |
| `user` | builds every program in `userland/files` and syncs the sysroot to the disk |

If the `disks` step fails by any chance, just disconnect the dead qemu-nbd connection to clear it, fix the issue and continue.

The kernel is on the ISO and everything else on `ZenOS.vhd`. QEMU boots the ISO and attaches the VHD as the first IDE disk.

### After the first build

Kernel change:

```
make ZenOS.iso
```

Change to one user program, say Shelf:

```
make -C userland/files/shelf install
```

Full Userspace recompilation: `make user`.

To skip programs, set them to `n` in `userland/apps.sel`. `make apps` adds new directories to the file and keeps your existing choices.

Dependencies between programs are listed in `userland/apps.conf` as `name = dep dep`; add a line there instead of calling another makefile. `make app APP=name` builds one program with its dependencies, and `make interactive` lets you choose what to build.

### BusyBox and the applet launchers

The usual Unix commands (`ls`, `cat`, `cp`, `mv`, `rm`, `sh` and so on) come from BusyBox. The disk image holds one copy of the BusyBox binary, `/bin/busybox`. Every command in `/bin` is a launcher of under 10 KB that runs `execve("/bin/busybox", argv, envp)` with `argv[0]` untouched, and BusyBox picks the applet from that name. FAT has no links, so a stub per command is the cheapest way to make `/bin/ls` exist. Inside `ash` the applets run without any exec at all.

`make -C userland/files/busybox install` builds the launcher from `applet_stub.c`, reads the applet names from the `applet_tables.h` that the BusyBox build generates, and imports one launcher per name. Enable or disable applets in `userland/files/busybox/zenos.config`, and the next install follows.

These are skipped because ZenOS has its own version or the applet needs `/proc`: `ps`, `wget`, `killall`, and `busybox` itself. Change the list with `make -C userland/files/busybox install STUB_EXCLUDE="ps wget"`. Names that FAT cannot hold, like `[`, are skipped too.

BusyBox `time` reports real time only, because `wait4` does not return resource usage yet.

### Things that will bite you

`make mlibc` deletes `userland/sysroot` and installs it again. The libraries other programs link against (libfont, libnuklear, libzicon and so on) live in that sysroot, so run `make user` after it.

`make user` ends with `sync_vhd`, which removes `/usr/include` and `/usr/lib` from the disk and imports them again from `userland/sysroot`. Anything you put in those two directories of the image by hand is gone after that. If a library should survive, install it into the sysroot too. [PORTING.md](PORTING.md) goes through this.

`userland/temp` holds checkouts of third party sources (BusyBox for now). It is ignored by git. Delete it to force a fresh fetch.

## Running

```
make qemu           # BIOS
make qemu-uefi      # UEFI
make qemuExtended   # 2 GB of RAM, 4 CPUs, adds AC97
```

`qemu-uefi` looks for OVMF in the usual distribution paths. If it can't find one, point it at the file: `make qemu-uefi OVMF=/path/to/OVMF_CODE.fd`.

The QEMU rules in the makefile use `-enable-kvm -cpu host`, SDL for the display and PulseAudio for sound (PipeWire's pulse server works). Without `/dev/kvm`, remove those two flags from the rule. I haven't tested ZenOS under plain TCG.

The serial port goes to your terminal, so the kernel log shows up in the shell you started QEMU from. When it boots you land in Harp.

`make gdb` loads `build/kernel.bin` for symbols. It doesn't attach to anything, add the `-s -S` flags to the QEMU rule and `target remote :1234` yourself.

VirtualBox needs a VM called `ZenOS`. The settings that work are in the README. `make vbox` starts it and then `socat`s to a serial pipe at `/tmp/zenos`, so give the VM's serial port that path as a host pipe, or ignore the target and start the VM from the GUI.

## Disk integration (host side)

`vhd_man` works on the image file directly:

```
./vhd_man ZenOS.vhd list /bin
./vhd_man ZenOS.vhd import notes.txt /notes.txt
./vhd_man ZenOS.vhd export /sys/init.run init.run
./vhd_man ZenOS.vhd delete /notes.txt
```

`./vhd_man ZenOS.vhd help` has the rest (`info`, `mkdir`, `rmdir`, `format`). Use with caution when the vhd is attached to a running instance of ZenOS (Do it whilst the VM is idle, and not in the middle of disk-ops).