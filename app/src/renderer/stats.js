'use strict';

// The stats card over a running stream. The numbers come from the engine's
// own stat block; until the engine has written one, the main process fills
// in what it measures at the edge of the stream. The card refreshes about
// once a second and closes back to the stream when dismissed.

const root = document.getElementById('stats');
let data = null;

function escapeHtml(value) {
  return String(value).replace(/[&<>"']/g, (char) => ({
    '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;',
  })[char]);
}

function number(value, digits) {
  return typeof value === 'number' && Number.isFinite(value) ? value.toFixed(digits) : '—';
}

function render() {
  if (!data || !data.active) {
    root.innerHTML = `
      <div class="stats">
        <div class="sclose"><button data-action="close" title="Close the stats card">✕</button></div>
        <div class="sgone">No stream is running.</div>
      </div>`;
    return;
  }

  const loss = typeof data.loss === 'number' && Number.isFinite(data.loss)
    ? `${data.loss.toFixed(2)}% lost`
    : 'loss —';
  const codec = data.codec || 'codec —';

  root.innerHTML = `
    <div class="stats">
      <div class="sclose"><button data-action="close" title="Close the stats card">✕</button></div>
      <div class="sgrid">
        <div class="snum">
          <b>${number(data.fps, data.fps !== null && data.fps < 10 ? 1 : 0)}</b>
          <span>FPS</span>
        </div>
        <div class="snum">
          <b>${number(data.mbps, 1)}</b>
          <span>Mbps</span>
        </div>
        <div class="snum">
          <b>${number(data.ms, 0)}</b>
          <span>ms</span>
        </div>
      </div>
      <div class="sfoot">${escapeHtml(codec)} · ${escapeHtml(loss)}</div>
    </div>`;
}

async function refresh() {
  try {
    data = await window.solstice.getStats();
  } catch {
    data = { active: false };
  }
  render();
}

document.addEventListener('click', (event) => {
  const target = event.target.closest('[data-action]');
  if (target && target.dataset.action === 'close') {
    window.solstice.hideStats();
  }
});

refresh();
// About once a second, as the engine's numbers are windowed.
setInterval(refresh, 1000);
