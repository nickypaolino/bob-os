/* h1 - the pattern sequencer (seq.c): tracks, trigs, parameter locks, live recording.
 *
 * It takes the place of the old step mode (SEQ_STEP). A bank holds four patterns; a pattern holds eight
 * tracks of up to 64 steps, one pool of parameter locks and its own FX. Each track has its own sound
 * (an instrument, algorithm, knobs, ENV and LFO), length and speed.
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
#define SQ_DRUMS 12              /* BONK's drums: a lane each */
#define SQ_HELD 8                /* notes a track has sounding (there are no more voices) */
#define SQ_LOCKS 384             /* parameter locks a pattern holds */
#define SQ_STEP_TICKS 24         /* a step at speed 1x: a sixteenth, 96 ticks to the quarter */

/* what a step can lock */
enum { SQP_K1, SQP_K2, SQP_K3, SQP_K4,
       SQP_ATK, SQP_DEC, SQP_SUS, SQP_REL,
       SQP_SHAPE, SQP_RATE, SQP_DEPTH, SQP_TO,
       SQP_LEVEL, SQP_PAN, SQP_SOUND,
       SQP_ECHO, SQP_TIME, SQP_SPACE, SQP_TONE,
       SQP_RATCHET0,
       SQP_N = SQP_RATCHET0 + SQ_DRUMS };
#define SQP_VOICE SQP_ECHO       /* from here on a lock is the pattern's FX, not a voice's */
#define SQP_DRUM_RAT(d) (SQP_RATCHET0 + ((d) & 15))
/* Non-drum URCHIN FM 1/2 + ALGO P-locks reuse SQP_RATCHET0..+5 (+0 B SqPattern SRAM) */
#define SQP_URCH_HARM  (SQP_RATCHET0 + 0)
#define SQP_URCH_SNAP  (SQP_RATCHET0 + 1)
#define SQP_URCH_MIX   (SQP_RATCHET0 + 2)
#define SQP_URCH_DETN  (SQP_RATCHET0 + 3)
#define SQP_URCH_RES   (SQP_RATCHET0 + 4)
#define SQP_URCH_ALGO  (SQP_RATCHET0 + 5)
#define SQR_CNT(v)  ((v) & 7u)
#define SQR_RAMP(v) (((v) >> 3) & 3u)
#define SQR_CURVE(v) (((v) >> 5) & 3u)
#define SQR_FILL(v) (((v) >> 7) & 1u)

#define SQF_TRIG  1u             /* a note trig */
#define SQF_LOCK  2u             /* a lock trig: no note, its locks go to what the track is sounding */
#define SQF_SLIDE 4u             /* its locks glide to the next trig's */

typedef struct SqStep {
    uint8_t flags : 4,           /* SQF_* (one byte with retrig: 9 bytes a step) */
            retrig : 4;          /* 0 off, else SQ_RETRIG_TICKS */
    uint8_t note[SQ_NOTES];      /* note + 1, 0 none */
    uint8_t vel;                 /* 1..127 */
    uint8_t len;                 /* quarter steps, 1..255 */
    int8_t micro;                /* ticks off the grid, -23..23 */
    uint8_t cond;                /* sq_cond_name */
} SqStep;
#define SQ_NCOND (9 + 21 + 35)
#define SQ_NRETRIG 7

/* a lock: its key (track << 11 | step << 5 | param, one aligned halfword) and its value, kept apart: 3 bytes */
#define SQ_LKEY(t, s, p) ((uint16_t)((unsigned)(t) << 11 | (unsigned)(s) << 5 | (unsigned)(p)))
#define SQ_LK_T(k) ((int)((k) >> 11))
#define SQ_LK_S(k) ((int)((k) >> 5 & 63u))
#define SQ_LK_P(k) ((int)((k) & 31u))

typedef struct SqTrack {
    uint8_t part;                /* instrument and algorithm (PART) */
    uint8_t own;                 /* 0: it still follows the instrument's settings; 1: the ones below are its own */
    uint8_t knob[4], env[4], lfo[4];
    uint8_t level;               /* 0..100 */
    uint8_t pan;                 /* 0..100, 50 = each note where it falls */
    uint8_t len;                 /* 1..64 steps */
    uint8_t speed;               /* index into the speeds: 1/8 1/4 1/2 3/4 1x 3/2 2x */
    uint8_t mute;
    uint8_t rsv;                 /* drum lane mutes 0..7 (bits 8..11 live in mute >> 1) */
    uint8_t send_echo, send_space; /* 0..100, default 100 */
} SqTrack;
#define SQ_NSPEED 7
#define SQ_SPEED_1X 4

