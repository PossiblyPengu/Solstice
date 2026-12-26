'use strict';

// The PC's screens: whether it is hosting, the games it offers, the Decks it
// knows, and its settings.

function setupScreen() {
  const status = view.data.hostStatus;
  if (!status) {
    return `
      <div class="welcome">
        ${sky('down')}
        <div class="welcometext">
          <h1>Hosting needs Windows</h1>
          <p>This machine can only receive streams. Install Solstice on the Windows PC that runs your games.</p>
          <div class="actions">${button('Stream to this machine', 'role', { kind: 'primary big', first: true })}</div>
        </div>
      </div>`;
  }
  const [title, text, action] = status.upgrade
    ? ['Hosting now runs as administrator', 'That keeps a stream smooth when a game takes all of the graphics card. Your games and paired Decks stay. Windows asks once for permission, in the name of Windows PowerShell.', 'Continue']
    : ['Stream from this PC', 'Solstice sets up everything a Deck needs: the host engine that comes with it, which runs as administrator, and the ports in Windows Firewall. Windows asks once for permission, in the name of Windows PowerShell.', 'Set up this PC'];
  return `
    <div class="welcome">
      ${sky(view.busy === 'install' ? 'rising' : 'down')}
      <div class="welcometext">
        <h1>${title}</h1>
        <p>${text}</p>
        <div class="actions">
          ${button(view.busy === 'install' ? 'Setting up…' : action, 'host-install', { kind: 'primary big', first: true, off: view.busy === 'install' })}
        </div>
      </div>
    </div>`;
}

// ---- overview ----------------------------------------------------------------------

// A Deck asking to pair: its PIN goes right here.
function pairRequest(request) {
  const typed = view.pins[request.id] || {};
  const known = view.data.hostStatus.trusted.some((entry) => entry.address === request.address);
  return `
    <article class="request" data-key="${escapeHtml(request.id)}">
      <h3>${escapeHtml(request.name)} wants to pair</h3>
      <p class="quiet">Type the PIN it shows.${request.address ? ` It is asking from ${escapeHtml(request.address)}.` : ''}</p>
      <div class="pinline">
        <input class="pininput" data-field="pair-pin" data-id="${escapeHtml(request.id)}" inputmode="numeric" maxlength="4"
          value="${escapeHtml(typed.pin || '')}" placeholder="0000" aria-label="PIN" autocomplete="off" />
        ${button('Approve', 'pair-approve', { kind: 'primary', data: { id: request.id, name: request.name } })}
        ${button('Deny', 'pair-deny', { data: { id: request.id } })}
      </div>
      ${known ? '' : `<div class="trustline">${toggle(typed.trust, 'pair-trust', 'Pair without asking next time', { id: request.id })}<span>Pair without asking next time</span></div>`}
    </article>`;
}

