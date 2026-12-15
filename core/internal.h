/* h1 - what the core's files share. Not for ports. */
#pragma once
#include <stddef.h>
#include "h1.h"
#include "mathx.h"
#include "gfx.h"

#define NVOICE 16
#define NSTEP 64                 /* the step sequencer's pattern, at most */
#define NSNOTE 8                 /* notes a step holds, at most */
#define NINST 16
#define NALGO 9                  /* algorithms an instrument may have: eight each, and LAVA a ninth (HOOVER) */
#define NLAYER 16                /* (the loop recorder's layers: only their room in the saved state is left) */
#define CTRL 32                  /* frames per control block: envelopes, LFO, coefficients */
#define SCOPE_N 512

/* big zeroed buffers: the device puts them in its .pool RAM (fm1-base PLAT_POOL) */
#ifdef H1_DEVICE
#define H1_POOL __attribute__((section(".pool")))
#else
#define H1_POOL
#endif

/* ---- the pictures' big buffers, in one place ---------------------------------------------
 * Only the instrument on the screen draws (ui.c: insts[st.inst]->draw), on the main loop, so KNOT's
 * cord bed, LAVA's field and INK's scroll can share their RAM: pic_take(st.inst) before each draw
 * clears it when the instrument drawn is another than last time (all three read as empty then). */
typedef struct InkCol { int16_t y[4]; uint8_t w[4]; uint8_t id[4]; } InkCol;
#define PIC_BED_WORDS ((FB_W + 31) / 32)
#define PIC_LAVA_GN (240 / 6 + 1)
#define PIC_INK_N 124
typedef union PicMem {
    uint32_t knot_bed[FB_H * PIC_BED_WORDS];      /* gfx.c g_bed_*: KNOT; all zero between frames */
    f32 lava[PIC_LAVA_GN * PIC_LAVA_GN];     /* inst_lava.c: made anew every frame */
    InkCol ink[PIC_INK_N];                   /* inst_ink.c: its scroll, cleared when it comes up */
} PicMem;
extern PicMem pic_mem;
void pic_take(int inst);

#define LFO_NSYNC 13                             /* LFO RATE 101..113: 101..107 legacy 4 BAR..1/16, 108..113 1/4D..1/32 */

/* ---- voices --------------------------------------------------------------------------- */
typedef struct Voice {
    uint8_t stage;               /* 0 off, 1 attack, 2 decay, 3 sustain, 4 release */
    uint8_t gate;
    uint8_t note;
    uint8_t idx;
    uint8_t part;                /* the instrument and algorithm it sounds with (PART), 0 = never used */
    uint8_t seq;                 /* 1: the sequencer started it, and the sequencer lets it go */
    uint8_t vel;                 /* the note's velocity, 1..127 (the panel's keys: 127) */
    uint8_t declick;             /* 1: it was taken over while it still sounded (voice_on_part) */
    uint8_t mstage;              /* mod env: 0 off, 1 attack, 2 decay */
    uint32_t serial;             /* counts note-ons: the picture sees a new note when it changes */
    uint32_t stamp;              /* allocation order */
    f32 pitch;                   /* MIDI note, gliding, before bends */
    f32 target;
    f32 env, env_prev;
    f32 menv;                    /* per-voice mod envelope, 0..1 */
    f32 age;                     /* seconds since the note began */
    f32 pan;                     /* -1..1 */
    f32 r1, r2;                  /* two random numbers per note */
    f32 ph[6];                   /* oscillator phases, in turns */
    f32 s[14];                   /* the instrument's own state */
    uint32_t u[3];
    uint32_t q[4];
    f32 vamp, vk, vlp[2];        /* velocity: the gain, the low-pass's coefficient (1: open) and its two poles */
    f32 last, tail;              /* the last sample it put in the mix (gain in, before the pan), and what is
                                  * left of a jump when it was taken over, dying away */
} Voice;

