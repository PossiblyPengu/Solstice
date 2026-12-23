'use strict';

// Steam library shortcuts. Steam keeps them in shortcuts.vdf, a binary
// KeyValues file in each user's Steam folder. Writing it directly is how a
// standalone app can put a tile in the Steam library: there is no API a
// program outside Steam can call to do it.
//
// The file is one map named "shortcuts" whose numbered children are the
// shortcuts. Every value is a type byte, a null-terminated key and its value:
// 0x00 a map, 0x01 a string, 0x02 a 32-bit integer, 0x03 a float, 0x07 a
// 64-bit integer, and 0x08 the end of the current map. Everything already
// in the file keeps its type and value, so shortcuts the user made by hand
// come out unchanged.
//
// Steam holds shortcuts.vdf in memory while it runs and rewrites it on exit,
// so the file has to be written while Steam is closed (or Steam restarted
// after writing when it is not running).

const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const PREFIX = 'Solstice: ';
const HOST_FLAG = '--solstice-host=';
const APP_FLAG = '--solstice-app=';

// ---- binary KeyValues ----------------------------------------------------

function parseShortcuts(buffer) {
  let offset = 0;
  const readString = () => {
    const end = buffer.indexOf(0, offset);
    if (end < 0) {
      throw new Error('Unterminated string');
    }
    const value = buffer.slice(offset, end).toString('utf8');
    offset = end + 1;
    return value;
  };
  const readMap = () => {
    const map = {};
    while (offset < buffer.length) {
      const type = buffer[offset];
      offset += 1;
      if (type === 0x08) {
        return map;
      }
      const key = readString();
      if (type === 0x00) {
        map[key] = { type: 0, value: readMap() };
      } else if (type === 0x01) {
        map[key] = { type: 1, value: readString() };
      } else if (type === 0x02) {
        if (offset + 4 > buffer.length) {
          throw new Error('Truncated integer');
        }
        map[key] = { type: 2, value: buffer.readUInt32LE(offset) };
        offset += 4;
      } else if (type === 0x03) {
        if (offset + 4 > buffer.length) {
          throw new Error('Truncated float');
        }
        map[key] = { type: 3, value: buffer.readFloatLE(offset) };
        offset += 4;
      } else if (type === 0x07) {
        if (offset + 8 > buffer.length) {
          throw new Error('Truncated 64-bit integer');
        }
        map[key] = { type: 7, value: buffer.readBigUInt64LE(offset) };
        offset += 8;
      } else {
        throw new Error(`Unknown type ${type}`);
      }
    }
    throw new Error('Missing map end');
  };

  if (!buffer || buffer.length === 0) {
    return {};
  }
  const type = buffer[offset];
  offset += 1;
  if (type !== 0x00) {
    throw new Error('Not a shortcuts map');
  }
  const root = readString();
  if (root !== 'shortcuts') {
    throw new Error('Not a shortcuts map');
  }
  const entries = {};
  for (const [key, field] of Object.entries(readMap())) {
    if (!field || field.type !== 0) {
      throw new Error('Shortcut is not a map');
    }
    entries[key] = field.value;
  }
  return entries;
}

function serializeShortcuts(entries) {
  const parts = [];
  const zero = Buffer.from([0]);
  const pushString = (value) => {
    parts.push(Buffer.from(String(value), 'utf8'), zero);
  };
  const pushField = (key, field) => {
    if (!field || typeof field !== 'object') {
      throw new Error(`Bad field ${key}`);
    }
    parts.push(Buffer.from([field.type]));
    pushString(key);
    if (field.type === 0) {
      writeMap(field.value || {});
    } else if (field.type === 1) {
      pushString(field.value);
    } else if (field.type === 2) {
      const value = Buffer.alloc(4);
      value.writeUInt32LE(Number(field.value) >>> 0);
      parts.push(value);
    } else if (field.type === 3) {
      const value = Buffer.alloc(4);
      value.writeFloatLE(Number(field.value));
      parts.push(value);
    } else if (field.type === 7) {
      const value = Buffer.alloc(8);
      value.writeBigUInt64LE(BigInt(field.value));
      parts.push(value);
    } else {
      throw new Error(`Unknown type ${field.type}`);
    }
  };
  const writeMap = (map) => {
    for (const [key, field] of Object.entries(map)) {
      pushField(key, field);
    }
    parts.push(Buffer.from([0x08]));
  };

  parts.push(Buffer.from([0x00]));
  pushString('shortcuts');
  for (const [key, entry] of Object.entries(entries || {})) {
    if (!entry || typeof entry !== 'object') {
      throw new Error(`Bad shortcut ${key}`);
    }
    parts.push(Buffer.from([0x00]));
    pushString(key);
    writeMap(entry);
  }
  parts.push(Buffer.from([0x08]));
  return Buffer.concat(parts);
}

