/* SPDX-License-Identifier: GPL-3.0-only
 * M11: STAB — 20-Preset Lightweight Chord Stab Synthesizer (core/mach_stab.c).
 *
 * All 20 audition-approved lightweight engines (excluding SLOOP & Clipper), 1:1 matching
 * BOBOS_STAB_MASTER_AUDITION_V08.html while replacing heavy 4-pole ZDF + Side SVF BOB STAB:
 *   Dub Min7: 0 DUBWISE HALF | 1 DUB-1 SAWS  | 2 DUB-1 NOISE  | 3 WAVEFOLD DUB
 *   Detroit:  4 DUB-1 FM KEYS| 5 CHEBYSHEV PAD| 6 DUBPLATE DARK| 7 DUBWISE WIDE | 8 DUB-1 PAD
 *   Rave:     9 RAVE93 ADPCM |10 DUBWISE RAVE|11 FM RAVE      |12 DUB-1 RAVE
 *   Organ:   13 DUB-1 WHEEL  |14 DUB-1 ORGAN |15 M1 ORGAN WT
 *   UKG:     16 FM HORN      |17 WAVEFOLD BRS|18 UKG ADPCM    |19 DUB-1 UKG
 *
 * Architecture:
 *   - ONE compact .c1_text SRAM renderer (reclaims ~2 KB hot SRAM vs old BOB STAB).
 *   - Pure integer sine_i() for Wavefold & DUB-1 Wheel/Organ so every preset runs at Cost 2..5.
 *   - Core-0 ADPCM prefetch (stab_pcm_prefetch -> stab_pcm_ram[2][96]) keeps Core 2 100% Flash-free.
 *   - Zero hardware divides inside any 32-sample loop; 1-core == 2-core bit-exact.
 *
 * Credits (GPL-3.0 / MIT):
 *   - DUBWISE Q15 (aviron3/fm-1 eng_stab.c, GPL-3.0)
 *   - DUB-1 CV_SAWS/NOISE/PAD/WHEEL/ORGAN/KEYS (sbegueria/fm1-dub amb.c, GPL-3.0)
 *   - Chordism Wavefold & Chebyshev (charlesvestal/fm1-chordism chd.c, MIT)
 *   - dubengine FM_ALG2 (marwanfarha/dubengine amb.c, GPL-3.0)
 *   - DUBPLATE Dark Detune (KyleWerle/DUBPLATE, GPL-3.0)
 *   - RAVE 93 / M1 Organ 1-shot pattern (RossFader93/rave93, GPL-3.0) */
#include "mach_stab.h"
#include "dsp.h"
#include "stab_pcm.h"

/* 12 Producer Chord Voicings in hot SRAM (48 B) */
static const int8_t STAB_CHORDS[STAB_NCHORDS][4] H1_HOT = {
    { 0,  3,  7, 12}, /*  0: MIN      */
    { 0,  3,  7, 10}, /*  1: MIN7     */
    { 0,  3,  7, 14}, /*  2: MIN9     */
    { 0,  4,  7, 11}, /*  3: MAJ7     */
    { 0,  2,  7, 12}, /*  4: SUS2     */
    { 0,  5,  7, 12}, /*  5: SUS4     */
    { 0,  7, 12, 19}, /*  6: 5TH+8    */
    { 3,  7, 10, 14}, /*  7: JAZZ9    */
    {-5, -2,  0,  3}, /*  8: MIN7 INV */
    {-2,  2,  3,  7}, /*  9: MIN9 INV */
    { 0,  4,  7, 14}, /* 10: MAJ9     */
    { 0,  4, 10, 14}, /* 11: DOM9     */
};

/* Fast semitone ratio lookup for intervals -5..+31 (covers VOIC=WIDE +12 lifts cleanly!) */
static const f32 STAB_SEMI[37] H1_HOT = {
    0.7491535f, 0.7937005f, 0.8408964f, 0.8908987f, 0.9438743f,
    1.0000000f, 1.0594631f, 1.1224620f, 1.1892071f, 1.2599210f,
    1.3348399f, 1.4142136f, 1.4983071f, 1.5874011f, 1.6817928f,
    1.7817974f, 1.8877486f, 2.0000000f, 2.1189262f, 2.2449241f,
    2.3784142f, 2.5198421f, 2.6696797f, 2.8284271f, 2.9966142f,
    3.1748021f, 3.3635857f, 3.5635949f, 3.7754973f, 4.0000000f,
    4.2378524f, 4.4898482f, 4.7568285f, 5.0396842f, 5.3393594f,
    5.6568542f, 5.9932284f
};

/* Chebyshev 1/h harmonic weights (hot SRAM) */
static const f32 STAB_INV_H[7] H1_HOT = {
    0.0f, 1.0f, 0.5f, 0.3333333f, 0.25f, 0.2f, 0.1666667f
};

