/* SPDX-License-Identifier: GPL-3.0-only
 * M12: FM-4BOB — 4-Operator Digitone x TX81Z FM Synthesizer (core/mach_fm.c).
 *
 * 16 Presets (clean names without redundant "FM" prefix):
 *   0 LATELY BASS | 1 ORG BASS    | 2 UKG DONK    | 3 SUB GRIT
 *   4 RHODES      | 5 DX GLASS    | 6 WURLI       | 7 M1 PIANO
 *   8 CLAVINET    | 9 GLASS BELL  | 10 MARIMBA    | 11 METAL PLCK
 *   12 ACID LEAD  | 13 METAL LEAD | 14 DUB STAB   | 15 2-STEP SUB
 *
 * Controls:
 *   SRC: K1 RATIO (11-step Harmonic Snap Morph, center 50 = PRESET),
 *        K2 DEPTH (warm/silky < 28, progressive gnarly FM harmonics 30..100),
 *        K3 M.DEC (punchy tight mod decay at 24..34, long blooms 50..100),
 *        K4 FDBK  (silky 2-sample feedback < 30 -> progressive raw Mode B TX81Z 1-sample grit 35..100)
 *   AMP: K1 ATK, K2 DEC (carrier decay), K3 REL, K4 DRIVE
 *
 * Voice scratch layout (0 B extra per-voice SRAM for all 1v/3v presets):
 *   q[0..3]     : 4 operator Q32 integer phase accumulators (0..2^32-1, branchless wrap!)
 *   ph[0..3]    : cached per-sample op envelope decay multipliers emul[0..3]
 *   ph[4]       : stereo autopan LFO phase (turns 0..1)
 *   ph[5]       : pitch-snap envelope (1 -> 0 for 2-STEP SUB punch)
 *   flt_s[0..3] : 4 operator base ratios (f32, unpacked once on Core 0!)
 *   flt_g       : per-preset LUFS calibration multiplier (f32, unpacked once on Core 0!)
 *   flt_k       : cached envelope key ((mdec_i << 8) | cdec_i) so steady blocks run ZERO exp2fx()
 *   s[0..3]     : 4 operator envelope levels e0..e3 (1 -> sus, released cleanly on !gate)
 *   s[4..7]     : 4 operator sustain floors sus0..sus3
 *   s[8..11]    : 4 operator base levels lvl0..lvl3
 *   s[12..13]   : Chamberlin post-FM SVF state (sv_l, sv_b)
 *   s[14]       : op-4 feedback state (fb_prev)
 *   s[15]       : attack ramp (0 -> 1)
 *   s[16]       : carrier release envelope (1 -> 0 after gate lifts)
 *   s[17]       : live amplitude readout for eng_voice_level()
 *   u[0]        : [alg:3 | wf0:2 | wf1:2 | wf2:2 | wf3:2 | chord:1 | psnap:1 | trem:7 | cut:6 | res:6]
 *   u[1]        : [bass_oct:1 | cal_unused:7 | dec0:6 | dec1:6 | dec2:6 | dec3:6]
 *   u[2]        : live AMP strip [atk | dec<<8 | rel<<16 | drv<<24] packed by Core-0 voice_ready() */
#include "mach_fm.h"
#include "dsp.h"

/* Flags inside FmPreset.flags */
#define FMF_POLY3    (1u << 0)
#define FMF_CHORD    (1u << 1)
#define FMF_PSNAP    (1u << 2)
#define FMF_LEGATO   (1u << 3)
#define FMF_BASS_OCT (1u << 4)  /* built-in -1 OCT so FM bass presets land in punchy bass register at 0 OCT! */

typedef struct FmPreset {
    const char *name;
    uint8_t alg;             /* 0..7 */
    uint8_t flags;           /* FMF_* */
    uint8_t wfs;             /* wf0 | (wf1<<2) | (wf2<<4) | (wf3<<6) */
    uint8_t cal_q7;          /* LUFS level trim in Q7 (128 = 1.00x) */
    uint8_t cut;             /* 0..63  -> post-FM SVF cutoff */
    uint8_t res;             /* 0..63  -> post-FM SVF resonance */
    uint8_t trem;            /* 0..127 -> Mid/Side autopan depth */
    uint8_t cost;            /* Core CPU% estimate for LPT balancer */
    uint8_t def_src[4];      /* default SRC K1..K4 (sweet warm <28 launch -> crank up for dank Mode B filth!) */
    uint8_t def_amp[4];      /* default AMP ATK, DEC, REL, DRIVE */
    uint16_t ratio_q8[4];    /* operator frequency ratios in Q8 (1.0 = 256) */
    uint8_t lvl_q6[4];       /* operator levels in Q6 (1.0 = 64, up to 3.98) */
    uint8_t dec_u6[4];       /* operator decays 0..63 log-mapped 0.020s..2.00s */
    uint8_t sus_pct[4];      /* operator sustain 0..100% */
} FmPreset;

#define WF_PACK(w0, w1, w2, w3) ((uint8_t)(((w0)&3u) | (((w1)&3u)<<2) | (((w2)&3u)<<4) | (((w3)&3u)<<6)))
#define RQ8(x)  ((uint16_t)((x) * 256.0f + 0.5f))
#define LQ6(x)  ((uint8_t)((x) * 64.0f + 0.5f))
#define CQ7(x)  ((uint8_t)((x) * 128.0f + 0.5f))
#define DU6(s)  ((uint8_t)(s))

