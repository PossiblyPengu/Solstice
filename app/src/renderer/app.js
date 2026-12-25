'use strict';

// The Deck app's screen: a library of the games the PC offers, a stream bar
// that starts a session with the chosen preset, and settings for the PC,
// the presets and the engine. Plain DOM, no build step, so the app that ships
// is exactly the files in this folder.

const view = {
  data: null,
  screen: 'library',
  selected: null,
  message: null,
  busy: false,
  online: null,
  editing: null,
  // The pairing the Deck is waiting on: the PIN it chose, and where it is going.
  pairing: null,
  // Set when a stream was asked for while the PC was not answering: the offer
  // to wake it first.
  wakeOffer: null,
  // On the PC: the requests waiting for a PIN, and the one being approved.
  pending: [],
  approving: null,
  // The Diagnostics screen's snapshot: the engine, the PC and the last
  // errors the app kept.
  diagnostics: null,
  // The game whose own controller and input choices are being edited: the
  // game's name and the values chosen for it.
  gameInput: null,
};

const root = document.getElementById('app');

function escapeHtml(value) {
  return String(value).replace(/[&<>"']/g, (char) => ({
    '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;',
  })[char]);
}

// A game's own stream quality choice, when it has one: null follows the
// global preset and the dock, like the games that never chose.
function ownGamePreset(appName) {
  const own = view.data.gamePresets?.[appName];
  return own === 'handheld' || own === 'docked' ? own : null;
}

// The preset a game will stream with: its own choice when it has one,
// otherwise the global preset mode.
function gamePresetMode(appName) {
  return ownGamePreset(appName) || view.data.presetMode;
}

function presetLabel(appName) {
  const { presets } = view.data;
  const mode = appName ? gamePresetMode(appName) : view.data.presetMode;
  if (mode === 'auto') {
    return 'Automatic';
  }
  const preset = presets[mode];
  return `${mode === 'handheld' ? 'Handheld' : 'Docked'} ${preset.resolution}`;
}

function isPinned(appName) {
  return Array.isArray(view.data.pins) && view.data.pins.includes(appName);
}

// A game's own controller and input choices, when it has them: null means the
// game follows the PC's Input settings.
function ownGameInput(appName) {
  const own = view.data.gameInputs?.[appName];
  return own && typeof own === 'object' ? own : null;
}

function sessionActive() {
  return Boolean(view.data.session);
}

function topBar() {
  const host = view.data.host;
  const dot = view.online === null ? '' : view.online ? 'online' : 'offline';
  const hostChip = host
    ? `<button class="chip" data-action="probe" title="Check whether your PC answers">
         <span class="dot ${dot}"></span>${escapeHtml(host.name)}
       </button>`
    : '';
  const hostStatus = view.data.hostStatus;
  const roleChip = hostStatus
    ? `<button class="chip" data-action="role" title="Switch this app between host and client">
         <span class="dot ${hostStatus.running ? 'online' : 'offline'}"></span>${view.data.role === 'host' ? 'Host' : 'Client'}
       </button>`
    : '';
  const nav = view.data.role === 'host'
    ? (view.screen === 'host'
      ? '<button data-action="library">Games</button>'
      : '<button data-action="host">Host</button>')
    : (view.screen === 'library'
      ? '<button data-action="settings">Settings</button>'
      : '<button data-action="library">Games</button>');
  return `
    <header class="top">
      <div class="brand"><span class="mark"></span>Solstice</div>
      ${roleChip}
      ${view.data.role === 'host' ? '' : hostChip}
      <span class="spacer"></span>
      ${nav}
      <button data-action="quit">Quit</button>
    </header>`;
}

// The state of the saved PC, as the library needs it: whether it answers, and
// the two things that can be done about it.
function pcState() {
  const host = view.data.host;
  if (!host) {
    return '';
  }
  const online = view.online === true;
  return `
    <div class="pcstate">
      <span class="dot ${view.online === null ? '' : online ? 'online' : 'offline'}"></span>
      <span class="pctext">${view.online === null
        ? 'Checking whether ' + escapeHtml(host.name) + ' answers…'
        : online
          ? host.name + ' answers.'
          : host.name + ' is not answering.'}</span>
      <span class="spacer"></span>
      <button data-action="probe" ${view.busy ? 'disabled' : ''}>Refresh</button>
      ${host.mac && !online
        ? `<button class="primary" data-action="wake" ${view.busy ? 'disabled' : ''}>${view.busy ? 'Waking…' : 'Wake PC'}</button>`
        : ''}
    </div>`;
}

function messageBar() {
  if (!view.message) {
    return '';
  }
  const kind = view.message.kind === 'error' ? 'error' : view.message.kind === 'ok' ? 'ok' : '';
  return `<p class="message ${kind}">${escapeHtml(view.message.text)}</p>`;
}

function library() {
  const { host, games, engine } = view.data;
  if (!host) {
    return `
      <div class="empty">
        <h2>Add your PC</h2>
        <p>Solstice streams the games your PC can run. Add the PC once: the app keeps its address, pairs through the streaming engine, and lists every game it offers here.</p>
        <div class="actions">
          <button class="primary" data-action="add-host">Add PC</button>
          ${engine.available ? '' : '<span class="hint">The streaming engine is not installed yet; the app will look for it once a PC is added.</span>'}
        </div>
      </div>`;
  }

  if (!games.length) {
    return `
      <div class="empty">
        <h2>${escapeHtml(host.name)} has no games yet</h2>
        <p>Pair with the PC once: Solstice shows a PIN, and the PC approves it. After that the games it offers appear here, and the list is kept between launches.</p>
        <div class="actions">
          <button class="primary" data-action="pair">Pair with ${escapeHtml(host.name)}</button>
          <button data-action="refresh" ${view.busy ? 'disabled' : ''}>${view.busy ? 'Finding apps…' : 'Find apps on PC'}</button>
          <button data-action="add-host">Add another PC</button>
        </div>
        ${pcState()}
      </div>`;
  }

  const tiles = games.map((name, index) => {
    const own = ownGamePreset(name);
    const presetName = presetModeName(own || 'auto');
    const presetTitle = own
      ? `Stream quality for ${name}: ${presetLabel(name)}. Click to change.`
      : `Stream quality for ${name}: Automatic, following the global preset (${presetLabel(name)}). Click to change.`;
    const ownInput = ownGameInput(name);
    const inputTitle = ownInput
      ? `Input for ${name}: uses this game's own choices. Click to change.`
      : `Input for ${name}: follows ${host.name}'s Input settings. Click to change.`;
    return `
    <div class="tilecell">
      <button class="tile ${name === view.selected ? 'active' : ''}" data-action="select" data-app="${escapeHtml(name)}" data-index="${index}">
        <div class="art">${escapeHtml(host.name)}</div>
        <div class="name">${escapeHtml(name)}${isPinned(name)
          ? '<svg class="pinmark" viewBox="0 0 24 24" role="img" aria-label="Pinned"><path d="M9 4h6M10 4v5l-3 3h10l-3-3V4M12 12v8"/></svg>'
          : ''}</div>
      </button>
      <button class="tilepreset ${own ? 'set' : ''}" data-action="game-preset" data-app="${escapeHtml(name)}"
        data-index="${index}" title="${escapeHtml(presetTitle)}">${presetName}</button>
      <button class="tileinput ${ownInput ? 'set' : ''}" data-action="edit-game-input" data-app="${escapeHtml(name)}"
        data-index="${index}" title="${escapeHtml(inputTitle)}">Input</button>
      <button class="tileadd" data-action="add-steam" data-app="${escapeHtml(name)}" ${view.busy ? 'disabled' : ''}>Add to Steam</button>
    </div>`;
  }).join('');

  // Pinned games sit in their own row above Recently played; the grid itself
  // already puts them before the rest.
  const pinned = Array.isArray(view.data.pins) ? view.data.pins : [];
  const pinnedRow = pinned.length
    ? `<div class="section-title">Pinned</div>
       <div class="recentrow">
         ${pinned.map((name) => `
           <button class="recentgame ${name === view.selected ? 'active' : ''}" data-action="select"
             data-app="${escapeHtml(name)}" data-index="${games.indexOf(name)}">${escapeHtml(name)}</button>`).join('')}
       </div>`
    : '';

  // The app's own record of what was last streamed from it: the recent row
  // is shown above the grid, while the grid itself is ordered newest first.
  const recent = Array.isArray(view.data.recent) ? view.data.recent : [];
  const recentRow = recent.length
    ? `<div class="section-title">Recently played</div>
       <div class="recentrow">
         ${recent.map((name) => `
           <button class="recentgame ${name === view.selected ? 'active' : ''}" data-action="select"
             data-app="${escapeHtml(name)}" data-index="${games.indexOf(name)}">${escapeHtml(name)}</button>`).join('')}
       </div>`
    : '';

  return `
    ${pcState()}
    ${pinnedRow}
    ${recentRow}
    <div class="section-title">
      Games on ${escapeHtml(host.name)}
      <button data-action="refresh" ${view.busy ? 'disabled' : ''}>${view.busy ? 'Refreshing…' : 'Refresh'}</button>
    </div>
    <div class="grid">${tiles}</div>`;
}

