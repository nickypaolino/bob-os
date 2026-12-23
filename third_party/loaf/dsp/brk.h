/* SPDX-License-Identifier: MPL-2.0 */
/* CHOPPAH's break engine: a loop cut into slices, played in time by a 16th-note sequencer, rearranged by a
 * generator and mangled by performance pads. No platform code: it builds with plain gcc (tests/engine) as well as
 * for the FM-1 (an -O2 unit, fm1.toml o2) and the browser.
 *
 * Threads: the brk_* setters are called from the main loop (the UI), brk_render from the audio interrupt. Key
 * presses go through a lock-free single-producer queue; parameters are single words written whole. */
#pragma once
#include <stdint.h>

#define BRK_SR 44100u                    /* the render's rate */
#define BRK_STEPS_PER_BAR 16u
#define BRK_MAX_SLICES 32u
#define BRK_MAX_STEPS 64u                /* a pattern: up to four bars of 16ths */
#define BRK_NO_SLICE (-1)

/* the black keys, left to right (PRD 5.1) */
enum { PAD_ROLL8, PAD_ROLL16, PAD_ROLL32, PAD_REVERSE, PAD_FREEZE, PAD_HALF, PAD_TAPESTOP, PAD_GATE, PAD_RANDOM,
       PAD_FILTER, PAD_DUB, BRK_NPADS };

/* a break in RAM: mono int16 PCM at its own rate, its tempo, and where its slices start (sample offsets, rising,
 * slice[nslices] = len) */
typedef struct {
    const int16_t *pcm;
    uint32_t len;
    uint32_t rate;                       /* Hz */
    uint32_t bpm_x100;                   /* the tempo it was played at, 13690 = 136.90 BPM */
    uint32_t bars;                       /* whole bars in the loop (1..4) */
    uint32_t nslices;                    /* 1..BRK_MAX_SLICES */
    uint32_t slice[BRK_MAX_SLICES + 1];
    uint32_t split;                      /* a split break (PRD S-030): slices below it are its first half (bar 1,
                                          * break A), the rest its second (bar 2, break B); 0 none */
    char name[13];
    uint8_t roles[BRK_MAX_SLICES];       /* (LOAF BREAKER 0.9.75, from CHOPPAH's MATHCORE Slice Map) each slice's role
                                          * bits, 1 << BRK_ROLE_*, heard from its audio (brk_auto_roles); 0 none */
    uint16_t wr;                         /* (16 Dec 2026) 0: its PCM whole. Else the app's gapless change is still writing
                                          * it (its second bar, over the old break's, after the swap): the samples below
                                          * wr << BRK_WR_SH written. A slice begun past them plays its twin a bar earlier,
                                          * written, on time, and a read there (brk_guard's) the same place a bar earlier
                                          * (never silence); the main loop moves it on, 0 once whole. (In the struct's
                                          * padding: its size as before) */
} brk_break_t;
#define BRK_WR_SH 5u                     /* (wr's unit, 32 samples: the VST's breaks of up to 2^21 samples in 16 bits) */
enum { BRK_ROLE_KICK, BRK_ROLE_SNARE, BRK_ROLE_HAT, BRK_ROLE_PERC };

/* one step of a pattern (PRD B-21); slice BRK_NO_SLICE follows the loop */
typedef struct {
    int8_t slice;
    uint8_t on;
    int8_t pitch;                        /* semitones */
    uint8_t flags;                       /* STEP_REVERSE ... */
    uint8_t ratchet;                     /* 1..4 */
    uint8_t prob;                        /* 0..100 */
    uint8_t rsv[2];
} brk_step_t;                            /* (rsv[0], 29 Nov 2026: the step's ROLL, BRK_SROLL_*: 0 none) */
/* (29 Nov 2026, FLEXOR: "un roll 3/16 assigné à un step"): a break step's ROLL, its slice again every so many of the
 * tempo's 16ths, from the step on, through the RESTs after it (steps off), until the next step that hits */
enum { BRK_SROLL_OFF, BRK_SROLL_4, BRK_SROLL_3_16, BRK_SROLL_8, BRK_SROLL_3_32, BRK_SROLL_8T, BRK_SROLL_16,
       BRK_SROLL_16T, BRK_SROLL_32, BRK_SROLL_64, BRK_SROLL_N };