function overviewScreen() {
  const status = view.data.hostStatus;
  const starting = status.starting || view.busy === 'start';
  const [state, title, text] = starting
    ? ['rising', 'Getting ready', 'The host engine is starting.']
    : status.streaming
      ? ['high', 'Streaming now', 'A Deck is playing on this PC.']
      : status.running
        ? ['up', 'Waiting for a Deck', 'The host engine is running; any Deck on this network can find this PC.']
        : ['down', 'Host stopped', 'Start hosting so a Deck on this network can find and pair with this PC.'];
  const clients = status.clients.length;
  const trusted = status.trusted.length;
  const facts = [
    ['Stream', status.streaming ? 'Running' : 'Idle', status.streaming ? 'A Deck is connected' : 'Nothing streaming'],
    ['Devices', String(clients), clients
      ? `${clients === 1 ? 'Deck' : 'Decks'} paired${trusted ? ` · ${trusted} trusted` : ''}`
      : 'No Deck paired yet'],
    ['Games', String(status.apps.length), 'on offer'],
    ['Web UI', status.webUi ? 'Ready' : 'Not set up', status.webUi ? status.webUi.url : 'Created at setup'],
  ];
  const needs = [
    status.needsRestart && !starting ? row('Restart hosting', `Settings or drivers changed since it started.${status.streaming ? ' This ends the running stream.' : ''}`, button('Restart', 'host-restart')) : '',
    status.driver ? '' : row('Controllers do not work in games yet', 'The Deck\'s buttons reach Windows games through a free driver, ViGEmBus. Run its setup, then come back here.', button('Get the driver', 'driver-page', { kind: 'primary' })),
    status.firewall ? '' : row('Windows Firewall blocks the Deck', 'Windows asks once for permission to open the ports.', button('Allow', 'host-firewall', { kind: 'primary', off: view.busy === 'firewall' })),
    status.updateAvailable ? row('A newer host engine came with Solstice', 'Windows asks for permission. Updating stops a running stream.', button('Update', 'host-install', { off: view.busy === 'install' })) : '',
    status.apps.filter((game) => game.id).length ? '' : row('No games added yet', 'Find the games installed on this PC and offer them to your Deck.', button('Find games', 'scan-games', { kind: 'primary' })),
    status.credentials ? '' : row('No Web UI account yet', 'The host engine needs an account before its web page can be opened.', button('Create account', 'host-install', { kind: 'primary', off: view.busy === 'install' })),
    clients ? '' : row('No Deck paired yet', 'On the Deck, open Solstice and add this PC. Its request appears here.'),
  ].join('');
  return `
    <div class="overview">
      <header class="hosthead">
        <div class="hosttitle">
          <span class="hostmark" aria-hidden="true"></span>
          <div>
            <h1>This PC is a host</h1>
            <p class="quiet">Engine ${escapeHtml(status.version || 'installed')}${status.webUi?.address
              ? ` · this PC is ${escapeHtml(status.webUi.address)}`
              : ''}</p>
          </div>
        </div>
        <div class="hostcontrols">
          ${status.running && !starting
            ? button(view.busy === 'stop' ? 'Stopping…' : 'Stop hosting', 'host-stop', { off: view.busy === 'stop' })
            : button(starting ? 'Starting…' : 'Start hosting', 'host-start', { kind: 'primary', first: true, off: starting })}
          ${button('Web UI', 'host-web-ui', { off: !status.webUi, title: 'Open the host engine\'s web page' })}
        </div>
      </header>

      <section class="hostbanner" aria-label="Host status">
        ${sky(state)}
        <div class="hostbannertext">
          <h2>${title}</h2>
          <p>${text}</p>
        </div>
      </section>

      <div class="facts" aria-label="At a glance">
        ${facts.map(([label, value, note]) => `
          <div class="fact">
            <div class="factlabel">${escapeHtml(label)}</div>
            <div class="factvalue">${escapeHtml(value)}</div>
            <div class="factnote">${escapeHtml(note)}</div>
          </div>`).join('')}
      </div>

      ${view.pending.length ? `<section class="overviewsection">
        <h2>Pairing requests</h2>
        ${view.pending.map(pairRequest).join('')}
      </section>` : ''}
      ${needs ? `<section class="overviewsection">
        <h2>To do</h2>
        ${needs}
      </section>` : ''}
      <section class="overviewsection">
        <h2>This PC</h2>
        ${row('Address', 'A Deck on the same network finds this PC by itself.', `<span class="value">${escapeHtml(status.webUi?.address || 'No network')}</span>`)}
        ${row('Games on offer', '', button(String(status.apps.length), 'screen', { kind: 'value', data: { screen: 'games' }, title: 'Show the games' }))}
        ${row('Paired devices', '', button(String(status.clients.length), 'screen', { kind: 'value', data: { screen: 'devices' }, title: 'Show the devices' }))}
        ${row('Start with Windows', 'The PC is ready for a Deck as soon as you log in.', toggle(status.startAtLogin, 'host-login', 'Start with Windows'))}
        ${row('Web UI account', status.credentials ? 'For what Solstice does not cover, such as adding a program by hand.' : 'It needs an account before its web page can be opened.',
          status.credentials
            ? `<span class="value">${escapeHtml(status.credentials.username)} · ${escapeHtml(status.credentials.password)}</span>`
            : button('Create account', 'host-install', { kind: 'primary', off: view.busy === 'install' }))}
      </section>
    </div>`;
}

// ---- games ---------------------------------------------------------------------------

function offeredScreen() {
  const { apps } = view.data.hostStatus;
  const bare = apps.filter((game) => !game.art).length;
  const looking = view.busy === 'find-covers';
  return `
    <div class="scroller page">
      <div class="titleline">
        <div>
          <h1>Games on offer</h1>
          <p class="quiet">What a paired Deck can start on this PC.${apps.length ? ' Pick one to change its cover.' : ''}</p>
        </div>
        <div class="buttons">
          ${button('Add a program…', 'add-program', { off: view.busy === 'add-program' })}
          ${button('Find games on this PC', 'scan-games', { kind: 'primary', first: true })}
        </div>
      </div>
      ${bare ? row(bare === 1 ? 'One game has no cover' : `${bare} games have no cover`, `Solstice can look ${bare === 1 ? 'it' : 'them'} up by name.`,
        button(looking ? 'Looking…' : 'Find covers', 'find-covers', { off: looking })) : ''}
      <div class="shelf">
        ${apps.map((game) => `
          <div class="tile still" data-key="${escapeHtml(game.id || game.name)}">
            <button class="tile" data-action="cover" data-index="${game.index}" data-name="${escapeHtml(game.name)}"
              title="Change the cover of ${escapeHtml(game.name)}">
              ${cover(game.name, game.art)}
              <span class="tilename">${escapeHtml(game.name)}</span>
            </button>
            ${game.id ? `<button class="remove" data-action="remove-game" data-id="${escapeHtml(game.id)}" data-name="${escapeHtml(game.name)}"
              title="Stop offering ${escapeHtml(game.name)}" aria-label="Stop offering ${escapeHtml(game.name)}">${icon('close')}</button>` : ''}
          </div>`).join('')}
      </div>
      ${apps.length ? '' : '<p class="quiet">Nothing yet.</p>'}
    </div>`;
}

