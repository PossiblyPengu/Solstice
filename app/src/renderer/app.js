'use strict';

// The window: it draws the screen the view describes, keeps the view in step
// with the app, and answers what is pressed. Plain DOM and no build step, so
// what ships is exactly the files in this folder. The Deck's screens are in
// deck.js, the PC's in pc.js.

const root = document.getElementById('app');
let toastTimer = null;

const isHost = () => view.data.role === 'host';

function screens() {
  return isHost() ? PC_SCREENS : DECK_SCREENS;
}

// The small list under the PC chip: every saved PC, with its status dot, so
// another one can be made current without leaving the library.
function pcMenu() {
  if (!view.pcMenu) {
    return '';
  }
  const hosts = Array.isArray(view.data.hosts) ? view.data.hosts : [];
  const current = view.data.host;
  return `
    <div class="pcmenu" role="menu" aria-label="Saved PCs">
      ${hosts.map((entry) => {
        const isCurrent = entry.id === current?.id;
        return `
        <button class="pcmenuitem ${isCurrent ? 'current' : ''}" data-action="pc-select" data-id="${escapeHtml(entry.id)}"
          role="menuitem">
          ${sunMark(view.answers[entry.id])}
          <span class="pcmenuname">${escapeHtml(entry.name)}</span>
          <span class="pcmenuaddr">${escapeHtml(entry.address)}</span>
          ${isCurrent ? '<span class="pcmenucheck">Current</span>' : ''}
        </button>`;
      }).join('') || '<p class="quiet">No PC saved yet.</p>'}
    </div>`;
}

// ---- drawing -----------------------------------------------------------------------

function topBar() {
  const { host, hostStatus } = view.data;
  const ready = !isHost() || hostStatus?.installed;
  const tabs = ready ? screens().map(({ id, label }) => {
    const waiting = isHost() && id === 'overview' && view.screen !== 'overview' && view.pending.length;
    return `<button class="tab ${id === view.screen ? 'on' : ''}" data-action="screen" data-screen="${id}"${
      id === view.screen ? ' aria-current="page"' : ''}>${label}${waiting ? `<span class="count">${view.pending.length}</span>` : ''}</button>`;
  }).join('') : '';
  return `
    <header class="top">
      <div class="brand">${sunMark(null)}Solstice</div>
      <nav class="tabs" aria-label="Screens">
        ${view.pad ? '<span class="glyph wide">L1</span>' : ''}${tabs}${view.pad ? '<span class="glyph wide">R1</span>' : ''}
      </nav>
      <span class="spacer"></span>
      ${!isHost() && host ? `<div class="chipwrap">
        <button class="chip ${view.pcMenu ? 'open' : ''}" data-action="pc-menu" title="Switch PC"
          aria-expanded="${view.pcMenu ? 'true' : 'false'}">${
          sunMark(view.answers[host.id])}<span>${escapeHtml(host.name)}</span></button>
        ${pcMenu()}
      </div>` : ''}
      ${isHost() ? '' : button('Quit', 'quit', { kind: 'plain' })}
    </header>`;
}

// What the controller's buttons do here, once one is in use.
function padBar() {
  if (!view.pad) {
    return '';
  }
  const list = inList();
  const hints = [
    ['A', list ? 'Open' : 'Choose'],
    ...(aboutGame() ? [['X', isPinned(currentGame()) ? 'Unpin' : 'Pin'], ['Y', 'Quality']] : []),
    // Worth a word once the list is longer than the screen.
    ...(list && view.data.games.length > 21 ? [['L2 R2', 'Next letter']] : []),
    ['B', view.sheet ? 'Close' : list ? 'To the top' : 'Back'],
  ];
  return `<footer class="padbar">${hints.map(([glyph, label]) => `<span><span class="glyph ${glyph.length > 1 ? 'wide' : ''}">${glyph}</span>${label}</span>`).join('')}</footer>`;
}

// On the Deck, with the list of games in front, or a page of one of them.
const inGames = () => !view.sheet && !isHost() && view.screen === 'games' && view.data.host && view.data.games.length > 0;
const inList = () => inGames() && !pageGame();
// Whether X and Y have a game to act on: not the one being streamed, whose
// quality is switched on its page.
const aboutGame = () => inGames() && !(view.data.session && currentGame() === view.data.session.app);

function render() {
  if (!view.data) {
    return;
  }
  const list = screens();
  const screen = list.find(({ id }) => id === view.screen) || list[0];
  view.screen = screen.id;
  document.documentElement.classList.toggle('pc', isHost());
  document.documentElement.classList.toggle('pad', view.pad);
  const content = isHost() && !view.data.hostStatus?.installed ? setupScreen() : screen.content();
  // A game's page takes the whole window.
  draw(root, `
    ${!isHost() && screen.id === 'games' && view.data.host && pageGame() ? '' : topBar()}
    <main class="body" data-key="${view.data.role}-${screen.id}">${content}</main>
    ${padBar()}
    ${sheet()}
    <div class="toasts" role="status">${view.toast
      ? `<div class="toast ${view.toast.kind}" data-key="${view.toast.id}">${escapeHtml(view.toast.text)}</div>` : ''}</div>`);
  // A controller has to be somewhere: when what it was on is gone, it goes to
  // the first thing that makes sense.
  if (view.pad && !focusables().includes(document.activeElement)) {
    focusFirst();
  }
}

