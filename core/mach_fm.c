/* SPDX-License-Identifier: GPL-3.0-only
 * M12: FM-4BOB — 4-Operator Digitone x TX81Z FM Synthesizer (core/mach_fm.c).
 *
 * 16 Presets:
 *   0 LATELY BASS  | 1 M1 ORG BASS | 2 UKG DONK    | 3 FM SUB GRIT
 *   4 FM RHODES    | 5 DX GLASS    | 6 FM WURLI    | 7 M1 PIANO
 *   8 CLAVINET     | 9 GLASS BELL  | 10 FM MARIMBA | 11 METAL PLCK
 *   12 ACID FM     | 13 METAL LEAD | 14 DUB FM STB | 15 2-STEP SUB
 *
 * Controls:
 *   SRC: K1 RATIO (11-step Harmonic Snap Morph, center 50 = PRESET),
 *        K2 DEPTH (0..180% mod index), K3 M.DEC (0.25x..2.5x mod decay), K4 FDBK (TX81Z op-4 feedback)
 *   AMP: K1 ATK, K2 DEC (carrier decay scale), K3 REL, K4 DRIVE
 *
 * High-Note Grit Policy (LOCKED Mode B):
 *   Raw TX81Z grit everywhere — un-tapered high ratios + crisp 1-sample feedback aliasing bite
 *   (dial back K4 FDBK whenever cleaner tone is wanted).
 *
 * Voice scratch layout (0 B extra per-voice SRAM for all 1v/3v presets):
 *   ph[0..3]   : 4 operator phases (turns 0..1)
 *   ph[4]      : stereo autopan LFO phase
 *   ph[5]      : pitch-snap envelope (1 -> 0 for 2-STEP SUB punch)
 *   s[0..3]    : 4 operator envelope levels e0..e3 (1 -> sus)
 *   s[4..7]    : 4 operator sustain floors sus0..sus3
 *   s[8..11]   : 4 operator base levels lvl0..lvl3
 *   s[12..13]  : 2-pole post-FM SVF state (ic1, ic2)
 *   s[14]      : op-4 1-sample feedback state (prev3)
 *   s[15]      : attack ramp (0 -> 1)
 *   s[16]      : carrier release envelope (1 -> 0 after gate lifts)
 *   s[17]      : live amplitude readout for eng_voice_level()
 *   u[0]       : [alg:3 | wf0:2 | wf1:2 | wf2:2 | wf3:2 | chord:1 | psnap:1 | trem:7 | cut:6 | res:6]
 *   u[1]       : [fb:8 | dec0:6 | dec1:6 | dec2:6 | dec3:6]
 *   u[2]       : live AMP strip [atk | dec<<8 | rel<<16 | drv<<24] packed by Core-0 voice_ready()
 *   q[0..3]    : 4 operator base ratios in Q12 (ratio * 4096) */
#include "mach_fm.h"
#include "dsp.h"

/* Flags inside FmPreset.flags */
#define FMF_POLY3  (1u << 0)
#define FMF_CHORD  (1u << 1)
#define FMF_PSNAP  (1u << 2)
#define FMF_LEGATO (1u << 3)

typedef struct FmPreset {
    const char *name;
    uint8_t alg;             /* 0..7 */
    uint8_t flags;           /* FMF_* */
    uint8_t wfs;             /* wf0 | (wf1<<2) | (wf2<<4) | (wf3<<6) */
    uint8_t fb;              /* 0..255 -> 0.0..1.0 base feedback */
    uint8_t cut;             /* 0..63  -> post-FM SVF cutoff */
    uint8_t res;             /* 0..63  -> post-FM SVF resonance */
    uint8_t trem;            /* 0..127 -> Mid/Side autopan depth */
    uint8_t cost;            /* Core CPU% estimate */
    uint8_t def_src[4];      /* default SRC K1..K4 */
    uint8_t def_amp[4];      /* default AMP ATK, DEC, REL, DRIVE */
    uint16_t ratio_q8[4];    /* operator frequency ratios in Q8 (1.0 = 256) */
    uint8_t lvl_q6[4];       /* operator levels in Q6 (1.0 = 64, up to 3.98) */
    uint8_t dec_u6[4];       /* operator decays 0..63 log-mapped 0.020s..2.00s */
    uint8_t sus_pct[4];      /* operator sustain 0..100% */
} FmPreset;

#define WF_PACK(w0, w1, w2, w3) ((uint8_t)(((w0)&3u) | (((w1)&3u)<<2) | (((w2)&3u)<<4) | (((w3)&3u)<<6)))
#define RQ8(x)  ((uint16_t)((x) * 256.0f + 0.5f))
#define LQ6(x)  ((uint8_t)((x) * 64.0f + 0.5f))
/* Log-encoded decay 0..63: t = 0.020 * 2^(d * (6.643856 / 63)) -> 0.020s .. 2.00s */
#define DU6(s)  ((uint8_t)(s))

/* 16 Locked Presets in XIP .rodata (read ONLY on Core 0!) — 1:1 Audition HTML Parity
 * def_src = {RATIO=50 (1.00x PRESET), DEPTH=50 (1.00x preset depth), M.DEC=50 (1.00x preset decay), FDBK=demo fb%}
 * def_amp = {ATK, DEC=50 (1.00x preset carrier decay), REL, DRIVE=demo drive%} */
