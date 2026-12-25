'use strict';

// Tests for the Deck's games, in the real window with a controller that is
// played: every game's buttons are within reach from anywhere in a long list,
// and leaving a game leads back to where the list was. The app behind the
// window is played too. It needs a display:
//   xvfb-run -a npm run test:library
// SHOTS_DIR keeps pictures, ART_DIR has covers for them (0.jpg, 1.jpg, ...).
const assert = require('node:assert');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const { SHOTS_DIR: shots, ART_DIR: art } = process.env;

// ---- the window ----

if (process.type !== 'renderer') {
  const { app, BrowserWindow, ipcMain } = require('electron');
  app.setPath('userData', fs.mkdtempSync(path.join(os.tmpdir(), 'solstice-library-')));
  app.whenReady().then(() => {
    const window = new BrowserWindow({
      width: 1280, height: 800, useContentSize: true, frame: false,
      webPreferences: { preload: __filename, contextIsolation: false, sandbox: false, backgroundThrottling: false },
    });
    ipcMain.handle('shot', async (_event, name) => {
      if (shots) {
        fs.mkdirSync(shots, { recursive: true });
        fs.writeFileSync(path.join(shots, `${name}.png`), (await window.webContents.capturePage()).toPNG());
      }
    });
    ipcMain.on('done', (_event, failure) => {
      console.log(failure || 'library tests passed');
      app.exit(failure ? 1 : 0);
    });
    setTimeout(() => {
      console.log('the library tests did not finish');
      app.exit(1);
    }, 50000);
    window.loadFile(path.join(__dirname, '..', 'src', 'renderer', 'index.html'));
  });
  return;
}

// ---- the app behind it ----

const { ipcRenderer } = require('electron');

const words = ['Amber', 'Ashfall', 'Bright', 'Cinder', 'Deep', 'Ember', 'Fox', 'Glass', 'Harrow', 'Iron', 'Juniper', 'Lantern', 'Meridian', 'North'];
const games = [...words.flatMap((word) => [`${word} Hollow`, `${word} Road`, `${word} Signal`]), '20 Fathoms', 'Österlen'];
const pictures = art ? Object.fromEntries(games.map((name, i) => [name, `file://${path.join(art, `${i % 12}.jpg`)}`])) : {};
const quality = (resolution, fps, bitrate) => ({ resolution, fps, bitrate, videoCodec: 'auto' });
const host = { id: 'pc', name: 'GAMING-PC', address: '192.168.1.20', mac: '3C:7C:3F:1A:2B:9D' };
const state = {
  role: 'client', host, hosts: [host], games, art: pictures,
  presetMode: 'handheld',
  presets: {
    handheld: quality('1280x800', 60, 15000),
    docked: quality('1920x1080', 60, 25000),
    custom: quality('1600x900', 60, 20000),
  },
  gamePresets: {}, gameInputs: {}, gameCommands: {}, confirmQuit: false,
  pins: ['Iron Signal', 'Fox Road'], recent: ['Deep Hollow', 'Glass Road', 'Amber Hollow', 'Fox Road'], played: { 'Deep Hollow': Date.now() - 86400000 },
  session: null, docked: false, update: {}, engine: {}, hostStatus: null,
};
const calls = [];
const told = {};
const answer = () => ({ ok: true, state: { ...state } });
const known = {
  getState: () => ({ ...state }),
  probe: () => true,
  openGame: () => state.open || null,
  setPinned: (name, pinned) => {
    state.pins = pinned ? [...state.pins, name] : state.pins.filter((one) => one !== name);
    return { ...state };
  },
  setGamePreset: (name, value) => {
    state.gamePresets = { ...state.gamePresets, [name]: value };
    return { ...state };
  },
  startStream: (name) => {
    state.session = { app: name, address: host.address, onScreen: false, presetMode: 'handheld' };
    return answer();
  },
  stopStream: () => {
    state.open = state.session.app;
    state.session = null;
    return { ...state };
  },
  // Takes as long as the test wants.
  addToSteam: () => new Promise((resolve) => {
    told.added = () => resolve(answer());
  }),
};
window.solstice = new Proxy({}, {
  get: (_target, name) => (name.startsWith('on')
    ? (listener) => { told[name] = listener; }
    : async (...given) => {
      calls.push([name, ...given]);
      return known[name] ? known[name](...given) : answer();
    }),
});

