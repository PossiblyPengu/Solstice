'use strict';

// The Windows host: it installs and supervises the bundled host engine, owns
// the Web UI credentials, opens the firewall, and reports what the PC is doing.
//
// The engine is Sunshine, run as a normal user process (which is what makes
// launching games work without a service account). It lives in a folder of its
// own, so an installation the user already has is left alone:
//
//   %LOCALAPPDATA%\Solstice\engine\          the engine itself
//   %LOCALAPPDATA%\Solstice\engine\config\   what the engine writes: apps.json,
//                                            sunshine_state.json, sunshine.log
//   %LOCALAPPDATA%\Solstice\config\          what Solstice writes: sunshine.conf
//                                            and the covers of added games
//
// Nothing here runs on a machine that is not Windows: the client app uses the
// same window, and the host screen stays hidden there.

const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const crypto = require('node:crypto');
const { spawn, spawnSync } = require('node:child_process');
const { app, nativeImage } = require('electron');
const games = require('./games');
const pairingApi = require('./pairing');
const diagnostics = require('./diagnostics');

const ENGINE_EXE = 'sunshine.exe';
const WEB_UI_PORT = 47990;
const PORTS_TCP = ['47984', '47989', '48010'];
const PORTS_UDP = ['47998', '47999', '48000', '48010'];
const FIREWALL_RULE = 'Solstice Host';

let engineProcess = null;
let settings = null;

function isSupported() {
  return process.platform === 'win32';
}

function baseDir() {
  // %LOCALAPPDATA%\Solstice: a machine-local home for the engine and its
  // config, next to the app's own settings rather than in Program Files (which
  // needs elevation to write).
  const local = process.env.LOCALAPPDATA || path.join(os.homedir(), 'AppData', 'Local');
  return path.join(local, 'Solstice');
}

