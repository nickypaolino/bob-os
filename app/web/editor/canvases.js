// BOB OS // Web Editor — Interactive & Animated Studio Canvases
// Pure Canvas 2D renderers for 3D Isometric Wavetable, Filter Response,
// AHDSR Envelope, LFO Shape, Lorenz/Rössler Chaos Attractors, Urchin 4-Op FM,
// and Output Level Meter.

const clamp = (v, lo, hi) => (v < lo ? lo : v > hi ? hi : v);
const lerp = (a, b, t) => a + (b - a) * t;
const fract = (x) => x - Math.floor(x);

export const URCHIN_ALGO_NAMES = [
  'ALGO 1 · DUAL-BUS X/Y',
  'ALGO 2 · SERIAL STACK',
  'ALGO 3 · PARALLEL DUAL-MOD',
  'ALGO 4 · DUAL 2-OP STACKS',
  'ALGO 5 · 3-CARRIER CHORD',
  'ALGO 6 · CROSS-FB RING',
  'ALGO 7 · COMB EXCITER',
  'ALGO 8 · 4-CARRIER SWARM',
];

function prepHiDPI(canvas) {
  const ctx = canvas.getContext('2d');
  const dpr = Math.min(window.devicePixelRatio || 1, 2);
  const w = canvas.clientWidth || canvas.width;
  const h = canvas.clientHeight || canvas.height;
  const pw = Math.max(1, Math.round(w * dpr));
  const ph = Math.max(1, Math.round(h * dpr));
  if (canvas.width !== pw || canvas.height !== ph) {
    canvas.width = pw;
    canvas.height = ph;
  }
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  return { ctx, w, h };
}

/* ==========================================================================
   1. 3D Isometric Wavetable Canvas (12 slices + glowing active WT POS slice)
   ========================================================================== */
export function drawWavetable3D(canvas, osc, sampleBushWave, accent = '#f0a830') {
  const { ctx, w, h } = prepHiDPI(canvas);
  ctx.clearRect(0, 0, w, h);

  // Dark studio backdrop
  const bg = ctx.createLinearGradient(0, 0, 0, h);
  bg.addColorStop(0, '#0d1117');
  bg.addColorStop(1, '#141a23');
  ctx.fillStyle = bg;
  ctx.fillRect(0, 0, w, h);

  // Subtle perspective grid
  ctx.strokeStyle = 'rgba(255,255,255,0.04)';
  ctx.lineWidth = 1;
  for (let i = 1; i < 4; i++) {
    const gy = (h / 4) * i;
    ctx.beginPath();
    ctx.moveTo(0, gy);
    ctx.lineTo(w, gy);
    ctx.stroke();
  }

  const bank = osc.bank ?? 0;
  const pos01 = clamp((osc.pos ?? 0) / 100, 0, 1);
  const warpMode = osc.warp_mode ?? 0;
  const warpAmt01 = clamp((osc.warp_amt ?? 0) / 100, 0, 1);
  const muted = (osc.level ?? 75) <= 0;

  const SLICES = 12;
  const SAMPLES = 72;
  const padX = 16;
  const skewX = 24;
  const baseW = w - padX * 2 - skewX;
  const topY = 20;
  const botY = h - 22;
  const amp = Math.min(20, h * 0.16);

  const drawSlice = (tDepth, slicePos01, isActive) => {
    const x0 = padX + (1 - tDepth) * skewX;
    const y0 = lerp(topY, botY, tDepth);

    ctx.beginPath();
    for (let i = 0; i <= SAMPLES; i++) {
      const ph = i / SAMPLES;
      let s = 0;
      try {
        s = sampleBushWave(bank, slicePos01, warpMode, warpAmt01, ph);
        if (!Number.isFinite(s)) s = 0;
      } catch {
        s = Math.sin(ph * Math.PI * 2);
      }
      const px = x0 + ph * baseW;
      const py = y0 - clamp(s, -1.2, 1.2) * amp;
      if (i === 0) ctx.moveTo(px, py);
      else ctx.lineTo(px, py);
    }

    if (isActive) {
      // Translucent ribbon under active slice
      ctx.save();
      ctx.lineTo(x0 + baseW, y0);
      ctx.lineTo(x0, y0);
      ctx.closePath();
      ctx.fillStyle = muted ? 'rgba(138,151,171,0.12)' : `${accent}26`;
      ctx.fill();
      ctx.restore();

      ctx.save();
      ctx.strokeStyle = muted ? '#6c7a8e' : accent;
      ctx.lineWidth = 2.1;
      ctx.shadowColor = muted ? 'transparent' : accent;
      ctx.shadowBlur = 10;
      ctx.stroke();
      ctx.restore();
    } else {
      const alpha = 0.12 + 0.22 * tDepth;
      ctx.strokeStyle = muted
        ? `rgba(110,124,144,${alpha * 0.7})`
        : `rgba(145,175,210,${alpha})`;
      ctx.lineWidth = 1;
      ctx.stroke();
    }
  };

  // Back-to-front slices
  const activeDepth = pos01;
  let activeDrawn = false;
  for (let s = 0; s < SLICES; s++) {
    const t = s / (SLICES - 1);
    if (!activeDrawn && activeDepth <= t) {
      drawSlice(activeDepth, pos01, true);
      activeDrawn = true;
    }
    drawSlice(t, t, false);
  }
  if (!activeDrawn) drawSlice(activeDepth, pos01, true);

  // Subtle WT POS track bar at top
  ctx.fillStyle = 'rgba(255,255,255,0.06)';
  ctx.fillRect(padX, 6, w - padX * 2, 2);
  ctx.fillStyle = muted ? '#5c687c' : accent;
  ctx.fillRect(padX, 6, (w - padX * 2) * pos01, 2);
}

