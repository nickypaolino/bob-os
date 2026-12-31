/* h1 - BOB-OS V08 Elektron Digitakt + Syntakt 4x8x64 Sequencer (Song v12).
 *
 * 5-slot atomic pointer-swap pat_pool[5]: 4 immutable active patterns (A..D) + 1 UI edit slot.
 * Every track T1..T8 is universal (any Machine M0..M8) with its own TrackStrip (SRC/FLTR/AMP/LFO)
 * and 128-entry Digitakt Sparse Lock Pool (SeqLockEntry[SEQ_MAX_LOCKS], 12 B exact). */
#pragma once
#include <stdint.h>
#include "mathx.h"
#include "internal.h"

#define SQ_NPAT         4     /* patterns per bank: A, B, C, D */
#define SQ_NTRK         8     /* 8 universal tracks: T1..T8 */
#define SQ_NSTEP        64    /* max steps per track (4 pages of 16) */
#define SQ_NLANE        12    /* kept for legacy migration/Euclid bounds */
#define SQ_NPOLY        4     /* polyphonic notes per step */
#define SQ_NACTIVE      254   /* active non-empty step slots per pattern (0..253; 0xFF = SQ_STEP_NONE) */
#define SEQ_MAX_LOCKS   128u  /* up to 128 distinct locked steps per pattern (Song v26) */
#define SQ_NLOCKS       128   /* alias for compatibility */
#define SQ_LOCK_CELLS   224u  /* 224 x 4 B 2-param cells = up to 448 locked params per pattern */
#define SQ_NCHAIN       16    /* max queued pattern chain length */
#define SQ_PPQ16        24    /* master ticks per 16th-note step (96 PPQN) */
#define SQ_STEP_NONE    0xFFu
#define SQ_LOCK_NONE    0xFFu

/* Per-track rational speeds against master clock (all divide SQ_PPQ16=24 exactly) */
enum {
    SQ_SPD_1_8 = 0,    /* 192 ticks / step */
    SQ_SPD_1_4,        /*  96 ticks / step */
    SQ_SPD_1_2,        /*  48 ticks / step */
    SQ_SPD_3_4,        /*  32 ticks / step */
    SQ_SPD_1,          /*  24 ticks / step (default) */
    SQ_SPD_3_2,        /*  16 ticks / step */
    SQ_SPD_2,          /*  12 ticks / step */
    SQ_NSPEED
};

/* Trig flags */
enum {
    SQF_NOTE  = 1 << 0,   /* fires note(s) */
    SQF_LOCK  = 1 << 1,   /* lock-only trig (applies locks without amp retrigger) */
    SQF_SLIDE = 1 << 2,   /* pitch glides from previous note */
    SQF_ACC   = 1 << 3    /* 303/Syntakt step accent */
};

/* Trig conditions */
enum {
    SQC_ALWAYS = 0,
    SQC_FILL,
    SQC_NOT_FILL,
    SQC_PRE,
    SQC_NOT_PRE,
    SQC_FIRST,
    SQC_NOT_FIRST,
    SQC_PROB_BASE = 16,
    SQC_RATIO_BASE = 128
};
#define SQC_PROB(pct)     ((uint8_t)(SQC_PROB_BASE + ((pct) < 1 ? 0 : (pct) > 100 ? 99 : (pct) - 1)))
#define SQC_RATIO(a, b)   ((uint8_t)(SQC_RATIO_BASE + ((a) - 1) * 8 + ((b) - 1)))

