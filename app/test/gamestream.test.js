'use strict';

// Pairing with a PC and closing its game without the engine's window: the
// handshake against a stand-in PC, the engine's settings file, the engine's
// part in it, and what its log says about a stream.
//   node app/test/gamestream.test.js
const assert = require('node:assert');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const home = fs.mkdtempSync(path.join(os.tmpdir(), 'solstice-gamestream-'));
process.env.XDG_CONFIG_HOME = path.join(home, 'config');
process.env.SOLSTICE_ENGINE_BIN = path.join(home, 'moonlight');
const Module = require('node:module');
const stubPath = require.resolve('./electron-stub.js');
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request, ...rest) {
  return request === 'electron' ? stubPath : resolve.call(this, request, ...rest);
};

const engine = require('../src/main/engine');
const engineConfig = require('../src/main/engine-config');
const gamestream = require('../src/main/gamestream');
const fakePc = require('./fake-pc');

const wait = (ms) => new Promise((done) => setTimeout(done, ms));
const until = async (check, what) => {
  for (let tries = 0; !check(); tries += 1) {
    assert.ok(tries < 250, `still waiting for ${what}`);
    await wait(20);
  }
};
const me = fakePc.identity();
const settings = path.join(home, 'Moonlight.conf');

// ---- values in the engine's settings ----

for (const value of ['', 'plain', 'a=b;c, d', '"quoted" \\ back', 'one\ntwo\n', 'J\u00f6rg 1', '\u0001a']) {
  assert.strictEqual(engineConfig.decode(engineConfig.encode(value)), value);
}
assert.strictEqual(engineConfig.decode('@ByteArray(a\\nb)'), 'a\nb');
assert.strictEqual(engineConfig.decode('"@ByteArray(a\\x1\\x2z=)"'), 'a\x01\x02z=');
assert.strictEqual(engineConfig.encode('\u0001a'), '"\\x1\\x61"');

