'use strict';

// Tests for the Steam shortcut file: the binary KeyValues parser and writer,
// and adding, updating and removing the shortcuts Solstice owns. The file is
// built byte by byte here rather than written by the test, so the parser is
// held to Steam's format and the writer to an unchanged copy of what it read.
//   node app/test/steam.test.js
const assert = require('node:assert');
const steam = require('../src/main/steam');

function stringField(key, value) {
  return Buffer.concat([
    Buffer.from([0x01]),
    Buffer.from(key, 'utf8'), Buffer.from([0x00]),
    Buffer.from(value, 'utf8'), Buffer.from([0x00]),
  ]);
}

function intField(key, value) {
  const bytes = Buffer.alloc(4);
  bytes.writeUInt32LE(value >>> 0);
  return Buffer.concat([
    Buffer.from([0x02]),
    Buffer.from(key, 'utf8'), Buffer.from([0x00]),
    bytes,
  ]);
}

function mapField(key, children) {
  return Buffer.concat([
    Buffer.from([0x00]),
    Buffer.from(key, 'utf8'), Buffer.from([0x00]),
    ...children,
    Buffer.from([0x08]),
  ]);
}

// A shortcuts file the way Steam writes it: the shortcuts map, one shortcut
// numbered 0, then the map ends.
const sample = Buffer.concat([
  Buffer.from([0x00]), Buffer.from('shortcuts', 'utf8'), Buffer.from([0x00]),
  mapField('0', [
    stringField('AppName', 'Portal'),
    stringField('Exe', '/home/deck/Games/Portal/portal.sh'),
    intField('appid', 3254310657),
  ]),
  Buffer.from([0x08]),
]);

const parsed = steam.parseShortcuts(sample);
assert.strictEqual(parsed['0'].AppName.value, 'Portal');
assert.strictEqual(parsed['0'].Exe.value, '/home/deck/Games/Portal/portal.sh');
assert.strictEqual(parsed['0'].appid.value, 3254310657);
// Reading and writing back leaves the file exactly as it was: existing
// shortcuts must come out untouched.
assert.deepStrictEqual(steam.serializeShortcuts(parsed), sample);

// Bad input fails loudly rather than writing an empty shortcuts file over the
// user's own.
assert.throws(() => steam.parseShortcuts(Buffer.from([0x01, 0x00])));
assert.deepStrictEqual(steam.parseShortcuts(Buffer.alloc(0)), {});

// The app id is deterministic and in Steam's shortcut range.
const exe = '/home/deck/Applications/solstice.AppImage';
const id = steam.shortcutAppId(exe, 'Solstice: Hades');
assert.strictEqual(steam.shortcutAppId(exe, 'Solstice: Hades'), id);
assert.ok(id >= 0x80000000, `not a shortcut id: ${id}`);
assert.notStrictEqual(steam.shortcutAppId('/somewhere/else', 'Solstice: Hades'), id);
assert.notStrictEqual(steam.shortcutAppId(exe, 'Solstice: Portal'), id);

// Adding a game puts one shortcut in the library and keeps the hand-made one.
const first = steam.upsertShortcut(parsed, { hostId: 'pc-1', appName: 'Hades', exe });
assert.strictEqual(first.updated, false);
assert.strictEqual(first.name, 'Solstice: Hades');
assert.strictEqual(first.entries['0'].AppName.value, 'Portal');
assert.strictEqual(first.entries['1'].AppName.value, 'Solstice: Hades');
assert.strictEqual(first.entries['1'].Exe.value, exe);
assert.strictEqual(first.entries['1'].StartDir.value, '/home/deck/Applications');
assert.deepStrictEqual(steam.readShortcutInfo(first.entries['1']), { hostId: 'pc-1', appName: 'Hades' });

// Adding the same game again updates the existing shortcut instead of making
// a second tile, and the app name still comes back out with its spaces.
const second = steam.upsertShortcut(first.entries, { hostId: 'pc-1', appName: 'Hades', exe });
assert.strictEqual(second.updated, true);
assert.strictEqual(Object.keys(second.entries).length, 2);
assert.strictEqual(second.entries['1'].AppName.value, 'Solstice: Hades');

const spaced = steam.upsertShortcut(second.entries, {
  hostId: 'pc-1', appName: 'Half-Life 2', exe,
});
assert.deepStrictEqual(steam.readShortcutInfo(spaced.entries['2']), {
  hostId: 'pc-1', appName: 'Half-Life 2',
});
// The launch options are exactly two arguments, the PC and the game, so a
// space in the game's name must not split it into a third.
assert.strictEqual(spaced.entries['2'].LaunchOptions.value.split(' ').length, 2, 'the app name stays one argument');

// Another PC's shortcut is separate even with the same game name.
const otherPc = steam.upsertShortcut(spaced.entries, { hostId: 'pc-2', appName: 'Hades', exe });
assert.strictEqual(otherPc.updated, false);
assert.strictEqual(Object.keys(otherPc.entries).length, 4);

// Removing a PC takes its shortcuts out and leaves the other PC's and the
// hand-made one; the remaining shortcuts are renumbered without gaps.
const removed = steam.removeHostShortcuts(otherPc.entries, 'pc-1');
assert.strictEqual(removed.removed, 2);
assert.deepStrictEqual(Object.keys(removed.entries), ['0', '1']);
assert.strictEqual(removed.entries['0'].AppName.value, 'Portal');
assert.deepStrictEqual(steam.readShortcutInfo(removed.entries['1']), { hostId: 'pc-2', appName: 'Hades' });
assert.strictEqual(steam.removeHostShortcuts(removed.entries, 'pc-1').removed, 0);

console.log('steam tests passed');
