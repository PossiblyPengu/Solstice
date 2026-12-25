'use strict';

// What every screen is built with: text made safe for markup, a redraw that
// changes only what is different, and moving around with a controller or the
// arrow keys.

function escapeHtml(value) {
  return String(value).replace(/[&<>"']/g, (char) => ({
    '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;',
  })[char]);
}

// ---- drawing ---------------------------------------------------------------

function alike(a, b) {
  return a.nodeType === b.nodeType && a.nodeName === b.nodeName
    && (a.nodeType !== Node.ELEMENT_NODE || a.getAttribute('data-key') === b.getAttribute('data-key'));
}

function matchElement(element, wanted) {
  for (const { name } of [...element.attributes]) {
    if (!wanted.hasAttribute(name)) {
      element.removeAttribute(name);
    }
  }
  for (const { name, value } of [...wanted.attributes]) {
    if (element.getAttribute(name) !== value) {
      element.setAttribute(name, value);
    }
  }
  // What is being typed belongs to the person typing it.
  if (element.nodeName === 'INPUT' && element !== document.activeElement) {
    element.value = wanted.getAttribute('value') || '';
  }
  matchChildren(element, wanted);
}

function matchChildren(parent, wanted) {
  let current = parent.firstChild;
  for (const next of [...wanted.childNodes]) {
    let match = current;
    while (match && !alike(match, next)) {
      match = match.nextSibling;
    }
    if (!match) {
      parent.insertBefore(next, current);
      continue;
    }
    while (current !== match) {
      const gone = current;
      current = current.nextSibling;
      gone.remove();
    }
    if (match.nodeType === Node.ELEMENT_NODE) {
      matchElement(match, next);
    } else if (match.nodeValue !== next.nodeValue) {
      match.nodeValue = next.nodeValue;
    }
    current = match.nextSibling;
  }
  while (current) {
    const gone = current;
    current = current.nextSibling;
    gone.remove();
  }
}

// Bring an element's contents to this markup. Whatever stays the same keeps
// its focus, its scroll position and its loaded pictures.
function draw(element, html) {
  const template = document.createElement('template');
  template.innerHTML = html;
  matchChildren(element, template.content);
}

// ---- moving around -----------------------------------------------------------

function focusables() {
  const scope = document.querySelector('.sheet') || document;
  return [...scope.querySelectorAll('button, input')]
    .filter((element) => !element.disabled && element.offsetParent !== null);
}

function focusFirst() {
  const list = focusables();
  (list.find((element) => element.hasAttribute('data-first')) || list[0])?.focus();
}

// The nearest thing in a direction: how far away it is that way, and a good
// deal more for being off to the side. Sideways moves stay in their row.
function moveFocus(direction) {
  const list = focusables();
  const from = document.activeElement;
  if (!list.includes(from)) {
    focusFirst();
    return document.activeElement;
  }
  // Up and down stay in the part of the screen that scrolls until its end:
  // the next row may be out of sight while something else is right there.
  const sideways = direction === 'left' || direction === 'right';
  const scroller = from.closest(SCROLLERS);
  const best = (!sideways && scroller && nearest(from, direction, list.filter((element) => scroller.contains(element))))
    || nearest(from, direction, list.filter((element) => inSight(element) && !(scroller && !sideways && scroller.contains(element))));
  if (best) {
    best.focus({ preventScroll: true });
    best.scrollIntoView({ block: 'nearest', behavior: 'smooth' });
  }
  return document.activeElement;
}

const SCROLLERS = '.scroller, .panebody, .sheetbody, .welcometext';

function inSight(element) {
  const around = element.closest(SCROLLERS)?.getBoundingClientRect();
  const { top, bottom } = element.getBoundingClientRect();
  return !around || (bottom > around.top && top < around.bottom);
}

function nearest(from, direction, list) {
  const sideways = direction === 'left' || direction === 'right';
  const a = from.getBoundingClientRect();
  let best = null;
  for (const element of list) {
    if (element === from) {
      continue;
    }
    const b = element.getBoundingClientRect();
    const along = {
      left: a.left - b.right,
      right: b.left - a.right,
      up: a.top - b.bottom,
      down: b.top - a.bottom,
    }[direction];
    const across = sideways
      ? Math.max(0, b.top - a.bottom, a.top - b.bottom)
      : Math.max(0, b.left - a.right, a.left - b.right);
    if (along < -4 || (sideways && across > 0)) {
      continue;
    }
    const middle = sideways
      ? Math.abs((a.top + a.bottom) - (b.top + b.bottom)) / 2
      : Math.abs((a.left + a.right) - (b.left + b.right)) / 2;
    const score = along + across * 3 + middle * 0.2;
    if (!best || score < best.score) {
      best = { element, score };
    }
  }
  return best?.element;
}

// ---- the controller ------------------------------------------------------------

const PAD_BUTTONS = { 0: 'a', 1: 'b', 2: 'x', 3: 'y', 4: 'l1', 5: 'r1', 6: 'l2', 7: 'r2', 12: 'up', 13: 'down', 14: 'left', 15: 'right' };
const PAD_STICK = 0.55;
const PAD_REPEAT_AFTER = 380;
const PAD_REPEAT_EVERY = 110;

// Calls onPress with a, b, x, y, l1, r1, l2, r2, up, down, left or right.
// Directions and the triggers repeat while held. Nothing is read while this window is not the one in
// front, so a game never plays the library behind it.
function watchController(onPress) {
  const held = new Map();
  let reading = false;

  const pressedNow = () => {
    const pressed = new Set();
    for (const pad of navigator.getGamepads()) {
      if (!pad || !pad.connected) {
        continue;
      }
      pad.buttons.forEach((button, index) => {
        if (button.pressed && PAD_BUTTONS[index]) {
          pressed.add(PAD_BUTTONS[index]);
        }
      });
      const [x = 0, y = 0] = pad.axes;
      if (Math.max(Math.abs(x), Math.abs(y)) > PAD_STICK) {
        pressed.add(Math.abs(x) > Math.abs(y) ? (x < 0 ? 'left' : 'right') : (y < 0 ? 'up' : 'down'));
      }
    }
    return pressed;
  };

  const read = (now) => {
    const inFront = document.hasFocus();
    const pressed = pressedNow();
    for (const name of [...held.keys()]) {
      if (!pressed.has(name)) {
        held.delete(name);
      }
    }
    for (const name of pressed) {
      const due = held.get(name);
      if (due === undefined) {
        // Buttons already down when the window comes forward were meant for
        // what was in front before, so they count only once let go.
        held.set(name, inFront ? now + PAD_REPEAT_AFTER : Infinity);
        if (inFront) {
          onPress(name);
        }
      } else if (now >= due && inFront && ['up', 'down', 'left', 'right', 'l2', 'r2'].includes(name)) {
        held.set(name, now + PAD_REPEAT_EVERY);
        onPress(name);
      }
    }
    reading = [...navigator.getGamepads()].some((pad) => pad?.connected);
    if (reading) {
      requestAnimationFrame(read);
    }
  };

  window.addEventListener('gamepadconnected', () => {
    if (!reading) {
      reading = true;
      requestAnimationFrame(read);
    }
  });
}
