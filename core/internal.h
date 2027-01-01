/* h1 - what the core's files share. Not for ports.
 * BOB-OS V08 ("Digitakt + Syntakt" 8-Track Universal Engine Rebuild). */
#pragma once
#include <stddef.h>
#include "h1.h"
#include "mathx.h"
#include "gfx.h"
#include "machine.h"
#include "adpcm_rom.h"
#define H1_TSIN_BV 1                             /* tsin() shares SRAM bv_sine[1025] (+8,196 B SRAM) */

#define NVOICE 16                /* unified 16-voice pool across all 8 tracks (T1..T8) w/ 8-voice per-track cap */
#define NINST  MACH_COUNT        /* 11 machines */
#define NALGO  16                /* variants a machine may have: drums up to 16, synths NALGO_SYN (M0 selects 0..SMP_COUNT-1) */
#define NALGO_SYN 8
#define CTRL   32                /* frames per control block: envelopes, LFO, SVF, ADPCM prefetch */
#define SCOPE_N 512
#define NTRK   8                 /* 8 universal Digitakt/Syntakt tracks T1..T8 */

/* big zeroed buffers: the device puts them in its .pool RAM (fm1-base PLAT_POOL) */
#if defined(H1_DEVICE) && !defined(PLAT_HOST)
#define H1_POOL __attribute__((section(".pool")))
#define H1_RAM_DSP __attribute__((section(".c1_text")))
#define H1_HOT __attribute__((section(".data.hot"), aligned(4)))   /* a table the sound reads all the time */
static inline __attribute__((always_inline)) void *h1_far_ptr(void *fn) {
    void *volatile p = fn;
    return p;
}
#define H1_FAR(fn) ((__typeof__(&(fn)))h1_far_ptr((void *)&(fn)))
#else
#define H1_POOL
#define H1_RAM_DSP
#define H1_HOT
#define H1_FAR(fn) (&(fn))
#endif

/* ---- unified per-track channel strip (SRC + FLTR + AMP + LFO) ------------------------- */
typedef struct TrackStrip {
    uint8_t src[4];              /* 0..100: Machine SRC K1..K4 */
    uint8_t flt[4];              /* [0] cutoff 0..100, [1] reso 0..100, [2] fenv 0..100 (50=0), [3] type 0..4 */
    uint8_t amp[4];              /* [0] atk 0..100, [1] dec 0..100, [2] rel 0..100, [3] drive 0..100 */
    uint8_t lfo[4];              /* [0] wave 0..5, [1] speed 0..100, [2] depth 0..100 (50=0), [3] dest 0..7 */
    uint8_t lfo_mode;            /* LFO_FREE / LFO_TRIG / LFO_ONE */
} TrackStrip;

/* ---- voices --------------------------------------------------------------------------- */
#define VT_NONE 0x7Fu            /* Voice.trk: unassigned */
#define VT_SEQ  0x80u            /* Voice.trk: a sequencer track's note */
typedef struct Voice {
    uint8_t stage;               /* 0 off, 1 attack, 2 decay, 3 sustain, 4 release */
    uint8_t gate;
    uint8_t note;
    uint8_t idx;
    uint8_t part;                /* PART(inst, algo), 0 = never used */
    uint8_t seq;                 /* 2: sequencer track (V_SEQ); 0: live hand/keys */
    uint8_t vel;                 /* 1..127 */
    uint8_t declick;             /* 1: taken over while sounding -> crossfade v->tail */
    uint8_t trk;                 /* VT_SEQ | T for seq track T, or T (0..7) for live track T */
    uint8_t glide;               /* 1: sequencer slide glide */
    uint8_t flags;               /* VF_PROTECT | VF_DRUM_BUS | VF_IS_SCW | VF_LOOP | VF_DJ_HP | VF_FTYPE */
    uint8_t flags2;              /* a drum or a 303: 1 = struck while it sounds */
    uint8_t sample;              /* full sample ID (0..SMP_COUNT-1 on M0) or algo (0..7 on M1..M9) */
    uint32_t serial;             /* counts note-ons */
    uint32_t stamp;              /* allocation order */
    f32 pitch;                   /* MIDI note, gliding, before bends */
    f32 target;
    f32 env, env_prev;
    f32 age;                     /* seconds since note began */
    f32 pan;                     /* -1..1 */
    f32 r1, r2;                  /* per-note random seeds */
    f32 ph[6];                   /* oscillator phases, in turns */
    f32 s[18];                   /* machine state (expanded to 18 floats for Wave 3..5 synth headroom) */
    f32 flt_s[4];                /* per-voice ZDF SVF state (stage 1 ic1/ic2, stage 2 ic1/ic2) */
    f32 flt_g, flt_k;            /* per-voice smoothed SVF coeffs (eliminates block-rate zipper stepping) */
    uint32_t u[3];               /* machine u32 state (DT-SMP: u0=(int32_t)pred, u1=step_idx, u2=len_frames) */
    uint32_t q[4];               /* machine q16 state (DT-SMP: q0=idx/pos_q16, q1=frac_q16, q2=end, q3=loop_pt) */
    f32 vamp, vk, vlp[2];        /* velocity gain + 2-pole brightness LP */
    f32 last, tail;              /* declick continuity */
} Voice;