/* ==========================================================================
   2. Interactive Filter Frequency Response Canvas (14 BOB OS Filter Types)
   ========================================================================== */
export function evalFilterMag(fltType, u, cut01, res01, morph01) {
  const c = 0.12 + 0.76 * clamp(cut01, 0, 1);
  const d = u - c;
  const pk = clamp(res01, 0, 1) * 0.4 * Math.pow(2, -d * d * 170);
  const t = clamp(Math.round(fltType), 0, 13);
  switch (t) {
    case 0:
    case 4:
      return clamp((d < 0 ? 0.58 : Math.max(0, 0.58 - d * 1.75)) + pk, 0, 1);
    case 1:
    case 5:
    case 6:
    case 7:
      return clamp((d < 0 ? 0.58 : Math.max(0, 0.58 - d * 2.95)) + pk, 0, 1);
    case 2:
      return clamp(0.06 + (0.58 + 0.36 * res01) * Math.pow(2, -d * d * (36 + 90 * res01)), 0, 1);
    case 3:
      return clamp((d > 0 ? 0.58 : Math.max(0, 0.58 + d * 2.4)) + pk, 0, 1);
    case 8:
      return clamp(0.62 - 0.54 * Math.pow(2, -d * d * (55 + 90 * res01)), 0, 1);
    case 9:
      return clamp(0.42 + (0.2 + 0.38 * res01) * Math.pow(2, -d * d * 95), 0, 1);
    case 10: {
      if (cut01 <= 0.5) {
        const cl = 0.12 + 0.76 * (cut01 * 2);
        const dl = u - cl;
        return clamp((dl < 0 ? 0.58 : Math.max(0, 0.58 - dl * 2.6)) + res01 * 0.3 * Math.pow(2, -dl * dl * 140), 0, 1);
      }
      const ch = 0.1 + 0.68 * ((cut01 - 0.5) * 2);
      const dh = u - ch;
      return clamp((dh > 0 ? 0.58 : Math.max(0, 0.58 + dh * 2.6)) + res01 * 0.3 * Math.pow(2, -dh * dh * 140), 0, 1);
    }
    case 11: {
      const pol = cut01 < 0.5 ? -1 : 1;
      const tooth = Math.sin(u * (3.5 + 5.0 * Math.abs(cut01 - 0.5)) * Math.PI * 2);
      return clamp(0.46 + pol * (0.18 + 0.28 * res01) * tooth, 0.05, 0.98);
    }
    default: {
      const vm = 0.5 * clamp(cut01, 0, 1) + 0.5 * clamp(morph01, 0, 1);
      const sh = t === 12 ? -0.05 : 0.02;
      const c1 = 0.22 + sh + 0.18 * vm;
      const c2 = 0.5 + sh + 0.2 * vm;
      const c3 = 0.76 + sh + 0.1 * vm;
      const qk = 80 + 90 * res01;
      return clamp(
        0.1 +
          0.74 * Math.pow(2, -(u - c1) * (u - c1) * qk) +
          0.62 * Math.pow(2, -(u - c2) * (u - c2) * (qk * 1.25)) +
          0.38 * Math.pow(2, -(u - c3) * (u - c3) * (qk * 1.5)),
        0,
        1
      );
    }
  }
}

