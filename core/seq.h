/* h1 - Phase 3 Elektron Digitakt-style 4x8x64 sequencer (built from scratch).
 *
 * Design rule (kills the mlen=0 hang and torn-save defects at the root):
 *   The audio interrupt ONLY reads the immutable snapshot seq_live().
 *   The UI edits seq_work() freely, then calls seq_commit() which enforces all
 *   invariants (mlen >= 1, trk.len >= 1, valid pool indices) into the inactive
 *   snapshot buffer and publishes it via an atomic index flip. The audio side
 *   picks up the new snapshot cleanly at block/tick boundaries. */
#pragma once
#include <stdint.h>
#include "mathx.h"

#define SQ_NPAT   4    /* patterns per bank: A, B, C, D */
#define SQ_NTRK   8    /* tracks per pattern: T1..T8 */
#define SQ_NSTEP  64   /* max steps per track (4 pages of 16) */
#define SQ_NLANE  12   /* drum lanes per drum track (BONK/TILT/PLUNK) */
#define SQ_NPOLY  4    /* polyphonic notes per synth step */
#define SQ_NLOCKS 255  /* p-lock pool entries per pattern (uint8_t indices; 0xFF = none) */
#define SQ_NCHAIN 16   /* max queued pattern chain length */
#define SQ_PPQ16  24   /* master ticks per 16th-note step (96 PPQN) */
#define SQ_LOCK_NONE 0xFFu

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
    uint8_t is_drum;           /* 1 for BONK/TILT/PLUNK, 0 for synth */
    uint8_t len;               /* 1..64 steps */
    uint8_t speed;             /* SQ_SPD_* */
    uint8_t level;             /* 0..100 */
    int8_t  pan;               /* -50..+50 */
    uint8_t mute;              /* 0/1 */
    uint8_t solo;              /* 0/1 */
    uint8_t rev_send;          /* 0..100 */
    uint8_t del_send;          /* 0..100 */
    SeqEuc  euc[SQ_NLANE];     /* [0] for synth track; [0..11] per drum lane */
    SeqStep steps[SQ_NSTEP];
} SeqTrack;

typedef struct SeqPat {
    uint8_t  mlen;             /* master pattern length in 16th steps (1..64, NEVER 0) */
    uint8_t  swing;            /* 50..80 (%) */
    uint8_t  bpm;              /* 30..240 */
    uint8_t  pad;
    SeqTrack trk[SQ_NTRK];
    SeqLock  locks[SQ_NLOCKS];
    uint8_t  lock_free;        /* free-list head, or SQ_LOCK_NONE */
    uint8_t  lock_used;        /* count of allocated locks (0..SQ_NLOCKS) */
} SeqPat;

typedef struct SeqSnap {
    SeqPat  pat[SQ_NPAT];
    uint8_t chain[SQ_NCHAIN];  /* pattern indices 0..SQ_NPAT-1 */
    uint8_t chain_len;         /* 0 = loop cur_pat; 1..SQ_NCHAIN = play chain in order */
    uint8_t start_pat;         /* initial pattern 0..SQ_NPAT-1 */
} SeqSnap;

/* Event emitted by seq_tick() for a fired step (used by synth.c & host gates) */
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

/* Lifecycle & double-buffered snapshot API */
void seq_init(void);
SeqSnap *seq_work(void);                 /* UI thread: mutable working copy */
void seq_commit(void);                   /* UI thread: validate invariants + publish atomically */
const SeqSnap *seq_live(void);           /* Audio ISR: immutable active snapshot */

/* UI-side editing helpers (operate on seq_work() before seq_commit()) */
void seq_track_set_inst(SeqPat *pat, uint8_t trk, uint8_t inst, uint8_t algo);
int  seq_lock_set(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t val); /* 0=ok, -1=LOCKS FULL */
int  seq_lock_get(const SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t *out_val);
int  seq_lock_del(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param);
void seq_step_clear_locks(SeqPat *pat, uint8_t trk, uint8_t step);
void seq_step_clear(SeqPat *pat, uint8_t trk, uint8_t step);
void seq_seed_rng(uint32_t seed);