typedef struct SqPattern {
    SqTrack trk[SQ_TRACKS];
    uint8_t fx[4];               /* echo, time, space, tone */
    uint8_t mlen;                /* 1..64: how long before a queued pattern takes over */
    uint8_t rsv;
    uint16_t nlock;
    SqStep step[SQ_TRACKS][SQ_STEPS];
    uint16_t lkey[SQ_LOCKS];
    uint8_t lval[SQ_LOCKS];
    uint8_t comp[6];             /* thresh 0..100, ratio 0..5, rel 0..100, makeup 0..100, mix 0..100, sc_src 0..8 */
} SqPattern;

/* what a voice the sequencer started carries */
typedef struct SqVoice {
    uint8_t trk;                 /* 1 + the track, 0: not the sequencer's */
    uint8_t grp;                 /* voices of one group share their numbers (and both cores) */
    uint8_t slide;
    uint32_t mask;               /* bit p: param p is locked for this voice */
    uint8_t val[SQP_VOICE], to[SQP_VOICE];
    uint8_t urch_mask;           /* bit 0..5: URCHIN HARM/SNAP/MIX/DETN/RES/ALGO locked */
    uint8_t urch[6];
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
       SQ_CLEAR_NOTE,            /* a: note: off every trig of the track in hand (a drum's lane) */
       SQ_DRUM,                  /* a: step, b: drum, c: 1 on, 0 off (a drum track's lanes) */
       SQ_DRUM_MUTE,             /* a: drum: its lane muted or not */
       SQ_STEP_NOTE,             /* a: step, b: note, c: 1 the first of a chord (the old notes go) */
       SQ_SOLO,                  /* a: track: soloed or not (not saved) */
       SQ_AUDITION,              /* a: step: heard as it is, while stopped (a trig held + PLAY) */
       SQ_ERASE,                 /* a: SQE_*, b: note or param: live erase (EDIT held while recording) */
       SQ_COMP,                  /* a: comp param 0..5, b: value */
       SQ_EUCLID,                /* a: double-buffer slot 0..1, b: first_write (1 = mark undo) */
       SQ_SONG,                  /* a: SQG_*, b/c: args */
       SQ_END };
enum { SQG_MODE, SQG_CUR, SQG_ADD, SQG_DEL, SQG_PAT, SQG_REPS, SQG_MUTE, SQG_MUTE_ALL,
       SQG_FILL, SQG_QUEUE, SQG_COPY, SQG_PASTE };
enum { SQE_END, SQE_NOTE_ON, SQE_NOTE_OFF, SQE_PARAM };
enum { SQS_VEL, SQS_LEN, SQS_MICRO, SQS_COND, SQS_RETRIG, SQS_SLIDE };
enum { SQT_LEN, SQT_SPEED, SQT_LEVEL, SQT_PAN, SQT_MUTE, SQT_SEND_ECHO, SQT_SEND_SPACE };
enum { SQC_STEP, SQC_PAGE, SQC_TRACK, SQC_PATTERN };
void sq_post(int op, int a, int b, int c);

/* what the screen needs to know */
typedef struct SqInfo {
    int playing, live, steprec, fill, erasing;
    int pat, queued, sel;
    int at, cursor, len;         /* the track in hand: the step sounding, step record's cursor, its length */
    int chain_n, chain_at;
    int solo;                    /* bit t: track t soloed */
} SqInfo;
void sq_info(SqInfo *si);
int sq_is_drum(int trk);                  /* the track plays BONK: its steps are lanes of drums */
int sq_part_is_drum(int part);            /* the resolved part (incl. sound locks) is a drum kit */
int sq_sel(void);                         /* active track index 0..SQ_TRACKS-1 */
f32 sq_mpos(void);                        /* master tick position while playing */
void sq_fx_hold_mask(uint8_t mask);       /* bits 0..3: momentary FX knobs held by hand override locks */
int sq_drum_bits(const SqStep *s);        /* the drums on a step, bit d */
int sq_drum_mutes(int trk);
const SqPattern *sq_pattern(void);        /* the one playing */
int sq_chain_get(int i);                  /* the chain's i-th pattern, -1 past its end */
const SqStep *sq_step(int trk, int step);
int sq_lock_get(int trk, int step, int param);   /* the value, -1 none */
uint32_t sq_locked_mask(int trk, int step);
int sq_step_used(int trk, int step);      /* anything on it */
int sq_track_used(int trk);
int sq_auto_value(int param);             /* what live recording last took for a knob, -1 none */
int sq_base_value(int trk, int param);    /* what an unlocked step of the track sounds with */
int sq_pattern_used(int p);
int sq_undo_state(void);                  /* 0 none for current pattern, 1 undo ready, 2 redo ready */
int sq_clip_kind(void);                   /* SQC_* currently on clipboard, -1 empty */
void sq_cond_name(int c, char *out);      /* 8 bytes at most */
const char *sq_speed_name(int s);
const char *sq_retrig_name(int r);