export function drawFilterResponse(canvas, patch) {
  const { ctx, w, h } = prepHiDPI(canvas);
  ctx.clearRect(0, 0, w, h);

  ctx.fillStyle = '#0d1117';
  ctx.fillRect(0, 0, w, h);

  // Frequency & dB grid
  ctx.strokeStyle = 'rgba(255,255,255,0.05)';
  ctx.lineWidth = 1;
  [0.2, 0.45, 0.72, 0.9].forEach((gx) => {
    ctx.beginPath();
    ctx.moveTo(gx * w, 0);
    ctx.lineTo(gx * w, h);
    ctx.stroke();
  });
  [0.25, 0.5, 0.75].forEach((gy) => {
    ctx.beginPath();
    ctx.moveTo(0, gy * h);
    ctx.lineTo(w, gy * h);
    ctx.stroke();
  });

  const fltType = patch.flt_type ?? 0;
  const cut01 = clamp((patch.flt_cut ?? 68) / 100, 0, 1);
  const res01 = clamp((patch.flt_res ?? 15) / 100, 0, 1);
  const morph01 = clamp((patch.flt_morph ?? 0) / 100, 0, 1);
  const mix01 = clamp((patch.flt_mix ?? 100) / 100, 0, 1);

  const N = 128;
  const padT = 8;
  const padB = 14;
  const usableH = h - padT - padB;

  ctx.beginPath();
  for (let i = 0; i <= N; i++) {
    const u = i / N;
    const m = evalFilterMag(fltType, u, cut01, res01, morph01);
    const y = padT + (1 - m) * usableH;
    const x = u * w;
    if (i === 0) ctx.moveTo(x, y);
    else ctx.lineTo(x, y);
  }

  // Gradient fill
  const grad = ctx.createLinearGradient(0, padT, 0, h);
  grad.addColorStop(0, `rgba(120, 200, 50, ${0.12 + 0.25 * mix01})`);
  grad.addColorStop(1, 'rgba(41, 168, 223, 0.02)');
  ctx.save();
  ctx.lineTo(w, h);
  ctx.lineTo(0, h);
  ctx.closePath();
  ctx.fillStyle = grad;
  ctx.fill();
  ctx.restore();

  // Glow stroke
  ctx.save();
  ctx.strokeStyle = mix01 > 0.05 ? '#78c832' : '#5c687c';
  ctx.lineWidth = 2;
  ctx.shadowColor = '#78c832';
  ctx.shadowBlur = 8;
  ctx.stroke();
  ctx.restore();

  // Interactive Cutoff / Res Handle
  const hx = (0.12 + 0.76 * cut01) * w;
  const hy = padT + (1 - clamp(0.15 + res01 * 0.8, 0, 1)) * usableH;
  ctx.strokeStyle = 'rgba(240, 168, 48, 0.35)';
  ctx.setLineDash([2, 3]);
  ctx.beginPath();
  ctx.moveTo(hx, padT);
  ctx.lineTo(hx, h - padB);
  ctx.stroke();
  ctx.setLineDash([]);

  ctx.beginPath();
  ctx.arc(hx, hy, 4.5, 0, Math.PI * 2);
  ctx.fillStyle = '#f0a830';
  ctx.fill();
  ctx.strokeStyle = '#0d1117';
  ctx.lineWidth = 1.5;
  ctx.stroke();
}

/* ==========================================================================
   3. Interactive AHDSR Envelope Canvas
   ========================================================================== */
function shapeCurve(t, crv) {
  const c = clamp(crv, -100, 100) / 100;
  if (Math.abs(c) < 0.01) return t;
  const exp = c > 0 ? 1 + c * 3.2 : 1 / (1 - c * 3.2);
  return Math.pow(clamp(t, 0, 1), exp);
}

export function getEnvPoints(w, h, env) {
  const padX = 10;
  const padT = 10;
  const padB = 10;
  const uw = w - padX * 2;
  const uh = h - padT - padB;

  const atkW = (0.04 + 0.24 * clamp((env.atk ?? 2) / 100, 0, 1)) * uw;
  const holdW = (0.18 * clamp((env.hold ?? 0) / 100, 0, 1)) * uw;
  const decW = (0.05 + 0.26 * clamp((env.dec ?? 35) / 100, 0, 1)) * uw;
  const susW = 0.14 * uw;
  const relW = (0.05 + 0.22 * clamp((env.rel ?? 25) / 100, 0, 1)) * uw;
  const total = atkW + holdW + decW + susW + relW;
  const scale = total > uw ? uw / total : 1;

  const x0 = padX;
  const xA = x0 + atkW * scale;
  const xH = xA + holdW * scale;
  const xD = xH + decW * scale;
  const xS = xD + susW * scale;
  const xR = Math.min(w - padX, xS + relW * scale);

  const yBot = h - padB;
  const yTop = padT;
  const ySus = yBot - clamp((env.sus ?? 70) / 100, 0, 1) * uh;

  return { x0, xA, xH, xD, xS, xR, yBot, yTop, ySus, padX, padT, padB, uw, uh };
}

