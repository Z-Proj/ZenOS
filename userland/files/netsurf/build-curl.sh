#!/bin/bash
set -Eeuo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
S="${SYSROOT:-$ROOT/userland/sysroot}"
PREFIX="${NS_PREFIX:-$ROOT/userland/nsprefix}"
WORK="${NS_WORK:-$ROOT/userland/nswork}"
BEAR="$ROOT/userland/files/04-bearssl"
CURL_TAG="${CURL_TAG:-curl-8_11_1}"
export CC=clang
mkdir -p "$WORK" "$PREFIX/lib/pkgconfig" "$PREFIX/include/curl"
cd "$WORK"
[ -d curl ] || git clone -q --depth 1 --branch "$CURL_TAG" https://github.com/curl/curl
cp "$HERE/curl_config.h" curl/lib/curl_config.h
perl -0pi -e 's/br_prng_seeder seeder;\s*//; s/seeder = br_prng_seeder_system\(NULL\);\s*if\(!seeder \|\| !seeder\(&ctx\.vtable\)\)\s*return CURLE_FAILED_INIT;/{ unsigned char sd[32]; FILE *sf = fopen("\/dev\/urandom", "rb"); if(!sf || fread(sd, 1, sizeof(sd), sf) != sizeof(sd)) return CURLE_FAILED_INIT; fclose(sf); br_hmac_drbg_update(&ctx, sd, sizeof(sd)); }/' curl/lib/vtls/bearssl.c
if grep -q br_prng_seeder curl/lib/vtls/bearssl.c; then echo "failed: bearssl seeder patch did not apply"; exit 1; fi
make -C "$BEAR" SYSROOT="$S" >"$WORK/bearssl.log" 2>&1 || { echo "failed: bearssl (see $WORK/bearssl.log)"; exit 1; }
cp "$BEAR/build/libbearssl.a" "$PREFIX/lib/"
OBJ="$WORK/curl-obj"
rm -rf "$OBJ"
mkdir -p "$OBJ"
export S BEAR OBJ
find curl/lib -name '*.c' | xargs -P "$(nproc)" -I{} sh -c '
    clang --sysroot="$S" -isystem "$S/usr/include" -m64 -ffreestanding -mno-red-zone -fPIE -O2 \
        -fno-stack-protector -D_GNU_SOURCE -DHAVE_CONFIG_H -DBUILDING_LIBCURL -DCURL_STATICLIB \
        -Icurl/include -Icurl/lib -I"$BEAR/bearssl/inc" -w \
        -c "$1" -o "$OBJ/$(echo "$1" | tr / _).o"' _ {} \
    || { echo "failed: curl"; exit 1; }
clang --sysroot="$S" -isystem "$S/usr/include" -m64 -ffreestanding -mno-red-zone -fPIE -O2 \
    -fno-stack-protector -D_GNU_SOURCE -w -c "$HERE/compat/zenres.c" -o "$OBJ/zenres.o" \
    || { echo "failed: zenres"; exit 1; }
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
Libs: -L\${libdir} -lcurl -lbearssl
Cflags: -I\${includedir} -DCURL_STATICLIB
PC
echo "done: $PREFIX/lib/libcurl.a"
