// BOB OS // Web Editor — Application Controller
// Connects SHRUB-grade studio UI, interactive canvases, WebAudio preview,
// WebMIDI hardware transport, Serum .fxp import, and LocalStorage preset library.

import {
  BUSH_BANKS,
  BUSH_WARPS,
  BUSH_SUB_SHAPES,
  BUSH_SUB_BUS,
  BUSH_NOISE_COLS,
  BUSH_FILTERS,
  BUSH_LFO_MODES,
  BUSH_LFO_RAND,
  BUSH_SYNC_NAMES,
  BM_SRCS,
  BM_DSTS,
  FX_TIMES,
  URCHIN_PRESETS,
  createInitBushPatch,
  createFactoryBushPatch,
  encodeBushPatch,
  decodeBushPatch,
  bushSanitize,
  createFactoryUrchin,
  sampleBushWave,
} from './bush-codec.js';

import {
  parseSerumFxp,
  exportBobPatchJson,
  parseBobPatchJson,
  exportRawBushBytes,
} from './fxp-serum.js';

import { BobTransport } from './transport.js';
import { BobPreviewAudio } from './preview-audio.js';

import {
  URCHIN_ALGO_NAMES,
  ChaosAttractorSim,
  drawWavetable3D,
  drawFilterResponse,
  drawEnvelope,
  getEnvPoints,
  drawLfoShape,
  drawUrchinTopology,
  drawLevelMeter,
} from './canvases.js';

const clamp = (v, lo, hi) => (v < lo ? lo : v > hi ? hi : v);
const $ = (sel) => document.querySelector(sel);
const $$ = (sel) => Array.from(document.querySelectorAll(sel));

const USER_BANK_KEY = 'bob_os_editor_user_bank_v1';
const TRACK_NAMES = [
  ['T1', 'BONK'],
  ['T2', 'BUSH'],
  ['T3', 'URCHIN'],
  ['T4', 'ACID'],
  ['T5', 'STAB'],
  ['T6', 'LAVA'],
  ['T7', 'HAUNT'],
  ['T8', 'TILT'],
];

/* ==========================================================================
   Application State
   ========================================================================== */
const state = {
  patchName: 'WT MORPH',
  patch: createFactoryBushPatch(0),
  urchin: createFactoryUrchin(0),
  urchinAudition: false,
  fx: { echo: 16, time: 3, verb: 24, tone: 50, lofi: 0 },
  mixer: TRACK_NAMES.map(() => ({ lvl: 100, pan: 64, echo: 16, space: 20 })),
  activeTab: 'osc',
  activeEnv: 0,
  activeLfo: 0,
  baseOctave: 2, // C2 = MIDI 36 -> 4 octaves C1..B4 displayed as C(oct-1)..B(oct+2)
  audioEnabled: false,
  midiConnected: false,
  undoStack: [],
  redoStack: [],
  userBank: [],
  activeNotes: new Set(),
};

const transport = new BobTransport();
const audio = new BobPreviewAudio();
const chaosSim = new ChaosAttractorSim();
const knobs = new Map();

let hwSendTimer = null;
let lastAnimTs = performance.now();
let lfoAnimPhase = 0;

/* ==========================================================================
   Toast Notifications
   ========================================================================== */
function toast(msg, tone = 'cyan') {
  const container = $('#toast-container');
  if (!container) return;
  const el = document.createElement('div');
  el.className = `toast ${tone}`;
  el.textContent = msg;
  container.appendChild(el);
  setTimeout(() => {
    el.style.opacity = '0';
    el.style.transition = 'opacity 0.25s';
    setTimeout(() => el.remove(), 260);
  }, 3200);
}

/* ==========================================================================
   Undo / Redo Snapshot Helpers
   ========================================================================== */
function clonePatch(p) {
  return JSON.parse(JSON.stringify(p));
}

function pushUndo() {
  state.undoStack.push({
    name: state.patchName,
    patch: clonePatch(state.patch),
    fx: { ...state.fx },
  });
  if (state.undoStack.length > 40) state.undoStack.shift();
  state.redoStack.length = 0;
}

function doUndo() {
  if (!state.undoStack.length) return toast('Nothing to undo', 'amber');
  state.redoStack.push({
    name: state.patchName,
    patch: clonePatch(state.patch),
    fx: { ...state.fx },
  });
  const snap = state.undoStack.pop();
  state.patchName = snap.name;
  state.patch = bushSanitize(snap.patch);
  state.fx = { ...state.fx, ...snap.fx };
  syncAllUI();
  syncEngines(true);
  toast('Undo applied', 'cyan');
}

function doRedo() {
  if (!state.redoStack.length) return toast('Nothing to redo', 'amber');
  state.undoStack.push({
    name: state.patchName,
    patch: clonePatch(state.patch),
    fx: { ...state.fx },
  });
  const snap = state.redoStack.pop();
  state.patchName = snap.name;
  state.patch = bushSanitize(snap.patch);
  state.fx = { ...state.fx, ...snap.fx };
  syncAllUI();
  syncEngines(true);
  toast('Redo applied', 'cyan');
}

/* ==========================================================================
   Engine & Hardware Sync
   ========================================================================== */
function syncEngines(sendToHw = false) {
  state.patch = bushSanitize(state.patch);
  if (typeof audio.setPatch === 'function') {
    audio.setPatch(state.patch, state.fx);
  }
  if (typeof audio.setUrchin === 'function') {
    audio.setUrchin(state.urchin, state.urchinAudition);
  }
  if (sendToHw && state.midiConnected) {
    clearTimeout(hwSendTimer);
    hwSendTimer = setTimeout(() => {
      try {
        transport.sendBushPatch(state.patch);
        transport.syncMacroCCs(state.patch);
      } catch (err) {
        console.warn('HW send failed:', err);
      }
    }, 65);
  }
}

/* ==========================================================================
   SVG Rotary Knob Component
   ========================================================================== */
function createKnob(slotEl, cfg) {
  const {
    label,
    min = 0,
    max = 100,
    step = 1,
    bipolar = false,
    accent = '#f0a830',
    defaultVal = 0,
    format = (v) => String(Math.round(v)),
    get,
    set,
  } = cfg;

  slotEl.innerHTML = `
    <div class="knob-dial" title="${label} (Drag vertically, Shift=fine, Dbl-click=reset)">
      <svg viewBox="0 0 44 44">
        <path class="k-track" fill="none" stroke="#10141a" stroke-width="4" stroke-linecap="round" />
        <path class="k-arc" fill="none" stroke="${accent}" stroke-width="3.4" stroke-linecap="round" />
        <circle cx="22" cy="22" r="14" fill="#232c3a" stroke="#39465c" stroke-width="1.2" />
        <line class="k-ptr" x1="22" y1="22" x2="22" y2="11" stroke="${accent}" stroke-width="2.2" stroke-linecap="round" />
      </svg>
    </div>
    <span class="knob-label">${label}</span>
    <span class="knob-val"></span>
  `;

  const dial = slotEl.querySelector('.knob-dial');
  const trackPath = slotEl.querySelector('.k-track');
  const arcPath = slotEl.querySelector('.k-arc');
  const ptrLine = slotEl.querySelector('.k-ptr');
  const valEl = slotEl.querySelector('.knob-val');

  const R = 17.5;
  const CX = 22;
  const CY = 22;
  const START_DEG = 135;
  const SWEEP_DEG = 270;

  const polar = (deg) => {
    const rad = (deg * Math.PI) / 180;
    return [CX + R * Math.cos(rad), CY + R * Math.sin(rad)];
  };

  const arcD = (a0, a1) => {
    if (Math.abs(a1 - a0) < 0.5) return '';
    const [x0, y0] = polar(a0);
    const [x1, y1] = polar(a1);
    const large = Math.abs(a1 - a0) > 180 ? 1 : 0;
    const sweep = a1 > a0 ? 1 : 0;
    return `M ${x0.toFixed(2)} ${y0.toFixed(2)} A ${R} ${R} 0 ${large} ${sweep} ${x1.toFixed(2)} ${y1.toFixed(2)}`;
  };

  trackPath.setAttribute('d', arcD(START_DEG, START_DEG + SWEEP_DEG));

  function render() {
    const v = clamp(get(), min, max);
    const norm = (v - min) / (max - min || 1);
    const deg = START_DEG + norm * SWEEP_DEG;

    if (bipolar) {
      const midDeg = START_DEG + SWEEP_DEG * 0.5;
      arcPath.setAttribute('d', arcD(midDeg, deg));
    } else {
      arcPath.setAttribute('d', arcD(START_DEG, deg));
    }

    const rad = (deg * Math.PI) / 180;
    ptrLine.setAttribute('x2', (CX + 11.5 * Math.cos(rad)).toFixed(2));
    ptrLine.setAttribute('y2', (CY + 11.5 * Math.sin(rad)).toFixed(2));
    valEl.textContent = format(v);
  }

  let dragStartY = 0;
  let dragStartVal = 0;
  let pushed = false;

  dial.addEventListener('pointerdown', (e) => {
    e.preventDefault();
    dial.setPointerCapture(e.pointerId);
    dragStartY = e.clientY;
    dragStartVal = get();
    pushed = false;
  });

  dial.addEventListener('pointermove', (e) => {
    if (!dial.hasPointerCapture(e.pointerId)) return;
    const dy = dragStartY - e.clientY;
    const sens = e.shiftKey ? 0.25 : 1;
    const span = max - min;
    const next = clamp(Math.round((dragStartVal + (dy / 135) * span * sens) / step) * step, min, max);
    if (next !== get()) {
      if (!pushed) {
        pushUndo();
        pushed = true;
      }
      set(next);
      render();
      onPatchMutated();
    }
  });

  dial.addEventListener('dblclick', () => {
    pushUndo();
    set(defaultVal);
    render();
    onPatchMutated();
  });

  dial.addEventListener('wheel', (e) => {
    e.preventDefault();
    const dir = e.deltaY < 0 ? 1 : -1;
    const next = clamp(get() + dir * step * (e.shiftKey ? 1 : 2), min, max);
    if (next !== get()) {
      set(next);
      render();
      onPatchMutated();
    }
  }, { passive: false });

  render();
  return { render };
}

