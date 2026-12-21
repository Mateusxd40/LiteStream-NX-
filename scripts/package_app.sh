#!/usr/bin/env bash
# Packages the built client as the update files the app installs over itself:
#   lsnx-main (NSO), lsnx-romfs.bin, lsnx-control.nacp, lsnx-icon.jpg, lsnx-update.json (build + SHA-256)
# usage: package_app.sh <cmake build dir> <moonlight src> <out dir>
set -euo pipefail
BUILD="$1"; SRC="$2"; OUT="$3"
TOOLS="${DEVKITPRO:-/opt/devkitpro}/tools/bin"
N="${LSNX_BUILD:-0}"
mkdir -p "$OUT"
"$TOOLS/elf2nso" "$BUILD/Moonlight.elf" "$OUT/lsnx-main"
"$TOOLS/build_romfs" "$BUILD/resources" "$OUT/lsnx-romfs.bin"
"$TOOLS/nacptool" --create "LiteStream NX" "Mateusxd40" "1.5.0-b$N" "$OUT/lsnx-control.nacp" --titleid=05004C534E580000
cp "$SRC/resources/lsnx/icon.jpg" "$OUT/lsnx-icon.jpg"
sha() { sha256sum "$1" | cut -c1-64; }
cat > "$OUT/lsnx-update.json" <<EOF
{"build": $N, "files": {"main": "$(sha "$OUT/lsnx-main")", "romfs.bin": "$(sha "$OUT/lsnx-romfs.bin")", "control.nacp": "$(sha "$OUT/lsnx-control.nacp")", "icon.jpg": "$(sha "$OUT/lsnx-icon.jpg")"}}
EOF
ls -la "$OUT"
