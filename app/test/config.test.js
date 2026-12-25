'use strict';

// One small, dependency-free test for the piece of the app that decides what
// the engine is asked for: the arguments of a session. Run with:
//   node app/test/config.test.js
const assert = require('node:assert');

// engine.js asks electron for the app paths when it loads, so a stub stands in
// for it here rather than launching the real app.
const Module = require('node:module');
const stubPath = require.resolve('./electron-stub.js');
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request, ...rest) {
  return request === 'electron' ? stubPath : resolve.call(this, request, ...rest);
};

const { streamArgs, pairArgs, quitArgs, pickAsset, parseArt } = require('../src/main/engine');
const config = require('../src/main/config');

// Input choices are per PC and normalised: anything the engine would not
// understand falls back to the default rather than leaving the stream broken.
assert.deepStrictEqual(config.normalizeInput(null), {
  gamepad: 'auto',
  swapButtons: false,
  captureSystemKeys: 'fullscreen',
  absoluteMouse: false,
});
assert.deepStrictEqual(
  config.normalizeInput({
    gamepad: 'ds5',
    swapButtons: true,
    captureSystemKeys: 'always',
    absoluteMouse: true,
  }),
  {
    gamepad: 'ds5',
    swapButtons: true,
    captureSystemKeys: 'always',
    absoluteMouse: true,
  },
);
assert.deepStrictEqual(
  config.normalizeInput({ gamepad: 'bogus', swapButtons: 1, captureSystemKeys: 'sometimes', absoluteMouse: 'yes' }),
  {
    gamepad: 'auto',
    swapButtons: false,
    captureSystemKeys: 'fullscreen',
    absoluteMouse: false,
  },
);

assert.deepStrictEqual(streamArgs('192.168.1.20', 'Desktop', null), [
  'stream', '--no-quit-after', '--game-optimization', '192.168.1.20', 'Desktop',
]);

// The engine's own performance overlay flag is an engine argument, so it
// goes before the action.
assert.deepStrictEqual(streamArgs('192.168.1.20', 'Desktop', null, { performanceOverlay: true }), [
  '--performance-overlay', 'stream', '--no-quit-after', '--game-optimization', '192.168.1.20', 'Desktop',
]);

// Quitting the game on the PC is the engine's own action, on the pairing it
// already has: no Web UI account is needed from this side.
assert.deepStrictEqual(quitArgs('192.168.1.20'), ['quit', '192.168.1.20']);

// Pairing is the engine's own command, with the PIN this app chose: the PIN is
// what the Deck shows and what the PC is told.
assert.deepStrictEqual(pairArgs('192.168.1.20', '4821'), [
  'pair', '192.168.1.20', '--pin', '4821',
]);

const preset = { resolution: '1280x800', fps: 60, bitrate: 15000, videoCodec: 'HEVC', hdr: false };
assert.deepStrictEqual(streamArgs('pc', 'Hades', preset), [
  'stream', '--no-quit-after', '--game-optimization', 'pc', 'Hades',
  '--resolution', '1280x800', '--fps', '60', '--bitrate', '15000',
  '--video-codec', 'HEVC', '--no-hdr',
]);

assert.deepStrictEqual(
  streamArgs('pc', 'Hades', { ...preset, hdr: true }).slice(-1),
  ['--hdr'],
);

// The Input choices go to the engine as its own flags, in the same options
// list as the quality preset. "auto" has no flag: the engine's own choice
// stays; the rest are passed on every stream.
assert.deepStrictEqual(
  streamArgs('pc', 'Hades', null, {
    input: { gamepad: 'x360', swapButtons: true, captureSystemKeys: 'never', absoluteMouse: true },
  }),
  [
    'stream', '--no-quit-after', '--game-optimization', 'pc', 'Hades',
    '--gamepad', 'x360', '--swap-gamepad-buttons',
    '--capture-system-keys', 'never', '--absolute-mouse',
  ],
);
assert.deepStrictEqual(
  streamArgs('pc', 'Hades', null, {
    input: { gamepad: 'auto', swapButtons: false, captureSystemKeys: 'fullscreen', absoluteMouse: false },
  }),
  [
    'stream', '--no-quit-after', '--game-optimization', 'pc', 'Hades',
    '--capture-system-keys', 'fullscreen',
  ],
);

// A game's own launch command is sent to the engine in place of its name;
// without one, the game's name goes as before.
assert.deepStrictEqual(
  streamArgs('pc', 'Hades', null, { launchName: 'Hades (Steam)' }),
  ['stream', '--no-quit-after', '--game-optimization', 'pc', 'Hades (Steam)'],
);
assert.deepStrictEqual(
  streamArgs('pc', 'Hades', null, { launchName: '   ' }),
  ['stream', '--no-quit-after', '--game-optimization', 'pc', 'Hades'],
);