/* Core-0 -> Core-2 per-voice job struct (in RAM. Core 2 may read flash and run from it: the base never turns the flash off
 * while a job runs. It is only slower) */
typedef struct VJob {
    const struct InstDef *def;
    void (*render)(Voice *v, const struct Blk *b, f32 *out, int n); /* SRAM copy of def->render */
    const struct Blk *b;
    const int16_t *scw;          /* SRAM pointer to 256-sample SCW when VF_IS_SCW */
    f32 att, kd, sus, kr, kg, kslide, dt;
    f32 flt_cut, flt_reso, flt_env_amt, drive;
    uint8_t flt_type;
    uint8_t cut_q[4];            /* fit_cut */
#if ADPCM_COUNT > 0
    uint8_t adpcm_avail;         /* prefetched ADPCM nibbles in adpcm[] */
    uint8_t adpcm_loop_at;       /* nibble index where loop wraps (0xFF = none in this block) */
    uint8_t adpcm_loop_idx;      /* IMA step index at loop wrap */
    int16_t adpcm_loop_pred;     /* IMA predictor at loop wrap */
    uint8_t dtsmp_loop_req;      /* unsmoothed integer LEN == 100 loop request (zero slew race) */
    uint8_t dtsmp_full_req;      /* unsmoothed integer LEN == 99 full one-shot request */
#endif
    uint8_t fast_atk;            /* 1 = one-shot drum ATK==0: instant full level w/ 12-sample de-click ramp */
    uint8_t drum;                /* 1 = a drum: starts as its source does, no ramp; 2 = the 303, 3 = the JUNO: their own envelope */
    uint32_t adpcm_inc;          /* Q16 sample increment for this CTRL block */
#if ADPCM_COUNT > 0
    uint8_t adpcm[ADPCM_PREFETCH_BYTES];
#endif
} VJob;

/* ---- saved parameters ----------------------------------------------------------------- */
typedef struct InstParams {
    uint8_t knob0[4];            /* 0..100 defaults */
    uint8_t algo;                /* 0..SMP_COUNT-1 (M0) or 0..7 (M1..M8) */
    uint8_t env[4];              /* attack, decay, release, drive (v12) / ADSR (pre-v12) */
    uint8_t lfo[4];              /* wave, speed, depth, dest */
    uint8_t fx[4];               /* the FX page's four (none now: kept in the songs for what comes) */
    uint8_t arp[4];              /* mode, rate, range, gate */
    uint8_t mix[3];              /* [IP_CUT] 0..100: attenuation (vol = 100 - mix[0]) */
} InstParams;
#define IP_CUT 0

#define H1_MAGIC 0x31483148u     /* "H1H1" */
#define H1_VERSION 29u

/* Per-track MIDI routing mode (bits [6:5] of midi_cfg[t]) */
enum {
    MIDI_TRK_INT  = 0u,          /* internal DSP only (default) */
    MIDI_TRK_EXT  = 1u,          /* external MIDI out only: 0 internal voices allocated */
    MIDI_TRK_BOTH = 2u           /* internal DSP + external MIDI out simultaneously */
};

/* Global MIDI Clock Out mode (bits [1:0] of midi_g[0]) */
enum {
    MIDI_CLK_OFF  = 0u,          /* no clock or transport out (default) */
    MIDI_CLK_SEND = 1u,          /* 24 PPQN 0xF8 + 0xFA START + 0xFC STOP */
    MIDI_CLK_CONT = 2u           /* 24 PPQN 0xF8 + 0xFA first start / 0xFB CONTINUE after stop + 0xFC STOP */
};