static const FmPreset FM_PRESETS[FM_COUNT] = {
    /* 0: LATELY BASS (1v MONO, ALG2 2x2, TX81Z W0/W1/W0/W3) */
    { "LATELY BASS", 1, 0, WF_PACK(0,1,0,3), 107, 49, 11, 0, 9,
      {50, 50, 50, 42}, {0, 50, 22, 30},
      {RQ8(1.0f), RQ8(2.0f), RQ8(1.0f), RQ8(1.0f)},
      {LQ6(1.00f), LQ6(1.45f), LQ6(0.75f), LQ6(1.15f)},
      {DU6(42), DU6(28), DU6(39), DU6(23)}, {35, 10, 25, 5} },

    /* 1: M1 ORG BASS (1v MONO, ALG5 1+3CAR, hollow UKG click) */
    { "M1 ORG BASS", 4, 0, WF_PACK(0,0,0,1), 46, 45, 9, 0, 9,
      {50, 50, 50, 18}, {0, 50, 20, 25},
      {RQ8(1.0f), RQ8(2.0f), RQ8(3.0f), RQ8(4.0f)},
      {LQ6(1.00f), LQ6(0.65f), LQ6(0.38f), LQ6(0.95f)},
      {DU6(38), DU6(26), DU6(20), DU6(15)}, {22, 5, 0, 0} },

    /* 2: UKG DONK (1v MONO, ALG3 3->1, 3:1 bassline knock) */
    { "UKG DONK", 2, 0, WF_PACK(0,0,1,0), 56, 50, 18, 0, 9,
      {50, 50, 50, 22}, {0, 50, 18, 32},
      {RQ8(1.0f), RQ8(3.0f), RQ8(2.0f), RQ8(5.0f)},
      {LQ6(1.00f), LQ6(1.80f), LQ6(0.75f), LQ6(0.55f)},
      {DU6(35), DU6(19), DU6(23), DU6(12)}, {12, 0, 0, 0} },

    /* 3: FM SUB GRIT (1v MONO, ALG2 2x2, clean sub + 3:1 growl) */
    { "FM SUB GRIT", 1, 0, WF_PACK(0,0,0,2), 140, 39, 20, 0, 9,
      {50, 50, 50, 55}, {0, 50, 24, 48},
      {RQ8(0.5f), RQ8(1.0f), RQ8(1.0f), RQ8(3.0f)},
      {LQ6(1.00f), LQ6(0.55f), LQ6(0.65f), LQ6(1.65f)},
      {DU6(48), DU6(39), DU6(43), DU6(36)}, {65, 25, 30, 20} },

    /* 4: FM RHODES (3v POLY, ALG2 2x2, 14:1 tine + stereo autopan) */
    { "FM RHODES", 1, FMF_POLY3, WF_PACK(0,0,0,0), 56, 47, 8, 53, 10,
      {50, 50, 50, 22}, {2, 50, 36, 26},
      {RQ8(1.0f), RQ8(1.0f), RQ8(1.0f), RQ8(14.0f)},
      {LQ6(1.00f), LQ6(0.72f), LQ6(0.45f), LQ6(0.92f)},
      {DU6(58), DU6(43), DU6(53), DU6(27)}, {18, 8, 5, 0} },

    /* 5: DX GLASS (3v POLY, ALG2 2x2, crystalline 14:1 DX EP + autopan) */
    { "DX GLASS", 1, FMF_POLY3, WF_PACK(0,0,0,0), 31, 58, 5, 23, 10,
      {50, 50, 50, 12}, {2, 50, 42, 10},
      {RQ8(1.0f), RQ8(1.0f), RQ8(1.0f), RQ8(14.0f)},
      {LQ6(0.95f), LQ6(0.50f), LQ6(0.75f), LQ6(1.55f)},
      {DU6(59), DU6(42), DU6(57), DU6(39)}, {15, 5, 10, 2} },

    /* 6: FM WURLI (3v POLY, ALG2 2x2, barky 2:1/3:1 reed + fast autopan) */
    { "FM WURLI", 1, FMF_POLY3, WF_PACK(0,1,0,0), 92, 44, 11, 70, 10,
      {50, 50, 50, 36}, {2, 50, 30, 42},
      {RQ8(1.0f), RQ8(2.0f), RQ8(1.0f), RQ8(3.0f)},
      {LQ6(1.00f), LQ6(0.95f), LQ6(0.55f), LQ6(0.85f)},
      {DU6(53), DU6(36), DU6(49), DU6(30)}, {12, 5, 5, 0} },

    /* 7: M1 PIANO (3v POLY, ALG7 2+2 FB, bright '90s house hammer) */
    { "M1 PIANO", 6, FMF_POLY3, WF_PACK(0,1,0,2), 107, 55, 8, 0, 10,
      {50, 50, 50, 42}, {0, 50, 32, 24},
      {RQ8(1.0f), RQ8(2.0f), RQ8(3.0f), RQ8(4.0f)},
      {LQ6(1.00f), LQ6(0.65f), LQ6(1.35f), LQ6(1.10f)},
      {DU6(50), DU6(43), DU6(28), DU6(24)}, {8, 4, 0, 0} },

    /* 8: CLAVINET (3v POLY, ALG4 Y-STACK, TX81Z W3 funk snap) */
    { "CLAVINET", 3, FMF_POLY3, WF_PACK(0,3,1,2), 138, 53, 15, 0, 10,
      {50, 50, 50, 54}, {0, 50, 20, 35},
      {RQ8(1.0f), RQ8(2.0f), RQ8(3.0f), RQ8(1.0f)},
      {LQ6(1.00f), LQ6(1.45f), LQ6(0.95f), LQ6(0.90f)},
      {DU6(40), DU6(26), DU6(22), DU6(19)}, {0, 0, 0, 0} },

    /* 9: GLASS BELL (3v POLY, ALG2 2x2, 1:3.5:5.17 inharmonic shimmer) */
    { "GLASS BELL", 1, FMF_POLY3, WF_PACK(0,0,0,0), 36, 59, 6, 0, 10,
      {50, 50, 50, 14}, {0, 50, 56, 8},
      {RQ8(1.0f), RQ8(3.5f), RQ8(2.0f), RQ8(5.17f)},
      {LQ6(0.95f), LQ6(1.35f), LQ6(0.65f), LQ6(1.25f)},
      {DU6(62), DU6(52), DU6(59), DU6(46)}, {0, 0, 0, 0} },

    /* 10: FM MARIMBA (3v POLY, ALG3 3->1, woody 4:1/10:1 mallet knock) */
    { "FM MARIMBA", 2, FMF_POLY3, WF_PACK(0,0,0,1), 20, 49, 9, 0, 10,
      {50, 50, 50, 8}, {0, 50, 26, 12},
      {RQ8(1.0f), RQ8(4.0f), RQ8(10.0f), RQ8(3.98f)},
      {LQ6(1.00f), LQ6(1.25f), LQ6(0.65f), LQ6(0.45f)},
      {DU6(42), DU6(11), DU6(3), DU6(19)}, {0, 0, 0, 0} },

    /* 11: METAL PLCK (3v POLY, ALG4 Y-STACK, IDM 1:2.76:6.24 pluck) */
    { "METAL PLCK", 3, FMF_POLY3, WF_PACK(0,2,0,1), 87, 52, 19, 0, 10,
      {50, 50, 50, 34}, {0, 50, 28, 22},
      {RQ8(1.0f), RQ8(2.76f), RQ8(6.24f), RQ8(1.5f)},
      {LQ6(1.00f), LQ6(1.45f), LQ6(1.15f), LQ6(0.85f)},
      {DU6(44), DU6(28), DU6(24), DU6(22)}, {0, 0, 0, 0} },

    /* 12: ACID FM (1v MONO/LEGATO, ALG1 SERIAL, locked V1 raw edge) */
    { "ACID FM", 0, FMF_LEGATO, WF_PACK(0,2,1,3), 173, 37, 39, 0, 10,
      {50, 50, 50, 68}, {0, 50, 22, 55},
      {RQ8(1.0f), RQ8(2.0f), RQ8(1.0f), RQ8(3.0f)},
      {LQ6(1.00f), LQ6(1.55f), LQ6(1.20f), LQ6(1.35f)},
      {DU6(46), DU6(34), DU6(38), DU6(30)}, {35, 18, 12, 15} },

    /* 13: METAL LEAD (1v MONO/LEGATO, ALG4 Y-STACK, locked V1 clang) */
    { "METAL LEAD", 3, FMF_LEGATO, WF_PACK(0,2,3,2), 199, 47, 26, 0, 10,
      {50, 50, 50, 78}, {0, 50, 26, 62},
      {RQ8(1.0f), RQ8(1.5f), RQ8(3.5f), RQ8(2.0f)},
      {LQ6(1.00f), LQ6(1.65f), LQ6(1.30f), LQ6(1.45f)},
      {DU6(52), DU6(44), DU6(41), DU6(39)}, {45, 30, 22, 25} },

    /* 14: DUB FM STB (1v 4-NOTE MIN7 CHORD via FmChordState, ALG2 2x2) */
    { "DUB FM STB", 1, FMF_CHORD, WF_PACK(0,1,0,0), 77, 30, 29, 0, 19,
      {50, 50, 50, 30}, {2, 50, 32, 32},
      {RQ8(1.0f), RQ8(2.0f), RQ8(1.0f), RQ8(7.0f)},
      {LQ6(0.85f), LQ6(1.15f), LQ6(0.65f), LQ6(1.05f)},
      {DU6(44), DU6(33), DU6(42), DU6(27)}, {12, 4, 6, 0} },

    /* 15: 2-STEP SUB (LOCKED Slot #16 — Nick's 15D: 2-STEP SUB PLK!) */
    { "2-STEP SUB", 1, FMF_PSNAP, WF_PACK(0,0,0,1), 77, 40, 15, 0, 9,
      {50, 50, 50, 30}, {0, 50, 22, 36},
      {RQ8(0.5f), RQ8(1.0f), RQ8(1.0f), RQ8(5.0f)},
      {LQ6(1.10f), LQ6(0.45f), LQ6(0.55f), LQ6(1.60f)},
      {DU6(45), DU6(21), DU6(27), DU6(8)}, {42, 0, 2, 0} },
};

