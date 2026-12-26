'use strict';

// Writes the electron-updater compatible latest-linux.yml for the native
// AppImage. The previous Electron builds keep updating across the rewrite
// because the release layout and file name stayed the same.
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');

const [version, file, output] = process.argv.slice(2);
if (!version || !file || !output) {
  console.error('usage: make-update-yml.js <version> <appimage> <output>');
  process.exit(1);
}

const data = fs.readFileSync(file);
const sha512 = crypto.createHash('sha512').update(data).digest('base64');
const name = path.basename(file);
const yml = [
  `version: ${version}`,
  'files:',
  `  - url: ${name}`,
  `    sha512: ${sha512}`,
  `    size: ${data.length}`,
  `path: ${name}`,
  `sha512: ${sha512}`,
  `releaseDate: '${new Date().toISOString()}'`,
  '',
].join('\n');
fs.mkdirSync(path.dirname(output), { recursive: true });
fs.writeFileSync(output, yml, 'utf8');
console.log(`Wrote ${output}`);
