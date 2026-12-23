'use strict';

// The streaming engine this app drives. Solstice does not decode video itself:
// it starts the engine's own session with a stream command and the quality
// flags of the chosen preset, and owns everything around it - the game list,
// the pairing flow, the presets and the session lifecycle.
//
// Resolution order for the engine:
//   1. SOLSTICE_ENGINE_BIN (a path, for development)
//   2. bin/moonlight next to the app (the bundled engine of a packaged build)
//   3. moonlight on PATH
//   4. the Moonlight Flatpak, for a Deck that already has it
const { spawn, spawnSync } = require('node:child_process');
const fs = require('node:fs');
const https = require('node:https');
const net = require('node:net');
const path = require('node:path');
const { app } = require('electron');
const diagnostics = require('./diagnostics');

const FLATPAK_ID = 'com.moonlight_stream.Moonlight';
const LIST_TIMEOUT_MS = 25000;
const ART_TIMEOUT_MS = 180000;
// The official build of the streaming engine, fetched only when no engine is
// found on the machine. The download is kept in the app's data directory so
// it is found again on the next launch.
const RELEASES_URL = 'https://api.github.com/repos/moonlight-stream/moonlight-qt/releases/latest';
const REQUEST_TIMEOUT_MS = 30000;

let current = null;
let listener = null;
let logListener = null;

// The stream engine's log (its stderr) carries the stats block the stats
// card shows. Kept separate from the session listener: stats want every
// line, the app wants to know when a session starts and ends.
function setLogListener(fn) {
  logListener = fn;
}

// The app's window follows the session: it steps back while a stream runs and
// comes back when the engine exits, however the session ended.
function setListener(fn) {
  listener = fn;
}

function notify() {
  if (listener) {
    listener(session());
  }
}

function bundledPath() {
  const name = process.platform === 'win32' ? 'moonlight.exe' : 'moonlight';
  const candidates = [
    path.join(process.resourcesPath || '', 'bin', name),
    path.join(app.getAppPath(), 'bin', name),
  ];
  return candidates.find((candidate) => candidate && fs.existsSync(candidate)) || null;
}

function onPath(name) {
  const which = process.platform === 'win32' ? 'where' : 'which';
  const result = spawnSync(which, [name], { encoding: 'utf8' });
  if (result.status !== 0) {
    return null;
  }
  return result.stdout.split(/\r?\n/).map((line) => line.trim()).find(Boolean) || null;
}

// ---- downloading the official engine ------------------------------------

function engineDir() {
  return path.join(app.getPath('userData'), 'engine');
}

function downloadedPath() {
  return process.platform === 'win32'
    ? path.join(engineDir(), 'moonlight', 'Moonlight.exe')
    : path.join(engineDir(), 'moonlight');
}

// The build for this platform: the x86_64 AppImage on Linux (what a Deck
// runs) and the x64 portable ZIP on Windows. The Windows installer is not
// used because Solstice keeps the engine in its own data directory.
function pickAsset(assets, platform) {
  if (!Array.isArray(assets)) {
    return null;
  }
  const usable = assets.filter((asset) => asset && typeof asset.name === 'string'
    && typeof asset.browser_download_url === 'string');
  if (platform === 'linux') {
    return usable.find((asset) => /^Moonlight-.*-x86_64\.AppImage$/i.test(asset.name)) || null;
  }
  if (platform === 'win32') {
    return usable.find((asset) => /^MoonlightPortable-x64-.*\.zip$/i.test(asset.name)) || null;
  }
  return null;
}

