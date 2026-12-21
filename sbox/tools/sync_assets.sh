#!/usr/bin/env bash
# Copies the game's data (data/: parts, rules, species, features, terrain patches) into the s&box project's Assets,
# where s&box mounts it for the game to read (Code/Game/GameFiles.cs). Run it after changing anything in data/;
# CI fails while the copy differs (git stores the two copies as one, so it costs nothing in the repository).
#   sbox/tools/sync_assets.sh          copy
#   sbox/tools/sync_assets.sh --check  only say whether they differ (exit 1 if so)
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
src="$root/data" dst="$root/sbox/Assets/data"
if [ "${1:-}" = "--check" ]; then
  if diff -r -q "$src" "$dst"; then echo "sbox/Assets/data matches data/"; exit 0; fi
  echo "sbox/Assets/data differs from data/: run sbox/tools/sync_assets.sh" >&2
  exit 1
fi
rm -rf "$dst"
mkdir -p "$dst"
cp -R "$src/." "$dst/"
echo "copied data/ to sbox/Assets/data"
