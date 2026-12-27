#!/bin/bash
set -Eeuo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SYSROOT="$ROOT/userland/sysroot"
VHD="${VHD:-$ROOT/ZenOS.vhd}"
VHD_MAN="$ROOT/vhd_man"

SYNC=true
FAILED=0

mkdir_in_vhd() {
    "$VHD_MAN" "$VHD" mkdir "$1" >/dev/null 2>&1 || true
}

import_file() {
    if ! "$VHD_MAN" "$VHD" import "$1" "$2" >/dev/null; then
        FAILED=$((FAILED + 1))
    fi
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
    done < <(find -L "$src_root" -mindepth 1 -type d | sort)

    while IFS= read -r path; do
        rel="${path#"$src_root"/}"
        import_file "$path" "$dst_root/$rel"
    done < <(find -L "$src_root" -type f | sort)
}

echo "Syncing to VHD: $VHD"

if [ "$SYNC" = true ]; then
    echo "Cleaning old files in VHD..."
    "$VHD_MAN" "$VHD" rm -rf /usr/include
    "$VHD_MAN" "$VHD" rm -rf /usr/lib
    "$VHD_MAN" "$VHD" rm -f /lib/ld.so
fi

need_kb=$(du -skL "$SYSROOT/usr/include" "$SYSROOT/usr/lib" 2>/dev/null | awk '{s += $1} END {print s + 0}')
free_kb=$("$VHD_MAN" "$VHD" info 2>/dev/null | awk '/Free:/ {print $2; exit}')
if [ -n "$free_kb" ] && [ "$need_kb" -gt "$free_kb" ]; then
    echo "Error: sysroot needs about ${need_kb} KB but the VHD has ${free_kb} KB free." >&2
    exit 1
fi

mkdir_in_vhd /usr
mkdir_in_vhd /usr/include
mkdir_in_vhd /usr/lib
mkdir_in_vhd /lib

echo "Importing mlibc headers and libraries..."
import_tree "$SYSROOT/usr/include" /usr/include
import_tree "$SYSROOT/usr/lib" /usr/lib

if [ -f "$SYSROOT/lib/ld.so" ]; then
    import_file "$SYSROOT/lib/ld.so" /lib/ld.so
fi

if [ "$FAILED" -ne 0 ]; then
    echo "Error: $FAILED file(s) failed to import, the VHD is incomplete." >&2
    exit 1
fi