// Sunshine's cover finder, for one game.
function coverSheet(open) {
  const game = view.data.hostStatus.apps.find(({ index, name }) => index === open.index && name === open.name);
  const saving = view.busy === 'cover';
  const results = open.searching
    ? '<p class="quiet">Looking for covers…</p>'
    : open.message
      ? `<p class="quiet">${escapeHtml(open.message)}</p>`
      : `
      <div class="covers">
        ${open.covers.map((found) => `
          <button class="tile ${saving && open.using === found.key ? 'on' : ''}" data-key="${escapeHtml(found.key)}" data-action="cover-use"
            data-cover="${escapeHtml(found.key)}"${saving ? ' disabled' : ''}>
            ${cover(found.name, found.thumb)}
            <span class="tilename" title="${escapeHtml(found.name)}">${escapeHtml(found.name)}</span>
            <span class="tilehint">${found.year || ''}</span>
          </button>`).join('')}
      </div>`;
  return sheetFrame(`A cover for ${open.name}`, `
    <div class="own">
      ${field('Search by name', 'query', open.query, open.name, true)}
      ${button('Search', 'cover-search', { kind: 'primary', off: open.searching || saving })}
    </div>
    ${results}`,
  `${button('Choose a file…', 'cover-file', { off: saving })}
   ${game?.art ? button('Remove cover', 'cover-clear', { off: saving }) : ''}
   <span class="spacer"></span>
   ${button(saving ? 'Saving…' : 'Close', 'close-sheet', { off: saving })}`, 'wide');
}

function scanScreen() {
  const { loading, found, failed, stopped, folders, picked } = view.scan;
  if (loading) {
    return `
      <div class="welcome">
        ${sky('rising')}
        <div class="welcometext"><h1>Looking for games</h1><p>In your launchers, shortcuts, folders and emulators. This can take half a minute.</p></div>
      </div>`;
  }
  const open = found.filter((game) => !game.added);
  const missed = failed.length ? `<p class="quiet">Could not read ${escapeHtml(failed.join(', '))}. Diagnostics says why.</p>` : '';
  const tile = (game) => {
    const on = picked.has(game.id);
    return `
      <button class="tile ${on ? 'on' : ''}" data-key="${escapeHtml(game.id)}" data-action="pick-game" data-id="${escapeHtml(game.id)}"
        aria-pressed="${on}"${game.place ? ` title="${escapeHtml(game.place)}"` : ''}${game.added ? ' disabled' : ''}>
        ${cover(game.name, game.art)}
        <span class="tilename">${escapeHtml(game.name)}</span>
        <span class="tilehint">${game.added ? 'On offer' : escapeHtml(game.source)}</span>
        ${on ? `<span class="picked">${icon('check')}</span>` : ''}
      </button>`;
  };
  const shelf = (kind, title, hint) => {
    const games = found.filter((game) => game.kind === kind);
    const free = games.filter((game) => !game.added);
    return games.length ? `
        ${title ? `<div class="titleline part"><div><h2>${title}</h2><p class="quiet">${hint}</p></div>
          ${free.length ? button(free.every((game) => picked.has(game.id)) ? 'Clear all' : 'Pick all', 'pick-all', { data: { kind } }) : ''}</div>` : ''}
        <div class="shelf">${games.map(tile).join('')}</div>` : '';
  };
  const games = found.filter((game) => game.kind === 'game');
  const free = games.filter((game) => !game.added);
  return `
    <div class="picker">
      <div class="scroller page">
        <div class="titleline">
          <div>
            <h1>${open.length ? 'Pick the games to offer' : found.length ? 'Every game is on offer' : 'No games found'}</h1>
            <p class="quiet">${games.length
              ? `${games.length} game${games.length === 1 ? '' : 's'} on this PC, ${games.length - free.length} already on offer.`
              : 'If yours are in an unusual place, show Solstice where.'}</p>
            ${missed}
          </div>
          ${free.length ? button(free.every((game) => picked.has(game.id)) ? 'Clear all' : 'Pick all', 'pick-all', { data: { kind: 'game' } }) : ''}
        </div>
        ${shelf('game')}
        ${shelf('maybe', 'Maybe games', 'Solstice isn\'t sure about these. Pick the ones that are.')}
        ${shelf('emulated', 'For your emulators', 'Each one starts in its emulator.')}
        <div class="titleline part"><div><h2>Something missing?</h2></div></div>
        ${stopped ? row('Not every folder was looked at', 'Solstice stops searching after half a minute. Show it the folder your games are in and it looks there first.') : ''}
        ${folders.map((folder) => row(folder, 'Solstice always looks here.', button('Remove', 'remove-folder', { data: { folder } }))).join('')}
        ${row('Look in another folder', 'For games in an unusual place.', button('Choose a folder…', 'add-folder'))}
        ${row('Add a program yourself', 'Anything that starts on this PC can be on offer.', button('Choose a program…', 'add-program', { off: view.busy === 'add-program' }))}
      </div>
      <footer class="bar">
        ${button(open.length ? 'Cancel' : 'Back', 'close-scan')}
        <span class="spacer"></span>
        ${open.length ? button(view.busy === 'add-games' ? 'Adding…' : picked.size ? `Offer ${picked.size} game${picked.size === 1 ? '' : 's'}` : 'Offer games', 'add-games',
          { kind: 'primary big', off: !picked.size || view.busy === 'add-games' }) : ''}
      </footer>
    </div>`;
}

