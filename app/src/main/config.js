'use strict';

// Everything the app remembers, in one JSON file in the app's user data
// directory: ~/.config/Solstice/solstice.json on Linux (with the AppImage and
// under Game Mode) and %APPDATA%\Solstice on Windows.

const fs = require('node:fs');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const crypto = require('node:crypto');
const { app } = require('electron');
const wake = require('./wake');
const diagnostics = require('./diagnostics');

// The two presets the plugin ships, plus a Custom one for your own settings.
// Kept in the app so a stream can be started without ever opening Moonlight's
// settings.
const DEFAULT_PRESETS = {
  handheld: { resolution: '1280x800', fps: 60, bitrate: 15000, videoCodec: 'HEVC', hdr: false },
  docked: { resolution: '1920x1080', fps: 60, bitrate: 30000, videoCodec: 'HEVC', hdr: false },
  custom: { resolution: '1920x1080', fps: 60, bitrate: 20000, videoCodec: 'HEVC', hdr: false },
};

const PRESET_MODES = ['handheld', 'docked', 'custom'];

function isPresetMode(mode) {
  return PRESET_MODES.includes(mode);
}

const CODECS = { auto: 'auto', 'h.264': 'H.264', hevc: 'HEVC', av1: 'AV1' };

// How this Deck's controls are sent to the PC. These are passed to the
// engine as its own flags each time a stream starts, so a controller that
// behaves wrongly in a game can be corrected without opening the engine's UI.
const GAMEPADS = ['auto', 'x360', 'ds4', 'ds5', 'switch', 'xone', 'xseries', 'generic'];
const SYSTEM_KEYS = ['never', 'fullscreen', 'always'];
const DEFAULT_INPUT = {
  gamepad: 'auto',
  swapButtons: false,
  captureSystemKeys: 'fullscreen',
  absoluteMouse: false,
};

function normalizeInput(values) {
  const source = values && typeof values === 'object' ? values : {};
  return {
    gamepad: GAMEPADS.includes(source.gamepad) ? source.gamepad : DEFAULT_INPUT.gamepad,
    swapButtons: source.swapButtons === true,
    captureSystemKeys: SYSTEM_KEYS.includes(source.captureSystemKeys)
      ? source.captureSystemKeys
      : DEFAULT_INPUT.captureSystemKeys,
    absoluteMouse: source.absoluteMouse === true,
  };
}

function normalizeRecent(values) {
  const clean = {};
  if (!values || typeof values !== 'object') {
    return clean;
  }
  for (const [hostId, entries] of Object.entries(values)) {
    if (!entries || typeof entries !== 'object') {
      continue;
    }
    const apps = {};
    for (const [appName, at] of Object.entries(entries)) {
      if (appName && typeof at === 'number' && Number.isFinite(at)) {
        apps[appName] = at;
      }
    }
    clean[hostId] = apps;
  }
  return clean;
}

// Each game can keep its own stream quality choice, per PC. Automatic is the
// absence of a choice: the game then follows the global preset and the dock.
// Only a real Handheld, Docked or Custom choice is stored.
function normalizeGamePresets(values) {
  const clean = {};
  if (!values || typeof values !== 'object') {
    return clean;
  }
  for (const [hostId, entries] of Object.entries(values)) {
    if (!entries || typeof entries !== 'object') {
      continue;
    }
    const games = {};
    for (const [appName, mode] of Object.entries(entries)) {
      if (appName && isPresetMode(mode)) {
        games[appName] = mode;
      }
    }
    if (Object.keys(games).length) {
      clean[hostId] = games;
    }
  }
  return clean;
}

