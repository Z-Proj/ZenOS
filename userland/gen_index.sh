#!/bin/bash
set -Eeuo pipefail

OUT="${1:-dist}"
VER="${2:-$(git rev-parse --short=8 HEAD 2>/dev/null || date +%Y%m%d)}"
FILES_DIR="userland/files"

rm -rf "$OUT"
mkdir -p "$OUT"
: > "$OUT/index.txt"

for elf in "$FILES_DIR"/*/*.elf; do
    [ -f "$elf" ] || continue
    dir=$(dirname "$elf")
    name=$(basename "$elf" .elf)
    [[ "$name" =~ ^[A-Za-z0-9._+-]+$ ]] || continue
    [ -f "$OUT/$name" ] && continue
    desc="$name"
    [ -f "$dir/pkg.desc" ] && desc=$(head -n1 "$dir/pkg.desc" | tr -d '\r')
    cp "$elf" "$OUT/$name"
    sha=$(sha256sum "$OUT/$name" | cut -d' ' -f1)
    size=$(stat -c %s "$OUT/$name")
    echo "$name $VER $size $sha - $desc" >> "$OUT/index.txt"
done

CFG="${PKG_CFG:-userland/pkg.cfg}"
ROOT="$(pwd -P)"
if [ -f "$CFG" ]; then
    while IFS= read -r line || [ -n "$line" ]; do
        line="${line%$'\r'}"
        [[ "$line" =~ ^[[:space:]]*(#|$) ]] && continue
        IFS='|' read -r path desc dest <<< "$line"
        path=$(echo "$path" | xargs)
        desc=$(echo "${desc:-}" | xargs)
        dest=$(echo "${dest:-}" | xargs)
        [ -n "$path" ] || { echo "[!] bad pkg.cfg line: $line"; exit 1; }
        src=$(realpath -m "$path")
        [[ "$src" == "$ROOT"/* ]] || { echo "[!] outside repo: $path"; exit 1; }
        [ -f "$src" ] || { echo "[!] missing resource: $path"; exit 1; }
        name=$(basename "$src")
        [[ "$name" =~ ^[A-Za-z0-9._+-]+$ ]] || { echo "[!] bad file name: $name"; exit 1; }
        [ -f "$OUT/$name" ] && { echo "[!] duplicate package name: $name"; exit 1; }
        [ -n "$dest" ] || dest="-"
        [[ "$dest" == "-" || "$dest" == /* ]] || { echo "[!] install dir must be absolute: $dest"; exit 1; }
        [[ "$dest" != *" "* ]] || { echo "[!] no spaces in install dir: $dest"; exit 1; }
        cp "$src" "$OUT/$name"
        sha=$(sha256sum "$OUT/$name" | cut -d' ' -f1)
        size=$(stat -c %s "$OUT/$name")
        echo "$name $VER $size $sha $dest ${desc:-$name}" >> "$OUT/index.txt"
    done < "$CFG"
fi

sort -o "$OUT/index.txt" "$OUT/index.txt"
echo "[*] $(wc -l < "$OUT/index.txt") packages in $OUT"
