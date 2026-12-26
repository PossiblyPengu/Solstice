'use strict';

// The main process: one window that is the app, IPC for the renderer, and the
// engine lifecycle. The renderer never touches Node or the filesystem; it asks
// for state and calls actions, and everything the user sees comes from here.
//
// The same app is both ends of the setup. On a Windows PC it is the host; on
// the Deck it is the client. Which side it shows follows the platform, with a
// setting to switch when both would be useful.

const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const { app, BrowserWindow, Menu, Tray, ipcMain, screen, globalShortcut, shell, clipboard, dialog } = require('electron');
const config = require('./config');
const diagnostics = require('./diagnostics');
const discover = require('./discover');
const engine = require('./engine');
const docked = require('./docked');
const host = require('./host');
const wake = require('./wake');
const stats = require('./stats');
const connection = require('./connection');
const steam = require('./steam');
const update = require('./update');

let window = null;
let tray = null;
let overlay = null;
let statsWindow = null;
let dockWatcher = null;
// The preset in use before the Deck was docked, so undocking puts it back.
let presetBeforeDock = null;
// The app's mark (scripts/make-icons.js). The .ico holds a drawing for every
// size Windows asks for, down to the tray's.
const ICON = path.join(__dirname, '..', '..', 'build', process.platform === 'win32' ? 'icon.ico' : 'icon.png');
const OVERLAY_SHORTCUT = 'Control+Shift+S';
const STATS_SHORTCUT = 'Control+Shift+P';

// The engine's stat block is read as its log arrives; the rest is the
// measurement the card falls back to until the engine has reported.
const statsReader = stats.createReader();
engine.setLogListener((chunk) => statsReader.feed(chunk));
update.setListener((info) => send('updates:changed', info));
let statsTimer = null;
let rxPrev = null;
let rxPrevAt = 0;
let measuredMbps = null;
let measuredMs = null;

function state() {
  const stored = config.get();
  const selected = config.selectedHost();
  return {
    engine: engine.describe(),
    host: selected,
    hosts: stored.hosts,
    presetMode: stored.presetMode,
    presets: stored.presets,
    games: selected ? config.playedGames(selected.id) : [],
    recent: selected ? config.recentGames(selected.id, 7) : [],
    played: selected ? config.playedTimes(selected.id) : {},
    playedAt: selected ? config.playedAt(selected.id) : {},
    art: selected ? config.artFor(selected.id) : {},
    pins: selected ? config.pinnedGames(selected.id) : [],
    gamePresets: selected ? config.gamePresetsFor(selected.id) : {},
    gameInputs: selected ? config.gameInputsFor(selected.id) : {},
    gameCommands: selected ? config.gameCommandsFor(selected.id) : {},
    session: engine.session(),
    reconnect: reconnectState(),
    role: role(),
    hostStatus: host.isSupported() ? host.status() : null,
    docked: docked.isDocked(),
    overlayShortcut: OVERLAY_SHORTCUT,
    overlayShortcutReady: overlayShortcutReady(),
    statsShortcut: STATS_SHORTCUT,
    statsShortcutReady,
    statsOnStart: stored.statsOnStart === true,
    confirmQuit: stored.confirmQuit !== false,
    update: update.snapshot(),
  };
}

let shortcutReady = false;
let statsShortcutReady = false;

function overlayShortcutReady() {
  return shortcutReady;
}

// "host" on a PC, "client" on the Deck, unless the user picked one.
function role() {
  const chosen = config.get().role;
  if (chosen === 'host' || chosen === 'client') {
    return chosen;
  }
  return host.isSupported() ? 'host' : 'client';
}

function send(channel, payload) {
  if (window && !window.isDestroyed()) {
    window.webContents.send(channel, payload);
  }
  if (overlay && !overlay.isDestroyed()) {
    overlay.webContents.send(channel, payload);
  }
}

// The overlay sits over a running stream: a small always-on-top card with the
// session's controls, so ending the stream or quitting the game never needs
// the app window to be found again.
function createOverlay() {
  if (overlay) {
    return overlay;
  }
  const { width, height } = screen.getPrimaryDisplay().workAreaSize;
  overlay = new BrowserWindow({
    width: 460,
    height: 320,
    x: Math.round((width - 460) / 2),
    y: Math.round((height - 320) / 2),
    frame: false,
    transparent: true,
    alwaysOnTop: true,
    skipTaskbar: true,
    resizable: false,
    maximizable: false,
    minimizable: false,
    show: false,
    backgroundColor: '#00000000',
    webPreferences: {
      preload: path.join(__dirname, '..', 'preload.js'),
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
    },
  });
  overlay.setAlwaysOnTop(true, 'screen-saver');
  overlay.loadFile(path.join(__dirname, '..', 'renderer', 'overlay.html'));
  overlay.on('closed', () => { overlay = null; });
  return overlay;
}

function showOverlay() {
  const session = engine.session();
  if (!session) {
    return false;
  }
  const view = createOverlay();
  view.show();
  view.focus();
  view.webContents.send('session:changed', session);
  return true;
}

function hideOverlay() {
  if (overlay && !overlay.isDestroyed()) {
    overlay.hide();
  }
}

// ---- the stats card -----------------------------------------------------

