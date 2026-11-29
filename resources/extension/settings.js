'use strict';
averoApplyPalette({
  '--bg': 'base', '--surface': 'field', '--surface-hover': averoMix(10),
  '--text': 'text', '--muted': 'muted', '--accent': 'icon', '--border': averoMix(16),
});

function openUi(tab) {
  const hash = tab ? `#ui:${tab}` : '#ui';
  chrome.tabs.create({ url: chrome.runtime.getURL(`newtab.html${hash}`) });
  window.close();
}

document.getElementById('open-main').addEventListener('click', () => openUi('look'));
for (const b of document.querySelectorAll('.qbtn')) {
  b.addEventListener('click', () => openUi(b.dataset.tab));
}
