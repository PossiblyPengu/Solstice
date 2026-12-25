'use strict';

// Tests for the host engine as a Windows service: what Windows' answers mean,
// and that nothing from this PC, such as a user's name in a path, can become a
// command in the script that runs with administrator rights. On Windows,
// engine-files.test.js runs that script for real.
//   node app/test/service.test.js
const assert = require('node:assert');
const { spawnSync } = require('node:child_process');
const Module = require('node:module');
const stubPath = require.resolve('./electron-stub.js');
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request, ...rest) {
  return request === 'electron' ? stubPath : resolve.call(this, request, ...rest);
};
const service = require('../src/main/service');

// ---- whether it runs ----

const answer = (state) => `
SERVICE_NAME: SolsticeHost
        TYPE               : 10  WIN32_OWN_PROCESS
        ${state}
                                (STOPPABLE, NOT_PAUSABLE, ACCEPTS_PRESHUTDOWN)
        WIN32_EXIT_CODE    : 0  (0x0)
        SERVICE_EXIT_CODE  : 0  (0x0)
        CHECKPOINT         : 0x0
        WAIT_HINT          : 0x0
`;
assert.strictEqual(service.parseState(0, answer('STATE              : 4  RUNNING')), 'running');
assert.strictEqual(service.parseState(0, answer('ESTADO             : 4  RUNNING').replace(/\n/g, '\r\n')), 'running');
assert.strictEqual(service.parseState(0, answer('STATE              : 1  STOPPED')), 'stopped');
assert.strictEqual(service.parseState(0, answer('STATE              : 2  START_PENDING')), 'changing');
assert.strictEqual(service.parseState(0, answer('STATE              : 3  STOP_PENDING')), 'changing');
assert.strictEqual(service.parseState(1060, '[SC] EnumQueryServicesStatus:OpenService FAILED 1060:\n\nThe specified service does not exist.'), 'missing');
assert.strictEqual(service.parseState(null, undefined), 'missing');

// ---- what the setup says when it ends ----

assert.deepStrictEqual(service.outcome(0), { ok: true });
assert.strictEqual(service.outcome(1223).declined, true);
assert.match(service.outcome(12).message, /could not copy the engine/);
assert.match(service.outcome(16).message, /could not open the firewall/);
assert.match(service.outcome(1).message, /error 1/);
assert.strictEqual(service.outcome(null).ok, false);

// ---- the script ----

const nasty = "C:\\Users\\O'Brien \u2019; calc.exe; $(calc) `\"";
const script = service.installScript({ source: nasty, before: 'C:\\Users\\Jos\u00e9', username: 'solstice', password: 'pa55' });
assert.ok(script.includes("$source = 'C:\\Users\\O''Brien \u2019\u2019; calc.exe; $(calc) `\"'\n"), script);
assert.ok(script.includes("$before = 'C:\\Users\\Jos\u00e9'\n"));
assert.ok(!script.includes('undefined'));

// Windows PowerShell reads both, and takes the path for what it is.
if (process.platform === 'win32') {
  const ask = (code) => spawnSync('powershell', ['-NoProfile', '-NonInteractive', '-EncodedCommand', Buffer.from(code, 'utf16le').toString('base64')], { encoding: 'utf8' });
  const parsed = ask(`$errors = $null; [void][Management.Automation.Language.Parser]::ParseInput([Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('${Buffer.from(script).toString('base64')}')), [ref]$null, [ref]$errors); $errors.Count; $errors | ForEach-Object { $_.Message }`);
  assert.strictEqual(parsed.stdout.trim(), '0', parsed.stdout + parsed.stderr);
  const line = script.split('\n').find((text) => text.includes('$source ='));
  const read = ask(`${line}; [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($source))`);
  assert.strictEqual(Buffer.from(read.stdout.trim(), 'base64').toString('utf8'), nasty);
}

console.log('service tests passed');
