/**
 * BOB OS — BUSH (148-byte packed BushPatch) & URCHIN (7-byte FM state) codec,
 * enum tables, factory presets, and shared wavetable / LFO / filter evaluators.
 *
 * Byte layout matches core/internal.h:402-485 and core/inst_shrub.c:508-763.
 */

export const BUSH_MAGIC = 0xB6;
export const BUSH_VER = 2;
export const BUSH_PATCH_SIZE = 148;
export const BUSH_MAT_N = 8;
export const URCHIN_SIZE = 7;

/* ---- Enum tables (exact match to core/ui.c & core/inst_shrub.c / core/inst_urchin.c) ---- */

export const BUSH_BANKS = [
    'WT MORPH', 'WT SYNC', 'REESE 666', 'NEURO GRWL', 'OXIDE MTL',
    'CELL CA', 'SPEC ADD', 'COMB RESO', 'RAVE STACK',
];

export const BUSH_WARPS = [
    'OFF', 'SYNC', 'SYNC WIN', 'SYNC 1/2', 'BEND+', 'BEND-', 'BEND+/-', 'PWM',
    'ASYM+', 'ASYM-', 'ASYM+/-', 'FLIP', 'MIRROR', 'QUANTIZE',
    'FM B/A', 'FM SUB', 'FM NOISE', 'AM / RM',
];

export const BUSH_SUB_SHAPES = ['SINE', 'TRIANGLE', 'SQUARE', 'SAW', 'RND RECT', 'PULSE'];
export const BUSH_SUB_BUS = ['FILT', 'FX', 'DRY'];
export const BUSH_NOISE_COLS = ['WHITE', 'PINK', 'BROWN', 'BLUE', 'CRUSH', 'RADIO', 'SID'];

export const BUSH_FILTERS = [
    'POLY LP 12', 'POLY LP 24', 'POLY BP 12', 'POLY HP 12',
    'MG LOW 12',  'MG LOW 24',  'MG DIRTY',   'ACID LADDER',
    'NOTCH 12',   'PEAK 12',    'L+H DUAL',   'COMB -/+',
    'FORMANT I',  'FORMANT II',
];

export const BUSH_LFO_MODES = ['FREE', 'RETRIG', 'ENVELOPE'];
export const BUSH_LFO_RAND = ['OFF', 'S&H', 'SMOOTH'];

export const BUSH_SYNC_NAMES = [
    '8 BAR', '4 BAR', '2 BAR', '1 BAR', '1/2D', '1/2', '1/4D', '1/4', '1/8D',
    '1/4T',  '1/8',   '1/16D', '1/8T',  '1/16', '1/32D', '1/16T', '1/32', '1/64', '1/64T',
];

export const BUSH_SYNC_BEATS = [
    32.0, 16.0, 8.0, 4.0, 3.0, 2.0, 1.5, 1.0, 0.75,
    2.0 / 3.0, 0.5, 0.375, 1.0 / 3.0, 0.25, 3.0 / 16.0,
    1.0 / 6.0, 0.125, 0.0625, 1.0 / 24.0,
];

export const BM_SRCS = [
    '-', 'LFO 1', 'LFO 2', 'ENV 1', 'ENV 2',
    'CHAOS 1X', 'CHAOS 1Y', 'CHAOS 2X', 'CHAOS 2Y',
    'NOTE', 'VEL', 'RAND', 'MOD WHL',
];

export const BM_DSTS = [
    '-', 'A POS', 'A WARP', 'A LEVEL', 'A PITCH', 'A PAN',
    'B POS', 'B WARP', 'B LEVEL', 'B PITCH', 'B PAN',
    'SUB LVL', 'NOISE', 'CUTOFF', 'RES', 'DRIVE', 'FLT MIX',
    'LFO1 RT', 'LFO2 RT',
];

export const FX_TIMES = ['1/32', '1/16', '1/8T', '1/8', '3/16', '1/4', '3/8', '1/2'];
export const FX_TIME_BEATS = [0.125, 0.25, 1.0 / 3.0, 0.5, 0.75, 1.0, 1.5, 2.0];

export const URCHIN_PRESETS = [
    { name: 'FM TONE',   algo: 1, fm: [50, 40, 50, 50, 20], knobs: [50, 50, 50, 20] },
    { name: 'FM BASS',   algo: 2, fm: [25, 72, 48, 50, 25], knobs: [24, 52, 50, 30] },
    { name: 'DUB CHORD', algo: 5, fm: [65, 25, 50, 56, 20], knobs: [26, 44, 50, 20] },
    { name: 'ACID FM',   algo: 2, fm: [75, 58, 25, 50, 48], knobs: [22, 62, 50, 32] },
    { name: 'FM BRASS',  algo: 3, fm: [72, 15, 55, 58, 18], knobs: [24, 48, 50, 22] },
    { name: 'FM BELL',   algo: 4, fm: [60, 20, 42, 54, 15], knobs: [32, 40, 50, 16] },
    { name: 'FM CHAOS',  algo: 6, fm: [70, 35, 62, 65, 35], knobs: [28, 56, 50, 26] },
    { name: 'FM COMB',   algo: 7, fm: [62, 85, 45, 50, 30], knobs: [25, 42, 28, 30] },
    { name: 'FM SWARM',  algo: 8, fm: [64, 10, 55, 68, 20], knobs: [30, 48, 50, 24] },
];

