'use strict';

// Tests for finding PCs on the network: the mDNS question and what is made of
// the answers, the PC's own description of itself, which addresses a sweep
// asks, and how a search is set against the saved PCs. Nothing is sent to a
// real network.
//   node app/test/discover.test.js
const assert = require('node:assert');
const fs = require('node:fs');
const http = require('node:http');
const os = require('node:os');
const path = require('node:path');

const Module = require('node:module');
const stubPath = require.resolve('./electron-stub.js');
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request, ...rest) {
  return request === 'electron' ? stubPath : resolve.call(this, request, ...rest);
};
// A settings folder of this test's own, so nothing saved by another run counts.
const userData = fs.mkdtempSync(path.join(os.tmpdir(), 'solstice-discover-'));
require('./electron-stub.js').app.getPath = () => userData;

const discover = require('../src/main/discover');
const config = require('../src/main/config');

// ---- the question ----

const query = discover.buildQuery();
assert.strictEqual(query.readUInt16BE(4), 1, 'one question');
assert.strictEqual(query.toString('latin1', 12), '\x09_nvstream\x04_tcp\x05local\x00\x00\x0c\x00\x01');

// ---- the answers ----

const name = (text) => Buffer.concat([
  ...text.split('.').map((label) => Buffer.concat([Buffer.from([label.length]), Buffer.from(label)])),
  Buffer.from([0]),
]);
const record = (owner, type, data, ttl = 120) => {
  const fixed = Buffer.alloc(10);
  fixed.writeUInt16BE(type, 0);
  fixed.writeUInt16BE(0x8001, 2);
  fixed.writeUInt32BE(ttl, 4);
  fixed.writeUInt16BE(data.length, 8);
  return Buffer.concat([owner, fixed, data]);
};
const answer = (records, flags = 0x8400) => {
  const header = Buffer.alloc(12);
  header.writeUInt16BE(flags, 2);
  header.writeUInt16BE(records.length, 6);
  return Buffer.concat([header, ...records]);
};
const service = name('_nvstream._tcp.local');
const pointer = Buffer.from([0xc0, 12]); // back to the first record's name
const instance = Buffer.concat([Buffer.from([4]), Buffer.from('DESK'), pointer]);
const lan = record(name('desk.local'), 1, Buffer.from([192, 168, 1, 20]));

assert.deepStrictEqual(discover.parseAnswer(answer([record(service, 12, instance), lan])), ['192.168.1.20']);
// Without an address the answer still counts: its sender is the address.
assert.deepStrictEqual(discover.parseAnswer(answer([record(service, 12, instance)])), []);
// Names are matched whatever their case, and through a pointer.
assert.deepStrictEqual(
  discover.parseAnswer(answer([record(name('_NVSTREAM._tcp.local'), 12, instance), record(pointer, 12, instance)])),
  [],
);
// Another device's service, a PC saying goodbye, and a question are not PCs.
assert.strictEqual(discover.parseAnswer(answer([record(name('_ipp._tcp.local'), 12, instance), lan])), null);
assert.strictEqual(discover.parseAnswer(answer([record(service, 12, instance, 0), lan])), null);
assert.strictEqual(discover.parseAnswer(query), null);
// Damaged or crafted packets are ignored: cut short anywhere, a pointer to
// itself, a pointer forwards, a record longer than the packet.
const whole = answer([record(service, 12, instance), lan]);
for (let length = 0; length < whole.length; length += 1) {
  assert.strictEqual(discover.parseAnswer(whole.subarray(0, length)), null, `cut at ${length}`);
}
assert.strictEqual(discover.parseAnswer(answer([record(Buffer.from([0xc0, 12]), 12, instance)])), null);
assert.strictEqual(discover.parseAnswer(answer([record(Buffer.from([0xc0, 40]), 12, instance)])), null);

// ---- the PC's description of itself ----

const serverInfo = (uid, hostname) => `<?xml version="1.0" encoding="utf-8"?>
<root status_code="200"><hostname>${hostname}</hostname><appversion>7.1.431.-1</appversion>
<uniqueid>${uid}</uniqueid><mac>00:00:00:00:00:00</mac></root>`;

