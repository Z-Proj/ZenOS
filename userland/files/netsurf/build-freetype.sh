#!/bin/bash
set -Eeuo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
S="${SYSROOT:-$ROOT/userland/sysroot}"
PREFIX="${NS_PREFIX:-$ROOT/userland/temp/nsprefix}"
make -C "$ROOT/userland/files/01-freetype" SYSROOT="$S" install
mkdir -p "$PREFIX/lib/pkgconfig"
cat > "$PREFIX/lib/pkgconfig/freetype2.pc" <<PC
prefix=$S/usr
libdir=\${prefix}/lib
includedir=\${prefix}/include
Name: FreeType 2
Description: A free, high-quality, and portable font engine.
Version: 24.0.18
Libs: -L\${libdir} -lfreetype
Cflags: -I\${includedir}
PC
echo "done: $PREFIX/lib/pkgconfig/freetype2.pc"
