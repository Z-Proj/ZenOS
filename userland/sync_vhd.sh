#!/bin/bash
set -Eeuo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SYSROOT="$ROOT/userland/sysroot"
VHD="$ROOT/ZenOS.vhd"
FATMAN="$ROOT/fat_man"

SYNC=true

mkdir_in_vhd() {
    "$FATMAN" "$VHD" mkdir "$1" >/dev/null 2>&1 || true
}

import_tree() {
    local src_root="$1"
    local dst_root="$2"
    local path rel

    if [ ! -d "$src_root" ]; then
        echo "Warning: $src_root does not exist, skipping."
        return
    fi

    mkdir_in_vhd "$dst_root"
    
    while IFS= read -r path; do
        rel="${path#"$src_root"/}"
        mkdir_in_vhd "$dst_root/$rel"
    done < <(find "$src_root" -type d | sort)

    while IFS= read -r path; do
        rel="${path#"$src_root"/}"
        "$FATMAN" "$VHD" import "$path" "$dst_root/$rel" >/dev/null
    done < <(find "$src_root" -type f | sort)
}

echo "Syncing to VHD: $VHD"

if [ "$SYNC" = true ]; then
    echo "Cleaning old files in VHD..."
    "$FATMAN" "$VHD" rm -rf /usr/include >/dev/null 2>&1 || true
    "$FATMAN" "$VHD" rm -rf /usr/lib >/dev/null 2>&1 || true
    "$FATMAN" "$VHD" rm -f /lib/ld.so >/dev/null 2>&1 || true
fi

mkdir_in_vhd /usr
mkdir_in_vhd /usr/include
mkdir_in_vhd /usr/lib
mkdir_in_vhd /lib

echo "Importing mlibc headers and libraries..."
import_tree "$SYSROOT/usr/include" /usr/include
import_tree "$SYSROOT/usr/lib" /usr/lib

if [ -f "$SYSROOT/lib/ld.so" ]; then
    "$FATMAN" "$VHD" import "$SYSROOT/lib/ld.so" /lib/ld.so >/dev/null
fi