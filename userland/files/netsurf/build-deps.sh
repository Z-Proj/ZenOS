#!/bin/bash
set -Eeuo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
S="${SYSROOT:-$ROOT/userland/sysroot}"
PREFIX="${NS_PREFIX:-$ROOT/userland/temp/nsprefix}"
WORK="${NS_WORK:-$ROOT/userland/temp/nswork}"
export PATH="$ROOT/userland/toolchain/bin:$PATH"
export CC=clang AR=llvm-ar
export CFLAGS="--sysroot=$S -isystem $S/usr/include -m64 -ffreestanding -mno-red-zone -fPIE -O2 -fno-stack-protector -D_GNU_SOURCE -DWITHOUT_ICONV_FILTER"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig" PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig"
mkdir -p "$WORK" "$PREFIX"
cd "$WORK"
for r in buildsystem libwapcaplet libnslog libnsutils libparserutils libhubbub libcss libdom libnsbmp libnsgif libnspsl libnsfb libsvgtiny; do
    [ -d "$r" ] || git clone -q --depth 1 "https://github.com/netsurf-browser/$r"
done
if ! grep -q NSFB_SURFACE_HARP libnsfb/include/libnsfb.h; then
    (cd libnsfb && git apply "$HERE/patches/libnsfb-harp.patch")
fi
if ! grep -q NSFB_CONTROL_QUIT libnsfb/src/surface/harp.c; then
    (cd libnsfb && git apply "$HERE/patches/libnsfb-harp-close.patch")
fi
build() {
    local r="$1"; shift
    echo "== $r"
    (cd "$r" && make clean >/dev/null 2>&1 || true
     make -j"$(nproc)" PREFIX="$PREFIX" BUILD=release COMPONENT_TYPE=lib-static NSSHARED="$WORK/buildsystem" "$@" install >"$WORK/$r.log" 2>&1) \
        || { tail -n 40 "$WORK/$r.log"; echo "failed: $r (see $WORK/$r.log)"; exit 1; }
}
for r in libwapcaplet libnslog libnsutils libparserutils libhubbub libcss libnsbmp libnsgif libnspsl; do
    build "$r"
done
NS_SVG="${NS_SVG:-YES}"
EXPAT=no
if [ "$NS_SVG" = YES ]; then
    command -v gperf >/dev/null || { echo "failed: host tool 'gperf' missing (needed for libsvgtiny)"; exit 1; }
    "$HERE/build-expat.sh"
    EXPAT=yes
fi
build libdom WITH_LIBXML_BINDING=no WITH_EXPAT_BINDING=$EXPAT WITH_HUBBUB_BINDING=yes
[ "$NS_SVG" != YES ] || build libsvgtiny
CFLAGS="$CFLAGS -I$ROOT/userland/include -I$ROOT/userland" build libnsfb NSFB_HARP_AVAILABLE=yes
echo "done: $PREFIX/lib"