/* 16 Locked Presets in XIP .rodata (read ONLY on Core 0!):
 * - Sweet, warm, punchy launch defaults (K2 DEPTH 20..28, K3 M.DEC 22..36, K4 FDBK 8..24)
 * - Cranking K2 / K4 above 35 progressively unleashes raw Mode B TX81Z grit!
 * - Built-in -1 OCT (FMF_BASS_OCT) on the 5 bass presets so they hit fat & round at 0 OCT.
 * - Calibrated via cal_q7 + mach_fm.gain to sit dead-even with 303/MOOG/BOB STAB/SYNTH/JUNO. */
static const FmPreset FM_PRESETS[FM_COUNT] = {
    /* 0: LATELY BASS (1v MONO, ALG2 2x2, -1 OCT, snappy punchy TX81Z solid bass) */
    { "LATELY BASS", 1, FMF_BASS_OCT, WF_PACK(0,1,0,3), CQ7(1.08f), 46, 11, 0, 10,
      {50, 24, 28, 22}, {0, 36, 16, 18},
      {RQ8(1.0f), RQ8(2.0f), RQ8(1.0f), RQ8(1.0f)},
      {LQ6(1.00f), LQ6(1.40f), LQ6(0.72f), LQ6(1.05f)},
      {DU6(38), DU6(24), DU6(34), DU6(19)}, {24, 6, 16, 2} },

    /* 1: ORG BASS (1v MONO, ALG5 1+3CAR, -1 OCT, hollow UKG M1 organ click) */
    { "ORG BASS", 4, FMF_BASS_OCT, WF_PACK(0,0,0,1), CQ7(1.22f), 44, 9, 0, 10,
      {50, 24, 26, 14}, {0, 34, 15, 16},
      {RQ8(1.0f), RQ8(2.0f), RQ8(3.0f), RQ8(4.0f)},
      {LQ6(1.00f), LQ6(0.65f), LQ6(0.38f), LQ6(0.92f)},
      {DU6(35), DU6(23), DU6(18), DU6(13)}, {16, 3, 0, 0} },

    /* 2: UKG DONK (1v MONO, ALG3 3->1, -1 OCT, tight bouncy 3:1 bassline knock) */
    { "UKG DONK", 2, FMF_BASS_OCT, WF_PACK(0,0,1,0), CQ7(1.05f), 48, 16, 0, 10,
      {50, 26, 24, 16}, {0, 32, 14, 20},
      {RQ8(1.0f), RQ8(3.0f), RQ8(2.0f), RQ8(5.0f)},
      {LQ6(1.00f), LQ6(1.70f), LQ6(0.72f), LQ6(0.52f)},
      {DU6(32), DU6(17), DU6(21), DU6(11)}, {8, 0, 0, 0} },

    /* 3: SUB GRIT (1v MONO, ALG2 2x2, -1 OCT, clean round sub + dialable 3:1 growl) */
    { "SUB GRIT", 1, FMF_BASS_OCT, WF_PACK(0,0,0,2), CQ7(1.05f), 38, 18, 0, 10,
      {50, 22, 30, 24}, {0, 40, 18, 26},
      {RQ8(0.5f), RQ8(1.0f), RQ8(1.0f), RQ8(3.0f)},
      {LQ6(1.05f), LQ6(0.52f), LQ6(0.60f), LQ6(1.45f)},
      {DU6(44), DU6(34), DU6(38), DU6(30)}, {55, 18, 22, 12} },

    /* 4: RHODES (3v POLY, ALG2 2x2, silky warm suitcase EP + stereo autopan) */
    { "RHODES", 1, FMF_POLY3, WF_PACK(0,0,0,0), CQ7(0.95f), 45, 7, 52, 11,
      {50, 22, 32, 12}, {2, 46, 24, 14},
      {RQ8(1.0f), RQ8(1.0f), RQ8(1.0f), RQ8(14.0f)},
      {LQ6(1.00f), LQ6(0.70f), LQ6(0.42f), LQ6(0.85f)},
      {DU6(54), DU6(38), DU6(48), DU6(22)}, {14, 5, 4, 0} },

    /* 5: DX GLASS (3v POLY, ALG2 2x2, warm crystalline '80s DX EP + autopan) */
    { "DX GLASS", 1, FMF_POLY3, WF_PACK(0,0,0,0), CQ7(0.96f), 53, 5, 24, 11,
      {50, 24, 34, 8}, {2, 48, 28, 8},
      {RQ8(1.0f), RQ8(1.0f), RQ8(1.0f), RQ8(14.0f)},
      {LQ6(0.95f), LQ6(0.48f), LQ6(0.70f), LQ6(1.38f)},
      {DU6(55), DU6(38), DU6(52), DU6(33)}, {12, 4, 6, 0} },

    /* 6: WURLI (3v POLY, ALG2 2x2, warm barky Wurlitzer reed + stereo tremolo) */
    { "WURLI", 1, FMF_POLY3, WF_PACK(0,1,0,0), CQ7(0.84f), 43, 10, 68, 11,
      {50, 24, 28, 20}, {2, 42, 22, 22},
      {RQ8(1.0f), RQ8(2.0f), RQ8(1.0f), RQ8(3.0f)},
      {LQ6(1.00f), LQ6(0.90f), LQ6(0.52f), LQ6(0.80f)},
      {DU6(48), DU6(32), DU6(44), DU6(26)}, {10, 4, 4, 0} },

    /* 7: M1 PIANO (3v POLY, ALG7 2+2 FB, punchy '90s house hammer piano) */
    { "M1 PIANO", 6, FMF_POLY3, WF_PACK(0,1,0,2), CQ7(0.94f), 50, 8, 0, 11,
      {50, 24, 26, 20}, {0, 42, 22, 16},
      {RQ8(1.0f), RQ8(2.0f), RQ8(3.0f), RQ8(4.0f)},
      {LQ6(1.00f), LQ6(0.62f), LQ6(1.25f), LQ6(1.00f)},
      {DU6(46), DU6(38), DU6(24), DU6(20)}, {6, 2, 0, 0} },

    /* 8: CLAVINET (3v POLY, ALG4 Y-STACK, snappy funk clavinet) */
    { "CLAVINET", 3, FMF_POLY3, WF_PACK(0,3,1,2), CQ7(0.88f), 49, 13, 0, 11,
      {50, 24, 24, 24}, {0, 34, 15, 20},
      {RQ8(1.0f), RQ8(2.0f), RQ8(3.0f), RQ8(1.0f)},
      {LQ6(1.00f), LQ6(1.35f), LQ6(0.88f), LQ6(0.82f)},
      {DU6(36), DU6(22), DU6(19), DU6(16)}, {0, 0, 0, 0} },

    /* 9: GLASS BELL (3v POLY, ALG2 2x2, shimmering 1:3.5:5.17 ambient bell) */
    { "GLASS BELL", 1, FMF_POLY3, WF_PACK(0,0,0,0), CQ7(0.96f), 54, 6, 0, 11,
      {50, 24, 38, 10}, {0, 50, 36, 6},
      {RQ8(1.0f), RQ8(3.5f), RQ8(2.0f), RQ8(5.17f)},
      {LQ6(0.95f), LQ6(1.25f), LQ6(0.62f), LQ6(1.15f)},
      {DU6(56), DU6(46), DU6(52), DU6(40)}, {0, 0, 0, 0} },

    /* 10: MARIMBA (3v POLY, ALG3 3->1, crisp woody 4:1/10:1 mallet) */
    { "MARIMBA", 2, FMF_POLY3, WF_PACK(0,0,0,1), CQ7(0.94f), 47, 8, 0, 11,
      {50, 24, 22, 8}, {0, 36, 18, 8},
      {RQ8(1.0f), RQ8(4.0f), RQ8(10.0f), RQ8(3.98f)},
      {LQ6(1.00f), LQ6(1.20f), LQ6(0.60f), LQ6(0.42f)},
      {DU6(38), DU6(10), DU6(3), DU6(16)}, {0, 0, 0, 0} },

    /* 11: METAL PLCK (3v POLY, ALG4 Y-STACK, snappy IDM 1:2.76:6.24 pluck) */
    { "METAL PLCK", 3, FMF_POLY3, WF_PACK(0,2,0,1), CQ7(0.90f), 48, 16, 0, 11,
      {50, 26, 24, 20}, {0, 36, 18, 14},
      {RQ8(1.0f), RQ8(2.76f), RQ8(6.24f), RQ8(1.5f)},
      {LQ6(1.00f), LQ6(1.35f), LQ6(1.05f), LQ6(0.80f)},
      {DU6(38), DU6(24), DU6(20), DU6(18)}, {0, 0, 0, 0} },

    /* 12: ACID LEAD (1v MONO/LEGATO, ALG1 SERIAL, liquid resonant FM acid) */
    { "ACID LEAD", 0, FMF_LEGATO, WF_PACK(0,2,1,3), CQ7(0.86f), 36, 36, 0, 11,
      {50, 26, 28, 32}, {0, 40, 16, 32},
      {RQ8(1.0f), RQ8(2.0f), RQ8(1.0f), RQ8(3.0f)},
      {LQ6(1.00f), LQ6(1.45f), LQ6(1.10f), LQ6(1.25f)},
      {DU6(42), DU6(30), DU6(34), DU6(26)}, {28, 14, 10, 10} },

    /* 13: METAL LEAD (1v MONO/LEGATO, ALG4 Y-STACK, snarling Y-stack lead) */
    { "METAL LEAD", 3, FMF_LEGATO, WF_PACK(0,2,3,2), CQ7(0.84f), 44, 24, 0, 11,
      {50, 28, 32, 38}, {0, 44, 18, 36},
      {RQ8(1.0f), RQ8(1.5f), RQ8(3.5f), RQ8(2.0f)},
      {LQ6(1.00f), LQ6(1.55f), LQ6(1.20f), LQ6(1.35f)},
      {DU6(46), DU6(38), DU6(36), DU6(34)}, {35, 22, 16, 18} },

    /* 14: DUB STAB (1v 4-NOTE MIN7 CHORD via FmChordState, ALG2 2x2, warm dub cloud) */
    { "DUB STAB", 1, FMF_CHORD, WF_PACK(0,1,0,0), CQ7(1.12f), 29, 26, 0, 20,
      {50, 24, 26, 18}, {2, 38, 22, 20},
      {RQ8(1.0f), RQ8(2.0f), RQ8(1.0f), RQ8(7.0f)},
      {LQ6(0.85f), LQ6(1.10f), LQ6(0.62f), LQ6(0.95f)},
      {DU6(40), DU6(28), DU6(36), DU6(22)}, {10, 3, 4, 0} },

    /* 15: 2-STEP SUB (LOCKED Slot #16 — -1 OCT, massive UKG sub + crisp 5:1 click!) */
    { "2-STEP SUB", 1, FMF_PSNAP | FMF_BASS_OCT, WF_PACK(0,0,0,1), CQ7(1.16f), 40, 14, 0, 10,
      {50, 26, 26, 18}, {0, 38, 16, 22},
      {RQ8(0.5f), RQ8(1.0f), RQ8(1.0f), RQ8(5.0f)},
      {LQ6(1.15f), LQ6(0.45f), LQ6(0.55f), LQ6(1.55f)},
      {DU6(42), DU6(19), DU6(24), DU6(8)}, {34, 0, 2, 0} },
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

/* Minor-7th chord ratios (semitones {0, 3, 7, 10} + subtle detune) in hot SRAM (16 B) — 1 mtof() per block! */
static const f32 FM_CHORD_MUL[4] H1_HOT = {
    0.997116f,  /* 2^(-0.05/12)     */
    1.191952f,  /* 2^(3.04/12)      */
    1.495713f,  /* 2^(6.97/12)      */
    1.787989f   /* 2^(10.06/12)     */
};

/* Dedicated 2-slot 4-note Q32 chord state (160 B SRAM) + per-voice cached envelope multipliers (288 B SRAM) */
typedef struct FmChordState {
    uint32_t ph[4][4];   /* 4 chord tones x 4 Q32 operator phases (64 B) */
    f32 fb_prev[4];      /* 4 chord tones x op-4 feedback (16 B) */
} FmChordState;

static FmChordState fm_ch[FM_CHORD_SLOTS + 1];   /* the last one: a chord whose place was taken, while it fades */
static f32 fm_emul_c[NVOICE][4];         /* cached per-sample op decay multipliers (eliminates 6 exp2fx/block!) */
static uint16_t fm_emul_k[NVOICE];       /* cached (mdec_i << 8) | cdec_i; 0xFFFFu = dirty */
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
    if (fm_ch_slot[vi] >= 0 && fm_ch_slot[vi] < FM_CHORD_SLOTS) return fm_ch_slot[vi];
    for (s = 0; s < FM_CHORD_SLOTS; s++) {
        int used = 0;
        for (i = 0; i < NVOICE; i++)
            if (fm_ch_slot[i] == s) { used = 1; break; }
        if (!used) {
            fm_ch_slot[vi] = (int8_t)s;
            return s;
        }
    }
    /* All busy: the oldest chord's place. That one goes on from the spare place and fades (fm_setup) */
    {
        int o = -1;
        for (i = 0; i < NVOICE; i++) {
            if (fm_ch_slot[i] == FM_CHORD_SLOTS) fm_ch_slot[i] = -1;
            else if (fm_ch_slot[i] >= 0 && (o < 0 || (int32_t)(voices[i].stamp - voices[o].stamp) < 0)) o = i;
        }
        s = fm_ch_slot[o];
        fm_ch[FM_CHORD_SLOTS] = fm_ch[s];
        fm_ch_slot[o] = FM_CHORD_SLOTS;
        fm_ch_slot[vi] = (int8_t)s;
    }
    return s;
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
    return algo == 14 ? 15u : 7u;                /* measured: DUB STAB (four notes in one voice), and all the others */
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
    int boct  = (p->flags & FMF_BASS_OCT) != 0u;
    int j;

    for (j = 0; j < 4; j++) {
        v->q[j] = 0u;                                        /* Q32 integer operator phase */
        v->ph[j] = (f32)p->ratio_q8[j] * (1.0f / 256.0f);    /* exact f32 operator base ratio */
        v->s[j] = 1.0f;                                      /* op envelope e0..e3 */
        v->s[4 + j] = (f32)p->sus_pct[j] * 0.01f;            /* op sustain floor */
        v->s[8 + j] = (f32)p->lvl_q6[j] * (1.0f / 64.0f);    /* op base level */
    }
    fm_emul_k[v->idx] = 0xFFFFu;                             /* force emul[0..3] calc on block 0 */
    v->ph[4] = v->r1;                                        /* stereo autopan LFO phase */
    v->ph[5] = psnap ? 1.0f : 0.0f;                          /* pitch-snap env */
    v->s[12] = 0.0f;                                         /* SVF sv_l */
    v->s[13] = 0.0f;                                         /* SVF sv_b */
    v->s[14] = 0.0f;                                         /* op-4 feedback state */
    v->s[15] = 0.0f;                                         /* attack ramp */
    v->s[16] = 1.0f;                                         /* carrier release envelope */
    v->s[17] = 1.0f;                                         /* live readout */

    v->u[0] = ((uint32_t)(p->alg & 7u))
            | ((uint32_t)p->wfs << 3)
            | ((uint32_t)(chord ? 1u : 0u) << 11)
            | ((uint32_t)(psnap ? 1u : 0u) << 12)
            | ((uint32_t)(p->trem & 0x7Fu) << 13)
            | ((uint32_t)(p->cut & 0x3Fu) << 20)
            | ((uint32_t)(p->res & 0x3Fu) << 26);

    v->u[1] = ((uint32_t)(boct ? 1u : 0u))
            | ((uint32_t)((p->cal_q7 >> 1) & 0x7Fu) << 1)    /* cal in Q6 (64 = 1.00x, 0..1.98x) */
            | ((uint32_t)(p->dec_u6[0] & 0x3Fu) << 8)
            | ((uint32_t)(p->dec_u6[1] & 0x3Fu) << 14)
            | ((uint32_t)(p->dec_u6[2] & 0x3Fu) << 20)
            | ((uint32_t)(p->dec_u6[3] & 0x3Fu) << 26);

    if (chord) {
        int cs = fm_ch_alloc(v->idx);
        if (cs >= 0) {
            int n;
            uint32_t seed = (uint32_t)(v->r1 * 16777216.0f) * 2654435761u;
            for (n = 0; n < 4; n++) {
                fm_ch[cs].fb_prev[n] = 0.0f;
                for (j = 0; j < 4; j++) {
                    seed = seed * 1664525u + 1013904223u;
                    fm_ch[cs].ph[n][j] = seed;
                }
            }
        }
    } else {
        fm_leave(v->idx);
    }
}

