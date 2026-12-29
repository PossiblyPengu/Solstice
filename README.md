# Solstice

One project for both ends of the Moonlight + Sunshine setup, made for the Steam Deck.

There are two parts:

- **The app** (`native/`) — one native Qt 6/C++ application. On the Steam Deck it is the client that lists the games your PC offers, keeps the saved PCs, presets and game details, starts Moonlight sessions, and runs the stream controls without a browser engine. On a Windows PC the same executable is the host that installs, runs and supervises Sunshine.
- **The plugin** (the repository root) — the original Decky Loader plugin. Its host side still runs Sunshine on the Deck and streams it to other devices; its client side is superseded by the app.

Solstice keeps its own copies of the Moonlight (based on v6.2.0) and Sunshine (based on v2026.914.233613) source trees in `native/engine-src`, updates them itself rather than following upstream releases, and compiles them in the App workflow, then bundles the resulting binaries in the Deck AppImage and Windows installer. The app drives those binaries directly, so Moonlight's own UI is never in front of you. What Moonlight can only do in a window of its own (pairing, closing a game on the PC, fetching the covers) Solstice asks the PC for itself, with Moonlight's own certificate. Sunshine runs on the PC as a Windows service and needs no separate download.

## The Deck app

Install the AppImage from the [latest release](https://github.com/PossiblyPengu/Solstice/releases), then add it to Steam as a non-Steam game and launch it from Game Mode (that is what gives it the Deck's fullscreen session and the controller). Every push to main publishes a new release, and **Updates** in Settings checks the newest one, downloads it and restarts into it.

- **Finds your PC** — with no PC saved the app searches the local network when it opens, and the **PCs** screen searches again: a found PC is added with one press, along with its MAC address so it can be woken later. PCs are found the way Moonlight finds them (the host engine announces itself over mDNS); on a router that blocks that, the app asks each address of the Deck's own subnet instead. A saved PC that turns up under another address is offered with **Use this address**
- **Add by address** — for a PC the search cannot see: its address, saved with a name of your choosing
- **Switch PC from the top bar** — the PC chip opens a small list of every saved PC, each with its own status dot, so another one can be made current with one tap without going into Settings; choosing one switches the library to that PC and checks whether it answers, and the list closes on choosing or tapping outside it
- **Games** — the PC's games with their cover art, kept between launches. Every game appears once, under **Pinned**, **Recently played** (the app's own record, so it needs nothing from the PC) or the rest. The list is asked for again when the app opens and with **Refresh games**; covers come straight from the PC, and a game without one gets a drawn cover
- **Search the library** — a search field above the games narrows them to names that match, ignoring case, while **Pinned** and **Recently played** stay as they are; **Clear** brings every game back and a message says when nothing matches
- **A page for every game** — the list of games has the whole screen, and A opens the game it is on: **Stream** is selected already, so pressing A twice starts it, with its quality, **Pin** and **Add to Steam** next to it. B goes back to the same place in the list. The game's page also has **Input** (this game's own controller and input choices, saved per PC and game) and **Launch command** (sent to the streaming engine instead of the game's name)
- **Plays with a controller** — the left stick or d-pad moves about whatever is in front (pages, sheets, the PC menu and the streaming overlay), repeating while held, and the pointer moves too: a mouse or touch turns the controller's hint bar back off. A opens or chooses, X pins the game, Y changes its quality, L2/R2 go through a long list by first letter, B closes a sheet or goes back (in the list: to its top), and L1/R1 switch screens. It works on the Deck and on Windows, and the controller is only read while Solstice is the window in front. Arrow keys, Enter, Escape, Page Up/Down and Enter in a sheet's field do the same from a keyboard
- **Stream** — starts a session with the chosen preset and steps the app window back once the stream is there; clicking the same game twice streams it. If it does not start, the reason is told in the app instead of in a dialog of the engine's
- **Handheld / Docked / Custom / Automatic** — two presets sized for the Deck and a TV (`1280x800` at 60 FPS and `1080p`), plus a **Custom** preset with your own resolution, FPS, bitrate, video codec and HDR, passed to the engine as `--resolution`, `--fps`, `--bitrate`, `--video-codec` and `--hdr`
- **Per-game preset** — each game keeps its own stream quality choice (Automatic, Handheld, Docked or Custom), shown on its cover and changed with **Quality** in its panel; starting that game uses its choice instead of the global preset, and games left on Automatic keep following the global preset and dock switching
- **Controls** — Settings → Controls saves per PC how its controls are sent: swap A/B and X/Y (`--swap-gamepad-buttons` or `--no-swap-gamepad-buttons`), capture system keys (`--capture-system-keys`) and absolute mouse (`--absolute-mouse` or `--no-absolute-mouse`), passed on every stream. Which controller games see is decided by the host engine, so controller type is set on the PC. Each game can also keep its own choices of these, set from its page and saved per PC and game; games without their own keep using the PC's Controls
- **Test connection** — **Test connection** in the library and in Settings → Controls checks whether the saved PC's control port answers and how many milliseconds a handshake takes, with a plain next step to check the host engine, firewall and address when it does not answer
- **Add to Steam** — **Add to Steam** in a game's panel writes a Steam library shortcut named `Solstice: <game>` that launches the app straight into that PC and game; adding the same game again updates its existing shortcut instead of making a second tile, and removing a PC removes the shortcuts that pointed at it
- **Download engine** — Moonlight ships inside the app on Linux and Windows, so a fresh install streams without a separate Moonlight download. If an older build has no bundled engine and none was found, Settings → While streaming offers to **Download** it: that fetches the official Moonlight build for this platform (the x86_64 AppImage on Linux, the x64 portable ZIP on Windows) into the app's data folder, checks that `--version` runs, and uses that engine for sessions; PATH lookup and Flatpak stay as fallbacks, and a failed download can be tried again
- **Backup and restore** — Settings → **Backup** has **Save backup**, writing your PCs, quality presets, each game's preset, input choices and launch command, pins and recent games to a JSON file chosen with the system file dialog, and **Load backup**, reading one back on another Deck and refusing any file that is not a valid Solstice backup without changing anything
- **Diagnostics** — Settings → **Diagnostics** shows the streaming engine in use (its label, path and version), the saved PC and whether it answers, and the last errors the app kept this session (each with its time and source), with a **Copy report** button that copies the whole screen as text to share when a stream will not start or looks wrong
- **App updates** — Settings → **Updates**, on the Deck and on the PC, shows the installed version, checks the newest release, downloads it with progress and restarts into it; the check also runs quietly when the app opens. Releases come from the `App` workflow, which publishes one on every push to main with the update files (`latest.yml` and `latest-linux.yml`) attached, so the Linux AppImage and the Windows installer both keep updating
- **End stream**, or just quit the game: the app comes back when the engine exits

The app finds the engine in this order: `SOLSTICE_ENGINE_BIN`, the bundled Moonlight inside the package (`usr/share/solstice/moonlight` on Linux, `moonlight\Moonlight.exe` beside the app on Windows), an engine Solstice downloaded into its data folder, `moonlight` on `PATH`, then the Moonlight Flatpak. On Linux it stays out of sight until a stream is on the screen; on Windows, where it keeps its settings elsewhere, pairing a new PC still happens in its own window. Solstice uses the flags Moonlight's CLI documents (`stream`, `--no-quit-after`, `--game-optimization`, `--resolution`, `--fps`, `--bitrate`, `--video-codec`, `--hdr`/`--no-hdr`, `--swap-gamepad-buttons`/`--no-swap-gamepad-buttons`, `--capture-system-keys`, `--absolute-mouse`/`--no-absolute-mouse`) and sets controller type on the Sunshine host, where its `gamepad` setting applies it.

## The Windows host

The same app is both ends of the setup: on a Windows PC it starts as the host, on the Deck it starts as the client, and Settings switches between them. On the Deck the app takes the whole screen; on the PC it is an ordinary window.

Installing the Windows installer from the [latest release](https://github.com/PossiblyPengu/Solstice/releases) gives one app that:

- **Brings both engines with it** — Moonlight ships inside the installer as well as Moonlight for the Deck's client, and Sunshine's host engine is copied to `C:\Program Files\Solstice Host` and offered as an update whenever Solstice ships a newer one, so there is no second download and no separate Moonlight or Sunshine install
- **Runs the engine as administrator** — always, as a Windows service (`SolsticeHost`), which is how its makers run it: that lets it keep a stream smooth while a game takes all of the graphics card. Solstice itself and the games it starts keep ordinary rights. Windows asks for permission once when hosting is set up (in the name of Windows PowerShell) and again for a newer engine. Quitting Solstice stops the service, and uninstalling Solstice removes it. Because the engine has these rights, its files can only be changed by an administrator: Solstice changes games and settings through the engine's own API
- **Creates the Web UI account** when hosting is set up, with the engine's own `--creds`, and shows it under Settings
- **Opens the ports** on the private network profile for the Deck: TCP 47984, 47989, 48010 and UDP 47998–48000, 48010. This is part of the same setup; if the rules are removed later, the overview offers to open the ports again
- **Starts with Windows** and brings the host up, so a Deck finds the PC without anyone opening a window
- **The overview page** is what the window opens on: a header saying this PC is a host (engine version and local address) with **Start hosting**/**Stop hosting** and **Web UI**, a hero banner showing Streaming now, Waiting for a Deck, Host stopped or Getting ready, and four fact cards — **Stream**, **Devices** (paired and trusted), **Games** on offer and **Web UI** — then pairing requests, what is left to do, and this PC's address, games, devices, **Start with Windows** and the Web UI account
- **Finds the games on the PC**, wherever they came from — **Find games on this PC** reads what Steam, Epic Games, GOG, Ubisoft Connect, the Xbox app, Battle.net, EA, Riot Games, Rockstar Games, Amazon Games and itch.io have installed, and then looks for games without a launcher: in the shortcuts, in what Windows has listed as installed or seen running as a game, and in the folders of every drive in the PC, for up to 25 seconds. It only reads, the registry included. It knows a game by what games are made with and come with (Unity, Unreal, Godot, RPG Maker, a shop's library, a controller), and sorts what it finds: games, picked already; **Maybe games**, where it isn't sure; and what is there for RetroArch, Dolphin, PCSX2, DuckStation, RPCS3, ScummVM and other emulators. What is missing can be shown to it: **Choose a folder…** looks there from then on, **Add a program…** offers anything that starts. **Offer** puts the picked ones in the engine's app list, each with its cover, and started through its own launcher if it has one. A Deck shows them the next time it opens or refreshes, and nothing has to be restarted. The list cannot be changed during a stream, because the engine would end it. A game added this way can be taken off again with the ✕ on its cover, which never touches the game itself. Apps set up in the Web UI are kept as they are
- **Finds the covers** — a game that is added gets its cover by itself: the one Steam keeps, or the one in [GameDB](https://github.com/LizardByte/GameDB), the copy of IGDB that Sunshine's own cover finder searches. Pick any game under **Games** to search for another cover by name, choose a PNG or JPEG file, or remove it; **Find covers** looks up every game that has none. The search itself happens on the PC: what goes out are requests for the part of the list with the name's first two letters, for the entries that match, and for their pictures
- **Quits games for real** — a game started through its launcher is not the engine's own process, so the engine alone cannot close it. Games added by **Find games** carry a command for that: when a Deck quits one, what runs from the game's own folder is asked to close, and ended if it has not after eight seconds
- **Match the Deck's screen** — with this on in Settings, the PC's screen takes the stream's resolution, frame rate and HDR while streaming and goes back afterwards, so a game fills the Deck's 16:10 screen instead of being scaled with bars. Off until you turn it on; a resolution the PC's screen does not have is left alone
- **Controllers** — games on Windows only see the Deck's buttons through a driver. The overview says when none is installed and links to [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest), which is free, no longer developed and supported by the engine for Xbox 360 and DualShock 4 controllers. With the engine makers' own paid driver installed, Settings offers the other types too
- **Shows what the PC is doing**: whether a stream is running (read from the engine's own `CLIENT CONNECTED` / `CLIENT DISCONNECTED` lines), which Decks are paired, and the games on offer
- **Unpairs a Deck** — each device in the paired list has an **Unpair** button that removes it through the engine's own `/api/clients/unpair` with the Web UI account Solstice created; the device disappears from the list and can pair with the PC again
- **Lives in the tray** while it hosts, with start/stop and the Web UI one click away

## Waking the PC

A PC that is asleep answers nothing, so the Deck can wake it:

- **Status** — the library shows whether the saved PC answers, checked with a short timeout, with **Check again** when it does not
- **MAC address** — saved per PC, filled in by itself for a PC the search found (Network adapter → Physical address, or `getmac` on Windows)
- **Wake PC** — sends a wake-on-LAN magic packet to the broadcast address and the PC's own subnet, then waits up to 90 seconds for it to answer
- **Stream on a sleeping PC** — pressing Stream while the PC is off offers to wake it first and starts the game as soon as it answers, or says plainly that it did not come up (which usually means Wake-on-LAN is off in the BIOS or on the adapter)

## While a stream is running

The stream covers the screen, so its controls come to it:

- **Overlay** — `Ctrl+Shift+S` opens a small card over the stream with **End stream**, **Quit game on PC** and the preset buttons. The hotkey is registered when the app starts as the client; if the compositor refuses it, the same controls are in the app window whenever it is brought back
- **End stream** — ends the stream on the Deck and returns to the game's page; the game on the PC stays open. Its page then says **Still open** and has **Resume** and **Quit game on PC**, the list says so at its top, and streaming another game asks before closing it. `Start + Select + L1 + R1` ends a stream from the controller
- **Quit game on PC** — asks the PC's engine to close the running game, using the pairing it already has, and then ends the stream
- **Quit confirmation** — ending a stream or quitting the game on the PC from the overlay or the app's game page asks a short confirmation first, since the game may not have saved; the confirmation can be turned off under Settings → While streaming
- **Reconnect** — if the engine ends with an error while the game is still open on the PC, Solstice tries the same game, preset and input choices again up to twice, with a quiet **Reconnecting** line, and returns to the game's page when it works; if it still cannot connect, the page and the list say why and leave a **Reconnect** button. Ending the stream by hand never triggers it
- **Switch preset** — changing between Handheld and Docked reconnects the stream with the new flags while the PC keeps the game running, so it comes back into the same game instead of starting it over
- **Stats** — `Select + L1 + R1 + X` shows the engine's own overlay: real frame rates, delays and lost frames. Solstice's small card, opened from the session overlay, shows the bitrate and round-trip time measured on the Deck. With **Show stats on every stream** on in Settings, both are there from the start (`--performance-overlay`)
- **Docking** — a Deck that is docked streams at Docked and a handheld one at Handheld; undocking goes back to the preset that was in use before, and neither needs a click. This follows the global presets and only the games without a preset of their own: with **Automatic** the engine's own settings apply

## Pairing

Both ends pair each other, with no engine window and no browser tab:

1. On the Deck, **Pair** (on the PCs screen, or from an empty library) — the app chooses a four-digit PIN and shows it.
2. On the PC, the request appears on the overview with the Deck's name and address. Type that PIN and press **Approve**, with **Pair without asking next time** on to remember the device.
3. Both apps say the pairing worked; the Deck then loads the PC's games by itself.

A trusted device is approved without the question next time, matched by the address it paired from, and can be made to ask again under **Devices**. A Deck the PC still knows is let in without a PIN. Decks paired through Moonlight before this stay paired: pairing lives in the engines' own files, and Solstice only adds to it.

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
  flatpak run com.moonlight_stream.Moonlight stream --no-quit-after --game-optimization <host> <app> <quality flags>
  ```

- **Solstice Moonlight** runs the same script with `gui`, opening Moonlight's normal UI for pairing.

Press **Stream** in Solstice and Steam launches the shortcut; you can also start it straight from your Steam library. The shortcuts are updated in place if the plugin directory changes.

## Notes and limitations (v0.1)

- Pairing and Moonlight's own UI stay Moonlight's: with **Automatic** selected, Solstice overrides nothing; a quality preset (Handheld or Docked) passes resolution, FPS, bitrate, codec and HDR to that stream only, leaving Moonlight's saved settings untouched.
- The host panel is based on Decky Sunshine, so host features behave as they do there.
- The client shortcut path is fixed at `/bin/bash` plus `bin/stream.sh`; if a launch fails after a manual Steam shortcut edit, launch **Stream** from Solstice again to repair it.
- The engine draws its numbers but writes them to its log only as a stream ends, so the stats card shows what can be measured outside it, and no frame rate, rather than a number from the preset. Showing the engine's live numbers in the card would need a changed Moonlight build.
- **Add to Steam** writes Steam's `shortcuts.vdf` directly, so Steam has to be closed when it runs: Steam rewrites that file from memory when it exits and would drop shortcuts added while it is open. Restart Steam afterwards to see the shortcut in the library.
- Built for personal use on Steam Deck; the included GitHub Actions workflow checks the Python syntax and builds the plugin ZIP.

## Credits and licence

Solstice is licensed under **GPL-3.0** (see `LICENSE`).

- Host side and much of the panel structure adapted from [Decky Sunshine](https://github.com/s0t7x/decky-sunshine) by s0t7x, BSD-3-Clause — notice retained in `licenses/DeckySunshine-LICENSE.txt`.
- Steam shortcut helpers and the Game Mode launch approach adapted from [MoonDeck](https://github.com/MoonDeckTeam/MoonDeck), GPL-3.0.
- The app's type is [Outfit](https://github.com/Outfitio/Outfit-Fonts) and [Figtree](https://github.com/erikdkennedy/figtree), under the SIL Open Font License (`native/resources/fonts/LICENSE.txt`).
- Moonlight is a project of the Moonlight Stream team; Sunshine is a self-hosted game stream host for Moonlight. Solstice is not affiliated with either.
