# Third Party

## Kernel Level:

- [Limine](https://codeberg.org/Limine/Limine) — Bootloader
- [Flanterm](https://codeberg.org/mintsuki/flanterm) — Early kernel terminal renderer
- [FatFs](https://elm-chan.org/fsw/ff/) — FAT32 library by CHAN
- [uACPI](https://github.com/uACPI/uACPI) — A portable and easy-to-integrate implementation of the Advanced Configuration and Power Interface (ACPI).
- [lwIP](https://www.nongnu.org/lwip/) — Open-source TCP/IP stack designed for embedded systems

## Userspace Level:

### Libraries:

- [mlibc](https://github.com/managarm/mlibc) — C standard library
- [Pixman](https://gitlab.freedesktop.org/pixman/pixman) — Pixel manipulation library.
- [Nuklear](https://github.com/Immediate-Mode-UI/Nuklear) — An Immediate-Mode UI library.
- [FreeType](https://freetype.org/) — Font rendering library.
- [STB](https://github.com/nothings/stb) — Single-file libraries.
- [BearSSL](https://bearssl.org/) — Implementation of the SSL/TLS protocol
- [libcurl](https://curl.se/libcurl/) — URL transfer library used by NetSurf, git
- [zlib](https://zlib.net/) — Compression library.
- [Expat](https://libexpat.github.io/) — XML parser.
- [Mozilla CA bundle](https://curl.se/docs/caextract.html) — Root certificates, as extracted by the curl project.
- [libc++, libc++abi, libunwind](https://github.com/llvm/llvm-project) — LLVM C++ runtime libraries.
- [GLib](https://gitlab.gnome.org/GNOME/glib) — Core application building blocks library.
- [libffi](https://github.com/libffi/libffi) — Foreign function interface library.
- [GNU libiconv](https://www.gnu.org/software/libiconv/) — Character set conversion library.
- [PCRE2](https://github.com/PCRE2Project/pcre2) — Perl-compatible regular expressions.
- [ICU](https://github.com/unicode-org/icu) — Unicode and globalization library.
- [HarfBuzz](https://github.com/harfbuzz/harfbuzz) — Text shaping engine.
- [libxml2](https://gitlab.gnome.org/GNOME/libxml2) — XML parsing and toolkit library.
- [libxslt](https://gitlab.gnome.org/GNOME/libxslt) — XSLT processing library.
- [libpng](https://github.com/pnggroup/libpng) — Reference PNG library.
- [libjpeg-turbo](https://github.com/libjpeg-turbo/libjpeg-turbo) — SIMD-accelerated JPEG codec.
- [libwebp](https://chromium.googlesource.com/webm/libwebp) — WebP image codec.
- [Brotli](https://github.com/google/brotli) — General-purpose lossless compression.
- [WOFF2](https://github.com/google/woff2) — Web Open Font Format 2 converter and decoder.
- [libtasn1](https://www.gnu.org/software/libtasn1/) — ASN.1 structure parser.
- [libgpg-error](https://gnupg.org/software/libgpg-error/) — Error handling library for GnuPG components.
- [Libgcrypt](https://gnupg.org/software/libgcrypt/) — General-purpose cryptography library.
- [libpsl](https://github.com/rockdaboot/libpsl) — Public Suffix List library.
- [nghttp2](https://github.com/nghttp2/nghttp2) — HTTP/2 library.
- [OpenSSL](https://github.com/openssl/openssl) — TLS and cryptography toolkit.
- [libsoup](https://gitlab.gnome.org/GNOME/libsoup) — HTTP client and server library.
- [GLib Networking](https://gitlab.gnome.org/GNOME/glib-networking) — TLS and proxy support for GLib.
- [libdrm](https://gitlab.freedesktop.org/mesa/drm) — Direct Rendering Manager userspace library.
- [LLVM](https://github.com/llvm/llvm-project) — JIT compiler backend used by LLVMpipe.
- [Mesa](https://gitlab.freedesktop.org/mesa/mesa) — OpenGL, OpenGL ES and EGL implementation, with the llvmpipe software rasterizer
- [libepoxy](https://github.com/anholt/libepoxy) — OpenGL function pointer mgmt
- [libxkbcommon](https://github.com/xkbcommon/libxkbcommon) — Keyboard keymap handling.
- [Fontconfig](https://www.freedesktop.org/wiki/Software/fontconfig/) — Font discovery and configuration.
- [WPE WebKit](https://wpewebkit.org/) — Embeddable web engine
- [GStreamer](https://gstreamer.freedesktop.org/) — Multimedia framework used for web audio and video.
- [compiler-rt](https://github.com/llvm/llvm-project) — Atomic builtins (libatomic)
- [minimp3](https://github.com/lieff/minimp3) — Minimalistic MP3 decoder
- [dr_flac](https://github.com/mackron/dr_libs) — Single-file FLAC decoder
- [Peanut GB](https://github.com/deltabeard/peanut-gb) — Single file header Game Boy emulator library
- [SDL2](https://github.com/libsdl-org/SDL) — Windowing, input and audio library used by Lite XL, Celestia, SolveSpace, Goxel, MilkyTracker and QEMU.
- [miniz](https://github.com/richgel999/miniz) — Single-source zip/deflate library.
- [Dear ImGui](https://github.com/ocornut/imgui) — Interface used by SolveSpace, Goxel
- [Eigen](https://eigen.tuxfamily.org) — Used by Celestia and SolveSpace.
- [{fmt}](https://github.com/fmtlib/fmt) and [Boost](https://www.boost.org) — Used by Celestia.
- [libdxfrw](https://github.com/solvespace/libdxfrw) and [mimalloc](https://github.com/microsoft/mimalloc) — Used by SolveSpace.
- [doomgeneric](https://github.com/ozkl/doomgeneric) — Platform layer used by the DOOM port.
- [NanoSVG](https://github.com/memononen/nanosvg) — Single header SVG parser
- [Qt 6 (qtbase, qtsvg)](https://github.com/qt/qtbase) — Application framework

### Data and Firmware:

- [Qwen2.5](https://github.com/QwenLM/Qwen2.5) — The default model NqM runs.
- [keycodemapdb](https://github.com/qemu/keycodemapdb) and [SeaBIOS](https://www.seabios.org) — Keyboard maps and firmware used by QEMU.
- [CelestiaContent](https://github.com/CelestiaProject/CelestiaContent) — Data used by Celestia.
- [Fluent Icon Theme](https://github.com/vinceliuice/Fluent-icon-theme) — Icons used by QtFM.

### Build Tools:

- [Meson](https://mesonbuild.com/) and [Ninja](https://ninja-build.org/) — Build system and build runner.
- [CMake](https://cmake.org/) — Cross-platform build system generator.
- [Ruby](https://www.ruby-lang.org/), [Perl](https://www.perl.org/) and [Python](https://www.python.org/) — Code generation during builds.
- [Mako](https://www.makotemplates.org/), [PyYAML](https://pyyaml.org/) and [packaging](https://github.com/pypa/packaging) — Python modules used to build Mesa.
- [GNU gperf](https://www.gnu.org/software/gperf/) — Perfect hash function generator.
- [unifdef](https://dotat.at/prog/unifdef/) — Preprocessor conditional remover used by WebKit.

### Fonts, UI:

- [Inter](https://rsms.me/inter) — Modern typeface family.
- [JetBrains Mono NF](https://www.jetbrains.com/lp/mono/) — Clean monospace font
- [GentleFace Icons](https://gentleface.com/toolbar-icons) — B/W icons in multiple variants.
- [Papirus Icon Theme](https://github.com/PapirusDevelopmentTeam/papirus-icon-theme) — Desktop folder and file icons

### Applications:

- [FFmpeg](https://ffmpeg.org/) — Media toolkit and the ffplay player.
- [Kilo](https://github.com/antirez/kilo) — A terminal text editor.
- [Clang and LLD](https://github.com/llvm/llvm-project) — C/C++ compiler and linker.
- [LLVM binary utilities](https://github.com/llvm/llvm-project) — llvm-ar, llvm-nm, llvm-objcopy, llvm-objdump and llvm-readobj.
- [NASM](https://github.com/netwide-assembler/nasm) — x86 assembler.
- [Lua](https://www.lua.org/) — lightweight scripting language
- [TinyCC](https://github.com/TinyCC/tinycc) — Tiny C Compiler
- [NetSurf](https://www.netsurf-browser.org/) — A small, fast web browser.
- [SmallerC](https://github.com/alexfru/SmallerC) — C to assembly compiler
- [FIGlet](https://github.com/cmatsuoka/figlet) — Large ASCII text renderer
- [BusyBox](https://busybox.net/) — The Swiss Army Knife of Embedded Linux
- [DOOM](https://github.com/id-Software/DOOM) — 3D FPS action game.
- [ClassiCube](https://classicube.net) — A clean-room remake of 2009 Minecraft Alpha.
- [NqM](https://github.com/Rishies2010/NqM) — CPU Inference engine for LLMs
- [MPV](https://github.com/mpv-player/mpv) — Free (as in freedom) media player
- [mini-rv32ima](https://github.com/cnlohr/mini-rv32ima) — RISC-V Emulator in C (rv32ima/Zifencei+Zicsr) with CLINT and MMIO.
- [GNU Make](https://www.gnu.org/software/make/) — GNU build automation tool
- [Git](https://github.com/git/git) — Version control, you are probably using it right now.
- [MicroPython](https://micropython.org/) — A lean and efficient Python 3 implementation.
- [QuickJS](https://bellard.org/quickjs/) — A small and embeddable JS engine.
- [SQLite](https://sqlite.org/) — A self-contained, serverless, transactional SQL engine.
- [Quake (WinQuake)](https://github.com/id-Software/Quake) — 3D FPS action game, software renderer.
- [Lite XL](https://github.com/lite-xl/lite-xl) — A lightweight, extensible text editor.
- [Simon Tatham's Puzzles](https://www.chiark.greenend.org.uk/~sgtatham/puzzles/) — Collection of small one-player puzzle games.
- [MuPDF](https://github.com/ArtifexSoftware/mupdf) — PDF, XPS, EBook etc. viewer.
- [Celestia](https://github.com/CelestiaProject/Celestia) — Real-time 3D space sim
- [SolveSpace](https://github.com/solvespace/solvespace) — Parametric 2D/3D CAD
- [Goxel](https://github.com/guillaumechereau/goxel) — 3D voxel editor.
- [MilkyTracker](https://github.com/milkytracker/MilkyTracker) — Music tracker
- [QEMU](https://www.qemu.org) — x86_64 machine emulator you all know
- [Heimer](https://github.com/juzzlin/Heimer) — App for creating mind maps and other suitable diagrams
- [QtFM](https://github.com/rodlie/qtfm) — Lightweight Qt file manager.