/* ---- Internal factory tables (exact match to core/inst_shrub.c & core/h1.c) ---- */

const BUSH_KNOB_DEFAULTS = [
    [28, 35, 68, 42], /* 0 WT MORPH */
    [28, 35, 68, 42], /* 1 WT SYNC */
    [28, 35, 68, 42], /* 2 REESE 666 */
    [38, 48, 42, 48], /* 3 NEURO GRWL */
    [45, 42, 50, 32], /* 4 OXIDE MTL */
    [28, 35, 68, 42], /* 5 CELL CA */
    [32, 30, 74, 38], /* 6 SPEC ADD */
    [35, 55, 65, 35], /* 7 COMB RESO */
    [42, 62, 72, 40], /* 8 RAVE STACK */
];

const ALGO_DEF_WARP   = [6, 2, 8, 15, 14, 12, 7, 9, 2];
const ALGO_DEF_FLT    = [1, 5, 7, 13, 10, 2, 0, 11, 5];
const ALGO_DEF_VOICES = [2, 2, 3, 1, 1, 1, 2, 1, 4];
const ALGO_DEF_DET    = [14, 10, 28, 0, 0, 0, 14, 0, 36];
const ALGO_DEF_RES    = [28, 35, 45, 50, 24, 48, 22, 55, 24];
const ALGO_DEF_DRV    = [8, 10, 20, 24, 22, 8, 0, 10, 12];

/* ---- Helpers ---- */

const iclamp = (v, lo, hi) => {
    const n = Math.round(Number.isFinite(v) ? v : 0);
    return n < lo ? lo : n > hi ? hi : n;
};
const clampf = (v, lo, hi) => (v < lo ? lo : v > hi ? hi : v);
const sat = (v) => (v < 0 ? 0 : v > 1 ? 1 : v);
const fract = (x) => x - Math.floor(x);
const lerp = (a, b, t) => a + (b - a) * t;
const sinTurns = (t) => Math.sin(t * Math.PI * 2);

const u8ToI8 = (b) => ((b & 0xFF) << 24) >> 24;
const i8ToU8 = (v) => v & 0xFF;

function defaultOsc(isB = false) {
    return {
        bank: 0,
        pos: isB ? 25 : 0,
        warp_mode: isB ? 6 : 0,
        warp_amt: 0,
        level: isB ? 0 : 80,
        voices: 1,
        detune: isB ? 18 : 0,
        blend: isB ? 65 : 50,
        width: isB ? 60 : 0,
        oct: 0,
        semi: 0,
        fine: isB ? 5 : 0,
        range: 2,
        pan: 0,
        phase: 0,
        rand_ph: isB ? 20 : 0,
    };
}

function defaultEnv(isEnv2 = false) {
    return isEnv2
        ? { atk: 2, dec: 42, sus: 0, rel: 22, hold: 0, a_crv: 0, d_crv: -55, r_crv: -50 }
        : { atk: 2, dec: 48, sus: 72, rel: 28, hold: 0, a_crv: 0, d_crv: -50, r_crv: -50 };
}

function defaultLfo(idx = 0) {
    return {
        rate: idx === 0 ? 40 : 52,
        skew: idx === 0 ? 50 : 0,
        bpm_sync: idx === 0 ? 0 : 1,
        mode: 1,
        phase: 0,
        bipolar: idx === 0 ? 1 : 0,
        start: 0,
        peak: 100,
        end_lv: 0,
        random: 0,
        pt_x: 0,
        pt_y: 50,
        smooth: idx === 0 ? 35 : 0,
        depth: 100,
    };
}

function defaultModSlot() {
    return { src: 0, dst: 0, amt: 0, curve: 0, flags_aux: 0, aux_curve: 0 };
}

/* ---- Factory & Init Patch Builders ---- */

