/* h1 - the pattern sequencer (seq.c): tracks, trigs, parameter locks, live recording.
 *
 * It takes the place of the old step mode (SEQ_STEP). A bank holds four patterns; a pattern holds eight
 * tracks of up to 64 steps and its own FX. Each track has its own sound (an instrument, algorithm,
 * knobs, ENV and LFO), length and speed.
 *
 * RAM is short on the FM-1, so an empty step takes none: the trigs in use come from one pool the whole
 * bank shares, and so do the parameter locks. The copy kept for undo comes from the same pools, and is
 * given up when they are wanted.
 *
 * Who writes what: every change to a pattern is made in the audio interrupt (the UI posts it, sq_post),
 * so the sequencer never reads a lock list half moved. The UI only reads. Everything is bytes (and one
 * aligned halfword), so a read never sees half a value. */
#pragma once
#include "internal.h"

#define SQ_TRACKS 8
#define SQ_STEPS 64
#define SQ_PATTERNS 4
#define SQ_NOTES 4
#define SQ_TRIGS 1280            /* trigs the bank holds, all its patterns together */
#define SQ_LOCKS 1024            /* parameter locks, likewise */
#define SQ_STEP_TICKS 24         /* a step at speed 1x: a sixteenth, 96 ticks to the quarter */

/* what a step can lock */
enum { SQP_K1, SQP_K2, SQP_K3, SQP_K4,
       SQP_ATK, SQP_DEC, SQP_SUS, SQP_REL,
       SQP_SHAPE, SQP_RATE, SQP_DEPTH, SQP_TO,
       SQP_LEVEL, SQP_PAN, SQP_SOUND,
       SQP_ECHO, SQP_TIME, SQP_SPACE, SQP_TONE,
       SQP_N };
#define SQP_VOICE SQP_ECHO       /* from here on a lock is the pattern's FX, not a voice's */

#define SQF_TRIG  1u             /* a note trig */
#define SQF_LOCK  2u             /* a lock trig: no note, its locks go to what the track is sounding */
#define SQF_SLIDE 4u             /* its locks glide to the next trig's */

typedef struct SqStep {
    uint8_t flags : 4,           /* SQF_*; 0: nothing on the step */
            retrig : 4;          /* 0 off, else SQ_RETRIG_TICKS */
    uint8_t note[SQ_NOTES];      /* note + 1, 0 none */
    uint8_t vel;                 /* 1..127 */
    uint8_t len;                 /* quarter steps, 1..255 */
    int8_t micro;                /* ticks off the grid, -23..23 */
    uint8_t cond;                /* sq_cond_name */
} SqStep;
#define SQ_NCOND (9 + 21 + 35)
#define SQ_NRETRIG 7

typedef struct SqTrack {
    uint8_t part;                /* instrument and algorithm (PART) */
    uint8_t own;                 /* 0: it still follows the instrument's settings; 1: the ones below are its own */
    uint8_t knob[4], env[4], lfo[4];
    uint8_t level;               /* 0..100 */
    uint8_t pan;                 /* 0..100, 50 = each note where it falls */
    uint8_t len;                 /* 1..64 steps */
    uint8_t speed;               /* index into the speeds: 1/8 1/4 1/2 3/4 1x 3/2 2x */
    uint8_t mute;
    uint8_t rsv;
} SqTrack;
#define SQ_NSPEED 7
#define SQ_SPEED_1X 4

typedef struct SqPattern {       /* (its trigs and locks are in the bank's pools: sq_step, sq_lock_get) */
    SqTrack trk[SQ_TRACKS];
    uint8_t fx[4];               /* echo, time, space, tone */
    uint8_t mlen;                /* 1..64: how long before a queued pattern takes over */
    uint8_t rsv[3];
} SqPattern;

/* what a voice the sequencer started carries */
typedef struct SqVoice {
    uint8_t trk;                 /* 1 + the track, 0: not the sequencer's */
    uint8_t grp;                 /* voices of one group share their numbers (and both cores) */
    uint8_t slide;
    uint32_t mask;               /* bit p: param p is locked for this voice */
    uint8_t val[SQP_VOICE], to[SQP_VOICE];
    f32 t, dur;                  /* a slide: ticks gone, ticks in all */
} SqVoice;
extern SqVoice sq_voice[NVOICE];

