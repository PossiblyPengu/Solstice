#!/usr/bin/env bash
# Draws the app icon files from Solstice's SVG artwork:
#
#   assets/solstice.svg        the mark
#   assets/solstice-small.svg  the bold ring used for 32 pixels and less
#
#   native/resources/solstice.ico  Windows: the program, its installer, shortcuts and tray
#   native/resources/solstice.png  Linux: the AppImage, and the window

set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
out="$root/native/resources"
mark="$root/assets/solstice.svg"
small="$root/assets/solstice-small.svg"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

sizes=(16 20 24 32 40 48 64 128 256)
files=()
for size in "${sizes[@]}"; do
  source="$mark"
  if [ "$size" -le 32 ]; then
    source="$small"
  fi
  rsvg-convert -w "$size" -h "$size" -o "$tmp/icon-$size.png" "$source"
  files+=("$tmp/icon-$size.png")
done

convert "${files[@]}" "$out/solstice.ico"
rsvg-convert -w 512 -h 512 -o "$out/solstice.png" "$mark"
