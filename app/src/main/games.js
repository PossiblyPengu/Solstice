'use strict';

// The games installed on this PC, read from the launchers that installed them,
// so they can be offered to a Deck without typing a command for each one.
//
//   Steam       its library folders' app manifests
//   Epic Games  the launcher's manifests, one JSON file per game
//   GOG         the registry keys its installers write
//   Ubisoft     the registry keys of Ubisoft Connect
//   Xbox        installed packages that carry a game's configuration
//
// Every launcher is read on its own: one that is not installed, or that keeps
// something unexpected, does not stop the others. Nothing is started or
// changed here; a scan only reads.

const fs = require('node:fs');
const path = require('node:path');
const { execFile } = require('node:child_process');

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
$xbox = @()
$packages = @(Get-AppxPackage | Where-Object { $_.InstallLocation -and (Test-Path -LiteralPath (Join-Path $_.InstallLocation 'MicrosoftGame.config')) })
if ($packages.Count) {
  $start = @(Get-StartApps)
  $xbox = @($packages | ForEach-Object {
    $family = $_.PackageFamilyName
    $app = $start | Where-Object { $_.AppID -like ($family + '!*') } | Select-Object -First 1
    if ($app) {
      $visuals = ([xml](Get-Content -LiteralPath (Join-Path $_.InstallLocation 'MicrosoftGame.config') -Raw -Encoding UTF8)).Game.ShellVisuals
      $logo = @($visuals.Square480x480Logo, $visuals.Square150x150Logo, $visuals.StoreLogo) | Where-Object { $_ } | Select-Object -First 1
      if ($logo) { $logo = Join-Path $_.InstallLocation $logo }
      [pscustomobject]@{ id = $family; name = $app.Name; app = $app.AppID; dir = $_.InstallLocation; logo = $logo }
    }
  })
}
[pscustomobject]@{
  steam = (Get-ItemProperty 'HKCU:\\Software\\Valve\\Steam').SteamPath
  gog = $gog
  ubisoft = $ubisoft
  xbox = $xbox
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

// ---- Epic Games ----------------------------------------------------------

function epicGames(manifests) {
  const games = [];
  for (const file of filesIn(manifests).filter((name) => /\.item$/i.test(name))) {
    let item;
    try {
      item = JSON.parse(fs.readFileSync(path.join(manifests, file), 'utf8'));
    } catch {
      continue;
    }
    const categories = Array.isArray(item.AppCategories) ? item.AppCategories : [];
    // Add-ons and the Unreal Engine are listed next to the games.
    const addOn = item.MainGameAppName && item.MainGameAppName !== item.AppName;
    if (!item.AppName || !categories.includes('games') || addOn || item.bIsIncompleteInstall) {
      continue;
    }
    const target = [item.CatalogNamespace, item.CatalogItemId, item.AppName].filter(Boolean)
      .map(encodeURIComponent).join('%3A');
    games.push({
      id: `epic:${item.AppName}`,
      source: 'Epic Games',
      name: item.DisplayName,
      cmd: `com.epicgames.launcher://apps/${target}?action=launch&silent=true`,
      folder: item.InstallLocation,
    });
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
      name: entry.name,
      detached: `explorer.exe shell:AppsFolder\\${entry.app}`,
      folder: entry.dir,
      cover: entry.logo && isFile(entry.logo) ? entry.logo : null,
    }));
}

// ---- the scan ------------------------------------------------------------

// Everything found, by name, and the launchers that could not be read.
async function scan({
  query = queryWindows,
  steamRoot = path.join(process.env['ProgramFiles(x86)'] || 'C:\\Program Files (x86)', 'Steam'),
  epicManifests = path.join(process.env.ProgramData || 'C:\\ProgramData', 'Epic', 'EpicGamesLauncher', 'Data', 'Manifests'),
} = {}) {
  const failed = [];
  let answer = {};
  try {
    answer = await query();
  } catch (error) {
    failed.push({ source: 'GOG, Ubisoft and Xbox', message: error.message });
  }
  const list = (value) => (Array.isArray(value) ? value.filter(Boolean) : value ? [value] : []);
  const sources = {
    Steam: () => steamGames(answer.steam || steamRoot),
    'Epic Games': () => epicGames(epicManifests),
    GOG: () => gogGames(list(answer.gog)),
    Ubisoft: () => ubisoftGames(list(answer.ubisoft)),
    Xbox: () => xboxGames(list(answer.xbox)),
  };
  const found = new Map();
  for (const [source, read] of Object.entries(sources)) {
    try {
      for (const game of read()) {
        const name = String(game.name || '').replace(/\s+/g, ' ').trim();
        if (name && !found.has(game.id)) {
          found.set(game.id, { ...game, name });
        }
      }
    } catch (error) {
      failed.push({ source, message: error.message });
    }
  }
  return {
    found: [...found.values()].sort((a, b) => a.name.localeCompare(b.name)),
    failed,
  };
}

module.exports = { QUERY, queryWindows, parseVdf, scan };
