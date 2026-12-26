'use strict';

// The streaming engine this app drives. Solstice does not decode video itself:
// it starts the engine's own session with a stream command and the quality
// flags of the chosen preset, and owns everything around it - the game list,
// the pairing flow, the presets and the session lifecycle.
//
// Resolution order for the engine:
//   1. SOLSTICE_ENGINE_BIN (a path, for development)
//   2. resources/bin/moonlight, shipped inside the packaged app
//   3. the engine Solstice downloaded into its data directory
//   4. moonlight on PATH
//   5. the Moonlight Flatpak, for a Deck that already has it
const { spawn, spawnSync } = require('node:child_process');
const fs = require('node:fs');
const https = require('node:https');
const net = require('node:net');
const os = require('node:os');
const path = require('node:path');
const { app } = require('electron');
const diagnostics = require('./diagnostics');
const discover = require('./discover');
const engineConfig = require('./engine-config');
const gamestream = require('./gamestream');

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
let troubleListener = null;
let endedListener = null;

// The stream engine's log (its stderr) carries the stats block the stats
// card shows. Kept separate from the session listener: stats want every
// line, the app wants to know when a session starts and ends.
function setLogListener(fn) {
  logListener = fn;
}

// The app's window follows the session: it steps back once the engine has the
// screen and comes back when the engine exits, however the session ended.
function setListener(fn) {
  listener = fn;
}

// What went wrong with a stream, in words: the engine would show them in a
// dialog of its own.
function setTroubleListener(fn) {
  troubleListener = fn;
}

