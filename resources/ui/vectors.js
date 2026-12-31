'use strict';
// Векторные процедурные узоры для фона новой вкладки Avero.
// Все рисунки генерируются локально на <canvas> с учётом devicePixelRatio.
// Без внешних ресурсов; при отключённой анимации рисуется один статичный кадр (0% CPU).

const AVERO_VECTOR_PATTERNS = [
  { id: 'none', title: 'Нет' },
  { id: 'web', title: 'Паутина' },
  { id: 'constellation', title: 'Созвездие' },
  { id: 'hex', title: 'Соты' },
  { id: 'waves', title: 'Волны' },
  { id: 'circuit', title: 'Схема' },
  { id: 'topo', title: 'Контуры' },
  { id: 'snow', title: 'Снегопад' },
];

class AveroVectorRenderer {
  constructor(canvas) {
    this.canvas = canvas;
    this.ctx = canvas.getContext('2d');
    this.opts = {
      pattern: 'none',
      opacity: 35,
      density: 2,
      colorMode: 'accent', // 'accent' | 'text' | 'white'
      animate: false,
      interactive: true,
    };
    this.raf = 0;
    this.moveRaf = 0;
    this.time = 0;
    this.lastTs = 0;
    this.lastFrameTs = 0;
    this.cachedColor = '#5b6cff';
    this.w = 0;
    this.h = 0;
    this.dpr = 1;
    this.mouse = { x: -9999, y: -9999, active: false };
    this.nodes = [];
    this.circuits = [];
    this.flakes = [];
    this._onResize = () => this.resize();
    this._scheduleStaticRedraw = () => {
      if (this.moveRaf || this.opts.animate || !this.opts.interactive || this.opts.pattern === 'none') return;
      this.moveRaf = requestAnimationFrame(() => {
        this.moveRaf = 0;
        if (!this.opts.animate && this.opts.pattern !== 'none') {
          this.drawFrame(this.time);
        }
      });
    };
    this._onMove = (e) => {
      this.mouse.x = e.clientX;
      this.mouse.y = e.clientY;
      this.mouse.active = true;
      this._scheduleStaticRedraw();
    };
    this._onLeave = () => {
      this.mouse.active = false;
      this.mouse.x = -9999;
      this.mouse.y = -9999;
      this._scheduleStaticRedraw();
    };
    this._onVis = () => {
      if (document.hidden) this.stopLoop();
      else if (this.opts.pattern !== 'none' && this.opts.animate) this.startLoop();
    };

    window.addEventListener('resize', this._onResize);
    window.addEventListener('mousemove', this._onMove, { passive: true });
    window.addEventListener('mouseleave', this._onLeave, { passive: true });
    document.addEventListener('visibilitychange', this._onVis);
    this.resize();
  }

  configure(next) {
    const prevPattern = this.opts.pattern;
    const prevDensity = this.opts.density;
    const prevAnimate = this.opts.animate;
    this.opts = { ...this.opts, ...next };
    this.canvas.style.opacity = String(Math.max(0, Math.min(100, Number(this.opts.opacity) || 0)) / 100);
    this.refreshColor();

    if (this.opts.pattern === 'none') {
      this.stopLoop();
      this.ctx.clearRect(0, 0, this.w, this.h);
      this.canvas.hidden = true;
      return;
    }

    this.canvas.hidden = false;
    if (prevAnimate !== this.opts.animate) {
      this.resize();
    } else if (prevPattern !== this.opts.pattern || prevDensity !== this.opts.density) {
      this.rebuildSeeds();
    }

    if (this.opts.animate && !document.hidden) {
      this.startLoop();
    } else {
      this.stopLoop();
      this.drawFrame(this.time);
    }
  }

  resize() {
    const dprCap = this.opts.animate ? 1.25 : 1.5;
    this.dpr = Math.min(window.devicePixelRatio || 1, dprCap);
    this.w = window.innerWidth;
    this.h = window.innerHeight;
    this.canvas.width = Math.max(1, Math.round(this.w * this.dpr));
    this.canvas.height = Math.max(1, Math.round(this.h * this.dpr));
    this.ctx.setTransform(this.dpr, 0, 0, this.dpr, 0, 0);
    this.rebuildSeeds();
    if (this.opts.pattern !== 'none') {
      this.drawFrame(this.time);
    }
  }

