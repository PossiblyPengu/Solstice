'use strict';

// The host's half of pairing: the engine exposes the pairing requests clients
// open, and takes the PIN that completes one. Talking to it directly is what
// lets Solstice pair a Deck from its own window instead of sending the user to
// a browser tab. host.js uses the same `request` for the games and settings.
//
// The engine serves the Web UI on localhost with its own self-signed
// certificate, so the certificate is not verified - the connection never
// leaves the machine - and the credentials Solstice created are sent as Basic
// auth, exactly as the engine expects.

const https = require('node:https');

const TIMEOUT_MS = 5000;
// Approving runs the whole cryptographic handshake with the client, which is
// slower than reading a list.
const APPROVE_TIMEOUT_MS = 20000;

function authHeader(credentials) {
  if (!credentials || !credentials.username || !credentials.password) {
    return null;
  }
  return `Basic ${Buffer.from(`${credentials.username}:${credentials.password}`, 'utf8').toString('base64')}`;
}

// The engine answers {"pairings": [...]}; anything else is treated as nothing
// rather than trusted into the list.
function parsePairings(payload) {
  const list = payload && Array.isArray(payload.pairings) ? payload.pairings : [];
  return list
    .filter((entry) => entry && typeof entry === 'object' && entry.id)
    .map((entry) => ({
      id: String(entry.id),
      name: typeof entry.name === 'string' && entry.name.trim() ? entry.name.trim() : 'Unknown device',
      address: typeof entry.address === 'string' ? entry.address : null,
      // Some engine builds include the PIN the client sent; when they do, a
      // trusted device can be approved without anyone typing it.
      pin: typeof entry.pin === 'string' ? entry.pin : null,
    }));
}

function request({ path, method = 'GET', body, credentials, port }) {
  return new Promise((resolve) => {
    const auth = authHeader(credentials);
    if (!auth) {
      resolve({ ok: false, error: 'unauthorized', message: 'No Web UI account yet.' });
      return;
    }

    const payload = body ? JSON.stringify(body) : null;
    let req;
    try {
      req = https.request({
        host: '127.0.0.1',
        port,
        path,
        method,
        rejectUnauthorized: false,
        timeout: method === 'POST' ? APPROVE_TIMEOUT_MS : TIMEOUT_MS,
        headers: {
          'User-Agent': 'solstice',
          Accept: 'application/json, */*; q=0.01',
          Authorization: auth,
          ...(payload ? { 'Content-Type': 'application/json', 'Content-Length': Buffer.byteLength(payload) } : {}),
        },
      }, (res) => {
        let text = '';
        res.setEncoding('utf8');
        res.on('data', (chunk) => { text += chunk; });
        res.on('end', () => {
          let parsed = null;
          try {
            parsed = JSON.parse(text);
          } catch {
            parsed = null;
          }
          if (res.statusCode === 401) {
            resolve({ ok: false, error: 'unauthorized', message: 'The Web UI account was refused.' });
            return;
          }
          if (res.statusCode < 200 || res.statusCode >= 300) {
            const reason = typeof parsed?.error === 'string' ? `: ${parsed.error}` : '.';
            resolve({ ok: false, error: 'http', message: `The host answered ${res.statusCode}${reason}` });
            return;
          }
          resolve({ ok: true, data: parsed });
        });
      });
    } catch (error) {
      resolve({ ok: false, error: 'unreachable', message: error.message });
      return;
    }

    req.on('timeout', () => {
      req.destroy();
      resolve({ ok: false, error: 'timeout', message: 'The host did not answer in time.' });
    });
    req.on('error', (error) => {
      resolve({
        ok: false,
        error: 'unreachable',
        message: error.code === 'ECONNREFUSED'
          ? 'The host is not running.'
          : error.message,
      });
    });

    if (payload) {
      req.write(payload);
    }
    req.end();
  });
}

function pending(credentials, port) {
  return request({ path: '/api/pin', credentials, port }).then((result) => (
    result.ok
      ? { ok: true, pending: parsePairings(result.data) }
      : { ok: false, message: result.message, error: result.error, pending: [] }
  ));
}

function approve(credentials, port, { pairingId, pin, name }) {
  return request({
    path: '/api/pin',
    method: 'POST',
    credentials,
    port,
    body: { pairing_id: pairingId, pin, name },
  }).then((result) => {
    if (!result.ok) {
      return { ok: false, message: result.message, error: result.error };
    }
    if (result.data && result.data.status === true) {
      return { ok: true };
    }
    return { ok: false, message: 'The PIN did not match, or the Deck gave up waiting.' };
  });
}

function cancel(credentials, port, pairingId) {
  return request({
    path: '/api/pin',
    method: 'DELETE',
    credentials,
    port,
    body: { pairing_id: pairingId },
  }).then((result) => ({ ok: result.ok, message: result.message }));
}

// Removing a paired device is the engine's own clients API. The body is the
// device's uuid, so the engine can tell exactly which pairing to forget.
function unpair(credentials, port, uuid) {
  return request({
    path: '/api/clients/unpair',
    method: 'POST',
    credentials,
    port,
    body: { uuid },
  }).then((result) => ({ ok: result.ok, message: result.message, error: result.error }));
}

// A Deck that pairs again is added again by Sunshine up to 2026.914, which then
// turns it away because it is there twice. The newest of each stays. `devices`
// is the list in the engine's state file, in the order they were paired.
async function dropDoubles(credentials, port, devices) {
  const plain = (certificate) => String(certificate || '').replace(/\s+/g, '');
  const newest = new Map(devices.filter((device) => device?.cert).map((device) => [plain(device.cert), device]));
  const older = devices.filter((device) => device?.cert && device.uuid && newest.get(plain(device.cert)) !== device);
  for (const device of older) {
    await unpair(credentials, port, device.uuid);
  }
  return older.length;
}

module.exports = { dropDoubles, request, authHeader, parsePairings, pending, approve, cancel, unpair };