// Told when the engine ends with an error rather than a normal end or a stop
// the app asked for. The caller gets what the stream was, to try it again.
function setEndedListener(fn) {
  endedListener = fn;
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
  // The engine shipped in this build is the default. A copy downloaded into
  // the data directory stays as a fallback for builds that do not carry one.
  const bundled = bundledPath();
  if (bundled) {
    return { kind: 'binary', command: bundled };
  }
  const downloaded = downloadedPath();
  if (fs.existsSync(downloaded)) {
    return { kind: 'binary', command: downloaded };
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
    : found.command === bundledPath()
      ? 'Bundled Moonlight'
      : found.command === downloadedPath()
        ? 'Downloaded Moonlight'
        : 'Moonlight on PATH';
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

function commandFor(args, env = {}) {
  const found = wrapper();
  if (!found) {
    return null;
  }
  return found.kind === 'flatpak'
    ? {
        command: found.command,
        args: ['run', ...Object.entries(env).map(([name, value]) => `--env=${name}=${value}`), FLATPAK_ID, ...args],
        env: process.env,
      }
    : { command: found.command, args, env: { ...process.env, ...env } };
}

// The runs that are under way without anything on the screen.
const runs = new Set();

function runEngine(args, timeoutMs) {
  const run = { args, child: null };
  run.done = listenToEngine(run, args, timeoutMs).finally(() => runs.delete(run));
  runs.add(run);
  return run.done;
}

// The engine writes its settings when it ends, over whatever they are by then.
// Before Solstice changes them, nothing of it may be running: a list of games
// is waited for, and pictures can be fetched another time.
async function engineAtRest() {
  for (const run of runs) {
    if (run.args.includes('--csv')) {
      run.child?.kill('SIGTERM');
    }
  }
  await Promise.all([...runs].map((run) => run.done));
}

function listenToEngine(run, args, timeoutMs) {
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
    run.child = child;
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

function launchNameFor(appName, options) {
  const own = options && typeof options.launchName === 'string' ? options.launchName.trim() : '';
  return own || appName;
}

const offered = (names) => {
  const apps = [...new Set(names.map((name) => name.trim()).filter(Boolean))].sort();
  return apps.length ? { ok: true, apps } : { ok: false, message: 'The PC offered no apps.' };
};

// The names of the PC's games, from the PC itself where it can be asked.
async function listApps(address) {
  const known = await acquainted(address);
  if (known) {
    try {
      return offered((await gamestream.games(known)).map((game) => game.name));
    } catch {
      // The engine gets to say what is wrong.
    }
  }

  let listed = null;
  // Moonlight 6.1 can print its list before it has got it.
  for (let round = 0; round < 2 && !listed?.stdout?.trim(); round += 1) {
    listed = await runEngine(['list', address], LIST_TIMEOUT_MS);
    if (!listed.ok) {
      return listed;
    }
    if (listed.code !== 0) {
      const detail = listed.stderr.trim().slice(-500);
      console.error('Solstice: listing apps failed', detail);
      diagnostics.record('engine', `Listing the PC’s apps failed${detail ? `: ${detail}` : ''}`);
      return { ok: false, message: 'Could not get the app list. Make sure the PC is paired and its host engine is running.' };
    }
  }
  return offered(listed.stdout.split(/\r?\n/));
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

// The pictures of a PC's games, kept in `folder`: { art: { name: file }, ids:
// { name: number } }. The engine starts to fetch them when it lists the games,
// but gives up on every one as soon as the list is written, so all it has is
// what its own window once showed. They are fetched here instead.
async function listArt(address, folder) {
  const known = await acquainted(address);
  return known ? fetchArt(known, folder) : engineArt(address);
}

// At a time, so that the PC is not swamped.
const PICTURES_AT_ONCE = 4;

async function fetchArt(known, folder) {
  const games = await gamestream.games(known);
  const fileOf = (game) => path.join(folder, `${game.id}.png`);
  fs.mkdirSync(folder, { recursive: true });
  // A game with another picture is another number: what no game has any more
  // can go, and what is there is never out of date.
  const current = new Set(games.map((game) => path.basename(fileOf(game))));
  for (const name of fs.readdirSync(folder)) {
    if (!current.has(name)) {
      fs.rmSync(path.join(folder, name), { force: true });
    }
  }

  const waiting = games.filter((game) => !fs.existsSync(fileOf(game)));
  let failure = null;
  await Promise.all(Array.from({ length: PICTURES_AT_ONCE }, async () => {
    for (let game = waiting.shift(); game; game = waiting.shift()) {
      try {
        const picture = await gamestream.picture({ ...known, id: game.id });
        if (picture) {
          fs.writeFileSync(`${fileOf(game)}.part`, picture);
          fs.renameSync(`${fileOf(game)}.part`, fileOf(game));
        }
      } catch (error) {
        failure = failure || error;
      }
    }
  }));
  if (failure) {
    diagnostics.record('engine', `Some game pictures could not be fetched: ${failure.message}`);
  }

  const art = {};
  const ids = {};
  for (const game of games) {
    ids[game.name] ??= game.id;
    if (realPicture(fileOf(game))) {
      art[game.name] ??= fileOf(game);
    }
  }
  return { art, ids };
}

// The ones the engine has, where the PC cannot be asked in its place.
async function engineArt(address) {
  const listed = await runEngine(['list', address, '--csv'], ART_TIMEOUT_MS);
  return listed.ok && listed.code === 0 ? parseArt(listed.stdout) : { art: {}, ids: {}, missing: [] };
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
  // Optimising is what lets the host match its screen to the stream. A game
  // can keep its own launch command, sent in place of the name the PC's app
  // list gives it.
  args.push('stream', '--no-quit-after', '--game-optimization', address, launchNameFor(appName, options));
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
    } else {
      args.push('--no-swap-gamepad-buttons');
    }
    if (input.captureSystemKeys) {
      args.push('--capture-system-keys', input.captureSystemKeys);
    }
    if (input.absoluteMouse) {
      args.push('--absolute-mouse');
    } else {
      args.push('--no-absolute-mouse');
    }
  }
  return args;
}

// The engine shows a page of its own while a stream starts, with a line for
// every step it takes. In the colours of Solstice's night, the text's included,
// nothing is left of it but the sun going round.
const NIGHT = '#0e1220';
const QUIET_LOOK = {
  QT_QUICK_CONTROLS_MATERIAL_BACKGROUND: NIGHT,
  QT_QUICK_CONTROLS_MATERIAL_PRIMARY: NIGHT,
  QT_QUICK_CONTROLS_MATERIAL_FOREGROUND: NIGHT,
  QT_QUICK_CONTROLS_MATERIAL_ACCENT: '#ffb938',
};

// How long the engine may still be there once a stream is over before it must
// be showing a dialog, which it does until somebody closes it.
const DIALOG_MS = 600;
const ENDING_MS = 2000;
// The engine has the screen by then, whatever its log says.
const ON_SCREEN_MS = 12000;

/**
 * Follow a stream in the engine's log. Calls onScreen() when the stream has
 * been set up, and ended(text) when it is over but the engine is not: `text`
 * is then what its dialog says, or null when there is nothing to tell.
 */
function followLog({ onScreen, ended }) {
  let rest = '';
  let shown = false;
  let step = null;
  let failure = null;
  let said = null;
  let timer = null;
  const over = (ms) => {
    clearTimeout(timer);
    timer = setTimeout(() => ended(said || (shown ? null : failure || 'The PC did not start the stream.')), ms);
  };
  const read = (line) => {
    // A dialog's text is the only thing of this kind the engine itself logs.
    // What its toolkit has to say starts with the name of a part of it.
    const dialog = / - Qt Critical: (.+)$/.exec(line)?.[1];
    if (dialog && !/^(Q[A-Z]\w+|qrc:|file:)/.test(dialog)) {
      said = dialog.trim();
      if (!shown) {
        over(DIALOG_MS);
      }
      return;
    }
    const text = / - SDL \w+ \(\d+\): (.*)$/.exec(line)?.[1] ?? '';
    if (/^(Starting|Initializing|Resolving) .*\.\.\.$/.test(text)) {
      step = text.replace('...', '');
    }
    if (!shown && /failed: -?\d+$/.test(text)) {
      failure = `The PC did not start the stream (${step ? `${step}: ` : ''}${text}).`;
    }
    if (/^Received first video packet|^Starting input stream/.test(text) && !shown) {
      shown = true;
      onScreen();
    }
    if (/^Cleaning up platform/.test(text)) {
      over(said ? DIALOG_MS : ENDING_MS);
    }
  };
  return {
    feed(chunk) {
      const lines = (rest + chunk).split(/\r?\n/);
      rest = lines.pop().slice(-4096);
      lines.forEach(read);
    },
    stop: () => clearTimeout(timer),
  };
}

function start(address, appName, preset, options = {}) {
  if (current) {
    return { ok: false, message: 'A stream is already running.' };
  }
  const launched = commandFor(streamArgs(address, appName, preset, options), QUIET_LOOK);
  if (!launched) {
    return { ok: false, message: 'The streaming engine is not installed.' };
  }

  let child;
  try {
    // Detached puts the engine in its own process group, so ending a session
    // stops the engine and the decoder it started, not just a wrapper. Its
    // stderr is piped so the stats card can read the engine's stat block.
    child = spawn(launched.command, launched.args, {
      stdio: ['ignore', 'ignore', 'pipe'],
      detached: true,
      env: launched.env,
    });
  } catch (error) {
    return { ok: false, message: error.message };
  }

  // The last of the engine's own log is kept just for the Diagnostics
  // screen: a session that ends with an error has its reason on record.
  let tail = '';
  const onScreen = () => {
    clearTimeout(waiting);
    if (current && current.child === child && !current.onScreen) {
      current.onScreen = true;
      notify();
    }
  };
  const waiting = setTimeout(onScreen, ON_SCREEN_MS);
  waiting.unref?.();
  const follower = followLog({
    onScreen,
    ended: (text) => {
      if (!current || current.child !== child || current.stopping) {
        return;
      }
      if (text && !current.quitting) {
        current.error = String(text).replace(/\s+/g, ' ').trim().slice(0, 400);
        diagnostics.record('engine', `The stream of ${appName} ended: ${text}`);
        troubleListener?.(text);
      }
      stop();
    },
  });
  child.once('exit', () => {
    clearTimeout(waiting);
    follower.stop();
  });
  if (child.stderr) {
    child.stderr.setEncoding('utf8');
    child.stderr.on('data', (chunk) => {
      follower.feed(chunk);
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
      const ended = current;
      const detail = tail.trim().replace(/\s+/g, ' ').slice(-400);
      const crashed = !ended.stopping && !ended.quitting && typeof code === 'number' && code !== 0;
      if (crashed) {
        diagnostics.record('engine', `The streaming engine exited with code ${code}${detail ? `: ${detail}` : ''}`);
      }
      const failed = Boolean(ended.error) || crashed;
      let reason = ended.error || null;
      if (crashed && !reason) {
        const line = tail.split(/\r?\n/).map((entry) => entry.trim()).filter(Boolean).pop() || '';
        reason = `The streaming engine exited with code ${code}${line ? `: ${line.slice(0, 240)}` : ''}.`;
      }
      current = null;
      if (failed && endedListener) {
        endedListener({
          app: ended.app,
          address: ended.address,
          preset: ended.preset,
          presetMode: ended.presetMode,
          input: ended.input,
          launchName: ended.launchName,
          performanceOverlay: ended.performanceOverlay,
          reason: reason || 'The streaming engine stopped with an error.',
          code: typeof code === 'number' ? code : null,
        });
      }
      notify();
    }
  };
  current = {
    child,
    startedAt: Date.now(),
    app: appName,
    launchName: launchNameFor(appName, options),
    address,
    preset: preset || null,
    presetMode: options.presetMode || 'auto',
    input: options.input || null,
    performanceOverlay: Boolean(options.performanceOverlay),
    onScreen: false,
    error: null,
    quitting: false,
    onExit,
  };
  child.on('exit', onExit);
  notify();
  return { ok: true };
}

// ---- Pairing ------------------------------------------------------------

// The engine can only pair in a window: it opens one over the app, and leaves
// a dialog there to be closed at the end. So Solstice does the pairing itself,
// as the engine: with the engine's certificate, and by putting the PC in the
// engine's own list. The engine is asked at the end whether it agrees.
let pairing = null;
let pairingListener = null;
// Set when the engine did not agree. It then gets to do the next one itself,
// window and all, rather than leave the Deck without a way to pair.
let ownWindow = false;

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

function setPairingListener(fn) {
  pairingListener = fn;
}

// What the PC shows while it asks for the PIN.
function machineName() {
  const name = os.hostname().split('.')[0].slice(0, 60);
  return !name || /^steamdeck$/i.test(name) ? 'Steam Deck' : name;
}

function cancelPairing() {
  if (!pairing) {
    return { ok: false, message: 'No pairing is running.' };
  }
  const { child, controller } = pairing;
  pairing = null;
  controller.abort();
  if (child) {
    try {
      child.kill('SIGTERM');
      // The engine may have been started through a wrapper (the Flatpak), so the
      // process group is what actually goes away.
      process.kill(-child.pid, 'SIGTERM');
    } catch {
      // Already gone.
    }
  }
  notifyPairing();
  return { ok: true };
}

// onResult is called once, with {ok, message} and, after a pairing that
// worked, `listed`: the games the engine got from the PC with it.
function startPairing(address, pin, onResult) {
  if (pairing) {
    return { ok: false, message: 'A pairing is already running.' };
  }
  if (!wrapper()) {
    return { ok: false, message: 'The streaming engine is not installed.' };
  }

  const attempt = { address, pin, controller: new AbortController(), child: null };
  pairing = attempt;
  pairWith(attempt)
    .catch((error) => ({ ok: false, message: 'The pairing could not be done.', detail: error.message }))
    .then((result) => {
      if (pairing !== attempt) {
        return;
      }
      pairing = null;
      if (!result.ok) {
        console.error('Solstice: pairing failed', result.detail);
        diagnostics.record('engine', `Pairing failed: ${result.detail || result.message}`);
      }
      notifyPairing();
      onResult(result);
    });

  notifyPairing();
  return { ok: true };
}

async function pairWith(attempt) {
  const { address, pin, controller } = attempt;
  const file = engineConfig.file(wrapper().kind);
  let identity = file && engineConfig.identity(file);
  if (file && !identity) {
    // An engine that never ran has no certificate yet. It makes one whatever
    // it is asked, and a list is what it can be asked without a window.
    await runEngine(['list', address], LIST_TIMEOUT_MS);
    identity = engineConfig.identity(file);
  }
  if (!identity || ownWindow) {
    return pairInWindow(attempt);
  }

  // A Deck the PC knows needs no PIN: what is missing then is only here.
  const known = await acquainted(address);
  if (known && await gamestream.knows(known).catch(() => false)) {
    const listed = await listApps(address);
    if (listed.ok) {
      return { ok: true, listed };
    }
  }

  const paired = await gamestream.pair({ address, pin, identity, name: machineName(), signal: controller.signal });
  if (!paired.ok || controller.signal.aborted) {
    return paired;
  }
  await engineAtRest();
  engineConfig.saveComputer(file, paired.computer);
  // It lists nothing for a PC it is not paired with.
  const agrees = await runEngine(['list', address], LIST_TIMEOUT_MS);
  if (!agrees.ok || agrees.code !== 0) {
    ownWindow = true;
    return {
      ok: false,
      message: 'The PC took the PIN, but the streaming engine does not know the PC yet. Try again: this time the engine asks for itself, in a window of its own.',
      detail: `the engine does not see the pairing Solstice made: ${(agrees.message || agrees.stderr).trim().slice(-300)}`,
    };
  }
  return { ok: true, listed: await listApps(address) };
}

// The engine's own pairing, where it cannot be done for it: on Windows, and
// with an engine whose settings are not where they should be.
function pairArgs(address, pin) {
  return ['pair', address, '--pin', pin];
}

function pairInWindow(attempt) {
  const launched = commandFor(pairArgs(attempt.address, attempt.pin));
  return new Promise((resolve) => {
    const child = spawn(launched.command, launched.args, {
      stdio: ['ignore', 'pipe', 'pipe'],
      detached: true,
    });
    attempt.child = child;
    let output = '';
    child.stderr.on('data', (chunk) => { output += chunk; });
    child.stdout.on('data', (chunk) => { output += chunk; });
    child.on('error', (error) => resolve({ ok: false, message: error.message }));
    child.on('exit', (code) => resolve(code === 0
      ? { ok: true }
      : {
          ok: false,
          message: 'The PC did not accept the PIN. Check that the PIN shown here was approved on the PC.',
          detail: output.trim().slice(-500),
        }));
  });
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
      notify();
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
        onScreen: current.onScreen,
      }
    : null;
}

// What it takes to ask a paired PC something in the engine's place, or null
// where the engine's settings cannot be read or do not hold this PC.
async function acquainted(address) {
  const found = wrapper();
  const file = found && engineConfig.file(found.kind);
  const identity = file && engineConfig.identity(file);
  const info = identity ? await discover.identify(address, { timeoutMs: 5000 }) : null;
  const certificate = info && engineConfig.computerCertificate(file, { address, uid: info.uid });
  return certificate ? { address, info, identity, certificate } : null;
}

// Closing the game on the PC uses the pairing there is: no Web UI account is
// needed on this side. The engine has a command for it, which opens a window,
// so the PC is asked directly wherever that is possible.
async function quitApp(address) {
  const known = await acquainted(address);
  if (!known) {
    return quitInWindow(address);
  }
  // Its stream breaks off with it, which is then no news.
  const streaming = current && current.address === address ? current : null;
  if (streaming) {
    streaming.quitting = true;
  }
  const closed = await gamestream.closeGame(known);
  if (!closed.ok) {
    if (streaming) {
      streaming.quitting = false;
    }
    console.error('Solstice: quitting the app on the PC failed', closed.detail);
    diagnostics.record('engine', `Quitting the game on the PC failed: ${closed.detail}`);
  }
  return closed;
}

function quitArgs(address) {
  return ['quit', address];
}

function quitInWindow(address) {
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
      launchName: previous.launchName,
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

module.exports = { describe, version, listApps, listArt, parseArt, start, stop, session, probe, streamArgs, followLog, setListener, setLogListener, setTroubleListener, setEndedListener, pairArgs, startPairing, cancelPairing, pairingState, setPairingListener, quitArgs, quitApp, switchPreset, pickAsset, downloadEngine };

