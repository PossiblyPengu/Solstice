'use strict';

// Tests for the connection test: a PC that answers reports the handshake in
// milliseconds, and one that does not gets a plain next step rather than a
// bare failure.
//   node app/test/connection.test.js
const assert = require('node:assert');

const { checkConnection } = require('../src/main/connection');

(async () => {
  const fast = await checkConnection({
    address: '192.168.1.20',
    probe: async (address) => address === '192.168.1.20',
    rtt: async () => 12,
  });
  assert.strictEqual(fast.ok, true);
  assert.strictEqual(fast.online, true);
  assert.strictEqual(fast.ms, 12);
  assert.match(fast.message, /12 ms/);

  const slow = await checkConnection({
    address: '192.168.1.20',
    probe: async () => true,
    rtt: async () => 434,
  });
  assert.strictEqual(slow.ok, true);
  assert.strictEqual(slow.ms, 434);

  const answeredByRttOnly = await checkConnection({
    address: '192.168.1.20',
    probe: async () => false,
    rtt: async () => 5,
  });
  assert.strictEqual(answeredByRttOnly.ok, true);
  assert.strictEqual(answeredByRttOnly.ms, 5);

  const offline = await checkConnection({
    address: '192.168.1.20',
    probe: async () => false,
    rtt: async () => null,
  });
  assert.strictEqual(offline.ok, false);
  assert.strictEqual(offline.online, false);
  assert.strictEqual(offline.ms, null);
  assert.match(offline.message, /host engine is running/);
  assert.match(offline.message, /firewall/);
  assert.match(offline.message, /address/);

  console.log('connection tests passed');
})().catch((error) => {
  console.error(error);
  process.exit(1);
});