// The card sits in the top-left corner of the stream, in a window of its
// own: it is drawn over the engine's fullscreen window, not inside it. It is
// shown without focus so the game keeps the controller and the keyboard
// until the user clicks the card.
function createStatsWindow() {
  if (statsWindow && !statsWindow.isDestroyed()) {
    return statsWindow;
  }
  const display = screen.getDisplayNearestPoint(screen.getCursorScreenPoint())
    || screen.getPrimaryDisplay();
  const { x, y } = display.bounds;
  statsWindow = new BrowserWindow({
    width: 300,
    height: 132,
    x: x + 24,
    y: y + 24,
    frame: false,
    transparent: true,
    alwaysOnTop: true,
    skipTaskbar: true,
    resizable: false,
    maximizable: false,
    minimizable: false,
    show: false,
    backgroundColor: '#00000000',
    webPreferences: {
      preload: path.join(__dirname, '..', 'preload.js'),
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
    },
  });
  statsWindow.setAlwaysOnTop(true, 'screen-saver');
  statsWindow.loadFile(path.join(__dirname, '..', 'renderer', 'stats.html'));
  statsWindow.on('closed', () => {
    statsWindow = null;
    stopStatsMeasure();
  });
  return statsWindow;
}

function showStats() {
  if (!engine.session()) {
    return false;
  }
  const view = createStatsWindow();
  view.showInactive();
  // Over the fullscreen engine window the card has to be above it.
  view.moveTop();
  startStatsMeasure();
  return true;
}

function hideStats() {
  if (statsWindow && !statsWindow.isDestroyed()) {
    statsWindow.hide();
  }
  stopStatsMeasure();
}

// The engine's own stat block is the card's source. Until one has arrived,
// the card is fed by the edge of the stream (the bytes arriving on this
// machine, and a handshake to the host's control port); the snapshot says
// when the values are not from the engine.
function startStatsMeasure() {
  if (statsTimer) {
    return;
  }
  measuredMbps = null;
  measuredMs = null;
  rxPrev = stats.readRxBytes();
  rxPrevAt = Date.now();
  statsTimer = setInterval(() => {
    const session = engine.session();
    if (!session) {
      return;
    }
    const now = Date.now();
    const rx = stats.readRxBytes();
    if (rx !== null && rxPrev !== null && now > rxPrevAt) {
      measuredMbps = Math.max(0, ((rx - rxPrev) * 8) / 1e6 / ((now - rxPrevAt) / 1000));
    }
    rxPrev = rx;
    rxPrevAt = now;
    stats.measureRtt(session.address).then((rtt) => {
      if (rtt !== null) {
        measuredMs = rtt;
      }
    }).catch(() => {});
  }, 1000);
  statsTimer.unref?.();
}

function stopStatsMeasure() {
  if (statsTimer) {
    clearInterval(statsTimer);
    statsTimer = null;
  }
  rxPrev = null;
  measuredMbps = null;
  measuredMs = null;
}

function statSnapshot() {
  const session = engine.session();
  if (!session) {
    return { active: false };
  }
  const reported = statsReader.snapshot();
  const engineReported = reported.fps !== null || reported.mbps !== null
    || reported.ms !== null || reported.loss !== null || reported.codec !== null;
  return {
    active: true,
    app: session.app,
    fps: reported.fps,
    mbps: reported.mbps ?? measuredMbps,
    ms: reported.ms ?? measuredMs,
    codec: reported.codec,
    loss: reported.loss ?? null,
    engine: engineReported,
  };
}

// The overlay is reached with a hotkey while a stream covers the screen. The
// registration can fail on a compositor that does not hand out global grabs;
// the controls are then still in the app window, so state reports that rather
// than pretending the hotkey exists.
function registerOverlayShortcut() {
  if (shortcutReady) {
    return;
  }
  try {
    shortcutReady = globalShortcut.register(OVERLAY_SHORTCUT, () => {
      if (overlay && overlay.isVisible()) {
        hideOverlay();
      } else {
        showOverlay();
      }
    });
  } catch (error) {
    console.error('Solstice: the overlay hotkey could not be registered', error);
    diagnostics.record('hotkeys', `The overlay hotkey could not be registered: ${error.message}`);
    shortcutReady = false;
  }
}

// The stats card has its own hotkey while a stream runs: it opens the card
// without the session overlay having to be opened first, and the card's close
// button (or the hotkey again) closes it back to the stream. Registered on
// the Deck only when the app starts as the client, like the overlay hotkey.
function registerStatsShortcut() {
  if (statsShortcutReady) {
    return;
  }
  try {
    statsShortcutReady = globalShortcut.register(STATS_SHORTCUT, () => {
      if (!engine.session()) {
        return;
      }
      if (statsWindow && !statsWindow.isDestroyed() && statsWindow.isVisible()) {
        hideStats();
      } else {
        showStats();
      }
    });
  } catch (error) {
    console.error('Solstice: the stats hotkey could not be registered', error);
    diagnostics.record('hotkeys', `The stats hotkey could not be registered: ${error.message}`);
    statsShortcutReady = false;
  }
}

function createWindow() {
  window = new BrowserWindow({
    width: 1280,
    height: 800,
    minWidth: 900,
    minHeight: 600,
    icon: ICON,
    // The Deck gives the library its whole screen; on the PC it hosts from,
    // Solstice is a window like any other.
    fullscreen: role() === 'client',
    backgroundColor: '#0e1220',
    autoHideMenuBar: true,
    show: false,
    webPreferences: {
      preload: path.join(__dirname, '..', 'preload.js'),
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
    },
  });

  window.loadFile(path.join(__dirname, '..', 'renderer', 'index.html'));
  window.once('ready-to-show', () => window.show());
  window.on('closed', () => { window = null; });
}

