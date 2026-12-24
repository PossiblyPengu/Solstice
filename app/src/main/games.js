'use strict';

// The games on this PC, wherever they came from, so they can be offered to a
// Deck without typing a command for each one. Launchers are asked first, since
// they know their games' names and how to start them:
//
//   Steam       its library folders' app manifests
//   Epic Games  the launcher's list of installations; until October 2026, one
//               manifest per game
//   GOG, Ubisoft, Battle.net, EA, Rockstar, Riot
//               the registry keys their installers write
//   Xbox        installed packages that carry a game's configuration
//
// programs.js then finds the games none of them lists, and emulators.js those
// that run in an emulator.
//
// Every source is read on its own: one that is not there, or that keeps
// something unexpected, does not stop the others. Nothing is started or
// changed here; a scan only reads.

const crypto = require('node:crypto');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { execFile } = require('node:child_process');
const { app, shell } = require('electron');
const emulators = require('./emulators');
const programs = require('./programs');
const { parseShortcuts } = require('./steam');

const QUERY_TIMEOUT_MS = 60000;
// Steam installs its shared runtimes like a game.
const NOT_GAMES = new Set(['228980']);

// What only Windows can answer, asked in one go: starting PowerShell is most
// of the time this takes. Each part is empty when its launcher is not there.
const QUERY = `
$ErrorActionPreference = 'SilentlyContinue'
[Console]::OutputEncoding = New-Object Text.UTF8Encoding $false
$gog = @(Get-ChildItem 'HKLM:\\SOFTWARE\\WOW6432Node\\GOG.com\\Games' | ForEach-Object {
  $entry = Get-ItemProperty -LiteralPath $_.PSPath
  [pscustomobject]@{ id = $_.PSChildName; name = $entry.gameName; exe = $entry.exe; dir = $entry.workingDir; params = $entry.launchParam; dependsOn = $entry.dependsOn }
})
$ubisoft = @(Get-ChildItem 'HKLM:\\SOFTWARE\\WOW6432Node\\Ubisoft\\Launcher\\Installs' | ForEach-Object {
  $id = $_.PSChildName
  $entry = Get-ItemProperty ('HKLM:\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Uplay Install ' + $id)
  [pscustomobject]@{ id = $id; name = $entry.DisplayName; dir = (Get-ItemProperty -LiteralPath $_.PSPath).InstallDir }
})
# A game from the Microsoft Store has a game's configuration, or, when it is an
# older one, answers to Xbox Live under a number of its own.
$xbox = @()
$packages = @(Get-AppxPackage | Where-Object { $_.InstallLocation -and -not $_.IsFramework -and $_.Name -notmatch '^Microsoft\.(Xbox|Gaming)' } | ForEach-Object {
  $config = Test-Path -LiteralPath (Join-Path $_.InstallLocation 'MicrosoftGame.config')
  if ($config -or ($_.SignatureKind -eq 'Store' -and (Select-String -LiteralPath (Join-Path $_.InstallLocation 'AppxManifest.xml') -Pattern 'ms-xbl-[0-9a-f]{8}' -Quiet))) {
    [pscustomobject]@{ package = $_; config = $config }
  }
})
if ($packages.Count) {
  $start = @(Get-StartApps)
  $xbox = @($packages | ForEach-Object {
    $config = $_.config
    $package = $_.package
    $family = $package.PackageFamilyName
    $app = $start | Where-Object { $_.AppID -like ($family + '!*') } | Select-Object -First 1
    if ($app -and -not $config) {
      [pscustomobject]@{ id = $family; name = $app.Name; app = $app.AppID; dir = $package.InstallLocation; old = $true }
    } elseif ($app) {
      $visuals = ([xml](Get-Content -LiteralPath (Join-Path $package.InstallLocation 'MicrosoftGame.config') -Raw -Encoding UTF8)).Game.ShellVisuals
      $logo = @($visuals.Square480x480Logo, $visuals.Square150x150Logo, $visuals.StoreLogo) | Where-Object { $_ } | Select-Object -First 1
      if ($logo) { $logo = Join-Path $package.InstallLocation $logo }
      [pscustomobject]@{ id = $family; name = $app.Name; app = $app.AppID; dir = $package.InstallLocation; logo = $logo }
    }
  })
}
# What Windows can uninstall, read value by value: some installers write a
# broken one, which would end reading them all at once.
$installed = @('HKLM:\\SOFTWARE\\WOW6432Node', 'HKLM:\\SOFTWARE', 'HKCU:\\SOFTWARE' | ForEach-Object {
  Get-ChildItem ($_ + '\\Microsoft\\Windows\\CurrentVersion\\Uninstall')
} | Where-Object { $_.GetValue('DisplayName') } | ForEach-Object {
  [pscustomobject]@{ name = [string]$_.GetValue('DisplayName'); dir = [string]$_.GetValue('InstallLocation'); icon = [string]$_.GetValue('DisplayIcon'); publisher = [string]$_.GetValue('Publisher'); uninstall = [string]$_.GetValue('UninstallString') }
})
# The programs Windows took for a game when they ran.
$played = @(Get-ChildItem 'HKCU:\\System\\GameConfigStore\\Children' | ForEach-Object { [string]$_.GetValue('MatchedExeFullPath') } | Where-Object { $_ })
[pscustomobject]@{
  steam = (Get-ItemProperty 'HKCU:\\Software\\Valve\\Steam').SteamPath
  gog = $gog
  ubisoft = $ubisoft
  xbox = $xbox
  epic = (Get-ItemProperty 'HKCU:\\Software\\Epic Games\\EpicGamesLauncher').AppDataPath
  installed = $installed
  played = $played
  dolphin = (Get-ItemProperty 'HKCU:\\Software\\Dolphin Emulator').UserConfigPath
  drives = @([IO.DriveInfo]::GetDrives() | Where-Object { $_.IsReady -and ('Fixed', 'Removable') -contains [string]$_.DriveType } | ForEach-Object { $_.Name })
} | ConvertTo-Json -Depth 4 -Compress
`;

