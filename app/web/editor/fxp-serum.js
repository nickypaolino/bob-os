/**
 * BOB OS — Pure-JS Xfer Serum (.fxp / Serum 2 .SerumPreset) parser &
 * BOB OS patch serialization (.bobpatch JSON, raw 148 B .bush, compat .fxp).
 */

import {
    BUSH_BANKS,
    BUSH_PATCH_SIZE,
    bushSanitize,
    createInitBushPatch,
    encodeBushPatch,
    decodeBushPatch,
} from './bush-codec.js';

const clamp = (v, lo, hi) => (v < lo ? lo : v > hi ? hi : v);
const roundClamp = (v, lo, hi) => Math.round(clamp(Number.isFinite(v) ? v : 0, lo, hi));

function readFourCC(dv, off) {
    if (off + 4 > dv.byteLength) return '';
    return String.fromCharCode(
        dv.getUint8(off), dv.getUint8(off + 1),
        dv.getUint8(off + 2), dv.getUint8(off + 3)
    );
}

function readCString(u8, off, maxLen) {
    let s = '';
    const end = Math.min(u8.length, off + maxLen);
    for (let i = off; i < end; i++) {
        const c = u8[i];
        if (c === 0) break;
        if (c >= 32 && c < 127) s += String.fromCharCode(c);
    }
    return s.trim();
}

function writeFourCC(u8, off, str) {
    for (let i = 0; i < 4; i++) u8[off + i] = str.charCodeAt(i) & 0x7F;
}

/* ---- Native DecompressionStream('deflate') zlib inflator ---- */

async function inflateZlib(slice) {
    if (typeof DecompressionStream === 'undefined') return null;
    try {
        const ds = new DecompressionStream('deflate');
        const writer = ds.writable.getWriter();
        const writeP = writer.write(slice).then(() => writer.close()).catch(() => {});
        const reader = ds.readable.getReader();
        const chunks = [];
        let total = 0;
        while (true) {
            const { value, done } = await reader.read();
            if (done) break;
            chunks.push(value);
            total += value.byteLength;
            if (total > 8 * 1024 * 1024) break; /* 8 MB safety cap */
        }
        await writeP;
        if (total === 0) return null;
        const out = new Uint8Array(total);
        let pos = 0;
        for (const c of chunks) {
            out.set(c, pos);
            pos += c.byteLength;
        }
        return out;
    } catch {
        return null;
    }
}

async function findAndInflateZlibChunks(u8) {
    const inflated = [];
    for (let i = 0; i < u8.length - 6; i++) {
        const b0 = u8[i];
        const b1 = u8[i + 1];
        if (b0 === 0x78 && (b1 === 0x9C || b1 === 0xDA || b1 === 0x01)) {
            const res = await inflateZlib(u8.subarray(i));
            if (res && res.length >= 16) {
                inflated.push({ offset: i, data: res });
                i += Math.min(32, u8.length - i - 1);
                if (inflated.length >= 6) break;
            }
        }
    }
    return inflated;
}

/* ---- Serum Parameter Mapping Helpers ---- */

/* Known Serum 1 VST parameter indices (0..1 normalized) */
const SERUM_IDX = {
    A_VOL: 1, A_PAN: 2, A_OCT: 3, A_SEMI: 4, A_FINE: 5,
    A_UNISON: 6, A_DETUNE: 7, A_BLEND: 8, A_WTPOS: 9, A_WARP_AMT: 10,
    A_PHASE: 11, A_RAND: 12,
    B_VOL: 14, B_PAN: 15, B_OCT: 16, B_SEMI: 17, B_FINE: 18,
    B_UNISON: 19, B_DETUNE: 20, B_BLEND: 21, B_WTPOS: 22, B_WARP_AMT: 23,
    B_PHASE: 24, B_RAND: 25,
    SUB_VOL: 27, SUB_OCT: 28, SUB_SHAPE: 29, SUB_DIRECT: 30,
    NOISE_VOL: 32, NOISE_PITCH: 33,
    ENV1_ATK: 35, ENV1_HOLD: 36, ENV1_DEC: 37, ENV1_SUS: 38, ENV1_REL: 39,
    ENV2_ATK: 40, ENV2_HOLD: 41, ENV2_DEC: 42, ENV2_SUS: 43, ENV2_REL: 44,
    FLT_CUT: 45, FLT_RES: 46, FLT_DRV: 48, FLT_MIX: 50, FLT_TYPE: 44,
    LFO1_RATE: 61, LFO2_RATE: 62,
    A_ON: 212, B_ON: 213, NOISE_ON: 214, SUB_ON: 215, FLT_ON: 216,
    A_WARP_MODE: 168, B_WARP_MODE: 169,
    FLT_KEYTRK: 217, FLT_OSC_A: 218, FLT_OSC_B: 219, FLT_NOISE: 220, FLT_SUB: 221,
    FX_DLY_ON: 124, FX_DLY_MIX: 125, FX_DLY_TIME: 126,
    FX_REV_ON: 135, FX_REV_MIX: 136,
};

