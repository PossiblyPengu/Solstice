'use strict';

// The Windows host: it sets up and supervises the bundled host engine, owns
// the Web UI credentials, and reports what the PC is doing.
//
// The engine is Sunshine, run as a Windows service with administrator rights
// (service.js says why and how). It has a folder of its own, so an installation
// the user already has is left alone:
//
//   %ProgramFiles%\Solstice Host\          the engine itself
//   %ProgramFiles%\Solstice Host\config\   its files: sunshine.conf, apps.json,
//                                          sunshine_state.json, sunshine.log
//   %LOCALAPPDATA%\Solstice\config\        Solstice's own: the covers of added
//                                          games and the script that closes one
//
// Solstice itself has no such rights. It reads the engine's files, and asks the
// engine to change them, which is also what makes a change count right away.
//
// Nothing here runs on a machine that is not Windows: the client app uses the
// same window, and the host screen stays hidden there.

const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const crypto = require('node:crypto');
const { spawnSync } = require('node:child_process');
const { app, nativeImage } = require('electron');
const games = require('./games');
const pairingApi = require('./pairing');
const diagnostics = require('./diagnostics');
const service = require('./service');

const ENGINE_EXE = 'sunshine.exe';
const WEB_UI_PORT = 47990;
// The engine needs a few seconds to come up, more on a busy PC.
const ANSWER_MS = 45000;

let settings = null;

function isSupported() {
  return process.platform === 'win32';
}

// %LOCALAPPDATA%\Solstice: what Solstice keeps for itself, and where the engine
// was before it became a service.
function baseDir() {
  const local = process.env.LOCALAPPDATA || path.join(os.homedir(), 'AppData', 'Local');
  return path.join(local, 'Solstice');
}

function paths() {
  const root = baseDir();
  const config = path.join(root, 'config');
  const engine = service.folder();
  const data = path.join(engine, 'config');
  return {
    root,
    config,
    covers: path.join(config, 'covers'),
    engine,
    exe: path.join(engine, ENGINE_EXE),
    configFile: path.join(data, 'sunshine.conf'),
    apps: path.join(data, 'apps.json'),
    state: path.join(data, 'sunshine_state.json'),
    log: path.join(data, 'sunshine.log'),
  };
}

function settingsFile() {
  return path.join(app.getPath('userData'), 'solstice-host.json');
}

function getSettings() {
  if (!settings) {
    try {
      settings = JSON.parse(fs.readFileSync(settingsFile(), 'utf8'));
    } catch {
      settings = {};
    }
  }
  return settings;
}

function saveSettings() {
  try {
    fs.mkdirSync(path.dirname(settingsFile()), { recursive: true });
    fs.writeFileSync(settingsFile(), JSON.stringify(getSettings(), null, 2), 'utf8');
    return true;
  } catch (error) {
    console.error('Solstice: could not save the host settings', error);
    diagnostics.record('host', `Could not save the host settings: ${error.message}`);
    return false;
  }
}

// ---- The engine ---------------------------------------------------------

// The engine ships inside the app: resources/host-engine once packaged, the
// repo's host-engine folder while developing.
function bundledRoot() {
  const candidates = [
    path.join(process.resourcesPath || '', 'host-engine'),
    path.join(app.getAppPath(), 'host-engine'),
  ];
  return candidates.find((candidate) => candidate && fs.existsSync(path.join(candidate, ENGINE_EXE))) || null;
}

function bundledVersion() {
  const root = bundledRoot();
  if (!root) {
    return null;
  }
  try {
    return fs.readFileSync(path.join(root, 'version.txt'), 'utf8').trim() || 'bundled';
  } catch {
    return 'bundled';
  }
}

function installedVersion() {
  try {
    return fs.readFileSync(path.join(paths().engine, 'version.txt'), 'utf8').trim() || null;
  } catch {
    return null;
  }
}

