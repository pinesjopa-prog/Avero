'use strict';
const $ = (id) => document.getElementById(id);

const BROWSER_DEFAULTS = { mode: 'system', accent: '#5b6cff' };
const UI_DEFAULTS = {
  ntpShowGreeting: false,
  ntpShowClock: true,
  ntpShowDate: true,
  ntpShowSearch: true,
  ntpShowShortcuts: true,
  ntpClockFormat: '24',
  ntpClockSeconds: false,
  ntpClockSize: 'md',
  ntpSearchEngine: 'ddg',
  ntpTileSize: 'normal',
  ntpRadius: 'round',
  ntpGlass: true,
  ntpBgDim: 0,
  ntpBgBlur: 0,
  ntpVecPattern: 'none',
  ntpVecOpacity: 35,
  ntpVecDensity: 2,
  ntpVecColor: 'accent',
  ntpVecAnimate: true,
  ntpVecInteractive: true,
};

const SEARCH_ENGINES = {
  ddg: { action: 'https://duckduckgo.com/', param: 'q', placeholder: 'Поиск DuckDuckGo' },
  yandex: { action: 'https://yandex.ru/search/', param: 'text', placeholder: 'Поиск Яндекс' },
  google: { action: 'https://www.google.com/search', param: 'q', placeholder: 'Поиск Google' },
  startpage: { action: 'https://www.startpage.com/sp/search', param: 'query', placeholder: 'Поиск Startpage' },
  brave: { action: 'https://search.brave.com/search', param: 'q', placeholder: 'Поиск Brave' },
};

const DEFAULT_SHORTCUTS = [
  { title: 'YouTube', url: 'https://www.youtube.com/' },
  { title: 'GitHub', url: 'https://github.com/' },
  { title: 'Telegram', url: 'https://web.telegram.org/' },
  { title: 'Кинопоиск', url: 'https://www.kinopoisk.ru/' },
];
const MAX_SHORTCUTS = 12;

let browserSettings = { ...BROWSER_DEFAULTS };
let economy = null;
let privacy = null;
let clockPrefs = { format: '24', seconds: false };
const vectorRenderer = new AveroVectorRenderer($('vector-layer'));

