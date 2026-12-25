# Solstice

One project for both ends of the Moonlight + Sunshine setup, made for the Steam Deck.

There are two parts:

- **The app** (`app/`) — one application, both ends of the setup. On a Windows PC it installs, runs and supervises the streaming host; on the Deck it lists the games your PC offers and starts a session when you pick one. This is what replaces the plugin's client side.
- **The plugin** (the repository root) — the original Decky Loader plugin. Its host side still runs Sunshine on the Deck and streams it to other devices; its client side is superseded by the app.

Solstice still does not reimplement the streaming: the app drives the official Moonlight engine and starts the session itself, so Moonlight's own UI is never in front of you, and it installs and drives the official Sunshine engine on the PC so a desktop never needs a second download.

## The Deck app

Install the AppImage from the [latest release](https://github.com/PossiblyPengu/Solstice/releases), then add it to Steam as a non-Steam game and launch it from Game Mode (that is what gives it the Deck's fullscreen session and the controller). Every push to main publishes a new release, and **App updates** in Settings checks the newest one, downloads it and restarts into it.

- **Add PC** — the address of the PC running the stream host, saved with a name of your choosing
- **Games** — the PC's app list, kept between launches; **Refresh** asks the PC again. Games are ordered with the most recently streamed first, and a small **Recently played** row sits above the grid from the app's own record of when each game was last streamed, so it needs nothing from the PC
- **Pin games** — with a game selected, **Pin** in the stream bar saves it per PC: pinned games appear in a **Pinned** row above Recently played, sort before the rest of the grid and carry a small pin marker on their tile; **Unpin** returns the game to the recent-first order, and removing a PC removes its pins
- **Stream** — starts a session with the chosen preset and steps the app window back; picking the same game twice streams it
- **Handheld / Docked / Custom / Automatic** — two presets sized for the Deck and a TV (`1280x800` at 60 FPS and `1080p`), plus a **Custom** preset with your own resolution, FPS, bitrate, video codec and HDR, passed to the engine as `--resolution`, `--fps`, `--bitrate`, `--video-codec` and `--hdr`
- **Per-game preset** — each game keeps its own stream quality choice (Automatic, Handheld, Docked or Custom), shown on its tile and changed with the tile's preset button; starting that game uses its choice instead of the global preset, and games left on Automatic keep following the global preset and dock switching
- **Search and details** — a search field above the Games grid narrows the tiles to games whose names match (case-insensitive), while the Pinned and Recently played rows stay put; **Clear** brings every game back. Each tile's **Details** action opens a full screen for that game: its name and art placeholder, the stream quality it will use (with Handheld/Docked/Custom/Automatic choices), its input choices (gamepad, swap buttons, system keys, absolute mouse, with **Edit** and **Reset**), its launch command override (sent to the streaming engine in place of the game's name, with **Edit** and **Reset**), when it was last streamed, whether it is pinned, and **Stream**, **Pin/Unpin** and **Add to Steam** actions, with a Back button to the library
- **Input** — Settings → Input saves per PC how its controls are sent: gamepad type (`--gamepad`), swap A/B and X/Y (`--swap-gamepad-buttons`), capture system keys (`--capture-system-keys`) and absolute mouse (`--absolute-mouse`), passed on every stream so a controller that behaves wrongly in a game can be fixed without opening the engine's own UI. Each game can also keep its own choices of these, chosen from the game tile's **Input** button and saved per PC and game; starting that game passes its own choices on every stream, while games without their own keep using the PC's Input settings
- **Add to Steam** — every game tile's **Add to Steam** writes a Steam library shortcut named `Solstice: <game>` that launches the app straight into that PC and game; adding the same game again updates its existing shortcut instead of making a second tile, and removing a PC removes the shortcuts that pointed at it
- **Download engine** — when no engine is found, Settings offers **Download engine**: it fetches the official Moonlight build for this platform (the x86_64 AppImage on Linux, the x64 portable ZIP on Windows) into the app's data folder, checks that `--version` runs, and uses that engine for sessions; the bundled binary, PATH lookup and Flatpak stay as fallbacks, and a failed download can be tried again
- **Backup and restore** — Settings → **Save backup** writes your PCs, quality presets, each game's preset, input choices and launch command, pins and recent games to a JSON file chosen with the system file dialog; **Load backup** reads one back on another Deck and replaces those settings, refusing any file that is not a valid Solstice backup without changing anything
- **Diagnostics** — Settings → **Open diagnostics** shows the streaming engine in use (its label, path and version), the saved PC and whether it answers, and the last errors the app kept this session (each with its time and source), with a **Copy report** button that copies the whole screen as text to share when a stream will not start or looks wrong
- **App updates** — Settings → **App updates** (and the same section at the bottom of the Windows host screen) shows the installed version, checks the newest release, downloads it with progress and restarts into it; the check also runs quietly when the app opens. Releases come from the `App` workflow, which publishes one on every push to main with the update files (`latest.yml` and `latest-linux.yml`) attached, so the Linux build updates as an AppImage and the Windows build through its installer
- **End stream**, or just quit the game: the app comes back when the engine exits