function queryWindows() {
  return new Promise((resolve, reject) => {
    execFile('powershell', ['-NoProfile', '-NonInteractive', '-Command', QUERY], {
      windowsHide: true,
      encoding: 'utf8',
      timeout: QUERY_TIMEOUT_MS,
      maxBuffer: 8 * 1024 * 1024,
    }, (error, stdout) => {
      try {
        resolve(JSON.parse(stdout));
      } catch {
        reject(error || new Error('Windows gave no answer about installed games.'));
      }
    });
  });
}

function isFile(file) {
  try {
    return fs.statSync(file).isFile();
  } catch {
    return false;
  }
}

function filesIn(directory) {
  try {
    return fs.readdirSync(directory);
  } catch {
    return [];
  }
}

// ---- Steam ---------------------------------------------------------------

// Valve's text format: quoted keys, each followed by a quoted value or a
// block in braces. Keys are matched in lower case, as Steam itself does.
function parseVdf(text) {
  const root = {};
  const open = [root];
  let key = null;
  for (const [token, quoted] of String(text).matchAll(/"((?:\\.|[^"\\])*)"|[{}]/g)) {
    const current = open[open.length - 1];
    if (token === '{') {
      if (key === null) {
        break;
      }
      current[key] = {};
      open.push(current[key]);
      key = null;
    } else if (token === '}') {
      if (open.length === 1) {
        break;
      }
      open.pop();
      key = null;
    } else {
      const value = quoted.replace(/\\(.)/g, '$1');
      if (key === null) {
        key = value.toLowerCase();
      } else {
        current[key] = value;
        key = null;
      }
    }
  }
  return root;
}

// The portrait picture Steam keeps for its own library. Where it is has
// changed over the years: beside the others with the id in its name, in a
// folder per game, and in a folder per version inside that one.
function steamCover(root, id) {
  const cache = path.join(root, 'appcache', 'librarycache');
  const own = path.join(cache, id);
  const folders = [own, ...filesIn(own).map((entry) => path.join(own, entry))];
  const candidates = [
    ...folders.flatMap((folder) => ['library_600x900.jpg', 'library_capsule.jpg']
      .map((name) => path.join(folder, name))),
    path.join(cache, `${id}_library_600x900.jpg`),
  ];
  return candidates.find(isFile) || null;
}

