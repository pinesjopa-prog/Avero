'use strict';
// Готовые фоны новой вкладки (общие для окна настроек и новой вкладки).
// Пустое значение — фон по умолчанию (цвет темы).
const AVERO_BACKGROUNDS = [
  { id: 'none', title: 'Без фона', css: '' },
  { id: 'dawn', title: 'Рассвет', css: 'linear-gradient(135deg, #fbc2eb 0%, #a6c1ee 100%)' },
  { id: 'sea', title: 'Море', css: 'linear-gradient(135deg, #89f7fe 0%, #66a6ff 100%)' },
  { id: 'forest', title: 'Лес', css: 'linear-gradient(135deg, #d4fc79 0%, #96e6a1 100%)' },
  { id: 'sunset', title: 'Закат', css: 'linear-gradient(135deg, #fa709a 0%, #fee140 100%)' },
  { id: 'night', title: 'Ночь', css: 'linear-gradient(135deg, #0f2027 0%, #203a43 50%, #2c5364 100%)' },
  { id: 'violet', title: 'Фиолетовый', css: 'linear-gradient(135deg, #5b6cff 0%, #8b5cf6 100%)' },
  { id: 'graphite', title: 'Графит', css: '#2b2b30' },
  { id: 'sand', title: 'Песок', css: '#efe6d8' },
];

// Цвета для акцента окна.
const AVERO_ACCENTS = [
  { value: '#5b6cff', title: 'Avero' },
  { value: '#1a73e8', title: 'Синий' },
  { value: '#0b8043', title: 'Зелёный' },
  { value: '#00897b', title: 'Бирюзовый' },
  { value: '#f4511e', title: 'Оранжевый' },
  { value: '#d81b60', title: 'Малиновый' },
  { value: '#8e24aa', title: 'Пурпурный' },
  { value: '#5f6368', title: 'Серый' },
];

// Тёмные и светлые готовые фоны (для контраста текста часов поверх фона).
const AVERO_DARK_BACKGROUNDS = new Set(['night', 'violet', 'graphite']);
const AVERO_LIGHT_BACKGROUNDS = new Set(['dawn', 'sea', 'forest', 'sunset', 'sand']);
