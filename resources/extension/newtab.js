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