export function createFactoryBushPatch(bankIdx = 0) {
    const a = iclamp(bankIdx, 0, BUSH_BANKS.length - 1);
    const kd = BUSH_KNOB_DEFAULTS[a];
    const oscA = {
        bank: a,
        pos: kd[0],
        warp_mode: ALGO_DEF_WARP[a],
        warp_amt: kd[1],
        level: 80,
        voices: ALGO_DEF_VOICES[a],
        detune: ALGO_DEF_DET[a],
        blend: 65,
        width: 75,
        oct: 0,
        semi: 0,
        fine: 0,
        range: 2,
        pan: 0,
        phase: 0,
        rand_ph: (a === 8 || a === 2) ? 65 : 15,
    };
    const oscB = defaultOsc(true);

    const mat = Array.from({ length: BUSH_MAT_N }, defaultModSlot);
    mat[0] = { src: 1, dst: 1, amt: 0, curve: 0, flags_aux: 1, aux_curve: 0 }; /* LFO1 -> A POS (bipolar) */
    mat[1] = { src: 4, dst: 13, amt: 0, curve: 0, flags_aux: 0, aux_curve: 0 }; /* ENV2 -> CUTOFF */
    mat[2] = { src: 5, dst: 2, amt: 0, curve: 0, flags_aux: 1, aux_curve: 0 }; /* CH1X -> A WARP (bipolar) */
    mat[3] = { src: 2, dst: 8, amt: 0, curve: 0, flags_aux: 0, aux_curve: 0 }; /* LFO2 -> B LEVEL */

    return bushSanitize({
        magic: BUSH_MAGIC,
        ver: BUSH_VER,
        osc: [oscA, oscB],
        sub_shape: a === 2 ? 3 : 0,
        sub_oct: -1,
        sub_bus: (a === 3 || a === 4 || a === 5 || a === 7) ? 2 : 0,
        sub_lvl: kd[3],
        noise_col: a === 5 ? 4 : 0,
        noise_pitch: 50,
        noise_lvl: 0,
        flt_type: ALGO_DEF_FLT[a],
        flt_cut: kd[2],
        flt_res: ALGO_DEF_RES[a],
        flt_drv: ALGO_DEF_DRV[a],
        flt_mix: 100,
        flt_morph: 50,
        flt_keytrk: 1,
        flt_env2: 0,
        flt_stereo: 20,
        flt_route: 0x07,
        flt_mix_mode: 0,
        env: [defaultEnv(false), defaultEnv(true)],
        lfo: [defaultLfo(0), defaultLfo(1)],
        chaos_rate: [35, 30],
        chaos_bpm: [0, 0],
        mat,
    });
}

export function createInitBushPatch() {
    const p = createFactoryBushPatch(0);
    p.osc[0] = {
        ...p.osc[0],
        bank: 0, pos: 0, warp_mode: 0, warp_amt: 0,
        level: 80, voices: 1, detune: 0, blend: 50, width: 0, rand_ph: 0,
    };
    p.osc[1] = {
        ...p.osc[1],
        bank: 0, pos: 0, warp_mode: 0, warp_amt: 0,
        level: 0, voices: 1, detune: 0, blend: 50, width: 0, rand_ph: 0,
    };
    p.sub_lvl = 0;
    p.sub_bus = 2;
    p.noise_lvl = 0;
    p.flt_type = 5;
    p.flt_cut = 100;
    p.flt_res = 0;
    p.flt_drv = 0;
    p.flt_mix = 100;
    p.flt_env2 = 0;
    p.env[0].atk = 4;
    p.env[0].dec = 50;
    p.env[0].sus = 100;
    p.env[0].rel = 22;
    p.mat = Array.from({ length: BUSH_MAT_N }, defaultModSlot);
    return bushSanitize(p);
}

/* ---- Sanitizer (exact match to bush_sanitize in core/inst_shrub.c:660-741) ---- */

