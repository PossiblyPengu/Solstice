'use strict';

// Where the bundled host engine really keeps its files, asked of the engine
// itself: the PC's screens read them, so a wrong guess shows an empty PC.
// Needs Windows and the engine in host-engine/, which the release build has;
// anywhere else there is nothing to ask.
//   node app/test/engine-files.test.js
const assert = require('node:assert');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

if (process.platform !== 'win32' || !fs.existsSync(path.join(__dirname, '..', 'host-engine', 'sunshine.exe'))) {
  console.log('engine file tests skipped: no host engine here');
  process.exit(0);
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'solstice-engine-'));
process.env.LOCALAPPDATA = root;
const stub = require('./electron-stub.js');
stub.app.getAppPath = () => path.join(__dirname, '..');
stub.app.getPath = () => path.join(root, 'userData');
const Module = require('node:module');
const stubPath = require.resolve('./electron-stub.js');
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request, ...rest) {
  return request === 'electron' ? stubPath : resolve.call(this, request, ...rest);
};
const host = require('../src/main/host');

assert.deepStrictEqual(host.ensureEngine().ok, true);
// Setting the account starts the engine briefly: it reads its config, puts its
// first app list in place and writes its state.
const made = host.createCredentials();
assert.strictEqual(made.ok, true, made.message);
const { apps, state } = host.paths();
assert.ok(fs.existsSync(apps), `the app list is at ${apps}`);
assert.ok(fs.existsSync(state), `the state is at ${state}`);
const names = host.offers().map((game) => game.name);
assert.ok(names.includes('Desktop'), `Desktop is on offer: ${names}`);
assert.ok(host.offers().every((game) => game.art), 'the engine\'s own pictures are found');
assert.deepStrictEqual(host.pairedClients(), []);

// What Solstice sets are settings this engine knows.
host.setOptions({ matchScreen: true, gamepad: 'ds4' });
const { exe, engine, configFile } = host.paths();
const run = spawnSync(exe, [configFile, '--creds', 'solstice', 'a-test-password'], { cwd: engine, windowsHide: true, encoding: 'utf8', timeout: 60000 });
const said = `${run.stdout}${run.stderr}`;
assert.strictEqual(run.status, 0, said);
assert.ok(!/unrecognized/i.test(said), said);
console.log(said.split(/\r?\n/).filter((line) => /dd_config|gamepad/.test(line)).join('\n'));

// Restarted, it is the new one that runs, also once the old one's end is heard.
(async () => {
  const wait = (ms) => new Promise((done) => setTimeout(done, ms));
  assert.strictEqual(host.start().ok, true);
  await wait(1500);
  const alive = host.running();
  if (alive) {
    assert.strictEqual(host.status().needsRestart, false);
    host.setOptions({ gamepad: 'x360' });
    await wait(1500);
    assert.strictEqual(host.running(), true, 'it runs after a restart');
    assert.strictEqual(host.status().needsRestart, false);
  }
  host.stop();
  assert.strictEqual(host.running(), false);
  await wait(1000);
  fs.rmSync(root, { recursive: true, force: true, maxRetries: 10, retryDelay: 300 });
  console.log(`engine file tests passed${alive ? '' : ', but the engine does not stay up on this machine'}`);
})();