export function drawEnvelope(canvas, env, accent = '#f0a830') {
  const { ctx, w, h } = prepHiDPI(canvas);
  ctx.clearRect(0, 0, w, h);

  ctx.fillStyle = '#0d1117';
  ctx.fillRect(0, 0, w, h);

  // Subtle grid
  ctx.strokeStyle = 'rgba(255,255,255,0.05)';
  ctx.lineWidth = 1;
  [0.25, 0.5, 0.75].forEach((f) => {
    ctx.beginPath();
    ctx.moveTo(0, f * h);
    ctx.lineTo(w, f * h);
    ctx.stroke();
  });

  const p = getEnvPoints(w, h, env);
  const STEPS = 20;

  ctx.beginPath();
  ctx.moveTo(p.x0, p.yBot);
  // Attack
  for (let i = 1; i <= STEPS; i++) {
    const t = i / STEPS;
    const v = shapeCurve(t, env.a_crv ?? 0);
    ctx.lineTo(lerp(p.x0, p.xA, t), lerp(p.yBot, p.yTop, v));
  }
  // Hold
  ctx.lineTo(p.xH, p.yTop);
  // Decay
  for (let i = 1; i <= STEPS; i++) {
    const t = i / STEPS;
    const v = shapeCurve(t, env.d_crv ?? 0);
    ctx.lineTo(lerp(p.xH, p.xD, t), lerp(p.yTop, p.ySus, v));
  }
  // Sustain plateau
  ctx.lineTo(p.xS, p.ySus);
  // Release
  for (let i = 1; i <= STEPS; i++) {
    const t = i / STEPS;
    const v = shapeCurve(t, env.r_crv ?? 0);
    ctx.lineTo(lerp(p.xS, p.xR, t), lerp(p.ySus, p.yBot, v));
  }

  // Fill
  ctx.save();
  ctx.lineTo(p.xR, p.yBot);
  ctx.closePath();
  ctx.fillStyle = `${accent}22`;
  ctx.fill();
  ctx.restore();

  // Stroke
  ctx.save();
  ctx.strokeStyle = accent;
  ctx.lineWidth = 2;
  ctx.shadowColor = accent;
  ctx.shadowBlur = 7;
  ctx.stroke();
  ctx.restore();

  // Draggable handles
  const handles = [
    { x: p.xA, y: p.yTop },
    { x: p.xD, y: p.ySus },
    { x: p.xR, y: p.yBot },
  ];
  handles.forEach((pt) => {
    ctx.beginPath();
    ctx.arc(pt.x, pt.y, 3.8, 0, Math.PI * 2);
    ctx.fillStyle = '#e6ecf5';
    ctx.fill();
    ctx.strokeStyle = accent;
    ctx.lineWidth = 1.5;
    ctx.stroke();
  });
}

/* ==========================================================================
   4. Interactive LFO Shape Canvas (Exact firmware bush_lfo_shape_eval)
   ========================================================================== */
export function evalLfoShape(lf, ph01) {
  const u = fract(ph01 + (lf.phase ?? 0) * 0.01);
  const sk = (lf.skew ?? 50) * 0.01;
  const stV = (lf.start ?? 0) * 0.01;
  const pkV = (lf.peak ?? 100) * 0.01;
  const enV = (lf.end_lv ?? 0) * 0.01;
  const hasPt = (lf.pt_x ?? 0) > 0;
  const ptx = (lf.pt_x ?? 0) * 0.01;
  const pty = (lf.pt_y ?? 50) * 0.01;
  const sm = (lf.smooth ?? 0) * 0.01;

  const wx = [];
  const wy = [];
  wx.push(0); wy.push(sk <= 0.005 ? pkV : stV);
  if (hasPt && ptx > 0.005 && ptx < sk - 0.005) { wx.push(ptx); wy.push(pty); }
  if (sk > 0.005 && sk < 0.995) { wx.push(sk); wy.push(pkV); }
  if (hasPt && ptx >= sk && ptx < 0.995) { wx.push(ptx); wy.push(pty); }
  wx.push(1); wy.push(sk >= 0.995 ? pkV : enV);

  let v = wy[wy.length - 1];
  for (let k = 0; k < wx.length - 1; k++) {
    if (u >= wx[k] && u <= wx[k + 1]) {
      const span = wx[k + 1] - wx[k];
      let t = span > 1e-4 ? (u - wx[k]) / span : 0;
      if (sm > 0.01) t = lerp(t, t * t * (3 - 2 * t), sm);
      v = lerp(wy[k], wy[k + 1], t);
      break;
    }
  }
  v = clamp(v, 0, 1);
  if (lf.bipolar) v = v * 2 - 1;
  return v * ((lf.depth ?? 100) * 0.01);
}

