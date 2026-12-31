/* BOB-OS V08 drums: seven engines (KICK SNARE CLAP HATS CYMBAL TOM PERC) whose sounds are other people's published
 * drum DSP, vendored as published in third_party/ (THIRD_PARTY_NOTICES.md). Nothing here makes a sound of its own:
 * a dr_*.c adapter sets a source's own knobs, hits it and copies its output.
 *
 * A drum's state belongs to its track, not to a Voice, so a hit lands on a drum that is still ringing, as on the
 * machines themselves. Hits run on core 0; a render may run from flash on either core, so it touches only its own
 * state and what dr_block_begin() prepared (DRF_CORE0: a source with shared state, kept on core 0). */
#pragma once
#include "internal.h"

enum { DRS_X808, DRS_X909, DRS_MUT, DRS_HORT, DRS_RAV, DRS_LOOM, DRS_SLP,
       DRS_FOMA, DRS_N };

#define DRF_CONT   1u            /* the source keeps its own output continuous over a hit: no de-click from the host */
#define DRF_CORE0  2u            /* shared state: always on core 0, in voice order */
#define DRF_OWNDRV 4u            /* DRIVE and TYPE are inside the voice (X0X's 909) */
#define DRF_VOICED 8u            /* apply launch q->mid even when panel knob sits at q->def */
#define DRF_SOFTDRV 16u          /* TOM/PERC: warm post-LPF zero-fizz saturation stage */

typedef struct DrumKnob {        /* a source's own parameter: 0..100 on the panel runs lo..hi, and passes exactly
                                  * through the source's default (mid) at the panel's default (def) */
    char nm[7];
    uint8_t id;                  /* which parameter, the adapter's number */
    int16_t lo, mid, hi;
    uint8_t def;
} DrumKnob;

typedef struct DrumAlgo {
    char name[12];
    uint8_t src, sub;            /* DRS_*, and the adapter's number for this drum */
    uint8_t cost;                /* percent of one core, as mach_meta's: the core split */
    uint8_t flags;               /* DRF_* */
    uint8_t drv, type;           /* AMP DRIVE 0..100 and TYPE 0..6 as the source has them */
    uint8_t vis;                 /* the picture: which of the engine's eight dashboards */
    f32 gain;                    /* level match across the drums */
    DrumKnob k[4];
} DrumAlgo;

typedef struct DrumHit {
    const DrumAlgo *a;
    f32 p[4];                    /* the four knobs in the source's units */
    uint8_t at_def;              /* bit k: knob k is where the source has it */
    uint8_t src, sub, flags;     /* SRAM cache of a->src/sub/flags (zero Flash .rodata reads on Core 2) */
    f32 semi;                    /* the note against C4, semitones */
    f32 vel;                     /* 0..1 */
    f32 drive;                   /* 0..1 */
    uint8_t type;
    uint8_t fresh;               /* the track's state is new (zeroed): set it up first */
    uint32_t seed;
} DrumHit;

typedef struct DrumSrc {
    f32 (*hit)(void *st, const DrumHit *h);     /* returns the gain after the drive stage (its velocity) */
    int (*render)(void *st, const DrumHit *h, f32 *out, int n);   /* writes out; 0: the drum has ended */
    uint16_t size;
} DrumSrc;

#define DR_STATE_BYTES 1024u
typedef struct DrumTrk {
    DrumHit h;
    int (*ren)(void *st, const DrumHit *h, f32 *out, int n); /* SRAM cache of SRC[src]->render */
    uint8_t live;                /* 1: sounding */
    uint8_t shp_t, shp_d;        /* the drive stage's settings now */
    f32 shp[7], crush[2];        /* X0X's d8_shp_t and its Crush state */
    f32 drv_prev, mk_prev;       /* previous block continuous drive & makeup gain for per-sample interpolation */
    f32 post;                    /* gain after the drive stage: velocity where the source has it as a level */
    union { f32 f; uint32_t w[DR_STATE_BYTES / 4u]; void *p; } st;
} DrumTrk;

extern const DrumAlgo *const dr_bank[DR_NENG];
extern const char *const dr_dist_name[7];
extern const DrumSrc dr_x808, dr_x909, dr_mut, dr_hort, dr_rav, dr_loom, dr_slp,
                     dr_foma;