/* Compact core/flag descriptor per mode in H1_HOT SRAM (20 B: eliminates 7 repeated mode-test chains!) */
enum {
    SC_DUBWISE = 0, SC_DUB1_SAW, SC_DUB1_NZ, SC_WF, SC_CHEBY,
    SC_DUBPLATE, SC_FM, SC_DUB1_UKG, SC_ORG, SC_M1, SC_PCM
};
#define SF_DUB1 0x10u
#define SF_SOFT 0x20u
static const uint8_t STAB_CORE[STAB_COUNT] H1_HOT = {
    SC_DUBWISE,           SC_DUB1_SAW|SF_DUB1, SC_DUB1_NZ|SF_DUB1,  SC_WF,
    SC_FM,                SC_CHEBY|SF_SOFT,    SC_DUBPLATE|SF_SOFT, SC_DUBWISE|SF_SOFT, SC_DUB1_SAW|SF_DUB1|SF_SOFT,
    SC_PCM,               SC_DUBWISE,          SC_FM,               SC_DUB1_SAW|SF_DUB1,
    SC_ORG|SF_DUB1,       SC_ORG|SF_DUB1,      SC_M1,
    SC_FM,                SC_WF,               SC_PCM,              SC_DUB1_UKG|SF_DUB1
};
/* Exact HTML-verified per-preset RMS level trims (0.01 dB match across all 20!) */
static const f32 STAB_TRIM[STAB_COUNT] H1_HOT = {
    0.508f, /*  0: DUBWISE HALF  */
    1.275f, /*  1: DUB-1 SAWS    */
    1.155f, /*  2: DUB-1 NOISE   */
    0.892f, /*  3: WAVEFOLD DUB  */
    0.576f, /*  4: DUB-1 FM KEYS */
    0.749f, /*  5: CHEBYSHEV PAD */
    0.928f, /*  6: DUBPLATE DARK */
    0.671f, /*  7: DUBWISE WIDE  */
    1.293f, /*  8: DUB-1 PAD     */
    0.553f, /*  9: RAVE93 ADPCM  */
    0.624f, /* 10: DUBWISE RAVE  */
    0.625f, /* 11: FM RAVE       */
    1.229f, /* 12: DUB-1 RAVE    */
    0.960f, /* 13: DUB-1 WHEEL   */
    0.993f, /* 14: DUB-1 ORGAN   */
    0.887f, /* 15: M1 ORGAN WT   */
    0.816f, /* 16: FM HORN       */
    0.991f, /* 17: WAVEFOLD BRS  */
    0.651f, /* 18: UKG ADPCM     */
    1.197f, /* 19: DUB-1 UKG     */
};

/* Cold Flash metadata (read ONLY on Core 0!) */
static const char *const STAB_NAMES[STAB_COUNT] = {
    "DUBWISE HALF",  "DUB-1 SAWS",    "DUB-1 NOISE",   "WAVEFOLD DUB",
    "DUB-1 FM KEYS", "CHEBYSHEV PAD", "DUBPLATE DARK", "DUBWISE WIDE",  "DUB-1 PAD",
    "RAVE93 ADPCM",  "DUBWISE RAVE",  "FM RAVE",       "DUB-1 RAVE",
    "DUB-1 WHEEL",   "DUB-1 ORGAN",   "M1 ORGAN WT",
    "FM HORN",       "WAVEFOLD BRS",  "UKG ADPCM",     "DUB-1 UKG"
};

static const char *const STAB_CHORD_NAMES[STAB_NCHORDS] = {
    "MIN", "MIN7", "MIN9", "MAJ7", "SUS2", "SUS4",
    "5TH+8", "JAZZ9", "MIN7 INV", "MIN9 INV", "MAJ9", "DOM9"
};

/* Default SRC {SHAPE, CUTOFF, RESO, DECAY} matching HTML audition presets 1:1 */
static const uint8_t STAB_DEF_SRC[STAB_COUNT][4] = {
    /* Slot 0: Dub Min7 (MIN7 = knob 9) */
    {  9, 44, 48, 56 }, {  9, 44, 48, 56 }, {  9, 44, 48, 56 }, {  9, 44, 48, 56 },
    /* Slot 1: Detroit Chord (MIN7 INV = knob 73) */
    { 73, 48, 42, 68 }, { 73, 48, 42, 68 }, { 73, 48, 42, 68 }, { 73, 48, 42, 68 }, { 73, 48, 42, 68 },
    /* Slot 2: Rave Stab (MIN = knob 0) */
    {  0, 62, 54, 44 }, {  0, 62, 54, 44 }, {  0, 62, 54, 44 }, {  0, 62, 54, 44 },
    /* Slot 3: Dub Organ (MIN7 = knob 9) */
    {  9, 56, 38, 46 }, {  9, 56, 38, 46 }, {  9, 56, 38, 46 },
    /* Slot 4: UKG Brass (MIN9 = knob 18) */
    { 18, 58, 50, 42 }, { 18, 58, 50, 42 }, { 18, 58, 50, 42 }, { 18, 58, 50, 42 },
};

/* Default AMP {ATK, SUB, STEREO, DRIVE} (SUB=0 for 1:1 HTML match; STEREO=70 on WHEEL rotor) */
static const uint8_t STAB_DEF_AMP[STAB_COUNT][4] = {
    {  4,  0,  0, 38 }, {  4,  0,  0, 38 }, {  4,  0,  0, 38 }, {  4,  0,  0, 38 },
    { 18,  0,  0, 30 }, { 18,  0,  0, 30 }, { 18,  0,  0, 30 }, { 18,  0,  0, 30 }, { 18,  0,  0, 30 },
    {  0,  0,  0, 68 }, {  0,  0,  0, 68 }, {  0,  0,  0, 68 }, {  0,  0,  0, 68 },
    {  0,  0, 70, 42 }, {  0,  0,  0, 42 }, {  0,  0,  0, 42 },
    {  0,  0,  0, 52 }, {  0,  0,  0, 52 }, {  0,  0,  0, 52 }, {  0,  0,  0, 52 },
};

/* Calibrated AC701N voice costs (down from 13..14 to 2..5!) */
static const uint8_t STAB_COSTS[STAB_COUNT] = {
    5u, 5u, 5u, 4u,
    5u, 5u, 3u, 5u, 5u,
    2u, 5u, 5u, 5u,
    4u, 4u, 3u,
    5u, 3u, 2u, 5u
};

/* ---- Core-0 IMA-ADPCM Prefetch (zero Core-2 Flash reads!) ---- */
static const int16_t STAB_IMA_STEP[89] = {
    7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,
    157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,
    1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,
    10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767
};
static const int8_t STAB_IMA_IDX[16] = { -1,-1,-1,-1,2,4,6,8,-1,-1,-1,-1,2,4,6,8 };

#define STAB_PCM_SLOTS 2u
#define STAB_PCM_BUF   96u
static int16_t stab_pcm_ram[STAB_PCM_SLOTS][STAB_PCM_BUF];
static uint8_t stab_pcm_cnt;

SMALL int stab_is_pcm(int algo)
{
    return algo == STAB_RAVE93_ADPCM || algo == STAB_UKG_ADPCM;
}

