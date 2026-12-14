#!/usr/bin/env bash
# Builds the release files from a Windows build of polybrick.exe:
#   PolyBrick-<v>-windows.zip    the game (the in-game updater and the Linux launcher install this)
#   PolyBrick-<v>-setup.exe      Windows installer (per user, no administrator rights)
#   PolyBrick-<v>-linux.run      Linux installer (the game + a launcher that runs it with Wine and updates it)
#   <each file>.sha256 and SHA256SUMS.txt
#
# Usage: packaging/package.sh <version> <path to polybrick.exe> <output folder>
# Needs: zip, makensis (NSIS 3), makeself, sha256sum. Run from anywhere.
set -euo pipefail
VERSION="$1"; EXE="$2"; OUT="$3"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
WORK="$OUT/work"
rm -rf "$WORK"
mkdir -p "$WORK/stage/PolyBrick"
G="$WORK/stage/PolyBrick"

# ---- The game folder ----
cp "$EXE" "$G/polybrick.exe"
cp -r "$ROOT/data" "$G/data"
mkdir -p "$G/art/bricks/export"
cp -r "$ROOT/art/bricks/export/obj" "$ROOT/art/bricks/export/obj_lod" "$G/art/bricks/export/"
mkdir -p "$G/art/nature"
cp -r "$ROOT/art/nature/models" "$ROOT/art/nature/models_far" "$ROOT/art/nature/models_lod2" "$G/art/nature/"
mkdir -p "$G/art/creatures"
cp -r "$ROOT/art/creatures/models" "$ROOT/art/creatures/models_far" "$G/art/creatures/"
mkdir -p "$G/art/weapons"
cp -r "$ROOT/art/weapons/models" "$G/art/weapons/"
echo "$VERSION" > "$G/VERSION"
sed "s/@VERSION@/$VERSION/g" "$ROOT/packaging/README.txt" | sed 's/$/\r/' > "$G/README.txt"
mkdir -p "$G/licenses"
cp "$ROOT/external/foundry/third_party/imgui/LICENSE.txt" "$G/licenses/Dear-ImGui-LICENSE.txt"
cp "$ROOT/external/yyjson/LICENSE" "$G/licenses/yyjson-LICENSE.txt"
cp "$ROOT/external/foundry/licenses/DejaVu-LICENSE.txt" "$G/licenses/DejaVu-LICENSE.txt"
printf '%s\r\n' "stb_image, stb_image_write (Sean Barrett): public domain / MIT." \
  "sinfl (Micha Mettke): public domain / MIT." > "$G/licenses/stb-and-sinfl.txt"
cp "$ROOT/packaging/polybrick.ico" "$WORK/stage/polybrick.ico"

# Fixed timestamps, so the same build gives the same zip.
find "$WORK/stage" -exec touch -h -d "2026-01-01 00:00:00 UTC" {} +

ZIP="PolyBrick-$VERSION-windows.zip"
SETUP="PolyBrick-$VERSION-setup.exe"
RUN="PolyBrick-$VERSION-linux.run"
rm -f "$OUT/$ZIP" "$OUT/$SETUP" "$OUT/$RUN"

# ---- Zip ----
(cd "$WORK/stage" && find PolyBrick -print | LC_ALL=C sort | zip -q -X -9 "$OUT/$ZIP" -@)

# ---- Windows installer ----
makensis -V2 -DVERSION="$VERSION" -DSTAGE="$WORK/stage" -DOUTFILE="$OUT/$SETUP" "$ROOT/packaging/windows/installer.nsi"

# ---- Linux installer ----
L="$WORK/linux"
mkdir -p "$L"
cp -r "$G" "$L/PolyBrick"
cp "$ROOT/packaging/linux/polybrick" "$ROOT/packaging/linux/install.sh" "$ROOT/packaging/linux/polybrick.desktop" "$L/"
cp "$ROOT/packaging/polybrick.png" "$L/polybrick.png"
chmod +x "$L/polybrick" "$L/install.sh"
makeself --quiet --sha256 --tar-quietly "$L" "$OUT/$RUN" "PolyBrick $VERSION installer" ./install.sh

# ---- Checksums ----
(cd "$OUT" && for f in "$ZIP" "$SETUP" "$RUN"; do sha256sum "$f" > "$f.sha256"; done && sha256sum "$ZIP" "$SETUP" "$RUN" > SHA256SUMS.txt)
rm -rf "$WORK"
ls -l "$OUT"