function say(text, kind = 'info') {
  clearTimeout(toastTimer);
  view.toast = text ? { text, kind, id: Date.now() } : null;
  if (text) {
    toastTimer = setTimeout(() => say(null), kind === 'error' ? 12000 : 5000);
  }
  render();
}

function report(result, done) {
  say(result.ok ? done : result.message, result.ok ? 'ok' : 'error');
}

// Run something that takes a moment, with its button saying so meanwhile.
async function during(name, work) {
  if (view.busy === name) {
    return undefined;
  }
  view.busy = name;
  render();
  try {
    return await work();
  } finally {
    view.busy = null;
    render();
  }
}

function take(state) {
  if (state) {
    view.data = state;
  }
}

// Closing a sheet goes back to the button that opened it.
let sheetFrom = null;

function openSheet(value) {
  if (!view.sheet) {
    sheetFrom = document.activeElement;
  }
  view.sheet = value;
  document.activeElement?.blur();
  render();
  focusFirst();
}

function closeSheet() {
  view.sheet = null;
  render();
  if (focusables().includes(sheetFrom)) {
    sheetFrom.focus();
  }
}

// A game's page, and back to where the list was.
function openPage(app) {
  if (!pageGame()) {
    view.listAt = document.querySelector('.shelves')?.scrollTop || 0;
  }
  view.selected = app;
  view.page = app;
  render();
  focusFirst();
}

function closePage() {
  view.page = null;
  render();
  const list = document.querySelector('.shelves');
  if (list) {
    list.scrollTop = view.listAt;
  }
  focusFirst();
}

function show(screen, pane = null) {
  view.screen = screen;
  view.pane = pane;
  view.page = null;
  render();
  if (screen === 'pcs') {
    checkAll();
    // Only a search that is asked for, or one with no PC saved at all, goes
    // through the whole network.
    searchHosts(false);
  }
}

async function loadDiagnostics() {
  view.diagnostics = null;
  render();
  view.diagnostics = await window.solstice.getDiagnostics();
  render();
}

// ---- the PCs -------------------------------------------------------------------------

async function checkHost(host) {
  const online = await window.solstice.probe(host.address);
  if (host.id === view.data.host?.id) {
    const open = online ? await window.solstice.openGame() : null;
    if (host.id === view.data.host?.id) {
      view.openGame = open;
    }
  }
  view.answers[host.id] = online;
  render();
  return view.answers[host.id];
}

function checkAll() {
  view.data.hosts.forEach(checkHost);
}

// Ask the current PC whether it is there and, if so, what it offers now: games
// added on the PC then appear here without being asked for.
async function meetHost() {
  const { host } = view.data;
  if (!host || !(await checkHost(host)) || !view.data.games.length) {
    return;
  }
  const result = await window.solstice.refreshApps();
  if (result.ok) {
    take(result.state);
    render();
  }
}

async function searchHosts(sweep) {
  if (view.searching) {
    return;
  }
  view.searching = true;
  render();
  const result = await window.solstice.discoverHosts(sweep);
  view.searching = false;
  if (result.ok) {
    view.found = result.found;
    render();
  } else {
    say(result.message, 'error');
  }
}

async function replaceGame(app) {
  const closed = await window.solstice.quitGame();
  take(closed.state);
  if (closed.ok) {
    await startStream(app);
  } else {
    say(closed.message, 'error');
  }
}

async function startStream(app) {
  const started = await window.solstice.startStream(app);
  take(started.state);
  if (started.ok) {
    view.page = app;
  }
  say(started.ok ? null : started.message, 'error');
}

// ---- choices ---------------------------------------------------------------------------

function savePreset(mode, key, value) {
  const presets = { ...view.data.presets, [mode]: { ...view.data.presets[mode], [key]: value } };
  return window.solstice.setPresets(view.data.presetMode, presets).then(take);
}

function saveInput(key, value) {
  const { host } = view.data;
  return window.solstice.setHostInput(host.id, { ...(host.input || {}), [key]: value }).then(take);
}

async function saveHostOptions(values) {
  const saved = await window.solstice.setHostOptions(values);
  take(saved.state);
  say(!saved.ok ? saved.message : view.data.hostStatus.needsRestart ? 'Used after this stream, once hosting is restarted.' : null,
    saved.ok ? 'info' : 'error');
}

