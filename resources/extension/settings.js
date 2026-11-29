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
    const { mode, accent } = { ...browserSettings, ...patch };
    browserSettings = await callBrowser('set', { mode, accent });
    renderBrowser();
    status(browserSettings.restart_required ? 'Сохранено — нужен перезапуск' : 'Сохранено');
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
  $('restart').hidden = !browserSettings.restart_required;
  check($('mode'), browserSettings.mode);
  const known = AVERO_ACCENTS.some((a) => a.value === browserSettings.accent);
  check($('accent'), known ? browserSettings.accent : 'custom');
  $('accent-custom-dot').style.background = known ? '' : browserSettings.accent;
}

// ---------- Свой цвет (ползунки HSL вместо системного диалога) ----------
function hslToHex(h, s, l) {
  s /= 100; l /= 100;
  const k = (n) => (n + h / 30) % 12;
  const a = s * Math.min(l, 1 - l);
  const f = (n) => l - a * Math.max(-1, Math.min(k(n) - 3, Math.min(9 - k(n), 1)));
  return '#' + [f(0), f(8), f(4)].map((x) => Math.round(x * 255).toString(16).padStart(2, '0')).join('');
}

function hexToHsl(hex) {
  const n = parseInt(hex.slice(1), 16);
  const r = (n >> 16 & 255) / 255, g = (n >> 8 & 255) / 255, b = (n & 255) / 255;
  const max = Math.max(r, g, b), min = Math.min(r, g, b), d = max - min;
  const l = (max + min) / 2;
  const s = d === 0 ? 0 : d / (1 - Math.abs(2 * l - 1));
  let h = 0;
  if (d) h = max === r ? ((g - b) / d) % 6 : max === g ? (b - r) / d + 2 : (r - g) / d + 4;
  return [Math.round((h * 60 + 360) % 360), Math.round(s * 100), Math.round(l * 100)];
}

const HEX_RE = /^#[0-9a-f]{6}$/i;

function syncFromSliders() {
  const hex = hslToHex(+$('cc-h').value, +$('cc-s').value, +$('cc-l').value);
  $('cc-hex').value = hex;
  $('cc-preview').style.background = hex;
}

function openCustomColor() {
  const panel = $('custom-color');
  panel.hidden = !panel.hidden;
  if (panel.hidden) return;
  const [h, sat, l] = hexToHsl(HEX_RE.test(browserSettings.accent) ? browserSettings.accent : '#5b6cff');
  $('cc-h').value = h; $('cc-s').value = sat; $('cc-l').value = Math.min(85, Math.max(15, l));
  syncFromSliders();
}

for (const id of ['cc-h', 'cc-s', 'cc-l']) $(id).addEventListener('input', syncFromSliders);
$('cc-hex').addEventListener('input', () => {
  const v = $('cc-hex').value.trim();
  if (!HEX_RE.test(v)) return;
  $('cc-preview').style.background = v;
  const [h, sat, l] = hexToHsl(v);
  $('cc-h').value = h; $('cc-s').value = sat; $('cc-l').value = l;
});
$('cc-apply').addEventListener('click', () => {
  const v = $('cc-hex').value.trim().toLowerCase();
  if (HEX_RE.test(v)) setBrowser({ accent: v });
  else status('Код цвета вида #5b6cff');
});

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
  const dot = document.createElement('span');  // выбранный свой цвет
  dot.id = 'accent-custom-dot';
  custom.append(dot);
  custom.addEventListener('click', openCustomColor);
  $('accent').append(custom);
}

$('restart-btn').addEventListener('click', async () => {
  $('restart-btn').disabled = true;
  $('restart-btn').textContent = 'Перезапуск…';
  try { await callBrowser('restart'); } catch { status('Не удалось перезапустить'); }
});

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

// Во всплывающем окне выбор файла его закрывает — открываем настройки во вкладке.
const IS_PAGE = new URLSearchParams(location.search).has('page');
if (IS_PAGE) document.body.classList.add('page');
$('bg-file-label').addEventListener('click', (e) => {
  if (IS_PAGE) return;
  e.preventDefault();
  chrome.tabs.create({ url: chrome.runtime.getURL('settings.html?page=1#bg') });
  window.close();
});
$('open-ntp-ui').addEventListener('click', () => {
  chrome.tabs.create({ url: chrome.runtime.getURL('newtab.html#ui') });
  window.close();
});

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
// Шрифт задаётся для общего алфавита (Zyyy) и отдельно для кириллицы (Cyrl):
// для русских страниц Chrome берёт настройку кириллицы.
const SCRIPTS = ['Zyyy', 'Cyrl'];
const FAMILIES = ['standard', 'sansserif', 'serif'];

async function setPageFont(fontId) {
  for (const script of SCRIPTS) {
    for (const genericFamily of FAMILIES) {
      if (fontId) await chrome.fontSettings.setFont({ genericFamily, script, fontId });
      else await chrome.fontSettings.clearFont({ genericFamily, script });
    }
  }
}