// ---- the controller ----

const PRESS = { a: 0, b: 1, x: 2, y: 3, l1: 4, r1: 5, l2: 6, r2: 7, up: 12, down: 13, left: 14, right: 15 };
const pad = { connected: true, axes: [0, 0], buttons: Array.from({ length: 17 }, () => ({ pressed: false })) };
navigator.getGamepads = () => [pad];
document.hasFocus = () => true;

const $ = (selector) => document.querySelector(selector);
const wait = (time) => new Promise((resolve) => {
  setTimeout(resolve, time);
});
// The window looks at the controller once per frame, however long one takes.
async function frames(count) {
  for (let i = 0; i < count; i += 1) {
    await new Promise(requestAnimationFrame);
  }
}
async function press(...names) {
  for (const name of names) {
    pad.buttons[PRESS[name]].pressed = true;
    await frames(2);
    pad.buttons[PRESS[name]].pressed = false;
    await frames(2);
  }
}
// The list glides to where it is going.
async function still() {
  for (let same = 0, last = null; same < 8; await frames(2)) {
    const now = $('.shelves').scrollTop;
    same = now === last ? same + 1 : 0;
    last = now;
  }
}
const shot = async (name) => {
  if (shots) {
    await wait(700);
    await ipcRenderer.invoke('shot', name);
  }
};

const at = () => document.activeElement.innerText.trim().split('\n')[0];
const title = () => $('.gamepage h1')?.innerText;
const hints = () => $('.padbar').innerText.replace(/\s+/g, ' ');
const tileAt = () => document.activeElement.closest('.tile')?.dataset.app;

