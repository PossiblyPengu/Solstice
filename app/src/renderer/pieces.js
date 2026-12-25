'use strict';

// The parts both sides share: pictures, rows, switches, the sheet that opens
// over a screen, and the settings that are the same on the Deck and the PC.

const view = {
  data: null,
  // Deck: games, pcs, settings. PC: overview, games, devices, settings.
  screen: null,
  pane: null,
  // On the Deck: the game the list is at, the one whose page is open, and how
  // far down the list was when it opened.
  selected: null,
  page: null,
  listAt: 0,
  // Whether each saved PC answered, by id. A PC that is not here has not been
  // asked yet.
  answers: {},
  // The name of what is running, so its own button can say so.
  busy: null,
  toast: null,
  // What is open over the screen: { kind, ... }.
  sheet: null,
  openGame: null, // the game open on the current PC
  // The PCs the last search of the local network found; null before one.
  found: null,
  searching: false,
  // On the PC: the requests waiting for a PIN, with what was typed for each.
  pending: [],
  pins: {},
  // On the PC: { loading, found, failed, stopped, folders, picked } once a scan
  // was asked for.
  scan: null,
  diagnostics: null,
  // A controller was the last thing used.
  pad: false,
  // Pictures that turned out not to load.
  broken: new Set(),
  // What is typed in the library's search field.
  search: '',
  // Whether the PC list under the top bar's PC chip is open.
  pcMenu: false,
};

const ICONS = {
  pin: '<path d="M9 4h6M10 4v5l-3 3h10l-3-3V4M12 12v8"/>',
  check: '<path d="M5 12.5l4.5 4.5L19 7.5"/>',
  close: '<path d="M6 6l12 12M18 6L6 18"/>',
  next: '<path d="M9 5l7 7-7 7"/>',
  back: '<path d="M15 5l-7 7 7 7"/>',
};

function icon(name) {
  return `<svg class="icon" viewBox="0 0 24 24" aria-hidden="true">${ICONS[name]}</svg>`;
}

// The app's mark says whether a machine is up: a full sun, a sun half risen
// while that is being checked, and a ring once it has set.
function sunMark(state) {
  return `<span class="sunmark ${state === true ? 'up' : state === false ? 'down' : 'rising'}"></span>`;
}

function button(label, action, { kind = '', off = false, first = false, data = {}, title = '' } = {}) {
  const extra = Object.entries(data).map(([key, value]) => ` data-${key}="${escapeHtml(value)}"`).join('');
  return `<button class="${kind}" data-action="${action}"${extra}${first ? ' data-first' : ''}${
    title ? ` title="${escapeHtml(title)}"` : ''}${off ? ' disabled' : ''}>${escapeHtml(label)}</button>`;
}

// ---- pictures ------------------------------------------------------------------

// A game without a picture gets one of six skies, always the same one.
function tone(name) {
  let sum = 0;
  for (const char of String(name)) {
    sum = (sum * 31 + char.codePointAt(0)) % 9973;
  }
  return sum % 6;
}

function cover(name, art) {
  const shown = art && !view.broken.has(art);
  return `<span class="cover tone${tone(name)}">${shown
    ? `<img src="${escapeHtml(art)}" alt="" loading="lazy" decoding="async" draggable="false" />`
    : `<span class="covername">${escapeHtml(name)}</span>`}</span>`;
}

// ---- rows ------------------------------------------------------------------------

function row(title, hint, control = '') {
  return `
    <div class="row">
      <div class="rowtext">
        <div class="rowtitle">${escapeHtml(title)}</div>
        ${hint ? `<div class="rowhint">${escapeHtml(hint)}</div>` : ''}
      </div>
      ${control}
    </div>`;
}

function toggle(on, action, label, data = {}) {
  const extra = Object.entries(data).map(([key, value]) => ` data-${key}="${escapeHtml(value)}"`).join('');
  return `<button class="switch" role="switch" aria-checked="${on ? 'true' : 'false'}" aria-label="${
    escapeHtml(label)}" data-action="${action}"${extra}><span class="knob"></span></button>`;
}

function pick(label, field, data = {}) {
  const extra = Object.entries(data).map(([key, value]) => ` data-${key}="${escapeHtml(value)}"`).join('');
  return `<button class="pick" data-action="choose" data-field="${field}"${extra}>${escapeHtml(label)}${icon('next')}</button>`;
}

// ---- the sheet -------------------------------------------------------------------

function sheetFrame(title, content, actions, kind = '') {
  return `
    <div class="scrim" data-action="close-sheet">
      <div class="sheet ${kind}" role="dialog" aria-modal="true" aria-label="${escapeHtml(title)}">
        <h2>${escapeHtml(title)}</h2>
        <div class="sheetbody">${content}</div>
        ${actions ? `<div class="actions end">${actions}</div>` : ''}
      </div>
    </div>`;
}

