'use strict';

// Updates for Solstice itself. Every push to main publishes a GitHub release
// (see the App workflow), and electron-updater finds the newest one through
// the publish settings in package.json. The main process owns the check, the
// download and the install; the window reads the snapshot and presses the
// buttons.

const { app } = require('electron');
const { autoUpdater } = require('electron-updater');
const diagnostics = require('./diagnostics');

const state = {
  supported: true,
  status: 'idle',
  current: null,
  version: null,
  percent: 0,
  message: null,
};

let listener = null;
let started = false;

function snapshot() {
  return {
    ...state,
    current: state.current || app.getVersion(),
  };
}

function set(patch) {
  Object.assign(state, patch);
  if (listener) {
    listener(snapshot());
  }
}

// Updates only make sense for a packaged build: in development there is
// nothing to replace, and on Linux the updater swaps the AppImage itself, so
// the unpacked folder has nowhere to write.
function unsupportedReason() {
  if (!app.isPackaged) {
    return 'Updates are only available in the installed app.';
  }
  if (process.platform === 'linux' && !process.env.APPIMAGE) {
    return 'Updates need the AppImage build of Solstice.';
  }
  return null;
}

function setup() {
  if (started) {
    return;
  }
  started = true;
  state.current = app.getVersion();
  const reason = unsupportedReason();
  if (reason) {
    state.supported = false;
    state.status = 'unsupported';
    state.message = reason;
    return;
  }
  // The check is the app's own (on launch or from the button); a download
  // only starts when asked, and a downloaded update is still installed if
  // the app is quit.
  autoUpdater.autoDownload = false;
  autoUpdater.autoInstallOnAppQuit = true;
  autoUpdater.logger = { info() {}, warn() {}, error() {}, debug() {} };

  autoUpdater.on('checking-for-update', () => set({ status: 'checking', message: null }));
  autoUpdater.on('update-available', (info) => set({
    status: 'available',
    version: info?.version || null,
    percent: 0,
    message: null,
  }));
  autoUpdater.on('update-not-available', (info) => set({
    status: 'uptodate',
    version: info?.version || state.version,
    message: null,
  }));
  autoUpdater.on('download-progress', (progress) => set({
    status: 'downloading',
    percent: Math.min(100, Math.max(0, Math.round(Number(progress?.percent) || 0))),
  }));
  autoUpdater.on('update-downloaded', (info) => set({
    status: 'downloaded',
    version: info?.version || state.version,
    percent: 100,
    message: null,
  }));
  autoUpdater.on('error', (error) => {
    const message = error && error.message
      ? String(error.message)
      : 'The update could not be checked.';
    diagnostics.record('updates', message);
    set({ status: 'error', message });
  });
}

// Quietly look for a newer release once when the app opens. The result is
// shown where the update buttons are, so a failed check never stops the app.
function start() {
  setup();
  if (state.supported) {
    check();
  }
}

async function check() {
  setup();
  if (!state.supported) {
    return snapshot();
  }
  if (state.status === 'downloading' || state.status === 'downloaded') {
    return snapshot();
  }
  set({ status: 'checking', message: null });
  try {
    await autoUpdater.checkForUpdates();
  } catch (error) {
    const message = error && error.message
      ? String(error.message)
      : 'The update could not be checked.';
    if (state.status !== 'error') {
      diagnostics.record('updates', message);
      set({ status: 'error', message });
    }
  }
  return snapshot();
}

async function download() {
  setup();
  if (!state.supported || state.status !== 'available') {
    return snapshot();
  }
  set({ status: 'downloading', percent: 0, message: null });
  try {
    await autoUpdater.downloadUpdate();
  } catch (error) {
    const message = error && error.message
      ? String(error.message)
      : 'The update could not be downloaded.';
    if (state.status !== 'error') {
      diagnostics.record('updates', message);
      set({ status: 'error', message });
    }
  }
  return snapshot();
}

function install() {
  setup();
  if (!state.supported || state.status !== 'downloaded') {
    return snapshot();
  }
  // Quit and let the installer swap the app, then start it again.
  setImmediate(() => {
    try {
      autoUpdater.quitAndInstall(true, true);
    } catch (error) {
      const message = error && error.message
        ? String(error.message)
        : 'The update could not be installed.';
      diagnostics.record('updates', message);
      set({ status: 'error', message });
    }
  });
  return snapshot();
}

function setListener(fn) {
  listener = fn;
}

module.exports = { snapshot, start, check, download, install, setListener };
