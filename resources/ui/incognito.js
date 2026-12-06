'use strict';
// Нативная страница Инкогнито Avero с собственной панелью настройки интерфейса.
const $ = (id) => document.getElementById(id);

const INC_DEFAULTS = {
  incAccent: '#8a9cff',
  incVecPattern: 'web',
  incVecOpacity: 30,
  incVecDensity: 2,
  incVecAnimate: false,
  incVecInteractive: true,
  incShowClock: false,
  incShowHero: true,
  incShowSearch: true,
  incShowCards: true,
};

const INC_ACCENTS = [
  { value: '#8a9cff', title: 'Индиго Avero' },
  { value: '#a855f7', title: 'Фиолетовый' },
  { value: '#38bdf8', title: 'Неон-голубой' },
  { value: '#10b981', title: 'Изумрудный' },
  { value: '#f43f5e', title: 'Рубиновый' },
  { value: '#94a3b8', title: 'Монохром' },
];

const VEC_ICONS = {
  none: '<line x1="6" y1="18" x2="28" y2="6" stroke="currentColor" stroke-width="1.6" opacity=".5"/>',
  web: '<path d="M2 2 L32 2 M2 2 L2 22 M2 2 L24 22 M2 2 L32 13 M11 2 Q9 8 2 10 M21 2 Q18 14 2 19" fill="none" stroke="currentColor" stroke-width="1.4"/>',
  constellation: '<path d="M5 18 L14 7 L25 14 L30 5 M14 7 L21 19" fill="none" stroke="currentColor" stroke-width="1.2"/><circle cx="5" cy="18" r="2" fill="currentColor"/><circle cx="14" cy="7" r="2" fill="currentColor"/><circle cx="25" cy="14" r="2" fill="currentColor"/><circle cx="30" cy="5" r="1.8" fill="currentColor"/><circle cx="21" cy="19" r="1.8" fill="currentColor"/>',
  hex: '<polygon points="10,4 16,4 19,9 16,14 10,14 7,9" fill="none" stroke="currentColor" stroke-width="1.3"/><polygon points="19,9 25,9 28,14 25,19 19,19 16,14" fill="none" stroke="currentColor" stroke-width="1.3"/>',
  waves: '<path d="M2 8 Q9 2 17 8 T32 8 M2 16 Q9 10 17 16 T32 16" fill="none" stroke="currentColor" stroke-width="1.5"/>',
  circuit: '<path d="M3 7 H14 L18 11 H29 M6 18 H17 L21 14" fill="none" stroke="currentColor" stroke-width="1.4"/><circle cx="3" cy="7" r="2" fill="currentColor"/><circle cx="30" cy="11" r="2" fill="none" stroke="currentColor" stroke-width="1.3"/><circle cx="6" cy="18" r="2" fill="currentColor"/>',
  topo: '<ellipse cx="17" cy="12" rx="13" ry="8" fill="none" stroke="currentColor" stroke-width="1.2"/><ellipse cx="16" cy="12" rx="8" ry="5" fill="none" stroke="currentColor" stroke-width="1.2"/><ellipse cx="15" cy="12" rx="3.5" ry="2.2" fill="none" stroke="currentColor" stroke-width="1.2"/>',
};

let incState = { ...INC_DEFAULTS };
const renderer = new AveroVectorRenderer($('inc-vec'));

let statusTimer;
function showStatus(text) {
  $('inc-status').textContent = text;
  clearTimeout(statusTimer);
  statusTimer = setTimeout(() => { $('inc-status').textContent = ''; }, 1800);
}

function check(container, value) {
  for (const b of container.querySelectorAll('[data-value]')) {
    b.setAttribute('aria-checked', String(b.dataset.value === String(value)));
  }
}

let incClockTimer = 0;
function tickClock() {
  const d = new Date();
  $('inc-clock').textContent = d.toLocaleTimeString('ru-RU', { hour: '2-digit', minute: '2-digit' });
}
function scheduleIncClock() {
  clearTimeout(incClockTimer);
  incClockTimer = 0;
  if (document.hidden || $('inc-clock').hidden) return;
  const now = new Date();
  const delay = (60 - now.getSeconds()) * 1000 - now.getMilliseconds() + 50;
  incClockTimer = setTimeout(() => {
    tickClock();
    scheduleIncClock();
  }, Math.max(500, delay));
}
document.addEventListener('visibilitychange', () => {
  if (document.hidden) {
    clearTimeout(incClockTimer);
    incClockTimer = 0;
  } else {
    tickClock();
    scheduleIncClock();
  }
});
tickClock();
scheduleIncClock();

