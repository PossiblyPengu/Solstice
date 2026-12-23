'use strict';

// The real Moonlight and the real Sunshine on one Linux machine: pairing, the
// list of games, a stream and closing a game, with an eye on the screen the
// whole time. It is what shows that Moonlight still keeps its settings where
// and how Solstice expects them, and that none of it opens a window.
// Needs a screen (Xvfb will do), xwininfo, import (ImageMagick) and the paths
// of both engines; without them there is nothing to ask.
//   SOLSTICE_ENGINE_BIN=... SUNSHINE_BIN=... xvfb-run node app/test/real-engines.test.js
const assert = require('node:assert');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');

const sunshine = process.env.SUNSHINE_BIN;
if (process.platform !== 'linux' || !process.env.SOLSTICE_ENGINE_BIN || !sunshine || !process.env.DISPLAY) {
  console.log('real engine tests skipped: the engines are not here');
  process.exit(0);
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'solstice-real-'));
const shots = process.env.SHOTS_DIR || path.join(root, 'shots');
fs.mkdirSync(shots, { recursive: true });
process.env.XDG_CONFIG_HOME = path.join(root, 'moonlight');
const Module = require('node:module');
const stubPath = require.resolve('./electron-stub.js');
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request, ...rest) {
  return request === 'electron' ? stubPath : resolve.call(this, request, ...rest);
};
const discover = require('../src/main/discover');
const engine = require('../src/main/engine');
const engineConfig = require('../src/main/engine-config');
const host = require('../src/main/pairing');
const fakePc = require('./fake-pc');
const diagnostics = require('../src/main/diagnostics');

const wait = (ms) => new Promise((done) => setTimeout(done, ms));
const account = { username: 'solstice', password: 'test' };
const PORT = 47990;
const PC = '127.0.0.1';

// The windows somebody would see, by title.
function windows() {
  const { stdout } = spawnSync('xwininfo', ['-root', '-tree'], { encoding: 'utf8' });
  return [...stdout.matchAll(/^\s+0x\w+ "([^"]*)".*?\s(\d+)x(\d+)\+/gm)]
    .filter(([, , width, height]) => Number(width) > 50 && Number(height) > 50)
    .map(([, title]) => title);
}

const shot = (name) => spawnSync('import', ['-window', 'root', path.join(shots, `${name}.png`)]);

// Do something while watching the screen: what it came to, and what was seen.
async function watching(work) {
  const seen = new Set();
  let going = true;
  const eye = (async () => {
    while (going) {
      windows().forEach((title) => seen.add(title));
      await wait(100);
    }
  })();
  try {
    return { result: await work(), seen: [...seen] };
  } finally {
    going = false;
    await eye;
  }
}