function field(label, name, value, placeholder, first = false) {
  return `
    <label class="field">
      <span>${escapeHtml(label)}</span>
      <input data-field="${name}" value="${escapeHtml(value || '')}" placeholder="${escapeHtml(placeholder)}"${
        first ? ' data-first' : ''} spellcheck="false" autocomplete="off" />
    </label>`;
}

function sheet() {
  const open = view.sheet;
  if (!open) {
    return '';
  }
  if (open.kind === 'pc') {
    return sheetFrame(open.id ? 'Edit PC' : 'Add a PC by address', `
      ${field('Address', 'address', open.address, '192.168.1.20', !open.id)}
      ${field('Name', 'name', open.name, 'Living room PC', Boolean(open.id))}
      ${field('MAC address', 'mac', open.mac, '3C:7C:3F:1A:2B:9D')}
      <p class="quiet">The MAC address is only needed to wake a sleeping PC from here. A PC found on your network comes with it.${
        view.pad ? ' Press Steam + X for the keyboard.' : ''}</p>`,
    `${button('Cancel', 'close-sheet')}${button('Save', 'save-host', { kind: 'primary', off: view.busy === 'save-host' })}`);
  }
  if (open.kind === 'pair') {
    if (open.state === 'failed') {
      return sheetFrame('Pairing did not finish', `<p>${escapeHtml(open.message || 'The PC did not accept the PIN.')}</p>`,
        `${button('Close', 'close-sheet')}${button('Try again', 'pair', { kind: 'primary', first: true })}`);
    }
    return sheetFrame(`Pair with ${open.name}`, `
      <p>On the PC, open Solstice and type this PIN into the request that appears.</p>
      <div class="pin">${escapeHtml(open.pin || '····')}</div>
      <p class="quiet">Waiting for the PC. The PIN works for a few minutes.</p>`,
    button('Cancel', 'cancel-pairing', { first: true }));
  }
  if (open.kind === 'wake') {
    const { host } = view.data;
    return sheetFrame(`${host.name} does not answer`, `
      <p>If it is asleep, Solstice can wake it and start ${escapeHtml(open.app)} as soon as it answers. A PC that was shut down can take a minute.</p>`,
    `${button('Cancel', 'close-sheet')}${button(view.busy === 'wake' ? 'Waking…' : 'Wake and stream', 'wake-stream',
      { kind: 'primary', first: true, off: view.busy === 'wake' })}`);
  }
  if (open.kind === 'cover') {
    return coverSheet(open);
  }
  if (open.kind === 'confirm') {
    return sheetFrame(open.title, `<p>${escapeHtml(open.text)}</p>`,
      `${button('Cancel', 'close-sheet', { first: true })}${button(open.label, open.action, { kind: 'danger', data: open.data })}`);
  }
  if (open.kind === 'game-input') {
    const { app } = open;
    const host = view.data.host;
    const own = view.data.gameInputs?.[app];
    const input = own || host?.input || {};
    return sheetFrame(`Controls for ${app}`, `
      <p class="quiet">How the Deck's controls are sent when ${escapeHtml(app)} starts on ${escapeHtml(host?.name || 'your PC')}. Saved for this game and PC; without its own choices it keeps using ${escapeHtml(host?.name || 'the PC')}'s Controls.</p>
      ${row('Controller type', 'What the PC sees as the controller.', button(labelOf(GAMEPADS, input.gamepad || 'auto'), 'cycle-game-input', { data: { app, field: 'gamepad' } }))}
      ${row('Swap A and B, X and Y', 'For games that show the buttons the other way round.', toggle(input.swapButtons === true, 'toggle-game-input', 'Swap A and B, X and Y', { app, field: 'swapButtons' }))}
      ${row('Send system keys', 'Alt + Tab and the like go to the PC.', button(labelOf(SYSTEM_KEYS, input.captureSystemKeys || 'fullscreen'), 'cycle-game-input', { data: { app, field: 'captureSystemKeys' } }))}
      ${row('Absolute mouse', 'Better for desktops, worse for shooters.', toggle(input.absoluteMouse === true, 'toggle-game-input', 'Absolute mouse', { app, field: 'absoluteMouse' }))}`,
    `${own ? button('Use this PC\'s controls', 'reset-game-input', { data: { app } }) : ''}
     <span class="spacer"></span>${button('Done', 'close-sheet')}`);
  }
  if (open.kind === 'game-command') {
    const own = view.data.gameCommands?.[open.app];
    return sheetFrame(`Launch command for ${open.app}`, `
      <p class="quiet">What Solstice sends to the streaming engine when starting ${escapeHtml(open.app)}. Use the name your PC's app list has for this game, or leave it empty to stream under ${escapeHtml(open.app)}.</p>
      ${field('Launch command', 'command', open.value, open.app, true)}`,
    `${own ? button('Use the game\'s name', 'reset-game-command', { data: { app: open.app } }) : ''}
     <span class="spacer"></span>${button('Cancel', 'close-sheet')}${button('Save', 'save-game-command', { kind: 'primary' })}`);
  }
  // A choice: one list, the current one marked, and a field where a value of
  // one's own makes sense.
  const known = open.options.some(([value]) => String(value) === String(open.current));
  const options = known ? open.options : [[open.current, `${open.current}`], ...open.options];
  return sheetFrame(open.title, `
    <div class="choices">
      ${options.map(([value, label, hint]) => {
        const chosen = String(value) === String(open.current);
        return `
        <button class="choice ${chosen ? 'on' : ''}" data-action="pick" data-value="${escapeHtml(value)}"${chosen ? ' data-first' : ''}>
          <span>${escapeHtml(label)}${hint ? `<small>${escapeHtml(hint)}</small>` : ''}</span>${chosen ? icon('check') : ''}
        </button>`;
      }).join('')}
    </div>
    ${open.custom ? `
      <div class="own">
        ${field('Another value', 'own', open.own, open.custom)}
        ${button('Use it', 'pick-own')}
      </div>` : ''}`,
  button('Close', 'close-sheet'));
}