#define STEP_REVERSE 1u
#define STEP_CUT 2u                      /* (LOAF BREAKER 0.9.95: the slice cut short, a stab: brk_chaos_peek says it; the app's patterns don't keep it) */

typedef struct {
    float complexity, anchor, roll, fill;    /* 0..1 (PRD A-10) */
    uint32_t phrase_bars;                     /* 0 off, 2, 4, 8, 16 */
} brk_gen_t;

/* the pads' own settings, tuned with K1-K4 while a pad is held (PRD 5.1) */
#define BRK_ROLL_DIVS 11u                /* 1/4 1/8 1/16 1/32 1/64 1/8T 1/16T 1/32T, then 3/8 3/16 3/32 (0.9.30, FLEXOR: the
                                          * keys' dotted lengths; at the end so saved rates keep theirs; RATE turns through
                                          * them in BRK_ROLL_ORDER) */
#define BRK_GATE_DIVS 3u                 /* 1/8 1/16 1/32 */
typedef struct {
    uint8_t roll_div[3];                 /* each roll pad's rate (0..BRK_ROLL_DIVS-1): 1/8, 1/16, 1/32 by default */
    uint8_t frz_len;                     /* freeze loop: 0 the whole slice, 1 half, 2 a quarter, 3 an eighth */
    uint8_t gate_div;                    /* 0..BRK_GATE_DIVS-1 */
    uint8_t roll_level;                  /* the roll's repeats, % of full: 5..100, ghost notes low (0, in older saves:
                                          * 100) */
    uint8_t rsv[2];                      /* ([0] the rolls' THRU, the app's; [1] (6 Dec 2026) each roll pad's START,
                                          * BRK_RS_TAG | a pad's two bits: BRK_RS_*; untagged NEXT GRID) */
    float roll_decay;                    /* -0.9..0.9: > 0 each repeat this much quieter, < 0 louder (a swell up to
                                          * full) */
    float roll_pitch;                    /* -12..+12 semitones a repeat (the sum held to +-36) */
    float rev_speed;                     /* 0.5..2 */
    float frz_pitch;                     /* -12..+12 semitones */
    float half_speed;                    /* 0.25..0.75 */
    float stop_beats;                    /* tape stop: 0.25..16 beats down (LOAF BREAKER: 4 bars) */
    float spin_steps;                    /* and 0.25..8 16ths back up */
    float gate_len;                      /* 0.1..0.9 of each gate */
    float rnd_amount;                    /* 0..1: the chance a step plays a random slice */
    float rnd_pitch;                     /* 0..12 semitones of random pitch */
} brk_padset_t;
#define BRK_RS_TAG 0x80u                 /* (6 Dec 2026, FLEXOR: "un paramètre K2 sur les touches noires roll pour régler
                                          * quand le roll s'active": START, rsv[1] bits 7-6 10, pad n's at bits 2n) */
enum { BRK_RS_GRID, BRK_RS_NOW, BRK_RS_8TH, BRK_RS_BEAT, BRK_RS_N };   /* (NEXT GRID: the next 16th, as ever; NOW: at
                                          * once, from where the break is; NEXT 1/8, NEXT BEAT: the next 8th / beat of the
                                          * break's own grid) */
extern const char *const BRK_ROLL_DIV_NAME[BRK_ROLL_DIVS];
extern const uint8_t BRK_ROLL_ORDER[BRK_ROLL_DIVS];   /* 3/8 1/4 3/16 1/8 3/32 1/16 1/32 1/64, the triplets */

/* the white keys' own settings, tuned with K1-K4 while a key is held (PRD B-10a). Held, a key loops a window that
 * starts in its slice: LENGTH slices long (1/8 .. 16 of them), from START sixteenths into the slice, at PITCH, in
 * MODE. The loop restarts every LENGTH on the tempo's grid, playing or stopped. */