export function bushSanitize(state) {
    const src = state || {};
    const osc = [0, 1].map((i) => {
        const o = (src.osc && src.osc[i]) || defaultOsc(i === 1);
        return {
            bank: iclamp(o.bank, 0, 8),
            pos: iclamp(o.pos, 0, 100),
            warp_mode: iclamp(o.warp_mode, 0, 17),
            warp_amt: iclamp(o.warp_amt, 0, 100),
            level: iclamp(o.level, 0, 100),
            voices: iclamp(o.voices, 1, 8),
            detune: iclamp(o.detune, 0, 100),
            blend: iclamp(o.blend, 0, 100),
            width: iclamp(o.width, -100, 100),
            oct: iclamp(o.oct, -4, 4),
            semi: iclamp(o.semi, -12, 12),
            fine: iclamp(o.fine, -100, 100),
            range: iclamp(o.range, 0, 48),
            pan: iclamp(o.pan, -50, 50),
            phase: iclamp(o.phase, 0, 101),
            rand_ph: iclamp(o.rand_ph, 0, 100),
        };
    });

    const env = [0, 1].map((i) => {
        const e = (src.env && src.env[i]) || defaultEnv(i === 1);
        return {
            atk: iclamp(e.atk, 0, 100),
            dec: iclamp(e.dec, 0, 100),
            sus: iclamp(e.sus, 0, 100),
            rel: iclamp(e.rel, 0, 100),
            hold: iclamp(e.hold, 0, 100),
            a_crv: iclamp(e.a_crv, -100, 100),
            d_crv: iclamp(e.d_crv, -100, 100),
            r_crv: iclamp(e.r_crv, -100, 100),
        };
    });

    const lfo = [0, 1].map((i) => {
        const l = (src.lfo && src.lfo[i]) || defaultLfo(i);
        return {
            rate: iclamp(l.rate, 0, 100),
            skew: iclamp(l.skew, 0, 100),
            bpm_sync: l.bpm_sync ? 1 : 0,
            mode: iclamp(l.mode, 0, 2),
            phase: iclamp(l.phase, 0, 100),
            bipolar: l.bipolar ? 1 : 0,
            start: iclamp(l.start, 0, 100),
            peak: iclamp(l.peak, 0, 100),
            end_lv: iclamp(l.end_lv, 0, 100),
            random: iclamp(l.random, 0, 2),
            pt_x: iclamp(l.pt_x, 0, 100),
            pt_y: iclamp(l.pt_y, 0, 100),
            smooth: iclamp(l.smooth, 0, 100),
            depth: iclamp(l.depth, 0, 100),
        };
    });

    const mat = Array.from({ length: BUSH_MAT_N }, (_, i) => {
        const m = (src.mat && src.mat[i]) || defaultModSlot();
        let aux = ((m.flags_aux ?? 0) >> 2) & 0x3F;
        if (aux >= BM_SRCS.length) aux = 0;
        return {
            src: iclamp(m.src, 0, BM_SRCS.length - 1),
            dst: iclamp(m.dst, 0, BM_DSTS.length - 1),
            amt: iclamp(m.amt, -100, 100),
            curve: iclamp(m.curve, -100, 100),
            flags_aux: ((m.flags_aux ?? 0) & 0x03) | (aux << 2),
            aux_curve: iclamp(m.aux_curve, -100, 100),
        };
    });

    return {
        magic: BUSH_MAGIC,
        ver: BUSH_VER,
        osc,
        sub_shape: iclamp(src.sub_shape, 0, 5),
        sub_oct: iclamp(src.sub_oct ?? -1, -4, 4),
        sub_bus: iclamp(src.sub_bus, 0, 2),
        sub_lvl: iclamp(src.sub_lvl, 0, 100),
        noise_col: iclamp(src.noise_col, 0, 6),
        noise_pitch: iclamp(src.noise_pitch ?? 50, 0, 100),
        noise_lvl: iclamp(src.noise_lvl, 0, 100),
        flt_type: iclamp(src.flt_type, 0, 13),
        flt_cut: iclamp(src.flt_cut ?? 100, 0, 100),
        flt_res: iclamp(src.flt_res, 0, 100),
        flt_drv: iclamp(src.flt_drv, 0, 100),
        flt_mix: iclamp(src.flt_mix ?? 100, 0, 100),
        flt_morph: iclamp(src.flt_morph ?? 50, 0, 100),
        flt_keytrk: src.flt_keytrk ? 1 : 0,
        flt_env2: iclamp(src.flt_env2, -100, 100),
        flt_stereo: iclamp(src.flt_stereo ?? 20, 0, 100),
        flt_route: (src.flt_route ?? 0x07) & 0x07,
        flt_mix_mode: src.flt_mix_mode ? 1 : 0,
        env,
        lfo,
        chaos_rate: [
            iclamp(src.chaos_rate?.[0] ?? 35, 0, 100),
            iclamp(src.chaos_rate?.[1] ?? 30, 0, 100),
        ],
        chaos_bpm: [
            src.chaos_bpm?.[0] ? 1 : 0,
            src.chaos_bpm?.[1] ? 1 : 0,
        ],
        mat,
    };
}

/* ---- Exact 148-byte Binary Encoder / Decoder ---- */

export function encodeBushPatch(state) {
    const p = bushSanitize(state);
    const b = new Uint8Array(BUSH_PATCH_SIZE);
    let off = 0;

    b[off++] = BUSH_MAGIC; /* 0 */
    b[off++] = BUSH_VER;   /* 1 */

    for (let i = 0; i < 2; i++) {
        const o = p.osc[i]; /* 2..17, 18..33 */
        b[off++] = o.bank;
        b[off++] = o.pos;
        b[off++] = o.warp_mode;
        b[off++] = o.warp_amt;
        b[off++] = o.level;
        b[off++] = o.voices;
        b[off++] = o.detune;
        b[off++] = o.blend;
        b[off++] = i8ToU8(o.width);
        b[off++] = i8ToU8(o.oct);
        b[off++] = i8ToU8(o.semi);
        b[off++] = i8ToU8(o.fine);
        b[off++] = o.range;
        b[off++] = i8ToU8(o.pan);
        b[off++] = o.phase;
        b[off++] = o.rand_ph;
    }

    b[off++] = p.sub_shape;          /* 34 */
    b[off++] = i8ToU8(p.sub_oct);    /* 35 */
    b[off++] = p.sub_bus;            /* 36 */
    b[off++] = p.sub_lvl;            /* 37 */

    b[off++] = p.noise_col;          /* 38 */
    b[off++] = p.noise_pitch;        /* 39 */
    b[off++] = p.noise_lvl;          /* 40 */

    b[off++] = p.flt_type;           /* 41 */
    b[off++] = p.flt_cut;            /* 42 */
    b[off++] = p.flt_res;            /* 43 */
    b[off++] = p.flt_drv;            /* 44 */
    b[off++] = p.flt_mix;            /* 45 */
    b[off++] = p.flt_morph;          /* 46 */
    b[off++] = p.flt_keytrk;         /* 47 */
    b[off++] = i8ToU8(p.flt_env2);   /* 48 */
    b[off++] = p.flt_stereo;         /* 49 */
    b[off++] = p.flt_route;          /* 50 */
    b[off++] = p.flt_mix_mode;       /* 51 */

    for (let i = 0; i < 2; i++) {
        const e = p.env[i]; /* 52..59, 60..67 */
        b[off++] = e.atk;
        b[off++] = e.dec;
        b[off++] = e.sus;
        b[off++] = e.rel;
        b[off++] = e.hold;
        b[off++] = i8ToU8(e.a_crv);
        b[off++] = i8ToU8(e.d_crv);
        b[off++] = i8ToU8(e.r_crv);
    }

    for (let i = 0; i < 2; i++) {
        const l = p.lfo[i]; /* 68..81, 82..95 */
        b[off++] = l.rate;
        b[off++] = l.skew;
        b[off++] = l.bpm_sync;
        b[off++] = l.mode;
        b[off++] = l.phase;
        b[off++] = l.bipolar;
        b[off++] = l.start;
        b[off++] = l.peak;
        b[off++] = l.end_lv;
        b[off++] = l.random;
        b[off++] = l.pt_x;
        b[off++] = l.pt_y;
        b[off++] = l.smooth;
        b[off++] = l.depth;
    }

    b[off++] = p.chaos_rate[0]; /* 96 */
    b[off++] = p.chaos_rate[1]; /* 97 */
    b[off++] = p.chaos_bpm[0];  /* 98 */
    b[off++] = p.chaos_bpm[1];  /* 99 */

    for (let i = 0; i < BUSH_MAT_N; i++) {
        const m = p.mat[i]; /* 100..147 */
        b[off++] = m.src;
        b[off++] = m.dst;
        b[off++] = i8ToU8(m.amt);
        b[off++] = i8ToU8(m.curve);
        b[off++] = m.flags_aux;
        b[off++] = i8ToU8(m.aux_curve);
    }

    return b;
}

