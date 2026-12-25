'use strict';

// Covers for games, from where Sunshine's own "Find Cover" gets them: the
// GameDB LizardByte publishes, a copy of IGDB's list as plain files, and the
// pictures at IGDB. No account and no key. The list is split by the first two
// letters of a game's name; what matches in such a part is found here, and only
// the entries that do are asked for.
const DATABASE = 'https://raw.githubusercontent.com/LizardByte/GameDB/gh-pages';
const PICTURES = 'https://images.igdb.com/igdb/image/upload';
const STEAM = 'https://shared.steamstatic.com/store_item_assets/steam/apps';

const TIMEOUT_MS = 15000;
const MAX_PICTURE = 24 * 1024 * 1024;
const AT_ONCE = 8;
// Details are fetched for this many games, and this many covers are shown.
const LOOK_AT = 40;
const SHOW = 24;
// How IGDB numbers the shops a game can be had from.
const SHOPS = { steam: 1, gog: 5, xbox: 11, epic: 26 };

async function load(url, limit) {
  const response = await fetch(url, { signal: AbortSignal.timeout(TIMEOUT_MS) });
  if (!response.ok) {
    const error = new Error(`${new URL(url).host} answered ${response.status}`);
    error.missing = response.status === 404;
    throw error;
  }
  const body = Buffer.from(await response.arrayBuffer());
  if (limit && body.length > limit) {
    throw new Error('The picture is too large');
  }
  return body;
}

const loadJson = async (url) => JSON.parse((await load(url)).toString('utf8'));

// The parts of the list read so far: adding a shelf of games asks for many.
const parts = new Map();

function part(name) {
  const letters = name.slice(0, 2).toLowerCase().replace(/[^a-z\d]/g, '') || '@';
  if (!parts.has(letters)) {
    const reading = loadJson(`${DATABASE}/buckets/${letters}.json`)
      .then((games) => Object.entries(games).map(([id, game]) => ({ id, name: String(game?.name || ''), plain: plain(game?.name) })))
      .catch((error) => {
        parts.delete(letters);
        if (error.missing) {
          return [];
        }
        throw error;
      });
    parts.set(letters, reading);
  }
  return parts.get(letters);
}

// A name without what shops and databases write differently. The numbers that
// are also a letter stay: Mega Man X is not the tenth one.
const NUMERALS = { ii: '2', iii: '3', iv: '4', vi: '6', vii: '7', viii: '8', ix: '9', xi: '11', xii: '12', xiii: '13', xiv: '14', xv: '15', xvi: '16' };

function plain(name) {
  return String(name || '')
    // Before the next step, which makes letters of them.
    .replace(/\((tm|r|c)\)|[\u2122\u2120\u00ae\u00a9]/gi, '')
    .normalize('NFKD').toLowerCase()
    .replace(/[\u0300-\u036f'\u2018\u2019`]/g, '')
    .replace(/&/g, ' and ')
    .replace(/[^\p{L}\p{N}]+/gu, ' ')
    .trim()
    .split(' ')
    .map((word) => NUMERALS[word] || word)
    .join(' ');
}

// Several at a time, the results in the order they were asked for.
async function each(items, work) {
  const results = new Array(items.length);
  let next = 0;
  await Promise.all(Array.from({ length: Math.min(AT_ONCE, items.length) }, async () => {
    for (let at = next++; at < items.length; at = next++) {
      results[at] = await work(items[at]);
    }
  }));
  return results;
}

// What is known about a game, or null when it has no cover.
async function details({ id, name, plain: words }) {
  const game = await loadJson(`${DATABASE}/games/${id}.json`).catch(() => null);
  const slug = /\/(\w+)\.\w+$/.exec(game?.cover?.url || '')?.[1];
  if (!slug) {
    return null;
  }
  const years = (game.release_dates || []).map((release) => release?.y).filter(Boolean);
  return {
    key: `igdb-${id}`,
    name,
    plain: words,
    year: years.length ? Math.min(...years) : null,
    shops: (game.external_games || []).map((entry) => ({ shop: entry?.external_game_source?.id, id: String(entry?.uid ?? '') })),
    thumb: `${PICTURES}/t_cover_big/${slug}.jpg`,
    url: `${PICTURES}/t_cover_big_2x/${slug}.png`,
  };
}

// The covers for what somebody typed, the likeliest first.
async function search(text) {
  const words = plain(text);
  if (!words) {
    return [];
  }
  const typed = String(text).trim();
  let names = [];
  for (const query of [typed, `The ${typed}`]) {
    const wanted = plain(query);
    const rank = (game) => (game.plain === wanted ? 0 : game.plain.startsWith(wanted) ? 1 : 2);
    names = (await part(query))
      .filter((game) => ` ${game.plain}`.includes(` ${wanted}`) || wanted.split(' ').every((word) => ` ${game.plain}`.includes(` ${word}`)))
      .sort((a, b) => rank(a) - rank(b) || a.plain.length - b.plain.length);
    if (names.length) {
      break;
    }
  }
  const found = (await each(names.slice(0, LOOK_AT), details)).filter(Boolean);
  // A name brings its add-ons, and other games of the same name. What is sold
  // in more places is more likely the one that is meant.
  const exact = (game) => (game.plain === words || game.plain === `the ${words}` ? 0 : 1);
  return found.sort((a, b) => exact(a) - exact(b) || b.shops.length - a.shops.length).slice(0, SHOW);
}

/**
 * The cover for a game that is installed, or null when it is not clear which.
 * `id` is "shop:number" as games.js gives it: among games of the same name the
 * one with that number is right, then one that shop sells at all.
 */
async function best({ id, name }) {
  const [shop, number] = String(id || '').split(/:(.*)/s);
  const names = [name, String(name).replace(/[\s:\u2013-]+(the )?[\w' ]*\bedition$/i, '')];
  for (const wanted of new Set(names.map((text) => text.trim()).filter(Boolean))) {
    const listed = (await part(wanted)).filter((game) => game.plain);
    const exact = listed.filter((game) => game.plain === plain(wanted));
    // A name taken from a folder can have its spaces elsewhere: Steam World Dig.
    const close = (words) => words.replace(/ /g, '');
    const same = exact.length ? exact : listed.filter((game) => close(game.plain) === close(plain(wanted)));
    const found = (await each(same.slice(0, SHOW), details)).filter(Boolean);
    const score = (game) => {
      const there = game.shops.filter((entry) => entry.shop === SHOPS[shop]);
      return (there.some((entry) => entry.id === number) ? 2000 : 0) + (there.length ? 1000 : 0) + game.shops.length;
    };
    if (found.length) {
      return found.sort((a, b) => score(b) - score(a))[0];
    }
  }
  return null;
}

const picture = ({ url }) => load(url, MAX_PICTURE);

// The portrait picture Steam itself shows, for a game it has one for.
function steamPicture(appId) {
  return load(`${STEAM}/${Number(appId)}/library_600x900.jpg`, MAX_PICTURE)
    .catch((error) => {
      if (error.missing) {
        return null;
      }
      throw error;
    });
}

module.exports = { search, best, picture, steamPicture, plain, each };
