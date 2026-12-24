'use strict';

// Games for emulators, each started in its emulator:
//
//   RetroArch   its own playlists, which name the core for every game
//   ScummVM     its own list
//   the others  the folders set up in them, and folders called "roms"
//
// A file is only taken for a game when it is clear which emulator is meant: by
// its kind, by the folder set up in the emulator, or by the name of the system
// on a folder above it. How each one is started is what its makers document.

const fs = require('node:fs/promises');
const path = require('node:path');
const { each } = require('./programs');

const SWITCH = ['switch', 'nintendo switch', 'ns'];
const N3DS = ['3ds', 'n3ds', 'nintendo 3ds'];
const SNES = ['snes', 'sfc', 'snesna', 'super nintendo', 'super famicom'];
const N64 = ['n64', 'nintendo 64'];

//   only     kinds of files that are its alone
//   also     kinds others use as well: only in its own folders
//   systems  what folders for its games are called
const EMULATORS = [
  { name: 'Dolphin', exe: /^dolphin\.exe$/i, args: (file) => `-b -e "${file}"`, only: ['gcm', 'gcz', 'rvz', 'wbfs', 'wia', 'tgc'], also: ['iso', 'ciso', 'wad', 'm3u'], systems: ['gc', 'gamecube', 'ngc', 'wii', 'nintendo gamecube', 'nintendo wii'], folders: dolphinFolders },
  { name: 'PCSX2', exe: /^pcsx2-qt\w*(-avx2)?\.exe$/i, args: (file) => `-batch -fullscreen -- "${file}"`, only: ['zso'], also: ['iso', 'chd', 'cso', 'mdf'], systems: ['ps2', 'playstation 2', 'sony playstation 2'], folders: (own, places) => gameList(own, places, 'PCSX2', path.join('inis', 'PCSX2.ini')) },
  { name: 'DuckStation', exe: /^duckstation-qt.*\.exe$/i, args: (file) => `-batch -fullscreen -- "${file}"`, only: ['pbp'], also: ['cue', 'chd', 'iso', 'img', 'm3u', 'ecm', 'mds'], systems: ['psx', 'ps1', 'playstation', 'sony playstation'], folders: (own, places) => gameList(own, places, 'DuckStation', 'settings.ini') },
  { name: 'PPSSPP', exe: /^ppssppwindows(64)?\.exe$/i, args: (file) => `"${file}" --pause-menu-exit --fullscreen`, only: [], also: ['iso', 'cso', 'pbp', 'chd'], systems: ['psp', 'playstation portable', 'sony psp'] },
  { name: 'RPCS3', exe: /^rpcs3\.exe$/i, args: (file) => `"${file}"`, only: [], also: [], systems: [], games: rpcs3Games },
  { name: 'Cemu', exe: /^cemu\.exe$/i, args: (file) => `-g "${file}" -f`, only: ['wud', 'wux', 'wua', 'rpx'], also: [], systems: [] },
  { name: 'Ryujinx', exe: /^ryujinx(\.ava)?\.exe$/i, args: (file) => `--fullscreen "${file}"`, only: ['xci', 'nsp'], also: [], systems: SWITCH },
  { name: 'Eden', exe: /^eden\.exe$/i, args: (file) => `-f -g "${file}"`, only: ['xci', 'nsp'], also: [], systems: SWITCH },
  { name: 'Citron', exe: /^(citron|yuzu|suyu|sudachi)\.exe$/i, args: (file) => `"${file}"`, only: ['xci', 'nsp'], also: [], systems: SWITCH },
  { name: 'Azahar', exe: /^(azahar|lime3ds|citra-qt)\.exe$/i, args: (file) => `"${file}"`, only: ['3ds', '3dsx', 'cci', 'cxi'], also: [], systems: N3DS },
  { name: 'melonDS', exe: /^melonds\.exe$/i, args: (file) => `"${file}" -f`, only: ['nds'], also: ['zip'], systems: ['nds', 'ds', 'nintendo ds'] },
  { name: 'mGBA', exe: /^mgba\.exe$/i, args: (file) => `"${file}"`, only: ['gba', 'gbc', 'gb'], also: ['zip', '7z'], systems: ['gba', 'gbc', 'gb', 'game boy', 'game boy color', 'game boy advance'] },
  { name: 'Snes9x', exe: /^snes9x.*\.exe$/i, args: (file) => `"${file}" -fullscreen`, only: ['sfc', 'smc'], also: ['zip'], systems: SNES },
  { name: 'bsnes', exe: /^bsnes\.exe$/i, args: (file) => `--fullscreen "${file}"`, only: ['sfc', 'smc'], also: ['zip', '7z'], systems: SNES },
  { name: 'RMG', exe: /^rmg\.exe$/i, args: (file) => `--fullscreen --quit-after-emulation "${file}"`, only: ['n64', 'z64', 'v64'], also: ['zip'], systems: N64 },
  { name: 'Project64', exe: /^project64\.exe$/i, args: (file) => `"${file}"`, only: ['n64', 'z64', 'v64'], also: ['zip', '7z'], systems: N64 },
  { name: 'Flycast', exe: /^flycast\.exe$/i, args: (file) => `"${file}"`, only: ['gdi', 'cdi'], also: ['chd', 'cue'], systems: ['dreamcast', 'dc', 'sega dreamcast'] },
  { name: 'xemu', exe: /^xemu\.exe$/i, args: (file) => `-dvd_path "${file}" -full-screen`, only: ['xiso'], also: ['iso'], systems: ['xbox', 'microsoft xbox'] },
  { name: 'Xenia', exe: /^xenia(_canary|_edge)?\.exe$/i, args: (file) => `"${file}"`, only: ['xex'], also: ['iso', 'zar'], systems: ['xbox360', 'xbox 360', 'x360', 'microsoft xbox 360'] },
];
const RETROARCH = /^retroarch\.exe$/i;
const SCUMMVM = /^scummvm\.exe$/i;

