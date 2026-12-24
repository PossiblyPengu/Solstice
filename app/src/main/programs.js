'use strict';

// Games no launcher lists: from an installer or a disc, unpacked into a folder,
// from a shop whose launcher Solstice doesn't read, or made at home. They leave
// traces all the same, and those are what is looked at here:
//
//   shortcuts   the Start menu, the desktop, and what was added to Steam by hand
//   registry    the programs Windows can uninstall, and the games it has seen
//               running (what its Game Bar goes by)
//   folders     the drives themselves, folders for games first
//
// What tells a game from any other program is what comes with it: the files of
// a game engine or of a shop's copy protection. A program with less than that
// is only a maybe, and one with nothing is left out. This only ever reads.

const fs = require('node:fs/promises');
const path = require('node:path');
const zlib = require('node:zlib');

const AT_ONCE = 24;

// ---- telling them apart --------------------------------------------------

// Files that come with a game engine or a shop, and with little else.
const GAME_FILE = new RegExp(`^(${[
  'unityplayer\\.dll', 'steam_api(64)?\\.dll', 'steam_appid\\.txt', 'steam_emu\\.ini', 'goggame-\\d+\\.info', 'galaxy(64)?\\.dll',
  'eossdk-win(32|64)-shipping\\.dll', '.+-win(32|64)-shipping\\.exe', 'manifest_(non)?ufsfiles_win(32|64)\\.txt',
  'data\\.win', '.+\\.pck', 'rgss\\w*\\.dll', '.+\\.(rgssad|rgss2a|rgss3a|rpa|xp3|vpk|pk3|pk4|bsa|ba2|forge|rpf|mpq)',
  'fna\\.dll', 'monogame\\.framework\\.dll', 'microsoft\\.xna\\.framework.*\\.dll', 'love\\.dll', 'gameinfo\\.txt', 'crysystem\\.dll',
  'start_protected_game\\.exe', 'beclient(_x64)?\\.dll', 'fuel\\.json', 'microsoftgame\\.config',
].join('|')})$`, 'i');
const GAME_FOLDER = /^(renpy|easyanticheat|battleye|monobleedingedge|\.egstore|\.itch|__installer)$/i;
// Files games often have, and some other programs too.
const HINT_FILE = new RegExp(`^(${[
  'bink2?w(32|64)\\.dll', 'fmod\\w*\\.dll', 'physx\\w*\\.dll', 'aksoundengine\\.dll', 'mss(32|64)\\.dll', 'nvngx_dlssg?\\.dll', 'ffx_fsr\\w*\\.dll',
  'd3dx9_\\d+\\.dll', 'xinput\\w*\\.dll', 'bass\\.dll', 'dosbox\\.(exe|conf)', '.+\\.(wad|grp|big|pak|iwd|ff)',
].join('|')})$`, 'i');
const HINT_FOLDER = /^(_?commonredist|savegames?|levels)$/i;

// Games that carry none of that, by the program they start with.
const KNOWN_GAME = /^(osu!|robloxplayer(beta|launcher)|minecraft(launcher)?|leagueclient|dofus|runelite|jagexlauncher)\.exe$/i;

// Programs that belong to a game but are not it.
const HELPER = new RegExp(`^(${[
  'unins.*', '.*uninst.*', '.*setup.*', '.*install(er)?', '.*redist.*', 'dxwebsetup', 'dotnet.*', 'ndp\\d.*', 'oalinst', 'physx.*', 'ue\\w*prereq.*',
  'crash', '.*crash[\\s_-]?(handler|report|pad|send|dump|upload|client|monitor|catch).*', 'bugsplat.*', '.*report(er)?', 'sendrpt', '.*anticheat.*', '(be)?service.*', 'touchup', 'cleanup', 'activation.*',
  '7z.*', 'unrar', 'ffmpeg', 'ffprobe', 'python\\w*', 'quicksfv', 'notification_helper', 'cef\\w*', '.*helper', '.*updat(e|er)', '.*patcher',
  '.*config(uration|urator)?', '.*settings?', '.*server', '.*editor', '.*benchmark', 'language\\w*', 'register', 'vc_?redist.*', 'nw', 'node', 'elevate',
  'oggenc.*', 'lame', 'tool\\w*', 'convert\\w*', 'test(s|er)?',
].join('|')})\\.exe$`, 'i');