/* Global MIDI CC Out mode (bits [3:2] of midi_g[0]) */
enum {
    MIDI_CC_OFF   = 0u,          /* no CCs out (default) */
    MIDI_CC_KNOB  = 1u,          /* hand K1..K4 turns -> CC 20..23 on active track's channel */
    MIDI_CC_PLK   = 2u           /* hand K1..K4 + deduplicated step/pool P-locks (CC 20..23, 74, 71) + snap-back */
};

#define MIDI_PORT_USB (1u << 0)
#define MIDI_PORT_BLE (1u << 1)
#define MIDI_BLE_BOOT (1u << 7)  /* Phase 2: persistent BLE radio enable at boot */

#define MIDI_CFG_PACK(ch, mode)  ((uint8_t)(((ch) & 0x1Fu) | (((mode) & 3u) << 5)))
#define MIDI_CFG_CH(cfg)         ((uint8_t)((cfg) & 0x1Fu))      /* 0 = OFF, 1..16 = Ch 1..16 */
#define MIDI_CFG_MODE(cfg)       ((uint8_t)(((cfg) >> 5) & 3u))
#define MIDI_CFG_DEFAULT(t)      MIDI_CFG_PACK((uint8_t)((t) + 1u), MIDI_TRK_INT)
#define OV_MIDI_NEW              2u                              /* st.trk_ov_flags bit 1: newer MIDI out edit than Song */
/* Version 16: 12 machines (the JUNO for VA-POLY and WAVE). Any other version is refused: machine and variant numbers moved. */
#define NSLOT 16                 /* kept at 16 for clean binary layout compatibility */
#define H1_OLD_NINST 14u
#define H1_OLD_NALGO 8u
#define H1_V11_NALGO 9u
#define H1_OLD_SNOTE 4u
#define H1_OLD_NSTEP 64u
#define H1_OLD_NSNOTE 8u
#define H1_OLD_NLAYER 16u
#define H1_VERSION_4_SIZE  ((offsetof(H1Old, steps) + H1_OLD_NSTEP * H1_OLD_SNOTE + 3u) & ~3u)
#define H1_VERSION_5_SIZE  ((offsetof(H1Old, steps) + H1_OLD_NSTEP * H1_OLD_SNOTE * 2u + 3u) & ~3u)
#define H1_VERSION_6_SIZE  ((offsetof(H1Old, step_vel) + 3u) & ~3u)
#define H1_VERSION_8_SIZE  sizeof(H1Old)
#define H1_VERSION_10_SIZE sizeof(H1V10)
#define H1_VERSION_11_SIZE sizeof(H1V11)
#define H1_VERSION_12_PREV_SIZE ((offsetof(H1State, trk_ov_mask) + 3u) & ~3u)
#define VF_DJ_HP       (1u << 4) /* FLT_DJ side tracker (0=LP, 1=HP) for zero-chirp crossing */
#define VF_FTYPE_SHIFT 5u
#define VF_FTYPE_MASK  (7u << VF_FTYPE_SHIFT)
#define VF2_STEREO     (1u << 7) /* Voice.flags2: Mid/Side stereo side-channel active in eng_vside[] */
int juno_cat_jump(int cur, int dir);
const char *juno_cat_name(int algo);
void juno_cat_toast(int algo);

typedef struct H1OldLayer {
    uint8_t part, open, knob[4], env[4], lfo[4], rsv[2];
} H1OldLayer;
#define VEL_FM(v) (0.3f + 0.7f * (f32)(v)->vel * (1.0f / 127.0f))

typedef struct H1Old {           /* v4..v8 layout (offsets only) */
    uint32_t magic;
    uint8_t version, inst;
    int8_t octave;
    uint8_t hud, keys[4], glo[4], seq[8];
    InstParams ip[H1_OLD_NINST];
    uint8_t ink[H1_OLD_NINST][3];
    uint8_t rsv[5];
    uint8_t steps[H1_OLD_NSTEP][H1_OLD_NSNOTE];
    uint8_t step_part[H1_OLD_NSTEP][H1_OLD_NSNOTE];
    uint8_t knob[H1_OLD_NINST][H1_OLD_NALGO][4];
    uint8_t step_vel[H1_OLD_NSTEP][H1_OLD_NSNOTE];
    uint8_t step_lay[H1_OLD_NSTEP][H1_OLD_NSNOTE];
    H1OldLayer layer[H1_OLD_NLAYER];
} H1Old;

