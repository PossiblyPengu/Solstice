'use strict';

// A real search on a real Windows, under Electron, with nothing played: the
// registry, the shortcuts and the folders of the build machine. A few games are
// put where games are and have to be found; the machine's own programs, and it
// has a lot of them, must not be taken for games. Prints everything it finds.
// It writes shortcuts, folders and registry entries, so only for build machines:
//   CI=1 npm run test:real-scan
const assert = require('node:assert');
const { execFileSync } = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');
const { app, shell } = require('electron');

const games = require('../src/main/games');

const write = (file, data = '') => {
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, data);
  return file;
};
// Any program will do to stand in for a game: this one is no game to anyone.
const program = (file) => {
  write(file);
  fs.copyFileSync(path.join(process.env.windir, 'System32', 'where.exe'), file);
  return file;
};
const registry = (key, values) => Object.entries(values).forEach(([name, value]) => {
  execFileSync('reg.exe', ['add', key, '/v', name, '/d', value, '/f'], { stdio: 'ignore' });
});

async function run() {
  const drive = fs.existsSync('D:\\') ? 'D:\\' : 'C:\\';
  const home = app.getPath('home');

  // In a folder for games, and one far from any.
  const unity = program(path.join(drive, 'Games', 'Paper Lantern', 'paper.exe'));
  write(path.join(path.dirname(unity), 'UnityPlayer.dll'));
  write(path.join(path.dirname(unity), 'paper_Data', 'app.info'), 'Someone\nPaper Lantern');
  const unreal = program(path.join(drive, 'x', 'y', 'NightFerry', 'NightFerry.exe'));
  write(path.join(path.dirname(unreal), 'Engine', 'Binaries', 'ThirdParty', 'x.dll'));
  program(path.join(path.dirname(unreal), 'NightFerry', 'Binaries', 'Win64', 'NightFerry-Win64-Shipping.exe'));

  // A shortcut on the desktop and one in the Start menu.
  const linked = program(path.join(home, 'Kept Here', 'tide.exe'));
  write(path.join(path.dirname(linked), 'steam_api64.dll'));
  assert.ok(shell.writeShortcutLink(path.join(app.getPath('desktop'), 'Käfer & Tide.lnk'), { target: linked, args: '-window 1', cwd: path.dirname(linked) }));
  const menu = path.join(app.getPath('appData'), 'Microsoft', 'Windows', 'Start Menu', 'Programs', 'Mill Race');
  fs.mkdirSync(menu, { recursive: true });
  const mill = program(path.join(process.env.ProgramFiles, 'Mill Race', 'mill.exe'));
  write(path.join(path.dirname(mill), 'data.pck'));
  assert.ok(shell.writeShortcutLink(path.join(menu, 'Mill Race.lnk'), { target: mill }));

  // What Windows has seen running as a game, and an installed one.
  const seen = program(path.join(drive, 'odd', 'seen', 'quarry.exe'));
  registry('HKCU\\System\\GameConfigStore\\Children\\solstice-test', { MatchedExeFullPath: seen });
  const installed = path.join(drive, 'Riot Games', 'League of Legends');
  fs.mkdirSync(installed, { recursive: true });
  registry('HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Riot Game league_of_legends.live', {
    DisplayName: 'League of Legends', Publisher: 'Riot Games, Inc', InstallLocation: installed,
    UninstallString: `"${drive}Riot Games\\Riot Client\\RiotClientServices.exe" --uninstall-product=league_of_legends --uninstall-patchline=live`,
  });

  // Epic Games, the way its launcher keeps its list since version 2.
  const epic = program(path.join(home, 'Epic Games', 'SaltAndStone', 'Salt.exe'));
  write(path.join(process.env.LOCALAPPDATA, 'com.epicgames.eglv2', 'installations.jsonl'), [
    { version: 1, writtenAt: '2026-11-14T16:20:00Z', entries: 1 },
    { installationId: 'A', complete: true, dir: path.dirname(epic), platform: 'Windows', namespace: 'ns', itemId: 'item', artifactId: 'Wren', version: '1', launchExecutable: 'Salt.exe' },
  ].map((line) => JSON.stringify(line)).join('\n'));

  const began = Date.now();
  const { found, failed, stopped } = await games.scan();
  const took = Date.now() - began;

  const kind = (game) => (game.emulated ? 'emulated' : game.maybe ? 'maybe' : 'game');
  for (const game of [...found].sort((a, b) => kind(a).localeCompare(kind(b)))) {
    console.log(`${kind(game).padEnd(9)} ${game.name} (${game.source}): ${game.cmd || game.detached}`);
  }
  console.log(`${found.length} found in ${took} ms${stopped ? ', stopped by the time' : ''}, not read: ${JSON.stringify(failed)}`);

  assert.deepStrictEqual(failed, []);
  assert.ok(took < 60000);
  const start = (name) => {
    const game = found.find((one) => one.name === name);
    assert.ok(game, `${name} was not found`);
    assert.ok(!game.maybe, `${name} is not sure to be a game`);
    return game.cmd || game.detached;
  };
  const epicStart = 'com.epicgames.launcher://apps/ns%3Aitem%3AWren?action=launch&silent=true';
  assert.strictEqual(start('Paper Lantern'), `"${unity}"`);
  assert.strictEqual(start('Night Ferry'), `"${unreal}"`);
  assert.strictEqual(start('Käfer & Tide'), `"${linked}" -window 1`);
  assert.strictEqual(start('Mill Race'), `"${mill}"`);
  assert.strictEqual(start('League of Legends'), `"${drive}Riot Games\\Riot Client\\RiotClientServices.exe" --launch-product=league_of_legends --launch-patchline=live`);
  assert.strictEqual(start('Salt And Stone'), epicStart);
  const quarry = found.find((game) => (game.cmd || '').includes(seen));
  assert.ok(quarry && !quarry.maybe, 'what Windows has seen running was not found');

  // Nothing else on a build machine is a game.
  const ours = [unity, unreal, linked, mill, seen, 'league_of_legends', epicStart];
  const others = found.filter((game) => !ours.some((part) => (game.cmd || game.detached).includes(part)));
  assert.deepStrictEqual(others.filter((game) => !game.maybe).map(({ name }) => name), []);
}

if (process.platform !== 'win32' || !process.env.CI) {
  console.error('This writes to the registry and the drives, so it only runs on a Windows build machine.');
  process.exit(1);
}
app.whenReady().then(run).then(() => {
  console.log('real scan passed');
  app.exit(0);
}, (error) => {
  console.error(error);
  app.exit(1);
});
