'use strict';
// Цвета темы Avero «в один цвет» для страниц Avero (новая вкладка, настройки).
// Браузер отдаёт палитру текущего запуска через avero://settings/get.
// Последняя палитра хранится в localStorage — чтобы страница не мигала.
const AVERO_PALETTE_KEY = 'averoPalette';

function averoSetVars(palette, map) {
  if (!palette) return;
  const root = document.documentElement.style;
  for (const [cssVar, value] of Object.entries(map)) {
    root.setProperty(cssVar, typeof value === 'function' ? value(palette) : palette[value]);
  }
}

function averoApplyPalette(map) {
  try { averoSetVars(JSON.parse(localStorage.getItem(AVERO_PALETTE_KEY)), map); } catch {}
  return fetch('avero://settings/get', {
    method: 'POST',
    headers: {
      'Content-Type': 'application/json',
      'X-Avero-Token': typeof AVERO_TOKEN === 'string' ? AVERO_TOKEN : '',
    },
    body: '',
  }).then((r) => (r.ok ? r.json() : null)).then((state) => {
    if (state && state.palette) {
      averoSetVars(state.palette, map);
      try { localStorage.setItem(AVERO_PALETTE_KEY, JSON.stringify(state.palette)); } catch {}
    }
    return state;
  }).catch(() => null);
}

// Смешивание цвета с текстом (для рамок и подсветки).
const averoMix = (pct) => (p) => `color-mix(in srgb, ${p.text} ${pct}%, ${p.base})`;