// Each game can keep its own controller and input choices, per PC. A game
// with no entry follows the PC's Input settings.
function normalizeGameInputs(values) {
  const clean = {};
  if (!values || typeof values !== 'object') {
    return clean;
  }
  for (const [hostId, entries] of Object.entries(values)) {
    if (!entries || typeof entries !== 'object') {
      continue;
    }
    const games = {};
    for (const [appName, input] of Object.entries(entries)) {
      if (appName && input && typeof input === 'object' && !Array.isArray(input)) {
        games[appName] = normalizeInput(input);
      }
    }
    if (Object.keys(games).length) {
      clean[hostId] = games;
    }
  }
  return clean;
}

// Each game can keep its own launch command, per PC: the app sends it to the
// engine in place of the game's name when it starts that game.
function normalizeGameCommands(values) {
  const clean = {};
  if (!values || typeof values !== 'object') {
    return clean;
  }
  for (const [hostId, entries] of Object.entries(values)) {
    if (!entries || typeof entries !== 'object') {
      continue;
    }
    const games = {};
    for (const [appName, command] of Object.entries(entries)) {
      if (appName && typeof command === 'string' && command.trim()) {
        games[appName] = command.trim();
      }
    }
    if (Object.keys(games).length) {
      clean[hostId] = games;
    }
  }
  return clean;
}

// The mode a game streams at: its own choice when it has one, otherwise the
// global mode, which may be automatic (nothing is passed to the engine).
function gameModeFor(globalMode, ownMode) {
  if (isPresetMode(ownMode)) {
    return ownMode;
  }
  return isPresetMode(globalMode) ? globalMode : 'auto';
}

// Pinned games, per PC: a list of the names the library keeps on top, with
// no duplicates.
function normalizePins(values) {
  const clean = {};
  if (!values || typeof values !== 'object') {
    return clean;
  }
  for (const [hostId, entries] of Object.entries(values)) {
    if (!Array.isArray(entries)) {
      continue;
    }
    const names = [...new Set(entries.filter((name) => typeof name === 'string' && name.trim()))];
    if (names.length) {
      clean[hostId] = names;
    }
  }
  return clean;
}

// Most recently streamed first; games never streamed keep the order the PC
// offered them in after the played ones.
function orderByPlayed(games, times) {
  const list = Array.isArray(games) ? [...games] : [];
  const when = times && typeof times === 'object' ? times : {};
  return list.sort((a, b) => {
    const left = typeof when[a] === 'number' ? when[a] : 0;
    const right = typeof when[b] === 'number' ? when[b] : 0;
    return right - left;
  });
}

// Pinned games come first, then the rest; inside each group the most
// recently streamed first, like the library already orders itself.
function orderByPinned(games, times, pins) {
  const list = Array.isArray(games) ? [...games] : [];
  const pinned = new Set(Array.isArray(pins) ? pins : []);
  return [
    ...orderByPlayed(list.filter((name) => pinned.has(name)), times),
    ...orderByPlayed(list.filter((name) => !pinned.has(name)), times),
  ];
}

// The small Recently played row: only games the PC still offers and that
// have actually been streamed from this app, newest first.
function recentByPlayed(games, times, limit = 5) {
  const when = times && typeof times === 'object' ? times : {};
  return orderByPlayed(games, when)
    .filter((name) => typeof when[name] === 'number' && when[name] > 0)
    .slice(0, limit);
}

const state = {
  hosts: [],
  hostId: null,
  presetMode: 'auto',
  presets: {
    handheld: { ...DEFAULT_PRESETS.handheld },
    docked: { ...DEFAULT_PRESETS.docked },
    custom: { ...DEFAULT_PRESETS.custom },
  },
  // The last app list each PC offered, so the library shows something the
  // moment the app opens instead of an empty screen.
  games: {},
  // Where the engine keeps each game's picture, per PC and by name.
  art: {},
  // The engine's number for each game, by PC: a PC says by number what is open.
  gameIds: {},
  // "host" or "client" when the user has chosen a side; null follows the
  // platform, which is a PC for the host and the Deck for the client.
  role: null,
  // Start a stream with the engine's --performance-overlay flag and show
  // the stats card over it.
  statsOnStart: false,
  // Ask before ending a stream or quitting the game on the PC, since the game
  // may not have saved.
  confirmQuit: true,
  // When each game was last streamed, per PC and in milliseconds since the
  // epoch. This is the app's own record, so the library order works without
  // asking the PC anything.
  recent: {},
  // Each game's own stream quality choice, per PC: "handheld", "docked" or
  // "custom". A game with no entry follows the global preset and the dock.
  gamePresets: {},
  // Games pinned to the top of the library, per PC. A pinned game sits in the
  // Pinned row and sorts before the rest of the grid.
  pins: {},
  // Each game's own controller and input choices, per PC. A game with no
  // entry follows the PC's Input settings.
  gameInputs: {},
  // Each game's own launch command override, per PC. A game with no entry
  // streams under its own name.
  gameCommands: {},
};