// What a choice lists, what it is now, and where it goes. `custom` shows a
// field for a value of one's own, read by `parse`: null is not one.
function choiceFor({ field: name, mode, app }) {
  const preset = view.data.presets[mode];
  const positive = (scale) => (text) => {
    const value = Math.round(Number.parseFloat(text) * scale);
    return value > 0 ? value : null;
  };
  switch (name) {
    case 'game-preset':
      return {
        title: `Quality for ${app}`,
        options: [
          ['auto', `Same as every game: ${presetName(view.data.presetMode)}`],
          ['handheld', 'Handheld', qualityText('handheld')],
          ['docked', 'Docked', qualityText('docked')],
          ['custom', 'Custom', qualityText('custom')],
        ],
        current: ownPreset(app) || 'auto',
        apply: (value) => window.solstice.setGamePreset(app, value).then(take),
      };
    case 'resolution':
      return {
        title: `${presetName(mode)} resolution`,
        options: RESOLUTIONS,
        current: preset.resolution,
        custom: '1600x900',
        parse: (text) => (/^\s*(\d{3,5})\s*[x×]\s*(\d{3,5})\s*$/i.exec(text)?.slice(1).join('x') || null),
        apply: (value) => savePreset(mode, name, value),
      };
    case 'fps':
      return { title: `${presetName(mode)} frame rate`, options: RATES, current: preset.fps, custom: '75', parse: positive(1), apply: (value) => savePreset(mode, name, value) };
    case 'bitrate':
      return { title: `${presetName(mode)} bitrate`, options: BITRATES, current: preset.bitrate, custom: 'Mbps, for example 25', parse: positive(1000), apply: (value) => savePreset(mode, name, value) };
    case 'videoCodec':
      return { title: `${presetName(mode)} video codec`, options: CODECS, current: preset.videoCodec, apply: (value) => savePreset(mode, name, value) };
    case 'gamepad': {
      const { gamepad, gamepads } = view.data.hostStatus.options;
      return { title: 'Controller type', options: GAMEPADS.filter(([type]) => gamepads.includes(type)), current: gamepad, apply: (value) => saveHostOptions({ gamepad: value }) };
    }
    default:
      return { title: 'Send system keys', options: SYSTEM_KEYS, current: view.data.host.input?.captureSystemKeys || 'fullscreen', apply: (value) => saveInput(name, value) };
  }
}

// ---- what can be pressed ------------------------------------------------------------------

