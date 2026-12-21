/* h1 - Phase 3 Elektron Digitakt-style 4x8x64 sequencer (built from scratch).
 *
 * SRAM-budgeted 5-slot atomic pointer-swap architecture (12,000 B of SRAM):
 *   pat_pool[5] holds 4 immutable patterns (A/B/C/D, indexed by pat_slot[0..3])
 *   plus 1 UI edit slot (work_slot). The audio ISR ONLY reads pat_pool[pat_slot[p]].
 *   The UI edits pat_pool[work_slot] via seq_edit_pat(p), then calls seq_commit_pat(p)
 *   which enforces all invariants (mlen >= 1, trk.len >= 1, valid pool indices) and
 *   atomically swaps pat_slot[p] at the next tick/block boundary. */
#pragma once
#include <stdint.h>
#include "mathx.h"

#define SQ_NPAT         4     /* patterns per bank: A, B, C, D */
#define SQ_NTRK         8     /* tracks per pattern: T1..T8 */
#define SQ_NSTEP        64    /* max steps per track (4 pages of 16) */
#define SQ_NLANE        12    /* drum lanes per drum track (BONK/TILT) */
#define SQ_NPOLY        4     /* polyphonic notes per synth step */
#define SQ_NACTIVE      64    /* active non-empty step slots per pattern (0xFF = empty) */
#define SQ_NLOCKS       96    /* p-lock pool entries per pattern (0xFF = none) */
#define SQ_NCHAIN       16    /* max queued pattern chain length */
#define SQ_NSOUND       16    /* sounds of their own per pattern: a synth track's, or one drum lane's */
#define SQ_SOUND_TRACK  12u   /* a sound's lane: the whole track (synths) */
#define SQ_SOUND_FREE   0xFFu
#define SQ_PPQ16        24    /* master ticks per 16th-note step (96 PPQN) */
#define SQ_STEP_NONE    0xFFu
#define SQ_LOCK_NONE    0xFFu

/* Per-track rational speeds against master clock (all divide SQ_PPQ16=24 exactly) */
enum {
    SQ_SPD_1_8 = 0,    /* 192 master ticks / step */
    SQ_SPD_1_4,        /*  96 master ticks / step */
    SQ_SPD_1_2,        /*  48 master ticks / step */
    SQ_SPD_3_4,        /*  32 master ticks / step */
    SQ_SPD_1,          /*  24 master ticks / step (default) */
    SQ_SPD_3_2,        /*  16 master ticks / step */
    SQ_SPD_2,          /*  12 master ticks / step */
    SQ_NSPEED
};

/* Trig flags */
enum {
    SQF_NOTE  = 1 << 0,   /* fires note(s) or drum lane(s) */
    SQF_LOCK  = 1 << 1,   /* lock-only trig (applies p-locks without note retrigger) */
    SQF_SLIDE = 1 << 2    /* pitch glides from previous note over one step */
};

/* Trig conditions (compact, testable Elektron set) */
enum {
    SQC_ALWAYS = 0,
    SQC_FILL,             /* plays when FILL held */
    SQC_NOT_FILL,         /* plays when FILL not held */
    SQC_PRE,              /* plays if previous conditional trig on track played */
    SQC_NOT_PRE,
    SQC_FIRST,            /* plays only on 1st loop of pattern */
    SQC_NOT_FIRST,        /* plays on loops 2+ */
    SQC_PROB_BASE = 16,   /* 16..115 => 1%..100% probability (16 + pct - 1) */
    SQC_RATIO_BASE = 128  /* 128 + (A-1)*8 + (B-1) for A:B (1<=A<=B<=8) */
};
#define SQC_PROB(pct)     ((uint8_t)(SQC_PROB_BASE + ((pct) < 1 ? 0 : (pct) > 100 ? 99 : (pct) - 1)))
#define SQC_RATIO(a, b)   ((uint8_t)(SQC_RATIO_BASE + ((a) - 1) * 8 + ((b) - 1)))

typedef struct SeqLock {
    uint8_t  param;       /* parameter ID (synth K1..K4, ENV, LFO, FX, track sends, etc.) */
    uint8_t  val;         /* 0..127 */
    uint8_t  next;        /* next lock index in pool, or SQ_LOCK_NONE */
} SeqLock;

typedef struct SeqEuc {
    uint8_t pulses;       /* 0..64 */
    uint8_t steps;        /* 1..64 */
    uint8_t rot;          /* 0..63 */
    uint8_t prob;         /* 0..100 */
} SeqEuc;