let loaded = false;

function file() {
  return path.join(app.getPath('userData'), 'solstice.json');
}

function normalizePreset(values, defaults) {
  const source = values && typeof values === 'object' ? values : {};

  let resolution = String(source.resolution ?? defaults.resolution).trim().toLowerCase();
  const parts = resolution.split('x').map((part) => Number.parseInt(part, 10));
  if (parts.length !== 2 || !(parts[0] > 0) || !(parts[1] > 0)) {
    resolution = defaults.resolution;
  }

  const number = (key) => {
    const value = Number.parseInt(source[key] ?? defaults[key], 10);
    return Number.isFinite(value) && value > 0 ? value : defaults[key];
  };

  const codec = CODECS[String(source.videoCodec ?? defaults.videoCodec).trim().toLowerCase()];

  return {
    resolution,
    fps: number('fps'),
    bitrate: number('bitrate'),
    videoCodec: codec || defaults.videoCodec,
    hdr: typeof source.hdr === 'boolean' ? source.hdr : defaults.hdr,
  };
}

function get() {
  if (!loaded) {
    loaded = true;
    try {
      const stored = JSON.parse(fs.readFileSync(file(), 'utf8'));
      state.hosts = Array.isArray(stored.hosts)
        ? stored.hosts
          .filter((host) => host && typeof host === 'object')
          .map((host) => ({ ...host, input: normalizeInput(host.input) }))
        : [];
      state.hostId = typeof stored.hostId === 'string' ? stored.hostId : null;
      state.presetMode = isPresetMode(stored.presetMode) ? stored.presetMode : 'auto';
      state.presets = {
        handheld: normalizePreset(stored.presets?.handheld, DEFAULT_PRESETS.handheld),
        docked: normalizePreset(stored.presets?.docked, DEFAULT_PRESETS.docked),
        custom: normalizePreset(stored.presets?.custom, DEFAULT_PRESETS.custom),
      };
      state.games = stored.games && typeof stored.games === 'object' ? stored.games : {};
      state.art = stored.art && typeof stored.art === 'object' ? stored.art : {};
      state.gameIds = stored.gameIds && typeof stored.gameIds === 'object' ? stored.gameIds : {};
      state.role = stored.role === 'host' || stored.role === 'client' ? stored.role : null;
      state.statsOnStart = stored.statsOnStart === true;
      state.confirmQuit = stored.confirmQuit !== false;
      state.recent = normalizeRecent(stored.recent);
      state.gamePresets = normalizeGamePresets(stored.gamePresets);
      state.pins = normalizePins(stored.pins);
      state.gameInputs = normalizeGameInputs(stored.gameInputs);
      state.gameCommands = normalizeGameCommands(stored.gameCommands);
    } catch {
      // First run, or a file that is not readable: start clean rather than
      // refuse to open.
    }
  }
  if (!state.hosts.some((host) => host.id === state.hostId)) {
    state.hostId = state.hosts.length ? state.hosts[0].id : null;
  }
  return state;
}

