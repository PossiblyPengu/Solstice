'use strict';

// The host engine as a Windows service.
//
// The engine needs administrator rights to give its own work priority on a
// busy graphics card, and to show and control windows that have them. Running
// all of Solstice that way would start every game as administrator too, so
// only the engine gets the rights, the way its makers do it: their own service
// program starts it as the system, and it starts games as the person who is
// logged in, without those rights.
//
// Windows asks for permission once, when the service is set up. What a service
// with these rights runs must not be a file that any program can replace, so
// the engine and its config live in Program Files. From there Solstice reads
// them, and changes them through the engine's own API.

const fs = require('node:fs');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');
const { app } = require('electron');

const NAME = 'SolsticeHost';
const FOLDER = 'Solstice Host';
const FIREWALL_RULE = 'Solstice Host';
const PORTS = [['TCP', '47984,47989,48010'], ['UDP', '47998,47999,48000,48010']];

// Windows' own numbers for what can go wrong.
const CANCELLED = 1223;
const ALREADY_RUNNING = 1056;
const NOT_RUNNING = 1062;
const NOT_THERE = 1060;

const STATE_MS = 1000;
const STOP_MS = 40000;

function folder() {
  return path.join(process.env.ProgramFiles || 'C:\\Program Files', FOLDER);
}

function run(command, args, env = {}) {
  return new Promise((resolve) => {
    const child = spawn(command, args, { windowsHide: true, stdio: 'ignore', env: { ...process.env, ...env } });
    child.on('error', () => resolve(null));
    child.on('exit', (code) => resolve(code));
  });
}

// ---- is it there, does it run -------------------------------------------

// The words around it are translated on some PCs, the number never is.
function parseState(code, text) {
  const number = /:\s+([1-7])\s+[A-Z]/.exec(text || '')?.[1];
  if (code === NOT_THERE || !number) {
    return 'missing';
  }
  return { 1: 'stopped', 4: 'running' }[number] || 'changing';
}

let known = { value: 'missing', at: 0 };

// Asking starts a program, and one redraw of the window asks several times.
function state() {
  if (Date.now() - known.at > STATE_MS) {
    const asked = spawnSync('sc.exe', ['query', NAME], { windowsHide: true, encoding: 'utf8' });
    known = { value: parseState(asked.status, asked.stdout), at: Date.now() };
  }
  return known.value;
}

async function start() {
  const code = await run('sc.exe', ['start', NAME]);
  known.at = 0;
  return code === 0 || code === ALREADY_RUNNING
    ? { ok: true }
    : { ok: false, message: `Windows could not start the host engine (error ${code}).` };
}

// The engine puts the screen back and says goodbye to a Deck before it goes,
// so this waits for it.
async function stop() {
  const code = await run('sc.exe', ['stop', NAME]);
  known.at = 0;
  if (![0, NOT_RUNNING, NOT_THERE].includes(code)) {
    return { ok: false, message: `Windows could not stop the host engine (error ${code}).` };
  }
  const until = Date.now() + STOP_MS;
  while (!['stopped', 'missing'].includes(state())) {
    if (Date.now() > until) {
      return { ok: false, message: 'The host engine is still stopping.' };
    }
    await new Promise((done) => setTimeout(done, 250));
    known.at = 0;
  }
  return { ok: true };
}

// For when the app quits: ask, and do not wait for the answer.
function stopSoon() {
  spawnSync('sc.exe', ['stop', NAME], { windowsHide: true, stdio: 'ignore' });
  known.at = 0;
}

// ---- with administrator rights ------------------------------------------

const quote = (value) => `'${String(value).replace(/['\u2018-\u201b]/g, '$&$&')}'`;

// Windows asks for permission, then runs the script. It answers with an exit
// code and nothing else: a file written with these rights to a place any
// program can reach could be turned against the PC.
async function elevated(script) {
  const file = path.join(app.getPath('userData'), 'elevated.ps1');
  try {
    fs.mkdirSync(path.dirname(file), { recursive: true });
    // Without the mark at its start, Windows PowerShell misreads a name such
    // as José in a path.
    fs.writeFileSync(file, `\ufeff${script}`, 'utf8');
    return await run('powershell', ['-NoProfile', '-NonInteractive', '-Command',
      'try { $run = Start-Process -Verb RunAs -Wait -PassThru -WindowStyle Hidden -FilePath powershell '
      + '-ArgumentList (\'-NoProfile -ExecutionPolicy Bypass -File "\' + $env:SOLSTICE_SCRIPT + \'"\') } '
      + `catch { exit ${CANCELLED} }; exit $run.ExitCode`], { SOLSTICE_SCRIPT: file });
  } catch {
    return null;
  } finally {
    fs.rmSync(file, { force: true });
  }
}

const firewallLines = () => PORTS.flatMap(([protocol, ports]) => {
  const name = quote(`${FIREWALL_RULE} (${protocol})`);
  return [
    `Remove-NetFirewallRule -DisplayName ${name} -ErrorAction SilentlyContinue`,
    `New-NetFirewallRule -DisplayName ${name} -Direction Inbound -Action Allow -Protocol ${protocol} -LocalPort ${ports} -Profile Private | Out-Null`,
  ];
});

// What the script was doing when it failed, by exit code.
const STEPS = ['get ready', 'stop the engine that was running', 'copy the engine', 'bring over the games and paired devices',
  'set the engine\'s account', 'register the service', 'open the firewall'];
const FAILED = 10;