SMALL void stab_begin_block(void)
{
    stab_pcm_cnt = 0u;
}

SMALL static int16_t stab_ima_next(const uint8_t *src, uint32_t pos, int32_t *pred, int32_t *idx)
{
    uint8_t byte, code;
    int32_t step, dq, p, ni;
    if (pos >= STAB_PCM_LEN) return 0;
    byte = src[pos >> 1];
    code = (pos & 1u) ? (uint8_t)(byte >> 4) : (uint8_t)(byte & 0x0Fu);
    step = STAB_IMA_STEP[*idx];
    dq = step >> 3;
    if (code & 4u) dq += step;
    if (code & 2u) dq += step >> 1;
    if (code & 1u) dq += step >> 2;
    p = *pred + ((code & 8u) ? -dq : dq);
    if (p > 32767) p = 32767;
    if (p < -32768) p = -32768;
    ni = *idx + STAB_IMA_IDX[code];
    if (ni < 0) ni = 0;
    if (ni > 88) ni = 88;
    *pred = p;
    *idx = ni;
    return (int16_t)p;
}

/* Runs strictly on Core 0 BEFORE c2_run: decodes <= 95 samples into SRAM stab_pcm_ram[slot][] */
SMALL void stab_pcm_prefetch(Voice *v, const Blk *b)
{
    const uint8_t *src = (v->sample == STAB_RAVE93_ADPCM) ? STAB_ADPCM_RAVE93 : STAB_ADPCM_UKG;
    uint32_t slot = stab_pcm_cnt < STAB_PCM_SLOTS ? stab_pcm_cnt++ : (STAB_PCM_SLOTS - 1u);
    f32 note = clampf(v->pitch + b->bend, 24.0f, 84.0f);
    f32 rate = clampf((STAB_PCM_SR * b->isr) * exp2fx((note - 57.0f) * (1.0f / 12.0f)), 0.10f, 2.80f);
    uint32_t step_q16 = (uint32_t)(rate * 65536.0f + 0.5f);
    uint32_t pos = v->q[0], q1 = v->q[1];
    int32_t pred = (int16_t)(v->q[2] & 0xFFFFu);
    int32_t idx  = (int32_t)((v->q[2] >> 16) & 0xFFu);
    uint32_t end_q16 = q1 + step_q16 * (uint32_t)CTRL;
    uint32_t n_adv = end_q16 >> 16;
    uint32_t k;
    int16_t *dst = stab_pcm_ram[slot];

    if (n_adv > STAB_PCM_BUF - 2u) n_adv = STAB_PCM_BUF - 2u;
    dst[0] = (int16_t)v->s[14];
    for (k = 1u; k <= n_adv + 1u; k++) {
        dst[k] = stab_ima_next(src, pos, &pred, &idx);
        if (pos < STAB_PCM_LEN) pos++;
    }
    v->s[14] = (f32)dst[n_adv];                  /* carry sample for next block's dst[0] */
    v->s[15] = (f32)q1;                          /* starting frac for Core-2 interp */
    v->q[0]  = pos;
    v->q[1]  = end_q16 & 0xFFFFu;
    v->q[2]  = ((uint32_t)(uint16_t)(int16_t)pred) | ((uint32_t)(idx & 0xFF) << 16);
    v->q[3]  = step_q16;
    v->u[1]  = (v->u[1] & ~0x700u) | (slot << 8) | ((pos >= STAB_PCM_LEN && n_adv == 0u) ? 0x400u : 0u);
    if (pos >= STAB_PCM_LEN) v->u[1] |= 0x400u;
}

/* ---- Public metadata helpers (Core 0 / UI) ---- */
SMALL int stab_chord_of(int v)
{
    int c = (iclamp(v, 0, 100) * STAB_NCHORDS) / 101;
    return iclamp(c, 0, STAB_NCHORDS - 1);
}

SMALL int stab_chord_knob(int c)
{
    c = iclamp(c, 0, STAB_NCHORDS - 1);
    return (c * 100 + 5) / (STAB_NCHORDS - 1);
}

SMALL const char *stab_name(int algo)
{
    return STAB_NAMES[(uint32_t)algo < STAB_COUNT ? algo : 0];
}

SMALL const char *stab_chord_name(int c)
{
    return STAB_CHORD_NAMES[(uint32_t)c < STAB_NCHORDS ? c : 0];
}

SMALL const int8_t *stab_chord_notes(int c)
{
    return STAB_CHORDS[(uint32_t)c < STAB_NCHORDS ? c : 0];
}

SMALL const char *stab_src_text(int algo, int k, int v)
{
    if (k == 0) {
        if (algo == STAB_RAVE93_ADPCM) return "MIN 1SH";
        if (algo == STAB_UKG_ADPCM)    return "MIN9 1SH";
        return stab_chord_name(stab_chord_of(v));
    }
    return "";
}

SMALL int stab_src_turn(int algo, int k, int v, int d)
{
    if (k != 0 || stab_is_pcm(algo)) return -1;
    return stab_chord_knob(iclamp(stab_chord_of(v) + (d > 0) - (d < 0), 0, STAB_NCHORDS - 1));
}

SMALL void stab_strip(TrackStrip *ts, int algo)
{
    int k, a = (uint32_t)algo < STAB_COUNT ? algo : 0;
    for (k = 0; k < 4; k++) {
        ts->src[k] = STAB_DEF_SRC[a][k];
        ts->amp[k] = STAB_DEF_AMP[a][k];
    }
}

SMALL uint8_t stab_cost(int algo)
{
    return STAB_COSTS[(uint32_t)algo < STAB_COUNT ? algo : 0];
}

SMALL f32 stab_level(const Voice *v)
{
    return v->s[17];
}