function save() {
  try {
    fs.mkdirSync(path.dirname(file()), { recursive: true });
    fs.writeFileSync(file(), JSON.stringify(get(), null, 2), 'utf8');
    return true;
  } catch (error) {
    console.error('Solstice: could not save settings', error);
    diagnostics.record('settings', `Could not save the app settings: ${error.message}`);
    return false;
  }
}

// A backup of the settings the user can carry to another Deck: the saved PCs
// (with their input choices), the quality presets, each game's preset and
// input choices, the pins and the recent games.
function backupData() {
  const stored = get();
  return {
    format: 'solstice-backup',
    version: 1,
    exportedAt: new Date().toISOString(),
    hosts: stored.hosts,
    hostId: stored.hostId,
    presetMode: stored.presetMode,
    presets: stored.presets,
    recent: stored.recent,
    gamePresets: stored.gamePresets,
    gameInputs: stored.gameInputs,
    gameCommands: stored.gameCommands,
    pins: stored.pins,
  };
}

// Read a backup file back. Only a file that is plainly a Solstice backup is
// accepted; the settings are translated through the same normalisation the
// app uses on its own file, so nothing unexpected is stored.
function restoreBackup(raw) {
  let backup = raw;
  if (typeof raw === 'string') {
    try {
      backup = JSON.parse(raw);
    } catch {
      return { ok: false, message: 'That file is not a Solstice backup (it is not readable JSON).' };
    }
  }
  if (!backup || typeof backup !== 'object' || backup.format !== 'solstice-backup' || !Array.isArray(backup.hosts)) {
    return { ok: false, message: 'That file is not a Solstice backup. Choose a file saved with Save backup.' };
  }
  const stored = get();
  stored.hosts = backup.hosts
    .filter((host) => host && typeof host === 'object')
    .map((host) => ({ ...host, input: normalizeInput(host.input) }));
  stored.hostId = typeof backup.hostId === 'string' ? backup.hostId : null;
  stored.presetMode = isPresetMode(backup.presetMode) ? backup.presetMode : 'auto';
  stored.presets = {
    handheld: normalizePreset(backup.presets?.handheld, DEFAULT_PRESETS.handheld),
    docked: normalizePreset(backup.presets?.docked, DEFAULT_PRESETS.docked),
    custom: normalizePreset(backup.presets?.custom, DEFAULT_PRESETS.custom),
  };
  stored.recent = normalizeRecent(backup.recent);
  stored.gamePresets = normalizeGamePresets(backup.gamePresets);
  stored.pins = normalizePins(backup.pins);
  stored.gameInputs = normalizeGameInputs(backup.gameInputs);
  stored.gameCommands = normalizeGameCommands(backup.gameCommands);
  if (!stored.hosts.some((host) => host.id === stored.hostId)) {
    stored.hostId = stored.hosts.length ? stored.hosts[0].id : null;
  }
  save();
  return { ok: true };
}

function hosts() {
  return get().hosts;
}

function hostById(id) {
  return hosts().find((host) => host.id === id) || null;
}

function selectedHost() {
  return hostById(get().hostId);
}

function selectHost(id) {
  if (!hostById(id)) {
    return null;
  }
  get().hostId = id;
  save();
  return selectedHost();
}