// The host lives in the tray: it is the one place that shows the PC is up,
// whether a session is running, and who is allowed in.
function buildTray() {
  if (tray || !host.isSupported()) {
    return;
  }
  tray = new Tray(ICON);
  tray.setToolTip('Solstice Host');
  tray.on('click', showWindow);
  refreshTrayMenu();
}

function showWindow() {
  if (window) {
    window.show();
    window.focus();
  } else {
    createWindow();
  }
}

// Everything that shows the host: it changes on its own when the engine is
// done starting.
function hostChanged() {
  refreshTrayMenu();
  send('host:changed', host.status());
}

host.setListener(hostChanged);

function refreshTrayMenu() {
  if (!tray) {
    return;
  }
  const status = host.status();
  const streaming = status.starting ? 'Starting' : status.streaming ? 'Streaming now' : status.running ? 'Waiting for a Deck' : 'Host stopped';
  tray.setToolTip(`Solstice Host · ${streaming}`);
  tray.setContextMenu(Menu.buildFromTemplate([
    { label: streaming, enabled: false },
    { type: 'separator' },
    {
      label: status.running ? 'Stop host' : 'Start host',
      enabled: !status.starting,
      click: async () => {
        const working = status.running ? host.stop() : host.start();
        hostChanged();
        const done = await working;
        hostChanged();
        if (!done.ok) {
          showWindow();
        }
      },
    },
    {
      label: 'Show Solstice',
      click: showWindow,
    },
    {
      label: 'Web UI',
      enabled: Boolean(status.webUi),
      click: () => {
        if (status.webUi) {
          shell.openExternal(status.webUi.url);
        }
      },
    },
    { type: 'separator' },
    { label: 'Quit', click: () => app.quit() },
  ]));
}

// A second copy of Solstice on a PC would stop the engine for the first one
// when it closes: opening it again shows the window that is there.
const second = host.isSupported() && !app.requestSingleInstanceLock();
if (second) {
  app.quit();
}
app.on('second-instance', (_event, argv) => {
  showWindow();
  openRequested(argv);
});

// The id the installer gives its shortcuts: with it the taskbar knows the window
// and a pinned Solstice are the same app, and shows its icon and name.
app.setAppUserModelId('app.solstice.Solstice');

app.whenReady().then(() => {
  if (second) {
    return;
  }
  // A host on a PC is installed to keep the PC reachable: start with Windows
  // and bring the engine up before any window is opened.
  if (host.isSupported() && role() === 'host' && host.startAtLogin()) {
    host.applyStartAtLogin(true);
  }
  if (host.isSupported() && role() === 'host') {
    buildTray();
    host.start();
  }

  createWindow();

  // Look for a newer release quietly once on launch; the update rows in
  // Settings and on the host screen show the result and its buttons.
  update.start();

  // The app window owns the Deck's screen between sessions; while one runs it
  // steps back, and comes forward again when the engine exits for any reason.
  // Until the stream is there it stays, so the desktop never shows through.
  engine.setListener((session) => {
    if (session) {
      if (!session.onScreen) {
        statsReader.reset();
      } else {
        cancelReconnect();
        if (config.get().statsOnStart) {
          showStats();
        }
        if (window) {
          window.minimize();
        }
      }
    } else {
      // A reconnect engine that ended cleanly before its stream was on screen
      // has nothing left to pick up.
      if (reconnect && reconnect.state === 'connecting' && reconnect.started) {
        cancelReconnect();
      }
      hideOverlay();
      hideStats();
      statsReader.reset();
      presetBeforeDock = null;
      if (window) {
        window.restore();
        window.focus();
      }
    }
    send('session:changed', session);
  });

  // What the engine would have said in a dialog.
  engine.setTroubleListener((text) => send('session:notice', { text, kind: 'error' }));

  // A stream the engine ended with an error is picked up again while the
  // game is still open on the PC.
  engine.setEndedListener((info) => reconnectDropped(info));

  // The overlay and the stats card are reached with hotkeys while a stream
  // covers the screen.
  if (role() === 'client') {
    registerOverlayShortcut();
    registerStatsShortcut();
  }

  // A docked Deck streams at the Docked preset and a handheld one at the
  // Handheld preset, without the session being ended by hand. A game with a
  // preset of its own keeps it, docked or not.
  dockWatcher = docked.watch((isDocked) => {
    const session = engine.session();
    const sessionHost = session
      ? config.hosts().find((entry) => entry.address === session.address)
      : null;
    const ownPreset = sessionHost ? config.gamePreset(sessionHost.id, session.app) : null;
    if (!session || config.get().presetMode === 'auto' || ownPreset) {
      presetBeforeDock = null;
      send('session:dock', { docked: isDocked });
      return;
    }
    const target = isDocked ? 'docked' : (presetBeforeDock || config.get().presetMode);
    if (!isDocked) {
      presetBeforeDock = null;
    } else {
      presetBeforeDock = config.get().presetMode;
    }
    send('session:dock', { docked: isDocked });
    if (config.get().presetMode === target) {
      return;
    }
    switchPreset(target, isDocked
      ? 'The Deck was docked, so the stream switched to the Docked preset.'
      : 'The Deck was undocked, so the stream went back to the preset it had.');
  });

  openRequested(process.argv.slice(1));

  app.on('activate', () => {
    if (!window) {
      createWindow();
    }
  });
});

app.on('will-quit', () => {
  globalShortcut.unregisterAll();
});

app.on('window-all-closed', () => {
  cancelReconnect();
  engine.stop();
  // On a PC the host keeps serving from the tray; on the Deck closing the
  // window quits.
  if (host.isSupported() && role() === 'host' && tray) {
    return;
  }
  app.quit();
});