(async () => {
  const picture = path.join(root, 'clock.png');
  fs.writeFileSync(picture, fakePc.png(600, 900));
  const conf = path.join(root, 'sunshine', 'sunshine.conf');
  fs.mkdirSync(path.dirname(conf), { recursive: true });
  fs.writeFileSync(conf, [
    'system_tray = disabled',
    'encoder = software',
    'upnp = disabled',
    `file_apps = ${path.join(root, 'sunshine', 'apps.json')}`,
    `file_state = ${path.join(root, 'sunshine', 'state.json')}`,
    `credentials_file = ${path.join(root, 'sunshine', 'state.json')}`,
    `log_path = ${path.join(root, 'sunshine', 'sunshine.log')}`,
    `pkey = ${path.join(root, 'sunshine', 'key.pem')}`,
    `cert = ${path.join(root, 'sunshine', 'cert.pem')}`,
    '',
  ].join('\n'));
  fs.writeFileSync(path.join(root, 'sunshine', 'apps.json'), JSON.stringify({ env: {}, apps: [{ name: 'Desktop' }, { name: 'Clock', cmd: 'sleep 600', 'image-path': picture }] }));
  assert.strictEqual(spawnSync(sunshine, [conf, '--creds', account.username, account.password], { encoding: 'utf8' }).status, 0);
  const pc = spawn(sunshine, [conf], { stdio: 'ignore' });
  let failed = null;
  try {
    let info = null;
    for (let tries = 0; !info && tries < 60; tries += 1) {
      await wait(500);
      info = await discover.identify(PC);
    }
    assert.ok(info, 'Sunshine answers');
    console.log(`Moonlight: ${engine.version()}, the PC: ${JSON.stringify(info)}`);
    assert.deepStrictEqual(windows(), [], 'the screen is empty');

    // ---- pairing ----

    const pair = (typed) => new Promise((done, stuck) => {
      const started = engine.startPairing(PC, '4821', done);
      assert.deepStrictEqual(started, { ok: true });
      (async () => {
        for (let tries = 0; tries < 120; tries += 1) {
          const { pending } = await host.pending(account, PORT);
          if (pending.length) {
            console.log('the PC is asked by', pending.at(-1).name);
            const approved = await host.approve(account, PORT, { pairingId: pending.at(-1).id, pin: typed, name: 'Steam Deck' });
            console.log('the PC says', JSON.stringify(approved));
            return;
          }
          await wait(250);
        }
        throw new Error('the PC was never asked');
      })().catch(stuck);
    });

    const wrong = await watching(() => pair('0000'));
    assert.strictEqual(wrong.result.ok, false);
    assert.match(wrong.result.message, /was not the one shown here/);
    const right = await watching(() => pair('4821'));
    assert.strictEqual(right.result.ok, true, JSON.stringify([right.result, diagnostics.list()]));
    assert.deepStrictEqual(right.result.listed.apps, ['Clock', 'Desktop']);
    assert.deepStrictEqual([...wrong.seen, ...right.seen], [], 'nothing appears on the screen');
    // Again, over what Moonlight has written by now: there is nothing to do, so
    // nobody has to type anything.
    const again = await watching(() => new Promise((done) => engine.startPairing(PC, '1111', done)));
    assert.deepStrictEqual([again.result.ok, again.seen], [true, []], JSON.stringify(diagnostics.list()));

    // And with the PC forgotten here but not there. It then has this Deck twice,
    // which Solstice on the PC sorts out.
    const settings = engineConfig.file('binary');
    fs.writeFileSync(settings, fs.readFileSync(settings, 'latin1').replace(/^\d+\\srvcert=.*$/gm, ''), 'latin1');
    const forgotten = pair('4821');
    const state = path.join(root, 'sunshine', 'state.json');
    const devices = () => JSON.parse(fs.readFileSync(state, 'utf8')).root.named_devices;
    for (let tries = 0; devices().length < 2 && tries < 40; tries += 1) {
      await wait(250);
    }
    console.log('on the PC twice', devices().length === 2, 'taken off', await host.dropDoubles(account, PORT, devices()));
    assert.strictEqual((await forgotten).ok, true, JSON.stringify(diagnostics.list()));
    assert.strictEqual(devices().length, 1);

    // The pictures, without the engine.
    const folder = path.join(root, 'art');
    const { art, ids } = await engine.listArt(PC, folder);
    assert.deepStrictEqual([Object.keys(art), Object.keys(ids).sort()], [['Clock'], ['Clock', 'Desktop']]);
    assert.ok(fs.readFileSync(art.Clock).equals(fs.readFileSync(picture)));

    // ---- a stream ----

    const troubles = [];
    let onScreen = false;
    engine.setTroubleListener((text) => troubles.push(text));
    engine.setListener((session) => { onScreen = onScreen || Boolean(session?.onScreen); });
    const stream = await watching(async () => {
      assert.deepStrictEqual(engine.start(PC, 'Clock', { resolution: '1280x800', fps: 30, bitrate: 5000, videoCodec: 'H.264', hdr: false }), { ok: true });
      for (let tries = 0; tries < 100 && engine.session() && !onScreen; tries += 1) {
        shot(`start-${String(tries).padStart(3, '0')}`);
        await wait(100);
      }
      await wait(3000);
      shot('stream');
      return { onScreen, troubles, session: engine.session() };
    });
    console.log('stream', JSON.stringify(stream));
    const open = await discover.identify(PC);
    console.log('open on the PC', open.game);
    if (open.game) {
      const closed = await engine.quitApp(PC);
      assert.deepStrictEqual(closed, { ok: true }, JSON.stringify(diagnostics.list()));
      assert.strictEqual((await discover.identify(PC)).game, 0);
    }
    for (let tries = 0; tries < 80 && engine.session(); tries += 1) {
      await wait(100);
    }
    console.log('after closing the game', JSON.stringify({ session: engine.session(), troubles }));
    assert.deepStrictEqual(troubles, [], 'a stream that ends because the game was closed is no trouble');
    engine.stop();
    for (let tries = 0; tries < 80 && engine.session(); tries += 1) {
      await wait(100);
    }
    assert.strictEqual(engine.session(), null);

    // A game that is not there: Moonlight asks for its dialog to be closed.
    troubles.length = 0;
    assert.deepStrictEqual(engine.start(PC, 'Not there', null), { ok: true });
    for (let tries = 0; tries < 300 && engine.session(); tries += 1) {
      if (tries % 10 === 0) {
        shot(`missing-${String(tries).padStart(3, '0')}`);
      }
      await wait(100);
    }
    assert.strictEqual(engine.session(), null, 'the dialog is gone by itself');
    assert.match(troubles.join(), /Not there/);
    await wait(500);
    assert.deepStrictEqual(windows(), []);
    console.log('real engine tests passed');
  } catch (error) {
    failed = error;
    console.error(error);
    console.error(JSON.stringify(diagnostics.list(), null, 1));
    const log = path.join(root, 'sunshine', 'sunshine.log');
    console.error(fs.existsSync(log) ? fs.readFileSync(log, 'utf8').slice(-6000) : 'no Sunshine log');
  } finally {
    engine.stop();
    pc.kill('SIGTERM');
    await wait(1500);
    process.exit(failed ? 1 : 0);
  }
})();