function engineInstalled() {
  return installedVersion() !== null && fs.existsSync(paths().exe) && service.state() !== 'missing';
}

// Put the engine in place, or a newer one over it. Windows asks for permission
// each time, so this only runs when somebody asked for it.
async function install() {
  if (!isSupported()) {
    return { ok: false, message: 'The host runs on Windows.' };
  }
  const source = bundledRoot();
  if (!source) {
    return { ok: false, message: 'This build does not include the host engine.' };
  }
  const account = credentials() || { username: 'solstice', password: crypto.randomBytes(9).toString('base64url') };
  const result = await service.install({ source, before: baseDir(), ...account });
  if (!result.ok) {
    diagnostics.record('host', result.message);
    return result;
  }
  getSettings().credentials = account;
  saveSettings();
  removeOldEngine();
  return { ok: true };
}

// The engine that ran without a service is of no use any more. Its config
// folder stays: covers picked in the Web UI may still be shown from there.
function oldEngine() {
  return path.join(baseDir(), 'engine');
}

function removeOldEngine() {
  try {
    for (const entry of fs.readdirSync(oldEngine()).filter((name) => name.toLowerCase() !== 'config')) {
      fs.rmSync(path.join(oldEngine(), entry), { recursive: true, force: true });
    }
  } catch (error) {
    if (error.code !== 'ENOENT') {
      diagnostics.record('host', `Could not remove the old host engine: ${error.message}`);
    }
  }
}

// ---- asking the engine ----------------------------------------------------

function credentials() {
  const stored = getSettings().credentials;
  return stored && stored.username && stored.password ? stored : null;
}

async function ask(path, method, body) {
  if (busy) {
    await busy;
  }
  if (!running()) {
    return { ok: false, message: 'Start hosting first.' };
  }
  const answer = await pairingApi.request({ path, method, body, credentials: credentials(), port: WEB_UI_PORT });
  return answer.error === 'unauthorized'
    ? { ...answer, message: 'The host engine does not know Solstice\'s account any more. Settings, Set up again, fixes that.' }
    : answer;
}

// The engine writes its config as a whole, from everything it is sent.
async function changeConfig(values) {
  const now = await ask('/api/config', 'GET');
  if (!now.ok) {
    return now;
  }
  const { status: _status, platform: _platform, version: _version, ...lines } = now.data || {};
  return ask('/api/config', 'POST', { ...lines, ...values });
}

// What a line of the engine's config says, or null when it is not there.
function configValue(key) {
  try {
    const line = fs.readFileSync(paths().configFile, 'utf8').split(/\r?\n/)
      .find((entry) => entry.split('=')[0].trim() === key);
    return line ? line.slice(line.indexOf('=') + 1).trim() : null;
  } catch {
    return null;
  }
}

// ---- controllers ----------------------------------------------------------

// Windows lets no program pretend to be a controller by itself: the engine
// needs one of these two drivers for a Deck's buttons to reach a game. The
// first is free and does two controller types, the second is paid and does
// them all.
const DRIVER_PAGE = 'https://github.com/nefarius/ViGEmBus/releases/latest';
const BASIC_GAMEPADS = ['auto', 'x360', 'ds4'];
const ALL_GAMEPADS = [...BASIC_GAMEPADS, 'xone', 'xseries', 'ds5', 'switch', 'generic'];
const DRIVER_CHECK_MS = 30000;
let virtualHid = false;
let virtualHidAskedAt = 0;

function controllerDriver() {
  // Asking the registry starts a program, and the window asks for the status
  // every few seconds: now and then is often enough, and once it is there, once.
  if (!virtualHid && Date.now() - virtualHidAskedAt > DRIVER_CHECK_MS) {
    virtualHidAskedAt = Date.now();
    virtualHid = spawnSync('reg', ['query', 'HKLM\\SYSTEM\\CurrentControlSet\\Enum\\ROOT\\LIBVIRTUALHID'],
      { windowsHide: true, stdio: 'ignore' }).status === 0;
  }
  if (virtualHid) {
    return 'virtualhid';
  }
  const file = path.join(process.env.SystemRoot || 'C:\\Windows', 'System32', 'drivers', 'ViGEmBus.sys');
  return fs.existsSync(file) ? 'vigembus' : null;
}