function registerKnobs() {
  const fmtSigned = (v) => (v > 0 ? `+${v}` : String(v));
  const fmtPct = (v) => `${Math.round(v)}%`;
  const fmtPhase = (v) => (v >= 101 ? 'FREE' : `${Math.round(v * 3.6)}°`);
  const fmtLfoRate = (v, bpm) => {
    if (bpm) return BUSH_SYNC_NAMES[clamp(Math.round((v * 18) / 100), 0, BUSH_SYNC_NAMES.length - 1)] || '1/4';
    const hz = 0.02 * Math.pow(2, v * 0.1164);
    return hz >= 10 ? `${hz.toFixed(0)}Hz` : `${hz.toFixed(1)}Hz`;
  };

  const defs = {
    // SUB & NOISE
    sub_oct: { label: 'OCT', min: -4, max: 4, bipolar: true, defaultVal: -1, accent: '#f0a830', format: fmtSigned, get: () => state.patch.sub_oct, set: (v) => { state.patch.sub_oct = v; } },
    sub_lvl: { label: 'LEVEL', min: 0, max: 100, defaultVal: 40, accent: '#f0a830', format: fmtPct, get: () => state.patch.sub_lvl, set: (v) => { state.patch.sub_lvl = v; } },
    noise_pitch: { label: 'PITCH', min: 0, max: 100, defaultVal: 50, accent: '#29a8df', format: fmtPct, get: () => state.patch.noise_pitch, set: (v) => { state.patch.noise_pitch = v; } },
    noise_lvl: { label: 'LEVEL', min: 0, max: 100, defaultVal: 0, accent: '#29a8df', format: fmtPct, get: () => state.patch.noise_lvl, set: (v) => { state.patch.noise_lvl = v; } },

    // FILTER
    flt_cut: { label: 'CUTOFF', min: 0, max: 100, defaultVal: 68, accent: '#78c832', format: fmtPct, get: () => state.patch.flt_cut, set: (v) => { state.patch.flt_cut = v; } },
    flt_res: { label: 'RES', min: 0, max: 100, defaultVal: 15, accent: '#78c832', format: fmtPct, get: () => state.patch.flt_res, set: (v) => { state.patch.flt_res = v; } },
    flt_drv: { label: 'DRIVE', min: 0, max: 100, defaultVal: 10, accent: '#f0a830', format: fmtPct, get: () => state.patch.flt_drv, set: (v) => { state.patch.flt_drv = v; } },
    flt_env2: { label: 'ENV 2', min: -100, max: 100, bipolar: true, defaultVal: 0, accent: '#29a8df', format: fmtSigned, get: () => state.patch.flt_env2, set: (v) => { state.patch.flt_env2 = v; } },
    flt_stereo: { label: 'STEREO', min: 0, max: 100, defaultVal: 20, accent: '#29a8df', format: fmtPct, get: () => state.patch.flt_stereo, set: (v) => { state.patch.flt_stereo = v; } },
    flt_morph: { label: 'MORPH', min: 0, max: 100, defaultVal: 50, accent: '#78c832', format: fmtPct, get: () => state.patch.flt_morph, set: (v) => { state.patch.flt_morph = v; } },
    flt_mix: { label: 'MIX', min: 0, max: 100, defaultVal: 100, accent: '#78c832', format: fmtPct, get: () => state.patch.flt_mix, set: (v) => { state.patch.flt_mix = v; } },

    // ENV (activeEnv)
    env_atk: { label: 'ATK', min: 0, max: 100, defaultVal: 4, accent: '#f0a830', get: () => state.patch.env[state.activeEnv].atk, set: (v) => { state.patch.env[state.activeEnv].atk = v; } },
    env_hold: { label: 'HOLD', min: 0, max: 100, defaultVal: 0, accent: '#f0a830', get: () => state.patch.env[state.activeEnv].hold, set: (v) => { state.patch.env[state.activeEnv].hold = v; } },
    env_dec: { label: 'DEC', min: 0, max: 100, defaultVal: 45, accent: '#f0a830', get: () => state.patch.env[state.activeEnv].dec, set: (v) => { state.patch.env[state.activeEnv].dec = v; } },
    env_sus: { label: 'SUS', min: 0, max: 100, defaultVal: 80, accent: '#f0a830', get: () => state.patch.env[state.activeEnv].sus, set: (v) => { state.patch.env[state.activeEnv].sus = v; } },
    env_rel: { label: 'REL', min: 0, max: 100, defaultVal: 25, accent: '#f0a830', get: () => state.patch.env[state.activeEnv].rel, set: (v) => { state.patch.env[state.activeEnv].rel = v; } },
    env_a_crv: { label: 'A CRV', min: -100, max: 100, bipolar: true, defaultVal: 0, accent: '#29a8df', format: fmtSigned, get: () => state.patch.env[state.activeEnv].a_crv, set: (v) => { state.patch.env[state.activeEnv].a_crv = v; } },
    env_d_crv: { label: 'D CRV', min: -100, max: 100, bipolar: true, defaultVal: 0, accent: '#29a8df', format: fmtSigned, get: () => state.patch.env[state.activeEnv].d_crv, set: (v) => { state.patch.env[state.activeEnv].d_crv = v; } },
    env_r_crv: { label: 'R CRV', min: -100, max: 100, bipolar: true, defaultVal: 0, accent: '#29a8df', format: fmtSigned, get: () => state.patch.env[state.activeEnv].r_crv, set: (v) => { state.patch.env[state.activeEnv].r_crv = v; } },

    // LFO (activeLfo)
    lfo_rate: { label: 'RATE', min: 0, max: 100, defaultVal: 38, accent: '#29a8df', format: (v) => fmtLfoRate(v, state.patch.lfo[state.activeLfo].bpm_sync), get: () => state.patch.lfo[state.activeLfo].rate, set: (v) => { state.patch.lfo[state.activeLfo].rate = v; } },
    lfo_skew: { label: 'SKEW', min: 0, max: 100, defaultVal: 50, accent: '#29a8df', format: fmtPct, get: () => state.patch.lfo[state.activeLfo].skew, set: (v) => { state.patch.lfo[state.activeLfo].skew = v; } },
    lfo_phase: { label: 'PHASE', min: 0, max: 100, defaultVal: 0, accent: '#29a8df', format: (v) => `${Math.round(v * 3.6)}°`, get: () => state.patch.lfo[state.activeLfo].phase, set: (v) => { state.patch.lfo[state.activeLfo].phase = v; } },
    lfo_smooth: { label: 'SMOOTH', min: 0, max: 100, defaultVal: 0, accent: '#29a8df', format: fmtPct, get: () => state.patch.lfo[state.activeLfo].smooth, set: (v) => { state.patch.lfo[state.activeLfo].smooth = v; } },
    lfo_depth: { label: 'DEPTH', min: 0, max: 100, defaultVal: 100, accent: '#29a8df', format: fmtPct, get: () => state.patch.lfo[state.activeLfo].depth, set: (v) => { state.patch.lfo[state.activeLfo].depth = v; } },

    // CHAOS
    chaos0_rate: { label: 'RATE', min: 0, max: 100, defaultVal: 35, accent: '#78c832', format: (v) => fmtLfoRate(v, state.patch.chaos_bpm[0]), get: () => state.patch.chaos_rate[0], set: (v) => { state.patch.chaos_rate[0] = v; } },
    chaos1_rate: { label: 'RATE', min: 0, max: 100, defaultVal: 30, accent: '#29a8df', format: (v) => fmtLfoRate(v, state.patch.chaos_bpm[1]), get: () => state.patch.chaos_rate[1], set: (v) => { state.patch.chaos_rate[1] = v; } },

    // URCHIN 8 FM Macros
    u_harm: { label: 'HARM', min: 0, max: 100, defaultVal: 50, accent: '#f0a830', format: fmtPct, get: () => state.urchin.fm[0], set: (v) => { state.urchin.fm[0] = v; state.urchin.is_init = 0; } },
    u_mod: { label: 'MOD', min: 0, max: 100, defaultVal: 50, accent: '#29a8df', format: fmtPct, get: () => state.urchin.knobs[1], set: (v) => { state.urchin.knobs[1] = v; state.urchin.is_init = 0; } },
    u_snap: { label: 'SNAP', min: 0, max: 100, defaultVal: 40, accent: '#f0a830', format: fmtPct, get: () => state.urchin.fm[1], set: (v) => { state.urchin.fm[1] = v; state.urchin.is_init = 0; } },
    u_tone: { label: 'TONE', min: 0, max: 100, bipolar: true, defaultVal: 50, accent: '#78c832', format: fmtPct, get: () => state.urchin.knobs[2], set: (v) => { state.urchin.knobs[2] = v; } },
    u_mix: { label: 'MIX', min: 0, max: 100, bipolar: true, defaultVal: 50, accent: '#f0a830', format: fmtPct, get: () => state.urchin.fm[2], set: (v) => { state.urchin.fm[2] = v; } },
    u_detn: { label: 'DETN', min: 0, max: 100, bipolar: true, defaultVal: 50, accent: '#29a8df', format: fmtPct, get: () => state.urchin.fm[3], set: (v) => { state.urchin.fm[3] = v; } },
    u_ratio: { label: 'RATIO', min: 0, max: 100, defaultVal: 50, accent: '#f0a830', format: fmtPct, get: () => state.urchin.knobs[0], set: (v) => { state.urchin.knobs[0] = v; } },
    u_res: { label: 'RES', min: 0, max: 100, defaultVal: 20, accent: '#78c832', format: fmtPct, get: () => state.urchin.fm[4], set: (v) => { state.urchin.fm[4] = v; } },

    // GLOBAL FX
    fx_echo: { label: 'ECHO', min: 0, max: 100, defaultVal: 16, accent: '#29a8df', format: fmtPct, get: () => state.fx.echo, set: (v) => { state.fx.echo = v; sendFxCC(94, v); } },
    fx_space: { label: 'SPACE', min: 0, max: 100, defaultVal: 24, accent: '#29a8df', format: fmtPct, get: () => state.fx.verb, set: (v) => { state.fx.verb = v; sendFxCC(91, v); } },
    fx_tone: { label: 'TONE', min: 0, max: 100, defaultVal: 50, accent: '#78c832', format: fmtPct, get: () => state.fx.tone, set: (v) => { state.fx.tone = v; sendFxCC(74, v); } },

    // FOOTER 4 PERFORMANCE MACROS (synced 1:1 with OSC A / FILTER / SUB)
    macro_morph: { label: 'MORPH', min: 0, max: 100, defaultVal: 28, accent: '#f0a830', format: fmtPct, get: () => state.patch.osc[0].pos, set: (v) => { state.patch.osc[0].pos = v; } },
    macro_warp: { label: 'WARP', min: 0, max: 100, defaultVal: 35, accent: '#f0a830', format: fmtPct, get: () => state.patch.osc[0].warp_amt, set: (v) => { state.patch.osc[0].warp_amt = v; } },
    macro_cutoff: { label: 'CUTOFF', min: 0, max: 100, defaultVal: 68, accent: '#78c832', format: fmtPct, get: () => state.patch.flt_cut, set: (v) => { state.patch.flt_cut = v; } },
    macro_sub: { label: 'SUB', min: 0, max: 100, defaultVal: 42, accent: '#29a8df', format: fmtPct, get: () => state.patch.sub_lvl, set: (v) => { state.patch.sub_lvl = v; } },
  };

  // Add OSC A (0) and OSC B (1) knobs
  [0, 1].forEach((oi) => {
    const acc = oi === 0 ? '#f0a830' : '#29a8df';
    defs[`osc${oi}_pos`] = { label: 'WT POS', min: 0, max: 100, defaultVal: 0, accent: acc, format: fmtPct, get: () => state.patch.osc[oi].pos, set: (v) => { state.patch.osc[oi].pos = v; } };
    defs[`osc${oi}_warp_amt`] = { label: 'AMT', min: 0, max: 100, defaultVal: 0, accent: acc, format: fmtPct, get: () => state.patch.osc[oi].warp_amt, set: (v) => { state.patch.osc[oi].warp_amt = v; } };
    defs[`osc${oi}_pan`] = { label: 'PAN', min: -50, max: 50, bipolar: true, defaultVal: 0, accent: acc, format: (v) => (v === 0 ? 'C' : v < 0 ? `L${-v}` : `R${v}`), get: () => state.patch.osc[oi].pan, set: (v) => { state.patch.osc[oi].pan = v; } };
    defs[`osc${oi}_level`] = { label: 'LEVEL', min: 0, max: 100, defaultVal: oi === 0 ? 80 : 0, accent: acc, format: fmtPct, get: () => state.patch.osc[oi].level, set: (v) => { state.patch.osc[oi].level = v; } };
    defs[`osc${oi}_voices`] = { label: 'VOICES', min: 1, max: 8, defaultVal: 1, accent: acc, get: () => state.patch.osc[oi].voices, set: (v) => { state.patch.osc[oi].voices = v; } };
    defs[`osc${oi}_detune`] = { label: 'DETUNE', min: 0, max: 100, defaultVal: 20, accent: acc, format: fmtPct, get: () => state.patch.osc[oi].detune, set: (v) => { state.patch.osc[oi].detune = v; } };
    defs[`osc${oi}_blend`] = { label: 'BLEND', min: 0, max: 100, defaultVal: 65, accent: acc, format: fmtPct, get: () => state.patch.osc[oi].blend, set: (v) => { state.patch.osc[oi].blend = v; } };
    defs[`osc${oi}_width`] = { label: 'WIDTH', min: -100, max: 100, bipolar: true, defaultVal: 75, accent: acc, format: fmtSigned, get: () => state.patch.osc[oi].width, set: (v) => { state.patch.osc[oi].width = v; } };
    defs[`osc${oi}_phase`] = { label: 'PHASE', min: 0, max: 101, defaultVal: 0, accent: acc, format: fmtPhase, get: () => state.patch.osc[oi].phase, set: (v) => { state.patch.osc[oi].phase = v; } };
    defs[`osc${oi}_rand_ph`] = { label: 'RAND', min: 0, max: 100, defaultVal: 15, accent: acc, format: fmtPct, get: () => state.patch.osc[oi].rand_ph, set: (v) => { state.patch.osc[oi].rand_ph = v; } };
  });

  $$('[data-knob]').forEach((slot) => {
    const key = slot.dataset.knob;
    if (defs[key]) {
      knobs.set(key, createKnob(slot, defs[key]));
    }
  });
}

