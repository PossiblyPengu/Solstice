'use strict';

// Tests for finding the games on a PC and putting them on offer: what each
// launcher keeps, what of it is a game, and what is written into the engine's
// app list. The launchers' files are fixtures; on Windows the real question to
// the system is asked as well.
//   node app/test/games.test.js
const assert = require('node:assert');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');
const { fileURLToPath } = require('node:url');

const Module = require('node:module');
const stubPath = require.resolve('./electron-stub.js');
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request, ...rest) {
  return request === 'electron' ? stubPath : resolve.call(this, request, ...rest);
};
// Stands in for Electron's picture reader: a file that says "bad" is no picture.
require('./electron-stub.js').nativeImage = {
  createFromBuffer: (data) => {
    const text = data.toString('utf8');
    return {
      isEmpty: () => text === 'bad',
      getSize: () => ({ width: 600, height: text === 'huge' ? 9000 : 900 }),
      resize: ({ height }) => ({ toPNG: () => Buffer.from(`png of ${text} at ${height}`) }),
      toPNG: () => Buffer.from(`png of ${text}`),
    };
  },
};
// And for the database of covers, once the PC is online: one game, and one that
// Steam has a picture for.
let online = false;
globalThis.fetch = async (url) => {
  if (!online) {
    throw new TypeError('fetch failed');
  }
  const answers = {
    '/buckets/ox.json': '{"7":{"name":"Oxenfree"},"8":{"name":"Oxenfree II"}}',
    '/games/7.json': '{"cover":{"url":"//images.igdb.com/igdb/image/upload/t_thumb/ox1.jpg"},"release_dates":[{"y":2016}]}',
    '/games/8.json': '{"cover":{"url":"//images.igdb.com/igdb/image/upload/t_thumb/ox2.jpg"}}',
    '/apps/413150/library_600x900.jpg': 'stardew from steam',
    '/t_cover_big_2x/ox1.png': 'oxenfree',
    '/t_cover_big_2x/ox2.png': 'oxenfree two',
  };
  const found = Object.keys(answers).find((end) => url.endsWith(end));
  return found ? new Response(answers[found]) : new Response('', { status: 404 });
};

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'solstice-games-'));
require('./electron-stub.js').app.getPath = (name) => path.join(root, 'User data', name);
process.env.LOCALAPPDATA = root;
process.env.ProgramFiles = path.join(root, 'Program Files');
const host = require('../src/main/host');
const fakeEngine = require('./fake-engine').attach(host.paths());
const { parseVdf, queryWindows } = require('../src/main/games');

const write = (file, text) => {
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, text, 'utf8');
  return file;
};

// ---- Valve's text format ----

assert.deepStrictEqual(
  parseVdf('"AppState"\n{\n\t"appid"\t\t"10"\n\t"name"\t"The \\"Best\\" {Game}"\n\t"UserConfig" { "language" "english" }\n}'),
  { appstate: { appid: '10', name: 'The "Best" {Game}', userconfig: { language: 'english' } } },
);
assert.deepStrictEqual(parseVdf('"path" "D:\\\\Games"'), { path: 'D:\\Games' });
assert.deepStrictEqual(parseVdf('} { nonsense'), {});
assert.deepStrictEqual(parseVdf(''), {});

// ---- a PC with every launcher ----