const ACTIONS = {
  quit: () => window.solstice.quit(),

  screen: ({ screen }) => show(screen),

  'pc-menu': () => {
    view.pcMenu = !view.pcMenu;
    if (view.pcMenu) {
      checkAll();
    }
    render();
  },

  'pc-select': async ({ id }) => {
    view.pcMenu = false;
    await ACTIONS['select-host']({ id });
  },

  'clear-search': () => {
    view.search = '';
    render();
  },

  'test-connection': () => during('test-connection', async () => {
    const result = await window.solstice.testConnection();
    const { host } = view.data;
    if (host) {
      view.answers[host.id] = result.online === true;
    }
    say(result.message, result.ok ? 'ok' : 'error');
  }),

  pane: ({ pane }) => {
    view.pane = pane;
    render();
    if (pane === 'diagnostics') {
      loadDiagnostics();
    }
  },

  // The scrim closes the sheet, except while a PIN is on it: that has to stay
  // in sight or be cancelled on purpose.
  'close-sheet': () => {
    if (view.sheet?.kind !== 'pair' || view.sheet.state === 'failed') {
      closeSheet();
    }
  },

  choose: (data) => openSheet({ kind: 'choice', ...choiceFor(data) }),

  pick: async ({ value }) => {
    const { apply } = view.sheet;
    await apply(value);
    closeSheet();
  },

  'pick-own': async () => {
    const { parse, apply, own } = view.sheet;
    const value = parse(own || '');
    if (value === null) {
      say('That value cannot be used here.', 'error');
      return;
    }
    await apply(value);
    closeSheet();
  },

  // ---- the library ----

  'open-page': ({ app }) => openPage(app),

  'close-page': () => closePage(),

  // A sleeping PC would take the request and fail at it, so it is asked first
  // whether it is there.
  stream: () => during('stream', async () => {
    const app = currentGame();
    const { host } = view.data;
    if (await checkHost(host)) {
      // The PC runs one game at a time. Its bare desktop loses nothing by
      // being closed; anything else is asked about first.
      if (view.openGame && view.openGame !== app && view.openGame !== 'Desktop') {
        openSheet({
          kind: 'confirm',
          title: `Close ${view.openGame} first?`,
          text: `It is still open on ${host.name}, which runs one game at a time. Anything not saved in it is lost.`,
          label: `Close it and stream ${app}`,
          action: 'replace-game',
          data: { app },
        });
        return;
      }
      await (view.openGame && view.openGame !== app ? replaceGame(app) : startStream(app));
    } else if (host.mac) {
      openSheet({ kind: 'wake', app });
    } else {
      say(`${host.name} does not answer. Save its MAC address under PCs to wake it from here.`, 'error');
    }
  }),

  pin: async ({ app }) => {
    const pinned = !isPinned(app);
    take(await window.solstice.setPinned(app, pinned));
    render();
  },

  'add-steam': ({ app }) => during('add-steam', async () => {
    const added = await window.solstice.addToSteam(app);
    take(added.state);
    report(added, added.updated
      ? `The Steam shortcut for ${app} was updated.`
      : `${app} is in your Steam library after Steam restarts.`);
  }),

  refresh: () => during('refresh', async () => {
    const result = await window.solstice.refreshApps();
    take(result.state);
    report(result, `${view.data.games.length} games on ${view.data.host?.name}.`);
  }),

  probe: () => during('probe', async () => {
    await meetHost();
    const { host } = view.data;
    if (!view.answers[host.id]) {
      say(`${host.name} does not answer. Check that it is on and that Solstice is hosting on it.`, 'error');
    }
  }),

  // ---- a running stream ----

  stop: () => {
    if (view.data.confirmQuit !== false) {
      openSheet({
        kind: 'confirm',
        title: 'End the stream?',
        text: 'The stream ends and Solstice goes back to the library. The game on the PC may not have saved.',
        label: 'End stream',
        action: 'stop-confirm',
      });
      return;
    }
    return ACTIONS['stop-confirm']();
  },

  'stop-confirm': () => during('stop', async () => {
    closeSheet();
    take(await window.solstice.stopStream());
    render();
  }),

  reconnect: () => during('reconnect', async () => {
    const result = await window.solstice.reconnect();
    take(result.state);
    if (!result.ok) {
      say(result.message, 'error');
    }
  }),

  'replace-game': ({ app }) => during('stream', async () => {
    closeSheet();
    await replaceGame(app);
  }),

  'ask-quit-game': () => {
    if (view.data.confirmQuit === false) {
      return ACTIONS['quit-game']();
    }
    return openSheet({
      kind: 'confirm',
      title: `Quit ${view.data.session?.app || view.openGame}?`,
      text: 'The game closes on the PC. Anything not saved in it is lost.',
      label: 'Quit game',
      action: 'quit-game',
    });
  },

  'quit-game': () => during('quit-game', async () => {
    closeSheet();
    const result = await window.solstice.quitGame();
    take(result.state);
    if (result.ok) {
      view.openGame = null;
    }
    report(result, 'The game was closed on the PC.');
  }),

  'session-preset': ({ mode }) => during('session-preset', async () => {
    const switched = await window.solstice.switchSessionPreset(mode);
    take(switched.state);
    report(switched, `Now streaming with ${presetName(mode)} quality.`);
  }),

  // ---- PCs ----

  'search-hosts': () => searchHosts(true),

  'add-host': () => openSheet({ kind: 'pc', id: null, name: '', address: '', mac: '' }),

  'edit-host': ({ id }) => {
    const host = view.data.hosts.find((entry) => entry.id === id);
    openSheet({ kind: 'pc', id, name: host.name, address: host.address, mac: host.mac || '' });
  },

  'save-host': () => during('save-host', async () => {
    const { id, name, address, mac } = view.sheet;
    const saved = await window.solstice.saveHost({ id: id || undefined, name, address, mac });
    if (!saved.ok) {
      say(saved.message, 'error');
      return;
    }
    take(saved.state);
    view.sheet = null;
    view.selected = null;
    if (!id) {
      view.screen = 'games';
    }
    meetHost();
  }),

  'add-found': async ({ uid }) => {
    const entry = view.found.find((pc) => pc.uid === uid);
    const known = view.data.hosts.find((host) => host.id === entry.saved);
    const saved = await window.solstice.saveHost({
      id: known?.id,
      name: known?.name || entry.name,
      address: entry.address,
      mac: known?.mac || entry.mac,
      uid: entry.uid,
    });
    if (!saved.ok) {
      say(saved.message, 'error');
      return;
    }
    entry.saved = saved.state.host.id;
    entry.moved = false;
    take(saved.state);
    view.selected = null;
    // The library is where the next step is: pairing, or the PC's games.
    view.screen = 'games';
    say(known ? `${known.name} is now at ${entry.address}.` : null, 'ok');
    meetHost();
  },

  'select-host': async ({ id }) => {
    view.pcMenu = false;
    view.search = '';
    take(await window.solstice.selectHost(id));
    view.selected = null;
    show('games');
    meetHost();
  },

  'ask-remove-host': ({ id }) => {
    const host = view.data.hosts.find((entry) => entry.id === id);
    openSheet({
      kind: 'confirm',
      title: `Remove ${host.name}?`,
      text: 'Its pinned games, their quality choices and the shortcuts Solstice added to Steam go with it. Nothing changes on the PC.',
      label: 'Remove',
      action: 'remove-host',
      data: { id },
    });
  },

  'remove-host': async ({ id }) => {
    take(await window.solstice.removeHost(id));
    view.selected = null;
    for (const entry of view.found || []) {
      if (entry.saved === id) {
        entry.saved = null;
        entry.moved = false;
      }
    }
    closeSheet();
    meetHost();
  },

  wake: () => during('wake', async () => {
    const { host } = view.data;
    const woken = await window.solstice.wakeHost();
    take(woken.state);
    view.answers[host.id] = woken.online === true;
    report(woken, `${host.name} is awake.`);
    return woken.ok;
  }),

  'wake-stream': async () => {
    const { app } = view.sheet;
    if (await ACTIONS.wake()) {
      closeSheet();
      view.selected = app;
      await ACTIONS.stream();
    }
  },

  // ---- pairing, from the Deck ----

  pair: async () => {
    const { host } = view.data;
    // The sheet goes up first: a very fast failure must still land in it.
    openSheet({ kind: 'pair', name: host.name, pin: '', state: 'waiting' });
    const started = await window.solstice.startPairing();
    if (!started.ok) {
      view.sheet = null;
      say(started.message, 'error');
      return;
    }
    if (view.sheet?.kind === 'pair') {
      view.sheet.pin = started.pin;
      render();
    }
  },

  'cancel-pairing': async () => {
    await window.solstice.cancelPairing();
    closeSheet();
  },

  // ---- settings ----

  'use-preset': async ({ mode }) => {
    take(await window.solstice.setPresetMode(mode));
    render();
  },

  'preset-hdr': async ({ mode }) => {
    await savePreset(mode, 'hdr', !view.data.presets[mode].hdr);
    render();
  },

  'input-toggle': async ({ input }) => {
    await saveInput(input, !view.data.host.input?.[input]);
    render();
  },

  'stats-on-start': async () => {
    take(await window.solstice.setStatsOnStart(!view.data.statsOnStart));
    render();
  },

  'confirm-quit': async () => {
    take(await window.solstice.setConfirmQuit(view.data.confirmQuit === false));
    render();
  },

  'backup-save': () => during('backup-save', async () => {
    const saved = await window.solstice.saveBackup();
    if (saved.canceled) {
      return;
    }
    say(saved.ok ? `Backup saved to ${saved.path}.` : saved.message, saved.ok ? 'ok' : 'error');
  }),

  'backup-load': () => during('backup-load', async () => {
    const loaded = await window.solstice.loadBackup();
    if (loaded.canceled) {
      return;
    }
    if (loaded.state) {
      take(loaded.state);
    }
    say(loaded.ok ? 'The backup was loaded.' : loaded.message, loaded.ok ? 'ok' : 'error');
    render();
  }),

  'open-game-input': ({ app }) => openSheet({ kind: 'game-input', app }),

  'cycle-game-input': async ({ app, field }) => {
    const hostInput = view.data.host?.input || {};
    const current = { ...hostInput, ...(view.data.gameInputs?.[app] || {}) };
    const step = (values, value) => values[(values.indexOf(value) + 1) % values.length];
    const next = { ...current };
    if (field === 'captureSystemKeys') {
      next.captureSystemKeys = step(SYSTEM_KEYS.map(([value]) => value), current.captureSystemKeys || 'fullscreen');
    }
    take(await window.solstice.setGameInput(app, next));
    render();
  },

  'toggle-game-input': async ({ app, field }) => {
    const hostInput = view.data.host?.input || {};
    const current = { ...hostInput, ...(view.data.gameInputs?.[app] || {}) };
    take(await window.solstice.setGameInput(app, { ...current, [field]: !current[field] }));
    render();
  },

  'reset-game-input': async ({ app }) => {
    take(await window.solstice.setGameInput(app, null));
    render();
  },

  'open-game-command': ({ app }) => openSheet({
    kind: 'game-command',
    app,
    value: view.data.gameCommands?.[app] || app,
  }),

  'save-game-command': async () => {
    const { app } = view.sheet;
    const value = view.sheet.command ?? view.sheet.value ?? '';
    take(await window.solstice.setGameCommand(app, value));
    closeSheet();
    say(value.trim() ? `${app} will launch with "${value.trim()}".` : `${app} now streams under its own name.`, 'ok');
  },

  'reset-game-command': async ({ app }) => {
    take(await window.solstice.setGameCommand(app, null));
    closeSheet();
    say(`${app} now streams under its own name.`, 'ok');
  },

  'download-engine': () => during('engine', async () => {
    const downloaded = await window.solstice.downloadEngine();
    take(downloaded.state);
    report(downloaded, 'The streaming engine is installed.');
  }),

  role: async () => {
    take(await window.solstice.setRole(isHost() ? 'client' : 'host'));
    view.screen = null;
    view.pane = null;
    render();
    arrive();
  },

  'copy-diagnostics': async () => {
    report(await window.solstice.copyReport(diagnosticsReport()), 'The report is on the clipboard.');
  },

  'update-check': async () => {
    view.data.update = await window.solstice.checkForUpdate();
    render();
  },

  'update-download': async () => {
    view.data.update = await window.solstice.downloadUpdate();
    render();
  },

  'update-install': () => window.solstice.installUpdate(),

  // ---- hosting ----

  'host-install': () => during('install', async () => {
    const installed = await window.solstice.installHostEngine();
    take(installed.state);
    report(installed, 'This PC is ready for your Deck.');
  }),

  'host-start': () => during('start', async () => {
    const started = await window.solstice.startHost();
    take(started.state);
    say(started.ok ? null : started.message, 'error');
  }),

  'host-stop': () => during('stop', async () => {
    const stopped = await window.solstice.stopHost();
    take(stopped.state);
    say(stopped.ok ? null : stopped.message, 'error');
  }),

  'host-firewall': () => during('firewall', async () => {
    const opened = await window.solstice.openHostFirewall();
    take(opened.state);
    report(opened, 'Windows Firewall now lets your Deck in.');
  }),

  'host-restart': () => during('start', async () => {
    const restarted = await window.solstice.restartHost();
    take(restarted.state);
    report(restarted, 'Hosting was restarted.');
  }),

  'driver-page': () => window.solstice.openDriverPage(),

  'match-screen': () => saveHostOptions({ matchScreen: !view.data.hostStatus.options.matchScreen }),

  'host-login': async () => {
    take(await window.solstice.setStartAtLogin(!view.data.hostStatus.startAtLogin));
    render();
  },

  'host-web-ui': async () => {
    const opened = await window.solstice.openWebUi();
    if (!opened.ok) {
      say(opened.message, 'error');
    }
  },

  // ---- the games a PC offers ----

  'scan-games': async () => {
    view.scan = { loading: true, found: [], failed: [], folders: [], picked: new Set() };
    show('games');
    let result;
    try {
      result = await window.solstice.scanGames();
    } catch (error) {
      view.scan = null;
      throw error;
    }
    // Every new game starts out picked: most people want them all. The ones
    // passed over before don't, nor does what may be no game, or a whole
    // collection for an emulator.
    view.scan = {
      ...result,
      loading: false,
      picked: new Set(result.found.filter((game) => !game.added && game.kind === 'game' && !game.passed).map((game) => game.id)),
    };
    render();
  },

  'pick-game': ({ id }) => {
    const { picked } = view.scan;
    if (!picked.delete(id)) {
      picked.add(id);
    }
    render();
  },

  'pick-all': ({ kind }) => {
    const { found, picked } = view.scan;
    const open = found.filter((game) => !game.added && game.kind === kind).map((game) => game.id);
    const all = open.every((id) => picked.has(id));
    open.forEach((id) => (all ? picked.delete(id) : picked.add(id)));
    render();
  },

  'add-folder': async () => {
    const chosen = await window.solstice.addGameFolder();
    if (!chosen.canceled) {
      await ACTIONS['scan-games']();
    }
  },

  'remove-folder': async ({ folder }) => {
    await window.solstice.removeGameFolder(folder);
    view.scan.folders = view.scan.folders.filter((one) => one !== folder);
    render();
  },

  'add-program': () => during('add-program', async () => {
    const result = await window.solstice.addProgram();
    take(result.state);
    if (!result.canceled) {
      report(result, `${result.name} added. Your Deck shows it the next time it opens or refreshes.`);
    }
  }),

  'close-scan': () => {
    view.scan = null;
    render();
  },

  'add-games': () => during('add-games', async () => {
    const result = await window.solstice.addGames([...view.scan.picked]);
    take(result.state);
    if (result.ok) {
      view.scan = null;
    }
    report(result, `${result.added} game${result.added === 1 ? '' : 's'} added. Your Deck shows them the next time it opens or refreshes.`);
  }),

  'remove-game': async ({ id, name }) => {
    const removed = await window.solstice.removeGame(id);
    take(removed.state);
    report(removed, `${name} is no longer on offer. The game itself is untouched.`);
  },

  // ---- their covers ----

  cover: ({ index, name }) => {
    say(null);
    openSheet({ kind: 'cover', index: Number(index), name, query: '', covers: [] });
    return searchCovers();
  },

  'cover-search': () => searchCovers(),

  'cover-use': ({ cover: key }) => {
    view.sheet.using = key;
    return changeCover((game) => window.solstice.useCover(game, key));
  },

  'cover-file': () => changeCover((game) => window.solstice.useCoverFile(game)),

  'cover-clear': () => changeCover((game) => window.solstice.clearCover(game)),

  'find-covers': () => during('find-covers', async () => {
    const result = await window.solstice.findMissingCovers();
    take(result.state);
    if (!result.ok) {
      say(result.message, 'error');
      return;
    }
    const found = `${result.found || 'No'} cover${result.found === 1 ? '' : 's'} found.`;
    const left = result.left ? ` Pick a game that is still without one to search for it yourself.` : ' Your Deck shows them the next time it opens or refreshes.';
    say(`${found}${left}`, result.found ? 'ok' : 'info');
  }),

  // ---- pairing, from the PC ----

  'pair-trust': ({ id }) => {
    view.pins[id] = { ...view.pins[id], trust: !view.pins[id]?.trust };
    render();
  },

  'pair-approve': async ({ id, name }) => {
    const { pin = '', trust = false } = view.pins[id] || {};
    if (!/^\d{4}$/.test(pin)) {
      say('Type the four digits the Deck shows.', 'error');
      return;
    }
    const approved = await window.solstice.approvePairing({ pairingId: id, pin, name, trust });
    take(approved.state);
    await readPending();
    report(approved, `${name} is paired.`);
  },

  'pair-deny': async ({ id }) => {
    const denied = await window.solstice.denyPairing(id);
    await readPending();
    say(denied.ok ? null : denied.message, 'error');
  },

  'unpair-client': ({ uuid, name }) => during('unpair', async () => {
    const unpaired = await window.solstice.unpairClient(uuid);
    take(unpaired.state);
    report(unpaired, `${name} was unpaired.`);
  }),

  untrust: async ({ address }) => {
    take(await window.solstice.untrustDevice(address));
    render();
  },
};