// ---- what can be set -------------------------------------------------------

function options() {
  const stored = configValue('gamepad');
  const gamepads = controllerDriver() === 'virtualhid' ? ALL_GAMEPADS : BASIC_GAMEPADS;
  return {
    matchScreen: !['disabled', null].includes(configValue('dd_configuration_option')),
    gamepad: gamepads.includes(stored) ? stored : 'auto',
    gamepads,
  };
}

// The engine reads its config when it starts, so a change restarts it, but
// never under a running stream: status() says then that it is still to come.
async function setOptions(values) {
  const lines = {};
  if (typeof values?.matchScreen === 'boolean') {
    lines.dd_configuration_option = values.matchScreen ? 'verify_only' : 'disabled';
    // A game stays open when a stream ends, and the PC's screen must not stay
    // at the Deck's size with it.
    lines.dd_config_revert_on_disconnect = 'enabled';
  }
  if (ALL_GAMEPADS.includes(values?.gamepad)) {
    lines.gamepad = values.gamepad;
  }
  if (!Object.keys(lines).length) {
    return { ok: true };
  }
  const changed = await changeConfig(lines);
  if (!changed.ok) {
    return { ok: false, message: changed.message };
  }
  if (needsRestart() && !streaming()) {
    // Not waited for: the window shows that the engine is starting.
    restart();
  }
  return { ok: true };
}

// ---- running ----------------------------------------------------------------

// What the engine starts with, kept with the settings because the service can
// go on running when Solstice is closed and opened again.
function setup() {
  let text = '';
  try {
    text = fs.readFileSync(paths().configFile, 'utf8');
  } catch {
    // Nothing is set, then.
  }
  return crypto.createHash('sha256').update(`${controllerDriver()}\n${text}`).digest('hex');
}

function needsRestart() {
  const { startedWith } = getSettings();
  return running() && !busy && Boolean(startedWith) && startedWith !== setup();
}

function running() {
  return service.state() === 'running';
}

// Starting takes a few seconds: what is under way, and who wants to know when
// it is done.
let busy = null;
let listener = () => {};

function setListener(callback) {
  listener = callback;
}

function during(work) {
  busy = busy || work()
    .catch((error) => ({ ok: false, message: error.message }))
    .then((result) => {
      busy = null;
      if (!result.ok) {
        diagnostics.record('host', result.message);
      }
      listener();
      return result;
    });
  return busy;
}

function start() {
  if (!isSupported()) {
    return Promise.resolve({ ok: false, message: 'The host runs on Windows.' });
  }
  if (!engineInstalled()) {
    return Promise.resolve({ ok: false, message: 'This PC has to be set up first.' });
  }
  if (!busy && running()) {
    return Promise.resolve({ ok: true });
  }
  return during(launch);
}

function restart() {
  return during(async () => {
    const stopped = await service.stop();
    return stopped.ok ? launch() : stopped;
  });
}

async function launch() {
  getSettings().startedWith = setup();
  saveSettings();
  const started = await service.start();
  if (!started.ok) {
    return started;
  }
  // The service runs at once, the engine it starts answers later.
  const until = Date.now() + ANSWER_MS;
  while (Date.now() < until) {
    const answer = await pairingApi.request({ path: '/api/config', credentials: credentials(), port: WEB_UI_PORT });
    if (answer.ok || answer.error === 'unauthorized') {
      return { ok: true };
    }
    await new Promise((done) => setTimeout(done, 500));
  }
  return { ok: false, message: 'The host engine was started, but it does not answer.' };
}