/* Unified 8-Algorithm Routing Masks in hot SRAM (32 B):
 * Operators evaluate 3 -> 2 -> 1 -> 0; bit k in m2/m1/m0 adds op k into phase mod; car_mask sums carriers. */
typedef struct FmAlgMask {
    uint8_t m2;      /* ops modulating op2 (bit 3) */
    uint8_t m1;      /* ops modulating op1 (bits 2,3) */
    uint8_t m0;      /* ops modulating op0 (bits 1,2,3) */
    uint8_t car;     /* carrier output bitmask (bits 0..3) */
} FmAlgMask;

static const FmAlgMask FM_ALG[8] H1_HOT = {
    { 0x08u, 0x04u, 0x02u, 0x01u }, /* 0: ALG1 SERIAL   (3->2->1->0, car 0)       */
    { 0x08u, 0x00u, 0x02u, 0x05u }, /* 1: ALG2 2x2 PAIR (3->2, 1->0, car 0,2)     */
    { 0x00u, 0x00u, 0x0Eu, 0x01u }, /* 2: ALG3 3->1     (1,2,3->0, car 0)         */
    { 0x00u, 0x0Cu, 0x02u, 0x01u }, /* 3: ALG4 Y-STACK  (2,3->1->0, car 0)        */
    { 0x08u, 0x08u, 0x08u, 0x07u }, /* 4: ALG5 1+3CAR   (3->0,1,2, car 0,1,2)     */
    { 0x08u, 0x00u, 0x00u, 0x07u }, /* 5: ALG6 DUAL+CAR (3->2, car 0,1,2)         */
    { 0x00u, 0x08u, 0x0Cu, 0x03u }, /* 6: ALG7 2+2 FB   (3->1, 2,3->0, car 0,1)   */
    { 0x00u, 0x00u, 0x00u, 0x0Fu }, /* 7: ALG8 4-CAR    (additive, car 0,1,2,3)   */
};