/* ---- saved parameters ----------------------------------------------------------------- */
typedef struct InstParams {
    uint8_t knob0[4];            /* 0..100. In an InstDef: where the four home knobs start, on every algorithm.
                                  * In a saved state they are what the knobs were before version 6, when the
                                  * algorithms of an instrument shared them; H1State.knob holds them now. */
    uint8_t algo;
    uint8_t env[4];              /* attack, decay, sustain, release: 0..100 */
    uint8_t lfo[4];              /* shape, rate, depth, target */
    uint8_t fx[4];               /* echo, time, space, tone */
    uint8_t arp[4];              /* mode, rate, range, gate */
    uint8_t mix[3];              /* [IP_CUT] 0..100: how far the instrument is turned down. Its volume is 100 less
                                  * that, kept this way round so a state saved before there was one (a zero here)
                                  * is at full. The other two: spare, zero. */
} InstParams;
#define IP_CUT 0

#define H1_MAGIC 0x31483148u     /* "H1H1" */
#define H1_VERSION 11u
/* Version 9 has room for NSLOT instruments of NALGO algorithms, and says in ninst how many it was saved
 * with: the slots from there on are taken as new when it is loaded, so instruments can be added without a
 * new version. Versions 4, 5, 6 and 8 are of fourteen instruments of eight algorithms (H1Old, below: only
 * its offsets are used), their parts packed in bits (PART_V8); 7 was never released. Version 8 is H1Old
 * and no more. Version 6 is it up to the steps' velocities: those, the steps' layers and the layers came
 * with version 8. Versions 4 and 5 are the same up to steps: there a step held four notes, not eight
 * (steps[NSTEP][4], then in version 5 step_part[NSTEP][4]), and there was no knob table: an instrument's
 * algorithms shared InstParams.knob0. h1_state_load reads all of them. */
#define NSLOT 16                 /* instruments the saved state has room for */
#define H1_OLD_NINST 14u
#define H1_OLD_NALGO 8u
#define H1_OLD_SNOTE 4u
#define H1_VERSION_4_SIZE ((offsetof(H1Old, steps) + NSTEP * H1_OLD_SNOTE + 3u) & ~3u)
#define H1_VERSION_5_SIZE ((offsetof(H1Old, steps) + NSTEP * H1_OLD_SNOTE * 2u + 3u) & ~3u)
#define H1_VERSION_6_SIZE ((offsetof(H1Old, step_vel) + 3u) & ~3u)
#define H1_VERSION_8_SIZE sizeof(H1Old)

/* A recorded layer of the loop recorder (gone): the state keeps its room, so the layout of a saved state does
 * not move, and h1_state_load empties it. */
typedef struct Layer {
    uint8_t part;
    uint8_t open;                /* 1 while its take goes on (never 1 in a saved state that is loaded) */
    uint8_t knob[4];
    uint8_t env[4];
    uint8_t lfo[4];
    uint8_t rsv[2];              /* [0] how far it is turned down, 0..100 (0: full); [1] LAY_MUTE, LAY_SOLO (0.3.1) */
} Layer;
/* An FM index by the note's velocity: the full index at 127 (every key of the panel), 0.3 of it at the softest */
#define VEL_FM(v) (0.3f + 0.7f * (f32)(v)->vel * (1.0f / 127.0f))
typedef struct H1Old {           /* what versions 4 to 8 saved: only its offsets are used, nothing is read through it */
    uint32_t magic;
    uint8_t version, inst;
    int8_t octave;
    uint8_t hud, keys[4], glo[4], seq[8];
    InstParams ip[H1_OLD_NINST];
    uint8_t ink[H1_OLD_NINST][3];
    uint8_t rsv[5];
    uint8_t steps[NSTEP][NSNOTE];
    uint8_t step_part[NSTEP][NSNOTE];
    uint8_t knob[H1_OLD_NINST][H1_OLD_NALGO][4];
    uint8_t step_vel[NSTEP][NSNOTE];
    uint8_t step_lay[NSTEP][NSNOTE];
    Layer layer[NLAYER];
} H1Old;