async function stop() {
  if (busy) {
    await busy;
  }
  return service.stop();
}

// ---- What the host shows ------------------------------------------------

function readJson(file) {
  try {
    return JSON.parse(fs.readFileSync(file, 'utf8'));
  } catch {
    return null;
  }
}

// apps.json is the engine's own list of what clients may launch: { env, apps }.
function appEntries() {
  const parsed = readJson(paths().apps);
  return parsed && Array.isArray(parsed.apps)
    ? parsed.apps.filter((entry) => entry && typeof entry.name === 'string' && entry.name.trim())
    : [];
}

// The engine expands $(NAME) in what it reads and takes $$ for a plain $.
const escapeValue = (value) => value.replace(/\$/g, '$$$$');
const plainValue = (value) => String(value || '').replace(/\$\$/g, '$');

// A picture named without a folder is one of the engine's own.
function coverUrl(entry) {
  const image = plainValue(entry['image-path']);
  const file = [path.join(paths().engine, 'assets', image), image]
    .find((candidate) => image && path.isAbsolute(candidate) && fs.existsSync(candidate));
  return file ? pathToFileURL(file).href : null;
}

// The games on offer, with their pictures. Only the ones Solstice added carry
// an id: those it can also take off the list again.
function offers() {
  return appEntries().map((entry) => ({
    name: plainValue(entry.name).trim(),
    id: typeof entry['solstice-id'] === 'string' ? entry['solstice-id'] : null,
    art: coverUrl(entry),
  }));
}

// ---- Adding games -------------------------------------------------------

// What the last scan found. The window asks for games by id, so only what
// this PC's own launchers listed can ever become a command.
let lastScan = [];

const sameText = (a, b) => a.toLowerCase() === b.toLowerCase();

// A game added by hand in the Web UI is on offer just as much, so its command
// counts as well as the id Solstice writes.
function onOffer(game, entries) {
  const target = (game.detached || game.cmd).toLowerCase();
  return entries.some((entry) => entry['solstice-id'] === game.id
    || [entry.cmd, ...(Array.isArray(entry.detached) ? entry.detached : [])].some((command) => {
      const [, ...rest] = plainValue(command).toLowerCase().split(target);
      // Steam's game 10 is not its game 1030.
      return rest.some((after) => !/^\w/.test(after));
    }));
}

async function scanGames(options) {
  const { found, failed } = await games.scan(options);
  lastScan = found;
  for (const { source, message } of failed) {
    diagnostics.record('games', `Could not look for ${source} games: ${message}`);
  }
  const entries = appEntries();
  return {
    found: found.map((game) => ({
      id: game.id,
      name: game.name,
      source: game.source,
      art: game.cover ? pathToFileURL(game.cover).href : null,
      added: onOffer(game, entries),
    })),
    failed: failed.map(({ source }) => source),
  };
}

// The engine only sends PNG pictures, and Steam's are JPEG. A game whose
// picture cannot be read is added without one.
function saveCover(game) {
  if (!game.cover) {
    return null;
  }
  try {
    const image = nativeImage.createFromPath(game.cover);
    if (image.isEmpty()) {
      return null;
    }
    const file = path.join(paths().covers, `${game.id.replace(/[^\w.-]+/g, '-')}.png`);
    fs.mkdirSync(paths().covers, { recursive: true });
    fs.writeFileSync(file, image.toPNG());
    return file;
  } catch (error) {
    diagnostics.record('games', `Could not save the picture of ${game.name}: ${error.message}`);
    return null;
  }
}

// The engine reads its list of games when it starts and when it changes it
// itself. Doing that makes it forget the game that is running, which ends a
// stream, so a list is only changed between streams.
const LIST_IN_USE = 'A Deck is streaming, and changing the games would end that. Try again afterwards.';