/* Parameter IDs for seq_lock_set / seq_lock_get / seq_lock_del (24 per-track settings) */
enum {
    SQLP_SRC0 = 0,
    SQLP_SRC1 = 1,
    SQLP_SRC2 = 2,
    SQLP_SRC3 = 3,
    SQLP_CUTOFF = 4,
    SQLP_RESO = 5,
    SQLP_DRIVE = 6,
    SQLP_DECAY = 7,
    SQLP_SEND_EC = 8,
    SQLP_SEND_RV = 9,
    SQLP_SOUND = 10,
    SQLP_RETRIG = 11,
    /* Build C4: 12 new per-track lockable settings */
    SQLP_FENV = 12,
    SQLP_FTYPE = 13,
    SQLP_ATTACK = 14,
    SQLP_DTYPE = 15,
    SQLP_LFO_WAVE = 16,
    SQLP_LFO_SPD = 17,
    SQLP_LFO_DEP = 18,
    SQLP_LFO_DEST = 19,
    SQLP_LFO_MODE = 20,
    SQLP_PAN = 21,           /* 0..100 mapped to -50..+50 (50 = Center) */
    SQLP_LEVEL = 22,         /* 0..100 */
    SQLP_CHORUS = 23,        /* 0 = OFF, 1 = ON */
    SQLP_COUNT = 24
};
#define SQLP_SEND_DLY SQLP_SEND_EC
#define SQLP_SEND_REV SQLP_SEND_RV
#define SQLP_ALGO     SQLP_SOUND

/* Compact 4-byte 2-param cell stored in SeqPat.lock_cells[] */
typedef struct SeqLockCell {
    uint8_t p0, v0;          /* param 0..SQLP_COUNT-1 (0xFF = empty), value 0..255 */
    uint8_t p1, v1;          /* param 0..SQLP_COUNT-1 (0xFF = empty), value 0..255 */
} SeqLockCell;

/* Unpacked 24-byte stack view for step playback, copy/paste, and UI drawing (NOT stored in pat_pool) */
typedef struct SeqLockEntry {
    uint8_t v[SQLP_COUNT];   /* 0xFF = unlocked (except v[SQLP_RETRIG]: 0 = off) */
} SeqLockEntry;

#define SQ_TB3PO_NSCALES 6
#define SQ_TB3PO_NSTYLES 4

enum {
    TB3PO_STYLE_ACID = 0,
    TB3PO_STYLE_TECHNO = 1,
    TB3PO_STYLE_FUNK = 2,
    TB3PO_STYLE_SUB = 3
};

typedef struct SeqTb3po {
    uint8_t  density;        /* 0..100 % */
    uint8_t  accent;         /* 0..100 % */
    uint8_t  slide;          /* 0..100 % */
    uint8_t  oct_range;      /* 1..3 */
    uint8_t  root;           /* 0 = C .. 11 = B */
    uint8_t  scale;          /* 0..SQ_TB3PO_NSCALES-1 */
    uint8_t  base_oct;       /* 0..4 (1 = root 24+root) */
    uint8_t  mutate_bars;    /* 0 = OFF, 1..16 = bars */
    uint32_t seed;           /* 1..0xFFFF */
} SeqTb3po;

typedef struct SeqStep {
    uint8_t  notes[SQ_NPOLY]; /* 0 = empty, 1..128 = MIDI+1 */
    uint8_t  vel;             /* 1..127 (default 127) */
    uint8_t  len;             /* gate length in 1/4 steps (4 = 1 full step) */
    int8_t   micro;           /* microtiming -23..+23 ticks */
    uint8_t  cond;            /* SQC_* condition */
    uint8_t  flags;           /* SQF_* */
    uint8_t  ratchet;         /* legacy/direct retrig count 1..8 (1 = normal) */
    uint8_t  rat_rate;        /* 0=1/16, 1=1/32, 2=1/64 */
    uint8_t  lock_idx;        /* index into pat->locks[SEQ_MAX_LOCKS], or SQ_LOCK_NONE */
} SeqStep;