/* UB-free turns -> Q32 phase modulation delta (handles |pm| up to +-1000 turns without float-cast-overflow!) */
H1_INL uint32_t fm_pm_q32(f32 pm)
{
    return (uint32_t)(int32_t)(pm * 65536.0f) << 16;
}
/* Convert normalized frequency (cycles/sample, can exceed 0.5 in Mode B!) to Q32 phase increment without UB */
H1_INL uint32_t fm_dt_q32(f32 d)
{
    if (d >= 1.0f) d -= (f32)(int32_t)d;
    if (d < 0.0f) d = 0.0f;
    return (uint32_t)(d * 4294967296.0f);
}

/* TX81Z W0..W3: silent where a zero-mask bit is set, folded by the and-mask; Q15 sine (1/32767 is in the operator's level) */
static const uint32_t FM_WF_ZERO[4] H1_HOT = { 0u, 0x80000000u, 0u, 0x40000000u };
H1_INL f32 fm_wave(uint32_t p, uint32_t zero, uint32_t keep)
{
    const int16_t *w;
    int32_t a;
    if (__builtin_expect(p & zero, 0)) return 0.0f;
    p &= keep;
    w = &bv_sine[p >> 22];
    a = w[0];
    return (f32)(a + (((w[1] - a) * (int32_t)((p >> 7) & 0x7FFFu)) >> 15));
}
H1_INL f32 fm_sin(uint32_t p)
{
    const int16_t *w = &bv_sine[p >> 22];
    const int32_t a = w[0];
    return (f32)(a + (((w[1] - a) * (int32_t)((p >> 7) & 0x7FFFu)) >> 15));
}
#define FM_KEEP(wf) ((wf) >= 2 ? 0x7FFFFFFFu : 0xFFFFFFFFu)