// A PC is saved with a name of the user's choosing, because the address is
// what the engine needs while the name is what the library shows. Its MAC
// address is what wakes it when it is asleep, so it is kept alongside. The id
// the PC gave when it was found on the network tells it from any other PC when
// its address changes; one that was typed in gets it from the next search.
function upsertHost({ id, name, address, mac, uid }) {
  const cleanAddress = String(address || '').trim();
  const cleanName = String(name || '').trim() || cleanAddress;
  if (!cleanAddress) {
    return { ok: false, message: 'Enter your PC’s address first.' };
  }
  // A cleared field means "no address to wake", which is allowed; a mistyped
  // one is refused rather than saved as something that can never work.
  const typedMac = String(mac || '').trim();
  const cleanMac = typedMac ? wake.normalizeMac(typedMac) : '';
  if (typedMac && !cleanMac) {
    return { ok: false, message: 'That does not look like a MAC address. It should be six pairs, like 3C:7C:3F:1A:2B:9D.' };
  }

  const stored = get();
  const existing = id ? hostById(id) : null;
  const cleanUid = typeof uid === 'string' ? uid : '';
  if (existing) {
    // An address typed over may be another PC, so the id goes with the old one.
    existing.uid = cleanUid || (existing.address === cleanAddress ? existing.uid || '' : '');
    existing.name = cleanName;
    existing.address = cleanAddress;
    existing.mac = cleanMac;
    stored.hostId = existing.id;
  } else {
    stored.hosts.push({
      id: crypto.randomUUID(),
      name: cleanName,
      address: cleanAddress,
      mac: cleanMac,
      uid: cleanUid,
      app: 'Desktop',
      input: normalizeInput(),
    });
    stored.hostId = stored.hosts[stored.hosts.length - 1].id;
  }
  save();
  return { ok: true, host: selectedHost() };
}

// What a search found, set against the saved PCs. `answers` is the id that
// answered on each saved PC's own address ({ [host id]: uid or null }), which
// is how a PC that was typed in - by address or by name - is recognised.
// `saved` is the saved PC an entry is, and `moved` says that PC no longer
// answers where it was saved.
function matchFound(found, answers) {
  const seen = new Set(found.map((entry) => entry.uid));
  let changed = false;
  for (const host of hosts()) {
    const uid = answers[host.id];
    if (uid && uid !== host.uid && !seen.has(host.uid)) {
      host.uid = uid;
      changed = true;
    }
  }
  if (changed) {
    save();
  }
  return found.map((entry) => {
    const host = hosts().find((saved) => saved.uid === entry.uid);
    return {
      ...entry,
      saved: host ? host.id : null,
      moved: Boolean(host) && answers[host.id] !== entry.uid,
    };
  });
}

function removeHost(id) {
  const stored = get();
  stored.hosts = stored.hosts.filter((host) => host.id !== id);
  delete stored.games[id];
  delete stored.art[id];
  delete stored.gameIds[id];
  delete stored.recent[id];
  delete stored.gamePresets[id];
  delete stored.pins[id];
  delete stored.gameInputs[id];
  delete stored.gameCommands[id];
  if (stored.hostId === id) {
    stored.hostId = stored.hosts.length ? stored.hosts[0].id : null;
  }
  save();
}

function gamesFor(id) {
  const list = get().games[id];
  // Only what the PC actually offered: a remembered app that is gone from the
  // PC should not linger in the library as a tile that can only fail.
  return Array.isArray(list) ? list : [];
}

function setGames(id, names) {
  get().games[id] = names;
  save();
}

// The pictures to show, as addresses the window can load. One the engine has
// since cleared away is left out.
function artFor(id) {
  const entries = Object.entries(get().art[id] || {})
    .filter(([, file]) => typeof file === 'string' && fs.existsSync(file));
  return Object.fromEntries(entries.map(([name, file]) => [name, pathToFileURL(file).href]));
}

function setArt(id, { art, ids }) {
  if (hostById(id)) {
    get().art[id] = art;
    get().gameIds[id] = ids;
    save();
  }
}

// The game a PC means by a number, if it is one this app has seen.
function gameNumbered(id, number) {
  const entry = Object.entries(get().gameIds[id] || {}).find(([, value]) => value === number);
  return entry ? entry[0] : null;
}

// When each game was last streamed from here, for the PC's own games only.
function playedTimes(id) {
  return { ...(get().recent[id] || {}) };
}

function rememberApp(id, appName) {
  const host = hostById(id);
  if (host) {
    host.app = appName;
    save();
  }
}