typedef struct SeqTrack {
    uint8_t    inst;               /* MachineId 0..MACH_COUNT-1 */
    uint8_t    algo;               /* 0..SMP_COUNT-1 on M0:DT-SMP, 0..7 on M1..M8 */
    uint8_t    drum_bus;           /* 1 = route to dry un-ducked drum bus sc_dl/sc_dr */
    uint8_t    len;                /* 1..64 steps */
    uint8_t    speed;              /* SQ_SPD_* */
    uint8_t    level;              /* 0..100 */
    int8_t     pan;                /* -50..+50 */
    uint8_t    mute;               /* 0/1 */
    uint8_t    solo;               /* 0/1 */
    uint8_t    rev_send;           /* 0..100 */
    uint8_t    del_send;           /* 0..100 */
    uint8_t    vmode;              /* VMODE_MONO / LEGATO / CHORD1 / POLY */
    TrackStrip strip;              /* 17 B: per-track SRC / FLTR / AMP / LFO */
    uint8_t    step_idx[SQ_NSTEP]; /* SQ_STEP_NONE or 0..SQ_NACTIVE-1 */
} SeqTrack;

typedef struct SeqPat {
    uint8_t      mlen;
    uint8_t      swing;
    uint8_t      bpm;
    uint8_t      choke_flags;      /* bit 0 = choke_34 (T3 chokes T4) */
    SeqTrack     trk[SQ_NTRK];
    SeqStep      steps[SQ_NACTIVE];
    uint8_t      step_next[SQ_NACTIVE];
    SeqLockCell  lock_cells[SQ_LOCK_CELLS];
    uint8_t      lock_next[SQ_LOCK_CELLS];
    uint8_t      lock_free;
    uint8_t      lock_used;        /* distinct locked steps (0..SEQ_MAX_LOCKS) */
    uint8_t      lock_cells_used;  /* allocated 2-param cells (0..SQ_LOCK_CELLS) */
    uint8_t      step_free;
    uint8_t      step_used;
} SeqPat;

typedef struct SeqChain {
    uint8_t chain[SQ_NCHAIN];
    uint8_t chain_rep[SQ_NCHAIN];
    uint8_t chain_len;
    uint8_t chain_on;
    uint8_t start_pat;
    uint8_t sc[4];                 /* PUMP: amount 0..100, trigger PUMP_*, length 10..100 %, shape 0..3 */
    uint8_t pat_mfx[SQ_NPAT][4];
    uint8_t pat_mfx_set;
    uint8_t master_glue;           /* M4.1: 0..100 Master Analog Glue/Drive ahead of limiter (0 = bypass) */
    uint8_t rumble;                /* Wave 1.1: 0..100 dedicated 2 KB mono techno sub-rumble */
    uint8_t glue_hpf;              /* Wave 1.2: 0..4 Master Bus Comp SC HPF (OFF/60/90/120/160 Hz; def 2) */
    uint8_t rumble_tail;           /* Wave 1.2: 0..100 Sub-Rumble tail/LPF (default 45) */
    uint8_t midi_cfg[SQ_NTRK];     /* Stage 2A: per-track MIDI channel (0..16) + route (INT/EXT/BOTH) */
    uint8_t midi_g[2];             /* Stage 2A: [0] clk | (cc<<2); [1] port mask | MIDI_BLE_BOOT */
    /* Sprint 16-18: 8 B Global Chorus + Space Tape Echo trailer (Song v25) */
    uint8_t echo_time;             /* 0..100 (Sprint 18) */
    uint8_t echo_fb;               /* 0..100 (Sprint 18) */
    uint8_t echo_tone;             /* 0..100 (Sprint 18) */
    uint8_t echo_wow_pp;           /* bits 0..6 wow 0..100, bit 7 ping-pong (Sprint 18) */
    uint8_t chorus_mode;           /* 0=OFF, 1=I, 2=II, 3=I+II */
    uint8_t chorus_amt;            /* 0..100 (default 70) */
    uint8_t chorus_mask;           /* bit t (0..7) = T1..T8 routed to Global Juno BBD Chorus */
    uint8_t fx_flags;              /* reserved flags */
} SeqChain;

typedef struct SeqFire {
    uint8_t  pat;
    uint8_t  trk;
    uint8_t  step;
    uint8_t  prefired;
    uint8_t  slide;
    uint8_t  ratchet_idx;
    uint8_t  vel_ov;         /* 0 = use st->vel; 1..127 = retrig velocity curve / accent override */
    uint8_t  pad_f;
    uint32_t master_tick;
    const SeqStep *st;
} SeqFire;

