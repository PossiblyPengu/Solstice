'use strict';

// Tests for the icon files: without build/icon.ico and build/icon.png the app
// ships with Electron's own icon and nothing fails, so this does. It reads the
// files the way Windows does and looks for the ring's two colours.
//   node app/test/icons.test.js
const assert = require('node:assert');
const fs = require('node:fs');
const path = require('node:path');

const app = path.join(__dirname, '..');
const SUN = [0xf6, 0xb7, 0x3c];
const MOON = [0xc9, 0xd6, 0xff];
const PNG = Buffer.from('89504e470d0a1a0a', 'hex');

const ico = fs.readFileSync(path.join(app, 'build', 'icon.ico'));
const count = ico.readUInt16LE(4);
const pictures = new Map();
for (let i = 0; i < count; i += 1) {
  const at = 6 + 16 * i;
  const start = ico.readUInt32LE(at + 12);
  const data = ico.subarray(start, start + ico.readUInt32LE(at + 8));
  assert.strictEqual(data.length, ico.readUInt32LE(at + 8), 'a picture runs past the end of the file');
  pictures.set(ico[at] || 256, data);
}

// Every size Windows asks for: the tray and title bar (16 to 32 with scaling),
// the taskbar (24 to 48), and the desktop and Explorer (48 to 256).
assert.deepStrictEqual([...pictures.keys()], [16, 20, 24, 32, 40, 48, 64, 128, 256]);

function pixel(size, x, y) {
  const data = pictures.get(size);
  assert.strictEqual(data.readUInt32LE(0), 40);
  assert.strictEqual(data.readInt32LE(4), size);
  assert.strictEqual(data.readInt32LE(8), size * 2);
  const at = 40 + ((size - 1 - y) * size + x) * 4;
  return [data[at + 2], data[at + 1], data[at], data[at + 3]];
}

function near(actual, wanted, what) {
  wanted.forEach((value, i) => assert.ok(Math.abs(actual[i] - value) < 24, `${what}: ${actual} is not ${wanted}`));
}

for (const size of [16, 20, 24, 32]) { // (the bolder ring: 40 to 128 and 384 to 472 of 512)
  const middle = Math.floor(size / 2);
  near(pixel(size, Math.floor(size * 0.16), middle), [...SUN, 255], `the sun at ${size}`);
  near(pixel(size, Math.floor(size * 0.83), middle), [...MOON, 255], `the moon at ${size}`);
  near(pixel(size, middle, middle), [0x12, 0x15, 0x1d, 255], `the middle at ${size}`);
  assert.ok(pixel(size, 0, 0)[3] < 200, `the corner at ${size} is not rounded`);
}
for (const size of [40, 48, 64, 128]) { // (the mark itself: 88 to 122 and 378 to 420 of 512)
  near(pixel(size, Math.floor(size * 0.21), Math.floor(size / 2)), [...SUN, 255], `the sun at ${size}`);
  near(pixel(size, Math.floor(size * 0.77), Math.floor(size / 2)), [...MOON, 255], `the moon at ${size}`);
}
assert.ok(pictures.get(256).subarray(0, 8).equals(PNG));

const png = fs.readFileSync(path.join(app, 'build', 'icon.png'));
assert.ok(png.subarray(0, 8).equals(PNG));
assert.deepStrictEqual([png.readUInt32BE(16), png.readUInt32BE(20)], [512, 512]);

// The window and the tray load them from inside the packaged app, which only
// holds the files named here.
const { files } = JSON.parse(fs.readFileSync(path.join(app, 'package.json'), 'utf8')).build;
assert.ok(files.includes('build/icon.ico') && files.includes('build/icon.png'));

console.log('icon tests passed');