function steamGames(root) {
  if (!root || !fs.existsSync(root)) {
    return [];
  }
  const libraries = new Map([[path.resolve(root).toLowerCase(), path.resolve(root)]]);
  let folders = {};
  try {
    folders = parseVdf(fs.readFileSync(path.join(root, 'steamapps', 'libraryfolders.vdf'), 'utf8')).libraryfolders || {};
  } catch {
    // Only the main library, then.
  }
  for (const entry of Object.values(folders)) {
    // Older versions of the file map a number straight to the path.
    const folder = typeof entry === 'string' ? entry : entry.path;
    if (folder && path.isAbsolute(folder)) {
      libraries.set(path.resolve(folder).toLowerCase(), path.resolve(folder));
    }
  }

  const games = [];
  for (const library of libraries.values()) {
    const manifests = path.join(library, 'steamapps');
    for (const file of filesIn(manifests).filter((name) => /^appmanifest_\d+\.acf$/i.test(name))) {
      let app;
      try {
        app = parseVdf(fs.readFileSync(path.join(manifests, file), 'utf8')).appstate;
      } catch {
        continue;
      }
      // Bit 4 of the state is "fully installed".
      if (!app || !/^\d+$/.test(app.appid || '') || !(Number(app.stateflags) & 4) || NOT_GAMES.has(app.appid)) {
        continue;
      }
      games.push({
        id: `steam:${app.appid}`,
        source: 'Steam',
        name: app.name,
        detached: `steam://rungameid/${app.appid}`,
        folder: app.installdir ? path.join(manifests, 'common', app.installdir) : null,
        cover: steamCover(root, app.appid),
      });
    }
  }
  return games;
}

// Games added to Steam by hand are games from anywhere.
function steamShortcuts(root) {
  const found = [];
  const users = path.join(root || '', 'userdata');
  for (const user of root ? filesIn(users) : []) {
    let entries = {};
    try {
      entries = parseShortcuts(fs.readFileSync(path.join(users, user, 'config', 'shortcuts.vdf')));
    } catch {
      continue;
    }
    for (const entry of Object.values(entries)) {
      const text = (key) => String(Object.entries(entry).find(([name]) => name.toLowerCase() === key)?.[1].value || '');
      const plain = (key) => text(key).replace(/^"|"$/g, '');
      found.push({ name: text('appname'), target: plain('exe'), cwd: plain('startdir'), args: text('launchoptions').replace(/^%command%\s*/i, ''), sure: true });
    }
  }
  return found.filter(({ args }) => !args.includes('%command%'));
}

// ---- Epic Games ----------------------------------------------------------

// Text of the launcher's, which writes it as UTF-16 when a name needs that.
function readText(file) {
  const data = fs.readFileSync(file);
  return data[0] === 0xff && data[1] === 0xfe ? data.toString('utf16le', 2) : data.toString('utf8').replace(/^\uFEFF/, '');
}

const epicCommand = (...parts) => `com.epicgames.launcher://apps/${parts.filter(Boolean).map(encodeURIComponent).join('%3A')}?action=launch&silent=true`;

function epicManifests(folder) {
  const items = [];
  for (const file of filesIn(folder).filter((name) => /\.item$/i.test(name))) {
    try {
      items.push(JSON.parse(readText(path.join(folder, file))));
    } catch {
      // Damaged, or being written right now.
    }
  }
  return items.filter((item) => item?.AppName);
}

// The launcher that came in October 2026 keeps one list per user, a line for
// every change: the last one about an installation is how it is now.
function epicInstallations(file) {
  const now = new Map();
  let text = '';
  try {
    text = readText(file);
  } catch {
    // The launcher before it.
  }
  for (const line of text.split(/\r?\n/)) {
    try {
      const entry = JSON.parse(line);
      if (entry?.installationId) {
        now.set(entry.installationId, entry);
      }
    } catch {
      // The end of a line that is being written.
    }
  }
  // Add-ons name the installation they belong to.
  return [...now.values()].filter((entry) => entry.complete && !entry.deleted && !entry.parentInstallationId
    && entry.artifactId && !/^UE_\d/.test(entry.artifactId) && entry.dir && fs.existsSync(entry.dir));
}

