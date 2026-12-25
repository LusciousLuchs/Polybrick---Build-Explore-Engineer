#!/usr/bin/env bash
# Copies the game's data and the models the s&box side draws into the s&box project's Assets, where s&box mounts
# them for the game to read (Code/Game/GameFiles.cs): data/ (parts, rules, species, features, terrain patches) and
# the trees, rocks, plants and workstations of art/nature at their three levels of detail. Run it after changing any
# of them; CI fails while a copy differs (git stores the two copies as one, so it costs nothing in the repository).
#   sbox/tools/sync_assets.sh          copy
#   sbox/tools/sync_assets.sh --check  only say whether they differ (exit 1 if so)
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
dirs="data art/nature/models art/nature/models_far art/nature/models_lod2"
if [ "${1:-}" = "--check" ]; then
  bad=0
  for d in $dirs; do
    if ! diff -r -q "$root/$d" "$root/sbox/Assets/$d"; then bad=1; fi
  done
  if [ $bad -eq 0 ]; then echo "sbox/Assets matches: $dirs"; exit 0; fi
  echo "sbox/Assets differs from the game's files: run sbox/tools/sync_assets.sh" >&2
  exit 1
fi
for d in $dirs; do
  rm -rf "$root/sbox/Assets/$d"
  mkdir -p "$root/sbox/Assets/$d"
  cp -R "$root/$d/." "$root/sbox/Assets/$d/"
done
echo "copied $dirs to sbox/Assets"
