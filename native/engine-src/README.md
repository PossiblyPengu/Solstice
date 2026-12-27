# Moonlight and Sunshine source

Solstice's client and Windows host remain native Qt/C++. Both streaming engines
are forked into this repository and built from these source trees in the App
workflow:

- `moonlight/` — Moonlight v6.2.0 with its submodules, built for Linux
  (`moonlight-linux` produces the client AppImage with Moonlight's own Linux
  toolchain) and for Windows (`moonlight-windows` produces the portable client).
- `sunshine/` — Sunshine v2026.914.233613 with its submodules, built with
  Sunshine's MSYS2 UCRT64 toolchain as the Windows host (`sunshine-windows`).

Both trees are Solstice's own copies: no upstream repository is followed, and
changes go straight into these directories.

The Linux and Windows app jobs download those build artifacts and stage only
the runtime files beside the Solstice executable:

- Linux: `app/bin/moonlight` (the built Moonlight AppImage), copied into the
  Solstice AppImage at `usr/share/solstice/moonlight`.
- Windows: `app/bin/Moonlight.exe` with its deployed runtime files, and
  `app/host-engine/sunshine.exe` with Sunshine's `assets/`, `tools/` and scripts,
  copied into the installer.

The official `app/scripts/fetch-engines.js` downloader remains for the legacy
Electron test suite and as a local reference.