// Look for covers for the game the sheet is about: by its own name, or by what
// was typed instead.
async function searchCovers() {
  const open = view.sheet;
  open.searching = true;
  render();
  const { index, name, query } = open;
  const result = await window.solstice.searchCovers({ index, name }, query).finally(() => { open.searching = false; });
  open.covers = result.covers;
  open.message = result.ok
    ? (result.covers.length ? null : 'No covers found. Try a shorter name, or the English one.')
    : result.message;
  render();
}

async function changeCover(change) {
  const { index, name } = view.sheet;
  const open = view.sheet;
  await during('cover', async () => {
    const result = await change({ index, name });
    take(result.state);
    if (result.canceled) {
      return;
    }
    if (result.ok && view.sheet === open) {
      view.sheet = null;
    }
    report(result, `The cover of ${name} was changed. Your Deck shows it the next time it opens or refreshes.`);
  });
}

async function act(action, data = {}) {
  try {
    await ACTIONS[action]?.(data);
  } catch (error) {
    console.error(`Solstice: ${action} failed`, error);
    say('That did not work. Diagnostics, under Settings, may say why.', 'error');
  }
}

async function readPending() {
  const listed = await window.solstice.pendingPairings();
  view.pending = listed.ok ? listed.pending : [];
  take(listed.state);
  for (const id of Object.keys(view.pins)) {
    if (!view.pending.some((request) => request.id === id)) {
      delete view.pins[id];
    }
  }
  return listed;
}