typedef struct H1State {
    uint32_t magic;
    uint8_t version;
    uint8_t inst;
    int8_t octave;               /* -2..2 */
    uint8_t hud;                 /* the knob strip pinned on the home screen */
    uint8_t keys[4];             /* root, scale, glide, hold */
    uint8_t glo[4];              /* tempo, swing, tune, bright */
    uint8_t seq[8];              /* mode (always step), the old steps' bars, meter, snap, step grid, click, (layers: unused) */
    InstParams ip[NSLOT];        /* (NSLOT: room for instruments to come, see H1_VERSION) */
    uint8_t ink[NSLOT][3];
    uint8_t ninst;               /* the instruments it was saved with */
    uint8_t rsv[4];
    uint8_t steps[NSTEP][NSNOTE];       /* the old step pattern (before seq.c, sq_import_old): note + 1, 0 = none */
    uint8_t step_part[NSTEP][NSNOTE];   /* the part each of those notes was played on (PART), 0 = none kept */
    uint8_t knob[NSLOT][NALGO][4];      /* 0..100: the four live modulations of the home screen, each algorithm its own */
    uint8_t step_vel[NSTEP][NSNOTE];    /* each step note's velocity, 0 = 127 (version 8) */
    uint8_t step_lay[NSTEP][NSNOTE];    /* (unused: the loop recorder's layers) */
    Layer layer[NLAYER];                /* (unused) */
    uint8_t v9_pad[3];                  /* matches v9 trailing struct alignment padding so lfo2 starts at 3344 */
    uint8_t lfo2[NSLOT][4];             /* LFO 2: shape, rate, depth, target (version 10) */
    uint8_t lfo_cfg[NSLOT][4];          /* LFO1 [0]=mode|pol<<2|ph<<4, [1]=slew|(ph_hi<<7); LFO2 [2..3] */
    uint8_t env_mod[NSLOT][4];          /* mod env: attack, decay, dest (0..5), amount (0..100, 50=0) */
    uint8_t opt_v11[16];                /* version 11 options: MIDI 2 (mode/auto/clk/map/macro) & layout (8T/12V vs 6T/16V) */
} H1State;
#define H1_VERSION_9_SIZE offsetof(H1State, lfo2)
#define H1_VERSION_10_SIZE offsetof(H1State, opt_v11)

static inline int lfo_cfg_mode(uint8_t c0) { int m = c0 & 3u; return m <= 2 ? m : 0; }
static inline int lfo_cfg_pol(uint8_t c0) { return (c0 >> 2) & 3u; }
static inline int lfo_cfg_phase(uint8_t c0, uint8_t c1) { int p = ((c0 >> 4) & 15u) | (((c1 >> 7) & 1u) << 4); return p < 24 ? p : 0; }
static inline int lfo_cfg_slew(uint8_t c1) { int s = c1 & 127u; return s <= 100 ? s : 100; }
static inline void lfo_cfg_set(uint8_t *c0, uint8_t *c1, int mode, int pol, int phase, int slew)
{
    uint32_t m = (uint32_t)(mode >= 0 && mode <= 2 ? mode : 0);
    uint32_t po = (uint32_t)(pol & 3);
    uint32_t ph = (uint32_t)(phase >= 0 && phase < 24 ? phase : 0);
    uint32_t sl = (uint32_t)(slew >= 0 && slew <= 100 ? slew : 0);
    *c0 = (uint8_t)(m | (po << 2) | ((ph & 15u) << 4));
    *c1 = (uint8_t)(sl | (((ph >> 4) & 1u) << 7));
}
void inst_mod_default(int i);

/* the four home knobs of an instrument's algorithm, and of the algorithm it is on */
#define KNOBS(inst, algo) (st.knob[inst][(uint32_t)(algo) < NALGO ? (uint32_t)(algo) : 0u])
#define KNOBS_NOW(inst) KNOBS(inst, st.ip[inst].algo)
const uint8_t *h1_knob_default(int inst, int algo);
void knobs_default(int inst, int algo);          /* h1.c: one algorithm's knobs as new; algo < 0: all of the instrument's */

/* an instrument's own volume, 0..100 (EDIT held, and SELECT): what the mix takes of it, beside MASTER */
#define INST_VOL(inst) (100 - (st.ip[inst].mix[IP_CUT] <= 100 ? st.ip[inst].mix[IP_CUT] : 0))

/* A part: an instrument and one of its algorithms, in a byte. What a track sounds with. Counted from
 * 1 (0 is none): 1 + inst * NALGO + algo, so sixteen instruments of nine fit. Until version 9 it was 0x80 | inst << 3 | algo: PART_V8 reads that. */