function presetModeName(mode) {
  return mode === 'docked' ? 'Docked' : mode === 'handheld' ? 'Handheld' : 'Automatic';
}

function streamBar() {
  const { host, presetMode, presets } = view.data;
  if (!host) {
    return '';
  }
  if (sessionActive()) {
    const app = view.data.session.app;
    // The preset the running stream was started with: a game's own choice
    // when it has one, otherwise the global preset.
    const mode = view.data.session.presetMode || presetMode;
    const active = mode === 'auto' ? null : presets[mode];
    return `
      <footer class="streambar session">
        <span class="where">Streaming <b>${escapeHtml(app)}</b> from ${escapeHtml(host.name)} · ${escapeHtml(presetModeName(mode))}${
          active ? ` ${escapeHtml(active.resolution)}` : ''}${view.data.docked ? ' · docked' : ''}</span>
        <span class="spacer"></span>
        ${mode === 'auto' ? '' : `<button data-action="session-preset" data-mode="${
          mode === 'handheld' ? 'docked' : 'handheld'}" ${view.busy ? 'disabled' : ''}>Switch to ${
          mode === 'handheld' ? 'Docked' : 'Handheld'}</button>`}
        <button data-action="quit-game" ${view.busy ? 'disabled' : ''}>Quit game on PC</button>
        <button class="danger" data-action="stop">End stream</button>
      </footer>`;
  }
  const app = view.selected || host.app;
  return `
    <footer class="streambar">
      <span class="where">${app
        ? `<b>${escapeHtml(app)}</b> from ${escapeHtml(host.name)} · ${escapeHtml(presetLabel(app))}`
        : 'Pick a game to stream'}</span>
      <span class="spacer"></span>
      ${app ? `<button data-action="pin" data-app="${escapeHtml(app)}" ${view.busy ? 'disabled' : ''}>${isPinned(app) ? 'Unpin' : 'Pin'}</button>` : ''}
      <button class="primary" data-action="stream" ${app ? '' : 'disabled'}>Stream${app ? ` ${escapeHtml(app)}` : ''}</button>
    </footer>`;
}

function hostScreen() {
  const status = view.data.hostStatus;
  if (!status) {
    return `
      <div class="empty">
        <h2>Hosting runs on Windows</h2>
        <p>This is the Deck side of Solstice. On the PC that runs your games, install Solstice for Windows: it brings the host engine with it and keeps it running.</p>
        <div class="actions">
          <button class="primary" data-action="role">Switch to client</button>
        </div>
      </div>`;
  }

  if (!status.installed) {
    return `
      <div class="empty">
        <h2>Install the host</h2>
        <p>Solstice brings the host engine with it, so there is nothing to download separately. Installing copies the engine next to the app, opens the ports the Deck needs, and starts it.</p>
        <div class="actions">
          <button class="primary" data-action="host-install" ${view.busy ? 'disabled' : ''}>${view.busy ? 'Installing…' : 'Install host engine'}</button>
          ${status.enginePath ? `<span class="hint">Goes to ${escapeHtml(status.enginePath)}</span>` : ''}
        </div>
      </div>`;
  }

  const credentials = status.credentials;
  const account = credentials
    ? `<div class="hostrow">
         <div>
           <div class="name">Web UI account</div>
           <div class="addr">@${escapeHtml(credentials.username)} · ${escapeHtml(credentials.password)}</div>
         </div>
         <span class="spacer"></span>
         <button data-action="host-web-ui">Open Web UI</button>
       </div>
       <p class="hint">Use this account once to pair a Deck: Moonlight asks for a PIN, and the Web UI is where the PIN goes. Solstice created it so you never have to visit an empty login form.</p>`
    : `<div class="hostrow">
         <div>
           <div class="name">Web UI account</div>
           <div class="addr">Not set yet</div>
         </div>
         <span class="spacer"></span>
         <button data-action="host-credentials">Create account</button>
       </div>`;

  const clients = status.clients.length
    ? status.clients.map((client) => `
        <div class="hostrow">
          <div>
            <div class="name">${escapeHtml(client.name)}</div>
            <div class="addr">${client.uuid ? escapeHtml(client.uuid) : 'paired'}</div>
          </div>
          <span class="spacer"></span>
          ${client.uuid
            ? `<button class="danger" data-action="unpair-client" data-uuid="${escapeHtml(client.uuid)}"
                 data-name="${escapeHtml(client.name)}" ${view.busy ? 'disabled' : ''}>Unpair</button>`
            : ''}
        </div>`).join('')
    : '<p class="hint">No Deck paired yet. Pair one from Moonlight once; it shows up here and stays paired.</p>';

  const games = status.apps.length
    ? `<div class="grid">${status.apps.map((name) => `
        <div class="tile hosttile">
          <div class="art">Host</div>
          <div class="name">${escapeHtml(name)}</div>
        </div>`).join('')}</div>`
    : '<p class="hint">The host offers no games yet. Add them in the Web UI; they appear here and in the Deck\'s library.</p>';

  return `
    <div class="hoststate ${status.streaming ? 'busy' : status.running ? 'on' : 'off'}">
      <div class="big">${status.streaming ? 'Streaming now' : status.running ? 'Waiting for a Deck' : 'Host stopped'}</div>
      <div class="small">${status.running
        ? 'The host engine is running and the PC can be reached.'
        : 'Start the host so a Deck can find this PC.'}</div>
      <div class="actions">
        <button class="primary" data-action="${status.running ? 'host-stop' : 'host-start'}">
          ${status.running ? 'Stop host' : 'Start host'}
        </button>
        <button data-action="host-web-ui">Web UI</button>
        ${status.firewall ? '' : '<button data-action="host-firewall">Allow through firewall</button>'}
        ${status.updateAvailable ? '<button data-action="host-install">Update engine</button>' : ''}
      </div>
    </div>

    ${pairingSection(status)}

    <div class="section-title">Devices</div>
    ${clients}

    <div class="section-title">Account</div>
    ${account}

    <div class="section-title">Games on offer</div>
    ${games}

    <div class="section-title">This PC</div>
    <div class="hostrow">
      <div>
        <div class="name">Start with Windows</div>
        <div class="addr">${status.startAtLogin
          ? 'Solstice starts the host at login, so the Deck always finds it.'
          : 'Solstice starts only when you open it.'}</div>
      </div>
      <span class="spacer"></span>
      <button data-action="host-login" data-enabled="${status.startAtLogin ? 'false' : 'true'}">
        ${status.startAtLogin ? 'Turn off' : 'Turn on'}
      </button>
    </div>
    <p class="hint">${status.webUi
      ? `Web UI: ${escapeHtml(status.webUi.url)}${status.webUi.address ? ` · this PC is ${escapeHtml(status.webUi.address)}` : ''}`
      : `Engine: ${escapeHtml(status.enginePath || '')}`}${status.version ? ` · engine ${escapeHtml(status.version)}` : ''}</p>
    ${updatesSection()}`;
}

