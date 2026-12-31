'use strict';
// Нативная новая вкладка Avero (WebUI, без расширений).
// Все настройки хранятся в профиле браузера через нативный C++ IPC (chrome.send).
const $ = (id) => document.getElementById(id);

const BROWSER_DEFAULTS = { mode: 'system', accent: '#5b6cff', force_dark: false };
const UI_DEFAULTS = {
  ntpShowGreeting: false,
  ntpShowClock: true,
  ntpShowDate: true,
  ntpShowSearch: true,
  ntpShowShortcuts: true,
  ntpClockFormat: '24',
  ntpClockSeconds: false,
  ntpClockSize: 'md',
  ntpClockPos: 'center',
  ntpClockStyle: 'minimal',
  ntpClockBlink: false,
  ntpClockWeek: false,
  ntpShowIp: false,
  ntpIpPos: 'bottom-left',
  ntpIpFormat: 'full',
  ntpKeepLastTab: true,
  ntpFilePreview: true,
  ntpMusicWidget: true,
  ntpMusicSmartPause: true,
  ntpNyMode: false,
  ntpNyGarland: false,
  ntpNyPrev: null,
  ntpTileSize: 'normal',
  ntpRadius: 'round',
  ntpGlass: true,
  ntpThemeSearch: true,
  ntpBackground: 'none',
  ntpBgDim: 0,
  ntpBgBlur: 0,
  ntpVecPattern: 'none',
  ntpVecOpacity: 35,
  ntpVecDensity: 2,
  ntpVecColor: 'accent',
  ntpVecAnimate: false,
  ntpVecInteractive: true,
};

const DEFAULT_SHORTCUTS = [
  { title: 'YouTube', url: 'https://www.youtube.com/' },
  { title: 'GitHub', url: 'https://github.com/' },
  { title: 'Telegram', url: 'https://web.telegram.org/' },
  { title: 'Кинопоиск', url: 'https://www.kinopoisk.ru/' },
];
const MAX_SHORTCUTS = 12;

let browserSettings = { ...BROWSER_DEFAULTS };
let uiState = { ...UI_DEFAULTS };
let bgImageData = '';
let ddgThemeQuery = '';
let averoVersion = '0.0.0';
let fontState = { fontFamily: '', fontSize: 16 };
let economy = null;
let privacy = null;
let clockPrefs = { format: '24', seconds: false, blink: false, week: false };
let ipState = { loading: false, fetched: false, ok: false, ip: '', country: '', country_code: '' };
const vectorRenderer = new AveroVectorRenderer($('vector-layer'));
const syncChannel = typeof BroadcastChannel !== 'undefined' ? new BroadcastChannel('avero-ui') : null;

