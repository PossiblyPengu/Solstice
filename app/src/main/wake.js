'use strict';

// Wake-on-LAN, from the Deck: a sleeping PC answers nothing, so it has to be
// woken before anything else can happen. The magic packet is six 0xFF bytes
// followed by the target's MAC address sixteen times, sent as a UDP broadcast
// - the network card matches its own address and powers the machine up.

const dgram = require('node:dgram');

const DEFAULT_PORTS = [9, 7];

// A MAC address typed with dashes, colons or nothing at all is still the same
// address; anything that is not twelve hex digits is not one.
function normalizeMac(value) {
  const hex = String(value || '').replace(/[^0-9a-f]/gi, '').toUpperCase();
  if (hex.length !== 12 || /^0+$/.test(hex)) {
    return null;
  }
  return hex.match(/.{2}/g).join(':');
}

function magicPacket(mac) {
  const clean = normalizeMac(mac);
  if (!clean) {
    return null;
  }
  const address = Buffer.from(clean.replace(/:/g, ''), 'hex');
  const packet = Buffer.alloc(6 + 16 * address.length, 0xff);
  for (let copy = 0; copy < 16; copy += 1) {
    address.copy(packet, 6 + copy * address.length);
  }
  return packet;
}

// The host's own subnet is broadcast to as well as the limited broadcast
// address: routers often drop 255.255.255.255, while the subnet address still
// reaches the PC on a normal home network.
function broadcastAddresses(address) {
  const targets = ['255.255.255.255'];
  const parts = String(address || '').trim().split('.');
  if (parts.length === 4 && parts.every((part) => /^\d{1,3}$/.test(part))) {
    targets.push(`${parts[0]}.${parts[1]}.${parts[2]}.255`);
  }
  return [...new Set(targets)];
}

function sendPacket(packet, targets, port) {
  return new Promise((resolve) => {
    const socket = dgram.createSocket('udp4');
    let settled = false;
    const finish = (result) => {
      if (settled) {
        return;
      }
      settled = true;
      try {
        socket.close();
      } catch {
        // Already closed by an error on the way out.
      }
      resolve(result);
    };

    socket.once('error', (error) => finish({ ok: false, message: error.message }));
    socket.bind(() => {
      socket.setBroadcast(true);
      let pending = targets.length;
      let sent = 0;
      for (const target of targets) {
        socket.send(packet, 0, packet.length, port, target, (error) => {
          if (!error) {
            sent += 1;
          }
          pending -= 1;
          if (pending === 0) {
            finish(sent > 0
              ? { ok: true }
              : { ok: false, message: 'The wake packet could not be sent.' });
          }
        });
      }
    });
  });
}

async function sendWake(mac, address) {
  const packet = magicPacket(mac);
  if (!packet) {
    return { ok: false, message: 'That does not look like a MAC address.' };
  }
  const targets = broadcastAddresses(address);
  let lastError = null;
  for (const port of DEFAULT_PORTS) {
    const result = await sendPacket(packet, targets, port);
    if (result.ok) {
      return { ok: true };
    }
    lastError = result.message;
  }
  return { ok: false, message: lastError || 'The wake packet could not be sent.' };
}

// Wake, then wait for the PC to answer. A machine that was fully shut down
// needs half a minute to get back to its boot loader, so the wait is generous
// but finite, and ending early is the normal case for a machine already awake.
// `send` is replaced by the tests, so they exercise the waiting without
// broadcasting anything.
async function wakeAndWait({
  mac,
  address,
  probe,
  waitSeconds = 90,
  intervalSeconds = 3,
  sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms)),
  send,
}) {
  const sender = send || (() => sendWake(mac, address));
  const sent = await sender();
  if (!sent.ok) {
    return { ok: false, online: false, message: sent.message };
  }
  const attempts = Math.max(1, Math.ceil(waitSeconds / intervalSeconds));
  for (let attempt = 0; attempt < attempts; attempt += 1) {
    if (await probe(address)) {
      return { ok: true, online: true };
    }
    await sleep(intervalSeconds * 1000);
  }
  return {
    ok: false,
    online: false,
    message: `The wake packet went out, but ${address} did not answer. A PC that was fully shut down needs Wake-on-LAN enabled in its BIOS and on its network adapter.`,
  };
}

module.exports = { normalizeMac, magicPacket, broadcastAddresses, sendWake, wakeAndWait };