function sendFxCC(cc, pct) {
  if (!state.midiConnected) return;
  try {
    transport.sendCC(cc, clamp(Math.round((pct / 100) * 127), 0, 127), 0);
  } catch { /* noop */ }
}

/* ==========================================================================
   Build Static Controls (Selects, Sub Shapes, Matrix, Urchin, Mixer, Piano)
   ========================================================================== */
function fillSelect(el, items, numbered = false) {
  el.innerHTML = '';
  items.forEach((name, idx) => {
    const opt = document.createElement('option');
    opt.value = String(idx);
    opt.textContent = numbered ? `${String(idx + 1).padStart(2, '0')} · ${name}` : name;
    el.appendChild(opt);
  });
}

function buildStaticControls() {
  // Sub shapes
  const subBox = $('#sub-shapes');
  const shortShapes = ['SIN', 'TRI', 'SQR', 'SAW', 'RND', 'PLS'];
  BUSH_SUB_SHAPES.forEach((name, idx) => {
    const btn = document.createElement('button');
    btn.className = 'sub-shape-btn';
    btn.dataset.shape = String(idx);
    btn.title = name;
    btn.textContent = shortShapes[idx] || name;
    btn.addEventListener('click', () => {
      pushUndo();
      state.patch.sub_shape = idx;
      onPatchMutated();
    });
    subBox.appendChild(btn);
  });

  // Sub bus
  $$('#sub-bus-group .seg-btn').forEach((btn) => {
    btn.addEventListener('click', () => {
      pushUndo();
      state.patch.sub_bus = Number(btn.dataset.bus);
      onPatchMutated();
    });
  });

  // Selects
  fillSelect($('#noise-col'), BUSH_NOISE_COLS);
  fillSelect($('#osc0-bank'), BUSH_BANKS);
  fillSelect($('#osc1-bank'), BUSH_BANKS);
  fillSelect($('#osc0-warp'), BUSH_WARPS);
  fillSelect($('#osc1-warp'), BUSH_WARPS);
  fillSelect($('#flt-type'), BUSH_FILTERS);
  fillSelect($('#lfo-mode'), BUSH_LFO_MODES);
  fillSelect($('#lfo-rand'), BUSH_LFO_RAND);
  fillSelect($('#fx-time-select'), FX_TIMES);
  fillSelect($('#urchin-preset-select'), URCHIN_PRESETS.map((p) => p.name), true);

  // Select listeners
  $('#noise-col').addEventListener('change', (e) => { pushUndo(); state.patch.noise_col = Number(e.target.value); onPatchMutated(); });
  [0, 1].forEach((oi) => {
    $(`#osc${oi}-bank`).addEventListener('change', (e) => { pushUndo(); state.patch.osc[oi].bank = Number(e.target.value); onPatchMutated(); });
    $(`#osc${oi}-warp`).addEventListener('change', (e) => { pushUndo(); state.patch.osc[oi].warp_mode = Number(e.target.value); onPatchMutated(); });
    ['oct', 'semi', 'fine'].forEach((prop) => {
      $(`#osc${oi}-${prop}`).addEventListener('change', (e) => {
        pushUndo();
        state.patch.osc[oi][prop] = Number(e.target.value) || 0;
        onPatchMutated();
      });
    });
  });

  $('#flt-type').addEventListener('change', (e) => { pushUndo(); state.patch.flt_type = Number(e.target.value); onPatchMutated(); });
  $('#flt-keytrk').addEventListener('click', () => { pushUndo(); state.patch.flt_keytrk = state.patch.flt_keytrk ? 0 : 1; onPatchMutated(); });

  // Filter routing pills (A, B, N, S)
  $$('#flt-route-pills .route-pill').forEach((btn) => {
    btn.addEventListener('click', () => {
      pushUndo();
      const r = btn.dataset.route;
      if (r === 'a') state.patch.flt_route ^= 1;
      else if (r === 'b') state.patch.flt_route ^= 2;
      else if (r === 'n') state.patch.flt_route ^= 4;
      else if (r === 's') state.patch.sub_bus = state.patch.sub_bus === 0 ? 2 : 0;
      onPatchMutated();
    });
  });

  // ENV & LFO subtabs
  $$('#env-tabs .subtab-btn').forEach((btn) => {
    btn.addEventListener('click', () => {
      state.activeEnv = Number(btn.dataset.env);
      syncAllUI();
    });
  });
  $$('#lfo-tabs .subtab-btn').forEach((btn) => {
    btn.addEventListener('click', () => {
      state.activeLfo = Number(btn.dataset.lfo);
      syncAllUI();
    });
  });

  $('#lfo-bpm').addEventListener('click', () => { pushUndo(); const l = state.patch.lfo[state.activeLfo]; l.bpm_sync = l.bpm_sync ? 0 : 1; onPatchMutated(); });
  $('#lfo-bip').addEventListener('click', () => { pushUndo(); const l = state.patch.lfo[state.activeLfo]; l.bipolar = l.bipolar ? 0 : 1; onPatchMutated(); });
  $('#lfo-mode').addEventListener('change', (e) => { pushUndo(); state.patch.lfo[state.activeLfo].mode = Number(e.target.value); onPatchMutated(); });
  $('#lfo-rand').addEventListener('change', (e) => { pushUndo(); state.patch.lfo[state.activeLfo].random = Number(e.target.value); onPatchMutated(); });

  [0, 1].forEach((ci) => {
    $(`#chaos${ci}-bpm`).addEventListener('click', () => {
      pushUndo();
      state.patch.chaos_bpm[ci] = state.patch.chaos_bpm[ci] ? 0 : 1;
      onPatchMutated();
    });
  });

  // FX Time & LOFI toggle
  $('#fx-time-select').addEventListener('change', (e) => {
    state.fx.time = Number(e.target.value);
    syncEngines(false);
    renderSignalFlow();
  });
  $('#fx-lofi-toggle').addEventListener('click', () => {
    state.fx.lofi = state.fx.lofi ? 0 : 1;
    syncAllUI();
    syncEngines(false);
    toast(state.fx.lofi ? 'LOFI 1/2 Sample Rate ENABLED' : 'LOFI disabled (Full SR)', state.fx.lofi ? 'amber' : 'cyan');
  });

  // Urchin algo buttons & preset
  const algoBtns = $('#urchin-algo-btns');
  for (let a = 1; a <= 8; a++) {
    const b = document.createElement('button');
    b.className = 'algo-btn';
    b.dataset.algo = String(a);
    b.textContent = String(a);
    b.addEventListener('click', () => {
      state.urchin.algo = a;
      state.urchin.is_init = 0;
      syncAllUI();
      syncEngines(false);
      if (state.midiConnected) transport.sendUrchin(state.urchin);
    });
    algoBtns.appendChild(b);
  }
  $('#urchin-preset-select').addEventListener('change', (e) => {
    loadUrchinPreset(Number(e.target.value));
  });
  $('#btn-urchin-init').addEventListener('click', () => {
    state.urchin = { preset: 0, algo: 1, fm: [50, 0, 50, 50, 0], knobs: [50, 0, 50, 0], is_init: 1 };
    syncAllUI();
    syncEngines(false);
    toast('Urchin INIT SINE loaded', 'amber');
  });
  $('#btn-urchin-audition').addEventListener('click', () => {
    state.urchinAudition = !state.urchinAudition;
    syncAllUI();
    syncEngines(false);
    toast(state.urchinAudition ? 'Keyboard auditioning URCHIN FM' : 'Keyboard auditioning BUSH Wavetable', 'cyan');
  });
  $('#btn-urchin-send').addEventListener('click', () => {
    if (!state.midiConnected) return toast('Connect FM-1 first to send Urchin', 'amber');
    transport.sendUrchin(state.urchin);
    toast('Sent Urchin state to FM-1', 'green');
  });

  buildMatrixRows();
  buildMixerStrips();
  buildPianoKeyboard();
}

