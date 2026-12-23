import decky

from pathlib import Path
import asyncio
import os
import shutil
import time

from settings import SettingsManager
from sunshine import SunshineController

class Plugin:
    # Crash watchdog (#112): how often to look whether Sunshine is still there
    # while it should be running, how many restarts to attempt before giving
    # up, and how long a restarted Sunshine has to survive for the next crash
    # to get a fresh set of attempts again. The stable window answers "did the
    # restart actually bring Sunshine back?", not "has this user had trouble
    # today" - two minutes of running is a clear yes, while the crash loop the
    # limit exists for never gets anywhere near it.
    CRASH_WATCH_INTERVAL = 20
    CRASH_RESTART_LIMIT = 3
    CRASH_STABLE_WINDOW = 120

    def __init__(self):
        self.sunshineController = None
        self.settingManager = None
        self._last_is_running = None
        self._last_are_credentials_valid = None
        self._last_version_info = None
        self._crash_watch_task = None
        self._crash_watch_wakeup = None

    async def set_setting(self, key, value):
        return self.settingManager.setSetting(key, value)

    async def get_setting(self, key, default):
        return self.settingManager.getSetting(key, default)

    async def is_sunshine_running(self):
        current_is_running = await self.sunshineController.isSunshineRunning_async()
        if self._last_is_running != current_is_running:
            decky.logger.info(f"Sunshine running state changed: {self._last_is_running if self._last_is_running is not None else 'unknown'} → {current_is_running if current_is_running is not None else 'unknown'}")
            self._last_is_running = current_is_running
        if current_is_running is False:
            self._nudge_crash_watch()
        return current_is_running

    async def are_credentials_valid(self):
        current_are_credentials_valid = await self.sunshineController.areCredentialsValid_async()
        if self._last_are_credentials_valid != current_are_credentials_valid:
            decky.logger.info(f"Credentials valid state changed: {self._last_are_credentials_valid if self._last_are_credentials_valid is not None else 'unknown'} → {current_are_credentials_valid if current_are_credentials_valid is not None else 'unknown'}")
            self._last_are_credentials_valid = current_are_credentials_valid
        return current_are_credentials_valid

    async def start_sunshine(self):
        decky.logger.info("Starting sunshine...")
        res = await self._start_sunshine(record_intent = True)
        decky.logger.info("Sunshine started" if res else "Couldn't start Sunshine")
        return res

    async def restart_sunshine(self):
        """
        Stop and start Sunshine in one backend call. Stopping it from a
        streaming client cuts the very connection the user needs to reach the
        start button again (#97), so the two steps must not be separate
        actions; it is also the one operation that makes a running Sunshine
        pick up config changes the plugin wrote (see get_web_ui_info).
        A failed stop leaves the running instance alone and reports failure.
        """
        decky.logger.info("Restarting sunshine...")
        # The watchdog must not see the intentional gap and restart into it.
        await self._cancel_crash_watch()
        if not await self.sunshineController.stop_async():
            decky.logger.info("Couldn't stop Sunshine for the restart")
            # It is still running and still wanted, so keep watching it.
            self._ensure_crash_watch()
            return False
        res = await self._start_sunshine(record_intent = True)
        decky.logger.info("Sunshine restarted" if res else "Couldn't start Sunshine again after stopping it")
        return res

    async def _start_sunshine(self, record_intent):
        """
        The shared start path of the manual start, the restart and the
        auto-start on load: allow the current LAN origin before Sunshine reads
        its config, track whether the running instance has loaded it, and
        watch a started Sunshine for going away.
        :param record_intent: Whether the outcome becomes the user's run
                              intent (lastRunState). False for starts that
                              only carry out an intent that is already
                              recorded - the auto-start on load and the crash
                              watchdog - so a failed attempt cannot silently
                              turn the auto-start off.
        :return: True if Sunshine is running afterwards, False otherwise
        """
        # Sunshine may have survived a plugin_loader restart; then this is an
        # ensure-only pass and the running instance keeps enforcing the
        # allowances from its own start (see _ensure_csrf_allowed_origin).
        starting = not await self.sunshineController.isSunshineRunning_async()
        added_now = await self._ensure_csrf_allowed_origin()
        res = await self.sunshineController.start_async()
        if starting and res:
            self.settingManager.setSetting("csrfRestartPending", False)
        elif added_now:
            self.settingManager.setSetting("csrfRestartPending", True)
        if record_intent:
            self.settingManager.setSetting("lastRunState", "start" if res else "stop")
        if res:
            self._ensure_crash_watch()
        return res

    async def set_force_composition(self, enabled):
        """
        Persist the "force gamescope composition while streaming" toggle. The
        controller applies it on its next start_async and clears it on
        stop_async; also reconcile immediately if Sunshine is already running.
        The override only takes effect while an external display is connected
        (the controller watches for dock changes). Fixes the docked capture
        glitch where the image is squeezed into part of the screen with the
        right side stretched across the rest.
        """
        self.settingManager.setSetting("forceComposition", enabled)
        self.sunshineController.force_composition = enabled
        if await self.sunshineController.isSunshineRunning_async():
            await self.sunshineController.applyCompositionPreference_async()
        decky.logger.info(f"forceComposition set to {enabled}")
        return enabled

    async def get_force_composition(self):
        return self.settingManager.getSetting("forceComposition", False)

    # ---- Client side: stream from a PC running Sunshine --------------------
    #
    # Solstice does not reimplement Moonlight: it installs the official
    # Moonlight Flatpak and hands it the work. The saved host and app are
    # written as plain files under ~/.config/solstice/ so the fixed
    # bin/stream.sh (launched by a Steam shortcut in Game Mode) can read them
    # without any quoting issues. The script falls back to Moonlight's own UI
    # when no host is set.

    MOONLIGHT_APP_ID = "com.moonlight_stream.Moonlight"

    # Stream quality presets. Moonlight's CLI flags override the stream
    # settings saved in Moonlight's own UI, so the chosen preset is what
    # decides resolution, frame rate, bitrate, codec and HDR for a stream
    # started from Solstice. The "auto" mode sends no flags at all, and so
    # follows Moonlight's own settings exactly.
    STREAM_CODECS = {"auto": "auto", "h264": "H.264", "hevc": "HEVC", "av1": "AV1"}
    STREAM_PRESET_DEFAULTS = {
        # The Deck's own screen, at a bitrate that keeps 60 FPS fluid on Wi-Fi.
        "handheld": {
            "resolution": "1280x800",
            "fps": 60,
            "bitrate": 15000,
            "videoCodec": "HEVC",
            "hdr": False,
        },
        # A 1080p TV, with room for a higher bitrate.
        "docked": {
            "resolution": "1920x1080",
            "fps": 60,
            "bitrate": 30000,
            "videoCodec": "HEVC",
            "hdr": False,
        },
    }

    @staticmethod
    def _client_config_dir() -> Path:
        return Path(decky.DECKY_USER_HOME) / ".config" / "solstice"

    @staticmethod
    def _chown_to_deck(path: Path) -> None:
        """
        The plugin (flagged root) writes into the deck user's home. Without
        this the files are root-owned; readable, but owned by the wrong user
        and awkward to change later as deck.
        """
        try:
            owner = os.stat(decky.DECKY_USER_HOME)
            os.chown(path, owner.st_uid, owner.st_gid)
        except OSError:
            pass

    async def _run_flatpak(self, args, timeout, as_deck=False):
        """
        Run flatpak, returning (returncode, stdout, stderr); returncode is
        None when flatpak could not be run or timed out. Never raises for
        the usual failures, so the panel can just show what went wrong.

        The plugin is flagged root, but Moonlight is a per-user app: its
        pairing and host list live in the deck user's home. `as_deck` runs
        the command as that user (with their home and runtime directory) so
        Moonlight sees the same configuration the Steam shortcut will use.
        """
        process = None
        command = ["flatpak", *args]
        environment = None
        try:
            if as_deck:
                user_home = Path(decky.DECKY_USER_HOME)
                environment = os.environ.copy()
                environment["HOME"] = str(user_home)
                environment["USER"] = decky.DECKY_USER
                environment["LOGNAME"] = decky.DECKY_USER
                environment["XDG_CONFIG_HOME"] = str(user_home / ".config")
                environment["XDG_DATA_HOME"] = str(user_home / ".local" / "share")
                try:
                    owner = os.stat(user_home)
                    runtime_dir = Path("/run/user") / str(owner.st_uid)
                    if runtime_dir.is_dir():
                        environment["XDG_RUNTIME_DIR"] = str(runtime_dir)
                except OSError:
                    pass

                runuser = shutil.which("runuser")
                if runuser:
                    command = [runuser, "-u", decky.DECKY_USER, "--", *command]

            process = await asyncio.create_subprocess_exec(
                *command,
                stdout=asyncio.subprocess.PIPE,
                stderr=asyncio.subprocess.PIPE,
                env=environment,
            )
            stdout, stderr = await asyncio.wait_for(process.communicate(), timeout=timeout)
            return (
                process.returncode,
                stdout.decode(errors="replace"),
                stderr.decode(errors="replace"),
            )
        except asyncio.TimeoutError:
            if process is not None and process.returncode is None:
                process.kill()
                try:
                    await process.wait()
                except Exception:
                    pass
            decky.logger.error(f"flatpak {' '.join(args)} timed out after {timeout}s")
            return None, "", "Timed out"
        except FileNotFoundError:
            decky.logger.error("flatpak was not found")
            return None, "", "flatpak was not found"
        except Exception as e:
            decky.logger.error(f"Could not run flatpak: {e}")
            return None, "", str(e)

    async def is_moonlight_installed(self):
        # Check as the deck user: that knows both the system and user
        # installations, which is what the shortcut will run.
        code, _, _ = await self._run_flatpak(
            ["info", self.MOONLIGHT_APP_ID],
            timeout=15,
            as_deck=True,
        )
        return code == 0

    async def install_moonlight(self):
        decky.logger.info("Installing Moonlight...")
        code, _, stderr = await self._run_flatpak(
            ["install", "-y", "--noninteractive", "flathub", self.MOONLIGHT_APP_ID],
            timeout=900,
        )
        if code != 0:
            decky.logger.error(f"Could not install Moonlight: {stderr[-1000:]}")
        installed = await self.is_moonlight_installed()
        decky.logger.info("Moonlight installed" if installed else "Moonlight is still not installed")
        return installed

    async def list_moonlight_apps(self, hostname):
        """
        Ask Moonlight for the app list of a paired PC (Moonlight's `list`
        command). Returns the names sorted, or None when the PC could not be
        reached, is not paired, or the listing timed out.
        """
        hostname = (hostname or "").strip()
        if not hostname:
            return None
        code, stdout, _ = await self._run_flatpak(
            ["run", self.MOONLIGHT_APP_ID, "list", hostname],
            timeout=20,
            as_deck=True,
        )
        if code != 0:
            if code is not None:
                decky.logger.error(f"Moonlight could not list apps on {hostname} (exit {code})")
            return None
        apps = sorted({
            line.strip()
            for line in stdout.splitlines()
            if line.strip()
        })
        return apps or None

    async def get_client_settings(self):
        return {
            "host": self.settingManager.getSetting("clientHost", ""),
            "app": self.settingManager.getSetting("clientApp", "Desktop"),
            "exclusive": self.settingManager.getSetting("clientExclusive", True),
        }

    async def get_client_script_path(self):
        return str(Path(decky.DECKY_PLUGIN_DIR) / "bin" / "stream.sh")

    async def set_client_settings(self, hostname, app, exclusive=True):
        hostname = (hostname or "").strip()
        app = (app or "").strip() or "Desktop"
        self.settingManager.setSetting("clientHost", hostname)
        self.settingManager.setSetting("clientApp", app)
        self.settingManager.setSetting("clientExclusive", bool(exclusive))
        return await self._save_client_config(hostname, app)

    async def get_stream_presets(self):
        mode = self.settingManager.getSetting("clientPreset", "auto")
        return {
            "mode": mode if mode in self.STREAM_PRESET_DEFAULTS else "auto",
            "presets": self._stored_presets(),
        }

    async def set_stream_presets(self, mode, presets):
        """
        Save the chosen preset and the presets themselves, and rewrite the
        flags bin/stream.sh reads. Returns whether the flags were written.
        """
        mode = mode if mode in self.STREAM_PRESET_DEFAULTS else "auto"
        stored = {
            name: self._normalized_preset(
                presets.get(name) if isinstance(presets, dict) else None, defaults
            )
            for name, defaults in self.STREAM_PRESET_DEFAULTS.items()
        }
        self.settingManager.setSetting("clientPreset", mode)
        self.settingManager.setSetting("clientPresets", stored)
        saved = await self._save_stream_flags(self._stream_flags(stored, mode))
        if saved:
            decky.logger.info(
                f"Saved stream preset '{mode}'"
                + (f" ({stored[mode]['resolution']}, {stored[mode]['fps']} FPS)"
                   if mode in stored else "")
            )
        return saved

    def _stored_presets(self):
        stored = self.settingManager.getSetting("clientPresets", {})
        if not isinstance(stored, dict):
            stored = {}
        return {
            name: self._normalized_preset(stored.get(name), defaults)
            for name, defaults in self.STREAM_PRESET_DEFAULTS.items()
        }

    @classmethod
    def _normalized_preset(cls, values, defaults):
        """
        A preset's settings, keeping the defaults for anything unusable: the
        panel saves on every keystroke, so half-typed values pass through.
        """
        values = values if isinstance(values, dict) else {}

        resolution = str(values.get("resolution", defaults["resolution"])).strip().lower()
        try:
            width, height = (int(part) for part in resolution.split("x"))
        except ValueError:
            resolution = defaults["resolution"]
        else:
            if width <= 0 or height <= 0:
                resolution = defaults["resolution"]

        def number(key):
            try:
                value = int(values.get(key, defaults[key]))
            except (TypeError, ValueError):
                return defaults[key]
            return value if value > 0 else defaults[key]

        codec = cls.STREAM_CODECS.get(
            str(values.get("videoCodec", defaults["videoCodec"])).strip().lower()
        )
        return {
            "resolution": resolution,
            "fps": number("fps"),
            "bitrate": number("bitrate"),
            "videoCodec": codec or defaults["videoCodec"],
            "hdr": bool(values.get("hdr", defaults["hdr"])),
        }

    @staticmethod
    def _stream_flags(presets, mode):
        """
        The Moonlight CLI arguments for a preset. bin/stream.sh reads them
        from ~/.config/solstice/stream-flags, one per line; automatic mode
        writes none, leaving Moonlight's own settings in charge.
        """
        if mode not in presets:
            return []
        preset = presets[mode]
        return [
            "--resolution", preset["resolution"],
            "--fps", str(preset["fps"]),
            "--bitrate", str(preset["bitrate"]),
            "--video-codec", preset["videoCodec"],
            "--hdr" if preset["hdr"] else "--no-hdr",
        ]

    async def _save_stream_flags(self, flags):
        return await self._write_client_file("stream-flags", "".join(f + "\n" for f in flags))

    async def _write_client_file(self, name, content):
        """Write one of the small files bin/stream.sh reads, owned by the deck user."""
        try:
            config_dir = self._client_config_dir()
            config_dir.mkdir(parents=True, exist_ok=True)
            self._chown_to_deck(config_dir)
            path = config_dir / name
            path.write_text(content, encoding="utf-8")
            self._chown_to_deck(path)
            return True
        except OSError as e:
            decky.logger.error(f"Could not write {name} in the client config: {e}")
            return False

    async def _save_client_config(self, hostname, app):
        if not await self._write_client_file("host", hostname + "\n"):
            return False
        if not await self._write_client_file("app", app + "\n"):
            return False
        decky.logger.info(
            f"Saved client config: host {'set' if hostname else 'empty'}, app '{app}'"
        )
        return True

    async def stop_sunshine(self):
        decky.logger.info("Stopping sunshine...")
        # Stopping is an intent, not a crash - end the watchdog before the
        # process goes away so it cannot restart what the user just stopped.
        await self._cancel_crash_watch()
        res = await self.sunshineController.stop_async()
        if res:
            decky.logger.info("Sunshine stopped")
            self.settingManager.setSetting("lastRunState", "stop")
        else:
            decky.logger.info("Couldn't stop Sunshine")
            self.settingManager.setSetting("lastRunState", "start")
        return res

    def _ensure_crash_watch(self):
        """
        Start the crash watchdog for a Sunshine that is running now, unless it
        is already watching. Called from every path that (re)starts Sunshine,
        including from within the watchdog itself - hence the done() check
        rather than an unconditional create_task.
        """
        if self._crash_watch_task is None or self._crash_watch_task.done():
            self._crash_watch_task = asyncio.get_event_loop().create_task(self._watch_for_crash())

    def _nudge_crash_watch(self):
        """
        Tell the watchdog to look now instead of at the end of its interval.
        The open panel polls every 5 s and therefore notices a gone Sunshine
        long before the watchdog's own tick does - without this the panel sits
        at "Stopped" for up to CRASH_WATCH_INTERVAL while the restart that is
        already decided has not happened yet. Ignored while a failed start is
        being backed off (the watchdog does not listen then), so the panel
        cannot poll the retry limit away.
        """
        if (self._crash_watch_task is not None and not self._crash_watch_task.done()
                and self._crash_watch_wakeup is not None):
            self._crash_watch_wakeup.set()

    async def _cancel_crash_watch(self):
        """
        End the watchdog and wait until it is really gone, so a stop that
        follows cannot race a restart the watchdog already started. Never call
        this from inside the watchdog itself - it would await its own task.
        """
        task = self._crash_watch_task
        self._crash_watch_task = None
        if task is not None and not task.done():
            task.cancel()
            try:
                await task
            except asyncio.CancelledError:
                pass
        # Only now: a watchdog that outlives its cancellation by a round still
        # reaches for this event, and an AttributeError there would take the
        # stop that cancelled it down with it.
        self._crash_watch_wakeup = None

    async def _watch_for_crash(self):
        """
        Restart a Sunshine that went away although it should be running (#112).
        There is no toggle for this: lastRunState already records whether the
        user wants Sunshine up, and every intentional stop (stop_sunshine,
        restart_sunshine, update_sunshine) cancels this watcher for the
        duration of the gap it creates. So anything seen here is Sunshine
        dying on its own.

        Restarts are capped: a Sunshine that cannot stay up (a broken
        installation, a missing display) would otherwise be restarted forever,
        each attempt spawning flatpak and re-doing the setuid dance. After
        CRASH_RESTART_LIMIT attempts the watchdog gives up and leaves the
        panel showing "Stopped". Surviving CRASH_STABLE_WINDOW seconds counts
        as recovered, so an unrelated crash hours later gets the full budget
        again.

        Two counters, because they answer different questions: `attempts`
        caps how often we may act inside the stable window, `failures` counts
        only starts that did NOT bring Sunshine up and stretches the wait
        before retrying those. A restart that worked must not slow the next
        check down - the crash after it is a new event, not a retry.
        """
        attempts = 0
        failures = 0
        last_attempt = 0.0
        self._crash_watch_wakeup = asyncio.Event()
        while True:
            self._crash_watch_wakeup.clear()
            if failures:
                await asyncio.sleep(self.CRASH_WATCH_INTERVAL * (2 ** failures))
            else:
                try:
                    await asyncio.wait_for(self._crash_watch_wakeup.wait(), self.CRASH_WATCH_INTERVAL)
                except asyncio.TimeoutError:
                    pass

            # Python 3.11's wait_for returns the result of a wait that finished
            # instead of re-raising the cancellation that arrived with it, so a
            # cancelled watchdog turns up here anyway - and would go on to
            # restart the very Sunshine the stop behind that cancel is taking
            # down. Being retired is therefore a state to check, not only an
            # exception to receive.
            if self._crash_watch_task is not asyncio.current_task():
                return

            # "" is the intent of a fresh install, which _main starts too
            if self.settingManager.getSetting("lastRunState", "") not in ("start", ""):
                return

            if await self.sunshineController.isSunshineRunning_async():
                if attempts and time.monotonic() - last_attempt >= self.CRASH_STABLE_WINDOW:
                    decky.logger.info("Sunshine has been stable since the last restart - resetting the restart count")
                    attempts = 0
                continue

            if attempts >= self.CRASH_RESTART_LIMIT:
                decky.logger.error(
                    f"Sunshine went away again after {attempts} restart attempts - giving up. "
                    "Start it from the plugin panel once the cause is fixed."
                )
                return

            attempts += 1
            last_attempt = time.monotonic()
            decky.logger.warning(f"Sunshine is gone although it should be running - restarting it ({attempts}/{self.CRASH_RESTART_LIMIT})")
            if await self._start_sunshine(record_intent = False):
                failures = 0
                decky.logger.info("Sunshine restarted after it went away")
            else:
                failures += 1
                decky.logger.error("Couldn't restart Sunshine after it went away")

    async def get_pending_pairings(self):
        return await self.sunshineController.getPendingPairings_async()

    async def pair(self, pairing_id, pin, client_name):
        decky.logger.info(f"Trying to pair with PIN {pin} for client {client_name}")
        send = await self.sunshineController.pair_async(pairing_id, pin, client_name)
        decky.logger.info(f"Pairing returned {send}")
        return send

    async def cancel_pairing(self, pairing_id):
        decky.logger.info(f"Cancelling pairing request {pairing_id}")
        return await self.sunshineController.cancelPairing_async(pairing_id)

    async def set_credentials(self, username, password):
        if not username or not password:
            decky.logger.info("Invalid username or password provided for setting credentials")
            return None
        decky.logger.info("Setting credentials...")
        authHeader = self.sunshineController.setCredentials(username, password)
        self.settingManager.setSetting("lastAuthHeader", authHeader)
        decky.logger.info("Credentials set")
        return await self.are_credentials_valid()

    async def get_credentials(self):
        decky.logger.info("Getting credentials...")
        credentials = self.sunshineController.getCredentials()
        if not credentials:
            decky.logger.info("No credentials found")
            return None
        decky.logger.info(f"Credentials found")
        return credentials

    async def get_web_ui_info(self):
        """
        The LAN IP other devices reach the Web UI under (None without a
        network route) and whether changing settings from that address works:
        the current LAN origin must be covered by csrf_allowed_origins in
        sunshine.conf (read live, so entries that were already there - from a
        user or an earlier run - count), and no config change may be pending
        that the running instance has not loaded (csrfRestartPending; Sunshine
        reads its config only at startup). When not ready, the frontend offers
        the one restart that fixes it.
        """
        ip = self.sunshineController.getLanIp()
        editing_ready = False
        if ip is not None:
            origin = f"https://{ip}:{self.sunshineController.WebUiPort}"
            editing_ready = (
                await self.sunshineController.isCsrfOriginAllowed_async(origin)
                and not self.settingManager.getSetting("csrfRestartPending", False)
            )
        return {
            "ip": ip,
            "editing_ready": editing_ready,
        }

    async def _ensure_csrf_allowed_origin(self):
        """
        Keep the Web UI usable (not just viewable) from other devices: have
        the controller allow the current LAN origin in Sunshine's config and
        persist which entry the plugin manages (csrfManagedOrigin), so a later
        run can replace it after an IP change without touching user-added
        entries. Must run before Sunshine starts; it reads the config only
        then.
        :return: Whether the allowance was missing and added just now. The
                 caller must translate that into the csrfRestartPending
                 setting: set it when Sunshine kept running (the instance has
                 not loaded the new entry), clear it once an actual
                 (re)start happened.
        """
        managed_old = self.settingManager.getSetting("csrfManagedOrigin", "")
        managed_new, added_now = await self.sunshineController.ensureCsrfAllowedOrigin_async(managed_old)
        if managed_new != managed_old:
            self.settingManager.setSetting("csrfManagedOrigin", managed_new)
        return added_now

    async def get_sunshine_version_info(self):
        versionInfo = await self.sunshineController.getSunshineVersionInfo_async()
        if versionInfo:
            last_current_version = self._last_version_info["current_version"] or 'unknown' if self._last_version_info else 'unknown'
            last_update_version = self._last_version_info["update_version"] or 'unknown' if self._last_version_info else 'unknown'

            current_current_version = versionInfo["current_version"] or 'unknown'
            current_update_version = versionInfo["update_version"] or 'unknown'
            if last_current_version != current_current_version:
                decky.logger.info(f"Sunshine version info changed: {last_current_version} → {current_current_version}")
            if last_update_version != current_update_version:
                decky.logger.info(f"Sunshine update version info changed: {last_update_version} → {current_update_version}")
            self._last_version_info = versionInfo
        return versionInfo

    async def update_sunshine(self):
        decky.logger.info("Updating Sunshine...")
        # The update flow restarts a running Sunshine and leaves a stopped one
        # to its next start - either way it picks up the origin ensured here.
        # On failure the old instance may keep running without it.
        added_now = await self._ensure_csrf_allowed_origin()
        # The update stops Sunshine on purpose - the watchdog must not restart
        # it into the running installation.
        await self._cancel_crash_watch()
        res = await self.sunshineController.updateSunshine_async()
        if res:
            self.settingManager.setSetting("csrfRestartPending", False)
            decky.logger.info("Sunshine updated successfully")
        else:
            if added_now:
                self.settingManager.setSetting("csrfRestartPending", True)
            decky.logger.info("Couldn't update Sunshine")
        # Only watch what is actually up: after a failed update Sunshine may be
        # stopped, and restarting a half-updated installation helps nobody.
        if await self.sunshineController.isSunshineRunning_async():
            self._ensure_crash_watch()
        return res

    async def _main(self):
        decky.logger.info(f"Solstice version: {decky.DECKY_PLUGIN_VERSION}")
        if self.sunshineController is None:
            self.sunshineController = SunshineController(decky.logger)

        if self.settingManager is None:
            decky.logger.info("Reading settings...")
            # The constructor reads the file itself (and creates it, empty, on a
            # fresh install), so there is no read() to call after it.
            self.settingManager = SettingsManager(name = "solstice", settings_directory=os.environ["DECKY_PLUGIN_SETTINGS_DIR"])
            decky.logger.info(f"Read settings")
            self._log_settings()

        await self.sunshineController.logEnvironment_async()

        if not await self.sunshineController.ensureDependencies_async():
            decky.logger.error("Couldn't ensure dependencies")
            return

        # If an authHeader is set in the controller, this means that
        # Sunshine was just installed with default credentials. Thus,
        # we need to store these credentials for future use.
        authHeader = self.sunshineController.authHeader
        if authHeader:
            self.settingManager.setSetting("lastAuthHeader", authHeader)
            decky.logger.info("Stored newly created credentials")
        else:
            lastAuthHeader = self.settingManager.getSetting("lastAuthHeader", "")
            if not lastAuthHeader:
                decky.logger.error("No lastAuthHeader found in settings")
            else:
                decky.logger.info("Setting auth header from settings")
                self.sunshineController.authHeader = lastAuthHeader

        # Carry the persisted "force composition while streaming" preference into
        # the controller so the auto-start below (and any later start) applies it.
        self.sunshineController.force_composition = self.settingManager.getSetting("forceComposition", False)

        lastRunState = self.settingManager.getSetting("lastRunState", "")
        if lastRunState in ("start", ""):
            decky.logger.info("Starting Sunshine")
            # The intent is already recorded, so a failure here must not
            # rewrite it - see _start_sunshine.
            await self._start_sunshine(record_intent = False)

        decky.logger.info("Solstice loaded")

    async def _unload(self):
        decky.logger.info("Solstice unloaded")

    async def _uninstall(self):
        """
        Called by the loader when the plugin is being uninstalled (after
        _unload). The loader SIGKILLs the plugin process at the latest ~5 s
        after its stop request, and on the Deck the event loop was observed
        to stop mid-uninstall: a coroutine parked at an await was never
        resumed. Hence the body must not contain a single await - without
        suspension points it runs as one uninterruptible block that needs
        nothing but a live process (blocking the loop is fine, the plugin
        is going away) - and the work is ordered by cost: first dispatch
        the detached helper that stops Sunshine and releases the
        composition override (survives this process, ~2 ms), then remove
        the setuid bwrap copies. Deliberately no in-process stop_async: it
        never ran to completion in the field. A running Sunshine keeps its
        already-exec'd binary, so removing the copy while the helper is
        still stopping it is safe.
        """
        decky.logger.info("Uninstalling Solstice...")
        try:
            self.sunshineController.dispatchUninstallCleanup(
                os.path.join(decky.DECKY_PLUGIN_LOG_DIR, "uninstall-cleanup.log")
            )
        except Exception as e:
            decky.logger.error(f"Error dispatching the uninstall cleanup: {e}")
        try:
            self.sunshineController.removeBwrapCopy()
        except Exception as e:
            decky.logger.error(f"Error removing the bwrap copy during uninstall: {e}")
        decky.logger.info("Solstice uninstall cleanup done")

    async def _migration(self):
        decky.migrate_settings(str(Path(decky.DECKY_HOME) / "settings" / "solstice.json"))

    def _log_settings(self):
        """
        Log all settings in a pretty format, masking sensitive values.
        """
        try:
            if not self.settingManager.settings:
                decky.logger.info("Settings: [EMPTY]")
                return

            decky.logger.info("Current settings:")
            for key in sorted(self.settingManager.settings.keys()):
                value = self.settingManager.settings[key]
                if key == "lastAuthHeader":
                    status = f"[SET - {len(str(value))} characters]" if value else "[EMPTY]"
                else:
                    status = "[EMPTY]" if (value is None or value == "") else f"'{value}'"

                decky.logger.info(f"  {key}: {status}")

        except Exception as e:
            decky.logger.error(f"Error logging settings: {e}")