function mapSerumWarp(idx) {
    /* Serum warp menu -> BOB OS 0..17 */
    const map = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17];
    return map[roundClamp(idx, 0, map.length - 1)] ?? 0;
}

function mapSerumFilter(raw) {
    /* Map Serum filter index / string name to BOB OS 0..13 */
    if (typeof raw === 'string') {
        const s = raw.toLowerCase();
        if (s.includes('mg') && s.includes('24')) return 5;
        if (s.includes('mg') && s.includes('12')) return 4;
        if (s.includes('dirty') || s.includes('german')) return 6;
        if (s.includes('acid') || s.includes('303')) return 7;
        if (s.includes('comb')) return 11;
        if (s.includes('formant') || s.includes('vowel')) return s.includes('2') || s.includes('ii') ? 13 : 12;
        if (s.includes('notch')) return 8;
        if (s.includes('peak')) return 9;
        if (s.includes('bp') || s.includes('band')) return 2;
        if (s.includes('hp') || s.includes('high')) return 3;
        if (s.includes('lh') || s.includes('dual')) return 10;
        if (s.includes('24')) return 1;
        return 0;
    }
    const n = roundClamp(raw, 0, 95);
    if (n <= 1) return 4;  /* MG Low 12 */
    if (n <= 3) return 5;  /* MG Low 24 */
    if (n <= 6) return 0;  /* Low 12 */
    if (n <= 9) return 1;  /* Low 24 */
    if (n <= 14) return 2; /* Band */
    if (n <= 20) return 3; /* High */
    if (n <= 25) return 8; /* Notch */
    if (n <= 30) return 9; /* Peak */
    if (n <= 40) return 10; /* Dual */
    if (n <= 52) return 11; /* Comb */
    if (n <= 62) return 12; /* Formant I */
    if (n <= 72) return 13; /* Formant II */
    return 7; /* Acid Ladder */
}

/* ---- Embedded 2048-sample Wavetable Scanner & Spectral Bank Classifier ---- */

function extractWavetableFrame(u8) {
    const frameBytes = 2048 * 4;
    if (u8.byteLength < frameBytes) return null;
    const dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);

    /* Scan aligned 4-byte offsets for a plausible normalized float32 single-cycle waveform */
    const step = 256;
    for (let off = 0; off + frameBytes <= u8.byteLength; off += step) {
        let valid = true;
        let sumSq = 0;
        let maxAbs = 0;
        let zc = 0;
        let prev = 0;

        /* Quick probe 64 samples first */
        for (let k = 0; k < 64; k++) {
            const v = dv.getFloat32(off + k * 32 * 4, true);
            if (!Number.isFinite(v) || Math.abs(v) > 1.5) {
                valid = false;
                break;
            }
            const av = Math.abs(v);
            if (av > maxAbs) maxAbs = av;
            sumSq += v * v;
            if (k > 0 && ((prev < 0 && v >= 0) || (prev >= 0 && v < 0))) zc++;
            prev = v;
        }
        if (!valid || maxAbs < 0.15 || maxAbs > 1.25) continue;
        const rms = Math.sqrt(sumSq / 64);
        if (rms < 0.08 || rms > 0.98 || zc < 1 || zc > 48) continue;

        /* Downsample 2048 -> 128 preview samples */
        const preview = new Float32Array(128);
        for (let i = 0; i < 128; i++) {
            const v = dv.getFloat32(off + i * 16 * 4, true);
            if (!Number.isFinite(v) || Math.abs(v) > 1.5) {
                valid = false;
                break;
            }
            preview[i] = clamp(v, -1, 1);
        }
        if (valid) return preview;
    }
    return null;
}

function classifyWavetableBank(preview128) {
    if (!preview128 || preview128.length < 32) return null;
    const N = preview128.length;
    /* Compute harmonic magnitudes h1..h16 via DFT */
    const mags = new Float32Array(17);
    let totalMag = 0;
    let weightedHarm = 0;
    let oddEnergy = 0;
    let evenEnergy = 0;

    for (let h = 1; h <= 16; h++) {
        let re = 0, im = 0;
        const w = (2 * Math.PI * h) / N;
        for (let n = 0; n < N; n++) {
            const s = preview128[n];
            re += s * Math.cos(w * n);
            im -= s * Math.sin(w * n);
        }
        const m = Math.hypot(re, im) / N;
        mags[h] = m;
        totalMag += m;
        weightedHarm += m * h;
        if (h % 2 === 1) oddEnergy += m;
        else evenEnergy += m;
    }
    if (totalMag < 1e-4) return 0;

    const centroid = weightedHarm / totalMag;
    const oddRatio = oddEnergy / (oddEnergy + evenEnergy + 1e-6);

    /* Count sharp step discontinuities (for CELL CA) */
    let steps = 0;
    for (let i = 1; i < N; i++) {
        if (Math.abs(preview128[i] - preview128[i - 1]) > 0.65) steps++;
    }

    if (steps >= 6) return 5;                   /* CELL CA */
    if (centroid < 1.8) return 0;               /* WT MORPH (smooth sine/tri) */
    if (centroid > 6.5) return 4;               /* OXIDE MTL (bright metallic) */
    if (centroid > 4.6 && oddRatio > 0.62) return 7; /* COMB RESO */
    if (centroid > 3.8 && evenEnergy > oddEnergy) return 1; /* WT SYNC */
    if (oddRatio > 0.72) return 6;              /* SPEC ADD */
    if (centroid > 3.2) return 3;               /* NEURO GRWL */
    if (centroid > 2.4) return 2;               /* REESE 666 */
    return 8;                                   /* RAVE STACK */
}

