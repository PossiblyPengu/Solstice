'use strict';

// Stand-in for a PC that is asked to pair: the answers of Sunshine's
// nvhttp.cpp, worked out here on their own so that a mistake in the app's half
// of the handshake cannot be repeated in this one. engine-files.test.js does
// the same with the real one on Windows.
const crypto = require('node:crypto');
const fs = require('node:fs');
const http = require('node:http');
const https = require('node:https');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

// A certificate like the engine makes for itself, and the signature on it as
// openssl reads it.
exports.identity = (name = 'NVIDIA GameStream Client') => {
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'solstice-id-'));
  const [certificate, key] = ['cert.pem', 'key.pem'].map((file) => path.join(folder, file));
  const run = (...args) => {
    const result = spawnSync('openssl', args, { encoding: 'utf8' });
    if (result.status !== 0) {
      throw new Error(`openssl: ${result.stderr || result.error?.message}`);
    }
    return result.stdout;
  };
  run('req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '7300', '-subj', `/CN=${name}`, '-keyout', key, '-out', certificate);
  const text = run('x509', '-in', certificate, '-noout', '-text', '-certopt', 'no_pubkey,no_subject,no_extensions,no_validity,no_issuer,no_serial,no_version,no_header');
  const signature = Buffer.from([...text.matchAll(/^\s+((?:[0-9a-f]{2}:?)+)\s*$/gm)].map((match) => match[1].replaceAll(':', '')).join(''), 'hex');
  const made = {
    cert: fs.readFileSync(certificate),
    certificate: fs.readFileSync(certificate, 'latin1'),
    key: fs.readFileSync(key, 'latin1'),
    signature,
  };
  fs.rmSync(folder, { recursive: true, force: true });
  return made;
};

// As much of a PNG as says what size it is.
exports.png = (width, height, rest = '') => {
  const header = Buffer.alloc(24);
  header.write('\x89PNG\r\n\x1a\n\0\0\0\rIHDR', 'latin1');
  header.writeUInt32BE(width, 16);
  header.writeUInt32BE(height, 20);
  return Buffer.concat([header, Buffer.from(rest)]);
};

const sha256 = (data) => crypto.createHash('sha256').update(data).digest();

/**
 * A PC on `address`. `typed` is what somebody types when it asks for a PIN:
 * the PIN, null to turn the request down, or a promise of either.
 */