#define PART(inst, algo) ((uint8_t)(1u + (uint32_t)(inst) * NALGO + ((uint32_t)(algo) < NALGO ? (uint32_t)(algo) : 0u)))
#define PART_SOME(p) ((uint32_t)(p) - 1u < (uint32_t)(NINST * NALGO))
#define PART_INST(p) (PART_SOME(p) ? (int)(((uint32_t)(p) - 1u) / NALGO) : 0)
#define PART_ALGO(p) (PART_SOME(p) ? (int)(((uint32_t)(p) - 1u) % NALGO) : 0)
#define PART_V8(p) ((uint8_t)(((p) & 0x80u) && (((p) >> 3) & 15u) < H1_OLD_NINST ? PART(((p) >> 3) & 15u, (p) & 7u) : 0u))

extern H1State st;

#ifdef __clang__
#define SMALL __attribute__((minsize))           /* a picture's own code built small: its time goes in the primitives */
#define APART __attribute__((minsize, noinline)) /* and kept out of a caller that is built for speed */
#else
#define SMALL
#define APART
#endif

/* ---- what an instrument's DSP gets every control block -------------------------------- */
typedef struct Blk {
    f32 k[4];                    /* the four knobs, 0..1: smoothed, with the LFO on its target */
    int algo;
    f32 sr, isr;
    f32 lfo;                     /* -1..1 */
    f32 bend;                    /* semitones added to every voice (tune, LFO on pitch) */
    f32 time;                    /* seconds since boot */
    f32 bpm;
    f32 step;                    /* seconds the instrument's own clocks move on in this call: a control block's, or
                                  * 0 when its block() is called again in the same block for another part */
} Blk;

/* ---- what an instrument's picture gets every frame ------------------------------------ */
typedef struct VVoice {
    uint8_t on, gate, note;
    uint8_t vel;                 /* 1..127 */
    uint8_t seq;                 /* the sequencer played it, not a hand */
    uint32_t serial;
    f32 pitch, env, age;
} VVoice;

typedef struct Vis {
    f32 t, dt;                   /* seconds; dt is clamped */
    f32 k[4];                    /* the knobs as heard (with the LFO), eased for the eye */
    int algo, algo_prev;
    f32 algo_t;                  /* 0..1 across an algorithm change */
    f32 enter;                   /* seconds since this instrument came up */
    int fresh;                   /* 1 on the first frame after it came up */
    VVoice v[NVOICE];
    f32 level;                   /* output level, 0..1 */
    f32 lfo;
    f32 beat;                    /* 0..1 within the beat */
    uint32_t notes;              /* note-ons so far, all voices */
    f32 last_pitch;              /* of the newest note */
    uint32_t hand;               /* the note-ons of those that were played: the keys, MIDI in, the arpeggiator */
    f32 hand_pitch;              /* (what is hidden in a picture answers to these, not to a loop going round) */
    const f32 *scope;            /* the last SCOPE_N mono samples, scope_pos = the oldest */
    int scope_pos;
    uint32_t *rng;
    f32 lfo2;                    /* LFO 2 visual output */
    f32 lfo_ph[2];               /* live phases 0..1 for LFO 1 and LFO 2 */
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
} InstDef;

extern const InstDef inst_pip, inst_bonk, inst_urchin, inst_acid, inst_lava, inst_knot, inst_ink, inst_tide, inst_haunt,
                     inst_turbo, inst_orbit, inst_cozy, inst_koi, inst_tilt, inst_slab, inst_shrub;
extern const InstDef *const insts[NINST];
/* how many algorithms an instrument has: eight, or nine where it names a ninth */
#define NALGOS(i) (insts[i]->algo[NALGO - 1] ? NALGO : NALGO - 1)
/* a part that names an instrument and one of the algorithms it has */
static inline int part_ok(uint32_t p) { return PART_SOME(p) && PART_ALGO(p) < NALGOS(PART_INST(p)); }

/* ---- settings pages ------------------------------------------------------------------- */
enum { PG_HOME, PG_FX, PG_KEYS, PG_ENV, PG_LFO, PG_GLO, PG_ARP, PG_SEQ, PG_MIDI, PG_SETUP, PG_PLAY, NPAGE };
#define PG_BUTTONS PG_MIDI       /* the pages from here on have no button: SELECT goes on to them from SEQ */