/* what the panel asks for: sq_post(op, a, b, c) */
enum { SQ_SELECT = 32,           /* a: the track in hand */
       SQ_TOGGLE,                /* a: step; b: velocity: a note trig with the last chord played, or gone */
       SQ_LOCKTRIG,              /* a: step */
       SQ_SET_LOCK,              /* a: step, b: param, c: value */
       SQ_DEL_LOCK,              /* a: step, b: param */
       SQ_FIELD,                 /* a: step, b: SQS_*, c: value */
       SQ_NOTES_MOVE,            /* a: step, b: semitones + 128 */
       SQ_TRACK_SET,             /* a: track, b: SQT_*, c: value */
       SQ_MLEN,                  /* a: the pattern's length */
       SQ_PATTERN,               /* a: pattern; b: 1 = add to the chain */
       SQ_CLEAR,                 /* a: SQC_*, b: step, page or pattern */
       SQ_COPY,                  /* a: SQC_*, b: step, page or pattern */
       SQ_PASTE,                 /* a: SQC_*, b: step, page or pattern */
       SQ_UNDO, SQ_MARK,         /* back to the last mark; mark here */
       SQ_LIVE,                  /* a: live record on or off */
       SQ_STEPREC,               /* a: step record on or off */
       SQ_CURSOR,                /* a: detents + 128 (step record) */
       SQ_REST,                  /* step record: an empty step */
       SQ_AUTO,                  /* a: param, b: value: a knob turned while recording */
       SQ_FILL,                  /* a: fill held */
       SQ_TOUCH,                 /* the panel wrote a pattern byte itself (its FX): it is to be saved */
       SQ_END };
enum { SQS_VEL, SQS_LEN, SQS_MICRO, SQS_COND, SQS_RETRIG, SQS_SLIDE };
enum { SQT_LEN, SQT_SPEED, SQT_LEVEL, SQT_PAN, SQT_MUTE };
enum { SQC_STEP, SQC_PAGE, SQC_TRACK, SQC_PATTERN };
void sq_post(int op, int a, int b, int c);

/* what the screen needs to know */
typedef struct SqInfo {
    int playing, live, steprec, fill;
    int pat, queued, sel;
    int at, cursor, len;         /* the track in hand: the step sounding, step record's cursor, its length */
    int chain_n, chain_at;
} SqInfo;
void sq_info(SqInfo *si);
const SqPattern *sq_pattern(void);        /* the one playing */
const SqStep *sq_step(int trk, int step);
int sq_lock_get(int trk, int step, int param);   /* the value, -1 none */
uint32_t sq_locked_mask(int trk, int step);
int sq_step_used(int trk, int step);      /* anything on it */
int sq_track_used(int trk);
int sq_trigs_full(void);                  /* no room for another trig */
int sq_locks_full(void);
int sq_can_undo(void);                    /* there is something for undo to bring back */
int sq_paste_fits(int to);                /* the pattern copied would fit over pattern "to" */
int sq_lock_count(void);                  /* locks in the pool (undo's too) */
int sq_auto_value(int param);             /* what live recording last took for a knob, -1 none */
int sq_base_value(int trk, int param);    /* what an unlocked step of the track sounds with */
int sq_pattern_used(int p);
void sq_cond_name(int c, char *out);      /* 8 bytes at most */
const char *sq_speed_name(int s);
const char *sq_retrig_name(int r);

/* ---- the engine's side (synth.c) ------------------------------------------------------ */
void sq_reset(void);                      /* an empty bank: eng_init */
void sq_import_old(void);                 /* the old step pattern (st.steps) into pattern 1, when the bank is empty */
void sq_enter(void);                      /* step mode begins: the track in hand's sound onto the panel */
void sq_play(void);
void sq_stop(void);
int sq_playing(void);
void sq_tick(f32 dticks);                 /* a control block */
void sq_capture(void);                    /* the panel's settings are the track in hand's */
void sq_panel_sync(void);                 /* (main loop) the track in hand's sound onto the panel, when asked for */
void sq_handle(int op, int a, int b, int c);
void sq_note(int note, int on, int vel);  /* a note played by hand (or by the arpeggiator while it records) */
int sq_recording(void);
void sq_fx(uint8_t fx[4]);                /* the pattern's FX with whatever a trig has locked */
/* a voice's sound as the sequencer has it: what it is not locked to comes from its track */
void sq_resolve(int vi, int part, uint8_t knob[4], uint8_t env[4], uint8_t lfo[4], f32 *level, f32 *pan);
int sq_click_tick(void);                  /* where in the bar the sequencer is */

/* synth.c gives it these */
void eng_sq_on(int note, int part, int vel, const SqVoice *sv);
void eng_sq_off(int trk, int note);       /* note < 0: all of the track's; trk < 0: every track's */
void eng_sq_select(int inst);             /* the instrument in hand, at once (what sounds goes on) */
int eng_live_part(void);
void eng_click_restart(void);

/* ---- the bank, saved apart (h1.h: h1_bank_size / h1_bank_read / h1_bank_load) --------- */
uint32_t sq_bank_size(void);
void sq_bank_read(uint32_t off, uint8_t *dst, uint32_t n);
int sq_bank_load(const uint8_t *b, uint32_t n);
uint32_t sq_gen(void);                    /* moves whenever a pattern changes */