// ---------- Связь с браузером (нативный C++ WebUIMessageHandler) ----------
function callBrowser(path, body) {
  return averoCallBrowser(path, body);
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

async function saveUi(patch, broadcast = true) {
  uiState = { ...uiState, ...patch };
  applyAllUi();
  try {
    const saved = await callBrowser('ui', patch);
    if (saved && typeof saved === 'object') {
      uiState = { ...UI_DEFAULTS, ...saved };
    }
    if (broadcast && syncChannel) syncChannel.postMessage({ type: 'ui', state: uiState });
  } catch {
    status('Не удалось сохранить');
  }
}

// ---------- Часы, дата и приветствие ----------
function getGreeting(h) {
  const now = new Date();
  const m = now.getMonth();
  const d = now.getDate();
  if ((m === 11 && d >= 25) || (m === 0 && d <= 10)) return 'С Новым годом!';
  if (h >= 5 && h < 12) return 'Доброе утро';
  if (h >= 12 && h < 18) return 'Добрый день';
  if (h >= 18 && h < 23) return 'Добрый вечер';
  return 'Доброй ночи';
}

function getIsoWeek(d) {
  const dt = new Date(Date.UTC(d.getFullYear(), d.getMonth(), d.getDate()));
  const day = dt.getUTCDay() || 7;
  dt.setUTCDate(dt.getUTCDate() + 4 - day);
  const yearStart = new Date(Date.UTC(dt.getUTCFullYear(), 0, 1));
  return Math.ceil((((dt - yearStart) / 86400000) + 1) / 7);
}

let clockTimer = 0;
let lastDateKey = '';

function tick() {
  const d = new Date();
  $('greeting').textContent = getGreeting(d.getHours());
  const opts = {
    hour: '2-digit',
    minute: '2-digit',
    hour12: clockPrefs.format === '12',
  };
  if (clockPrefs.seconds) opts.second = '2-digit';
  const timeStr = d.toLocaleTimeString('ru-RU', opts);
  const clockEl = $('clock');
  if (clockPrefs.blink) {
    clockEl.replaceChildren();
    const parts = timeStr.split(':');
    parts.forEach((part, idx) => {
      if (idx > 0) {
        const sep = document.createElement('span');
        sep.className = 'clk-sep';
        sep.textContent = ':';
        clockEl.append(sep);
      }
      clockEl.append(document.createTextNode(part));
    });
  } else {
    clockEl.textContent = timeStr;
  }
  const dateKey = `${d.getFullYear()}-${d.getMonth()}-${d.getDate()}-${clockPrefs.week ? 1 : 0}`;
  if (dateKey !== lastDateKey) {
    lastDateKey = dateKey;
    const s = d.toLocaleDateString('ru-RU', { weekday: 'long', day: 'numeric', month: 'long' });
    const baseDate = s.charAt(0).toUpperCase() + s.slice(1);
    $('date').textContent = clockPrefs.week ? `${baseDate} · Нед. ${getIsoWeek(d)}` : baseDate;
  }
}

function scheduleClockTick() {
  clearTimeout(clockTimer);
  clockTimer = 0;
  if (document.hidden) return;
  const now = new Date();
  const delay = clockPrefs.seconds
    ? (1000 - now.getMilliseconds() + 15)
    : ((60 - now.getSeconds()) * 1000 - now.getMilliseconds() + 50);
  clockTimer = setTimeout(() => {
    tick();
    scheduleClockTick();
  }, Math.max(200, delay));
}

document.addEventListener('visibilitychange', () => {
  if (document.hidden) {
    clearTimeout(clockTimer);
    clockTimer = 0;
  } else {
    tick();
    scheduleClockTick();
  }
});

tick();
scheduleClockTick();

// ---------- Внешний IP (только главный экран новой вкладки, через C++) ----------
function renderIpBadge() {
  const v = (k) => (uiState[k] !== undefined ? uiState[k] : UI_DEFAULTS[k]);
  const show = Boolean(v('ntpShowIp'));
  const badge = $('ip-badge');
  badge.hidden = !show;
  $('priv-show-ip').checked = show;
  $('ip-opts').hidden = !show;
  $('ip-opts-hint').hidden = show;

  const pos = String(v('ntpIpPos') || 'bottom-left');
  document.body.classList.toggle('ip-pos-bottom-left', pos === 'bottom-left');
  document.body.classList.toggle('ip-pos-top-left', pos === 'top-left');
  document.body.classList.toggle('ip-pos-top-right', pos === 'top-right');
  document.body.classList.toggle('ip-pos-under-clock', pos === 'under-clock');
  check($('opt-ip-pos'), pos);

  const fmt = String(v('ntpIpFormat') || 'full');
  document.body.classList.toggle('ip-masked', fmt === 'masked');
  check($('opt-ip-format'), fmt);

  if (!show) return;
  const dot = badge.querySelector('.ip-dot');
  if (ipState.loading) {
    dot.classList.remove('err');
    $('ip-text').textContent = 'Определяю IP…';
    return;
  }
  if (!ipState.fetched) {
    fetchPublicIp();
    return;
  }
  if (!ipState.ok || !ipState.ip) {
    dot.classList.add('err');
    $('ip-text').textContent = 'IP недоступен';
    return;
  }
  dot.classList.remove('err');
  if (fmt === 'ip') {
    $('ip-text').textContent = ipState.ip;
  } else {
    const loc = ipState.country_code || ipState.country || '';
    $('ip-text').textContent = loc ? `${ipState.ip} · ${loc}` : ipState.ip;
  }
}

async function fetchPublicIp(force = false) {
  if (ipState.loading) return;
  if (!force && ipState.fetched && ipState.ok) {
    renderIpBadge();
    return;
  }
  ipState = { ...ipState, loading: true };
  renderIpBadge();
  try {
    const res = await callBrowser('check-ip');
    if (res && res.ok && res.ip) {
      ipState = {
        loading: false,
        fetched: true,
        ok: true,
        ip: String(res.ip),
        country: String(res.country || ''),
        country_code: String(res.country_code || ''),
      };
    } else {
      ipState = { loading: false, fetched: true, ok: false, ip: '', country: '', country_code: '' };
    }
  } catch {
    ipState = { loading: false, fetched: true, ok: false, ip: '', country: '', country_code: '' };
  }
  renderIpBadge();
}

// ---------- Фон, размытие и затемнение ----------
let bgImageLumCache = { data: '', lum: 0.35 };

function measureImageLuminance(dataUrl) {
  if (!dataUrl || bgImageLumCache.data === dataUrl) return;
  bgImageLumCache = { data: dataUrl, lum: 0.35 };
  const img = new Image();
  img.onload = () => {
    try {
      const c = document.createElement('canvas');
      c.width = 24;
      c.height = 24;
      const ctx = c.getContext('2d');
      ctx.drawImage(img, 0, 0, 24, 24);
      const px = ctx.getImageData(0, 0, 24, 24).data;
      let sum = 0;
      for (let i = 0; i < px.length; i += 4) {
        sum += (0.2126 * px[i] + 0.7152 * px[i + 1] + 0.0722 * px[i + 2]) / 255;
      }
      bgImageLumCache = { data: dataUrl, lum: sum / (px.length / 4) };
      if ((uiState.ntpBackground ?? 'none') === 'image') applyBackground();
    } catch {}
  };
  img.src = dataUrl;
}

function applyBackground() {
  const ntpBackground = uiState.ntpBackground ?? 'none';
  const dim = Math.max(0, Math.min(60, Number(uiState.ntpBgDim ?? 0)));
  const blur = Number(uiState.ntpBgBlur ?? 0);

  let css = '';
  let onDark = false;
  let onLight = false;
  if (ntpBackground === 'image' && bgImageData) {
    css = `url("${bgImageData}")`;
    measureImageLuminance(bgImageData);
    const effLum = bgImageLumCache.lum * (1 - dim / 100);
    if (effLum > 0.56) onLight = true;
    else onDark = true;
  } else {
    const preset = AVERO_BACKGROUNDS.find((b) => b.id === ntpBackground);
    css = preset ? preset.css : '';
    if (AVERO_DARK_BACKGROUNDS.has(ntpBackground) || dim >= 30) {
      onDark = true;
    } else if (AVERO_LIGHT_BACKGROUNDS.has(ntpBackground)) {
      onLight = true;
    }
  }

  const bgLayer = $('bg-layer');
  bgLayer.style.backgroundImage = css.startsWith('url(') || css.startsWith('linear-gradient(') ? css : '';
  bgLayer.style.backgroundColor = css && !bgLayer.style.backgroundImage ? css : '';
  bgLayer.style.filter = blur > 0 ? `blur(${blur}px)` : '';

  $('bg-dim').style.opacity = String(dim / 100);
  document.body.classList.toggle('on-dark', onDark);
  document.body.classList.toggle('on-light', onLight);
  $('bg-clear-img').hidden = !bgImageData;
  vectorRenderer.refreshColor();
  if (vectorRenderer.opts.pattern !== 'none' && !vectorRenderer.opts.animate) {
    vectorRenderer.drawFrame(vectorRenderer.time);
  }
}

function renderBackgrounds() {
  const ntpBackground = uiState.ntpBackground ?? 'none';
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
    b.addEventListener('click', () => {
      saveUi({ ntpBackground: id });
      status('Сохранено');
    });
    box.append(b);
  };
  for (const bg of AVERO_BACKGROUNDS) add(bg.id, bg.title, bg.css, bg.id === 'none' ? 'none' : '');
  if (bgImageData) {
    add('image', 'Своя картинка', '', 'image');
    box.lastChild.style.backgroundImage = `url("${bgImageData}")`;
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
    await callBrowser('bg-image', { image: dataUrl });
    bgImageData = dataUrl;
    await saveUi({ ntpBackground: 'image' });
    if (syncChannel) syncChannel.postMessage({ type: 'bg', image: bgImageData });
    status('Картинка установлена');
  } catch {
    status('Не удалось открыть картинку');
  }
  e.target.value = '';
});

$('bg-clear-img').addEventListener('click', async () => {
  try {
    await callBrowser('bg-image', { image: '' });
    bgImageData = '';
    await saveUi({ ntpBackground: 'none' });
    if (syncChannel) syncChannel.postMessage({ type: 'bg', image: '' });
    status('Картинка убрана');
  } catch {
    status('Не удалось убрать картинку');
  }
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
    b.addEventListener('click', () => saveUi({ ntpVecPattern: p.id }));
    box.append(b);
  }
}

function syncSearchThemeInputs(enabled) {
  const form = $('search-form');
  for (const el of form.querySelectorAll('input[data-ddg-theme]')) el.remove();
  if (!enabled || !ddgThemeQuery) return;
  for (const pair of ddgThemeQuery.split('&')) {
    const [k, val] = pair.split('=');
    if (!k || val === undefined) continue;
    const inp = document.createElement('input');
    inp.type = 'hidden';
    inp.name = k;
    inp.value = val;
    inp.dataset.ddgTheme = '1';
    form.append(inp);
  }
}