// One step back: out of the sheet, the scan or the screen.
function goBack() {
  if (view.sheet) {
    act(view.sheet.kind === 'pair' && view.sheet.state !== 'failed' ? 'cancel-pairing' : 'close-sheet');
  } else if (view.scan && !view.scan.loading) {
    act('close-scan');
  } else if (!isHost() && view.screen === 'games' && pageGame()) {
    closePage();
  } else if (document.activeElement?.closest('.panebody')) {
    document.querySelector('.pane.on').focus();
  } else if (view.screen !== screens()[0].id) {
    show(screens()[0].id);
  } else if (inList()) {
    // Next to the tabs and everything else above the games.
    goTo(document.querySelector('.shelves .tile'));
    document.querySelector('.shelves').scrollTo({ top: 0, behavior: 'smooth' });
  }
}

// Onto a game in the list, which is then the one X and Y are about.
function goTo(tile, block = 'nearest') {
  tile.focus({ preventScroll: true });
  tile.scrollIntoView({ block, behavior: 'smooth' });
  view.selected = tile.dataset.app;
  render();
}

// Through a long list by first letter, and by shelf where a shelf is not in
// alphabetical order.
function jump(step) {
  const tiles = [...document.querySelectorAll('.shelves .tile')];
  const last = tiles.at(-1)?.closest('section');
  const letter = (tile) => {
    const [first] = tile.dataset.app.normalize('NFD').toUpperCase();
    return /\p{L}/u.test(first) ? first : '#';
  };
  const groups = tiles.map((tile) => (tile.closest('section') === last ? letter(tile) : tile.closest('section').dataset.key));
  const starts = [...groups.keys()].filter((at) => groups[at] !== groups[at - 1]);
  const at = tiles.findIndex((tile) => tile.dataset.app === currentGame());
  const next = step > 0 ? starts.find((start) => start > at) : starts.findLast((start) => start < at);
  if (next !== undefined) {
    goTo(tiles[next], 'center');
  }
}