/* ---- Structured Key/Value Extractor (Serum 2 JSON or text/XML blobs) ---- */

function applyJsonParams(obj, patch, fx, summary) {
    const seen = new Set();
    const walk = (node, prefix = '') => {
        if (!node || typeof node !== 'object') return;
        for (const [k, v] of Object.entries(node)) {
            const key = (prefix ? `${prefix}.${k}` : k).toLowerCase();
            if (typeof v === 'number' || typeof v === 'boolean' || typeof v === 'string') {
                if (seen.has(key)) continue;
                seen.add(key);
                const num = typeof v === 'boolean' ? (v ? 1 : 0) : Number(v);
                const pct = Number.isFinite(num) ? (num <= 1 && num >= 0 ? num * 100 : num) : 0;

                if (key.includes('osc') && (key.includes('a.') || key.includes('osca') || key.includes('osc1'))) {
                    if (key.includes('level') || key.includes('vol')) { patch.osc[0].level = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('wtpos') || key.includes('pos')) { patch.osc[0].pos = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('warp') && key.includes('mode')) { patch.osc[0].warp_mode = mapSerumWarp(num); summary.mapped++; }
                    else if (key.includes('warp')) { patch.osc[0].warp_amt = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('unison') || key.includes('voice')) { patch.osc[0].voices = roundClamp(num <= 1 ? 1 + num * 7 : num, 1, 8); summary.mapped++; }
                    else if (key.includes('detune')) { patch.osc[0].detune = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('blend')) { patch.osc[0].blend = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('oct')) { patch.osc[0].oct = roundClamp(num, -4, 4); summary.mapped++; }
                    else if (key.includes('semi')) { patch.osc[0].semi = roundClamp(num, -12, 12); summary.mapped++; }
                    else if (key.includes('fine')) { patch.osc[0].fine = roundClamp(num, -100, 100); summary.mapped++; }
                    else if (key.includes('pan')) { patch.osc[0].pan = roundClamp(num >= -1 && num <= 1 ? num * 50 : num, -50, 50); summary.mapped++; }
                    else if (key.includes('rand')) { patch.osc[0].rand_ph = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('phase')) { patch.osc[0].phase = roundClamp(pct, 0, 100); summary.mapped++; }
                } else if (key.includes('osc') && (key.includes('b.') || key.includes('oscb') || key.includes('osc2'))) {
                    if (key.includes('level') || key.includes('vol')) { patch.osc[1].level = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('wtpos') || key.includes('pos')) { patch.osc[1].pos = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('warp') && key.includes('mode')) { patch.osc[1].warp_mode = mapSerumWarp(num); summary.mapped++; }
                    else if (key.includes('warp')) { patch.osc[1].warp_amt = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('unison') || key.includes('voice')) { patch.osc[1].voices = roundClamp(num <= 1 ? 1 + num * 7 : num, 1, 8); summary.mapped++; }
                    else if (key.includes('detune')) { patch.osc[1].detune = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('oct')) { patch.osc[1].oct = roundClamp(num, -4, 4); summary.mapped++; }
                    else if (key.includes('semi')) { patch.osc[1].semi = roundClamp(num, -12, 12); summary.mapped++; }
                } else if (key.includes('sub')) {
                    if (key.includes('level') || key.includes('vol')) { patch.sub_lvl = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('oct')) { patch.sub_oct = roundClamp(num, -4, 4); summary.mapped++; }
                    else if (key.includes('shape')) { patch.sub_shape = roundClamp(num, 0, 5); summary.mapped++; }
                    else if (key.includes('direct')) { patch.sub_bus = num ? 2 : 0; summary.mapped++; }
                } else if (key.includes('noise')) {
                    if (key.includes('level') || key.includes('vol')) { patch.noise_lvl = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('pitch')) { patch.noise_pitch = roundClamp(pct, 0, 100); summary.mapped++; }
                } else if (key.includes('filter') || key.includes('flt')) {
                    if (key.includes('cut') || key.includes('freq')) { patch.flt_cut = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('res')) { patch.flt_res = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('drv') || key.includes('drive')) { patch.flt_drv = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('mix')) { patch.flt_mix = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('type')) { patch.flt_type = mapSerumFilter(v); summary.mapped++; }
                    else if (key.includes('key')) { patch.flt_keytrk = num ? 1 : 0; summary.mapped++; }
                } else if (key.includes('env1')) {
                    if (key.includes('atk') || key.includes('attack')) { patch.env[0].atk = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('hold')) { patch.env[0].hold = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('dec') || key.includes('decay')) { patch.env[0].dec = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('sus') || key.includes('sustain')) { patch.env[0].sus = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('rel') || key.includes('release')) { patch.env[0].rel = roundClamp(pct, 0, 100); summary.mapped++; }
                } else if (key.includes('env2')) {
                    if (key.includes('atk') || key.includes('attack')) { patch.env[1].atk = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('hold')) { patch.env[1].hold = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('dec') || key.includes('decay')) { patch.env[1].dec = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('sus') || key.includes('sustain')) { patch.env[1].sus = roundClamp(pct, 0, 100); summary.mapped++; }
                    else if (key.includes('rel') || key.includes('release')) { patch.env[1].rel = roundClamp(pct, 0, 100); summary.mapped++; }
                } else if (key.includes('lfo1') && key.includes('rate')) {
                    patch.lfo[0].rate = roundClamp(pct, 0, 100); summary.mapped++;
                } else if (key.includes('lfo2') && key.includes('rate')) {
                    patch.lfo[1].rate = roundClamp(pct, 0, 100); summary.mapped++;
                } else if (key.includes('delay') && key.includes('mix')) {
                    fx.echo = roundClamp(pct, 0, 100); summary.mapped++;
                } else if (key.includes('reverb') && key.includes('mix')) {
                    fx.verb = roundClamp(pct, 0, 100); summary.mapped++;
                }
            } else if (typeof v === 'object') {
                walk(v, key);
            }
        }
    };
    walk(obj);
}

