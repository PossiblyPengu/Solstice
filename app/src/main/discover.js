'use strict';

// Finding PCs on the local network, so nobody has to type an address on a
// Deck. The host engine announces itself over mDNS as _nvstream._tcp, the way
// Moonlight looks for it, and answers /serverinfo on its control port without
// a pairing. An announcement only says where to look: what is listed is what
// answered that request, with the name and id the PC gave.
//
// Plenty of home routers keep multicast from crossing between Wi-Fi and cable,
// so a search can also ask every address of the Deck's own subnet. That is
// done only when nothing announced itself and the caller asked for it.

const dgram = require('node:dgram');
const fs = require('node:fs');
const http = require('node:http');
const os = require('node:os');
const wake = require('./wake');

const SERVICE = '_nvstream._tcp.local';
const MDNS_ADDRESS = '224.0.0.251';
const MDNS_PORT = 5353;
// The same control port the rest of the app uses to reach a PC.
const HOST_PORT = 47989;
const SECURE_PORT = 47984;
const TYPE_A = 1;
const TYPE_PTR = 12;
const MAX_ANSWER = 64 * 1024;

// ---- the mDNS messages ---------------------------------------------------

function buildQuery() {
  const header = Buffer.alloc(12);
  header.writeUInt16BE(1, 4); // one question
  const labels = SERVICE.split('.').map((label) => (
    Buffer.concat([Buffer.from([label.length]), Buffer.from(label, 'utf8')])
  ));
  const tail = Buffer.from([0, 0, TYPE_PTR, 0, 1]); // end of the name, PTR, IN
  return Buffer.concat([header, ...labels, tail]);
}

// A name is a run of labels that may end in a pointer to an earlier one.
// Pointers may only go backwards, so a crafted packet cannot make this loop.
function readName(buffer, start) {
  const labels = [];
  let offset = start;
  let next = null;
  let limit = start;
  for (;;) {
    const length = buffer.readUInt8(offset);
    if (length === 0) {
      return { name: labels.join('.').toLowerCase(), next: next ?? offset + 1 };
    }
    if ((length & 0xc0) === 0xc0) {
      const target = buffer.readUInt16BE(offset) & 0x3fff;
      if (target >= limit) {
        throw new Error('Bad name pointer');
      }
      next = next ?? offset + 2;
      limit = target;
      offset = target;
    } else {
      const end = offset + 1 + length;
      if (length > 63 || end > buffer.length) {
        throw new Error('Bad name label');
      }
      labels.push(buffer.toString('utf8', offset + 1, end));
      offset = end;
    }
  }
}

// The addresses in an answer about the streaming service, or null when the
// packet is anything else: every mDNS device on the network is heard here.
function parseAnswer(buffer) {
  try {
    if (!(buffer.readUInt16BE(2) & 0x8000)) {
      return null;
    }
    const questions = buffer.readUInt16BE(4);
    const records = buffer.readUInt16BE(6) + buffer.readUInt16BE(8) + buffer.readUInt16BE(10);
    let offset = 12;
    for (let index = 0; index < questions; index += 1) {
      offset = readName(buffer, offset).next + 4;
    }
    let announced = false;
    const addresses = [];
    for (let index = 0; index < records; index += 1) {
      const { name, next } = readName(buffer, offset);
      const type = buffer.readUInt16BE(next);
      const ttl = buffer.readUInt32BE(next + 4);
      const size = buffer.readUInt16BE(next + 8);
      const data = next + 10;
      if (data + size > buffer.length) {
        return null;
      }
      // A time to live of zero is a goodbye: that PC is leaving.
      if (type === TYPE_PTR && name === SERVICE && ttl > 0) {
        announced = true;
      } else if (type === TYPE_A && size === 4 && ttl > 0) {
        addresses.push([...buffer.subarray(data, data + 4)].join('.'));
      }
      offset = data + size;
    }
    return announced ? addresses : null;
  } catch {
    return null;
  }
}

// ---- asking a PC who it is -----------------------------------------------

function xmlValue(xml, tag) {
  const match = new RegExp(`<${tag}>([^<]*)</${tag}>`).exec(xml);
  if (!match) {
    return '';
  }
  return match[1]
    .replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&quot;/g, '"').replace(/&apos;/g, "'")
    .replace(/&amp;/g, '&')
    .trim();
}

function parseServerInfo(xml) {
  const text = String(xml || '');
  if (!/<root\b[^>]*\bstatus_code="200"/.test(text)) {
    return null;
  }
  const uid = xmlValue(text, 'uniqueid').slice(0, 64);
  if (!uid) {
    return null;
  }
  return {
    uid,
    name: xmlValue(text, 'hostname').slice(0, 64),
    // The engine's number for the game open on the PC, 0 for none.
    game: Number.parseInt(xmlValue(text, 'currentgame'), 10) || 0,
    // Where a paired machine talks to it.
    securePort: Number.parseInt(xmlValue(text, 'HttpsPort'), 10) || SECURE_PORT,
  };
}

// Resolves to the PC's id and name, or null for anything that is not a
// streaming host or does not answer in time.
function identify(address, { timeoutMs = 1500, port = HOST_PORT } = {}) {
  return new Promise((resolve) => {
    let request = null;
    let timer = null;
    const finish = (info) => {
      clearTimeout(timer);
      request?.destroy();
      resolve(info);
    };
    timer = setTimeout(() => finish(null), timeoutMs);
    try {
      request = http.get({
        host: address,
        port,
        path: '/serverinfo?uniqueid=0123456789ABCDEF',
        agent: false,
      }, (response) => {
        let text = '';
        response.setEncoding('utf8');
        response.on('data', (chunk) => {
          text += chunk;
          if (text.length > MAX_ANSWER) {
            finish(null);
          }
        });
        response.on('end', () => finish(parseServerInfo(text)));
        response.on('error', () => finish(null));
      });
      request.on('error', () => finish(null));
    } catch {
      finish(null);
    }
  });
}