/* 11-step Harmonic Snap Morph multipliers for K1 RATIO (center idx 5 = 1.00x PRESET) */
#define FM_NRATIO 11
static const f32 FM_RATIO_MUL[FM_NRATIO] H1_HOT = {
    0.25f, 0.50f, 0.75f, 0.875f, 0.992f, 1.00f, 1.008f, 1.50f, 2.00f, 3.00f, 4.00f
};
static const char *const FM_RATIO_TXT[FM_NRATIO] = {
    "1/4X", "1/2X", "3/4X", "7/8X", "-DET", "PRESET", "+DET", "1.5X", "2X", "3X", "4X"
};
static const char *const FM_ALG_TXT[8] = {
    "ALG1 SERIAL", "ALG2 2X2", "ALG3 3-1", "ALG4 Y-STK",
    "ALG5 1+3C",   "ALG6 DUAL", "ALG7 2+2", "ALG8 4-CAR"
};

/* Minor-7th chord offsets + subtle detune for Preset 14 (DUB FM STB) in hot SRAM (20 B) */
static const int8_t FM_CHORD_NOTES[4] H1_HOT = { 0, 3, 7, 10 };
static const f32 FM_CHORD_DET[4] H1_HOT = { -0.05f, 0.04f, -0.03f, 0.06f };

/* Dedicated 2-slot 4-note chord state (256 B SRAM total) for Preset 14 DUB FM STB */
typedef struct FmChordState {
    f32 ph[4][4];        /* 4 chord tones x 4 operator phases (64 B) */
    f32 fb_prev[4];      /* 4 chord tones x 1-sample op-4 feedback (16 B) */
} FmChordState;

static FmChordState fm_ch[FM_CHORD_SLOTS];
static int8_t fm_ch_slot[NVOICE];        /* -1 = none, 0..1 = index into fm_ch[] */
static uint8_t fm_ch_inited;

SMALL static void fm_ch_ensure(void)
{
    if (!fm_ch_inited) {
        int i;
        for (i = 0; i < NVOICE; i++) fm_ch_slot[i] = -1;
        fm_ch_inited = 1u;
    }
}

SMALL static int fm_ch_alloc(int vi)
{
    int i, s;
    fm_ch_ensure();
    if (vi < 0 || vi >= NVOICE) return -1;
    if (fm_ch_slot[vi] >= 0) return fm_ch_slot[vi];
    for (s = 0; s < FM_CHORD_SLOTS; s++) {
        int used = 0;
        for (i = 0; i < NVOICE; i++)
            if (fm_ch_slot[i] == s) { used = 1; break; }
        if (!used) {
            fm_ch_slot[vi] = (int8_t)s;
            return s;
        }
    }
    /* Both slots busy: steal slot 0 cleanly */
    for (i = 0; i < NVOICE; i++)
        if (fm_ch_slot[i] == 0) fm_ch_slot[i] = -1;
    fm_ch_slot[vi] = 0;
    return 0;
}

SMALL void fm_leave(int vi)
{
    fm_ch_ensure();
    if (vi >= 0 && vi < NVOICE) fm_ch_slot[vi] = -1;
}

