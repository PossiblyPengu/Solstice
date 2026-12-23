'use strict';

// Tests for the stats card's reading of the engine's stat block. The text is
// the block moonlight-qt prints (stringifyVideoStats), so the parser is held
// to the engine's real format.
//   node app/test/stats.test.js
const assert = require('node:assert');
const stats = require('../src/main/stats');

const block = [
  'Video stream: 1920x1080 60.02 FPS (Codec: HEVC 10-bit HDR)',
  'Bitrate: 30.2 Mbps, Peak (5s): 36.4',
  'Incoming frame rate from network: 60.02 FPS',
  'Decoding frame rate: 60.02 FPS',
  'Rendering frame rate: 60.02 FPS',
  'Host processing latency min/max/average: 1.2/3.4/2.2 ms',
  'Frames dropped by your network connection: 0.12%',
  'Frames dropped due to network jitter: 0.00%',
  'Average network latency: 4 ms (variance: 1 ms)',
  'Average decoding time: 1.23 ms',
  'Average frame queue delay: 0.45 ms',
  'Average rendering time (including monitor V-sync latency): 2.00 ms',
].join('\n');

const parsed = stats.parseStats(block);
assert.strictEqual(parsed.fps, 60.02);
assert.strictEqual(parsed.mbps, 30.2);
assert.strictEqual(parsed.ms, 4);
assert.strictEqual(parsed.codec, 'HEVC 10-bit HDR');
assert.strictEqual(parsed.loss, 0.12);

// A block without the occasional lines keeps what it does have. The bitrate
// line is compiled out of some builds, and the host latency is used when no
// network RTT is available.
const partial = stats.parseStats([
  'Video stream: 1280x800 60.00 FPS (Codec: H.264)',
  'Rendering frame rate: 59.5 FPS',
  'Host processing latency min/max/average: 1.0/5.0/2.5 ms',
  'Average network latency: N/A',
].join('\n'));
assert.strictEqual(partial.fps, 60);
assert.strictEqual(partial.codec, 'H.264');
assert.strictEqual(partial.mbps, undefined);
assert.strictEqual(partial.ms, 2.5);
assert.strictEqual(partial.loss, undefined);

// Rendering FPS is the fallback when the stream line is missing.
const renderingOnly = stats.parseStats('Rendering frame rate: 59.50 FPS');
assert.strictEqual(renderingOnly.fps, 59.5);

// Unrelated engine log lines change nothing.
assert.deepStrictEqual(stats.parseStats('Initial window dimensions: 1280x800'), {});
assert.deepStrictEqual(stats.parseStats('Video bitrate: 15000 kbps'), {});

// The reader keeps the last value of every field across writes, including a
// line split between two writes, and ignores everything else in the log.
const reader = stats.createReader();
reader.feed('Initial window dimensions: 1280x800\nVideo stream: 1280x800 60.00 FPS (Codec: HEVC)\n');
reader.feed('Bitrate: 15.1 Mbps, Peak (5s): 18.2\n');
assert.strictEqual(reader.snapshot().fps, 60);
assert.strictEqual(reader.snapshot().codec, 'HEVC');
assert.strictEqual(reader.snapshot().mbps, 15.1);

reader.feed('Average network latency: 7 ms (variance: 1 ms)\nFrames dropped by your network connection: 0.50%\n');
assert.strictEqual(reader.snapshot().ms, 7);
assert.strictEqual(reader.snapshot().loss, 0.5);
assert.ok(reader.snapshot().reportedAt > 0);

// A second block with only the latency updates just that field.
reader.feed('Average network latency: 5 ms (variance: 1 ms)\n');
assert.strictEqual(reader.snapshot().ms, 5);
assert.strictEqual(reader.snapshot().mbps, 15.1);

// A line that arrives in two pieces is still read once it is complete.
const split = stats.createReader();
split.feed('Video stream: 1920x1080 60.00 FPS (Code');
split.feed('c: AV1 10-bit SDR)\n');
assert.strictEqual(split.snapshot().codec, 'AV1 10-bit SDR');
assert.strictEqual(split.snapshot().fps, 60);

// reset() clears every field for the next session.
reader.reset();
assert.strictEqual(reader.snapshot().fps, null);
assert.strictEqual(reader.snapshot().mbps, null);
assert.strictEqual(reader.snapshot().loss, null);

console.log('stats tests passed');