SMALL static void stab_note(Voice *v, const Blk *b)
{
    int mode = (uint32_t)b->algo < STAB_COUNT ? b->algo : 0;
    int ci = stab_chord_of((int)(b->k[0] * 100.0f + 0.5f));
    int acc = (v->vel >= 115u) ? 1 : 0;
    int is_org = (mode == STAB_DUB1_WHEEL || mode == STAB_DUB1_ORGAN || mode == STAB_M1_ORGAN_WT);
    f32 vf = (f32)v->vel * (1.0f / 127.0f);
    uint32_t seed = (uint32_t)(v->r1 * 2147483000.0f) ^ (v->serial * 2654435761u) ^ 0xA341316Cu;
    int j;

    if (!seed) seed = 0x2468ACE1u;
    v->u[0] = seed;
    v->u[1] = (uint32_t)(acc | ((ci & 15) << 1));

    for (j = 0; j < 4; j++) {
        v->ph[j]     = is_org ? 0.0f : fractf(0.13f + 0.21f * (f32)j);
        v->s[10 + j] = is_org ? 0.0f : fractf(0.53f + 0.19f * (f32)j);
        v->q[j]      = is_org ? 0u : ((uint32_t)j * 0x51EB851Fu);
        v->flt_s[j]  = 0.0f;
    }
    v->ph[4] = 0.0f;                             /* -12 sub phase */
    v->ph[5] = 0.0f;                             /* WHEEL rotor phase */

    v->s[0]  = 0.0f;                             /* SVF s0 */
    v->s[1]  = 0.0f;                             /* SVF s1 */
    v->s[2]  = 0.0f;                             /* 160 Hz dub HPF hl */
    v->s[3]  = 0.65f;                            /* key click env */
    v->s[4]  = 0.52f + 0.48f * vf;               /* aenv (velocity scaled) */
    v->s[5]  = 0.0f;                             /* smoothed amp */
    v->s[6]  = 1.0f;                             /* fenv */
    v->s[7]  = 1.0f;                             /* tenv (pitch/lip snap) */
    v->s[8]  = 0.0f;                             /* aramp */
    v->s[9]  = (0.68f + 0.46f * vf) * (acc ? 1.12f : 1.0f);
    v->s[14] = 0.0f;
    v->s[15] = 0.0f;
    v->s[16] = 0.0f;
    v->s[17] = 1.0f;

    /* Reset FM feedback slots (packed in q[0..3]) or decode ADPCM sample 0 on Core 0 */
    if (mode == STAB_DUB1_FM_KEYS || mode == STAB_FM_RAVE || mode == STAB_FM_HORN) {
        for (j = 0; j < 4; j++) v->q[j] = 0u;
    } else if (stab_is_pcm(mode)) {
        const uint8_t *src = (mode == STAB_RAVE93_ADPCM) ? STAB_ADPCM_RAVE93 : STAB_ADPCM_UKG;
        int32_t pred = 0, idx = 0;
        int16_t s0 = stab_ima_next(src, 0u, &pred, &idx);
        v->s[14] = (f32)s0;
        v->q[0]  = 1u;
        v->q[1]  = 0u;
        v->q[2]  = ((uint32_t)(uint16_t)(int16_t)pred) | ((uint32_t)(idx & 0xFF) << 16);
        v->q[3]  = 32768u;
    }
}

/* ---- Shared .c1_text RAM helpers (compiled ONCE in SRAM — cuts .c1_text by >60%, zero Flash calls!) ---- */
static __attribute__((noinline)) H1_RAM_DSP f32 st_tanh(f32 x) { return tanh_fast(x); }
static __attribute__((noinline)) H1_RAM_DSP f32 st_tsin(f32 x) { return tsin(x); }
static __attribute__((noinline)) H1_RAM_DSP f32 st_exp2(f32 x) { return exp2fx(x); }
static __attribute__((noinline)) H1_RAM_DSP f32 st_mtof(f32 n) { return mtof(n); }
static __attribute__((noinline)) H1_RAM_DSP f32 st_tanf(f32 x) { return tanfx(x); }

static __attribute__((noinline)) H1_RAM_DSP f32 st_saw(f32 p, f32 dt, f32 idt)
{
    f32 b = 0.0f;
    if (p < dt)        { f32 t = p * idt; b = t + t - t * t - 1.0f; }
    else if (p > 1.0f - dt) { f32 t = (p - 1.0f) * idt; b = t * t + t + t + 1.0f; }
    return 2.0f * p - 1.0f - b;
}

/* Pure-integer sine via shared SRAM bv_sine[1025] (Q15, 0 floats, 0 Flash reads!) */
static __attribute__((noinline)) H1_RAM_DSP int32_t st_sin_i(uint32_t ph)
{
    uint32_t i = ph >> 22;
    int32_t a = bv_sine[i], b = bv_sine[(i + 1u) & 1023u];
    return a + (((b - a) * (int32_t)((ph >> 7) & 0x7FFFu)) >> 15);
}

/* Pure-integer wavefolder (Chordism WAVE_SINE in Q15: zero float overhead!) */
static __attribute__((noinline)) H1_RAM_DSP int32_t st_wf_i(int32_t x)
{
    int n;
    for (n = 0; n < 5; n++) {
        if (x > 32767)       x = 65534 - x;
        else if (x < -32767) x = -65534 - x;
        else break;
    }
    return x;
}

/* Zero-divide integer PolyBLEP saw (uses precomputed block-rate inv_d = (1<<23)/(inc>>15)!) */
static __attribute__((noinline)) H1_RAM_DSP int32_t st_saw_i(uint32_t ph, uint32_t inc, uint32_t inv_d)
{
    int32_t s = (int32_t)(ph >> 16) - 32768;
    if (ph < inc) {
        int32_t t = (int32_t)((((ph >> 8) * inv_d) >> 15));
        if (t > 32767) t = 32767;
        s -= t + t - ((t * t) >> 15) - 32768;
    } else if (ph > (0xFFFFFFFFu - inc)) {
        int32_t t = -(int32_t)(((((0xFFFFFFFFu - ph) >> 8) * inv_d) >> 15));
        if (t < -32767) t = -32767;
        s -= ((t * t) >> 15) + t + t + 32768;
    }
    return s;
}

