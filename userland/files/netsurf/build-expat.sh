#!/bin/bash
set -Eeuo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
S="${SYSROOT:-$ROOT/userland/sysroot}"
PREFIX="${NS_PREFIX:-$ROOT/userland/temp/nsprefix}"
WORK="${NS_WORK:-$ROOT/userland/temp/nswork}"
EXPAT_TAG="${EXPAT_TAG:-R_2_6_4}"
mkdir -p "$WORK" "$PREFIX/lib/pkgconfig" "$PREFIX/include"
cd "$WORK"
[ -d libexpat ] || git clone -q --depth 1 --branch "$EXPAT_TAG" https://github.com/libexpat/libexpat
OBJ="$WORK/expat-obj"
rm -rf "$OBJ"
mkdir -p "$OBJ"
CFG="$WORK/expat-cfg"
mkdir -p "$CFG"
cat > "$CFG/expat_config.h" <<'CFGH'
#define XML_BUILDING_EXPAT 1
#define XML_NS 1
#define XML_DTD 1
#define XML_GE 1
#define XML_CONTEXT_BYTES 1024
#define BYTEORDER 1234
#define HAVE_MEMMOVE 1
#define HAVE_STDINT_H 1
#define XML_DEV_URANDOM 1
CFGH
for f in xmlparse xmltok xmlrole; do
    clang --sysroot="$S" -isystem "$S/usr/include" -m64 -ffreestanding -mno-red-zone -fPIE -O2 \
        -fno-stack-protector -D_GNU_SOURCE -DXML_STATIC -w \
        -I"$CFG" -Ilibexpat/expat/lib -c "libexpat/expat/lib/$f.c" -o "$OBJ/$f.o"
done
rm -f "$PREFIX/lib/libexpat.a"
llvm-ar rcs "$PREFIX/lib/libexpat.a" "$OBJ"/*.o
cp libexpat/expat/lib/expat.h libexpat/expat/lib/expat_external.h "$PREFIX/include/"
cat > "$PREFIX/lib/pkgconfig/expat.pc" <<PC
prefix=$PREFIX
libdir=\${prefix}/lib
includedir=\${prefix}/include
Name: expat
Description: expat XML parser
Version: 2.6.4
Libs: -L\${libdir} -lexpat
Cflags: -I\${includedir} -DXML_STATIC
PC
echo "done: $PREFIX/lib/libexpat.a"
