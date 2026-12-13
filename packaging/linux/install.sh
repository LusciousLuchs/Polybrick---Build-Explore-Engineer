#!/usr/bin/env bash
# PolyBrick installer for Linux (run by the self-extracting PolyBrick-<version>-linux.run). Installs for the current
# user only: the game into ~/.local/share/polybrick/game, the launcher as ~/.local/bin/polybrick, and an app menu
# entry. Nothing needs root.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
DATA="${XDG_DATA_HOME:-$HOME/.local/share}/polybrick"
BIN="$HOME/.local/bin"
APPS="$HOME/.local/share/applications"
ICONS="$HOME/.local/share/icons/hicolor/256x256/apps"

echo "Installing PolyBrick $(cat "$HERE/PolyBrick/VERSION")..."
mkdir -p "$DATA" "$BIN" "$APPS" "$ICONS"
rm -rf "$DATA/game.new"
cp -r "$HERE/PolyBrick" "$DATA/game.new"
rm -rf "$DATA/game"
mv "$DATA/game.new" "$DATA/game"
install -m 755 "$HERE/polybrick" "$BIN/polybrick"
install -m 644 "$HERE/polybrick.png" "$ICONS/polybrick.png"
sed "s|@BIN@|$BIN|g" "$HERE/polybrick.desktop" > "$APPS/polybrick.desktop"
chmod 644 "$APPS/polybrick.desktop"
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$APPS" >/dev/null 2>&1 || true

echo
echo "PolyBrick is installed. Start it from your app menu, or run: polybrick"
case ":$PATH:" in *":$BIN:"*) ;; *) echo "(Add $BIN to your PATH to run 'polybrick' from a terminal.)";; esac
missing=""
command -v wine >/dev/null 2>&1 || missing="$missing wine"
command -v curl >/dev/null 2>&1 || missing="$missing curl"
command -v unzip >/dev/null 2>&1 || missing="$missing unzip"
if [ -n "$missing" ]; then
  echo
  echo "Also install:$missing"
  echo "  Debian/Ubuntu: sudo apt install$missing"
  echo "  Fedora:        sudo dnf install$missing"
  echo "  Arch:          sudo pacman -S$missing"
  echo "Wine runs the game; curl and unzip let the launcher install updates."
fi