_Static_assert(CTRL % 16 == 0, "the loops below take 16 samples at a time (DUB STAB 8)");
/* One operator over the block, a loop of few values each. g: its level by sample; mod: what modulates it, or 0 */
static __attribute__((noinline)) H1_RAM_DSP void fm_op_run(f32 *o, int n, uint32_t *php, uint32_t dt, const f32 *g, const f32 *mod, f32 mod_k, int wf)
{
    const uint32_t zero = FM_WF_ZERO[wf], keep = FM_KEEP(wf);
    uint32_t ph = *php;
    f32 *e = o + n;
    if (wf == 0) {                               /* the plain sine: no test, four samples a turn */
        #define FM_S1(P, i) do { o[i] = fm_sin(P) * g[i]; ph += dt; } while (0)
        #define FM_M1(i) FM_S1(ph + fm_pm_q32(mod[i] * mod_k), i)
        if (mod) do { FM_M1(0); FM_M1(1); FM_M1(2); FM_M1(3); o += 4; g += 4; mod += 4; } while (o < e);
        else     do { FM_S1(ph, 0); FM_S1(ph, 1); FM_S1(ph, 2); FM_S1(ph, 3); o += 4; g += 4; } while (o < e);
        #undef FM_M1
        #undef FM_S1
    }
    else if (mod) do { *o++ = fm_wave(ph + fm_pm_q32(*mod++ * mod_k), zero, keep) * *g++; ph += dt; } while (o < e);
    else     do { *o++ = fm_wave(ph, zero, keep) * *g++; ph += dt; } while (o < e);
    *php = ph;
}
/* operator 4, with its feedback */
static __attribute__((noinline)) H1_RAM_DSP void fm_op4_run(f32 *o, int n, uint32_t *php, uint32_t dt, const f32 *g, f32 fb_k, f32 fb_w, f32 *fb, int wf)
{
    const uint32_t zero = FM_WF_ZERO[wf], keep = FM_KEEP(wf);
    uint32_t ph = *php;
    f32 prev = *fb, *e = o + n;
    if (wf == 0) {
        #define FM_F1(i) do { const f32 x = fm_sin(ph + fm_pm_q32(fb_k * prev)) * g[i]; prev += (x - prev) * fb_w; o[i] = x; ph += dt; } while (0)
        do { FM_F1(0); FM_F1(1); o += 2; g += 2; } while (o < e);
        #undef FM_F1
    }
    else do {
        f32 x = fm_wave(ph + fm_pm_q32(fb_k * prev), zero, keep) * *g++;
        prev += (x - prev) * fb_w;
        *o++ = x;
        ph += dt;
    } while (o < e);
    *php = ph; *fb = prev;
}
static __attribute__((noinline)) H1_RAM_DSP void fm_sum(f32 *o, const f32 *a, const f32 *b, int n)
{
    f32 *e = o + n;                              /* (n: 8 or 16) */
    do { o[0] = a[0] + b[0]; o[1] = a[1] + b[1]; o[2] = a[2] + b[2]; o[3] = a[3] + b[3]; o += 4; a += 4; b += 4; } while (o < e);
}
/* The block is made in pieces of FM_PC samples (DUB STAB: 8), so that core 2's stack holds little: g[] first holds the
 * operators' levels, then their outputs */