/* ---- Float32 Normalized Parameter Array Mapper (FxCk or decoded FPCh float block) ---- */

function applyFloatParams(params, patch, fx, summary) {
    const get = (idx) => (idx < params.length && Number.isFinite(params[idx]) ? clamp(params[idx], 0, 1) : null);
    let count = 0;

    const aOn = get(SERUM_IDX.A_ON);
    const aVol = get(SERUM_IDX.A_VOL);
    if (aVol !== null) {
        patch.osc[0].level = (aOn !== null && aOn < 0.5) ? 0 : roundClamp(aVol * 100, 0, 100);
        count++;
    }
    const aPan = get(SERUM_IDX.A_PAN);
    if (aPan !== null) { patch.osc[0].pan = roundClamp((aPan - 0.5) * 100, -50, 50); count++; }
    const aOct = get(SERUM_IDX.A_OCT);
    if (aOct !== null) { patch.osc[0].oct = roundClamp((aOct - 0.5) * 8, -4, 4); count++; }
    const aSemi = get(SERUM_IDX.A_SEMI);
    if (aSemi !== null) { patch.osc[0].semi = roundClamp((aSemi - 0.5) * 24, -12, 12); count++; }
    const aFine = get(SERUM_IDX.A_FINE);
    if (aFine !== null) { patch.osc[0].fine = roundClamp((aFine - 0.5) * 200, -100, 100); count++; }
    const aUni = get(SERUM_IDX.A_UNISON);
    if (aUni !== null) { patch.osc[0].voices = roundClamp(1 + aUni * 7, 1, 8); count++; }
    const aDet = get(SERUM_IDX.A_DETUNE);
    if (aDet !== null) { patch.osc[0].detune = roundClamp(aDet * 100, 0, 100); count++; }
    const aBld = get(SERUM_IDX.A_BLEND);
    if (aBld !== null) { patch.osc[0].blend = roundClamp(aBld * 100, 0, 100); count++; }
    const aPos = get(SERUM_IDX.A_WTPOS);
    if (aPos !== null) { patch.osc[0].pos = roundClamp(aPos * 100, 0, 100); count++; }
    const aWmt = get(SERUM_IDX.A_WARP_AMT);
    if (aWmt !== null) { patch.osc[0].warp_amt = roundClamp(aWmt * 100, 0, 100); count++; }
    const aWmd = get(SERUM_IDX.A_WARP_MODE);
    if (aWmd !== null) { patch.osc[0].warp_mode = mapSerumWarp(aWmd * 17); count++; }
    const aPh = get(SERUM_IDX.A_PHASE);
    if (aPh !== null) { patch.osc[0].phase = roundClamp(aPh * 100, 0, 100); count++; }
    const aRnd = get(SERUM_IDX.A_RAND);
    if (aRnd !== null) { patch.osc[0].rand_ph = roundClamp(aRnd * 100, 0, 100); count++; }

    const bOn = get(SERUM_IDX.B_ON);
    const bVol = get(SERUM_IDX.B_VOL);
    if (bVol !== null) {
        patch.osc[1].level = (bOn !== null && bOn < 0.5) ? 0 : roundClamp(bVol * 100, 0, 100);
        count++;
    }
    const bPan = get(SERUM_IDX.B_PAN);
    if (bPan !== null) { patch.osc[1].pan = roundClamp((bPan - 0.5) * 100, -50, 50); count++; }
    const bOct = get(SERUM_IDX.B_OCT);
    if (bOct !== null) { patch.osc[1].oct = roundClamp((bOct - 0.5) * 8, -4, 4); count++; }
    const bSemi = get(SERUM_IDX.B_SEMI);
    if (bSemi !== null) { patch.osc[1].semi = roundClamp((bSemi - 0.5) * 24, -12, 12); count++; }
    const bFine = get(SERUM_IDX.B_FINE);
    if (bFine !== null) { patch.osc[1].fine = roundClamp((bFine - 0.5) * 200, -100, 100); count++; }
    const bUni = get(SERUM_IDX.B_UNISON);
    if (bUni !== null) { patch.osc[1].voices = roundClamp(1 + bUni * 7, 1, 8); count++; }
    const bDet = get(SERUM_IDX.B_DETUNE);
    if (bDet !== null) { patch.osc[1].detune = roundClamp(bDet * 100, 0, 100); count++; }
    const bBld = get(SERUM_IDX.B_BLEND);
    if (bBld !== null) { patch.osc[1].blend = roundClamp(bBld * 100, 0, 100); count++; }
    const bPos = get(SERUM_IDX.B_WTPOS);
    if (bPos !== null) { patch.osc[1].pos = roundClamp(bPos * 100, 0, 100); count++; }
    const bWmt = get(SERUM_IDX.B_WARP_AMT);
    if (bWmt !== null) { patch.osc[1].warp_amt = roundClamp(bWmt * 100, 0, 100); count++; }
    const bWmd = get(SERUM_IDX.B_WARP_MODE);
    if (bWmd !== null) { patch.osc[1].warp_mode = mapSerumWarp(bWmd * 17); count++; }

    const subOn = get(SERUM_IDX.SUB_ON);
    const subVol = get(SERUM_IDX.SUB_VOL);
    if (subVol !== null) {
        patch.sub_lvl = (subOn !== null && subOn < 0.5) ? 0 : roundClamp(subVol * 100, 0, 100);
        count++;
    }
    const subOct = get(SERUM_IDX.SUB_OCT);
    if (subOct !== null) { patch.sub_oct = roundClamp((subOct - 0.5) * 8, -4, 4); count++; }
    const subSh = get(SERUM_IDX.SUB_SHAPE);
    if (subSh !== null) { patch.sub_shape = roundClamp(subSh * 5, 0, 5); count++; }
    const subDir = get(SERUM_IDX.SUB_DIRECT);
    if (subDir !== null) { patch.sub_bus = subDir >= 0.5 ? 2 : 0; count++; }

    const nzOn = get(SERUM_IDX.NOISE_ON);
    const nzVol = get(SERUM_IDX.NOISE_VOL);
    if (nzVol !== null) {
        patch.noise_lvl = (nzOn !== null && nzOn < 0.5) ? 0 : roundClamp(nzVol * 100, 0, 100);
        count++;
    }
    const nzPitch = get(SERUM_IDX.NOISE_PITCH);
    if (nzPitch !== null) { patch.noise_pitch = roundClamp(nzPitch * 100, 0, 100); count++; }

    const e1a = get(SERUM_IDX.ENV1_ATK); if (e1a !== null) { patch.env[0].atk = roundClamp(e1a * 100, 0, 100); count++; }
    const e1h = get(SERUM_IDX.ENV1_HOLD); if (e1h !== null) { patch.env[0].hold = roundClamp(e1h * 100, 0, 100); count++; }
    const e1d = get(SERUM_IDX.ENV1_DEC); if (e1d !== null) { patch.env[0].dec = roundClamp(e1d * 100, 0, 100); count++; }
    const e1s = get(SERUM_IDX.ENV1_SUS); if (e1s !== null) { patch.env[0].sus = roundClamp(e1s * 100, 0, 100); count++; }
    const e1r = get(SERUM_IDX.ENV1_REL); if (e1r !== null) { patch.env[0].rel = roundClamp(e1r * 100, 0, 100); count++; }

    const e2a = get(SERUM_IDX.ENV2_ATK); if (e2a !== null) { patch.env[1].atk = roundClamp(e2a * 100, 0, 100); count++; }
    const e2h = get(SERUM_IDX.ENV2_HOLD); if (e2h !== null) { patch.env[1].hold = roundClamp(e2h * 100, 0, 100); count++; }
    const e2d = get(SERUM_IDX.ENV2_DEC); if (e2d !== null) { patch.env[1].dec = roundClamp(e2d * 100, 0, 100); count++; }
    const e2s = get(SERUM_IDX.ENV2_SUS); if (e2s !== null) { patch.env[1].sus = roundClamp(e2s * 100, 0, 100); count++; }
    const e2r = get(SERUM_IDX.ENV2_REL); if (e2r !== null) { patch.env[1].rel = roundClamp(e2r * 100, 0, 100); count++; }

    const fltOn = get(SERUM_IDX.FLT_ON);
    const fltCut = get(SERUM_IDX.FLT_CUT);
    if (fltCut !== null) { patch.flt_cut = roundClamp(fltCut * 100, 0, 100); count++; }
    const fltRes = get(SERUM_IDX.FLT_RES);
    if (fltRes !== null) { patch.flt_res = roundClamp(fltRes * 100, 0, 100); count++; }
    const fltDrv = get(SERUM_IDX.FLT_DRV);
    if (fltDrv !== null) { patch.flt_drv = roundClamp(fltDrv * 100, 0, 100); count++; }
    const fltMix = get(SERUM_IDX.FLT_MIX);
    if (fltMix !== null) {
        patch.flt_mix = (fltOn !== null && fltOn < 0.5) ? 0 : roundClamp(fltMix * 100, 0, 100);
        count++;
    }
    const fltKt = get(SERUM_IDX.FLT_KEYTRK);
    if (fltKt !== null) { patch.flt_keytrk = fltKt >= 0.5 ? 1 : 0; count++; }

    let route = patch.flt_route;
    const rA = get(SERUM_IDX.FLT_OSC_A);
    const rB = get(SERUM_IDX.FLT_OSC_B);
    const rN = get(SERUM_IDX.FLT_NOISE);
    if (rA !== null || rB !== null || rN !== null) {
        route = ((rA ?? 1) >= 0.5 ? 1 : 0) | ((rB ?? 1) >= 0.5 ? 2 : 0) | ((rN ?? 1) >= 0.5 ? 4 : 0);
        patch.flt_route = route;
        count++;
    }

    const l1r = get(SERUM_IDX.LFO1_RATE); if (l1r !== null) { patch.lfo[0].rate = roundClamp(l1r * 100, 0, 100); count++; }
    const l2r = get(SERUM_IDX.LFO2_RATE); if (l2r !== null) { patch.lfo[1].rate = roundClamp(l2r * 100, 0, 100); count++; }

    const dlyOn = get(SERUM_IDX.FX_DLY_ON);
    const dlyMix = get(SERUM_IDX.FX_DLY_MIX);
    if (dlyMix !== null) {
        fx.echo = (dlyOn !== null && dlyOn < 0.5) ? 0 : roundClamp(dlyMix * 100, 0, 100);
        count++;
    }
    const dlyTime = get(SERUM_IDX.FX_DLY_TIME);
    if (dlyTime !== null) { fx.time = roundClamp(dlyTime * 7, 0, 7); count++; }

    const revOn = get(SERUM_IDX.FX_REV_ON);
    const revMix = get(SERUM_IDX.FX_REV_MIX);
    if (revMix !== null) {
        fx.verb = (revOn !== null && revOn < 0.5) ? 0 : roundClamp(revMix * 100, 0, 100);
        count++;
    }

    summary.mapped += count;
    summary.total = Math.max(summary.total, params.length);
}

