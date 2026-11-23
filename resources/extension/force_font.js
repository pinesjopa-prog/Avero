'use strict';
// «Шрифт на всех сайтах» из настроек Avero: подставляет выбранный шрифт поверх
// стилей сайта. Не трогает значки (шрифты-иконки) и код — иначе они сломаются.
chrome.storage.local.get(['fontForce', 'fontFamily']).then(({ fontForce, fontFamily }) => {
  if (!fontForce || !fontFamily) return;
  const name = String(fontFamily).replace(/["\\<>]/g, '');
  const style = document.createElement('style');
  style.textContent =
    ':where(body, body *):not(i, svg, svg *, math, math *, code, pre, kbd, samp, tt, code *, pre *,' +
    ' .fa, [class*="fa-"], [class*="icon" i], [class*="material-icons"],' +
    ' [class*="material-symbols"], [class*="glyph" i])' +
    ` { font-family: "${name}", sans-serif !important; }`;
  (document.head || document.documentElement).append(style);
});