#define BRK_KEYS 16u
#define BRK_KEY_LENS 11u                 /* 1/8 1/4 1/2 1 2 4 8 16 slices, then 1.5, 3 and 0.75 (3/16, 3/8, 3/32 (0.9.30) of the bank's
                                          * 2-bar breaks, 16 slices each: the jungle chops; CHOPPAH 1.3.1's, 0.9.29: at the
                                          * end so saved lengths keep theirs; LENGTH turns through them in order, BRK_KEY_ORDER) */
enum { KEY_LOOP, KEY_PINGPONG, KEY_REVERSE, KEY_ONESHOT, BRK_KEY_MODES };
typedef struct {
    uint8_t len;                         /* 0..BRK_KEY_LENS-1: 3 = one slice */
    int8_t pitch;                        /* -12..+12 semitones */
    uint8_t start;                       /* 0.9.50, FLEXOR: bits 4-7 DECAY (0 none, 1..15: each repeat fades, BRK_KEY_DECAY_MS;
                                          * START gone: bits 0-3, an older save's sixteenths in, read as 0) */
    uint8_t mode;                        /* KEY_* */
} brk_keyset_t;                          /* 4 bytes: written to the render as one word */
extern const float BRK_KEY_SLICES[BRK_KEY_LENS];
float brk_key_decay_ms(uint32_t d);     /* (0.9.50: DECAY d, 1..15: each repeat to -40 dB in 25 .. 1970 ms; 0: none) */
extern const uint8_t BRK_KEY_ORDER[BRK_KEY_LENS];   /* the lengths shortest first: 0 1 2 10 3 8 4 9 5 6 7 */

/* each slice's own effect (PRD B-32), whenever that slice plays (the loop, a key, a roll): a filter, crunch, drive or
 * ring mod on the slice alone, or a throw of it into the FX chain's delay (ECHO) or reverb (VERB); and its own level.
 * amount, tone and level are 0..100 */
enum { SLX_OFF, SLX_LOPASS, SLX_HIPASS, SLX_CRUNCH, SLX_DRIVE, SLX_RING, SLX_ECHO, SLX_VERB, BRK_SLX };
extern const char *const BRK_SLX_NAME[BRK_SLX];
typedef struct {
    uint8_t type;                        /* SLX_* */
    uint8_t amount;                      /* LO-PASS: darker; HI-PASS: thinner; CRUNCH, DRIVE: more; RING: its pitch;
                                          * ECHO, VERB: the send */
    uint8_t tone;                        /* the filters' resonance; RING's mix */
    uint8_t level;                       /* the slice's level */
} brk_slicefx_t;                         /* 4 bytes: a word to the render */
extern const char *const BRK_KEY_MODE_NAME[BRK_KEY_MODES];
extern const char *const BRK_GATE_DIV_NAME[BRK_GATE_DIVS];

/* what the UI shows (a copy, read any time) */
typedef struct {
    int32_t step;                        /* in the pattern, -1 stopped before the first */
    int32_t slice;                       /* sounding, -1 none */
    uint32_t bar;
    float pos;                           /* the playhead in the break's samples */
    uint32_t pads;                       /* bit PAD_*: active */
    uint8_t playing;
    uint8_t roll_div;                    /* the roll's rate (BRK_ROLL_DIVS), while one is held */
    uint16_t roll_n;                     /* repeats since the roll began */
    int32_t roll_slice;                  /* the slice the roll repeats, -1 none */
    float tape;                          /* tape speed: 1 running .. 0 stopped */
    float gate;                          /* the gate's level now, 0..1 */
    float phase;                         /* how far into the step, 0..1 */
    int32_t key;                         /* the white key looping (its slice), -1 none */
    float key_lo, key_w;                 /* its window: from key_lo, key_w samples of the break (it may run on round
                                          * the break's end) */
    float key_phase;                     /* how far into this repeat, 0..1 */
    uint16_t key_n;                      /* repeats since the key went down */
    uint8_t key_rev;                     /* this repeat plays backwards */
    int8_t bar16;                        /* the step's place in the bar, 0..15, -1 none yet */
    int8_t bar64;                        /* its place in four bars, 0..63 (as brk_step_events), -1 none yet */
    uint16_t pat_pos, play_pos;          /* (0.9.86, the app's MOTION: the steps since the pattern began, since PLAY;
                                          * 0xFFFF none yet; their low bits as bar64's, never drifting. 0xFFFF is a
                                          * place too, the 65,536th 16th's (a loop's last): bar64 < 0 says none yet) */
    int8_t half;                         /* (the split's half alone, out since 0.9.73: -1) */
    uint8_t resets;                      /* (16 Dec 2026) the restarts begun (brk_reset, PLAY), a count (its low byte):
                                          * the count since PLAY back to 0, told from the outside clock's fix of it
                                          * (brk_sync) a few 16ths back (in half's padding: the struct no larger) */
    int32_t layer;                       /* the layer's key looping (its slice), -1 none (PRD S-032) */
    float layer_lo, layer_w, layer_phase;   /* its window and how far into this repeat, as the key's */
    float layer_pos;                     /* its playhead in the break's samples, -1 quiet */
    float phase16;                       /* (16 Dec 2026) how far into the tempo's 16th, 0..1: bar16's, bar64's, pat_pos's
                                          * (phase is the break's step's: two 16ths in HALF, half of one in DOUBLE;
                                          * NORMAL the same number) */
} brk_status_t;