// The engine download picks the official build for the platform: the x86_64
// AppImage on Linux (the Deck) and the x64 portable ZIP on Windows. The
// Windows installer is not used because it installs outside the app's folder.
const assets = [
  { name: 'Moonlight-6.2.0-x86_64.AppImage', browser_download_url: 'https://example.test/linux' },
  { name: 'Moonlight-6.2.0.dmg', browser_download_url: 'https://example.test/mac' },
  { name: 'MoonlightPortable-x64-6.2.0.zip', browser_download_url: 'https://example.test/win' },
  { name: 'MoonlightSetup-6.2.0.exe', browser_download_url: 'https://example.test/setup' },
];
assert.strictEqual(pickAsset(assets, 'linux').browser_download_url, 'https://example.test/linux');
assert.strictEqual(pickAsset(assets, 'win32').browser_download_url, 'https://example.test/win');
assert.strictEqual(pickAsset(assets, 'darwin'), null);
assert.strictEqual(
  pickAsset([{ name: 'MoonlightSetup-6.2.0.exe', browser_download_url: 'https://example.test/setup' }], 'win32'),
  null,
);
assert.strictEqual(pickAsset(null, 'linux'), null);

// Most recently streamed first; games never streamed keep the order the PC
// offered them in after the played ones, and the recent row drops games the
// PC no longer offers.
assert.deepStrictEqual(
  config.orderByPlayed(['Portal', 'Hades', 'Half-Life 2'], { Hades: 200, 'Half-Life 2': 100 }),
  ['Hades', 'Half-Life 2', 'Portal'],
);
assert.deepStrictEqual(config.orderByPlayed(['A', 'B'], null), ['A', 'B']);
assert.deepStrictEqual(config.orderByPlayed(['A', 'B'], { A: 100, B: 100 }), ['A', 'B']);
assert.deepStrictEqual(
  config.recentByPlayed(['Portal', 'Hades', 'Half-Life 2'], { Hades: 200, 'Half-Life 2': 100 }, 1),
  ['Hades'],
);
assert.deepStrictEqual(config.recentByPlayed(['Portal'], { Gone: 500 }), []);

// A game keeps its own stream quality choice, per PC: Handheld, Docked or
// Custom. Automatic is stored as no choice, so the game keeps following the
// global preset and the dock; values the app does not know are dropped.
assert.deepStrictEqual(config.normalizeGamePresets(null), {});
assert.deepStrictEqual(
  config.normalizeGamePresets({
    pc: { Hades: 'handheld', Portal: 'docked', Custom: 'custom', Gone: 'auto', Bogus: 'ultra' },
    empty: { 'Half-Life 2': 'auto' },
    broken: null,
    bad: 'handheld',
  }),
  { pc: { Hades: 'handheld', Portal: 'docked', Custom: 'custom' } },
);
// The preset a game streams at: its own choice when it has one, otherwise
// the global preset mode, and Automatic when neither names a preset.
assert.strictEqual(config.gameModeFor('auto', null), 'auto');
assert.strictEqual(config.gameModeFor('docked', null), 'docked');
assert.strictEqual(config.gameModeFor('handheld', null), 'handheld');
assert.strictEqual(config.gameModeFor('custom', null), 'custom');
assert.strictEqual(config.gameModeFor('auto', 'handheld'), 'handheld');
assert.strictEqual(config.gameModeFor('docked', 'handheld'), 'handheld');
assert.strictEqual(config.gameModeFor('handheld', 'docked'), 'docked');
assert.strictEqual(config.gameModeFor('auto', 'custom'), 'custom');
assert.strictEqual(config.gameModeFor('auto', 'bogus'), 'auto');

// A game can keep its own controller and input choices, per PC: a game with
// no entry follows the PC's Input settings, and bad values fall back to the
// defaults rather than reaching the engine.
assert.deepStrictEqual(config.normalizeGameInputs(null), {});
assert.deepStrictEqual(
  config.normalizeGameInputs({
    pc: {
      Hades: { gamepad: 'ds5', swapButtons: true, captureSystemKeys: 'always', absoluteMouse: true },
      Portal: { gamepad: 'bogus' },
      Broken: null,
      Bad: 'x360',
    },
    empty: { Gone: null },
    broken: null,
  }),
  {
    pc: {
      Hades: { gamepad: 'ds5', swapButtons: true, captureSystemKeys: 'always', absoluteMouse: true },
      Portal: { gamepad: 'auto', swapButtons: false, captureSystemKeys: 'fullscreen', absoluteMouse: false },
    },
  },
);
// Starting a game with its own choices passes those; a game without choices
// keeps using the PC's Input settings.
const pcInput = { gamepad: 'x360', swapButtons: false, captureSystemKeys: 'fullscreen', absoluteMouse: false };
const gameInput = { gamepad: 'ds5', swapButtons: true, captureSystemKeys: 'never', absoluteMouse: true };
assert.deepStrictEqual(config.streamingInput(pcInput, gameInput), gameInput);
assert.deepStrictEqual(config.streamingInput(pcInput, null), pcInput);
assert.deepStrictEqual(config.streamingInput(pcInput, undefined), pcInput);