// The launcher's shortcuts have what its list doesn't: the game's name. They
// say how it starts as well, should the list be somewhere else one day.
function epicShortcuts(files) {
  const found = new Map();
  for (const file of files) {
    let text = '';
    try {
      text = readText(file);
    } catch {
      continue;
    }
    const address = /^URL=com\.epicgames\.launcher:\/\/apps\/([^?\s]+)\?action=launch/im.exec(text)?.[1];
    if (address) {
      const parts = address.split(/%3A|:/i);
      found.set(parts.at(-1), { parts, name: path.basename(file).replace(/\.url$/i, ''), program: /^IconFile=(.+?)\s*$/im.exec(text)?.[1] });
    }
  }
  return found;
}

// The folder of a game of theirs has one of the launcher's own in it.
function epicFolder(program) {
  let folder = path.dirname(program);
  for (let up = 0; up < 6 && path.dirname(folder) !== folder; up += 1) {
    if (fs.existsSync(path.join(folder, '.egstore'))) {
      return folder;
    }
    folder = path.dirname(folder);
  }
  return null;
}

async function epicGames(manifests, lists, links) {
  const items = epicManifests(manifests);
  const shortcuts = epicShortcuts(links);
  const games = [];
  // An update in progress is not in the way: the game is there, and the
  // launcher finishes it first.
  for (const entry of lists.flatMap(epicInstallations)) {
    // The list has no names. The old launcher's may still be there, or there is
    // a shortcut; the folder is called after the game otherwise.
    const folder = path.resolve(entry.dir);
    let name = items.find((item) => item.AppName === entry.artifactId)?.DisplayName || shortcuts.get(entry.artifactId)?.name;
    if (!name) {
      name = programs.tidy(path.basename(folder));
      const about = entry.launchExecutable && !/\s/.test(name) ? programs.called((await programs.describe(path.join(folder, entry.launchExecutable))).product) : '';
      name = /\S\s+\S/.test(about) ? about : name;
    }
    games.push({
      id: `epic:${entry.artifactId}`,
      source: 'Epic Games',
      name,
      cmd: epicCommand(entry.namespace, entry.itemId, entry.artifactId),
      folder,
    });
  }
  for (const item of items) {
    const categories = Array.isArray(item.AppCategories) ? item.AppCategories : [];
    // Add-ons, the Unreal Engine and what is made for it are listed next to
    // the games. An add-on that starts on its own counts as one.
    const addOn = (categories.includes('addons') || (item.MainGameAppName && item.MainGameAppName !== item.AppName)) && !categories.includes('addons/launchable');
    const engine = /^UE_\d/.test(item.AppName) || categories.some((category) => /^(engines|plugins|editors)\b/.test(category))
      || (Array.isArray(item.CompatibleApps) && item.CompatibleApps.some((app) => /^UE_/.test(app)));
    // A manifest can stay behind when its game has gone.
    if (addOn || engine || item.bIsIncompleteInstall || (item.InstallLocation && !fs.existsSync(item.InstallLocation))) {
      continue;
    }
    games.push({
      id: `epic:${item.AppName}`,
      source: 'Epic Games',
      name: item.DisplayName || (item.InstallLocation && programs.tidy(path.basename(item.InstallLocation))),
      cmd: epicCommand(item.CatalogNamespace, item.CatalogItemId, item.AppName),
      folder: item.InstallLocation,
    });
  }
  // A shortcut can stay behind as well, so its game has to be there.
  for (const [id, { parts, name, program }] of shortcuts) {
    const folder = program && isFile(program) ? epicFolder(program) : null;
    if (folder) {
      games.push({ id: `epic:${id}`, source: 'Epic Games', name, cmd: epicCommand(...parts), folder });
    }
  }
  return games;
}

// ---- what Windows answered -----------------------------------------------

