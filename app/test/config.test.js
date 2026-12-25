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

const { streamArgs, pairArgs, quitArgs, pickAsset } = require('../src/main/engine');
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
  'stream', '--quit-after', '192.168.1.20', 'Desktop',
]);

// The engine's own performance overlay flag is an engine argument, so it
// goes before the action.
assert.deepStrictEqual(streamArgs('192.168.1.20', 'Desktop', null, { performanceOverlay: true }), [
  '--performance-overlay', 'stream', '--quit-after', '192.168.1.20', 'Desktop',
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
  'stream', '--quit-after', 'pc', 'Hades',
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
    'stream', '--quit-after', 'pc', 'Hades',
    '--gamepad', 'x360', '--swap-gamepad-buttons',
    '--capture-system-keys', 'never', '--absolute-mouse',
  ],
);
assert.deepStrictEqual(
  streamArgs('pc', 'Hades', null, {
    input: { gamepad: 'auto', swapButtons: false, captureSystemKeys: 'fullscreen', absoluteMouse: false },
  }),
  [
    'stream', '--quit-after', 'pc', 'Hades',
    '--capture-system-keys', 'fullscreen',
  ],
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

// A game keeps its own stream quality choice, per PC: Handheld or Docked.
// Automatic is stored as no choice, so the game keeps following the global
// preset and the dock; values the app does not know are dropped.
assert.deepStrictEqual(config.normalizeGamePresets(null), {});
assert.deepStrictEqual(
  config.normalizeGamePresets({
    pc: { Hades: 'handheld', Portal: 'docked', Gone: 'auto', Bogus: 'ultra' },
    empty: { 'Half-Life 2': 'auto' },
    broken: null,
    bad: 'handheld',
  }),
  { pc: { Hades: 'handheld', Portal: 'docked' } },
);
// The preset a game streams at: its own choice when it has one, otherwise
// the global preset mode, and Automatic when neither names a preset.
assert.strictEqual(config.gameModeFor('auto', null), 'auto');
assert.strictEqual(config.gameModeFor('docked', null), 'docked');
assert.strictEqual(config.gameModeFor('handheld', null), 'handheld');
assert.strictEqual(config.gameModeFor('auto', 'handheld'), 'handheld');
assert.strictEqual(config.gameModeFor('docked', 'handheld'), 'handheld');
assert.strictEqual(config.gameModeFor('handheld', 'docked'), 'docked');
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

console.log('app tests passed');