// Pairing on the PC: the Deck shows a PIN, the PC approves it here. A device
// the user trusts is remembered, so approving it again is not a question.
function pairingSection(status) {
  const requests = view.pending.length
    ? view.pending.map((request) => {
      const editing = view.approving && view.approving.id === request.id;
      const address = request.address || '';
      const trusted = address && status.trusted.some((entry) => entry.address === address);
      return `
        <div class="hostrow pairrow">
          <div>
            <div class="name">${escapeHtml(request.name)}</div>
            <div class="addr">${address ? `${escapeHtml(address)} · ` : ''}waiting for its PIN${trusted ? ' · trusted' : ''}</div>
          </div>
          <span class="spacer"></span>
          ${editing
            ? `<label class="trust"><input type="checkbox" data-field="pair-trust" ${view.approving.trust ? 'checked' : ''} /> Trust</label>
               <input class="pininput" data-field="pair-pin" inputmode="numeric" maxlength="4"
                 value="${escapeHtml(view.approving.pin || '')}" placeholder="PIN" />
               <button class="primary" data-action="pair-approve" data-id="${request.id}"
                 data-name="${escapeHtml(request.name)}" data-address="${escapeHtml(address)}">Approve</button>
               <button data-action="pair-edit" data-id="">Back</button>`
            : `<button class="primary" data-action="pair-edit" data-id="${request.id}">Enter PIN</button>`}
          <button class="danger" data-action="pair-deny" data-id="${request.id}">Deny</button>
        </div>`;
    }).join('')
    : '<p class="hint">Nothing waiting. When a Deck asks to pair, its request appears here with the PIN it shows.</p>';

  const trusted = status.trusted.length
    ? status.trusted.map((entry) => `
        <div class="hostrow">
          <div>
            <div class="name">${escapeHtml(entry.name)}</div>
            <div class="addr">${escapeHtml(entry.address)} · approved without asking</div>
          </div>
          <span class="spacer"></span>
          <button class="danger" data-action="untrust" data-address="${escapeHtml(entry.address)}">Forget</button>
        </div>`).join('')
    : '<p class="hint">No trusted devices yet. Approving a Deck offers to trust it, so its next pairing needs no PIN.</p>';

  return `
    <div class="section-title">
      Pairing requests
      <button data-action="host-refresh-pairing">${view.busy ? 'Checking…' : 'Check now'}</button>
    </div>
    ${requests}
    <div class="hint">The Deck shows a four-digit PIN while it waits. Type it here to approve that Deck.</div>
    <div class="section-title">Trusted devices</div>
    ${trusted}`;
}

function presetFields(mode) {
  const preset = view.data.presets[mode];
  return `
    <div class="field">
      <label>Resolution</label>
      <input data-field="resolution" data-mode="${mode}" value="${escapeHtml(preset.resolution)}" />
    </div>
    <div class="field">
      <label>FPS</label>
      <input data-field="fps" data-mode="${mode}" inputmode="numeric" value="${preset.fps}" />
    </div>
    <div class="field">
      <label>Bitrate (Kbps)</label>
      <input data-field="bitrate" data-mode="${mode}" inputmode="numeric" value="${preset.bitrate}" />
    </div>
    <div class="field">
      <label>Video codec</label>
      <select data-field="videoCodec" data-mode="${mode}">
        ${['auto', 'H.264', 'HEVC', 'AV1'].map((codec) =>
          `<option value="${codec}" ${preset.videoCodec === codec ? 'selected' : ''}>${codec}</option>`).join('')}
      </select>
    </div>
    <div class="field">
      <label>HDR</label>
      <select data-field="hdr" data-mode="${mode}">
        <option value="off" ${preset.hdr ? '' : 'selected'}>Off</option>
        <option value="on" ${preset.hdr ? 'selected' : ''}>On</option>
      </select>
    </div>`;
}

const GAMEPAD_OPTIONS = [
  ['auto', 'Automatic'], ['x360', 'Xbox 360'], ['ds4', 'DualShock 4'], ['ds5', 'DualSense'],
  ['switch', 'Switch Pro'], ['xone', 'Xbox One'], ['xseries', 'Xbox Series'], ['generic', 'Generic'],
];
const SYSTEM_KEY_OPTIONS = [['never', 'Never'], ['fullscreen', 'Fullscreen'], ['always', 'Always']];

// The four input choices, shared by the PC's Input section and a game's own
// input dialog. The attribute names the data property the change handler
// reads, so the two never overwrite each other.
function inputFields(input, attribute) {
  const option = (value, label, current) =>
    `<option value="${escapeHtml(value)}" ${current === value ? 'selected' : ''}>${escapeHtml(label)}</option>`;
  return `
      <div class="field">
        <label>Gamepad type</label>
        <select ${attribute}="gamepad">
          ${GAMEPAD_OPTIONS.map(([value, label]) => option(value, label, input.gamepad || 'auto')).join('')}
        </select>
      </div>
      <div class="field">
        <label>Swap A/B and X/Y</label>
        <select ${attribute}="swapButtons">
          ${option('off', 'Off', input.swapButtons ? 'on' : 'off')}
          ${option('on', 'On', input.swapButtons ? 'on' : 'off')}
        </select>
      </div>
      <div class="field">
        <label>Capture system keys</label>
        <select ${attribute}="captureSystemKeys">
          ${SYSTEM_KEY_OPTIONS.map(([value, label]) => option(value, label, input.captureSystemKeys || 'fullscreen')).join('')}
        </select>
      </div>
      <div class="field">
        <label>Absolute mouse</label>
        <select ${attribute}="absoluteMouse">
          ${option('off', 'Off', input.absoluteMouse ? 'on' : 'off')}
          ${option('on', 'On', input.absoluteMouse ? 'on' : 'off')}
        </select>
      </div>`;
}

function inputSection() {
  const host = view.data.host;
  if (!host) {
    return '';
  }
  const input = host.input || {};

  return `
    <div class="section-title">Input</div>
    <p class="hint">How this Deck's controls are sent to ${escapeHtml(host.name)}. Each PC keeps its own choice, passed with every stream, so a controller that behaves wrongly in a game can be fixed here. Each game can also keep its own choices, chosen from its tile, instead of these.</p>
    <div class="preset">
      ${inputFields(input, 'data-input')}
    </div>`;
}