/* ==========================================================================
   MODULATION MATRIX (8 Slots)
   ========================================================================== */
function buildMatrixRows() {
  const container = $('#matrix-rows');
  container.innerHTML = '';

  for (let i = 0; i < 8; i++) {
    const row = document.createElement('div');
    row.className = 'matrix-row';
    row.dataset.slot = String(i);
    row.innerHTML = `
      <span class="mat-idx">M${i + 1}</span>
      <select class="mini-select mat-src"></select>
      <div class="bipolar-bar mat-amt" title="Drag horizontally (-100%..+100%), dbl-click to zero">
        <div class="bipolar-zero"></div>
        <div class="bipolar-fill"></div>
        <div class="bipolar-val">0%</div>
      </div>
      <select class="mini-select mat-dst"></select>
      <button class="pill-toggle mat-bip" title="Bipolar Modulation">±</button>
      <div class="bipolar-bar mat-crv" title="Curve (-100..+100)">
        <div class="bipolar-zero"></div>
        <div class="bipolar-fill"></div>
        <div class="bipolar-val">0</div>
      </div>
      <select class="mini-select mat-aux-src"></select>
      <button class="pill-toggle mat-aux-mode">×AUX</button>
      <div class="bipolar-bar mat-aux-crv" title="Aux Curve (-100..+100)">
        <div class="bipolar-zero"></div>
        <div class="bipolar-fill"></div>
        <div class="bipolar-val">0</div>
      </div>
      <button class="mat-clear" title="Clear Slot">✕</button>
    `;

    const srcSel = row.querySelector('.mat-src');
    const dstSel = row.querySelector('.mat-dst');
    const auxSel = row.querySelector('.mat-aux-src');
    fillSelect(srcSel, BM_SRCS);
    fillSelect(dstSel, BM_DSTS);
    fillSelect(auxSel, BM_SRCS);

    srcSel.addEventListener('change', () => { pushUndo(); state.patch.mat[i].src = Number(srcSel.value); onPatchMutated(); });
    dstSel.addEventListener('change', () => { pushUndo(); state.patch.mat[i].dst = Number(dstSel.value); onPatchMutated(); });
    auxSel.addEventListener('change', () => {
      pushUndo();
      const s = state.patch.mat[i];
      s.flags_aux = (s.flags_aux & 0x03) | ((Number(auxSel.value) & 0x3f) << 2);
      onPatchMutated();
    });

    row.querySelector('.mat-bip').addEventListener('click', () => {
      pushUndo();
      state.patch.mat[i].flags_aux ^= 1;
      onPatchMutated();
    });

    row.querySelector('.mat-aux-mode').addEventListener('click', () => {
      pushUndo();
      state.patch.mat[i].flags_aux ^= 2;
      onPatchMutated();
    });

    row.querySelector('.mat-clear').addEventListener('click', () => {
      pushUndo();
      state.patch.mat[i] = { src: 0, dst: 0, amt: 0, curve: 0, flags_aux: 0, aux_curve: 0 };
      onPatchMutated();
    });

    const wireBipolarBar = (barEl, getVal, setVal) => {
      const updateFromClientX = (clientX) => {
        const rect = barEl.getBoundingClientRect();
        const t = clamp((clientX - rect.left) / rect.width, 0, 1);
        setVal(Math.round((t * 2 - 1) * 100));
        onPatchMutated();
      };
      barEl.addEventListener('pointerdown', (e) => {
        e.preventDefault();
        barEl.setPointerCapture(e.pointerId);
        pushUndo();
        updateFromClientX(e.clientX);
      });
      barEl.addEventListener('pointermove', (e) => {
        if (!barEl.hasPointerCapture(e.pointerId)) return;
        updateFromClientX(e.clientX);
      });
      barEl.addEventListener('dblclick', () => {
        pushUndo();
        setVal(0);
        onPatchMutated();
      });
    };

    wireBipolarBar(row.querySelector('.mat-amt'), () => state.patch.mat[i].amt, (v) => { state.patch.mat[i].amt = v; });
    wireBipolarBar(row.querySelector('.mat-crv'), () => state.patch.mat[i].curve, (v) => { state.patch.mat[i].curve = v; });
    wireBipolarBar(row.querySelector('.mat-aux-crv'), () => state.patch.mat[i].aux_curve, (v) => { state.patch.mat[i].aux_curve = v; });

    container.appendChild(row);
  }
}

function updateBipolarBar(barEl, val, suffix = '') {
  const fill = barEl.querySelector('.bipolar-fill');
  const txt = barEl.querySelector('.bipolar-val');
  const pct = clamp(val, -100, 100);
  if (pct >= 0) {
    fill.classList.remove('neg');
    fill.style.left = '50%';
    fill.style.width = `${pct * 0.5}%`;
  } else {
    fill.classList.add('neg');
    fill.style.left = `${50 + pct * 0.5}%`;
    fill.style.width = `${-pct * 0.5}%`;
  }
  txt.textContent = `${pct > 0 ? '+' : ''}${pct}${suffix}`;
}