typedef void (*seq_fire_fn)(const SeqFire *ev, void *ctx);

/* Lifecycle & 5-slot atomic snapshot API */
void            seq_init(void);
SeqPat         *seq_edit_pat(uint8_t pat_idx);
void            seq_commit_pat(uint8_t pat_idx);
int seq_trk_silent(const SeqPat *pat, int trk);  /* by a solo (one track at most, heard though muted), or else by its mute */
const SeqPat   *seq_live_pat(uint8_t pat_idx);
SeqChain       *seq_chain_work(void);
void            seq_chain_commit(void);
const SeqChain *seq_chain_live(void);

/* Step & sparse lock pool helpers */
const SeqStep      *seq_step_get(const SeqPat *pat, uint8_t trk, uint8_t step);
uint8_t             seq_full_count(void);
SeqStep            *seq_step_get_mut(SeqPat *pat, uint8_t trk, uint8_t step);
void                seq_track_set_inst(SeqPat *pat, uint8_t trk, uint8_t inst, uint8_t algo);
int seq_juno_elsewhere(const SeqPat *pat, int trk);
int seq_juno_barred(const SeqPat *pat, int trk, int pid, int all);   /* a step of trk may not borrow this pool sound: the JUNO is another
                                                                     * track's (all: a later track's borrowed one counts too, for the menus) */
void seq_one_juno(SeqPat *pat);
void                seq_lock_entry_clear(SeqLockEntry *e);
int                 seq_step_has_locks(const SeqPat *pat, const SeqStep *stp);
int                 seq_step_lock_unpack(const SeqPat *pat, const SeqStep *stp, SeqLockEntry *out);
int                 seq_step_lock_apply(SeqPat *pat, uint8_t trk, uint8_t step, const SeqLockEntry *in);
uint8_t             seq_lock_used(const SeqPat *pat);
uint8_t             seq_lock_cells_used(const SeqPat *pat);
uint8_t             seq_lock_max_val(uint8_t param);
int                 seq_lock_set(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t val);
int                 seq_lock_get(const SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t *out_val);
int                 seq_lock_del(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param);
void                seq_step_clear_locks(SeqPat *pat, uint8_t trk, uint8_t step);
void                seq_track_clear_locks(SeqPat *pat, uint8_t trk);
void                seq_step_clear(SeqPat *pat, uint8_t trk, uint8_t step);
int                 seq_inst_is_drum(int inst);
void                seq_seed_rng(uint32_t seed);

/* TB-3PO bassline generator (per-pattern, per-track) */
extern const char *const TB3PO_SCALE_NAMES[SQ_TB3PO_NSCALES];
extern const char *const TB3PO_STYLE_NAMES[SQ_TB3PO_NSTYLES];
const SeqTb3po *seq_tb3po_get(uint8_t pat_idx, uint8_t trk);
uint8_t         seq_tb3po_get_style(uint8_t pat_idx, uint8_t trk);
void            seq_tb3po_set_style(uint8_t pat_idx, uint8_t trk, uint8_t style);
void            seq_tb3po_sync_global_key(uint8_t root, uint8_t gscale);
uint32_t        seq_tb3po_get_rng(uint8_t pat_idx, uint8_t trk);
void            seq_tb3po_set_cfg(uint8_t pat_idx, uint8_t trk, const SeqTb3po *cfg, uint32_t rng);
void            seq_tb3po_generate(SeqPat *pat, uint8_t pat_idx, uint8_t trk);
void            seq_tb3po_new(SeqPat *pat, uint8_t pat_idx, uint8_t trk, uint32_t entropy);
void            seq_tb3po_mutate(SeqPat *pat, uint8_t pat_idx, uint8_t trk);
void            seq_tb3po_undo_push(uint8_t pat_idx, uint8_t trk);
int             seq_tb3po_undo_swap(uint8_t pat_idx, uint8_t trk);