app.on('before-quit', () => {
  cancelReconnect();
  engine.stop();
  // A pairing left running would leave the engine waiting for a PIN nobody
  // will send.
  engine.cancelPairing();
  // The host engine is a service: it would go on without the app.
  if (host.isSupported() && !second) {
    host.stopSoon();
  }
});

// ---- What the panel asks for -------------------------------------------

ipcMain.handle('state:get', () => state());

ipcMain.handle('hosts:select', (_event, id) => {
  cancelReconnect();
  config.selectHost(id);
  return state();
});

ipcMain.handle('hosts:save', (_event, entry) => {
  const saved = config.upsertHost(entry || {});
  return saved.ok ? { ok: true, state: state() } : { ok: false, message: saved.message };
});

// Look for PCs on the local network. `sweep` also asks every address of the
// subnet when no PC announces itself.
ipcMain.handle('hosts:discover', async (_event, sweep) => {
  try {
    const found = await discover.discover({ sweep: sweep === true });
    const answers = {};
    await Promise.all(config.hosts().map(async (entry) => {
      answers[entry.id] = (await discover.identify(entry.address))?.uid || null;
    }));
    return { ok: true, found: config.matchFound(found, answers) };
  } catch (error) {
    diagnostics.record('network', `Looking for PCs failed: ${error.message}`);
    return { ok: false, message: 'Solstice could not search this network.' };
  }
});

ipcMain.handle('hosts:input', (_event, id, input) => {
  config.setHostInput(id, input || {});
  return state();
});

// Fetch the official streaming engine when none was found on this machine.
// The button only shows while the engine is missing, so a failed download can
// simply be tried again.
ipcMain.handle('engine:download', async () => {
  const result = await engine.downloadEngine();
  return { ...result, state: state() };
});

ipcMain.handle('hosts:remove', (_event, id) => {
  const removed = steam.removeShortcutsForHost(id);
  if (!removed.ok) {
    console.error('Solstice: could not remove the PC’s Steam shortcuts', removed.message);
    diagnostics.record('steam', `Could not remove the PC’s Steam shortcuts: ${removed.message}`);
  }
  config.removeHost(id);
  if (id) {
    fs.rmSync(artFolder(id), { recursive: true, force: true });
  }
  if (reconnectPlan && !config.hosts().some((entry) => entry.address === reconnectPlan.address)) {
    cancelReconnect();
  }
  return state();
});

const artFolder = (id) => path.join(app.getPath('userData'), 'art', String(id).replace(/[^\w-]+/g, '-'));

// Keep what a PC offers, then fetch the games' pictures behind the window's
// back: the list is useful at once, and the pictures follow when they are in.
async function refreshApps(entry, known = null) {
  const listed = known || await engine.listApps(entry.address);
  if (!listed.ok) {
    return listed;
  }
  config.setGames(entry.id, listed.apps);
  if (!listed.apps.includes(entry.app)) {
    config.rememberApp(entry.id, listed.apps[0]);
  }
  engine.listArt(entry.address, artFolder(entry.id)).then((listing) => {
    config.setArt(entry.id, listing);
    send('games:art', { id: entry.id });
  }).catch((error) => diagnostics.record('engine', `Fetching the game pictures failed: ${error.message}`));
  return listed;
}

ipcMain.handle('apps:refresh', async () => {
  const selected = config.selectedHost();
  if (!selected) {
    return { ok: false, message: 'Add your PC first.' };
  }
  const listed = await refreshApps(selected);
  return { ok: listed.ok, message: listed.message, state: state() };
});

ipcMain.handle('presets:set', (_event, mode, presets) => {
  config.setPresets(mode, presets);
  return state();
});

ipcMain.handle('presets:mode', (_event, mode) => {
  config.setPresets(mode, config.get().presets);
  return state();
});

// One game's own stream quality choice: Handheld, Docked or Automatic.
// Starting that game then uses it instead of the global preset.
ipcMain.handle('games:preset', (_event, appName, mode) => {
  const selected = config.selectedHost();
  if (selected && appName) {
    config.setGamePreset(selected.id, appName, mode);
  }
  return state();
});

// Pin or unpin one game for the selected PC: a pinned game sits in the Pinned
// row and sorts before the rest of the grid.
ipcMain.handle('games:pin', (_event, appName, pinned) => {
  const selected = config.selectedHost();
  if (selected && appName) {
    config.setPinned(selected.id, appName, pinned === true);
  }
  return state();
});

// One game's own controller and input choices, or null to go back to the
// PC's Input settings.
ipcMain.handle('games:input', (_event, appName, input) => {
  const selected = config.selectedHost();
  if (selected && appName) {
    config.setGameInput(selected.id, appName, input ?? null);
  }
  return state();
});

// One game's own launch command override, or null to stream under the game's
// own name again.
ipcMain.handle('games:command', (_event, appName, command) => {
  const selected = config.selectedHost();
  if (selected && appName) {
    config.setGameCommand(selected.id, appName, command ?? null);
  }
  return state();
});

// ---- Reconnecting after a dropped stream --------------------------------

// The engine ended with an error while its game is still open on the PC: try
// the same game, preset and input choices again, up to twice. The stream
// stopped by hand goes through startStream and stream:stop, never this.
const RECONNECT_TRIES = 2;
const RECONNECT_DELAY_MS = 1200;
let reconnect = null;
let reconnectPlan = null;
let reconnectTimer = null;
let reconnectRun = 0;

