'use strict';
// Avero — полоса вкладок. Состояние приходит из C++ (window.averoState),
// команды уходят запросами на avero://ui/cmd/<действие>/<аргумент>.

const tabsEl = document.getElementById('tabs');
let state = { tabs: [], active: 0, maximized: false };

const CLOSE_ICON = '<svg viewBox="0 0 16 16"><path d="m3 3 10 10M13 3 3 13"/></svg>';

function cmd(action, arg = '') {
  fetch(`avero://ui/cmd/${action}/${encodeURIComponent(arg)}`).catch(() => {});
}

function renderTab(t) {
  const el = document.createElement('div');
  el.className = 'tab' + (t.id === state.active ? ' active' : '');
  el.title = t.title;
  el.setAttribute('role', 'tab');

  const fav = document.createElement('span');
  fav.className = 'fav';
  if (t.loading) {
    fav.innerHTML = '<span class="spinner"></span>';
  } else if (t.favicon) {
    const img = document.createElement('img');
    img.src = t.favicon;
    img.onerror = () => { fav.innerHTML = '<span class="dot"></span>'; };
    fav.append(img);
  } else {
    fav.innerHTML = '<span class="dot"></span>';
  }

  const title = document.createElement('span');
  title.className = 'title';
  title.textContent = t.title;

  const close = document.createElement('button');
  close.className = 'close';
  close.title = 'Закрыть вкладку (Ctrl+W)';
  close.innerHTML = CLOSE_ICON;
  close.addEventListener('mousedown', (e) => e.stopPropagation());
  close.addEventListener('click', (e) => { e.stopPropagation(); cmd('close', t.id); });

  el.append(fav, title, close);
  el.addEventListener('mousedown', (e) => {
    if (e.button === 0) cmd('activate', t.id);
    if (e.button === 1) { e.preventDefault(); cmd('close', t.id); } // средняя кнопка — закрыть
  });
  return el;
}

function render() {
  tabsEl.replaceChildren(...state.tabs.map(renderTab));
  for (const el of tabsEl.children) {
    el.classList.toggle('narrow', el.getBoundingClientRect().width < 90);
  }
  document.body.classList.toggle('maximized', !!state.maximized);
  document.getElementById('win-max').title = state.maximized ? 'Восстановить' : 'Развернуть';
}

window.averoState = (s) => { state = s; render(); };
window.addEventListener('resize', render);

document.getElementById('new-tab').addEventListener('click', () => cmd('new'));
document.getElementById('win-min').addEventListener('click', () => cmd('minimize'));
document.getElementById('win-max').addEventListener('click', () => cmd('maximize'));
document.getElementById('win-close').addEventListener('click', () => cmd('quit'));
document.getElementById('strip').addEventListener('dblclick', (e) => {
  if (!e.target.closest('.tab, button')) cmd('maximize');
});
tabsEl.addEventListener('wheel', (e) => { tabsEl.scrollLeft += e.deltaY; }, { passive: true });