// Each game can keep its own launch command override, per PC: empty values
// are dropped and a game without one streams under its own name.
assert.deepStrictEqual(config.normalizeGameCommands(null), {});
assert.deepStrictEqual(
  config.normalizeGameCommands({
    pc: { Hades: '  Hades (Steam)  ', Portal: '   ', Broken: null, Number: 4 },
    empty: { Gone: '  ' },
    broken: null,
  }),
  { pc: { Hades: 'Hades (Steam)' } },
);
assert.strictEqual(config.streamingCommand('Hades', 'Hades (Steam)'), 'Hades (Steam)');
assert.strictEqual(config.streamingCommand('Hades', null), 'Hades');
assert.strictEqual(config.streamingCommand('Hades', '   '), 'Hades');

// Pinned games come before the rest of the grid, each group keeping the
// recent-first order; pins the PC no longer offers are ignored, and a pin
// list is cleaned per PC like the other remembered data.
assert.deepStrictEqual(
  config.orderByPinned(
    ['Portal', 'Hades', 'Half-Life 2'],
    { Hades: 300, Portal: 200, 'Half-Life 2': 100 },
    ['Half-Life 2'],
  ),
  ['Half-Life 2', 'Hades', 'Portal'],
);
assert.deepStrictEqual(
  config.orderByPinned(['Portal', 'Hades', 'Half-Life 2'], { Hades: 300, Portal: 200 }, ['Portal', 'Gone']),
  ['Portal', 'Hades', 'Half-Life 2'],
);
assert.deepStrictEqual(config.orderByPinned(['A', 'B'], null, null), ['A', 'B']);
assert.deepStrictEqual(config.normalizePins(null), {});
assert.deepStrictEqual(
  config.normalizePins({ pc: ['Hades', 'Hades', '', 4, 'Portal'], empty: [], broken: 'Hades' }),
  { pc: ['Hades', 'Portal'] },
);

// The per-game last-streamed times the details screen reads are the app's own
// record; a game never streamed has no entry.
config.get().recent = { pc: { Hades: 1234567 } };
assert.deepStrictEqual(config.playedAt('pc'), { Hades: 1234567 });
assert.deepStrictEqual(config.playedAt('missing'), {});

// A backup holds what the user set up - the PCs, the presets, the per-game
// choices, the pins and the recent games - and is refused when the file is not
// one of Solstice's own.
config.get().hosts = [
  { id: 'pc-1', name: 'Living room', address: '192.168.1.20', mac: '3C:7C:3F:1A:2B:9D',
    input: { gamepad: 'ds5', swapButtons: false, captureSystemKeys: 'always', absoluteMouse: false } },
];
config.get().hostId = 'pc-1';
config.get().gamePresets = { 'pc-1': { Hades: 'handheld' } };
config.get().gameInputs = { 'pc-1': { Hades: { gamepad: 'x360' } } };
config.get().gameCommands = { 'pc-1': { Hades: 'Hades (Steam)' } };
config.get().pins = { 'pc-1': ['Hades'] };
config.get().recent = { 'pc-1': { Hades: 1234567 } };
config.get().presetMode = 'docked';

const backup = config.backupData();
assert.strictEqual(backup.format, 'solstice-backup');
assert.deepStrictEqual(backup.hosts.map((host) => host.name), ['Living room']);
assert.deepStrictEqual(backup.gamePresets, { 'pc-1': { Hades: 'handheld' } });
assert.deepStrictEqual(backup.gameCommands, { 'pc-1': { Hades: 'Hades (Steam)' } });
assert.deepStrictEqual(backup.pins, { 'pc-1': ['Hades'] });
assert.deepStrictEqual(backup.recent, { 'pc-1': { Hades: 1234567 } });
assert.strictEqual(backup.presetMode, 'docked');
assert.ok(typeof backup.exportedAt === 'string');