// Any other one is still not a game itself.
const OTHERS = /^(bizhawk|emuhawk|epsxe|pcsx2(x64.*)?|pcsxr.*|no\$gba|desmume.*|visualboyadvance.*|vba.*|mesen.*|fceux.*|nestopia.*|higan|ares|mame\w*|fbneo\w*|redream|vita3k|shadps4.*|simple64.*|mupen64.*|m64py|kega.*|fusion|blastem|stella|dosbox.*|cxbx.*|teknoparrot\w*|supermodel|yabause|mednafen|play|retrobat|emulationstation|es-de|emudeck|launchbox)\.exe$/i;

const isEmulator = (name) => RETROARCH.test(name) || SCUMMVM.test(name) || OTHERS.test(name) || EMULATORS.some(({ exe }) => exe.test(name));

const lower = (text) => text.toLowerCase();
const read = (file) => fs.readFile(file, 'utf8').then((text) => text.replace(/^\uFEFF/, '')).catch(() => '');
const exists = (file) => fs.stat(file).then(() => true, () => false);

// [section] and key = value, in order: a key can be there more than once.
function parseIni(text) {
  const entries = [];
  let section = '';
  for (const line of text.split(/\r?\n/)) {
    const head = /^\s*\[(.+)\]\s*$/.exec(line);
    const pair = /^\s*([^=;#]+?)\s*=\s*(.*?)\s*$/.exec(line);
    if (head) {
      section = head[1];
    } else if (pair) {
      entries.push({ section, key: pair[1], value: pair[2] });
    }
  }
  return entries;
}

// ---- where the emulators' own settings say the games are -----------------

// PCSX2 and DuckStation share theirs: beside the program when there is a
// portable.txt, and otherwise in Documents or, newer, the user's data.
async function gameList(own, places, name, file) {
  const candidates = [own, path.join(places.documents || own, name), path.join(places.local || own, name)];
  for (const folder of candidates) {
    const entries = parseIni(await read(path.join(folder, file)));
    if (entries.length) {
      return entries.filter(({ section, key, value }) => section === 'GameList' && /^(Recursive)?Paths$/.test(key) && value).map(({ value }) => value);
    }
  }
  return [];
}

async function dolphinFolders(own, places) {
  const candidates = [path.join(own, 'User'), places.dolphin, path.join(places.documents || own, 'Dolphin Emulator'), path.join(places.roaming || own, 'Dolphin Emulator')];
  for (const folder of candidates.filter(Boolean)) {
    const entries = parseIni(await read(path.join(folder, 'Config', 'Dolphin.ini')));
    if (entries.length) {
      return entries.filter(({ section, key, value }) => section === 'General' && /^ISOPath\d+$/.test(key) && value).map(({ value }) => value);
    }
  }
  return [];
}

// ---- lists the emulators keep themselves -----------------------------------

async function retroArchGames(program) {
  const own = path.dirname(program);
  const setting = parseIni(await read(path.join(own, 'retroarch.cfg'))).find(({ key }) => key === 'playlist_directory')?.value.replace(/^"|"$/g, '');
  // Its paths can start with a colon, for the folder it is in itself.
  const expand = (file) => path.resolve(own, String(file).replace(/^:[\\/]?/, () => own + path.sep));
  const folder = setting && setting !== 'default' ? expand(setting) : path.join(own, 'playlists');
  const games = [];
  for (const file of (await fs.readdir(folder).catch(() => [])).filter((name) => /\.lpl$/i.test(name))) {
    let list;
    try {
      list = JSON.parse(await read(path.join(folder, file)));
    } catch {
      continue; // Damaged, or from before 2019 when they were plain lines.
    }
    const named = (core) => (core && core !== 'DETECT' ? expand(core) : null);
    for (const item of Array.isArray(list?.items) ? list.items : []) {
      const core = named(item?.core_path) || named(list.default_core_path);
      if (!item?.path || !core || /[%"]/.test(item.path + core)) {
        continue;
      }
      const rom = expand(item.path);
      // A file inside an archive is written after a #.
      if (await exists(rom.replace(/(\.(?:zip|7z))#.*$/i, '$1')) && await exists(core)) {
        games.push({ file: rom, name: item.label || path.basename(rom).replace(/\.[^.]+$/, ''), args: `-f -L "${core}" "${rom}"` });
      }
    }
  }
  return games;
}

async function scummGames(program, places) {
  const own = path.dirname(program);
  const text = await read(path.join(own, 'scummvm.ini')) || await read(path.join(places.roaming || own, 'ScummVM', 'scummvm.ini'));
  const targets = new Map();
  for (const { section, key, value } of parseIni(text)) {
    targets.set(section, { ...targets.get(section), [key]: value });
  }
  const games = [];
  for (const [target, { gameid, description, path: folder }] of targets) {
    if (gameid && folder && /^[\w-]+$/.test(target) && await exists(path.resolve(own, folder))) {
      games.push({ file: path.join(path.resolve(own, folder), target), name: String(description || target).replace(/ \([^()]*\)$/, ''), args: `-f ${target}` });
    }
  }
  return games;
}

// The title in a PlayStation 3 game's PARAM.SFO: a table of keys, each with
// where its text is. Updates and saved data are listed like games.
function parseSfo(data) {
  const values = {};
  if (data.length < 20 || data.readUInt32LE(0) !== 0x46535000) {
    return values;
  }
  const keys = data.readUInt32LE(8);
  const texts = data.readUInt32LE(12);
  for (let i = 0; i < data.readUInt32LE(16); i += 1) {
    const at = 20 + i * 16;
    const key = data.toString('latin1', keys + data.readUInt16LE(at)).split('\0')[0];
    const from = texts + data.readUInt32LE(at + 12);
    values[key] = data.toString('utf8', from, from + data.readUInt32LE(at + 4)).split('\0')[0];
  }
  return values;
}

async function rpcs3Games(program, places, romFolders) {
  const own = path.dirname(program);
  const systems = (await Promise.all(romFolders.map(async (folder) => (await fs.readdir(folder).catch(() => []))
    .filter((name) => /^(ps3|playstation 3|sony playstation 3)$/i.test(name)).map((name) => path.join(folder, name))))).flat();
  const games = [];
  for (const folder of [path.join(own, 'dev_hdd0', 'game'), path.join(own, 'games'), ...systems]) {
    for (const name of await fs.readdir(folder).catch(() => [])) {
      for (const game of [path.join(folder, name), path.join(folder, name, 'PS3_GAME')]) {
        const file = path.join(game, 'USRDIR', 'EBOOT.BIN');
        if (await exists(file)) {
          let about = {};
          try {
            about = parseSfo(await fs.readFile(path.join(game, 'PARAM.SFO')));
          } catch {
            // Named after its folder, then.
          }
          if (!['GD', '2D', 'PP'].includes(about.CATEGORY)) {
            games.push({ file, name: about.TITLE || name });
          }
        }
      }
    }
  }
  return games;
}

// ---- game files ------------------------------------------------------------

// "Legend of Zelda, The - Wind Waker (USA) (Rev 1)" the way it is said.
function romName(file) {
  let name = path.basename(file).replace(/\.[^.]+$/, '');
  if (/\.rpx$/i.test(file) && /^code$/i.test(path.basename(path.dirname(file)))) {
    name = path.basename(path.dirname(path.dirname(file)));
  }
  const plain = name.replace(/\s*[([{][^\])}]*[\])}]/g, '').replace(/_/g, ' ')
    .replace(/^(.+?), (The|A|An|Der|Die|Das|Le|La|Les|El|Los)\b/, '$2 $1')
    .replace(/\s+/g, ' ').trim();
  return plain || name;
}

const kind = (file) => lower(path.extname(file).slice(1));

// Every file below a folder, the folders level by level.
async function filesBelow(root, depth, until) {
  const files = [];
  let level = [root];
  for (let left = depth; level.length && left >= 0 && Date.now() < until; left -= 1) {
    const next = [];
    await each(level, async (folder) => {
      for (const entry of await fs.readdir(folder, { withFileTypes: true }).catch(() => [])) {
        if (entry.isDirectory()) {
          next.push(path.join(folder, entry.name));
        } else if (entry.isFile()) {
          files.push(path.join(folder, entry.name));
        }
      }
    });
    level = next;
  }
  return files;
}

// What lists other files stands for them: the discs of one game.
async function withoutParts(files) {
  const parts = new Set();
  await each(files.filter((file) => /\.(m3u|cue|gdi)$/i.test(file)), async (file) => {
    const text = await read(file);
    const names = /\.m3u$/i.test(file) ? text.split(/\r?\n/).filter((line) => line && !line.startsWith('#'))
      : [...text.matchAll(/"([^"]+)"/g)].map(([, name]) => name);
    names.forEach((name) => parts.add(lower(path.resolve(path.dirname(file), name.trim()))));
  });
  return files.filter((file) => !parts.has(lower(file)));
}

// { programs, places, romFolders } -> [{ emulator, program, file, name, args }]
//   programs    the emulators that were found
//   places      where Windows keeps what: documents, local, roaming
//   romFolders  folders with files for any of them
async function find({ programs, places = {}, romFolders = [], until = Date.now() + 15000 }) {
  const games = new Map();
  const add = (emulator, program, { file, name, args }) => {
    if (!games.has(lower(file)) && !/"/.test(file)) {
      games.set(lower(file), { emulator, program, file, name, args });
    }
  };

  for (const program of programs) {
    const exe = path.basename(program);
    if (RETROARCH.test(exe)) {
      (await retroArchGames(program)).forEach((game) => add('RetroArch', program, game));
    } else if (SCUMMVM.test(exe)) {
      (await scummGames(program, places)).forEach((game) => add('ScummVM', program, game));
    }
  }

  const ready = EMULATORS.map((emulator) => ({ ...emulator, program: programs.find((program) => emulator.exe.test(path.basename(program))) }))
    .filter(({ program }) => program);
  for (const emulator of ready) {
    const { name, program, args } = emulator;
    if (emulator.games) {
      (await emulator.games(program, places, romFolders)).forEach((game) => add(name, program, { ...game, args: args(game.file) }));
    }
    const folders = emulator.folders ? await emulator.folders(path.dirname(program), places) : [];
    for (const folder of folders.filter((one) => path.isAbsolute(one))) {
      for (const file of await withoutParts(await filesBelow(folder, 3, until))) {
        if ([...emulator.only, ...emulator.also].includes(kind(file))) {
          add(name, program, { file, name: romName(file), args: args(file) });
        }
      }
    }
  }
  if (ready.length) {
    for (const folder of romFolders) {
      for (const file of await withoutParts(await filesBelow(folder, 4, until))) {
        const above = path.relative(folder, path.dirname(file)).split(path.sep).map((name) => lower(name).replace(/[_-]+/g, ' '));
        // An update or an add-on for a game is a file like the game itself.
        const partOf = /\[(upd|update|dlc)\b|\[v(?!0+\])\d+\]/i.test(path.basename(file));
        const emulator = !partOf && (ready.find(({ only }) => only.includes(kind(file)))
          || ready.find(({ also, systems }) => also.includes(kind(file)) && systems.some((system) => above.includes(system))));
        if (emulator) {
          add(emulator.name, emulator.program, { file, name: romName(file), args: emulator.args(file) });
        }
      }
    }
  }
  return [...games.values()];
}

module.exports = { find, isEmulator, parseIni, parseSfo, romName, NAMES: ['RetroArch', 'ScummVM', ...EMULATORS.map(({ name }) => name)] };