/* Pattern chaining, copy/paste, and undo */
void     seq_chain_clear(SeqChain *ch, uint8_t pat_idx);
int      seq_chain_push(SeqChain *ch, uint8_t pat_idx);
int      seq_chain_pop(SeqChain *ch);
int      seq_pat_has_notes(uint8_t pat_idx);
int      seq_copy_step(SeqPat *dst_pat, uint8_t dst_trk, uint8_t dst_step,
                       const SeqPat *src_pat, uint8_t src_trk, uint8_t src_step);
int      seq_copy_page(SeqPat *dst_pat, uint8_t dst_trk, uint8_t dst_page,
                       const SeqPat *src_pat, uint8_t src_trk, uint8_t src_page);
int      seq_copy_track(SeqPat *dst_pat, uint8_t dst_trk,
                        const SeqPat *src_pat, uint8_t src_trk);
void     seq_copy_pat(SeqPat *dst_pat, const SeqPat *src_pat);
void     seq_set_trk_len(SeqPat *pat, uint8_t trk, uint8_t new_len);
void     seq_set_pat_len(SeqPat *pat, uint8_t new_len);
void     seq_undo_push(uint8_t pat_idx);
void     seq_undo_push_trk(uint8_t pat_idx, uint8_t trk);
void     seq_undo_push_mutes(uint8_t pat_idx);
int      seq_undo_pop(uint8_t pat_idx);
int      seq_undo_pat(void);
uint32_t seq_edit_gen(void);

/* Saved songs (Song v24: 4 parts per bank, 1 pattern per part + 10 B 8-ch MIDI Out trailer) */
#define SQ_NSLOTS       2u
#define SQ_PARTS        4u
#define SQ_STORE_OBJS   16u
#define SQ_PART_MAX     3584u
#define SQ_SONG_MAGIC   0x38533148u
#define SQ_SONG_VER_V23 23u
#define SQ_SONG_VER_V24 24u
#define SQ_SONG_VER_V25 25u
#define SQ_SONG_VER     26u
typedef int (*seq_read_fn)(uint32_t obj, void *dst, uint32_t max);
typedef int (*seq_write_fn)(uint32_t obj, const void *src, uint32_t len);
void     seq_store_io(seq_read_fn rd, seq_write_fn wr, uint8_t *buf);
int      seq_song_save(int slot);
int      seq_song_load(int slot);
uint32_t seq_song_gen(int slot);
int      seq_song_boot(void);
int      seq_song_dirty(void);
void     seq_song_mark_dirty(void);

/* Transport & audio-side clock */
void     seq_play(int on);
int      seq_playing(void);
void     seq_set_fill(int held);
void     seq_skip_set(uint8_t trk, uint8_t step, unsigned bits, uint32_t ticks);
unsigned seq_skip_get(uint8_t trk, uint8_t step, uint32_t tick);
typedef void (*seq_clk_fn)(uint8_t rt_byte);
void     seq_set_clk_fn(seq_clk_fn fn);
void     seq_step_ticks(uint32_t nticks, seq_fire_fn cb, void *ctx);
void     seq_advance_frames(uint32_t nframes, f32 sr, seq_fire_fn cb, void *ctx);

/* Read-only transport telemetry */
uint8_t  seq_cur_pat(void);
void     seq_queue(uint8_t pat_idx);
uint8_t  seq_queued(void);
uint8_t  seq_cur_chain_idx(void);
uint8_t  seq_cur_chain_rep(void);
uint8_t  seq_chain_entered(void);
uint32_t seq_master_tick(void);
uint32_t seq_pat_pos_ticks(void);
uint32_t seq_pat_tick(void);
uint32_t seq_speed_ticks(uint8_t speed);
f32      seq_beat_phase(void);
f32      seq_cycle_phase(f32 beats);         /* 0..1 place in a cycle of 0.5, 1 or 2 beats */