async function run() {
  while (!$('.shelves')) {
    await wait(20);
  }
  window.dispatchEvent(new Event('gamepadconnected'));
  await press('down');
  await press('b');
  assert.strictEqual(tileAt(), 'Iron Signal');
  assert.strictEqual(hints(), 'A Open X Unpin Y Quality L2 R2 Next letter B To the top');
  await shot('list');

  // Far down in the list, a game's page is one press away, and it is about
  // that game.
  await press('down', 'down', 'down', 'down', 'right');
  await still();
  const deep = tileAt();
  const scrolled = $('.shelves').scrollTop;
  assert.ok(scrolled > 200, 'the list has scrolled');
  await shot('list-down');
  await press('a');
  assert.strictEqual(title(), deep);
  assert.strictEqual(at(), 'Stream');
  assert.strictEqual($('.tabs'), null, 'the page has the window for itself');
  assert.strictEqual(hints(), 'A Choose X Pin Y Quality B Back');
  await shot('page');
  await press('down');
  assert.match(at(), /^Quality: Handheld/);
  await press('right');
  assert.strictEqual(at(), 'Pin');
  await press('right');
  assert.strictEqual(at(), 'Add to Steam');
  await press('left', 'left', 'up');
  assert.strictEqual(at(), 'Stream');
  await press('up');
  assert.strictEqual(at(), 'All games');

  // Back to the same place in the list.
  await press('b');
  assert.strictEqual(tileAt(), deep);
  assert.ok(Math.abs($('.shelves').scrollTop - scrolled) < 2, 'the list is where it was');
  await press('right');
  assert.notStrictEqual(tileAt(), deep);
  await press('left');

  // Each button leaves the controller on it.
  await press('a', 'down', 'a');
  assert.ok($('.sheet'), 'the qualities are listed');
  await press('down', 'down', 'a');
  await frames(2);
  assert.deepStrictEqual(calls.at(-1), ['setGamePreset', deep, 'docked']);
  assert.match(at(), /^Quality: Docked/);
  await press('a', 'b');
  assert.match(at(), /^Quality: Docked/, 'also when nothing is chosen');
  await press('right', 'a');
  assert.deepStrictEqual(calls.at(-1), ['setPinned', deep, true]);
  assert.strictEqual(at(), 'Unpin');
  await press('right', 'a', 'a');
  assert.strictEqual(at(), 'Adding…');
  told.added();
  await frames(2);
  assert.strictEqual(at(), 'Add to Steam');
  assert.strictEqual(calls.filter(([name]) => name === 'addToSteam').length, 1, 'pressed twice, added once');
  await press('l1');
  assert.strictEqual(title(), deep, 'the screens do not switch under a page');

  // X and Y work on both, for the game in question.
  await press('x');
  assert.deepStrictEqual(calls.at(-1), ['setPinned', deep, false]);
  await press('b', 'y');
  assert.strictEqual($('.sheet h2').innerText, `Quality for ${deep}`);
  await press('b');
  assert.strictEqual(tileAt(), deep);

  // Up to everything above the games in two presses, and through the letters.
  await press('b');
  await still();
  assert.strictEqual(tileAt(), 'Iron Signal');
  assert.strictEqual($('.shelves').scrollTop, 0);
  await press('up');
  assert.strictEqual(tileAt(), undefined);
  await press('down', 'r2');
  assert.strictEqual(tileAt(), 'Deep Hollow', 'the next shelf');
  await press('r2');
  assert.strictEqual(tileAt(), '20 Fathoms');
  await press('r2', 'r2', 'r2');
  assert.strictEqual(tileAt(), 'Cinder Hollow');
  await press('right', 'l2');
  assert.strictEqual(tileAt(), 'Cinder Hollow', 'its own letter first');
  await press('l2');
  assert.strictEqual(tileAt(), 'Bright Hollow');
  for (let i = 0; i < 20; i += 1) {
    await press('r2');
  }
  assert.strictEqual(tileAt(), 'Österlen');

  // Streaming: two presses from the list. Pressing on while it starts must not
  // end it.
  await press('a', 'a', 'a', 'a');
  assert.strictEqual(state.session?.app, 'Österlen');
  assert.strictEqual(calls.filter(([name]) => name === 'startStream').length, 1);
  if (!title()) {
    await press('a');
  }
  assert.match($('.eyebrow, .hostline').innerText, /Starting/);
  state.session = { ...state.session, onScreen: true };
  await told.onSessionChanged();
  await frames(2);
  assert.strictEqual(title(), 'Österlen');
  assert.strictEqual(at(), 'End stream');
  await shot('streaming');

  // Another game meanwhile leads back to the one that runs.
  await press('b', 'left', 'a');
  assert.strictEqual(at(), 'Go to Österlen');
  await press('b');
  assert.strictEqual($('.hostline').innerText.replace(/\s+/g, ' '), 'Streaming Österlen from GAMING-PC Show game');
  await press('right', 'a');
  assert.strictEqual(at(), 'End stream');
  await press('a');
  await told.onSessionChanged();
  await frames(2);
  assert.strictEqual(at(), 'Resume');
  assert.match($('.eyebrow').innerText, /Still open on GAMING-PC/i);
  await shot('open');

  // By touch and by keyboard.
  $('.goback').click();
  $('.tile[data-app="Fox Road"]').click();
  assert.strictEqual(title(), 'Fox Road');
  document.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape', bubbles: true }));
  document.body.dispatchEvent(new KeyboardEvent('keydown', { key: 'PageDown', bubbles: true }));
  assert.strictEqual(tileAt(), 'Deep Hollow');
}

window.addEventListener('load', () => {
  run().then(() => ipcRenderer.send('done'), (error) => ipcRenderer.send('done', error.stack));
});