function gogGames(entries) {
  return entries
    // An entry that depends on another one is an add-on.
    .filter((entry) => entry.exe && !entry.dependsOn && isFile(entry.exe))
    .map((entry) => ({
      id: `gog:${entry.id}`,
      source: 'GOG',
      name: entry.name,
      cmd: `"${entry.exe}"${entry.params ? ` ${entry.params}` : ''}`,
      dir: entry.dir || path.dirname(entry.exe),
    }));
}

function ubisoftGames(entries) {
  return entries
    .filter((entry) => /^\d+$/.test(entry.id) && entry.dir && fs.existsSync(entry.dir))
    .map((entry) => ({
      id: `ubisoft:${entry.id}`,
      source: 'Ubisoft',
      name: entry.name || path.basename(entry.dir),
      detached: `uplay://launch/${entry.id}/0`,
      folder: entry.dir,
    }));
}

function xboxGames(entries) {
  return entries
    .filter((entry) => entry.app)
    .map((entry) => ({
      id: `xbox:${entry.id}`,
      source: 'Xbox',
      // Windows brings some of the older ones along, like Solitaire.
      maybe: Boolean(entry.old),
      name: entry.name,
      detached: `explorer.exe shell:AppsFolder\\${entry.app}`,
      folder: entry.dir,
      cover: entry.logo && isFile(entry.logo) ? entry.logo : null,
    }));
}

// Two launchers put how to start a game into how to remove it.
function riotGames(entries) {
  return entries.flatMap((entry) => {
    const [, client, product, line] = /^"?(.+?RiotClientServices\.exe)"?.*--uninstall-product=(\S+).*--uninstall-patchline=(\S+)/i.exec(entry.uninstall) || [];
    return client && !/^riot_client$/i.test(product) ? [{
      id: `riot:${product}`,
      source: 'Riot Games',
      name: programs.tidy(entry.name),
      detached: `"${client}" --launch-product=${product} --launch-patchline=${line}`,
      folder: entry.dir,
    }] : [];
  });
}

function rockstarGames(entries) {
  return entries.flatMap((entry) => {
    const [, client, title] = /^"?(.+?\\Launcher\.exe)"?.*-uninstall=(\w+)/i.exec(entry.uninstall) || [];
    return client && entry.dir && fs.existsSync(entry.dir) ? [{
      id: `rockstar:${title}`,
      source: 'Rockstar Games',
      name: programs.tidy(entry.name),
      detached: `"${client}" -launchTitleInFolder "${path.resolve(entry.dir)}"`,
      folder: path.resolve(entry.dir),
    }] : [];
  });
}

// Other launchers only have to be named: their games start like any program,
// and bring the launcher up themselves.
function shopOf({ publisher = '', uninstall = '' }) {
  if (/Battle\.net.*--uid=(?!battle\.net\b)/i.test(uninstall)) {
    return 'Battle.net';
  }
  return /^Electronic Arts/i.test(publisher) && /EAInstaller|__Installer/i.test(uninstall) ? 'EA' : undefined;
}

// ---- games without a launcher ----------------------------------------------

const PC = 'This PC';
const mark = (text) => crypto.createHash('sha256').update(text.toLowerCase()).digest('hex').slice(0, 12);

// Shortcuts lie in folders of their own in the Start menu, on the desktop
// mostly not.
async function linksIn(folders) {
  const found = [];
  const look = async (folder, depth) => {
    let entries = [];
    try {
      entries = await fs.promises.readdir(folder, { withFileTypes: true });
    } catch {
      return;
    }
    for (const entry of entries) {
      const file = path.join(folder, entry.name);
      if (entry.isDirectory() && depth) {
        await look(file, depth - 1);
      } else if (/\.(lnk|url)$/i.test(entry.name)) {
        found.push(file);
      }
    }
  };
  for (const folder of folders.filter(Boolean)) {
    await look(folder, 3);
  }
  return found;
}

