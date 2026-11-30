'use strict';
// Нативный IPC между встроенным WebUI Avero и C++ движком (chrome.send).
// Работает напрямую без сети, CORS и расширений.
const AVERO_PALETTE_KEY = 'averoPalette';
const _averoPending = new Map();
let _averoSeq = 0;

window.__averoCallback = (id, jsonStr) => {
  const entry = _averoPending.get(id);
  if (!entry) return;
  _averoPending.delete(id);
  try {
    entry.resolve(JSON.parse(jsonStr));
  } catch (err) {
    entry.reject(err);
  }
};

function averoCallBrowser(path, body) {
  return new Promise((resolve, reject) => {
    if (typeof chrome === 'undefined' || typeof chrome.send !== 'function') {
      reject(new Error('chrome.send unavailable'));
      return;
    }
    const id = String(++_averoSeq);
    _averoPending.set(id, { resolve, reject });
    const payload = body !== undefined ? JSON.stringify(body) : '';
    try {
      chrome.send('averoCall', [id, path, payload]);
    } catch (err) {
      _averoPending.delete(id);
      reject(err);
    }
  });
}

function averoSetVars(palette, map) {
  if (!palette) return;
  const root = document.documentElement.style;
  for (const [cssVar, value] of Object.entries(map)) {
    root.setProperty(cssVar, typeof value === 'function' ? value(palette) : palette[value]);
  }
}

function averoApplyPalette(map) {
  try { averoSetVars(JSON.parse(localStorage.getItem(AVERO_PALETTE_KEY)), map); } catch {}
  return averoCallBrowser('get').then((state) => {
    if (state && state.palette) {
      averoSetVars(state.palette, map);
      try { localStorage.setItem(AVERO_PALETTE_KEY, JSON.stringify(state.palette)); } catch {}
    }
    return state;
  }).catch(() => null);
}

// Смешивание цвета с текстом (для рамок и подсветки).
const averoMix = (pct) => (p) => `color-mix(in srgb, ${p.text} ${pct}%, ${p.base})`;