typedef struct SeqStep {
    union {
        uint8_t  notes[SQ_NPOLY];  /* synth: 0=empty, 1..128=MIDI+1 */
        uint16_t lane_mask;        /* drum: bit 0..11 = lane hit */
    } d;
    uint8_t  vel;              /* 1..127 (default 127 = matches live key parity) */
    uint8_t  len;              /* gate length in 1/4 steps (4 = 1 full step) */
    int8_t   micro;            /* microtiming -23..+23 ticks */
    uint8_t  cond;             /* SQC_* condition */
    uint8_t  flags;            /* SQF_* */
    uint8_t  ratchet;          /* drum retrig count 1..8 (1 = normal) */
    uint8_t  rat_rate;         /* 0=1/16, 1=1/32, 2=1/64 */
    uint8_t  lock_head;        /* index into pat->locks[], or SQ_LOCK_NONE */
} SeqStep;

typedef struct SeqTrack {
    uint8_t inst;              /* 0..NINST-1 (reassignable via PRESETS) */
    uint8_t algo;              /* 0..NALGO-1 */
    uint8_t is_drum;           /* 1 for BONK/TILT, 0 for synth */
    uint8_t len;               /* 1..64 steps */
    uint8_t speed;             /* SQ_SPD_* */
    uint8_t level;             /* 0..100 */
    int8_t  pan;               /* -50..+50 */
    uint8_t mute;              /* 0/1 */
    uint8_t solo;              /* 0/1 */
    uint8_t rev_send;          /* 0..100 */
    uint8_t del_send;          /* 0..100 */
    uint8_t lmute[2];          /* drum lanes muted: lanes 0..7, 8..11 (bytes: no padding) */
    uint8_t lvol[6];           /* 4-bit packed drum lane volumes: 12 lanes x 0..15 (default 0xFF = 15 = 100%) */
    uint8_t step_idx[SQ_NSTEP];/* SQ_STEP_NONE or 0..SQ_NACTIVE-1 into pat->steps[] */
} SeqTrack;

#define SEQ_LVOL_GET(tr, ln) (((tr)->lvol[((uint8_t)(ln)) >> 1] >> ((((uint8_t)(ln)) & 1u) * 4u)) & 15u)
#define SEQ_LVOL_SET(tr, ln, v) do { \
    uint8_t _li = ((uint8_t)(ln)) >> 1, _sh = (uint8_t)((((uint8_t)(ln)) & 1u) * 4u); \
    (tr)->lvol[_li] = (uint8_t)(((tr)->lvol[_li] & ~(15u << _sh)) | (((uint8_t)(v) & 15u) << _sh)); \
} while (0)

static inline uint8_t seq_lvol_pct(uint8_t lv)
{
    static const uint8_t P[16] = {0, 5, 10, 20, 30, 40, 50, 55, 60, 65, 70, 75, 80, 85, 90, 100};
    return P[lv & 15u];
}

/* The four knobs a track (or a drum lane) plays on, in place of the instrument's own */
typedef struct SeqSound {
    uint8_t key;               /* track << 4 | lane (SQ_SOUND_TRACK: all of it); SQ_SOUND_FREE: unused */
    uint8_t knob[4];           /* 0..100 */
} SeqSound;

typedef struct SeqPat {
    uint8_t  mlen;             /* shortest the pattern may run, in 16th steps (1..64); a longer track stretches it */
    uint8_t  swing;            /* 50..80 (%) */
    uint8_t  bpm;              /* 30..240; not read: the clock follows TEMPO (st.glo[0]) */
    uint8_t  pad;
    SeqTrack trk[SQ_NTRK];
    SeqSound snd[SQ_NSOUND];
    SeqStep  steps[SQ_NACTIVE];
    uint8_t  step_next[SQ_NACTIVE]; /* free-list for active steps */
    SeqLock  locks[SQ_NLOCKS];
    uint8_t  lock_free;        /* free-list head, or SQ_LOCK_NONE */
    uint8_t  lock_used;        /* count of allocated locks (0..SQ_NLOCKS) */
    uint8_t  step_free;        /* free-list head, or SQ_STEP_NONE */
    uint8_t  step_used;        /* count of allocated steps (0..SQ_NACTIVE) */
} SeqPat;