function reconnectState() {
  if (!reconnect) {
    return null;
  }
  const info = {
    app: reconnect.app,
    attempt: reconnect.attempt,
    max: reconnect.max,
    state: reconnect.state,
  };
  if (reconnect.reason) {
    info.reason = reconnect.reason;
  }
  return info;
}

function sendReconnect() {
  send('reconnect:changed', reconnectState());
}

// Ending the stream by hand, switching PC or closing the app cancels any
// reconnect that is waiting or on its way.
function cancelReconnect() {
  clearTimeout(reconnectTimer);
  reconnectTimer = null;
  reconnectRun += 1;
  reconnectPlan = null;
  if (reconnect) {
    reconnect = null;
    sendReconnect();
  }
}

// Whether the PC still has that game open. A PC that cannot be asked is given
// the benefit of the doubt: the try itself will say what is wrong.
async function gameStillOpen(host, app) {
  if (!host) {
    return false;
  }
  const info = await discover.identify(host.address, { timeoutMs: 5000 });
  if (!info) {
    return true;
  }
  if (!info.game) {
    return false;
  }
  const open = config.gameNumbered(host.id, info.game);
  return !open || open === app;
}

function failReconnect(plan, attempt, reason) {
  clearTimeout(reconnectTimer);
  reconnectTimer = null;
  reconnectRun += 1;
  reconnect = {
    app: plan.app,
    attempt,
    max: RECONNECT_TRIES,
    state: 'failed',
    reason: reason || 'The stream could not be started again.',
  };
  sendReconnect();
}

function scheduleReconnect(plan, attempt, delay) {
  clearTimeout(reconnectTimer);
  const run = ++reconnectRun;
  reconnect = { app: plan.app, attempt, max: RECONNECT_TRIES, state: 'connecting' };
  sendReconnect();
  reconnectTimer = setTimeout(async () => {
    reconnectTimer = null;
    if (run !== reconnectRun || !reconnectPlan) {
      return;
    }
    const host = config.selectedHost();
    if (!host || host.address !== plan.address || !(await gameStillOpen(host, plan.app))) {
      if (run === reconnectRun) {
        cancelReconnect();
      }
      return;
    }
    if (run !== reconnectRun) {
      return;
    }
    const started = engine.start(plan.address, plan.app, plan.preset, {
      performanceOverlay: plan.performanceOverlay,
      input: plan.input,
      presetMode: plan.presetMode,
      launchName: plan.launchName,
    });
    if (started.ok) {
      if (reconnect && reconnect.state === 'connecting' && reconnect.attempt === attempt) {
        reconnect.started = true;
      }
      return;
    }
    diagnostics.record('engine', `Reconnecting to ${plan.app} failed: ${started.message}`);
    if (attempt < RECONNECT_TRIES) {
      scheduleReconnect(plan, attempt + 1, RECONNECT_DELAY_MS);
    } else {
      failReconnect(plan, attempt, started.message);
    }
  }, delay);
}

// The engine's own report of an error exit, with what it was streaming.
function reconnectDropped(info) {
  if (!info || !info.app) {
    return;
  }
  const host = config.hosts().find((entry) => entry.address === info.address);
  if (!host) {
    return;
  }
  const plan = {
    app: info.app,
    address: info.address,
    preset: info.preset || null,
    presetMode: info.presetMode || 'auto',
    input: info.input || null,
    launchName: info.launchName || info.app,
    performanceOverlay: Boolean(info.performanceOverlay),
  };
  // A failure while a try was connecting moves on to the next one.
  const retrying = reconnect && reconnect.state === 'connecting'
    && reconnectPlan && reconnectPlan.app === plan.app && reconnectPlan.address === plan.address;
  const attempt = retrying ? reconnect.attempt + 1 : 1;
  if (attempt > RECONNECT_TRIES) {
    failReconnect(reconnectPlan || plan, reconnect ? reconnect.attempt : RECONNECT_TRIES, info.reason);
    return;
  }
  reconnectPlan = plan;
  scheduleReconnect(plan, attempt, RECONNECT_DELAY_MS);
}

// The same start path for a game picked in the library and for a Steam
// shortcut that launched the app with the PC and game on its command line.
function startStream(selected, appName) {
  if (!selected) {
    return { ok: false, message: 'Add your PC first.' };
  }
  if (!appName) {
    return { ok: false, message: 'Pick a game to stream.' };
  }
  const running = state().session;
  if (running) {
    return { ok: false, message: `Already streaming ${running.app}.`, state: state() };
  }
  cancelReconnect();
  config.rememberApp(selected.id, appName);
  // A game with a choice of its own streams at that preset instead of the
  // global one; games without a choice keep following the global preset.
  const presetMode = config.gameModeFor(
    config.get().presetMode,
    config.gamePreset(selected.id, appName),
  );
  const started = engine.start(selected.address, appName, config.streamingPresetFor(selected.id, appName), {
    performanceOverlay: config.get().statsOnStart,
    input: config.streamingInput(selected.input, config.gameInput(selected.id, appName)),
    presetMode,
    launchName: config.streamingCommand(appName, config.gameCommand(selected.id, appName)),
  });
  if (started.ok) {
    config.recordStreamed(selected.id, appName);
  } else if (started.message) {
    diagnostics.record('engine', `Starting ${appName} failed: ${started.message}`);
  }
  return { ...started, state: state() };
}

ipcMain.handle('stream:start', (_event, appName) => startStream(config.selectedHost(), appName));