/* ---- Main Entry Point: parseSerumFxp ---- */

export async function parseSerumFxp(arrayBuffer, filename = 'preset.fxp') {
    const u8 = arrayBuffer instanceof Uint8Array
        ? arrayBuffer
        : new Uint8Array(arrayBuffer);
    const dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);

    const patch = createInitBushPatch();
    const fx = { echo: 16, time: 3, verb: 24, lofi: 0 };
    const summary = {
        mapped: 0,
        total: 0,
        approximations: [],
        dropped: [],
    };

    const baseName = filename.replace(/\.[^.]+$/, '').slice(0, 28) || 'IMPORTED';
    let presetName = baseName;
    let wavetablePreview = null;

    /* Check for Serum 2 "XferJson" / JSON .SerumPreset */
    const headStr = readCString(u8, 0, 32);
    if (headStr.startsWith('XferJson') || headStr.trimStart().startsWith('{')) {
        const jsonStart = u8.indexOf(0x7B); /* '{' */
        if (jsonStart >= 0) {
            try {
                const text = new TextDecoder('utf-8', { fatal: false }).decode(u8.subarray(jsonStart));
                const parsed = JSON.parse(text);
                if (typeof parsed.name === 'string' && parsed.name.trim()) presetName = parsed.name.trim().slice(0, 28);
                applyJsonParams(parsed, patch, fx, summary);
                summary.approximations.push('Serum 2 JSON mapped to BUSH 2-OSC + Sub + Filter + FX');
                summary.total = Math.max(summary.total, summary.mapped);
                const clean = bushSanitize(patch);
                return { patch: clean, bytes: encodeBushPatch(clean), fx, presetName, wavetablePreview, summary };
            } catch {
                summary.approximations.push('Serum 2 header detected; falling back to binary scan');
            }
        }
    }

    /* Validate VST2 FXP "CcnK" header */
    if (u8.byteLength < 56 || readFourCC(dv, 0) !== 'CcnK') {
        throw new Error('Not a valid VST2 .fxp or Serum 2 .SerumPreset file (missing CcnK header)');
    }

    const fxMagic = readFourCC(dv, 8);
    if (fxMagic !== 'FPCh' && fxMagic !== 'FxCk') {
        throw new Error(`Unsupported FXP chunk type "${fxMagic}" (expected FPCh or FxCk)`);
    }

    const fxID = readFourCC(dv, 16);
    const numParams = dv.getInt32(24, false);
    const prgName = readCString(u8, 28, 28);
    if (prgName) presetName = prgName;

    if (fxID !== 'XfsX') {
        summary.approximations.push(`Plugin ID "${fxID || '????'}" (not XfsX Serum) — applying generic VST parameter map`);
    }

    if (fxMagic === 'FxCk') {
        const count = Math.min(Math.max(0, numParams), Math.floor((u8.byteLength - 56) / 4));
        const params = new Float32Array(count);
        for (let i = 0; i < count; i++) {
            params[i] = dv.getFloat32(56 + i * 4, false); /* VST2 FxCk floats are big-endian */
        }
        applyFloatParams(params, patch, fx, summary);
    } else {
        /* FPCh opaque chunk */
        const chunkSize = dv.getInt32(56, false);
        const chunkStart = 60;
        const chunkEnd = Math.min(u8.byteLength, chunkStart + Math.max(0, chunkSize));
        const chunk = u8.subarray(chunkStart, chunkEnd);

        /* Inflate any embedded zlib streams */
        const blobs = [{ offset: 0, data: chunk }];
        const inflated = await findAndInflateZlibChunks(chunk);
        for (const item of inflated) blobs.push(item);

        let parsedStructured = false;
        for (const blob of blobs) {
            /* 1. Try JSON payload if present inside chunk */
            const braceIdx = blob.data.indexOf(0x7B);
            if (braceIdx >= 0 && braceIdx < 64) {
                try {
                    const txt = new TextDecoder('utf-8', { fatal: false }).decode(blob.data.subarray(braceIdx));
                    const obj = JSON.parse(txt);
                    applyJsonParams(obj, patch, fx, summary);
                    parsedStructured = true;
                } catch { /* not JSON */ }
            }

            /* 2. Scan for embedded 2048-sample float wavetable frame */
            if (!wavetablePreview) {
                wavetablePreview = extractWavetableFrame(blob.data);
            }
        }

        /* 3. If no JSON was found, extract little-endian float32 parameter array from best blob */
        if (!parsedStructured) {
            const best = blobs.length > 1 ? blobs[1].data : chunk;
            const bdv = new DataView(best.buffer, best.byteOffset, best.byteLength);
            /* Find a contiguous run of normalized [0..1] little-endian floats (Serum chunk stores float params LE) */
            let bestRunStart = -1;
            let bestRunLen = 0;
            const maxScan = Math.min(best.byteLength - 4, 16384);
            for (let off = 0; off <= maxScan; off += 4) {
                let run = 0;
                while (off + run * 4 + 4 <= best.byteLength && run < 300) {
                    const v = bdv.getFloat32(off + run * 4, true);
                    if (!Number.isFinite(v) || v < -0.001 || v > 1.001) break;
                    run++;
                }
                if (run > bestRunLen) {
                    bestRunLen = run;
                    bestRunStart = off;
                }
                if (run > 8) off += run * 4;
            }
            if (bestRunStart >= 0 && bestRunLen >= 16) {
                const params = new Float32Array(bestRunLen);
                for (let i = 0; i < bestRunLen; i++) {
                    params[i] = bdv.getFloat32(bestRunStart + i * 4, true);
                }
                applyFloatParams(params, patch, fx, summary);
            } else {
                summary.approximations.push('Opaque FPCh layout — initialized safe BUSH defaults with wavetable bank match');
            }
        }
    }

    /* Classify embedded wavetable frame -> closest BOB OS bank 0..8 */
    if (wavetablePreview) {
        const bank = classifyWavetableBank(wavetablePreview);
        if (bank !== null) {
            patch.osc[0].bank = bank;
            summary.approximations.push(`Wavetable classified -> BOB OS bank "${BUSH_BANKS[bank]}"`);
        }
    }

    summary.dropped.push('Custom user wavetable samples (mapped to closest ROM bank)', 'Serum FX rack beyond Delay/Reverb');

    const clean = bushSanitize(patch);
    return {
        patch: clean,
        bytes: encodeBushPatch(clean),
        fx,
        presetName,
        wavetablePreview,
        summary,
    };
}

