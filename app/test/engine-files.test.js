'use strict';

// Hosting with the real engine: setting it up as a service over an older
// Solstice, where it keeps its files, and changing them through its API. Every
// other test uses a stand-in, so this is what shows that the stand-in is right.
// Needs Windows with administrator rights and the engine in host-engine/, which
// the release build has; anywhere else there is nothing to ask. It sets up
// hosting for real, so it will not run on a PC where Solstice already does.
//   node app/test/engine-files.test.js
const assert = require('node:assert');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');

const bundled = path.join(__dirname, '..', 'host-engine');
if (process.platform !== 'win32' || !fs.existsSync(path.join(bundled, 'sunshine.exe'))) {
  console.log('engine file tests skipped: no host engine here');
  process.exit(0);
}

// The kind of folder a person's name makes.
const root = fs.mkdtempSync(path.join(os.tmpdir(), "solstice O'Brien "));
process.env.LOCALAPPDATA = root;
const stub = require('./electron-stub.js');
stub.app.getAppPath = () => path.join(__dirname, '..');
stub.app.getPath = () => path.join(root, 'Jos\u00e9');
stub.nativeImage = { createFromPath: () => ({ isEmpty: () => true }) };
const Module = require('node:module');
const stubPath = require.resolve('./electron-stub.js');
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request, ...rest) {
  return request === 'electron' ? stubPath : resolve.call(this, request, ...rest);
};
const host = require('../src/main/host');
const service = require('../src/main/service');
const diagnostics = require('../src/main/diagnostics');

const wait = (ms) => new Promise((done) => setTimeout(done, ms));
const ok = (result) => assert.strictEqual(result.ok, true, `${result.message} ${JSON.stringify(diagnostics.list?.() || '')}`);
const powershell = (code) => spawnSync('powershell', ['-NoProfile', '-Command', code], { encoding: 'utf8' }).stdout.trim();

assert.strictEqual(service.state(), 'missing', 'hosting is already set up on this PC');

