'use strict';

// Tests for the games no launcher lists: a made-up PC on disk, with games from
// all over the place, launchers' new and old lists, emulators, and plenty of
// programs that are no games. What is found, what it is called, how it starts,
// and above all what is left out.
//   node app/test/programs.test.js
const assert = require('node:assert');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const zlib = require('node:zlib');

const Module = require('node:module');
const stubPath = require.resolve('./electron-stub.js');
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request, ...rest) {
  return request === 'electron' ? stubPath : resolve.call(this, request, ...rest);
};
globalThis.fetch = async () => { throw new TypeError('fetch failed'); };

const root = fs.realpathSync(fs.mkdtempSync(path.join(os.tmpdir(), 'solstice-programs-')));
require('./electron-stub.js').app.getPath = (name) => path.join(root, 'User data', name);
process.env.LOCALAPPDATA = path.join(root, 'Local');
process.env.ProgramFiles = path.join(root, 'Program Files');
const host = require('../src/main/host');
require('./fake-engine').attach(host.paths());
const games = require('../src/main/games');
const programs = require('../src/main/programs');
const emulators = require('../src/main/emulators');

const at = (...parts) => path.join(root, ...parts);
const write = (file, data = '') => {
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, data);
  return file;
};

// A Windows program as small as they get: the headers, one section, and in it
// what it is linked to, the rights it asks for and its name.
function program({ links = 'KERNEL32.dll', admin = false, product = '', packed = false, size = 0 } = {}) {
  const base = 0x1000;
  const raw = 0x400;
  const body = Buffer.alloc(0x800);
  body.writeUInt32LE(base + 0x40, 12); // the first import's name, then an empty one
  body.write(`${links}\0`, 0x40, 'latin1');
  const leaves = [[16, Buffer.from(`VS_VERSION_INFO\0ProductName\0\0${product}\0\0`, 'utf16le')],
    [24, Buffer.from(`<requestedExecutionLevel level="${admin ? 'requireAdministrator' : 'asInvoker'}"/>`)]];
  const tree = 0x100;
  body.writeUInt16LE(leaves.length, tree + 14);
  leaves.forEach(([kind, data], i) => {
    const [names, languages, leaf, text] = [0x40 + i * 0x60, 0x60 + i * 0x60, 0x80 + i * 0x60, 0x200 + i * 0x180];
    body.writeUInt32LE(kind, tree + 16 + 8 * i);
    body.writeUInt32LE((0x80000000 | names) >>> 0, tree + 20 + 8 * i);
    body.writeUInt16LE(1, tree + names + 14);
    body.writeUInt32LE((0x80000000 | languages) >>> 0, tree + names + 20);
    body.writeUInt16LE(1, tree + languages + 14);
    body.writeUInt32LE(leaf, tree + languages + 20);
    body.writeUInt32LE(base + tree + text, tree + leaf);
    body.writeUInt32LE(data.length, tree + leaf + 4);
    data.copy(body, tree + text);
  });
  const head = Buffer.alloc(raw);
  head.write('MZ', 0, 'latin1');
  head.writeUInt32LE(0x80, 0x3c);
  head.write('PE\0\0', 0x80, 'latin1');
  head.writeUInt16LE(1, 0x86);
  head.writeUInt16LE(240, 0x94);
  head.writeUInt16LE(0x20b, 0x98);
  head.writeUInt32LE(base, 0x98 + 120);
  head.writeUInt32LE(base + tree, 0x98 + 128);
  const section = 0x98 + 240;
  head.writeUInt32LE(body.length, section + 8);
  head.writeUInt32LE(base, section + 12);
  head.writeUInt32LE(body.length, section + 16);
  head.writeUInt32LE(raw, section + 20);
  return Buffer.concat([head, body, Buffer.alloc(size), Buffer.from(packed ? 'GDPC' : 'end.')]);
}
const exe = (file, about) => write(file, program(about));

// ---- games of all kinds ----