function presetsSection() {
  const { presetMode, presets } = view.data;
  const card = (mode, title, blurb) => `
    <div class="preset ${presetMode === mode ? 'on' : ''}">
      <h3>${title}</h3>
      <p>${blurb}</p>
      ${presetFields(mode)}
      <button data-action="use-preset" data-mode="${mode}" ${presetMode === mode ? 'disabled' : ''}>
        ${presetMode === mode ? 'In use' : 'Use this preset'}
      </button>
    </div>`;

  return `
    <div class="section-title">Stream quality</div>
    <div class="presets">
      ${card('handheld', 'Handheld', '1280x800 at 60 FPS, sized for the Deck screen.')}
      ${card('docked', 'Docked', 'A higher resolution for a TV, with more room for the bitrate.')}
    </div>
    <div class="actions">
      <button data-action="use-preset" data-mode="auto" ${presetMode === 'auto' ? 'disabled' : ''}>
        ${presetMode === 'auto' ? 'Automatic in use' : 'Use automatic'}
      </button>
      <span class="hint">Automatic passes nothing to the engine, so its own saved stream settings apply (${presets.handheld.resolution} handheld, ${presets.docked.resolution} docked are kept for the other two).</span>
    </div>`;
}

function settings() {
  const { hosts, host, engine } = view.data;
  const rows = hosts.map((entry) => `
    <div class="hostrow">
      <div>
        <div class="name">${escapeHtml(entry.name)} ${entry.id === host?.id ? '· current' : ''}</div>
        <div class="addr">${escapeHtml(entry.address)}${entry.mac ? ` · wakes at ${escapeHtml(entry.mac)}` : ' · no MAC saved'}</div>
      </div>
      <span class="spacer"></span>
      ${entry.id === host?.id
        ? `<button data-action="pair">Pair</button>`
        : `<button data-action="select-host" data-id="${entry.id}">Use</button>`}
      <button data-action="edit-host" data-id="${entry.id}">Edit</button>
      <button class="danger" data-action="remove-host" data-id="${entry.id}">Remove</button>
    </div>`).join('');

  return `
    <div class="section-title">Your PCs</div>
    ${rows || '<p class="hint">No PC added yet.</p>'}
    <div class="actions roomy">
      <button class="primary" data-action="add-host">Add PC</button>
    </div>
    ${inputSection()}
    ${presetsSection()}
    <div class="section-title">Stats card</div>
    <div class="actions roomy">
      <button data-action="stats-on-start">${view.data.statsOnStart
        ? 'Stats card on every stream: On'
        : 'Stats card on every stream: Off'}</button>
    </div>
    <p class="hint">With this on, each stream starts with the engine's --performance-overlay flag and the stats card opens over it. The card can also be opened at any time from the session overlay (${escapeHtml(view.data.overlayShortcut || 'Ctrl+Shift+S')} opens the session overlay)${view.data.statsShortcut
      ? ` or with ${escapeHtml(view.data.statsShortcut)} while a stream runs${view.data.statsShortcutReady ? '' : ' (this system did not accept the stats hotkey; use the session overlay instead)'}`
      : ''}.</p>
    <div class="section-title">Streaming engine</div>
    <p class="hint">${engine.available
      ? `Using ${escapeHtml(engine.label)}. The app starts sessions itself; the engine's own window is only needed to pair a new PC.`
      : 'No streaming engine found. Download the official Moonlight build here, or install the bundled engine or the Moonlight Flatpak and reopen the app.'}</p>
    ${!engine.available
      ? `<div class="actions roomy">
           <button class="primary" data-action="download-engine" ${view.busy ? 'disabled' : ''}>${view.busy ? 'Downloading engine…' : 'Download engine'}</button>
         </div>`
      : ''}
    ${view.data.hostStatus
      ? `<div class="actions"><button data-action="role">This PC should host instead</button></div>`
      : ''}
    <div class="section-title">Diagnostics</div>
    <p class="hint">The engine in use, whether your PC answers and the last errors kept, in one place.</p>
    <div class="actions roomy">
      <button data-action="diagnostics">Open diagnostics</button>
    </div>
    ${updatesSection()}`;
}

// The app's own updates, the same on the Deck's Settings screen and on the
// PC's host screen: the installed version, what the last check found, and the
// one button that makes sense right now.
function updatesSection() {
  const info = view.data.update || {};
  const status = info.status || 'idle';
  const current = info.current ? `Version ${info.current} installed` : 'Solstice';
  let line = 'Check for a newer release.';
  if (status === 'checking') {
    line = 'Checking for updates…';
  } else if (status === 'available') {
    line = `Version ${info.version} is available.`;
  } else if (status === 'downloading') {
    line = `Downloading version ${info.version}… ${info.percent || 0}%`;
  } else if (status === 'downloaded') {
    line = `Version ${info.version} is downloaded. Restart to install it.`;
  } else if (status === 'uptodate') {
    line = 'Solstice is up to date.';
  } else if (status === 'error') {
    line = info.message || 'The update check could not finish.';
  } else if (status === 'unsupported') {
    line = info.message || 'Updates are only available in the installed app.';
  }
  const busy = view.busy || status === 'checking' || status === 'downloading';
  let buttons = '';
  if (status === 'available') {
    buttons = `<button class="primary" data-action="update-download" ${busy ? 'disabled' : ''}>Download update</button>`;
  } else if (status === 'downloaded') {
    buttons = '<button class="primary" data-action="update-install">Restart and update</button>';
  } else if (status !== 'downloading') {
    buttons = `<button data-action="update-check" ${busy || status === 'unsupported' ? 'disabled' : ''}>${status === 'checking' ? 'Checking…' : 'Check for updates'}</button>`;
  }
  const kind = status === 'error' ? 'error' : status === 'uptodate' ? 'ok' : '';
  return `
    <div class="section-title">App updates</div>
    <p class="hint">${escapeHtml(current)} · every push to main publishes a release, and the app updates from the newest one.</p>
    <p class="updatestate ${kind}">${escapeHtml(line)}</p>
    <div class="actions roomy">${buttons}</div>`;
}

function clockTime(at) {
  const date = new Date(typeof at === 'number' ? at : Date.now());
  const pad = (value) => String(value).padStart(2, '0');
  return `${pad(date.getHours())}:${pad(date.getMinutes())}:${pad(date.getSeconds())}`;
}

// The whole Diagnostics screen as plain text: exactly what the screen shows,
// for sharing when a stream will not start or looks wrong.
function diagnosticsReport() {
  const diag = view.diagnostics;
  if (!diag) {
    return null;
  }
  const engine = diag.engine || {};
  const lines = [
    'Solstice diagnostics',
    '',
    `Engine: ${engine.label || 'Not installed'}`,
    `Path: ${engine.path || 'none'}`,
    `Version: ${engine.version || 'not reported'}`,
    '',
  ];
  if (diag.host) {
    lines.push(`PC: ${diag.host.name} (${diag.host.address}) — ${diag.host.online ? 'answering' : 'not answering'}`);
  } else {
    lines.push('PC: none saved');
  }
  lines.push('', 'Recent errors:');
  const errors = Array.isArray(diag.errors) ? diag.errors : [];
  if (!errors.length) {
    lines.push('None since the app started.');
  } else {
    for (const entry of [...errors].reverse()) {
      lines.push(`${clockTime(entry.at)} ${entry.source}: ${entry.text}`);
    }
  }
  return lines.join('\n');
}

// The Diagnostics screen: the engine in use, the saved PC and whether it
// answers, and the last errors the app kept, with the whole screen copied as
// a text report.
function diagnosticsScreen() {
  const diag = view.diagnostics;
  const header = `
    <div class="diaghead">
      <div class="diagtitle">
        <button data-action="settings">← Settings</button>
        <h2>Diagnostics</h2>
      </div>
      <div class="diagbar">
        <button data-action="copy-diagnostics" ${diag && !view.busy ? '' : 'disabled'}>Copy report</button>
      </div>
    </div>`;
  if (!diag) {
    return `${header}
      <p class="hint">Checking the streaming engine and whether your PC answers…</p>`;
  }

  const engine = diag.engine || {};
  const engineCard = `
    <div class="diagcard">
      <div class="diaglabel">Engine</div>
      <div class="diagrow">
        <span class="dot ${engine.available ? 'online' : 'offline'}"></span>
        <span class="diagname">${escapeHtml(engine.label || 'Not installed')}</span>
      </div>
      <div class="diagmono">${escapeHtml(engine.path || 'No streaming engine found.')}</div>
      <div class="diagmono">${escapeHtml(engine.version || 'Version not reported')}</div>
    </div>`;

  const host = diag.host;
  const pcCard = host
    ? `
    <div class="diagcard">
      <div class="diaglabel">PC</div>
      <div class="diagrow">
        <span class="dot ${host.online ? 'online' : 'offline'}"></span>
        <span class="diagname">${escapeHtml(host.name)}</span>
      </div>
      <div class="diagmono">${escapeHtml(host.address)}</div>
      <div class="diaghint">${host.online
        ? 'Answers on the host port.'
        : 'Not answering. Check that the PC and its host engine are on.'}</div>
    </div>`
    : `
    <div class="diagcard">
      <div class="diaglabel">PC</div>
      <div class="diagrow">
        <span class="dot"></span>
        <span class="diagname">No PC saved yet</span>
      </div>
      <div class="diaghint">Add your PC in Settings to see whether it answers here.</div>
    </div>`;

  const errors = Array.isArray(diag.errors) ? diag.errors : [];
  const logCard = `
    <div class="diagcard">
      <div class="diaglabel">Recent errors</div>
      <div class="dlog">${errors.length
        ? [...errors].reverse().map((entry) => `
            <div class="dlogentry">
              <span class="dlogtime">${clockTime(entry.at)}</span>
              <span class="dlogsource">${escapeHtml(entry.source)}</span>
              <span class="dlogtext">${escapeHtml(entry.text)}</span>
            </div>`).join('')
        : '<div class="diagmono">No errors since the app started.</div>'}
      </div>
    </div>`;

  return `${header}${engineCard}${pcCard}${logCard}`;
}

function pairingDialog() {
  if (!view.pairing) {
    return '';
  }
  const { pin, address, state } = view.pairing;
  const failed = state === 'failed';
  return `
    <div class="scrim">
      <div class="dialog" role="dialog" aria-modal="true">
        <h2>${failed ? 'Pairing did not finish' : 'Pair this Deck'}</h2>
        ${failed
          ? `<p class="hint">${escapeHtml(view.pairing.message || 'The PC did not accept the PIN.')}</p>`
          : `<p class="hint">Enter this PIN on the PC: open Solstice there and approve it under Pairing. It is valid for a minute or so.</p>
             <div class="pin">${escapeHtml(pin)}</div>
             <p class="hint">Pairing with ${escapeHtml(address)}. Keep this window open.</p>`}
        <div class="actions">
          ${failed
            ? '<button class="primary" data-action="close-pairing">Close</button>'
            : '<button data-action="cancel-pairing">Cancel</button>'}
        </div>
      </div>
    </div>`;
}

// One game's own controller and input choices: the same four choices as the
// PC's Input section, saved for this game and PC. A game with no choices of
// its own keeps following the PC's Input settings.
function gameInputDialog() {
  const app = view.gameInput?.app;
  if (!app) {
    return '';
  }
  const host = view.data.host;
  const values = view.gameInput.values || {};
  const own = ownGameInput(app);
  return `
    <div class="scrim" data-action="close-game-input">
      <div class="dialog" role="dialog" aria-modal="true">
        <h2>Input for ${escapeHtml(app)}</h2>
        <p class="hint">How this Deck's controls are sent when ${escapeHtml(app)} starts on ${escapeHtml(host?.name || 'your PC')}. Saved for this game and PC, and passed on every stream of ${escapeHtml(app)}.</p>
        <div class="preset">
          ${inputFields(values, 'data-game-input')}
        </div>
        <div class="actions">
          ${own ? `<button data-action="clear-game-input" data-app="${escapeHtml(app)}">Use PC's input</button>` : ''}
          <button data-action="close-game-input">Cancel</button>
          <button class="primary" data-action="save-game-input">Save</button>
        </div>
      </div>
    </div>`;
}

function dialog() {
  if (view.pairing) {
    return pairingDialog();
  }
  if (view.wakeOffer) {
    const host = view.data.host;
    return `
      <div class="scrim">
        <div class="dialog" role="dialog" aria-modal="true">
          <h2>${escapeHtml(host.name)} is not answering</h2>
          <p class="hint">Solstice can send a wake-on-LAN packet to ${escapeHtml(host.mac)} and start ${escapeHtml(view.wakeOffer.app)} as soon as the PC answers. A machine that was shut down can take a minute to come back.</p>
          <div class="actions">
            <button data-action="close-wake">Cancel</button>
            <button class="primary" data-action="wake-stream" ${view.busy ? 'disabled' : ''}>${view.busy ? 'Waking…' : 'Wake PC and stream'}</button>
          </div>
        </div>
      </div>`;
  }
  if (view.gameInput) {
    return gameInputDialog();
  }
  if (!view.editing) {
    return '';
  }
  const { name, address, mac, id } = view.editing;
  return `
    <div class="scrim" data-action="close-dialog">
      <div class="dialog" role="dialog" aria-modal="true">
        <h2>${id ? 'Edit PC' : 'Add PC'}</h2>
        <p class="hint">The PC runs a stream host. Its address is what the app connects to; the name is only what the library shows.</p>
        <div class="field">
          <label for="host-name">Name</label>
          <input id="host-name" data-field="host-name" value="${escapeHtml(name)}" placeholder="Living room PC" />
        </div>
        <div class="field">
          <label for="host-address">Address</label>
          <input id="host-address" data-field="host-address" value="${escapeHtml(address)}" placeholder="192.168.1.20" />
        </div>
        <div class="field">
          <label for="host-mac">MAC address (for waking it)</label>
          <input id="host-mac" data-field="host-mac" value="${escapeHtml(mac || '')}" placeholder="3C:7C:3F:1A:2B:9D" />
        </div>
        <p class="hint">Optional, and only needed to wake a sleeping PC from the Deck. On the PC it is under Network adapter → Physical address (Windows: <code>getmac</code>).</p>
        <div class="actions">
          <button data-action="close-dialog">Cancel</button>
          <button class="primary" data-action="save-host">Save</button>
        </div>
      </div>
    </div>`;
}

function body() {
  if (view.data.role === 'host') {
    return hostScreen();
  }
  if (view.screen === 'diagnostics') {
    return diagnosticsScreen();
  }
  return view.screen === 'library' ? library() : settings();
}

function render() {
  if (!view.data) {
    root.innerHTML = '<p class="loading">Loading…</p>';
    return;
  }
  // A running session is shown wherever the window is: the Deck can be
  // minimized behind the stream and still needs the controls when brought back.
  const streaming = view.data.role !== 'host' && (view.screen === 'library' || sessionActive());
  root.innerHTML = `
    ${topBar()}
    <main class="body">
      ${messageBar()}
      ${body()}
    </main>
    ${streaming ? streamBar() : ''}
    ${dialog()}`;
}

async function load() {
  view.data = await window.solstice.getState();
  // A PC opens on its host screen; the Deck opens on its library.
  view.screen = view.data.role === 'host' ? 'host' : 'library';
  if (view.data.role !== 'host' && view.data.host && view.online === null) {
    checkOnline();
  }
  render();

  // Streaming, stopping and pairing all happen outside this window, so both
  // screens follow the app's state rather than waiting for a click.
  setInterval(async () => {
    if (!view.data || view.data.role !== 'host') {
      return;
    }
    view.data.hostStatus = await window.solstice.hostStatus();
    // Pairing requests arrive when a Deck asks; they are not an event this
    // window can be told about, so the list is read along with the status.
    if (!view.approving) {
      const listed = await window.solstice.pendingPairings();
      if (listed.ok) {
        view.pending = listed.pending;
        if (listed.state) {
          view.data = listed.state;
        }
        if (listed.approved) {
          view.busy = false;
          say(`${listed.approved} trusted device paired without asking.`, 'ok');
          return;
        }
      }
    }
    // Redrawing under a half-typed PIN or a half-filled dialog would throw the
    // caret away, so those screens wait for the user instead.
    if (view.approving || view.editing || view.pairing) {
      return;
    }
    render();
  }, 4000);

  if (window.solstice.onPairResult) {
    window.solstice.onPairResult(async (result) => {
      if (!view.pairing) {
        return;
      }
      if (result.ok) {
        view.pairing = null;
        view.data = await window.solstice.getState();
        view.online = true;
        say('Paired. The PC\'s games are ready.', 'ok');
      } else {
        view.pairing = { ...view.pairing, state: 'failed', message: result.message };
        render();
      }
    });
  }

  if (window.solstice.onPairedApps) {
    window.solstice.onPairedApps(async (payload) => {
      view.data = await window.solstice.getState();
      view.selected = payload.apps.length ? null : view.selected;
      say(`${payload.apps.length} games on the PC.`, 'ok');
    });
  }

  if (window.solstice.onSessionChanged) {
    window.solstice.onSessionChanged(async (session) => {
      view.data.session = session;
      if (!session) {
        // The engine ended on its own, so the window is back: show the
        // library as it is now rather than a stale "streaming" bar.
        view.data = await window.solstice.getState();
        view.busy = false;
        say(null);
      } else {
        render();
      }
    });
  }

  // The Deck being docked or undocked changes the stream's preset without the
  // session ending, and says what it switched to.
  if (window.solstice.onDockChanged) {
    window.solstice.onDockChanged(async () => {
      view.data = await window.solstice.getState();
      render();
    });
  }
  if (window.solstice.onNotice) {
    window.solstice.onNotice(async (notice) => {
      view.data = await window.solstice.getState();
      say(notice?.text || null, 'info');
    });
  }
  // The update check, download and install run in the main process and push
  // their progress; the update section redraws wherever it is on screen.
  if (window.solstice.onUpdateChanged) {
    window.solstice.onUpdateChanged((info) => {
      if (!view.data) {
        return;
      }
      view.data.update = info;
      render();
    });
  }
}

async function checkOnline() {
  const host = view.data.host;
  if (!host) {
    view.online = null;
    render();
    return;
  }
  view.online = await window.solstice.probe(host.address);
  render();
}

function say(text, kind = 'info') {
  view.message = text ? { text, kind } : null;
  render();
}

async function act(action, element) {
  switch (action) {
    case 'probe':
      view.busy = true;
      render();
      await checkOnline();
      view.busy = false;
      say(view.online
        ? `${view.data.host.name} answers.`
        : `${view.data.host.name} did not answer. Check that it is on and its host engine is running.`,
      view.online ? 'ok' : 'error');
      return;

    case 'select': {
      // One press picks the game, a second press on the same tile streams it.
      if (view.selected === element.dataset.app) {
        await act('stream', element);
        return;
      }
      const index = element.dataset.index;
      view.selected = element.dataset.app;
      render();
      // The tiles were rebuilt, so put the controller's focus back on the one
      // that was just picked.
      document.querySelector(`.tile[data-index="${index}"]`)?.focus();
      return;
    }

    case 'settings':
      view.screen = 'settings';
      view.message = null;
      render();
      return;

    case 'diagnostics': {
      view.screen = 'diagnostics';
      view.message = null;
      view.diagnostics = null;
      render();
      const snapshot = await window.solstice.getDiagnostics();
      if (view.screen === 'diagnostics') {
        view.diagnostics = snapshot;
        render();
      }
      return;
    }

    case 'copy-diagnostics': {
      const report = diagnosticsReport();
      if (!report) {
        return;
      }
      const copied = await window.solstice.copyReport(report);
      say(copied.ok
        ? 'The diagnostics report was copied to the clipboard.'
        : (copied.message || 'The report could not be copied.'), copied.ok ? 'ok' : 'error');
      return;
    }

    // ---- app updates ----

    case 'update-check': {
      view.data.update = await window.solstice.checkForUpdate();
      render();
      return;
    }

    case 'update-download': {
      view.data.update = await window.solstice.downloadUpdate();
      render();
      return;
    }

    case 'update-install':
      await window.solstice.installUpdate();
      return;

    case 'library':
      view.screen = 'library';
      view.message = null;
      render();
      return;

    case 'add-host':
      view.editing = { id: null, name: '', address: '', mac: '' };
      render();
      document.getElementById('host-address')?.focus();
      return;

    case 'edit-host': {
      const host = view.data.hosts.find((entry) => entry.id === element.dataset.id);
      if (host) {
        view.editing = { id: host.id, name: host.name, address: host.address, mac: host.mac || '' };
        render();
      }
      return;
    }

    case 'close-dialog':
      view.editing = null;
      render();
      return;

    case 'save-host': {
      const saved = await window.solstice.saveHost({
        id: view.editing?.id || undefined,
        name: view.editing?.name,
        address: view.editing?.address,
        mac: view.editing?.mac,
      });
      if (!saved.ok) {
        say(saved.message, 'error');
        return;
      }
      view.editing = null;
      view.data = saved.state;
      view.online = null;
      view.selected = null;
      say(null);
      await checkOnline();
      return;
    }

    case 'select-host':
      view.data = await window.solstice.selectHost(element.dataset.id);
      view.selected = null;
      view.online = null;
      await checkOnline();
      return;

    case 'remove-host':
      view.data = await window.solstice.removeHost(element.dataset.id);
      view.selected = null;
      view.online = null;
      render();
      return;

    case 'refresh': {
      view.busy = true;
      render();
      const result = await window.solstice.refreshApps();
      view.busy = false;
      view.data = result.state || view.data;
      say(result.ok ? `${view.data.games.length} apps on the PC.` : result.message, result.ok ? 'ok' : 'error');
      return;
    }

    case 'add-steam': {
      view.busy = true;
      render();
      const added = await window.solstice.addToSteam(element.dataset.app);
      view.busy = false;
      if (added.state) {
        view.data = added.state;
      }
      say(added.ok
        ? (added.updated
          ? `The Steam shortcut for ${added.name} was updated.`
          : `${added.name} was added to your Steam library. Restart Steam to see it.`)
        : added.message, added.ok ? 'ok' : 'error');
      return;
    }

    case 'use-preset': {
      view.data = await window.solstice.setPresetMode(element.dataset.mode);
      render();
      return;
    }

    // The stream bar's Pin button saves the selected game to the top of the
    // library; pressing it again (now Unpin) puts it back in the recent-first
    // order.
    case 'pin': {
      const app = element.dataset.app;
      if (!app) {
        return;
      }
      const pinned = !isPinned(app);
      view.data = await window.solstice.setPinned(app, pinned);
      say(pinned ? `${app} was pinned to the top.` : `${app} was unpinned.`, 'ok');
      return;
    }

    // Each tile's preset button cycles that game's own stream quality
    // choice: Automatic (follows the global preset and dock), Handheld, Docked.
    case 'game-preset': {
      const app = element.dataset.app;
      if (!app) {
        return;
      }
      const current = ownGamePreset(app);
      const next = current === 'handheld' ? 'docked' : current === 'docked' ? 'auto' : 'handheld';
      view.data = await window.solstice.setGamePreset(app, next);
      say(next === 'auto'
        ? `${app} now follows the global stream quality.`
        : `${app} will stream at ${presetLabel(app)}.`, 'ok');
      // The tiles were rebuilt, so put the controller's focus back on the
      // preset button that was just pressed.
      document.querySelector(`.tilepreset[data-index="${element.dataset.index}"]`)?.focus();
      return;
    }

    // Each tile's Input button opens the game's own controller and input
    // choices, starting from what the game already has or from the PC's
    // Input settings.
    case 'edit-game-input': {
      const app = element.dataset.app;
      if (!app) {
        return;
      }
      const base = ownGameInput(app) || view.data.host?.input || {};
      view.gameInput = {
        app,
        values: {
          gamepad: base.gamepad || 'auto',
          swapButtons: base.swapButtons === true,
          captureSystemKeys: base.captureSystemKeys || 'fullscreen',
          absoluteMouse: base.absoluteMouse === true,
        },
      };
      render();
      return;
    }

    case 'close-game-input':
      view.gameInput = null;
      render();
      return;

    case 'save-game-input': {
      const editing = view.gameInput;
      if (!editing) {
        return;
      }
      view.data = await window.solstice.setGameInput(editing.app, editing.values);
      view.gameInput = null;
      say(`${editing.app} will use its own input choices.`, 'ok');
      return;
    }

    case 'clear-game-input': {
      const app = view.gameInput?.app || element.dataset.app;
      if (!app) {
        return;
      }
      view.data = await window.solstice.setGameInput(app, null);
      view.gameInput = null;
      say(`${app} now follows the PC's input settings.`, 'ok');
      return;
    }

    case 'stats-on-start': {
      view.data = await window.solstice.setStatsOnStart(!view.data.statsOnStart);
      render();
      return;
    }

    case 'download-engine': {
      view.busy = true;
      render();
      const downloaded = await window.solstice.downloadEngine();
      view.busy = false;
      if (downloaded.state) {
        view.data = downloaded.state;
      }
      say(downloaded.ok
        ? `The official Moonlight engine${downloaded.version ? ` ${downloaded.version}` : ''} was downloaded and checked.`
        : downloaded.message, downloaded.ok ? 'ok' : 'error');
      return;
    }

    case 'stream': {
      const app = view.selected || view.data.host?.app;
      if (!app) {
        return;
      }
      // A sleeping PC takes the stream request and fails at it; asking first
      // is what makes Wake PC useful rather than a separate step.
      view.busy = true;
      const online = await window.solstice.probe(view.data.host.address);
      view.busy = false;
      view.online = online;
      if (!online) {
        if (view.data.host.mac) {
          view.wakeOffer = { app };
          render();
          return;
        }
        render();
        say(`${view.data.host.name} is not answering. Save its MAC address in Settings to wake it from here.`, 'error');
        return;
      }
      const started = await window.solstice.startStream(app);
      if (started.state) {
        view.data = started.state;
      }
      if (!started.ok) {
        say(started.message, 'error');
      } else {
        say(null);
        render();
      }
      return;
    }

    // ---- waking the PC ----

    case 'wake': {
      view.busy = true;
      render();
      const woken = await window.solstice.wakeHost();
      view.busy = false;
      if (woken.state) {
        view.data = woken.state;
      }
      view.online = woken.online === true;
      say(woken.ok
        ? `${view.data.host.name} is awake.`
        : woken.message, woken.ok ? 'ok' : 'error');
      return;
    }

    case 'wake-stream': {
      const app = view.wakeOffer?.app;
      view.busy = true;
      render();
      const woken = await window.solstice.wakeHost();
      view.busy = false;
      if (woken.state) {
        view.data = woken.state;
      }
      view.online = woken.online === true;
      if (!woken.ok) {
        say(woken.message, 'error');
        return;
      }
      view.wakeOffer = null;
      const started = await window.solstice.startStream(app);
      if (started.state) {
        view.data = started.state;
      }
      if (!started.ok) {
        say(started.message, 'error');
      } else {
        say(null);
        render();
      }
      return;
    }

    case 'close-wake':
      view.wakeOffer = null;
      render();
      return;

    // ---- the PC side ----

    case 'host': {
      view.screen = 'host';
      view.message = null;
      view.data.hostStatus = await window.solstice.hostStatus();
      render();
      return;
    }

    case 'role': {
      // Switching sides also switches which screen makes sense: a host has
      // no library of its own to show.
      const next = view.data.role === 'host' ? 'client' : 'host';
      view.data = await window.solstice.setRole(next);
      view.screen = next === 'host' ? 'host' : 'library';
      view.message = null;
      render();
      return;
    }

    case 'host-install': {
      view.busy = true;
      render();
      const installed = await window.solstice.installHostEngine();
      view.busy = false;
      view.data = installed.state || view.data;
      if (!installed.ok) {
        say(installed.message, 'error');
      } else {
        // A machine that just got its engine should not sit stopped: make the
        // account, open the ports the Deck needs, and bring the host up.
        await window.solstice.createHostCredentials();
        await window.solstice.openHostFirewall();
        const started = await window.solstice.startHost();
        view.data = started.state || view.data;
        say(started.ok ? 'Host installed and running.' : started.message, started.ok ? 'ok' : 'error');
      }
      return;
    }

    case 'host-start': {
      const started = await window.solstice.startHost();
      view.data = started.state || view.data;
      say(started.ok ? null : started.message, started.ok ? 'info' : 'error');
      return;
    }

    // ---- pairing, from the Deck ----

    case 'pair': {
      // The dialog goes up first: a very fast failure must still land in it.
      view.pairing = { pin: '', address: view.data.host?.address || '', state: 'waiting' };
      render();
      const started = await window.solstice.startPairing();
      if (!started.ok) {
        view.pairing = null;
        say(started.message, 'error');
        return;
      }
      view.pairing = { pin: started.pin, address: started.address, state: 'waiting' };
      render();
      return;
    }

    case 'cancel-pairing': {
      await window.solstice.cancelPairing();
      view.pairing = null;
      say('Pairing cancelled.');
      return;
    }

    case 'close-pairing':
      view.pairing = null;
      render();
      return;

    // ---- pairing, from the PC ----

    case 'host-refresh-pairing': {
      view.busy = true;
      render();
      const listed = await window.solstice.pendingPairings();
      view.busy = false;
      if (listed.state) {
        view.data = listed.state;
      }
      view.pending = listed.ok ? listed.pending : [];
      say(listed.ok
        ? (view.pending.length
          ? `${view.pending.length} request${view.pending.length === 1 ? '' : 's'} waiting.`
          : 'Nothing waiting.')
        : listed.message, listed.ok ? 'info' : 'error');
      return;
    }

    case 'pair-edit': {
      view.approving = element.dataset.id ? { id: element.dataset.id, pin: '', trust: false } : null;
      render();
      document.querySelector('.pininput')?.focus();
      return;
    }
    case 'pair-approve': {
      const request = {
        pairingId: element.dataset.id,
        pin: view.approving?.pin || '',
        name: element.dataset.name,
        trust: Boolean(view.approving?.trust),
      };
      if (!/^\d{4}$/.test(request.pin)) {
        say('Enter the four-digit PIN the Deck is showing.');
        return;
      }
      const approved = await window.solstice.approvePairing(request);
      if (approved.state) {
        view.data = approved.state;
      }
      if (!approved.ok) {
        say(approved.message, 'error');
        return;
      }
      view.approving = null;
      const listed = await window.solstice.pendingPairings();
      view.pending = listed.ok ? listed.pending : [];
      say(request.trust ? 'Paired and trusted. It will not ask again.' : 'Paired.', 'ok');
      return;
    }

    case 'pair-deny': {
      const denied = await window.solstice.denyPairing(element.dataset.id);
      const listed = await window.solstice.pendingPairings();
      view.pending = listed.ok ? listed.pending : [];
      say(denied.ok ? 'Request denied.' : denied.message, denied.ok ? 'info' : 'error');
      return;
    }

    case 'unpair-client': {
      view.busy = true;
      render();
      const unpaired = await window.solstice.unpairClient(element.dataset.uuid);
      view.busy = false;
      if (unpaired.state) {
        view.data = unpaired.state;
      } else {
        view.data.hostStatus = await window.solstice.hostStatus();
      }
      say(unpaired.ok
        ? `${element.dataset.name || 'The device'} was unpaired and can pair again.`
        : unpaired.message, unpaired.ok ? 'ok' : 'error');
      return;
    }

    case 'untrust': {
      view.data = await window.solstice.untrustDevice(element.dataset.address);
      say('Device forgotten.');
      return;
    }

    case 'host-stop': {
      const stopped = await window.solstice.stopHost();
      view.data = stopped.state || view.data;
      say('Host stopped.');
      return;
    }

    case 'host-credentials': {
      const made = await window.solstice.createHostCredentials();
      view.data = made.state || view.data;
      say(made.ok ? 'Web UI account created.' : made.message, made.ok ? 'ok' : 'error');
      return;
    }

    case 'host-firewall': {
      const opened = await window.solstice.openHostFirewall();
      view.data = opened.state || view.data;
      say(opened.ok ? 'Windows Firewall now allows the Deck in.' : opened.message, opened.ok ? 'ok' : 'error');
      return;
    }

    case 'host-login': {
      view.data = await window.solstice.setStartAtLogin(element.dataset.enabled === 'true');
      render();
      return;
    }

    case 'host-web-ui': {
      const opened = await window.solstice.openWebUi();
      if (!opened.ok) {
        say(opened.message, 'error');
      }
      return;
    }

    case 'stop':
      view.data = await window.solstice.stopStream();
      say('Stream ended.');
      return;

    // ---- controlling a running session ----

    case 'quit-game': {
      view.busy = true;
      render();
      const result = await window.solstice.quitGame();
      view.busy = false;
      if (result.state) {
        view.data = result.state;
      }
      say(result.ok ? 'The game was closed on the PC.' : result.message, result.ok ? 'ok' : 'error');
      return;
    }

    case 'session-preset': {
      const mode = element.dataset.mode;
      view.busy = true;
      render();
      const switched = await window.solstice.switchSessionPreset(mode);
      view.busy = false;
      if (switched.state) {
        view.data = switched.state;
      }
      say(switched.ok
        ? `The stream switched to ${presetModeName(mode)} without ending the game.`
        : switched.message, switched.ok ? 'ok' : 'error');
      return;
    }

    case 'quit':
      window.solstice.quit();
      return;

    default:
      return;
  }
}

