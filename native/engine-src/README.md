# Moonlight and Sunshine source

Solstice's client and Windows host remain native Qt/C++. The streaming engines
are forks that live in this repository and are compiled into Solstice's own
programs rather than shipped as separate Moonlight and Sunshine apps:

- `moonlight/` — Moonlight v6.2.0 with its submodules. Solstice builds its
  streaming core (the `app/`, `moonlight-common-c/`, `qmdnsengine/` and
  `h264bitstream/` sources, without Moonlight's `main.cpp` or QML interface)
  into the `moonlight-core` library through `native/CMakeLists.txt` and links
  it into `solstice`. The app runs its embedded engine through a mode of the
  same executable (`solstice --solstice-moonlight-engine …`), so streams,
  pairing, game listing and quitting all come from Solstice's code. The
  resources Moonlight's core reads are listed in `native/moonlight.qrc`.
- `sunshine/` — Sunshine v2026.914.233613 with its submodules. Solstice builds
  it with Sunshine's MSYS2 UCRT64 toolchain (`-DSOLSTICE_HOST=ON`) so the
  Sunshine core links with `native/host/hostmain.cpp` into Solstice's host
  engine executable, `solstice-host.exe`. That entry point is Solstice's own:
  it provides the Windows service wrapper and forwards other commands to
  Sunshine's `sunshine_main()`. Its assets, and the Windows installer, are
  staged from that build.

Both trees are Solstice's own copies: no upstream repository is followed, and
changes go straight into these directories. A newer Moonlight or Sunshine is
merged into these trees by hand when Solstice needs something from it, and the
FFmpeg prebuilt binaries Sunshine uses are pinned to the build-deps release
that matches the vendored `third-party/build-deps` snapshot in
`sunshine/cmake/dependencies/ffmpeg.cmake`.

Everything runs under Solstice's own application names so a normal Moonlight or
Sunshine installation on the same device is left alone: the embedded Moonlight
keeps its settings and client certificate in Solstice's own settings store
(`PossiblyPengu/Solstice.conf` on Linux and
`HKCU\Software\PossiblyPengu\Solstice` on Windows, copied once from Moonlight's
store if one is already there), and the host engine uses `Solstice Host` /
`SolsticeHost` for its folders, service, temporary files, NVIDIA profile and
mDNS fallback.

The Linux and Windows app jobs build those pieces directly:

- Linux: `solstice` links Moonlight's core and its system libraries from the
  build job. Nothing extra is staged beside the binary in the AppImage.
- Windows: `solstice.exe` links Moonlight's core and carries its runtime DLLs;
  `solstice-host.exe` (built from the Sunshine tree with
  `native/host/hostmain.cpp`) and Sunshine's `assets/` are copied into the
  installer as Solstice's host engine.