function paths() {
  const root = baseDir();
  const engine = path.join(root, 'engine');
  const config = path.join(root, 'config');
  // The engine keeps its own files next to its program, wherever the config
  // file it is started with may be.
  const data = path.join(engine, 'config');
  return {
    root,
    engine,
    config,
    exe: path.join(engine, ENGINE_EXE),
    configFile: path.join(config, 'sunshine.conf'),
    covers: path.join(config, 'covers'),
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
  return fs.existsSync(paths().exe);
}

// Copy the bundled engine into place, and copy it again whenever the app ships
// a newer one: that is what keeps an installed host up to date.
function ensureEngine() {
  if (!isSupported()) {
    return { ok: false, message: 'The host runs on Windows.' };
  }
  const source = bundledRoot();
  if (!source) {
    return { ok: false, message: 'This build does not include the host engine.' };
  }
  const wanted = bundledVersion();
  if (engineInstalled() && installedVersion() === wanted) {
    return { ok: true, version: wanted, updated: false };
  }
  try {
    const target = paths();
    fs.mkdirSync(target.engine, { recursive: true });
    // Entry by entry: copying the folder itself would nest it inside the
    // engine directory on the second install.
    // Its config folder is this PC's own app list and pairings: an update
    // never writes there.
    for (const entry of fs.readdirSync(source).filter((name) => name.toLowerCase() !== 'config')) {
      fs.cpSync(path.join(source, entry), path.join(target.engine, entry), {
        recursive: true,
        force: true,
      });
    }
    fs.mkdirSync(target.config, { recursive: true });
    // Sunshine keeps its own tray icon, which would sit next to ours; the
    // setting is written once, before the engine ever runs.
    ensureConfigLine('system_tray', 'disabled');
    return { ok: true, version: wanted, updated: true };
  } catch (error) {
    console.error('Solstice: could not install the host engine', error);
    diagnostics.record('host', `Could not install the host engine: ${error.message}`);
    return { ok: false, message: error.message };
  }
}

function ensureConfigLine(key, value) {
  const file = paths().configFile;
  let text = '';
  try {
    text = fs.readFileSync(file, 'utf8');
  } catch {
    text = '';
  }
  // The engine's config is one `key = value` per line; the key is rewritten
  // rather than appended so a later run of the same app cannot duplicate it.
  const lines = text.split(/\r?\n/).filter((line) => !line.trim().startsWith(`${key} =`));
  const body = lines.filter((line) => line.trim().length > 0);
  body.push(`${key} = ${value}`);
  try {
    fs.mkdirSync(path.dirname(file), { recursive: true });
    fs.writeFileSync(file, `${body.join('\n')}\n`, 'utf8');
  } catch (error) {
    console.error('Solstice: could not write the engine config', error);
    diagnostics.record('host', `Could not write the engine config: ${error.message}`);
  }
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
function setOptions(values) {
  if (typeof values?.matchScreen === 'boolean') {
    ensureConfigLine('dd_configuration_option', values.matchScreen ? 'verify_only' : 'disabled');
    // A game stays open when a stream ends, and the PC's screen must not stay
    // at the Deck's size with it.
    ensureConfigLine('dd_config_revert_on_disconnect', 'enabled');
  }
  if (ALL_GAMEPADS.includes(values?.gamepad)) {
    ensureConfigLine('gamepad', values.gamepad);
  }
  return needsRestart() && !streaming() ? restart() : { ok: true };
}

let startedWith = null;

function setup() {
  let text = '';
  try {
    text = fs.readFileSync(paths().configFile, 'utf8');
  } catch {
    // Nothing is set, then.
  }
  return `${controllerDriver()}\n${text}`;
}

function needsRestart() {
  return running() && startedWith !== setup();
}

function restart() {
  const stopped = stop();
  return stopped.ok ? start() : stopped;
}

function running() {
  return engineProcess !== null;
}

function start() {
  if (!isSupported()) {
    return { ok: false, message: 'The host runs on Windows.' };
  }
  if (engineProcess) {
    return { ok: true, message: 'Already running.' };
  }
  const installed = ensureEngine();
  if (!installed.ok) {
    return installed;
  }
  ensureConfigLine('system_tray', 'disabled');
  startedWith = setup();
  try {
    engineProcess = spawn(paths().exe, [paths().configFile], {
      cwd: paths().engine,
      windowsHide: true,
      stdio: 'ignore',
      detached: false,
    });
  } catch (error) {
    return { ok: false, message: error.message };
  }
  // After a restart the old engine's end is heard once the new one runs: only
  // the engine that is meant to be running can say that it is gone.
  const started = engineProcess;
  const gone = () => {
    if (engineProcess === started) {
      engineProcess = null;
    }
  };
  started.on('error', gone);
  started.on('exit', gone);
  return { ok: true };
}

function stop() {
  if (!engineProcess) {
    return { ok: true };
  }
  const pid = engineProcess.pid;
  engineProcess = null;
  try {
    spawnSync('taskkill', ['/pid', String(pid), '/T', '/F'], { windowsHide: true });
  } catch (error) {
    return { ok: false, message: error.message };
  }
  return { ok: true };
}

// ---- Web UI credentials -------------------------------------------------

function credentials() {
  const stored = getSettings().credentials;
  return stored && stored.username && stored.password ? stored : null;
}

// Sunshine's documented way to set the Web UI account, run before the engine
// starts so first-run visitors never meet an empty login form.
function createCredentials() {
  if (!isSupported()) {
    return { ok: false, message: 'The host runs on Windows.' };
  }
  if (!engineInstalled()) {
    return { ok: false, message: 'The host engine is not installed yet.' };
  }
  const username = 'solstice';
  const password = crypto.randomBytes(9).toString('base64url');
  // The config path comes first, as it does when the engine starts, so the
  // account is written into this installation's state file and not into a
  // Sunshine folder the user may also have.
  const result = spawnSync(paths().exe, [paths().configFile, '--creds', username, password], {
    cwd: paths().engine,
    windowsHide: true,
    encoding: 'utf8',
  });
  if (result.status !== 0) {
    const detail = (result.stderr || '').trim().slice(-400);
    console.error('Solstice: setting credentials failed', detail);
    diagnostics.record('host', `Setting the Web UI credentials failed${detail ? `: ${detail}` : ''}`);
    return { ok: false, message: 'Could not set the Web UI account. Set it from the Web UI itself.' };
  }
  getSettings().credentials = { username, password };
  saveSettings();
  return { ok: true, credentials: { username, password } };
}

// ---- Firewall -----------------------------------------------------------

function firewallInstalled() {
  if (!isSupported()) {
    return false;
  }
  const result = spawnSync('netsh', ['advfirewall', 'firewall', 'show', 'rule', `name=${FIREWALL_RULE} (TCP)`], {
    windowsHide: true,
    encoding: 'utf8',
  });
  return result.status === 0 && (result.stdout || '').includes(`${FIREWALL_RULE} (TCP)`);
}

// The ports Sunshine needs, opened for the private network profile so the
// Deck can reach the PC. Elevation is requested once, from the app, so the
// rules stay correct when the engine is updated or reinstalled. The rules are
// written by a temporary script, which avoids quoting a netsh command line
// through PowerShell.
function openFirewall() {
  if (!isSupported()) {
    return { ok: false, message: 'The host runs on Windows.' };
  }
  const script = [
    `New-NetFirewallRule -DisplayName '${FIREWALL_RULE} (TCP)' -Direction Inbound -Action Allow -Protocol TCP -LocalPort ${PORTS_TCP.join(',')} -Profile Private -ErrorAction Stop | Out-Null`,
    `New-NetFirewallRule -DisplayName '${FIREWALL_RULE} (UDP)' -Direction Inbound -Action Allow -Protocol UDP -LocalPort ${PORTS_UDP.join(',')} -Profile Private -ErrorAction Stop | Out-Null`,
  ].join('\n');

  const file = path.join(app.getPath('userData'), 'firewall.ps1');
  try {
    fs.mkdirSync(path.dirname(file), { recursive: true });
    fs.writeFileSync(file, `${script}\n`, 'utf8');
  } catch (error) {
    return { ok: false, message: error.message };
  }

  const result = spawnSync('powershell', [
    '-NoProfile', '-NonInteractive', '-Command',
    `Start-Process -Verb RunAs -Wait -WindowStyle Hidden -FilePath powershell ` +
      `-ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File','${file}'`,
  ], { windowsHide: true, encoding: 'utf8' });

  if (result.status !== 0 || !firewallInstalled()) {
    return { ok: false, message: 'Windows did not allow the firewall change. Allow the prompt when it appears.' };
  }
  return { ok: true };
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
    || [entry.cmd, ...(Array.isArray(entry.detached) ? entry.detached : [])]
      .some((command) => plainValue(command).toLowerCase().includes(target)));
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

// Change the engine's app list, keeping everything else in the file. The
// engine reads it again whenever a Deck asks for the games, so nothing has to
// be restarted. A list that cannot be read is left as it is.
function changeApps(change) {
  const file = paths().apps;
  let list = null;
  try {
    // Before the engine's first start there is only the list it ships with.
    const source = [file, path.join(paths().engine, 'assets', 'apps.json')].find((name) => fs.existsSync(name));
    list = source ? JSON.parse(fs.readFileSync(source, 'utf8')) : { env: {}, apps: [] };
    if (!Array.isArray(list.apps)) {
      throw new Error('It holds no list of apps.');
    }
    // The engine refuses a list without this.
    list.env = list.env || {};
    list.apps = change(list.apps);
    fs.mkdirSync(path.dirname(file), { recursive: true });
    fs.writeFileSync(`${file}.new`, JSON.stringify(list, null, 4), 'utf8');
    fs.renameSync(`${file}.new`, file);
    return { ok: true };
  } catch (error) {
    diagnostics.record('games', `Could not change the list of games: ${error.message}`);
    return { ok: false, message: `The list of games could not be changed: ${error.message}` };
  }
}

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

function addGames(ids) {
  const wanted = lastScan.filter((game) => Array.isArray(ids) && ids.includes(game.id));
  let added = 0;
  const result = changeApps((entries) => {
    const next = [...entries];
    for (const game of wanted.filter((entry) => !onOffer(entry, entries))) {
      // A Deck starts a game by its name, so two games cannot share one.
      const taken = next.some((entry) => sameText(plainValue(entry.name).trim(), game.name));
      const cover = saveCover(game);
      const close = closeCommand(game.folder);
      next.push({
        name: escapeValue(taken ? `${game.name} (${game.source})` : game.name),
        ...(game.cmd ? { cmd: escapeValue(game.cmd) } : {}),
        ...(game.detached ? { detached: [escapeValue(game.detached)] } : {}),
        ...(game.dir ? { 'working-dir': escapeValue(game.dir) } : {}),
        ...(cover ? { 'image-path': escapeValue(cover) } : {}),
        ...(close ? { 'prep-cmd': [{ do: '', undo: escapeValue(close), elevated: false }] } : {}),
        'solstice-id': game.id,
      });
      added += 1;
    }
    return next;
  });
  return { ...result, added };
}

function removeGame(id) {
  if (typeof id !== 'string' || !id) {
    return { ok: false, message: 'Only games Solstice added can be removed here.' };
  }
  return changeApps((entries) => entries.filter((entry) => entry['solstice-id'] !== id));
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
    version: installed,
    // The engine that ships with this build, when it is not the one on disk:
    // that is what the Update engine button installs.
    updateAvailable: Boolean(supported && bundled && bundled !== installed),
    running: running(),
    streaming: running() && streaming(),
    credentials: credentials(),
    webUi: supported && engineInstalled()
      ? { url: `https://localhost:${WEB_UI_PORT}`, address: localAddress() }
      : null,
    firewall: supported ? firewallInstalled() : false,
    driver: supported ? controllerDriver() : null,
    options: supported ? options() : null,
    needsRestart: needsRestart(),
    clients: supported ? pairedClients() : [],
    apps: supported ? offers() : [],
    trusted: supported ? trustedDevices() : [],
    startAtLogin: startAtLogin(),
    enginePath: supported ? paths().exe : null,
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
  start,
  stop,
  restart,
  running,
  options,
  setOptions,
  closeCommand,
  DRIVER_PAGE,
  ensureEngine,
  ensureConfigLine,
  createCredentials,
  credentials,
  openFirewall,
  firewallInstalled,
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