// ---------- Применение всех настроек новой вкладки ----------
function applyAllUi() {
  const v = (k) => (uiState[k] !== undefined ? uiState[k] : UI_DEFAULTS[k]);

  $('greeting').hidden = !v('ntpShowGreeting');
  $('clock').hidden = !v('ntpShowClock');
  $('date').hidden = !v('ntpShowDate');
  $('search-form').hidden = !v('ntpShowSearch');
  $('shortcuts').hidden = !v('ntpShowShortcuts');

  $('opt-greeting').checked = Boolean(v('ntpShowGreeting'));
  $('opt-clock').checked = Boolean(v('ntpShowClock'));
  $('opt-date').checked = Boolean(v('ntpShowDate'));
  $('opt-search').checked = Boolean(v('ntpShowSearch'));
  $('opt-shortcuts').checked = Boolean(v('ntpShowShortcuts'));

  // Часы и их оформление
  clockPrefs = {
    format: String(v('ntpClockFormat')),
    seconds: Boolean(v('ntpClockSeconds')),
    blink: Boolean(v('ntpClockBlink')),
    week: Boolean(v('ntpClockWeek')),
  };
  check($('opt-clock-fmt'), clockPrefs.format);
  $('opt-clock-sec').checked = clockPrefs.seconds;
  $('opt-clock-blink').checked = clockPrefs.blink;
  $('opt-clock-week').checked = clockPrefs.week;
  document.body.classList.toggle('clock-blink', clockPrefs.blink);

  const cSize = String(v('ntpClockSize'));
  document.body.classList.toggle('clock-sm', cSize === 'sm');
  document.body.classList.toggle('clock-lg', cSize === 'lg');
  check($('opt-clock-size'), cSize);

  const cPos = String(v('ntpClockPos') || 'center');
  document.body.classList.toggle('clock-pos-top-left', cPos === 'top-left');
  document.body.classList.toggle('clock-pos-top-right', cPos === 'top-right');
  check($('opt-clock-pos'), cPos);

  const cStyle = String(v('ntpClockStyle') || 'minimal');
  document.body.classList.toggle('clock-style-bold', cStyle === 'bold');
  document.body.classList.toggle('clock-style-mono', cStyle === 'mono');
  document.body.classList.toggle('clock-style-glass', cStyle === 'glass');
  check($('opt-clock-style'), cStyle);

  const hasClockBlock = Boolean(v('ntpShowGreeting')) || Boolean(v('ntpShowClock')) || Boolean(v('ntpShowDate'));
  $('clock-widget').hidden = !hasClockBlock;
  tick();
  scheduleClockTick();

  // Внешний IP и поведение последней вкладки
  renderIpBadge();
  $('opt-keep-last-tab').checked = Boolean(v('ntpKeepLastTab'));
  $('opt-file-preview').checked = Boolean(v('ntpFilePreview'));
  $('opt-music-widget').checked = Boolean(v('ntpMusicWidget'));
  $('opt-music-smart-pause').checked = Boolean(v('ntpMusicSmartPause'));
  if (!v('ntpMusicWidget')) $('music-widget').hidden = true;
  $('opt-ny-mode').checked = Boolean(v('ntpNyMode'));
  $('opt-ny-garland').checked = Boolean(v('ntpNyGarland'));
  $('ny-garland').hidden = !v('ntpNyGarland');

  // Поисковик (только DuckDuckGo + нативная тема Avero)
  const themeSearch = Boolean(v('ntpThemeSearch'));
  $('opt-theme-search').checked = themeSearch;
  syncSearchThemeInputs(themeSearch);

  // Плитки, скругления, стекло
  const tSize = String(v('ntpTileSize'));
  document.body.classList.toggle('tiles-compact', tSize === 'compact');
  document.body.classList.toggle('tiles-large', tSize === 'large');
  check($('opt-tile-size'), tSize);

  const rad = String(v('ntpRadius'));
  document.body.classList.toggle('radius-soft', rad === 'soft');
  document.body.classList.toggle('radius-sharp', rad === 'sharp');
  check($('opt-radius'), rad);

  const glass = Boolean(v('ntpGlass'));
  document.body.classList.toggle('glass', glass);
  $('opt-glass').checked = glass;

  // Фон
  const dim = Number(v('ntpBgDim'));
  const blur = Number(v('ntpBgBlur'));
  $('opt-dim').value = String(dim);
  $('opt-dim-val').textContent = `${dim}%`;
  $('opt-blur').value = String(blur);
  $('opt-blur-val').textContent = `${blur} px`;
  applyBackground();
  renderBackgrounds();

  // Векторный узор
  const vecPat = String(v('ntpVecPattern'));
  const vecOp = Number(v('ntpVecOpacity'));
  const vecDen = Number(v('ntpVecDensity'));
  const vecCol = String(v('ntpVecColor'));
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

  renderShortcuts();
}