typedef struct H1V10 {           /* v9..v10 layout (3344 B) */
    uint32_t magic;
    uint8_t version, inst;
    int8_t octave;
    uint8_t hud, keys[4], glo[4], seq[8];
    InstParams ip[NSLOT];
    uint8_t ink[NSLOT][3];
    uint8_t ninst;
    uint8_t rsv[4];
    uint8_t steps[H1_OLD_NSTEP][H1_OLD_NSNOTE];
    uint8_t step_part[H1_OLD_NSTEP][H1_OLD_NSNOTE];
    uint8_t knob[NSLOT][H1_V11_NALGO][4];
    uint8_t step_vel[H1_OLD_NSTEP][H1_OLD_NSNOTE];
    uint8_t step_lay[H1_OLD_NSTEP][H1_OLD_NSNOTE];
    H1OldLayer layer[H1_OLD_NLAYER];
} H1V10;

typedef struct H1V11 {           /* v11 layout (Step 5b V07) */
    uint32_t magic;
    uint8_t version, inst;
    int8_t octave;
    uint8_t hud, keys[4], glo[4], seq[8];
    InstParams ip[NSLOT];
    uint8_t ink[NSLOT][3];
    uint8_t ninst;
    uint8_t rsv[4];
    uint8_t knob[NSLOT][H1_V11_NALGO][4];
} H1V11;

typedef struct H1State {
    uint32_t magic;
    uint8_t version;
    uint8_t inst;                /* active track's machine ID (0..NINST-1) */
    int8_t octave;               /* -2..2 */
    uint8_t hud;                 /* pinned HOME macro strip */
    uint8_t keys[4];             /* root, scale, glide, hold */
    uint8_t glo[4];              /* tempo, swing, tune, bright */
    uint8_t seq[8];              /* seq[5]: click (REC/ON/OFF) */
    InstParams ip[NSLOT];
    uint8_t ink[NSLOT][3];
    uint8_t ninst;
    uint8_t rsv[4];
    uint8_t knob[NSLOT][NALGO][4];
    uint8_t active_trk;          /* 0..7 active Digitakt track */
    uint8_t chromatic;           /* 0/1 27-key piano, set on ARP | KEYS */
    uint8_t v08_pad[2];
    TrackStrip trk[NTRK];        /* per-track standalone/default strip synced with active pattern */
    uint8_t trk_ov_mask;         /* bit t: State v12 holds newer track edit than saved Song */
    uint8_t trk_ov_flags;        /* bit 0: skip auto-loading old Song on boot (set by ALL RESET) */
    uint8_t trk_ov_inst[NTRK];   /* per-track machine override */
    uint8_t trk_ov_algo[NTRK];   /* per-track sample/algo override */
    uint8_t trk_ov_lvl[NTRK];    /* per-track level override (0..100) */
    uint8_t trk_ov_pad[2];
    uint8_t midi_cfg[NTRK];      /* 8 B: T1..T8 channel (0..16) + route (INT/EXT/BOTH) */
    uint8_t midi_g[2];           /* 2 B: [0] clk | (cc<<2); [1] port mask | MIDI_BLE_BOOT */
    uint8_t midi_pad;            /* 1 B explicit pad -> fw_stamp stays 4-byte aligned */
    uint32_t fw_stamp;           /* build stamp: fresh flash of a new commit resets to ideal first-open state */
} H1State;

void h1_state_apply_ov(void);    /* applies st.trk_ov_mask onto Pattern A after song boot */
void h1_state_touch(void);       /* marks State v12 dirty for auto-save */

/* ---- persistent user sound presets (16 slots in OBJ_UPRESET flash) -------------------- */
#define H1_UPRESET_MAGIC 0x31525355u /* "USR1" */
#define H1_UPRESET_VER   1u
#define UPF_VMODE_MASK   0x07u
#define UPF_DRUM_BUS     (1u << 3)
#define UPF_CHORUS       (1u << 4)
#define UPF_HAS_CHORUS   (1u << 5)

typedef struct UserPreset {
    uint8_t    valid;            /* 0 = empty, 1 = occupied */
    uint8_t    inst;             /* 0..NINST-1 */
    uint8_t    algo;             /* 0..NALGOS(inst)-1 */
    uint8_t    flags;            /* UPF_* (vmode, drum_bus, chorus send) */
    TrackStrip strip;            /* 17 B: src[4], flt[4], amp[4], lfo[4], lfo_mode */
    uint8_t    rev_send;         /* 0..100 */
    uint8_t    del_send;         /* 0..100 */
    uint8_t    level;            /* 0..100 */
    int8_t     pan;              /* -50..+50 */
    char       name[12];         /* null-terminated label (<= 11 chars + '\0') */
    uint8_t    pad[3];           /* explicit pad -> 40 B per slot, 4-byte aligned */
} UserPreset;