const D = (...parts) => at('D', ...parts);
exe(D('Games', 'Hollow Knight', 'hollow_knight.exe'));
exe(D('Games', 'Hollow Knight', 'UnityCrashHandler64.exe'), { size: 9000 });
write(D('Games', 'Hollow Knight', 'UnityPlayer.dll'));
write(D('Games', 'Hollow Knight', 'hollow_knight_Data', 'app.info'), 'Team Cherry\nHollow Knight');
// Below a folder that only sorts them, named the way downloads are.
exe(D('Games', 'RPGs', 'Quiet.Harbor.v1.2-ABC', 'Game.exe'), { product: 'Game' });
write(D('Games', 'RPGs', 'Quiet.Harbor.v1.2-ABC', 'RGSS301.dll'));
// In a folder for games, and nothing else to say so.
exe(D('Games', 'Homemade', 'thing.exe'));
exe(D('Games', 'solo.exe'));
// Unreal, in no folder for games at all.
exe(D('Stuff', 'Unpacked', 'SkyFort', 'SkyFort.exe'), { product: 'BootstrapPackagedGame' });
write(D('Stuff', 'Unpacked', 'SkyFort', 'Engine', 'Binaries', 'readme'));
exe(D('Stuff', 'Unpacked', 'SkyFort', 'SkyFort', 'Binaries', 'Win64', 'SkyFort-Win64-Shipping.exe'), { size: 9000 });
// Its shop's library is two folders below the program.
exe(D('Stuff', 'Deep One', 'deepone.exe'));
write(D('Stuff', 'Deep One', 'engine', 'x64', 'steam_api64.dll'));
// What shops leave behind.
exe(D('Old', 'fallout_copy', 'falloutw.exe'), { size: 5000 });
exe(D('Old', 'fallout_copy', 'fallout.exe'));
write(D('Old', 'fallout_copy', 'goggame-1.info'), JSON.stringify({ name: 'Fallout', playTasks: [{ path: 'manual.pdf' }, { isPrimary: true, path: 'fallout.exe', arguments: '-w' }] }));
exe(D('Amazon Games', 'Library', 'Tiny Metal', 'bin', 'tm.exe'));
write(D('Amazon Games', 'Library', 'Tiny Metal', 'fuel.json'), JSON.stringify({ SchemaVersion: '1', Main: { Command: path.join('bin', 'tm.exe'), Args: ['-full'] } }));
exe(at('Roaming', 'itch', 'apps', 'a-short-hike', 'AShortHike.exe'));
write(at('Roaming', 'itch', 'apps', 'a-short-hike', '.itch', 'receipt.json.gz'), zlib.gzipSync(JSON.stringify({ game: { id: 1, title: 'A Short Hike' }, upload: { id: 2 } })));
// Installed like any program, a shortcut to it, and a file many games have.
const racer = exe(at('Program Files', 'Retro Racer', 'racer.exe'));
write(at('Program Files', 'Retro Racer', 'fmod.dll'));
// One Windows has seen running, and one that only asks for a controller.
const custom = exe(D('Weird', 'custom.exe'), { product: 'Custom Quest™', admin: true });
const pad = exe(at('Program Files', 'Pad Thing', 'padthing.exe'), { links: 'XINPUT1_4.dll' });
// All in one file, saved on the desktop; next to it one that is no game.
exe(at('Users', 'me', 'Desktop', 'jam-entry.exe'), { packed: true });
exe(at('Users', 'me', 'Desktop', 'rufus-4.5.exe'));
// In a folder named after its version, which an update leaves behind.
const versioned = exe(at('Local', 'Roblox', 'Versions', 'version-0a1b2c', 'RobloxPlayerBeta.exe'));

// ---- and what is none ----

exe(at('Program Files', 'Paint Tool', 'paint.exe'));
write(at('Program Files', 'Paint Tool', 'SDL2.dll'));
const browser = exe(at('Program Files', 'Google', 'chrome.exe'), { links: 'XINPUT1_4.dll' });
exe(at('Program Files', 'Unity', 'Hub', 'Editor', 'Data', 'WindowsPlayer.exe'));
write(at('Program Files', 'Unity', 'Hub', 'Editor', 'Data', 'UnityPlayer.dll'));
exe(D('SteamLibrary', 'steamapps', 'common', 'Portal', 'portal.exe'));
write(D('SteamLibrary', 'steamapps', 'common', 'Portal', 'steam_api.dll'));
exe(at('Windows', 'System32', 'game.exe'), { links: 'XINPUT1_4.dll' });
write(D('Games', 'Just Saves', 'save.dat'));
exe(D('Games', 'Leftover', 'unins000.exe'));
write(D('Games', 'Leftover', 'steam_api.dll'));