// A game started through its launcher is not the engine's own process, so the
// engine cannot close it when a Deck quits it. What it can do is run a command
// then: this one closes whatever runs from the game's folder, first by asking.
const CLOSE_GAME = `# Written by Solstice. The engine runs this when a Deck quits a game.
param([Parameter(Mandatory = $true)][string]$Folder)
$ErrorActionPreference = 'SilentlyContinue'
$inside = $Folder.TrimEnd('\\') + '\\'
function Get-Running {
  @(Get-Process | Where-Object { $_.Path -and $_.Path.StartsWith($inside, [StringComparison]::OrdinalIgnoreCase) })
}
$left = @(Get-Running)
foreach ($process in $left) { [void]$process.CloseMainWindow() }
for ($i = 0; $i -lt 16 -and $left.Count; $i++) {
  Start-Sleep -Milliseconds 500
  $left = @(Get-Running)
}
$left | Stop-Process -Force
exit 0
`;

function closeCommand(folder) {
  const clean = typeof folder === 'string' ? path.win32.normalize(folder).replace(/\\+$/, '') : '';
  // Only a folder of the game's own: never a drive or something right on it,
  // such as Program Files.
  if (!/^[a-z]:\\/i.test(clean) || clean.split('\\').filter(Boolean).length < 3 || clean.includes('"')) {
    return null;
  }
  const script = path.join(paths().config, 'close-game.ps1');
  try {
    fs.mkdirSync(paths().config, { recursive: true });
    fs.writeFileSync(script, CLOSE_GAME, 'utf8');
  } catch (error) {
    diagnostics.record('games', `Could not write the command that closes a game: ${error.message}`);
    return null;
  }
  return `powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "${script}" "${clean}"`;
}

async function addGames(ids) {
  if (running() && streaming()) {
    return { ok: false, added: 0, message: LIST_IN_USE };
  }
  const before = appEntries();
  const wanted = lastScan.filter((game) => Array.isArray(ids) && ids.includes(game.id) && !onOffer(game, before));
  let added = 0;
  for (const game of wanted) {
    // A Deck starts a game by its name, so two games cannot share one.
    const taken = appEntries().some((entry) => sameText(plainValue(entry.name).trim(), game.name));
    const cover = saveCover(game);
    const close = closeCommand(game.folder);
    const saved = await ask('/api/apps', 'POST', {
      index: -1,
      name: escapeValue(taken ? `${game.name} (${game.source})` : game.name),
      ...(game.cmd ? { cmd: escapeValue(game.cmd) } : {}),
      ...(game.detached ? { detached: [escapeValue(game.detached)] } : {}),
      ...(game.dir ? { 'working-dir': escapeValue(game.dir) } : {}),
      ...(cover ? { 'image-path': escapeValue(cover) } : {}),
      ...(close ? { 'prep-cmd': [{ do: '', undo: escapeValue(close), elevated: false }] } : {}),
      'solstice-id': game.id,
    });
    if (!saved.ok) {
      diagnostics.record('games', `Could not offer ${game.name}: ${saved.message}`);
      return { ok: false, added, message: `${game.name} could not be added: ${saved.message}` };
    }
    added += 1;
  }
  return { ok: true, added };
}

async function removeGame(id) {
  if (typeof id !== 'string' || !id) {
    return { ok: false, message: 'Only games Solstice added can be removed here.' };
  }
  if (running() && streaming()) {
    return { ok: false, message: LIST_IN_USE };
  }
  const list = readJson(paths().apps)?.apps;
  if (!Array.isArray(list)) {
    return { ok: false, message: 'The list of games cannot be read.' };
  }
  const index = list.findIndex((entry) => entry?.['solstice-id'] === id);
  if (index === -1) {
    return { ok: true };
  }
  const removed = await ask(`/api/apps/${index}`, 'DELETE');
  return { ok: removed.ok, message: removed.message };
}