(async () => {
  // ---- the handshake ----

  assert.deepStrictEqual(gamestream.signatureOf(me.certificate), me.signature);
  const pcFor = (options) => fakePc.start({ address: '127.0.0.1', clientSignature: me.signature, ...options });
  const pairWith = (pc, options) => gamestream.pair({ address: '127.0.0.1', port: pc.port, pin: '4821', identity: me, ...options });

  let pc = await pcFor({ typed: wait(300).then(() => '4821') });
  const paired = await pairWith(pc, { name: 'Living room Deck' });
  assert.deepStrictEqual(paired, {
    ok: true,
    computer: { address: '127.0.0.1', port: pc.port, uid: 'PC-1', name: 'Desk', certificate: pc.own.certificate },
  });
  assert.strictEqual(pc.waiting.name, 'Living room Deck', 'what the PC shows');
  assert.strictEqual(pc.paired.length, 1);
  assert.strictEqual(pc.asked.at(-1), 'https /pair pairchallenge', 'checked where it counts');

  // ---- closing the game ----

  const info = { uid: 'PC-1', securePort: pc.securePort };
  const close = (options) => gamestream.closeGame({ address: '127.0.0.1', port: pc.port, info, identity: me, certificate: pc.own.certificate, ...options });
  pc.game = 7;
  assert.deepStrictEqual(await close(), { ok: true });
  assert.strictEqual(pc.game, 0);
  pc.game = 7;
  pc.closes = false;
  assert.strictEqual((await close()).ok, false, 'a yes is not enough');
  pc.asked.length = 0;
  const stranger = await close({ certificate: me.certificate });
  assert.match(stranger.detail, /Another PC/);
  assert.ok(!pc.asked.includes('https /cancel'), 'nothing is asked of a PC that is not the one paired with');
  assert.strictEqual((await close({ identity: fakePc.identity() })).ok, false, 'the PC does not listen to just anybody');
  await pc.stop();

  // ---- the games and their pictures ----

  const known = { address: '127.0.0.1', info, identity: me, certificate: pc.own.certificate };
  pc = await pcFor({ typed: '4821' });
  const again = await pairWith(pc);
  assert.strictEqual(await gamestream.knows({ ...known, info: { securePort: pc.securePort }, certificate: again.computer.certificate }), true);
  const asked = { ...known, info: { securePort: pc.securePort }, certificate: again.computer.certificate };
  pc.games = [{ id: 11, title: 'Tom &amp; Jo', picture: fakePc.png(600, 900) }, { id: 12, title: ' Bare ' }, { id: 0, title: 'No number' }];
  assert.deepStrictEqual(await gamestream.games(asked), [{ id: 11, name: 'Tom & Jo' }, { id: 12, name: 'Bare' }]);
  assert.deepStrictEqual(await gamestream.picture({ ...asked, id: 11 }), fakePc.png(600, 900));
  assert.strictEqual(await gamestream.picture({ ...asked, id: 12 }), null);
  assert.strictEqual(await gamestream.knows({ ...asked, identity: fakePc.identity() }), false);
  await assert.rejects(gamestream.knows({ ...asked, certificate: me.certificate }), /Another PC/);

  // A PC that has this Deck already then has it twice, and turns it away until
  // the older one is taken off.
  setTimeout(() => pc.paired.shift(), 900);
  assert.strictEqual((await pairWith(pc)).ok, true);
  const twice = await pairWith(pc, { settleMs: 300 });
  assert.deepStrictEqual([twice.ok, twice.reason], [false, 'twice']);
  assert.match(twice.message, /unpair it under Devices/);
  await pc.stop();

  // ---- when it does not work out ----

  pc = await pcFor({ typed: '0000' });
  let failed = await pairWith(pc);
  assert.deepStrictEqual([failed.ok, failed.reason], [false, 'pin']);
  assert.match(failed.message, /was not the one shown here/);
  assert.strictEqual(pc.gaveUp, true, 'the PC is told, so nobody waits there');
  assert.strictEqual(pc.paired.length, 0);
  await pc.stop();
  failed = await pairWith(pc);
  assert.strictEqual(failed.reason, 'unreachable');

  pc = await pcFor({ typed: null });
  assert.strictEqual((await pairWith(pc)).reason, 'denied');
  await pc.stop();

  // One that was given up is not in the way of the next, though the PC still
  // has it open.
  pc = await pcFor({ typed: wait(800).then(() => '4821') });
  const giveUp = new AbortController();
  const given = pairWith(pc, { signal: giveUp.signal });
  await until(() => pc.waiting, 'the request');
  giveUp.abort();
  assert.strictEqual((await given).ok, false);
  assert.strictEqual((await pairWith(pc)).ok, true);
  await pc.stop();

  // ---- what the engine has to remember ----

  const computer = paired.computer;
  const kept = [
    '[General]',
    `certificate=${engineConfig.encode(`@ByteArray(${me.certificate})`)}`,
    'defaultver=2',
    `key=${engineConfig.encode(`@ByteArray(${me.key})`)}`,
    'width=1280',
    '',
    '[hosts]',
    '1\\apps\\1\\id=881448767',
    '1\\apps\\1\\name=J\u00f6rg',
    '1\\apps\\size=1',
    '1\\hostname=Other',
    '1\\localaddress=127.0.0.1',
    '1\\srvcert=@ByteArray(theirs)',
    '1\\uuid=PC-0',
    'size=1',
    '',
    '[updates]',
    'seen=1',
    '',
  ];
  assert.strictEqual(engineConfig.identity(settings), null, 'before the engine ever ran');
  fs.writeFileSync(settings, kept.join('\n'), 'latin1');
  fs.chmodSync(settings, 0o640);
  assert.deepStrictEqual(engineConfig.identity(settings), { certificate: me.certificate, key: me.key });
  assert.strictEqual(engineConfig.computerCertificate(settings, computer), null);

  engineConfig.saveComputer(settings, computer);
  let lines = fs.readFileSync(settings, 'latin1').split('\n');
  assert.deepStrictEqual(kept.filter((line) => line !== 'size=1' && !lines.includes(line)), [], 'nothing else is touched');
  assert.ok(lines.includes('size=2') && lines.includes('2\\hostname="Desk"') && lines.includes('2\\uuid="PC-1"'), lines.join('\n'));
  assert.ok(lines.indexOf('size=2') < lines.indexOf('[updates]'));
  assert.strictEqual(engineConfig.computerCertificate(settings, computer), pc.own.certificate && computer.certificate);
  if (process.platform !== 'win32') {
    assert.strictEqual(fs.statSync(settings).mode & 0o777, 0o640);
  }

  // The same PC again is the same entry, also under another address.
  engineConfig.saveComputer(settings, { ...computer, address: '10.0.0.9', certificate: me.certificate });
  lines = fs.readFileSync(settings, 'latin1').split('\n');
  assert.ok(lines.includes('size=2'));
  assert.strictEqual(lines.filter((line) => line.startsWith('2\\srvcert=')).length, 1);
  assert.strictEqual(engineConfig.computerCertificate(settings, computer), me.certificate);

  // A newer engine has an id of its own for a PC: the address finds it.
  fs.writeFileSync(settings, '[hosts]\n1\\manualaddress=127.0.0.1\n1\\serverid=sha256:1\n1\\srvcert=@ByteArray()\n1\\uuid=sha256:1\nsize=1\n');
  engineConfig.saveComputer(settings, computer);
  assert.match(fs.readFileSync(settings, 'latin1'), /^1\\srvcert="@ByteArray\(-----BEGIN/m);
  assert.match(fs.readFileSync(settings, 'latin1'), /^size=1$/m);

  // No list yet, and a list the engine was cut short in: it reads the copy.
  fs.writeFileSync(settings, '[General]\ndefaultver=2');
  engineConfig.saveComputer(settings, computer);
  assert.match(fs.readFileSync(settings, 'latin1'), /^\[General\]\ndefaultver=2\n\n\[hosts\]\nsize=1\n1\\hostname="Desk"$/m);
  fs.writeFileSync(settings, '[hosts]\nsize=0\n\n[hostsbackup]\n1\\uuid=PC-1\nsize=1\n');
  engineConfig.saveComputer(settings, computer);
  assert.match(fs.readFileSync(settings, 'latin1').split('[hostsbackup]')[1], /1\\srvcert=/);

  // ---- what the log says about a stream ----

  const follow = (text) => {
    const seen = [];
    const follower = engine.followLog({ onScreen: () => seen.push('on screen'), ended: (said) => seen.push(said) });
    // In pieces, as it comes through a pipe.
    for (let at = 0; at < text.length; at += 37) {
      follower.feed(text.slice(at, at + 37));
    }
    return seen;
  };
  const sdl = (...said) => said.map((text) => `00:00:01 - SDL Info (0): ${text}\n`).join('');
  const setUp = sdl('Starting RTSP handshake...', 'done', 'Starting input stream...', 'done', 'Received first video packet after 200 ms');
  const good = follow(setUp);
  const benign = follow(`00:00:00 - Qt Critical: QEGLPlatformContext: Failed to create context\n${setUp}`);
  const ending = follow(setUp + sdl('Cleaning up platform...', 'done'));
  const dropped = follow(`${setUp}00:09:00 - Qt Critical: Connection terminated\n\nError code: -1\n00:09:00 - SDL Error (0): Connection terminated: -1\n${sdl('Cleaning up platform...')}`);
  const missing = follow('00:00:02 - Qt Critical: Failed to find application Hades\n');
  const refused = follow(sdl('Starting RTSP handshake...', 'failed: 10061', 'Cleaning up platform...'));
  await wait(2300);
  assert.deepStrictEqual(good, ['on screen']);
  assert.deepStrictEqual(benign, ['on screen']);
  assert.deepStrictEqual(ending, ['on screen', null], 'nothing to tell when it just ended');
  assert.deepStrictEqual(dropped, ['on screen', 'Connection terminated']);
  assert.deepStrictEqual(missing, ['Failed to find application Hades']);
  assert.deepStrictEqual(refused, ['The PC did not start the stream (Starting RTSP handshake: failed: 10061).']);

  if (process.platform === 'linux') {
    await withEngine();
  }
  fs.rmSync(home, { recursive: true, force: true });
  console.log('gamestream tests passed');
})().catch((error) => {
  console.error(error);
  process.exit(1);
});

// ---- all of it, with an engine ----

// The engine as far as pairing goes: it makes its certificate the first time
// it runs, knows a PC by what its settings hold, and writes down what it was
// asked and with which look.
async function withEngine() {
  const conf = engineConfig.file('binary');
  const calls = path.join(home, 'calls');
  const seed = path.join(home, 'seed.conf');
  assert.ok(conf.startsWith(process.env.XDG_CONFIG_HOME));
  assert.match(engineConfig.file('flatpak'), /\.var\/app\/com\.moonlight_stream\.Moonlight\/config\/Moonlight Game Streaming Project\/Moonlight\.conf$/);
  fs.writeFileSync(seed, `[General]\ncertificate=${engineConfig.encode(`@ByteArray(${me.certificate})`)}\nkey=${engineConfig.encode(`@ByteArray(${me.key})`)}\n`);
  fs.writeFileSync(process.env.SOLSTICE_ENGINE_BIN, `#!/bin/bash
conf='${conf}'
echo "$1 look=$QT_QUICK_CONTROLS_MATERIAL_BACKGROUND" >> '${calls}'
mkdir -p "$(dirname "$conf")"
[ -f "$conf" ] || cp '${seed}' "$conf"
case "$1" in
  list)
    [ -f '${home}/deaf' ] || ! grep -q 'srvcert="@ByteArray(-----BEGIN' "$conf" || { echo Desktop; echo Hades; exit 0; }
    echo 'Computer Desk has not been paired.' >&2; exit 255 ;;
  pair) exit 0 ;;
  stream)
    if [ "$5" = Desktop ]; then
      echo "00:00:02 - SDL Info (0): Starting input stream..." >&2
      while [ ! -f '${home}/over' ]; do sleep 0.1; done
      echo "00:00:03 - Qt Critical: Connection terminated" >&2
      echo "00:00:03 - SDL Info (0): Cleaning up platform..." >&2
    else
      echo "00:00:02 - Qt Critical: Failed to find application Hades" >&2
    fi
    exec sleep 60 ;;
esac
`, { mode: 0o755 });
  const called = () => {
    const text = fs.existsSync(calls) ? fs.readFileSync(calls, 'utf8').trim().split('\n') : [];
    fs.rmSync(calls, { force: true });
    return text;
  };
  const pair = (address) => new Promise((done) => {
    const started = engine.startPairing(address, '4821', done);
    assert.deepStrictEqual(started, { ok: true });
    assert.deepStrictEqual(engine.pairingState(), { address, pin: '4821', running: true });
    assert.strictEqual(engine.startPairing(address, '1111', done).ok, false, 'one at a time');
  });

  const address = '127.0.0.2';
  const pc = await fakePc.start({ address, port: 47989, typed: '4821', clientSignature: me.signature });
  pc.games = [{ id: 1, title: 'Hades' }, { id: 2, title: 'Desktop' }];
  const result = await pair(address);
  assert.deepStrictEqual(result, { ok: true, listed: { ok: true, apps: ['Desktop', 'Hades'] } });
  assert.strictEqual(engine.pairingState(), null);
  assert.deepStrictEqual(called(), ['list look=', 'list look='], 'the engine is never asked to pair');

  // Its pictures come from the PC, are kept, and go when no game has them.
  const folder = path.join(home, 'art');
  const file = (id) => path.join(folder, `${id}.png`);
  pc.games = [
    { id: 21, title: 'Hades', picture: fakePc.png(600, 900, 'one') },
    { id: 22, title: 'Desktop', picture: fakePc.png(130, 180) },
    { id: 23, title: 'Gone' },
  ];
  assert.deepStrictEqual(await engine.listArt(address, folder), { art: { Hades: file(21) }, ids: { Hades: 21, Desktop: 22, Gone: 23 } });
  assert.deepStrictEqual(fs.readFileSync(file(21)), fakePc.png(600, 900, 'one'));
  pc.asked.length = 0;
  pc.games[0] = { id: 31, title: 'Hades', picture: fakePc.png(600, 900, 'two') };
  assert.deepStrictEqual((await engine.listArt(address, folder)).art, { Hades: file(31) });
  assert.deepStrictEqual(fs.readdirSync(folder).sort(), ['22.png', '31.png']);
  assert.strictEqual(pc.asked.filter((what) => what.includes('appasset')).length, 2, 'only what is new is fetched');
  assert.deepStrictEqual(called(), []);

  // A Deck the PC knows is done at once, without anybody typing a PIN there.
  pc.asked.length = 0;
  assert.strictEqual((await pair(address)).ok, true);
  assert.deepStrictEqual(called(), []);
  assert.ok(!pc.asked.some((what) => what.includes('getservercert')), pc.asked.join());

  // Closing the game goes past the engine too.
  pc.game = 7;
  assert.deepStrictEqual(await engine.quitApp(address), { ok: true });
  assert.strictEqual(pc.game, 0);
  assert.deepStrictEqual(called(), []);

  // A stream that fails: its dialog is closed and its text told.
  const told = new Promise((done) => engine.setTroubleListener(done));
  const seen = [];
  engine.setListener((session) => seen.push(session && session.onScreen));
  assert.deepStrictEqual(engine.start(address, 'Hades', null), { ok: true });
  assert.strictEqual(await told, 'Failed to find application Hades');
  await until(() => !engine.session(), 'the engine to go');
  assert.deepStrictEqual(seen, [false, null]);
  assert.deepStrictEqual(called(), ['stream look=#0e1220']);

  // One that ends because its game was closed from here is no trouble.
  let trouble = null;
  engine.setTroubleListener((text) => { trouble = text; });
  assert.deepStrictEqual(engine.start(address, 'Desktop', null), { ok: true });
  await until(() => engine.session()?.onScreen, 'the stream');
  assert.deepStrictEqual(await engine.quitApp(address), { ok: true });
  fs.writeFileSync(path.join(home, 'over'), '');
  await until(() => !engine.session(), 'the engine to go');
  assert.strictEqual(trouble, null);
  called();

  // An engine that does not take the pairing gets to do the next one itself.
  fs.writeFileSync(path.join(home, 'deaf'), '');
  pc.paired.length = 0;
  const deaf = await pair(address);
  assert.strictEqual(deaf.ok, false);
  assert.match(deaf.message, /window of its own/);
  called();
  assert.strictEqual((await pair(address)).ok, true);
  assert.deepStrictEqual(called(), ['pair look=']);
  await pc.stop();
}