export function drawLfoShape(canvas, lfo, animPhase01 = 0) {
  const { ctx, w, h } = prepHiDPI(canvas);
  ctx.clearRect(0, 0, w, h);

  ctx.fillStyle = '#0d1117';
  ctx.fillRect(0, 0, w, h);

  const padX = 8;
  const padY = 10;
  const uw = w - padX * 2;
  const uh = h - padY * 2;
  const bip = !!lfo.bipolar;

  // Grid & center zero line
  ctx.strokeStyle = 'rgba(255,255,255,0.06)';
  ctx.lineWidth = 1;
  [0.25, 0.5, 0.75].forEach((f) => {
    ctx.beginPath();
    ctx.moveTo(padX + f * uw, padY);
    ctx.lineTo(padX + f * uw, h - padY);
    ctx.stroke();
  });
  if (bip) {
    ctx.strokeStyle = 'rgba(255,255,255,0.14)';
    ctx.beginPath();
    ctx.moveTo(padX, h * 0.5);
    ctx.lineTo(w - padX, h * 0.5);
    ctx.stroke();
  }

  const randMode = lfo.random ?? 0;
  const N = 96;
  const toY = (val) => (bip ? h * 0.5 - val * (uh * 0.48) : h - padY - val * uh);

  ctx.beginPath();
  for (let i = 0; i <= N; i++) {
    const ph = i / N;
    let val;
    if (randMode === 1) {
      // S&H preview
      const step = Math.floor(ph * 8);
      const r = fract(Math.sin(step * 12.9898 + 78.233) * 43758.5453);
      val = (bip ? r * 2 - 1 : r) * ((lfo.depth ?? 100) * 0.01);
    } else if (randMode === 2) {
      // Smooth random preview
      const seg = ph * 6;
      const i0 = Math.floor(seg);
      const ft = seg - i0;
      const r0 = fract(Math.sin(i0 * 12.9898 + 11.1) * 43758.5453);
      const r1 = fract(Math.sin((i0 + 1) * 12.9898 + 11.1) * 43758.5453);
      const s = lerp(r0, r1, ft * ft * (3 - 2 * ft));
      val = (bip ? s * 2 - 1 : s) * ((lfo.depth ?? 100) * 0.01);
    } else {
      val = evalLfoShape(lfo, ph);
    }
    const x = padX + ph * uw;
    const y = toY(val);
    if (i === 0) ctx.moveTo(x, y);
    else ctx.lineTo(x, y);
  }

  ctx.save();
  ctx.strokeStyle = '#29a8df';
  ctx.lineWidth = 2;
  ctx.shadowColor = '#29a8df';
  ctx.shadowBlur = 7;
  ctx.stroke();
  ctx.restore();

  // Animated playhead dot
  const curX = padX + fract(animPhase01) * uw;
  const curVal = evalLfoShape(lfo, fract(animPhase01));
  const curY = toY(curVal);
  ctx.beginPath();
  ctx.arc(curX, curY, 3.6, 0, Math.PI * 2);
  ctx.fillStyle = '#f0a830';
  ctx.fill();
}

/* ==========================================================================
   5. Live Animated Chaos Attractors (Lorenz & Rössler)
   ========================================================================== */
export class ChaosAttractorSim {
  constructor() {
    this.lorenz = { x: 0.1, y: 0, z: 0, trail: [] };
    this.rossler = { x: 0.1, y: 0.1, z: 0.1, trail: [] };
    // Pre-warm trails so attractors look rich immediately on load
    for (let i = 0; i < 180; i++) {
      this.step(0, 50, false, 0.016);
      this.step(1, 50, false, 0.016);
    }
  }