#define FM_PC 16
typedef struct FmEnv { f32 lvl[4], em[4], ea[4]; } FmEnv;
typedef struct FmOut { f32 in_g, sv_f, sv_q, drv, atk_inc, rel_mul, scale; } FmOut;
/* what the setup leaves for the loops */
typedef struct FmBlk {
    union { f32 f[4]; uint32_t u[4]; } rat;      /* the operators' ratios, or (one note) their steps */
    FmEnv ev;
    FmOut o;
    f32 f0, mod_k, fb_k, fb_w, lfo_dt, trem_g, sid_drv;
    int trem;
} FmBlk;
/* The four operators of one note, 4 to 1, each in place of its level; g[0]: the carriers' sum. t: room for one piece */
static __attribute__((noinline)) H1_RAM_DSP void fm_ops_run(f32 (*g)[FM_PC], int n, Voice *v, const FmBlk *r, const FmAlgMask *am, f32 *t)
{
    const uint32_t *dt = r->rat.u, u0 = v->u[0];
    uint32_t *ph = v->q;
    int j, k;
    fm_op4_run(g[3], n, &ph[3], dt[3], g[3], r->fb_k, r->fb_w, &v->s[14], (int)((u0 >> 9) & 3u));
    for (j = 2; j >= 0; j--) {
        const uint32_t by = j == 0 ? am->m0 : j == 1 ? am->m1 : am->m2;
        const f32 *m = 0;
        for (k = 3; k > j; k--)
            if (by >> k & 1u) { if (m) { fm_sum(t, m, g[k], n); m = t; } else m = g[k]; }
        fm_op_run(g[j], n, &ph[j], dt[j], g[j], m, r->mod_k, (int)((u0 >> (3 + 2 * j)) & 3u));
    }
    for (j = 1; j < 4; j++) if (am->car >> j & 1u) fm_sum(g[0], g[0], g[j], n);       /* (operator 1 is always a carrier) */
}
/* DUB STAB: four notes in one voice (ALG2), their sum in mid[] and what is left against right in sid[]; 8 samples: the other
 * half of g[] is the room it works in */