assert.deepStrictEqual(discover.parseServerInfo(serverInfo('ID-1', 'Tom &amp; Jo&apos;s PC')), { uid: 'ID-1', name: 'Tom & Jo\'s PC', game: 0, securePort: 47984 });
assert.strictEqual(
  discover.parseServerInfo(serverInfo('ID-1', 'Desk').replace('</root>', '<currentgame>881448767</currentgame></root>')).game,
  881448767,
);
assert.strictEqual(
  discover.parseServerInfo(serverInfo('ID-1', 'Desk').replace('</root>', '<HttpsPort>48010</HttpsPort></root>')).securePort,
  48010,
);
assert.strictEqual(discover.parseServerInfo('<root status_code="404"><uniqueid>x</uniqueid></root>'), null);
assert.strictEqual(discover.parseServerInfo('<html>A router</html>'), null);
assert.strictEqual(discover.parseServerInfo(serverInfo('', 'No id')), null);

// ---- the addresses of a sweep ----

const home = [{ address: '192.168.1.7', netmask: '255.255.255.0' }];
const around = discover.subnetAddresses(home);
assert.strictEqual(around.length, 253);
assert.ok(around.includes('192.168.1.1') && around.includes('192.168.1.254'));
assert.ok(!around.includes('192.168.1.7') && !around.includes('192.168.1.0') && !around.includes('192.168.1.255'));
// A large network is not walked end to end, a small one is not left.
const large = discover.subnetAddresses([{ address: '10.20.30.40', netmask: '255.0.0.0' }]);
assert.strictEqual(large.length, 253);
assert.ok(large.every((address) => address.startsWith('10.20.30.')));
assert.deepStrictEqual(
  discover.subnetAddresses([{ address: '192.168.1.18', netmask: '255.255.255.248' }]),
  ['192.168.1.17', '192.168.1.19', '192.168.1.20', '192.168.1.21', '192.168.1.22'],
);
// Only private networks: never the internet, nor a VPN's address of its own.
assert.deepStrictEqual(discover.subnetAddresses([{ address: '203.0.113.5', netmask: '255.255.255.0' }]), []);
assert.deepStrictEqual(discover.subnetAddresses([{ address: '172.32.0.5', netmask: '255.255.255.0' }]), []);
assert.deepStrictEqual(discover.subnetAddresses([{ address: '10.8.0.2', netmask: '255.255.255.255' }]), []);

// ---- the network card's address ----

const arp = `IP address       HW type     Flags       HW address            Mask     Device
192.168.1.20     0x1         0x2         3c:7c:3f:1a:2b:9d     *        wlan0
192.168.1.21     0x1         0x0         00:00:00:00:00:00     *        wlan0\n`;
assert.strictEqual(discover.hardwareAddress('192.168.1.20', arp), '3C:7C:3F:1A:2B:9D');
assert.strictEqual(discover.hardwareAddress('192.168.1.21', arp), null, 'a PC that never answered');
assert.strictEqual(discover.hardwareAddress('192.168.1.2', arp), null);