The app finds the engine in this order: `SOLSTICE_ENGINE_BIN`, the engine Solstice downloaded into its data folder, a `bin/moonlight` shipped next to the app, `moonlight` on `PATH`, then the Moonlight Flatpak. Pairing a new PC still happens once in the engine's own window.

## The Windows host

The same app is both ends of the setup: on a Windows PC it starts as the host, on the Deck it starts as the client, and the chip in the top bar switches between them.

Installing the Windows installer from the [latest release](https://github.com/PossiblyPengu/Solstice/releases) gives one app that:

- **Brings the engine with it** — the host engine ships inside the installer, is copied to `%LOCALAPPDATA%\Solstice\engine` and updated whenever Solstice ships a newer one, so there is no second download and no separate Sunshine install
- **Creates the Web UI account** on first install, with the engine's own `--creds`, and shows it in the window (use it once to pair a Deck)
- **Opens the ports** on the private network profile for the Deck: TCP 47984, 47989, 48010 and UDP 47998–48000, 48010 (`Allow through firewall` asks Windows once)
- **Starts with Windows** and brings the host up, so a Deck finds the PC without anyone opening a window
- **The overview page** is what the window opens on: a header saying this PC is a host (engine version, local address) with the host controls in it, then a hero banner — Streaming now / Waiting for a Deck / Host stopped — over four fact cards: **Stream** (running or idle), **Devices** (how many paired, how many trusted), **Games** (how many on offer) and **Web UI** (ready, with its address). Below sit the same sections as before, pairing, devices, account, games on offer and start with Windows, in the same order
- **Shows what the PC is doing**: whether a stream is running (read from the engine's own `CLIENT CONNECTED` / `CLIENT DISCONNECTED` lines), which Decks are paired, the games on offer from its app list, and the Web UI address
- **Unpairs a Deck** — each device in the paired list has an **Unpair** button that removes it through the engine's own `/api/clients/unpair` with the Web UI account Solstice created; the device disappears from the list and can pair with the PC again
- **Lives in the tray** while it hosts, with start/stop and the Web UI one click away

## Waking the PC

A PC that is asleep answers nothing, so the Deck can wake it:

- **Status** — the library shows whether the saved PC answers, checked with a short timeout, with a **Refresh** button
- **MAC address** — saved per PC in Settings (Network adapter → Physical address, or `getmac` on Windows)
- **Wake PC** — sends a wake-on-LAN magic packet to the broadcast address and the PC's own subnet, then waits up to 90 seconds for it to answer
- **Stream on a sleeping PC** — pressing Stream while the PC is off offers to wake it first and starts the game as soon as it answers, or says plainly that it did not come up (which usually means Wake-on-LAN is off in the BIOS or on the adapter)

## While a stream is running

The stream covers the screen, so its controls come to it:

- **Overlay** — `Ctrl+Shift+S` opens a small card over the stream with **End stream**, **Quit game on PC** and the preset buttons. The hotkey is registered when the app starts as the client; if the compositor refuses it, the same controls are in the app window whenever it is brought back
- **End stream** — ends the stream on the Deck and returns to the game list; the game on the PC keeps running
- **Quit game on PC** — asks the PC's engine to close the running game (`moonlight quit <host>`, using the pairing it already has) and then ends the stream
- **Quit confirmation** — ending a stream or quitting the game on the PC from the overlay or the app's stream bar asks a short confirmation first, since the game may not have saved; the confirmation can be turned off under Settings → Session
- **Switch preset** — changing between Handheld and Docked reconnects the stream with the new flags while the PC keeps the game running, so it comes back into the same game instead of starting it over
- **Stats** — in the session overlay opens the stats card in the top-left corner of the stream: the engine's reported FPS, Mbps and latency (refreshed about once a second), with codec and packet loss on the quiet line, and a ✕ that closes it back to the stream. With **Stats card on every stream** on in Settings, streams start with the engine's `--performance-overlay` flag and the card opens by itself
- **Docking** — a Deck that is docked streams at Docked and a handheld one at Handheld; undocking goes back to the preset that was in use before, and neither needs a click. This follows the global presets and only the games without a preset of their own: with **Automatic** the engine's own settings apply

## Pairing

Both ends pair each other, with no engine window and no browser tab:

1. On the Deck, **Pair** (in Settings, or from an empty library) — the app chooses a four-digit PIN and shows it.
2. On the PC, the request appears under **Pairing requests** with the Deck's name and address. Enter that PIN and press **Approve**, with **Trust** ticked to remember the device.
3. Both apps say the pairing worked; the Deck then loads the PC's games by itself.

A trusted device is approved without the question next time, matched by the address it paired from, and can be forgotten again under **Trusted devices**. Decks paired through Moonlight before this stay paired: pairing lives in the engines' own files, and Solstice only adds to it.

## The plugin

### Host (Deck → other devices)

Carried over from [Decky Sunshine](https://github.com/s0t7x/decky-sunshine):

- Installs, starts, stops, restarts and updates Sunshine from Game Mode
- Shows credentials and pending pairing requests, and pairs a client with its PIN
- Crash watchdog and the "fix image when docked" gamescope composition toggle
- Web UI address and QR code for another device

### Client (PC → Deck)

- Installs Moonlight from Flathub if it is missing
- Saves your PC's address and an app name (for example `Desktop`)
- **Stream quality** — *Handheld* (1280x800, 60 FPS, tuned for the Deck), *Docked* (1080p for a TV) or *Automatic* presets for resolution, FPS, bitrate, video codec and HDR, passed to Moonlight's CLI when the stream starts
- **Find apps on PC** — asks Moonlight for its app list and lets you pick one
- **Stream** — launches Moonlight through Steam so the stream runs in Game Mode like a game in the library (`Solstice Stream`)
- **Open Moonlight** — opens Moonlight's own UI for pairing and browsing (`Solstice Moonlight`)
- **Show PC Web UI** — address and QR code for your PC's Sunshine Web UI (PIN page, pairing controls)
- **Pause local host while streaming from my PC** — stops Sunshine on this Deck while Moonlight streams and starts it again when the stream ends, so the two ends never capture each other

## Requirements

- [Decky Loader](https://decky.xyz)
- A Steam Deck on SteamOS (Game Mode)
- Do not run Decky Sunshine alongside Solstice: both manage the same Sunshine installation (uninstall it first, or keep only one enabled)
- For the client side: Moonlight (`com.moonlight_stream.Moonlight`) is installed by the plugin from Flathub; pair once in Moonlight before streaming
- For the host side: the plugin manages Sunshine itself (as Decky Sunshine does)

## Install

Open the latest **Build** workflow run on GitHub, download the `solstice-plugin` artifact (the downloaded ZIP is the plugin package itself), copy it to the Deck, then in Decky Loader open the settings cog → Developer → **Install Plugin from ZIP File** (enable Developer mode under General first). Alternatively enter the artifact URL under **Install Plugin from URL**.

After deploying, open the Quick Access Menu → Decky → **Solstice**.

## Pairing a PC for the client side

1. Make sure Sunshine is running on your PC.
2. In Solstice → Client → **Open Moonlight (pair / browse)** and select your PC (or add it by address).
3. Moonlight shows a PIN. Enter it in your PC's Sunshine Web UI under PIN — **Show PC Web UI & pairing help** in Solstice gives you the URL and a QR code.
4. Back in Solstice, enter the PC address and app name (or use **Find apps on PC**) and press **Stream**.

## How the client streams in Game Mode

A Decky plugin cannot simply spawn a fullscreen game and have Gamescope show it reliably. Solstice adds two non-Steam shortcuts to your Steam library the first time they are needed:

- **Solstice Stream** runs `/bin/bash` on `bin/stream.sh`, which reads the host and app saved by the plugin (`~/.config/solstice/host` and `~/.config/solstice/app`), plus the stream quality flags of the chosen preset (`~/.config/solstice/stream-flags`), and runs:

  ```
  flatpak run com.moonlight_stream.Moonlight --quit-after stream <host> <app> <quality flags>
  ```

- **Solstice Moonlight** runs the same script with `gui`, opening Moonlight's normal UI for pairing.

Press **Stream** in Solstice and Steam launches the shortcut; you can also start it straight from your Steam library. The shortcuts are updated in place if the plugin directory changes.

## Notes and limitations (v0.1)

- Pairing and Moonlight's own UI stay Moonlight's: with **Automatic** selected, Solstice overrides nothing; a quality preset (Handheld or Docked) passes resolution, FPS, bitrate, codec and HDR to that stream only, leaving Moonlight's saved settings untouched.
- The host panel is based on Decky Sunshine, so host features behave as they do there.
- The client shortcut path is fixed at `/bin/bash` plus `bin/stream.sh`; if a launch fails after a manual Steam shortcut edit, launch **Stream** from Solstice again to repair it.
- The stats card reads the engine's own stat block (the same block its performance overlay draws) from the engine's log. Where a build only writes that block as a session ends, the card fills in until then with the preset's FPS and codec and with bitrate and round-trip latency measured at the edge of the connection — the card's snapshot says whether the numbers came from the engine.
- **Add to Steam** writes Steam's `shortcuts.vdf` directly, so Steam has to be closed when it runs: Steam rewrites that file from memory when it exits and would drop shortcuts added while it is open. Restart Steam afterwards to see the shortcut in the library.
- Built for personal use on Steam Deck; the included GitHub Actions workflow checks the Python syntax and builds the plugin ZIP.

## Credits and licence

Solstice is licensed under **GPL-3.0** (see `LICENSE`).

- Host side and much of the panel structure adapted from [Decky Sunshine](https://github.com/s0t7x/decky-sunshine) by s0t7x, BSD-3-Clause — notice retained in `licenses/DeckySunshine-LICENSE.txt`.
- Steam shortcut helpers and the Game Mode launch approach adapted from [MoonDeck](https://github.com/MoonDeckTeam/MoonDeck), GPL-3.0.
- Moonlight is a project of the Moonlight Stream team; Sunshine is a self-hosted game stream host for Moonlight. Solstice is not affiliated with either.
