# <div align=center>ZenOS</div>

<img width="100%" alt="ZenOS Logo" src="https://github.com/user-attachments/assets/4a3141c6-4223-465a-9b38-9f5d851f0b83" />

<h2>
  Overview
  <a href="https://github.com/Z-Proj/ZenOS/actions/workflows/kernel.yml">
    <img src="https://github.com/Z-Proj/ZenOS/actions/workflows/kernel.yml/badge.svg" alt="ZenOS Build Check" align="right">
  </a>
  <a href="https://github.com/Z-Proj/ZenOS/actions/workflows/userland.yml">
    <img src="https://github.com/Z-Proj/ZenOS/actions/workflows/userland.yml/badge.svg" alt="ZenOS Build Check" align="right">
  </a>
</h2>

**ZenOS** is a self-hosting 64-bit SMP preemptive operating system built from scratch in **C** and **x86_64 assembly**, bootstrapped with the **Limine** bootloader.

---

### Eye-catchers:

- Fully local AI (currently Qwen2.5-1.5B, can be any), via [NqM](https://github.com/Rishies2010/NqM)!
- **Linux 6.8 emulation** on ZenOS with [mini-rv32ima!](https://github.com/cnlohr/mini-rv32ima)
- Port of **Minecraft Classic-compatible client** ([Classicube](https://www.classicube.net)) with **Multiplayer!**
- Port of **LLVM** (clang, lld, llvmpipe etc) tools and **NASM (Can compile Zen on Zen), TinyCC**, etc!
- **Web browsing** with [NetSurf](https://www.netsurf-browser.org/), and a **package manager** (zen)
- Custom **compositor** (not magnificent but is neat, does the job)
- Supports both **EFI** and **BIOS**, and can be installed to disk. COW support.
- **DOOM**, **Quake**, **Lua**, **BusyBox**, **GNUMake**, **MicroPython**, **QuickJS**, **SqLite3**, sound playback and much more
(Scroll down for screenshots for more attention grab!)

---

## Showcase

<table>
  <tr>
    <td><img alt="1" src="https://github.com/user-attachments/assets/7f345738-dbbd-4d51-9af4-cbad62228179" /></td>
    <td><img alt="2" src="https://github.com/user-attachments/assets/032fc1f2-c50b-45b0-9cca-adab52cb074d" /></td>
  </tr>
  <tr>
    <td><img alt="3" src="https://github.com/user-attachments/assets/b7593914-0e77-430f-8c5b-a8626bca4157" /></td>
    <td><img alt="4" src="https://github.com/user-attachments/assets/fe7ed10a-facc-414c-90b2-80492b80272c" /></td>
  </tr>
</table>

#### Kernel

- x86_64 monolithic
- Preemptive RR SMP scheduler
- VFS with devfs, procfs and shmfs

#### Hardware & Drivers

- [uACPI](https://github.com/uACPI/uACPI).
- PS/2 / USB HID keyboard and mouse (xHCI), USB mass storage
- SoundBlaster 16 (SB16), Audio Codec 97 (AC97) with software mixing, PC speaker
- ATA disk driver (DMA/PIO, 28-bit LBA)
- PCI, Intel e1000 Ethernet driver
- RTC / HPET, etc.

#### Networking

- [lwIP](https://www.nongnu.org/lwip/): TCP/IP, DHCP, DNS
- [BearSSL](https://bearssl.org/): SSL/TLS Protocols
- [NetSurf](https://www.netsurf-browser.org/): A small, fast web browser.
- **zen**: package manager over HTTPS
- **wget** / **curl**: HTTP/1.1 and HTTPS clients

#### Filesystem

- FAT32 via a port of [FatFs](https://elm-chan.org/fsw/ff/) by CHAN
- Native host-side disk image tooling (`vhd_man`)

#### Applications

###### All run on the [mlibc](https://github.com/managarm/mlibc) C library.

- **Desktop** - [Harp](https://github.com/Z-Proj/ZenOS/blob/main/userland/files/harp/harp_main.c) (custom compositor and server for Zen), Console (terminal emulator), [QtFM](https://github.com/rodlie/qtfm) (file manager), Settings, Process Manager, System Info, clock
- **Productivity & Graphics** - Vault (archive manager for zip, tar, tar.gz, tgz), Typer (text editor), Ink (paint), Glance (image viewer), svgview, Calculator, [Lite XL](https://github.com/lite-xl/lite-xl) (code editor), [Kilo](https://github.com/antirez/kilo), [MuPDF](https://github.com/ArtifexSoftware/mupdf), [MPV](https://github.com/mpv-player/mpv), [Heimer](https://github.com/juzzlin/Heimer)
- **Games & Emulation** - [DOOM](https://github.com/ozkl/doomgeneric), Quake, [ClassiCube](https://www.classicube.net), [GB](https://github.com/deltabeard/peanut-gb), [rv32ima](https://github.com/cnlohr/mini-rv32ima), [Puzzles](https://www.chiark.greenend.org.uk/~sgtatham/puzzles/)
- **Local AI** - [NqM](https://github.com/Rishies2010/NqM)
- **Media** - ffplay, ffmpeg, ffprobe ([FFmpeg](https://ffmpeg.org/))
- **Audio** - [MilkyTracker](https://milkytracker.org) (music tracker), audioctl, volume, sfx, beep
- **Shell & Core Utils** - Shell, rename, ps, sysinfo, [BusyBox](https://busybox.net/): ash, ls, cat, cp, mv, rm, mkdir, rmdir, touch, stat, wc, pwd, echo, yes, sleep, kill, uname, time, sed, grep, awk, find, tar, vi, less and about a hundred more
- **3D** - [Celestia](https://celestiaproject.space) (space sim), [SolveSpace](https://solvespace.com), [Goxel](https://goxel.xyz)
- **Virtualisation** - [QEMU](https://www.qemu.org) (x86_64 emulator, qemu-img)
- **Math & Demos** - calc, primes, fibonacci, counter, hello, [FIGlet](https://github.com/cmatsuoka/figlet), gltri
- **Compilers** - [Clang and LLD](https://github.com/llvm/llvm-project), [TinyCC](https://github.com/TinyCC/tinycc), [SmallerC](https://github.com/alexfru/SmallerC)
- **Assembler & Binary Tools** - [NASM](https://github.com/netwide-assembler/nasm) (nasm, ndisasm), LLVM (llvm-ar, llvm-nm, llvm-objcopy, llvm-objdump, llvm-readobj)
- **Scripting & Data** - [Lua 5.5.0](https://www.lua.org/), [MicroPython](https://micropython.org/), [QuickJS](https://bellard.org/quickjs/), [SQLite](https://sqlite.org/), [GNU Make](https://www.gnu.org/software/make/), [Git](https://git-scm.com) (HTTPS clone and fetch)
- **Networking** - Surf (on [WPE WebKit](https://wpewebkit.org/)), [NetSurf](https://www.netsurf-browser.org/), curl, wget (HTTPS via OpenSSL), zen package manager, ping
- **Ported Libraries** - Pixman, FreeType, HarfBuzz, ICU, GLib (with libffi, libiconv, PCRE2, zlib), libxml2, libxslt, libpng, libjpeg-turbo, libwebp, Brotli, WOFF2, SDL2, [Qt 6](https://www.qt.io), libc++, GStreamer, WPE WebKit, libsoup, Mesa (llvmpipe), SQLite, OpenSSL.
- **System** - init, poweroff / reboot, install_zen (disk installer)


**The `ZenOS.vhd` in the repository usually already has these compiled and ready.**
A separate `Storage.vhd` is present for storage.

---

## Building

Run `make help` first to see available build commands. The full walkthrough (dependencies, running, disk images) is in [docs/BUILDING.md](docs/BUILDING.md). If you want to get a program running on ZenOS, read [docs/PORTING.md](docs/PORTING.md).

- **Build everything:** `make all` from the repo root. Some steps require additional cloning, so have network present.
- First build will take a few minutes, subsequent buulds should take much lesser time.
- Missing dependencies will be reported. Install them and continue.
- Once `make all` succeeds, you will be ready to run it via `make qemu`, or set up VirtualBox (you need to do it on your own, tips below).
- `make funcs` generates `funcs.txt` listing all defined functions in the codebase (kernel)
- **VirtualBox:** Choose Other -> Other (64bit) for the system, either enable EFI or leave it disabled, allocate max video memory, 1+ GB memory (Depends on your browser / LLM running needs), enable xHCI in USB, network adapter as `Intel PRO/1000 MT Desktop`, Audio controller as `SoundBlaster 16` or `AC'97`, Storage controller: IDE (ZenOS.iso as CD, and ZenOS.vhd as Hard disk, both Primary), and run `VBoxManage modifyvm "ZenOS" --hpet on`. You can also use both PS/2 / USB Tablet pointer. Disable serial output, or use TCP.

---

### Contributions

All good contributions are welcome. Check [ISSUES.md](https://github.com/Z-Proj/ZenOS/blob/main/docs/ISSUES.md) for open problems, or add a feature, fix a bug, or improve the codebase.


### Third Party

- Check **[CREDITS.md](https://github.com/Z-Proj/ZenOS/blob/main/docs/CREDITS.md)** for the list of **third party apps and libraries**.


### License

- **ZenOS** is released under the terms of the **MIT License** : Read **[LICENSE](https://github.com/Z-Proj/ZenOS/blob/main/LICENSE)** for the full document.

---

<p align="center">
  <b>ZenOS</b>
</p>
