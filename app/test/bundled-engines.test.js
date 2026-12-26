'use strict';

// The packaged app must be standalone: Moonlight ships inside the app's
// resources/bin and the Windows installer also carries Sunshine in
// resources/host-engine. This checks the packaging map, the official asset
// selection, and that the bundled Moonlight is the engine resolution finds.
const assert = require('node:assert');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const pkg = require('../package.json');
const roots = new Set(pkg.build.extraResources.map((entry) => entry.from));
assert.ok(roots.has('bin'), 'Moonlight is not packaged from bin/');
assert.ok(roots.has('host-engine'), 'Sunshine is not packaged from host-engine/');
assert.ok(pkg.build.extraResources.some((entry) => entry.from === 'bin' && entry.to === 'bin'));
assert.ok(pkg.build.extraResources.some((entry) => entry.from === 'host-engine' && entry.to === 'host-engine'));

const { assetFor } = require('../scripts/fetch-engines.js');
const moonlightLinux = assetFor('moonlight', 'linux');
const moonlightWindows = assetFor('moonlight', 'win32');
const sunshineWindows = assetFor('sunshine', 'win32');
assert.ok(moonlightLinux, 'Moonlight has no Linux asset pattern');
assert.ok(moonlightWindows, 'Moonlight has no Windows asset pattern');
assert.ok(sunshineWindows, 'Sunshine has no Windows asset pattern');
assert.strictEqual(assetFor('sunshine', 'linux'), null, 'Sunshine is only needed by the Windows host');
const assets = [
  { name: 'Moonlight-6.2.0-x86_64.AppImage', browser_download_url: 'https://example.test/moonlight-linux' },
  { name: 'MoonlightPortable-x64-6.2.0.zip', browser_download_url: 'https://example.test/moonlight-win' },
  { name: 'Sunshine-Windows-AMD64-lite.zip', browser_download_url: 'https://example.test/sunshine-win' },
  { name: 'MoonlightSetup-6.2.0.exe', browser_download_url: 'https://example.test/installer' },
];
assert.strictEqual(moonlightLinux(assets).name, 'Moonlight-6.2.0-x86_64.AppImage');
assert.strictEqual(moonlightWindows(assets).name, 'MoonlightPortable-x64-6.2.0.zip');
assert.strictEqual(sunshineWindows(assets).name, 'Sunshine-Windows-AMD64-lite.zip');
assert.strictEqual(moonlightLinux([{ name: 'Moonlight-6.2.0.dmg', browser_download_url: 'https://example.test/mac' }]), null);

// The resource folder the packaged app carries wins over a missing download
// directory and is reported as the bundled engine.
const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'solstice-bundled-'));
const previousResources = process.resourcesPath;
const previousOverride = process.env.SOLSTICE_ENGINE_BIN;
const stubPath = require.resolve('./electron-stub.js');
const stub = require(stubPath);
stub.app.getAppPath = () => path.join(temp, 'app');
stub.app.getPath = () => path.join(temp, 'user');
Object.defineProperty(process, 'resourcesPath', { value: path.join(temp, 'resources'), configurable: true, writable: true });
delete process.env.SOLSTICE_ENGINE_BIN;
const Module = require('node:module');
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request, ...rest) {
  return request === 'electron' ? stubPath : resolve.call(this, request, ...rest);
};
const bundled = path.join(process.resourcesPath, 'bin', process.platform === 'win32' ? 'moonlight.exe' : 'moonlight');
fs.mkdirSync(path.dirname(bundled), { recursive: true });
fs.writeFileSync(bundled, 'not a real engine');
const engine = require('../src/main/engine');
const described = engine.describe();
assert.strictEqual(described.available, true);
assert.strictEqual(described.label, 'Bundled Moonlight');
assert.strictEqual(described.path, bundled);
fs.rmSync(temp, { recursive: true, force: true });
if (previousResources === undefined) {
  delete process.resourcesPath;
} else {
  Object.defineProperty(process, 'resourcesPath', { value: previousResources, configurable: true, writable: true });
}
if (previousOverride === undefined) {
  delete process.env.SOLSTICE_ENGINE_BIN;
} else {
  process.env.SOLSTICE_ENGINE_BIN = previousOverride;
}
console.log('bundled engine tests passed');