// Programs that look like games to Windows or in what they are made with.
const OTHER_PROGRAM = new RegExp(`^(${[
  // Shops and launchers, whose games are found in their own way.
  'steam', 'steam(service|webhelper|errorreporter\\w*|link)', 'epicgameslauncher', 'epiconlineservices\\w*', 'galaxyclient', 'gog ?galaxy', 'battle\\.net.*', 'blizzard.*', 'eadesktop', 'ea(app|launcher|connect\\w*)', 'origin', 'upc',
  'uplay\\w*', 'ubisoft\\w*', 'socialclub\\w*', 'riotclient\\w*', 'amazon games.*', 'itch', 'playnite.*', 'heroic', 'launchbox', 'bigbox',
  'gamejolt\\w*', 'humble ?app', 'xbox\\w*', 'gamebar\\w*', 'wemod', 'overwolf\\w*', 'curseforge', 'modorganizer', 'vortex', 'nexusmods?\\w*',
  // Streaming, recording, talking, browsing, listening.
  'solstice', 'sunshine\\w*', 'moonlight', 'parsec\\w*', 'virtualdesktop.*', 'alvr\\w*', 'vrmonitor', 'obs(32|64)?', 'streamlabs.*', 'medal(encoder)?',
  'discord\\w*', 'teamspeak\\w*', 'ts3client\\w*', 'teams', 'ms-teams', 'zoom', 'skype', 'slack', 'telegram', 'whatsapp', 'signal',
  'chrome\\w*', 'msedge\\w*', 'firefox', 'opera(_\\w+)?', 'brave', 'vivaldi', 'chromium', 'spotify', 'vlc', 'mpc-\\w+', 'itunes', 'kodi', 'plex( .*|htpc|mediaplayer)?',
  // Hardware.
  'rtss\\w*', 'msiafterburner', 'nvidia.*', 'nvcp\\w*', 'geforce\\w*', 'radeon\\w*', 'amd\\w*', 'razer.*', 'lghub\\w*', 'icue', 'steelseries.*', 'armoury.*',
  'ds4windows', 'x360ce\\w*', 'rewasd\\w*', 'joytokey', 'antimicrox?', 'xoutput', '3dmark.*', 'furmark\\w*', 'wallpaper(32|64)', 'cpuz.*', 'gpu-z.*',
  // Making things.
  'unity', 'unity hub', 'unreal(editor|engine|versionselector|cefsubprocess|pak|frontend|insights)\\w*', 'ue4editor', 'godot.*', 'gamemaker.*', 'rpg(maker|mv|mz|vxace).*', 'blender\\w*', 'maya', '3dsmax', 'photoshop', 'gimp.*', 'krita',
  'code', 'devenv', 'notepad\\+*', 'java\\w*', 'powershell.*', 'pwsh', 'cmd', 'explorer', 'rundll32', 'msiexec', 'wscript', 'mmc', 'git.*', 'bash', 'docker.*',
  'cheatengine.*', 'reshade.*', 'dgvoodoo\\w*',
].join('|')})\\.exe$`, 'i');
// The same by the folder they are in, wherever that is.
const OTHER_FOLDER = /[\\/](unity[\\/]hub|playbackengines|ue_\d[\w.]*|unreal engine|epic games[\\/](launcher|directxredist)|rockstar games[\\/](launcher|social club)|riot client|riot vanguard|ea desktop|windows kits|microsoft visual studio|android[\\/]sdk|steamvr|steamworks\w*)([\\/]|$)/i;
const OTHER_NAME = /\b(uninstall|remove|readme|read me|manual|website|web ?site|homepage|configur\w+|settings?|setup|safe mode|dedicated server|server|editor|sdk|benchmark|support|updater?|repair|registration|modding|mod tools|launcher settings|documentation|release notes|deinstallieren|désinstaller|desinstalar|disinstalla)\b/i;