void brk_init(void);
void brk_set_break(const brk_break_t *b);   /* main loop; takes effect at once (call stopped, or at a bar) */
void brk_mute(int on);                   /* the break silent (an 8 ms fade), the clock and the steps running on */
/* (29 Nov 2026) the samples [lo, hi) the break may read; outside, silence (the main loop writes the next break's PCM
 * round the part still playing); brk_guard(0, 0x7FFFFFFF) to end it */
void brk_guard(int32_t lo, int32_t hi);
void brk_swap_break(const brk_break_t *b);   /* b takes over at the next step (stopped: the next render), its
                                          * voices clean, and the mute ends. Swapping while the old break
                                          * plays muted lets the main loop rewrite its PCM meanwhile */
/* (8 Dec 2026) the break b in at the loop's first step (the break's own step 0), the voices carried over: b's PCM must
 * already be in place for its first bar, beside the one playing; waiting: brk_swap_waiting */
void brk_swap_at_loop(const brk_break_t *b);
int brk_swap_waiting(void);
const brk_break_t *brk_get_break(void);

void brk_play(int on);
void brk_reset(void);                    /* to the pattern's first step (the next step played is step 0) */
/* LOAF BREAKER: the next step (at its time: no jump) is the pattern's first, step 0, and the drums' first bar: a new
 * pattern starts at its step 1, not where the old one was */
void brk_rewind(void);
void brk_tempo(float bpm);               /* 40..300 */
void brk_role_onkick(uint32_t on, uint32_t lo, uint32_t hi);   /* (5 Dec 2026, FLEXOR: BREAK MIX's ACTIVE ON KICK:
                                          * the gains on the slices begun on a step with a kick only; lo / hi the
                                          * pattern's 64 steps, a bit a step; 6 Dec 2026, on 2: ON 5+13, the snares'
                                          * gain on the break's steps 5 and 13 of each bar alone) */
void brk_role_gain(float kick, float snare, float hat);   /* LOAF BREAKER (5 Dec 2026, FLEXOR: "mixer le break ... le
                                          * kick, le snare, le hi-hat plus fort ou moins fort"): each slice's level by its
                                          * role (the Slice Map: a snare's first, then a kick's, then a hat's; the others
                                          * as they are), gliding ~80 ms; 1, 1, 1 bit for bit as before (the FX chain's
                                          * BREAK MIX) */
void brk_half_time(int on);             /* LOAF BREAKER: 1, the break at half the tempo (its steps every other 16th,
                                          * its own speed); the drums, the clock at the tempo; 3 HALF FAST: the same but
                                          * BRK SEQ (and the steps' rolls) counted in the tempo's 16ths, as before 0.9.110;
                                          * 2 DOUBLE (13 Dec 2026): the break at twice the tempo, two of its steps a 16th */
