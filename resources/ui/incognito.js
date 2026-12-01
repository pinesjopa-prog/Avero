'use strict';
// Лёгкий статичный векторный узор для страницы Инкогнито (0% CPU в простое).
(function () {
  const canvas = document.getElementById('inc-vec');
  if (!canvas) return;
  const ctx = canvas.getContext('2d');

  function draw() {
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const w = window.innerWidth;
    const h = window.innerHeight;
    canvas.width = Math.max(1, Math.round(w * dpr));
    canvas.height = Math.max(1, Math.round(h * dpr));
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, w, h);

    ctx.strokeStyle = '#8a9cff';
    ctx.fillStyle = '#8a9cff';
    ctx.lineWidth = 1;

    // Угловые геометрические паутины в приглушённом стиле Инкогнито
    const webs = [
      { cx: 0, cy: 0, a0: 0, a1: Math.PI * 0.5, rad: Math.min(w, h) * 0.55 },
      { cx: w, cy: h, a0: Math.PI, a1: Math.PI * 1.5, rad: Math.min(w, h) * 0.5 },
    ];
    for (const wb of webs) {
      const spokes = 12;
      const rings = 7;
      ctx.globalAlpha = 0.45;
      ctx.beginPath();
      for (let i = 0; i <= spokes; i++) {
        const a = wb.a0 + (wb.a1 - wb.a0) * (i / spokes);
        ctx.moveTo(wb.cx, wb.cy);
        ctx.lineTo(wb.cx + Math.cos(a) * wb.rad, wb.cy + Math.sin(a) * wb.rad);
      }
      ctx.stroke();

      for (let r = 1; r <= rings; r++) {
        const frac = Math.pow(r / rings, 1.15);
        const rad = wb.rad * frac;
        ctx.globalAlpha = 0.25 + (1 - frac) * 0.35;
        ctx.beginPath();
        for (let i = 0; i < spokes; i++) {
          const a1 = wb.a0 + (wb.a1 - wb.a0) * (i / spokes);
          const a2 = wb.a0 + (wb.a1 - wb.a0) * ((i + 1) / spokes);
          const am = (a1 + a2) * 0.5;
          const x1 = wb.cx + Math.cos(a1) * rad;
          const y1 = wb.cy + Math.sin(a1) * rad;
          const x2 = wb.cx + Math.cos(a2) * rad;
          const y2 = wb.cy + Math.sin(a2) * rad;
          const mx = wb.cx + Math.cos(am) * rad * 0.92;
          const my = wb.cy + Math.sin(am) * rad * 0.92;
          if (i === 0) ctx.moveTo(x1, y1);
          ctx.quadraticCurveTo(mx, my, x2, y2);
        }
        ctx.stroke();
      }
    }
    ctx.globalAlpha = 1;
  }

  window.addEventListener('resize', draw);
  draw();
})();
