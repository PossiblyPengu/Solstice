'use strict';

// Talking to a PC the way the engine does, for what the engine only does with
// a window of its own on the screen: pairing with a PC, closing the game that
// is open there, and fetching the pictures of its games.
//
// Pairing proves to both sides that the same PIN was typed on the PC as is
// shown here, and leaves each with the other's certificate. The PIN never goes
// over the network: it makes a key, and each side has to show it has that key.
// This is the handshake of moonlight-qt's nvpairingmanager.cpp, and what
// Sunshine's nvhttp.cpp answers.
const crypto = require('node:crypto');
const http = require('node:http');
const https = require('node:https');
const discover = require('./discover');

const REQUEST_MS = 10000;
const CLOSE_GAME_MS = 30000;
const MAX_ANSWER = 1024 * 1024;
const MAX_PICTURE = 24 * 1024 * 1024;
// How long a PC gets to sort out a Deck it knew already; see the end of pair().
const SETTLE_MS = 8000;

class Refused extends Error {}

const sha256 = (...parts) => crypto.createHash('sha256').update(Buffer.concat(parts)).digest();

// Blocks of sixteen bytes, one by one: the handshake only ever sends random
// bytes and hashes this way.
function aes(kind, key, data) {
  const cipher = crypto[kind === 'encrypt' ? 'createCipheriv' : 'createDecipheriv']('aes-128-ecb', key, null);
  cipher.setAutoPadding(false);
  return Buffer.concat([cipher.update(data), cipher.final()]);
}

// One value of a certificate's encoding: where it starts and ends.
function derValue(der, at) {
  let length = der[at + 1];
  let start = at + 2;
  if (length & 0x80) {
    const size = length & 0x7f;
    length = der.readUIntBE(start, size);
    start += size;
  }
  return { start, end: start + length };
}

// The signature on a certificate, its third and last part.
function signatureOf(pem) {
  const der = new crypto.X509Certificate(pem).raw;
  const body = derValue(der, derValue(der, 0).start);
  const algorithm = derValue(der, body.end);
  const signature = derValue(der, algorithm.end);
  // The first byte says how many bits of the last one do not count: none.
  return der.subarray(signature.start + 1, signature.end);
}

// Get something from the PC. With `trusted` it goes over the encrypted port,
// where this machine shows its certificate and the PC has to be the one that
// certificate belongs to.
function get({ address, port, path, query = {}, trusted = null, identity, timeoutMs = REQUEST_MS, signal, limit = MAX_ANSWER }) {
  const search = new URLSearchParams(query);
  search.append('uuid', crypto.randomUUID().replaceAll('-', ''));
  const options = { host: address, port, path: `/${path}?${search}`, agent: false, signal };
  return new Promise((resolve, reject) => {
    const answered = (response) => {
      const chunks = [];
      let size = 0;
      response.on('data', (chunk) => {
        chunks.push(chunk);
        size += chunk.length;
        if (size > limit) {
          request.destroy(new Error('The answer is too long'));
        }
      });
      response.on('end', () => resolve({ status: response.statusCode, body: Buffer.concat(chunks) }));
      response.on('error', reject);
    };
    const request = trusted
      ? https.get({ ...options, cert: identity.certificate, key: identity.key, rejectUnauthorized: false }, answered)
      : http.get(options, answered);
    if (trusted) {
      const expected = new crypto.X509Certificate(trusted).raw;
      request.on('socket', (socket) => socket.once('secureConnect', () => {
        if (!socket.getPeerCertificate().raw?.equals(expected)) {
          request.destroy(new Error('Another PC answers at this address'));
        }
      }));
    }
    if (timeoutMs) {
      request.setTimeout(timeoutMs, () => request.destroy(new Error('No answer in time')));
    }
    request.on('error', reject);
  });
}

