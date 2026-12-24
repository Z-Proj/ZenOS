#!/bin/bash
set -Eeuo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
S="${SYSROOT:-$ROOT/userland/sysroot}"
PREFIX="${NS_PREFIX:-$ROOT/userland/temp/nsprefix}"
WORK="${NS_WORK:-$ROOT/userland/temp/nswork}"
SSLDIR="$ROOT/userland/files/22-openssl"
CURL_TAG="${CURL_TAG:-curl-8_11_1}"
export CC=clang
mkdir -p "$WORK" "$PREFIX/lib/pkgconfig" "$PREFIX/include/curl"
cd "$WORK"
[ -d curl ] || git clone -q --depth 1 --branch "$CURL_TAG" https://github.com/curl/curl
cp "$HERE/curl_config.h" curl/lib/curl_config.h
[ -f "$S/usr/lib/libssl.a" ] || make -C "$SSLDIR" >"$WORK/openssl.log" 2>&1 || { echo "failed: openssl (see $WORK/openssl.log)"; exit 1; }
cp "$S/usr/lib/libssl.a" "$S/usr/lib/libcrypto.a" "$PREFIX/lib/"
OBJ="$WORK/curl-obj"
rm -rf "$OBJ"
mkdir -p "$OBJ"
export S OBJ PREFIX
find curl/lib -name '*.c' | xargs -P "$(nproc)" -I{} sh -c '
    clang --sysroot="$S" -isystem "$S/usr/include" -m64 -ffreestanding -mno-red-zone -fPIE -O2 \
        -fno-stack-protector -D_GNU_SOURCE -DHAVE_CONFIG_H -DBUILDING_LIBCURL -DCURL_STATICLIB \
        -Icurl/include -Icurl/lib -I"$PREFIX/include" -w \
        -c "$1" -o "$OBJ/$(echo "$1" | tr / _).o"' _ {} \
    || { echo "failed: curl"; exit 1; }
rm -f "$PREFIX/lib/libcurl.a"
llvm-ar rcs "$PREFIX/lib/libcurl.a" "$OBJ"/*.o
cp curl/include/curl/*.h "$PREFIX/include/curl/"
cat > "$PREFIX/lib/pkgconfig/libcurl.pc" <<PC
prefix=$PREFIX
libdir=\${prefix}/lib
includedir=\${prefix}/include
Name: libcurl
Description: libcurl
Version: 8.11.1
Libs: -L\${libdir} -lcurl -lssl -lcrypto -lz
Cflags: -I\${includedir} -DCURL_STATICLIB
PC
echo "done: $PREFIX/lib/libcurl.a"