function onInput(event) {
  const gameInputField = event.target.dataset.gameInput;
  if (gameInputField) {
    if (!view.gameInput) {
      return;
    }
    const value = event.target.value;
    view.gameInput.values = {
      ...view.gameInput.values,
      [gameInputField]: gameInputField === 'gamepad' || gameInputField === 'captureSystemKeys'
        ? value
        : value === 'on',
    };
    return;
  }

  const inputField = event.target.dataset.input;
  if (inputField) {
    const host = view.data.host;
    if (!host) {
      return;
    }
    const value = event.target.value;
    const next = {
      ...(host.input || {}),
      [inputField]: inputField === 'gamepad' || inputField === 'captureSystemKeys'
        ? value
        : value === 'on',
    };
    view.data.host = { ...host, input: next };
    window.solstice.setHostInput(host.id, next).then((state) => {
      if (state) {
        view.data = state;
      }
    });
    return;
  }

  const field = event.target.dataset.field;
  if (!field) {
    return;
  }
  if (field === 'host-name' || field === 'host-address' || field === 'host-mac') {
    if (view.editing) {
      const key = field === 'host-name' ? 'name' : field === 'host-address' ? 'address' : 'mac';
      view.editing[key] = event.target.value;
    }
    return;
  }
  // The PIN being typed on the PC: kept in the view, not written anywhere,
  // until Approve sends it.
  if (field === 'pair-pin' || field === 'pair-trust') {
    if (view.approving) {
      if (field === 'pair-trust') {
        view.approving.trust = event.target.checked;
      } else {
        view.approving.pin = event.target.value.replace(/\D/g, '').slice(0, 4);
      }
    }
    return;
  }

  const mode = event.target.dataset.mode;
  if ((mode !== 'handheld' && mode !== 'docked') || !view.data.presets) {
    return;
  }
  const presets = {
    ...view.data.presets,
    [mode]: {
      ...view.data.presets[mode],
      [field]: field === 'hdr' ? event.target.value === 'on' : event.target.value,
    },
  };
  view.data.presets = presets;
  window.solstice.setPresets(view.data.presetMode, presets).then((state) => {
    view.data = state;
  });
}