function shortcutsTo(files, readLink) {
  return files.filter((file) => /\.lnk$/i.test(file)).flatMap((file) => {
    try {
      const { target, args, cwd } = readLink(file);
      const name = path.basename(file).slice(0, -4).replace(/ - (shortcut|verkn\u00fcpfung|raccourci|acceso directo|collegamento)$/i, '');
      return [{ name, target, args, cwd, link: file }];
    } catch {
      // One that leads nowhere.
      return [];
    }
  });
}

// How to start a program: straight, where that works. One that asks for
// administrator rights has to go through Windows' question, which a Deck shows
// and can answer. One in a folder named after its version is somewhere else
// after an update, and only its shortcut follows it.
function startOf({ exe, args, cwd, link, admin }) {
  const dir = cwd && path.isAbsolute(cwd) && fs.existsSync(cwd) ? cwd : path.dirname(exe);
  const command = `"${exe}"${args ? ` ${args}` : ''}`;
  if (link && /[\\/](app-\d[\w.]*|version-[0-9a-f]+)[\\/]/i.test(exe)) {
    return { detached: `explorer.exe "${link}"` };
  }
  return admin ? { detached: `cmd.exe /c start "" /d "${dir.replace(/\\$/, '')}" ${command}` } : { cmd: command, dir };
}

const looseGame = (game) => {
  const start = startOf(game);
  return {
    id: `pc:${mark(start.cmd || start.detached)}`,
    source: game.source || PC,
    name: game.name,
    ...start,
    folder: game.home,
    place: game.home || game.exe,
    maybe: !game.sure,
  };
};

const emulatedGame = ({ emulator, program, file, name, args }) => ({
  id: `rom:${mark(file)}`,
  source: emulator,
  name,
  cmd: `"${program}" ${args}`,
  dir: path.dirname(program),
  place: file,
  emulated: true,
});

// ---- the scan ------------------------------------------------------------

const list = (value) => (Array.isArray(value) ? value.filter(Boolean) : value ? [value] : []);

// Where Windows and its programs keep things.
function usualPlaces() {
  const home = os.homedir();
  const local = process.env.LOCALAPPDATA || path.join(home, 'AppData', 'Local');
  const roaming = process.env.APPDATA || path.join(home, 'AppData', 'Roaming');
  return {
    windows: process.env.SystemRoot,
    users: [path.dirname(home), process.env.PUBLIC],
    home: [home],
    local,
    roaming,
    data: [local, roaming],
    programs: [process.env.ProgramFiles, process.env['ProgramFiles(x86)'], path.join(local, 'Programs')].filter(Boolean),
    games: [path.join(home, 'Epic Games'), path.join(roaming, 'itch', 'apps')],
    desktop: [app.getPath('desktop'), path.join(process.env.PUBLIC || home, 'Desktop')],
    menu: [roaming, process.env.ProgramData || roaming].map((folder) => path.join(folder, 'Microsoft', 'Windows', 'Start Menu', 'Programs')),
    documents: app.getPath('documents'),
    downloads: app.getPath('downloads'),
  };
}