async function renderFonts() {
  const fonts = await chrome.fontSettings.getFontList();
  const select = $('font');
  for (const f of fonts) {
    const o = document.createElement('option');
    o.value = f.fontId;
    o.textContent = f.displayName;
    select.append(o);
  }
  const { fontFamily = '', fontSize = 16, fontForce = false } =
    await chrome.storage.local.get(['fontFamily', 'fontSize', 'fontForce']);
  select.value = fontFamily;
  $('font-force').checked = fontForce;
  $('font-size').value = fontSize;
  $('font-size-value').textContent = `${fontSize} px`;
}

$('font').addEventListener('change', async (e) => {
  const fontId = e.target.value;
  await setPageFont(fontId);
  await chrome.storage.local.set({ fontFamily: fontId });
  status('Сохранено');
});

// «На всех сайтах»: content script force_font.js подставляет шрифт поверх стилей сайта.
$('font-force').addEventListener('change', async (e) => {
  await chrome.storage.local.set({ fontForce: e.target.checked });
  status(e.target.checked ? 'Сохранено — обновите открытые сайты' : 'Сохранено');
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

// ---------- Экономия (настройки Chrome, применяются сразу) ----------
let economy = null;

function renderEconomy() {
  $('economy').hidden = !economy;
  if (!economy) return;
  $('eco-sleep').checked = economy.sleep;
  $('eco-sleep-options').hidden = !economy.sleep;
  check($('eco-level'), String(economy.level));
  $('eco-hover').checked = economy.hover_memory;
  // 3 — «включено всегда» (можно выбрать в chrome://settings).
  $('eco-battery').value = String(Math.min(economy.battery, 2));
  const list = $('eco-exceptions');
  list.replaceChildren();
  for (const site of economy.exceptions) {
    const li = document.createElement('li');
    li.textContent = site;
    const del = document.createElement('button');
    del.textContent = '×';
    del.title = `Убрать ${site}`;
    del.addEventListener('click', () =>
      setEconomy({ exceptions: economy.exceptions.filter((s) => s !== site) }));
    li.append(del);
    list.append(li);
  }
}

async function setEconomy(patch) {
  try {
    economy = await callBrowser('economy', patch);
    renderEconomy();
    status('Сохранено');
  } catch {
    status('Не удалось сохранить');
  }
}

// "https://www.Site.ru/page" → "site.ru"
function siteOf(text) {
  let s = text.trim().toLowerCase().replace(/^https?:\/\//, '').split(/[/?#]/)[0];
  if (s.startsWith('www.')) s = s.slice(4);
  return /^[a-z0-9.*:_\[\]-]+$/.test(s) && s.length <= 253 ? s : '';
}

function addException(site) {
  if (!site) { status('Адрес сайта вида site.ru'); return; }
  if (economy.exceptions.includes(site)) { status('Уже в списке'); return; }
  setEconomy({ exceptions: [...economy.exceptions, site] });
}

$('eco-sleep').addEventListener('change', (e) => setEconomy({ sleep: e.target.checked }));
for (const b of $('eco-level').querySelectorAll('button')) {
  b.addEventListener('click', () => setEconomy({ level: Number(b.dataset.value) }));
}
$('eco-hover').addEventListener('change', (e) => setEconomy({ hover_memory: e.target.checked }));
$('eco-battery').addEventListener('change', (e) => setEconomy({ battery: Number(e.target.value) }));
$('eco-add').addEventListener('submit', (e) => {
  e.preventDefault();
  const site = siteOf($('eco-site').value);
  addException(site);
  if (site) $('eco-site').value = '';
});
// Сайт текущей вкладки (адрес открытой вкладки виден расширению Avero).
$('eco-current').addEventListener('click', async () => {
  const [tab] = await chrome.tabs.query({ active: true, lastFocusedWindow: true });
  const url = tab && tab.url && /^https?:/.test(tab.url) ? tab.url : '';
  if (!url) { status('Откройте сайт во вкладке'); return; }
  addException(siteOf(url));
});

// ---------- Сброс ----------
$('reset').addEventListener('click', async () => {
  await setBrowser(DEFAULTS);
  // Экономия — как в новом профиле (список сайтов-исключений сохраняется).
  if (economy) await setEconomy({ sleep: true, level: 1, hover_memory: true, battery: 1 });
  await chrome.storage.local.remove(['ntpBackground', 'ntpImage', 'fontFamily', 'fontSize', 'fontForce']);
  await setPageFont('');
  $('font-force').checked = false;
  await chrome.fontSettings.clearDefaultFontSize();
  $('font').value = '';
  $('font-size').value = 16;
  $('font-size-value').textContent = '16 px';
  renderBackgrounds();
  status('Настройки сброшены');
});

// ---------- Запуск ----------
// Цвета окна настроек — как у окна Avero.
averoApplyPalette({
  '--bg': 'base', '--surface': 'field', '--surface-hover': averoMix(10),
  '--text': 'text', '--muted': 'muted', '--accent': 'icon', '--border': averoMix(16),
});
buildAccents();
renderBrowser();
renderEconomy();
callBrowser('get')
  .then((s) => {
    browserSettings = s;
    renderBrowser();
    economy = s.economy && 'sleep' in s.economy ? s.economy : null;
    renderEconomy();
  })
  .catch(() => status('Браузер не ответил'));
renderBackgrounds();
renderFonts();
if (location.hash === '#bg') $('bg-file-label').scrollIntoView();