function syncMatrixUI() {
  $$('#matrix-rows .matrix-row').forEach((row, i) => {
    const s = state.patch.mat[i];
    if (!s) return;
    row.querySelector('.mat-src').value = String(s.src ?? 0);
    row.querySelector('.mat-dst').value = String(s.dst ?? 0);
    row.querySelector('.mat-aux-src').value = String((s.flags_aux >> 2) & 0x3f);
    row.querySelector('.mat-bip').classList.toggle('active', !!(s.flags_aux & 1));
    const auxModeBtn = row.querySelector('.mat-aux-mode');
    const inv = !!(s.flags_aux & 2);
    auxModeBtn.textContent = inv ? '×1-AUX' : '×AUX';
    auxModeBtn.classList.toggle('active', inv);
    updateBipolarBar(row.querySelector('.mat-amt'), s.amt ?? 0, '%');
    updateBipolarBar(row.querySelector('.mat-crv'), s.curve ?? 0);
    updateBipolarBar(row.querySelector('.mat-aux-crv'), s.aux_curve ?? 0);
  });
}

function renderSignalFlow() {
  const p = state.patch;
  $('#sf-osca').classList.toggle('active', p.osc[0].level > 0);
  $('#sf-oscb').classList.toggle('active', p.osc[1].level > 0);
  $('#sf-sub').classList.toggle('active', p.sub_lvl > 0);
  $('#sf-sub-bus').textContent = BUSH_SUB_BUS[p.sub_bus] || 'FILT';
  $('#sf-noise').classList.toggle('active', p.noise_lvl > 0);
  $('#sf-flt-name').textContent = BUSH_FILTERS[p.flt_type] || 'FILTER';
  $('#sf-lofi-tag').textContent = state.fx.lofi ? 'LOFI 1/2 SR' : `ECHO ${FX_TIMES[state.fx.time] || '1/8'}`;
}

/* ==========================================================================
   8-Track Groovebox Mixer (WebMIDI CC 7, 10, 94, 91)
   ========================================================================== */
function buildMixerStrips() {
  const wrap = $('#mixer-strips');
  wrap.innerHTML = '';

  TRACK_NAMES.forEach(([tag, name], ch) => {
    const m = state.mixer[ch];
    const strip = document.createElement('div');
    strip.className = 'mix-strip';
    strip.innerHTML = `
      <div class="mix-trk-badge">${tag}<span>${name}</span></div>
      <div class="mix-fader-wrap">
        <input type="range" class="mix-fader" min="0" max="127" value="${m.lvl}" title="CC 7 Level (Ch ${ch + 1})" />
      </div>
      <div class="mix-lvl-readout">${m.lvl}</div>
      <div class="mix-mini-knobs">
        <label class="mix-cc-row"><span>PAN</span><input type="range" class="cc-pan" min="0" max="127" value="${m.pan}" /></label>
        <label class="mix-cc-row"><span>ECH</span><input type="range" class="cc-echo" min="0" max="127" value="${m.echo}" /></label>
        <label class="mix-cc-row"><span>SPC</span><input type="range" class="cc-space" min="0" max="127" value="${m.space}" /></label>
      </div>
    `;

    const fader = strip.querySelector('.mix-fader');
    const readout = strip.querySelector('.mix-lvl-readout');
    fader.addEventListener('input', () => {
      m.lvl = Number(fader.value);
      readout.textContent = String(m.lvl);
      if (state.midiConnected) transport.sendCC(7, m.lvl, ch);
    });
    strip.querySelector('.cc-pan').addEventListener('input', (e) => {
      m.pan = Number(e.target.value);
      if (state.midiConnected) transport.sendCC(10, m.pan, ch);
    });
    strip.querySelector('.cc-echo').addEventListener('input', (e) => {
      m.echo = Number(e.target.value);
      if (state.midiConnected) transport.sendCC(94, m.echo, ch);
    });
    strip.querySelector('.cc-space').addEventListener('input', (e) => {
      m.space = Number(e.target.value);
      if (state.midiConnected) transport.sendCC(91, m.space, ch);
    });

    wrap.appendChild(strip);
  });
}

/* ==========================================================================
   Interactive Canvases (Drag WT POS, Filter Cut/Res, Env Nodes, LFO Skew)
   ========================================================================== */
function wireInteractiveCanvases() {
  // OSC A & B 3D Wavetable drag -> WT POS
  [0, 1].forEach((oi) => {
    const cvs = $(`#wt-canvas-${oi}`);
    const scrub = (e) => {
      const rect = cvs.getBoundingClientRect();
      const t = clamp((e.clientX - rect.left) / rect.width, 0, 1);
      state.patch.osc[oi].pos = Math.round(t * 100);
      onPatchMutated();
    };
    cvs.addEventListener('pointerdown', (e) => {
      e.preventDefault();
      cvs.setPointerCapture(e.pointerId);
      pushUndo();
      scrub(e);
    });
    cvs.addEventListener('pointermove', (e) => {
      if (!cvs.hasPointerCapture(e.pointerId)) return;
      scrub(e);
    });
  });

  // Filter canvas drag -> X = Cutoff, Y = Resonance
  const fltCvs = $('#flt-canvas');
  const scrubFlt = (e) => {
    const rect = fltCvs.getBoundingClientRect();
    const u = clamp((e.clientX - rect.left) / rect.width, 0, 1);
    const v = clamp(1 - (e.clientY - rect.top) / rect.height, 0, 1);
    state.patch.flt_cut = clamp(Math.round(((u - 0.12) / 0.76) * 100), 0, 100);
    state.patch.flt_res = clamp(Math.round(((v - 0.12) / 0.8) * 100), 0, 100);
    onPatchMutated();
  };
  fltCvs.addEventListener('pointerdown', (e) => {
    e.preventDefault();
    fltCvs.setPointerCapture(e.pointerId);
    pushUndo();
    scrubFlt(e);
  });
  fltCvs.addEventListener('pointermove', (e) => {
    if (!fltCvs.hasPointerCapture(e.pointerId)) return;
    scrubFlt(e);
  });

  // Envelope canvas drag -> nearest handle (ATK / DEC+SUS / REL)
  const envCvs = $('#env-canvas');
  let envHandle = null;
  envCvs.addEventListener('pointerdown', (e) => {
    e.preventDefault();
    envCvs.setPointerCapture(e.pointerId);
    const rect = envCvs.getBoundingClientRect();
    const mx = e.clientX - rect.left;
    const my = e.clientY - rect.top;
    const p = getEnvPoints(rect.width, rect.height, state.patch.env[state.activeEnv]);
    const dists = [
      { id: 'atk', d: Math.hypot(mx - p.xA, my - p.yTop) },
      { id: 'dec', d: Math.hypot(mx - p.xD, my - p.ySus) },
      { id: 'rel', d: Math.hypot(mx - p.xR, my - p.yBot) },
    ].sort((a, b) => a.d - b.d);
    envHandle = dists[0].id;
    pushUndo();
  });
  envCvs.addEventListener('pointermove', (e) => {
    if (!envCvs.hasPointerCapture(e.pointerId) || !envHandle) return;
    const rect = envCvs.getBoundingClientRect();
    const u = clamp((e.clientX - rect.left) / rect.width, 0, 1);
    const v = clamp(1 - (e.clientY - rect.top) / rect.height, 0, 1);
    const env = state.patch.env[state.activeEnv];
    if (envHandle === 'atk') env.atk = clamp(Math.round(u * 300), 0, 100);
    else if (envHandle === 'dec') {
      env.dec = clamp(Math.round((u - 0.15) * 200), 0, 100);
      env.sus = clamp(Math.round(v * 100), 0, 100);
    } else if (envHandle === 'rel') {
      env.rel = clamp(Math.round((u - 0.5) * 200), 0, 100);
    }
    onPatchMutated();
  });

  // LFO canvas drag -> X = Skew, Y = Depth
  const lfoCvs = $('#lfo-canvas');
  const scrubLfo = (e) => {
    const rect = lfoCvs.getBoundingClientRect();
    const u = clamp((e.clientX - rect.left) / rect.width, 0, 1);
    const v = clamp(1 - (e.clientY - rect.top) / rect.height, 0, 1);
    const lf = state.patch.lfo[state.activeLfo];
    lf.skew = Math.round(u * 100);
    lf.depth = Math.round(v * 100);
    onPatchMutated();
  };
  lfoCvs.addEventListener('pointerdown', (e) => {
    e.preventDefault();
    lfoCvs.setPointerCapture(e.pointerId);
    pushUndo();
    scrubLfo(e);
  });
  lfoCvs.addEventListener('pointermove', (e) => {
    if (!lfoCvs.hasPointerCapture(e.pointerId)) return;
    scrubLfo(e);
  });
}

/* ==========================================================================
   4-Octave Interactive Piano Keyboard + Computer Keyboard
   ========================================================================== */
const WHITE_SEMITONES = [0, 2, 4, 5, 7, 9, 11];
const BLACK_MAP = { 0: 1, 1: 3, 3: 6, 4: 8, 5: 10 }; // white-index-in-octave -> semitone
const KEY_MAP = {
  KeyA: 0, KeyW: 1, KeyS: 2, KeyE: 3, KeyD: 4, KeyF: 5, KeyT: 6,
  KeyG: 7, KeyY: 8, KeyH: 9, KeyU: 10, KeyJ: 11, KeyK: 12, KeyO: 13, KeyL: 14,
};