// A Steam shortcut launches this app with --solstice-host=<id> and the app
// name (encoded so a name with spaces stays one argument). Those are the
// shortcut's launch options, put there when Add to Steam made the shortcut.
function requestedStream(argv) {
  const hostArg = argv.find((arg) => arg.startsWith('--solstice-host='));
  const appArg = argv.find((arg) => arg.startsWith('--solstice-app='));
  if (!hostArg || !appArg) {
    return null;
  }
  const hostId = hostArg.slice('--solstice-host='.length);
  const encoded = appArg.slice('--solstice-app='.length);
  let appName = '';
  try {
    appName = Buffer.from(encoded, 'base64url').toString('utf8');
  } catch {
    appName = '';
  }
  if (!hostId || !appName) {
    return null;
  }
  return { hostId, appName };
}

// Launched by a Steam library shortcut: open straight into that PC and game,
// as if it had been picked in the library.
function openRequested(argv) {
  const requested = requestedStream(argv);
  const hostEntry = requested && config.hostById(requested.hostId);
  if (!hostEntry) {
    return;
  }
  config.selectHost(hostEntry.id);
  const started = startStream(hostEntry, requested.appName);
  if (!started.ok && started.message) {
    send('session:notice', { text: started.message });
  }
}

// Add a tile to the Steam library: a shortcut that starts this app straight
// into the selected PC and game. Adding the same game again updates its tile.
ipcMain.handle('stream:add-steam', (_event, appName) => {
  const selected = config.selectedHost();
  if (!selected) {
    return { ok: false, message: 'Add your PC first.', state: state() };
  }
  const added = steam.addGameToSteam({ hostId: selected.id, appName });
  return { ...added, state: state() };
});

ipcMain.handle('stream:stop', () => {
  cancelReconnect();
  engine.stop();
  return state();
});

// Try a dropped stream again from its failed line: two fresh tries with the
// same game, preset and input choices.
ipcMain.handle('reconnect:start', () => {
  if (!reconnectPlan || !reconnect || reconnect.state !== 'failed') {
    return { ok: false, message: 'There is no dropped stream to reconnect.', state: state() };
  }
  scheduleReconnect(reconnectPlan, 1, 0);
  return { ok: true, state: state() };
});

// ---- Controlling a running session -------------------------------------

// End the stream here; the game on the PC keeps running, which is what makes a
// quick "back to the library" different from quitting the game.
ipcMain.handle('session:end', () => {
  cancelReconnect();
  engine.stop();
  return state();
});

// The game that is open on the PC, streaming or not, or null: a stream that
// ended leaves its game there. The PC tells it without the engine being run.
ipcMain.handle('session:open-game', async () => {
  const selected = config.selectedHost();
  const info = selected ? await discover.identify(selected.address) : null;
  return info?.game ? config.gameNumbered(selected.id, info.game) : null;
});

// Ask the PC to close the open game, then end the stream if there is one: it
// has nothing left to show once the app is gone.
ipcMain.handle('session:quit-game', async () => {
  const selected = config.selectedHost();
  if (!selected) {
    return { ok: false, message: 'Add your PC first.', state: state() };
  }
  cancelReconnect();
  const result = await engine.quitApp(selected.address);
  if (!result.ok) {
    return { ...result, state: state() };
  }
  engine.stop();
  return { ok: true, state: state() };
});

// Switch presets inside a running session: the engine restarts with the new
// flags while the host keeps the game, so the stream returns to the same game.
async function switchPreset(mode, note) {
  const selected = config.selectedHost();
  const session = engine.session();
  if (!selected || !session) {
    return { ok: false, message: 'No stream is running.', state: state() };
  }
  config.setPresets(mode, config.get().presets);
  cancelReconnect();
  const started = await engine.switchPreset(selected.address, session.app, config.streamingPreset(), mode);
  if (started.ok) {
    const label = mode === 'docked' ? 'Docked' : mode === 'custom' ? 'Custom' : 'Handheld';
    send('session:notice', { text: note || `Streaming at the ${label} preset.` });
  }
  return { ...started, state: state() };
}

ipcMain.handle('session:preset', (_event, mode) => switchPreset(mode));

ipcMain.handle('session:overlay', () => {
  const session = engine.session();
  if (!session) {
    return { ok: false, message: 'No stream is running.' };
  }
  const shown = overlay && overlay.isVisible();
  if (shown) {
    hideOverlay();
  } else {
    showOverlay();
  }
  return { ok: true, visible: !shown, state: state() };
});

ipcMain.handle('session:hide-overlay', () => {
  hideOverlay();
  return state();
});

// ---- the stats card -----------------------------------------------------

ipcMain.handle('stats:get', () => statSnapshot());

ipcMain.handle('stats:open', () => {
  const opened = showStats();
  return { ok: opened, state: state() };
});

ipcMain.handle('stats:hide', () => {
  hideStats();
  return { ok: true };
});

ipcMain.handle('stats:on-start', (_event, enabled) => {
  config.get().statsOnStart = Boolean(enabled);
  config.save();
  return state();
});

// Ask before ending a stream or quitting the game on the PC.
ipcMain.handle('settings:confirm-quit', (_event, enabled) => {
  config.get().confirmQuit = enabled !== false;
  config.save();
  return state();
});

// ---- Diagnostics --------------------------------------------------------

// What the Diagnostics screen shows: the engine in use (its label, path and
// version), the saved PC and whether it answers, and the last errors the app
// kept. The probe is the same short-timeout check the library uses.
ipcMain.handle('diagnostics:get', async () => {
  const selected = config.selectedHost();
  const described = engine.describe();
  const online = selected ? await engine.probe(selected.address) : null;
  return {
    engine: {
      ...described,
      version: described.available ? engine.version() : null,
    },
    host: selected
      ? { name: selected.name, address: selected.address, online: online === true }
      : null,
    errors: diagnostics.list(),
  };
});