// ---- one shortcut --------------------------------------------------------

function entryString(entry, key) {
  const field = entry && entry[key];
  return field && field.type === 1 && typeof field.value === 'string' ? field.value : '';
}

function setString(entry, key, value) {
  entry[key] = { type: 1, value: String(value) };
}

function setInt(entry, key, value) {
  entry[key] = { type: 2, value: Number(value) >>> 0 };
}

let crcTable = null;

function crc32(text) {
  if (!crcTable) {
    crcTable = new Uint32Array(256);
    for (let n = 0; n < 256; n += 1) {
      let c = n;
      for (let k = 0; k < 8; k += 1) {
        c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
      }
      crcTable[n] = c >>> 0;
    }
  }
  let crc = 0xffffffff;
  const bytes = Buffer.from(String(text), 'utf8');
  for (const byte of bytes) {
    crc = crcTable[(crc ^ byte) & 0xff] ^ (crc >>> 8);
  }
  return (crc ^ 0xffffffff) >>> 0;
}

// Steam's non-Steam shortcut app id: the high bit marks the range Steam
// reserves for shortcuts, and the rest names this executable and this title.
function shortcutAppId(exe, name) {
  return (crc32(`${exe}${name}`) | 0x80000000) >>> 0;
}

function encodeApp(appName) {
  return Buffer.from(String(appName), 'utf8').toString('base64url');
}

function decodeApp(value) {
  try {
    return Buffer.from(String(value), 'base64url').toString('utf8');
  } catch {
    return '';
  }
}