export function decodeBushPatch(bytes) {
    const u8 = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
    if (u8.length < BUSH_PATCH_SIZE || u8[0] !== BUSH_MAGIC || u8[1] !== BUSH_VER) {
        return createInitBushPatch();
    }
    let off = 2;
    const osc = [];
    for (let i = 0; i < 2; i++) {
        osc.push({
            bank: u8[off++],
            pos: u8[off++],
            warp_mode: u8[off++],
            warp_amt: u8[off++],
            level: u8[off++],
            voices: u8[off++],
            detune: u8[off++],
            blend: u8[off++],
            width: u8ToI8(u8[off++]),
            oct: u8ToI8(u8[off++]),
            semi: u8ToI8(u8[off++]),
            fine: u8ToI8(u8[off++]),
            range: u8[off++],
            pan: u8ToI8(u8[off++]),
            phase: u8[off++],
            rand_ph: u8[off++],
        });
    }

    const sub_shape = u8[off++];
    const sub_oct = u8ToI8(u8[off++]);
    const sub_bus = u8[off++];
    const sub_lvl = u8[off++];

    const noise_col = u8[off++];
    const noise_pitch = u8[off++];
    const noise_lvl = u8[off++];

    const flt_type = u8[off++];
    const flt_cut = u8[off++];
    const flt_res = u8[off++];
    const flt_drv = u8[off++];
    const flt_mix = u8[off++];
    const flt_morph = u8[off++];
    const flt_keytrk = u8[off++];
    const flt_env2 = u8ToI8(u8[off++]);
    const flt_stereo = u8[off++];
    const flt_route = u8[off++];
    const flt_mix_mode = u8[off++];

    const env = [];
    for (let i = 0; i < 2; i++) {
        env.push({
            atk: u8[off++],
            dec: u8[off++],
            sus: u8[off++],
            rel: u8[off++],
            hold: u8[off++],
            a_crv: u8ToI8(u8[off++]),
            d_crv: u8ToI8(u8[off++]),
            r_crv: u8ToI8(u8[off++]),
        });
    }

    const lfo = [];
    for (let i = 0; i < 2; i++) {
        lfo.push({
            rate: u8[off++],
            skew: u8[off++],
            bpm_sync: u8[off++],
            mode: u8[off++],
            phase: u8[off++],
            bipolar: u8[off++],
            start: u8[off++],
            peak: u8[off++],
            end_lv: u8[off++],
            random: u8[off++],
            pt_x: u8[off++],
            pt_y: u8[off++],
            smooth: u8[off++],
            depth: u8[off++],
        });
    }

    const chaos_rate = [u8[off++], u8[off++]];
    const chaos_bpm = [u8[off++], u8[off++]];

    const mat = [];
    for (let i = 0; i < BUSH_MAT_N; i++) {
        mat.push({
            src: u8[off++],
            dst: u8[off++],
            amt: u8ToI8(u8[off++]),
            curve: u8ToI8(u8[off++]),
            flags_aux: u8[off++],
            aux_curve: u8ToI8(u8[off++]),
        });
    }

    return bushSanitize({
        magic: u8[0],
        ver: u8[1],
        osc,
        sub_shape, sub_oct, sub_bus, sub_lvl,
        noise_col, noise_pitch, noise_lvl,
        flt_type, flt_cut, flt_res, flt_drv, flt_mix, flt_morph,
        flt_keytrk, flt_env2, flt_stereo, flt_route, flt_mix_mode,
        env, lfo, chaos_rate, chaos_bpm, mat,
    });
}