ipcMain.handle('diagnostics:copy', (_event, text) => {
  clipboard.writeText(String(text || ''));
  return { ok: true };
});

// ---- Backup and restore -------------------------------------------------

// Save the app's settings to a JSON file the user picks, and read one back on
// another Deck. A file is only applied once it is recognised as a Solstice
// backup; anything else leaves the current settings untouched.
ipcMain.handle('backup:save', async () => {
  const options = {
    title: 'Save Solstice backup',
    defaultPath: 'solstice-backup.json',
    filters: [{ name: 'Solstice backup', extensions: ['json'] }],
  };
  const chosen = window
    ? await dialog.showSaveDialog(window, options)
    : await dialog.showSaveDialog(options);
  if (chosen.canceled || !chosen.filePath) {
    return { ok: false, canceled: true };
  }
  try {
    fs.writeFileSync(chosen.filePath, JSON.stringify(config.backupData(), null, 2), 'utf8');
    return { ok: true, path: chosen.filePath };
  } catch (error) {
    diagnostics.record('settings', `Could not save the backup: ${error.message}`);
    return { ok: false, message: `The backup could not be saved: ${error.message}` };
  }
});

ipcMain.handle('backup:load', async () => {
  const options = {
    title: 'Load Solstice backup',
    properties: ['openFile'],
    filters: [{ name: 'Solstice backup', extensions: ['json'] }],
  };
  const chosen = window
    ? await dialog.showOpenDialog(window, options)
    : await dialog.showOpenDialog(options);
  if (chosen.canceled || !chosen.filePaths?.length) {
    return { ok: false, canceled: true };
  }
  try {
    const raw = fs.readFileSync(chosen.filePaths[0], 'utf8');
    const restored = config.restoreBackup(raw);
    if (!restored.ok) {
      return restored;
    }
    return { ok: true, state: state() };
  } catch (error) {
    diagnostics.record('settings', `Could not load the backup: ${error.message}`);
    return { ok: false, message: `The backup could not be read: ${error.message}` };
  }
});

// ---- App updates -------------------------------------------------------

ipcMain.handle('updates:check', () => update.check());

ipcMain.handle('updates:download', () => update.download());

ipcMain.handle('updates:install', () => update.install());

// ---- Pairing -----------------------------------------------------------

// The Deck half: it picks the PIN and shows it while the PC is asked for it.
ipcMain.handle('pair:start', async () => {
  const selected = config.selectedHost();
  if (!selected) {
    return { ok: false, message: 'Add your PC first.' };
  }
  const pin = String(crypto.randomInt(1000, 10000));
  const started = engine.startPairing(selected.address, pin, async (result) => {
    send('pair:result', { ok: result.ok, message: result.message, address: selected.address, pin });
    if (result.ok) {
      // The PIN was accepted, so the app list is now readable: keep it so the
      // library is ready when the dialog closes.
      const listed = await refreshApps(selected, result.listed);
      if (listed.ok) {
        send('pair:apps', { apps: listed.apps });
      }
    }
  });
  if (!started.ok) {
    return { ...started, state: state() };
  }
  return { ok: true, pin, address: selected.address, state: state() };
});

ipcMain.handle('pair:cancel', () => {
  const cancelled = engine.cancelPairing();
  return { ...cancelled, state: state() };
});

ipcMain.handle('pair:state', () => engine.pairingState());

// The PC half: what the engine is holding, and approving it with the PIN the
// Deck is showing.
ipcMain.handle('pair:pending', async () => {
  const listed = await host.pendingPairings();
  if (!listed.ok) {
    return { ...listed, pending: [], state: state() };
  }
  if (!listed.pending.length) {
    return { ok: true, pending: [], state: state() };
  }
  // A trusted device whose request already carries its PIN needs no one's
  // help, so it is approved here and never shows up as a question.
  const auto = await host.autoApproveTrusted(listed.pending);
  if (auto.approved > 0) {
    const after = await host.pendingPairings();
    return {
      ok: true,
      pending: after.ok ? after.pending : [],
      approved: auto.approved,
      state: state(),
    };
  }
  return { ok: true, pending: listed.pending, state: state() };
});

ipcMain.handle('pair:approve', async (_event, request) => {
  const approved = await host.approvePairing(request || {});
  return { ...approved, state: state() };
});

ipcMain.handle('pair:deny', async (_event, pairingId) => {
  const denied = await host.cancelPairing(pairingId);
  return { ...denied, state: state() };
});

ipcMain.handle('host:unpair-client', async (_event, uuid) => {
  const unpaired = await host.unpairClient(uuid);
  refreshTrayMenu();
  return { ...unpaired, state: state() };
});

ipcMain.handle('trust:add', (_event, device) => {
  host.trustDevice(device?.name, device?.address);
  return state();
});

ipcMain.handle('trust:remove', (_event, address) => {
  host.untrustDevice(address);
  return state();
});

// ---- The PC side -------------------------------------------------------

ipcMain.handle('host:status', () => (host.isSupported() ? host.status() : null));

ipcMain.handle('role:set', (_event, chosen) => {
  cancelReconnect();
  const next = chosen === 'host' || chosen === 'client' ? chosen : null;
  config.get().role = next;
  config.save();
  window?.setFullScreen(role() === 'client');
  if (role() === 'client') {
    registerOverlayShortcut();
    registerStatsShortcut();
  }
  if (next === 'host' && host.isSupported()) {
    buildTray();
    if (host.startAtLogin()) {
      host.applyStartAtLogin(true);
    }
    host.start();
    refreshTrayMenu();
  }
  return state();
});

