# Moonlight and Sunshine source builds

Solstice's client and Windows host remain native Qt/C++. The upstream streaming
engines are built from their pinned upstream source trees in the App workflow:

- `moonlight-linux` checks out Moonlight v6.2.0 with its submodules and builds
  the client AppImage with Moonlight's own Linux toolchain.
- `moonlight-windows` checks out Moonlight v6.2.0 with its submodules and builds
  the portable Windows client.
- `sunshine-windows` checks out Sunshine v2026.914.233613 with its submodules
  and builds the Windows host with Sunshine's MSYS2 UCRT64 toolchain.

The Linux and Windows app jobs download those build artifacts and stage only
the runtime files beside the Solstice executable:

- Linux: `app/bin/moonlight` (the built Moonlight AppImage), copied into the
  Solstice AppImage at `usr/share/solstice/moonlight`.
- Windows: `app/bin/Moonlight.exe` with its deployed runtime files, and
  `app/host-engine/sunshine.exe` with Sunshine's `assets/`, `tools/` and scripts,
  copied into the installer.

The upstream source trees are checked out freshly in CI and are not committed.
The official `app/scripts/fetch-engines.js` downloader remains for the legacy
Electron test suite and as a local reference.