// Remember when a game was last streamed from this app. The library then
// puts the most recently streamed games first, with no help from the PC.
function recordStreamed(id, appName) {
  const host = hostById(id);
  if (!host || !appName) {
    return;
  }
  host.app = appName;
  const stored = get();
  if (!stored.recent[id] || typeof stored.recent[id] !== 'object') {
    stored.recent[id] = {};
  }
  stored.recent[id][appName] = Date.now();
  save();
}

function playedGames(id) {
  return orderByPinned(gamesFor(id), get().recent[id] || {}, get().pins[id]);
}

function recentGames(id, limit = 5) {
  return recentByPlayed(gamesFor(id), get().recent[id] || {}, limit);
}

// When each game was last streamed from this app, per PC, in milliseconds
// since the epoch. A game that was never streamed has no entry.
function playedAt(id) {
  const entries = get().recent[id];
  return entries && typeof entries === 'object' ? { ...entries } : {};
}

// The Pinned row: only games the PC still offers and that are pinned, in the
// same order they sort in above the rest of the grid.
function pinnedGames(id) {
  const pins = Array.isArray(get().pins[id]) ? get().pins[id] : [];
  const games = gamesFor(id);
  return orderByPlayed(games.filter((name) => pins.includes(name)), get().recent[id] || {});
}

function setPinned(id, appName, pinned) {
  if (!hostById(id) || !appName) {
    return null;
  }
  const stored = get();
  const list = Array.isArray(stored.pins[id]) ? stored.pins[id] : [];
  const index = list.indexOf(appName);
  if (pinned) {
    if (index < 0) {
      list.push(appName);
    }
  } else if (index >= 0) {
    list.splice(index, 1);
  }
  stored.pins[id] = list;
  if (!list.length) {
    delete stored.pins[id];
  }
  save();
  return Boolean(pinned);
}

// Each PC keeps its own input choices, so moving between a desktop and a
// controller-heavy setup does not rewrite one shared setting.
function setHostInput(id, values) {
  const host = hostById(id);
  if (!host) {
    return null;
  }
  host.input = normalizeInput(values);
  save();
  return host.input;
}

function setPresets(mode, presets) {
  const stored = get();
  stored.presetMode = isPresetMode(mode) ? mode : 'auto';
  stored.presets = {
    handheld: normalizePreset(presets?.handheld, stored.presets.handheld),
    docked: normalizePreset(presets?.docked, stored.presets.docked),
    custom: normalizePreset(presets?.custom, stored.presets.custom),
  };
  save();
  return stored;
}

// Null in automatic mode: nothing is passed to the engine, so its own saved
// stream settings apply.
function streamingPreset() {
  const stored = get();
  return stored.presetMode === 'auto' ? null : stored.presets[stored.presetMode];
}

// One game's own stream quality choice, per PC: only a real Handheld, Docked
// or Custom choice is stored, so Automatic (no choice) follows the global
// preset and the dock.
function gamePresetsFor(id) {
  const entries = get().gamePresets[id];
  return entries && typeof entries === 'object' ? { ...entries } : {};
}

function gamePreset(id, appName) {
  const mode = get().gamePresets[id]?.[appName];
  return isPresetMode(mode) ? mode : null;
}

function setGamePreset(id, appName, mode) {
  if (!hostById(id) || !appName) {
    return null;
  }
  const stored = get();
  if (!isPresetMode(mode)) {
    if (stored.gamePresets[id]) {
      delete stored.gamePresets[id][appName];
      if (!Object.keys(stored.gamePresets[id]).length) {
        delete stored.gamePresets[id];
      }
    }
    save();
    return 'auto';
  }
  if (!stored.gamePresets[id] || typeof stored.gamePresets[id] !== 'object') {
    stored.gamePresets[id] = {};
  }
  stored.gamePresets[id][appName] = mode;
  save();
  return mode;
}

// The quality flags a game streams with: its own choice when it has one,
// otherwise the global preset (null in automatic mode).
function streamingPresetFor(id, appName) {
  const own = gamePreset(id, appName);
  if (own) {
    return get().presets[own];
  }
  return streamingPreset();
}

