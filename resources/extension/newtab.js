'use strict';
// Часы и дата на странице новой вкладки.
function tick() {
  const d = new Date();
  document.getElementById('clock').textContent =
    d.toLocaleTimeString('ru-RU', { hour: '2-digit', minute: '2-digit' });
  const s = d.toLocaleDateString('ru-RU', { weekday: 'long', day: 'numeric', month: 'long' });
  document.getElementById('date').textContent = s.charAt(0).toUpperCase() + s.slice(1);
}
tick();
setInterval(tick, 1000);

// Фон из настроек Avero (кнопка на панели). Обновляется сразу при смене.
async function applyBackground() {
  const { ntpBackground = 'none', ntpImage } =
    await chrome.storage.local.get(['ntpBackground', 'ntpImage']);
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
  document.body.style.background = css;
  if (css) {
    document.body.style.backgroundSize = 'cover';
    document.body.style.backgroundPosition = 'center';
  }
  document.body.classList.toggle('on-dark', dark);
}
applyBackground();
chrome.storage.onChanged.addListener((changes, area) => {
  if (area === 'local' && (changes.ntpBackground || changes.ntpImage)) applyBackground();
});

// Цвета страницы — как у окна Avero (тема «в один цвет»).
averoApplyPalette({
  '--bg': 'base', '--surface': 'field', '--text': 'text',
  '--muted': 'muted', '--accent': 'icon', '--border': averoMix(14),
});