typedef struct SeqChain {
    uint8_t chain[SQ_NCHAIN];     /* pattern indices 0..SQ_NPAT-1 */
    uint8_t chain_rep[SQ_NCHAIN]; /* repeat count per slot: 1, 2, 4, or 8 (0 treated as 1) */
    uint8_t chain_len;            /* 0 = empty; 1..SQ_NCHAIN = slots stored in chain[] */
    uint8_t chain_on;             /* 0 = SINGLE loop (non-destructive pause), 1 = CHAIN playback active */
    uint8_t start_pat;            /* initial pattern 0..SQ_NPAT-1 */
    uint8_t sc[4];                /* sidechain (T1 ducks the mix): threshold 0..40 = -40..0 dB, ratio 1..20,
                                   * release in 10 ms 1..100, mix 0..100 (0: off) */
    uint8_t pat_mfx[SQ_NPAT][4];  /* Elektron-style per-pattern master FX baseline (ECHO/TIME/SPACE/TONE) */
    uint8_t pat_mfx_set;          /* bitmask (1u << pat): 1 = pattern has saved master FX snapshot */
} SeqChain;

#define SEQ_LMUTE(tr)  ((unsigned)(tr)->lmute[0] | (unsigned)(tr)->lmute[1] << 8)

/* Event emitted by seq_step_ticks() for a fired step (used by synth.c & host gates) */
typedef struct SeqFire {
    uint8_t  pat;
    uint8_t  trk;
    uint8_t  step;
    uint8_t  prefired;         /* 1 if fired early across pattern/loop wrap */
    uint8_t  slide;            /* 1 if SQF_SLIDE set on this step */
    uint8_t  ratchet_idx;      /* 0 = primary trig, 1..7 = drum ratchet retrig */
    uint32_t master_tick;
    const SeqStep *st;
} SeqFire;

typedef void (*seq_fire_fn)(const SeqFire *ev, void *ctx);

/* Lifecycle & 5-slot atomic snapshot API */
void          seq_init(void);
SeqPat       *seq_edit_pat(uint8_t pat_idx);       /* UI: mutable edit slot for pat_idx */
void          seq_commit_pat(uint8_t pat_idx);     /* UI: sanitize + publish atomically */
const SeqPat *seq_live_pat(uint8_t pat_idx);       /* Audio ISR / read-only: immutable active pat */
SeqChain     *seq_chain_work(void);
void          seq_chain_commit(void);
const SeqChain *seq_chain_live(void);

/* Step & p-lock pool helpers (operate on a SeqPat before seq_commit_pat) */
const SeqStep *seq_step_get(const SeqPat *pat, uint8_t trk, uint8_t step); /* NULL if empty */
uint8_t        seq_full_count(void);   /* moves each time a full pattern turns a step away (the UI says so) */
SeqStep       *seq_step_get_mut(SeqPat *pat, uint8_t trk, uint8_t step);   /* allocates if empty; NULL=STEPS FULL */
void           seq_track_set_inst(SeqPat *pat, uint8_t trk, uint8_t inst, uint8_t algo);
int            seq_lock_set(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t val); /* 0=ok, -1=FULL */
int            seq_lock_get(const SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t *out_val);
int            seq_lock_del(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param);
void           seq_step_clear_locks(SeqPat *pat, uint8_t trk, uint8_t step);
void           seq_step_clear(SeqPat *pat, uint8_t trk, uint8_t step);
int            seq_inst_is_drum(int inst);                                 /* BONK and TILT: steps are lanes */
void           seq_seed_rng(uint32_t seed);

/* Track and lane sounds: get is NULL when it has none (it follows the instrument's knobs); mut makes one, from
 * init, and is NULL when the pattern holds SQ_NSOUND already; clear drops a lane's, or with lane < 0 the track's */
const uint8_t *seq_sound_get(const SeqPat *pat, uint8_t trk, uint8_t lane);
uint8_t       *seq_sound_mut(SeqPat *pat, uint8_t trk, uint8_t lane, const uint8_t init[4]);
void           seq_sound_clear(SeqPat *pat, uint8_t trk, int lane);

/* Euclid generator (Step 3.3): UI-only per-track & per-12-drum-lanes state */
uint64_t       seq_euclid_mask(uint8_t pulses, uint8_t steps, uint8_t rot);
int            seq_euclid_has_existing(const SeqPat *pat, uint8_t trk, uint8_t lane);
const SeqEuc  *seq_euclid_state(uint8_t pat_idx, uint8_t trk, uint8_t lane);
void           seq_euclid_apply(SeqPat *pat, uint8_t pat_idx, uint8_t trk, uint8_t lane,
                                uint8_t pulses, uint8_t steps, uint8_t rot, uint8_t prob,
                                uint8_t note);