// ---- shortcuts ----

const links = new Map();
const shortcut = (file, target, extra) => links.set(write(file), { target, args: '', cwd: '', ...extra });
const menu = (...parts) => at('Menu', ...parts);
shortcut(menu('Retro Racer', 'Retro Racer.lnk'), racer, { args: '-dx11', cwd: path.dirname(racer) });
shortcut(menu('Retro Racer', 'Retro Racer (Safe mode).lnk'), racer, { args: '-safe' });
shortcut(menu('Retro Racer', 'Uninstall Retro Racer.lnk'), at('Program Files', 'Retro Racer', 'unins000.exe'));
shortcut(menu('Pad Thing.lnk'), pad);
shortcut(menu('Chrome.lnk'), browser);
shortcut(menu('Paint.lnk'), at('Program Files', 'Paint Tool', 'paint.exe'));
shortcut(menu('Roblox Player.lnk'), versioned);
shortcut(menu('Gone.lnk'), at('gone.exe'));
write(menu('Broken.lnk'));
const readLink = (file) => {
  if (!links.has(file)) {
    throw new Error('Failed to read shortcut link');
  }
  return links.get(file);
};

// One added to Steam by hand.
const byHand = exe(D('Somewhere', 'pinball.exe'));
const field = (key, value) => Buffer.from(`\x01${key}\0${value}\x00`);
write(at('Steam', 'userdata', '77', 'config', 'shortcuts.vdf'), Buffer.concat([
  Buffer.from('\0shortcuts\0\x00' + '0\0'), field('AppName', 'My Pinball'), field('Exe', `"${byHand}"`), field('StartDir', `"${path.dirname(byHand)}"`), field('LaunchOptions', '-table 1'), Buffer.from([8, 8, 8]),
]));

// ---- Epic Games: the list its new launcher keeps, and the old manifests ----

const epicFolder = (name) => at('Users', 'me', 'Epic Games', name);
exe(path.join(epicFolder('ManifoldGarden'), 'ManifoldGarden.exe'));
write(path.join(epicFolder('ManifoldGarden'), '.egstore', '75E6.manifest'));
exe(path.join(epicFolder('WDC'), 'WDC.exe'), { product: 'The Walking Dead: Destinies' });
exe(path.join(epicFolder('Alan Wake'), 'AlanWake.exe'));
const line = (id, values) => JSON.stringify({ installationId: id, complete: true, platform: 'Windows', namespace: 'ns', itemId: 'item', tags: [''], version: '1', launchCommand: '', ...values });
write(at('Local', 'com.epicgames.eglv2', 'installations.jsonl'), [
  '{"version":1,"writtenAt":"2026-11-14T16:20:00Z","entries":0}',
  line('A', { complete: false, dir: epicFolder('ManifoldGarden'), artifactId: 'Lorikeet' }),
  line('A', { dir: epicFolder('ManifoldGarden'), artifactId: 'Lorikeet', launchExecutable: 'ManifoldGarden.exe' }),
  line('B', { dir: epicFolder('WDC'), artifactId: 'Cuckoo', launchExecutable: 'WDC.exe' }),
  line('B2', { dir: epicFolder('WDC'), artifactId: 'CuckooExtra', parentInstallationId: 'B' }),
  line('C', { dir: epicFolder('ManifoldGarden'), artifactId: 'Removed' }),
  line('C', { dir: epicFolder('ManifoldGarden'), artifactId: 'Removed', deleted: true }),
  line('D', { dir: epicFolder('Alan Wake'), artifactId: 'Heron' }),
  line('G', { dir: epicFolder('ROR2'), artifactId: 'Tern' }),
  line('E', { dir: at('gone'), artifactId: 'Gone' }),
  '{"installationId":"F","complete":true,"di',
].join('\r\n'));
// Its shortcuts: one with the name the list lacks, one of a game it lacks, and
// one that stayed behind.
const epicLink = (name, app, icon) => write(at('Users', 'me', 'Desktop', `${name}.url`), `[{000214A0-0000-0000-C000-000000000046}]\r\nProp3=19,0\r\n[InternetShortcut]\r\nIDList=\r\nIconIndex=0\r\nURL=com.epicgames.launcher://apps/${app}?action=launch&silent=true\r\nIconFile=${icon}\r\n`);
exe(path.join(epicFolder('ROR2'), 'Tern.exe'));
write(path.join(epicFolder('Harbour'), '.egstore', 'x.mancpn'));
epicLink('Rain of Rooks 2', 'ns%3Aitem%3ATern', path.join(epicFolder('ROR2'), 'Tern.exe'));
epicLink('The Quiet Harbour', 'ns%3Aitem%3AGannet', exe(path.join(epicFolder('Harbour'), 'Game', 'Binaries', 'Win64', 'Harbour.exe')));
epicLink('Long Gone', 'Dodo', at('gone', 'dodo.exe'));
const item = (name, values, encoding = 'utf8') => write(at('Manifests', `${name}.item`),
  Buffer.concat([Buffer.from(encoding === 'utf8' ? '' : '\uFEFF', 'utf16le'), Buffer.from(JSON.stringify({ AppName: name, CatalogNamespace: 'ns', CatalogItemId: 'item', ...values }), encoding)]));