function requestJson(url, redirects = 5) {
  return new Promise((resolve, reject) => {
    const request = https.get(url, {
      headers: {
        'User-Agent': 'solstice',
        Accept: 'application/vnd.github+json',
      },
      timeout: REQUEST_TIMEOUT_MS,
    }, (response) => {
      if ([301, 302, 303, 307, 308].includes(response.statusCode)
        && response.headers.location && redirects > 0) {
        response.resume();
        requestJson(response.headers.location, redirects - 1).then(resolve, reject);
        return;
      }
      let text = '';
      response.setEncoding('utf8');
      response.on('data', (chunk) => { text += chunk; });
      response.on('end', () => {
        if (response.statusCode !== 200) {
          reject(new Error(`HTTP ${response.statusCode}`));
          return;
        }
        try {
          resolve(JSON.parse(text));
        } catch {
          reject(new Error('Bad JSON'));
        }
      });
      response.on('error', reject);
    });
    request.on('timeout', () => request.destroy(new Error('Timed out')));
    request.on('error', reject);
  });
}

function downloadTo(url, file, redirects = 5) {
  return new Promise((resolve, reject) => {
    const request = https.get(url, {
      headers: { 'User-Agent': 'solstice' },
      timeout: 60000,
    }, (response) => {
      if ([301, 302, 303, 307, 308].includes(response.statusCode)
        && response.headers.location && redirects > 0) {
        response.resume();
        downloadTo(response.headers.location, file, redirects - 1).then(resolve, reject);
        return;
      }
      if (response.statusCode !== 200) {
        response.resume();
        reject(new Error(`HTTP ${response.statusCode}`));
        return;
      }
      const output = fs.createWriteStream(file);
      let settled = false;
      const fail = (error) => {
        if (!settled) {
          settled = true;
          output.destroy();
          reject(error);
        }
      };
      output.on('error', fail);
      response.on('error', fail);
      output.on('finish', () => {
        output.close(() => {
          if (!settled) {
            settled = true;
            resolve();
          }
        });
      });
      response.pipe(output);
    });
    request.on('timeout', () => request.destroy(new Error('Timed out')));
    request.on('error', reject);
  });
}

function extractZip(file, destination) {
  const quote = (value) => String(value).replace(/'/g, "''");
  const script = `Expand-Archive -LiteralPath '${quote(file)}' -DestinationPath '${quote(destination)}' -Force`;
  const result = spawnSync('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command', script], {
    encoding: 'utf8',
    timeout: 120000,
    windowsHide: true,
  });
  if (result.status !== 0) {
    throw new Error('Could not unpack the download');
  }
}

function findFile(directory, name) {
  let entries;
  try {
    entries = fs.readdirSync(directory, { withFileTypes: true });
  } catch {
    return null;
  }
  for (const entry of entries) {
    const full = path.join(directory, entry.name);
    if (entry.isFile() && entry.name.toLowerCase() === name.toLowerCase()) {
      return full;
    }
  }
  for (const entry of entries) {
    if (entry.isDirectory()) {
      const found = findFile(path.join(directory, entry.name), name);
      if (found) {
        return found;
      }
    }
  }
  return null;
}

// "Checks that it runs": the engine's own version command has to answer
// successfully before the downloaded binary is kept.
function verifyEngine(command) {
  const result = spawnSync(command, ['--version'], {
    encoding: 'utf8',
    timeout: 20000,
    windowsHide: true,
  });
  return result.status === 0;
}

