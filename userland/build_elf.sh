#!/bin/bash
set -Eeuo pipefail

FILES_DIR="userland/files"
VHD_PATH="ZenOS.vhd"
VHD_MAN="./vhd_man"
APPS_CONF="userland/apps.conf"
JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)"

[ -x "$VHD_MAN" ]   || { echo "[!] vhd_man not found"; exit 1; }
[ -f "$VHD_PATH" ] || { echo "[!] VHD not found"; exit 1; }

$VHD_MAN "$VHD_PATH" mkdir /bin || true

FAILED_APPS=()
SKIPPED_APPS=()

[ -f "$APPS_CONF" ] || bash userland/gen_apps.sh

for app_dir in "$FILES_DIR"/*/; do
    app=$(basename "$app_dir")
    mf="$app_dir/makefile"

    [ -f "$mf" ] || { echo "[!] No makefile in $app_dir, skipping"; continue; }

    if grep -qx "$app=n" "$APPS_CONF"; then
        echo "[-] $app disabled"
        SKIPPED_APPS+=("$app")
        continue
    fi

    echo "[*] Building $app"
    if ! make -C "$app_dir" install -j"$JOBS" --no-print-directory; then
        echo "[!] Failed: $app"
        FAILED_APPS+=("$app")
    else
        echo "[✓] $app installed"
    fi
done

[ "${#SKIPPED_APPS[@]}" -eq 0 ] || echo "[-] ${#SKIPPED_APPS[@]} app(s) disabled in $APPS_CONF"

if [ "${#FAILED_APPS[@]}" -eq 0 ]; then
    echo "[✓] All apps built and imported"
else
    echo ""
    echo "[!] ${#FAILED_APPS[@]} app(s) failed to build:"
    for a in "${FAILED_APPS[@]}"; do
        echo "     - $a"
    done
    exit 1
fi