function readShortcutInfo(entry) {
  const launch = entryString(entry, 'LaunchOptions');
  const hostMatch = /(?:^|\s)--solstice-host=([^\s"']+)/.exec(launch);
  const appMatch = /(?:^|\s)--solstice-app=([^\s"']+)/.exec(launch);
  if (!hostMatch || !appMatch) {
    return null;
  }
  const appName = decodeApp(appMatch[1]);
  if (!appName) {
    return null;
  }
  return { hostId: hostMatch[1], appName };
}

function makeEntry({ exe, name, launchOptions }) {
  const entry = {};
  setInt(entry, 'appid', shortcutAppId(exe, name));
  setString(entry, 'AppName', name);
  setString(entry, 'Exe', exe);
  setString(entry, 'StartDir', path.dirname(exe));
  setString(entry, 'Icon', '');
  setString(entry, 'ShortcutPath', '');
  setString(entry, 'LaunchOptions', launchOptions);
  setInt(entry, 'IsHidden', 0);
  setInt(entry, 'AllowDesktopConfig', 1);
  setInt(entry, 'AllowOverlay', 1);
  setInt(entry, 'OpenVR', 0);
  setInt(entry, 'Devkit', 0);
  setString(entry, 'DevkitGameID', '');
  setInt(entry, 'DevkitOverrideAppID', 0);
  setInt(entry, 'LastPlayTime', 0);
  setString(entry, 'FlatpakAppID', '');
  entry.tags = { type: 0, value: {} };
  return entry;
}

// Add the game's shortcut, or update the one that already points at this PC
// and game. Matching is done by the arguments the shortcut passes, so a
// renamed title does not turn into a second tile.
function upsertShortcut(entries, { hostId, appName, exe }) {
  const name = `${PREFIX}${appName}`;
  const launchOptions = `${HOST_FLAG}${hostId} ${APP_FLAG}${encodeApp(appName)}`;
  const appid = shortcutAppId(exe, name);
  const map = entries && typeof entries === 'object' ? entries : {};

  let existingKey = null;
  for (const [key, entry] of Object.entries(map)) {
    const info = readShortcutInfo(entry);
    if (info && info.hostId === hostId && info.appName === appName) {
      existingKey = key;
      break;
    }
  }

  if (existingKey !== null) {
    const entry = map[existingKey];
    setInt(entry, 'appid', appid);
    setString(entry, 'AppName', name);
    setString(entry, 'Exe', exe);
    setString(entry, 'StartDir', path.dirname(exe));
    setString(entry, 'LaunchOptions', launchOptions);
    return { entries: map, updated: true, appid, name };
  }

  const numeric = Object.keys(map).map(Number).filter(Number.isInteger);
  const index = numeric.length ? Math.max(...numeric) + 1 : 0;
  map[String(index)] = makeEntry({ exe, name, launchOptions });
  return { entries: map, updated: false, appid, name };
}

// Removing a PC takes the shortcuts it created with it: each one carries its
// PC's id in its launch arguments.
function removeHostShortcuts(entries, hostId) {
  const kept = {};
  let removed = 0;
  let index = 0;
  for (const entry of Object.values(entries || {})) {
    const info = readShortcutInfo(entry);
    if (info && info.hostId === hostId) {
      removed += 1;
      continue;
    }
    kept[String(index)] = entry;
    index += 1;
  }
  return { entries: kept, removed };
}

// ---- the Steam folder ----------------------------------------------------

function steamRoots() {
  const home = os.homedir();
  if (process.platform === 'linux') {
    return [
      path.join(home, '.local', 'share', 'Steam'),
      path.join(home, '.steam', 'steam'),
      path.join(home, '.var', 'app', 'com.valvesoftware.Steam', '.local', 'share', 'Steam'),
    ];
  }
  if (process.platform === 'win32') {
    const programFiles = process.env['ProgramFiles(x86)'] || process.env.ProgramFiles || 'C:\\Program Files (x86)';
    const local = process.env.LOCALAPPDATA;
    return [
      path.join(programFiles, 'Steam'),
      ...(local ? [path.join(local, 'Steam')] : []),
    ];
  }
  return [];
}

// Steam keeps one userdata folder per account; the active one is the account
// whose localconfig.vdf changed most recently, which is what Steam itself
// updates on every launch.
function findShortcutsFile() {
  for (const root of steamRoots()) {
    const userdata = path.join(root, 'userdata');
    let dirs;
    try {
      dirs = fs.readdirSync(userdata, { withFileTypes: true }).filter((entry) => entry.isDirectory());
    } catch {
      continue;
    }
    let best = null;
    for (const dir of dirs) {
      const config = path.join(userdata, dir.name, 'config');
      let mtime = -1;
      try {
        mtime = fs.statSync(path.join(config, 'localconfig.vdf')).mtimeMs;
      } catch {
        mtime = -1;
      }
      if (!best || mtime > best.mtime) {
        best = { mtime, file: path.join(config, 'shortcuts.vdf') };
      }
    }
    if (best) {
      return best.file;
    }
  }
  return null;
}

function appExecutable() {
  if (process.platform === 'linux' && process.env.APPIMAGE) {
    return process.env.APPIMAGE;
  }
  return process.execPath;
}

function readFileEntries(file) {
  let buffer;
  try {
    buffer = fs.readFileSync(file);
  } catch {
    return {};
  }
  return parseShortcuts(buffer);
}

function writeFileEntries(file, entries) {
  fs.mkdirSync(path.dirname(file), { recursive: true });
  try {
    fs.copyFileSync(file, `${file}.solstice-backup`);
  } catch {
    // First shortcut: there is no earlier file to keep.
  }
  const temporary = `${file}.solstice-tmp`;
  fs.writeFileSync(temporary, serializeShortcuts(entries));
  fs.renameSync(temporary, file);
}

function addGameToSteam({ hostId, appName }) {
  const id = String(hostId || '');
  const name = String(appName || '');
  if (!id || !name) {
    return { ok: false, message: 'Pick a game first.' };
  }
  const file = findShortcutsFile();
  if (!file) {
    return { ok: false, message: 'Steam was not found on this machine.' };
  }
  let entries;
  try {
    entries = readFileEntries(file);
  } catch {
    return { ok: false, message: 'Steam’s shortcuts file could not be read.' };
  }
  const result = upsertShortcut(entries, { hostId: id, appName: name, exe: appExecutable() });
  try {
    writeFileEntries(file, result.entries);
  } catch {
    return { ok: false, message: 'Steam’s shortcuts file could not be written.' };
  }
  return { ok: true, updated: result.updated, name: result.name, appid: result.appid };
}

function removeShortcutsForHost(hostId) {
  const id = String(hostId || '');
  if (!id) {
    return { ok: true, removed: 0 };
  }
  const file = findShortcutsFile();
  if (!file) {
    return { ok: true, removed: 0 };
  }
  let entries;
  try {
    entries = readFileEntries(file);
  } catch {
    return { ok: false, removed: 0, message: 'Steam’s shortcuts file could not be read.' };
  }
  const result = removeHostShortcuts(entries, id);
  if (!result.removed) {
    return { ok: true, removed: 0 };
  }
  try {
    writeFileEntries(file, result.entries);
  } catch {
    return { ok: false, removed: 0, message: 'Steam’s shortcuts file could not be written.' };
  }
  return { ok: true, removed: result.removed };
}

module.exports = {
  parseShortcuts,
  serializeShortcuts,
  shortcutAppId,
  readShortcutInfo,
  upsertShortcut,
  removeHostShortcuts,
  findShortcutsFile,
  addGameToSteam,
  removeShortcutsForHost,
};
