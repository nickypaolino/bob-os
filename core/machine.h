/* BOB-OS V08 — Unified 10-Machine Vtable & Voice Metadata.
 * Any of T1..T8 can load any of M0..M9; all .c1_text DSP renderers overwrite out[n] = sig
 * and use strictly H1_INL mathx.h/dsp.h primitives with zero bare <math.h> and zero Core-2 XIP reads. */
#pragma once
#include <stdint.h>

typedef enum MachineId {
    MACH_DT_SMP = 0,   /* M0: SAMPLER (4-bit IMA ADPCM hits + 16-bit single-cycle waves) */
    MACH_KICK,         /* M1..M7: the seven drum engines (drums.h): published drum DSP, up to NALGO drums each */
    MACH_SNARE,
    MACH_CLAP,         /*     claps and rims */
    MACH_HATS,
    MACH_CYMBAL,
    MACH_TOM,
    MACH_PERC,
    MACH_BASS,         /* M8: X0X's 303 (16 sounds), then 21 basses by musical role (mach_303.c) */
    MACH_SYNTH,        /* M9: SYNTH — SLOOP 3 e-pianos/organs + Clipper MACRO + Mini-Tone SY CHIP (mach_synth.h) */
    MACH_JUNO,         /* M10: fm-106's Juno-106 with its 128 factory patches (juno.h) */
    MACH_STAB,         /* M11: BOB STAB — 5-mode Dub/Detroit/Rave/Organ/UKG Brass chord stab (mach_stab.h) */
    MACH_FM,           /* M12: FM-4BOB — 16-preset 4-op Digitone x TX81Z FM synthesizer (mach_fm.h) */
    MACH_COUNT         /* 13 */
} MachineId;

#define BASS_N303 6              /* MACH_BASS: 0..5 are the six classic 303s (shared knobs via BASS_SHARE) */
#define BASS_NPRE 10             /* 6..15: ten 303 presets, each with its own knobs and level (mach_303.c) */
#define BASS_NFM  13             /* internal bv 0..12: FMini-1's Minimoog basses */
#define BASS_NBG  4              /* internal bv 13..16: Bigorna's basses */
#define BASS_NMT  4              /* internal bv 17..20: Mini-Tone's basses */
#define BASS_NVOX (BASS_NFM + BASS_NBG + BASS_NMT)
#define BASS_PRE0 BASS_N303
#define BASS_VOX0 (BASS_N303 + BASS_NPRE)
#define BASS_COUNT (BASS_VOX0 + BASS_NVOX)
extern uint8_t bv_order[BASS_NVOX];
#define BASS_IS_303(algo) ((uint32_t)(algo) < (uint32_t)BASS_VOX0)
#define BASS_VOX_IDX(algo) ((uint32_t)((algo) - BASS_VOX0) < (uint32_t)BASS_NVOX ? (int)bv_order[(algo) - BASS_VOX0] : 0)
#define BASS_SHARE(a, b) ((a) == (b) || ((uint32_t)(a) < BASS_N303 && (uint32_t)(b) < BASS_N303))   /* one set of knobs: the first six */
#define SYNTH_COUNT 16           /* MACH_SYNTH: 3 e-pianos, 3 organs, 6 MACRO, 4 SY CHIP */
#define STAB_COUNT 5             /* MACH_STAB: DUB MIN7, DETROIT CHRD, RAVE STAB, DUB ORGAN, UKG BRASS */
#define STAB_NCHORDS 12          /* 12 chord voicings on SRC K1 SHAPE */
#define FM_COUNT 16              /* MACH_FM: 16 Digitone x TX81Z 4-op FM presets */
#define DR_NENG 7                /* MACH_KICK .. MACH_PERC */
#define DR_IS(inst) ((uint32_t)(inst) - (uint32_t)MACH_KICK < (uint32_t)DR_NENG)