(async () => {
  // ---- asking a PC ----

  let reply = serverInfo('ID-1', 'Desk');
  const server = http.createServer((request, response) => {
    if (reply !== null) {
      response.end(request.url.startsWith('/serverinfo') ? reply : '');
    }
  });
  await new Promise((done) => server.listen(0, '127.0.0.1', done));
  const { port } = server.address();
  assert.deepStrictEqual(await discover.identify('127.0.0.1', { port }), { uid: 'ID-1', name: 'Desk', game: 0, securePort: 47984 });
  reply = 'x'.repeat(200 * 1024);
  assert.strictEqual(await discover.identify('127.0.0.1', { port }), null, 'an endless answer');
  reply = null;
  assert.strictEqual(await discover.identify('127.0.0.1', { port, timeoutMs: 100 }), null, 'no answer in time');
  server.closeAllConnections();
  await new Promise((done) => server.close(done));
  assert.strictEqual(await discover.identify('127.0.0.1', { port }), null, 'nobody there');

  // ---- a search ----

  const pcs = {
    '192.168.1.20': { uid: 'ID-1', name: 'Desk' },
    '192.168.56.1': { uid: 'ID-1', name: 'Desk' },
    '192.168.1.30': { uid: 'ID-2', name: 'Attic' },
    '192.168.1.7': { uid: 'ID-DECK', name: 'steamdeck' },
  };
  const search = async (announced, options = {}) => {
    const asked = [];
    const found = await discover.discover({
      interfaces: home,
      listenFor: async ({ onAddress }) => announced.forEach(onAddress),
      ask: async (address) => { asked.push(address); return pcs[address] || null; },
      macFor: (address) => (address === '192.168.1.20' ? '3C:7C:3F:1A:2B:9D' : null),
      ...options,
    });
    return { found, asked };
  };
  const desk = { uid: 'ID-1', name: 'Desk', address: '192.168.1.20', mac: '3C:7C:3F:1A:2B:9D' };
  const attic = { uid: 'ID-2', name: 'Attic', address: '192.168.1.30', mac: '' };

  // One entry per PC, by name; not this Deck, nor an address that is no host.
  const heard = await search(
    ['192.168.1.20', '192.168.1.20', '192.168.56.1', '192.168.1.30', '192.168.1.7', '192.168.1.99'],
    { sweep: true },
  );
  assert.deepStrictEqual(heard.found, [attic, desk]);
  assert.deepStrictEqual(heard.asked, ['192.168.1.20', '192.168.56.1', '192.168.1.30', '192.168.1.99']);

  // Nobody announced: the subnet is asked only when the search allows it.
  const quiet = await search([]);
  assert.deepStrictEqual(quiet, { found: [], asked: [] });
  const swept = await search([], { sweep: true });
  assert.deepStrictEqual(swept.found, [attic, desk]);
  assert.strictEqual(swept.asked.length, 253);

  // ---- against the saved PCs ----

  const saveHost = (entry) => config.upsertHost(entry).host;
  const typed = saveHost({ name: 'My desk', address: 'desk.local' });
  // A PC saved by hand, here by its name, is recognised by what answers there.
  let matched = config.matchFound([desk, attic], { [typed.id]: 'ID-1' });
  assert.deepStrictEqual(matched.map(({ uid, saved, moved }) => [uid, saved, moved]), [
    ['ID-1', typed.id, false],
    ['ID-2', null, false],
  ]);
  assert.strictEqual(config.hostById(typed.id).uid, 'ID-1');
  // The router gave it another address: the same PC, and it says so.
  matched = config.matchFound([desk], { [typed.id]: null });
  assert.deepStrictEqual([matched[0].saved, matched[0].moved], [typed.id, true]);
  // Another PC got its old address: that one is new, the saved one has moved.
  matched = config.matchFound([desk, attic], { [typed.id]: 'ID-2' });
  assert.deepStrictEqual(matched.map(({ saved, moved }) => [saved, moved]), [[typed.id, true], [null, false]]);
  assert.strictEqual(config.hostById(typed.id).uid, 'ID-1');
  // Its host engine was set up again and has a new id: still that PC.
  matched = config.matchFound([{ ...desk, uid: 'ID-9' }], { [typed.id]: 'ID-9' });
  assert.deepStrictEqual([matched[0].saved, matched[0].moved], [typed.id, false]);

  // Renaming a PC keeps its id; typing another address lets it go.
  saveHost({ id: typed.id, name: 'Desk', address: 'desk.local' });
  assert.strictEqual(config.hostById(typed.id).uid, 'ID-9');
  saveHost({ id: typed.id, name: 'Desk', address: '192.168.1.40' });
  assert.strictEqual(config.hostById(typed.id).uid, '');
  // A found PC is saved with its id and its network card's address.
  const added = saveHost(attic);
  assert.deepStrictEqual([added.uid, added.address], ['ID-2', '192.168.1.30']);

  fs.rmSync(userData, { recursive: true, force: true });
  console.log('discover tests passed');
})();