/* ---- URCHIN 7-byte Encoder / Decoder (core/inst_urchin.c:136-157) ---- */

export function createFactoryUrchin(presetIdx = 0) {
    const idx = iclamp(presetIdx, 0, URCHIN_PRESETS.length - 1);
    const p = URCHIN_PRESETS[idx];
    return {
        preset: idx,
        algo: p.algo,
        fm: [...p.fm],
        knobs: [...p.knobs],
        is_init: 0,
    };
}

export function createInitUrchin() {
    return {
        preset: 0,
        algo: 1,
        fm: [50, 0, 50, 50, 0],
        knobs: [50, 0, 50, 0],
        is_init: 1,
    };
}

export function encodeUrchin(u) {
    const out = new Uint8Array(URCHIN_SIZE);
    out[0] = iclamp(u?.algo ?? 1, 1, 8);
    const fm = u?.fm || [50, 40, 50, 50, 20];
    for (let i = 0; i < 5; i++) {
        out[1 + i] = iclamp(fm[i] ?? 50, 0, 100) + 1;
    }
    out[6] = u?.is_init ? 1 : 0;
    return out;
}

export function decodeUrchin(bytes, preset = 0) {
    const u8 = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
    const p = iclamp(preset, 0, URCHIN_PRESETS.length - 1);
    const def = URCHIN_PRESETS[p];
    if (u8.length < URCHIN_SIZE || u8[0] < 1 || u8[0] > 8) {
        return createFactoryUrchin(p);
    }
    const fm = [];
    for (let i = 0; i < 5; i++) {
        const raw = u8[1 + i];
        fm.push(raw >= 1 && raw <= 101 ? raw - 1 : def.fm[i]);
    }
    return {
        preset: p,
        algo: u8[0],
        fm,
        knobs: [...def.knobs],
        is_init: u8[6] ? 1 : 0,
    };
}

/* ---- Shared Wavetable + 18-Mode Warp Evaluator (matches core/inst_shrub.c:361-451 & 1988-2025) ---- */

function applyWarp(wmode, p, w) {
    let win = 1.0;
    p = fract(p);
    if (wmode <= 0 || w <= 0.0005) return [p, 1.0];

    const modOsc = sinTurns(p * 2.0);
    const modSub = sinTurns(p);
    const modNz = sinTurns(p * 11.0) * 0.7;

    switch (wmode) {
    case 1: { /* SYNC */
        const r = 1.0 + w * 4.5;
        win = 1.0 - 0.16 * w * sat((p - 0.90) * 10.0);
        return [fract(p * r), win];
    }
    case 2: { /* SYNC WIN */
        const r = 1.0 + w * 4.5;
        win = 0.5 - 0.5 * sinTurns(p + 0.25);
        return [fract(p * r), win];
    }
    case 3: { /* SYNC 1/2 */
        const r = 1.0 + w * 4.5;
        win = sinTurns(p * 0.5);
        return [fract(p * r), win];
    }
    case 4: { /* BEND+ */
        const s = p * 2.0 - 1.0;
        const v = Math.pow(Math.abs(s), 1.0 + 1.55 * w);
        return [0.5 + 0.5 * (s < 0 ? -v : v), 1.0];
    }
    case 5: { /* BEND- */
        const s = p * 2.0 - 1.0;
        const v = Math.pow(Math.abs(s), 1.0 - 0.65 * w);
        return [0.5 + 0.5 * (s < 0 ? -v : v), 1.0];
    }
    case 6: { /* BEND+/- */
        const b = w * 0.28 * sinTurns(p) - w * 0.11 * sinTurns(p * 2.0);
        return [fract(p + b), 1.0];
    }
    case 7: { /* PWM */
        const pwD = 1.0 - 0.78 * w;
        return [p < pwD ? p / pwD : 1.0, 1.0];
    }
    case 8: { /* ASYM+ */
        const d = 0.5 - 0.40 * w;
        const pw = p < d ? (0.5 * p / d) : (0.5 + 0.5 * (p - d) / (1.0 - d));
        return [fract(pw + 0.06 * w * sinTurns(pw * 2.0)), 1.0];
    }
    case 9: { /* ASYM- */
        const d = 0.5 + 0.40 * w;
        return [p < d ? (0.5 * p / d) : (0.5 + 0.5 * (p - d) / (1.0 - d)), 1.0];
    }
    case 10: { /* ASYM+/- */
        const d = clampf(0.5 + (0.5 - w) * 0.78, 0.10, 0.90);
        return [p < d ? (0.5 * p / d) : (0.5 + 0.5 * (p - d) / (1.0 - d)), 1.0];
    }
    case 11: { /* FLIP */
        const sp = 1.0 - 0.85 * w;
        return [p, p < sp ? 1.0 : -1.0];
    }
    case 12: { /* MIRROR */
        const pm = 1.0 - Math.abs(2.0 * fract(p * (1.0 + 1.5 * w)) - 1.0);
        return [lerp(p, pm, sat(w * 1.35)), 1.0];
    }
    case 13: { /* QUANTIZE */
        const steps = Math.max(2.0, 32.0 - 28.0 * w);
        const pq = Math.floor(clampf(p * steps, 0, 32)) / steps;
        return [lerp(p, pq, sat(w * 1.15)), 1.0];
    }
    case 14: /* FM B/A */
        return [fract(p + w * 0.55 * modOsc), 1.0];
    case 15: { /* FM SUB */
        let pw = fract(p + w * 0.42 * modSub);
        if (w > 0.45) {
            const fl = sat((w - 0.45) / 0.55);
            pw = lerp(pw, 1.0 - Math.abs(2.0 * pw - 1.0), 0.50 * fl);
        }
        return [pw, 1.0];
    }
    case 16: /* FM NOISE */
        return [fract(p + w * 0.28 * modNz), 1.0];
    case 17: /* AM / RM */
        return [p, lerp(1.0, modOsc, w)];
    default:
        return [p, 1.0];
    }
}