  step(idx, rate0_100, bpmSync, dtSec) {
    const speed = bpmSync
      ? 0.4 + (rate0_100 / 100) * 2.2
      : 0.2 + Math.pow(rate0_100 / 100, 1.5) * 3.0;

    if (idx === 0) {
      const s = this.lorenz;
      const dt = Math.min(0.012, dtSec * 0.45 * speed);
      const sigma = 10, rho = 28, beta = 8 / 3;
      const dx = sigma * (s.y - s.x);
      const dy = s.x * (rho - s.z) - s.y;
      const dz = s.x * s.y - beta * s.z;
      s.x += dx * dt;
      s.y += dy * dt;
      s.z += dz * dt;
      if (!Number.isFinite(s.x) || Math.abs(s.x) > 80) { s.x = 0.1; s.y = 0; s.z = 0; }
      s.trail.push([s.x / 24, (s.z - 25) / 24]);
      if (s.trail.length > 200) s.trail.shift();
    } else {
      const s = this.rossler;
      const dt = Math.min(0.04, dtSec * 2.1 * speed);
      const a = 0.2, b = 0.2, c = 5.7;
      const dx = -s.y - s.z;
      const dy = s.x + a * s.y;
      const dz = b + s.z * (s.x - c);
      s.x += dx * dt;
      s.y += dy * dt;
      s.z += dz * dt;
      if (!Number.isFinite(s.x) || Math.abs(s.x) > 60) { s.x = 0.1; s.y = 0.1; s.z = 0.1; }
      s.trail.push([s.x / 13, s.y / 13]);
      if (s.trail.length > 200) s.trail.shift();
    }
  }

  draw(canvas, idx) {
    const { ctx, w, h } = prepHiDPI(canvas);
    ctx.clearRect(0, 0, w, h);
    ctx.fillStyle = '#0b0f14';
    ctx.fillRect(0, 0, w, h);

    // Crosshair
    ctx.strokeStyle = 'rgba(255,255,255,0.05)';
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(w * 0.5, 0); ctx.lineTo(w * 0.5, h);
    ctx.moveTo(0, h * 0.5); ctx.lineTo(w, h * 0.5);
    ctx.stroke();

    const trail = idx === 0 ? this.lorenz.trail : this.rossler.trail;
    const color = idx === 0 ? '120, 200, 50' : '41, 168, 223';
    const cx = w * 0.5;
    const cy = h * 0.52;
    const sx = w * 0.42;
    const sy = h * 0.42;

    for (let i = 1; i < trail.length; i++) {
      const t = i / trail.length;
      ctx.strokeStyle = `rgba(${color}, ${0.08 + 0.85 * t * t})`;
      ctx.lineWidth = 1 + t * 0.9;
      ctx.beginPath();
      ctx.moveTo(cx + trail[i - 1][0] * sx, cy - trail[i - 1][1] * sy);
      ctx.lineTo(cx + trail[i][0] * sx, cy - trail[i][1] * sy);
      ctx.stroke();
    }

    if (trail.length > 0) {
      const head = trail[trail.length - 1];
      ctx.beginPath();
      ctx.arc(cx + head[0] * sx, cy - head[1] * sy, 2.8, 0, Math.PI * 2);
      ctx.fillStyle = '#f0a830';
      ctx.fill();
    }
  }
}

/* ==========================================================================
   6. Interactive 8-Algorithm 4-Op FM Topology Canvas (URCHIN)
   ========================================================================== */
