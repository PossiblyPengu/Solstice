'use strict';

// Fetches the official client and host engines that ship inside Solstice.
// The client is Moonlight on both Linux and Windows; the Windows build also
// carries the Sunshine host engine, so installing Solstice is enough on both
// ends. Downloads are checked against the SHA-256 published by GitHub before
// anything is copied into app/bin or app/host-engine.

const crypto = require('node:crypto');
const fs = require('node:fs');
const https = require('node:https');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const APP = path.join(__dirname, '..');
const RELEASES = {
  moonlight: {
    repo: 'moonlight-stream/moonlight-qt',
    assets: {
      linux: /^Moonlight-.*-x86_64\.AppImage$/i,
      win32: /^MoonlightPortable-x64-.*\.zip$/i,
    },
  },
  sunshine: {
    repo: 'LizardByte/Sunshine',
    assets: {
      win32: /^Sunshine-Windows-AMD64-lite\.zip$/i,
    },
  },
};

function releaseUrl(repo) {
  return `https://api.github.com/repos/${repo}/releases/latest`;
}

function assetFor(kind, platform) {
  const wanted = RELEASES[kind] && RELEASES[kind].assets[platform];
  if (!wanted) {
    return null;
  }
  return (assets) => (Array.isArray(assets)
    ? assets.find((asset) => asset && typeof asset.name === 'string'
      && typeof asset.browser_download_url === 'string' && wanted.test(asset.name)) || null
    : null);
}

function requestJson(url, redirects = 5) {
  const headers = {
    'User-Agent': 'solstice-build',
    Accept: 'application/vnd.github+json',
  };
  if (process.env.GH_TOKEN) {
    headers.Authorization = `Bearer ${process.env.GH_TOKEN}`;
  }
  return new Promise((resolve, reject) => {
    const request = https.get(url, { headers, timeout: 30000 }, (response) => {
      if ([301, 302, 303, 307, 308].includes(response.statusCode)
        && response.headers.location && redirects > 0) {
        response.resume();
        requestJson(response.headers.location, redirects - 1).then(resolve, reject);
        return;
      }
      let text = '';
      response.setEncoding('utf8');
      response.on('data', (chunk) => { text += chunk; });
      response.on('end', () => {
        if (response.statusCode !== 200) {
          reject(new Error(`HTTP ${response.statusCode}`));
          return;
        }
        try {
          resolve(JSON.parse(text));
        } catch {
          reject(new Error('GitHub returned invalid JSON'));
        }
      });
      response.on('error', reject);
    });
    request.on('timeout', () => request.destroy(new Error('Timed out')));
    request.on('error', reject);
  });
}

function downloadTo(url, file, redirects = 5) {
  return new Promise((resolve, reject) => {
    const request = https.get(url, {
      headers: { 'User-Agent': 'solstice-build' },
      timeout: 120000,
    }, (response) => {
      if ([301, 302, 303, 307, 308].includes(response.statusCode)
        && response.headers.location && redirects > 0) {
        response.resume();
        downloadTo(response.headers.location, file, redirects - 1).then(resolve, reject);
        return;
      }
      if (response.statusCode !== 200) {
        response.resume();
        reject(new Error(`HTTP ${response.statusCode}`));
        return;
      }
      const output = fs.createWriteStream(file);
      let settled = false;
      const fail = (error) => {
        if (!settled) {
          settled = true;
          output.destroy();
          reject(error);
        }
      };
      output.on('error', fail);
      response.on('error', fail);
      output.on('finish', () => {
        output.close(() => {
          if (!settled) {
            settled = true;
            resolve();
          }
        });
      });
      response.pipe(output);
    });
    request.on('timeout', () => request.destroy(new Error('Timed out')));
    request.on('error', reject);
  });
}

function sha256(file) {
  const hash = crypto.createHash('sha256');
  hash.update(fs.readFileSync(file));
  return hash.digest('hex');
}

function verifyDigest(file, asset) {
  const digest = typeof asset.digest === 'string' ? asset.digest : '';
  if (!digest.startsWith('sha256:')) {
    console.warn(`No SHA-256 digest was published for ${asset.name}; continuing with the official asset`);
    return;
  }
  const expected = digest.slice('sha256:'.length).toLowerCase();
  const actual = sha256(file);
  if (actual !== expected) {
    throw new Error(`Checksum mismatch for ${asset.name}: expected ${expected}, got ${actual}`);
  }
}

function extractZip(file, destination) {
  fs.rmSync(destination, { recursive: true, force: true });
  fs.mkdirSync(destination, { recursive: true });
  // bsdtar (tar.exe) ships with Windows and Linux, streams the archive rather
  // than loading it into PowerShell's memory, and keeps every folder intact.
  let result = spawnSync('tar', ['-xf', file, '-C', destination], {
    encoding: 'utf8',
    timeout: 180000,
    windowsHide: true,
  });
  if (result.status !== 0 && process.platform === 'win32') {
    const quote = (value) => String(value).replace(/'/g, "''");
    const script = `Expand-Archive -LiteralPath '${quote(file)}' -DestinationPath '${quote(destination)}' -Force`;
    result = spawnSync('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command', script], {
      encoding: 'utf8',
      timeout: 180000,
      windowsHide: true,
    });
  }
  if (result.status !== 0) {
    throw new Error(`Could not unpack ${path.basename(file)}: ${(result.stderr || result.stdout || '').trim()}`);
  }
}