/* Euclid generator (Step 3.3): per-track AND per-12-drum-lanes, non-destructive preview/apply */
uint64_t seq_euclid_mask(uint8_t pulses, uint8_t steps, uint8_t rot); /* bit s = hit on step s (0..steps-1) */
int      seq_euclid_has_existing(const SeqPat *pat, uint8_t trk, uint8_t lane); /* 1 if lane/track has trigs */
void     seq_euclid_apply(SeqPat *pat, uint8_t trk, uint8_t lane,
                          uint8_t pulses, uint8_t steps, uint8_t rot, uint8_t prob,
                          uint8_t note); /* note used for synth tracks only; drum uses lane */

/* Pattern chaining, copy/paste, and undo (Step 3.4) */
void seq_chain_clear(SeqSnap *sn, uint8_t pat_idx);
int  seq_chain_push(SeqSnap *sn, uint8_t pat_idx);     /* 0=ok, -1=chain full (SQ_NCHAIN) */

/* Copy/paste (returns 0 on ok, -1 if destination pattern p-lock pool is full) */
int  seq_copy_step(SeqPat *dst_pat, uint8_t dst_trk, uint8_t dst_step,
                   const SeqPat *src_pat, uint8_t src_trk, uint8_t src_step);
int  seq_copy_page(SeqPat *dst_pat, uint8_t dst_trk, uint8_t dst_page,
                   const SeqPat *src_pat, uint8_t src_trk, uint8_t src_page);
int  seq_copy_track(SeqPat *dst_pat, uint8_t dst_trk,
                    const SeqPat *src_pat, uint8_t src_trk);
void seq_copy_pat(SeqPat *dst_pat, const SeqPat *src_pat);

/* Single-level pattern undo (saves one pattern, ~7 KB, not a full 4-pattern bank) */
void seq_undo_push(uint8_t pat_idx);
int  seq_undo_pop(void);                               /* 1=restored, 0=nothing to undo */

/* Atomic H1SQ v7 persistence (Step 3.5): 2 song slots in Cartridge Bay, CRC32 over frozen snapshot.
 * Save serializes from a frozen copy (never tears live audio RAM); load verifies magic/version/size/CRC32
 * BEFORE touching work or publishing via seq_commit() (rejected blobs never corrupt RAM). */
#define SQ_PERSIST_MAGIC   0x37533148u                 /* "H1S7" */
#define SQ_PERSIST_VERSION 7u
#define SQ_NSLOTS          2u
#define SQ_BLOB_HDR_SIZE   16u                         /* magic(4) + ver(4) + payload_size(4) + crc32(4) */
#define SQ_BLOB_MAX        (SQ_BLOB_HDR_SIZE + sizeof(SeqSnap))

uint32_t seq_save_blob(uint8_t *out, uint32_t cap);    /* writes H1S7 blob from frozen snapshot; 0 on error */
int      seq_load_blob(const uint8_t *blob, uint32_t size); /* 0=loaded+committed, -1=rejected (RAM untouched) */

/* Transport & audio-side clock (called from audio ISR or host test) */
void seq_play(int on);
int  seq_playing(void);
void seq_set_fill(int held);
void seq_step_ticks(uint32_t nticks, seq_fire_fn cb, void *ctx);
void seq_advance_frames(uint32_t nframes, f32 sr, seq_fire_fn cb, void *ctx);

/* Read-only transport telemetry for UI */
uint8_t  seq_cur_pat(void);
uint8_t  seq_cur_chain_idx(void);
uint32_t seq_master_tick(void);
uint32_t seq_pat_pos_ticks(void);
uint32_t seq_speed_ticks(uint8_t speed);