const steam = path.join(root, 'Steam');
const second = path.join(root, 'SecondDrive');
const folderOf = (library, name) => path.join(library, 'steamapps', 'common', name);
const manifest = (library, id, name, flags = 4) => write(
  path.join(library, 'steamapps', `appmanifest_${id}.acf`),
  `"AppState"\n{\n"appid" "${id}"\n"name" "${name}"\n"StateFlags" "${flags}"\n"installdir" "${name}"\n}`,
);
write(
  path.join(steam, 'steamapps', 'libraryfolders.vdf'),
  `"libraryfolders"\n{\n"0" { "path" "${steam.replace(/\\/g, '\\\\')}" }\n"1" { "path" "${second.replace(/\\/g, '\\\\')}" }\n"2" { "path" "${path.join(root, 'unplugged').replace(/\\/g, '\\\\')}" }\n}`,
);
manifest(steam, 1145360, 'Hades');
manifest(steam, 228980, 'Steamworks Common Redistributables');
manifest(steam, 620, 'Portal 2', 1026); // still downloading
manifest(second, 367520, 'Hollow Knight', 6); // installed, with an update waiting
manifest(second, 413150, 'Stardew Valley');
write(path.join(steam, 'steamapps', 'appmanifest_99.acf'), 'damaged');
const cache = path.join(steam, 'appcache', 'librarycache');
write(path.join(cache, '1145360', 'library_600x900.jpg'), 'hades');
write(path.join(cache, '367520', 'a1b2c3', 'library_capsule.jpg'), 'knight');
write(path.join(cache, '413150_library_600x900.jpg'), 'bad');

const epic = path.join(root, 'Manifests');
const item = (name, values) => write(path.join(epic, `${name}.item`), JSON.stringify({
  AppName: name, DisplayName: name, CatalogNamespace: 'ns', CatalogItemId: 'item', AppCategories: ['public', 'games', 'applications'], ...values,
}));
item('Oxenfree', { MainGameAppName: 'Oxenfree' });
item('Hades2', { DisplayName: 'Hades' });
item('AddOn', { MainGameAppName: 'Oxenfree' });
item('UE_5.4', { AppCategories: ['engines'] });
item('Half', { bIsIncompleteInstall: true });
write(path.join(epic, 'broken.item'), '{');

const witcher = write(path.join(root, 'GOG', 'Witcher $3', 'witcher3.exe'), '');
const query = async () => ({
  steam,
  gog: [
    { id: '1', name: 'The Witcher 3', exe: witcher, dir: path.dirname(witcher), params: '-skip', dependsOn: '' },
    { id: '2', name: 'Blood and Wine', exe: witcher, dependsOn: '1' },
    { id: '3', name: 'Uninstalled', exe: path.join(root, 'gone.exe'), dependsOn: '' },
  ],
  // One entry on its own is not a list when Windows PowerShell writes it.
  ubisoft: { id: '720', name: null, dir: path.dirname(witcher) },
  xbox: [{ id: 'Studio.Game_abc', name: 'Forza', app: 'Studio.Game_abc!App', logo: path.join(root, 'none.png') }],
});