// ---- folders -------------------------------------------------------------

// A folder that holds games rather than being one.
const HOLDS_GAMES = /(^|[\s_-])games$|^(repacks|spiele|jeux|juegos|giochi|jogos|gry)$/i;
// The parts of a game's folder its program may be in.
const INNER = /^(bin(aries)?|bin[_-]?(x?64|x?86|32)|win(32|64)?|x(32|64|86)|x86_64|x64\w{1,4}|release|retail|shipping|final|system|program|exe|game|app|client|current|content|build|dist|windows(noeditor|client)?|app-\d[\w.]*|.+_data|plugins|libs?|engine|data)$/i;
// Nothing in these is looked for. The first ones are Windows' own; then come
// the libraries of launchers that are read on their own, and folders of
// thousands of small files that never hold a game.
const NEVER = /^(\$.*|\..*|windows(\.old)?|programdata|perflogs|recovery|msocache|system volume information|config\.msi|winsxs|common files|windows ?apps|windowspowershell|microsoft(?! games).*|windows .*|modifiablewindowsapps|package cache|packages|temp|tmp|cache\w*|crashdumps|steamapps|xboxgames|onedrive.*|node_modules|site-packages|python\d*|dotnet|nuget\w*|jdk.*|jre.*|java|android|hostedtoolcache|git|venv|__pycache__|playbackengines|sdk|appdata)$/i;

const lower = (text) => text.toLowerCase();
const stem = (file) => file.replace(/\.[^.]+$/, '');
const letters = (text) => lower(String(text)).normalize('NFKD').replace(/[^\p{L}\p{N}]+/gu, '');
const inside = (file, folder) => lower(file + path.sep).startsWith(lower(folder.replace(/[\\/]+$/, '') + path.sep));

// Several at a time: a scan opens thousands of folders, and the window has to
// stay alive meanwhile.
async function each(items, work) {
  let next = 0;
  await Promise.all(Array.from({ length: Math.min(AT_ONCE, items.length) }, async () => {
    for (let at = next++; at < items.length; at = next++) {
      await work(items[at], at);
    }
  }));
}

// ---- what a program says about itself --------------------------------------

