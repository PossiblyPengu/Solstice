#!/bin/bash
# Launched by Steam through the "Solstice Stream" / "Solstice Moonlight"
# shortcuts in Game Mode. The Solstice plugin writes the host, app and stream
# quality flags into ~/.config/solstice/; this script only reads them, so no
# quoting of user input happens here.
#
# With no host saved (or "gui" as the first argument) Moonlight opens its
# normal UI, which is what pairing and browsing want.

CFG="$HOME/.config/solstice"
MOONLIGHT="com.moonlight_stream.Moonlight"
HOST=""
APP="Desktop"
FLAGS=()

if [ -f "$CFG/host" ]; then
  HOST="$(cat "$CFG/host")"
fi
if [ -f "$CFG/app" ]; then
  APP="$(cat "$CFG/app")"
fi
# One argument per line, written for the chosen quality preset
# (--resolution 1280x800, --fps 60, --bitrate 15000, --video-codec HEVC,
# --hdr). The file is empty in automatic mode, where Moonlight's own stream
# settings apply. -t stops the final newline from becoming an empty argument.
if [ -f "$CFG/stream-flags" ]; then
  mapfile -t FLAGS < "$CFG/stream-flags"
fi

if [ "${1:-}" = "gui" ] || [ -z "$HOST" ]; then
  exec flatpak run "$MOONLIGHT"
fi

exec flatpak run "$MOONLIGHT" --quit-after stream "$HOST" "$APP" "${FLAGS[@]}"
