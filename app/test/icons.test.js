'use strict';

// Tests for the icon files: without build/icon.ico and build/icon.png the app
// ships with Electron's own icon and nothing fails, so this does. It reads the
// files the way Windows does and looks for the sun, the moon and the dark sky.
//   node app/test/icons.test.js
const assert = require('node:assert');
const fs = require('node:fs');
const path = require('node:path');

const app = path.join(__dirname, '..');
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

// The drawings live in a 512-unit square; a test looks at the same place on
// each size, in the middle of a whole pixel.
function sample(size, x, y) {
  return pixel(size, Math.floor((size * x) / 512), Math.floor((size * y) / 512));
}

const isSun = ([r, g, b, a]) => a === 255 && r > 200 && g > 120 && g < 235 && b < 170;
const isMoon = ([r, g, b, a]) => a === 255 && r > 130 && g > 140 && b > 170 && b > r;
const isNight = ([r, g, b, a]) => a === 255 && r < 80 && g < 90 && b < 130;

// At 32 pixels and less the bold sun-and-moon ring carries the icon.
for (const size of [16, 20, 24, 32]) {
  assert.ok(isSun(sample(size, 101, 256)), `the sun at ${size}: ${sample(size, 101, 256)}`);
  assert.ok(isMoon(sample(size, 411, 256)), `the moon at ${size}: ${sample(size, 411, 256)}`);
  assert.ok(isNight(sample(size, 256, 256)), `the middle at ${size}: ${sample(size, 256, 256)}`);
  assert.ok(pixel(size, 0, 0)[3] < 200, `the corner at ${size} is not rounded`);
}
// Bigger sizes carry the full drawing: the ring, its rays and the night tile.
for (const size of [40, 48, 64, 128]) {
  assert.ok(isSun(sample(size, 107, 256)), `the sun at ${size}: ${sample(size, 107, 256)}`);
  assert.ok(isMoon(sample(size, 405, 256)), `the moon at ${size}: ${sample(size, 405, 256)}`);
  assert.ok(isNight(sample(size, 256, 256)), `the middle at ${size}: ${sample(size, 256, 256)}`);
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