function buildPianoKeyboard() {
  const wrap = $('#piano-wrap');
  wrap.innerHTML = '';
  const octaves = 4;
  const totalWhites = octaves * 7;
  const baseMidi = (state.baseOctave + 1) * 12; // baseOctave=2 -> C2 (36) ... wait C1=24
  const startMidi = clamp(state.baseOctave * 12, 12, 72);

  $('#oct-readout').textContent = `C${state.baseOctave - 1}–B${state.baseOctave + 2}`;

  let pointerDown = false;
  let pointerNote = null;

  const stopPointerNote = () => {
    if (pointerNote !== null) {
      triggerNoteOff(pointerNote);
      pointerNote = null;
    }
    pointerDown = false;
  };
  window.addEventListener('pointerup', stopPointerNote);

  for (let oct = 0; oct < octaves; oct++) {
    for (let wIdx = 0; wIdx < 7; wIdx++) {
      const midi = startMidi + oct * 12 + WHITE_SEMITONES[wIdx];
      const key = document.createElement('div');
      key.className = 'piano-white';
      key.dataset.midi = String(midi);
      if (wIdx === 0) key.textContent = `C${state.baseOctave - 1 + oct}`;

      key.addEventListener('pointerdown', (e) => {
        e.preventDefault();
        pointerDown = true;
        pointerNote = midi;
        triggerNoteOn(midi, 108);
      });
      key.addEventListener('pointerenter', () => {
        if (!pointerDown || pointerNote === midi) return;
        if (pointerNote !== null) triggerNoteOff(pointerNote);
        pointerNote = midi;
        triggerNoteOn(midi, 108);
      });
      wrap.appendChild(key);
    }
  }

  // Black keys overlay
  for (let oct = 0; oct < octaves; oct++) {
    for (let wIdx = 0; wIdx < 7; wIdx++) {
      if (!(wIdx in BLACK_MAP)) continue;
      const midi = startMidi + oct * 12 + BLACK_MAP[wIdx];
      const globalWhite = oct * 7 + wIdx;
      const leftPct = ((globalWhite + 0.66) / totalWhites) * 100;
      const widthPct = (0.68 / totalWhites) * 100;

      const bkey = document.createElement('div');
      bkey.className = 'piano-black';
      bkey.dataset.midi = String(midi);
      bkey.style.left = `${leftPct}%`;
      bkey.style.width = `${widthPct}%`;

      bkey.addEventListener('pointerdown', (e) => {
        e.preventDefault();
        e.stopPropagation();
        pointerDown = true;
        pointerNote = midi;
        triggerNoteOn(midi, 114);
      });
      bkey.addEventListener('pointerenter', () => {
        if (!pointerDown || pointerNote === midi) return;
        if (pointerNote !== null) triggerNoteOff(pointerNote);
        pointerNote = midi;
        triggerNoteOn(midi, 114);
      });
      wrap.appendChild(bkey);
    }
  }
}

function setKeyVisual(midi, on) {
  const el = $(`.piano-wrap [data-midi="${midi}"]`);
  if (el) el.classList.toggle('active', on);
}

async function ensureAudioReady() {
  if (!state.audioEnabled) {
    state.audioEnabled = true;
    await audio.init();
    audio.setEnabled(true);
    audio.setVolume(Number($('#mon-vol').value) / 100);
    syncEngines(false);
    updateAudioToggleUI();
  }
}

function triggerNoteOn(midi, vel = 105) {
  state.activeNotes.add(midi);
  setKeyVisual(midi, true);
  if (state.audioEnabled) {
    audio.noteOn(midi, vel);
  }
  if (state.midiConnected) {
    const ch = state.urchinAudition ? 2 : 1; // T2=BUSH(ch1), T3=URCHIN(ch2)
    transport.sendNote(true, midi, vel, ch);
  }
}

function triggerNoteOff(midi) {
  state.activeNotes.delete(midi);
  setKeyVisual(midi, false);
  if (state.audioEnabled) {
    audio.noteOff(midi);
  }
  if (state.midiConnected) {
    const ch = state.urchinAudition ? 2 : 1;
    transport.sendNote(false, midi, 0, ch);
  }
}

function panicAll() {
  Array.from(state.activeNotes).forEach((m) => setKeyVisual(m, false));
  state.activeNotes.clear();
  try { audio.panic(); } catch { /* noop */ }
  try { if (state.midiConnected) transport.sendPanic(); } catch { /* noop */ }
  toast('PANIC · All notes off', 'amber');
}

/* ==========================================================================
   Preset Library & User Bank (LocalStorage)
   ========================================================================== */
function loadUserBank() {
  try {
    const raw = localStorage.getItem(USER_BANK_KEY);
    state.userBank = raw ? JSON.parse(raw) : [];
  } catch {
    state.userBank = [];
  }
}

function saveUserBank() {
  try {
    localStorage.setItem(USER_BANK_KEY, JSON.stringify(state.userBank));
  } catch { /* noop */ }
}

function refreshPresetLists() {
  // Header preset dropdown
  const sel = $('#preset-select');
  sel.innerHTML = '';
  const fg = document.createElement('optgroup');
  fg.label = 'Factory BUSH';
  BUSH_BANKS.forEach((name, idx) => {
    const o = document.createElement('option');
    o.value = `factory:${idx}`;
    o.textContent = `${String(idx + 1).padStart(2, '0')} · ${name}`;
    fg.appendChild(o);
  });
  sel.appendChild(fg);

  if (state.userBank.length) {
    const ug = document.createElement('optgroup');
    ug.label = 'User Saved';
    state.userBank.forEach((entry, idx) => {
      const o = document.createElement('option');
      o.value = `user:${idx}`;
      o.textContent = `U${idx + 1} · ${entry.name}`;
      ug.appendChild(o);
    });
    sel.appendChild(ug);
  }

  // Library Factory BUSH
  const lb = $('#lib-factory-bush');
  lb.innerHTML = '';
  BUSH_BANKS.forEach((name, idx) => {
    const item = document.createElement('div');
    item.className = 'lib-item';
    item.innerHTML = `<span>${String(idx + 1).padStart(2, '0')} · ${name}</span><span class="mini-lbl">LOAD</span>`;
    item.addEventListener('click', () => {
      pushUndo();
      state.patch = createFactoryBushPatch(idx);
      state.patchName = name;
      state.urchinAudition = false;
      sel.value = `factory:${idx}`;
      syncAllUI();
      syncEngines(true);
      toast(`Loaded BUSH "${name}"`, 'amber');
    });
    lb.appendChild(item);
  });

  // Library Factory URCHIN
  const lu = $('#lib-factory-urchin');
  lu.innerHTML = '';
  URCHIN_PRESETS.forEach((up, idx) => {
    const item = document.createElement('div');
    item.className = 'lib-item';
    item.innerHTML = `<span>${String(idx + 1).padStart(2, '0')} · ${up.name}</span><span class="mini-lbl">ALGO ${up.algo}</span>`;
    item.addEventListener('click', () => {
      loadUrchinPreset(idx);
      state.urchinAudition = true;
      syncAllUI();
      syncEngines(false);
      toast(`Loaded URCHIN "${up.name}"`, 'cyan');
    });
    lu.appendChild(item);
  });

  // Library User Bank
  const lub = $('#lib-user-bank');
  lub.innerHTML = '';
  if (!state.userBank.length) {
    lub.innerHTML = `<div class="mini-lbl" style="padding:12px;text-align:center;">No saved patches yet. Click "+ Save Current".</div>`;
  } else {
    state.userBank.forEach((entry, idx) => {
      const item = document.createElement('div');
      item.className = 'lib-item';
      item.innerHTML = `
        <span>${entry.name}</span>
        <div class="lib-item-actions">
          <button class="btn btn-subtle btn-xs act-load">Load</button>
          <button class="btn btn-danger-ghost btn-xs act-del">✕</button>
        </div>
      `;
      item.querySelector('.act-load').addEventListener('click', (e) => {
        e.stopPropagation();
        pushUndo();
        state.patch = bushSanitize(entry.patch);
        state.patchName = entry.name;
        if (entry.fx) state.fx = { ...state.fx, ...entry.fx };
        if (entry.urchin) state.urchin = { ...entry.urchin };
        syncAllUI();
        syncEngines(true);
        toast(`Loaded "${entry.name}"`, 'green');
      });
      item.querySelector('.act-del').addEventListener('click', (e) => {
        e.stopPropagation();
        state.userBank.splice(idx, 1);
        saveUserBank();
        refreshPresetLists();
      });
      lub.appendChild(item);
    });
  }
}

function loadUrchinPreset(idx) {
  state.urchin = createFactoryUrchin(idx);
  syncAllUI();
  syncEngines(false);
  if (state.midiConnected) transport.sendUrchin(state.urchin);
}

/* ==========================================================================
   File I/O & Global Drag-and-Drop (.fxp, .bobpatch, .bush, .wav)
   ========================================================================== */
function downloadBlob(blob, filename) {
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 1500);
}

async function handleImportedFile(file) {
  if (!file) return;
  const lower = file.name.toLowerCase();

  try {
    if (lower.endsWith('.fxp') || lower.endsWith('.serumpreset')) {
      const buf = await file.arrayBuffer();
      const res = await parseSerumFxp(buf, file.name);
      pushUndo();
      state.patch = bushSanitize(res.patch);
      state.patchName = res.presetName || file.name.replace(/\.[^.]+$/, '');
      if (res.fx) state.fx = { ...state.fx, ...res.fx };
      state.urchinAudition = false;
      syncAllUI();
      syncEngines(true);
      showFxpDiagnosticReport(res);
      toast(`Serum .fxp imported: "${state.patchName}" (${res.summary.mapped}/${res.summary.total} params)`, 'amber');
    } else if (lower.endsWith('.bush')) {
      const buf = new Uint8Array(await file.arrayBuffer());
      pushUndo();
      state.patch = decodeBushPatch(buf);
      state.patchName = file.name.replace(/\.bush$/i, '');
      syncAllUI();
      syncEngines(true);
      toast(`Loaded 148 B .bush "${state.patchName}"`, 'green');
    } else {
      const text = await file.text();
      const parsed = parseBobPatchJson(text);
      pushUndo();
      state.patch = bushSanitize(parsed.bush);
      state.patchName = parsed.name || 'IMPORTED';
      if (parsed.fx) state.fx = { ...state.fx, ...parsed.fx };
      if (parsed.urchin) state.urchin = { ...parsed.urchin };
      syncAllUI();
      syncEngines(true);
      toast(`Opened .bobpatch "${state.patchName}"`, 'green');
    }
  } catch (err) {
    toast(`Import failed: ${err.message || err}`, 'danger');
  }
}

