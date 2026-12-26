'use strict';

// The only bridge between the page and the app: a named, small set of calls,
// each answered by the main process. No Node, no filesystem paths, no shell.
const { contextBridge, ipcRenderer } = require('electron');

contextBridge.exposeInMainWorld('solstice', {
  getState: () => ipcRenderer.invoke('state:get'),
  selectHost: (id) => ipcRenderer.invoke('hosts:select', id),
  saveHost: (host) => ipcRenderer.invoke('hosts:save', host),
  discoverHosts: (sweep) => ipcRenderer.invoke('hosts:discover', sweep),
  setHostInput: (id, input) => ipcRenderer.invoke('hosts:input', id, input),
  removeHost: (id) => ipcRenderer.invoke('hosts:remove', id),
  refreshApps: () => ipcRenderer.invoke('apps:refresh'),
  onArtChanged: (callback) => {
    const handler = (_event, payload) => callback(payload);
    ipcRenderer.on('games:art', handler);
    return () => ipcRenderer.removeListener('games:art', handler);
  },
  downloadEngine: () => ipcRenderer.invoke('engine:download'),
  setPresets: (mode, presets) => ipcRenderer.invoke('presets:set', mode, presets),
  setPresetMode: (mode) => ipcRenderer.invoke('presets:mode', mode),
  setGamePreset: (appName, mode) => ipcRenderer.invoke('games:preset', appName, mode),
  setGameInput: (appName, input) => ipcRenderer.invoke('games:input', appName, input),
  setGameCommand: (appName, command) => ipcRenderer.invoke('games:command', appName, command),
  setPinned: (appName, pinned) => ipcRenderer.invoke('games:pin', appName, pinned),
  startStream: (appName) => ipcRenderer.invoke('stream:start', appName),
  stopStream: () => ipcRenderer.invoke('stream:stop'),
  reconnect: () => ipcRenderer.invoke('reconnect:start'),
  addToSteam: (appName) => ipcRenderer.invoke('stream:add-steam', appName),
  probe: (address) => ipcRenderer.invoke('host:probe', address),
  testConnection: () => ipcRenderer.invoke('host:test'),
  wakeHost: () => ipcRenderer.invoke('host:wake'),
  quit: () => ipcRenderer.invoke('window:quit'),

  // A running session: end it, quit the game on the PC, switch presets, and the
  // overlay that puts those in reach while the stream covers the screen.
  endSession: () => ipcRenderer.invoke('session:end'),
  quitGame: () => ipcRenderer.invoke('session:quit-game'),
  openGame: () => ipcRenderer.invoke('session:open-game'),
  restartHost: () => ipcRenderer.invoke('host:restart'),
  setHostOptions: (values) => ipcRenderer.invoke('host:options', values),
  openDriverPage: () => ipcRenderer.invoke('host:driver-page'),
  switchSessionPreset: (mode) => ipcRenderer.invoke('session:preset', mode),
  toggleOverlay: () => ipcRenderer.invoke('session:overlay'),
  hideOverlay: () => ipcRenderer.invoke('session:hide-overlay'),

  // The stats card over a running stream: the numbers the engine reports,
  // refreshed about once a second, and the card's own trigger in Settings.
  getStats: () => ipcRenderer.invoke('stats:get'),
  openStats: () => ipcRenderer.invoke('stats:open'),
  hideStats: () => ipcRenderer.invoke('stats:hide'),
  setStatsOnStart: (enabled) => ipcRenderer.invoke('stats:on-start', enabled),
  setConfirmQuit: (enabled) => ipcRenderer.invoke('settings:confirm-quit', enabled),

  // The Diagnostics screen: the engine in use, whether the saved PC answers,
  // and the last errors kept; Copy report puts the same text on the clipboard.
  getDiagnostics: () => ipcRenderer.invoke('diagnostics:get'),
  copyReport: (text) => ipcRenderer.invoke('diagnostics:copy', text),

  // Backing up the saved settings to a file and reading one back.
  saveBackup: () => ipcRenderer.invoke('backup:save'),
  loadBackup: () => ipcRenderer.invoke('backup:load'),

  // The app's own updates: check the newest release, download it, and
  // restart into it. The main process pushes progress as it changes.
  checkForUpdate: () => ipcRenderer.invoke('updates:check'),
  downloadUpdate: () => ipcRenderer.invoke('updates:download'),
  installUpdate: () => ipcRenderer.invoke('updates:install'),
  onUpdateChanged: (callback) => {
    const handler = (_event, info) => callback(info);
    ipcRenderer.on('updates:changed', handler);
    return () => ipcRenderer.removeListener('updates:changed', handler);
  },
  onNotice: (callback) => {
    const handler = (_event, notice) => callback(notice);
    ipcRenderer.on('session:notice', handler);
    return () => ipcRenderer.removeListener('session:notice', handler);
  },
  onDockChanged: (callback) => {
    const handler = (_event, payload) => callback(payload);
    ipcRenderer.on('session:dock', handler);
    return () => ipcRenderer.removeListener('session:dock', handler);
  },

  // Pairing, from the Deck: pick a PIN, wait for the PC to approve it.
  startPairing: () => ipcRenderer.invoke('pair:start'),
  cancelPairing: () => ipcRenderer.invoke('pair:cancel'),
  pairingState: () => ipcRenderer.invoke('pair:state'),
  onPairResult: (callback) => {
    const handler = (_event, result) => callback(result);
    ipcRenderer.on('pair:result', handler);
    return () => ipcRenderer.removeListener('pair:result', handler);
  },
  onPairedApps: (callback) => {
    const handler = (_event, payload) => callback(payload);
    ipcRenderer.on('pair:apps', handler);
    return () => ipcRenderer.removeListener('pair:apps', handler);
  },

  // Pairing, from the PC: what is waiting and who is trusted.
  pendingPairings: () => ipcRenderer.invoke('pair:pending'),
  approvePairing: (request) => ipcRenderer.invoke('pair:approve', request),
  denyPairing: (pairingId) => ipcRenderer.invoke('pair:deny', pairingId),
  unpairClient: (uuid) => ipcRenderer.invoke('host:unpair-client', uuid),
  trustDevice: (device) => ipcRenderer.invoke('trust:add', device),
  untrustDevice: (address) => ipcRenderer.invoke('trust:remove', address),

  // The PC side, on Windows: the engine, its account, the firewall and the
  // login item. Each one answers with the whole state so the window redraws
  // from one source.
  hostStatus: () => ipcRenderer.invoke('host:status'),
  setRole: (role) => ipcRenderer.invoke('role:set', role),
  startHost: () => ipcRenderer.invoke('host:start'),
  stopHost: () => ipcRenderer.invoke('host:stop'),
  installHostEngine: () => ipcRenderer.invoke('host:install'),
  scanGames: () => ipcRenderer.invoke('host:scan-games'),
  addGames: (ids) => ipcRenderer.invoke('host:add-games', ids),
  addGameFolder: () => ipcRenderer.invoke('host:add-folder'),
  removeGameFolder: (folder) => ipcRenderer.invoke('host:remove-folder', folder),
  addProgram: () => ipcRenderer.invoke('host:add-program'),
  removeGame: (id) => ipcRenderer.invoke('host:remove-game', id),
  searchCovers: (game, query) => ipcRenderer.invoke('covers:search', game, query),
  useCover: (game, key) => ipcRenderer.invoke('covers:use', game, key),
  useCoverFile: (game) => ipcRenderer.invoke('covers:file', game),
  clearCover: (game) => ipcRenderer.invoke('covers:clear', game),
  findMissingCovers: () => ipcRenderer.invoke('covers:missing'),
  openHostFirewall: () => ipcRenderer.invoke('host:firewall'),
  setStartAtLogin: (enabled) => ipcRenderer.invoke('host:start-at-login', enabled),
  openWebUi: () => ipcRenderer.invoke('host:open-web-ui'),
  onHostChanged: (callback) => {
    const handler = (_event, status) => callback(status);
    ipcRenderer.on('host:changed', handler);
    return () => ipcRenderer.removeListener('host:changed', handler);
  },

  // The session begins and ends outside the page's control (the engine exits
  // on its own when the game quits), so the window is told when that happens.
  onSessionChanged: (callback) => {
    const handler = (_event, session) => callback(session);
    ipcRenderer.on('session:changed', handler);
    return () => ipcRenderer.removeListener('session:changed', handler);
  },
  onReconnectChanged: (callback) => {
    const handler = (_event, info) => callback(info);
    ipcRenderer.on('reconnect:changed', handler);
    return () => ipcRenderer.removeListener('reconnect:changed', handler);
  },
});