async function downloadEngine() {
  const platform = process.platform;
  const fail = (message) => {
    diagnostics.record('engine', message);
    return { ok: false, message };
  };
  if (platform !== 'linux' && platform !== 'win32') {
    return fail('The engine download is available on Linux and Windows.');
  }

  let release;
  try {
    release = await requestJson(RELEASES_URL);
  } catch {
    return fail('The engine download could not be reached. Check the connection and try again.');
  }
  const asset = pickAsset(release && release.assets, platform);
  if (!asset) {
    return fail('No engine build was offered for this system.');
  }

  const directory = engineDir();
  try {
    fs.mkdirSync(directory, { recursive: true });
  } catch {
    return fail('The engine folder could not be created.');
  }

  const temporary = path.join(directory, platform === 'win32' ? 'engine-download.zip' : 'moonlight.download');
  try {
    await downloadTo(asset.browser_download_url, temporary);
  } catch {
    fs.rmSync(temporary, { force: true });
    return fail('The engine download did not finish. Check the connection and try again.');
  }

  let installed;
  try {
    if (platform === 'linux') {
      fs.chmodSync(temporary, 0o755);
      if (!verifyEngine(temporary)) {
        throw new Error('The engine did not run');
      }
      installed = downloadedPath();
      fs.renameSync(temporary, installed);
    } else {
      const unpacked = path.join(directory, 'unpacked');
      fs.rmSync(unpacked, { recursive: true, force: true });
      fs.mkdirSync(unpacked, { recursive: true });
      extractZip(temporary, unpacked);
      const exe = findFile(unpacked, 'Moonlight.exe');
      if (!exe) {
        throw new Error('The engine was not in the download');
      }
      const target = path.join(directory, 'moonlight');
      fs.rmSync(target, { recursive: true, force: true });
      fs.renameSync(path.dirname(exe), target);
      installed = findFile(target, 'Moonlight.exe');
      if (!installed || !verifyEngine(installed)) {
        throw new Error('The engine did not run');
      }
    }
    fs.rmSync(temporary, { force: true });
  } catch (error) {
    fs.rmSync(temporary, { force: true });
    // A half-installed engine must not be picked up on the next launch.
    fs.rmSync(path.join(directory, 'moonlight'), { recursive: true, force: true });
    return fail(error.message === 'The engine did not run'
      ? 'The engine was downloaded but did not run, so it was not kept. Try again.'
      : 'The engine download could not be unpacked. Try again.');
  }

  // The engine is looked up once per run; the download replaces that answer
  // for every session after it.
  engine = null;
  looked = false;
  versionLooked = false;
  foundVersion = null;
  return { ok: true, version: release.tag_name || null, path: installed };
}

// The wrapper turns "run the engine with these arguments" into a command,
// so every caller works the same whether the engine is a bundled binary or
// the Flatpak.
function resolveEngine() {
  const override = process.env.SOLSTICE_ENGINE_BIN;
  if (override && fs.existsSync(override)) {
    return { kind: 'binary', command: override };
  }
  // The engine Solstice downloaded is the one sessions use; the bundled
  // binary, PATH lookup and Flatpak stay as fallbacks.
  const downloaded = downloadedPath();
  if (fs.existsSync(downloaded)) {
    return { kind: 'binary', command: downloaded };
  }
  const bundled = bundledPath();
  if (bundled) {
    return { kind: 'binary', command: bundled };
  }
  const fromPath = onPath('moonlight');
  if (fromPath) {
    return { kind: 'binary', command: fromPath };
  }
  const flatpak = onPath('flatpak');
  if (flatpak && spawnSync('flatpak', ['info', FLATPAK_ID], { timeout: 15000 }).status === 0) {
    return { kind: 'flatpak', command: flatpak };
  }
  return null;
}

// Looked for once per run: the answer cannot change while the app is open,
// and checking for the Flatpak is not something to do on every panel refresh.
let engine = null;
let looked = false;
// The engine's own version line, asked for once per run when the Diagnostics
// screen needs it; a download clears it along with the engine lookup.
let versionLooked = false;
let foundVersion = null;

function wrapper() {
  if (!looked) {
    engine = resolveEngine();
    looked = true;
  }
  return engine;
}

function describe() {
  const found = wrapper();
  if (!found) {
    return { available: false, kind: null, label: 'Not installed', path: null };
  }
  const label = found.kind === 'flatpak'
    ? 'Moonlight Flatpak'
    : found.command === downloadedPath()
      ? 'Downloaded engine'
      : 'Bundled engine';
  return {
    available: true,
    kind: found.kind,
    label,
    // For a Flatpak the installed binary is the Flatpak launcher; the command
    // that actually runs the engine is what names it.
    path: found.kind === 'flatpak' ? `${found.command} run ${FLATPAK_ID}` : found.command,
  };
}