/* Pattern chaining, copy/paste, and undo (Step 3.4) */
void seq_chain_clear(SeqChain *ch, uint8_t pat_idx);
int  seq_chain_push(SeqChain *ch, uint8_t pat_idx);
int  seq_chain_pop(SeqChain *ch);
int  seq_pat_has_notes(uint8_t pat_idx);
int  seq_copy_step(SeqPat *dst_pat, uint8_t dst_trk, uint8_t dst_step,
                   const SeqPat *src_pat, uint8_t src_trk, uint8_t src_step);
int  seq_copy_page(SeqPat *dst_pat, uint8_t dst_trk, uint8_t dst_page,
                   const SeqPat *src_pat, uint8_t src_trk, uint8_t src_page);
int  seq_copy_track(SeqPat *dst_pat, uint8_t dst_trk,
                    const SeqPat *src_pat, uint8_t src_trk);
void seq_copy_pat(SeqPat *dst_pat, const SeqPat *src_pat);
void seq_undo_push(uint8_t pat_idx);
int  seq_undo_pop(uint8_t pat_idx);
int  seq_undo_pat(void);                        /* the pattern the undo copy is of; -1: there is none */
uint32_t seq_edit_gen(void);                    /* monotonic counter incremented on every pattern/song mutation */

/* Saved songs (plan 4.1, 4.2). A song is the four patterns, the chain and its sidechain, TEMPO and the sequencer's
 * echo and reverb, packed (only the steps and locks in use) into two parts of at most SQ_PART_MAX bytes, one store
 * object each. Each slot has two banks: a save goes to the bank that does not hold the slot's song, and a bank
 * counts only when both parts are whole and carry one generation, so a power cut anywhere leaves the save before.
 * The port gives the store (h1_song_io); main loop only, never the audio side. */
#define SQ_NSLOTS       2u
#define SQ_STORE_OBJS   8u                             /* objects: slot * 4 + bank * 2 + part */
#define SQ_PART_MAX     3584u                          /* (leaves a sector's bytes 0xF00 up erased) */
#define SQ_SONG_MAGIC   0x38533148u                    /* "H1S8" */
typedef int (*seq_read_fn)(uint32_t obj, void *dst, uint32_t max);    /* bytes read, < 0: none */
typedef int (*seq_write_fn)(uint32_t obj, const void *src, uint32_t len);   /* 0: written */
void     seq_store_io(seq_read_fn rd, seq_write_fn wr, uint8_t *buf /* SQ_PART_MAX at least */);
int      seq_song_save(int slot);                      /* 0: saved */
int      seq_song_load(int slot);                      /* 0: loaded; -1: nothing good there, nothing changed */
uint32_t seq_song_gen(int slot);                       /* 0: the slot holds nothing */
int      seq_song_boot(void);                          /* the newest song of all, loaded: its slot, or -1 */
int      seq_song_dirty(void);                         /* 1: unsaved changes in pat/chain/tempo/master-FX */
void     seq_song_mark_dirty(void);

/* Transport & audio-side clock (called from audio ISR or host test) */
void     seq_play(int on);
int      seq_playing(void);
void     seq_set_fill(int held);
/* LIVE REC: these lanes (drum) or note slots (synth) of a step were heard as they were played: not to fire again
 * on this pass (the next `ticks` master ticks). seq_play forgets them. */
void     seq_skip_set(uint8_t trk, uint8_t step, unsigned bits, uint32_t ticks);
unsigned seq_skip_get(uint8_t trk, uint8_t step, uint32_t tick);
void     seq_step_ticks(uint32_t nticks, seq_fire_fn cb, void *ctx);
void     seq_advance_frames(uint32_t nframes, f32 sr, seq_fire_fn cb, void *ctx);

/* Read-only transport telemetry for UI */
uint8_t  seq_cur_pat(void);
/* While playing: the pattern to move to at the end of this one. The playing one (or SQ_NPAT) queues nothing;
 * seq_play forgets it. */
void     seq_queue(uint8_t pat_idx);
uint8_t  seq_queued(void);             /* SQ_NPAT or more: none */
uint8_t  seq_cur_chain_idx(void);
uint8_t  seq_cur_chain_rep(void);
uint8_t  seq_chain_entered(void);
uint32_t seq_master_tick(void);
uint32_t seq_pat_pos_ticks(void);
uint32_t seq_pat_tick(void);
uint32_t seq_speed_ticks(uint8_t speed);