const DrumAlgo *dr_algo(int inst, int algo);
const char *dr_knob_name(int inst, int algo, int k);
void dr_init(void);
void dr_block_begin(int n);                                  /* core 0, before the voices */
void dr_note(Voice *v, const Blk *b);                        /* InstDef note / render */
void dr_render(Voice *v, const Blk *b, f32 *out, int n);
int dr_same(int t, int inst, int algo);                      /* the track's drum is this one: a hit lands on it */
int dr_cont(int inst, int algo);                             /* DRF_CONT */
/* A track's state holds a drum or a bass (mach_303.c), one at a time. */
/* While the sequencer plays, a drum struck by hand sounds beside its track's pattern, in a place of its own (one for all tracks) */
#define DR_HAND NTRK
#define VH_HAND 2u                                           /* Voice.flags2 of a drum: it is there */
#define DR_PLACE(v) ((v)->flags2 & VH_HAND ? DR_HAND : (v)->trk & 7)
void *dr_state(int t);
void *dr_state_hot(int t);
int dr_take(int t, const DrumAlgo *a, int ringing);          /* before a hit: 1 = the state is new (zeroed) */
void dr_ended(Voice *v);                                     /* from a render: silent, the voice may go */
void dr_ended_hot(Voice *v);
int bass_core0(int t, int algo);                             /* Flash basses & 303 Flash-transition blocks: pin to core 0 */
extern const DrumAlgo b303_mark;
const DrumAlgo *bass_mark(int algo);
int bass_same(int t, int algo);
int bass_303_of(int algo);                       /* the 303 (0..5: wave and drive type) a 303 sound runs */
int bass_def(int algo, int k);                   /* a sound's own knobs: 0..3 SRC K1..K4, 4..7 the AMP page's */
const char *bass_name(int algo);
void bass_open(int t, int ringing, int algo);
void bass_panel(int t, const f32 k[4], const f32 a[4], int algo, f32 bend);
void bass_hit(int t, int note, int vel, int slide, int algo);
void b303_rest(int t, int n);
void dr_drive(int t, f32 drive, int type);                   /* the panel's DRIVE and TYPE, core 0, every block */
void dr_live(int t, const Blk *b);                           /* live smooth TUNE/DECAY tracking on ringing hats, core 0 */
int dr_core0(int inst, int algo);                            /* must stay on core 0 */
int dr_core0_voice(int t, int inst, int algo);               /* includes live DIODE drive guard */
int dr_cost(int inst, int algo);
void dr_strip_default(TrackStrip *ts, int inst, int algo);   /* the drum's own knobs, DRIVE and TYPE */
void dr_x_noise(int n);                                      /* dr_x0x.c: the 909's noise, one for all */
void dr_shape_prep(DrumTrk *d, int type, f32 drive);         /* Core-0 Flash coeff prep */
void dr_shape_apply(DrumTrk *d, int type, f32 *buf, int n);  /* Core-2 RAM shaper for types 1..6 */
void dr_shape_block(DrumTrk *d, int type, f32 drive, f32 *buf, int n);   /* X0X's drive stage (8W8's shaper) */

void dr_x0x_init(void);
void dr_hort_init(void);
void dr_hort_block(void);

#define DR_AMP_TYPE 2                            /* AMP K3: a drum has no release, it has the drive stage's TYPE */
#define DR_ID_SEMI 201                           /* a knob id for a source without a tune: semitones on the note */
#define DR_ID_DRIVE 202                          /* the AMP page's DRIVE and TYPE, on a knob the source leaves free */
#define DR_ID_TYPE 203
#define DR_ID_CUT 204                            /* the FLTR page's CUTOFF, and the AMP page's DEC, the same way */
#define DR_ID_DEC 205
#define DR_ID_PAGE(id) ((id) >= DR_ID_DRIVE && (id) <= DR_ID_DEC)
#define DR_ID_NONE 255
/* the level of a hit for a source that takes no velocity (bobOS's own curve, vel_set) */
static inline f32 dr_velgain(f32 v) { return v >= 1.0f ? 1.0f : 0.18f + 0.82f * v * sqrtfx(v); }

/* knob v (0..1) as the source's value, exact at its default */
H1_INL f32 dr_kmap(const DrumKnob *k, f32 v)
{
    f32 d = (f32)k->def * 0.01f;
    if (v <= d) return d > 0.0f ? (f32)k->lo + (f32)(k->mid - k->lo) * (v / d) : (f32)k->mid;
    return (f32)k->mid + (f32)(k->hi - k->mid) * ((v - d) / (1.0f - d));
}
static inline void dr_swap(void *a, void *b, uint32_t n)
{
    uint32_t *x = (uint32_t *)a, *y = (uint32_t *)b, i;
    for (i = 0; i < n / 4u; i++) { uint32_t t = x[i]; x[i] = y[i]; y[i] = t; }
}