typedef enum VMode {
    VMODE_MONO = 0,
    VMODE_MONO_LEGATO,
    VMODE_CHORD1,
    VMODE_POLY
} VMode;

/* Voice.flags bitmask */
#define VF_PROTECT  (1u << 0)   /* active attack protected from voice stealing (BD/SD/303) */
#define VF_DRUM_BUS (1u << 1)   /* routes to un-ducked dry drum bus sc_dl/sc_dr */
#define VF_IS_SCW   (1u << 2)   /* DT-SMP playing 256-sample int16_t SCW */
#define VF_LOOP     (1u << 3)   /* DT-SMP forward loop active */

/* Filter types (FLTR K4) */
enum {
    FLT_LP2 = 0,
    FLT_LP4,
    FLT_BP,
    FLT_HP2,
    FLT_DJ,
    FLT_NTYPES
};

/* LFO trigger modes */
enum {
    LFO_FREE = 0,
    LFO_TRIG,
    LFO_ONE,
    LFO_NMODES
};

/* LFO destinations (LFO K4) */
enum {
    LFOD_CUTOFF = 0,
    LFOD_PITCH,
    LFOD_K1,
    LFOD_K2,
    LFOD_K3,
    LFOD_K4,
    LFOD_AMP,
    LFOD_PAN,
    LFOD_COUNT
};

typedef struct MachineMeta {
    uint8_t def_vmode;          /* VMODE_* */
    uint8_t def_drum_bus;       /* 1 = one-shot un-ducked dry drum bus (SAMPLER and the drums) */
    uint8_t protect;            /* 1 = VF_PROTECT on active attack */
    uint8_t cost;               /* percent of one core a voice takes, measured: the core split (a drum has its own, drums.c) */
    uint8_t has_accent;         /* 1 = Edit+Key / vel>=115 accent boost (ACID/303) */
    uint8_t def_flt[4];         /* cutoff, reso, fenv (50=0), type */
    uint8_t def_amp[4];         /* atk, dec, rel, drive */
    uint8_t def_level;          /* healthy default track level on machine swap (0..100) */
} MachineMeta;

extern const MachineMeta mach_meta[MACH_COUNT];

/* Core-0 ADPCM/SCW prefetch payload inside VJob (100% SRAM, zero Core-2 XIP reads) */
#define ADPCM_PREFETCH_BYTES 48u   /* up to 96 nibbles >= max 32*2.70 + 2 per CTRL block */

/* Curated Factory Sound Pool (64 presets in XIP .rodata, lockable per step via BK9 / Sound Lock) */
#define SOUND_POOL_COUNT 64u
typedef struct SoundPreset {
    char name[12];              /* fixed inline string: 100% XIP .rodata, zero .data SRAM */
    uint8_t inst;               /* MachineId */
    uint8_t algo;               /* Sample ID (M0) or variant */
    uint8_t src[4];             /* SRC K1..K4 (a drum or the JUNO: 255, its own) */
    uint8_t flt[4];             /* FLTR cut, res, fenv, type */
    uint8_t amp_dec;            /* AMP decay */
    uint8_t amp_drv;            /* AMP drive (a drum or the JUNO: 255, its own) */
} SoundPreset;

extern const SoundPreset sound_pool[SOUND_POOL_COUNT];
void sound_preset_src(const SoundPreset *sp, uint8_t src[4], uint8_t *drv);   /* its SRC K1..K4 and DRIVE */

struct Voice;
struct Blk;
struct VJob;

void dtsmp_dsp_init(void);
void dtsmp_begin_block(void);
void dtsmp_prefetch(struct Voice *v, const struct Blk *b, struct VJob *j, int slot);
const char *dtsmp_sample_name(int sample_id);
uint8_t dtsmp_sample_cat(int sample_id);
const uint8_t *dtsmp_sample_wave(int sample_id);
int dtsmp_sample_is_scw(int sample_id);
int dtsmp_sample_is_drum(int sample_id);
float dtsmp_voice_progress(const struct Voice *v);