function applyIncState() {
  const v = (k) => (incState[k] !== undefined ? incState[k] : INC_DEFAULTS[k]);
  const accent = String(v('incAccent'));
  document.documentElement.style.setProperty('--accent', accent);
  $('inc-ddg-accent').value = accent.replace(/^#/, '');
  check($('inc-accent'), accent);

  const pat = String(v('incVecPattern'));
  const op = Number(v('incVecOpacity'));
  const den = Number(v('incVecDensity'));
  const anim = Boolean(v('incVecAnimate'));
  const inter = Boolean(v('incVecInteractive'));

  check($('inc-pattern'), pat);
  $('inc-vec-opts').hidden = pat === 'none';
  $('inc-op').value = String(op);
  $('inc-op-val').textContent = `${op}%`;
  check($('inc-density'), String(den));
  $('inc-anim').checked = anim;
  $('inc-inter').checked = inter;

  renderer.configure({
    pattern: pat,
    opacity: op,
    density: den,
    colorMode: 'accent',
    animate: anim,
    interactive: inter,
  });

  $('inc-clock').hidden = !v('incShowClock');
  tickClock();
  scheduleIncClock();
  $('inc-hero').hidden = !v('incShowHero');
  $('inc-search').hidden = !v('incShowSearch');
  $('inc-cards').hidden = !v('incShowCards');

  $('inc-opt-clock').checked = Boolean(v('incShowClock'));
  $('inc-opt-hero').checked = Boolean(v('incShowHero'));
  $('inc-opt-search').checked = Boolean(v('incShowSearch'));
  $('inc-opt-cards').checked = Boolean(v('incShowCards'));
}

async function saveInc(patch) {
  incState = { ...incState, ...patch };
  applyIncState();
  try {
    await averoCallBrowser('ui', patch);
    showStatus('Сохранено');
  } catch {
    showStatus('Сохранено на сессию');
  }
}

// Построение палитры акцентов и сетки узоров
for (const a of INC_ACCENTS) {
  const b = document.createElement('button');
  b.type = 'button';
  b.dataset.value = a.value;
  b.title = a.title;
  b.setAttribute('role', 'radio');
  b.style.background = a.value;
  b.addEventListener('click', () => saveInc({ incAccent: a.value }));
  $('inc-accent').append(b);
}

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
  b.addEventListener('click', () => saveInc({ incVecPattern: p.id }));
  $('inc-pattern').append(b);
}

// Открытие / закрытие панели
function setOpen(open) {
  $('inc-ui-panel').hidden = !open;
  $('inc-ui-btn').setAttribute('aria-expanded', String(open));
}
$('inc-ui-btn').addEventListener('click', () => setOpen($('inc-ui-panel').hidden));
$('inc-ui-close').addEventListener('click', () => setOpen(false));
document.addEventListener('click', (e) => {
  if ($('inc-ui-panel').hidden) return;
  if (!$('inc-ui-panel').contains(e.target) && !$('inc-ui-btn').contains(e.target)) setOpen(false);
});
document.addEventListener('keydown', (e) => {
  if (e.key === 'Escape') setOpen(false);
});

// Обработчики контролов
$('inc-op').addEventListener('input', (e) => {
  const v = Number(e.target.value);
  $('inc-op-val').textContent = `${v}%`;
  saveInc({ incVecOpacity: v });
});
for (const b of $('inc-density').querySelectorAll('button')) {
  b.addEventListener('click', () => saveInc({ incVecDensity: Number(b.dataset.value) }));
}
$('inc-anim').addEventListener('change', (e) => saveInc({ incVecAnimate: e.target.checked }));
$('inc-inter').addEventListener('change', (e) => saveInc({ incVecInteractive: e.target.checked }));
$('inc-opt-clock').addEventListener('change', (e) => saveInc({ incShowClock: e.target.checked }));
$('inc-opt-hero').addEventListener('change', (e) => saveInc({ incShowHero: e.target.checked }));
$('inc-opt-search').addEventListener('change', (e) => saveInc({ incShowSearch: e.target.checked }));
$('inc-opt-cards').addEventListener('change', (e) => saveInc({ incShowCards: e.target.checked }));
$('inc-reset').addEventListener('click', () => saveInc({ ...INC_DEFAULTS }));

// Загрузка сохранённых настроек интерфейса Инкогнито из C++ движка
applyIncState();
averoCallBrowser('get').then((state) => {
  if (state && state.ui && typeof state.ui === 'object') {
    for (const k of Object.keys(INC_DEFAULTS)) {
      if (k in state.ui) incState[k] = state.ui[k];
    }
    applyIncState();
  }
}).catch(() => {});