const ALGO_TOPOLOGIES = {
  // Carriers: filled amber; Modulators: hollow cyan
  // Nodes: op 1..4 at normalized (x, y) in [0..1]
  1: { // Dual-Bus X/Y: 4->3->1, 2->1 (1 & 3 carriers on X/Y mix)
    ops: { 1: { x: 0.34, y: 0.72, c: true }, 2: { x: 0.22, y: 0.28, c: false, fb: true }, 3: { x: 0.66, y: 0.72, c: true }, 4: { x: 0.66, y: 0.28, c: false } },
    edges: [[2, 1], [4, 3], [4, 1]],
  },
  2: { // Serial Stack: 4->3->2->1
    ops: { 4: { x: 0.20, y: 0.46, c: false, fb: true }, 3: { x: 0.40, y: 0.46, c: false }, 2: { x: 0.60, y: 0.46, c: false }, 1: { x: 0.80, y: 0.62, c: true } },
    edges: [[4, 3], [3, 2], [2, 1]],
  },
  3: { // Parallel Dual-Mod: (3,4)->2->1
    ops: { 3: { x: 0.32, y: 0.22, c: false }, 4: { x: 0.68, y: 0.22, c: false, fb: true }, 2: { x: 0.50, y: 0.48, c: false }, 1: { x: 0.50, y: 0.78, c: true } },
    edges: [[3, 2], [4, 2], [2, 1]],
  },
  4: { // Dual 2-Op Stacks: 2->1 and 4->3
    ops: { 2: { x: 0.34, y: 0.28, c: false }, 1: { x: 0.34, y: 0.74, c: true }, 4: { x: 0.66, y: 0.28, c: false, fb: true }, 3: { x: 0.66, y: 0.74, c: true } },
    edges: [[2, 1], [4, 3]],
  },
  5: { // 3-Carrier Chord: 4->(1,2,3)
    ops: { 4: { x: 0.50, y: 0.24, c: false, fb: true }, 1: { x: 0.24, y: 0.74, c: true }, 2: { x: 0.50, y: 0.74, c: true }, 3: { x: 0.76, y: 0.74, c: true } },
    edges: [[4, 1], [4, 2], [4, 3]],
  },
  6: { // Cross-FB Ring Matrix: 4<->3, 2<->1, 4->2, 3->1
    ops: { 4: { x: 0.34, y: 0.28, c: false, fb: true }, 3: { x: 0.66, y: 0.28, c: false, fb: true }, 2: { x: 0.34, y: 0.72, c: true }, 1: { x: 0.66, y: 0.72, c: true } },
    edges: [[4, 3], [3, 4], [4, 2], [3, 1], [2, 1]],
  },
  7: { // Comb Resonator Exciter: (4->3)->(2,1) -> COMB
    ops: { 4: { x: 0.34, y: 0.24, c: false, fb: true }, 3: { x: 0.66, y: 0.24, c: false }, 2: { x: 0.34, y: 0.72, c: true }, 1: { x: 0.66, y: 0.72, c: true } },
    edges: [[4, 3], [3, 2], [3, 1], [4, 2]],
    tag: 'COMB RESONATOR BUS',
  },
  8: { // 4-Carrier Unison Swarm: 1,2,3,4 all carriers with FB on 4
    ops: { 1: { x: 0.20, y: 0.64, c: true }, 2: { x: 0.40, y: 0.64, c: true }, 3: { x: 0.60, y: 0.64, c: true }, 4: { x: 0.80, y: 0.64, c: true, fb: true } },
    edges: [],
  },
};