// The engine keeps paired clients and the Web UI account in its state file.
// Only the names are needed; the certificates stay where they are.
function pairedClients() {
  const parsed = readJson(paths().state);
  const devices = parsed?.root?.named_devices;
  return (Array.isArray(devices) ? devices : [])
    .filter((device) => device && typeof device === 'object')
    .map((device) => ({
      uuid: device.uuid || null,
      name: device.name || device.uuid || 'Unknown device',
    }));
}

// ---- Pairing ------------------------------------------------------------

// A pairing request the engine is holding, waiting for the PIN the Deck shows.
function pendingPairings() {
  if (!isSupported() || !engineInstalled()) {
    return Promise.resolve({ ok: false, message: 'The host is not running.', pending: [] });
  }
  return pairingApi.pending(credentials(), WEB_UI_PORT);
}

// The devices the user told Solstice to approve without asking again. They are
// matched on the address the deck paired from, which is what the engine
// reports for a pending request.
function trustedDevices() {
  const list = getSettings().trusted;
  return Array.isArray(list)
    ? list.filter((entry) => entry && typeof entry.address === 'string' && entry.address)
      .map((entry) => ({ name: String(entry.name || entry.address), address: entry.address }))
    : [];
}

function trustDevice(name, address) {
  if (!address) {
    return trustedDevices();
  }
  const list = trustedDevices().filter((entry) => entry.address !== address);
  list.push({ name: name || address, address });
  getSettings().trusted = list;
  saveSettings();
  return trustedDevices();
}

function untrustDevice(address) {
  getSettings().trusted = trustedDevices().filter((entry) => entry.address !== address);
  saveSettings();
  return trustedDevices();
}

function isTrusted(address) {
  return trustedDevices().some((entry) => entry.address === address);
}

// Approve a pending request with the PIN the Deck is showing. The address the
// request came from is what a trusted device is remembered by, so it is read
// before the request disappears with the approval.
async function approvePairing({ pairingId, pin, name, trust }) {
  const before = await pendingPairings();
  const request = before.ok ? before.pending.find((entry) => entry.id === pairingId) : null;
  const result = await pairingApi.approve(credentials(), WEB_UI_PORT, { pairingId, pin, name });
  if (!result.ok) {
    return result;
  }
  if (trust && request && request.address) {
    trustDevice(name || request.name, request.address);
  }
  return { ok: true };
}

async function cancelPairing(pairingId) {
  return pairingApi.cancel(credentials(), WEB_UI_PORT, pairingId);
}

// Unpair a device through the engine's own clients API. Only the uuid is
// needed: the engine owns the certificate and the state file, so after this
// the device is gone from the list and can pair again.
async function unpairClient(uuid) {
  if (!isSupported()) {
    return { ok: false, message: 'The host runs on Windows.' };
  }
  if (!engineInstalled()) {
    return { ok: false, message: 'The host engine is not installed yet.' };
  }
  const id = typeof uuid === 'string' ? uuid.trim() : '';
  if (!id) {
    return { ok: false, message: 'That device has no identity to remove.' };
  }
  const result = await pairingApi.unpair(credentials(), WEB_UI_PORT, id);
  if (!result.ok) {
    return { ok: false, message: result.message || 'Could not unpair the device.' };
  }
  return { ok: true };
}

// A request from a trusted device whose PIN the engine already knows can be
// approved without anyone pressing anything; everything else waits for the
// host to be told the PIN. The list is passed in, so reading it once is enough.
async function autoApproveTrusted(pending) {
  if (!isSupported()) {
    return { approved: 0 };
  }
  let approved = 0;
  for (const request of pending || []) {
    if (!request.pin || !isTrusted(request.address)) {
      continue;
    }
    const result = await pairingApi.approve(credentials(), WEB_UI_PORT, {
      pairingId: request.id,
      pin: request.pin,
      name: request.name,
    });
    if (result.ok) {
      approved += 1;
    }
  }
  return { approved };
}