document.addEventListener('click', (event) => {
  const target = event.target.closest('[data-action]');
  if (!target) {
    return;
  }
  // A click inside the dialog must not reach the scrim behind it, which is
  // the element carrying the close action.
  if (target.classList.contains('scrim') && event.target.closest('.dialog')) {
    return;
  }
  act(target.dataset.action, target);
});

document.addEventListener('input', onInput);
document.addEventListener('change', onInput);

// Arrow keys walk the tiles, so a controller's d-pad works the way it does in
// the Deck's own library.
document.addEventListener('keydown', (event) => {
  if (event.key === 'Escape' && view.gameInput) {
    view.gameInput = null;
    render();
    return;
  }
  if (event.key === 'Escape' && view.editing) {
    view.editing = null;
    render();
    return;
  }
  // Escape leaves the pairing dialog only once it has finished: while it is
  // waiting, the Deck's PIN has to stay on screen or be cancelled on purpose.
  if (event.key === 'Escape' && view.pairing && view.pairing.state === 'failed') {
    view.pairing = null;
    render();
    return;
  }
  // Arrow keys belong to the text fields while one has focus.
  if (event.target.closest('input, select, textarea')) {
    return;
  }
  const tiles = [...document.querySelectorAll('.tile')];
  if (!tiles.length || !['ArrowRight', 'ArrowLeft', 'ArrowDown', 'ArrowUp'].includes(event.key)) {
    return;
  }
  // Step a row at a time by measuring how many tiles fit across the grid,
  // rather than assuming a fixed column count.
  const columns = getComputedStyle(document.querySelector('.grid'))
    .gridTemplateColumns.split(' ').filter(Boolean).length || 1;
  const current = tiles.indexOf(document.activeElement);
  const step = event.key === 'ArrowLeft' ? -1
    : event.key === 'ArrowRight' ? 1
      : event.key === 'ArrowUp' ? -columns
        : columns;
  const next = Math.min(tiles.length - 1, Math.max(0, (current === -1 ? 0 : current) + step));
  tiles[next].focus();
  event.preventDefault();
});

load();