// ---- pointer, keyboard and controller ------------------------------------------------------

document.addEventListener('click', (event) => {
  const target = event.target.closest('[data-action]');
  if (view.pcMenu && !event.target.closest('.chipwrap')) {
    view.pcMenu = false;
    if (!target) {
      render();
      return;
    }
  }
  // A click inside the sheet must not reach the scrim behind it.
  if (target && !(target.classList.contains('scrim') && event.target !== target)) {
    act(target.dataset.action, { ...target.dataset });
  }
});

document.addEventListener('pointerdown', () => {
  if (view.pad) {
    view.pad = false;
    render();
  }
});

document.addEventListener('input', (event) => {
  const { field: name, id } = event.target.dataset;
  if (name === 'search') {
    view.search = event.target.value;
    render();
  } else if (name === 'pair-pin') {
    event.target.value = event.target.value.replace(/\D/g, '').slice(0, 4);
    view.pins[id] = { ...view.pins[id], pin: event.target.value };
  } else if (name && view.sheet) {
    view.sheet[name] = event.target.value;
  }
});

// Pictures that cannot be shown make way for the drawn cover.
document.addEventListener('error', (event) => {
  if (event.target.nodeName === 'IMG') {
    view.broken.add(event.target.getAttribute('src'));
    render();
  }
}, true);