typedef struct UserPresetStore {
    uint32_t   magic;
    uint16_t   version;
    uint16_t   reserved;
    UserPreset slot[H1_UPRESET_N];
} UserPresetStore;

extern UserPresetStore upresets;
void h1_upresets_init(void);
void h1_upresets_clear_all(void);
void h1_upresets_touch(void);
void h1_upreset_set_name(char dst[12], int inst, int algo);

#define KNOBS(inst, algo) (st.knob[inst][(uint32_t)(algo) < NALGO ? (uint32_t)(algo) : 0u])
#define KNOBS_NOW(inst) KNOBS(inst, st.ip[inst].algo < NALGO ? st.ip[inst].algo : 0u)
void knobs_default(int inst, int algo);
void strip_default(TrackStrip *ts, int inst, int algo);
void strip_algo(TrackStrip *ts, int inst, int algo, int from);   /* another algorithm on the same machine: a drum or a Juno patch brings its own settings */
uint8_t v08_migrate_inst(uint8_t old_inst);      /* maps legacy 14-inst index (0..13) -> V08 MachineId (0..8) */

#define INST_VOL(inst) (100 - (st.ip[inst].mix[IP_CUT] <= 100 ? st.ip[inst].mix[IP_CUT] : 0))

#define PART(inst, algo) ((uint8_t)(1u + (uint32_t)(inst) * NALGO + ((uint32_t)(algo) < NALGO ? (uint32_t)(algo) : 0u)))
#define PART_SOME(p) ((uint32_t)(p) - 1u < (uint32_t)(NINST * NALGO))
#define PART_INST(p) (PART_SOME(p) ? (int)(((uint32_t)(p) - 1u) / NALGO) : 0)
#define PART_ALGO(p) (PART_SOME(p) ? (int)(((uint32_t)(p) - 1u) % NALGO) : 0)

extern H1State st;

#ifdef __clang__
#define SMALL __attribute__((minsize))
#define APART __attribute__((minsize, noinline))
#else
#define SMALL
#define APART
#endif

/* ---- what a machine's DSP gets every control block ------------------------------------ */
typedef struct Blk {
    f32 k[4];                    /* SRC K1..K4, 0..1: smoothed + LFO modulated */
    int algo;                    /* 0..7 variant (or 0..SMP_COUNT-1 sample ID for M0:DT-SMP) */
    f32 sr, isr;
    f32 lfo;                     /* -1..1 */
    f32 bend;                    /* semitones added to every voice */
    f32 time;                    /* seconds since boot */
    f32 bpm;
    f32 step;                    /* seconds elapsed in this block */
    f32 post_g;                  /* 0..1 post scale */
} Blk;

/* ---- what the OLED dashboard gets every frame ----------------------------------------- */
typedef struct VVoice {
    uint8_t on, gate, note;
    uint8_t vel;
    uint8_t seq;
    uint8_t trk;
    uint8_t sample;
    uint32_t serial;
    f32 pitch, env, age, progress;
} VVoice;

typedef struct Vis {
    f32 t, dt;
    f32 k[4];
    int algo, algo_prev;
    f32 algo_t;
    f32 enter;
    int fresh;
    VVoice v[NVOICE];
    f32 level;
    f32 trk_lvl[NTRK];           /* live per-track VU/peak level (0..1) for animated OLED 1..8 boxes */
    f32 lfo;
    f32 lfo_ph;
    f32 beat;
    f32 sc_gr;
    uint32_t notes;
    f32 last_pitch;
    uint32_t hand;
    f32 hand_pitch;
    const f32 *scope;
    int scope_pos;
    uint32_t *rng;
} Vis;

typedef struct InstDef {
    const char *name;
    uint8_t ink[3];
    const char *knob[4];
    const char *algo[NALGO];
    InstParams def;
    f32 gain;
    void (*block)(const Blk *b);
    void (*note)(Voice *v, const Blk *b);
    void (*render)(Voice *v, const Blk *b, f32 *out, int n);
    void (*post)(const Blk *b, f32 *l, f32 *r, int n);
    void (*draw)(const Vis *vis);
    void (*accent)(Voice *v);    /* optional Core-0 accent hook on legato/slide vel>=115 (e.g. ACID/303) */
} InstDef;