/* The MIDI and SETUP pages' settings (0.3.1): each 0 as it was before them. Saved packed in H1State.rsv, so
 * the state stays version 9 and a 0.3.0 reads it (and leaves them off). */
enum { OPT_CHAN, OPT_BEND, OPT_WHEEL, OPT_PEDAL, OPT_ANIM, OPT_EGGS, OPT_SCREEN, OPT_LEDS,
       OPT_FX, OPT_MAXVOL, OPT_KEYVEL, OPT_TRANS,
       OPT_MIDI_MODE, OPT_AUTO_CH, OPT_CLK, OPT_MAP, OPT_MACRO, OPT_LAYOUT, NOPT };
#define TRANS_MID 12             /* OPT_TRANS: semitones + 12 (12: none) */
extern const uint8_t KEYVEL[];   /* OPT_KEYVEL: the velocity the panel's keys play at */
extern uint8_t opt[NOPT];
void opt_unpack(void);
void opt_pack(void);
#define EGGS_ON (!opt[OPT_EGGS])
enum { PK_PCT, PK_ENUM, PK_INT };

typedef struct ParamDef {
    const char *name;
    uint8_t kind;
    uint8_t max;                 /* PCT: 100. ENUM: options - 1. INT: max */
    uint8_t min;
    int8_t show_off;             /* INT: added to the stored value when shown */
    const char *const *opts;
} ParamDef;

typedef struct PageDef {
    const char *title;
    ParamDef p[4];
} PageDef;

extern const PageDef pages[NPAGE];
const ParamDef *page_param(int page, int i);     /* (the SEQ page's last column depends on its mode) */
uint8_t *page_value(int page, int i);

/* ---- engine (synth.c): everything below runs in the audio interrupt, except where noted - */
enum { EV_NOTE_ON = 1, EV_NOTE_OFF, EV_PANIC, EV_INST, EV_UNLATCH, EV_PLAY,
       EV_CLEAR,                 /* the pattern playing, all of it */
       EV_CUE,                   /* a: one of the cues below */
       EV_SUSTAIN,               /* MIDI's sustain pedal: bit0 down, bit1 from_midi, bits4..7 trk */
       EV_MIDI_CC,               /* external MIDI CC: [7:0] cc, [23:16] val, [27:24] trk (0..7 or 0xF active) */
       EV_MIDI_PC,               /* external MIDI Program Change: [7:0] prog, [23:16] from_midi, [27:24] trk */
       EV_MIDI_AT,               /* external MIDI Channel Aftertouch: [7:0] val, [27:24] trk */
       EV_MIDI_CLK,              /* external MIDI Clock/Transport: [7:0] status, [31:16] dt_q */
       EV_RELEASE_MIDI };        /* release MIDI/track voices on layout/mode change */
enum { SEQ_LOOP, SEQ_STEP };     /* st.seq[0]: always SEQ_STEP now (SEQ_LOOP only in an older saved state) */
enum { CLICK_REC, CLICK_ON, CLICK_OFF };       /* the metronome: while recording, always, never */

/* what the screen needs to know about the sequencer */
typedef struct SeqInfo {
    int playing, write;
    int nsteps, per_bar, bars;
    int cursor, at;              /* the step being edited, the step sounding */
} SeqInfo;
void eng_seq_info(SeqInfo *si);
int seq_bar_ticks(void);                         /* 96 ticks to the quarter note */
int seq_grid_ticks(void);
int seq_accent(int tick_in_bar);                 /* 2 the bar's first beat, 1 another beat, 0 between */

/* A cue: the short noise of something hidden in a picture (TILT's buzzer when the table tilts, and the
 * others' below). The picture asks for it from the main loop; it is mixed in where the metronome is,
 * after the effects. It is not a note: nothing of it is recorded, and nothing goes out over MIDI.
 *
 * What is hidden, and what brings it out:
 *   TILT   hammer the table until it tilts                       the buzzer
 *   PIP    a run of eight notes, each higher than the last       one up
 *   TURBO  play fast enough for long enough                      a siren, and what is in the mirror
 *   ORBIT  hold one note, alone, for five seconds                something answers
 *   COZY   the same note over and over walks the pot off the sill
 *   KOI    five notes down at once: a stone in the pond          the frog
 *   HAUNT  hold a tritone                                        thunder, and what was behind the dark
 * Only what is played counts (the keys, MIDI in, the arpeggiator): a pattern going round sets
 * nothing off. And each goes off once, and is ready again when the playing has stopped for a moment or
 * the keys are let go, so the arpeggiator does not set it off every time round either. */
