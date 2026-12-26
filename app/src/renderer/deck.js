'use strict';

// The Deck's screens: the games of the current PC, the PCs, and the settings.

function ownPreset(name) {
  const own = view.data.gamePresets?.[name];
  return own === 'handheld' || own === 'docked' || own === 'custom' ? own : null;
}

function presetName(mode) {
  return mode === 'docked' ? 'Docked' : mode === 'custom' ? 'Custom' : mode === 'handheld' ? 'Handheld' : 'Automatic';
}

function ownInput(name) {
  const own = view.data.gameInputs?.[name];
  return own && typeof own === 'object' ? own : null;
}

function ownCommand(name) {
  const command = view.data.gameCommands?.[name];
  return typeof command === 'string' && command.trim() ? command.trim() : null;
}

function qualityText(mode) {
  const preset = view.data.presets[mode];
  return preset
    ? `${preset.resolution.replace('x', ' × ')}, ${preset.fps} FPS, ${Math.round(preset.bitrate / 1000)} Mbps`
    : 'The engine decides';
}

function isPinned(name) {
  return (view.data.pins || []).includes(name);
}

// The game whose page is open: one that was picked, or the one being streamed.
function pageGame() {
  const { games, session } = view.data;
  return games.includes(view.page) || (view.page && session?.app === view.page) ? view.page : null;
}

// The game the buttons are about: the one whose page is open, else the one
// the list is at, else the last one played.
function currentGame() {
  const { games, host } = view.data;
  return pageGame() || [view.selected, view.openGame, host?.app].find((name) => games.includes(name)) || games[0] || null;
}

function lastPlayed(name) {
  const at = view.data.played?.[name];
  if (!at) {
    return 'Not streamed to this Deck yet';
  }
  const day = (time) => new Date(time).setHours(0, 0, 0, 0);
  const days = Math.round((day(Date.now()) - day(at)) / 86400000);
  if (days <= 0) {
    return 'Last streamed today';
  }
  if (days === 1) {
    return 'Last streamed yesterday';
  }
  return days < 7
    ? `Last streamed ${days} days ago`
    : `Last streamed on ${new Date(at).toLocaleDateString(undefined, { day: 'numeric', month: 'long' })}`;
}

// ---- games ---------------------------------------------------------------------

// Whether the PC answers, and what to do when it does not. A button stays
// usable while it works, so that a controller stays on it.
function hostLine(more = '', test = false) {
  const { host } = view.data;
  const online = view.answers[host.id];
  const testing = view.busy === 'test-connection' ? 'Testing…' : 'Test connection';
  const testButton = test
    ? button(testing, 'test-connection', { kind: 'small', off: view.busy === 'test-connection' })
    : '';
  if (online !== false) {
    return `
      <div class="hostline">
        ${sunMark(online)}<span>${escapeHtml(online ? `${host.name} is ready` : `Checking whether ${host.name} answers`)}</span>
        ${testButton}
        ${online ? more : ''}
      </div>`;
  }
  return `
    <div class="hostline">
      ${sunMark(false)}<span>${escapeHtml(host.name)} does not answer</span>
      ${host.mac ? button(view.busy === 'wake' ? 'Waking…' : 'Wake it', 'wake', { kind: 'small' }) : ''}
      ${testButton}
      ${button(view.busy === 'probe' ? 'Checking…' : 'Check again', 'probe', { kind: 'small' })}
    </div>`;
}

// The quiet line while a dropped stream is picked up again, and the reason and
// Reconnect button once its tries are used up.
function reconnectLine() {
  const info = view.data.reconnect;
  if (!info) {
    return '';
  }
  if (info.state === 'failed') {
    return `
      <div class="hostline reconnectline">
        ${sunMark(false)}<span>${escapeHtml(info.app)} stopped. ${escapeHtml(info.reason || 'It could not be reconnected.')}</span>
        ${button(view.busy === 'reconnect' ? 'Reconnecting…' : 'Reconnect', 'reconnect', { kind: 'small', off: view.busy === 'reconnect' })}
      </div>`;
  }
  return `
    <div class="hostline reconnectline quiet">
      ${sunMark(null)}<span>Reconnecting to ${escapeHtml(info.app)}… (${info.attempt} of ${info.max})</span>
    </div>`;
}

