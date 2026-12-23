'use strict';

// Tests for the host side, runnable on any platform: whether a stream is
// running, who is paired and what is on offer are all pure reads of the
// engine's own files, so they are checked against real fixture files.
//   node app/test/host.test.js
const assert = require('node:assert');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

// host.js asks electron for its paths when it loads; the stub answers with a
// temporary home, so nothing touches the real machine.
const root = fs.mkdtempSync(path.join(os.tmpdir(), 'solstice-host-'));
const stubPath = path.join(root, 'electron-stub.js');
fs.writeFileSync(stubPath, `
  const path = require('node:path');
  const os = require('node:os');
  module.exports = {
    app: {
      getPath: (name) => name === 'userData' ? ${JSON.stringify(path.join(root, 'userData'))} : path.join(os.tmpdir(), 'solstice-test'),
      getAppPath: () => ${JSON.stringify(root)},
      setLoginItemSettings: () => {},
    },
  };
`, 'utf8');

const Module = require('node:module');
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request, ...rest) {
  return request === 'electron' ? stubPath : resolve.call(this, request, ...rest);
};

// The engine's files live under %LOCALAPPDATA%\Solstice; pointing that at the
// fixture directory is what lets the real paths() be exercised.
process.env.LOCALAPPDATA = root;

const host = require('../src/main/host');

const paths = host.paths();
fs.mkdirSync(paths.config, { recursive: true });

// ---- what the host offers as games ----

fs.writeFileSync(paths.apps, JSON.stringify([
  { name: 'Desktop', cmd: '' },
  { name: 'Hades', cmd: 'steam://rungameid/1145360' },
  { name: '   ' },
  { cmd: 'no name' },
]), 'utf8');
assert.deepStrictEqual(host.appsOnOffer(), ['Desktop', 'Hades']);

fs.writeFileSync(paths.apps, 'not json', 'utf8');
assert.deepStrictEqual(host.appsOnOffer(), []);

fs.rmSync(paths.apps);
assert.deepStrictEqual(host.appsOnOffer(), []);

// ---- who is paired ----

fs.writeFileSync(paths.state, JSON.stringify({
  username: 'solstice',
  devices: [{ uuid: 'abc', name: 'Steam Deck' }, { name: 'Laptop' }],
}), 'utf8');
assert.deepStrictEqual(host.pairedClients(), [
  { uuid: 'abc', name: 'Steam Deck' },
  { uuid: null, name: 'Laptop' },
]);

// The map form, which is what Sunshine writes.
fs.writeFileSync(paths.state, JSON.stringify({
  devices: { xyz: { name: 'Deck OLED' } },
}), 'utf8');
assert.deepStrictEqual(host.pairedClients(), [{ uuid: 'xyz', name: 'Deck OLED' }]);

// An unreadable file reads as nothing paired rather than throwing.
fs.writeFileSync(paths.state, 'not json', 'utf8');
assert.deepStrictEqual(host.pairedClients(), []);

// ---- whether a stream is running ----

const log = (lines) => fs.writeFileSync(paths.log, lines.join('\n'), 'utf8');

assert.strictEqual(host.streaming(), false, 'no log at all means nothing streaming');

log(['Info: CLIENT CONNECTED', 'Info: CLIENT DISCONNECTED']);
assert.strictEqual(host.streaming(), false, 'a client that left is not streaming');

log(['Info: CLIENT DISCONNECTED', 'Info: CLIENT CONNECTED']);
assert.strictEqual(host.streaming(), true, 'a client still connected is streaming');

// A ping timeout ends a session just as a disconnect does.
log(['Info: CLIENT CONNECTED', 'Info: 192.168.1.9: Ping Timeout']);
assert.strictEqual(host.streaming(), false, 'a timed-out session is over');

// A fresh log that has never seen a client is idle.
log(['Info: Configuration UI available']);
assert.strictEqual(host.streaming(), false);

// ---- the engine's config line ----

// The tray setting is rewritten, not appended, so restarts never duplicate it.
fs.writeFileSync(paths.configFile, 'min_log_level = info\nsystem_tray = enabled\n', 'utf8');
host.ensureConfigLine('system_tray', 'disabled');
assert.strictEqual(
  fs.readFileSync(paths.configFile, 'utf8'),
  'min_log_level = info\nsystem_tray = disabled\n',
);

// A config file that does not exist yet is created with just that line.
fs.rmSync(paths.configFile);
host.ensureConfigLine('system_tray', 'disabled');
assert.strictEqual(fs.readFileSync(paths.configFile, 'utf8'), 'system_tray = disabled\n');

// ---- trusted devices ----

// Trusting a device is what lets a trusted Deck pair without the question; the
// record is kept by the address the engine reports for its requests.
assert.deepStrictEqual(host.trustedDevices(), []);
host.trustDevice('Steam Deck', '192.168.1.9');
assert.deepStrictEqual(host.trustedDevices(), [{ name: 'Steam Deck', address: '192.168.1.9' }]);

// Trusting the same address again replaces the record instead of duplicating.
host.trustDevice('Deck OLED', '192.168.1.9');
assert.deepStrictEqual(host.trustedDevices(), [{ name: 'Deck OLED', address: '192.168.1.9' }]);

// An entry without an address can never match a request, so it is refused.
host.trustDevice('Nowhere', '');
assert.deepStrictEqual(host.trustedDevices(), [{ name: 'Deck OLED', address: '192.168.1.9' }]);

host.untrustDevice('192.168.1.9');
assert.deepStrictEqual(host.trustedDevices(), []);

// Forgetting an address that was never trusted is not an error.
host.untrustDevice('10.0.0.9');
assert.deepStrictEqual(host.trustedDevices(), []);

// ---- the shape the window renders ----

const status = host.status();
assert.strictEqual(status.supported, process.platform === 'win32');
assert.ok(Array.isArray(status.clients));
assert.ok(Array.isArray(status.apps));
assert.ok(Array.isArray(status.trusted));
assert.strictEqual(typeof status.running, 'boolean');
assert.strictEqual(typeof status.startAtLogin, 'boolean');
assert.strictEqual(status.credentials, null, 'no account until one is created');
// Unsupported platforms still answer, so the panel can say so rather than
// showing an empty host screen.
if (!host.isSupported()) {
  assert.strictEqual(status.installed, false);
  assert.strictEqual(status.firewall, false);
  assert.strictEqual(status.enginePath, null);
  // Starting a host where there is none must answer instead of throwing.
  assert.strictEqual(host.start().ok, false);
  assert.strictEqual(host.createCredentials().ok, false);
}

console.log('host tests passed');