// The engine's own version line, asked for once per run. The engine is
// chosen once too, so the answer cannot change while the app is open.
function version() {
  if (!versionLooked) {
    versionLooked = true;
    const launched = commandFor(['--version']);
    if (launched) {
      try {
        const result = spawnSync(launched.command, launched.args, {
          encoding: 'utf8',
          timeout: 5000,
          windowsHide: true,
        });
        if (result.status === 0) {
          const text = `${result.stdout || ''}\n${result.stderr || ''}`;
          const line = text.split(/\r?\n/).map((part) => part.trim()).find(Boolean);
          foundVersion = line ? line.slice(0, 160) : null;
        }
      } catch {
        foundVersion = null;
      }
    }
  }
  return foundVersion;
}

function commandFor(args) {
  const found = wrapper();
  if (!found) {
    return null;
  }
  return found.kind === 'flatpak'
    ? { command: found.command, args: ['run', FLATPAK_ID, ...args] }
    : { command: found.command, args };
}

function runEngine(args, timeoutMs) {
  return new Promise((resolve) => {
    const launched = commandFor(args);
    if (!launched) {
      resolve({ ok: false, message: 'The streaming engine is not installed.' });
      return;
    }
    let child;
    try {
      child = spawn(launched.command, launched.args, { stdio: ['ignore', 'pipe', 'pipe'] });
    } catch (error) {
      resolve({ ok: false, message: error.message });
      return;
    }
    let stdout = '';
    let stderr = '';
    const timer = setTimeout(() => {
      child.kill('SIGTERM');
      resolve({ ok: false, message: 'The PC did not answer in time.' });
    }, timeoutMs);
    child.stdout.setEncoding('utf8');
    child.stderr.setEncoding('utf8');
    child.stdout.on('data', (chunk) => { stdout += chunk; });
    child.stderr.on('data', (chunk) => { stderr += chunk; });
    child.on('error', (error) => {
      clearTimeout(timer);
      resolve({ ok: false, message: error.message });
    });
    child.on('close', (code) => {
      clearTimeout(timer);
      resolve({ ok: true, code, stdout, stderr });
    });
  });
}

// The engine's list command prints the app names as the host offers them.
async function listApps(address) {
  const listed = await runEngine(['list', address], LIST_TIMEOUT_MS);
  if (!listed.ok) {
    return listed;
  }
  if (listed.code !== 0) {
    const detail = listed.stderr.trim().slice(-500);
    console.error('Solstice: listing apps failed', detail);
    diagnostics.record('engine', `Listing the PC’s apps failed${detail ? `: ${detail}` : ''}`);
    return { ok: false, message: 'Could not get the app list. Make sure the PC is paired and its host engine is running.' };
  }
  const names = [...new Set(listed.stdout.split(/\r?\n/).map((line) => line.trim()).filter(Boolean))].sort();
  return names.length
    ? { ok: true, apps: names }
    : { ok: false, message: 'The PC offered no apps.' };
}

// The pictures hosts send for a game that has none of its own, by their size;
// these are the ones the engine's own window leaves out as well.
const PLACEHOLDER_SIZES = new Set(['130x180', '628x888', '200x266']);

function realPicture(file) {
  try {
    const header = Buffer.alloc(24);
    const handle = fs.openSync(file, 'r');
    try {
      fs.readSync(handle, header, 0, header.length, 0);
    } finally {
      fs.closeSync(handle);
    }
    return header.toString('latin1', 1, 4) === 'PNG'
      && !PLACEHOLDER_SIZES.has(`${header.readUInt32BE(16)}x${header.readUInt32BE(20)}`);
  } catch {
    return false;
  }
}

// The long form of the list ends each line with where the engine keeps that
// game's picture: { name: file }, and which games have none saved yet.
function parseArt(output) {
  const art = {};
  const ids = {};
  const missing = [];
  for (const line of String(output).split(/\r?\n/)) {
    const match = /^"(.*)",(\d+),\w+,\w+,\w+,\w+,"(.*)"$/.exec(line);
    if (!match) {
      continue;
    }
    const [name, id, url] = match.slice(1).map((value) => value.replace(/""/g, '"'));
    ids[name] = Number(id);
    if (!url.startsWith('file:///')) {
      missing.push(name);
      continue;
    }
    // Shown for reading, so spaces are left as they are but a % may not be.
    const file = url.slice(process.platform === 'win32' ? 8 : 7);
    let decoded = file;
    try {
      decoded = decodeURIComponent(file);
    } catch {
      // It was not encoded.
    }
    const found = [file, decoded].find(realPicture);
    if (found) {
      art[name] = found;
    }
  }
  return { art, ids, missing };
}