function showFxpDiagnosticReport(res) {
  const box = $('#fxp-report');
  box.classList.remove('hidden');
  $('#fxp-report-name').textContent = res.presetName || 'Serum Preset';
  const fltName = BUSH_FILTERS[res.patch.flt_type] || 'Filter';
  $('#fxp-report-summary').textContent = `Mapped ${res.summary.mapped}/${res.summary.total} params · Filter: ${fltName} · ${res.summary.approximations.length} approx`;

  const ul = $('#fxp-report-notes');
  ul.innerHTML = '';
  const notes = [
    ...(res.summary.approximations || []),
    ...(res.summary.dropped || []).map((d) => `Skipped: ${d}`),
  ];
  notes.forEach((n) => {
    const li = document.createElement('li');
    li.textContent = n;
    ul.appendChild(li);
  });
}

function wireGlobalDragAndDrop() {
  const overlay = $('#drop-overlay');
  let dragDepth = 0;

  window.addEventListener('dragenter', (e) => {
    e.preventDefault();
    dragDepth++;
    overlay.classList.remove('hidden');
  });
  window.addEventListener('dragover', (e) => {
    e.preventDefault();
  });
  window.addEventListener('dragleave', () => {
    dragDepth = Math.max(0, dragDepth - 1);
    if (dragDepth === 0) overlay.classList.add('hidden');
  });
  window.addEventListener('drop', (e) => {
    e.preventDefault();
    dragDepth = 0;
    overlay.classList.add('hidden');
    const file = e.dataTransfer?.files?.[0];
    if (file) handleImportedFile(file);
  });

  const dz = $('#fxp-dropzone');
  dz.addEventListener('click', () => $('#input-fxp').click());
  dz.addEventListener('dragover', (e) => { e.preventDefault(); dz.classList.add('dragover'); });
  dz.addEventListener('dragleave', () => dz.classList.remove('dragover'));
  dz.addEventListener('drop', (e) => {
    e.preventDefault();
    dz.classList.remove('dragover');
    const file = e.dataTransfer?.files?.[0];
    if (file) handleImportedFile(file);
  });
}

/* ==========================================================================
   Full UI Sync & Render
   ========================================================================== */
function onPatchMutated() {
  syncAllUI();
  syncEngines(true);
}

function syncAllUI() {
  const p = state.patch;

  // Render all rotary knobs
  knobs.forEach((k) => k.render());

  // Sub shapes & bus
  $$('#sub-shapes .sub-shape-btn').forEach((btn) => {
    btn.classList.toggle('active', Number(btn.dataset.shape) === p.sub_shape);
  });
  $$('#sub-bus-group .seg-btn').forEach((btn) => {
    btn.classList.toggle('active', Number(btn.dataset.bus) === p.sub_bus);
  });

  // Selects & numeric inputs
  $('#noise-col').value = String(p.noise_col);
  [0, 1].forEach((oi) => {
    const o = p.osc[oi];
    $(`#osc${oi}-bank`).value = String(o.bank);
    $(`#osc${oi}-warp`).value = String(o.warp_mode);
    $(`#osc${oi}-oct`).value = String(o.oct);
    $(`#osc${oi}-semi`).value = String(o.semi);
    $(`#osc${oi}-fine`).value = String(o.fine);
    $(`#wt-hud-${oi}`).textContent = `POS ${o.pos}% · ${BUSH_WARPS[o.warp_mode] || 'NONE'}`;
  });

  // Filter
  $('#flt-type').value = String(p.flt_type);
  $('#flt-keytrk').classList.toggle('active', !!p.flt_keytrk);
  $$('#flt-route-pills .route-pill').forEach((btn) => {
    const r = btn.dataset.route;
    const on = r === 'a' ? !!(p.flt_route & 1)
      : r === 'b' ? !!(p.flt_route & 2)
      : r === 'n' ? !!(p.flt_route & 4)
      : p.sub_bus === 0;
    btn.classList.toggle('active', on);
  });
  $('#flt-hud').textContent = `CUT ${p.flt_cut}% · RES ${p.flt_res}%`;

  // ENV tabs
  $$('#env-tabs .subtab-btn').forEach((b) => b.classList.toggle('active', Number(b.dataset.env) === state.activeEnv));
  $('#env-role-lbl').textContent = state.activeEnv === 0 ? 'AMP' : 'MOD / FLT';

  // LFO tabs & toggles
  const lf = p.lfo[state.activeLfo];
  $$('#lfo-tabs .subtab-btn').forEach((b) => b.classList.toggle('active', Number(b.dataset.lfo) === state.activeLfo));
  $('#lfo-bpm').classList.toggle('active', !!lf.bpm_sync);
  $('#lfo-bip').classList.toggle('active', !!lf.bipolar);
  $('#lfo-mode').value = String(lf.mode);
  $('#lfo-rand').value = String(lf.random);

  // Chaos BPM toggles
  $('#chaos0-bpm').classList.toggle('active', !!p.chaos_bpm[0]);
  $('#chaos1-bpm').classList.toggle('active', !!p.chaos_bpm[1]);

  // Matrix & Signal Flow
  syncMatrixUI();
  renderSignalFlow();

  // Urchin
  const u = state.urchin;
  $('#urchin-preset-select').value = String(u.preset ?? 0);
  $('#urchin-algo-name').textContent = URCHIN_ALGO_NAMES[(u.algo || 1) - 1] || 'ALGO 1';
  $$('#urchin-algo-btns .algo-btn').forEach((b) => b.classList.toggle('active', Number(b.dataset.algo) === u.algo));
  $('#btn-urchin-audition').classList.toggle('active', state.urchinAudition);

  // Global FX
  $('#fx-time-select').value = String(state.fx.time ?? 3);
  $('#fx-lofi-toggle').classList.toggle('active', !!state.fx.lofi);
  $('#fx-lofi-led').classList.toggle('on-amber', !!state.fx.lofi);

  // Redraw static/interactive canvases
  redrawCanvases();
}

function redrawCanvases() {
  const p = state.patch;
  drawWavetable3D($('#wt-canvas-0'), p.osc[0], sampleBushWave, '#f0a830');
  drawWavetable3D($('#wt-canvas-1'), p.osc[1], sampleBushWave, '#29a8df');
  drawFilterResponse($('#flt-canvas'), p);
  drawEnvelope($('#env-canvas'), p.env[state.activeEnv], state.activeEnv === 0 ? '#f0a830' : '#29a8df');
  drawLfoShape($('#lfo-canvas'), p.lfo[state.activeLfo], lfoAnimPhase);
  drawUrchinTopology($('#urchin-canvas'), state.urchin.algo, state.urchin);
}

/* ==========================================================================
   Animation Loop (Chaos Attractors, LFO Cursor, Output Level Meter)
   ========================================================================== */
function animLoop(ts) {
  const dt = Math.min(0.05, (ts - lastAnimTs) / 1000);
  lastAnimTs = ts;

  const p = state.patch;
  const lf = p.lfo[state.activeLfo];
  const lfoHz = lf.bpm_sync
    ? 1.5
    : 0.08 + Math.pow((lf.rate ?? 35) / 100, 1.8) * 3.5;
  lfoAnimPhase = (lfoAnimPhase + dt * lfoHz) % 1;

  if (state.activeTab === 'osc') {
    chaosSim.step(0, p.chaos_rate[0], !!p.chaos_bpm[0], dt);
    chaosSim.step(1, p.chaos_rate[1], !!p.chaos_bpm[1], dt);
    chaosSim.draw($('#chaos-canvas-0'), 0);
    chaosSim.draw($('#chaos-canvas-1'), 1);
    drawLfoShape($('#lfo-canvas'), lf, lfoAnimPhase);
  }

  let lvl = 0;
  if (state.audioEnabled && typeof audio.getLevel === 'function') {
    try { lvl = audio.getLevel(); } catch { lvl = 0; }
  }
  drawLevelMeter($('#meter-canvas'), lvl);

  requestAnimationFrame(animLoop);
}

/* ==========================================================================
   Header Controls, File Menu, WebMIDI & Shortcuts
   ========================================================================== */
function updateAudioToggleUI() {
  $('#btn-audio').classList.toggle('active', state.audioEnabled);
  $('#audio-led').classList.toggle('on-green', state.audioEnabled);
}