SMALL void fm_panic(void)
{
    int i;
    for (i = 0; i < NVOICE; i++) fm_ch_slot[i] = -1;
    fm_ch_inited = 1u;
}

SMALL static int fm_ratio_idx(int v)
{
    int c = (iclamp(v, 0, 100) * FM_NRATIO) / 101;
    return iclamp(c, 0, FM_NRATIO - 1);
}

SMALL static int fm_ratio_knob(int c)
{
    c = iclamp(c, 0, FM_NRATIO - 1);
    return c * 10; /* 0, 10, 20, 30, 40, 50 (=PRESET), 60, 70, 80, 90, 100 */
}

SMALL const char *fm_name(int algo)
{
    return FM_PRESETS[(uint32_t)algo < FM_COUNT ? algo : 0].name;
}

SMALL const char *fm_src_text(int algo, int k, int v)
{
    (void)algo;
    if (k == 0) return FM_RATIO_TXT[fm_ratio_idx(v)];
    return "";
}

SMALL int fm_src_turn(int algo, int k, int v, int d)
{
    (void)algo;
    if (k != 0) return -1;
    return fm_ratio_knob(iclamp(fm_ratio_idx(v) + (d > 0) - (d < 0), 0, FM_NRATIO - 1));
}

SMALL void fm_strip(TrackStrip *ts, int algo)
{
    const FmPreset *p = &FM_PRESETS[(uint32_t)algo < FM_COUNT ? algo : 0];
    int k;
    for (k = 0; k < 4; k++) {
        ts->src[k] = p->def_src[k];
        ts->amp[k] = p->def_amp[k];
    }
}

SMALL int fm_is_poly(int algo)
{
    return (FM_PRESETS[(uint32_t)algo < FM_COUNT ? algo : 0].flags & FMF_POLY3) != 0u;
}

SMALL int fm_is_chord(int algo)
{
    return (FM_PRESETS[(uint32_t)algo < FM_COUNT ? algo : 0].flags & FMF_CHORD) != 0u;
}

SMALL int fm_alg_of(int algo)
{
    return (int)FM_PRESETS[(uint32_t)algo < FM_COUNT ? algo : 0].alg;
}

SMALL const char *fm_alg_name(int alg)
{
    return FM_ALG_TXT[(uint32_t)alg < 8u ? alg : 0];
}

SMALL uint8_t fm_cost(int algo)
{
    return FM_PRESETS[(uint32_t)algo < FM_COUNT ? algo : 0].cost;
}

SMALL f32 fm_level(const Voice *v)
{
    return v->s[17];
}

/* Core-0 note setup: unpacks XIP .rodata preset into Voice RAM so Core 2 does ZERO Flash reads */
SMALL static void fm_note(Voice *v, const Blk *b)
{
    const FmPreset *p = &FM_PRESETS[(uint32_t)b->algo < FM_COUNT ? b->algo : 0];
    int chord = (p->flags & FMF_CHORD) != 0u;
    int psnap = (p->flags & FMF_PSNAP) != 0u;
    int j;

    for (j = 0; j < 4; j++) {
        v->ph[j] = 0.0f;
        v->s[j] = 1.0f;                                      /* op envelope e0..e3 */
        v->s[4 + j] = (f32)p->sus_pct[j] * 0.01f;            /* op sustain floor */
        v->s[8 + j] = (f32)p->lvl_q6[j] * (1.0f / 64.0f);    /* op base level */
        v->q[j] = (uint32_t)p->ratio_q8[j] << 4;             /* Q8 -> Q12 */
    }
    v->ph[4] = v->r1;                                        /* stereo autopan LFO phase */
    v->ph[5] = psnap ? 1.0f : 0.0f;                          /* pitch-snap env */
    v->s[12] = 0.0f;                                         /* SVF ic1 */
    v->s[13] = 0.0f;                                         /* SVF ic2 */
    v->s[14] = 0.0f;                                         /* op-4 1-sample feedback */
    v->s[15] = 0.0f;                                         /* attack ramp */
    v->s[16] = 1.0f;                                         /* release envelope */
    v->s[17] = 1.0f;                                         /* live readout */

    v->u[0] = ((uint32_t)(p->alg & 7u))
            | ((uint32_t)p->wfs << 3)
            | ((uint32_t)(chord ? 1u : 0u) << 11)
            | ((uint32_t)(psnap ? 1u : 0u) << 12)
            | ((uint32_t)(p->trem & 0x7Fu) << 13)
            | ((uint32_t)(p->cut & 0x3Fu) << 20)
            | ((uint32_t)(p->res & 0x3Fu) << 26);

    v->u[1] = ((uint32_t)p->fb)
            | ((uint32_t)(p->dec_u6[0] & 0x3Fu) << 8)
            | ((uint32_t)(p->dec_u6[1] & 0x3Fu) << 14)
            | ((uint32_t)(p->dec_u6[2] & 0x3Fu) << 20)
            | ((uint32_t)(p->dec_u6[3] & 0x3Fu) << 26);

    if (chord) {
        int cs = fm_ch_alloc(v->idx);
        if (cs >= 0) {
            int n;
            for (n = 0; n < 4; n++) {
                fm_ch[cs].fb_prev[n] = 0.0f;
                for (j = 0; j < 4; j++)
                    fm_ch[cs].ph[n][j] = fractf(v->r1 * (0.29f + 0.17f * (f32)n) + 0.11f * (f32)j);
            }
        }
    } else {
        fm_leave(v->idx);
    }
}