// Everything found, by name, the sources that could not be read, and whether
// time ran out before every folder was looked at.
async function scan({
  query = queryWindows,
  steamRoot = path.join(process.env['ProgramFiles(x86)'] || 'C:\\Program Files (x86)', 'Steam'),
  epicManifests: manifests = path.join(process.env.ProgramData || 'C:\\ProgramData', 'Epic', 'EpicGamesLauncher', 'Data', 'Manifests'),
  epicList = path.join(process.env.LOCALAPPDATA || '', 'com.epicgames.eglv2'),
  readLink = (file) => shell.readShortcutLink(file),
  places,
  drives,
  mine = [],
  own = [],
  seconds = 25,
} = {}) {
  const failed = [];
  let answer = {};
  try {
    answer = await query();
  } catch (error) {
    failed.push({ source: 'the registry', message: error.message });
  }
  const installed = list(answer.installed);
  const steam = answer.steam || steamRoot;
  const where = { ...(places || usualPlaces()), dolphin: answer.dolphin };
  const links = await linksIn([...list(where.menu), ...list(where.desktop)]);
  const found = new Map();
  const read = async (source, work) => {
    try {
      for (const game of await work()) {
        const name = String(game.name || '').replace(/\s+/g, ' ').trim();
        if (name && !found.has(game.id)) {
          found.set(game.id, { ...game, name });
        }
      }
    } catch (error) {
      failed.push({ source, message: error.message });
    }
  };
  await read('Steam', () => steamGames(steam));
  await read('Epic Games', () => epicGames(manifests, [...new Set([answer.epic, epicList].filter(Boolean).map((folder) => path.join(folder, 'installations.jsonl')))],
    links.filter((file) => /\.url$/i.test(file))));
  await read('GOG', () => gogGames(list(answer.gog)));
  await read('Ubisoft', () => ubisoftGames(list(answer.ubisoft)));
  await read('Xbox', () => xboxGames(list(answer.xbox)));
  await read('Riot Games', () => riotGames(installed));
  await read('Rockstar Games', () => rockstarGames(installed));

  const taken = [...found.values()].map((game) => game.folder || game.dir).filter((folder) => folder && path.isAbsolute(folder));
  let rest = { games: [], emulators: [], romFolders: [], stopped: false };
  await read('folders and shortcuts', async () => {
    const shortcuts = [...steamShortcuts(steam), ...shortcutsTo(links, readLink)];
    rest = await programs.find({
      shortcuts,
      installed: installed.map((entry) => ({ ...entry, source: shopOf(entry), sure: Boolean(shopOf(entry)) })),
      played: list(answer.played),
      places: where,
      drives: drives || (list(answer.drives).length ? list(answer.drives) : [`${process.env.SystemDrive || 'C:'}\\`]),
      mine,
      taken: [...new Set(taken)],
      own,
      emulator: emulators.isEmulator,
      until: Date.now() + seconds * 1000,
    });
    return rest.games.map(looseGame);
  });
  await read('emulators', async () => {
    // Steam has emulators too.
    const fromSteam = taken.flatMap((folder) => filesIn(folder).filter(emulators.isEmulator).map((name) => path.join(folder, name)));
    const games = await emulators.find({ programs: [...rest.emulators, ...fromSteam], places: where, romFolders: [...rest.romFolders, ...mine] });
    return games.map(emulatedGame);
  });
  return {
    found: [...found.values()].sort((a, b) => a.name.localeCompare(b.name)),
    failed,
    stopped: rest.stopped,
  };
}

// A program the user picked: a game because they say so.
async function fromFile(file, readLink = (link) => shell.readShortcutLink(link)) {
  const name = path.basename(file).replace(/\.[^.]+$/, '');
  if (/\.url$/i.test(file)) {
    const url = /^URL=(.+)$/im.exec(readText(file))?.[1].trim();
    if (!url || /^(https?|file):/i.test(url) || !/^[a-z][\w+.-]+:/i.test(url) || url.includes('"')) {
      throw new Error('That shortcut opens a web page, not a game.');
    }
    return { id: `pc:${mark(url)}`, source: PC, name, detached: url };
  }
  if (/\.(bat|cmd)$/i.test(file)) {
    return { id: `pc:${mark(file)}`, source: PC, name: programs.tidy(name), cmd: `cmd.exe /c ""${file}""`, dir: path.dirname(file) };
  }
  let start = { exe: file };
  if (/\.lnk$/i.test(file)) {
    const { target, args, cwd } = readLink(file);
    start = { exe: target, args, cwd, link: file };
  }
  if (!/\.exe$/i.test(start.exe) || !isFile(start.exe)) {
    throw new Error('That is not a program Windows can start.');
  }
  const { games } = await programs.find({ picked: { ...start, name: start.link ? name : '' }, places: usualPlaces() });
  return looseGame(games[0]);
}

// What a game's name can end in when two launchers have it.
const SOURCES = ['Steam', 'Epic Games', 'GOG', 'Ubisoft', 'Xbox', 'Riot Games', 'Rockstar Games', 'Battle.net', 'EA', 'Amazon Games', 'itch.io', PC, ...emulators.NAMES];

module.exports = { QUERY, SOURCES, queryWindows, parseVdf, scan, fromFile };
