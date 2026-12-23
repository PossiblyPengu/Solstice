'use strict';

// Tests for waking the PC: the packet itself, how a typed MAC address is read,
// and what happens when the machine comes back slowly - or never.
//   node app/test/wake.test.js
const assert = require('node:assert');

const wake = require('../src/main/wake');

// ---- reading what the user typed ----

// The same address, however it was written.
assert.strictEqual(wake.normalizeMac('3C:7C:3F:1A:2B:9D'), '3C:7C:3F:1A:2B:9D');
assert.strictEqual(wake.normalizeMac('3c-7c-3f-1a-2b-9d'), '3C:7C:3F:1A:2B:9D');
assert.strictEqual(wake.normalizeMac('3c7c3f1a2b9d'), '3C:7C:3F:1A:2B:9D');
assert.strictEqual(wake.normalizeMac(' 3C 7C 3F 1A 2B 9D '), '3C:7C:3F:1A:2B:9D');

// Anything that is not six pairs of hex digits is not an address: a mistyped
// one must not be saved and then silently fail at wake time.
assert.strictEqual(wake.normalizeMac(''), null);
assert.strictEqual(wake.normalizeMac(null), null);
assert.strictEqual(wake.normalizeMac('3C:7C:3F:1A:2B'), null);
assert.strictEqual(wake.normalizeMac('3C:7C:3F:1A:2B:9D:11'), null);
assert.strictEqual(wake.normalizeMac('ZZ:7C:3F:1A:2B:9D'), null);
assert.strictEqual(wake.normalizeMac('00:00:00:00:00:00'), null, 'an all-zero address is not a device');

// ---- the packet ----

// Six 0xFF bytes, then the address sixteen times: 102 bytes in all.
const packet = wake.magicPacket('3C:7C:3F:1A:2B:9D');
assert.ok(Buffer.isBuffer(packet));
assert.strictEqual(packet.length, 102);
assert.deepStrictEqual([...packet.subarray(0, 6)], [255, 255, 255, 255, 255, 255]);

const address = Buffer.from('3C7C3F1A2B9D', 'hex');
for (let copy = 0; copy < 16; copy += 1) {
  const slice = packet.subarray(6 + copy * 6, 6 + (copy + 1) * 6);
  assert.deepStrictEqual([...slice], [...address], `copy ${copy} is the address`);
}

assert.strictEqual(wake.magicPacket('nonsense'), null);

// ---- where it is sent ----

// Both the limited broadcast address and the PC's own subnet: routers often
// drop one of the two, and either is enough on a home network.
assert.deepStrictEqual(
  wake.broadcastAddresses('192.168.1.20'),
  ['255.255.255.255', '192.168.1.255'],
);
assert.deepStrictEqual(wake.broadcastAddresses('10.0.0.5'), ['255.255.255.255', '10.0.0.255']);
// A hostname gives no subnet to derive, so only the broadcast address is used.
assert.deepStrictEqual(wake.broadcastAddresses('desktop.local'), ['255.255.255.255']);
assert.deepStrictEqual(wake.broadcastAddresses(''), ['255.255.255.255']);

// ---- waking and waiting ----

(async () => {
  // Nothing is broadcast: `send` stands in for the packet, so the waiting is
  // what these cases exercise.
  const sent = async () => ({ ok: true });

  // A PC that is already awake answers on the first check.
  let probes = 0;
  const quick = await wake.wakeAndWait({
    mac: '3c7c3f1a2b9d',
    address: '192.168.1.20',
    probe: async () => { probes += 1; return true; },
    sleep: async () => {},
    send: sent,
  });
  assert.deepStrictEqual(quick, { ok: true, online: true });
  assert.strictEqual(probes, 1);

  // A machine that takes a few seconds: the wait keeps asking until it
  // answers, rather than giving up at the first miss.
  let attempts = 0;
  const slow = await wake.wakeAndWait({
    mac: '3c7c3f1a2b9d',
    address: '192.168.1.20',
    probe: async () => { attempts += 1; return attempts >= 3; },
    waitSeconds: 30,
    intervalSeconds: 3,
    sleep: async () => {},
    send: sent,
  });
  assert.deepStrictEqual(slow, { ok: true, online: true });
  assert.strictEqual(attempts, 3);

  // A machine that never comes back ends the wait and says plainly why it
  // might not have: the message is the part the user acts on.
  let checks = 0;
  const never = await wake.wakeAndWait({
    mac: '3c7c3f1a2b9d',
    address: '192.168.1.20',
    probe: async () => { checks += 1; return false; },
    waitSeconds: 6,
    intervalSeconds: 3,
    sleep: async () => {},
    send: sent,
  });
  assert.strictEqual(never.ok, false);
  assert.strictEqual(never.online, false);
  assert.strictEqual(checks, 2, 'two checks in six seconds');
  assert.match(never.message, /did not answer/);
  assert.match(never.message, /BIOS/);

  // A packet that could not be sent is reported instead of waiting for a PC
  // that was never woken.
  const unsent = await wake.wakeAndWait({
    mac: '3c7c3f1a2b9d',
    address: '192.168.1.20',
    probe: async () => true,
    sleep: async () => {},
    send: async () => ({ ok: false, message: 'No route to host.' }),
  });
  assert.strictEqual(unsent.ok, false);
  assert.strictEqual(unsent.message, 'No route to host.');

  // No address to wake is refused before anything is sent.
  const none = await wake.wakeAndWait({
    mac: '',
    address: '192.168.1.20',
    probe: async () => true,
    sleep: async () => {},
  });
  assert.strictEqual(none.ok, false);
  assert.match(none.message, /MAC address/);

  console.log('wake tests passed');
})();
