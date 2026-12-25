'use strict';

// Stand-in for the host engine in the tests: its service, and the part of its
// API that changes files. It answers and writes as the real one does, which
// engine-files.test.js checks against the real one on Windows.
const fs = require('node:fs');
const path = require('node:path');
const pairing = require('../src/main/pairing');
const service = require('../src/main/service');

exports.attach = (paths) => {
  const engine = { state: 'running', locked: false, refuses: false, asked: [], calls: [] };
  fs.mkdirSync(path.dirname(paths.configFile), { recursive: true });

  service.state = () => engine.state;
  service.firewallOpen = () => false;
  service.start = async () => {
    engine.calls.push('start');
    if (engine.refuses) {
      return { ok: false, message: 'no' };
    }
    engine.state = 'running';
    return { ok: true };
  };
  service.stop = async () => {
    engine.calls.push('stop');
    engine.state = 'stopped';
    return { ok: true };
  };

  const readConfig = () => Object.fromEntries(fs.readFileSync(paths.configFile, 'utf8').split('\n')
    .filter((line) => line.includes('=')).map((line) => line.split(/ = (.*)/s).slice(0, 2)));
  const answer = {
    'GET /api/config': () => ({ status: true, platform: 'windows', version: '2026.914.233613', ...readConfig() }),
    'POST /api/config': (body) => {
      fs.writeFileSync(paths.configFile, Object.entries(body).map(([key, value]) => `${key} = ${value}\n`).join(''), 'utf8');
    },
    'POST /api/apps': ({ index, ...entry }) => {
      const list = JSON.parse(fs.readFileSync(paths.apps, 'utf8'));
      if (index === -1) {
        list.apps.push(entry);
      } else {
        list.apps[index] = entry;
      }
      list.apps.sort((a, b) => (a.name < b.name ? -1 : 1));
      fs.writeFileSync(paths.apps, JSON.stringify(list, null, 4), 'utf8');
    },
    'DELETE /api/apps': (_body, index) => {
      const list = JSON.parse(fs.readFileSync(paths.apps, 'utf8'));
      list.apps.splice(index, 1);
      fs.writeFileSync(paths.apps, JSON.stringify(list, null, 4), 'utf8');
    },
  };
  pairing.request = async ({ path: where, method = 'GET', body }) => {
    engine.asked.push(`${method} ${where}`);
    if (engine.state !== 'running') {
      return { ok: false, error: 'unreachable', message: 'The host is not running.' };
    }
    if (engine.locked) {
      return { ok: false, error: 'unauthorized', message: 'The Web UI account was refused.' };
    }
    try {
      const index = /\/(\d+)$/.exec(where)?.[1];
      return { ok: true, data: { status: true, ...answer[`${method} ${where.replace(/\/\d+$/, '')}`](body && JSON.parse(JSON.stringify(body)), Number(index)) } };
    } catch (error) {
      return { ok: false, error: 'http', message: `The host answered 400: ${error.message}` };
    }
  };
  return engine;
};