// The parts of a Windows program that tell something: whether it asks for a
// game controller, whether it wants to run as administrator, and its name.
async function describe(file) {
  const about = { size: 0, controller: false, admin: false, product: '', packed: false };
  let handle;
  try {
    handle = await fs.open(file, 'r');
    about.size = (await handle.stat()).size;
    const read = async (at, length) => {
      const { bytesRead, buffer } = await handle.read(Buffer.alloc(length), 0, length, at);
      return buffer.subarray(0, bytesRead);
    };
    const start = await read(0, 4096);
    const pe = start.toString('latin1', 0, 2) === 'MZ' ? start.readUInt32LE(0x3c) : 0;
    const head = pe && pe + 1024 > start.length ? await read(pe, 1024) : start.subarray(pe);
    if (!pe || head.toString('latin1', 0, 4) !== 'PE\0\0') {
      return about;
    }
    // A Godot game can carry all of its data at its own end.
    about.packed = about.size > 4 && (await read(about.size - 4, 4)).toString('latin1') === 'GDPC';

    const optional = 24;
    const table = optional + (head.readUInt16LE(optional) === 0x20b ? 112 : 96);
    const sections = Array.from({ length: Math.min(head.readUInt16LE(6), 40) }, (_, i) => {
      const at = optional + head.readUInt16LE(20) + i * 40;
      return at + 40 > head.length ? null : { size: Math.max(head.readUInt32LE(at + 8), head.readUInt32LE(at + 16)), from: head.readUInt32LE(at + 12), raw: head.readUInt32LE(at + 20) };
    }).filter(Boolean);
    const place = (address) => {
      const section = sections.find(({ from, size }) => address >= from && address < from + size);
      return section ? address - section.from + section.raw : -1;
    };

    // The libraries it is linked to, by name.
    const imports = place(head.readUInt32LE(table + 8));
    if (imports > 0) {
      const list = await read(imports, 20 * 200);
      for (let at = 0; at + 20 <= list.length && list.readUInt32LE(at + 12); at += 20) {
        const name = place(list.readUInt32LE(at + 12));
        if (name > 0 && /^(xinput|dinput)/i.test((await read(name, 16)).toString('latin1'))) {
          about.controller = true;
          break;
        }
      }
    }

    // Its resources are a tree: by kind, then by name, then by language.
    const resources = place(head.readUInt32LE(table + 16));
    const resource = async (kind) => {
      let at = resources;
      for (let level = 0; level < 3; level += 1) {
        const node = await read(at, 16 + 8 * 256);
        const count = Math.min(node.readUInt16LE(12) + node.readUInt16LE(14), 256);
        let found = -1;
        for (let i = 0; i < count && found < 0; i += 1) {
          if (level || node.readUInt32LE(16 + 8 * i) === kind) {
            found = node.readUInt32LE(20 + 8 * i) & 0x7fffffff;
          }
        }
        if (found < 0) {
          return Buffer.alloc(0);
        }
        at = resources + found;
      }
      const leaf = await read(at, 8);
      return read(place(leaf.readUInt32LE(0)), Math.min(leaf.readUInt32LE(4), 65536));
    };
    if (resources > 0) {
      about.admin = (await resource(24)).includes('requireAdministrator');
      const version = (await resource(16)).toString('utf16le');
      about.product = /ProductName\0+([^\0]+)/.exec(version)?.[1].trim() || '';
    }
  } catch {
    // Not a program Windows could start either, or one that may not be read.
  } finally {
    await handle?.close().catch(() => {});
  }
  return about;
}

// ---- names ---------------------------------------------------------------

// "Stardew.Valley.v1.6-GOG" and "HollowKnight_win64" as they would be written.
function tidy(name) {
  let text = String(name);
  if (!/\s/.test(text) && !/^(\p{L}\.){2}/u.test(text)) {
    text = (/[._].*[._]/.test(text) ? text.replace(/-[A-Z\d]{3,}$/, '') : text).replace(/[._]+(?!\d)|_+/g, ' ');
  }
  text = text
    .replace(/[[({][^\])}]*[\])}]/g, ' ')
    .replace(/[\u2122\u00ae\u00a9]/g, '')
    .replace(/[\s_-]*\b(v(er(sion)?)?[\s._]?\d+([._]\d+)*\w?|build[\s._]?\d+|\d+\.\d+\.\d[\d.]*)\b.*$/i, '');
  for (let before = ''; before !== text;) {
    before = text;
    text = text.replace(/[\s_-]+(win(dows)?(32|64)?|x(64|86)|(32|64)[\s-]?bit|portable|repack|pc|gog|drm[\s-]?free|dx1[12]|vulkan)?$/i, '');
  }
  text = text.replace(/\s+/g, ' ').trim();
  if (!/\s/.test(text)) {
    text = text.replace(/(\p{Ll})(\p{Lu})/gu, '$1 $2').replace(/(\p{Lu})(\p{Lu}\p{Ll})/gu, '$1 $2');
  }
  return text || String(name).trim();
}

const NO_NAME = /^(unity( player)?|unreal( engine)?|ue4game|bootstrap\w*|godot.*|love|game( ?maker)?|my ?game|new ?project|default|launcher|client|app(lication)?|electron|nw(\.?js)?|rpg ?maker.*|adobe air.*|microsoft.*windows.*operating system|setup|start|main|\d[\d.]*)$/i;