function listFiles(directory, found = [], depth = 0) {
  if (depth > 4 || found.length >= 30) {
    return found;
  }
  let entries;
  try {
    entries = fs.readdirSync(directory, { withFileTypes: true });
  } catch {
    return found;
  }
  for (const entry of entries) {
    if (found.length >= 30) {
      break;
    }
    if (entry.isDirectory()) {
      found.push(`${entry.name}/`);
      listFiles(path.join(directory, entry.name), found, depth + 1);
    } else {
      found.push(entry.name);
    }
  }
  return found;
}

function findFile(directory, name) {
  let entries;
  try {
    entries = fs.readdirSync(directory, { withFileTypes: true });
  } catch {
    return null;
  }
  for (const entry of entries) {
    const full = path.join(directory, entry.name);
    if (entry.isFile() && entry.name.toLowerCase() === name.toLowerCase()) {
      return full;
    }
    if (entry.isDirectory()) {
      const found = findFile(full, name);
      if (found) {
        return found;
      }
    }
  }
  return null;
}

function copyDirectory(source, target) {
  fs.rmSync(target, { recursive: true, force: true });
  fs.mkdirSync(target, { recursive: true });
  for (const entry of fs.readdirSync(source)) {
    fs.cpSync(path.join(source, entry), path.join(target, entry), { recursive: true });
  }
}

async function fetchRelease(kind, platform) {
  const config = RELEASES[kind];
  const pick = assetFor(kind, platform);
  if (!config || !pick) {
    return null;
  }
  const release = await requestJson(releaseUrl(config.repo));
  const asset = pick(release.assets);
  if (!asset) {
    throw new Error(`${kind} ${platform}: no matching asset in ${release.tag_name || 'the latest release'}`);
  }
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), `solstice-${kind}-`));
  const download = path.join(temp, asset.name);
  try {
    await downloadTo(asset.browser_download_url, download);
    verifyDigest(download, asset);
    return { release, asset, file: download, temp };
  } catch (error) {
    fs.rmSync(temp, { recursive: true, force: true });
    throw error;
  }
}

async function stageMoonlight(platform) {
  const fetched = await fetchRelease('moonlight', platform);
  if (!fetched) {
    return;
  }
  const { release, asset, file, temp } = fetched;
  const target = path.join(APP, 'bin');
  try {
    fs.rmSync(target, { recursive: true, force: true });
    fs.mkdirSync(target, { recursive: true });
    if (platform === 'linux') {
      fs.copyFileSync(file, path.join(target, 'moonlight'));
      fs.chmodSync(path.join(target, 'moonlight'), 0o755);
    } else {
      const unpacked = path.join(temp, 'unpacked');
      extractZip(file, unpacked);
      const exe = findFile(unpacked, 'Moonlight.exe');
      if (!exe) {
        throw new Error(`${asset.name} did not contain Moonlight.exe; archive had: ${listFiles(unpacked).join(', ')}`);
      }
      copyDirectory(path.dirname(exe), target);
    }
    fs.writeFileSync(path.join(target, 'version.txt'), `${release.tag_name || asset.name}\n`, 'utf8');
    console.log(`Bundled Moonlight ${release.tag_name || ''} into app/bin`);
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
}

async function stageSunshine(platform) {
  const fetched = await fetchRelease('sunshine', platform);
  if (!fetched) {
    return;
  }
  const { release, asset, file, temp } = fetched;
  const target = path.join(APP, 'host-engine');
  try {
    const unpacked = path.join(temp, 'unpacked');
    extractZip(file, unpacked);
    const exe = findFile(unpacked, 'sunshine.exe');
    if (!exe) {
      throw new Error(`${asset.name} did not contain sunshine.exe; archive had: ${listFiles(unpacked).join(', ')}`);
    }
    copyDirectory(path.dirname(exe), target);
    fs.writeFileSync(path.join(target, 'version.txt'), release.tag_name || asset.name, 'utf8');
    console.log(`Bundled Sunshine ${release.tag_name || ''} into app/host-engine`);
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
}

async function main() {
  const platform = process.argv[2] || process.platform;
  if (!['linux', 'win32'].includes(platform)) {
    throw new Error(`Unsupported platform: ${platform}`);
  }
  await stageMoonlight(platform);
  if (platform === 'win32') {
    await stageSunshine(platform);
  }
}

if (require.main === module) {
  main().catch((error) => {
    console.error(error.message || error);
    process.exit(1);
  });
}

module.exports = { assetFor, RELEASES, main };
