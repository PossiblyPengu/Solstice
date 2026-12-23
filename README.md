# Solstice

One Decky Loader plugin for both ends of the Moonlight + Sunshine setup, made for the Steam Deck.

- **Host** — run Sunshine on the Steam Deck and stream it to Moonlight on another device.
- **Client** — stream from Sunshine on your PC to Moonlight on the Steam Deck.

Solstice is a personal fork that combines the two halves of the setup behind one panel. It does not replace Moonlight or Sunshine: the host side drives the official Sunshine Flatpak, and the client side drives the official Moonlight Flatpak.

## What it does

### Host (Deck → other devices)

Carried over from [Decky Sunshine](https://github.com/s0t7x/decky-sunshine):

- Installs, starts, stops, restarts and updates Sunshine from Game Mode
- Shows credentials and pending pairing requests, and pairs a client with its PIN
- Crash watchdog and the "fix image when docked" gamescope composition toggle
- Web UI address and QR code for another device

### Client (PC → Deck)

- Installs Moonlight from Flathub if it is missing
- Saves your PC's address and an app name (for example `Desktop`)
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

- **Solstice Stream** runs `/bin/bash` on `bin/stream.sh`, which reads the host and app saved by the plugin (`~/.config/solstice/host` and `~/.config/solstice/app`) and runs:

  ```
  flatpak run com.moonlight_stream.Moonlight --quit-after stream <host> <app>
  ```

- **Solstice Moonlight** runs the same script with `gui`, opening Moonlight's normal UI for pairing.

Press **Stream** in Solstice and Steam launches the shortcut; you can also start it straight from your Steam library. The shortcuts are updated in place if the plugin directory changes.

## Notes and limitations (v0.1)

- Pairing, Moonlight settings (resolution, bitrate, codec) and HDR stay in Moonlight's own UI; Solstice does not override them.
- The host panel is based on Decky Sunshine, so host features behave as they do there.
- The client shortcut path is fixed at `/bin/bash` plus `bin/stream.sh`; if a launch fails after a manual Steam shortcut edit, launch **Stream** from Solstice again to repair it.
- Built for personal use on Steam Deck; the included GitHub Actions workflow checks the Python syntax and builds the plugin ZIP.

## Credits and licence

Solstice is licensed under **GPL-3.0** (see `LICENSE`).

- Host side and much of the panel structure adapted from [Decky Sunshine](https://github.com/s0t7x/decky-sunshine) by s0t7x, BSD-3-Clause — notice retained in `licenses/DeckySunshine-LICENSE.txt`.
- Steam shortcut helpers and the Game Mode launch approach adapted from [MoonDeck](https://github.com/MoonDeckTeam/MoonDeck), GPL-3.0.
- Moonlight is a project of the Moonlight Stream team; Sunshine is a self-hosted game stream host for Moonlight. Solstice is not affiliated with either.
