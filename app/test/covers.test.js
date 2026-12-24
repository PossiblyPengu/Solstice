'use strict';

// Finding covers: what a search offers and which one a game gets by itself,
// against a small copy of the database's files.
//   node app/test/covers.test.js
const assert = require('node:assert');
const covers = require('../src/main/covers');

const DATABASE = 'https://raw.githubusercontent.com/LizardByte/GameDB/gh-pages';
const game = (name, year, shops = {}, cover = true) => ({
  name,
  ...(cover ? { cover: { url: `//images.igdb.com/igdb/image/upload/t_thumb/${name.toLowerCase().replace(/\W+/g, '')}${year}.jpg` } } : {}),
  release_dates: [{ y: year + 1 }, { y: year }, {}],
  external_games: Object.entries(shops).map(([shop, uid]) => ({ uid, external_game_source: { id: Number(shop) } })),
});
const GAMES = {
  1: game('Hades', 1995, { 3: 'x', 7: 'y', 8: 'z' }),
  2: game('Hades', 2018, { 1: '1145360', 26: 'e' }),
  3: game('Hades II', 2024, { 1: '1145350' }),
  4: game('Hades: Limited Edition', 2021),
  5: game('Hades Uprising', 2026, {}, false),
  6: game('Baldur\'s Gate III', 2020, { 5: '1456460669' }),
  7: game('The Witcher 3: Wild Hunt', 2015, { 1: '292030' }),
  8: game('Mega Man X', 1993),
  9: game('\u30bc\u30eb\u30c0', 1986),
  10: game('Pok\u00e9mon\u2122 & Friends', 1999),
};
const asked = [];
let online = true;
globalThis.fetch = async (url) => {
  asked.push(url);
  if (!online) {
    throw new TypeError('fetch failed');
  }
  const answer = (value) => new Response(value);
  const letters = /\/buckets\/(.+)\.json$/.exec(url)?.[1];
  if (letters) {
    const listed = Object.entries(GAMES).filter(([, { name }]) => (name.slice(0, 2).toLowerCase().replace(/[^a-z\d]/g, '') || '@') === letters);
    return listed.length ? answer(JSON.stringify(Object.fromEntries(listed.map(([id, { name }]) => [id, { name }])))) : new Response('', { status: 404 });
  }
  const id = /\/games\/(\d+)\.json$/.exec(url)?.[1];
  if (id) {
    assert.ok(url.startsWith(DATABASE));
    return answer(JSON.stringify({ id: Number(id), ...GAMES[id] }));
  }
  return /apps\/404\//.test(url) ? new Response('', { status: 404 }) : answer(`picture ${url}`);
};

(async () => {
  assert.strictEqual(covers.plain('Baldur\u2019s Gate III\u2122'), 'baldurs gate 3');
  assert.strictEqual(covers.plain('Pok\u00e9mon & Friends (TM)'), 'pokemon and friends');
  assert.notStrictEqual(covers.plain('Mega Man X'), covers.plain('Mega Man 10'));

  // ---- searching ----

  const named = (found) => found.map(({ name, year }) => `${name} ${year}`);
  assert.deepStrictEqual(named(await covers.search(' hades ')), ['Hades 1995', 'Hades 2018', 'Hades II 2024', 'Hades: Limited Edition 2021'],
    'those of that name first, then what is sold most, and none without a cover');
  assert.deepStrictEqual(named(await covers.search('witcher 3')), ['The Witcher 3: Wild Hunt 2015'], 'found without its The');
  assert.deepStrictEqual(named(await covers.search('pokemon')), ['Pok\u00e9mon\u2122 & Friends 1999']);
  assert.deepStrictEqual(named(await covers.search('\u30bc\u30eb\u30c0')), ['\u30bc\u30eb\u30c0 1986']);
  assert.deepStrictEqual(await covers.search('zzz'), []);
  assert.deepStrictEqual(await covers.search(' !? '), []);
  const [first] = await covers.search('hades');
  assert.strictEqual(first.key, 'igdb-1');
  assert.strictEqual(first.thumb, 'https://images.igdb.com/igdb/image/upload/t_cover_big/hades1995.jpg');
  assert.strictEqual((await covers.picture(first)).toString(), 'picture https://images.igdb.com/igdb/image/upload/t_cover_big_2x/hades1995.png');

  // ---- the one for a game that is installed ----

  const best = async (id, name) => (await covers.best({ id, name }))?.key ?? null;
  assert.strictEqual(await best('steam:1145360', 'Hades'), 'igdb-2', 'by its number');
  assert.strictEqual(await best('epic:Min', 'HADES\u00ae'), 'igdb-2', 'by the shop');
  assert.strictEqual(await best('own:Hades', 'Hades'), 'igdb-1');
  assert.strictEqual(await best('gog:1456460669', 'Baldur\'s Gate 3'), 'igdb-6');
  assert.strictEqual(await best('epic:x', 'The Witcher 3: Wild Hunt - Complete Edition'), 'igdb-7', 'an edition it does not list');
  assert.strictEqual(await best('own:x', 'Had'), null, 'only the same name will do');
  assert.strictEqual(await best('own:x', 'Hades Uprising'), null);
  assert.strictEqual(await best('pc:x', 'The Witcher3 Wild Hunt'), 'igdb-7', 'whatever the spaces');

  // ---- Steam's own ----

  assert.match((await covers.steamPicture('1145360')).toString(), /apps\/1145360\/library_600x900\.jpg$/);
  assert.strictEqual(await covers.steamPicture('404'), null);

  // ---- offline, and back ----

  assert.strictEqual(asked.filter((url) => url.endsWith('/buckets/ha.json')).length, 1, 'a part is read once');
  online = false;
  await assert.rejects(covers.search('fable'), /fetch failed/);
  online = true;
  assert.deepStrictEqual(await covers.search('fable'), []);

  console.log('covers tests passed');
})().catch((error) => {
  console.error(error);
  process.exit(1);
});