/* ---- BOB OS Native & Compat Exporters ---- */

export function exportBobPatchJson(name, bush, urchin = null, fx = null) {
    const cleanBush = bushSanitize(bush);
    return JSON.stringify({
        format: 'bob-os-patch',
        version: 2,
        name: String(name || 'UNTITLED').slice(0, 32),
        bush: cleanBush,
        bushHex: Array.from(encodeBushPatch(cleanBush), (b) => b.toString(16).padStart(2, '0')).join(''),
        urchin: urchin || null,
        fx: fx || { echo: 16, time: 3, verb: 24, lofi: 0 },
    }, null, 2);
}

export function parseBobPatchJson(text) {
    const obj = typeof text === 'string' ? JSON.parse(text) : text;
    if (!obj || obj.format !== 'bob-os-patch') {
        throw new Error('Invalid .bobpatch file (missing format: "bob-os-patch")');
    }
    let bush;
    if (typeof obj.bushHex === 'string' && obj.bushHex.length >= BUSH_PATCH_SIZE * 2) {
        const bytes = new Uint8Array(BUSH_PATCH_SIZE);
        for (let i = 0; i < BUSH_PATCH_SIZE; i++) {
            bytes[i] = parseInt(obj.bushHex.slice(i * 2, i * 2 + 2), 16) || 0;
        }
        bush = decodeBushPatch(bytes);
    } else {
        bush = bushSanitize(obj.bush);
    }
    return {
        name: String(obj.name || 'UNTITLED').slice(0, 32),
        bush,
        bytes: encodeBushPatch(bush),
        urchin: obj.urchin || null,
        fx: obj.fx || { echo: 16, time: 3, verb: 24, lofi: 0 },
    };
}