ipcMain.handle('host:start', async () => {
  const started = await host.start();
  refreshTrayMenu();
  return { ...started, state: state() };
});

ipcMain.handle('host:stop', async () => {
  const stopped = await host.stop();
  refreshTrayMenu();
  return { ...stopped, state: state() };
});

ipcMain.handle('host:restart', async () => {
  const restarted = await host.restart();
  refreshTrayMenu();
  return { ...restarted, state: state() };
});

ipcMain.handle('host:options', async (_event, values) => {
  const applied = await host.setOptions(values);
  refreshTrayMenu();
  return { ...applied, state: state() };
});

ipcMain.handle('host:driver-page', () => shell.openExternal(host.DRIVER_PAGE));

// Everything hosting needs, behind one question from Windows.
ipcMain.handle('host:install', async () => {
  const installed = await host.install();
  const done = installed.ok ? await host.start() : installed;
  refreshTrayMenu();
  return { ...done, state: state() };
});

// The games installed on this PC, and which of them a Deck may start.
ipcMain.handle('host:scan-games', () => host.scanGames());

ipcMain.handle('host:add-games', async (_event, ids) => ({ ...await host.offerGames(ids), state: state() }));

// What a search doesn't find: another folder to look in, or the program itself.
// Both are picked in Windows' own dialog, so the window never names a path.
ipcMain.handle('host:add-folder', async () => {
  const chosen = await dialog.showOpenDialog(window, { title: 'A folder with games', properties: ['openDirectory'] });
  return chosen.canceled || !chosen.filePaths.length
    ? { ok: true, canceled: true }
    : host.setGameFolder(chosen.filePaths[0], true);
});

ipcMain.handle('host:remove-folder', (_event, folder) => host.setGameFolder(String(folder), false));

ipcMain.handle('host:add-program', async () => {
  const chosen = await dialog.showOpenDialog(window, {
    title: 'The program that starts the game',
    properties: ['openFile', 'noResolveAliases'],
    filters: [{ name: 'Programs and shortcuts', extensions: ['exe', 'lnk', 'url', 'bat', 'cmd'] }],
  });
  return chosen.canceled || !chosen.filePaths.length
    ? { ok: true, canceled: true, state: state() }
    : { ...await host.addProgram(chosen.filePaths[0]), state: state() };
});

ipcMain.handle('host:remove-game', async (_event, id) => ({ ...await host.removeGame(id), state: state() }));

// The pictures a Deck shows for them. The window names a game by its place in
// the list and its name, and a picture by the key it was found under.
ipcMain.handle('covers:search', (_event, game, query) => host.searchCovers(game, query));

ipcMain.handle('covers:use', async (_event, game, key) => ({ ...await host.useCover(game, key), state: state() }));

ipcMain.handle('covers:file', async (_event, game) => {
  const chosen = await dialog.showOpenDialog(window, {
    title: `A picture for ${game?.name}`,
    properties: ['openFile'],
    filters: [{ name: 'Pictures', extensions: ['png', 'jpg', 'jpeg'] }],
  });
  return chosen.canceled || !chosen.filePaths.length
    ? { ok: true, canceled: true, state: state() }
    : { ...await host.useCoverFile(game, chosen.filePaths[0]), state: state() };
});

ipcMain.handle('covers:clear', async (_event, game) => ({ ...await host.setCover(game, null), state: state() }));

ipcMain.handle('covers:missing', async () => ({ ...await host.findMissingCovers(), state: state() }));

ipcMain.handle('host:firewall', async () => {
  const opened = await host.openFirewall();
  return { ...opened, state: state() };
});

ipcMain.handle('host:start-at-login', (_event, enabled) => {
  host.applyStartAtLogin(enabled);
  return state();
});

ipcMain.handle('host:open-web-ui', () => {
  const status = host.status();
  if (status.webUi) {
    shell.openExternal(status.webUi.url);
    return { ok: true };
  }
  return { ok: false, message: 'The host engine is not installed yet.' };
});

ipcMain.handle('host:probe', async (_event, address) => engine.probe(address));

// Test the saved PC: whether the host's control port answers and how long a
// handshake takes, using the same probe and measurement the stats card falls
// back to. Nothing is streamed and nothing is changed.
ipcMain.handle('host:test', async () => {
  const selected = config.selectedHost();
  if (!selected) {
    return {
      ok: false,
      online: false,
      ms: null,
      message: 'Add your PC first.',
    };
  }
  return connection.checkConnection({
    address: selected.address,
    probe: engine.probe,
    rtt: stats.measureRtt,
  });
});

// ---- Waking the PC -----------------------------------------------------

// Wake the saved PC and wait for it to answer. A machine that was asleep comes
// back in seconds; one that was powered off, or has Wake-on-LAN switched off,
// does not come back at all, and that is what the answer says.
ipcMain.handle('host:wake', async () => {
  const selected = config.selectedHost();
  if (!selected) {
    return { ok: false, message: 'Add your PC first.' };
  }
  if (!selected.mac) {
    return {
      ok: false,
      message: 'Save this PC\'s MAC address in Settings first: without it there is nothing to wake.',
    };
  }
  const result = await wake.wakeAndWait({
    mac: selected.mac,
    address: selected.address,
    probe: engine.probe,
  });
  return { ...result, state: state() };
});

ipcMain.handle('window:quit', () => {
  app.quit();
  return true;
});
