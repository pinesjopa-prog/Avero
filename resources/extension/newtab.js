'use strict';
const $ = (id) => document.getElementById(id);

const UI_DEFAULTS = {
  ntpShowClock: true,
  ntpShowDate: true,
  ntpShowSearch: true,
  ntpShowShortcuts: true,
  ntpBgDim: 0,
  ntpBgBlur: 0,
};

const DEFAULT_SHORTCUTS = [
  { title: 'YouTube', url: 'https://www.youtube.com/' },
  { title: 'GitHub', url: 'https://github.com/' },
  { title: 'Telegram', url: 'https://web.telegram.org/' },
  { title: 'Кинопоиск', url: 'https://www.kinopoisk.ru/' },
];

const MAX_SHORTCUTS = 12;

// ---------- Часы и дата ----------
function tick() {
  const d = new Date();
  $('clock').textContent =
    d.toLocaleTimeString('ru-RU', { hour: '2-digit', minute: '2-digit' });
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
}

// ---------- Переключение элементов интерфейса ----------
async function applyUiOptions() {
  const opts = await chrome.storage.local.get(Object.keys(UI_DEFAULTS));
  const showClock = opts.ntpShowClock ?? UI_DEFAULTS.ntpShowClock;
  const showDate = opts.ntpShowDate ?? UI_DEFAULTS.ntpShowDate;
  const showSearch = opts.ntpShowSearch ?? UI_DEFAULTS.ntpShowSearch;
  const showShortcuts = opts.ntpShowShortcuts ?? UI_DEFAULTS.ntpShowShortcuts;
  const dim = Number(opts.ntpBgDim ?? UI_DEFAULTS.ntpBgDim);
  const blur = Number(opts.ntpBgBlur ?? UI_DEFAULTS.ntpBgBlur);

  $('clock').hidden = !showClock;
  $('date').hidden = !showDate;
  $('search-form').hidden = !showSearch;
  $('shortcuts').hidden = !showShortcuts;

  $('opt-clock').checked = showClock;
  $('opt-date').checked = showDate;
  $('opt-search').checked = showSearch;
  $('opt-shortcuts').checked = showShortcuts;
  $('opt-dim').value = String(dim);
  $('opt-dim-val').textContent = `${dim}%`;
  $('opt-blur').value = String(blur);
  $('opt-blur-val').textContent = `${blur} px`;
}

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
    add.innerHTML = '<span class="tile-icon">+</span><span class="tile-title">Добавить</span>';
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

// ---------- Панель настройки интерфейса ----------
function setPanelOpen(open) {
  $('ui-panel').hidden = !open;
  $('ui-btn').setAttribute('aria-expanded', String(open));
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

$('opt-clock').addEventListener('change', (e) => chrome.storage.local.set({ ntpShowClock: e.target.checked }));
$('opt-date').addEventListener('change', (e) => chrome.storage.local.set({ ntpShowDate: e.target.checked }));
$('opt-search').addEventListener('change', (e) => chrome.storage.local.set({ ntpShowSearch: e.target.checked }));
$('opt-shortcuts').addEventListener('change', (e) => chrome.storage.local.set({ ntpShowShortcuts: e.target.checked }));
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
$('ui-reset').addEventListener('click', async () => {
  await chrome.storage.local.set({ ...UI_DEFAULTS });
  await chrome.storage.local.remove(['ntpShortcuts']);
});

// ---------- Синхронизация и запуск ----------
chrome.storage.onChanged.addListener((changes, area) => {
  if (area !== 'local') return;
  if (changes.ntpBackground || changes.ntpImage || changes.ntpBgDim || changes.ntpBgBlur) {
    applyBackground();
  }
  if (changes.ntpShowClock || changes.ntpShowDate || changes.ntpShowSearch ||
      changes.ntpShowShortcuts || changes.ntpBgDim || changes.ntpBgBlur) {
    applyUiOptions();
  }
  if (changes.ntpShortcuts) {
    renderShortcuts();
  }
});

applyBackground();
applyUiOptions();
renderShortcuts();
if (location.hash === '#ui') setPanelOpen(true);

// Цвета страницы — как у окна Avero (тема «в один цвет»).
averoApplyPalette({
  '--bg': 'base', '--surface': 'field', '--text': 'text',
  '--muted': 'muted', '--accent': 'icon', '--border': averoMix(14),
});