enum { CUE_TILT, CUE_PIP, CUE_TURBO, CUE_ORBIT, CUE_COZY, CUE_KOI, CUE_HAUNT, NCUE };
#define eng_cue(i) eng_post(EV_CUE, (i))
uint32_t eng_cues(void);                         /* cues started so far (tests/eggs.c) */

void eng_init(uint32_t sample_rate);
void eng_post(int type, int a);                  /* main loop -> audio, lock-free */
void eng_post_note(int on, int note, int vel, int from_midi);   /* a note, with its velocity (1..127) and whether it
                                                  * came in over MIDI (then it is not sent out again) */
void eng_post_note_ch(int on, int note, int vel, int from_midi, int trk);
void eng_post_midi_cc(int cc, int val, int trk);
void eng_post_midi_pc(int prog, int from_midi, int trk);
void eng_post_midi_at(int val, int trk);
void eng_post_midi_clk(uint8_t status, uint16_t dt_q);
void eng_layout_changed(void);
/* MIDI out (h1_midi_out): the engine calls it from inside the render, the UI from the main loop */
extern void (*eng_midi_fn)(uint8_t status, uint8_t d1, uint8_t d2);
void eng_render(int32_t *lr, uint32_t n);
void eng_stems(int16_t *(*get)(uint32_t off, uint32_t *run), uint32_t stride);
void eng_snapshot(Vis *vis);                     /* main loop: copy what the picture needs */
uint32_t eng_sounding_lo(void);                  /* notes sounding, as key bits for the LEDs */
int eng_seq_leds(uint32_t *out, int page_open, int blink);   /* the pattern on the white keys; 0: not showing */
uint32_t eng_voices(void);
void eng_mout3(uint8_t status, uint8_t d1, uint8_t d2);   /* MIDI out, on MIDI's CHAN */
void eng_mix_meters(f32 trk[8], f32 *comp_gr);
void eng_trk_fx_get(int trk, uint8_t *drive, uint8_t *filt);
void urchin_fm_get(uint8_t out[5]);
void urchin_fm_set(int idx, int val);
int  urchin_algo_get(void);                      /* active 4-Op wiring algorithm 1..8 */
void urchin_algo_set(int algo1_8);               /* live algo override (keeps macros/ratios) */
int  urchin_preset_default_algo(int preset);     /* default algo 1..8 for preset 0..8 */
void urchin_load_preset(int preset);             /* load preset's default algo + FM macros */
void urchin_load_init(void);                     /* INIT SINE: Algo 1, clean sine, neutral macros */
int  urchin_is_init(void);                       /* 1 if INIT SINE is active */
void urchin_state_pack(uint8_t out[7]);          /* pack into st.opt_v11[6..12] */
void urchin_state_unpack(const uint8_t in[7], int preset); /* unpack with algo==0 legacy guard */
#define BUSH_MAGIC 0xB6u
#define BUSH_VER   2u
#define BUSH_MAT_N 8

enum {
    BM_SRC_NONE = 0,
    BM_SRC_LFO1, BM_SRC_LFO2,
    BM_SRC_ENV1, BM_SRC_ENV2,
    BM_SRC_CH1X, BM_SRC_CH1Y, BM_SRC_CH2X, BM_SRC_CH2Y,
    BM_SRC_NOTE, BM_SRC_VEL, BM_SRC_RAND, BM_SRC_WHEEL,
    BM_NSRC
};

enum {
    BM_DST_NONE = 0,
    BM_DST_A_POS, BM_DST_A_WARP, BM_DST_A_LVL, BM_DST_A_PITCH, BM_DST_A_PAN,
    BM_DST_B_POS, BM_DST_B_WARP, BM_DST_B_LVL, BM_DST_B_PITCH, BM_DST_B_PAN,
    BM_DST_SUB_LVL, BM_DST_NOISE_LVL,
    BM_DST_CUTOFF, BM_DST_RES, BM_DST_DRIVE, BM_DST_FLT_MIX,
    BM_DST_LFO1_RATE, BM_DST_LFO2_RATE,
    BM_NDST
};