enum { SQ_EUC_PLAYED, SQ_EUC_UP, SQ_EUC_DOWN, SQ_EUC_PEND, SQ_EUC_RAND, SQ_EUC_CHORD, SQ_EUC_NORDER };
typedef struct SqEuclidReq {
    uint8_t trk;
    uint8_t is_drum;
    uint8_t len;                 /* 1..64 */
    uint8_t pulses;              /* 0..len */
    uint8_t rot;                 /* 0..len-1 */
    uint8_t order;               /* SQ_EUC_* */
    uint8_t drum_lane;           /* 0..11 */
    uint8_t prob;                /* 0..100 */
    uint8_t acc;                 /* 0..100 */
    uint8_t spice;               /* synth: slide% 0..100; drum: ratchet count 0..7 */
    uint8_t gate;                /* 1..16 */
    uint8_t pool_n;              /* 0..16 */
    uint8_t pool[16];            /* MIDI notes 0..127 */
    uint16_t seed;
} SqEuclidReq;
uint64_t sq_bjorklund_mask(int k, int n);
void sq_euclid_submit(const SqEuclidReq *req, int first_write);

/* Flat 16-row Elektron-style Song Mode (68 bytes, persisted in H1SQ v5) */
#define SQ_SONG_ROWS 16
enum { SQ_SONG_OFF = 0, SQ_SONG_PLAY = 1, SQ_SONG_LOOP_ROW = 2 };
typedef struct SqSongRow {
    uint8_t pat;                 /* 0..3 (P1..P4) */
    uint8_t reps;                /* 1..16 repeats, 0 = INF */
    uint8_t mute;                /* bit t (0..7): 1 = track muted in this row */
    uint8_t flags;               /* 0 = FILL OFF, 1 = FILL LAST, 2 = FILL ALL */
} SqSongRow;
typedef struct SqSong {
    uint8_t mode;                /* SQ_SONG_OFF / SQ_SONG_PLAY / SQ_SONG_LOOP_ROW */
    uint8_t len;                 /* 0..16 active rows */
    uint8_t cur;                 /* 0..15 selected row */
    uint8_t rsv;
    SqSongRow row[SQ_SONG_ROWS];
} SqSong;
const SqSong *sq_song(void);
void sq_song_state(int *row, int *rep, int *queued_row);

/* ---- the engine's side (synth.c) ------------------------------------------------------ */
void sq_reset(void);                      /* an empty bank: eng_init */
void sq_import_old(void);                 /* the old step pattern (st.steps) into pattern 1, when the bank is empty */
void sq_enter(void);                      /* step mode begins: the track in hand's sound onto the panel */
void sq_play(void);
void sq_continue(void);
void sq_stop(void);
int sq_track_part(int trk);
void sq_midi_set_part(int trk, int inst, int algo);
void sq_midi_set_knob(int trk, int k, int val);
void sq_midi_set_track(int trk, int field, int val);
int sq_playing(void);
void sq_tick(f32 dticks);                 /* a control block */
void sq_capture(void);                    /* the panel's settings are the track in hand's */
void sq_panel_sync(void);                 /* (main loop) the track in hand's sound onto the panel, when asked for */
void sq_handle(int op, int a, int b, int c);
void sq_note(int note, int on, int vel);  /* a note played by hand (or by the arpeggiator while it records) */
int sq_recording(void);
void sq_fx(uint8_t fx[4]);                /* the pattern's FX with whatever a trig has locked */
void sq_track_sends(int trk, f32 *echo, f32 *space);
int sq_has_custom_sends(void);
const uint8_t *sq_comp(void);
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
void sq_touch(void);                      /* bump gen on per-slot synth/FX edits */
