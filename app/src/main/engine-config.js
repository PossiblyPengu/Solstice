'use strict';

// The engine's own settings file, on Linux. It holds the certificate this
// machine shows to a PC and, for every PC it is paired with, the certificate
// that PC showed. Solstice pairs without the engine's window (gamestream.js):
// it reads the first from here and writes the second, so the engine knows the
// PC the next time it runs. Nothing else in the file is changed.
//
// The file is Qt's INI format. A list is kept as one section with numbered
// keys: `1\srvcert=...`, `2\srvcert=...` and `size=2`.
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const FLATPAK_ID = 'com.moonlight_stream.Moonlight';
const PLACE = path.join('Moonlight Game Streaming Project', 'Moonlight.conf');
// While the engine rewrites its list it keeps a copy, and that copy is what it
// reads if the rewrite was cut short.
const LISTS = ['hostsbackup', 'hosts'];
const ADDRESS_KEYS = ['manualaddress', 'localaddress', 'remoteaddress', 'ipv6address'];

// Where an engine of this kind keeps its settings, or null where they are not
// in a file (Windows keeps them in the registry).
function file(kind) {
  if (process.platform !== 'linux') {
    return null;
  }
  return kind === 'flatpak'
    ? path.join(os.homedir(), '.var', 'app', FLATPAK_ID, 'config', PLACE)
    : path.join(process.env.XDG_CONFIG_HOME || path.join(os.homedir(), '.config'), PLACE);
}

// ---- values --------------------------------------------------------------

const ESCAPES = { a: '\x07', b: '\b', f: '\f', n: '\n', r: '\r', t: '\t', v: '\v', 0: '\0' };

function decode(raw) {
  let text = '';
  for (let at = 0; at < raw.length; at += 1) {
    const char = raw[at];
    if (char === '"') {
      continue;
    }
    if (char !== '\\') {
      text += char;
      continue;
    }
    at += 1;
    const code = raw[at];
    if (code === 'x') {
      const [digits] = /^[0-9a-f]*/i.exec(raw.slice(at + 1));
      text += String.fromCharCode(Number.parseInt(digits, 16) || 0);
      at += digits.length;
    } else {
      text += ESCAPES[code] ?? code ?? '';
    }
  }
  const bytes = /^@ByteArray\((.*)\)$/s.exec(text);
  return bytes ? bytes[1] : text;
}

// Quoted always, which the format allows, and with everything outside plain
// text as a number. A digit after such a number would be read as part of it.
function encode(value) {
  let text = '';
  let afterNumber = false;
  for (const char of String(value).split('')) {
    if (char === '\n') {
      text += '\\n';
      afterNumber = false;
    } else if (char === '"' || char === '\\') {
      text += `\\${char}`;
      afterNumber = false;
    } else if (char < ' ' || char > '~' || (afterNumber && /[0-9a-f]/i.test(char))) {
      text += `\\x${char.charCodeAt(0).toString(16)}`;
      afterNumber = true;
    } else {
      text += char;
      afterNumber = false;
    }
  }
  return `"${text}"`;
}

const encodeBytes = (value) => encode(`@ByteArray(${value})`);

// ---- the file --------------------------------------------------------------

// Read as single bytes, so that what is not touched is written back as it was.
function read(where) {
  try {
    return fs.readFileSync(where, 'latin1').split(/\r?\n/);
  } catch {
    return [];
  }
}

// The lines of one section: from its heading to the next one.
function section(lines, name) {
  const start = lines.findIndex((line) => line.trim().toLowerCase() === `[${name}]`);
  if (start === -1) {
    return null;
  }
  const next = lines.findIndex((line, index) => index > start && /^\s*\[.*\]\s*$/.test(line));
  let end = next === -1 ? lines.length : next;
  while (end > start + 1 && !lines[end - 1].trim()) {
    end -= 1;
  }
  return { start, end };
}

function values(lines, name) {
  const found = section(lines, name);
  const out = new Map();
  for (const line of found ? lines.slice(found.start + 1, found.end) : []) {
    const equals = line.indexOf('=');
    if (equals > 0) {
      out.set(line.slice(0, equals).trim(), line.slice(equals + 1).trim());
    }
  }
  return out;
}

// What this machine is to a PC, or null before the engine has made it up: that
// happens the first time it runs.
function identity(where) {
  const general = values(read(where), 'general');
  const certificate = decode(general.get('certificate') || '');
  const key = decode(general.get('key') || '');
  return certificate.includes('BEGIN CERTIFICATE') && key.includes('PRIVATE KEY') ? { certificate, key } : null;
}

// Where the engine will look for its PCs, and the number of the one asked for.
function locate(lines, { address, uid }) {
  const list = LISTS.find((name) => Number(values(lines, name).get('size')) > 0) || 'hosts';
  const entries = values(lines, list);
  const size = Number(entries.get('size')) || 0;
  const numbers = Array.from({ length: size }, (_none, index) => index + 1);
  const is = (number, key, value) => Boolean(value)
    && decode(entries.get(`${number}\\${key}`) || '').toLowerCase() === value.toLowerCase();
  // The id is the PC's own, while an address can have gone to another one
  // since. Newer engines go by an id they work out themselves (serverid), so
  // for those the address is all there is to find a PC by.
  const number = numbers.find((each) => is(each, 'uuid', uid))
    || numbers.find((each) => (!uid || decode(entries.get(`${each}\\serverid`) || ''))
      && ADDRESS_KEYS.some((key) => is(each, key, address)))
    || null;
  return { list, entries, size, number };
}

// The certificate a paired PC showed, or null for one that is not paired.
function computerCertificate(where, computer) {
  const { entries, number } = locate(read(where), computer);
  const certificate = number ? decode(entries.get(`${number}\\srvcert`) || '') : '';
  return certificate.includes('BEGIN CERTIFICATE') ? certificate : null;
}

// Keep the certificate of a PC that was just paired. The engine must not be
// running: it would write its own idea of the list over this.
function saveComputer(where, { address, port, uid, name, certificate }) {
  const lines = read(where);
  const { list, size, number } = locate(lines, { address, uid });
  let place = section(lines, list);
  if (!place) {
    while (lines.length && !lines.at(-1).trim()) {
      lines.pop();
    }
    lines.push('', `[${list}]`, 'size=0', '');
    place = section(lines, list);
  }
  const set = (key, value) => {
    const line = lines.findIndex((text, index) => index > place.start && index < place.end
      && text.slice(0, text.indexOf('=')).trim() === key);
    if (line === -1) {
      lines.splice(place.end, 0, `${key}=${value}`);
      place.end += 1;
    } else {
      lines[line] = `${key}=${value}`;
    }
  };
  const target = number || size + 1;
  if (!number) {
    // The engine fills in the rest the first time it reaches the PC.
    set(`${target}\\hostname`, encode(name || address));
    set(`${target}\\uuid`, encode(uid));
    set(`${target}\\manualaddress`, encode(address));
    set(`${target}\\manualport`, String(port));
    set('size', String(target));
  }
  set(`${target}\\srvcert`, encodeBytes(certificate));

  // Written beside it first: a file cut short would lose every pairing.
  const temporary = `${where}.solstice`;
  let mode = 0o600;
  try {
    mode = fs.statSync(where).mode & 0o777;
  } catch {
    // It is new.
  }
  fs.mkdirSync(path.dirname(where), { recursive: true });
  fs.writeFileSync(temporary, lines.join('\n'), { encoding: 'latin1', mode });
  fs.renameSync(temporary, where);
}

module.exports = { file, identity, computerCertificate, saveComputer, decode, encode };
