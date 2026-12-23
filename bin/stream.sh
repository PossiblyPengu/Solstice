#!/bin/bash
# Launched by Steam through the "Solstice Stream" / "Solstice Moonlight"
# shortcuts in Game Mode. The Solstice plugin writes the host and app names
# into ~/.config/solstice/; this script only reads them, so no quoting of
# user input happens here.
#
# With no host saved (or "gui" as the first argument) Moonlight opens its
# normal UI, which is what pairing and browsing want.

CFG="$HOME/.config/solstice"
MOONLIGHT="com.moonlight_stream.Moonlight"
HOST=""
APP="Desktop"

if [ -f "$CFG/host" ]; then
  HOST="$(cat "$CFG/host")"
fi
if [ -f "$CFG/app" ]; then
  APP="$(cat "$CFG/app")"
fi

if [ "${1:-}" = "gui" ] || [ -z "$HOST" ]; then
  exec flatpak run "$MOONLIGHT"
fi

exec flatpak run "$MOONLIGHT" --quit-after stream "$HOST" "$APP"
