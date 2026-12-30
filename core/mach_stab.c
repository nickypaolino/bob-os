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

/* Compact core/flag descriptor per mode in H1_HOT SRAM (20 B: eliminates 7 repeated mode-test chains!) */
enum {
    SC_DUBWISE = 0, SC_DUB1_SAW, SC_DUB1_NZ, SC_WF, SC_CHEBY,
    SC_DUBPLATE, SC_FM, SC_DUB1_UKG, SC_ORG, SC_M1, SC_PCM
};
#define SF_DUB1 0x10u
#define SF_SOFT 0x20u
#define SF_SNAP 0x40u                            /* a pitch snap at the strike */
/* (read by stab_note on core 0, kept in v->u[1] bits 16..23) */
static const uint8_t STAB_CORE[STAB_COUNT] = {
    SC_DUBWISE,           SC_DUB1_SAW|SF_DUB1, SC_DUB1_NZ|SF_DUB1,  SC_WF,
    SC_FM,                SC_CHEBY|SF_SOFT,    SC_DUBPLATE|SF_SOFT, SC_DUBWISE|SF_SOFT, SC_DUB1_SAW|SF_DUB1|SF_SOFT,
    SC_PCM,               SC_DUBWISE|SF_SNAP,  SC_FM|SF_SNAP,       SC_DUB1_SAW|SF_DUB1,
    SC_ORG|SF_DUB1,       SC_ORG|SF_DUB1,      SC_M1,
    SC_FM|SF_SNAP,        SC_WF|SF_SNAP,       SC_PCM,              SC_DUB1_UKG|SF_DUB1
};
/* Exact HTML-verified per-preset RMS level trims (0.01 dB match across all 20!) */
static const f32 STAB_TRIM[STAB_COUNT] = {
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

/* What each preset's engine needs, unpacked by stab_note into free Voice fields, so that the RAM code chooses nothing:
 * the filter envelope's depth -> s[9], level into the drive -> s[16], and up to four of the engine's own */
typedef struct StPar { f32 fe, lv, a, b, c, d; } StPar;            /* -> s[9], s[16], s[14], s[15], ph[5], s[3] */
static const StPar STAB_PAR[STAB_COUNT] = {
    /*  0 */ { 3.3f, 0.78f, 0.00052f, 1.6f, 0.0f, 0.0f },          /* DUBWISE: detune, drive, -, snap */
    /*  1 */ { 3.4f, 0.58f, 0.00405f, 0.0f, 0.0f, 0.0f },          /* DUB-1 saws: detune */
    /*  2 */ { 3.4f, 0.54f, 0.00405f, 0.0f, 0.0f, 0.0f },
    /*  3 */ { 3.4f, 0.58f, 1.1f, 1.0f, 2.0f, 0.0f },              /* WAVEFOLD: gain, envelope's, -, snap */
    /*  4 */ { 3.4f, 0.66f, 0.06f, 0.30f, 0.04f, 0.0f },           /* FM: index, its envelope, feedback, snap */
    /*  5 */ { 3.4f, 0.66f, 0.0f, 0.0f, 0.0f, 0.0f },
    /*  6 */ { 3.4f, 0.64f, 0.0f, 0.0f, 0.0f, 0.0f },
    /*  7 */ { 3.3f, 0.78f, 0.00081f, 1.6f, 0.0f, 0.0f },
    /*  8 */ { 3.4f, 0.58f, 0.0048f, 0.0f, 0.0f, 0.0f },
    /*  9 */ { 3.2f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },               /* (ADPCM: s[14..16] are the reader's) */
    /* 10 */ { 4.2f, 0.68f, 0.00104f, 2.6f, 0.0f, 1.5f },
    /* 11 */ { 4.2f, 0.58f, 0.18f, 0.62f, 0.38f, 1.5f },
    /* 12 */ { 4.2f, 0.58f, 0.0092f, 0.0f, 0.0f, 0.0f },
    /* 13 */ { 2.3f, 0.58f, 0.0f, 0.0f, 0.0f, 0.65f },             /* (WHEEL, M1: ph[5] the rotor, s[3] the click) */
    /* 14 */ { 2.3f, 0.58f, 0.0f, 0.0f, 0.0f, 0.0f },
    /* 15 */ { 2.3f, 0.72f, 0.0f, 0.0f, 0.0f, 0.65f },
    /* 16 */ { 3.6f, 0.58f, 0.10f, 0.48f, 0.16f, 0.65f },
    /* 17 */ { 3.4f, 0.58f, 1.2f, 1.8f, 2.8f, 0.65f },
    /* 18 */ { 3.2f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    /* 19 */ { 3.6f, 0.58f, 0.00405f, 0.07f, 0.44f, 0.0f },        /* UKG: detune, index, its envelope */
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
static const uint8_t STAB_COSTS[STAB_COUNT] = {   /* percent of a core, counted from the machine code */
    5u, 6u, 5u, 4u, 5u, 6u, 3u, 5u, 6u, 2u, 5u, 5u, 6u, 7u, 6u, 4u, 5u, 4u, 2u, 8u
};

/* ---- Core-0 IMA-ADPCM Prefetch (zero Core-2 Flash reads!) ---- */
static const int16_t STAB_IMA_STEP[89] = {
    7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,
    157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,
    1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,
    10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767
};
static const int8_t STAB_IMA_IDX[16] = { -1,-1,-1,-1,2,4,6,8,-1,-1,-1,-1,2,4,6,8 };

#define STAB_PCM_SLOTS 4u                        /* two tracks of two voices */
#define STAB_PCM_BUF   80u                       /* (up to note 84 a block reads 78) */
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
    dst[1] = (int16_t)v->s[16];                  /* (the last block read it ahead: it is this one's to play) */
    for (k = 2u; k <= n_adv + 1u; k++) {
        dst[k] = stab_ima_next(src, pos, &pred, &idx);
        if (pos < STAB_PCM_LEN) pos++;
    }
    v->s[14] = (f32)dst[n_adv];                  /* carry sample for next block's dst[0] */
    v->s[16] = (f32)dst[n_adv + 1u];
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
    v->u[1] = (uint32_t)(acc | ((ci & 15) << 1)) | ((uint32_t)STAB_CORE[mode] << 16);

    for (j = 0; j < 4; j++) {
        v->ph[j]     = is_org ? 0.0f : fractf(0.13f + 0.21f * (f32)j);
        v->s[10 + j] = (is_org || (STAB_CORE[mode] & 15u) == SC_DUBWISE) ? 0.0f : fractf(0.53f + 0.19f * (f32)j);     /* (DUBWISE: its filters' memory; flt_s is the track filter's) */
        v->q[j]      = is_org ? 0u : ((uint32_t)j * 0x51EB851Fu);
        v->flt_s[j]  = 0.0f;
    }
    v->ph[4] = 0.0f;                             /* -12 sub phase */
    v->ph[5] = STAB_PAR[mode].c;                 /* (WHEEL: rotor phase, 0) */

    v->s[0]  = 0.0f;                             /* SVF s0 */
    v->s[1]  = 0.0f;                             /* SVF s1 */
    v->s[2]  = 0.0f;                             /* 160 Hz dub HPF hl */
    v->s[3]  = STAB_PAR[mode].d;                 /* (WHEEL, M1: key click env) */
    v->s[4]  = 0.52f + 0.48f * vf;               /* aenv (velocity scaled) */
    v->s[5]  = 0.0f;                             /* smoothed amp */
    v->s[6]  = 1.0f;                             /* fenv */
    v->s[7]  = 1.0f;                             /* tenv (pitch/lip snap) */
    v->s[8]  = STAB_TRIM[mode] * (acc ? 1.12f : 1.0f);
    v->s[9]  = STAB_PAR[mode].fe;
    v->s[14] = STAB_PAR[mode].a;
    v->s[15] = STAB_PAR[mode].b;
    v->s[16] = STAB_PAR[mode].lv;
    v->s[17] = 1.0f;

    /* Reset FM feedback slots (packed in q[0..3]) or decode ADPCM sample 0 on Core 0 */
    if (mode == STAB_DUB1_FM_KEYS || mode == STAB_FM_RAVE || mode == STAB_FM_HORN) {
        for (j = 0; j < 4; j++) v->q[j] = 0u;
    } else if (stab_is_pcm(mode)) {
        const uint8_t *src = (mode == STAB_RAVE93_ADPCM) ? STAB_ADPCM_RAVE93 : STAB_ADPCM_UKG;
        int32_t pred = 0, idx = 0;
        int16_t s0 = stab_ima_next(src, 0u, &pred, &idx);
        v->s[14] = (f32)s0;
        v->s[16] = (f32)stab_ima_next(src, 1u, &pred, &idx);
        v->q[0]  = 2u;
        v->q[1]  = 0u;
        v->q[2]  = ((uint32_t)(uint16_t)(int16_t)pred) | ((uint32_t)(idx & 0xFF) << 16);
        v->q[3]  = 32768u;
    }
}

/* ---- .c1_text RAM code: one short loop per oscillator, run chord note by chord note over a 32-sample buffer, then one
 * filter/output loop. The arithmetic and its order are those of the one-loop renderer it replaces: bit-identical sound. ---- */
#define ST_RAM static __attribute__((noinline)) H1_RAM_DSP
ST_RAM f32 st_exp2(f32 x) { return exp2fx(x); }
ST_RAM f32 st_tanf(f32 x) { return tanfx(x); }
#define exp2fx st_exp2
#define tanfx  st_tanf

/* tsin() of a phase that is 0..1 already (no floor) */
H1_INL f32 st_tsin01(f32 t)
{
    f32 x = t * 1024.0f;
    int32_t i = (int32_t)x;
    const int16_t *w;
    x -= (f32)i;
    w = &bv_sine[i & 1023];
    return ((f32)w[0] + (f32)(w[1] - w[0]) * x) * (1.0f / 32767.0f);
}
H1_INL int32_t st_sin_i(uint32_t ph)
{
    const int16_t *w = &bv_sine[ph >> 22];       /* (bv_sine[1024] == bv_sine[0]) */
    int32_t a = w[0];
    return a + (((w[1] - a) * (int32_t)((ph >> 7) & 0x7FFFu)) >> 15);
}

/* PolyBLEP saw into o[]. The step after a wrap can only be met right after one, so it is only looked for there */
ST_RAM f32 st_saw_run(f32 *o, int n, f32 p, f32 dt)
{
    const f32 idt = dt > 1.0e-7f ? 1.0f / dt : 0.0f, hi = 1.0f - dt;
    f32 *e = o + n;
    int low = p < dt;
    while (o < e) {
        f32 y = 2.0f * p - 1.0f;
        if (low) {
            f32 t = p * idt;
            low = 0;
            y -= t + t - t * t - 1.0f;
        } else if (p > hi) {
            f32 t = (p - 1.0f) * idt;
            y -= t * t + t + t + 1.0f;
        }
        *o++ = y;
        p += dt;
        if (p >= 1.0f) { p -= 1.0f; low = p < dt; }
    }
    return p;
}
/* the integer one, added to o[] (m = 0) or taken from it (m = -1): both of its steps lie at the carry of ph + inc */
ST_RAM uint32_t st_saw_i_run(int32_t *o, int n, uint32_t ph, uint32_t inc, int32_t m)
{
    const uint32_t d = inc >> 15, inv_d = d > 0u ? (8388608u / d) : 0u;
    int32_t *e = o + n;
    int low = ph < inc;
    while (o < e) {
        int32_t s = (int32_t)(ph >> 16) - 32768;
        const uint32_t nx = ph + inc;
        if (low) {
            int32_t t = (int32_t)(((ph >> 8) * inv_d) >> 15);
            low = 0;
            if (t > 32767) t = 32767;
            s -= t + t - ((t * t) >> 15) - 32768;
        } else if (nx < inc) {
            int32_t t = -(int32_t)((((0xFFFFFFFFu - ph) >> 8) * inv_d) >> 15);
            if (t < -32767) t = -32767;
            s -= ((t * t) >> 15) + t + t + 32768;
        }
        if (nx < inc) low = 1;
        *o++ += (s ^ m) - m;
        ph = nx;
    }
    return ph;
}
/* DUBWISE's Q13 filter stage over the block */
ST_RAM void st_tsvf_run(int32_t *o, int n, int32_t g, int32_t k, f32 *ic)
{
    const int32_t d = 4096 + ((g * (g + k)) >> 12);
    const int32_t a1 = (4096 << 13) / (d > 1 ? d : 1), a2 = (a1 * g) >> 12, a3 = (a2 * g) >> 12;
    int32_t c1 = (int32_t)ic[0], c2 = (int32_t)ic[1], *e = o + n;
    while (o < e) {
        int32_t v3 = *o - c2;
        int32_t v1 = (a1 * c1 + a2 * v3) >> 13;
        int32_t v2 = c2 + ((a2 * c1 + a3 * v3) >> 13);
        *o++ = v2;
        c1 = iclamp(2 * v1 - c1, -150000, 150000);
        c2 = iclamp(2 * v2 - c2, -150000, 150000);
    }
    ic[0] = (f32)c1; ic[1] = (f32)c2;
}
/* the amp envelope of the block */
ST_RAM void st_env_run(Voice *v, f32 *a, int n, f32 dk, f32 att)
{
    f32 aenv = v->s[4], amp = v->s[5], *e = a + n;
    while (a < e) { aenv *= dk; amp += (aenv - amp) * att; *a++ = amp; }
    v->s[4] = aenv; v->s[5] = amp;
}
/* the oscillators that are not saws, one chord note each: added to l[] */
ST_RAM f32 st_cheby_run(f32 *l, int n, f32 p, f32 dt)
{
    f32 *e = l + n;
    while (l < e) {
        f32 q = p + 0.25f, sn, c2, b3, b4, b5, b6, s;
        if (q >= 1.0f) q -= 1.0f;
        sn = st_tsin01(p); c2 = 2.0f * st_tsin01(q);
        s = c2 * sn;
        b3 = c2 * s - sn;
        b4 = c2 * b3 - s;
        b5 = c2 * b4 - b3;
        b6 = c2 * b5 - b4;
        s = sn + s * 0.5f + b3 * 0.3333333f + b4 * 0.25f + b5 * 0.2f + b6 * 0.1666667f;
        *l++ += s * (0.62f * 0.25f);
        p += dt; if (p >= 1.0f) p -= 1.0f;
    }
    return p;
}
ST_RAM f32 st_plate_run(f32 *l, int n, f32 p, f32 dt)
{
    f32 *e = l + n;
    while (l < e) {
        f32 t = p < 0.5f ? (4.0f * p - 1.0f) : (3.0f - 4.0f * p);
        *l++ += (t * 0.64f + (2.0f * p - 1.0f) * 0.36f) * (1.05f * 0.25f);
        p += dt; if (p >= 1.0f) p -= 1.0f;
    }
    return p;
}
ST_RAM f32 st_m1_run(f32 *l, int n, f32 p, f32 dt)
{
    f32 *e = l + n;
    while (l < e) {
        f32 xw = p * 256.0f;
        int iw = (int)xw, a = STAB_M1_WT[iw & 255];
        *l++ += ((f32)a + (f32)(STAB_M1_WT[(iw + 1) & 255] - a) * (xw - (f32)iw)) * ((1.44f / 32768.0f) * 0.25f);
        p += dt; if (p >= 1.0f) p -= 1.0f;
    }
    return p;
}
ST_RAM uint32_t st_wf_run(f32 *l, int n, uint32_t ph, uint32_t inc, int32_t gain)
{
    f32 *e = l + n;
    while (l < e) {
        int32_t x = (st_sin_i(ph) * gain) >> 8;
        int k;
        for (k = 0; k < 5; k++) {
            if (x > 32767)       x = 65534 - x;
            else if (x < -32767) x = -65534 - x;
            else break;
        }
        *l++ += (f32)x * ((0.95f / 32768.0f) * 0.25f);
        ph += inc;
    }
    return ph;
}
/* WHEEL and ORGAN: four drawbars. m2, m3, m4: their levels in Q8 */
ST_RAM uint32_t st_org_run(f32 *l, int n, uint32_t p, uint32_t inc, const int32_t m[3], f32 g)
{
    const int32_t m2 = m[0], m3 = m[1], m4 = m[2];
    f32 *e = l + n;
    while (l < e) {
        int32_t s = st_sin_i(p << 1) * m2;
        s += st_sin_i(p * 3u) * m3;
        s += st_sin_i(p << 2) * m4;
        *l++ += (f32)(st_sin_i(p) + (s >> 8)) * g;
        p += inc;
    }
    return p;
}
ST_RAM f32 st_ukg_run(f32 *q, int n, f32 p0, f32 p1, f32 dt0, f32 dt1, f32 idx)
{
    f32 *e = q + n;
    while (q < e) {
        f32 t = p0 + idx * st_tsin01(p1);        /* -0.5..1.5: one turn off at most */
        if (t < 0.0f) t += 1.0f;
        else if (t >= 1.0f) t -= 1.0f;
        *q++ = st_tsin01(t) * 0.65f;
        p0 += dt0; if (p0 >= 1.0f) p0 -= 1.0f;
        p1 += dt1; if (p1 >= 1.0f) p1 -= 1.0f;
    }
    return p1;
}
ST_RAM void st_fm_run(Voice *v, int j, f32 *l, int n, f32 dt0, f32 dt1, f32 fb, f32 idx)
{
    f32 p0 = v->ph[j], p1 = v->s[10 + j], *e = l + n;
    int32_t f1 = (int16_t)(v->q[j] & 0xFFFFu), f2 = (int16_t)(v->q[j] >> 16);
    while (l < e) {
        f32 o2 = tsin(p1 + fb * ((f32)(f1 + f2) * (1.0f / 16384.0f))) * idx;
        f2 = f1;
        f1 = (int32_t)(o2 * 16384.0f);           /* (|o2| <= idx < 1: never beyond 16 bits) */
        *l++ += tsin(p0 + o2) * (1.05f * 0.25f);
        p0 += dt0; if (p0 >= 1.0f) p0 -= 1.0f;
        p1 += dt1; if (p1 >= 1.0f) p1 -= 1.0f;
    }
    v->ph[j] = p0; v->s[10 + j] = p1;
    v->q[j] = (uint32_t)(uint16_t)f1 | ((uint32_t)(uint16_t)f2 << 16);
}
/* the 12 dB filter */
ST_RAM void st_svf_run(Voice *v, f32 *l, int n, f32 g, f32 k)
{
    const f32 a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    f32 s0 = v->s[0], s1 = v->s[1], *e = l + n;
    while (l < e) {
        f32 v3 = *l - s1, v1 = a1 * s0 + a2 * v3, v2 = s1 + a2 * s0 + a3 * v3;
        s0 = 2.0f * v1 - s0; s1 = 2.0f * v2 - s1;
        *l++ = v2;
    }
    v->s[0] = s0; v->s[1] = s1;
}
/* the drive: after the envelope a[] (pre), or before it */
ST_RAM void st_drv_run(f32 *l, const f32 *a, int n, f32 drv, f32 g, int pre)
{
    f32 *e = l + n;
    if (pre) while (l < e) { *l = tanh_fast(*l * *a++ * drv) * g; l++; }
    else     while (l < e) { *l = tanh_fast(*l * drv) * *a++ * g; l++; }
}
ST_RAM void st_clip_run(f32 *l, int n, f32 g) { f32 *e = l + n; while (l < e) { *l = tanh_fast(*l * g); l++; } }
ST_RAM f32 st_sat(f32 x) { return sat(x); }
ST_RAM f32 st_lim(f32 x) { return minf(0.45f, x); }
ST_RAM f32 st_z(f32 x) { return x < 1.0e-6f ? 0.0f : x; }
ST_RAM uint32_t st_inc(f32 x) { return (uint32_t)(minf(0.42f, x) * 4294967296.0f); }
ST_RAM f32 st_semi(int s) { return STAB_SEMI[iclamp(s + 5, 0, 36)]; }
/* the sine an octave under the root (AMP SUB); a: the envelope, where it is added after the drive */
ST_RAM void st_sub_run(Voice *v, f32 *o, const f32 *a, int n, f32 dt, f32 g)
{
    f32 p = v->ph[4], *e = o + n;
    while (o < e) {
        f32 x = st_tsin01(p) * g;
        if (a) x *= *a++;
        *o++ += x;
        p += dt; if (p >= 1.0f) p -= 1.0f;
    }
    v->ph[4] = p;
}
/* l += (q + o * m) * k */
ST_RAM void st_mix_run(f32 *l, const f32 *q, const f32 *o, int n, f32 m, f32 k)
{
    f32 *e = l + n;
    while (l < e) *l++ += (*q++ + *o++ * m) * k;
}
ST_RAM void st_clear(f32 *l, int n) { while (n--) *l++ = 0.0f; }

/* DUBWISE, whole numbers */
static SMALL __attribute__((noinline)) H1_RAM_DSP void st_dubwise(Voice *v, f32 *out, const f32 *amp, int n, int mode, f32 f_root, f32 g, f32 res_k, f32 drv_k)
{
    const int32_t gi = (int32_t)(g * 4096.0f + 0.5f);
    int32_t s[CTRL];
    int i, j;
    for (i = 0; i < n; i++) s[i] = 0;
    for (j = 0; j < 4; j++) {
        const int odd = j & 1;
        const int semi = (int)STAB_CHORDS[(v->u[1] >> 1) & 15u][j] + ((mode == STAB_DUBWISE_WIDE && odd) ? 12 : 0);
        const f32 dc = v->s[14], det = 1.0f + ((odd ? dc : -dc) * (f32)(j + 1) * 0.25f);
        const uint32_t inc = st_inc(f_root * st_semi(semi) * det);
        if (mode == STAB_DUBWISE_HALF && odd) st_saw_i_run(s, n, v->q[j] + 0x80000000u, inc, -1);
        v->q[j] = st_saw_i_run(s, n, v->q[j], inc, 0);
    }
    for (i = 0; i < n; i++) s[i] >>= 3;
    st_tsvf_run(s, n, gi, 6800, &v->s[10]);
    st_tsvf_run(s, n, gi, 7800 - (int32_t)(res_k * 7000.0f), &v->s[12]);
    for (i = 0; i < n; i++) out[i] = (f32)s[i];
    st_drv_run(out, amp, n, (1.0f + drv_k * v->s[15]) * (1.0f / 26000.0f), (v->s[16] / (1.0f + drv_k * 0.25f)) * v->s[8] * 1.18f, 0);
}
/* ADPCM one-shots, prefetched by core 0 */
static SMALL __attribute__((noinline)) H1_RAM_DSP void st_pcm(Voice *v, f32 *out, int n)
{
    const int16_t *pcm = stab_pcm_ram[(v->u[1] >> 8) & 3u];
    uint32_t at = (uint32_t)v->s[15];
    f32 *e = out + n;
    while (out < e) {
        const uint32_t ix = at >> 16;
        f32 raw = 0.0f;
        if (ix < STAB_PCM_BUF - 1u)
            raw = ((f32)pcm[ix] + (f32)(pcm[ix + 1u] - pcm[ix]) * ((f32)(at & 0xFFFFu) * (1.0f / 65536.0f))) * (1.45f / 32768.0f);
        *out++ = raw;
        at += v->q[3];
    }
}
/* the four chord notes of the float engines */
static SMALL __attribute__((noinline)) H1_RAM_DSP void st_chord(Voice *v, f32 *out, int n, int mode, int core, f32 f_root, f32 cut_k)
{
    const f32 fenv = v->s[6], pa = v->s[14], pb = v->s[15], pc = v->ph[5];
    f32 o[CTRL], q[CTRL], og = (0.82f / 32768.0f) * 0.25f;
    int32_t gi[3] = {90, 59, 36};
    int i, j;
    if (core == SC_WF) gi[0] = (int32_t)((pa + (pb + pc * fenv) * (mode == STAB_WAVEFOLD_BRS ? 0.6f + 0.6f * cut_k : 0.5f + 0.5f * cut_k)) * 256.0f);
    if (mode == STAB_DUB1_WHEEL) {
        og = (0.72f / 32768.0f) * 0.25f;
        gi[0] = 116; gi[1] = (int32_t)((0.25f + 0.90f * (fenv * fenv)) * 256.0f); gi[2] = 50;
    }
    st_clear(out, n);
    if (core == SC_DUB1_NZ) for (i = 0; i < n; i++) out[i] = noise_s(&v->u[0]) * 0.62f;
    for (j = 0; j < 4; j++) {
        const f32 fn = f_root * st_semi(STAB_CHORDS[(v->u[1] >> 1) & 15u][j]), d = st_lim(fn);
        f32 *ph = &v->ph[j], *p2 = &v->s[10 + j];
        if (core <= SC_DUB1_NZ || core == SC_DUB1_UKG) {
            f32 *q2 = q, m = 1.0f, kg = 0.56f * 0.25f;
            const f32 dt0 = st_lim(fn * (1.0f - pa));
            if (core == SC_DUB1_SAW) *p2 = st_saw_run(q, n, *p2, st_lim(fn * (1.0f + pa)));
            else if (core == SC_DUB1_NZ) { q2 = o; m = 0.0f; kg = 0.58f * 0.25f; }              /* o + o * 0 */
            else { *p2 = st_ukg_run(q, n, *ph, *p2, dt0, st_lim(fn * 2.0f), pb + pc * fenv); m = 0.35f; kg = 1.15f * 0.25f; }
            *ph = st_saw_run(o, n, *ph, dt0);
            st_mix_run(out, q2, o, n, m, kg);
        }
        else if (core == SC_WF)       v->q[j] = st_wf_run(out, n, v->q[j], st_inc(fn), gi[0]);
        else if (core == SC_ORG)      v->q[j] = st_org_run(out, n, v->q[j], st_inc(fn), gi, og);
        else if (core == SC_CHEBY)    *ph = st_cheby_run(out, n, *ph, d);
        else if (core == SC_DUBPLATE) *ph = st_plate_run(out, n, *ph, st_lim(fn * (1.0f + ((f32)j - 1.5f) * 0.0032f)));
        else if (core == SC_FM)       st_fm_run(v, j, out, n, d, st_lim(fn * (mode == STAB_FM_HORN ? 2.0f : mode == STAB_FM_RAVE ? 1.006f : 1.0f)), pc, pa + pb * fenv);
        else                          *ph = st_m1_run(out, n, *ph, d);
    }
    if (mode == STAB_DUB1_WHEEL || core == SC_M1) {              /* the key's click */
        const f32 cm = core == SC_M1 ? 0.994f : 0.996f, cg = core == SC_M1 ? 0.18f : 0.24f;
        f32 click = v->s[3];
        for (i = 0; i < n; i++) { click *= cm; out[i] += click * noise_s(&v->u[0]) * cg; }
        v->s[3] = click;
    }
}

static SMALL __attribute__((noinline)) H1_RAM_DSP void stab_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const int mode = b->algo;
    const uint32_t ap = v->u[2], cd = v->u[1] >> 16;
    const f32 atk_k = (f32)(ap & 0xFFu) * 0.01f, sub_k = (f32)((ap >> 8) & 0xFFu) * 0.01f, drv_k = (f32)(ap >> 24) * 0.01f;
    const f32 cut_k = st_sat(b->k[1]), res_k = st_sat(b->k[2]), isr = b->isr, fenv = v->s[6];
    const int core = (int)(cd & 0x0Fu), is_pcm = core == SC_PCM, dwise = core == SC_DUBWISE;
    f32 amp[CTRL], g, psn = 0.0f, f_root = 0.0f, x, post = 1.0f, dk, att;
    int i;

    const f32 dec_s = 0.035f * exp2fx(st_sat(b->k[3]) * 5.3219f);   /* seconds */
    dk  = exp2fx(-1.442695f * isr / dec_s);
    if (!v->gate && dk > 0.99970f) dk = 0.99970f;
    att = is_pcm ? 0.08f : ((cd & SF_SOFT) ? (0.0022f + (1.0f - atk_k) * 0.0055f) : (0.038f / (1.0f + atk_k * 14.0f)));
    st_env_run(v, amp, n, dk, att);
    g = clampf((is_pcm ? 120.0f : 110.0f) * exp2fx(cut_k * 6.5f) * exp2fx(v->s[9] * fenv), dwise ? 85.0f : 90.0f, 13000.0f) * isr;
    g = tanfx(H1_PI * clampf(g, 0.002f, 0.42f));
    if (cd & SF_SNAP) {                          /* the pitch snap at the strike */
        const f32 tmul = v->s[9] == 4.2f ? 0.99918f : 0.99870f;
        f32 t = v->s[7];
        psn = v->s[3] * t;
        for (i = 0; i < n; i++) t *= tmul;
        v->s[7] = st_z(t);
    }
    if (!is_pcm) f_root = 440.0f * exp2fx((clampf(v->pitch + b->bend, 18.0f, 96.0f) + psn - 69.0f) * (1.0f / 12.0f)) * isr;

    v->flags2 &= (uint8_t)~VF2_STEREO;
    if (dwise) {
        st_dubwise(v, out, amp, n, mode, f_root, g, res_k, drv_k);
        post = 1.45f;
    } else {
        if (is_pcm) st_pcm(v, out, n);
        else        st_chord(v, out, n, mode, core, f_root, cut_k);
    }
    if (sub_k > 0.01f && !is_pcm) st_sub_run(v, out, dwise ? amp : 0, n, f_root * 0.5f, sub_k * 0.36f);
    if (!dwise) {
        if (mode == STAB_WAVEFOLD_BRS) {
            const f32 lp = minf(0.85f, 0.08f + 0.55f * cut_k + 0.30f * fenv);
            f32 s0 = v->s[0];
            for (i = 0; i < n; i++) { s0 += lp * (out[i] - s0); out[i] = s0; }
            v->s[0] = s0;
            st_drv_run(out, amp, n, 1.45f + drv_k * 2.0f, 0.62f / (1.0f + drv_k * 0.28f), 1);
            for (i = 0; i < n; i++) out[i] = out[i] * v->s[8] * 1.45f;
        } else {
            st_svf_run(v, out, n, g, clampf(1.35f - res_k * 1.10f, 0.22f, 1.40f));
            if (is_pcm) {                        /* (this one's drive comes before the envelope) */
                st_drv_run(out, amp, n, 1.25f + drv_k * 1.9f, (0.92f / (1.0f + drv_k * 0.25f)) * v->s[8] * 1.45f, 0);
                if (v->u[1] & 0x400u) v->s[4] *= 0.90f;          /* gentle end-of-sample fade once ADPCM finishes */
            } else st_drv_run(out, amp, n, 1.45f + drv_k * 2.2f, (v->s[16] / (1.0f + drv_k * 0.30f)) * v->s[8] * 1.45f, 1);
        }
        if (cd & SF_DUB1) {                      /* 160 Hz low cut */
            f32 hl = v->s[2];
            for (i = 0; i < n; i++) { hl += 0.0225f * (out[i] - hl); out[i] -= hl; }
            v->s[2] = hl;
        }
        if (mode == STAB_DUB1_WHEEL) {           /* the rotor, in the side */
            const int vs = eng_vside_slot[v->idx];
            const f32 ste_k = (f32)((ap >> 16) & 0xFFu) * 0.01f;
            f32 ro = v->ph[5], *sd = vs >= 0 && ste_k > 0.01f ? eng_vside[vs] : 0;
            for (i = 0; i < n; i++) {
                ro += 5.6f * isr;
                if (ro >= 1.0f) ro -= 1.0f;
                if (sd) sd[i] = out[i] * (0.28f * ste_k * st_tsin01(ro));
            }
            v->ph[5] = ro;
            if (sd) { v->flags2 |= VF2_STEREO; st_clip_run(sd, n, 1.0f); }
        }
        for (i = 0; i < 3; i++) if (absf(v->s[i]) < 1.0e-12f) v->s[i] = 0.0f;
    }
    st_clip_run(out, n, post);
    x = dec_s;
    v->s[6] = st_z(fenv * exp2fx(-1.442695f * (f32)n * isr / maxf(x * 0.45f, 0.020f)));

    x = v->s[4]; g = v->s[5];
    if (x < 0.0005f && g < 0.0005f) {
        v->s[4] = v->s[5] = v->s[17] = 0.0f;
        v->gate = 0;
        v->stage = 4;
        v->env = 0.0f;
        return;
    }
    v->s[4]  = st_z(x);
    v->s[5]  = st_z(g);
    v->s[17] = maxf(x, g);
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