  refreshColor() {
    if (this.opts.colorMode === 'white') {
      this.cachedColor = '#ffffff';
      return;
    }
    const cs = getComputedStyle(document.body);
    if (this.opts.colorMode === 'text') {
      if (document.body.classList.contains('on-dark')) {
        this.cachedColor = '#ffffff';
      } else if (document.body.classList.contains('on-light')) {
        this.cachedColor = '#161822';
      } else {
        this.cachedColor = cs.getPropertyValue('--text').trim() || '#808090';
      }
      return;
    }
    this.cachedColor = cs.getPropertyValue('--accent').trim() || '#5b6cff';
  }

  getStrokeColor() {
    return this.cachedColor || '#5b6cff';
  }

  // Детерминированный генератор для стабильных узоров.
  mulberry32(seed) {
    let a = seed >>> 0;
    return () => {
      a |= 0; a = (a + 0x6D2B79F5) | 0;
      let t = Math.imul(a ^ (a >>> 15), 1 | a);
      t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
      return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
  }

  rebuildSeeds() {
    const density = Number(this.opts.density) || 2;
    const rand = this.mulberry32(1337 + density * 97);
    const area = Math.max(1, this.w * this.h);

    // Узлы для созвездия
    const count = Math.round(Math.min(130, Math.max(24, (area / 22000) * (0.65 + density * 0.35))));
    this.nodes = [];
    for (let i = 0; i < count; i++) {
      this.nodes.push({
        x: rand() * this.w,
        y: rand() * this.h,
        vx: (rand() - 0.5) * 22,
        vy: (rand() - 0.5) * 22,
        r: 1.5 + rand() * 2.0,
      });
    }

    // Линии для микросхемы
    const step = density === 1 ? 68 : density === 3 ? 38 : 52;
    const cols = Math.ceil(this.w / step) + 1;
    const rows = Math.ceil(this.h / step) + 1;
    const traces = Math.round(Math.min(95, (cols * rows) * 0.14));
    this.circuits = [];
    for (let i = 0; i < traces; i++) {
      let cx = Math.floor(rand() * cols) * step;
      let cy = Math.floor(rand() * rows) * step;
      const pts = [{ x: cx, y: cy }];
      const segs = 2 + Math.floor(rand() * 4);
      for (let s = 0; s < segs; s++) {
        const dir = Math.floor(rand() * 4);
        const len = (1 + Math.floor(rand() * 3)) * step;
        if (dir === 0) cx += len;
        else if (dir === 1) cy += len;
        else if (dir === 2) { cx += len * 0.5; cy += len * 0.5; }
        else { cx += len * 0.5; cy -= len * 0.5; }
        pts.push({ x: cx, y: cy });
      }
      this.circuits.push({ pts, phase: rand() * Math.PI * 2 });
    }

    // Снежинки для новогоднего снегопада
    const flakeCount = density === 1 ? 55 : density === 3 ? 140 : 95;
    this.flakes = [];
    for (let i = 0; i < flakeCount; i++) {
      this.flakes.push({
        x: rand() * this.w,
        y: rand() * this.h,
        r: 1.1 + rand() * 2.6,
        vy: 18 + rand() * 34,
        phase: rand() * Math.PI * 2,
        amp: 10 + rand() * 20,
        alpha: 0.35 + rand() * 0.55,
      });
    }
  }

  startLoop() {
    if (this.raf) return;
    this.lastTs = performance.now();
    this.lastFrameTs = 0;
    const FRAME_MS = 1000 / 30; // 30 FPS cap to save CPU/GPU on 60-144 Hz displays
    const tick = (ts) => {
      this.raf = requestAnimationFrame(tick);
      if (this.lastFrameTs && (ts - this.lastFrameTs) < FRAME_MS - 1) {
        return;
      }
      this.lastFrameTs = ts;
      const dt = Math.min(0.08, Math.max(0, (ts - this.lastTs) / 1000));
      this.lastTs = ts;
      this.time += dt;
      this.updatePhysics(dt);
      this.drawFrame(this.time);
    };
    this.raf = requestAnimationFrame(tick);
  }

  stopLoop() {
    if (this.raf) {
      cancelAnimationFrame(this.raf);
      this.raf = 0;
    }
    if (this.moveRaf) {
      cancelAnimationFrame(this.moveRaf);
      this.moveRaf = 0;
    }
  }

  updatePhysics(dt) {
    if (this.opts.pattern === 'snow') {
      for (const f of this.flakes) {
        f.y += f.vy * dt;
        f.x += Math.sin(this.time * 0.9 + f.phase) * f.amp * dt;
        if (this.opts.interactive && this.mouse.active) {
          const dx = f.x - this.mouse.x;
          const dy = f.y - this.mouse.y;
          const dist = Math.hypot(dx, dy);
          if (dist < 110 && dist > 1) {
            f.x += (dx / dist) * 24 * dt;
          }
        }
        if (f.y > this.h + 10) {
          f.y = -10;
          f.x = ((f.x % this.w) + this.w) % this.w;
        }
        if (f.x < -10) f.x = this.w + 10;
        else if (f.x > this.w + 10) f.x = -10;
      }
      return;
    }
    if (this.opts.pattern !== 'constellation') return;
    for (const n of this.nodes) {
      n.x += n.vx * dt;
      n.y += n.vy * dt;
      if (n.x < -20) n.x = this.w + 20;
      else if (n.x > this.w + 20) n.x = -20;
      if (n.y < -20) n.y = this.h + 20;
      else if (n.y > this.h + 20) n.y = -20;
    }
  }

  drawFrame(t) {
    const ctx = this.ctx;
    ctx.clearRect(0, 0, this.w, this.h);
    const color = this.getStrokeColor();
    ctx.strokeStyle = color;
    ctx.fillStyle = color;
    ctx.lineCap = 'round';
    ctx.lineJoin = 'round';

    switch (this.opts.pattern) {
      case 'web': this.drawSpiderWeb(ctx, t); break;
      case 'constellation': this.drawConstellation(ctx); break;
      case 'hex': this.drawHexGrid(ctx, t); break;
      case 'waves': this.drawWaves(ctx, t); break;
      case 'circuit': this.drawCircuit(ctx, t); break;
      case 'topo': this.drawTopo(ctx, t); break;
      case 'snow': this.drawSnow(ctx); break;
      default: break;
    }
  }

  // 1. Паутина — две угловые геометрические паутины + лёгкое покачивание нитей и реакция на курсор.
  drawSpiderWeb(ctx, t) {
    const density = Number(this.opts.density) || 2;
    const spokes = density === 1 ? 10 : density === 3 ? 18 : 14;
    const rings = density === 1 ? 6 : density === 3 ? 12 : 9;
    const anim = this.opts.animate ? t : 0;

    const webs = [
      { cx: 0, cy: 0, startA: 0, endA: Math.PI * 0.5, radius: Math.min(this.w, this.h) * 0.68 },
      { cx: this.w, cy: this.h, startA: Math.PI, endA: Math.PI * 1.5, radius: Math.min(this.w, this.h) * 0.56 },
      { cx: this.w, cy: 0, startA: Math.PI * 0.5, endA: Math.PI, radius: Math.min(this.w, this.h) * 0.36 },
    ];

    for (let wi = 0; wi < webs.length; wi++) {
      const wb = webs[wi];
      const angles = [];
      for (let i = 0; i <= spokes; i++) {
        const frac = i / spokes;
        const wobble = Math.sin(anim * 0.7 + i * 1.3 + wi) * 0.012;
        angles.push(wb.startA + (wb.endA - wb.startA) * frac + wobble);
      }

      // Радиальные нити
      ctx.lineWidth = 1.1;
      ctx.globalAlpha = 0.75;
      ctx.beginPath();
      for (const a of angles) {
        ctx.moveTo(wb.cx, wb.cy);
        ctx.lineTo(wb.cx + Math.cos(a) * wb.radius, wb.cy + Math.sin(a) * wb.radius);
      }
      ctx.stroke();

      // Кольцевые провисающие нити
      ctx.lineWidth = 1;
      for (let r = 1; r <= rings; r++) {
        const frac = Math.pow(r / rings, 1.18);
        const rad = wb.radius * frac;
        ctx.globalAlpha = 0.35 + (1 - frac) * 0.5;
        ctx.beginPath();
        for (let i = 0; i < angles.length - 1; i++) {
          const a1 = angles[i];
          const a2 = angles[i + 1];
          const midA = (a1 + a2) * 0.5;
          let x1 = wb.cx + Math.cos(a1) * rad;
          let y1 = wb.cy + Math.sin(a1) * rad;
          let x2 = wb.cx + Math.cos(a2) * rad;
          let y2 = wb.cy + Math.sin(a2) * rad;
          // Лёгкий прогиб внутрь, как у настоящей паутины
          let sag = rad * 0.92;
          let mx = wb.cx + Math.cos(midA) * sag;
          let my = wb.cy + Math.sin(midA) * sag;

          if (this.opts.interactive && this.mouse.active) {
            const dx = mx - this.mouse.x;
            const dy = my - this.mouse.y;
            const dist = Math.hypot(dx, dy);
            if (dist < 140 && dist > 1) {
              const push = (1 - dist / 140) * 16;
              mx += (dx / dist) * push;
              my += (dy / dist) * push;
            }
          }

          if (i === 0) ctx.moveTo(x1, y1);
          ctx.quadraticCurveTo(mx, my, x2, y2);
        }
        ctx.stroke();
      }

      // Небольшие «росинки» на узлах
      ctx.globalAlpha = 0.7;
      for (let r = 2; r <= rings; r += 2) {
        const rad = wb.radius * Math.pow(r / rings, 1.18);
        for (let i = 1; i < angles.length - 1; i += 2) {
          const x = wb.cx + Math.cos(angles[i]) * rad;
          const y = wb.cy + Math.sin(angles[i]) * rad;
          ctx.beginPath();
          ctx.arc(x, y, 1.7, 0, Math.PI * 2);
          ctx.fill();
        }
      }
    }
    ctx.globalAlpha = 1;
  }

  // 2. Созвездие — интерактивная сеть узлов и линий.
  drawConstellation(ctx) {
    const density = Number(this.opts.density) || 2;
    const maxDist = density === 1 ? 150 : density === 3 ? 135 : 145;
    const nodes = this.nodes;

    ctx.lineWidth = 1;
    for (let i = 0; i < nodes.length; i++) {
      const a = nodes[i];
      for (let j = i + 1; j < nodes.length; j++) {
        const b = nodes[j];
        const d = Math.hypot(a.x - b.x, a.y - b.y);
        if (d < maxDist) {
          ctx.globalAlpha = (1 - d / maxDist) * 0.65;
          ctx.beginPath();
          ctx.moveTo(a.x, a.y);
          ctx.lineTo(b.x, b.y);
          ctx.stroke();
        }
      }
      if (this.opts.interactive && this.mouse.active) {
        const dm = Math.hypot(a.x - this.mouse.x, a.y - this.mouse.y);
        if (dm < maxDist * 1.25) {
          ctx.globalAlpha = (1 - dm / (maxDist * 1.25)) * 0.85;
          ctx.beginPath();
          ctx.moveTo(a.x, a.y);
          ctx.lineTo(this.mouse.x, this.mouse.y);
          ctx.stroke();
        }
      }
    }

    ctx.globalAlpha = 0.9;
    for (const n of nodes) {
      ctx.beginPath();
      ctx.arc(n.x, n.y, n.r, 0, Math.PI * 2);
      ctx.fill();
    }
    ctx.globalAlpha = 1;
  }

  // 3. Соты — чистая гексагональная векторная сетка.
  drawHexGrid(ctx, t) {
    const density = Number(this.opts.density) || 2;
    const r = density === 1 ? 54 : density === 3 ? 28 : 40;
    const dx = r * 1.5;
    const dy = r * Math.sqrt(3);
    const anim = this.opts.animate ? t : 0;

    ctx.lineWidth = 1;
    const cols = Math.ceil(this.w / dx) + 2;
    const rows = Math.ceil(this.h / dy) + 2;

    for (let col = -1; col < cols; col++) {
      for (let row = -1; row < rows; row++) {
        const cx = col * dx;
        const cy = row * dy + (col % 2 ? dy / 2 : 0);
        let alpha = 0.28 + 0.14 * Math.sin(anim * 1.1 + col * 0.45 + row * 0.35);
        if (this.opts.interactive && this.mouse.active) {
          const dist = Math.hypot(cx - this.mouse.x, cy - this.mouse.y);
          if (dist < 170) alpha += (1 - dist / 170) * 0.55;
        }
        ctx.globalAlpha = Math.min(1, alpha);
        ctx.beginPath();
        for (let i = 0; i < 6; i++) {
          const ang = (Math.PI / 3) * i;
          const x = cx + r * Math.cos(ang);
          const y = cy + r * Math.sin(ang);
          if (i === 0) ctx.moveTo(x, y);
          else ctx.lineTo(x, y);
        }
        ctx.closePath();
        ctx.stroke();
      }
    }
    ctx.globalAlpha = 1;
  }

  // 4. Волны — плавные гармонические векторные линии.
  drawWaves(ctx, t) {
    const density = Number(this.opts.density) || 2;
    const count = density === 1 ? 6 : density === 3 ? 14 : 10;
    const anim = this.opts.animate ? t : 0;
    ctx.lineWidth = 1.25;

    for (let i = 0; i < count; i++) {
      const baseY = (this.h / (count + 1)) * (i + 1);
      const amp = 18 + (i % 3) * 10;
      const freq = 0.0032 + (i % 4) * 0.0008;
      ctx.globalAlpha = 0.25 + (i / count) * 0.5;
      ctx.beginPath();
      for (let x = 0; x <= this.w; x += 14) {
        let y = baseY
          + Math.sin(x * freq + anim * 0.8 + i * 0.7) * amp
          + Math.cos(x * freq * 0.55 - anim * 0.45 + i) * (amp * 0.45);
        if (this.opts.interactive && this.mouse.active) {
          const dist = Math.hypot(x - this.mouse.x, y - this.mouse.y);
          if (dist < 150) {
            y += Math.sin((1 - dist / 150) * Math.PI) * 18 * (y < this.mouse.y ? -1 : 1);
          }
        }
        if (x === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.stroke();
    }
    ctx.globalAlpha = 1;
  }

  // 5. Схема — минималистичные техно-дорожки с узлами.
  drawCircuit(ctx, t) {
    const anim = this.opts.animate ? t : 0;
    ctx.lineWidth = 1.2;

    for (const tr of this.circuits) {
      const pulse = 0.35 + 0.35 * (0.5 + 0.5 * Math.sin(anim * 1.4 + tr.phase));
      ctx.globalAlpha = pulse;
      ctx.beginPath();
      tr.pts.forEach((p, idx) => {
        if (idx === 0) ctx.moveTo(p.x, p.y);
        else ctx.lineTo(p.x, p.y);
      });
      ctx.stroke();

      const first = tr.pts[0];
      const last = tr.pts[tr.pts.length - 1];
      ctx.globalAlpha = Math.min(1, pulse + 0.25);
      ctx.beginPath();
      ctx.arc(first.x, first.y, 2.5, 0, Math.PI * 2);
      ctx.fill();
      ctx.beginPath();
      ctx.arc(last.x, last.y, 3.2, 0, Math.PI * 2);
      ctx.stroke();
    }
    ctx.globalAlpha = 1;
  }

  // 6. Топографические контуры — плавные замкнутые линии рельефа.
  drawTopo(ctx, t) {
    const density = Number(this.opts.density) || 2;
    const rings = density === 1 ? 7 : density === 3 ? 15 : 11;
    const anim = this.opts.animate ? t * 0.35 : 0;
    const centers = [
      { x: this.w * 0.22, y: this.h * 0.32, s: 1.0 },
      { x: this.w * 0.78, y: this.h * 0.68, s: 0.9 },
    ];
    ctx.lineWidth = 1.1;

    for (let c = 0; c < centers.length; c++) {
      const ctr = centers[c];
      for (let r = 1; r <= rings; r++) {
        const baseR = r * (density === 3 ? 28 : 38) * ctr.s;
        ctx.globalAlpha = 0.2 + (1 - r / (rings + 1)) * 0.55;
        ctx.beginPath();
        const steps = 72;
        for (let i = 0; i <= steps; i++) {
          const ang = (i / steps) * Math.PI * 2;
          const wave = Math.sin(ang * 3 + anim + r * 0.35 + c * 2) * (10 + r * 1.4)
            + Math.cos(ang * 5 - anim * 0.7 + r * 0.2) * 6;
          const rad = baseR + wave;
          const x = ctr.x + Math.cos(ang) * rad;
          const y = ctr.y + Math.sin(ang) * rad;
          if (i === 0) ctx.moveTo(x, y);
          else ctx.lineTo(x, y);
        }
        ctx.closePath();
        ctx.stroke();
      }
    }
    ctx.globalAlpha = 1;
  }

  // 7. Снегопад — мягкие снежинки для новогодней темы.
  drawSnow(ctx) {
    const color = this.getStrokeColor();
    ctx.save();
    ctx.fillStyle = color;
    for (const f of this.flakes) {
      ctx.globalAlpha = f.alpha;
      ctx.beginPath();
      ctx.arc(f.x, f.y, f.r, 0, Math.PI * 2);
      ctx.fill();
    }
    ctx.restore();
  }
}