float brk_get_tempo(void);
void brk_pitch(float semitones);         /* -24..+24, on top of the tempo's repitch */
/* how pitch sounds (PRD E-9): SPEED, the classic repitch (up is shorter, down longer), or KEEP LENGTH: the voices
 * run at the tempo's speed and two overlapping grains of grain_ms (10..80) read them at the pitch, so a slice keeps
 * its length. Applies to every pitch in semitones (OCT, steps, a key's, the roll's and the freeze's); the tempo's
 * repitch, HALF, REVERSE's speed and the tape stop stay speed */
void brk_pitch_mode(int keep_length, float grain_ms);
void brk_half_master(int on);            /* GLOUPI BREAKS: HALF SPEED keeps the pitch (1, the start) or drops it */
/* LOAF BREAKER: the VINYL BREAK pad (PAD_TAPESTOP) slows the break (1, the start), or not (0: the drums alone, the
 * app's kick_speed / perc_speed; the status's tape still runs) */
void brk_vinyl(int on);
/* a split break (brk_break_t.split, PRD S-030 to S-032): a white key held in the half the key looping isn't in layers
 * on voices of its own (one key a half; within a half the last pressed wins). (brk_half, one half alone: out since
 * 0.9.73, never set) */
/* LOAF BREAKER (8 Dec 2026, FLEXOR): the split's DISPO, a bit a 16th of the loop (1 B, 0 A; on 0: the loop as it
 * lies), and B's level (1 as it is) */
void brk_split_disp(int on, uint32_t mask, float lv);
void brk_swing(float s);                 /* 0.5 straight .. 0.75 */
/* the gate (PRD B-30): how much of each slice the loop plays sounds, 0.05..1 (1: all of it). A slice gated at g
 * fades out once it has played g of its own length (at whatever speed), so it follows the tempo and the pitch. For
 * the loop's slices, ratchets and the RANDOM pad; key loops and rolls have their own lengths */
void brk_gate(float g);
/* the snap (PRD B-31): where a white key pressed while playing begins, in slices of the break: 0 at once, else at the
 * next point of a grid that many slices apart from the pattern's start (1/8 .. 4; 0.5 is the next 16th on a 2-bar
 * break of 16 slices, the default). Whole steps follow the swing; less than a step is timed straight */
void brk_snap(float slices);

/* the white keys: a press plays slice s at the next snap point (brk_snap; at once when stopped: free play); held, it
 * loops its window (brk_keyset) until released, the last key pressed winning */
void brk_key(int slice, int down);
void brk_keyset_defaults(brk_keyset_t *k);   /* one slice, no pitch, from the slice's start, LOOP */
void brk_keyset(uint32_t key, const brk_keyset_t *k);   /* main loop; the next repeat follows it */
void brk_slicefx_defaults(brk_slicefx_t *f);   /* off, level 100 */
void brk_slicefx(uint32_t slice, const brk_slicefx_t *f);   /* main loop; the slice's next hit follows it */
/* the render, before brk_render: where it writes the slices' throws (ECHO, VERB) for the effects; 0: none */
void brk_sends(float *echo, float *verb);
void brk_duck_part(float *p, uint32_t mode);   /* (5 Dec 2026, FLEXOR: what the DUCK spares, MIX › DYNAMICS K4)
                                          * the render's block: the slices' share kept out of the DUCK summed as out is,
                                          * or 0 / mode 0: none. mode 1 SNARE, 2 HAT, 3 SN + HAT (those slices whole), 4
                                          * RAISED (a role BREAK MIX raises: its dB / 12, 0 .. 1) */
void brk_pad(int pad, int down);
void brk_gen(const brk_gen_t *g);
/* LOAF BREAKER (0.9.75, FLEXOR: "une fonction un peu mathcore lite ... scramble ... pour rajouter du chaos", the break):
 * HOME › CHAOS. b's roles heard (main loop, when a break is loaded: CHOPPAH's MATHCORE Slice Map, MPL-2.0); then each
 * step the break plays (the loop, the generator, the pattern's slices) goes through CHAOS: packed as amount 0..100
 * (bits 0-7: a hit swapped for another of the same role, kick for kick, snare for snare; reversed above 50), MATH
 * (bits 8-15: 0 off, else N, each bar's first N 16ths round and round against the bar: 3, 5, 7, 11, 13), ROLLS
 * (bits 16-23, 0..100: snares rolled in three, hats in two) and SEED (bits 24-31: which variation; the same seed, the
 * same chaos every loop, so it grooves). 0: the break as it is */