/* Pure-integer TPT SVF stage (DUBWISE exact Q13 fixed-point!) */
static __attribute__((noinline)) H1_RAM_DSP int32_t st_tsvf_i(int32_t a1, int32_t a2, int32_t a3, int32_t x, int32_t *ic1, int32_t *ic2)
{
    int32_t v3 = x - *ic2;
    int32_t v1 = (a1 * (*ic1) + a2 * v3) >> 13;
    int32_t v2 = *ic2 + ((a2 * (*ic1) + a3 * v3) >> 13);
    int32_t n1 = 2 * v1 - *ic1, n2 = 2 * v2 - *ic2;
    *ic1 = n1 > 150000 ? 150000 : (n1 < -150000 ? -150000 : n1);
    *ic2 = n2 > 150000 ? 150000 : (n2 < -150000 ? -150000 : n2);
    return v2;
}

H1_INL f32 stab_tri(f32 p) { return p < 0.5f ? (4.0f * p - 1.0f) : (3.0f - 4.0f * p); }
#define tanh_fast st_tanh
#define tsin      st_tsin
#define exp2fx    st_exp2
#define mtof      st_mtof
#define tanfx     st_tanf
#define stab_saw  st_saw
#define stab_sin_i st_sin_i
#define stab_wf_i st_wf_i
#define stab_saw_i st_saw_i
#define stab_tsvf_i st_tsvf_i