export function exportRawBushBytes(bush) {
    return encodeBushPatch(bush);
}

/**
 * Export a Serum-compatible VST2 .fxp (FPCh) embedding a normalized JSON chunk
 * + BOB OS 148-byte patch so it round-trips cleanly back into BOB OS Web Editor.
 */
export function exportSerumFxpCompat(name, bush) {
    const clean = bushSanitize(bush);
    const payloadObj = {
        name: String(name || 'BOB BUSH').slice(0, 28),
        oscA: {
            level: clean.osc[0].level / 100,
            wtPos: clean.osc[0].pos / 100,
            warpMode: clean.osc[0].warp_mode,
            warpAmt: clean.osc[0].warp_amt / 100,
            unison: clean.osc[0].voices,
            detune: clean.osc[0].detune / 100,
            blend: clean.osc[0].blend / 100,
            oct: clean.osc[0].oct,
            semi: clean.osc[0].semi,
            fine: clean.osc[0].fine,
            pan: clean.osc[0].pan / 50,
            phase: clean.osc[0].phase / 100,
            rand: clean.osc[0].rand_ph / 100,
        },
        oscB: {
            level: clean.osc[1].level / 100,
            wtPos: clean.osc[1].pos / 100,
            warpMode: clean.osc[1].warp_mode,
            warpAmt: clean.osc[1].warp_amt / 100,
            unison: clean.osc[1].voices,
            detune: clean.osc[1].detune / 100,
            oct: clean.osc[1].oct,
            semi: clean.osc[1].semi,
        },
        sub: {
            level: clean.sub_lvl / 100,
            oct: clean.sub_oct,
            shape: clean.sub_shape,
            direct: clean.sub_bus === 2 ? 1 : 0,
        },
        noise: {
            level: clean.noise_lvl / 100,
            pitch: clean.noise_pitch / 100,
        },
        filter: {
            type: clean.flt_type,
            cutoff: clean.flt_cut / 100,
            res: clean.flt_res / 100,
            drive: clean.flt_drv / 100,
            mix: clean.flt_mix / 100,
            keytrack: clean.flt_keytrk,
        },
        env1: {
            attack: clean.env[0].atk / 100,
            hold: clean.env[0].hold / 100,
            decay: clean.env[0].dec / 100,
            sustain: clean.env[0].sus / 100,
            release: clean.env[0].rel / 100,
        },
        env2: {
            attack: clean.env[1].atk / 100,
            hold: clean.env[1].hold / 100,
            decay: clean.env[1].dec / 100,
            sustain: clean.env[1].sus / 100,
            release: clean.env[1].rel / 100,
        },
        lfo1: { rate: clean.lfo[0].rate / 100 },
        lfo2: { rate: clean.lfo[1].rate / 100 },
    };
    const chunkBytes = new TextEncoder().encode(JSON.stringify(payloadObj));
    const totalSize = 60 + chunkBytes.length;
    const out = new Uint8Array(totalSize);
    const dv = new DataView(out.buffer);

    writeFourCC(out, 0, 'CcnK');
    dv.setInt32(4, totalSize - 8, false);
    writeFourCC(out, 8, 'FPCh');
    dv.setInt32(12, 1, false);
    writeFourCC(out, 16, 'XfsX');
    dv.setInt32(20, 1, false);
    dv.setInt32(24, 1, false);
    const cleanName = String(name || 'BOB BUSH').slice(0, 27);
    for (let i = 0; i < cleanName.length; i++) out[28 + i] = cleanName.charCodeAt(i) & 0x7F;
    dv.setInt32(56, chunkBytes.length, false);
    out.set(chunkBytes, 60);
    return out;
}