exports.start = async ({ address, port = 0, typed, uid = 'PC-1', name = 'Desk', game = 0, clientSignature }) => {
  const own = exports.identity('Sunshine Gamestream Host');
  const pc = { own, uid, game, asked: [], paired: [], waiting: null, closes: true, games: [] };
  const sessions = new Map();

  const answer = (response, fields, code = 200, message = '') => {
    response.end(`<?xml version="1.0" encoding="utf-8"?>\n<root status_code="${code}"${message ? ` status_message="${message}"` : ''}>${
      Object.entries(fields).map(([tag, value]) => `<${tag}>${value}</${tag}>`).join('')}</root>`);
  };
  const cipher = (kind, key, data) => {
    const made = crypto[kind]('aes-128-ecb', key, null).setAutoPadding(false);
    return Buffer.concat([made.update(data), made.final()]);
  };

  const serve = (secure) => async (request, response) => {
    const url = new URL(request.url, 'http://pc');
    const query = url.searchParams;
    pc.asked.push(`${secure ? 'https' : 'http'} ${url.pathname}${query.get('phrase') ? ` ${query.get('phrase')}` : ''}`);
    if (secure) {
      const shown = request.socket.getPeerCertificate().raw;
      // Sunshine up to 2026.914 only lets in who it has once.
      if (pc.paired.filter((client) => shown && new crypto.X509Certificate(client.certificate).raw.equals(shown)).length !== 1) {
        answer(response, {}, 401, 'The client is not authorized. Certificate verification failed.');
        return;
      }
    }
    if (url.pathname === '/serverinfo') {
      answer(response, { hostname: name, uniqueid: uid, HttpsPort: pc.securePort, PairStatus: secure ? 1 : 0, currentgame: pc.game });
      return;
    }
    if (url.pathname === '/applist' && secure) {
      response.end(`<?xml version="1.0" encoding="utf-8"?>\n<root status_code="200">${pc.games.map(({ id, title }) => (
        `<App><IsHdrSupported>0</IsHdrSupported><AppTitle>${title}</AppTitle><ID>${id}</ID></App>`)).join('')}</root>`);
      return;
    }
    if (url.pathname === '/appasset' && secure) {
      const asked = pc.games.find(({ id }) => id === Number(query.get('appid')));
      response.statusCode = asked?.picture ? 200 : 404;
      response.end(asked?.picture);
      return;
    }
    if (url.pathname === '/cancel' && secure) {
      pc.game = pc.closes ? 0 : pc.game;
      answer(response, { cancel: 1 });
      return;
    }
    if (url.pathname !== '/pair') {
      response.statusCode = 404;
      answer(response, {}, 404);
      return;
    }
    const id = query.get('uniqueid');
    if (query.get('phrase') === 'pairchallenge') {
      answer(response, { paired: 1 });
      return;
    }
    if (query.get('phrase') === 'getservercert') {
      if (sessions.has(id)) {
        answer(response, { paired: 0 }, 409, 'A pairing session with this uniqueid already exists');
        return;
      }
      const session = { certificate: Buffer.from(query.get('clientcert'), 'hex').toString('latin1'), name: query.get('devicename') };
      sessions.set(id, session);
      pc.waiting = session;
      const pin = await typed;
      if (pin === null) {
        sessions.delete(id);
        answer(response, { paired: 0 }, 400, 'Pairing request cancelled by operator');
        return;
      }
      session.key = sha256(Buffer.concat([Buffer.from(query.get('salt'), 'hex'), Buffer.from(pin)])).subarray(0, 16);
      answer(response, { paired: 1, plaincert: Buffer.from(own.certificate, 'latin1').toString('hex') });
      return;
    }
    const session = sessions.get(id);
    if (!session) {
      answer(response, {}, 400, 'Invalid uniqueid');
      return;
    }
    if (query.has('clientchallenge')) {
      session.secret = crypto.randomBytes(16);
      session.challenge = crypto.randomBytes(16);
      const theirs = cipher('createDecipheriv', session.key, Buffer.from(query.get('clientchallenge'), 'hex'));
      const proof = sha256(Buffer.concat([theirs, own.signature, session.secret]));
      answer(response, { paired: 1, challengeresponse: cipher('createCipheriv', session.key, Buffer.concat([proof, session.challenge])).toString('hex') });
    } else if (query.has('serverchallengeresp')) {
      session.proof = cipher('createDecipheriv', session.key, Buffer.from(query.get('serverchallengeresp'), 'hex'));
      const signed = crypto.sign('sha256', session.secret, own.key);
      answer(response, { paired: 1, pairingsecret: Buffer.concat([session.secret, signed]).toString('hex') });
    } else {
      sessions.delete(id);
      const data = Buffer.from(query.get('clientpairingsecret'), 'hex');
      if (data.length <= 16) {
        pc.gaveUp = true;
        answer(response, { paired: 0 }, 400, 'Client pairing secret too short');
        return;
      }
      const secret = data.subarray(0, 16);
      const good = session.proof.equals(sha256(Buffer.concat([session.challenge, clientSignature, secret])))
        && crypto.verify('sha256', secret, new crypto.X509Certificate(session.certificate).publicKey, data.subarray(16));
      if (good) {
        pc.paired.push(session);
      }
      answer(response, { paired: good ? 1 : 0 });
    }
  };

  const plain = http.createServer(serve(false));
  const secure = https.createServer({ cert: own.certificate, key: own.key, requestCert: true, rejectUnauthorized: false }, serve(true));
  await Promise.all([[plain, port], [secure, 0]].map(([server, on]) => new Promise((done, failed) => {
    server.once('error', failed);
    server.listen(on, address, done);
  })));
  pc.port = plain.address().port;
  pc.securePort = secure.address().port;
  pc.stop = () => {
    plain.closeAllConnections();
    secure.closeAllConnections();
    return Promise.all([plain, secure].map((server) => new Promise((done) => server.close(done))));
  };
  return pc;
};