// ---------- Связь с браузером (avero://settings) ----------
async function callBrowser(path, body) {
  const r = await fetch(`avero://settings/${path}`, {
    method: 'POST',
    headers: {
      'Content-Type': 'application/json',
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
  statusTimer = setTimeout(() => { $('status').textContent = ''; }, 2000);
}

function check(container, value) {
  for (const b of container.querySelectorAll('[data-value]')) {
    b.setAttribute('aria-checked', String(b.dataset.value === String(value)));
  }
}

// ---------- Часы, дата и приветствие ----------
function getGreeting(h) {
  if (h >= 5 && h < 12) return 'Доброе утро';
  if (h >= 12 && h < 18) return 'Добрый день';
  if (h >= 18 && h < 23) return 'Добрый вечер';
  return 'Доброй ночи';
}

function tick() {
  const d = new Date();
  $('greeting').textContent = getGreeting(d.getHours());
  const opts = {
    hour: '2-digit',
    minute: '2-digit',
    hour12: clockPrefs.format === '12',
  };
  if (clockPrefs.seconds) opts.second = '2-digit';
  $('clock').textContent = d.toLocaleTimeString('ru-RU', opts);
  const s = d.toLocaleDateString('ru-RU', { weekday: 'long', day: 'numeric', month: 'long' });
  $('date').textContent = s.charAt(0).toUpperCase() + s.slice(1);
}
tick();
setInterval(tick, 1000);

// ---------- Фон, размытие и затемнение ----------
async function applyBackground() {
  const data = await chrome.storage.local.get(['ntpBackground', 'ntpImage', 'ntpBgDim', 'ntpBgBlur']);
  const ntpBackground = data.ntpBackground ?? 'none';
  const ntpImage = data.ntpImage;
  const dim = Number(data.ntpBgDim ?? 0);
  const blur = Number(data.ntpBgBlur ?? 0);

  let css = '';
  let dark = false;
  if (ntpBackground === 'image' && ntpImage) {
    css = `url("${ntpImage}")`;
    dark = true;
  } else {
    const preset = AVERO_BACKGROUNDS.find((b) => b.id === ntpBackground);
    css = preset ? preset.css : '';
    dark = AVERO_DARK_BACKGROUNDS.has(ntpBackground);
  }

  const bgLayer = $('bg-layer');
  bgLayer.style.backgroundImage = css.startsWith('url(') || css.startsWith('linear-gradient(') ? css : '';
  bgLayer.style.backgroundColor = css && !bgLayer.style.backgroundImage ? css : '';
  bgLayer.style.filter = blur > 0 ? `blur(${blur}px)` : '';

  $('bg-dim').style.opacity = String(Math.max(0, Math.min(60, dim)) / 100);
  document.body.classList.toggle('on-dark', dark || dim >= 30);
  $('bg-clear-img').hidden = !ntpImage;
  // Перерисовать векторный узор если сменился светлый/тёмный режим фона
  if (vectorRenderer.opts.pattern !== 'none' && !vectorRenderer.opts.animate) {
    vectorRenderer.drawFrame(vectorRenderer.time);
  }
}

async function renderBackgrounds() {
  const { ntpBackground = 'none', ntpImage } = await chrome.storage.local.get(['ntpBackground', 'ntpImage']);
  const box = $('background');
  box.replaceChildren();
  const add = (id, title, css, cls) => {
    const b = document.createElement('button');
    b.type = 'button';
    b.dataset.value = id;
    b.title = title;
    b.setAttribute('role', 'radio');
    if (cls) b.className = cls;
    if (css) b.style.background = css;
    b.addEventListener('click', async () => {
      await chrome.storage.local.set({ ntpBackground: id });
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
    status('Картинка установлена');
  } catch {
    status('Не удалось открыть картинку');
  }
  e.target.value = '';
});

$('bg-clear-img').addEventListener('click', async () => {
  await chrome.storage.local.remove(['ntpImage']);
  await chrome.storage.local.set({ ntpBackground: 'none' });
  status('Картинка убрана');
});

// ---------- Векторные узоры (UI) ----------
const VEC_ICONS = {
  none: '<line x1="6" y1="18" x2="28" y2="6" stroke="currentColor" stroke-width="1.6" opacity=".5"/>',
  web: '<path d="M2 2 L32 2 M2 2 L2 22 M2 2 L24 22 M2 2 L32 13 M11 2 Q9 8 2 10 M21 2 Q18 14 2 19" fill="none" stroke="currentColor" stroke-width="1.4"/>',
  constellation: '<path d="M5 18 L14 7 L25 14 L30 5 M14 7 L21 19" fill="none" stroke="currentColor" stroke-width="1.2"/><circle cx="5" cy="18" r="2" fill="currentColor"/><circle cx="14" cy="7" r="2" fill="currentColor"/><circle cx="25" cy="14" r="2" fill="currentColor"/><circle cx="30" cy="5" r="1.8" fill="currentColor"/><circle cx="21" cy="19" r="1.8" fill="currentColor"/>',
  hex: '<polygon points="10,4 16,4 19,9 16,14 10,14 7,9" fill="none" stroke="currentColor" stroke-width="1.3"/><polygon points="19,9 25,9 28,14 25,19 19,19 16,14" fill="none" stroke="currentColor" stroke-width="1.3"/>',
  waves: '<path d="M2 8 Q9 2 17 8 T32 8 M2 16 Q9 10 17 16 T32 16" fill="none" stroke="currentColor" stroke-width="1.5"/>',
  circuit: '<path d="M3 7 H14 L18 11 H29 M6 18 H17 L21 14" fill="none" stroke="currentColor" stroke-width="1.4"/><circle cx="3" cy="7" r="2" fill="currentColor"/><circle cx="30" cy="11" r="2" fill="none" stroke="currentColor" stroke-width="1.3"/><circle cx="6" cy="18" r="2" fill="currentColor"/>',
  topo: '<ellipse cx="17" cy="12" rx="13" ry="8" fill="none" stroke="currentColor" stroke-width="1.2"/><ellipse cx="16" cy="12" rx="8" ry="5" fill="none" stroke="currentColor" stroke-width="1.2"/><ellipse cx="15" cy="12" rx="3.5" ry="2.2" fill="none" stroke="currentColor" stroke-width="1.2"/>',
};

function buildVectorPicker() {
  const box = $('vec-pattern');
  box.replaceChildren();
  for (const p of AVERO_VECTOR_PATTERNS) {
    const b = document.createElement('button');
    b.type = 'button';
    b.className = 'vec-card';
    b.dataset.value = p.id;
    b.setAttribute('role', 'radio');
    b.innerHTML = `<svg viewBox="0 0 34 24" aria-hidden="true">${VEC_ICONS[p.id] || ''}</svg>`;
    const lbl = document.createElement('span');
    lbl.textContent = p.title;
    b.append(lbl);
    b.addEventListener('click', () => chrome.storage.local.set({ ntpVecPattern: p.id }));
    box.append(b);
  }
}

// ---------- Применение всех настроек новой вкладки ----------
async function applyUiOptions() {
  const opts = await chrome.storage.local.get(Object.keys(UI_DEFAULTS));
  const v = (k) => (opts[k] !== undefined ? opts[k] : UI_DEFAULTS[k]);

  $('greeting').hidden = !v('ntpShowGreeting');
  $('clock').hidden = !v('ntpShowClock');
  $('date').hidden = !v('ntpShowDate');
  $('search-form').hidden = !v('ntpShowSearch');
  $('shortcuts').hidden = !v('ntpShowShortcuts');

  $('opt-greeting').checked = v('ntpShowGreeting');
  $('opt-clock').checked = v('ntpShowClock');
  $('opt-date').checked = v('ntpShowDate');
  $('opt-search').checked = v('ntpShowSearch');
  $('opt-shortcuts').checked = v('ntpShowShortcuts');

  // Часы
  clockPrefs = { format: v('ntpClockFormat'), seconds: v('ntpClockSeconds') };
  check($('opt-clock-fmt'), clockPrefs.format);
  $('opt-clock-sec').checked = clockPrefs.seconds;
  const cSize = v('ntpClockSize');
  document.body.classList.toggle('clock-sm', cSize === 'sm');
  document.body.classList.toggle('clock-lg', cSize === 'lg');
  check($('opt-clock-size'), cSize);
  tick();

  // Поисковик
  const engKey = SEARCH_ENGINES[v('ntpSearchEngine')] ? v('ntpSearchEngine') : 'ddg';
  const eng = SEARCH_ENGINES[engKey];
  $('search-form').action = eng.action;
  $('search-input').name = eng.param;
  $('search-input').placeholder = eng.placeholder;
  $('opt-engine').value = engKey;

  // Плитки, скругления, стекло
  const tSize = v('ntpTileSize');
  document.body.classList.toggle('tiles-compact', tSize === 'compact');
  document.body.classList.toggle('tiles-large', tSize === 'large');
  check($('opt-tile-size'), tSize);

  const rad = v('ntpRadius');
  document.body.classList.toggle('radius-soft', rad === 'soft');
  document.body.classList.toggle('radius-sharp', rad === 'sharp');
  check($('opt-radius'), rad);

  const glass = Boolean(v('ntpGlass'));
  document.body.classList.toggle('glass', glass);
  $('opt-glass').checked = glass;

  // Фон (слайдеры)
  const dim = Number(v('ntpBgDim'));
  const blur = Number(v('ntpBgBlur'));
  $('opt-dim').value = String(dim);
  $('opt-dim-val').textContent = `${dim}%`;
  $('opt-blur').value = String(blur);
  $('opt-blur-val').textContent = `${blur} px`;

  // Векторный узор
  const vecPat = v('ntpVecPattern');
  const vecOp = Number(v('ntpVecOpacity'));
  const vecDen = Number(v('ntpVecDensity'));
  const vecCol = v('ntpVecColor');
  const vecAnim = Boolean(v('ntpVecAnimate'));
  const vecInter = Boolean(v('ntpVecInteractive'));

  check($('vec-pattern'), vecPat);
  $('vec-options').hidden = vecPat === 'none';
  $('vec-opacity').value = String(vecOp);
  $('vec-opacity-val').textContent = `${vecOp}%`;
  check($('vec-density'), String(vecDen));
  check($('vec-color'), vecCol);
  $('vec-animate').checked = vecAnim;
  $('vec-interactive').checked = vecInter;

  vectorRenderer.configure({
    pattern: vecPat,
    opacity: vecOp,
    density: vecDen,
    colorMode: vecCol,
    animate: vecAnim,
    interactive: vecInter,
  });
}

// ---------- Тема и цвет окна (C++ avero://settings) ----------
async function setBrowser(patch) {
  try {
    const { mode, accent } = { ...browserSettings, ...patch };
    browserSettings = await callBrowser('set', { mode, accent });
    renderBrowser();
    status(browserSettings.restart_required ? 'Нужен перезапуск Avero' : 'Сохранено');
  } catch {
    status('Не удалось сохранить');
  }
}

function renderBrowser() {
  $('restart').hidden = !browserSettings.restart_required;
  check($('mode'), browserSettings.mode);
  const known = AVERO_ACCENTS.some((a) => a.value === browserSettings.accent);
  check($('accent'), known ? browserSettings.accent : 'custom');
  $('accent-custom-dot').style.background = known ? '' : browserSettings.accent;
}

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
    b.type = 'button';
    b.dataset.value = a.value;
    b.title = a.title;
    b.setAttribute('role', 'radio');
    b.style.background = a.value;
    b.addEventListener('click', () => setBrowser({ accent: a.value }));
    $('accent').append(b);
  }
  const custom = document.createElement('button');
  custom.type = 'button';
  custom.className = 'custom';
  custom.dataset.value = 'custom';
  custom.title = 'Свой цвет';
  custom.setAttribute('role', 'radio');
  const dot = document.createElement('span');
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

// ---------- Шрифт страниц (chrome.fontSettings) ----------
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
  if (!chrome.fontSettings) return;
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
$('font-force').addEventListener('change', async (e) => {
  await chrome.storage.local.set({ fontForce: e.target.checked });
  status(e.target.checked ? 'Сохранено — обновите сайты' : 'Сохранено');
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

// ---------- Экономия (avero://settings/economy) ----------
function renderEconomy() {
  $('economy').hidden = !economy;
  if (!economy) return;
  $('eco-sleep').checked = economy.sleep;
  $('eco-sleep-options').hidden = !economy.sleep;
  check($('eco-level'), String(economy.level));
  $('eco-hover').checked = economy.hover_memory;
  $('eco-battery').value = String(Math.min(economy.battery, 2));
  const list = $('eco-exceptions');
  list.replaceChildren();
  for (const site of economy.exceptions) {
    const li = document.createElement('li');
    li.textContent = site;
    const del = document.createElement('button');
    del.type = 'button';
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

function siteOf(text) {
  let s = text.trim().toLowerCase().replace(/^https?:\/\//, '').split(/[/?#]/)[0];
  if (s.startsWith('www.')) s = s.slice(4);
  return /^[a-z0-9.*:_\[\]-]+$/.test(s) && s.length <= 253 ? s : '';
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
  if (!site) { status('Адрес вида site.ru'); return; }
  if (economy && economy.exceptions.includes(site)) { status('Уже в списке'); return; }
  setEconomy({ exceptions: [...(economy ? economy.exceptions : []), site] });
  $('eco-site').value = '';
});

// ---------- Приватность (avero://settings/privacy) ----------
function renderPrivacy() {
  if (!privacy) return;
  $('priv-strip').checked = Boolean(privacy.strip_tracking);
  $('priv-https').checked = Boolean(privacy.https_only);
  $('priv-doh').checked = Boolean(privacy.doh_enabled);
  $('priv-cookies').checked = Boolean(privacy.block_third_party_cookies);
  $('priv-webrtc').checked = Boolean(privacy.webrtc_protect_ip);
  $('priv-sandbox').checked = Boolean(privacy.block_privacy_sandbox);
  $('priv-dnt').checked = Boolean(privacy.do_not_track);
  $('priv-stripped-count').textContent = String(Number(privacy.stripped_count) || 0);
}

async function setPrivacy(patch) {
  try {
    privacy = await callBrowser('privacy', patch);
    renderPrivacy();
    status('Сохранено');
  } catch {
    status('Не удалось сохранить');
  }
}

$('priv-strip').addEventListener('change', (e) => setPrivacy({ strip_tracking: e.target.checked }));
$('priv-https').addEventListener('change', (e) => setPrivacy({ https_only: e.target.checked }));
$('priv-doh').addEventListener('change', (e) => setPrivacy({ doh_enabled: e.target.checked }));
$('priv-cookies').addEventListener('change', (e) => setPrivacy({ block_third_party_cookies: e.target.checked }));
$('priv-webrtc').addEventListener('change', (e) => setPrivacy({ webrtc_protect_ip: e.target.checked }));
$('priv-sandbox').addEventListener('change', (e) => setPrivacy({ block_privacy_sandbox: e.target.checked }));
$('priv-dnt').addEventListener('change', (e) => setPrivacy({ do_not_track: e.target.checked }));

// ---------- Быстрые плитки сайтов ----------
function normalizeUrl(raw) {
  let s = raw.trim();
  if (!s) return '';
  if (!/^https?:\/\//i.test(s)) s = 'https://' + s;
  try {
    const u = new URL(s);
    if (u.protocol !== 'http:' && u.protocol !== 'https:') return '';
    return u.href;
  } catch {
    return '';
  }
}

async function getShortcuts() {
  const { ntpShortcuts } = await chrome.storage.local.get(['ntpShortcuts']);
  return Array.isArray(ntpShortcuts) ? ntpShortcuts : DEFAULT_SHORTCUTS;
}

async function renderShortcuts() {
  const list = await getShortcuts();
  const box = $('shortcuts');
  box.replaceChildren();

  list.forEach((item, idx) => {
    const a = document.createElement('a');
    a.className = 'tile';
    a.href = item.url;
    a.title = `${item.title} — ${item.url}`;

    const iconBox = document.createElement('span');
    iconBox.className = 'tile-icon';
    const letter = (item.title || '?').trim().charAt(0).toUpperCase() || '?';
    try {
      const origin = new URL(item.url).origin;
      const img = document.createElement('img');
      img.alt = '';
      img.src = `${origin}/favicon.ico`;
      img.onerror = () => { iconBox.textContent = letter; };
      iconBox.append(img);
    } catch {
      iconBox.textContent = letter;
    }

    const title = document.createElement('span');
    title.className = 'tile-title';
    title.textContent = item.title;

    const del = document.createElement('button');
    del.type = 'button';
    del.className = 'tile-del';
    del.textContent = '×';
    del.title = `Убрать ${item.title}`;
    del.addEventListener('click', async (e) => {
      e.preventDefault();
      e.stopPropagation();
      const next = (await getShortcuts()).filter((_, i) => i !== idx);
      await chrome.storage.local.set({ ntpShortcuts: next });
    });

    a.append(iconBox, title, del);
    box.append(a);
  });

  if (list.length < MAX_SHORTCUTS) {
    const add = document.createElement('button');
    add.type = 'button';
    add.className = 'tile tile-add';
    add.title = 'Добавить быструю плитку';
    const plus = document.createElement('span');
    plus.className = 'tile-icon';
    plus.textContent = '+';
    const lbl = document.createElement('span');
    lbl.className = 'tile-title';
    lbl.textContent = 'Добавить';
    add.append(plus, lbl);
    add.addEventListener('click', openAddModal);
    box.append(add);
  }
}

function openAddModal() {
  $('sc-title').value = '';
  $('sc-url').value = '';
  $('sc-modal').hidden = false;
  $('sc-title').focus();
}

function closeAddModal() {
  $('sc-modal').hidden = true;
}

$('sc-cancel').addEventListener('click', closeAddModal);
$('sc-modal').addEventListener('click', (e) => {
  if (e.target === $('sc-modal')) closeAddModal();
});
$('sc-form').addEventListener('submit', async (e) => {
  e.preventDefault();
  const url = normalizeUrl($('sc-url').value);
  if (!url) {
    $('sc-url').focus();
    return;
  }
  const title = $('sc-title').value.trim() || new URL(url).hostname.replace(/^www\./, '');
  const list = await getShortcuts();
  if (list.length < MAX_SHORTCUTS) {
    await chrome.storage.local.set({ ntpShortcuts: [...list, { title, url }] });
  }
  closeAddModal();
});

// ---------- Панель настройки интерфейса и вкладки ----------
function setPanelOpen(open) {
  $('ui-panel').hidden = !open;
  $('ui-btn').setAttribute('aria-expanded', String(open));
}

function switchTab(tabName) {
  for (const btn of document.querySelectorAll('.ui-tabs [role="tab"]')) {
    btn.setAttribute('aria-selected', String(btn.dataset.tab === tabName));
  }
  for (const pane of document.querySelectorAll('.ui-tab-pane')) {
    pane.hidden = pane.dataset.pane !== tabName;
  }
}

for (const btn of document.querySelectorAll('.ui-tabs [role="tab"]')) {
  btn.addEventListener('click', () => switchTab(btn.dataset.tab));
}

$('ui-btn').addEventListener('click', () => setPanelOpen($('ui-panel').hidden));
$('ui-close').addEventListener('click', () => setPanelOpen(false));
document.addEventListener('click', (e) => {
  if ($('ui-panel').hidden) return;
  if (!$('ui-panel').contains(e.target) && !$('ui-btn').contains(e.target)) {
    setPanelOpen(false);
  }
});
document.addEventListener('keydown', (e) => {
  if (e.key === 'Escape') {
    setPanelOpen(false);
    closeAddModal();
  }
});

// Обработчики элементов новой вкладки и узоров
$('opt-greeting').addEventListener('change', (e) => chrome.storage.local.set({ ntpShowGreeting: e.target.checked }));
$('opt-clock').addEventListener('change', (e) => chrome.storage.local.set({ ntpShowClock: e.target.checked }));
$('opt-date').addEventListener('change', (e) => chrome.storage.local.set({ ntpShowDate: e.target.checked }));
$('opt-search').addEventListener('change', (e) => chrome.storage.local.set({ ntpShowSearch: e.target.checked }));
$('opt-shortcuts').addEventListener('change', (e) => chrome.storage.local.set({ ntpShowShortcuts: e.target.checked }));
$('opt-clock-sec').addEventListener('change', (e) => chrome.storage.local.set({ ntpClockSeconds: e.target.checked }));
$('opt-engine').addEventListener('change', (e) => chrome.storage.local.set({ ntpSearchEngine: e.target.value }));
$('opt-glass').addEventListener('change', (e) => chrome.storage.local.set({ ntpGlass: e.target.checked }));

for (const b of $('opt-clock-fmt').querySelectorAll('button')) {
  b.addEventListener('click', () => chrome.storage.local.set({ ntpClockFormat: b.dataset.value }));
}
for (const b of $('opt-clock-size').querySelectorAll('button')) {
  b.addEventListener('click', () => chrome.storage.local.set({ ntpClockSize: b.dataset.value }));
}
for (const b of $('opt-tile-size').querySelectorAll('button')) {
  b.addEventListener('click', () => chrome.storage.local.set({ ntpTileSize: b.dataset.value }));
}
for (const b of $('opt-radius').querySelectorAll('button')) {
  b.addEventListener('click', () => chrome.storage.local.set({ ntpRadius: b.dataset.value }));
}

$('opt-dim').addEventListener('input', (e) => {
  const v = Number(e.target.value);
  $('opt-dim-val').textContent = `${v}%`;
  chrome.storage.local.set({ ntpBgDim: v });
});
$('opt-blur').addEventListener('input', (e) => {
  const v = Number(e.target.value);
  $('opt-blur-val').textContent = `${v} px`;
  chrome.storage.local.set({ ntpBgBlur: v });
});

$('vec-opacity').addEventListener('input', (e) => {
  const v = Number(e.target.value);
  $('vec-opacity-val').textContent = `${v}%`;
  chrome.storage.local.set({ ntpVecOpacity: v });
});
for (const b of $('vec-density').querySelectorAll('button')) {
  b.addEventListener('click', () => chrome.storage.local.set({ ntpVecDensity: Number(b.dataset.value) }));
}
for (const b of $('vec-color').querySelectorAll('button')) {
  b.addEventListener('click', () => chrome.storage.local.set({ ntpVecColor: b.dataset.value }));
}
$('vec-animate').addEventListener('change', (e) => chrome.storage.local.set({ ntpVecAnimate: e.target.checked }));
$('vec-interactive').addEventListener('change', (e) => chrome.storage.local.set({ ntpVecInteractive: e.target.checked }));

// Полный сброс
$('ui-reset').addEventListener('click', async () => {
  await setBrowser(BROWSER_DEFAULTS);
  if (economy) await setEconomy({ sleep: true, level: 1, hover_memory: true, battery: 1 });
  if (privacy) {
    await setPrivacy({
      strip_tracking: true,
      https_only: true,
      block_third_party_cookies: true,
      webrtc_protect_ip: true,
      block_privacy_sandbox: true,
      doh_enabled: true,
      do_not_track: true,
    });
  }
  await chrome.storage.local.set({ ...UI_DEFAULTS });
  await chrome.storage.local.remove(['ntpShortcuts', 'ntpBackground', 'ntpImage', 'fontFamily', 'fontSize', 'fontForce']);
  if (chrome.fontSettings) {
    await setPageFont('');
    await chrome.fontSettings.clearDefaultFontSize();
  }
  $('font').value = '';
  $('font-force').checked = false;
  $('font-size').value = 16;
  $('font-size-value').textContent = '16 px';
  status('Все настройки сброшены');
});

// ---------- Синхронизация и запуск ----------
chrome.storage.onChanged.addListener((changes, area) => {
  if (area !== 'local') return;
  if (changes.ntpBackground || changes.ntpImage || changes.ntpBgDim || changes.ntpBgBlur) {
    applyBackground();
    renderBackgrounds();
  }
  if (Object.keys(UI_DEFAULTS).some((k) => k in changes)) {
    applyUiOptions();
  }
  if (changes.ntpShortcuts) {
    renderShortcuts();
  }
});

buildAccents();
buildVectorPicker();
renderBrowser();
renderEconomy();
renderBackgrounds();
renderFonts();
applyBackground();
applyUiOptions();
renderShortcuts();

if (location.hash.startsWith('#ui')) {
  setPanelOpen(true);
  const parts = location.hash.split(':');
  if (parts[1]) switchTab(parts[1]);
}

// Цвета страницы — как у окна Avero (тема «в один цвет»).
averoApplyPalette({
  '--bg': 'base',
  '--surface': 'field',
  '--surface-hover': averoMix(10),
  '--text': 'text',
  '--muted': 'muted',
  '--accent': 'icon',
  '--border': averoMix(14),
}).then((state) => {
  if (state) {
    browserSettings = state;
    renderBrowser();
    economy = state.economy && 'sleep' in state.economy ? state.economy : null;
    renderEconomy();
    privacy = state.privacy && 'strip_tracking' in state.privacy ? state.privacy : null;
    renderPrivacy();
    if (vectorRenderer.opts.pattern !== 'none' && !vectorRenderer.opts.animate) {
      vectorRenderer.drawFrame(vectorRenderer.time);
    }
  }
});