/* ---- Compact Zero-Wait .c1_text Core-2 Safe Renderer (all 20 stabs!) ---- */
static __attribute__((noinline)) H1_RAM_DSP void stab_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const int mode = (uint32_t)b->algo < STAB_COUNT ? b->algo : 0;
    const int acc  = (int)(v->u[1] & 1u);
    const int ci   = (int)((v->u[1] >> 1) & 15u);
    const int8_t *ch = STAB_CHORDS[ci < STAB_NCHORDS ? ci : 1];
    const uint32_t ap = v->u[2];
    const f32 atk_k = (f32)(ap & 0xFFu) * 0.01f;
    const f32 sub_k = (f32)((ap >> 8) & 0xFFu) * 0.01f;
    const f32 ste_k = (f32)((ap >> 16) & 0xFFu) * 0.01f;
    const f32 drv_k = (f32)((ap >> 24) & 0xFFu) * 0.01f;
    const f32 cut_k = sat(b->k[1]);
    const f32 res_k = sat(b->k[2]);
    const f32 dec_k = sat(b->k[3]);
    const f32 isr   = b->isr;
    const f32 trim  = STAB_TRIM[mode] * (acc ? 1.12f : 1.0f);
    const int vslot = eng_vside_slot[v->idx];
    f32 *side_out   = (mode == STAB_DUB1_WHEEL && vslot >= 0 && ste_k > 0.01f) ? eng_vside[vslot] : 0;

    const uint8_t cd = STAB_CORE[mode];
    const int core   = (int)(cd & 0x0Fu);
    const int is_dub1 = (cd & SF_DUB1) != 0u;
    const int is_soft = (cd & SF_SOFT) != 0u;
    const int is_pcm  = (core == SC_PCM);
    const int is_org  = (core == SC_ORG);

    f32 dec_sec = 0.035f * exp2fx(dec_k * 5.3219f);
    f32 dk   = exp2fx(-1.442695f * isr / dec_sec);
    f32 fdec = exp2fx(-1.442695f * (f32)n * isr / maxf(dec_sec * 0.45f, 0.020f));
    f32 tmul = (mode == STAB_DUBWISE_RAVE || mode == STAB_FM_RAVE) ? 0.99918f : 0.99870f;
    f32 att  = is_pcm ? 0.08f : (is_soft ? (0.0022f + (1.0f - atk_k) * 0.0055f) : (0.038f / (1.0f + atk_k * 14.0f)));

    f32 aenv = v->s[4], amp = v->s[5], fenv = v->s[6], tenv = v->s[7];
    f32 s0 = v->s[0], s1 = v->s[1], hl = v->s[2], click = v->s[3];
    f32 ph_sub = v->ph[4], rotor = v->ph[5], sub_g = sub_k > 0.01f ? (sub_k * 0.36f) : 0.0f;
    uint32_t rng = v->u[0];
    f32 dt0[4], dt1[4], id0[4], id1[4], dt_sub = 0.0f;
    uint32_t inc[4], inv_d[4];
    f32 a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
    int i, j;

    if (!v->gate && dk > 0.99970f) dk = 0.99970f;
    if (side_out) v->flags2 |= VF2_STEREO;
    else          v->flags2 &= (uint8_t)~VF2_STEREO;

    /* ---- 1. DUBWISE Q15 PURE-INTEGER PATH (0A HALF / 1D WIDE / 2C RAVE) ---- */
    if (core == SC_DUBWISE) {
        f32 fc_b = 110.0f * exp2fx(cut_k * 6.5f);
        f32 fe   = (mode == STAB_DUBWISE_RAVE) ? 4.2f : 3.3f;
        f32 fc   = clampf(fc_b * exp2fx(fe * fenv), 85.0f, 13000.0f);
        int32_t g  = (int32_t)(tanfx(H1_PI * clampf(fc * isr, 0.002f, 0.42f)) * 4096.0f + 0.5f);
        int32_t k1 = 6800, k2 = 7800 - (int32_t)(res_k * 7000.0f);
        int32_t d1 = 4096 + ((g * (g + k1)) >> 12), d2 = 4096 + ((g * (g + k2)) >> 12);
        int32_t ia1 = (4096 << 13) / (d1 > 1 ? d1 : 1), ia2 = (ia1 * g) >> 12, ia3 = (ia2 * g) >> 12;
        int32_t ib1 = (4096 << 13) / (d2 > 1 ? d2 : 1), ib2 = (ib1 * g) >> 12, ib3 = (ib2 * g) >> 12;
        int32_t ic1 = (int32_t)v->flt_s[0], ic2 = (int32_t)v->flt_s[1];
        int32_t ic3 = (int32_t)v->flt_s[2], ic4 = (int32_t)v->flt_s[3];
        f32 base_n = clampf(v->pitch + b->bend, 18.0f, 96.0f) + (mode == STAB_DUBWISE_RAVE ? 1.5f * tenv : 0.0f);
        f32 f_root = mtof(base_n) * isr;
        f32 det_c = (mode == STAB_DUBWISE_RAVE) ? 0.00104f : (mode == STAB_DUBWISE_WIDE ? 0.00081f : 0.00052f);
        f32 drv_m = (1.0f + drv_k * (mode == STAB_DUBWISE_RAVE ? 2.6f : 1.6f)) * (1.0f / 26000.0f);
        f32 out_g = ((mode == STAB_DUBWISE_RAVE ? 0.68f : 0.78f) / (1.0f + drv_k * 0.25f)) * trim * 1.18f;
        uint32_t ph[4];

        dt_sub = f_root * 0.5f;
        for (j = 0; j < 4; j++) {
            int semi = (int)ch[j] + ((mode == STAB_DUBWISE_WIDE && (j == 1 || j == 3)) ? 12 : 0);
            f32 det  = 1.0f + (((j & 1) ? det_c : -det_c) * (f32)(j + 1) * 0.25f);
            f32 fn   = minf(0.42f, f_root * STAB_SEMI[iclamp(semi + 5, 0, 36)] * det);
            uint32_t iv = (uint32_t)(fn * 4294967296.0f);
            uint32_t d  = iv >> 15;
            inc[j]   = iv;
            inv_d[j] = d > 0u ? (8388608u / d) : 0u;
            ph[j]    = v->q[j];
        }
        fenv *= fdec;
        for (i = 0; i < n; i++) {
            int32_t ssum = 0, y;
            f32 yf;
            aenv *= dk; tenv *= tmul; amp += (aenv - amp) * att;
            for (j = 0; j < 4; j++) {
                if (mode == STAB_DUBWISE_HALF && (j & 1))
                    ssum += stab_saw_i(ph[j], inc[j], inv_d[j]) - stab_saw_i(ph[j] + 0x80000000u, inc[j], inv_d[j]);
                else
                    ssum += stab_saw_i(ph[j], inc[j], inv_d[j]);
                ph[j] += inc[j];
            }
            y = stab_tsvf_i(ia1, ia2, ia3, ssum >> 3, &ic1, &ic2);
            y = stab_tsvf_i(ib1, ib2, ib3, y, &ic3, &ic4);
            yf = tanh_fast((f32)y * drv_m) * amp * out_g;
            if (sub_g > 0.0f) {
                yf += tsin(ph_sub) * sub_g * amp;
                ph_sub += dt_sub; if (ph_sub >= 1.0f) ph_sub -= 1.0f;
            }
            out[i] = tanh_fast(yf * 1.45f);
        }
        for (j = 0; j < 4; j++) v->q[j] = ph[j];
        v->flt_s[0] = (f32)ic1; v->flt_s[1] = (f32)ic2;
        v->flt_s[2] = (f32)ic3; v->flt_s[3] = (f32)ic4;
        goto finish;
    }

    /* ---- 2. SHARED BLOCK-RATE MONO 12 dB TPT SVF COEFFS ---- */
    {
        f32 fc_b = (is_pcm ? 120.0f : 110.0f) * exp2fx(cut_k * 6.5f);
        f32 fe   = is_pcm ? 3.2f
                 : (mode == STAB_DUB1_RAVE || mode == STAB_FM_RAVE) ? 4.2f
                 : (mode == STAB_DUB1_UKG || mode == STAB_FM_HORN) ? 3.6f
                 : (is_org || mode == STAB_M1_ORGAN_WT) ? 2.3f : 3.4f;
        f32 fc   = clampf(fc_b * exp2fx(fe * fenv), 90.0f, 13000.0f);
        f32 g    = tanfx(H1_PI * clampf(fc * isr, 0.002f, 0.42f));
        f32 k    = clampf(1.35f - res_k * 1.10f, 0.22f, 1.40f);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    /* ---- 3. CORE-0 PREFETCHED ADPCM 1-SHOT PATH (2A RAVE93 / 4D UKG HORN) ---- */
    if (is_pcm) {
        uint32_t slot = (v->u[1] >> 8) & 1u;
        const int16_t *pcm = stab_pcm_ram[slot];
        uint32_t acc_q16 = (uint32_t)v->s[15];
        uint32_t step_q16 = v->q[3];
        f32 drv = 1.25f + drv_k * 1.9f;
        f32 out_g = (0.92f / (1.0f + drv_k * 0.25f)) * trim * 1.45f;
        fenv *= fdec;
        for (i = 0; i < n; i++) {
            uint32_t ix = acc_q16 >> 16;
            f32 fr = (f32)(acc_q16 & 0xFFFFu) * (1.0f / 65536.0f);
            f32 raw = 0.0f, v3, v1, v2, y;
            aenv *= dk; amp += (aenv - amp) * att;
            if (ix < STAB_PCM_BUF - 1u)
                raw = ((f32)pcm[ix] + (f32)(pcm[ix + 1u] - pcm[ix]) * fr) * (1.45f / 32768.0f);
            acc_q16 += step_q16;
            v3 = raw - s1; v1 = a1 * s0 + a2 * v3; v2 = s1 + a2 * s0 + a3 * v3;
            s0 = 2.0f * v1 - s0; s1 = 2.0f * v2 - s1;
            y = tanh_fast(v2 * drv) * amp * out_g;
            out[i] = tanh_fast(y);
        }
        if (v->u[1] & 0x400u) aenv *= 0.90f;     /* gentle end-of-sample fade once ADPCM finishes */
        goto finish;
    }

    /* ---- 4. ALL 15 SYNTH & WAVETABLE CORES (SHARED MONO SVF + 160 Hz DUB HPF) ---- */
    {
        f32 psn = (mode == STAB_FM_RAVE) ? 1.5f * tenv
                : (mode == STAB_FM_HORN || mode == STAB_WAVEFOLD_BRS) ? 0.65f * tenv : 0.0f;
        f32 f_root = mtof(clampf(v->pitch + b->bend, 18.0f, 96.0f) + psn) * isr;
        f32 det = (mode == STAB_DUB1_RAVE) ? 0.0092f : (mode == STAB_DUB1_PAD ? 0.0048f : 0.00405f);
        f32 drv = 1.45f + drv_k * 2.2f;
        f32 trim_f = (mode == STAB_DUB1_NOISE) ? 0.54f
                   : (mode == STAB_DUBPLATE_DARK) ? 0.64f
                   : (mode == STAB_CHEBYSHEV_PAD || mode == STAB_DUB1_FM_KEYS) ? 0.66f
                   : (mode == STAB_M1_ORGAN_WT) ? 0.72f : 0.58f;
        f32 out_g = (trim_f / (1.0f + drv_k * 0.30f)) * trim * 1.45f;
        f32 ph[4], ph2[4], pc = fenv * fenv;
        uint32_t iph[4];
        f32 a1p_wf = minf(0.85f, 0.08f + 0.55f * cut_k + 0.30f * fenv);
        int32_t wf_gain_q8 = (int32_t)(((mode == STAB_WAVEFOLD_BRS)
                             ? (1.2f + (1.8f + 2.8f * fenv) * (0.6f + 0.6f * cut_k))
                             : (1.1f + (1.0f + 2.0f * fenv) * (0.5f + 0.5f * cut_k))) * 256.0f);
        f32 fm_fb  = (mode == STAB_FM_RAVE) ? 0.38f : (mode == STAB_FM_HORN ? 0.16f : 0.04f);
        f32 fm_idx = (mode == STAB_FM_RAVE) ? (0.18f + 0.62f * fenv)
                   : (mode == STAB_FM_HORN) ? (0.10f + 0.48f * fenv)
                   : (mode == STAB_DUB1_UKG) ? (0.07f + 0.44f * fenv)
                   : (0.06f + 0.30f * fenv);

        dt_sub = f_root * 0.5f;
        for (j = 0; j < 4; j++) {
            f32 fn = f_root * STAB_SEMI[iclamp((int)ch[j] + 5, 0, 36)];
            if (mode == STAB_DUBPLATE_DARK) {
                dt0[j] = minf(0.45f, fn * (1.0f + ((f32)j - 1.5f) * 0.0032f));
                dt1[j] = dt0[j];
            } else {
                dt0[j] = minf(0.45f, fn * (is_dub1 && !is_org ? (1.0f - det) : 1.0f));
                dt1[j] = minf(0.45f, (mode == STAB_FM_HORN || mode == STAB_DUB1_UKG) ? (fn * 2.0f)
                                   : (mode == STAB_FM_RAVE) ? (fn * 1.006f)
                                   : (is_dub1 && !is_org) ? (fn * (1.0f + det)) : fn);
            }
            id0[j] = dt0[j] > 1.0e-7f ? (1.0f / dt0[j]) : 0.0f;
            id1[j] = dt1[j] > 1.0e-7f ? (1.0f / dt1[j]) : 0.0f;
            inc[j] = (uint32_t)(minf(0.42f, fn) * 4294967296.0f);
            ph[j]  = v->ph[j];
            ph2[j] = v->s[10 + j];
            iph[j] = v->q[j];
        }
        fenv *= fdec;

        for (i = 0; i < n; i++) {
            f32 l = 0.0f, y, ro = 0.0f;
            aenv *= dk; tenv *= tmul; amp += (aenv - amp) * att;

            if (mode == STAB_DUB1_NOISE) {
                l = noise_s(&rng) * 0.62f;
            }

            for (j = 0; j < 4; j++) {
                f32 p0 = ph[j], p1 = ph2[j], x = 0.0f;
                switch (core) {
                case SC_DUB1_SAW:
                    x = (stab_saw(p0, dt0[j], id0[j]) + stab_saw(p1, dt1[j], id1[j])) * 0.56f;
                    p0 += dt0[j]; if (p0 >= 1.0f) p0 -= 1.0f;
                    p1 += dt1[j]; if (p1 >= 1.0f) p1 -= 1.0f;
                    break;
                case SC_DUB1_NZ:
                    x = stab_saw(p0, dt0[j], id0[j]) * 0.58f;
                    p0 += dt0[j]; if (p0 >= 1.0f) p0 -= 1.0f;
                    break;
                case SC_WF: {
                    int32_t w = stab_wf_i((stab_sin_i(iph[j]) * wf_gain_q8) >> 8);
                    x = (f32)w * (0.95f / 32768.0f);
                    iph[j] += inc[j];
                    break;
                }
                case SC_CHEBY: {
                    f32 sn = tsin(p0), c2 = 2.0f * tsin(p0 + 0.25f), aC = 0.0f, bC = sn, sC = sn;
                    int h;
                    for (h = 2; h <= 6; h++) { f32 sh = c2 * bC - aC; aC = bC; bC = sh; sC += sh * STAB_INV_H[h]; }
                    x = sC * 0.62f;
                    p0 += dt0[j]; if (p0 >= 1.0f) p0 -= 1.0f;
                    break;
                }
                case SC_DUBPLATE:
                    x = (stab_tri(p0) * 0.64f + (2.0f * p0 - 1.0f) * 0.36f) * 1.05f;
                    p0 += dt0[j]; if (p0 >= 1.0f) p0 -= 1.0f;
                    break;
                case SC_FM: {
                    int16_t fb1_q = (int16_t)(iph[j] & 0xFFFFu);
                    int16_t fb2_q = (int16_t)(iph[j] >> 16);
                    f32 fb_sum = (f32)(fb1_q + fb2_q) * (1.0f / 16384.0f);
                    f32 o2 = tsin(p1 + fm_fb * fb_sum) * fm_idx;
                    int16_t o2_q = (int16_t)iclamp((int)(o2 * 16384.0f), -32767, 32767);
                    iph[j] = ((uint32_t)(uint16_t)o2_q) | ((uint32_t)(uint16_t)fb1_q << 16);
                    x = tsin(p0 + o2) * 1.05f;
                    p0 += dt0[j]; if (p0 >= 1.0f) p0 -= 1.0f;
                    p1 += dt1[j]; if (p1 >= 1.0f) p1 -= 1.0f;
                    break;
                }
                case SC_DUB1_UKG:
                    x = (tsin(p0 + fm_idx * tsin(p1)) * 0.65f + stab_saw(p0, dt0[j], id0[j]) * 0.35f) * 1.15f;
                    p0 += dt0[j]; if (p0 >= 1.0f) p0 -= 1.0f;
                    p1 += dt1[j]; if (p1 >= 1.0f) p1 -= 1.0f;
                    break;
                case SC_ORG: {
                    uint32_t p = iph[j];
                    int32_t d1 = stab_sin_i(p);
                    int32_t d2 = stab_sin_i(p << 1);
                    int32_t d3 = stab_sin_i(p * 3u);
                    int32_t d4 = stab_sin_i(p << 2);
                    if (mode == STAB_DUB1_WHEEL) {
                        int32_t p3 = (int32_t)((0.25f + 0.90f * pc) * 256.0f);
                        int32_t s = d1 + ((d2 * 116 + d4 * 50 + d3 * p3) >> 8);
                        x = (f32)s * (0.72f / 32768.0f);
                    } else {
                        int32_t s = d1 + ((d2 * 90 + d3 * 59 + d4 * 36) >> 8);
                        x = (f32)s * (0.82f / 32768.0f);
                    }
                    iph[j] += inc[j];
                    break;
                }
                default: {
                    f32 xw = p0 * 256.0f;
                    int iw = (int)xw & 255;
                    f32 fr = xw - (f32)(int)xw;
                    x = ((f32)STAB_M1_WT[iw] + (f32)(STAB_M1_WT[(iw + 1) & 255] - STAB_M1_WT[iw]) * fr) * (1.44f / 32768.0f);
                    p0 += dt0[j]; if (p0 >= 1.0f) p0 -= 1.0f;
                    break;
                }
                }
                ph[j] = p0; ph2[j] = p1;
                l += x * 0.25f;
            }

            if (mode == STAB_DUB1_WHEEL) {
                click *= 0.996f;
                l += click * noise_s(&rng) * 0.24f;
                rotor += 5.6f * isr;
                if (rotor >= 1.0f) rotor -= 1.0f;
                ro = 0.28f * ste_k * tsin(rotor);
            } else if (mode == STAB_M1_ORGAN_WT) {
                click *= 0.994f;
                l += click * noise_s(&rng) * 0.18f;
            }

            if (sub_g > 0.0f) {
                l += tsin(ph_sub) * sub_g;
                ph_sub += dt_sub; if (ph_sub >= 1.0f) ph_sub -= 1.0f;
            }

            if (mode == STAB_WAVEFOLD_BRS) {
                s0 += a1p_wf * (l - s0);
                y = tanh_fast(s0 * amp * (1.45f + drv_k * 2.0f)) * (0.62f / (1.0f + drv_k * 0.28f)) * trim * 1.45f;
            } else {
                f32 v3 = l - s1, v1 = a1 * s0 + a2 * v3, v2 = s1 + a2 * s0 + a3 * v3;
                s0 = 2.0f * v1 - s0; s1 = 2.0f * v2 - s1;
                y = tanh_fast(v2 * amp * drv) * out_g;
                if (is_dub1) {
                    hl += 0.0225f * (y - hl);
                    y -= hl;
                }
            }
            out[i] = tanh_fast(y);
            if (side_out) side_out[i] = tanh_fast(y * ro);
        }

        for (j = 0; j < 4; j++) {
            v->ph[j]     = ph[j];
            v->s[10 + j] = ph2[j];
            v->q[j]      = iph[j];
        }
    }

finish:
    v->s[0]  = absf(s0) < 1.0e-12f ? 0.0f : s0;
    v->s[1]  = absf(s1) < 1.0e-12f ? 0.0f : s1;
    v->s[2]  = absf(hl) < 1.0e-12f ? 0.0f : hl;
    v->s[3]  = click;
    v->s[4]  = aenv < 1.0e-6f ? 0.0f : aenv;
    v->s[5]  = amp  < 1.0e-6f ? 0.0f : amp;
    v->s[6]  = fenv < 1.0e-6f ? 0.0f : fenv;
    v->s[7]  = tenv < 1.0e-6f ? 0.0f : tenv;
    v->s[17] = maxf(aenv, amp);
    v->ph[4] = ph_sub;
    v->ph[5] = rotor;
    v->u[0]  = rng;

    if (aenv < 0.0005f && amp < 0.0005f) {
        v->s[4] = v->s[5] = v->s[17] = 0.0f;
        v->gate = 0;
        v->stage = 4;
        v->env = 0.0f;
    }
}

const InstDef mach_stab = {
    "STAB", {255, 255, 255},
    {"SHAPE", "CUTOFF", "RESO", "DECAY"},
    {
        "DUBWISE HALF", "DUB-1 SAWS", "DUB-1 NOISE", "WAVEFOLD DUB",
        "DUB-1 FM KEYS", "CHEBYSHEV PAD", "DUBPLATE DARK", "DUBWISE WIDE",
        "DUB-1 PAD", "RAVE93 ADPCM", "DUBWISE RAVE", "FM RAVE",
        "DUB-1 RAVE", "DUB-1 WHEEL", "DUB-1 ORGAN", "M1 ORGAN WT"
    },
    {{9, 44, 48, 56}, 0, {4, 0, 0, 38}, {0, 35, 50, 0}, {0, 0, 0, 0}, {0, 3, 1, 75}, {0, 0, 0}},
    1.04f,
    0, stab_note, stab_render, 0, 0, 0
};