export function drawUrchinTopology(canvas, algoId = 1, urchinState = null) {
  const { ctx, w, h } = prepHiDPI(canvas);
  ctx.clearRect(0, 0, w, h);

  ctx.fillStyle = '#0d1117';
  ctx.fillRect(0, 0, w, h);

  // Blueprint grid
  ctx.strokeStyle = 'rgba(255,255,255,0.035)';
  ctx.lineWidth = 1;
  for (let gx = 24; gx < w; gx += 24) {
    ctx.beginPath(); ctx.moveTo(gx, 0); ctx.lineTo(gx, h); ctx.stroke();
  }
  for (let gy = 24; gy < h; gy += 24) {
    ctx.beginPath(); ctx.moveTo(0, gy); ctx.lineTo(w, gy); ctx.stroke();
  }

  const topo = ALGO_TOPOLOGIES[clamp(algoId, 1, 8)] || ALGO_TOPOLOGIES[1];
  const R = 21;
  const outBusY = h - 18;

  // Output Bus line
  ctx.strokeStyle = 'rgba(240, 168, 48, 0.35)';
  ctx.lineWidth = 2;
  ctx.beginPath();
  ctx.moveTo(w * 0.12, outBusY);
  ctx.lineTo(w * 0.88, outBusY);
  ctx.stroke();

  ctx.fillStyle = '#8a97ab';
  ctx.font = '600 9px "JetBrains Mono", monospace';
  ctx.textAlign = 'right';
  ctx.fillText(topo.tag || 'OUT BUS', w * 0.88, outBusY - 5);

  const posOf = (id) => ({ x: topo.ops[id].x * w, y: topo.ops[id].y * (h - 24) });

  // Draw modulation edges
  topo.edges.forEach(([fromId, toId]) => {
    const a = posOf(fromId);
    const b = posOf(toId);
    const ang = Math.atan2(b.y - a.y, b.x - a.x);
    const sx = a.x + Math.cos(ang) * (R + 2);
    const sy = a.y + Math.sin(ang) * (R + 2);
    const ex = b.x - Math.cos(ang) * (R + 4);
    const ey = b.y - Math.sin(ang) * (R + 4);

    ctx.strokeStyle = '#29a8df';
    ctx.lineWidth = 2;
    ctx.beginPath();
    ctx.moveTo(sx, sy);
    ctx.lineTo(ex, ey);
    ctx.stroke();

    // Arrowhead
    ctx.fillStyle = '#29a8df';
    ctx.beginPath();
    ctx.moveTo(ex, ey);
    ctx.lineTo(ex - Math.cos(ang - 0.45) * 8, ey - Math.sin(ang - 0.45) * 8);
    ctx.lineTo(ex - Math.cos(ang + 0.45) * 8, ey - Math.sin(ang + 0.45) * 8);
    ctx.closePath();
    ctx.fill();
  });

  // Draw Operators
  Object.entries(topo.ops).forEach(([id, op]) => {
    const p = posOf(id);

    // Self-feedback loop
    if (op.fb) {
      ctx.save();
      ctx.strokeStyle = '#78c832';
      ctx.lineWidth = 1.6;
      ctx.beginPath();
      ctx.arc(p.x + R * 0.82, p.y - R * 0.82, 11, -Math.PI * 0.85, Math.PI * 0.55);
      ctx.stroke();
      ctx.fillStyle = '#78c832';
      ctx.font = '700 8px "JetBrains Mono", monospace';
      ctx.textAlign = 'left';
      ctx.fillText('FB', p.x + R + 7, p.y - R - 2);
      ctx.restore();
    }

    // Carrier drop line to OUT BUS
    if (op.c) {
      ctx.strokeStyle = 'rgba(240, 168, 48, 0.7)';
      ctx.lineWidth = 1.8;
      ctx.beginPath();
      ctx.moveTo(p.x, p.y + R);
      ctx.lineTo(p.x, outBusY);
      ctx.stroke();
    }

    // Node circle
    ctx.beginPath();
    ctx.arc(p.x, p.y, R, 0, Math.PI * 2);
    if (op.c) {
      ctx.fillStyle = '#f0a830';
      ctx.shadowColor = 'rgba(240, 168, 48, 0.45)';
      ctx.shadowBlur = 12;
      ctx.fill();
      ctx.shadowBlur = 0;
      ctx.strokeStyle = '#ffd07a';
      ctx.lineWidth = 1.5;
      ctx.stroke();
    } else {
      ctx.fillStyle = '#141b24';
      ctx.fill();
      ctx.strokeStyle = '#29a8df';
      ctx.lineWidth = 2.2;
      ctx.stroke();
    }

    // Label
    ctx.fillStyle = op.c ? '#10141a' : '#e6ecf5';
    ctx.font = '700 11px "JetBrains Mono", monospace';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText(`OP ${id}`, p.x, p.y - 2);

    ctx.fillStyle = op.c ? '#2a1d06' : '#29a8df';
    ctx.font = '600 8px "JetBrains Mono", monospace';
    ctx.fillText(op.c ? 'CAR' : 'MOD', p.x, p.y + 10);
  });

  // Legend top-left
  ctx.textAlign = 'left';
  ctx.textBaseline = 'alphabetic';
  ctx.fillStyle = '#f0a830';
  ctx.fillRect(10, 10, 8, 8);
  ctx.fillStyle = '#8a97ab';
  ctx.font = '600 9px "JetBrains Mono", monospace';
  ctx.fillText('CARRIER', 22, 17);

  ctx.strokeStyle = '#29a8df';
  ctx.lineWidth = 1.6;
  ctx.strokeRect(76, 10, 8, 8);
  ctx.fillText('MODULATOR', 88, 17);

  if (urchinState && (urchinState.is_init || urchinState.isInit)) {
    ctx.fillStyle = '#78c832';
    ctx.textAlign = 'right';
    ctx.fillText('INIT SINE', w - 10, 17);
  }
}

/* ==========================================================================
   7. Header Live Output Level Meter
   ========================================================================== */
export function drawLevelMeter(canvas, level01) {
  const { ctx, w, h } = prepHiDPI(canvas);
  ctx.clearRect(0, 0, w, h);
  ctx.fillStyle = '#0d1117';
  ctx.fillRect(0, 0, w, h);

  const segs = 12;
  const gap = 2;
  const segW = (w - gap * (segs + 1)) / segs;
  const lit = Math.round(clamp(level01, 0, 1) * segs);

  for (let i = 0; i < segs; i++) {
    const x = gap + i * (segW + gap);
    const on = i < lit;
    if (i >= 10) ctx.fillStyle = on ? '#e85555' : '#2a1c1f';
    else if (i >= 7) ctx.fillStyle = on ? '#f0a830' : '#2c261c';
    else ctx.fillStyle = on ? '#78c832' : '#1d291e';
    ctx.fillRect(x, 3, segW, h - 6);
  }
}