// The pictures of a PC's games. The engine fetches the ones it does not have
// while it lists them, so those are only there to be read the second time.
async function listArt(address) {
  let result = { art: {}, ids: {}, missing: [] };
  for (let round = 0; round < 2; round += 1) {
    const listed = await runEngine(['list', address, '--csv'], ART_TIMEOUT_MS);
    if (!listed.ok || listed.code !== 0) {
      break;
    }
    result = parseArt(listed.stdout);
    if (!result.missing.length) {
      break;
    }
  }
  return result;
}

function streamArgs(address, appName, preset, options = {}) {
  const args = [];
  // The engine's own performance overlay flag. Passing it to the engine is
  // what "started with --performance-overlay" means; the app also answers
  // it by showing its stats card (and the engine draws its overlay too).
  if (options.performanceOverlay) {
    args.push('--performance-overlay');
  }
  // The game stays open on the PC when a stream ends, however the engine is
  // set up on its own: ending a stream, docking and undocking all stop the
  // engine, and with --quit-after each of them would close the game.
  // Optimising is what lets the host match its screen to the stream.
  args.push('stream', '--no-quit-after', '--game-optimization', address, appName);
  if (preset) {
    args.push(
      '--resolution', preset.resolution,
      '--fps', String(preset.fps),
      '--bitrate', String(preset.bitrate),
      '--video-codec', preset.videoCodec,
      preset.hdr ? '--hdr' : '--no-hdr'
    );
  }
  if (options.input) {
    const input = options.input;
    if (input.swapButtons) {
      args.push('--swap-gamepad-buttons');
    }
    if (input.captureSystemKeys) {
      args.push('--capture-system-keys', input.captureSystemKeys);
    }
    if (input.absoluteMouse) {
      args.push('--absolute-mouse');
    }
  }
  return args;
}

function start(address, appName, preset, options = {}) {
  if (current) {
    return { ok: false, message: 'A stream is already running.' };
  }
  const launched = commandFor(streamArgs(address, appName, preset, options));
  if (!launched) {
    return { ok: false, message: 'The streaming engine is not installed.' };
  }

  let child;
  try {
    // Detached puts the engine in its own process group, so ending a session
    // stops the engine and the decoder it started, not just a wrapper. Its
    // stderr is piped so the stats card can read the engine's stat block.
    child = spawn(launched.command, launched.args, { stdio: ['ignore', 'ignore', 'pipe'], detached: true });
  } catch (error) {
    return { ok: false, message: error.message };
  }

  // The last of the engine's own log is kept just for the Diagnostics
  // screen: a session that ends with an error has its reason on record.
  let tail = '';
  if (child.stderr) {
    child.stderr.setEncoding('utf8');
    child.stderr.on('data', (chunk) => {
      tail = (tail + chunk).slice(-2000);
      if (logListener) {
        logListener(chunk);
      }
    });
  }

  // The exit handler is kept on the session so a preset switch can detach it:
  // it hands over the session itself, and the old handler would otherwise
  // report a session ended halfway through the switch.
  const onExit = (code) => {
    if (current && current.child === child) {
      if (!current.stopping && typeof code === 'number' && code !== 0) {
        const detail = tail.trim().replace(/\s+/g, ' ').slice(-400);
        diagnostics.record('engine', `The streaming engine exited with code ${code}${detail ? `: ${detail}` : ''}`);
      }
      current = null;
      notify();
    }
  };
  current = {
    child,
    startedAt: Date.now(),
    app: appName,
    address,
    preset: preset || null,
    presetMode: options.presetMode || 'auto',
    input: options.input || null,
    performanceOverlay: Boolean(options.performanceOverlay),
    onExit,
  };
  child.on('exit', onExit);
  notify();
  return { ok: true };
}