// One game's own controller and input choices, per PC: a game with no entry
// follows the PC's Input settings.
function gameInputsFor(id) {
  const entries = get().gameInputs[id];
  return entries && typeof entries === 'object' ? { ...entries } : {};
}

function gameInput(id, appName) {
  const entry = get().gameInputs[id]?.[appName];
  return entry && typeof entry === 'object' ? normalizeInput(entry) : null;
}

// Save this game's own input choices, or clear them with null so the game
// follows the PC's Input settings again.
function setGameInput(id, appName, values) {
  if (!hostById(id) || !appName) {
    return null;
  }
  const stored = get();
  if (values === null || values === undefined) {
    if (stored.gameInputs[id]) {
      delete stored.gameInputs[id][appName];
      if (!Object.keys(stored.gameInputs[id]).length) {
        delete stored.gameInputs[id];
      }
    }
    save();
    return null;
  }
  if (!stored.gameInputs[id] || typeof stored.gameInputs[id] !== 'object') {
    stored.gameInputs[id] = {};
  }
  stored.gameInputs[id][appName] = normalizeInput(values);
  save();
  return stored.gameInputs[id][appName];
}

// The input choices a game streams with: its own when it has one, otherwise
// the PC's Input settings.
function streamingInput(hostInput, ownInput) {
  return ownInput && typeof ownInput === 'object'
    ? normalizeInput(ownInput)
    : normalizeInput(hostInput);
}

// One game's own launch command, per PC: null when the game streams under its
// own name.
function gameCommandsFor(id) {
  const entries = get().gameCommands[id];
  return entries && typeof entries === 'object' ? { ...entries } : {};
}

function gameCommand(id, appName) {
  const command = get().gameCommands[id]?.[appName];
  return typeof command === 'string' && command.trim() ? command.trim() : null;
}

// Save this game's own launch command, or clear it with null or an empty
// string so the app sends the game's name again.
function setGameCommand(id, appName, command) {
  if (!hostById(id) || !appName) {
    return null;
  }
  const stored = get();
  const clean = typeof command === 'string' ? command.trim() : '';
  if (!clean) {
    if (stored.gameCommands[id]) {
      delete stored.gameCommands[id][appName];
      if (!Object.keys(stored.gameCommands[id]).length) {
        delete stored.gameCommands[id];
      }
    }
    save();
    return null;
  }
  if (!stored.gameCommands[id] || typeof stored.gameCommands[id] !== 'object') {
    stored.gameCommands[id] = {};
  }
  stored.gameCommands[id][appName] = clean;
  save();
  return clean;
}

// The launch command a game streams with: its own override when it has one,
// otherwise its name as the PC's app list gives it.
function streamingCommand(appName, override) {
  const own = typeof override === 'string' ? override.trim() : '';
  return own || appName;
}

module.exports = {
  get,
  save,
  backupData,
  restoreBackup,
  hosts,
  hostById,
  selectedHost,
  selectHost,
  upsertHost,
  matchFound,
  removeHost,
  gamesFor,
  setGames,
  artFor,
  setArt,
  gameNumbered,
  playedTimes,
  rememberApp,
  recordStreamed,
  playedGames,
  recentGames,
  playedAt,
  pinnedGames,
  setPinned,
  orderByPlayed,
  recentByPlayed,
  orderByPinned,
  normalizePins,
  setHostInput,
  normalizeInput,
  setPresets,
  streamingPreset,
  normalizeGamePresets,
  normalizeGameInputs,
  gameModeFor,
  gamePresetsFor,
  gamePreset,
  setGamePreset,
  streamingPresetFor,
  gameInputsFor,
  gameInput,
  setGameInput,
  streamingInput,
  normalizeGameCommands,
  gameCommandsFor,
  gameCommand,
  setGameCommand,
  streamingCommand,
};
