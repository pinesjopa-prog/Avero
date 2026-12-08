/* Avero — 100% local private document previewer (chrome://avero-preview).
 * Supports PDF (via native PDFium PNG pages), DOCX, XLSX, PPTX, ODT/ODS/ODP,
 * legacy DOC/XLS text extraction, RTF (CP1251/Unicode), CSV/TSV, MD, JSON, XML, TXT.
 * Zero external network calls; XSS-safe DOM rendering (no untrusted innerHTML).
 */
(() => {
  'use strict';

  const $ = (id) => document.getElementById(id);

  // Resize popup comfortably on first open if it spawned narrow.
  try {
    if (window.outerWidth < 760 || window.outerHeight < 580) {
      const w = Math.min(1080, Math.max(820, screen.availWidth - 100));
      const h = Math.min(820, Math.max(640, screen.availHeight - 100));
      window.resizeTo(w, h);
    }
  } catch (_) {}

  // ---- Native chrome.send IPC bridge ----
  let nextCbId = 1;
  const pendingCbs = new Map();
  window.__averoPreviewCb = (id, jsonStr) => {
    const fn = pendingCbs.get(id);
    if (!fn) return;
    pendingCbs.delete(id);
    try {
      fn(JSON.parse(jsonStr || '{}'));
    } catch (_) {
      fn({ ok: false, error: 'Ошибка разбора ответа движка' });
    }
  };

  function sendIpc(method, ...args) {
    return new Promise((resolve) => {
      const id = nextCbId++;
      pendingCbs.set(id, resolve);
      if (typeof chrome !== 'undefined' && typeof chrome.send === 'function') {
        chrome.send(method, [id, ...args]);
      } else {
        resolve({ ok: false, error: 'chrome.send недоступен' });
      }
    });
  }

  function base64ToArrayBuffer(b64) {
    const bin = atob(b64);
    const len = bin.length;
    const u8 = new Uint8Array(len);
    for (let i = 0; i < len; i++) u8[i] = bin.charCodeAt(i);
    return u8.buffer;
  }

  // ---- Formatting helpers ----
  function fmtSize(bytes) {
    if (typeof bytes !== 'number' || bytes < 0) return '';
    if (bytes < 1024) return `${bytes} Б`;
    if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} КБ`;
    return `${(bytes / (1024 * 1024)).toFixed(2)} МБ`;
  }

  function badgeClass(ext) {
    if (ext === 'pdf') return 'pdf';
    if (['doc', 'docx', 'odt', 'rtf'].includes(ext)) return 'word';
    if (['xls', 'xlsx', 'ods', 'csv', 'tsv'].includes(ext)) return 'xls';
    if (['ppt', 'pptx', 'odp'].includes(ext)) return 'ppt';
    return 'text';
  }

  // Smart Russian/UTF-8 text decoder (tries strict UTF-8 first, falls back to windows-1251).
  function decodeTextSmart(u8) {
    if (u8.length >= 3 && u8[0] === 0xef && u8[1] === 0xbb && u8[2] === 0xbf) {
      return new TextDecoder('utf-8').decode(u8.subarray(3));
    }
    if (u8.length >= 2 && u8[0] === 0xff && u8[1] === 0xfe) {
      return new TextDecoder('utf-16le').decode(u8.subarray(2));
    }
    if (u8.length >= 2 && u8[0] === 0xfe && u8[1] === 0xff) {
      return new TextDecoder('utf-16be').decode(u8.subarray(2));
    }
    try {
      return new TextDecoder('utf-8', { fatal: true }).decode(u8);
    } catch (_) {
      return new TextDecoder('windows-1251').decode(u8);
    }
  }

  function el(tag, className, text) {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined && text !== null) node.textContent = text;
    return node;
  }

  function clearEl(node) {
    while (node.firstChild) node.removeChild(node.firstChild);
  }

  let toastTimer = null;
  let lastSavedPath = '';
  function showToast(msg, savedPath) {
    $('toast-msg').textContent = msg;
    const rev = $('toast-reveal');
    if (savedPath) {
      lastSavedPath = savedPath;
      rev.hidden = false;
    } else {
      rev.hidden = true;
    }
    $('toast').hidden = false;
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => { $('toast').hidden = true; }, 6500);
  }

  // ---- Native ZIP Reader using DecompressionStream('deflate-raw') ----
  async function unzipEntries(buf) {
    const u8 = new Uint8Array(buf);
    const dv = new DataView(buf);
    // Locate End of Central Directory (0x06054b50) from end.
    let eocd = -1;
    const minOff = Math.max(0, u8.length - 65557);
    for (let i = u8.length - 22; i >= minOff; i--) {
      if (dv.getUint32(i, true) === 0x06054b50) {
        eocd = i;
        break;
      }
    }
    if (eocd < 0) throw new Error('Файл не является корректным ZIP/Office архивом');

    const totalEntries = dv.getUint16(eocd + 10, true);
    const cdOffset = dv.getUint32(eocd + 16, true);
    const entries = new Map();
    const dec = new TextDecoder('utf-8');
    let ptr = cdOffset;

    for (let i = 0; i < totalEntries && ptr + 46 <= u8.length; i++) {
      if (dv.getUint32(ptr, true) !== 0x02014b50) break;
      const method = dv.getUint16(ptr + 10, true);
      const compSize = dv.getUint32(ptr + 20, true);
      const uncompSize = dv.getUint32(ptr + 24, true);
      const nameLen = dv.getUint16(ptr + 28, true);
      const extraLen = dv.getUint16(ptr + 30, true);
      const commentLen = dv.getUint16(ptr + 32, true);
      const localOff = dv.getUint32(ptr + 42, true);
      const name = dec.decode(u8.subarray(ptr + 46, ptr + 46 + nameLen));
      ptr += 46 + nameLen + extraLen + commentLen;

      if (name.endsWith('/')) continue;
      entries.set(name, { method, compSize, uncompSize, localOff });
    }

    async function readEntry(name) {
      const info = entries.get(name);
      if (!info) return null;
      const off = info.localOff;
      if (off + 30 > u8.length || dv.getUint32(off, true) !== 0x04034b50) return null;
      const nLen = dv.getUint16(off + 26, true);
      const eLen = dv.getUint16(off + 28, true);
      const start = off + 30 + nLen + eLen;
      const slice = u8.subarray(start, start + info.compSize);
      if (info.method === 0) {
        return slice.slice();
      }
      if (info.method === 8) {
        const ds = new DecompressionStream('deflate-raw');
        const writer = ds.writable.getWriter();
        writer.write(slice);
        writer.close();
        const ab = await new Response(ds.readable).arrayBuffer();
        return new Uint8Array(ab);
      }
      return null;
    }

    async function readText(name) {
      const data = await readEntry(name);
      return data ? new TextDecoder('utf-8').decode(data) : null;
    }

    return { entries, readEntry, readText };
  }

  function parseXml(str) {
    return new DOMParser().parseFromString(str, 'application/xml');
  }

  function localChildren(node, localName) {
    const out = [];
    for (let c = node.firstElementChild; c; c = c.nextElementSibling) {
      if (!localName || c.localName === localName) out.push(c);
    }
    return out;
  }

  function firstChild(node, localName) {
    for (let c = node.firstElementChild; c; c = c.nextElementSibling) {
      if (c.localName === localName) return c;
    }
    return null;
  }

  function attrLocal(node, name) {
    if (!node || !node.attributes) return '';
    for (let i = 0; i < node.attributes.length; i++) {
      if (node.attributes[i].localName === name) return node.attributes[i].value;
    }
    return '';
  }

  function guessImgMime(path) {
    const p = path.toLowerCase();
    if (p.endsWith('.png')) return 'image/png';
    if (p.endsWith('.jpg') || p.endsWith('.jpeg')) return 'image/jpeg';
    if (p.endsWith('.gif')) return 'image/gif';
    if (p.endsWith('.webp')) return 'image/webp';
    if (p.endsWith('.svg')) return 'image/svg+xml';
    if (p.endsWith('.bmp')) return 'image/bmp';
    return 'application/octet-stream';
  }

  // ---- 1. PDF Renderer (Native PDFium PNG pages + lazy loading) ----
  const pdfState = {
    id: '',
    pages: 0,
    sizes: [],
    zoom: 1.0,
    rotate: 0,
    observer: null,
  };

  function renderPdfViewer(meta) {
    const stage = $('stage');
    clearEl(stage);
    $('tb-tools').hidden = false;
    $('pdf-tools').hidden = false;

    pdfState.id = meta.id;
    pdfState.pages = meta.pdfPages || 0;
    pdfState.sizes = meta.pdfSizes || [];
    pdfState.zoom = 1.0;
    pdfState.rotate = 0;

    buildPdfPages();
  }

  function buildPdfPages() {
    const stage = $('stage');
    clearEl(stage);
    if (pdfState.observer) pdfState.observer.disconnect();

    const wrap = el('div', 'pdf-wrap');
    const baseWidth = Math.min(820, Math.max(360, stage.clientWidth - 48));
    const dpi = Math.min(220, Math.max(96, Math.round(144 * pdfState.zoom)));
    $('pdf-zoom-val').textContent = `${Math.round(pdfState.zoom * 100)}%`;
    $('pdf-page-ind').textContent = `1 / ${pdfState.pages}`;

    const boxes = [];
    const total = pdfState.sizes.length || pdfState.pages;
    for (let i = 0; i < total; i++) {
      const sz = pdfState.sizes[i] || [595, 842];
      const swapped = (pdfState.rotate % 180) !== 0;
      const pw = swapped ? sz[1] : sz[0];
      const ph = swapped ? sz[0] : sz[1];
      const dispW = Math.round(baseWidth * pdfState.zoom);
      const dispH = Math.round(dispW * (ph / Math.max(1, pw)));

      const box = el('div', 'pdf-page-box');
      box.style.width = `${dispW}px`;
      box.style.height = `${dispH}px`;
      box.dataset.page = String(i);

      const img = el('img', 'pdf-page-img');
      img.alt = `Страница ${i + 1}`;
      if (pdfState.rotate) {
        img.style.transform = `rotate(${pdfState.rotate}deg)`;
        if (swapped) {
          img.style.width = `${dispH}px`;
          img.style.height = `${dispW}px`;
        }
      }
      box.appendChild(img);
      box.appendChild(el('span', 'pdf-page-num', `${i + 1} / ${pdfState.pages}`));
      wrap.appendChild(box);
      boxes.push({ box, img, idx: i });
    }

    if (pdfState.pages > total) {
      wrap.appendChild(el('div', 'doc-note',
        `Показаны первые ${total} из ${pdfState.pages} страниц. Скачайте файл для полного просмотра.`));
    }
    stage.appendChild(wrap);

    const loadPage = async (entry) => {
      const box = entry.target;
      const page = Number(box.dataset.page);
      const img = box.querySelector('img');
      if (img && !img.dataset.loaded) {
        img.dataset.loaded = '1';
        const r = await sendIpc('averoPreviewPdfPage', pdfState.id, page, dpi);
        if (r && r.ok && r.dataUrl) {
          img.src = r.dataUrl;
        }
      }
    };

    pdfState.observer = new IntersectionObserver((entries) => {
      for (const e of entries) {
        if (e.isIntersecting) {
          loadPage(e);
          const p = Number(e.target.dataset.page) + 1;
          $('pdf-page-ind').textContent = `${p} / ${pdfState.pages}`;
        }
      }
    }, { root: stage, rootMargin: '600px 0px' });

    for (const b of boxes) pdfState.observer.observe(b.box);
  }

  $('pdf-zoom-in').addEventListener('click', () => {
    pdfState.zoom = Math.min(2.25, +(pdfState.zoom + 0.25).toFixed(2));
    buildPdfPages();
  });
  $('pdf-zoom-out').addEventListener('click', () => {
    pdfState.zoom = Math.max(0.5, +(pdfState.zoom - 0.25).toFixed(2));
    buildPdfPages();
  });
  $('pdf-rotate').addEventListener('click', () => {
    pdfState.rotate = (pdfState.rotate + 90) % 360;
    buildPdfPages();
  });

  // ---- 2. DOCX Renderer ----
  async function renderDocx(buf) {
    const zip = await unzipEntries(buf);
    const docXmlStr = await zip.readText('word/document.xml');
    if (!docXmlStr) throw new Error('В DOCX не найден word/document.xml');

    // Load image relationships
    const relMap = new Map();
    const relsStr = await zip.readText('word/_rels/document.xml.rels');
    if (relsStr) {
      const rdoc = parseXml(relsStr);
      for (const rel of rdoc.getElementsByTagName('*')) {
        if (rel.localName === 'Relationship') {
          const id = rel.getAttribute('Id');
          const target = rel.getAttribute('Target') || '';
          if (id && target) relMap.set(id, target);
        }
      }
    }

    const mediaUrls = new Map();
    async function getMediaUrl(rId) {
      if (mediaUrls.has(rId)) return mediaUrls.get(rId);
      const target = relMap.get(rId);
      if (!target) return null;
      const fullPath = target.startsWith('/') ? target.slice(1) : `word/${target.replace(/^\.\//, '')}`;
      const bytes = await zip.readEntry(fullPath);
      if (!bytes) return null;
      const url = URL.createObjectURL(new Blob([bytes], { type: guessImgMime(fullPath) }));
      mediaUrls.set(rId, url);
      return url;
    }

    const xml = parseXml(docXmlStr);
    const body = xml.getElementsByTagNameNS('*', 'body')[0];
    const paper = el('article', 'doc-paper');
    if (!body) throw new Error('Пустое тело документа DOCX');

    async function renderParagraph(pNode) {
      const pPr = firstChild(pNode, 'pPr');
      let tag = 'p';
      let isList = false;
      let align = '';
      if (pPr) {
        const pStyle = firstChild(pPr, 'pStyle');
        const styleVal = (attrLocal(pStyle, 'val') || '').toLowerCase();
        if (styleVal === 'title' || styleVal === 'heading1' || styleVal === '1') tag = 'h1';
        else if (styleVal === 'subtitle' || styleVal === 'heading2' || styleVal === '2') tag = 'h2';
        else if (styleVal === 'heading3' || styleVal === '3') tag = 'h3';
        else if (styleVal === 'heading4' || styleVal === '4') tag = 'h4';
        if (firstChild(pPr, 'numPr')) isList = true;
        const jc = firstChild(pPr, 'jc');
        align = attrLocal(jc, 'val');
      }

      const block = el(isList ? 'li' : tag);
      if (align === 'center') block.style.textAlign = 'center';
      else if (align === 'right') block.style.textAlign = 'right';
      else if (align === 'both') block.style.textAlign = 'justify';

      let hasContent = false;
      for (const child of localChildren(pNode)) {
        const runs = child.localName === 'hyperlink' ? localChildren(child, 'r') : (child.localName === 'r' ? [child] : []);
        for (const r of runs) {
          const rPr = firstChild(r, 'rPr');
          let bold = false, italic = false, underline = false, strike = false, color = '', sizePt = 0;
          if (rPr) {
            const bEl = firstChild(rPr, 'b');
            if (bEl && attrLocal(bEl, 'val') !== '0' && attrLocal(bEl, 'val') !== 'false') bold = true;
            const iEl = firstChild(rPr, 'i');
            if (iEl && attrLocal(iEl, 'val') !== '0' && attrLocal(iEl, 'val') !== 'false') italic = true;
            const uEl = firstChild(rPr, 'u');
            if (uEl && attrLocal(uEl, 'val') !== 'none') underline = true;
            if (firstChild(rPr, 'strike')) strike = true;
            const colEl = firstChild(rPr, 'color');
            const cVal = attrLocal(colEl, 'val');
            if (cVal && /^[0-9a-fA-F]{6}$/.test(cVal) && cVal.toLowerCase() !== '000000') {
              color = '#' + cVal;
            }
            const szEl = firstChild(rPr, 'sz');
            const halfPt = Number(attrLocal(szEl, 'val'));
            if (halfPt >= 16 && halfPt <= 96) sizePt = halfPt / 2;
          }

          for (const item of localChildren(r)) {
            if (item.localName === 't') {
              const txt = item.textContent || '';
              if (!txt) continue;
              hasContent = true;
              const span = el('span', '', txt);
              if (bold) span.style.fontWeight = '700';
              if (italic) span.style.fontStyle = 'italic';
              if (underline && strike) span.style.textDecoration = 'underline line-through';
              else if (underline) span.style.textDecoration = 'underline';
              else if (strike) span.style.textDecoration = 'line-through';
              if (color) span.style.color = color;
              if (sizePt && tag === 'p') span.style.fontSize = `${sizePt}pt`;
              block.appendChild(span);
            } else if (item.localName === 'br') {
              block.appendChild(document.createElement('br'));
            } else if (item.localName === 'tab') {
              block.appendChild(document.createTextNode('    '));
            } else if (item.localName === 'drawing' || item.localName === 'pict') {
              const blips = item.getElementsByTagNameNS('*', 'blip');
              for (const b of blips) {
                const rId = attrLocal(b, 'embed');
                const url = rId ? await getMediaUrl(rId) : null;
                if (url) {
                  hasContent = true;
                  const img = document.createElement('img');
                  img.src = url;
                  img.alt = '';
                  block.appendChild(img);
                }
              }
            }
          }
        }
      }
      return { block, isList, hasContent };
    }

    let currentList = null;
    for (const node of localChildren(body)) {
      if (node.localName === 'p') {
        const { block, isList, hasContent } = await renderParagraph(node);
        if (!hasContent) {
          currentList = null;
          continue;
        }
        if (isList) {
          if (!currentList) {
            currentList = document.createElement('ul');
            paper.appendChild(currentList);
          }
          currentList.appendChild(block);
        } else {
          currentList = null;
          paper.appendChild(block);
        }
      } else if (node.localName === 'tbl') {
        currentList = null;
        const tbl = document.createElement('table');
        const tbody = document.createElement('tbody');
        const rows = localChildren(node, 'tr');
        for (let rIdx = 0; rIdx < rows.length; rIdx++) {
          const tr = document.createElement('tr');
          for (const tc of localChildren(rows[rIdx], 'tc')) {
            const cell = document.createElement(rIdx === 0 ? 'th' : 'td');
            const tcPr = firstChild(tc, 'tcPr');
            const gs = tcPr ? firstChild(tcPr, 'gridSpan') : null;
            const spanVal = Number(attrLocal(gs, 'val'));
            if (spanVal > 1) cell.colSpan = spanVal;
            for (const cp of localChildren(tc, 'p')) {
              const { block, hasContent } = await renderParagraph(cp);
              if (hasContent) cell.appendChild(block);
            }
            tr.appendChild(cell);
          }
          tbody.appendChild(tr);
        }
        tbl.appendChild(tbody);
        paper.appendChild(tbl);
      }
    }

    if (!paper.childNodes.length) {
      paper.appendChild(el('p', '', 'Документ не содержит отображаемого текста.'));
    }
    const stage = $('stage');
    clearEl(stage);
    stage.appendChild(paper);
  }

  // ---- 3. XLSX Renderer ----
  function colToIndex(ref) {
    const m = /^([A-Z]+)/i.exec(ref || '');
    if (!m) return -1;
    let idx = 0;
    const s = m[1].toUpperCase();
    for (let i = 0; i < s.length; i++) idx = idx * 26 + (s.charCodeAt(i) - 64);
    return idx - 1;
  }

  function indexToCol(idx) {
    let s = '';
    let n = idx + 1;
    while (n > 0) {
      const rem = (n - 1) % 26;
      s = String.fromCharCode(65 + rem) + s;
      n = Math.floor((n - 1) / 26);
    }
    return s;
  }

  function renderSpreadsheet(sheets) {
    const stage = $('stage');
    const bar = $('sheet-bar');
    clearEl(bar);
    $('tb-tools').hidden = false;
    $('table-tools').hidden = false;

    let activeIdx = 0;
    let filterText = '';

    function drawSheet(idx) {
      activeIdx = idx;
      clearEl(stage);
      const sheet = sheets[idx] || { name: 'Лист 1', rows: [] };
      const allRows = sheet.rows;
      const q = filterText.trim().toLowerCase();
      const filtered = q
        ? allRows.filter((r, i) => i === 0 || r.some((c) => String(c).toLowerCase().includes(q)))
        : allRows;

      const maxCols = Math.min(80, filtered.reduce((m, r) => Math.max(m, r.length), 1));
      const maxRows = Math.min(2000, filtered.length);
      $('table-count').textContent = `${filtered.length} стр.`;

      const wrap = el('div', 'grid-wrap');
      const tbl = el('table', 'sheet-table');
      const thead = document.createElement('thead');
      const htr = document.createElement('tr');
      htr.appendChild(el('th', 'row-num', '#'));
      for (let c = 0; c < maxCols; c++) htr.appendChild(el('th', '', indexToCol(c)));
      thead.appendChild(htr);
      tbl.appendChild(thead);

      const tbody = document.createElement('tbody');
      for (let r = 0; r < maxRows; r++) {
        const tr = document.createElement('tr');
        tr.appendChild(el('td', 'row-num', String(r + 1)));
        const row = filtered[r] || [];
        for (let c = 0; c < maxCols; c++) {
          tr.appendChild(el('td', '', row[c] !== undefined ? String(row[c]) : ''));
        }
        tbody.appendChild(tr);
      }
      tbl.appendChild(tbody);
      wrap.appendChild(tbl);
      stage.appendChild(wrap);

      if (filtered.length > maxRows) {
        stage.appendChild(el('div', 'doc-note',
          `Показаны первые ${maxRows} из ${filtered.length} строк. Скачайте файл для работы со всей таблицей.`));
      }

      for (const btn of bar.querySelectorAll('.sheet-tab')) {
        btn.classList.toggle('active', Number(btn.dataset.idx) === idx);
      }
    }

    if (sheets.length > 1) {
      bar.hidden = false;
      sheets.forEach((sh, i) => {
        const b = el('button', 'sheet-tab' + (i === 0 ? ' active' : ''), sh.name);
        b.type = 'button';
        b.dataset.idx = String(i);
        b.addEventListener('click', () => drawSheet(i));
        bar.appendChild(b);
      });
    } else {
      bar.hidden = true;
    }

    const searchInput = $('table-search');
    searchInput.value = '';
    searchInput.oninput = () => {
      filterText = searchInput.value;
      drawSheet(activeIdx);
    };

    drawSheet(0);
  }

  async function renderXlsx(buf) {
    const zip = await unzipEntries(buf);
    const sharedStrings = [];
    const ssStr = await zip.readText('xl/sharedStrings.xml');
    if (ssStr) {
      const sdoc = parseXml(ssStr);
      for (const si of sdoc.getElementsByTagNameNS('*', 'si')) {
        let txt = '';
        for (const t of si.getElementsByTagNameNS('*', 't')) txt += t.textContent || '';
        sharedStrings.push(txt);
      }
    }

    const relMap = new Map();
    const relsStr = await zip.readText('xl/_rels/workbook.xml.rels');
    if (relsStr) {
      const rdoc = parseXml(relsStr);
      for (const rel of rdoc.getElementsByTagName('*')) {
        if (rel.localName === 'Relationship') {
          relMap.set(rel.getAttribute('Id'), rel.getAttribute('Target'));
        }
      }
    }

    const sheetSpecs = [];
    const wbStr = await zip.readText('xl/workbook.xml');
    if (wbStr) {
      const wb = parseXml(wbStr);
      for (const sh of wb.getElementsByTagNameNS('*', 'sheet')) {
        const name = sh.getAttribute('name') || `Лист ${sheetSpecs.length + 1}`;
        const rId = attrLocal(sh, 'id');
        let target = relMap.get(rId) || '';
        if (target) {
          target = target.startsWith('/') ? target.slice(1) : `xl/${target.replace(/^\.\//, '')}`;
          sheetSpecs.push({ name, path: target });
        }
      }
    }
    if (!sheetSpecs.length) {
      for (const k of zip.entries.keys()) {
        if (/^xl\/worksheets\/sheet\d+\.xml$/i.test(k)) {
          sheetSpecs.push({ name: `Лист ${sheetSpecs.length + 1}`, path: k });
        }
      }
    }
    if (!sheetSpecs.length) throw new Error('В XLSX не найдены листы таблицы');

    const sheets = [];
    for (const spec of sheetSpecs) {
      const sxml = await zip.readText(spec.path);
      if (!sxml) continue;
      const doc = parseXml(sxml);
      const rows = [];
      for (const rowEl of doc.getElementsByTagNameNS('*', 'row')) {
        const arr = [];
        for (const cEl of localChildren(rowEl, 'c')) {
          const ref = cEl.getAttribute('r') || '';
          const colIdx = colToIndex(ref);
          const type = cEl.getAttribute('t') || '';
          let val = '';
          if (type === 's') {
            const v = firstChild(cEl, 'v');
            val = sharedStrings[Number(v ? v.textContent : -1)] ?? '';
          } else if (type === 'inlineStr') {
            const isEl = firstChild(cEl, 'is');
            if (isEl) {
              for (const t of isEl.getElementsByTagNameNS('*', 't')) val += t.textContent || '';
            }
          } else if (type === 'b') {
            const v = firstChild(cEl, 'v');
            val = v && v.textContent === '1' ? 'ИСТИНА' : 'ЛОЖЬ';
          } else {
            const v = firstChild(cEl, 'v');
            val = v ? (v.textContent || '') : '';
          }
          if (colIdx >= 0) {
            while (arr.length <= colIdx) arr.push('');
            arr[colIdx] = val;
          } else {
            arr.push(val);
          }
        }
        if (arr.some((x) => x !== '')) rows.push(arr);
      }
      sheets.push({ name: spec.name, rows });
    }
    renderSpreadsheet(sheets);
  }

  // ---- 4. PPTX Renderer ----
  async function renderPptx(buf) {
    const zip = await unzipEntries(buf);
    const slidePaths = [];
    for (const k of zip.entries.keys()) {
      const m = /^ppt\/slides\/slide(\d+)\.xml$/i.exec(k);
      if (m) slidePaths.push({ num: Number(m[1]), path: k });
    }
    slidePaths.sort((a, b) => a.num - b.num);
    if (!slidePaths.length) throw new Error('В PPTX не найдены слайды');

    $('tb-tools').hidden = false;
    $('slide-tools').hidden = false;
    $('slide-count').textContent = `Слайдов: ${slidePaths.length}`;

    const stage = $('stage');
    clearEl(stage);

    for (let i = 0; i < slidePaths.length; i++) {
      const sp = slidePaths[i];
      const xmlStr = await zip.readText(sp.path);
      if (!xmlStr) continue;
      const xml = parseXml(xmlStr);

      const relMap = new Map();
      const relPath = sp.path.replace('ppt/slides/', 'ppt/slides/_rels/') + '.rels';
      const relStr = await zip.readText(relPath);
      if (relStr) {
        const rdoc = parseXml(relStr);
        for (const rel of rdoc.getElementsByTagName('*')) {
          if (rel.localName === 'Relationship') {
            relMap.set(rel.getAttribute('Id'), rel.getAttribute('Target'));
          }
        }
      }

      const card = el('section', 'slide-card');
      card.appendChild(el('span', 'slide-num', `Слайд ${i + 1} / ${slidePaths.length}`));

      let firstTextDone = false;
      for (const pNode of xml.getElementsByTagNameNS('*', 'p')) {
        let line = '';
        for (const t of pNode.getElementsByTagNameNS('*', 't')) line += t.textContent || '';
        line = line.trim();
        if (!line) continue;
        if (!firstTextDone) {
          card.appendChild(el('h2', '', line));
          firstTextDone = true;
        } else {
          card.appendChild(el('p', '', line));
        }
      }

      for (const blip of xml.getElementsByTagNameNS('*', 'blip')) {
        const rId = attrLocal(blip, 'embed');
        const target = relMap.get(rId);
        if (!target) continue;
        const clean = target.replace(/^(\.\.\/)+/, 'ppt/');
        const bytes = await zip.readEntry(clean);
        if (bytes) {
          const img = document.createElement('img');
          img.src = URL.createObjectURL(new Blob([bytes], { type: guessImgMime(clean) }));
          img.alt = '';
          card.appendChild(img);
        }
      }

      if (card.childNodes.length === 1) {
        card.appendChild(el('p', '', '(Графический слайд без текста)'));
      }
      stage.appendChild(card);
    }
  }

  // ---- 5. OpenDocument (ODT / ODS / ODP) ----
  async function renderOpenDoc(buf, ext) {
    const zip = await unzipEntries(buf);
    const contentStr = await zip.readText('content.xml');
    if (!contentStr) throw new Error('Не найден content.xml в OpenDocument');
    const xml = parseXml(contentStr);

    if (ext === 'ods') {
      const sheets = [];
      for (const tbl of xml.getElementsByTagNameNS('*', 'table')) {
        const name = attrLocal(tbl, 'name') || `Лист ${sheets.length + 1}`;
        const rows = [];
        for (const tr of localChildren(tbl, 'table-row')) {
          const arr = [];
          for (const tc of localChildren(tr, 'table-cell')) {
            const rep = Math.min(50, Number(attrLocal(tc, 'number-columns-repeated')) || 1);
            const txt = (tc.textContent || '').trim();
            for (let k = 0; k < rep; k++) arr.push(txt);
          }
          while (arr.length && arr[arr.length - 1] === '') arr.pop();
          if (arr.length) rows.push(arr);
        }
        sheets.push({ name, rows });
      }
      renderSpreadsheet(sheets.length ? sheets : [{ name: 'Лист 1', rows: [] }]);
      return;
    }

    if (ext === 'odp') {
      const stage = $('stage');
      clearEl(stage);
      const pages = Array.from(xml.getElementsByTagNameNS('*', 'page'));
      $('tb-tools').hidden = false;
      $('slide-tools').hidden = false;
      $('slide-count').textContent = `Слайдов: ${pages.length}`;
      pages.forEach((pg, idx) => {
        const card = el('section', 'slide-card');
        card.appendChild(el('span', 'slide-num', `Слайд ${idx + 1} / ${pages.length}`));
        let first = true;
        for (const p of pg.getElementsByTagNameNS('*', 'p')) {
          const t = (p.textContent || '').trim();
          if (!t) continue;
          card.appendChild(el(first ? 'h2' : 'p', '', t));
          first = false;
        }
        stage.appendChild(card);
      });
      return;
    }

    // ODT
    const paper = el('article', 'doc-paper');
    const textBody = xml.getElementsByTagNameNS('*', 'text')[0];
    if (textBody) {
      for (const child of localChildren(textBody)) {
        if (child.localName === 'h') {
          const lvl = Math.min(4, Math.max(1, Number(attrLocal(child, 'outline-level')) || 2));
          const t = (child.textContent || '').trim();
          if (t) paper.appendChild(el(`h${lvl}`, '', t));
        } else if (child.localName === 'p') {
          const t = (child.textContent || '').trim();
          if (t) paper.appendChild(el('p', '', t));
        } else if (child.localName === 'list') {
          const ul = document.createElement('ul');
          for (const li of child.getElementsByTagNameNS('*', 'list-item')) {
            const t = (li.textContent || '').trim();
            if (t) ul.appendChild(el('li', '', t));
          }
          if (ul.childNodes.length) paper.appendChild(ul);
        } else if (child.localName === 'table') {
          const tbl = document.createElement('table');
          for (const tr of localChildren(child, 'table-row')) {
            const row = document.createElement('tr');
            for (const tc of localChildren(tr, 'table-cell')) {
              row.appendChild(el('td', '', (tc.textContent || '').trim()));
            }
            tbl.appendChild(row);
          }
          paper.appendChild(tbl);
        }
      }
    }
    const stage = $('stage');
    clearEl(stage);
    stage.appendChild(paper);
  }

  // ---- 6. Legacy Binary .DOC / .XLS Local Text Extractor ----
  function renderLegacyBinary(buf, ext) {
    const u8 = new Uint8Array(buf);
    // Check if the file is actually RTF disguised as .doc!
    if (u8.length > 5 && u8[0] === 0x7b && u8[1] === 0x5c && u8[2] === 0x72 && u8[3] === 0x74 && u8[4] === 0x66) {
      renderRtf(buf);
      return;
    }

    // Extract clean UTF-16LE text runs (Word 97-2003 stores Unicode text as UTF-16LE).
    const dv = new DataView(buf);
    const chunks = [];
    let cur = '';
    for (let i = 0; i + 1 < u8.length; i += 2) {
      const code = dv.getUint16(i, true);
      const isText =
        (code >= 0x0020 && code <= 0x007e) ||
        (code >= 0x0400 && code <= 0x04ff) ||
        code === 0x000d || code === 0x000a || code === 0x0009 ||
        code === 0x00ab || code === 0x00bb || code === 0x2013 || code === 0x2014 || code === 0x2116;
      if (isText) {
        cur += (code === 0x000d ? '\n' : String.fromCharCode(code));
      } else {
        if (cur.trim().length >= 8 && /[A-Za-zА-Яа-яЁё0-9]{3}/.test(cur)) {
          chunks.push(cur.trim());
        }
        cur = '';
      }
    }
    if (cur.trim().length >= 8) chunks.push(cur.trim());

    // Filter out obvious OLE stream names.
    const cleanLines = chunks
      .join('\n')
      .split(/\n+/)
      .map((s) => s.trim())
      .filter((s) => s.length >= 3 && !/^(Root Entry|WordDocument|1Table|0Table|SummaryInformation|DocumentSummaryInformation|CompObj|MsoDataStore|Normal|Times New Roman|Calibri|Cambria)$/i.test(s));

    const stage = $('stage');
    clearEl(stage);
    stage.appendChild(el('div', 'doc-note',
      `Старый бинарный формат .${ext} (Office 97–2003): показан локально извлечённый текст без форматирования. Нажмите «Скачать файл», чтобы открыть его полностью.`));
    const paper = el('article', 'doc-paper');
    if (cleanLines.length) {
      for (const line of cleanLines.slice(0, 1500)) {
        paper.appendChild(el('p', '', line));
      }
    } else {
      paper.appendChild(el('p', '', 'Не удалось извлечь читаемый текст из этого бинарного файла — воспользуйтесь кнопкой «Скачать файл».'));
    }
    stage.appendChild(paper);
  }

  // ---- 7. RTF Local Parser (supports Cyrillic CP1251 \'xx and \uN) ----
  function renderRtf(buf) {
    const raw = new TextDecoder('latin1').decode(new Uint8Array(buf));
    const cp1251 = new TextDecoder('windows-1251');
    const skipGroups = new Set(['fonttbl', 'colortbl', 'stylesheet', 'info', 'pict', 'object', 'header', 'footer', 'listtable', 'listoverridetable', 'revtbl']);
    const stack = [];
    let skipDepth = 0;
    let out = '';
    let i = 0;

    while (i < raw.length) {
      const ch = raw[i];
      if (ch === '{') {
        stack.push(skipDepth > 0);
        if (skipDepth > 0) skipDepth++;
        i++;
      } else if (ch === '}') {
        stack.pop();
        if (skipDepth > 0) skipDepth--;
        i++;
      } else if (ch === '\\') {
        i++;
        if (i >= raw.length) break;
        const c = raw[i];
        if (c === '\\' || c === '{' || c === '}') {
          if (skipDepth === 0) out += c;
          i++;
        } else if (c === '~') {
          if (skipDepth === 0) out += '\u00a0';
          i++;
        } else if (c === '\'') {
          // Collect consecutive \'xx bytes for CP1251 decoding
          const bytes = [];
          while (i + 2 < raw.length && raw[i] === '\'') {
            const hex = raw.slice(i + 1, i + 3);
            if (!/^[0-9a-fA-F]{2}$/.test(hex)) break;
            bytes.push(parseInt(hex, 16));
            i += 3;
            if (raw[i] === '\\' && raw[i + 1] === '\'') i++;
            else break;
          }
          if (skipDepth === 0 && bytes.length) {
            out += cp1251.decode(new Uint8Array(bytes));
          }
        } else if (c === '*') {
          if (skipDepth === 0) skipDepth = 1;
          i++;
        } else if (/[a-zA-Z]/.test(c)) {
          let word = '';
          while (i < raw.length && /[a-zA-Z]/.test(raw[i])) word += raw[i++];
          let numStr = '';
          if (raw[i] === '-' || /[0-9]/.test(raw[i])) {
            if (raw[i] === '-') numStr += raw[i++];
            while (i < raw.length && /[0-9]/.test(raw[i])) numStr += raw[i++];
          }
          if (raw[i] === ' ') i++;

          if (skipGroups.has(word) && skipDepth === 0) {
            skipDepth = 1;
          } else if (skipDepth === 0) {
            if (word === 'par' || word === 'line') out += '\n';
            else if (word === 'tab') out += '\t';
            else if (word === 'u' && numStr) {
              let code = parseInt(numStr, 10);
              if (code < 0) code += 65536;
              out += String.fromCharCode(code);
              if (raw[i] === '?') i++;
            }
          }
        } else {
          i++;
        }
      } else if (ch === '\r' || ch === '\n') {
        i++;
      } else {
        if (skipDepth === 0) out += ch;
        i++;
      }
    }

    const paper = el('article', 'doc-paper');
    for (const para of out.split(/\n+/)) {
      const t = para.trim();
      if (t) paper.appendChild(el('p', '', t));
    }
    const stage = $('stage');
    clearEl(stage);
    stage.appendChild(paper);
  }

  // ---- 8. CSV / TSV Parser ----
  function renderCsv(buf, ext) {
    const text = decodeTextSmart(new Uint8Array(buf));
    const sample = text.slice(0, 4096);
    let delim = ext === 'tsv' ? '\t' : ',';
    if (ext !== 'tsv') {
      const semis = (sample.match(/;/g) || []).length;
      const commas = (sample.match(/,/g) || []).length;
      const tabs = (sample.match(/\t/g) || []).length;
      if (tabs > semis && tabs > commas) delim = '\t';
      else if (semis > commas) delim = ';';
    }

    const rows = [];
    let row = [];
    let field = '';
    let inQuotes = false;
    for (let i = 0; i < text.length; i++) {
      const ch = text[i];
      if (inQuotes) {
        if (ch === '"' && text[i + 1] === '"') { field += '"'; i++; }
        else if (ch === '"') inQuotes = false;
        else field += ch;
      } else {
        if (ch === '"') inQuotes = true;
        else if (ch === delim) { row.push(field); field = ''; }
        else if (ch === '\r' || ch === '\n') {
          if (ch === '\r' && text[i + 1] === '\n') i++;
          row.push(field);
          if (row.some((c) => c !== '')) rows.push(row);
          row = [];
          field = '';
        } else {
          field += ch;
        }
      }
    }
    row.push(field);
    if (row.some((c) => c !== '')) rows.push(row);
    renderSpreadsheet([{ name: ext.toUpperCase(), rows }]);
  }

  // ---- 9. Safe Markdown Renderer (DOM-only, zero innerHTML) ----
  function appendInlineMd(parent, text) {
    const re = /(\*\*[^*]+\*\*|`[^`]+`|\*[^*]+\*)/g;
    let last = 0;
    let m;
    while ((m = re.exec(text)) !== null) {
      if (m.index > last) parent.appendChild(document.createTextNode(text.slice(last, m.index)));
      const tok = m[0];
      if (tok.startsWith('**')) parent.appendChild(el('strong', '', tok.slice(2, -2)));
      else if (tok.startsWith('`')) parent.appendChild(el('code', '', tok.slice(1, -1)));
      else if (tok.startsWith('*')) parent.appendChild(el('em', '', tok.slice(1, -1)));
      last = re.lastIndex;
    }
    if (last < text.length) parent.appendChild(document.createTextNode(text.slice(last)));
  }

  function renderMarkdown(buf) {
    const text = decodeTextSmart(new Uint8Array(buf));
    const paper = el('article', 'doc-paper');
    const lines = text.split(/\r?\n/);
    let inCode = false;
    let codeBuf = [];
    let ul = null;

    for (const line of lines) {
      if (line.trim().startsWith('```')) {
        ul = null;
        if (!inCode) {
          inCode = true;
          codeBuf = [];
        } else {
          inCode = false;
          const pre = document.createElement('pre');
          pre.appendChild(el('code', '', codeBuf.join('\n')));
          paper.appendChild(pre);
        }
        continue;
      }
      if (inCode) { codeBuf.push(line); continue; }
      const trimmed = line.trim();
      if (!trimmed) { ul = null; continue; }
      const hm = /^(#{1,6})\s+(.*)$/.exec(trimmed);
      if (hm) {
        ul = null;
        const h = document.createElement(`h${hm[1].length}`);
        appendInlineMd(h, hm[2]);
        paper.appendChild(h);
      } else if (/^[-*_]{3,}$/.test(trimmed)) {
        ul = null;
        paper.appendChild(document.createElement('hr'));
      } else if (trimmed.startsWith('> ')) {
        ul = null;
        const bq = document.createElement('blockquote');
        appendInlineMd(bq, trimmed.slice(2));
        paper.appendChild(bq);
      } else if (/^[-*+]\s+/.test(trimmed)) {
        if (!ul) { ul = document.createElement('ul'); paper.appendChild(ul); }
        const li = document.createElement('li');
        appendInlineMd(li, trimmed.replace(/^[-*+]\s+/, ''));
        ul.appendChild(li);
      } else {
        ul = null;
        const p = document.createElement('p');
        appendInlineMd(p, trimmed);
        paper.appendChild(p);
      }
    }
    const stage = $('stage');
    clearEl(stage);
    stage.appendChild(paper);
  }

  // ---- 10. JSON / XML / Plain Text Renderer ----
  function renderTextOrJson(buf, ext) {
    let text = decodeTextSmart(new Uint8Array(buf));
    let isJson = false;
    if (ext === 'json') {
      try {
        text = JSON.stringify(JSON.parse(text), null, 2);
        isJson = true;
      } catch (_) {}
    }

    const lines = text.split(/\r?\n/);
    const maxLines = Math.min(4000, lines.length);
    const box = el('div', 'code-box');
    const jsonTokenRe = /("(\\u[\da-fA-F]{4}|\\[^u]|[^\\"])*"(\s*:)?|\b(true|false|null)\b|-?\d+(?:\.\d*)?(?:[eE][+\-]?\d+)?)/g;

    for (let i = 0; i < maxLines; i++) {
      const row = el('div', 'code-line');
      row.appendChild(el('span', 'ln', String(i + 1)));
      const lc = el('span', 'lc');
      if (isJson) {
        const line = lines[i];
        let last = 0;
        let m;
        jsonTokenRe.lastIndex = 0;
        while ((m = jsonTokenRe.exec(line)) !== null) {
          if (m.index > last) lc.appendChild(document.createTextNode(line.slice(last, m.index)));
          const tok = m[0];
          let cls = 'j-num';
          if (tok.startsWith('"')) cls = tok.endsWith(':') ? 'j-key' : 'j-str';
          else if (tok === 'true' || tok === 'false') cls = 'j-bool';
          else if (tok === 'null') cls = 'j-null';
          lc.appendChild(el('span', cls, tok));
          last = jsonTokenRe.lastIndex;
        }
        if (last < line.length) lc.appendChild(document.createTextNode(line.slice(last)));
      } else {
        lc.textContent = lines[i];
      }
      row.appendChild(lc);
      box.appendChild(row);
    }

    const stage = $('stage');
    clearEl(stage);
    stage.appendChild(box);
    if (lines.length > maxLines) {
      stage.appendChild(el('div', 'doc-note',
        `Показаны первые ${maxLines} из ${lines.length} строк. Скачайте файл для полного просмотра.`));
    }
  }

  function showErrorCard(title, detail) {
    const stage = $('stage');
    clearEl(stage);
    const card = el('div', 'state-card');
    card.appendChild(el('div', 'state-title', title));
    card.appendChild(el('div', 'state-sub', detail));
    const acts = el('div', 'state-actions');
    const dl = el('button', 'btn btn-primary', 'Скачать файл');
    dl.type = 'button';
    dl.addEventListener('click', triggerDownload);
    const orig = el('button', 'btn btn-ghost', 'Открыть оригинал');
    orig.type = 'button';
    orig.addEventListener('click', triggerOpenOriginal);
    acts.appendChild(dl);
    acts.appendChild(orig);
    card.appendChild(acts);
    stage.appendChild(card);
  }

  // ---- Actions ----
  let sessionId = new URLSearchParams(location.search).get('id') || '';
  let currentMeta = null;

  async function triggerDownload() {
    if (!sessionId) return;
    const btn = $('btn-download');
    const bBtn = $('banner-download');
    btn.disabled = true;
    bBtn.disabled = true;
    const res = await sendIpc('averoPreviewDownload', sessionId);
    btn.disabled = false;
    bBtn.disabled = false;

    if (res && res.ok) {
      if (res.delegated) {
        showToast('Загрузка передана менеджеру загрузок Avero');
        return;
      }
      const banner = $('dl-banner');
      banner.hidden = false;
      banner.classList.add('saved');
      $('dl-banner-msg').textContent = `Сохранено в «Загрузки»: ${res.filename}`;
      bBtn.textContent = 'Скачать ещё раз';
      const rev = $('banner-reveal');
      rev.hidden = false;
      rev.onclick = () => sendIpc('averoPreviewReveal', res.path);
      showToast(`Сохранено: ${res.filename}`, res.path);
    } else {
      showToast((res && res.error) || 'Не удалось скачать файл');
    }
  }

  async function triggerOpenOriginal() {
    if (!sessionId) return;
    await sendIpc('averoPreviewOpenOriginal', sessionId);
  }

  $('btn-download').addEventListener('click', triggerDownload);
  $('banner-download').addEventListener('click', triggerDownload);
  $('btn-original').addEventListener('click', triggerOpenOriginal);
  $('btn-print').addEventListener('click', () => window.print());
  $('banner-close').addEventListener('click', () => { $('dl-banner').hidden = true; });
  $('toast-reveal').addEventListener('click', () => {
    if (lastSavedPath) sendIpc('averoPreviewReveal', lastSavedPath);
  });

  // ---- Bootstrap ----
  async function init() {
    if (!sessionId) {
      showErrorCard('Нет файла для предпросмотра', 'Откройте любой документ (PDF, DOCX, XLSX, PPTX, TXT) в Avero.');
      return;
    }

    const meta = await sendIpc('averoPreviewLoad', sessionId);
    currentMeta = meta;
    const ext = (meta.ext || 'file').toLowerCase();
    const fname = meta.filename || 'Документ';
    document.title = `${fname} — Предпросмотр Avero`;

    const badge = $('ext-badge');
    badge.textContent = ext.toUpperCase();
    badge.className = `ext-badge ${badgeClass(ext)}`;
    $('file-name').textContent = fname;
    $('file-name').title = fname;

    const subParts = [];
    if (meta.size >= 0) subParts.push(fmtSize(meta.size));
    if (meta.host) subParts.push(meta.host);
    $('file-sub').textContent = subParts.join(' • ') || 'Локальный предпросмотр Avero';
    $('dl-banner-msg').textContent =
      `Предпросмотр «${fname}» (локально, без облака). Хотите скачать файл на компьютер?`;

    if (!meta.ok) {
      showErrorCard('Предпросмотр недоступен', meta.error || 'Не удалось загрузить файл.');
      return;
    }

    try {
      if (ext === 'pdf') {
        renderPdfViewer(meta);
        return;
      }
      const dataRes = await sendIpc('averoPreviewGetData', sessionId);
      if (!dataRes || !dataRes.ok || !dataRes.base64) {
        throw new Error('Не удалось получить содержимое файла');
      }
      const buf = base64ToArrayBuffer(dataRes.base64);

      if (ext === 'docx') await renderDocx(buf);
      else if (ext === 'xlsx') await renderXlsx(buf);
      else if (ext === 'pptx') await renderPptx(buf);
      else if (ext === 'odt' || ext === 'ods' || ext === 'odp') await renderOpenDoc(buf, ext);
      else if (ext === 'doc' || ext === 'xls') renderLegacyBinary(buf, ext);
      else if (ext === 'rtf') renderRtf(buf);
      else if (ext === 'csv' || ext === 'tsv') renderCsv(buf, ext);
      else if (ext === 'md' || ext === 'markdown') renderMarkdown(buf);
      else renderTextOrJson(buf, ext);
    } catch (err) {
      showErrorCard('Не удалось отобразить документ',
        (err && err.message) ? `${err.message}. Вы можете скачать файл и открыть его локально.` : 'Неизвестный формат файла.');
    }
  }

  init();
})();