// ---- Pairing ------------------------------------------------------------

// A pairing is a stream-less engine run: `pair` asks the host for a pairing
// and waits while the host approves the PIN. Moonlight would show that PIN in
// its own window; here the app shows it, and the host is told it.
function pairArgs(address, pin) {
  return ['pair', address, '--pin', pin];
}

let pairing = null;

function pairingState() {
  return pairing
    ? { address: pairing.address, pin: pairing.pin, running: true }
    : null;
}

function notifyPairing() {
  if (pairingListener) {
    pairingListener(pairingState());
  }
}

function cancelPairing() {
  if (!pairing) {
    return { ok: false, message: 'No pairing is running.' };
  }
  const { child } = pairing;
  pairing = null;
  try {
    child.kill('SIGTERM');
    // The engine may have been started through a wrapper (the Flatpak), so the
    // process group is what actually goes away.
    process.kill(-child.pid, 'SIGTERM');
  } catch {
    // Already gone.
  }
  notifyPairing();
  return { ok: true };
}

let pairingListener = null;

function setPairingListener(fn) {
  pairingListener = fn;
}

// onResult is called once, with {ok, message}: the engine decides whether the
// pairing worked, so the app does not have to guess from a timeout.
function startPairing(address, pin, onResult) {
  if (pairing) {
    return { ok: false, message: 'A pairing is already running.' };
  }
  const launched = commandFor(pairArgs(address, pin));
  if (!launched) {
    return { ok: false, message: 'The streaming engine is not installed.' };
  }

  let child;
  try {
    child = spawn(launched.command, launched.args, {
      stdio: ['ignore', 'pipe', 'pipe'],
      detached: true,
    });
  } catch (error) {
    return { ok: false, message: error.message };
  }

  pairing = { child, address, pin, startedAt: Date.now() };
  let stderr = '';
  child.stderr.on('data', (chunk) => { stderr += chunk; });
  child.stdout.on('data', (chunk) => { stderr += chunk; });

  const finish = (result) => {
    if (pairing && pairing.child === child) {
      pairing = null;
      notifyPairing();
      onResult(result);
    }
  };

  child.on('error', (error) => finish({ ok: false, message: error.message }));
  child.on('exit', (code) => {
    if (code === 0) {
      finish({ ok: true });
      return;
    }
    const detail = stderr.trim().slice(-500);
    console.error('Solstice: pairing failed', detail);
    diagnostics.record('engine', `Pairing failed${detail ? `: ${detail}` : ''}`);
    finish({
      ok: false,
      message: 'The PC did not accept the PIN. Check that the PIN shown here was approved on the PC.',
    });
  });

  notifyPairing();
  return { ok: true };
}

function signal(sig) {
  if (!current) {
    return;
  }
  // The app asked for this exit, so a non-zero code from the kill is not an
  // engine error to keep for the Diagnostics screen.
  current.stopping = true;
  const { child } = current;
  try {
    if (process.platform === 'win32') {
      spawnSync('taskkill', ['/pid', String(child.pid), '/T', '/F']);
    } else {
      process.kill(-child.pid, sig);
    }
  } catch (error) {
    // Already gone, which is what stopping wants anyway.
    console.error('Solstice: could not stop the engine', error.message);
    diagnostics.record('engine', `Could not stop the engine: ${error.message}`);
  }
}

function stop() {
  if (!current) {
    return false;
  }
  const { child } = current;
  signal('SIGTERM');
  // Give the engine a moment to tear the session down before forcing it.
  const forced = setTimeout(() => {
    if (current && current.child === child) {
      signal('SIGKILL');
      current = null;
    }
  }, 5000);
  forced.unref();
  return true;
}