static SMALL __attribute__((noinline)) H1_RAM_DSP void fm_chord_run(FmChordState *c, f32 (*g)[FM_PC], f32 *mid, f32 *sid, const FmBlk *r, uint32_t u0)
{
    f32 *a = g[0] + 8, *b = g[1] + 8;
    int tn, i;
    for (i = 0; i < 8; i++) mid[i] = 0.0f;
    if (sid) for (i = 0; i < 8; i++) sid[i] = 0.0f;
    for (tn = 0; tn < 4; tn++) {
        const f32 fn = r->f0 * FM_CHORD_MUL[tn], sg = (tn & 1) ? -1.0f : 1.0f;
        uint32_t *ph = c->ph[tn];
        fm_op4_run(a, 8, &ph[3], fm_dt_q32(fn * r->rat.f[3]), g[3], r->fb_k, r->fb_w, &c->fb_prev[tn], (int)((u0 >> 9) & 3u));
        fm_op_run(a, 8, &ph[2], fm_dt_q32(fn * r->rat.f[2]), g[2], a, r->mod_k, (int)((u0 >> 7) & 3u));
        fm_op_run(b, 8, &ph[1], fm_dt_q32(fn * r->rat.f[1]), g[1], 0, 0.0f, (int)((u0 >> 5) & 3u));
        fm_op_run(b, 8, &ph[0], fm_dt_q32(fn * r->rat.f[0]), g[0], b, r->mod_k, (int)((u0 >> 3) & 3u));
        for (i = 0; i < 8; i++) {
            const f32 x = (b[i] + a[i]) * 0.7071068f;
            mid[i] += x;
            if (sid) sid[i] += x * sg;
        }
    }
}
/* the operators' envelopes over a piece: their levels */
static __attribute__((noinline)) H1_RAM_DSP void fm_env_run(f32 (*g)[FM_PC], f32 *e, const FmEnv *c, int n)
{
    int j;
    for (j = 0; j < 4; j++) {
        const f32 em = c->em[j], ea = c->ea[j], lv = c->lvl[j];
        f32 x = e[j], *q = g[j], *z = q + n;
        do {
            x = x * em + ea; q[0] = lv * x;
            x = x * em + ea; q[1] = lv * x;
            x = x * em + ea; q[2] = lv * x;
            x = x * em + ea; q[3] = lv * x;
            q += 4;
        } while (q < z);
        e[j] = x;
    }
}
/* the autopan's side: phase in 0..1, so no floor */
static __attribute__((noinline)) H1_RAM_DSP void fm_pan_run(f32 *sd, const f32 *o, int n, f32 *php, f32 dt, f32 g)
{
    f32 p = *php, *e = sd + n;
    do {
        f32 x = p * 1024.0f;
        const int32_t i = (int32_t)x;
        const int16_t *w = &bv_sine[i & 1023];
        x -= (f32)i;
        *sd++ = *o++ * g * (((f32)w[0] + (f32)(w[1] - w[0]) * x) * (1.0f / 32767.0f));
        p += dt;
        if (p >= 1.0f) p -= 1.0f;
    } while (sd < e);
    *php = p;
}
/* what comes after the operators: low-pass, drive, the voice's envelope (left in am[]) */
static __attribute__((noinline)) H1_RAM_DSP void fm_out_run(Voice *v, f32 *out, const f32 *sig, f32 *am, int n, const FmOut *c)
{
    const f32 in_g = c->in_g, sv_f = c->sv_f, sv_q = c->sv_q, drv = c->drv;
    f32 sv_l = v->s[12], sv_b = v->s[13], a_ramp = v->s[15], rel = v->s[16], *e = am + n;
    if (a_ramp >= 1.0f && c->rel_mul == 1.0f) {              /* nearly always: attack over, key down */
        const f32 x = a_ramp * rel * c->scale;
        do *am++ = x; while (am < e);
    }
    else while (am < e) {
        if (a_ramp < 1.0f) { a_ramp += c->atk_inc; if (a_ramp > 1.0f) a_ramp = 1.0f; }
        rel *= c->rel_mul;
        *am++ = a_ramp * rel * c->scale;
    }
    am -= n; e = out + n;
    do {
        #define FM_O1(i) do { const f32 hp = sig[i] * in_g - sv_l - sv_q * sv_b; \
            sv_b = clampf(sv_b + sv_f * hp, -8.0f, 8.0f); sv_l = clampf(sv_l + sv_f * sv_b, -8.0f, 8.0f); \
            out[i] = tanh_fast(sv_l * drv) * am[i]; } while (0)
        FM_O1(0); FM_O1(1);
        #undef FM_O1
        sig += 2; am += 2; out += 2;
    } while (out < e);
    v->s[12] = sv_l; v->s[13] = sv_b; v->s[15] = a_ramp; v->s[16] = rel;
}

