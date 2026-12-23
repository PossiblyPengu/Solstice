'use strict';

// Whether the Deck is docked, which decides between the Handheld and Docked
// stream presets. A docked Deck drives a larger screen: either as a second
// display, or by replacing the built-in one, so both are checked. The pure part
// takes the display list, which is what the tests use.

const { screen } = require('electron');

const INTERNAL = { width: 1280, height: 800 };

function isDockedDisplays(displays) {
  if (!Array.isArray(displays) || displays.length === 0) {
    return false;
  }
  if (displays.length > 1) {
    return true;
  }
  const [{ width, height } = {}] = displays;
  // A single display larger than the Deck's own panel is an external one that
  // took over the screen.
  return width > INTERNAL.width || height > INTERNAL.height;
}

function isDocked() {
  try {
    return isDockedDisplays(screen.getAllDisplays().map((display) => display.size || display.bounds));
  } catch {
    return false;
  }
}

// The dock is noticed through the display events: a second display appears, or
// the single display changes size. They arrive in bursts while the compositor
// settles, so the callback is told once per quiet period.
function watch(onChange, { delay = 1200 } = {}) {
  let timer = null;
  let last = isDocked();

  const schedule = () => {
    clearTimeout(timer);
    timer = setTimeout(() => {
      const docked = isDocked();
      if (docked !== last) {
        last = docked;
        onChange(docked);
      }
    }, delay);
  };

  const events = ['display-added', 'display-removed', 'display-metrics-changed'];
  for (const event of events) {
    screen.on(event, schedule);
  }

  return {
    docked: () => last,
    stop: () => {
      clearTimeout(timer);
      for (const event of events) {
        screen.removeListener(event, schedule);
      }
    },
  };
}

module.exports = { isDockedDisplays, isDocked, watch };
