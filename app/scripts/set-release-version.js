'use strict';

// The App workflow's release version. Every push to main becomes a new
// release, so the patch number is the workflow run number: it rises on every
// run and never repeats a release. The chosen version is written into
// package.json for electron-builder and handed to the next steps as the
// `version` output.

const fs = require('node:fs');
const path = require('node:path');

const runNumber = process.env.RUN_NUMBER || process.argv[2];
if (!runNumber) {
  throw new Error('No workflow run number was given.');
}

const file = path.join(__dirname, '..', 'package.json');
const pkg = JSON.parse(fs.readFileSync(file, 'utf8'));
const parts = String(pkg.version).split('.');
pkg.version = [parts[0] || '0', parts[1] || '0', runNumber].join('.');
fs.writeFileSync(file, `${JSON.stringify(pkg, null, 2)}\n`, 'utf8');

if (process.env.GITHUB_OUTPUT) {
  fs.appendFileSync(process.env.GITHUB_OUTPUT, `version=${pkg.version}\n`, 'utf8');
}
console.log(`Release version ${pkg.version}`);
