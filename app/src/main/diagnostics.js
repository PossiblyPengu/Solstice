'use strict';

// The short in-memory record of what last went wrong, for the Diagnostics
// screen. Nothing is written to disk: the list starts empty on every launch
// and keeps only the last few errors, each with its time and the part of the
// app that reported it.

const MAX_ENTRIES = 12;

const entries = [];

function record(source, message) {
  const text = String(message ?? '').replace(/\s+/g, ' ').trim();
  if (!text) {
    return;
  }
  entries.push({
    at: Date.now(),
    source: String(source || 'app'),
    text: text.slice(0, 600),
  });
  if (entries.length > MAX_ENTRIES) {
    entries.splice(0, entries.length - MAX_ENTRIES);
  }
}

function list() {
  return entries.map((entry) => ({ ...entry }));
}

module.exports = { record, list };
