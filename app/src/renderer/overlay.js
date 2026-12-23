'use strict';

// The overlay over a running stream. It is deliberately small: what is playing,
// the two things that end it, and the preset the stream is using right now.

const root = document.getElementById('overlay');
const view = { data: null, busy: false, notice: null };

function escapeHtml(value) {
  return String(value).replace(/[&<>"']/g, (char) => ({
    '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;',
  })[char]);
}

function presetName(mode) {
  return mode === 'docked' ? 'Docked' : mode === 'handheld' ? 'Handheld' : 'Automatic';
}

function render() {
  const session = view.data?.session;
  if (!session) {
    root.innerHTML = '<div class="overlay"><div class="ot">No stream is running.</div>'
      + '<div class="oa"><button data-action="close">Close</button></div></div>';
    return;
  }

  const host = view.data.host;
  const mode = session.presetMode || view.data.presetMode;
  const preset = view.data.presets?.[mode];

  root.innerHTML = `
    <div class="overlay">
      <div class="ohead">
        <span class="omk"></span>
        <span class="oname">${escapeHtml(session.app)}</span>
        <span class="ohost">from ${escapeHtml(host ? host.name : session.address)}</span>
        <span class="ospacer"></span>
        <button class="ox" data-action="close" title="Hide the overlay">✕</button>
      </div>

      ${view.notice ? `<div class="onote">${escapeHtml(view.notice)}</div>` : ''}

      <div class="osection">Stream quality</div>
      <div class="opresets">
        <button class="op ${mode === 'handheld' ? 'on' : ''}" data-action="preset" data-mode="handheld" ${view.busy ? 'disabled' : ''}>
          Handheld <span>${escapeHtml(view.data.presets.handheld.resolution)}</span>
        </button>
        <button class="op ${mode === 'docked' ? 'on' : ''}" data-action="preset" data-mode="docked" ${view.busy ? 'disabled' : ''}>
          Docked <span>${escapeHtml(view.data.presets.docked.resolution)}</span>
        </button>
      </div>
      <div class="ohint">${mode === 'auto'
        ? 'Automatic: the engine\'s own stream settings apply.'
        : `${preset.resolution} · ${preset.fps} FPS · ${Math.round(preset.bitrate / 1000)} Mbps · ${preset.videoCodec}`}
        ${view.data.docked ? ' · the Deck is docked' : ''}</div>

      <div class="oa">
        <button class="statsbtn" data-action="stats">Stats</button>
        <button class="danger" data-action="quit-game" ${view.busy ? 'disabled' : ''}>Quit game on PC</button>
        <span class="ospacer"></span>
        <button class="primary" data-action="end" ${view.busy ? 'disabled' : ''}>End stream</button>
      </div>
      <div class="okeys">Overlay: ${escapeHtml(view.data.overlayShortcut || '')}
        ${view.data.overlayShortcutReady ? '' : ' (not available on this system — use the app window)'}</div>
    </div>`;
}

async function load() {
  view.data = await window.solstice.getState();
  render();

  document.addEventListener('click', (event) => {
    const target = event.target.closest('[data-action]');
    if (!target) {
      return;
    }
    act(target.dataset.action, target);
  });

  if (window.solstice.onSessionChanged) {
    window.solstice.onSessionChanged(async (session) => {
      view.data = await window.solstice.getState();
      view.data.session = session;
      render();
    });
  }
  if (window.solstice.onNotice) {
    window.solstice.onNotice((notice) => {
      view.notice = notice?.text || null;
      render();
    });
  }
  // Docking switches the stream's preset; the card should show the one now
  // in use rather than the one it was opened on.
  if (window.solstice.onDockChanged) {
    window.solstice.onDockChanged(async () => {
      view.data = await window.solstice.getState();
      render();
    });
  }
}

async function act(action, element) {
  switch (action) {
    case 'close':
      await window.solstice.hideOverlay();
      return;

    case 'stats': {
      // The stats card goes over the stream itself, so this overlay steps
      // out of its way once the card is up.
      const opened = await window.solstice.openStats();
      if (opened.ok) {
        await window.solstice.hideOverlay();
      } else {
        view.notice = 'The stats card needs a running stream.';
        render();
      }
      return;
    }

    case 'end': {
      view.busy = true;
      render();
      await window.solstice.endSession();
      view.busy = false;
      return;
    }

    case 'quit-game': {
      view.busy = true;
      view.notice = 'Asking the PC to close the game…';
      render();
      const result = await window.solstice.quitGame();
      view.busy = false;
      if (result.state) {
        view.data = result.state;
      }
      view.notice = result.ok ? null : result.message;
      render();
      return;
    }

    case 'preset': {
      view.busy = true;
      view.notice = 'Switching to ' + presetName(element.dataset.mode) + '…';
      render();
      const switched = await window.solstice.switchSessionPreset(element.dataset.mode);
      view.busy = false;
      if (switched.state) {
        view.data = switched.state;
      }
      view.notice = switched.ok ? null : switched.message;
      render();
      return;
    }

    default:
      return;
  }
}

load();