// ---- this machine's networks ---------------------------------------------

function localInterfaces() {
  return Object.values(os.networkInterfaces())
    .flat()
    .filter((entry) => entry && entry.family === 'IPv4' && !entry.internal);
}

function toNumber(address) {
  return address.split('.').reduce((value, part) => value * 256 + Number(part), 0);
}

function isPrivate(address) {
  return /^(10\.|192\.168\.|172\.(1[6-9]|2\d|3[01])\.)/.test(address);
}

// Every address around this machine's own, on private networks only and never
// more than the 254 of a home subnet, however large the network says it is.
function subnetAddresses(interfaces) {
  const targets = new Set();
  for (const { address, netmask } of interfaces) {
    if (!isPrivate(address)) {
      continue;
    }
    const size = Math.min(256, 2 ** 32 - toNumber(netmask || '255.255.255.0'));
    const first = Math.floor(toNumber(address) / size) * size;
    for (let value = first + 1; value < first + size - 1; value += 1) {
      targets.add([24, 16, 8, 0].map((shift) => Math.floor(value / 2 ** shift) % 256).join('.'));
    }
  }
  for (const { address } of interfaces) {
    targets.delete(address);
  }
  return [...targets];
}

// The PC was just spoken to, so Linux knows its network card's address: the
// one Wake PC needs, and the hardest thing to type on a Deck. Null elsewhere.
function hardwareAddress(address, table) {
  let text = table;
  if (text === undefined) {
    try {
      text = fs.readFileSync('/proc/net/arp', 'utf8');
    } catch {
      return null;
    }
  }
  const row = text.split('\n').map((line) => line.trim().split(/\s+/)).find((cells) => cells[0] === address);
  return row ? wake.normalizeMac(row[3]) : null;
}

// ---- searching -----------------------------------------------------------

// Ask on every interface and report the addresses that answer. Each one is
// asked twice over: from the mDNS port, where answers come back as multicast,
// and from a port of its own, where they come back directly.
function listen({ interfaces, seconds, onAddress }) {
  return new Promise((resolve) => {
    const query = buildQuery();
    const sockets = new Set();
    const timers = [];
    const drop = (socket) => {
      if (sockets.delete(socket)) {
        try {
          socket.close();
        } catch {
          // Closed by its own error already.
        }
      }
    };

    for (const { address } of interfaces) {
      for (const port of [MDNS_PORT, 0]) {
        const socket = dgram.createSocket({ type: 'udp4', reuseAddr: true });
        sockets.add(socket);
        // An interface that cannot do multicast is skipped, not fatal.
        socket.on('error', () => drop(socket));
        socket.on('message', (message, sender) => {
          const listed = parseAnswer(message);
          if (listed) {
            // Where the answer came from is reachable by definition; the
            // addresses it lists can belong to a PC's virtual adapters.
            [sender.address, ...listed].forEach(onAddress);
          }
        });
        socket.bind(port, port ? undefined : address, () => {
          try {
            socket.setMulticastInterface(address);
            socket.setMulticastTTL(255);
            if (port) {
              socket.addMembership(MDNS_ADDRESS, address);
            }
          } catch {
            drop(socket);
            return;
          }
          // Asked again after a second: a single UDP packet is easily lost.
          const ask = () => {
            if (sockets.has(socket)) {
              socket.send(query, MDNS_PORT, MDNS_ADDRESS, () => {});
            }
          };
          ask();
          timers.push(setTimeout(ask, 1000));
        });
      }
    }

    setTimeout(() => {
      timers.forEach(clearTimeout);
      [...sockets].forEach(drop);
      resolve();
    }, seconds * 1000);
  });
}

// The PCs on this network as { uid, name, address, mac }, by name. `sweep`
// asks every address of the subnet when no PC announced itself.
async function discover({
  sweep = false,
  seconds = 3,
  interfaces = localInterfaces(),
  listenFor = listen,
  ask = identify,
  macFor = hardwareAddress,
} = {}) {
  // A Deck can run the host engine too: it is not a PC to stream from.
  const own = new Set(interfaces.map((entry) => entry.address));
  const found = new Map();
  const asked = new Map();
  const check = (address, options) => {
    if (own.has(address)) {
      return null;
    }
    if (!asked.has(address)) {
      asked.set(address, ask(address, options).then((info) => {
        // One PC can answer on several addresses; the first one is kept.
        if (info && !found.has(info.uid)) {
          found.set(info.uid, {
            uid: info.uid,
            name: info.name || address,
            address,
            mac: macFor(address) || '',
          });
        }
      }));
    }
    return asked.get(address);
  };

  await listenFor({ interfaces, seconds, onAddress: (address) => { check(address); } });
  await Promise.all(asked.values());

  if (!found.size && sweep) {
    const queue = subnetAddresses(interfaces);
    const worker = async () => {
      while (queue.length) {
        await check(queue.shift(), { timeoutMs: 1000 });
      }
    };
    await Promise.all(Array.from({ length: 64 }, worker));
  }
  return [...found.values()].sort((a, b) => a.name.localeCompare(b.name));
}

module.exports = {
  HOST_PORT,
  xmlValue,
  buildQuery,
  parseAnswer,
  parseServerInfo,
  identify,
  subnetAddresses,
  hardwareAddress,
  discover,
};