extern const InstDef mach_dt_smp, mach_kick, mach_snare, mach_clap, mach_hats, mach_cymbal, mach_tom, mach_perc,
                     mach_bass, mach_juno, mach_synth, mach_stab;
extern const uint8_t dr_count[DR_NENG];
extern const InstDef *const insts[NINST];

static inline int nalgos_of(int i)
{
    return i == MACH_DT_SMP ? (int)SMP_COUNT : DR_IS(i) ? (int)dr_count[i - MACH_KICK] : i == MACH_BASS ? BASS_COUNT : i == MACH_JUNO ? 128 : i == MACH_SYNTH ? SYNTH_COUNT : i == MACH_STAB ? STAB_COUNT : i == MACH_FM ? FM_COUNT : NALGO_SYN;
}
#define NALGOS(i) nalgos_of(i)
#define TRK_OWN(i) (DR_IS(i) || (i) == MACH_BASS)      /* its sound's state is the track's (drums.h) */
static inline int part_ok(uint32_t p) { return PART_SOME(p); }

/* ---- settings pages ------------------------------------------------------------------- */
enum { PG_HOME, PG_FX, PG_KEYS, PG_ENV, PG_LFO, PG_GLO, PG_ARP, PG_MIDI, PG_SETUP, PG_PLAY, PG_RESET, PG_FLTR, PG_SPACE, PG_MFLT, PG_ECHO, NPAGE };
#define PG_BUTTONS PG_MIDI

enum { OPT_CHAN, OPT_BEND, OPT_WHEEL, OPT_PEDAL, OPT_ANIM, OPT_JOSC, OPT_SCREEN, OPT_LEDS,
       OPT_FX, OPT_MAXVOL, OPT_KEYVEL, OPT_TRANS, OPT_VOICE, OPT_RECSTART, NOPT };
#define VOICE_POLY   0
#define VOICE_MONO   1
#define VOICE_LEGATO 2
enum { LEDS_PLAYED = 0, LEDS_SCALE, LEDS_NOBEAT, LEDS_ALLLO, LEDS_ALLMED, LEDS_ALLHI, LEDS_COUNT };
#define TRANS_MID 12
extern const uint8_t KEYVEL[];
extern uint8_t opt[NOPT];
void opt_unpack(void);
void opt_pack(void);
enum { PK_PCT, PK_ENUM, PK_INT };

typedef struct ParamDef {
    const char *name;
    uint8_t kind;
    uint8_t max;
    uint8_t min;
    int8_t show_off;
    const char *const *opts;
} ParamDef;

typedef struct PageDef {
    const char *title;
    ParamDef p[4];
} PageDef;

extern const PageDef pages[NPAGE];
const ParamDef *page_param(int page, int i);
uint8_t *page_value(int page, int i);

/* ---- engine (synth.c) ----------------------------------------------------------------- */
enum { EV_NOTE_ON = 1, EV_NOTE_OFF, EV_PANIC, EV_INST, EV_UNLATCH,
       EV_CUE, EV_SUSTAIN, EV_SQ_ON, EV_SQ_OFF, EV_POOL_AUD, EV_TRK_LOCK,
       EV_MIDI_FLUSH, EV_MIDI_CC };
enum { CLICK_REC, CLICK_ON, CLICK_OFF };
enum { CUE_TILT, CUE_PIP, CUE_TURBO, CUE_ORBIT, CUE_COZY, CUE_KOI, CUE_HAUNT, NCUE };
#define eng_cue(i) eng_post(EV_CUE, (i))
uint32_t eng_cues(void);

