#!/bin/bash
set -Eeuo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SYSROOT="$ROOT/userland/sysroot"
SHARED_BUILD="$ROOT/mlibc-build-zenos-shared"
STATIC_BUILD="$ROOT/mlibc-build-zenos-static"

echo "Configuring Meson..."
for dir in "$SHARED_BUILD" "$STATIC_BUILD"; do
    meson configure "$dir" -Dprefix=/usr >/dev/null
done


# rm -rf "$SYSROOT"
mkdir -p "$SYSROOT"

echo "Installing shared mlibc to sysroot..."
meson install -C "$SHARED_BUILD" --no-rebuild --destdir "$SYSROOT"

echo "Installing static mlibc to sysroot..."
meson install -C "$STATIC_BUILD" --no-rebuild --destdir "$SYSROOT"


if [ -d "$SYSROOT/usr/local" ]; then
    mkdir -p "$SYSROOT/usr"
    cp -a "$SYSROOT/usr/local/." "$SYSROOT/usr/"
    rm -rf "$SYSROOT/usr/local"
fi


mkdir -p "$SYSROOT/lib"
if [ -f "$SYSROOT/usr/lib/ld.so" ]; then
    cp -f "$SYSROOT/usr/lib/ld.so" "$SYSROOT/lib/ld.so"
fi

echo "mlibc build and sysroot staging complete."