// ---- devices ---------------------------------------------------------------------------

function devicesScreen() {
  const { clients, trusted } = view.data.hostStatus;
  return `
    <div class="scroller page">
      ${view.pending.map(pairRequest).join('')}
      <h1>Paired devices</h1>
      ${clients.map((client) => row(client.name, 'Can stream from this PC.', client.uuid
        ? button('Unpair', 'unpair-client', { data: { uuid: client.uuid, name: client.name }, off: view.busy === 'unpair' }) : '')).join('')
        || '<p class="quiet">None yet. On the Deck, open Solstice and add this PC: its request appears here.</p>'}
      ${trusted.length ? `
        <h2>Paired without asking</h2>
        ${trusted.map((entry) => row(entry.name, entry.address, button('Ask again', 'untrust', { data: { address: entry.address } }))).join('')}` : ''}
    </div>`;
}

// ---- settings --------------------------------------------------------------------------

const GAMEPADS = [['auto', 'Automatic'], ['x360', 'Xbox 360'], ['xone', 'Xbox One'], ['xseries', 'Xbox Series'],
  ['ds4', 'DualShock 4'], ['ds5', 'DualSense'], ['switch', 'Switch Pro'], ['generic', 'Generic']];

function hostPane() {
  const status = view.data.hostStatus;
  const { credentials, options } = status;
  return `
    <h2>Hosting</h2>
    ${row('Start with Windows', 'The PC is ready for a Deck as soon as you log in.', toggle(status.startAtLogin, 'host-login', 'Start with Windows'))}
    ${row('Match the Deck\'s screen', 'While streaming, this PC\'s screen takes the size, frame rate and HDR of the stream, and goes back afterwards. A size it cannot show is left alone.', toggle(options.matchScreen, 'match-screen', 'Match the Deck\'s screen'))}
    ${row('Controller type', 'What games believe the Deck is.', pick(labelOf(GAMEPADS, options.gamepad), 'gamepad'))}
    ${row('Stream to this PC instead', 'Solstice shows the library a Deck shows.', button('Switch', 'role'))}
    <h2>Engine</h2>
    ${row(`Sunshine ${status.version || ''}`.trim(), 'Runs as administrator. Games start without those rights. If something is wrong with it, setting it up again keeps your games and paired Decks.',
      button(view.busy === 'install' ? 'Setting up…' : 'Set up again', 'host-install', { off: view.busy === 'install' }))}
    ${row('Web page', credentials
      ? 'For what Solstice does not cover, such as adding a program by hand. Log in with this account.'
      : 'It needs an account before it can be opened.', credentials
      ? button('Open', 'host-web-ui') : button('Create account', 'host-install', { kind: 'primary', off: view.busy === 'install' }))}
    ${credentials ? row('Account', '', `<span class="value">${escapeHtml(credentials.username)} · ${escapeHtml(credentials.password)}</span>`) : ''}`;
}

function hostSettingsScreen() {
  return panes([
    { id: 'hosting', label: 'Hosting', content: hostPane },
    { id: 'updates', label: 'Updates', content: updatesPane },
    { id: 'diagnostics', label: 'Diagnostics', content: diagnosticsPane },
  ]);
}

const PC_SCREENS = [
  { id: 'overview', label: 'Overview', content: overviewScreen },
  { id: 'games', label: 'Games', content: () => (view.scan ? scanScreen() : offeredScreen()) },
  { id: 'devices', label: 'Devices', content: devicesScreen },
  { id: 'settings', label: 'Settings', content: hostSettingsScreen },
];