/* Precomputed Rule-30 / Rule-110 16-bit cellular automata rows for bank 5 (CELL CA) */
const CA_ROWS = (() => {
    const rows = new Uint16Array(16);
    let r = 0x0180;
    for (let i = 0; i < 16; i++) {
        rows[i] = r;
        let next = 0;
        for (let b = 0; b < 16; b++) {
            const l = (r >> ((b + 15) & 15)) & 1;
            const c = (r >> b) & 1;
            const ri = (r >> ((b + 1) & 15)) & 1;
            const pat = (l << 2) | (c << 1) | ri;
            if ((0x6E >> pat) & 1) next |= (1 << b); /* Rule 110 */
        }
        r = next || 0x5A3C;
    }
    return rows;
})();

/**
 * Shared single-cycle wavetable sample evaluator returning [-1, 1].
 * Used by both the 3D wavetable canvas and WebAudio preview engine.
 */
export function sampleBushWave(bank, pos01, warpMode, warpAmt01, phase01) {
    const a = iclamp(bank, 0, 8);
    const pos = sat(pos01);
    const wAmt = sat(warpAmt01);
    const [pw, win] = applyWarp(iclamp(warpMode, 0, 17), phase01, wAmt);

    let w = 0;
    switch (a) {
    case 0: { /* WT MORPH: Sine -> Tri -> Saw -> Pulse morph with harmonic sheen */
        const s = sinTurns(pw);
        const tri = 1.0 - 4.0 * Math.abs(fract(pw + 0.25) - 0.5);
        const saw = 1.0 - 2.0 * pw;
        const sq = pw < 0.5 ? 0.92 : -0.92;
        if (pos < 0.333) w = lerp(s, tri, pos * 3.0);
        else if (pos < 0.666) w = lerp(tri, saw, (pos - 0.333) * 3.0);
        else w = lerp(saw, sq, (pos - 0.666) * 3.0);
        w = lerp(w, w + 0.18 * sinTurns(pw * 3.0 + pos), 0.35);
        break;
    }
    case 1: { /* WT SYNC: Hard-sync harmonic sweep */
        const syncMul = 1.0 + pos * 5.0;
        const winS = 0.5 - 0.5 * sinTurns(pw + 0.25);
        w = (1.0 - 2.0 * fract(pw * syncMul)) * (0.35 + 0.65 * winS);
        break;
    }
    case 2: { /* REESE 666: Thick dual-detuned saw + odd sub harmonics */
        const s1 = 1.0 - 2.0 * pw;
        const s2 = 1.0 - 2.0 * fract(pw * 1.0 + 0.17 + pos * 0.33);
        const sub3 = sinTurns(pw * 2.0) * 0.35 * pos;
        w = Math.tanh((s1 * 0.6 + s2 * 0.55 + sub3) * (1.2 + 0.8 * pos));
        break;
    }
    case 3: { /* NEURO GRWL: Vocal formant peaks + FM grit */
        const f1 = 2.0 + Math.floor(pos * 4.0);
        const f2 = 4.0 + Math.floor(pos * 6.0);
        const env = 0.5 - 0.5 * sinTurns(pw + 0.25);
        const carrier = sinTurns(pw + 0.35 * pos * sinTurns(pw * 2.0));
        const form = (sinTurns(pw * f1) * 0.55 + sinTurns(pw * f2) * 0.45) * env;
        w = Math.tanh((carrier * 0.55 + form * 0.85) * 1.35);
        break;
    }
    case 4: { /* OXIDE MTL: Metallic wavefolded inharmonic ratios */
        const base = sinTurns(pw) + pos * 0.65 * sinTurns(pw * 2.414) + pos * 0.45 * sinTurns(pw * 3.732);
        w = Math.sin(base * (1.3 + pos * 2.6));
        break;
    }
    case 5: { /* CELL CA: 16-cell 1D cellular automata wavetable */
        const fi = pos * 14.999;
        const i0 = Math.floor(fi);
        const i1 = Math.min(15, i0 + 1);
        const frac = fi - i0;
        const cell = Math.floor(pw * 16.0) & 15;
        const v0 = ((CA_ROWS[i0] >> cell) & 1) ? 0.85 : -0.85;
        const v1 = ((CA_ROWS[i1] >> cell) & 1) ? 0.85 : -0.85;
        w = lerp(v0, v1, frac);
        break;
    }
    case 6: { /* SPEC ADD: Additive harmonic organ/bell spectrum */
        w = (sinTurns(pw) * 0.70
            + sinTurns(pw * 2.0) * (0.20 + 0.42 * pos)
            + sinTurns(pw * 3.0) * (0.18 + 0.36 * wAmt)
            + sinTurns(pw * 5.0) * (0.14 + 0.28 * pos)) * 0.78;
        break;
    }
    case 7: { /* COMB RESO: Comb-filtered impulse/saw resonance */
        const combH = 3.0 + pos * 7.0;
        const saw = 1.0 - 2.0 * pw;
        const reso = sinTurns(pw * combH) * Math.exp(-pw * (2.5 - 1.5 * pos));
        w = clampf(saw * 0.45 + reso * 0.75, -1.0, 1.0);
        break;
    }
    case 8: /* RAVE STACK: Classic saw-to-narrow-pulse supersaw base */
    default: {
        const duty = lerp(0.50, 0.22, sat((pos - 0.45) * 1.8));
        const pMix = sat((pos - 0.35) * 1.6);
        const sw = 1.0 - 2.0 * pw;
        const sq = pw < duty ? 0.88 : -0.88;
        w = lerp(sw, sq, pMix);
        break;
    }
    }
    return clampf(w * win, -1.0, 1.0);
}