// Above the list: the game that is running, if there is one, else the PC.
function listLine() {
  const { host, session, games } = view.data;
  const running = session?.app || (view.answers[host.id] && games.includes(view.openGame) ? view.openGame : null);
  if (running) {
    return `
      <div class="hostline">
        ${sunMark(true)}<span>${escapeHtml(!session ? `${running} is still open on ${host.name}`
          : `${session.onScreen ? 'Streaming' : 'Starting'} ${running} from ${host.name}`)}</span>
        ${button('Show game', 'open-page', { kind: 'small', data: { app: running } })}
      </div>`;
  }
  return hostLine(games.length ? button(view.busy === 'refresh' ? 'Refreshing…' : 'Refresh games', 'refresh', { kind: 'small' }) : '', true);
}

function option(title, hint, action, data = {}) {
  const extra = Object.entries(data).map(([key, value]) => ` data-${key}="${escapeHtml(value)}"`).join('');
  return `<button class="option" data-key="${action}" data-action="${action}"${extra}>${escapeHtml(title)}<small>${escapeHtml(hint)}</small></button>`;
}

// Everything about one game, on a page of its own. The button that is wanted
// most is the one a controller starts on.
function gamePage(name) {
  const { session, art, host, presets, presetMode } = view.data;
  const picture = art?.[name];
  const backdrop = picture && !view.broken.has(picture)
    ? `<img class="backdrop" src="${escapeHtml(picture)}" alt="" draggable="false" />`
    : `<span class="backdrop tone${tone(name)}"></span>`;

  let eyebrow;
  let line = '';
  let main;
  let options;
  if (session?.app === name) {
    const mode = session.presetMode || presetMode;
    const other = mode === 'handheld' ? 'docked' : 'handheld';
    eyebrow = `${session.onScreen ? 'Streaming' : 'Starting'} from ${host?.name || session.address}${view.data.docked ? ', docked' : ''}`;
    line = view.data.reconnect?.app === name
      ? reconnectLine()
      : `<div class="hostline"><span>${escapeHtml(presetName(mode))}: ${escapeHtml(qualityText(mode))}</span></div>`;
    // Not what a controller is on while the stream still starts: one press too
    // many would end it.
    main = button('End stream', 'stop', { kind: 'primary big', first: session.onScreen, data: { key: 'stop' } });
    options = `
      ${mode === 'auto' ? '' : option(`Switch to ${presetName(other)}`, qualityText(other), 'session-preset', { mode: other })}
      ${option('Quit game on PC', 'Ends the stream too', 'ask-quit-game')}`;
  } else {
    const own = ownPreset(name);
    const mode = own || presetMode;
    const open = name === view.openGame && !session;
    const pinned = isPinned(name);
    eyebrow = open ? `Still open on ${host.name}` : lastPlayed(name);
    line = view.data.reconnect?.app === name
      ? reconnectLine()
      : session ? `<div class="hostline">${sunMark(true)}<span>${escapeHtml(session.app)} is being streamed</span></div>` : hostLine();
    main = session
      ? button(`Go to ${session.app}`, 'open-page', { kind: 'primary big', first: true, data: { key: 'running', app: session.app } })
      : button(view.busy === 'stream' ? 'Starting…' : open ? 'Resume' : 'Stream', 'stream', { kind: 'primary big', first: true, data: { key: 'stream' } });
    options = `
      ${option(`Quality: ${own ? presetName(own) : presetName(presetMode)}`,
        mode === 'auto' || !presets[mode] ? 'The engine decides' : qualityText(mode), 'choose', { field: 'game-preset', app: name })}
      ${option(pinned ? 'Unpin' : 'Pin', pinned ? 'At the top of your games' : 'Keep it at the top of your games', 'pin', { app: name })}
      ${option(view.busy === 'add-steam' ? 'Adding…' : 'Add to Steam', 'Start it from your Steam library', 'add-steam', { app: name })}
      ${option('Input', ownInput(name) ? 'This game\'s own choices' : `Same as ${host.name}'s Controls`, 'open-game-input', { app: name })}
      ${option('Launch command', ownCommand(name) || name, 'open-game-command', { app: name })}
      ${open ? option('Quit game on PC', 'Closes it there', 'ask-quit-game') : ''}`;
  }
  return `
    <section class="gamepage" data-key="page-${escapeHtml(name)}">
      ${backdrop}
      <div class="pagetop"><button class="goback" data-action="close-page">${icon('back')}All games</button></div>
      <div class="pagebody">
        <div class="pageart">${cover(name, picture)}</div>
        <div class="pagetext">
          <div class="eyebrow">${escapeHtml(eyebrow)}</div>
          <h1>${escapeHtml(name)}</h1>
          ${line}
          <div class="actions">${main}</div>
          <div class="options">${options}</div>
        </div>
      </div>
    </section>`;
}

function gameTile(name) {
  const own = ownPreset(name);
  const { session } = view.data;
  return `
    <button class="tile" data-key="${escapeHtml(name)}" data-action="open-page" data-app="${escapeHtml(name)}"${
      name === currentGame() ? ' data-first' : ''}>
      ${cover(name, view.data.art?.[name])}
      <span class="tilename">${isPinned(name) ? icon('pin') : ''}${escapeHtml(name)}</span>
      ${session?.app === name ? '<span class="tag">Streaming</span>'
        : name === view.openGame && !session ? '<span class="tag">Open on PC</span>'
        : own ? `<span class="tag">${presetName(own)}</span>` : ''}
    </button>`;
}

function shelf(title, names) {
  return names.length ? `
    <section data-key="${escapeHtml(title)}">
      <h2>${escapeHtml(title)}</h2>
      <div class="shelf">${names.map(gameTile).join('')}</div>
    </section>` : '';
}

// The search field above the shelves. Pinned and Recently played stay put;
// the rest of the games are narrowed to the ones whose name matches.
function searchRow() {
  const query = view.search || '';
  return `
    <div class="searchrow">
      <input class="search" data-field="search" value="${escapeHtml(query)}" placeholder="Search games"
        aria-label="Search games" spellcheck="false" autocomplete="off" />
      ${button('Clear', 'clear-search', { kind: 'small', off: !query.trim() })}
    </div>`;
}

function gamesScreen() {
  const { host, games, pins, recent } = view.data;
  if (!host) {
    return firstRun();
  }
  const open = pageGame();
  if (open) {
    return gamePage(open);
  }
  if (!games.length) {
    return `
      <div class="welcome">
        ${sky(view.answers[host.id] === false ? 'down' : 'rising')}
        <div class="welcometext">
          <h1>Pair with ${escapeHtml(host.name)}</h1>
          <p>Pairing is done once. This Deck shows a PIN, you type it on the PC, and the games it offers appear here.</p>
          ${hostLine('', true)}
          <div class="actions">
            ${button('Pair', 'pair', { kind: 'primary big', first: true })}
            ${button(view.busy === 'refresh' ? 'Asking the PC…' : 'Already paired', 'refresh', { off: view.busy === 'refresh' })}
          </div>
        </div>
      </div>`;
  }
  // Every game once: on the shelf that says most about it.
  const pinned = pins || [];
  const played = (recent || []).filter((name) => !pinned.includes(name));
  const query = (view.search || '').trim().toLowerCase();
  const matches = (name) => !query || name.toLowerCase().includes(query);
  const rest = games.filter((name) => !pinned.includes(name) && !played.includes(name))
    .sort((a, b) => a.localeCompare(b));
  const restShown = rest.filter(matches);
  const anything = !query || games.some(matches);
  const restTitle = pinned.length || played.length ? 'More games' : 'Games';
  return `
    <div class="library">
      <div class="scroller shelves">
        ${view.data.reconnect ? reconnectLine() : listLine()}
        ${searchRow()}
        ${shelf('Pinned', pinned)}${shelf('Recently played', played)}${shelf(restTitle, restShown)}
        ${anything ? '' : `<p class="quiet searchempty">No game matches "${escapeHtml(view.search.trim())}".</p>`}
      </div>
    </div>`;
}

// ---- PCs -------------------------------------------------------------------------

// The PCs a search found that are not saved yet, or that are saved under an
// address they no longer have.
function foundList() {
  const found = (view.found || []).filter((entry) => !entry.saved || entry.moved);
  const rows = found.map((entry, index) => `
    <div class="row" data-key="${escapeHtml(entry.uid)}">
      ${sunMark(true)}
      <div class="rowtext">
        <div class="rowtitle">${escapeHtml(entry.name)}</div>
        <div class="rowhint">${escapeHtml(entry.address)}${entry.moved ? ', saved with another address' : ''}</div>
      </div>
      ${button(entry.moved ? 'Use this address' : 'Add', 'add-found', { kind: 'primary', data: { uid: entry.uid }, first: index === 0 })}
    </div>`).join('');
  let hint = '';
  if (!found.length && view.searching) {
    hint = 'Looking for PCs…';
  } else if (!found.length && view.found) {
    hint = view.found.length
      ? 'Every PC on this network is already added.'
      : 'No PC found. Check that it is on, that Solstice is hosting on it, and that both are on the same network.';
  }
  return `${rows}${hint ? `<p class="quiet">${hint}</p>` : ''}`;
}

function searchButton(kind = '') {
  return button(view.searching ? 'Searching…' : 'Search again', 'search-hosts', { kind, off: view.searching });
}

// The sun's place in the sky is the state of things: below the horizon, on
// its way up, up, and high while a game is running.
function sky(state) {
  return `<div class="sky ${state}" aria-hidden="true"><span class="sun"></span><span class="land"></span></div>`;
}

function firstRun() {
  const any = (view.found || []).length > 0;
  return `
    <div class="welcome">
      ${sky(any ? 'up' : view.searching ? 'rising' : 'down')}
      <div class="welcometext">
        <h1>${any ? 'Found on your network' : view.searching ? 'Looking for your PC' : 'Add your PC'}</h1>
        <p>${any
          ? 'Add the PC your games are on.'
          : 'Your PC runs the games, this Deck plays them. Install Solstice on the PC, keep it open, and it shows up here.'}</p>
        ${foundList()}
        <div class="actions">
          ${searchButton()}
          ${button('Add by address', 'add-host')}
        </div>
      </div>
    </div>`;
}

function pcsScreen() {
  const { hosts, host } = view.data;
  if (!host) {
    return firstRun();
  }
  const cards = hosts.map((entry) => {
    const current = entry.id === host.id;
    const online = view.answers[entry.id];
    const data = { id: entry.id };
    return `
      <article class="pc ${current ? 'on' : ''}" data-key="${entry.id}">
        ${sunMark(online)}
        <div class="rowtext">
          <h3>${escapeHtml(entry.name)}</h3>
          <div class="rowhint">${escapeHtml(entry.address)} · ${online === undefined ? 'checking' : online ? 'ready' : 'does not answer'}${
            entry.mac ? '' : ' · cannot be woken without a MAC address'}</div>
          <div class="actions">
            ${current
              ? button('Pair', 'pair', { first: true })
              : button('Switch to this PC', 'select-host', { kind: 'primary', data })}
            ${current && entry.mac && online === false
              ? button(view.busy === 'wake' ? 'Waking…' : 'Wake it', 'wake', { off: view.busy === 'wake' }) : ''}
            ${button('Edit', 'edit-host', { data })}
            ${button('Remove', 'ask-remove-host', { data })}
          </div>
        </div>
        ${current ? '<span class="tag">Current</span>' : ''}
      </article>`;
  }).join('');
  return `
    <div class="scroller page twocolumns">
      <section>
        <div class="titleline"><h2>Your PCs</h2></div>
        ${cards}
      </section>
      <section>
        <div class="titleline"><h2>On your network</h2>${searchButton('small')}</div>
        ${foundList()}
        <div class="actions">${button('Add by address', 'add-host')}</div>
      </section>
    </div>`;
}

// ---- settings ----------------------------------------------------------------------

const SYSTEM_KEYS = [['fullscreen', 'In fullscreen'], ['always', 'Always'], ['never', 'Never']];
const RESOLUTIONS = [['1280x800', '1280 × 800', 'The Deck\'s own screen'], ['1920x1080', '1920 × 1080'], ['1920x1200', '1920 × 1200'],
  ['2560x1440', '2560 × 1440'], ['3840x2160', '3840 × 2160', '4K']];
const RATES = [30, 40, 60, 90, 120].map((fps) => [fps, `${fps} FPS`]);
const BITRATES = [10, 15, 20, 30, 50, 80, 120, 150].map((mbps) => [mbps * 1000, `${mbps} Mbps`]);
const CODECS = [['auto', 'Automatic'], ['H.264', 'H.264'], ['HEVC', 'HEVC'], ['AV1', 'AV1']];

function labelOf(options, value) {
  return (options.find(([key]) => String(key) === String(value)) || [])[1] || String(value);
}

function qualityPane() {
  const { presetMode, presets } = view.data;
  const modes = [
    ['auto', 'Automatic', 'The engine picks the settings.'],
    ['handheld', 'Handheld', 'For the Deck\'s own screen.'],
    ['docked', 'Docked', 'For a TV or monitor.'],
    ['custom', 'Custom', 'Your own settings.'],
  ];
  const fields = (mode) => {
    const preset = presets[mode];
    const data = { mode };
    return `
      <section>
        <h3>${presetName(mode)}</h3>
        ${row('Resolution', '', pick(labelOf(RESOLUTIONS, preset.resolution), 'resolution', data))}
        ${row('Frame rate', '', pick(labelOf(RATES, preset.fps), 'fps', data))}
        ${row('Bitrate', '', pick(labelOf(BITRATES, preset.bitrate), 'bitrate', data))}
        ${row('Video codec', '', pick(labelOf(CODECS, preset.videoCodec), 'videoCodec', data))}
        ${row('HDR', '', toggle(preset.hdr, 'preset-hdr', `HDR when ${mode}`, data))}
      </section>`;
  };
  return `
    <h2>Stream quality</h2>
    <div class="modes" role="group" aria-label="Quality used for every game">
      ${modes.map(([mode, title, hint]) => `
        <button class="mode ${presetMode === mode ? 'on' : ''}" data-action="use-preset" data-mode="${mode}" aria-pressed="${presetMode === mode}">
          <b>${title}</b><span>${hint}</span>
        </button>`).join('')}
    </div>
    <p class="quiet">Docking or undocking the Deck during a stream switches between Handheld and Docked. A game can have its own choice, set from its page.</p>
    <div class="qualitygrid">${fields('handheld')}${fields('docked')}${fields('custom')}</div>`;
}

function controlsPane() {
  const { host } = view.data;
  if (!host) {
    return '<h2>Controls</h2><p class="quiet">These are kept for each PC. Add one first.</p>';
  }
  const input = host.input || {};
  return `
    <h2>Controls</h2>
    <p class="quiet">How this Deck's controls reach ${escapeHtml(host.name)}. Used from the next stream on.</p>
    ${row('Swap A and B, X and Y', 'For games that show the buttons the other way round.', toggle(input.swapButtons, 'input-toggle', 'Swap A and B, X and Y', { input: 'swapButtons' }))}
    ${row('Send system keys', 'Alt + Tab and the like go to the PC.', pick(labelOf(SYSTEM_KEYS, input.captureSystemKeys || 'fullscreen'), 'captureSystemKeys'))}
    ${row('Absolute mouse', 'Better for desktops, worse for shooters.', toggle(input.absoluteMouse, 'input-toggle', 'Absolute mouse', { input: 'absoluteMouse' }))}
    ${row('Test connection', `Check whether ${host.name} answers and how long a handshake takes.`, button(view.busy === 'test-connection' ? 'Testing…' : 'Test connection', 'test-connection', { off: view.busy === 'test-connection' }))}
    <p class="quiet">Which controller games see is set on the PC, in Solstice's settings there. Each game can also keep its own choices of these, set from its page.</p>`;
}

function streamPane() {
  const { engine, statsOnStart, overlayShortcut, overlayShortcutReady, statsShortcut, statsShortcutReady } = view.data;
  const held = (text) => `<kbd>${text}</kbd>`;
  const key = (ready, shortcut) => `<kbd>${escapeHtml(shortcut || '')}</kbd>${ready ? '' : '<span class="quiet">Not accepted by this system</span>'}`;
  return `
    <h2>While streaming</h2>
    ${row('End the stream', 'The game stays open on the PC, to resume or quit from here.', held('Start + Select + L1 + R1'))}
    ${row('Detailed stats', 'Frame rate, delays and lost frames, drawn by the engine.', held('Select + L1 + R1 + X'))}
    ${row('Use the stick as a mouse', 'Hold the button for a second, and again to go back.', held('Start'))}
    ${row('Show stats on every stream', 'Both the engine\'s and Solstice\'s own.', toggle(statsOnStart, 'stats-on-start', 'Show stats on every stream'))}
    ${row('Confirm before quitting', 'Ask before ending a stream or quitting the game on the PC, since the game may not have saved.', toggle(view.data.confirmQuit !== false, 'confirm-quit', 'Confirm before ending or quitting'))}
    <h2>With a keyboard</h2>
    ${row('Stream menu', 'End the stream, quit the game or change the quality.', key(overlayShortcutReady, overlayShortcut))}
    ${row('Stats card', 'Bitrate and delay, measured on this Deck.', key(statsShortcutReady, statsShortcut))}
    <h2>Streaming engine</h2>
    ${engine.available
      ? row(engine.label, 'Solstice runs it for you.')
      : row('Not installed', 'This build has no bundled Moonlight; it can fetch the official build.',
        button(view.busy === 'engine' ? 'Downloading…' : 'Download', 'download-engine', { kind: 'primary', off: view.busy === 'engine' }))}`;
}

function rolePane() {
  return `
    <h2>This PC</h2>
    ${row('Let a Deck stream from this PC', 'Solstice becomes the host: this library makes way for the host\'s screens.', button('Host from this PC', 'role'))}`;
}

function backupPane() {
  return `
    <h2>Backup</h2>
    <p class="quiet">Save your PCs, quality presets, each game's preset, input choices and launch command, pins and recent games to a JSON file, and load it on another Deck.</p>
    ${row('Save backup', 'Write everything Solstice remembers to a file.', button(view.busy === 'backup-save' ? 'Saving…' : 'Save backup', 'backup-save', { kind: 'primary', off: view.busy === 'backup-save' }))}
    ${row('Load backup', 'Replace these settings with a backup file. Only a valid Solstice backup is accepted.', button(view.busy === 'backup-load' ? 'Loading…' : 'Load backup', 'backup-load', { off: view.busy === 'backup-load' }))}`;
}

function settingsScreen() {
  return panes([
    { id: 'quality', label: 'Stream quality', content: qualityPane },
    { id: 'controls', label: 'Controls', content: controlsPane },
    { id: 'stream', label: 'While streaming', content: streamPane },
    { id: 'backup', label: 'Backup', content: backupPane },
    { id: 'updates', label: 'Updates', content: updatesPane },
    { id: 'diagnostics', label: 'Diagnostics', content: diagnosticsPane },
    ...(view.data.hostStatus ? [{ id: 'role', label: 'This PC', content: rolePane }] : []),
  ]);
}

const DECK_SCREENS = [
  { id: 'games', label: 'Games', content: gamesScreen },
  { id: 'pcs', label: 'PCs', content: pcsScreen },
  { id: 'settings', label: 'Settings', content: settingsScreen },
];