void brk_auto_roles(brk_break_t *b);
void brk_chaos(uint32_t packed);
/* (0.9.95, FLEXOR: CHAOS+) packed: EVOLVE bits 0-2 (0 off; 1..4: a new seed every 1, 2, 4, 8 loops), TARGET 3-4 (0 all,
 * 1 no kick, 2 snares, 3 hats), WHERE 5-6 (0 all, 1 each bar's last beat, 2 the loop's second bar, 3 every other
 * loop), COLOR 7-8 (0 off, 1 PITCH: a hit up or down -12 -7 +7 +12, 2 CUT: a hit cut short, 3 both), bit 9 MATH SHIFT
 * (the N 16ths round on across the bars, not again from each bar's first); ROLLS past 50 bring rolls in 4 and 6 with
 * their pitch climbing or falling */
void brk_chaos2(uint32_t packed);
/* LOAF BREAKER (29 Nov 2026, FLEXOR: "des effets ou des schémas de breaks tout droits venus du breakcore"): HOME ›
 * BRKCORE. A SCHEME (1..BRK_BC_SCHEMES, 0 none) plays in the pattern's break steps' place, its hits by role (the break's
 * Slice Map); a MOVE (1..BRK_BC_MOVES) takes a bar's last 16ths when fired (brk_bcore_fire) or every 1, 2, 4, 8, 16
 * bars (EVERY 1..5; 6 a bar in four by chance). Packed: scheme | move << 8 | every << 16 | LENGTH << 24 (0 the move's
 * own, 1 1/4 BAR, 2 1/2, 3 1 BAR) | WHERE << 26 (0 BAR END, 1 BAR START, 2 NEXT BEAT) */
#define BRK_BC_SCHEMES 14u
#define BRK_BC_MOVES 8u
void brk_bcore(uint32_t packed);
void brk_bcore_fire(void);
uint32_t brk_bcore_moving(void);         /* (a move playing now) */
int brk_bcore_peek(uint32_t pos, brk_step_t *s);   /* (main loop, PRINT: the scheme's step at pattern step pos, as
                                          * brk_step_set wants it, rsv[0] its roll; 0: no scheme) */
/* LOAF BREAKER (30 Nov 2026, FLEXOR: "rajoute le contenu de mathcore"; 1 Dec 2026: "dans l'onglet poly tu va mettre
 * un séquenceur comme dans SEQ ... chaque drum de break sur 16 pas ... des longueurs réglables de 16, 32 et 64"):
 * HOME › POLY, three lanes of steps of the break's own slices by role (0 KICK, 1 SNARE, 2 HAT: the Slice Map's), each
 * its LENGTH (16, 32, 64) and RATE (BRK_PL_RATES: 1/16 1/8 1/4, 1/16 x2 x3 x4, 1/8 x2 x3: each hit rolled), on the
 * pattern's one clock. Where two hit together the snare, then the kick, then the hat. brk_poly: lane's steps (1-64, 0:
 * 16; 2 Dec 2026, FLEXOR: 1-15 too) | RATE << 8; brk_poly_steps: lane's steps 1-32 (w 0) or 33-64 (w 1), a bit a step; mix: ON | GAPS << 1 (0 HOLD: the
 * slice before rings on; 1 BREAK: the pattern's own 16th) | VARY << 8 (0..100: hat rolls, snare ghosts on the
 * off-16ths, a kick before the bar: the same every time from the pattern's start) | PICK << 2 (2 Dec 2026, FLEXOR: "un
 * break scheme a tendance a jouer seulement les premières mesures du break ... plus de versatilité": which slice of a
 * role a K, S, H hit takes: 0 FIRST, the break's first of it, as ever; 1 FOLLOW, its last at or before where the break
 * itself is at that 16th, so the second bar plays the second bar's hits; 2 CYCLE, each hit the next of its role, from
 * the pattern's start; 3 RANDOM, any of them, the same every time from the pattern's start) */
