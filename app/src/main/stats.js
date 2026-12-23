'use strict';

// The stats card over a running stream. The engine measures the stream and
// prints the block its performance overlay draws; this module reads that
// text (the engine's stderr is piped to feed()) and turns it into the card's
// numbers. The engine is the source: nothing here invents a frame rate or a
// drop count.
//
// The block looks like this (moonlight-qt, stringifyVideoStats):
//
//   Video stream: 1920x1080 60.02 FPS (Codec: HEVC 10-bit HDR)
//   Bitrate: 30.2 Mbps, Peak (5s): 36.4
//   Incoming frame rate from network: 60.02 FPS
//   Decoding frame rate: 60.02 FPS
//   Rendering frame rate: 60.02 FPS
//   Host processing latency min/max/average: 1.2/3.4/2.2 ms
//   Frames dropped by your network connection: 0.12%
//   Frames dropped due to network jitter: 0.00%
//   Average network latency: 4 ms (variance: 1 ms)
//   Average decoding time: 1.23 ms
//   Average frame queue delay: 0.45 ms
//   Average rendering time (including monitor V-sync latency): 2.00 ms

const fs = require('node:fs');
const net = require('node:net');

function number(value) {
  const parsed = Number.parseFloat(value);
  return Number.isFinite(parsed) ? parsed : null;
}

function clamp(value, min, max) {
  return Math.min(max, Math.max(min, value));
}

/**
 * Pull the card's numbers out of a stats block (or a single line of one).
 * Only the fields present in the text are returned, so a block that omits a
 * line - the bitrate line is compiled out of some builds - keeps whatever
 * the previous block said for it.
 */
function parseStats(text) {
  const out = {};
  if (!text) {
    return out;
  }

  const stream = String(text).match(/Video stream:\s*\d+x\d+\s+([\d.]+)\s+FPS(?:\s*\(Codec:\s*([^)]+)\))?/);
  if (stream) {
    out.fps = number(stream[1]);
    if (stream[2]) {
      out.codec = stream[2].trim();
    }
  }

  // Rendering is what the Deck is showing; if the stream line is missing,
  // it is still the frame rate the engine is reporting.
  if (out.fps == null) {
    const rendering = String(text).match(/Rendering frame rate:\s*([\d.]+)\s*FPS/);
    if (rendering) {
      out.fps = number(rendering[1]);
    }
  }

  const bitrate = String(text).match(/Bitrate:\s*([\d.]+)\s*Mbps/);
  if (bitrate) {
    out.mbps = number(bitrate[1]);
  }

  const latency = String(text).match(/Average network latency:\s*([\d.]+)\s*ms/);
  if (latency) {
    out.ms = number(latency[1]);
  } else {
    // No network RTT (some hosts/builds don't report one): the host's own
    // processing latency is the next best number in the same block.
    const hostLatency = String(text).match(/Host processing latency min\/max\/average:\s*([\d.]+)\/([\d.]+)\/([\d.]+)\s*ms/);
    if (hostLatency) {
      out.ms = number(hostLatency[3]);
    }
  }

  const loss = String(text).match(/Frames dropped by your network connection:\s*([\d.]+)\s*%/);
  if (loss) {
    out.loss = clamp(number(loss[1]) ?? 0, 0, 100);
  }

  return out;
}

/**
 * Keeps the last value of every stat the engine has reported. Lines come in
 * as the engine writes them; a block split across writes is put back
 * together line by line.
 */
function createReader() {
  let buffer = '';
  let current = { fps: null, mbps: null, ms: null, codec: null, loss: null, reportedAt: null };

  return {
    feed(chunk) {
      if (chunk == null) {
        return;
      }
      buffer += String(chunk);
      let newline = buffer.indexOf('\n');
      let changed = false;
      while (newline >= 0) {
        const line = buffer.slice(0, newline).replace(/\r$/, '');
        buffer = buffer.slice(newline + 1);
        const parsed = parseStats(line);
        for (const [key, value] of Object.entries(parsed)) {
          if (value !== null && value !== undefined && current[key] !== value) {
            current[key] = value;
            changed = true;
          }
        }
        newline = buffer.indexOf('\n');
      }
      // A line without a newline yet stays for the next write; a broken one
      // must not grow forever.
      if (buffer.length > 4096) {
        buffer = buffer.slice(-4096);
      }
      if (changed) {
        current.reportedAt = Date.now();
      }
    },

    snapshot() {
      return { ...current };
    },

    reset() {
      buffer = '';
      current = { fps: null, mbps: null, ms: null, codec: null, loss: null, reportedAt: null };
    },
  };
}

// ---- what the card can show before the engine's own block arrives --------
//
// The engine's stat block reaches this process through its log, which some
// builds only write as the session ends. Meanwhile the card can show the
// edge of the stream: the bytes arriving on this machine's network
// interfaces and a handshake to the host's control port. These are measured
// here, not engine numbers, and the snapshot says which is which.

function readRxBytes() {
  if (process.platform !== 'linux') {
    return null;
  }
  try {
    const text = fs.readFileSync('/proc/net/dev', 'utf8');
    let total = 0;
    for (const line of text.split('\n').slice(2)) {
      const colon = line.indexOf(':');
      if (colon < 0) {
        continue;
      }
      const name = line.slice(0, colon).trim();
      if (name === 'lo') {
        continue;
      }
      const columns = line.slice(colon + 1).trim().split(/\s+/);
      total += Number.parseInt(columns[0], 10) || 0;
    }
    return total;
  } catch {
    return null;
  }
}

// Port 47989 is the host's HTTP control port on both Sunshine and Apollo and
// is open while the host is up. A TCP handshake time is a network round trip,
// not the engine's stream latency; the snapshot keeps them apart.
function measureRtt(host, timeoutMs = 800) {
  return new Promise((resolve) => {
    if (!host) {
      resolve(null);
      return;
    }
    const started = process.hrtime.bigint();
    const socket = net.connect({ host, port: 47989 });
    let done = false;
    const finish = (value) => {
      if (done) {
        return;
      }
      done = true;
      socket.destroy();
      resolve(value);
    };
    socket.setTimeout(timeoutMs);
    socket.once('connect', () => {
      finish(Math.round(Number(process.hrtime.bigint() - started) / 1e6));
    });
    socket.once('timeout', () => finish(null));
    socket.once('error', () => finish(null));
  });
}

module.exports = { parseStats, createReader, readRxBytes, measureRtt };