/**
 * Evaluate BushLfo shape at normalized phase ph01 in [0, 1).
 * Returns [-1, 1] when bipolar=1, [0, 1] when bipolar=0.
 */
export function evalBushLfo(lf, ph01) {
    const u = fract(ph01 + (lf.phase || 0) * 0.01);
    const sk = clampf((lf.skew ?? 50) * 0.01, 0.01, 0.99);
    const start = (lf.start ?? 0) * 0.01;
    const peak = (lf.peak ?? 100) * 0.01;
    const endLv = (lf.end_lv ?? 0) * 0.01;

    let v;
    if (u < sk) {
        v = lerp(start, peak, u / sk);
    } else {
        v = lerp(peak, endLv, (u - sk) / (1.0 - sk));
    }
    const depth = (lf.depth ?? 100) * 0.01;
    return lf.bipolar ? (v * 2.0 - 1.0) * depth : v * depth;
}

/**
 * Filter magnitude transfer approximation for UI curve display (u in [0, 1]).
 */
export function evalBushFilterMag(fltType, u, cut01, res01, morph01 = 0.5) {
    const c = 0.12 + 0.76 * sat(cut01);
    const d = u - c;
    const res = sat(res01);
    const pk = res * 0.40 * Math.pow(2, -d * d * 170.0);
    switch (iclamp(fltType, 0, 13)) {
    case 0: case 4:
        return clampf((d < 0 ? 0.58 : Math.max(0, 0.58 - d * 1.75)) + pk, 0, 1);
    case 1: case 5: case 6: case 7:
        return clampf((d < 0 ? 0.58 : Math.max(0, 0.58 - d * 2.95)) + pk, 0, 1);
    case 2:
        return clampf(0.06 + (0.58 + 0.36 * res) * Math.pow(2, -d * d * (36 + 90 * res)), 0, 1);
    case 3:
        return clampf((d > 0 ? 0.58 : Math.max(0, 0.58 + d * 2.40)) + pk, 0, 1);
    case 8:
        return clampf(0.62 - 0.54 * Math.pow(2, -d * d * (55 + 90 * res)), 0, 1);
    case 9:
        return clampf(0.42 + (0.20 + 0.38 * res) * Math.pow(2, -d * d * 95), 0, 1);
    case 10: { /* L+H DUAL */
        const lp = d < 0 ? 0.56 : Math.max(0, 0.56 - d * 2.4);
        const hp = d > 0 ? 0.56 : Math.max(0, 0.56 + d * 2.4);
        return clampf(lerp(lp, hp, sat(morph01)) + pk, 0, 1);
    }
    case 11: /* COMB -/+ */
        return clampf(0.45 + (0.28 + 0.25 * res) * Math.cos((u * 14.0 + c * 6.0) * Math.PI), 0, 1);
    case 12: case 13: { /* FORMANT I / II */
        const f1 = 0.22 + 0.35 * c;
        const f2 = 0.48 + 0.35 * sat(morph01);
        const g1 = Math.pow(2, -(u - f1) * (u - f1) * 140);
        const g2 = Math.pow(2, -(u - f2) * (u - f2) * 160);
        return clampf(0.14 + (0.55 + 0.28 * res) * (g1 + 0.8 * g2), 0, 1);
    }
    default:
        return 0.58;
    }
}