// What a program is called by its own word, if that says anything.
function called(product) {
  const name = tidy(product || '');
  return NO_NAME.test(name) ? '' : name;
}

// ---- the search ------------------------------------------------------------

// { shortcuts, installed, played, places, drives, mine, taken } -> { games, emulators, folders, stopped }
//   picked     { exe, args, cwd, link, name }: only this one, whatever it is
//   shortcuts  [{ name, target, args, cwd, link, sure }]
//   installed  [{ name, dir, icon, publisher, sure }], as Windows lists them
//   played     programs Windows took for a game when they ran
//   places     folders of Windows' own that many programs share, by name
//   drives     where to look, after the likely folders
//   mine       folders the user asked to look in
//   taken      folders of games that are found already
//   own        Solstice's folders
//   emulator   says whether a program is one
async function find({ picked = null, shortcuts = [], installed = [], played = [], places = {}, drives = [], mine = [], taken = [], own = [], emulator = () => false, until = Date.now() + 25000 }) {
  const listings = new Map();
  const list = (folder) => {
    const key = lower(folder);
    if (!listings.has(key)) {
      listings.set(key, fs.readdir(folder, { withFileTypes: true }).then((entries) => ({
        files: entries.filter((entry) => entry.isFile()).map((entry) => entry.name),
        folders: entries.filter((entry) => entry.isDirectory()).map((entry) => entry.name),
      }), () => ({ files: [], folders: [] })));
    }
    return listings.get(key);
  };

  // A folder the user asked for can also be the one game in it.
  const holders = new Set();
  const shared = new Set(Object.values(places).flat().filter(Boolean).map((folder) => lower(path.resolve(folder))));
  const holdsMany = (folder) => path.dirname(folder) === folder || shared.has(lower(folder)) || HOLDS_GAMES.test(path.basename(folder))
    || holders.has(lower(folder));
  const spoken = taken.map((folder) => path.resolve(folder)).filter((folder) => !holdsMany(folder));
  const windows = places.windows || (process.env.SystemRoot || 'C:\\Windows');
  const barred = (file) => inside(file, windows) || OTHER_FOLDER.test(file) || own.some((folder) => inside(file, folder))
    || /[\\/](steamapps|windowsapps|xboxgames|\$recycle\.bin)[\\/]/i.test(file) || spoken.some((folder) => inside(file, folder));
  const isProgram = (name) => /\.exe$/i.test(name) && !HELPER.test(name) && !OTHER_PROGRAM.test(name) && !emulator(name);

  // 2 for a game, 1 for maybe, 0 for nothing to say so.
  const traces = async (folder) => {
    const { files, folders } = await list(folder);
    const programs = new Set(files.filter((name) => /\.exe$/i.test(name)).map((name) => lower(stem(name))));
    if (files.some((name) => GAME_FILE.test(name)) || folders.some((name) => GAME_FOLDER.test(name)
      || (/_data$/i.test(name) && programs.has(lower(name.slice(0, -5))))
      // Unreal: its engine, and the game's folder, called like the program.
      || (lower(name) === 'engine' && folders.some((one) => one !== name && programs.has(lower(one)))))) {
      return 2;
    }
    return files.some((name) => HINT_FILE.test(name)) || folders.some((name) => HINT_FOLDER.test(name)) ? 1 : 0;
  };

  // The folder that is the game's own, seen from one inside it; null where many
  // programs share it, such as the desktop.
  const homeOf = async (folder) => {
    let at = path.resolve(folder);
    while (!holdsMany(at) && !holdsMany(path.dirname(at))) {
      const up = path.dirname(at);
      const unreal = INNER.test(path.basename(folder)) && (await list(up)).folders.some((name) => lower(name) === 'engine');
      if (!INNER.test(path.basename(at)) && !unreal) {
        break;
      }
      at = up;
    }
    return holdsMany(at) ? null : at;
  };

  // The programs in a game's folder, or else in the nearest parts of it.
  const programsIn = async (home) => {
    for (let level = [home], depth = 0; level.length && depth < 4; depth += 1) {
      const found = [];
      const next = [];
      for (const folder of level) {
        const { files, folders } = await list(folder);
        found.push(...files.filter(isProgram).map((name) => path.join(folder, name)));
        next.push(...folders.filter((name) => INNER.test(name)).map((name) => path.join(folder, name)));
      }
      if (found.length) {
        return found;
      }
      level = next;
    }
    return [];
  };

  // Which of them starts the game: the one the engine's data is named after or
  // that is called like the folder, and otherwise the largest.
  const mainProgram = async (home, programs) => {
    const { folders } = await list(home);
    const called = letters(tidy(path.basename(home)));
    const rated = await Promise.all(programs.map(async (file) => {
      const name = stem(path.basename(file));
      const plain = letters(name);
      const { size } = await fs.stat(file).catch(() => ({ size: 0 }));
      return {
        file,
        size,
        points: (folders.some((folder) => lower(folder) === `${lower(name)}_data`) ? 8 : 0)
          + (plain === called ? 6 : plain && (called.startsWith(plain) || plain.startsWith(called)) ? 3 : 0)
          + (/^play/i.test(name) ? 2 : 0)
          - (/launcher|start_protected/i.test(name) ? 1 : 0)
          - (/(x86|32)$/i.test(name) ? 1 : 0),
      };
    }));
    rated.sort((a, b) => b.points - a.points || b.size - a.size);
    return rated[0]?.file || null;
  };

  // ---- candidates ----

  const games = new Map();
  const emulators = new Set();
  const note = (file) => {
    if (emulator(path.basename(file))) {
      emulators.add(file);
      return true;
    }
    return false;
  };

  // One game per folder: what is known first stays, what comes later can only
  // make it surer.
  const keep = (key, game) => {
    const known = games.get(lower(key));
    if (known) {
      known.sure = known.sure || game.sure;
      known.name = known.name || game.name;
    } else {
      games.set(lower(key), game);
    }
  };

  // A program something points at. `sure` when that something only points at
  // games; otherwise what comes with it has to say so.
  const consider = async ({ file, name, args = '', cwd, link, sure = false, hint = false, source }) => {
    if (!file || !path.isAbsolute(file) || !/\.exe$/i.test(file)) {
      return;
    }
    const exe = path.basename(file);
    if (note(file) || barred(file) || HELPER.test(exe) || OTHER_PROGRAM.test(exe) || (name && OTHER_NAME.test(name))) {
      return;
    }
    if (!(await fs.stat(file).catch(() => null))?.isFile()) {
      return;
    }
    const folder = path.dirname(file);
    const home = await homeOf(folder);
    if (home && spoken.some((one) => inside(one, home))) {
      return;
    }
    let weight = sure || KNOWN_GAME.test(exe) ? 2 : hint ? 1 : 0;
    if (home && weight < 2) {
      weight = Math.max(weight, await traces(home), folder === home ? 0 : await traces(folder));
    }
    if (weight < 2) {
      const about = await describe(file);
      weight = about.packed ? 2 : Math.max(weight, about.controller ? 1 : 0);
    }
    if (weight === 1 && home && HOLDS_GAMES.test(path.basename(path.dirname(home)))) {
      weight = 2;
    }
    if (weight) {
      keep(home || file, { exe: file, args, cwd, link, name, home, sure: weight === 2, source });
    }
  };

  if (picked) {
    keep(picked.exe, { ...picked, home: await homeOf(path.dirname(picked.exe)), sure: true });
  }

  // The shortest name first: "Doom" rather than "Doom (Vulkan)" beside it.
  const named = shortcuts.filter((one) => one.target).sort((a, b) => a.name.length - b.name.length);
  for (const sure of [true, false]) {
    await each(named.filter((one) => Boolean(one.sure) === sure), (one) => consider({
      file: one.target, name: one.name, args: one.args, cwd: one.cwd, link: one.link, sure, source: one.source,
    }));
  }
  await each(installed.filter((one) => one.name), async (one) => {
    const icon = String(one.icon || '').replace(/^"|"?(,\s*-?\d+)?\s*$/g, '');
    const folder = one.dir && path.isAbsolute(one.dir) ? path.resolve(one.dir) : null;
    let file = /\.exe$/i.test(icon) && isProgram(path.basename(icon)) ? icon : null;
    if (folder && !holdsMany(folder) && !barred(folder)) {
      file = file || await mainProgram(folder, await programsIn(folder));
    }
    await consider({ file, name: tidy(one.name), sure: Boolean(one.sure), hint: /\bgames?\b/i.test(one.publisher), source: one.source });
  });
  await each(played, (file) => consider({ file, sure: true }));

  // ---- the drives ----

  const romFolders = new Set();
  const seen = new Set();
  let stopped = false;

  // Through the folders level by level, so that what is near the top is found
  // even when the time runs out. A game's folder is not looked into further.
  const walk = async (from, { depth, loose, patient = false }) => {
    let level = from.filter(Boolean).map((folder) => ({ folder: path.resolve(folder), holds: loose || HOLDS_GAMES.test(path.basename(folder)) }));
    for (let left = depth; level.length; left -= 1) {
      const next = [];
      await each(level, async ({ folder, holds }) => {
        const key = lower(folder);
        if (seen.has(key) || spoken.some((one) => lower(one) === key) || OTHER_FOLDER.test(folder) || own.some((one) => inside(folder, one))) {
          return;
        }
        if (!patient && Date.now() > until) {
          stopped = true;
          return;
        }
        seen.add(key);
        const { files, folders } = await list(folder);
        files.forEach((name) => note(path.join(folder, name)));
        if (/^roms$/i.test(path.basename(folder))) {
          romFolders.add(folder);
          return;
        }
        // A folder many share says nothing about what is in it, but a program
        // that lies in a folder for games is one.
        const many = holdsMany(folder);
        if (many && [places.desktop, places.downloads].flat().filter(Boolean).some((one) => lower(path.resolve(one)) === key)) {
          // Where things are saved: here the program has to say it itself.
          await each(files.filter(isProgram), (name) => consider({ file: path.join(folder, name) }));
        }
        if (many && (holds || HOLDS_GAMES.test(path.basename(folder)))) {
          files.filter(isProgram).forEach((name) => keep(path.join(folder, name), { exe: path.join(folder, name), home: null, sure: loose }));
        }
        const weight = many ? 0 : await traces(folder);
        if (weight === 2) {
          let home = await homeOf(folder);
          let programs = home ? await programsIn(home) : [];
          // A shop's library can be a few folders down from the program.
          for (let up = 0; home && !programs.length && up < 3 && !holdsMany(path.dirname(home)); up += 1) {
            home = path.dirname(home);
            programs = (await list(home)).files.filter(isProgram).map((name) => path.join(home, name));
          }
          if (programs.length && !spoken.some((one) => inside(one, home) || inside(home, one))) {
            keep(home, { exe: await mainProgram(home, programs), home, sure: true });
            seen.add(lower(home));
            return;
          }
        } else if (holds && !many && files.some(isProgram)) {
          // Straight in a folder for games, so it is one: how sure depends on
          // whether anything about it says so too.
          keep(folder, { exe: await mainProgram(folder, files.filter(isProgram).map((name) => path.join(folder, name))), home: folder, sure: loose || weight > 0 });
          return;
        }
        if (left > 0) {
          const holding = many && (holds || HOLDS_GAMES.test(path.basename(folder)));
          next.push(...folders.filter((name) => !NEVER.test(name)).map((name) => ({
            folder: path.join(folder, name),
            // Below a folder for games, also through one that only sorts them.
            holds: holding || holds || HOLDS_GAMES.test(name),
          })));
        }
      });
      level = next;
    }
  };

  const look = async () => {
    // The user's own folders take as long as they take.
    for (const folder of mine.map((one) => path.resolve(one))) {
      const programs = (await list(folder)).files.filter(isProgram);
      if (!programs.length || (programs.length > 1 && !await traces(folder))) {
        holders.add(lower(folder));
      }
    }
    await walk(mine, { depth: 4, loose: true, patient: true });
    const tops = (await Promise.all(drives.map(async (drive) => (await list(drive)).folders.map((name) => path.join(drive, name))))).flat();
    await walk([
      ...tops.filter((folder) => HOLDS_GAMES.test(path.basename(folder)) || /^(roms|emulation|emulators?|emus?|launchbox)$/i.test(path.basename(folder))),
      ...(places.games || []),
    ], { depth: 3, loose: false });
    await walk([...(places.programs || []), ...(places.home || [])], { depth: 3, loose: false });
    await walk([...(places.data || [])], { depth: 2, loose: false });
    await walk(drives, { depth: 4, loose: false });
  };
  if (!picked) {
    await look();
  }

  // ---- what they are called and how they start ----

  const result = [...games.values()].filter((game) => game.exe);
  await each(result, async (game) => {
    const about = await describe(game.exe);
    game.admin = about.admin;
    const { home, exe } = game;
    const { files, folders } = home ? await list(home) : { files: [], folders: [] };
    const json = async (...file) => JSON.parse(await fs.readFile(path.join(home, ...file), 'utf8'));

    // Two shops leave a note with the name and the program to start.
    const gog = files.find((name) => /^goggame-\d+\.info$/i.test(name));
    if (gog) {
      const info = await json(gog).catch(() => ({}));
      const task = (Array.isArray(info.playTasks) ? info.playTasks : []).find((one) => one?.isPrimary && one.path);
      const main = task && path.join(home, task.path);
      game.name = game.name || info.name;
      game.source = game.source || 'GOG';
      if (!game.link && !picked && main && /\.exe$/i.test(main) && inside(main, home) && await fs.stat(main).catch(() => null)) {
        Object.assign(game, { exe: main, args: task.arguments || '', cwd: task.workingDir ? path.join(home, task.workingDir) : undefined });
      }
    }
    if (files.some((name) => lower(name) === 'fuel.json')) {
      const { Main: main } = await json('fuel.json').catch(() => ({}));
      game.source = game.source || 'Amazon Games';
      if (!game.link && !picked && main?.Command && inside(path.join(home, main.Command), home)) {
        Object.assign(game, { exe: path.join(home, main.Command), args: (Array.isArray(main.Args) ? main.Args : []).join(' ') });
      }
    }
    if (folders.some((name) => lower(name) === '.itch')) {
      const receipt = await fs.readFile(path.join(home, '.itch', 'receipt.json.gz'))
        .then((data) => JSON.parse(zlib.gunzipSync(data).toString('utf8'))).catch(() => ({}));
      game.name = receipt.game?.title || game.name;
      game.source = 'itch.io';
    }
    if (!game.source && folders.some((name) => lower(name) === '.egstore')) {
      game.source = 'Epic Games';
    }

    if (!game.name) {
      // Unity keeps the name in a file of its own.
      const unity = folders.find((name) => lower(name) === `${lower(stem(path.basename(exe)))}_data`);
      const title = unity ? (await fs.readFile(path.join(home, unity, 'app.info'), 'utf8').catch(() => '')).split(/\r?\n/)[1] : '';
      const own = home ? tidy(path.basename(home)) : '';
      const choices = [title, own, called(about.product), tidy(stem(path.basename(exe)))]
        .map((name) => String(name || '').trim()).filter((name) => /\p{L}/u.test(name) && !NO_NAME.test(name));
      game.name = choices.find((name) => name === title) || choices.find((name) => /\s/.test(name)) || choices[0] || path.basename(home || stem(path.basename(exe)));
    }
  });

  return { games: result, emulators: [...emulators], romFolders: [...romFolders], stopped };
}

module.exports = { find, describe, called, tidy, each };