// `source` is the engine that came with the app, `before` the folder where
// Solstice kept it when it ran without these rights.
function installScript({ source, before, username, password }) {
  return `# Written by Solstice, and run once with administrator rights to set up hosting.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$step = 0
try {
  $source = ${quote(source)}
  $before = ${quote(before)}
  $target = Join-Path ([Environment]::GetFolderPath('ProgramFiles')) ${quote(FOLDER)}
  $config = Join-Path $target 'config'
  $settings = Join-Path $config 'sunshine.conf'
  $keys = Join-Path $config 'credentials'
  $version = Join-Path $target 'version.txt'

  $step = 1
  if (Get-Service -Name ${NAME} -ErrorAction SilentlyContinue) {
    Stop-Service -Name ${NAME} -Force -WarningAction SilentlyContinue
  }
  $folders = "$target\\", "$before\\engine\\"
  function Get-Engine {
    @(Get-Process | Where-Object { $path = $_.Path; $path -and ($folders | Where-Object { $path.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) }) })
  }
  Get-Engine | Stop-Process -Force -ErrorAction SilentlyContinue
  for ($i = 0; $i -lt 40 -and (Get-Engine).Count; $i++) { Start-Sleep -Milliseconds 250 }

  # The version is written last: without it, this is not a finished engine.
  $step = 2
  New-Item -ItemType Directory -Force -Path $config | Out-Null
  if (Test-Path -LiteralPath $version) { Remove-Item -LiteralPath $version -Force }
  Get-ChildItem -LiteralPath $source | Where-Object { 'config', 'version.txt' -notcontains $_.Name } |
    ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $target -Recurse -Force }

  # Everyone on the PC may read Program Files, but not the engine's keys.
  $step = 3
  if (-not (Test-Path -LiteralPath $keys)) {
    New-Item -ItemType Directory -Path $keys | Out-Null
    & icacls.exe $keys /inheritance:r /grant:r '*S-1-5-18:(OI)(CI)(F)' '*S-1-5-32-544:(OI)(CI)(F)' | Out-Null
    if ($LASTEXITCODE) { throw 'icacls' }
  }
  $old = Join-Path $before 'engine\\config'
  $state = Join-Path $config 'sunshine_state.json'
  if (-not (Test-Path -LiteralPath $state) -and (Test-Path -LiteralPath (Join-Path $old 'sunshine_state.json'))) {
    if (Test-Path -LiteralPath (Join-Path $old 'credentials')) {
      Get-ChildItem -LiteralPath (Join-Path $old 'credentials') | ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $keys -Force }
    }
    foreach ($file in (Join-Path $before 'config\\sunshine.conf'), (Join-Path $old 'apps.json'), (Join-Path $old 'sunshine_state.json')) {
      if (Test-Path -LiteralPath $file) { Copy-Item -LiteralPath $file -Destination $config -Force }
    }
  }
  # The engine's own tray icon would sit next to Solstice's.
  $lines = @()
  if (Test-Path -LiteralPath $settings) {
    $lines = @([IO.File]::ReadAllLines($settings) | Where-Object { $_.Trim() -and $_ -notmatch '^\\s*system_tray\\s*=' })
  }
  [IO.File]::WriteAllLines($settings, [string[]]($lines + 'system_tray = disabled'))

  $step = 4
  & (Join-Path $target 'sunshine.exe') $settings --creds ${quote(username)} ${quote(password)} | Out-Null
  if ($LASTEXITCODE) { throw 'creds' }

  # Whoever is logged in may start and stop it, and nothing more.
  $step = 5
  if (-not (Get-Service -Name ${NAME} -ErrorAction SilentlyContinue)) {
    New-Service -Name ${NAME} -DisplayName 'Solstice Host' -StartupType Manual -BinaryPathName ('"' + (Join-Path $target 'tools\\sunshinesvc.exe') + '"') -Description 'Streams games from this PC to a Steam Deck. Solstice starts and stops it.' | Out-Null
  }
  & sc.exe sdset ${NAME} 'D:(A;;CCLCSWRPWPDTLOCRRC;;;SY)(A;;CCDCLCSWRPWPDTLOCRSDRCWDWO;;;BA)(A;;CCLCSWRPWPLOCRRC;;;IU)(A;;CCLCSWLOCRRC;;;SU)' | Out-Null
  if ($LASTEXITCODE) { throw 'sdset' }

  $step = 6
  ${firewallLines().join('\n  ')}

  Copy-Item -LiteralPath (Join-Path $source 'version.txt') -Destination $version -Force
  exit 0
} catch {
  exit (${FAILED} + $step)
}
`;
}

function outcome(code) {
  if (code === 0) {
    return { ok: true };
  }
  if (code === CANCELLED) {
    return { ok: false, declined: true, message: 'Windows did not get your permission. Choose Yes when it asks.' };
  }
  const step = STEPS[code - FAILED];
  return { ok: false, message: step ? `Setting up hosting failed: could not ${step}.` : `Setting up hosting failed (error ${code}).` };
}

async function install(options) {
  const code = await elevated(installScript(options));
  known.at = 0;
  return outcome(code);
}

// ---- the firewall --------------------------------------------------------

function firewallOpen() {
  const asked = spawnSync('netsh', ['advfirewall', 'firewall', 'show', 'rule', `name=${FIREWALL_RULE} (TCP)`],
    { windowsHide: true, encoding: 'utf8' });
  return asked.status === 0 && (asked.stdout || '').includes(`${FIREWALL_RULE} (TCP)`);
}

// Only for the private network, and only needed when the rules were removed:
// setting up hosting opens the ports too.
async function openFirewall() {
  const code = await elevated(`$ErrorActionPreference = 'Stop'\ntry {\n  ${firewallLines().join('\n  ')}\n  exit 0\n} catch {\n  exit ${FAILED + STEPS.length - 1}\n}\n`);
  return outcome(code);
}

module.exports = { NAME, folder, parseState, state, start, stop, stopSoon, installScript, install, outcome, firewallOpen, openFirewall };