// Ask it something it answers with yes or no, and get the answer's text.
async function ask(options) {
  const { status, body } = await get(options);
  const text = body.toString('utf8');
  const code = Number(/<root\b[^>]*\bstatus_code="(\d+)"/.exec(text)?.[1]);
  if (code === 200) {
    return text;
  }
  throw new Refused(/<root\b[^>]*\bstatus_message="([^"]*)"/.exec(text)?.[1] || `HTTP ${code || status}`);
}

// ---- pairing ------------------------------------------------------------

const PAIR_MESSAGES = {
  unreachable: 'The PC does not answer. Make sure Solstice is running on it.',
  denied: 'The PC turned the request down.',
  expired: 'Nobody typed the PIN on the PC in time.',
  busy: 'The PC is still busy with an earlier request. Try again in a few minutes.',
  pin: 'The PIN typed on the PC was not the one shown here.',
  twice: 'The PC knew this Deck already, and now turns it away. On the PC, unpair it under Devices, then pair again.',
  failed: 'The PC did not finish the pairing.',
};

const refusal = (text) => {
  if (/cancel/i.test(text)) {
    return 'denied';
  }
  return /expired/i.test(text) ? 'expired' : /exists|too many/i.test(text) ? 'busy' : 'failed';
};

/**
 * Pair with a PC. It waits for as long as the PC keeps the request open, which
 * is until somebody types the PIN there.
 *
 * Resolves to { ok, computer } with what the engine has to remember, or to
 * { ok: false, reason, message, detail }.
 */
async function pair({ address, pin, identity, name = 'Steam Deck', port = discover.HOST_PORT, signal, settleMs = SETTLE_MS }) {
  const failed = (reason, detail) => ({ ok: false, reason, message: PAIR_MESSAGES[reason], detail });
  const info = await discover.identify(address, { timeoutMs: 5000, port });
  if (!info) {
    return failed('unreachable', 'no answer to /serverinfo');
  }

  // Only names this attempt, so one that was given up here does not stand in
  // the way of the next.
  const uniqueid = crypto.randomBytes(8).toString('hex');
  const step = (query, options) => ask({
    address,
    port,
    path: 'pair',
    query: { uniqueid, devicename: name, updateState: 1, ...query },
    identity,
    signal,
    ...options,
  });
  const accepted = (answer, what) => {
    if (discover.xmlValue(answer, 'paired') !== '1') {
      throw new Refused(`refused at ${what}`);
    }
    return answer;
  };
  const bytes = (answer, tag) => Buffer.from(discover.xmlValue(answer, tag), 'hex');

  const salt = crypto.randomBytes(16);
  const key = sha256(salt, Buffer.from(pin, 'utf8')).subarray(0, 16);
  let started = false;
  try {
    // The PC answers this one when the PIN is typed there.
    const opened = accepted(await step({
      phrase: 'getservercert',
      salt: salt.toString('hex'),
      clientcert: Buffer.from(identity.certificate, 'latin1').toString('hex'),
    }, { timeoutMs: 0 }), 'the first step');
    const certificate = bytes(opened, 'plaincert').toString('latin1');
    if (!certificate) {
      return failed('busy', 'no certificate in the answer');
    }
    started = true;

    const challenge = crypto.randomBytes(16);
    const challenged = accepted(await step({
      clientchallenge: aes('encrypt', key, challenge).toString('hex'),
    }), 'the challenge');
    const response = aes('decrypt', key, bytes(challenged, 'challengeresponse'));
    if (response.length < 48) {
      throw new Error('the answer to the challenge is too short');
    }
    const proof = response.subarray(0, 32);
    const theirChallenge = response.subarray(32, 48);

    const secret = crypto.randomBytes(16);
    const answered = accepted(await step({
      serverchallengeresp: aes('encrypt', key, sha256(theirChallenge, signatureOf(identity.certificate), secret)).toString('hex'),
    }), 'the answer to its challenge');
    const theirs = bytes(answered, 'pairingsecret');
    const theirSecret = theirs.subarray(0, 16);
    if (theirs.length <= 16 || !crypto.verify('sha256', theirSecret, new crypto.X509Certificate(certificate).publicKey, theirs.subarray(16))) {
      throw new Error('the PC could not prove that the certificate is its own');
    }
    if (!sha256(challenge, signatureOf(certificate), theirSecret).equals(proof)) {
      await step({ clientpairingsecret: '00' }).catch(() => {});
      return failed('pin', 'the PIN did not match');
    }

    accepted(await step({
      clientpairingsecret: Buffer.concat([secret, crypto.sign('sha256', secret, identity.key)]).toString('hex'),
    }), 'the last step');
    // From here on the PC knows this machine: that has to hold where it counts.
    // A Sunshine that knew it before now has it twice, and then lets it in not
    // at all. Solstice on the PC takes the older one off, a moment from now.
    const settled = Date.now() + settleMs;
    while (!await knows({ address, info, identity, certificate, signal })) {
      if (Date.now() > settled || signal?.aborted) {
        return failed('twice', 'paired, but turned away on the encrypted port');
      }
      await new Promise((done) => setTimeout(done, 400));
    }
    return { ok: true, computer: { address, port, uid: info.uid, name: info.name, certificate } };
  } catch (error) {
    if (started && !signal?.aborted) {
      // Something the PC cannot accept, so its side ends now as well instead
      // of leaving whoever typed the PIN waiting.
      await step({ clientpairingsecret: '00' }).catch(() => {});
    }
    const reason = error instanceof Refused ? refusal(error.message) : started ? 'failed' : 'unreachable';
    return failed(reason, error.message);
  }
}