item('Heron', { DisplayName: 'Alan Wake Remastered', InstallLocation: epicFolder('Alan Wake'), AppCategories: ['public', 'games', 'applications'] });
item('Stayed', { DisplayName: 'Stayed Behind', InstallLocation: at('gone'), AppCategories: ['games'] });
item('Umlaut', { DisplayName: 'Käpt’n Blaubär', AppCategories: ['games'] }, 'utf16le');
item('Bare', { DisplayName: 'No Categories' });
item('Plugin', { DisplayName: 'Some Plugin', AppCategories: ['plugins', 'plugins/engine'] });
item('Extra', { DisplayName: 'An Add-on', AppCategories: ['addons'], MainGameAppName: 'Heron' });
item('Alone', { DisplayName: 'Stands Alone', AppCategories: ['addons', 'addons/launchable'], MainGameAppName: 'Heron' });

// ---- emulators ----

const retro = exe(D('Emulation', 'tools', 'RetroArch', 'retroarch.exe'));
const core = write(D('Emulation', 'tools', 'RetroArch', 'cores', 'snes9x_libretro.dll'));
const roms = (...parts) => D('Emulation', 'roms', ...parts);
const chrono = write(roms('snes', 'Chrono Trigger (USA).zip'));
write(D('Emulation', 'tools', 'RetroArch', 'playlists', 'Nintendo - SNES.lpl'), JSON.stringify({
  version: '1.5', default_core_path: '', items: [
    { path: `${chrono}#Chrono Trigger (USA).sfc`, label: 'Chrono Trigger', core_path: path.join(':', 'cores', 'snes9x_libretro.dll').replace(/^:/, ':'), core_name: 'Snes9x' },
    { path: chrono, label: 'No core', core_path: 'DETECT' },
    { path: roms('gone.sfc'), label: 'Gone', core_path: core },
  ],
}));
const dolphin = exe(D('Emulation', 'tools', 'Dolphin-x64', 'Dolphin.exe'), { links: 'XINPUT1_4.dll' });
write(D('Emulation', 'tools', 'Dolphin-x64', 'User', 'Config', 'Dolphin.ini'), `[General]\nISOPaths = 1\nISOPath0 = ${D('Discs').replace(/\\/g, '/')}\nRecursiveISOPaths = True\n`);
const wind = write(D('Discs', 'Legend of Zelda, The - The Wind Waker (USA).iso'));
write(D('Discs', 'notes.txt'));
const pcsx2 = exe(D('Emulation', 'tools', 'PCSX2', 'pcsx2-qt.exe'));
const okami = write(roms('ps2', 'Okami (Europe).iso'));
write(roms('unsorted', 'who knows.iso'));
const duck = exe(D('Emulation', 'tools', 'DuckStation', 'duckstation-qt-x64-ReleaseLTCG.exe'));
const psx = write(roms('psx', 'FF7', 'Final Fantasy VII.m3u'), 'FF7 (Disc 1).cue\nFF7 (Disc 2).cue\n');
write(roms('psx', 'FF7', 'FF7 (Disc 1).cue'), 'FILE "FF7 (Disc 1).bin" BINARY');
write(roms('psx', 'FF7', 'FF7 (Disc 2).cue'), 'FILE "FF7 (Disc 2).bin" BINARY');
write(roms('psx', 'FF7', 'FF7 (Disc 1).bin'));
const ryujinx = exe(D('Emulation', 'tools', 'Ryujinx', 'Ryujinx.exe'));
const dread = write(roms('switch', 'Metroid Dread [0100][v0].nsp'));
write(roms('switch', 'Metroid Dread [0100][v131072].nsp'));
const scumm = exe(at('Program Files', 'ScummVM', 'scummvm.exe'));
fs.mkdirSync(D('Adventures', 'MI2'), { recursive: true });
write(at('Roaming', 'ScummVM', 'scummvm.ini'), `[scummvm]\nversioninfo=2.9\n\n[monkey2]\ndescription=Monkey Island 2: LeChuck's Revenge (CD/DOS/English)\npath=${D('Adventures', 'MI2')}\ngameid=monkey2\nengineid=scumm\n`);
const rpcs3 = exe(D('Emulation', 'tools', 'RPCS3', 'rpcs3.exe'));
function sfo(values) {
  const keys = Buffer.from(Object.keys(values).map((key) => `${key}\0`).join(''));
  const texts = Buffer.from(Object.values(values).map((value) => `${value}\0`).join(''));
  const count = Object.keys(values).length;
  const head = Buffer.alloc(20 + 16 * count);
  head.write('\0PSF', 0, 'latin1');
  head.writeUInt32LE(head.length, 8);
  head.writeUInt32LE(head.length + keys.length, 12);
  head.writeUInt32LE(count, 16);
  let [key, text] = [0, 0];
  Object.entries(values).forEach(([name, value], i) => {
    head.writeUInt16LE(key, 20 + 16 * i);
    head.writeUInt32LE(Buffer.byteLength(value) + 1, 24 + 16 * i);
    head.writeUInt32LE(text, 32 + 16 * i);
    key += name.length + 1;
    text += Buffer.byteLength(value) + 1;
  });
  return Buffer.concat([head, keys, texts]);
}
const installedPs3 = (serial, category, title) => {
  write(D('Emulation', 'tools', 'RPCS3', 'dev_hdd0', 'game', serial, 'PARAM.SFO'), sfo({ CATEGORY: category, TITLE: title }));
  return write(D('Emulation', 'tools', 'RPCS3', 'dev_hdd0', 'game', serial, 'USRDIR', 'EBOOT.BIN'));
};
const flower = installedPs3('NPUA80003', 'HG', 'Flower');
installedPs3('BLUS30443', 'GD', 'An Update');