function streaming() {
  let text = '';
  try {
    const file = paths().log;
    const size = fs.statSync(file).size;
    const start = Math.max(0, size - 200 * 1024);
    const fd = fs.openSync(file, 'r');
    try {
      const buffer = Buffer.alloc(size - start);
      fs.readSync(fd, buffer, 0, buffer.length, start);
      text = buffer.toString('utf8');
    } finally {
      fs.closeSync(fd);
    }
  } catch {
    return false;
  }
  const connected = text.lastIndexOf('CLIENT CONNECTED');
  if (connected === -1) {
    return false;
  }
  const ended = Math.max(
    text.lastIndexOf('CLIENT DISCONNECTED'),
    text.lastIndexOf('Ping Timeout'),
  );
  return connected > ended;
}

function status() {
  const supported = isSupported();
  const bundled = supported ? bundledVersion() : null;
  const installed = supported ? installedVersion() : null;
  return {
    supported,
    installed: supported ? engineInstalled() : false,
    // Hosting worked here before the engine became a service: its games and
    // Decks come along when it is set up again.
    upgrade: supported && !installed && fs.existsSync(path.join(oldEngine(), ENGINE_EXE)),
    version: installed,
    // The engine that ships with this build, when it is not the one on disk:
    // that is what the Update engine button installs.
    updateAvailable: Boolean(supported && bundled && bundled !== installed),
    starting: Boolean(busy),
    running: running() && !busy,
    streaming: running() && streaming(),
    credentials: credentials(),
    webUi: supported && engineInstalled()
      ? { url: `https://localhost:${WEB_UI_PORT}`, address: localAddress() }
      : null,
    firewall: supported ? service.firewallOpen() : false,
    driver: supported ? controllerDriver() : null,
    options: supported ? options() : null,
    needsRestart: needsRestart(),
    clients: supported ? pairedClients() : [],
    apps: supported ? offers() : [],
    trusted: supported ? trustedDevices() : [],
    startAtLogin: startAtLogin(),
  };
}

function localAddress() {
  const interfaces = os.networkInterfaces();
  for (const entries of Object.values(interfaces)) {
    for (const entry of entries || []) {
      if (entry.family === 'IPv4' && !entry.internal) {
        return entry.address;
      }
    }
  }
  return null;
}

// ---- Staying started ----------------------------------------------------

function startAtLogin() {
  if (!isSupported()) {
    return false;
  }
  if (typeof getSettings().startAtLogin === 'boolean') {
    return getSettings().startAtLogin;
  }
  return true;
}

function applyStartAtLogin(enabled) {
  getSettings().startAtLogin = Boolean(enabled);
  saveSettings();
  if (isSupported()) {
    try {
      app.setLoginItemSettings({ openAtLogin: Boolean(enabled), openAsHidden: true });
    } catch (error) {
      console.error('Solstice: could not change the login item', error);
      diagnostics.record('host', `Could not change the Windows login item: ${error.message}`);
    }
  }
  return startAtLogin();
}

module.exports = {
  isSupported,
  paths,
  status,
  install,
  start,
  stop,
  stopSoon: service.stopSoon,
  restart,
  running,
  setListener,
  options,
  setOptions,
  closeCommand,
  DRIVER_PAGE,
  credentials,
  openFirewall: service.openFirewall,
  startAtLogin,
  applyStartAtLogin,
  // The reads that answer "what is happening on this PC", used by the panel
  // and by the tests, which is why they are reachable on their own.
  offers,
  pairedClients,
  streaming,
  // The games on this PC, and putting them on offer.
  scanGames,
  addGames,
  removeGame,
  // Pairing: the requests waiting for a PIN, and the devices trusted to skip
  // the question next time.
  pendingPairings,
  approvePairing,
  cancelPairing,
  autoApproveTrusted,
  unpairClient,
  trustedDevices,
  trustDevice,
  untrustDevice,
};