function wireHeaderAndMenus() {
  // Primary tabs
  $$('#nav-tabs .nav-tab').forEach((btn) => {
    btn.addEventListener('click', () => {
      const tab = btn.dataset.tab;
      state.activeTab = tab;
      $$('#nav-tabs .nav-tab').forEach((b) => {
        const active = b.dataset.tab === tab;
        b.classList.toggle('active', active);
        b.setAttribute('aria-selected', String(active));
      });
      $$('.tab-panel').forEach((panel) => {
        panel.classList.toggle('active', panel.dataset.panel === tab);
      });
      redrawCanvases();
    });
  });

  // Preset dropdown + Prev/Next
  const sel = $('#preset-select');
  const applyPresetVal = (val) => {
    const [kind, rawIdx] = val.split(':');
    const idx = Number(rawIdx);
    pushUndo();
    if (kind === 'factory') {
      state.patch = createFactoryBushPatch(idx);
      state.patchName = BUSH_BANKS[idx] || 'BUSH';
    } else if (kind === 'user' && state.userBank[idx]) {
      state.patch = bushSanitize(state.userBank[idx].patch);
      state.patchName = state.userBank[idx].name;
    }
    syncAllUI();
    syncEngines(true);
  };
  sel.addEventListener('change', () => applyPresetVal(sel.value));

  const stepPreset = (delta) => {
    const opts = Array.from(sel.options);
    if (!opts.length) return;
    const nextIdx = (sel.selectedIndex + delta + opts.length) % opts.length;
    sel.selectedIndex = nextIdx;
    applyPresetVal(sel.value);
  };
  $('#btn-preset-prev').addEventListener('click', () => stepPreset(-1));
  $('#btn-preset-next').addEventListener('click', () => stepPreset(1));

  // File dropdown
  const dd = $('#file-dropdown');
  $('#btn-file-menu').addEventListener('click', (e) => {
    e.stopPropagation();
    dd.classList.toggle('open');
  });
  window.addEventListener('click', () => dd.classList.remove('open'));

  $('#file-menu').addEventListener('click', async (e) => {
    const item = e.target.closest('[data-action]');
    if (!item) return;
    dd.classList.remove('open');
    const act = item.dataset.action;

    if (act === 'import-fxp') $('#input-fxp').click();
    else if (act === 'open-patch') $('#input-open').click();
    else if (act === 'save-bobpatch') {
      const json = exportBobPatchJson(state.patchName, state.patch, state.urchin, state.fx);
      const safe = state.patchName.replace(/[^a-z0-9_-]+/gi, '_');
      downloadBlob(new Blob([json], { type: 'application/json' }), `${safe}.bobpatch`);
      toast(`Saved ${safe}.bobpatch`, 'green');
    } else if (act === 'export-bush') {
      const bytes = exportRawBushBytes(state.patch);
      const safe = state.patchName.replace(/[^a-z0-9_-]+/gi, '_');
      downloadBlob(new Blob([bytes], { type: 'application/octet-stream' }), `${safe}.bush`);
      toast(`Exported 148 B ${safe}.bush`, 'green');
    } else if (act === 'render-wav') {
      try {
        toast('Rendering C3 note to WAV…', 'cyan');
        const wavBlob = await audio.renderNoteToWav(state.patch, 48, 2.2, state.fx);
        const safe = state.patchName.replace(/[^a-z0-9_-]+/gi, '_');
        downloadBlob(wavBlob, `${safe}_C3.wav`);
        toast(`Rendered ${safe}_C3.wav`, 'green');
      } catch (err) {
        toast(`WAV render error: ${err.message || err}`, 'danger');
      }
    } else if (act === 'init-patch') {
      pushUndo();
      state.patch = createInitBushPatch();
      state.patchName = 'INIT PATCH';
      syncAllUI();
      syncEngines(true);
      toast('Initialized clean BUSH patch', 'amber');
    } else if (act === 'undo') doUndo();
    else if (act === 'redo') doRedo();
  });

  $('#input-fxp').addEventListener('change', (e) => {
    if (e.target.files?.[0]) handleImportedFile(e.target.files[0]);
    e.target.value = '';
  });
  $('#input-open').addEventListener('change', (e) => {
    if (e.target.files?.[0]) handleImportedFile(e.target.files[0]);
    e.target.value = '';
  });

  // Save to User Bank
  $('#btn-save-user').addEventListener('click', () => {
    const name = prompt('Save patch to User Bank as:', state.patchName);
    if (!name || !name.trim()) return;
    state.patchName = name.trim().slice(0, 28);
    state.userBank.unshift({
      name: state.patchName,
      patch: clonePatch(state.patch),
      urchin: clonePatch(state.urchin),
      fx: { ...state.fx },
      savedAt: Date.now(),
    });
    saveUserBank();
    refreshPresetLists();
    toast(`Saved "${state.patchName}" to User Bank`, 'green');
  });

  // FXP Report Audition & Send
  $('#btn-fxp-audition').addEventListener('click', async () => {
    await ensureAudioReady();
    const notes = [48, 55, 60];
    notes.forEach((n) => triggerNoteOn(n, 108));
    setTimeout(() => notes.forEach((n) => triggerNoteOff(n)), 950);
  });
  $('#btn-fxp-send').addEventListener('click', () => {
    if (!state.midiConnected) return toast('Connect FM-1 first', 'amber');
    transport.sendBushPatch(state.patch);
    toast('Sent imported patch to FM-1', 'green');
  });

  // Panic
  $('#btn-panic').addEventListener('click', panicAll);

  // Browser Sound & Monitor Volume
  $('#btn-audio').addEventListener('click', async () => {
    state.audioEnabled = !state.audioEnabled;
    if (state.audioEnabled) {
      await audio.init();
      audio.setEnabled(true);
      audio.setVolume(Number($('#mon-vol').value) / 100);
      syncEngines(false);
    } else {
      audio.setEnabled(false);
    }
    updateAudioToggleUI();
  });
  $('#mon-vol').addEventListener('input', (e) => {
    audio.setVolume(Number(e.target.value) / 100);
  });

  // WebMIDI Connect / Get / Send
  transport.onStatus = (st) => {
    const connected = !!(st && (st.connected || st === 'connected'));
    state.midiConnected = connected;
    $('#btn-midi').classList.toggle('connected', connected);
    $('#midi-led').classList.toggle('on-green', connected);
    const devName = st?.outputName || st?.inputName || st?.deviceName || 'FM-1 Connected';
    $('#midi-label').textContent = connected ? devName : 'Connect FM-1';
  };
  const handleHwBush = (patch) => {
    pushUndo();
    state.patch = bushSanitize(patch);
    state.patchName = 'FM-1 HARDWARE';
    syncAllUI();
    syncEngines(false);
    toast('Received BUSH patch from FM-1', 'green');
  };
  transport.onPatchReceived = handleHwBush;
  transport.onBushReceived = handleHwBush;
  transport.onUrchinReceived = (u) => {
    if (!u) return;
    state.urchin = { ...state.urchin, ...u };
    syncAllUI();
    syncEngines(false);
    toast('Received URCHIN state from FM-1', 'green');
  };

  $('#btn-midi').addEventListener('click', async () => {
    try {
      if (state.midiConnected) {
        await transport.disconnect();
        toast('Disconnected from FM-1', 'amber');
      } else {
        await transport.connect();
        toast('Connected to FM-1 over WebMIDI', 'green');
      }
    } catch (err) {
      toast(`WebMIDI: ${err.message || err}`, 'danger');
    }
  });
  $('#btn-hw-get').addEventListener('click', () => {
    if (!state.midiConnected) return toast('Connect FM-1 first', 'amber');
    transport.requestBushPatch();
    toast('Requested BUSH patch from FM-1…', 'cyan');
  });
  $('#btn-hw-send').addEventListener('click', () => {
    if (!state.midiConnected) return toast('Connect FM-1 first', 'amber');
    transport.sendBushPatch(state.patch);
    transport.syncMacroCCs(state.patch);
    toast('Sent 148 B BUSH patch to FM-1', 'green');
  });

  // Octave shift buttons
  $('#btn-oct-down').addEventListener('click', () => {
    state.baseOctave = clamp(state.baseOctave - 1, 1, 5);
    buildPianoKeyboard();
  });
  $('#btn-oct-up').addEventListener('click', () => {
    state.baseOctave = clamp(state.baseOctave + 1, 1, 5);
    buildPianoKeyboard();
  });

  // Computer Keyboard (Notes + Undo/Redo + Octave)
  const heldKeys = new Map();
  window.addEventListener('keydown', (e) => {
    if (e.target.tagName === 'INPUT' || e.target.tagName === 'SELECT' || e.target.tagName === 'TEXTAREA') return;

    if ((e.metaKey || e.ctrlKey) && e.code === 'KeyZ') {
      e.preventDefault();
      if (e.shiftKey) doRedo();
      else doUndo();
      return;
    }
    if (e.repeat) return;

    if (e.code === 'KeyZ') {
      state.baseOctave = clamp(state.baseOctave - 1, 1, 5);
      buildPianoKeyboard();
      return;
    }
    if (e.code === 'KeyX') {
      state.baseOctave = clamp(state.baseOctave + 1, 1, 5);
      buildPianoKeyboard();
      return;
    }

    if (e.code in KEY_MAP) {
      const midi = clamp((state.baseOctave + 1) * 12 + KEY_MAP[e.code], 12, 108);
      heldKeys.set(e.code, midi);
      triggerNoteOn(midi, 110);
    }
  });

  window.addEventListener('keyup', (e) => {
    if (heldKeys.has(e.code)) {
      const midi = heldKeys.get(e.code);
      heldKeys.delete(e.code);
      triggerNoteOff(midi);
    }
  });

  window.addEventListener('resize', () => redrawCanvases());
}

/* ==========================================================================
   Boot
   ========================================================================== */
function boot() {
  loadUserBank();
  registerKnobs();
  buildStaticControls();
  wireInteractiveCanvases();
  wireHeaderAndMenus();
  wireGlobalDragAndDrop();
  refreshPresetLists();
  syncAllUI();
  syncEngines(false);
  requestAnimationFrame(animLoop);
}

boot();