function session() {
  return current
    ? {
        app: current.app,
        address: current.address,
        startedAt: current.startedAt,
        preset: current.preset,
        presetMode: current.presetMode,
        performanceOverlay: current.performanceOverlay,
      }
    : null;
}

// The engine's own quit action asks the host to close the running app, using
// the pairing it already has: no Web UI account is needed on this side.
function quitArgs(address) {
  return ['quit', address];
}

function quitApp(address) {
  return new Promise((resolve) => {
    const launched = commandFor(quitArgs(address));
    if (!launched) {
      resolve({ ok: false, message: 'The streaming engine is not installed.' });
      return;
    }

    let child;
    try {
      child = spawn(launched.command, launched.args, { stdio: ['ignore', 'pipe', 'pipe'] });
    } catch (error) {
      resolve({ ok: false, message: error.message });
      return;
    }

    let output = '';
    let settled = false;
    const finish = (result) => {
      if (!settled) {
        settled = true;
        clearTimeout(timer);
        resolve(result);
      }
    };
    const timer = setTimeout(() => {
      child.kill('SIGTERM');
      finish({ ok: false, message: 'The PC did not answer in time.' });
    }, 20000);

    child.stdout.on('data', (chunk) => { output += chunk; });
    child.stderr.on('data', (chunk) => { output += chunk; });
    child.on('error', (error) => finish({ ok: false, message: error.message }));
    child.on('exit', (code) => {
      if (code === 0) {
        finish({ ok: true });
        return;
      }
      const detail = output.trim().slice(-400);
      console.error('Solstice: quitting the app on the PC failed', detail);
      diagnostics.record('engine', `Quitting the game on the PC failed${detail ? `: ${detail}` : ''}`);
      finish({ ok: false, message: 'The PC did not quit the game. It may already have ended.' });
    });
  });
}

// A preset is read by the engine when it starts, so it cannot change inside a
// running session. The session is stopped and started again with the new
// flags: the host keeps the game running, so the stream comes back into the
// same game rather than starting it over.
function switchPreset(address, appName, preset, presetMode) {
  return new Promise((resolve) => {
    if (!current) {
      resolve({ ok: false, message: 'No stream is running.' });
      return;
    }
    const previous = current;
    const options = {
      performanceOverlay: previous.performanceOverlay,
      input: previous.input,
      presetMode: presetMode || previous.presetMode,
    };
    let settled = false;
    const finish = (result) => {
      if (settled) {
        return;
      }
      settled = true;
      current = null;
      const started = start(address, appName, preset, options);
      resolve(started.ok ? { ok: true } : { ok: false, message: started.message });
    };

    // The session's own exit handler is set aside: this switch is the one
    // that hands the session over, and reporting "ended" halfway through
    // would bring the app window and the overlay back for a moment.
    previous.child.removeListener('exit', previous.onExit);
    previous.child.once('exit', () => finish({ ok: true }));
    signal('SIGTERM');
    const forced = setTimeout(() => {
      if (current && current.child === previous.child) {
        signal('SIGKILL');
      }
      finish({ ok: true });
    }, 4000);
    forced.unref();
  });
}

// A quick, cheap check that something answers on the PC's address, so the
// library can show a PC as offline instead of failing at stream time. Port
// 47989 is the host's HTTP control port, open on both Sunshine and Apollo.
function probe(address, timeoutMs = 1500) {
  return new Promise((resolve) => {
    const socket = net.connect({ host: address, port: 47989 });
    let answered = false;
    const done = (online) => {
      if (answered) {
        return;
      }
      answered = true;
      socket.destroy();
      resolve(online);
    };
    socket.setTimeout(timeoutMs);
    socket.once('connect', () => done(true));
    socket.once('timeout', () => done(false));
    socket.once('error', () => done(false));
  });
}

module.exports = { describe, version, listApps, listArt, parseArt, start, stop, session, probe, streamArgs, setListener, setLogListener, pairArgs, startPairing, cancelPairing, pairingState, setPairingListener, quitArgs, quitApp, switchPreset, pickAsset, downloadEngine };

