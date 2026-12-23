'use strict';

// Stand-in for electron in the tests: the path calls and the display lookups
// the app's main modules make when they load, without a real machine.
const path = require('node:path');
const os = require('node:os');

module.exports = {
  app: {
    getPath: () => path.join(os.tmpdir(), 'solstice-test'),
    getAppPath: () => process.cwd(),
  },
  // No displays: the tests that need a display list pass their own.
  screen: {
    getAllDisplays: () => [],
    on: () => {},
    removeListener: () => {},
  },
};