// ---- what Windows says ----

const riotClient = at('Riot Games', 'Riot Client', 'RiotClientServices.exe');
const rockstar = path.join('C:', 'Program Files', 'Rockstar Games', 'Launcher', 'Launcher.exe').replace(/\//g, '\\');
const wow = exe(at('Program Files', 'World of Warcraft', 'World of Warcraft Launcher.exe'));
exe(at('Program Files', 'World of Warcraft', '_retail_', 'Wow.exe'));
fs.mkdirSync(at('RDR2'));
const query = async () => ({
  steam: at('Steam'),
  epic: at('Local', 'com.epicgames.eglv2'),
  played: [custom, browser, at('gone', 'old.exe')],
  installed: [
    { name: 'Retro Racer version 1.4', dir: path.dirname(racer), icon: racer, publisher: 'Someone', uninstall: '' },
    { name: 'World of Warcraft', dir: path.dirname(wow), icon: wow, publisher: 'Blizzard Entertainment', uninstall: '"C:\\ProgramData\\Battle.net\\Agent\\Blizzard Uninstaller.exe" --lang=enUS --uid=wow --displayname="World of Warcraft"' },
    { name: 'League of Legends', dir: at('Riot Games', 'League of Legends'), icon: '', publisher: 'Riot Games, Inc', uninstall: `"${riotClient}" --uninstall-product=league_of_legends --uninstall-patchline=live` },
    { name: 'Riot Client', dir: at('Riot Games', 'Riot Client'), icon: '', publisher: 'Riot Games, Inc', uninstall: `"${riotClient}" --uninstall-product=Riot_Client --uninstall-patchline=` },
    { name: 'Red Dead Redemption 2', dir: at('RDR2'), icon: '', publisher: 'Rockstar Games', uninstall: `"${rockstar}" -enableFullMode -uninstall=rdr2` },
    { name: 'Paint Tool', dir: at('Program Files', 'Paint Tool'), icon: `"${at('Program Files', 'Paint Tool', 'paint.exe')}",0`, publisher: 'Someone', uninstall: '' },
    { name: 'A runtime', dir: '', icon: '', publisher: '', uninstall: 'MsiExec.exe /X{0}' },
  ],
});

const options = {
  query,
  epicManifests: at('Manifests'),
  epicList: at('Local', 'com.epicgames.eglv2'),
  readLink,
  drives: [at('D')],
  places: {
    windows: at('Windows'),
    users: [at('Users')],
    home: [at('Users', 'me')],
    local: at('Local'),
    roaming: at('Roaming'),
    data: [at('Local'), at('Roaming')],
    programs: [at('Program Files')],
    games: [at('Users', 'me', 'Epic Games'), at('Roaming', 'itch', 'apps')],
    desktop: [at('Users', 'me', 'Desktop')],
    menu: [at('Menu')],
    documents: at('Users', 'me', 'Documents'),
    downloads: at('Users', 'me', 'Downloads'),
  },
};

(async () => {
  // ---- a program's own words ----

  const about = await programs.describe(custom);
  assert.deepStrictEqual([about.admin, about.controller, about.product, about.packed], [true, false, 'Custom Quest™', false]);
  assert.strictEqual((await programs.describe(pad)).controller, true);
  assert.strictEqual((await programs.describe(at('Users', 'me', 'Desktop', 'jam-entry.exe'))).packed, true);
  assert.strictEqual((await programs.describe(write(at('text.exe'), 'MZ, but not really'))).product, '');
  assert.strictEqual((await programs.describe(at('gone.exe'))).size, 0);
  if (process.platform === 'win32') {
    assert.strictEqual((await programs.describe(process.execPath)).product, 'Node.js');
  }

  for (const [from, to] of [
    ['Stardew.Valley.v1.6-GOG', 'Stardew Valley'], ['HollowKnight_win64', 'Hollow Knight'], ['X-COM', 'X-COM'], ['Portal 2', 'Portal 2'],
    ['Celeste [Repack]', 'Celeste'], ['S.T.A.L.K.E.R', 'S.T.A.L.K.E.R'], ['Unreal Tournament 2004', 'Unreal Tournament 2004'], ['Among Us v2023.7.12', 'Among Us'],
    ['Half_Life_2', 'Half Life 2'], ['Retro Racer version 1.4', 'Retro Racer'], ['A_Short_Hike_Windows_x64', 'A Short Hike'], ['osu!', 'osu!'],
  ]) {
    assert.strictEqual(programs.tidy(from), to);
  }

  assert.deepStrictEqual(['Microsoft® Windows® Operating System', 'Unity', 'Custom Quest™'].map(programs.called), ['', '', 'Custom Quest']);

  // ---- the whole PC ----

  const { found, failed, stopped } = await games.scan(options);
  assert.deepStrictEqual({ failed, stopped }, { failed: [], stopped: false });
  const kinds = (wanted) => found.filter((game) => (game.emulated ? 'emulated' : game.maybe ? 'maybe' : 'game') === wanted)
    .map(({ name, source }) => `${name} (${source})`);
  assert.deepStrictEqual(kinds('game'), [
    'A Short Hike (itch.io)', 'Alan Wake Remastered (Epic Games)', 'Custom Quest (This PC)', 'Deep One (This PC)', 'Fallout (GOG)', 'Hollow Knight (This PC)',
    'jam-entry (This PC)', 'Käpt’n Blaubär (Epic Games)', 'League of Legends (Riot Games)', 'Manifold Garden (Epic Games)', 'My Pinball (This PC)', 'No Categories (Epic Games)',
    'Quiet Harbor (This PC)', 'Rain of Rooks 2 (Epic Games)', 'Red Dead Redemption 2 (Rockstar Games)', 'Roblox Player (This PC)', 'Sky Fort (This PC)', 'Stands Alone (Epic Games)', 'The Quiet Harbour (Epic Games)', 'The Walking Dead: Destinies (Epic Games)',
    'Tiny Metal (Amazon Games)', 'World of Warcraft (Battle.net)',
  ]);
  assert.deepStrictEqual(kinds('maybe'), ['Homemade (This PC)', 'Pad Thing (This PC)', 'Retro Racer (This PC)', 'solo (This PC)']);
  assert.deepStrictEqual(kinds('emulated'), [
    'Chrono Trigger (RetroArch)', 'Final Fantasy VII (DuckStation)', 'Flower (RPCS3)', 'Metroid Dread (Ryujinx)',
    'Monkey Island 2: LeChuck\'s Revenge (ScummVM)', 'Okami (PCSX2)', 'The Legend of Zelda - The Wind Waker (Dolphin)',
  ]);

  // ---- how they start ----

  const game = (name) => found.find((one) => one.name === name);
  const start = (name) => game(name).cmd || game(name).detached;
  const D64 = D('Stuff', 'Unpacked', 'SkyFort');
  assert.strictEqual(start('Hollow Knight'), `"${D('Games', 'Hollow Knight', 'hollow_knight.exe')}"`);
  assert.strictEqual(game('Hollow Knight').dir, D('Games', 'Hollow Knight'));
  assert.strictEqual(start('Sky Fort'), `"${path.join(D64, 'SkyFort.exe')}"`, 'the program at the top, not the one deep inside');
  assert.strictEqual(game('Sky Fort').folder, D64);
  assert.strictEqual(start('Retro Racer'), `"${racer}" -dx11`, 'as its shortcut starts it');
  assert.strictEqual(start('Fallout'), `"${D('Old', 'fallout_copy', 'fallout.exe')}" -w`);
  assert.strictEqual(start('Tiny Metal'), `"${D('Amazon Games', 'Library', 'Tiny Metal', 'bin', 'tm.exe')}" -full`);
  assert.strictEqual(start('My Pinball'), `"${byHand}" -table 1`);
  assert.strictEqual(start('World of Warcraft'), `"${wow}"`);
  assert.strictEqual(game('Custom Quest').cmd, undefined);
  assert.strictEqual(start('Custom Quest'), `cmd.exe /c start "" /d "${path.dirname(custom)}" "${custom}"`, 'through Windows\' question');
  assert.strictEqual(start('Roblox Player'), `explorer.exe "${menu('Roblox Player.lnk')}"`, 'its shortcut follows an update');
  assert.strictEqual(start('League of Legends'), `"${riotClient}" --launch-product=league_of_legends --launch-patchline=live`);
  assert.strictEqual(start('Red Dead Redemption 2'), `"${rockstar}" -launchTitleInFolder "${at('RDR2')}"`);
  assert.strictEqual(start('Manifold Garden'), 'com.epicgames.launcher://apps/ns%3Aitem%3ALorikeet?action=launch&silent=true');
  assert.strictEqual(start('The Quiet Harbour'), 'com.epicgames.launcher://apps/ns%3Aitem%3AGannet?action=launch&silent=true');
  assert.strictEqual(game('The Quiet Harbour').folder, epicFolder('Harbour'));
  assert.strictEqual(start('Alan Wake Remastered'), 'com.epicgames.launcher://apps/ns%3Aitem%3AHeron?action=launch&silent=true');
  // What has no folder to itself is not closed by its folder.
  assert.strictEqual(game('jam-entry').folder, null);
  assert.strictEqual(game('solo').folder, null);

  assert.strictEqual(start('Chrono Trigger'), `"${retro}" -f -L "${core}" "${chrono}#Chrono Trigger (USA).sfc"`);
  assert.strictEqual(start('The Legend of Zelda - The Wind Waker'), `"${dolphin}" -b -e "${wind}"`);
  assert.strictEqual(start('Okami'), `"${pcsx2}" -batch -fullscreen -- "${okami}"`);
  assert.strictEqual(start('Final Fantasy VII'), `"${duck}" -batch -fullscreen -- "${psx}"`);
  assert.strictEqual(start('Metroid Dread'), `"${ryujinx}" --fullscreen "${dread}"`);
  assert.strictEqual(start('Flower'), `"${rpcs3}" "${flower}"`);
  assert.strictEqual(start('Monkey Island 2: LeChuck\'s Revenge'), `"${scumm}" -f monkey2`);
  assert.deepStrictEqual(emulators.parseSfo(Buffer.from('nonsense that is long enough')), {});

  // The same PC gives the same ids: they are how a game on offer is known.
  assert.deepStrictEqual((await games.scan(options)).found.map(({ id }) => id), found.map(({ id }) => id));
  assert.strictEqual(new Set(found.map(({ id }) => id)).size, found.length);

  // Time running out leaves what is certain, and says so.
  const hurried = await games.scan({ ...options, seconds: -1 });
  assert.strictEqual(hurried.stopped, true);
  assert.ok(hurried.found.some(({ name }) => name === 'Roblox Player'));

  // ---- the user's say ----

  write(host.paths().apps, JSON.stringify({ env: {}, apps: [] }));
  let scan = await host.scanGames(options);
  const of = (name) => scan.found.find((one) => one.name === name);
  assert.deepStrictEqual([of('Hollow Knight').kind, of('Homemade').kind, of('Okami').kind], ['game', 'maybe', 'emulated']);
  assert.strictEqual(of('Hollow Knight').place, D('Games', 'Hollow Knight'));
  assert.ok(scan.found.every((one) => !('cmd' in one) && !('detached' in one) && !one.passed));
  assert.deepStrictEqual(await host.offerGames([of('Hollow Knight').id, of('Okami').id]), { ok: true, added: 2 });
  scan = await host.scanGames(options);
  assert.deepStrictEqual([of('Hollow Knight').added, of('Hollow Knight').passed, of('Fallout').passed, of('Homemade').passed], [true, false, true, false]);
  assert.deepStrictEqual(await host.offerGames([of('Fallout').id]), { ok: true, added: 1 });
  scan = await host.scanGames(options);
  assert.deepStrictEqual([of('Fallout').added, of('Fallout').passed], [true, false]);

  // A folder of their own: everything in it is a game, however it looks. Or it
  // is the one game itself.
  exe(at('Elsewhere', 'Plain', 'plain.exe'));
  exe(at('Elsewhere', 'one.exe'));
  exe(at('Elsewhere', 'two.exe'));
  exe(at('Single Game', 'single.exe'));
  assert.deepStrictEqual(host.setGameFolder(at('Elsewhere'), true), { ok: true });
  assert.deepStrictEqual(host.setGameFolder(at('Single Game'), true), { ok: true });
  scan = await host.scanGames(options);
  assert.deepStrictEqual(scan.folders, [at('Elsewhere'), at('Single Game')]);
  assert.deepStrictEqual(['Plain', 'one', 'two', 'Single Game'].map((name) => of(name)?.kind), ['game', 'game', 'game', 'game']);
  host.setGameFolder(at('Single Game'), false);
  assert.deepStrictEqual((await host.scanGames(options)).folders, [at('Elsewhere')]);

  // A program they picked, even one that would never be taken for a game.
  const listed = (name) => JSON.parse(fs.readFileSync(host.paths().apps, 'utf8')).apps.find((one) => one.name === name);
  assert.deepStrictEqual(await host.addProgram(at('Program Files', 'Paint Tool', 'paint.exe')), { ok: true, added: 1, name: 'Paint Tool' });
  assert.strictEqual(listed('Paint Tool').cmd, `"${at('Program Files', 'Paint Tool', 'paint.exe')}"`);
  assert.match((await host.addProgram(at('Program Files', 'Paint Tool', 'paint.exe'))).message, /on offer already/);
  assert.strictEqual((await host.addProgram(write(at('Kart.url'), '[InternetShortcut]\r\nURL=somegame://run/5\r\n'))).name, 'Kart');
  assert.deepStrictEqual(listed('Kart').detached, ['somegame://run/5']);
  assert.match((await host.addProgram(write(at('Site.url'), '[InternetShortcut]\r\nURL=https://example.com/\r\n'))).message, /web page/);
  assert.match((await host.addProgram(write(at('notes.txt')))).message, /not a program/);
  const script = write(at('My Port', 'play_port.bat'));
  assert.deepStrictEqual([(await host.addProgram(script)).name, listed('play port').cmd], ['play port', `cmd.exe /c ""${script}""`]);
  // Three of one name from one place still have a name each.
  for (const [folder, name] of [['a', 'Same Game'], ['b', 'Same Game (This PC)'], ['c', 'Same Game (This PC 2)']]) {
    const file = exe(at(folder, 'Same Game', 'same.exe'));
    assert.strictEqual((await host.addProgram(file)).added, 1);
    assert.strictEqual(listed(name).cmd, `"${file}"`);
  }

  fs.rmSync(root, { recursive: true, force: true });
  console.log('programs tests passed');
})();