(async () => {
  const nowhere = { places: {}, drives: [] };
  const options = { query, epicManifests: epic, epicList: path.join(root, 'nowhere'), ...nowhere };
  let scan = await host.scanGames(options);
  assert.deepStrictEqual(scan.failed, []);
  assert.deepStrictEqual(scan.found.map(({ id, name, source, added }) => [id, name, source, added]), [
    ['xbox:Studio.Game_abc', 'Forza', 'Xbox', false],
    ['steam:1145360', 'Hades', 'Steam', false],
    ['epic:Hades2', 'Hades', 'Epic Games', false],
    ['steam:367520', 'Hollow Knight', 'Steam', false],
    ['epic:Oxenfree', 'Oxenfree', 'Epic Games', false],
    ['steam:413150', 'Stardew Valley', 'Steam', false],
    ['gog:1', 'The Witcher 3', 'GOG', false],
    ['ubisoft:720', 'Witcher $3', 'Ubisoft', false],
  ]);
  const art = (id) => scan.found.find((game) => game.id === id).art;
  assert.match(art('steam:1145360'), /^file:.*\/1145360\/library_600x900\.jpg$/);
  assert.match(art('steam:367520'), /\/a1b2c3\/library_capsule\.jpg$/);
  assert.strictEqual(art('xbox:Studio.Game_abc'), null);
  // The window is told what a game is, never how it is started.
  assert.ok(scan.found.every((game) => !('cmd' in game) && !('detached' in game) && !('folder' in game)));

  // ---- onto the engine's list ----

  const { apps } = host.paths();
  write(apps, JSON.stringify({ env: {}, apps: [{ name: 'Desktop', 'image-path': 'desktop.png' }] }));
  // On a PC a game's folder is a Windows path; the fixtures' are only that there.
  const closes = (folder) => (process.platform === 'win32' ? {
    'prep-cmd': [{
      do: '',
      undo: `powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "${path.join(host.paths().config, 'close-game.ps1')}" "${folder}"`,
      elevated: false,
    }],
  } : {});
  assert.deepStrictEqual(await host.addGames(['steam:1145360', 'nothing:1']), { ok: true, added: 1 });
  let list = JSON.parse(fs.readFileSync(apps, 'utf8'));
  const cover = list.apps[1]['image-path'];
  assert.strictEqual(path.dirname(cover), host.paths().covers);
  assert.match(path.basename(cover), /^steam-1145360-[0-9a-f]{8}\.png$/);
  assert.deepStrictEqual(list, {
    env: {},
    apps: [
      { name: 'Desktop', 'image-path': 'desktop.png' },
      { name: 'Hades', detached: ['steam://rungameid/1145360'], 'image-path': cover, ...closes(folderOf(steam, 'Hades')), 'solstice-id': 'steam:1145360' },
    ],
  });
  assert.strictEqual(fs.readFileSync(cover, 'utf8'), 'png of hades');
  assert.strictEqual(fileURLToPath(host.offers()[1].art), cover);

  // What the user set up by hand is kept, and counts as being on offer.
  list.env.PATH = '$(PATH);C:\\Tools';
  list.apps.push({ name: 'My Knight', cmd: 'steam://rungameid/367520', 'prep-cmd': [{ do: 'a', undo: 'b' }] });
  fs.writeFileSync(apps, JSON.stringify(list), 'utf8');
  scan = await host.scanGames(options);
  assert.deepStrictEqual(scan.found.filter((game) => game.added).map((game) => game.id), ['steam:1145360', 'steam:367520']);

  // Everything: nothing twice, no two of one name, a $ kept a plain $, and a
  // picture that cannot be read left out.
  assert.deepStrictEqual(await host.addGames(scan.found.map((game) => game.id)), { ok: true, added: 6 });
  const before = list;
  list = JSON.parse(fs.readFileSync(apps, 'utf8'));
  assert.deepStrictEqual(list.env, before.env);
  for (const app of before.apps) {
    assert.deepStrictEqual(list.apps.find(({ name }) => name === app.name), app);
  }
  assert.strictEqual(list.apps.length, 9);
  const entry = (id) => list.apps.find((app) => app['solstice-id'] === id);
  assert.strictEqual(entry('epic:Hades2').name, 'Hades (Epic Games)');
  assert.strictEqual(entry('epic:Hades2').cmd, 'com.epicgames.launcher://apps/ns%3Aitem%3AHades2?action=launch&silent=true');
  assert.deepStrictEqual(entry('steam:413150'), { name: 'Stardew Valley', detached: ['steam://rungameid/413150'], ...closes(folderOf(second, 'Stardew Valley')), 'solstice-id': 'steam:413150' });
  assert.strictEqual(entry('gog:1').cmd, `"${witcher.replace('$', '$$$$')}" -skip`);
  assert.strictEqual(entry('gog:1')['working-dir'], path.dirname(witcher).replace('$', '$$$$'));
  assert.deepStrictEqual(entry('ubisoft:720').detached, ['uplay://launch/720/0']);
  assert.strictEqual(entry('ubisoft:720').name, 'Witcher $$3');
  assert.strictEqual(host.offers().find((game) => game.id === 'ubisoft:720').name, 'Witcher $3');
  assert.deepStrictEqual(entry('xbox:Studio.Game_abc').detached, ['explorer.exe shell:AppsFolder\\Studio.Game_abc!App']);
  assert.deepStrictEqual(await host.addGames(scan.found.map((game) => game.id)), { ok: true, added: 0 });

  // Only what Solstice added can be taken off again.
  assert.strictEqual((await host.removeGame('gog:1')).ok, true);
  assert.strictEqual((await host.removeGame(undefined)).ok, false);
  assert.deepStrictEqual(host.offers().map((game) => game.name), [
    'Desktop', 'Forza', 'Hades', 'Hades (Epic Games)', 'My Knight', 'Oxenfree', 'Stardew Valley', 'Witcher $3',
  ]);

  // ---- their covers ----

  const all = () => JSON.parse(fs.readFileSync(apps, 'utf8')).apps;
  const shown = (name) => {
    const file = all().find((app) => app.name === name)['image-path'];
    return file && fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : null;
  };
  const without = all();
  assert.deepStrictEqual(await host.findMissingCovers(), { ok: true, found: 1, left: 6 }, 'offline there is only what Steam keeps here');
  assert.match(shown('My Knight'), /^png of /, 'also for a game added by hand');
  assert.strictEqual((await host.searchCovers({ name: 'Oxenfree' })).ok, false);

  online = true;
  assert.deepStrictEqual(await host.findMissingCovers(), { ok: true, found: 2, left: 4 });
  assert.strictEqual(shown('Stardew Valley'), 'png of stardew from steam');
  assert.strictEqual(shown('Oxenfree'), 'png of oxenfree');
  assert.strictEqual(shown('Hades'), 'png of hades', 'one that is there stays');
  for (const app of all()) {
    const { 'image-path': _picture, ...rest } = app;
    const { 'image-path': _before, ...then } = without.find(({ name }) => name === app.name);
    assert.deepStrictEqual(rest, then, 'nothing else about a game changes');
  }

  const game = { name: 'Oxenfree', index: 99 };
  const search = await host.searchCovers(game);
  assert.deepStrictEqual(search.covers.map(({ key, name, year }) => [key, name, year]), [['igdb-7', 'Oxenfree', 2016], ['igdb-8', 'Oxenfree II', null]]);
  assert.ok(search.covers.every((found) => !('url' in found)));
  assert.strictEqual((await host.useCover(game, 'igdb-1')).ok, false, 'only what the search found');
  const first = all().find((app) => app.name === 'Oxenfree')['image-path'];
  assert.deepStrictEqual(await host.useCover(game, 'igdb-8'), { ok: true });
  assert.strictEqual(shown('Oxenfree'), 'png of oxenfree two');
  assert.strictEqual(fs.existsSync(first), false, 'the one before is cleared away');
  assert.deepStrictEqual((await host.searchCovers({ name: 'Stardew Valley' })).covers.map(({ key }) => key), ['steam']);

  // One of the user's own, which is only read.
  const mine = write(path.join(root, 'huge.jpg'), 'huge');
  assert.deepStrictEqual(await host.useCoverFile(game, mine), { ok: true });
  assert.strictEqual(shown('Oxenfree'), 'png of huge at 1200');
  assert.match((await host.useCoverFile(game, write(path.join(root, 'bad.jpg'), 'bad'))).message, /cannot be read/);
  assert.strictEqual(shown('Oxenfree'), 'png of huge at 1200');
  assert.ok(fs.existsSync(mine));
  assert.deepStrictEqual(await host.setCover(game, null), { ok: true });
  assert.strictEqual('image-path' in all().find((app) => app.name === 'Oxenfree'), false);
  // The engine's own pictures are not Solstice's to delete.
  const own = write(path.join(host.paths().engine, 'assets', 'desktop.png'), 'desktop');
  assert.deepStrictEqual(await host.setCover({ name: 'Desktop' }, null), { ok: true });
  assert.ok(fs.existsSync(own));
  assert.match((await host.setCover({ name: 'Nobody' }, null)).message, /no longer on offer/);

  // ---- closing a game that its launcher started ----

  const command = host.closeCommand('D:\\Games\\Hades $2\\');
  assert.ok(command.endsWith(`-File "${path.join(host.paths().config, 'close-game.ps1')}" "D:\\Games\\Hades $2"`), command);
  // Never a drive, or a folder right on one, or anything that is no folder.
  for (const folder of ['D:\\', 'C:\\Program Files', 'C:\\Program Files\\', 'D:\\Games\\..\\Hades', 'Hades', '', null, undefined, 'D:\\Games\\a" & b']) {
    assert.strictEqual(host.closeCommand(folder), null, String(folder));
  }
  if (process.platform === 'win32') {
    // What runs from the game's folder is closed, and nothing next to it.
    const ping = path.join(process.env.SystemRoot, 'System32', 'PING.EXE');
    const run = (name) => {
      const file = path.join(root, 'Library', name, 'game.exe');
      fs.mkdirSync(path.dirname(file), { recursive: true });
      fs.copyFileSync(ping, file);
      return spawn(file, ['-n', '60', '127.0.0.1'], { stdio: 'ignore', windowsHide: true });
    };
    const game = run('Hades');
    const other = run('Hades II');
    const gone = new Promise((done) => game.on('exit', done));
    await new Promise((done) => setTimeout(done, 1000));
    assert.strictEqual(game.exitCode, null);
    const closed = spawnSync(host.closeCommand(path.join(root, 'Library', 'Hades')), { shell: true, encoding: 'utf8' });
    assert.strictEqual(closed.status, 0, closed.stderr);
    await gone;
    assert.strictEqual(other.exitCode, null, 'another game keeps running');
    const ended = new Promise((done) => other.on('exit', done));
    other.kill();
    await ended;
  }

  // Steam's game 10 is not on offer because its game 1030 is.
  const kept = fs.readFileSync(apps, 'utf8');
  fs.writeFileSync(apps, JSON.stringify({ env: {}, apps: [{ name: 'Other', detached: ['steam://rungameid/11453601'] }] }), 'utf8');
  assert.deepStrictEqual((await host.scanGames(options)).found.filter((game) => game.added), []);
  fs.writeFileSync(apps, kept, 'utf8');

  // The engine forgets the running game when its list changes, which would end
  // the stream.
  const asked = fakeEngine.asked.length;
  fs.writeFileSync(host.paths().log, 'Info: CLIENT CONNECTED\n', 'utf8');
  assert.match((await host.addGames(['gog:1'])).message, /streaming/);
  assert.match((await host.removeGame('steam:1145360')).message, /streaming/);
  assert.match((await host.setCover({ name: 'Hades' }, null)).message, /streaming/);
  assert.match((await host.findMissingCovers()).message, /streaming/);
  assert.strictEqual(fakeEngine.asked.length, asked);
  fs.rmSync(host.paths().log);

  // A list that cannot be read is never written over.
  fs.writeFileSync(apps, '{ half a file', 'utf8');
  assert.strictEqual((await host.addGames(['gog:1'])).ok, false);
  assert.strictEqual((await host.removeGame('gog:1')).ok, false);
  assert.strictEqual(fs.readFileSync(apps, 'utf8'), '{ half a file');

  // ---- launchers that are not there ----

  const bare = await host.scanGames({
    query: async () => { throw new Error('PowerShell is not allowed'); },
    steamRoot: path.join(root, 'nowhere'),
    epicManifests: path.join(root, 'nowhere'),
    epicList: path.join(root, 'nowhere'),
    ...nowhere,
  });
  assert.deepStrictEqual(bare, { found: [], failed: ['the registry'], stopped: false, folders: [] });

  // On Windows, the question itself: it runs, and answers in the shape above.
  if (process.platform === 'win32') {
    const answer = await queryWindows();
    assert.deepStrictEqual(Object.keys(answer), ['steam', 'gog', 'ubisoft', 'xbox', 'epic', 'installed', 'played', 'dolphin', 'drives']);
    assert.ok(['gog', 'ubisoft', 'xbox', 'installed', 'played', 'drives'].every((part) => Array.isArray(answer[part])));
    assert.ok(answer.installed.length && answer.installed.every(({ name }) => name));
    assert.ok(answer.drives.includes('C:\\'));
    await host.scanGames(nowhere);
  }

  fs.rmSync(root, { recursive: true, force: true });
  console.log('games tests passed');
})();
