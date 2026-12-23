'use strict';

// Tests for the pairing client: the parts that decide what is waiting, what
// the engine is sent, and what a refusal means. The HTTP calls themselves are
// covered by the shape assertions at the end, which run against a closed port.
//   node app/test/pairing.test.js
const assert = require('node:assert');

const pairing = require('../src/main/pairing');

// ---- what counts as a pending request ----

// The engine answers {"pairings": [...]}; ids are what approval needs, so an
// entry without one is dropped rather than shown as a row that cannot work.
assert.deepStrictEqual(
  pairing.parsePairings({
    pairings: [
      { id: 'a1', name: 'Steam Deck', address: '192.168.1.9' },
      { id: 2, name: '  ' },
      { name: 'no id' },
      'not an object',
    ],
  }),
  [
    { id: 'a1', name: 'Steam Deck', address: '192.168.1.9', pin: null },
    { id: '2', name: 'Unknown device', address: null, pin: null },
  ],
);

// A build that reveals the PIN lets a trusted device skip the question.
assert.deepStrictEqual(
  pairing.parsePairings({ pairings: [{ id: 'x', name: 'Deck', address: '10.0.0.2', pin: '1234' }] }),
  [{ id: 'x', name: 'Deck', address: '10.0.0.2', pin: '1234' }],
);

// Anything that is not the list reads as nothing waiting, never as a crash.
assert.deepStrictEqual(pairing.parsePairings(null), []);
assert.deepStrictEqual(pairing.parsePairings({}), []);
assert.deepStrictEqual(pairing.parsePairings({ pairings: 'nope' }), []);

// ---- the credentials the engine expects ----

// Basic auth, exactly as the Web UI sends it; no account means no header, and
// the callers treat that as "not paired yet" rather than sending a blank one.
assert.strictEqual(pairing.authHeader(null), null);
assert.strictEqual(pairing.authHeader({}), null);
assert.strictEqual(
  pairing.authHeader({ username: 'solstice', password: 'pa55' }),
  `Basic ${Buffer.from('solstice:pa55', 'utf8').toString('base64')}`,
);

// ---- what happens when nothing is listening ----

(async () => {
  // Nothing runs on this port: every call must answer, not throw, which is
  // what the host screen relies on when the engine is stopped.
  const none = await pairing.pending(null, 47990);
  assert.strictEqual(none.ok, false);
  assert.strictEqual(none.error, 'unauthorized');
  assert.deepStrictEqual(none.pending, []);

  const refused = await pairing.pending({ username: 'u', password: 'p' }, 1);
  assert.strictEqual(refused.ok, false);
  assert.ok(['unreachable', 'timeout'].includes(refused.error), `unexpected ${refused.error}`);
  assert.deepStrictEqual(refused.pending, []);

  const approved = await pairing.approve({ username: 'u', password: 'p' }, 1, {
    pairingId: 'x', pin: '1234', name: 'Deck',
  });
  assert.strictEqual(approved.ok, false);
  assert.ok(approved.message);

  const cancelled = await pairing.cancel({ username: 'u', password: 'p' }, 1, 'x');
  assert.strictEqual(cancelled.ok, false);

  // Unpairing is answered the same way as the other calls: a closed port
  // returns a result the host screen can show, not an exception.
  const unpaired = await pairing.unpair({ username: 'u', password: 'p' }, 1, 'uuid-1');
  assert.strictEqual(unpaired.ok, false);
  assert.ok(unpaired.message);

  // Of a Deck that is there more than once only the newest stays.
  const server = require('node:https').createServer(require('./fake-pc').identity(), (request, response) => {
    let text = '';
    request.on('data', (chunk) => { text += chunk; });
    request.on('end', () => {
      if (request.method === 'POST') {
        dropped.push([request.url, JSON.parse(text).uuid]);
      }
      response.end('{"status":true,"csrf_token":"t"}');
    });
  });
  const dropped = [];
  await new Promise((done) => server.listen(0, '127.0.0.1', done));
  const devices = [
    { uuid: 'a-1', cert: 'A\nA' }, { uuid: 'b-1', cert: 'B' }, { uuid: 'a-2', cert: 'A\r\nA\n' }, { uuid: 'c' }, null, { uuid: 'a-3', cert: 'AA' },
  ];
  assert.strictEqual(await pairing.dropDoubles({ username: 'u', password: 'p' }, server.address().port, devices), 2);
  assert.deepStrictEqual(dropped, [['/api/clients/unpair', 'a-1'], ['/api/clients/unpair', 'a-2']]);
  assert.strictEqual(await pairing.dropDoubles({ username: 'u', password: 'p' }, 1, devices.slice(0, 2)), 0);
  server.close();

  console.log('pairing tests passed');
})();
