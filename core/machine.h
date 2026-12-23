/* BOB-OS V08 — Unified 13-Machine Vtable & Voice Metadata.
 * Any of T1..T8 can load any of M0..M12; all .c1_text DSP renderers overwrite out[n] = sig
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
    MACH_BASS_303,     /* M8: 2x-OS PolyBLEP Acid Diode (18dB) / Moog Ladder (24dB) */
    MACH_FM_4OP,       /* M9: Digitone-Style 8-Algo 4-Operator FM */
    MACH_VA_POLY,      /* M10: Dual PolyBLEP Saw/PWM Poly + Stereo Dimension Chorus */
    MACH_DUB_CHORD,    /* M11: 1-Slot 4-Note Paraphonic Dub/House Chord Generator */
    MACH_WAVE_SCW,     /* M12: Linearly Interpolated 2D Wavetable + Pitch-Tapered Folder */
    MACH_COUNT         /* 13 */
} MachineId;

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
    uint8_t cost;               /* Core 2 LPT weight */
    uint8_t has_accent;         /* 1 = Edit+Key / vel>=115 accent boost (ACID/303) */
    int8_t  chorus_knob;        /* 0..3 = k[idx] drives shared stereo chorus, -1 = none */
    uint8_t def_flt[4];         /* cutoff, reso, fenv (50=0), type */
    uint8_t def_amp[4];         /* atk, dec, rel, drive */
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
    uint8_t src[4];             /* SRC K1..K4 (a drum: 255, its own) */
    uint8_t flt[4];             /* FLTR cut, res, fenv, type */
    uint8_t amp_dec;            /* AMP decay */
    uint8_t amp_drv;            /* AMP drive (a drum: 255, its own) */
} SoundPreset;

extern const SoundPreset sound_pool[SOUND_POOL_COUNT];
void sound_preset_src(const SoundPreset *sp, uint8_t src[4], uint8_t *drv);   /* its SRC K1..K4 and DRIVE */

struct Voice;
struct Blk;
struct VJob;

void dtsmp_dsp_init(void);
void dtsmp_prefetch(struct Voice *v, const struct Blk *b, struct VJob *j, int slot);
const char *dtsmp_sample_name(int sample_id);
uint8_t dtsmp_sample_cat(int sample_id);
const uint8_t *dtsmp_sample_wave(int sample_id);
int dtsmp_sample_is_scw(int sample_id);
int dtsmp_sample_is_drum(int sample_id);
float dtsmp_voice_progress(const struct Voice *v);