// The list remembers the game it is at.
function move(direction) {
  const to = moveFocus(direction);
  if (to?.matches('.shelves .tile') && view.selected !== to.dataset.app) {
    view.selected = to.dataset.app;
    render();
  }
}

const ARROWS = { ArrowUp: 'up', ArrowDown: 'down', ArrowLeft: 'left', ArrowRight: 'right' };

document.addEventListener('keydown', (event) => {
  const typing = event.target.nodeName === 'INPUT';
  if (event.key === 'Escape') {
    goBack();
  } else if (event.key === 'Enter' && typing) {
    const next = event.target.closest('.sheet, .request')?.querySelector('.primary, [data-action="pick-own"]');
    next?.click();
  } else if (ARROWS[event.key] && !(typing && /Left|Right/.test(event.key))) {
    event.preventDefault();
    move(ARROWS[event.key]);
  } else if (/^Page(Up|Down)$/.test(event.key) && inList()) {
    event.preventDefault();
    jump(event.key === 'PageDown' ? 1 : -1);
  }
});

watchController((press) => {
  if (!view.data) {
    return;
  }
  if (!view.pad) {
    view.pad = true;
    render();
    // The first press only shows where the controller is.
    if (press === 'a' && document.activeElement === document.body) {
      return;
    }
  }
  if (ARROWS[`Arrow${press[0].toUpperCase()}${press.slice(1)}`]) {
    move(press);
  } else if (press === 'a') {
    document.activeElement?.click();
  } else if (press === 'b') {
    goBack();
  } else if ((press === 'l2' || press === 'r2') && inList()) {
    jump(press === 'r2' ? 1 : -1);
  } else if ((press === 'l1' || press === 'r1') && document.querySelector('.tabs') && !view.sheet) {
    const list = screens();
    const at = list.findIndex(({ id }) => id === view.screen);
    show(list[(at + (press === 'l1' ? list.length - 1 : 1)) % list.length].id);
    focusFirst();
  } else if (press === 'x' && aboutGame()) {
    act('pin', { app: currentGame() });
  } else if (press === 'y' && aboutGame()) {
    act('choose', { field: 'game-preset', app: currentGame() });
  }
});

// ---- keeping up with the app -----------------------------------------------------------------

// The first look at a side: the Deck meets its PC, or searches for one.
function arrive() {
  if (isHost()) {
    readPending().then(render);
  } else if (view.data.host) {
    meetHost();
  } else {
    searchHosts(true);
  }
}

async function load() {
  take(await window.solstice.getState());
  // Started from Steam, straight into a game.
  view.page = view.data.session?.app || null;
  render();
  arrive();

  // Streams start and end, and Decks ask to pair, without this window being
  // told, so the PC's screens look again every few seconds.
  setInterval(async () => {
    if (!isHost()) {
      return;
    }
    const listed = await readPending();
    view.data.hostStatus = await window.solstice.hostStatus();
    if (listed.approved) {
      say(listed.approved === 1 ? 'A device you trust was paired.' : `${listed.approved} devices you trust were paired.`, 'ok');
    }
    render();
  }, 4000);

  window.solstice.onPairResult(async (result) => {
    if (view.sheet?.kind !== 'pair') {
      return;
    }
    if (result.ok) {
      view.sheet = null;
      take(await window.solstice.getState());
      view.answers[view.data.host.id] = true;
      say(`Paired. Fetching the games on ${view.data.host.name}.`, 'ok');
    } else {
      view.sheet = { ...view.sheet, state: 'failed', message: result.message };
      render();
    }
  });

  const reload = async () => {
    take(await window.solstice.getState());
    render();
  };
  window.solstice.onPairedApps(reload);
  window.solstice.onArtChanged(reload);
  window.solstice.onDockChanged(reload);
  // The engine can end on its own when the game does: show the library as it
  // is now rather than a stream that is over.
  window.solstice.onSessionChanged(async () => {
    const before = view.data.session?.app;
    take(await window.solstice.getState());
    const now = view.data.session?.app;
    if (now && now !== before) {
      view.screen = 'games';
      view.page = now;
    }
    render();
    if (pageGame() && !view.sheet) {
      focusFirst();
    }
    // What was streamed may still be open on the PC, to come back to.
    if (!view.data.session && view.data.host) {
      checkHost(view.data.host);
    }
  });
  window.solstice.onHostChanged(reload);
  window.solstice.onReconnectChanged((info) => {
    if (view.data) {
      view.data.reconnect = info || null;
    }
    render();
  });
  window.solstice.onNotice(async (notice) => {
    take(await window.solstice.getState());
    say(notice?.text || null, notice?.kind);
  });
  window.solstice.onUpdateChanged((info) => {
    view.data.update = info;
    render();
  });
}

load();