(async () => {
  const { engine, exe, state, configFile, log } = host.paths();
  try {
    // ---- what an older Solstice left: an engine of the user's own, running ----

    const before = path.join(root, 'Solstice', 'engine');
    const beforeConfig = path.join(root, 'Solstice', 'config', 'sunshine.conf');
    fs.cpSync(bundled, before, { recursive: true });
    fs.mkdirSync(path.dirname(beforeConfig), { recursive: true });
    fs.writeFileSync(beforeConfig, 'gamepad = ds4\nsystem_tray = enabled\n');
    const oldExe = path.join(before, 'sunshine.exe');
    assert.strictEqual(spawnSync(oldExe, [beforeConfig, '--creds', 'solstice', 'old'], { cwd: before, windowsHide: true }).status, 0);
    const oldState = path.join(before, 'config', 'sunshine_state.json');
    const kept = JSON.parse(fs.readFileSync(oldState, 'utf8'));
    kept.root = { ...kept.root, uniqueid: '0123456789ABCDEF', named_devices: [{ name: 'Steam Deck', uuid: 'A-1', cert: 'x' }] };
    fs.writeFileSync(oldState, JSON.stringify(kept));
    const oldApps = path.join(before, 'config', 'apps.json');
    const apps = JSON.parse(fs.readFileSync(oldApps, 'utf8'));
    apps.apps.push({ name: 'Hades', detached: ['steam://rungameid/1145360'], 'solstice-id': 'steam:1145360' });
    fs.writeFileSync(oldApps, JSON.stringify(apps));
    const running = spawn(oldExe, [beforeConfig], { cwd: before, windowsHide: true, stdio: 'ignore' });
    const ended = new Promise((done) => running.on('exit', done));

    assert.strictEqual(host.status().installed, false);
    assert.strictEqual(host.status().upgrade, true);
    assert.strictEqual((await host.start()).ok, false, 'nothing starts before it is set up');

    // ---- setting it up ----

    ok(await host.install());
    await ended;
    const now = host.status();
    assert.strictEqual(now.installed, true);
    assert.strictEqual(now.upgrade, false);
    assert.strictEqual(now.updateAvailable, false);
    assert.strictEqual(now.running, false);
    assert.strictEqual(now.firewall, true);
    assert.strictEqual(now.options.gamepad, 'ds4');
    assert.deepStrictEqual(now.clients, [{ uuid: 'A-1', name: 'Steam Deck' }]);
    assert.ok(['Desktop', 'Hades'].every((name) => now.apps.some((game) => game.name === name)), JSON.stringify(now.apps));
    assert.ok(now.apps.find((game) => game.name === 'Desktop').art, 'the engine\'s own pictures are found');
    assert.deepStrictEqual(fs.readdirSync(before), ['config'], 'the old engine is gone, its files are not');
    assert.ok(!fs.existsSync(path.join(root, 'Jos\u00e9', 'elevated.ps1')), 'the script holds the password');
    assert.match(fs.readFileSync(configFile, 'utf8'), /^system_tray = disabled\r?$/m);

    // What runs with these rights is only writable with these rights.
    for (const file of [engine, exe, path.join(engine, 'tools', 'sunshinesvc.exe'), configFile, state]) {
      const rights = spawnSync('icacls', [file], { encoding: 'utf8' }).stdout;
      const others = rights.split(/\r?\n/).filter((line) => /\\\S/.test(line) && !/SYSTEM|Administrators|TrustedInstaller|CREATOR OWNER/.test(line.replace(file, '')));
      assert.ok(others.every((line) => !/\((F|M|W|WD|AD)[,)]/.test(line)), rights);
    }
    const keys = spawnSync('icacls', [path.join(engine, 'config', 'credentials')], { encoding: 'utf8' }).stdout;
    assert.ok(!/Users|Everyone/.test(keys.replace(engine, '')), keys);

    // ---- running it ----

    ok(await host.start());
    assert.strictEqual(host.status().running, true);
    assert.strictEqual(host.status().needsRestart, false);
    const owner = powershell('Get-CimInstance Win32_Process -Filter "Name=\'sunshine.exe\'" | ForEach-Object { (Invoke-CimMethod -InputObject $_ -MethodName GetOwner).User }');
    assert.strictEqual(owner, 'SYSTEM');
    assert.deepStrictEqual((await host.pendingPairings()).ok, true, 'the account works');

    // ---- games and settings, through the engine ----

    await host.scanGames({
      query: async () => ({ steam: null, gog: [{ id: '1', name: 'The Witcher 3', exe: process.execPath, dir: path.dirname(process.execPath) }], ubisoft: [], xbox: [] }),
      steamRoot: path.join(root, 'nowhere'),
      epicManifests: path.join(root, 'nowhere'),
    });
    assert.deepStrictEqual(await host.addGames(['gog:1']), { ok: true, added: 1 });
    const added = JSON.parse(fs.readFileSync(host.paths().apps, 'utf8')).apps.find((app) => app['solstice-id'] === 'gog:1');
    assert.strictEqual(added.name, 'The Witcher 3');
    assert.ok(added.cmd.includes('node.exe'), added.cmd);
    assert.strictEqual(added['prep-cmd'].length, 1);
    ok(await host.removeGame('steam:1145360'));
    const names = host.offers().map((game) => game.name);
    assert.ok(!names.includes('Hades') && names.includes('The Witcher 3') && names.includes('Desktop'), names.join());

    ok(await host.setOptions({ matchScreen: true, gamepad: 'x360' }));
    assert.strictEqual(host.status().starting, true, 'it starts again to use them');
    ok(await host.start());
    assert.strictEqual(host.status().running, true);
    assert.strictEqual(host.status().needsRestart, false);
    assert.deepStrictEqual([host.options().matchScreen, host.options().gamepad], [true, 'x360']);
    const said = fs.readFileSync(log, 'utf8');
    assert.ok(!/unrecognized/i.test(said), said);
    console.log(said.split(/\r?\n/).filter((line) => /dd_config|gamepad|priority|privilege/i.test(line)).join('\n'));

    // ---- a newer engine over it, while it runs ----

    ok(await host.install());
    assert.strictEqual(host.running(), false);
    assert.ok(host.offers().some((game) => game.name === 'The Witcher 3'));
    assert.strictEqual(host.options().gamepad, 'x360');
    assert.strictEqual(host.pairedClients().length, 1);
    ok(await host.start());
    ok(await host.stop());
    assert.strictEqual(service.state(), 'stopped');
    assert.strictEqual(powershell('@(Get-Process sunshine -ErrorAction SilentlyContinue).Count'), '0');
    console.log('engine file tests passed');
  } catch (error) {
    console.error(error);
    for (const file of [log, path.join(process.env.SystemRoot, 'Temp', 'sunshine.log')]) {
      console.error(`--- ${file}\n${fs.existsSync(file) ? fs.readFileSync(file, 'utf8').slice(-4000) : 'not there'}`);
    }
    console.error(powershell('query session; Get-Service SolsticeHost | Format-List *'));
    process.exitCode = 1;
  } finally {
    spawnSync('net', ['stop', service.NAME], { stdio: 'ignore' });
    spawnSync('sc.exe', ['delete', service.NAME], { stdio: 'ignore' });
    for (const protocol of ['TCP', 'UDP']) {
      spawnSync('netsh', ['advfirewall', 'firewall', 'delete', 'rule', `name=Solstice Host (${protocol})`], { stdio: 'ignore' });
    }
    await wait(2000);
    for (const folder of [engine, root]) {
      fs.rmSync(folder, { recursive: true, force: true, maxRetries: 10, retryDelay: 300 });
    }
  }
})();