// Whether the PC lets this machine in: true, or false when it says no. A PC
// that cannot be asked is an error.
async function knows({ address, info, identity, certificate, signal }) {
  try {
    const answer = await ask({
      address,
      port: info.securePort,
      path: 'pair',
      query: { uniqueid: crypto.randomBytes(8).toString('hex'), phrase: 'pairchallenge' },
      trusted: certificate,
      identity,
      signal,
    });
    return discover.xmlValue(answer, 'paired') === '1';
  } catch (error) {
    if (error instanceof Refused) {
      return false;
    }
    throw error;
  }
}

// ---- the games ----------------------------------------------------------

// What the PC offers: [{ id, name }]. A game's id changes with its picture.
async function games({ address, info, identity, certificate }) {
  const answer = await ask({ address, port: info.securePort, path: 'applist', trusted: certificate, identity });
  return [...answer.matchAll(/<App>([\s\S]*?)<\/App>/g)]
    .map(([, app]) => ({ id: Number(discover.xmlValue(app, 'ID')), name: discover.xmlValue(app, 'AppTitle').trim() }))
    .filter((game) => Number.isSafeInteger(game.id) && game.id > 0 && game.name);
}

// A game's picture as the PC has it, or null when it has none to give.
async function picture({ address, info, identity, certificate, id }) {
  const { status, body } = await get({
    address,
    port: info.securePort,
    path: 'appasset',
    query: { appid: id, AssetType: 2, AssetIdx: 0 },
    trusted: certificate,
    identity,
    limit: MAX_PICTURE,
  });
  return status === 200 && body.length ? body : null;
}

// ---- closing the game ---------------------------------------------------

// Ask a paired PC to close the game that is open on it. `info` is what the PC
// says it is, from discover.identify().
async function closeGame({ address, info, identity, certificate, port = discover.HOST_PORT }) {
  try {
    await ask({
      address,
      port: info.securePort,
      path: 'cancel',
      query: { uniqueid: crypto.randomBytes(8).toString('hex') },
      trusted: certificate,
      identity,
      timeoutMs: CLOSE_GAME_MS,
    });
  } catch (error) {
    return { ok: false, message: 'The PC did not close the game.', detail: error.message };
  }
  // A PC can say yes and still have the game open.
  const after = await discover.identify(address, { timeoutMs: 5000, port });
  return after?.game
    ? { ok: false, message: 'The PC did not close the game.', detail: 'it is still open' }
    : { ok: true };
}

module.exports = { pair, knows, games, picture, closeGame, signatureOf };