// ---------- Тема и цвет окна (нативный C++ IPC) ----------
async function setBrowser(patch) {
  try {
    const { mode, accent, force_dark } = { ...browserSettings, ...patch };
    browserSettings = await callBrowser('set', { mode, accent, force_dark: Boolean(force_dark) });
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
  $('opt-force-dark').checked = Boolean(browserSettings.force_dark);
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

// ---------- Шрифт страниц (ленивая загрузка списка через C++ IPC) ----------
let fontsPopulated = false;
let fontsLoading = false;
function renderFonts(fState) {
  if (!fState) return;
  const select = $('font');
  if (!fontsPopulated && Array.isArray(fState.fonts) && fState.fonts.length > 0) {
    select.replaceChildren();
    const defOpt = document.createElement('option');
    defOpt.value = '';
    defOpt.textContent = 'По умолчанию';
    select.append(defOpt);
    for (const name of fState.fonts) {
      const o = document.createElement('option');
      o.value = name;
      o.textContent = name;
      select.append(o);
    }
    fontsPopulated = true;
  } else if (fState.fontFamily && !Array.from(select.options).some((o) => o.value === fState.fontFamily)) {
    const o = document.createElement('option');
    o.value = fState.fontFamily;
    o.textContent = fState.fontFamily;
    select.append(o);
  }
  select.value = fState.fontFamily || '';
  const sz = Number(fState.fontSize || 16);
  fontState = { fontFamily: fState.fontFamily || '', fontSize: sz };
  $('font-size').value = String(sz);
  $('font-size-value').textContent = `${sz} px`;
}

async function ensureFontsLoaded() {
  if (fontsPopulated || fontsLoading) return;
  fontsLoading = true;
  try {
    const f = await callBrowser('fonts');
    renderFonts(f);
  } catch {}
  fontsLoading = false;
}

$('font').addEventListener('change', async (e) => {
  try {
    await callBrowser('fonts', { fontFamily: e.target.value });
    fontState.fontFamily = e.target.value;
    status('Шрифт применён');
  } catch {
    status('Не удалось сохранить');
  }
});
$('font-size').addEventListener('input', (e) => {
  $('font-size-value').textContent = `${e.target.value} px`;
});
$('font-size').addEventListener('change', async (e) => {
  try {
    const sz = Number(e.target.value);
    await callBrowser('fonts', { fontSize: sz });
    fontState.fontSize = sz;
    status('Размер шрифта применён');
  } catch {
    status('Не удалось сохранить');
  }
});

// ---------- Экономия (нативно через C++ IPC) ----------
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

// ---------- Приватность (нативно через C++ IPC) ----------
function renderPrivacy() {
  if (!privacy) return;
  $('priv-strip').checked = Boolean(privacy.strip_tracking);
  $('priv-https').checked = Boolean(privacy.https_only);
  $('priv-doh').checked = Boolean(privacy.doh_enabled);
  $('priv-cookies').checked = Boolean(privacy.block_third_party_cookies);
  $('priv-webrtc').checked = Boolean(privacy.webrtc_protect_ip);
  $('priv-sandbox').checked = Boolean(privacy.block_privacy_sandbox);
  $('priv-dnt').checked = Boolean(privacy.do_not_track);
  $('priv-afp').checked = privacy.anti_fingerprint !== false;
  $('priv-clear-exit').checked = Boolean(privacy.clear_on_exit);
  $('priv-stripped-count').textContent = String(Number(privacy.stripped_count) || 0);
  $('priv-stripped-total').textContent = String(Number(privacy.stripped_total) || 0);

  const coreKeys = [
    'strip_tracking', 'https_only', 'doh_enabled',
    'block_third_party_cookies', 'webrtc_protect_ip',
    'block_privacy_sandbox',
  ];
  const score = coreKeys.filter((k) => Boolean(privacy[k])).length;
  const level = score === 6 ? 'Максимальная' : score >= 4 ? 'Высокая' : 'Базовая';
  $('priv-score').textContent = `Защита: ${level} (${score}/6)`;
  $('priv-dot').classList.toggle('warn', score < 6);
  $('priv-enable-all').hidden = score === 6;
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
$('priv-afp').addEventListener('change', (e) => setPrivacy({ anti_fingerprint: e.target.checked }));
$('priv-clear-exit').addEventListener('change', (e) => setPrivacy({ clear_on_exit: e.target.checked }));
$('priv-enable-all').addEventListener('click', () => setPrivacy({
  strip_tracking: true,
  https_only: true,
  doh_enabled: true,
  block_third_party_cookies: true,
  webrtc_protect_ip: true,
  block_privacy_sandbox: true,
}));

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

function getShortcuts() {
  return Array.isArray(uiState.ntpShortcuts) ? uiState.ntpShortcuts : DEFAULT_SHORTCUTS;
}

let editingTileIdx = -1;
let dragFromIdx = -1;

function renderShortcuts() {
  const list = getShortcuts();
  const box = $('shortcuts');
  box.replaceChildren();

  list.forEach((item, idx) => {
    const a = document.createElement('a');
    a.className = 'tile';
    a.href = item.url;
    a.title = `${item.title} — ${item.url}`;
    a.draggable = true;

    a.addEventListener('dragstart', (e) => {
      dragFromIdx = idx;
      a.classList.add('dragging');
      e.dataTransfer.effectAllowed = 'move';
      e.dataTransfer.setData('text/plain', String(idx));
    });
    a.addEventListener('dragover', (e) => {
      if (dragFromIdx < 0 || dragFromIdx === idx) return;
      e.preventDefault();
      e.dataTransfer.dropEffect = 'move';
      a.classList.add('drag-over');
    });
    a.addEventListener('dragleave', () => a.classList.remove('drag-over'));
    a.addEventListener('drop', (e) => {
      e.preventDefault();
      a.classList.remove('drag-over');
      if (dragFromIdx < 0 || dragFromIdx === idx) return;
      const next = [...getShortcuts()];
      const [moved] = next.splice(dragFromIdx, 1);
      next.splice(idx, 0, moved);
      dragFromIdx = -1;
      saveUi({ ntpShortcuts: next });
    });
    a.addEventListener('dragend', () => {
      dragFromIdx = -1;
      a.classList.remove('dragging', 'drag-over');
    });

    const iconBox = document.createElement('span');
    iconBox.className = 'tile-icon';
    const letter = (item.title || '?').trim().charAt(0).toUpperCase() || '?';
    try {
      const safeUrl = normalizeUrl(item.url);
      if (safeUrl) {
        // Локальная иконка из БД Chromium без сетевых запросов к сторонним сайтам.
        const img = document.createElement('img');
        img.alt = '';
        img.src = `chrome://favicon2/?size=32&scaleFactor=1x&pageUrl=${encodeURIComponent(safeUrl)}&allowGoogleServerFallback=0`;
        img.onerror = () => { iconBox.textContent = letter; };
        iconBox.append(img);
      } else {
        iconBox.textContent = letter;
      }
    } catch {
      iconBox.textContent = letter;
    }

    const title = document.createElement('span');
    title.className = 'tile-title';
    title.textContent = item.title;

    const edit = document.createElement('button');
    edit.type = 'button';
    edit.className = 'tile-edit';
    edit.textContent = '✎';
    edit.title = `Изменить ${item.title}`;
    edit.addEventListener('click', (e) => {
      e.preventDefault();
      e.stopPropagation();
      openEditModal(idx, item);
    });

    const del = document.createElement('button');
    del.type = 'button';
    del.className = 'tile-del';
    del.textContent = '×';
    del.title = `Убрать ${item.title}`;
    del.addEventListener('click', (e) => {
      e.preventDefault();
      e.stopPropagation();
      const next = getShortcuts().filter((_, i) => i !== idx);
      saveUi({ ntpShortcuts: next });
    });

    a.append(iconBox, title, edit, del);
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
  editingTileIdx = -1;
  $('sc-modal-title').textContent = 'Добавить сайт';
  $('sc-submit').textContent = 'Добавить';
  $('sc-title').value = '';
  $('sc-url').value = '';
  $('sc-modal').hidden = false;
  $('sc-title').focus();
}

function openEditModal(idx, item) {
  editingTileIdx = idx;
  $('sc-modal-title').textContent = 'Изменить сайт';
  $('sc-submit').textContent = 'Сохранить';
  $('sc-title').value = item.title || '';
  $('sc-url').value = item.url || '';
  $('sc-modal').hidden = false;
  $('sc-title').focus();
}

function closeAddModal() {
  $('sc-modal').hidden = true;
  editingTileIdx = -1;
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
  const list = [...getShortcuts()];
  if (editingTileIdx >= 0 && editingTileIdx < list.length) {
    list[editingTileIdx] = { title, url };
    await saveUi({ ntpShortcuts: list });
  } else if (list.length < MAX_SHORTCUTS) {
    await saveUi({ ntpShortcuts: [...list, { title, url }] });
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
  if (tabName === 'browser') ensureFontsLoaded();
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
$('opt-greeting').addEventListener('change', (e) => saveUi({ ntpShowGreeting: e.target.checked }));
$('opt-clock').addEventListener('change', (e) => saveUi({ ntpShowClock: e.target.checked }));
$('opt-date').addEventListener('change', (e) => saveUi({ ntpShowDate: e.target.checked }));
$('opt-search').addEventListener('change', (e) => saveUi({ ntpShowSearch: e.target.checked }));
$('opt-shortcuts').addEventListener('change', (e) => saveUi({ ntpShowShortcuts: e.target.checked }));
$('opt-clock-sec').addEventListener('change', (e) => saveUi({ ntpClockSeconds: e.target.checked }));
$('opt-clock-blink').addEventListener('change', (e) => saveUi({ ntpClockBlink: e.target.checked }));
$('opt-clock-week').addEventListener('change', (e) => saveUi({ ntpClockWeek: e.target.checked }));
$('opt-keep-last-tab').addEventListener('change', (e) => saveUi({ ntpKeepLastTab: e.target.checked }));
$('opt-file-preview').addEventListener('change', (e) => saveUi({ ntpFilePreview: e.target.checked }));
$('opt-music-widget').addEventListener('change', (e) => {
  saveUi({ ntpMusicWidget: e.target.checked });
  if (e.target.checked) pollMusicState();
  else $('music-widget').hidden = true;
});
$('opt-music-smart-pause').addEventListener('change', (e) => saveUi({ ntpMusicSmartPause: e.target.checked }));
$('opt-ny-garland').addEventListener('change', (e) => saveUi({ ntpNyGarland: e.target.checked }));
$('opt-ny-mode').addEventListener('change', (e) => {
  if (e.target.checked) {
    const prev = {
      ntpBackground: uiState.ntpBackground,
      ntpVector: uiState.ntpVector,
      ntpVecColor: uiState.ntpVecColor,
      ntpVecOpacity: uiState.ntpVecOpacity,
      ntpVecAnimate: uiState.ntpVecAnimate,
      ntpNyGarland: uiState.ntpNyGarland,
    };
    saveUi({
      ntpNyMode: true,
      ntpNyPrev: prev,
      ntpBackground: 'ny-night',
      ntpVector: 'snow',
      ntpVecColor: 'white',
      ntpVecOpacity: 65,
      ntpVecAnimate: true,
      ntpNyGarland: true,
    });
    status('С Новым годом! Новогодний режим включён');
  } else {
    const prev = uiState.ntpNyPrev && typeof uiState.ntpNyPrev === 'object'
      ? uiState.ntpNyPrev
      : {
          ntpBackground: UI_DEFAULTS.ntpBackground,
          ntpVector: UI_DEFAULTS.ntpVector,
          ntpVecColor: UI_DEFAULTS.ntpVecColor,
          ntpVecOpacity: UI_DEFAULTS.ntpVecOpacity,
          ntpVecAnimate: UI_DEFAULTS.ntpVecAnimate,
          ntpNyGarland: false,
        };
    saveUi({ ...prev, ntpNyMode: false, ntpNyPrev: null });
    status('Прежняя тема восстановлена');
  }
});
$('priv-show-ip').addEventListener('change', (e) => {
  const on = e.target.checked;
  if (!on) ipState = { loading: false, fetched: false, ok: false, ip: '', country: '', country_code: '' };
  saveUi({ ntpShowIp: on });
});
$('ip-refresh').addEventListener('click', (e) => {
  e.stopPropagation();
  fetchPublicIp(true);
});
$('ip-badge').addEventListener('click', () => {
  if (!ipState.ok || !ipState.ip) return;
  if (navigator.clipboard && navigator.clipboard.writeText) {
    navigator.clipboard.writeText(ipState.ip).then(() => status('IP скопирован')).catch(() => {});
  }
});
$('opt-glass').addEventListener('change', (e) => saveUi({ ntpGlass: e.target.checked }));
$('opt-theme-search').addEventListener('change', (e) => saveUi({ ntpThemeSearch: e.target.checked }));
$('opt-force-dark').addEventListener('change', (e) => setBrowser({ force_dark: e.target.checked }));

for (const b of $('opt-clock-fmt').querySelectorAll('button')) {
  b.addEventListener('click', () => saveUi({ ntpClockFormat: b.dataset.value }));
}
for (const b of $('opt-clock-pos').querySelectorAll('button')) {
  b.addEventListener('click', () => saveUi({ ntpClockPos: b.dataset.value }));
}
for (const b of $('opt-clock-style').querySelectorAll('button')) {
  b.addEventListener('click', () => saveUi({ ntpClockStyle: b.dataset.value }));
}
for (const b of $('opt-clock-size').querySelectorAll('button')) {
  b.addEventListener('click', () => saveUi({ ntpClockSize: b.dataset.value }));
}
for (const b of $('opt-ip-pos').querySelectorAll('button')) {
  b.addEventListener('click', () => saveUi({ ntpIpPos: b.dataset.value }));
}
for (const b of $('opt-ip-format').querySelectorAll('button')) {
  b.addEventListener('click', () => saveUi({ ntpIpFormat: b.dataset.value }));
}
for (const b of $('opt-tile-size').querySelectorAll('button')) {
  b.addEventListener('click', () => saveUi({ ntpTileSize: b.dataset.value }));
}
for (const b of $('opt-radius').querySelectorAll('button')) {
  b.addEventListener('click', () => saveUi({ ntpRadius: b.dataset.value }));
}

$('opt-dim').addEventListener('input', (e) => {
  const v = Number(e.target.value);
  $('opt-dim-val').textContent = `${v}%`;
  saveUi({ ntpBgDim: v });
});
$('opt-blur').addEventListener('input', (e) => {
  const v = Number(e.target.value);
  $('opt-blur-val').textContent = `${v} px`;
  saveUi({ ntpBgBlur: v });
});

$('vec-opacity').addEventListener('input', (e) => {
  const v = Number(e.target.value);
  $('vec-opacity-val').textContent = `${v}%`;
  saveUi({ ntpVecOpacity: v });
});
for (const b of $('vec-density').querySelectorAll('button')) {
  b.addEventListener('click', () => saveUi({ ntpVecDensity: Number(b.dataset.value) }));
}
for (const b of $('vec-color').querySelectorAll('button')) {
  b.addEventListener('click', () => saveUi({ ntpVecColor: b.dataset.value }));
}
$('vec-animate').addEventListener('change', (e) => saveUi({ ntpVecAnimate: e.target.checked }));
$('vec-interactive').addEventListener('change', (e) => saveUi({ ntpVecInteractive: e.target.checked }));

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
      do_not_track: false,
    });
  }
  await callBrowser('fonts', { fontFamily: '', fontSize: 16 }).catch(() => {});
  $('font').value = '';
  $('font-size').value = '16';
  $('font-size-value').textContent = '16 px';
  await callBrowser('bg-image', { image: '' }).catch(() => {});
  bgImageData = '';
  await callBrowser('ui', { __reset: true }).catch(() => {});
  uiState = { ...UI_DEFAULTS };
  applyAllUi();
  if (syncChannel) {
    syncChannel.postMessage({ type: 'bg', image: '' });
    syncChannel.postMessage({ type: 'ui', state: uiState });
  }
  status('Все настройки сброшены');
});

// ---------- Автообновление (нативно через C++ SimpleURLLoader) ----------
const UPD_CACHE_KEY = 'averoUpdateCheck';
const UPD_DISMISS_KEY = 'averoUpdateDismissed';
const UPD_INTERVAL_MS = 6 * 60 * 60 * 1000;

function parseSemver(v) {
  return String(v || '').replace(/^v/i, '').split('.').map((n) => parseInt(n, 10) || 0);
}

function isNewerVersion(latest, current) {
  const a = parseSemver(latest);
  const b = parseSemver(current);
  for (let i = 0; i < 3; i++) {
    if ((a[i] || 0) > (b[i] || 0)) return true;
    if ((a[i] || 0) < (b[i] || 0)) return false;
  }
  return false;
}

function showUpdatePill(ver, url) {
  try {
    if (localStorage.getItem(UPD_DISMISS_KEY) === ver) return;
  } catch {}
  $('upd-pill-text').textContent = `Доступна Avero ${ver}`;
  $('upd-pill-link').href = url;
  $('update-pill').hidden = false;
  document.body.classList.add('has-update-pill');
  $('upd-pill-close').onclick = () => {
    $('update-pill').hidden = true;
    document.body.classList.remove('has-update-pill');
    try { localStorage.setItem(UPD_DISMISS_KEY, ver); } catch {}
  };
}

async function checkForUpdates(manual) {
  const box = $('upd-status');
  if (manual) {
    $('upd-check').disabled = true;
    box.textContent = 'Проверяю обновления…';
  }
  try {
    const res = await callBrowser('check-update');
    if (!res || !res.ok) {
      const code = res && Number(res.status) || 0;
      if (manual) {
        if (code === 404) box.textContent = 'Репозиторий пока приватный или релиз недоступен';
        else if (code === 403) box.textContent = 'Лимит запросов GitHub, попробуйте позже';
        else if (code > 0) box.textContent = `Ошибка проверки (HTTP ${code})`;
        else box.textContent = 'Нет подключения к GitHub';
      }
      return;
    }
    const latest = String(res.tag_name || '').replace(/^v/i, '');
    const safeUrl = normalizeUrl(res.download_url || res.html_url || '');
    const meta = {
      download_url: safeUrl,
      sha256_url: res.sha256_url || '',
      asset_name: res.asset_name || '',
    };
    try {
      localStorage.setItem(UPD_CACHE_KEY, JSON.stringify({ ts: Date.now(), latest, url: safeUrl, meta }));
    } catch {}
    if (latest && safeUrl && isNewerVersion(latest, averoVersion)) {
      latestUpdateMeta = meta;
      if (manual) {
        box.replaceChildren();
        box.append(document.createTextNode(`Доступна версия ${latest} — `));
        const a = document.createElement('a');
        a.href = safeUrl;
        a.target = '_blank';
        a.rel = 'noopener';
        a.textContent = 'Скачать установщик';
        box.append(a);
      }
      showUpdatePill(latest, safeUrl);
    } else if (manual) {
      box.textContent = `Установлена актуальная версия (${averoVersion})`;
    }
  } catch {
    if (manual) box.textContent = 'Нет подключения к GitHub';
  } finally {
    if (manual) $('upd-check').disabled = false;
  }
}

function maybeAutoCheckUpdates() {
  if (!averoVersion || averoVersion === '0.0.0') return;
  try {
    const cached = JSON.parse(localStorage.getItem(UPD_CACHE_KEY) || 'null');
    if (cached && Date.now() - cached.ts < UPD_INTERVAL_MS) {
      if (cached.latest && cached.url && isNewerVersion(cached.latest, averoVersion)) {
        if (cached.meta) latestUpdateMeta = cached.meta;
        showUpdatePill(cached.latest, cached.url);
      }
      return;
    }
  } catch {}
  checkForUpdates(false);
}

$('upd-check').addEventListener('click', () => checkForUpdates(true));

// ---------- Экспорт / импорт настроек (.json) ----------
$('cfg-export').addEventListener('click', () => {
  const payload = {
    avero_backup: 1,
    version: averoVersion,
    exported_at: new Date().toISOString(),
    appearance: {
      mode: browserSettings.mode,
      accent: browserSettings.accent,
      force_dark: Boolean(browserSettings.force_dark),
    },
    ui: uiState,
    fonts: fontState,
    economy: economy || undefined,
    privacy: privacy ? {
      strip_tracking: privacy.strip_tracking,
      https_only: privacy.https_only,
      block_third_party_cookies: privacy.block_third_party_cookies,
      webrtc_protect_ip: privacy.webrtc_protect_ip,
      block_privacy_sandbox: privacy.block_privacy_sandbox,
      doh_enabled: privacy.doh_enabled,
      do_not_track: privacy.do_not_track,
      clear_on_exit: privacy.clear_on_exit,
    } : undefined,
  };
  const blob = new Blob([JSON.stringify(payload, null, 2)], { type: 'application/json' });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = `avero-settings-${averoVersion}.json`;
  a.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
  status('Настройки сохранены в файл');
});

$('cfg-import').addEventListener('change', async (e) => {
  const file = e.target.files[0];
  e.target.value = '';
  if (!file) return;
  try {
    const text = await file.text();
    const data = JSON.parse(text);
    if (!data || typeof data !== 'object' || data.avero_backup !== 1) {
      status('Неверный файл настроек Avero');
      return;
    }
    if (data.appearance && typeof data.appearance === 'object') {
      await setBrowser({
        mode: data.appearance.mode || BROWSER_DEFAULTS.mode,
        accent: data.appearance.accent || BROWSER_DEFAULTS.accent,
        force_dark: Boolean(data.appearance.force_dark),
      });
    }
    if (data.ui && typeof data.ui === 'object') {
      const cleanUi = {};
      for (const k of Object.keys(UI_DEFAULTS)) {
        if (k in data.ui) cleanUi[k] = data.ui[k];
      }
      if (Array.isArray(data.ui.ntpShortcuts)) {
        const safeShortcuts = [];
        for (const item of data.ui.ntpShortcuts) {
          if (safeShortcuts.length >= MAX_SHORTCUTS) break;
          if (!item || typeof item !== 'object' || typeof item.url !== 'string') continue;
          const url = normalizeUrl(item.url);
          if (!url) continue;
          const rawTitle = typeof item.title === 'string' ? item.title.trim().slice(0, 32) : '';
          const title = rawTitle || new URL(url).hostname.replace(/^www\./, '');
          safeShortcuts.push({ title, url });
        }
        cleanUi.ntpShortcuts = safeShortcuts;
      }
      await saveUi(cleanUi);
    }
    if (data.fonts && typeof data.fonts === 'object') {
      const f = await callBrowser('fonts', {
        fontFamily: typeof data.fonts.fontFamily === 'string' ? data.fonts.fontFamily : '',
        fontSize: Number(data.fonts.fontSize) || 16,
      });
      renderFonts(f);
    }
    if (data.economy && typeof data.economy === 'object') {
      await setEconomy(data.economy);
    }
    if (data.privacy && typeof data.privacy === 'object') {
      await setPrivacy(data.privacy);
    }
    status('Настройки импортированы');
  } catch {
    status('Не удалось прочитать файл');
  }
});

// ---------- Мост для ИИ-агентов (MCP) ----------
let bridgeState = null;

function renderBridge() {
  const b = bridgeState;
  const enabled = !!(b && b.enabled);
  $('bridge-enabled').checked = enabled;
  $('bridge-panel').hidden = !enabled;
  if (!b) return;
  const dot = $('bridge-dot');
  const st = $('bridge-status');
  if (b.connected) {
    dot.style.background = '#3fd47e';
    st.textContent = 'Агент подключён';
  } else if (b.running) {
    dot.style.background = '#f0b849';
    st.textContent = 'Ожидает агента';
  } else {
    dot.style.background = '#7b8298';
    st.textContent = 'Отключён';
  }
  const scope = b.scope === 'all' ? 'all' : 'active';
  for (const btn of $('bridge-scope').querySelectorAll('button')) {
    btn.setAttribute('aria-checked', String(btn.dataset.value === scope));
  }
  $('bridge-token').value = b.token || '';
  const connected = !!b.connected;
  $('agent-pill').hidden = !connected;
  document.body.classList.toggle('has-agent-pill', connected);

  const bl = $('bridge-blocked');
  bl.replaceChildren();
  const blocked = Array.isArray(b.blocked_domains) ? b.blocked_domains : [];
  if (!blocked.length) {
    const empty = document.createElement('li');
    empty.style.color = 'var(--muted)';
    empty.textContent = 'Список пуст';
    bl.append(empty);
  } else {
    for (const dom of blocked) {
      const li = document.createElement('li');
      const span = document.createElement('span');
      span.textContent = dom;
      const rm = document.createElement('button');
      rm.type = 'button';
      rm.textContent = '×';
      rm.title = 'Убрать';
      rm.addEventListener('click', () => {
        setBridge({ blocked_domains: blocked.filter((x) => x !== dom) });
      });
      li.append(span, rm);
      bl.append(li);
    }
  }

  const logEl = $('bridge-log');
  logEl.replaceChildren();
  const log = Array.isArray(b.log) ? b.log : [];
  if (!log.length) {
    const empty = document.createElement('li');
    empty.style.color = 'var(--muted)';
    empty.style.fontFamily = 'inherit';
    empty.textContent = 'Действий пока не было';
    logEl.append(empty);
  } else {
    for (const e of log) {
      const li = document.createElement('li');
      const t = document.createElement('span');
      t.className = 'log-time';
      t.textContent = e.time || '';
      const stDot = document.createElement('span');
      stDot.className = e.ok ? 'log-ok' : 'log-err';
      stDot.textContent = e.ok ? '✓' : '✕';
      const msg = document.createElement('span');
      msg.textContent = `${e.method || ''} ${e.detail || ''}`.trim();
      li.append(t, stDot, msg);
      logEl.append(li);
    }
  }
}

$('bridge-block-add').addEventListener('submit', (e) => {
  e.preventDefault();
  const input = $('bridge-block-site');
  const val = input.value.trim();
  if (!val) return;
  const cur = (bridgeState && Array.isArray(bridgeState.blocked_domains))
    ? [...bridgeState.blocked_domains] : [];
  if (!cur.includes(val.toLowerCase())) cur.push(val);
  input.value = '';
  setBridge({ blocked_domains: cur }, 'Домен добавлен в чёрный список');
});

$('bridge-clear-log').addEventListener('click', () => {
  setBridge({ clear_log: true }, 'Журнал очищен');
});

let latestUpdateMeta = null;
$('upd-pill-install').addEventListener('click', async () => {
  if (!latestUpdateMeta || !latestUpdateMeta.download_url || !latestUpdateMeta.sha256_url) {
    if ($('upd-pill-link').href) window.open($('upd-pill-link').href, '_blank', 'noopener');
    return;
  }
  const btn = $('upd-pill-install');
  btn.disabled = true;
  $('upd-pill-text').textContent = 'Подготовка обновления…';
  try {
    await callBrowser('install-update', latestUpdateMeta);
    const poll = setInterval(async () => {
      try {
        const p = await callBrowser('update-progress');
        if (p.stage === 'downloading') {
          $('upd-pill-text').textContent = `Скачивание ${p.percent || 0}%…`;
        } else if (p.stage === 'verifying') {
          $('upd-pill-text').textContent = 'Проверка SHA-256…';
        } else if (p.stage === 'launching') {
          $('upd-pill-text').textContent = 'Перезапуск и установка…';
          clearInterval(poll);
        } else if (p.stage === 'error') {
          $('upd-pill-text').textContent = p.error || 'Ошибка обновления';
          btn.disabled = false;
          clearInterval(poll);
        }
      } catch {
        clearInterval(poll);
      }
    }, 500);
  } catch {
    $('upd-pill-text').textContent = 'Не удалось запустить обновление';
    btn.disabled = false;
  }
});

setInterval(async () => {
  if (document.hidden || !bridgeState || !bridgeState.enabled) return;
  try {
    bridgeState = await callBrowser('bridge', {});
    renderBridge();
  } catch {}
}, 4000);

// ---------- Виджет Avero Music ----------
let musicDurationMs = 0;
let musicConnected = false;
let musicTimer = null;

function renderMusic(st) {
  const widget = $('music-widget');
  if (!st || !st.connected || !st.track || !uiState.ntpMusicWidget) {
    musicConnected = false;
    widget.hidden = true;
    return;
  }
  musicConnected = true;
  widget.hidden = false;
  $('music-title').textContent = st.track.title || 'Avero Music';
  $('music-artist').textContent = st.track.artist || '';
  if (st.coverDataUrl) {
    $('music-cover').src = st.coverDataUrl;
    $('music-cover').hidden = false;
  } else {
    $('music-cover').removeAttribute('src');
    $('music-cover').hidden = true;
  }
  $('music-toggle').textContent = st.playing ? '⏸' : '▶';
  const likeBtn = $('music-like');
  likeBtn.textContent = st.track.liked ? '♥' : '♡';
  likeBtn.classList.toggle('liked', !!st.track.liked);
  musicDurationMs = Number(st.durationMs) || 0;
  const pos = Number(st.positionMs) || 0;
  const pct = musicDurationMs > 0 ? Math.min(100, Math.max(0, (pos * 100) / musicDurationMs)) : 0;
  $('music-progress-fill').style.width = `${pct}%`;
}

async function pollMusicState() {
  if (document.hidden || !uiState.ntpMusicWidget) return;
  try {
    const st = await callBrowser('music-state');
    renderMusic(st);
  } catch {
    musicConnected = false;
    $('music-widget').hidden = true;
  }
  clearTimeout(musicTimer);
  musicTimer = setTimeout(pollMusicState, musicConnected ? 2000 : 5000);
}

for (const [id, action] of [
  ['music-prev', 'prev'],
  ['music-toggle', 'toggle'],
  ['music-next', 'next'],
  ['music-like', 'like'],
  ['music-focus', 'focus'],
]) {
  $(id).addEventListener('click', async () => {
    try {
      await callBrowser('music-control', { action });
      if (action !== 'focus') setTimeout(pollMusicState, 180);
    } catch {}
  });
}

$('music-progress').addEventListener('click', async (e) => {
  if (!musicDurationMs) return;
  const rect = e.currentTarget.getBoundingClientRect();
  const ratio = Math.min(1, Math.max(0, (e.clientX - rect.left) / Math.max(1, rect.width)));
  const pos = Math.round(ratio * musicDurationMs);
  $('music-progress-fill').style.width = `${ratio * 100}%`;
  try {
    await callBrowser('music-seek', { positionMs: pos });
  } catch {}
});

setTimeout(pollMusicState, 600);

$('agent-pill-stop').addEventListener('click', () => {
  setBridge({ disconnect: true }, 'Агент отключён, токен обновлён');
});

async function setBridge(patch, okMsg) {
  try {
    bridgeState = await callBrowser('bridge', patch);
    renderBridge();
    if (okMsg) status(okMsg);
  } catch {
    status('Не удалось обновить мост');
  }
}

$('bridge-enabled').addEventListener('change', (e) => {
  setBridge({ enabled: e.target.checked }, e.target.checked ? 'Мост включён' : 'Мост выключен');
});
for (const btn of $('bridge-scope').querySelectorAll('button')) {
  btn.addEventListener('click', () => setBridge({ scope: btn.dataset.value }));
}
$('bridge-disconnect').addEventListener('click', () => {
  setBridge({ disconnect: true }, 'Агент отключён, токен обновлён');
});
$('bridge-regen-token').addEventListener('click', () => {
  setBridge({ regenerate_token: true }, 'Новый токен создан');
});
$('bridge-toggle-token').addEventListener('click', () => {
  const input = $('bridge-token');
  const show = input.type === 'password';
  input.type = show ? 'text' : 'password';
  $('bridge-toggle-token').textContent = show ? 'Скрыть' : 'Показать';
});
$('bridge-copy-token').addEventListener('click', async () => {
  const tok = bridgeState && bridgeState.token ? bridgeState.token : '';
  if (!tok) return;
  try {
    await navigator.clipboard.writeText(tok);
    status('Токен скопирован');
  } catch {
    status('Не удалось скопировать');
  }
});
$('bridge-copy-mcp').addEventListener('click', async () => {
  if (!bridgeState || !bridgeState.token) return;
  const cfg = {
    'avero-browser': {
      command: bridgeState.mcp_exe_path || 'avero-mcp\\avero-mcp.exe',
      env: {
        AVERO_TOKEN: bridgeState.token,
        AVERO_PORT: String(bridgeState.port || 18472),
      },
    },
  };
  try {
    await navigator.clipboard.writeText(JSON.stringify(cfg, null, 2));
    status('Конфиг MCP скопирован');
  } catch {
    status('Не удалось скопировать');
  }
});

// Синхронизация между открытыми новыми вкладками
if (syncChannel) {
  syncChannel.onmessage = (e) => {
    const msg = e.data;
    if (!msg) return;
    if (msg.type === 'ui' && msg.state) {
      uiState = { ...UI_DEFAULTS, ...msg.state };
      applyAllUi();
    } else if (msg.type === 'bg') {
      bgImageData = msg.image || '';
      applyBackground();
      renderBackgrounds();
    }
  };
}

// ---------- Запуск ----------
buildAccents();
buildVectorPicker();
renderBrowser();
renderEconomy();
applyAllUi();

if (location.hash.startsWith('#ui')) {
  setPanelOpen(true);
  const parts = location.hash.split(':');
  if (parts[1]) switchTab(parts[1]);
}

// Цвета страницы + загрузка всех настроек из C++ движка
averoApplyPalette({
  '--bg': 'base',
  '--surface': 'field',
  '--surface-hover': averoMix(10),
  '--text': 'text',
  '--muted': 'muted',
  '--accent': 'icon',
  '--border': averoMix(14),
}).then((state) => {
  if (!state) return;
  browserSettings = state;
  averoVersion = typeof state.avero_version === 'string' ? state.avero_version : '0.0.0';
  $('avero-ver-badge').textContent = `v${averoVersion}`;
  $('about-ver').textContent = `Avero ${averoVersion}`;
  ddgThemeQuery = typeof state.ddg_theme_query === 'string' ? state.ddg_theme_query : '';
  renderBrowser();
  maybeAutoCheckUpdates();
  economy = state.economy && 'sleep' in state.economy ? state.economy : null;
  renderEconomy();
  privacy = state.privacy && 'strip_tracking' in state.privacy ? state.privacy : null;
  renderPrivacy();
  bridgeState = state.bridge && 'enabled' in state.bridge ? state.bridge : null;
  renderBridge();
  if (state.fonts) renderFonts(state.fonts);
  if (state.ui && typeof state.ui === 'object') {
    uiState = { ...UI_DEFAULTS, ...state.ui };
    applyAllUi();
  }
  if (uiState.ntpBackground === 'image') {
    callBrowser('bg-image').then((res) => {
      if (res && res.image) {
        bgImageData = res.image;
        applyBackground();
        renderBackgrounds();
      }
    }).catch(() => {});
  }
});
