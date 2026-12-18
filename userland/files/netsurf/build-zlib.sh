#!/bin/bash
set -Eeuo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
S="${SYSROOT:-$ROOT/userland/sysroot}"
PREFIX="${NS_PREFIX:-$ROOT/userland/temp/nsprefix}"
WORK="${NS_WORK:-$ROOT/userland/temp/nswork}"
ZLIB_TAG="${ZLIB_TAG:-v1.3.1}"
mkdir -p "$WORK" "$PREFIX/lib" "$PREFIX/include"
if [ -f "$S/usr/lib/libz.a" ] && [ -f "$S/usr/include/zlib.h" ]; then
    cp "$S/usr/lib/libz.a" "$PREFIX/lib/libz.a"
    cp "$S/usr/include/zlib.h" "$S/usr/include/zconf.h" "$PREFIX/include/"
    echo "done: $PREFIX/lib/libz.a (sysroot zlib)"
    exit 0
fi
cd "$WORK"
[ -d zlib ] || git clone -q --depth 1 --branch "$ZLIB_TAG" https://github.com/madler/zlib
OBJ="$WORK/zlib-obj"
rm -rf "$OBJ"
mkdir -p "$OBJ"
for f in adler32 compress crc32 deflate gzclose gzlib gzread gzwrite infback inffast inflate inftrees trees uncompr zutil; do
    clang --sysroot="$S" -isystem "$S/usr/include" -m64 -ffreestanding -mno-red-zone -fPIE -O2 \
        -fno-stack-protector -D_GNU_SOURCE -DHAVE_UNISTD_H -DHAVE_STDARG_H -w \
        -c "zlib/$f.c" -o "$OBJ/$f.o"
done
rm -f "$PREFIX/lib/libz.a"
llvm-ar rcs "$PREFIX/lib/libz.a" "$OBJ"/*.o
cp zlib/zlib.h zlib/zconf.h "$PREFIX/include/"
echo "done: $PREFIX/lib/libz.a"
