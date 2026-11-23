'use strict';
// Окно настроек Avero.
//  • Тема и цвет окна — применяет браузер (C++) через avero://settings.
//  • Фон новой вкладки — chrome.storage (его читает newtab.js).
//  • Шрифт страниц — chrome.fontSettings.

const $ = (id) => document.getElementById(id);
const DEFAULTS = { mode: 'system', accent: '#5b6cff' };
let browserSettings = { ...DEFAULTS };

// ---------- Связь с браузером ----------
async function callBrowser(path, body) {
  const r = await fetch(`avero://settings/${path}`, {
    method: 'POST',
    headers: {
      'Content-Type': 'application/json',
      // Ключ этого запуска браузера (token.js) — по нему браузер узнаёт Avero.
      'X-Avero-Token': typeof AVERO_TOKEN === 'string' ? AVERO_TOKEN : '',
    },
    body: body ? JSON.stringify(body) : '',
  });
  if (!r.ok) throw new Error(`HTTP ${r.status}`);
  return r.json();
}

let statusTimer;
function status(text) {
  $('status').textContent = text;
  clearTimeout(statusTimer);
  statusTimer = setTimeout(() => { $('status').textContent = ''; }, 1800);
}

async function setBrowser(patch) {
  try {
    browserSettings = await callBrowser('set', { ...browserSettings, ...patch });
    renderBrowser();
    status('Сохранено');
  } catch (e) {
    status('Не удалось сохранить');
  }
}

// ---------- Тема и цвет ----------
function check(container, value) {
  for (const b of container.querySelectorAll('[data-value]')) {
    b.setAttribute('aria-checked', String(b.dataset.value === value));
  }
}

function renderBrowser() {
  check($('mode'), browserSettings.mode);
  const known = AVERO_ACCENTS.some((a) => a.value === browserSettings.accent);
  check($('accent'), known ? browserSettings.accent : 'custom');
  $('accent-custom').value = browserSettings.accent;
}

function buildAccents() {
  for (const a of AVERO_ACCENTS) {
    const b = document.createElement('button');
    b.dataset.value = a.value;
    b.title = a.title;
    b.setAttribute('role', 'radio');
    b.style.background = a.value;
    b.addEventListener('click', () => setBrowser({ accent: a.value }));
    $('accent').append(b);
  }
  const custom = document.createElement('button');
  custom.className = 'custom';
  custom.dataset.value = 'custom';
  custom.title = 'Свой цвет';
  custom.setAttribute('role', 'radio');
  const input = document.createElement('input');
  input.type = 'color';
  input.id = 'accent-custom';
  input.addEventListener('change', () => setBrowser({ accent: input.value }));
  custom.append(input);
  $('accent').append(custom);
}

for (const b of $('mode').querySelectorAll('button')) {
  b.addEventListener('click', () => setBrowser({ mode: b.dataset.value }));
}

// ---------- Фон новой вкладки ----------
async function renderBackgrounds() {
  const { ntpBackground = 'none', ntpImage } = await chrome.storage.local.get(['ntpBackground', 'ntpImage']);
  const box = $('background');
  box.replaceChildren();
  const add = (id, title, css, cls) => {
    const b = document.createElement('button');
    b.dataset.value = id;
    b.title = title;
    b.setAttribute('role', 'radio');
    if (cls) b.className = cls;
    if (css) b.style.background = css;
    b.addEventListener('click', async () => {
      await chrome.storage.local.set({ ntpBackground: id });
      renderBackgrounds();
      status('Сохранено');
    });
    box.append(b);
  };
  for (const bg of AVERO_BACKGROUNDS) add(bg.id, bg.title, bg.css, bg.id === 'none' ? 'none' : '');
  if (ntpImage) {
    add('image', 'Своя картинка', '', 'image');
    box.lastChild.style.backgroundImage = `url("${ntpImage}")`;
  }
  check(box, ntpBackground);
}

// Уменьшаем картинку до размера экрана, чтобы новая вкладка открывалась быстро.
function loadImage(file) {
  return new Promise((resolve, reject) => {
    const img = new Image();
    img.onload = () => {
      const scale = Math.min(1, 2560 / Math.max(img.width, img.height));
      const canvas = document.createElement('canvas');
      canvas.width = Math.round(img.width * scale);
      canvas.height = Math.round(img.height * scale);
      canvas.getContext('2d').drawImage(img, 0, 0, canvas.width, canvas.height);
      URL.revokeObjectURL(img.src);
      resolve(canvas.toDataURL('image/jpeg', 0.88));
    };
    img.onerror = () => reject(new Error('не картинка'));
    img.src = URL.createObjectURL(file);
  });
}

$('bg-file').addEventListener('change', async (e) => {
  const file = e.target.files[0];
  if (!file) return;
  try {
    const dataUrl = await loadImage(file);
    await chrome.storage.local.set({ ntpImage: dataUrl, ntpBackground: 'image' });
    renderBackgrounds();
    status('Сохранено');
  } catch {
    status('Не удалось открыть картинку');
  }
  e.target.value = '';
});

// ---------- Шрифт страниц ----------
const SCRIPT = 'Zyyy'; // шрифт для всех алфавитов
const FAMILIES = ['standard', 'sansserif'];

async function renderFonts() {
  const fonts = await chrome.fontSettings.getFontList();
  const select = $('font');
  for (const f of fonts) {
    const o = document.createElement('option');
    o.value = f.fontId;
    o.textContent = f.displayName;
    select.append(o);
  }
  const { fontFamily = '', fontSize = 16 } = await chrome.storage.local.get(['fontFamily', 'fontSize']);
  select.value = fontFamily;
  $('font-size').value = fontSize;
  $('font-size-value').textContent = `${fontSize} px`;
}

$('font').addEventListener('change', async (e) => {
  const fontId = e.target.value;
  for (const genericFamily of FAMILIES) {
    if (fontId) await chrome.fontSettings.setFont({ genericFamily, script: SCRIPT, fontId });
    else await chrome.fontSettings.clearFont({ genericFamily, script: SCRIPT });
  }
  await chrome.storage.local.set({ fontFamily: fontId });
  status('Сохранено');
});

$('font-size').addEventListener('input', (e) => {
  $('font-size-value').textContent = `${e.target.value} px`;
});
$('font-size').addEventListener('change', async (e) => {
  const pixelSize = Number(e.target.value);
  if (pixelSize === 16) await chrome.fontSettings.clearDefaultFontSize();
  else await chrome.fontSettings.setDefaultFontSize({ pixelSize });
  await chrome.storage.local.set({ fontSize: pixelSize });
  status('Сохранено');
});

// ---------- Сброс ----------
$('reset').addEventListener('click', async () => {
  await setBrowser(DEFAULTS);
  await chrome.storage.local.remove(['ntpBackground', 'ntpImage', 'fontFamily', 'fontSize']);
  for (const genericFamily of FAMILIES) await chrome.fontSettings.clearFont({ genericFamily, script: SCRIPT });
  await chrome.fontSettings.clearDefaultFontSize();
  $('font').value = '';
  $('font-size').value = 16;
  $('font-size-value').textContent = '16 px';
  renderBackgrounds();
  status('Настройки сброшены');
});

// ---------- Запуск ----------
buildAccents();
renderBrowser();
callBrowser('get')
  .then((s) => { browserSettings = s; renderBrowser(); })
  .catch(() => status('Браузер не ответил'));
renderBackgrounds();
renderFonts();
