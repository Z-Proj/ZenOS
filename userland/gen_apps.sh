#!/bin/bash
set -Eeuo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
FILES_DIR="$HERE/files"
CONF="${APPS_CONF:-$HERE/apps.conf}"
TMP="$(mktemp)"
trap 'rm -f "$TMP"' EXIT

for app_dir in "$FILES_DIR"/*/; do
    app="$(basename "$app_dir")"
    [ -f "$app_dir/makefile" ] || continue
    val=y
    [ ! -f "$app_dir/DEPRECATED.md" ] || val=n
    if [ -f "$CONF" ]; then
        old="$(sed -n "s/^$app=\([yn]\)\$/\1/p" "$CONF" | head -n1)"
        [ -z "$old" ] || val="$old"
    fi
    echo "$app=$val" >> "$TMP"
done

if [ ! -f "$CONF" ] || ! cmp -s "$TMP" "$CONF"; then
    cp "$TMP" "$CONF"
fi