void eng_init(uint32_t sample_rate);
void eng_post(int type, int a);
void eng_post_trk_lock(int trk, int slot, int val);
void eng_post_note(int on, int note, int vel, int from_midi);
void eng_post_midi_flush(int trk);               /* trk 0..7, or 0xFF = all tracks */
void eng_post_midi_cc(int trk, int k_idx, uint8_t val7); /* k_idx 0..3 -> CC 20..23 */
uint8_t eng_midi_trk_act(int trk);               /* live activity pulse counter for PG_MIDI OLED */
void eng_midi_reset_paused(void);                /* clears sq_paused on ALL RESET / NEW SONG */
extern void (*eng_midi_fn)(uint8_t status, uint8_t d1, uint8_t d2);
extern void (*eng_ble_fn)(int on);
extern uint8_t ui_ble_state, ui_ble_conn;
extern int32_t ui_ble_passkey;
void eng_render(int32_t *lr, uint32_t n);
void eng_stems(int16_t *(*get)(uint32_t off, uint32_t *run), uint32_t stride);
void eng_snapshot(Vis *vis);
f32 eng_voice_level(int i);      /* 0..1, its envelope now */
uint32_t eng_sounding_lo(void);
uint32_t eng_voices(void);
void eng_mout3(uint8_t status, uint8_t d1, uint8_t d2);
int eng_silent(void);
int h1_src_amp(int inst, int algo, int k);
#define SRC_CUT 4                /* (what it says for CUTOFF) */
/* where a knob's travel goes, sound by sound (fit.c) */
typedef struct { uint8_t cut[4], dec[4]; } Fit;
const Fit *fit_of(int inst, int algo);
/* CUTOFF at v, 0..1 (its locks, F.ENV and LFO in it): 96 of the knob for what is heard, the rest up to all the way open */
H1_INL f32 fit_cut(const uint8_t q[4], f32 v)
{
    f32 a, b, t = v * (1.0f / 0.24f);
    int i = (int)t;
    if (i > 3) { a = (f32)q[3]; b = 100.0f; t = (v - 0.96f) * 25.0f; }
    else { a = i ? (f32)q[i - 1] : 0.0f; b = (f32)q[i]; t -= (f32)i; }
    return (a + (b - a) * t) * 0.01f;
}
f32 fit_dec(const uint8_t q[4], int v);          /* DEC 0..94 (95: INF) */
f32 fit_atk(int v);                              /* ATK 0..100 */
uint8_t *h1_src_at(TrackStrip *ts, int inst, int algo, int k);
void eng_load(int pct);
void eng_late_fn(int (*late)(void));
void eng_clock_fn(uint32_t (*ticks)(void));
void eng_stage_take(uint32_t *t);
int eng_vcap(void);
int eng_jcap(void);
int eng_active_voices(void);
extern volatile f32 eng_bend, eng_wheel;

/* PUMP: a triggered volume envelope on the synth bus. Drums are never ducked. */
enum { PUMP_QUARTER, PUMP_EIGHTH, PUMP_HALF, PUMP_KICK, PUMP_NTRIG };
typedef struct ScParams {
    f32 amount;                  /* 0..1, 0 = off */
    f32 length;                  /* 0.10..1 of the trigger's cycle (of one beat for KICK) */
    uint8_t trig;                /* PUMP_QUARTER | PUMP_EIGHTH | PUMP_HALF | PUMP_KICK (any note on T1) */
    uint8_t shape;               /* 0 SOFT, 1 PUNCH, 2 HARD, 3 FLAT */
    uint8_t hit;                 /* 1 = T1 was struck in this block */
    uint8_t rest;                /* 1 = after STOP: what is left of the cycle goes fast */
    f32 bpm;
    f32 phase;                   /* 0..1 place in the cycle while the sequencer plays, < 0 = run free */
} ScParams;

