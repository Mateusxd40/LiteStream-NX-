#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/.build/moonlight-switch"
REV=4d093fe7c5f6a3b7d7c431ca4ba4903a391f008e
mkdir -p "$ROOT/.build" "$ROOT/dist"
if [[ ! -d "$SRC/.git" ]]; then
  git clone --no-checkout https://github.com/XITRIX/Moonlight-Switch.git "$SRC"
fi
git -C "$SRC" fetch origin "$REV"
git -C "$SRC" checkout --force --detach "$REV"
git -C "$SRC" submodule update --init --recursive
python3 "$ROOT/scripts/prepare_client.py" "$SRC"
python3 "$ROOT/tests/check_overlay.py" "$SRC"
cmake -S "$SRC" -B "$SRC/build/switch" -DPLATFORM_SWITCH=ON -DCMAKE_BUILD_TYPE=Release -DUSE_DEKO3D=ON
cmake --build "$SRC/build/switch" --target Moonlight.nro --parallel "$(nproc)"
cp "$SRC/build/switch/Moonlight.nro" "$ROOT/dist/LiteStream-NX.nro"
# Update package installed by the app over itself (Atualizar o app).
bash "$ROOT/scripts/package_app.sh" "$SRC/build/switch" "$SRC" "$ROOT/dist/app"
# Ship license and exact corresponding-source recipe with the binary.
cp "$SRC/LICENSE" "$ROOT/dist/UPSTREAM-LICENSE.txt"