// Loading replaces the current settings with the file's, through the same
// normalisation the app uses on its own file.
const restored = config.restoreBackup({
  format: 'solstice-backup',
  hosts: [{ id: 'pc-2', name: 'Desk', address: '10.0.0.9', input: { gamepad: 'bogus' } }],
  hostId: 'pc-2',
  presetMode: 'handheld',
  presets: {
    handheld: { resolution: '1280x720', fps: 90, bitrate: 20000, videoCodec: 'AV1', hdr: true },
    custom: { resolution: '1600x900', fps: 45, bitrate: 18000, videoCodec: 'H.264', hdr: false },
  },
  recent: { 'pc-2': { Portal: 42 } },
  gamePresets: { 'pc-2': { Portal: 'docked', Hades: 'custom' } },
  gameInputs: { 'pc-2': { Portal: { gamepad: 'switch', absoluteMouse: true } } },
  gameCommands: { 'pc-2': { Portal: '  Portal (Alt)  ', Gone: '   ' } },
  pins: { 'pc-2': ['Portal'] },
});
assert.strictEqual(restored.ok, true);
assert.deepStrictEqual(config.selectedHost().name, 'Desk');
assert.deepStrictEqual(config.selectedHost().input, {
  gamepad: 'auto', swapButtons: false, captureSystemKeys: 'fullscreen', absoluteMouse: false,
});
assert.strictEqual(config.get().presetMode, 'handheld');
assert.strictEqual(config.get().presets.handheld.resolution, '1280x720');
assert.strictEqual(config.get().presets.handheld.fps, 90);
assert.strictEqual(config.get().presets.custom.resolution, '1600x900');
assert.strictEqual(config.get().presets.custom.videoCodec, 'H.264');
assert.deepStrictEqual(config.gamePreset('pc-2', 'Portal'), 'docked');
assert.deepStrictEqual(config.gamePreset('pc-2', 'Hades'), 'custom');
assert.strictEqual(config.gameCommand('pc-2', 'Portal'), 'Portal (Alt)');
assert.strictEqual(config.gameCommand('pc-2', 'Hades'), null);
assert.deepStrictEqual(config.gameCommandsFor('pc-2'), { Portal: 'Portal (Alt)' });
// The Custom preset can be the global mode too, and streams with its own flags.
config.setPresets('custom', config.get().presets);
assert.strictEqual(config.get().presetMode, 'custom');
assert.deepStrictEqual(config.streamingPreset(), {
  resolution: '1600x900', fps: 45, bitrate: 18000, videoCodec: 'H.264', hdr: false,
});
assert.deepStrictEqual(config.gameInput('pc-2', 'Portal').gamepad, 'switch');
// The pins are kept in the backup; they show once the PC's game list is known.
config.get().games = { 'pc-2': ['Portal'] };
assert.deepStrictEqual(config.pinnedGames('pc-2'), ['Portal']);

// A file that is not a Solstice backup leaves the settings alone and says so.
const before = JSON.stringify(config.get());
for (const bad of ['not json at all', '{}', JSON.stringify({ hosts: [] }), JSON.stringify({ format: 'other' }), null]) {
  const refused = config.restoreBackup(bad);
  assert.strictEqual(refused.ok, false, `refuses ${String(bad).slice(0, 20)}`);
  assert.match(refused.message, /not a Solstice backup/);
}
assert.strictEqual(JSON.stringify(config.get()), before);

// The engine's long list says where each game's picture is kept.
{
  const fs = require('node:fs');
  const os = require('node:os');
  const path = require('node:path');
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'solstice art '));
  const picture = (name, width, height) => {
    const header = Buffer.alloc(24);
    header.write('\x89PNG\r\n\x1a\n', 'latin1');
    header.writeUInt32BE(width, 16);
    header.writeUInt32BE(height, 20);
    fs.writeFileSync(path.join(folder, name), header);
    return path.join(folder, name);
  };
  const address = (file) => `file://${process.platform === 'win32' ? '/' : ''}${file.replace(/\\/g, '/')}`;
  const real = picture('1.png', 600, 900);
  const percent = picture('50% off.png', 600, 900);
  const generic = picture('2.png', 130, 180);
  const read = parseArt([
    'Name, ID, HDR Support, App Collection Game, Hidden, Direct Launch, Boxart URL',
    `"Hades",1,true,false,false,false,"${address(real)}"`,
    `"The ""Best"", Game",2,true,false,false,false,"${address(percent)}"`,
    `"Placeholder",3,false,false,false,false,"${address(generic)}"`,
    '"Not yet",4,false,false,false,false,"qrc:/res/no_app_image.png"',
    `"Gone",5,false,false,false,false,"${address(path.join(folder, 'gone.png'))}"`,
    'something else',
  ].join('\r\n'));
  assert.deepStrictEqual(Object.keys(read.art), ['Hades', 'The "Best", Game']);
  assert.strictEqual(path.resolve(read.art.Hades), real);
  assert.strictEqual(path.resolve(read.art['The "Best", Game']), percent);
  assert.deepStrictEqual(read.missing, ['Not yet']);
  assert.deepStrictEqual(read.ids, { Hades: 1, 'The "Best", Game': 2, Placeholder: 3, 'Not yet': 4, Gone: 5 });
  fs.rmSync(folder, { recursive: true });
}

console.log('app tests passed');