/* Hot .c1_text Core-2 safe DSP renderer (-O2): 100% SRAM, zero Flash reads, zero libm, cached envelopes */
static SMALL __attribute__((noinline)) H1_RAM_DSP f32 fm_exp2(f32 x) { return exp2fx(x); }
#define exp2fx fm_exp2
static SMALL __attribute__((noinline)) H1_RAM_DSP void fm_setup(Voice *v, const Blk *b, FmBlk *r, const FmAlgMask *am, int one, int n)
{
    static const f32 CAR_NORM[5] H1_HOT = { 1.0f, 1.0f, 0.7071068f, 0.5773503f, 0.50f };
    const uint32_t u0 = v->u[0], u1 = v->u[1], ap = v->u[2];
    const int psnap = (int)((u0 >> 12) & 1u);
    const int boct  = (int)(u1 & 1u);
    const f32 trem_d = (f32)((u0 >> 13) & 0x7Fu) * (1.0f / 127.0f);
    const f32 cut_p  = (f32)((u0 >> 20) & 0x3Fu) * (1.0f / 63.0f);
    const f32 res_p  = (f32)((u0 >> 26) & 0x3Fu) * (1.0f / 63.0f);

    const f32 isr = b->isr;
    const int ridx = iclamp((int)(sat(b->k[0]) * 100.0f + 0.5f) * FM_NRATIO / 101, 0, FM_NRATIO - 1);
    const f32 rat_mul = FM_RATIO_MUL[ridx];
    const f32 dep_k = sat(b->k[1]);
    const int mdec_i = iclamp((int)(sat(b->k[2]) * 100.0f + 0.5f), 0, 100);
    const f32 fdbk_k = sat(b->k[3]);

    const f32 atk_k = (f32)(ap & 0xFFu) * 0.01f;
    const int cdec_i = (int)((ap >> 8) & 0xFFu);
    const f32 rel_k = (f32)((ap >> 16) & 0xFFu) * 0.01f;
    const f32 drv_k = (f32)((ap >> 24) & 0xFFu) * 0.01f;

    /* Sweet warm < 28 default curve -> progressive dank FM harmonics & Mode B TX81Z grit as you crank up! */
    const f32 dep_scale = 0.06f + dep_k * (2.60f - 0.30f * (1.0f - dep_k)); /* K2=24 -> 0.63x warm; K2=50 -> 1.29x; K2=100 -> 2.66x */
    const f32 mod_k = 0.42f * dep_scale;
    const f32 grit_t = clampf((fdbk_k - 0.30f) * (1.0f / 0.55f), 0.0f, 1.0f); /* 0 below K4=30 -> 1.0 at K4>=85 */
    const f32 fb_w  = 0.50f + 0.35f * grit_t;               /* 0.50 smooth 2-sample -> 0.85 raw Mode B 1-sample bite! */
    const f32 fb_k  = fdbk_k * (0.48f + 0.24f * grit_t);    /* gentle warmth <30, snarling TX81Z grit 50..100 */
    const f32 ks_mod = 1.00f + 0.18f * grit_t;              /* clean 1.00x at launch -> 1.18x Mode B upper-mid push */

    const f32 vf = (f32)v->vel * (1.0f / 127.0f);
    const f32 vel_amp = 0.52f + 0.48f * vf;
    const f32 vel_mod = 0.50f + 0.50f * vf;
    const f32 out_cal = (f32)((u1 >> 1) & 0x7Fu) * (0.72f / 64.0f); /* calibrated LUFS output trim */
    const f32 env_scale = vel_amp * out_cal;
    const int gated = v->gate != 0;

    f32 op_rel_m;
    f32 base_note = clampf(v->pitch + b->bend - (boct ? 12.0f : 0.0f), 18.0f, 108.0f);
    uint16_t env_key = (uint16_t)(((mdec_i & 0x7F) << 8) | (cdec_i & 0xFF));
    f32 *ec = fm_emul_c[v->idx];
    int ncar = 0, i, j;

    /* Recompute operator envelope decay rates ONLY when M.DEC or AMP DEC changes (zero exp2fx on steady blocks!) */
    if (fm_emul_k[v->idx] != env_key) {
        f32 mdec_scale = exp2fx(((f32)mdec_i - 42.0f) * (1.0f / 26.0f));
        f32 cdec_scale = exp2fx(((f32)cdec_i - 46.0f) * (1.0f / 26.0f));
        fm_emul_k[v->idx] = env_key;
        for (j = 0; j < 4; j++) {
            uint32_t du = (u1 >> (8 + j * 6)) & 0x3Fu;
            int is_car = (am->car >> j) & 1u;
            f32 d_sec = 0.020f * exp2fx((f32)du * (6.643856f / 63.0f));
            d_sec *= is_car ? cdec_scale : mdec_scale;
            if (d_sec < 0.012f) d_sec = 0.012f;
            ec[j] = exp2fx(-1.442695f * isr / d_sec);
        }
    }

    op_rel_m = gated ? 1.0f : 0.99945f;                      /* ~41 ms modulator release on key-up (tight punchy tails!) */
    for (j = 0; j < 4; j++) {
        int is_car = (am->car >> j) & 1u;
        f32 em = ec[j];
        /* Pre-fold 1/32767 Q15 normalization & branchless gate/release FMA coeffs once per block! */
        r->ev.em[j] = (gated || is_car) ? em : op_rel_m;
        r->ev.ea[j] = gated ? v->s[4 + j] * (1.0f - em) : 0.0f;
        r->ev.lvl[j] = v->s[8 + j] * (is_car ? (1.0f / 32767.0f) : (ks_mod * vel_mod * (1.0f / 32767.0f)));
        r->rat.f[j] = v->ph[j];
        if (!is_car) r->rat.f[j] = maxf(0.5f, r->rat.f[j] * rat_mul);
        else if (j == 2) r->rat.f[j] *= 1.003f;                   /* +5c twin-carrier spread */
        else if (j == 1) r->rat.f[j] *= 0.997f;                   /* -5c twin-carrier spread */
        ncar += is_car;
    }
    r->o.in_g = CAR_NORM[iclamp(ncar, 1, 4)];

    r->o.atk_inc = isr / maxf(0.0012f + atk_k * atk_k * 0.160f, 0.0012f);
    r->o.rel_mul = gated ? 1.0f : exp2fx(-1.442695f * isr / (0.018f * exp2fx(rel_k * 5.20f)));
    r->o.drv = 1.0f + drv_k * (1.55f + 0.45f * grit_t) + fdbk_k * 0.28f;
    r->lfo_dt = (trem_d > 0.45f ? 5.6f : 4.1f) * isr;

    /* Warm Audition-Demo Chamberlin SVF */
    {
        f32 fc = 165.0f * exp2fx(5.92f * minf(1.0f, cut_p * 0.84f + v->s[1] * 0.22f));
        f32 fc_n = minf(fc * isr, 0.42f);
        r->o.sv_f = minf(0.85f, 2.0f * tsin(0.5f * fc_n));
        r->o.sv_q = maxf(0.18f, 1.0f - res_p * 0.82f);
    }

    if (fm_ch_slot[v->idx] == FM_CHORD_SLOTS) r->o.rel_mul = 0.95f;      /* taken by a newer chord: gone in 4 ms */
    r->o.scale = env_scale;
    r->mod_k = mod_k; r->fb_k = fb_k; r->fb_w = fb_w;
    r->trem = trem_d > 0.02f; r->trem_g = trem_d * 0.62f; r->sid_drv = 0.85f + drv_k * 0.5f;
    {
        f32 ps = v->ph[5];
        r->f0 = 440.0f * exp2fx((base_note + (psnap ? 1.20f * ps : 0.0f) - 69.0f) * (1.0f / 12.0f)) * isr;
        if (!one) { r->o.in_g = 0.34f; return; }
        if (psnap) {                             /* 22 ms at 44.1 kHz */
            for (i = 0; i < n && ps > 1.0e-4f; i++) ps *= 0.99897f;
            v->ph[5] = ps < 1.0e-5f ? 0.0f : ps;
        }
        for (j = 0; j < 4; j++) r->rat.u[j] = fm_dt_q32(r->f0 * r->rat.f[j]);
    }
}
static __attribute__((noinline)) H1_RAM_DSP void fm_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const uint32_t u0 = v->u[0];
    const FmAlgMask *am = &FM_ALG[u0 & 7u];
    const int chord = (int)((u0 >> 11) & 1u), cs = chord ? fm_ch_slot[v->idx] : -1, vslot = eng_vside_slot[v->idx];
    FmChordState *c = cs >= 0 ? &fm_ch[cs] : 0;
    const int pc = c ? 8 : FM_PC;
    f32 *side_out = vslot >= 0 ? eng_vside[vslot] : 0, *end = out + n;
    f32 g[4][FM_PC];
    FmBlk r;
    int j;

    fm_setup(v, b, &r, am, c == 0, n);
    if (chord && !c) { v->s[16] = 0.0f; r.o.scale = 0.0f; }                  /* no place at all: silent, and ends */
    if (side_out && (r.trem || chord)) v->flags2 |= VF2_STEREO;
    else side_out = 0;
    for (; out < end; out += pc) {
        fm_env_run(g, v->s, &r.ev, pc);
        if (c) fm_chord_run(c, g, out, side_out, &r, u0);
        else   fm_ops_run(g, pc, v, &r, am, out);
        fm_out_run(v, out, c ? out : g[0], g[1], pc, &r.o);
        if (side_out) {
            if (c) for (j = 0; j < pc; j++) side_out[j] = tanh_fast(side_out[j] * 0.22f * r.sid_drv) * g[1][j] * 0.78f;
            else fm_pan_run(side_out, out, pc, &v->ph[4], r.lfo_dt, r.trem_g);
            side_out += pc;
        }
    }

    /* Live carrier energy readout & clean self-termination */
    {
        const f32 rel_env = v->s[16];
        f32 car_e = 0.0f;
        for (j = 0; j < 4; j++) {
            if (((am->car >> j) & 1u) && v->s[j] > car_e) car_e = v->s[j];
            if (v->s[j] < 1.0e-6f) v->s[j] = 0.0f;
        }
        car_e *= v->s[15] * rel_env;
        v->s[17] = car_e;
        if (rel_env < 1.0e-6f) v->s[16] = 0.0f;
        if (rel_env < 0.0004f || (!v->gate && car_e < 0.0004f) || (car_e < 0.0003f && v->s[4] == 0.0f && v->s[15] > 0.9f)) {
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
        "LATELY BASS", "ORG BASS",   "UKG DONK",   "SUB GRIT",
        "RHODES",      "DX GLASS",   "WURLI",      "M1 PIANO",
        "CLAVINET",    "GLASS BELL", "MARIMBA",    "METAL PLCK",
        "ACID LEAD",   "METAL LEAD", "DUB STAB",   "2-STEP SUB"
    },
    {{50, 24, 28, 22}, 0, {0, 36, 16, 18}, {0, 35, 50, 0}, {0, 0, 0, 0}, {0, 3, 1, 75}, {0, 0, 0}},
    0.34f,
    0, fm_note, fm_render, 0, 0, 0
};