typedef struct BushOsc {
    uint8_t bank;                /* 0..8 (OSC A mirrors st.ip[15].algo; OSC B independent 0..8) */
    uint8_t pos;                 /* 0..100 (OSC A aliases KNOBS_NOW(15)[0]) */
    uint8_t warp_mode;           /* 0..17 (18 mathematical Serum warps) */
    uint8_t warp_amt;            /* 0..100 (OSC A aliases KNOBS_NOW(15)[1]) */
    uint8_t level;               /* 0..100 (OSC A default 75; OSC B default 0 = CPU-gated) */
    uint8_t voices;              /* 1..8 inline shared-frame unison */
    uint8_t detune;              /* 0..100 (%) */
    uint8_t blend;               /* 0..100 (%) */
    int8_t  width;               /* -100..+100 (%) */
    int8_t  oct;                 /* -4..+4 */
    int8_t  semi;                /* -12..+12 */
    int8_t  fine;                /* -100..+100 (ct) */
    uint8_t range;               /* 0..48 (st bend range) */
    int8_t  pan;                 /* -50..+50 */
    uint8_t phase;               /* 0..101 (0..100 = 0..359 deg, 101 = MEM free phase) */
    uint8_t rand_ph;             /* 0..100 (%) */
} BushOsc;

typedef struct BushEnv {
    uint8_t atk;                 /* 0..100 (ENV 1 aliases st.ip[15].env[0]) */
    uint8_t dec;                 /* 0..100 (ENV 1 aliases st.ip[15].env[1]) */
    uint8_t sus;                 /* 0..100 (ENV 1 aliases st.ip[15].env[2]) */
    uint8_t rel;                 /* 0..100 (ENV 1 aliases st.ip[15].env[3]) */
    uint8_t hold;                /* 0..100 (0.0 ms .. 32.0 s) */
    int8_t  a_crv;               /* -100..+100 (%) */
    int8_t  d_crv;               /* -100..+100 (%) */
    int8_t  r_crv;               /* -100..+100 (%) */
} BushEnv;

typedef struct BushLfo {
    uint8_t rate;                /* 0..100 (Hz log 0.01..100 Hz; or sync idx 0..18 when bpm_sync=1) */
    uint8_t skew;                /* 0..100 (0=SAW DN, 50=TRI, 100=SAW UP) */
    uint8_t bpm_sync;            /* 0=OFF, 1=ON */
    uint8_t mode;                /* 0=FREE, 1=RETRIG, 2=ENVELOPE */
    uint8_t phase;               /* 0..100 (0..360 deg) */
    uint8_t bipolar;             /* 0=OFF, 1=ON */
    uint8_t start;               /* 0..100 (%) */
    uint8_t peak;                /* 0..100 (%) */
    uint8_t end_lv;              /* 0..100 (%) */
    uint8_t random;              /* 0=OFF, 1=S&H, 2=SMOOTH */
    uint8_t pt_x;                /* 0=OFF, 1..100 = 1..100% */
    uint8_t pt_y;                /* 0..100 (%) */
    uint8_t smooth;              /* 0..100 (%) */
    uint8_t depth;               /* 0..100 (%) */
} BushLfo;

typedef struct BushModSlot {     /* 6 B x 8 = 48 B */
    uint8_t src;                 /* 0..BM_NSRC-1 */
    uint8_t dst;                 /* 0..BM_NDST-1 */
    int8_t  amt;                 /* -100..+100 (%) */
    int8_t  curve;               /* -100..+100 (%) */
    uint8_t flags_aux;           /* bit 0: bipolar, bit 1: aux_mode (0=X AUX, 1=X 1-AUX), bits 2..7: aux_src */
    int8_t  aux_curve;           /* -100..+100 (%) */
} BushModSlot;