#define BRK_PL_PICKS 4u
#define BRK_PL_RATES 8u
void brk_poly(uint32_t lane, uint32_t packed);
void brk_poly_steps(uint32_t lane, uint32_t w, uint32_t bits);
/* (1 Dec 2026, FLEXOR: "que la fonction schemes soit retirée et adaptée au séquenceur plutôt qu'il y ait deux schemes"):
 * lane 3 LOOP (the loop's own slice at that step), brk_poly(4, steps): the FX row's length; brk_poly_fx(w, 4
 * steps' bytes, step 4w first): each step's effect as BRKCORE's tokens (bits 3-6 a code: 1-9 BRK_SROLL_* rolls, 10
 * rise, 11 rush, 12 dive, 13 octave down, 14 up, 15 cut; bit 7 reversed; bits 0-2 6 REST, 7 STOP), on what plays there
 * (an empty step: the loop's own); brk_bcore_scheme(sc, pos): SHRED's old scheme sc's token (the UI's presets) */
void brk_poly_fx(uint32_t w, uint32_t bytes);
uint32_t brk_bcore_scheme(uint32_t sc, uint32_t pos);
void brk_poly_mix(uint32_t packed);
/* main loop (CHAOS+'s PRINT): step st of the pattern (io as brk_step_set wants it) as CHAOS plays it this loop: its
 * slice written, reversed, ratchet (4 at most), pitch, cut; a step off stays off */
void brk_chaos_peek(uint32_t st, brk_step_t *io);
void brk_padset_defaults(brk_padset_t *p);
void brk_padset(const brk_padset_t *p);  /* main loop; the render follows it at once, also while a pad is held */
void brk_seed(uint32_t seed);

/* the pattern: the break's own length in steps, all "follow, on" by default (the app's sequencer writes it) */
void brk_step_set(uint32_t i, const brk_step_t *s);
void brk_step_get(uint32_t i, brk_step_t *s);
void brk_randomize(void);                /* writes random slices into the pattern (PRD A-11) */

/* MIDI clock (PRD N-1, N-2). Out: while playing, the render marks MIDI's 24 ticks a beat (straight, whatever the
 * swing; the first on step 0): brk_clock_ticks, called after brk_render in the same context, gives the sample offsets
 * of the last render's. In: brk_sync, called from the render before brk_render, says the outside clock's 16th n16
 * (counted from its start) began age samples ago; the loop eases its steps onto it (or jumps, when far off). The
 * tempo itself comes from brk_tempo. */
uint32_t brk_clock_ticks(uint16_t *off, uint32_t max);
void brk_sync(uint32_t n16, float age);
float brk_sync_err(void);                /* (2 Dec 2026) the last brk_sync's distance from the clock, in 16ths (> 0 ahead) */
/* the steps begun in the last render (called after brk_render, in its context): their sample offsets, and each one's
 * place in four bars (0..63: & 15 its place in the bar; counted from the reset like the outside clock's, whatever the
 * loop's length). The drums' lanes play from these (the kick's over four bars). */
uint32_t brk_step_events(uint16_t *off, uint8_t *idx, uint32_t max);
uint16_t brk_step_abs(uint32_t i);       /* (15 Dec 2026) step event i's place since PLAY (as brk_status's play_pos) */
/* (5 Dec 2026) the slices the sequencer began in the last render, one a step at most: their sample offsets and their
 * roles (1 << BRK_ROLE_*, the Slice Map's; 0 none known). The render's crossbreed reads them */
uint32_t brk_hit_events(uint16_t *off, uint8_t *role, uint32_t max);

/* audio interrupt: n mono frames into out[] (-1..1 floats). The FX and the output stage are the caller's
 * (brk_fx.h) */
void brk_render(float *out, uint32_t n);
void brk_status(brk_status_t *st);
uint32_t brk_play_n(void);              /* (16 Dec 2026) the steps since PLAY, all 32 bits (brk_status's play_pos is their
                                         * low 16: it comes round after 65,536 16ths, 71 min at 230 BPM); ~0u none yet */
uint32_t brk_renders(void);              /* renders so far: two more since brk_set_break(0) = the old break let go */

/* the host tests' view */
uint32_t brk_step_len_samples(void);