/* Exact TX81Z W0..W3 waveforms using SRAM bv_sine[1025] via tsin() — zero libm, zero Flash */
H1_INL f32 fm_tx_wave(f32 ph, int wf)
{
    f32 p = fractf(ph);
    if (wf == 0) return tsin(p);
    if (wf == 1) return p < 0.5f ? tsin(p) : 0.0f;
    if (wf == 2) return tsin(p >= 0.5f ? p - 0.5f : p);
    /* W3: authentic TX81Z rising quarter-sine (0..0.25 and 0.5..0.75, sharp drop to 0) */
    if ((p < 0.25f) || (p >= 0.5f && p < 0.75f))
        return tsin(p >= 0.5f ? p - 0.5f : p);
    return 0.0f;
}

/* Evaluate one 4-operator FM sample via unified bitmask routing (1:1 Audition HTML Mode B parity!) */
H1_INL f32 fm_step_4op(f32 ph[4], const f32 dt[4], const int wf[4], const f32 g[4],
                       f32 mod_k, f32 fb_k, f32 *fb_prev, const FmAlgMask *am, f32 car_norm)
{
    f32 o3, o2, o1, o0, m2, m1, m0, sum;
    /* Op 3 (TX81Z Op 4): Mode B crisp 1-sample-weighted feedback on envelope-scaled o3 */
    o3 = fm_tx_wave(ph[3] + fb_k * (*fb_prev), wf[3]) * g[3];
    *fb_prev = (*fb_prev) * 0.15f + o3 * 0.85f;

    /* Op 2 */
    m2 = (am->m2 & 0x08u) ? o3 * mod_k : 0.0f;
    o2 = fm_tx_wave(ph[2] + m2, wf[2]) * g[2];

    /* Op 1 */
    m1 = (((am->m1 & 0x08u) ? o3 : 0.0f) + ((am->m1 & 0x04u) ? o2 : 0.0f)) * mod_k;
    o1 = fm_tx_wave(ph[1] + m1, wf[1]) * g[1];

    /* Op 0 */
    m0 = (((am->m0 & 0x08u) ? o3 : 0.0f)
       + ((am->m0 & 0x04u) ? o2 : 0.0f)
       + ((am->m0 & 0x02u) ? o1 : 0.0f)) * mod_k;
    o0 = fm_tx_wave(ph[0] + m0, wf[0]) * g[0];

    /* Advance all 4 phases (Mode B: un-clamped high ratios wrap cleanly via fractf) */
    ph[0] = fractf(ph[0] + dt[0]);
    ph[1] = fractf(ph[1] + dt[1]);
    ph[2] = fractf(ph[2] + dt[2]);
    ph[3] = fractf(ph[3] + dt[3]);

    sum = 0.0f;
    if (am->car & 0x01u) sum += o0;
    if (am->car & 0x02u) sum += o1;
    if (am->car & 0x04u) sum += o2;
    if (am->car & 0x08u) sum += o3;
    return sum * car_norm;
}