typedef struct BushPatch {       /* 148 B <= 256 B st.layer pool (+0 B H1State growth) */
    uint8_t magic;
    uint8_t ver;
    BushOsc osc[2];
    uint8_t sub_shape;           /* 0..5: SINE, TRIANGLE, SQUARE, SAW, RND RECT, PULSE */
    int8_t  sub_oct;             /* -4..+4 */
    uint8_t sub_bus;             /* 0=FILT, 1=FX, 2=DRY (synced 1:1 with FILTER 3/4 SUB ON/OFF) */
    uint8_t sub_lvl;             /* 0..100 (aliases KNOBS_NOW(15)[3]) */
    uint8_t noise_col;           /* 0..6: WHITE, PINK, BROWN, BLUE, CRUSH, RADIO, SID */
    uint8_t noise_pitch;         /* 0..100 (%) */
    uint8_t noise_lvl;           /* 0..100 (%) */
    uint8_t flt_type;            /* 0..13 (POLY LP 12 .. FORMANT II) */
    uint8_t flt_cut;             /* 0..100 (aliases KNOBS_NOW(15)[2]) */
    uint8_t flt_res;             /* 0..100 (%) */
    uint8_t flt_drv;             /* 0..100 (%) */
    uint8_t flt_mix;             /* 0..100 (%) */
    uint8_t flt_morph;           /* 0..100 (%) */
    uint8_t flt_keytrk;          /* 0=OFF, 1=ON */
    int8_t  flt_env2;            /* -100..+100 (%) */
    uint8_t flt_stereo;          /* 0..100 (%) */
    uint8_t flt_route;           /* bit 0: OSC A, bit 1: OSC B, bit 2: NOISE */
    uint8_t flt_mix_mode;        /* 0=MIX, 1=LEVEL */
    BushEnv env[2];
    BushLfo lfo[2];
    uint8_t chaos_rate[2];       /* 0..100 (Hz or sync idx 0..18) */
    uint8_t chaos_bpm[2];        /* 0=OFF, 1=ON */
    BushModSlot mat[BUSH_MAT_N];
} BushPatch;

BushPatch *bush_patch(void);
void bush_load_init(void);
void bush_on_algo_change(int algo);
int  bush_osc_b_active(void);
void bush_chaos_state(f32 out[4]);
void bush_ui_telemetry(f32 env_x[2], f32 lfo_ph[2], f32 mod_off[BM_NDST]);
f32  bush_lfo_shape_eval(const BushLfo *lf, f32 ph01);
f32  bush_wt_ui_sample(int bank, f32 u, f32 pos01, int warp_mode, f32 warp01);
f32  bush_flt_ui_mag(int flt_type, f32 u_freq, f32 cut01, f32 res01, f32 morph01);
void bush_state_pack(uint8_t *dst);
void bush_state_unpack(const uint8_t *src);
void eng_bush_release_held(void);
uint32_t eng_voice_lock_mask(int vi);
f32 eng_ext_bpm(void);
static inline int  fx_echo_lofi_get(void) { return (int)(st.ip[0].mix[1] & 1u); }
static inline void fx_echo_lofi_set(int on) { st.ip[0].mix[1] = (uint8_t)((st.ip[0].mix[1] & ~1u) | (on ? 1u : 0u)); }
void eng_trk_fx_set(int trk, int drive, int filt);
void eng_master_fx_get(uint8_t *glue, uint8_t *width);
void eng_master_fx_set(int glue, int width);
void fx_block_sends(f32 *l, f32 *r, const f32 *dl, const f32 *dr, const f32 *rl, const f32 *rr, const InstParams *ip, f32 bpm);
void fx_punch_set(uint16_t mask);                /* 16 master-bus punch-in FX (FX held + white keys 1-16) */
const char *fx_punch_name(int idx);              /* display name for punch-in FX 0..15 */
int eng_silent(void);
void eng_load(int pct);
int eng_vcap(void);
int eng_vcap_max(void);
int sq_tracks_active(void);
extern volatile f32 eng_bend, eng_wheel;         /* MIDI in: the pitch bend in semitones, the mod wheel 0..1 */
void eng_two_cores(int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void));
int eng_seq_has(int inst);                       /* main loop: a track of the pattern playing is on this instrument */
extern Voice voices[NVOICE];
extern uint32_t eng_rng;

/* scale helper shared by UI and engine */
int scale_snap(int note);

/* ui.c */
void ui_init(void);
void ui_frame(uint32_t now_ms);
int ui_page(void);
