'use strict';

// Tests for deciding whether the Deck is docked, which is what picks the Docked
// preset over the Handheld one. The pure part takes the display list, so every
// case can be checked without a display attached to the machine running this.
//   node app/test/docked.test.js
const assert = require('node:assert');

// docked.js asks electron for the screens when it loads; the stub stands in, so
// nothing touches the real machine's displays.
const Module = require('node:module');
const stubPath = require.resolve('./electron-stub.js');
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request, ...rest) {
  return request === 'electron' ? stubPath : resolve.call(this, request, ...rest);
};

const docked = require('../src/main/docked');

// The Deck on its own: no second screen, and the one it has is its own panel.
assert.strictEqual(docked.isDockedDisplays([{ width: 1280, height: 800 }]), false);
assert.strictEqual(docked.isDockedDisplays([{ width: 1280, height: 800 }]), false);
// Mirroring a TV: still one display, but a much larger one.
assert.strictEqual(docked.isDockedDisplays([{ width: 1920, height: 1080 }]), true);
assert.strictEqual(docked.isDockedDisplays([{ width: 3840, height: 2160 }]), true);
// Just taller or wider than the Deck's panel is already an external screen.
assert.strictEqual(docked.isDockedDisplays([{ width: 1280, height: 1024 }]), true);
assert.strictEqual(docked.isDockedDisplays([{ width: 1920, height: 800 }]), true);

// Extending: the Deck keeps its own screen and drives a second one.
assert.strictEqual(docked.isDockedDisplays([
  { width: 1280, height: 800 },
  { width: 1280, height: 800 },
]), true);

// Nothing to look at is not docked, and neither is an empty list.
assert.strictEqual(docked.isDockedDisplays([]), false);
assert.strictEqual(docked.isDockedDisplays(null), false);
assert.strictEqual(docked.isDockedDisplays(undefined), false);

// A display without a size cannot say, so it is not treated as a dock.
assert.strictEqual(docked.isDockedDisplays([{}]), false);

console.log('docked tests passed');