/* Hot .c1_text Core-2 safe DSP renderer: 100% SRAM, zero Flash reads, zero libm, 1:1 Audition HTML parity */
static __attribute__((noinline)) H1_RAM_DSP void fm_render(Voice *v, const Blk *b, f32 *out, int n)
{
    static const f32 CAR_NORM[5] H1_HOT = { 1.0f, 1.0f, 0.7071068f, 0.5773503f, 0.50f };
    const uint32_t u0 = v->u[0], u1 = v->u[1], ap = v->u[2];
    const int alg   = (int)(u0 & 7u);
    const int wf[4] = {
        (int)((u0 >> 3) & 3u), (int)((u0 >> 5) & 3u),
        (int)((u0 >> 7) & 3u), (int)((u0 >> 9) & 3u)
    };
    const int chord = (int)((u0 >> 11) & 1u);
    const int psnap = (int)((u0 >> 12) & 1u);
    const f32 trem_d = (f32)((u0 >> 13) & 0x7Fu) * (1.0f / 127.0f);
    const f32 cut_p  = (f32)((u0 >> 20) & 0x3Fu) * (1.0f / 63.0f);
    const f32 res_p  = (f32)((u0 >> 26) & 0x3Fu) * (1.0f / 63.0f);
    const FmAlgMask *am = &FM_ALG[alg];

    const f32 isr = b->isr;
    const int ridx = iclamp((int)(sat(b->k[0]) * 100.0f + 0.5f) * FM_NRATIO / 101, 0, FM_NRATIO - 1);
    const f32 rat_mul = FM_RATIO_MUL[ridx];
    const f32 dep_scale = maxf(0.05f, sat(b->k[1]) * 2.0f);  /* 50 = exact 1.00x preset depth; 100 = 2.0x */
    const f32 mod_k = 0.44f * dep_scale;                     /* exact Audition HTML 0.44 * depthScale on mod bus */
    const f32 mdec_scale = exp2fx((sat(b->k[2]) * 100.0f - 50.0f) * (1.0f / 28.0f)); /* 50 = exact 1.00x */
    const f32 fdbk_k = sat(b->k[3]);

    const f32 atk_k = (f32)(ap & 0xFFu) * 0.01f;
    const f32 cdec_scale = exp2fx(((f32)((ap >> 8) & 0xFFu) - 50.0f) * (1.0f / 28.0f)); /* 50 = exact 1.00x */
    const f32 rel_k = (f32)((ap >> 16) & 0xFFu) * 0.01f;
    const f32 drv_k = (f32)((ap >> 24) & 0xFFu) * 0.01f;

    const f32 vf = (f32)v->vel * (1.0f / 127.0f);
    const f32 vel_amp = 0.50f + 0.50f * vf;
    const f32 vel_mod = 0.50f + 0.50f * vf;
    const f32 ks_mod  = 1.18f;                               /* Mode B raw upper-mid harmonic push */

    /* Exact Audition HTML Mode B feedback: fbAmt = fdbk_k * 1.05; pm = fbPrev * fbAmt * 0.56 * 1.18 */
    const f32 fb_amt = fdbk_k * 1.05f;
    const f32 fb_k   = fb_amt * (0.56f * 1.18f);

    const int vslot = eng_vside_slot[v->idx];
    f32 *side_out = vslot >= 0 ? eng_vside[vslot] : 0;
    int cs = chord ? fm_ch_slot[v->idx] : -1;

    f32 e[4], sus[4], lvl[4], emul[4], rat[4];
    f32 ph[4], sv_l = v->s[12], sv_b = v->s[13], fb_p = v->s[14];
    f32 a_ramp = v->s[15], rel_env = v->s[16], ph_lfo = v->ph[4], ps_env = v->ph[5];
    f32 atk_inc, rel_mul, ps_mul, car_norm, sat_drv, lfo_dt, sv_f, sv_q;
    f32 base_note = clampf(v->pitch + b->bend, 18.0f, 108.0f);
    int ncar = 0, i, j;

    for (j = 0; j < 4; j++) {
        uint32_t du = (u1 >> (8 + j * 6)) & 0x3Fu;
        int is_car = (am->car >> j) & 1u;
        f32 d_sec = 0.020f * exp2fx((f32)du * (6.643856f / 63.0f));
        d_sec *= is_car ? cdec_scale : mdec_scale;
        if (d_sec < 0.015f) d_sec = 0.015f;
        emul[j] = exp2fx(-1.442695f * isr / d_sec);
        e[j] = v->s[j];
        sus[j] = v->s[4 + j];
        lvl[j] = v->s[8 + j] * (is_car ? 1.0f : (ks_mod * vel_mod));
        rat[j] = (f32)v->q[j] * (1.0f / 4096.0f);
        if (!is_car) rat[j] = maxf(0.5f, rat[j] * rat_mul);  /* Harmonic Snap Morph on modulators */
        else if (j == 2) rat[j] *= 1.003f;                   /* Exact +5c twin-carrier spread (ALG2 etc.) */
        else if (j == 1) rat[j] *= 0.997f;                   /* Exact -5c twin-carrier spread */
        ph[j] = v->ph[j];
        ncar += is_car;
    }
    car_norm = CAR_NORM[iclamp(ncar, 1, 4)];

    atk_inc = isr / maxf(0.0012f + atk_k * atk_k * 0.180f, 0.0012f);
    rel_mul = exp2fx(-1.442695f * isr / (0.025f * exp2fx(rel_k * 5.585f)));
    ps_mul = exp2fx(-1.442695f * isr / 0.022f);
    /* Exact Audition HTML single warm post-SVF saturation drive (Mode B rawBoost = 1.18) */
    sat_drv = 1.0f + drv_k * (1.8f * 1.18f) + fb_amt * 0.35f;
    lfo_dt = (trem_d > 0.45f ? 5.6f : 4.1f) * isr;

    /* Exact Audition HTML Chamberlin SVF: fc = 180 * 65^min(1, cut*0.86 + e[1]*0.24), q = max(0.18, 1 - res*0.82) */
    {
        f32 fc = 180.0f * exp2fx(6.022368f * minf(1.0f, cut_p * 0.86f + e[1] * 0.24f));
        f32 fc_n = minf(fc * isr, 0.42f);
        sv_f = minf(0.85f, 2.0f * tsin(0.5f * fc_n));
        sv_q = maxf(0.18f, 1.0f - res_p * 0.82f);
    }

    if (side_out && (trem_d > 0.02f || chord))
        v->flags2 |= VF2_STEREO;
    else
        side_out = 0;

    if (chord && cs >= 0) {
        /* 4-note Min7 Digitone FM Dub Chord (shared envelopes + 4 independent 4-op FM voices) */
        FmChordState *c = &fm_ch[cs];
        f32 cdt[4][4];
        int tn;
        for (tn = 0; tn < 4; tn++) {
            f32 f0 = mtof(base_note + (f32)FM_CHORD_NOTES[tn] + FM_CHORD_DET[tn]) * isr;
            for (j = 0; j < 4; j++)
                cdt[tn][j] = f0 * rat[j];
        }
        for (i = 0; i < n; i++) {
            f32 g[4], mid = 0.0f, sid = 0.0f, hp, env_g;
            if (a_ramp < 1.0f) { a_ramp += atk_inc; if (a_ramp > 1.0f) a_ramp = 1.0f; }
            if (!v->gate) rel_env *= rel_mul;
            for (j = 0; j < 4; j++) {
                e[j] = sus[j] + (e[j] - sus[j]) * emul[j];
                g[j] = lvl[j] * e[j];
            }
            for (tn = 0; tn < 4; tn++) {
                f32 sig = fm_step_4op(c->ph[tn], cdt[tn], wf, g, mod_k, fb_k, &c->fb_prev[tn], am, car_norm);
                mid += sig;
                sid += (tn & 1) ? -sig : sig;
            }
            mid *= 0.34f;
            sid *= 0.22f;
            hp = mid - sv_l - sv_q * sv_b;
            sv_b = clampf(sv_b + sv_f * hp, -8.0f, 8.0f);
            sv_l = clampf(sv_l + sv_f * sv_b, -8.0f, 8.0f);
            env_g = a_ramp * rel_env * vel_amp;
            out[i] = tanh_fast(sv_l * sat_drv) * env_g * 0.72f;
            if (side_out)
                side_out[i] = tanh_fast(sid * (0.85f + drv_k * 0.6f)) * env_g * 0.56f;
        }
    } else {
        /* Standard 1v Mono / 3v Poly 4-Op FM Voice (1:1 Audition HTML Mode B!) */
        f32 f0 = mtof(base_note + (psnap ? 1.20f * ps_env : 0.0f)) * isr;
        f32 dt[4];
        for (j = 0; j < 4; j++)
            dt[j] = f0 * rat[j];
        for (i = 0; i < n; i++) {
            f32 g[4], raw, hp, y, env_g;
            if (a_ramp < 1.0f) { a_ramp += atk_inc; if (a_ramp > 1.0f) a_ramp = 1.0f; }
            if (!v->gate) rel_env *= rel_mul;
            if (psnap) ps_env *= ps_mul;
            for (j = 0; j < 4; j++) {
                e[j] = sus[j] + (e[j] - sus[j]) * emul[j];
                g[j] = lvl[j] * e[j];
            }
            raw = fm_step_4op(ph, dt, wf, g, mod_k, fb_k, &fb_p, am, car_norm);
            hp = raw - sv_l - sv_q * sv_b;
            sv_b = clampf(sv_b + sv_f * hp, -8.0f, 8.0f);
            sv_l = clampf(sv_l + sv_f * sv_b, -8.0f, 8.0f);
            env_g = a_ramp * rel_env * vel_amp;
            y = tanh_fast(sv_l * sat_drv) * env_g * 0.72f;
            out[i] = y;
            if (side_out) {
                f32 pan_lfo = tsin(ph_lfo);
                ph_lfo += lfo_dt;
                if (ph_lfo >= 1.0f) ph_lfo -= 1.0f;
                side_out[i] = y * trem_d * 0.62f * pan_lfo;
            }
        }
    }

    /* Persist state back into Voice */
    for (j = 0; j < 4; j++) {
        v->ph[j] = ph[j];
        v->s[j] = e[j] < 1.0e-6f ? 0.0f : e[j];
    }
    v->ph[4] = ph_lfo;
    v->ph[5] = ps_env < 1.0e-5f ? 0.0f : ps_env;
    v->s[12] = sv_l;
    v->s[13] = sv_b;
    v->s[14] = fb_p;
    v->s[15] = a_ramp;
    v->s[16] = rel_env < 1.0e-6f ? 0.0f : rel_env;

    /* Live carrier energy readout & clean self-termination */
    {
        f32 car_e = 0.0f;
        for (j = 0; j < 4; j++)
            if ((am->car >> j) & 1u)
                if (e[j] > car_e) car_e = e[j];
        car_e *= a_ramp * rel_env;
        v->s[17] = car_e;
        if (rel_env < 0.0003f || (!v->gate && car_e < 0.0003f) || (car_e < 0.00025f && sus[0] == 0.0f && a_ramp > 0.9f)) {
            v->s[16] = 0.0f;
            v->s[17] = 0.0f;
            v->gate = 0;
            v->stage = 4;
            v->env = 0.0f;
        }
    }
}

const InstDef mach_fm = {
    "FM-4BOB", {255, 255, 255},
    {"RATIO", "DEPTH", "M.DEC", "FDBK"},
    {
        "LATELY BASS", "M1 ORG BASS", "UKG DONK",   "FM SUB GRIT",
        "FM RHODES",   "DX GLASS",    "FM WURLI",   "M1 PIANO",
        "CLAVINET",    "GLASS BELL",  "FM MARIMBA", "METAL PLCK",
        "ACID FM",     "METAL LEAD",  "DUB FM STB", "2-STEP SUB"
    },
    {{50, 50, 50, 42}, 0, {0, 50, 22, 30}, {0, 35, 50, 0}, {0, 0, 0, 0}, {0, 3, 1, 75}, {0, 0, 0}},
    0.96f,
    0, fm_note, fm_render, 0, 0, 0
};