// ---- settings both sides have ------------------------------------------------------

function updatesPane() {
  const info = view.data.update || {};
  const status = info.status || 'idle';
  const line = {
    idle: 'Solstice looks for a new version each time it opens.',
    checking: 'Looking for a new version…',
    available: `Version ${info.version} is ready to download.`,
    downloading: `Downloading version ${info.version}…`,
    downloaded: `Version ${info.version} is downloaded. It installs when Solstice restarts.`,
    uptodate: 'This is the newest version.',
    error: info.message || 'Could not look for a new version.',
    unsupported: info.message || 'Only the installed app can update itself.',
  }[status];
  const control = {
    available: button('Download', 'update-download', { kind: 'primary' }),
    downloading: `<progress max="100" value="${Number(info.percent) || 0}"></progress>`,
    downloaded: button('Restart now', 'update-install', { kind: 'primary' }),
    checking: button('Checking…', 'update-check', { off: true }),
    unsupported: '',
  }[status] ?? button('Check now', 'update-check');
  return `
    <h2>Updates</h2>
    ${row(info.current ? `Solstice ${info.current}` : 'Solstice', line, control)}`;
}

function clockTime(at) {
  const date = new Date(typeof at === 'number' ? at : Date.now());
  const pad = (value) => String(value).padStart(2, '0');
  return `${pad(date.getHours())}:${pad(date.getMinutes())}:${pad(date.getSeconds())}`;
}

// The Diagnostics pane as plain text, for sharing when something is wrong.
function diagnosticsReport() {
  const { engine = {}, host, errors = [] } = view.diagnostics;
  return [
    'Solstice diagnostics',
    '',
    `Solstice: ${view.data.update?.current || 'unknown version'}`,
    `Engine: ${engine.label || 'Not installed'}`,
    `Path: ${engine.path || 'none'}`,
    `Version: ${engine.version || 'not reported'}`,
    '',
    host ? `PC: ${host.name} (${host.address}), ${host.online ? 'answering' : 'not answering'}` : 'PC: none saved',
    '',
    'Recent errors:',
    ...(errors.length
      ? [...errors].reverse().map((entry) => `${clockTime(entry.at)} ${entry.source}: ${entry.text}`)
      : ['None since the app started.']),
  ].join('\n');
}

function diagnosticsPane() {
  const info = view.diagnostics;
  if (!info) {
    return '<h2>Diagnostics</h2><p class="quiet">Looking…</p>';
  }
  const { engine = {}, host, errors = [] } = info;
  const isDeck = view.data.role !== 'host';
  return `
    <div class="titleline">
      <h2>Diagnostics</h2>
      ${button('Copy report', 'copy-diagnostics')}
    </div>
    ${isDeck ? `
      ${row(engine.label || 'No streaming engine', [engine.version, engine.path].filter(Boolean).join(' · ') || 'Nothing installed to stream with.')}
      ${host ? row(host.name, `${host.address} · ${host.online ? 'answers' : 'does not answer'}`, sunMark(host.online)) : ''}` : ''}
    <h3>Errors since Solstice opened</h3>
    ${errors.length
      ? `<div class="log">${[...errors].reverse().map((entry) => `
          <div><time>${clockTime(entry.at)}</time><b>${escapeHtml(entry.source)}</b><span>${escapeHtml(entry.text)}</span></div>`).join('')}</div>`
      : '<p class="quiet">None.</p>'}`;
}

// A list of panes on the left, the chosen one on the right.
function panes(list) {
  const current = list.find(({ id }) => id === view.pane) || list[0];
  return `
    <div class="panes">
      <nav class="panelist" aria-label="Settings">
        ${list.map(({ id, label }) => `
          <button class="pane ${id === current.id ? 'on' : ''}" data-action="pane" data-pane="${id}"${
            id === current.id ? ' data-first aria-current="page"' : ''}>${escapeHtml(label)}</button>`).join('')}
      </nav>
      <section class="panebody" data-key="${current.id}">${current.content()}</section>
    </div>`;
}