enum { PUNCH_LP = 1 << 0, PUNCH_HP = 1 << 1, PUNCH_REPEAT = 1 << 2, PUNCH_CRUSH = 1 << 3 };
void eng_inst_track(int inst, int trk);
void eng_trk_lock(int trk, int k, int val);
void eng_view_pat(int pat);
uint8_t eng_trk_fires(int trk);
void eng_master_get(uint8_t v[5]);
void eng_master_put(const uint8_t v[5]);
void eng_master_open(int on);
uint8_t *eng_master_fx(void);
void eng_master_fx_sync(int slot, uint8_t val);
void ui_seq_sync_pat_from_song(uint8_t pat);
f32 eng_sc_gr(void);
f32 fx_sc_mix(void);
void fx_rumble_block(f32 *l, f32 *r, const f32 *kick_m, f32 amt, f32 tail, f32 sc_gain);
int fx_rumble_run(f32 *o, const f32 *kick_m, f32 amt, f32 tail, f32 sc_gain, int hit);
void fx_glue_block(f32 *l, f32 *r, f32 amt, uint8_t hpf_idx);
/* Global Juno MN3009 BBD Chorus (100% wet parallel pre-PUMP return, Core-2 job bit 25) */
extern f32 chorus_in[CTRL];
extern uint8_t chorus_fed;
void fx_chorus_init(f32 sr);
void fx_chorus_open(void);
int fx_chorus_ready(uint8_t mode, f32 amt);
void fx_chorus_job(void);
void fx_chorus_mix(f32 *l, f32 *r);
void fx_chorus_panic(void);
/* The global echo, after the RE-201 (fx_echo.c), core-2 job bit 26 */
enum {
    ECHO_OFF      = 0u,
    ECHO_RE_TAPE  = 1u,
    ECHO_RE_PP    = 2u,
    ECHO_RE_MULTI = 3u,
    ECHO_NMODE    = 4u
};
#define ECHO_FLAG_MODE_MASK 0x07u     /* (4..7: older songs; chain_sanitize makes them TAPE) */
#define ECHO_FLAG_FREE      0x08u
extern f32 echo_in_l[CTRL], echo_in_r[CTRL];
extern uint8_t echo_fed;
void fx_echo_init(f32 sr);
void fx_echo_open(void);
int  fx_echo_ready(uint8_t mode, uint8_t is_free, uint8_t k0, uint8_t k1, uint8_t k2, uint8_t k3, f32 bpm);
void fx_echo_job(void);
void fx_echo_mix(f32 *l, f32 *r);
void fx_echo_panic(void);
int  fx_echo_rings(void);
void fx_echo_idle(int idle);
/* 4-slot Mid/Side stereo voice side-channel (512 B SRAM, bit-identical 1-core vs 2-core) */
#define NVSIDE 4
extern f32 eng_vside[NVSIDE][CTRL];
extern int8_t eng_vside_slot[NVOICE];
f32 fx_glue_gr(void);
f32 fx_glue_in(void);
f32 fx_rumble_lvl(void);
void fx_rumble_cut(int cut);
f32 fx_sc_pump_ph(void);
f32 fx_pump_eval(f32 ph, f32 amount, f32 length, int shape, int synced);
void eng_rumble_set(f32 amt);
void eng_punch_set(uint8_t mask);
void eng_post_sq(int on, int part, int trk, int note, int vel);
int eng_one_voice(int trk);                      /* a tune's track with one voice: the last key wins, the one before comes back */
void eng_audition_pool(uint8_t trk, uint8_t pid);
void eng_live_roll_set(int trk, uint8_t rate, uint8_t curve);
void eng_speaker(int on);
void eng_two_cores(int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void));
extern Voice voices[NVOICE];
extern VJob vj_tab[NVOICE];
extern uint32_t eng_rng;

int scale_snap(int note);

/* ui.c / ui_seq.c */
void ui_init(void);
void ui_frame(uint32_t now_ms);
void ui_trk_oct_set(int8_t o);
void ui_trk_oct_sync(uint8_t t);
void ui_trk_oct_pat(uint8_t pat);
void ui_trk_oct_next(uint8_t from, uint8_t to);
void ui_trk_oct_inst(uint8_t t, uint8_t inst);
int ui_page(void);
int ui_perf_on(void);
int ui_reset_armed(void);
void ui_draw_pills(f32 y, const char *const *tabs, int n, int cur);
extern volatile uint8_t ui_seq_held_cnt;
int ui_seq_note_held_slow(int part, int trk, int note);
H1_INL int ui_seq_note_held(int part, int trk, int note)
{
    return ui_seq_held_cnt ? ui_seq_note_held_slow(part, trk, note) : 0;
}
int ui_seq_rec(void);
void ui_seq_sync_inst_vol(uint8_t inst, int vol);
void ui_seq_pull_inst_vols(void);
void ui_draw_oled_dashboard(const Vis *v, int active_trk, int chromatic);
void ui_oled_pulse_hdr(void);
void ui_oled_tick_pulse(f32 dt);
enum { AMP_IS_STRIP = -1, AMP_IS_303 = -2 };    /* ui_draw_fltr_amp_canvas's sus: 0..100 is the JUNO's SUSTAIN */

typedef enum { BAY_UNIPOLAR = 0, BAY_BIPOLAR = 1, BAY_STEPPED = 2, BAY_EMPTY = 3 } UiBayKind;
typedef struct {
    UiBayKind kind;
    f32       val;      /* UNIPOLAR: 0..1; BIPOLAR: -1..+1; STEPPED: step index (0..n_steps-1) */
    int       n_steps;  /* STEPPED: total discrete states (>= 2) */
    f32       base_val; /* Optional FX pattern-base hairline (0..1); < 0.0f disables */
} UiParamBay;
void ui_draw_param_bays4(const UiParamBay specs[4], int active_knob, f32 intro, f32 pulse);
void ui_draw_param_bays4_rect(const UiParamBay specs[4], int active_knob, f32 intro, f32 pulse, f32 by, f32 bh);
