/* h1 - Phase 3 Digitakt-style sequencer UI screens (Step 3.6c).
 * Drawn with core/gfx.c vector primitives in stock H1's 240x240 monochrome + ink-ramp canon.
 * Every screen uses the 4-column bottom strip at cx = 30, 90, 150, 210 aligned under K1..K4. */
#pragma once
#include <stdint.h>
#include "seq.h"

enum {
    UISQ_NONE = 0,
    UISQ_GRID,       /* 16-step grid (synth or drum lane view) */
    UISQ_TRACKS,     /* 8-track select / mix / mute / solo */
    UISQ_EUCLID,     /* per-track / per-12-drum-lane Euclidean ring + preview */
    UISQ_TRIG,       /* held-step trig & p-lock overlay */
    UISQ_CHAIN,      /* 4-pattern A/B/C/D selector & chain queue */
    UISQ_SOUND,      /* EDIT tapped on the grid: the track's (a drum: the picked lane's) own four knobs */
    UISQ_SIDE,       /* EDIT tapped on TRACKS: the sidechain (T1 ducks the mix) */
    UISQ_SONG        /* SAVE tapped: the two song slots, save and load */
};

typedef struct UiSeqView {
    uint8_t mode;         /* UISQ_* */
    uint8_t pat;          /* 0..3 (A..D) */
    uint8_t trk;          /* 0..7 (T1..T8) */
    uint8_t page;         /* 0..3 (steps 1-16..49-64) */
    uint8_t lane;         /* 0..11 (drum lane when track is drum) */
    uint8_t step;         /* held/selected step 0..63 (for UISQ_TRIG) */
    uint8_t trig_page;    /* 0 = NOTE/VEL/LEN/uT, 1 = CND/SLD/RAT/RTE */
    uint8_t rec_mode;     /* 0 = off, 1 = GRID REC, 2 = LIVE REC */
    uint8_t euc_pulses;   /* preview values (non-destructive) */
    uint8_t euc_steps;
    uint8_t euc_rot;
    uint8_t euc_prob;
    uint8_t euc_confirm;  /* 1 = show OVERWRITE? prompt */
    uint8_t play_step;    /* current playhead step 0..63 (0xFF = stopped) */
    uint8_t hold_step;    /* a step key held on the grid: its step 0..63, for the p-lock view; 0xFF = none */
} UiSeqView;

void     ui_seq_draw(const UiSeqView *v);
void     ui_seq_init(void);
const char *ui_seq_lane_name(int inst, int algo, int lane);   /* a drum lane, as the screens name it */
const char *ui_seq_lane_full(int lane);                       /* full drum lane name for FX header & mute toasts */
uint8_t     ui_seq_lane(void);                                /* active drum lane 0..11 */
void        h1_vol_ring(const char *label, int pct);          /* circular volume ring overlay (GLOBAL-style) */
void        h1_state_touch(void);                             /* mark settings state dirty for flash save */
void     ui_seq_toggle(void);             /* into the sequencer's grid, or out of it (double-tap SEQ) */
int      ui_seq_active(void);             /* its screen is up (not while away on a page) */
int      ui_seq_away(void);               /* on a normal page, opened from the sequencer: it plays on */
void     ui_seq_leave(void);              /* for a page */
void     ui_seq_return(void);             /* from it */
void     ui_seq_track(uint8_t *inst, uint8_t *algo);   /* the picked track's */
uint8_t  ui_seq_trk(void);                  /* the picked track */
void     ui_seq_pick(uint8_t inst);       /* on the way in: the lowest track holding it, else it goes onto a track of its kind */
uint8_t  ui_seq_mode(void);
int      ui_seq_rec(void);                /* 0 keys only, 1 writing steps, 2 LIVE, 3 LIVE armed (waits for a key) */
void     ui_seq_draw_active(void);
int      ui_seq_button(int btn, int down, uint32_t btn_held);   /* 2, on the way up: open btn's page */
int      ui_seq_key(int key, int down, uint32_t btn_held, uint32_t ms);
/* LIVE REC: the key plays the selected track and is written into the pattern; 1 when taken (down or up) */
int      ui_seq_live(int key, int down, int note, int vel, uint32_t btn_held);
int      ui_seq_encoder(int enc, int d);
int      ui_seq_control(int enc, int *v, int *lo, int *hi, const char **name, const char **text);   /* 1 if the sequencer owns the knob */
int      ui_seq_control_set(int enc, int v);
void     ui_seq_hold(uint32_t rec_ms);      /* REC is down, for this long: each frame (ui.c holds) */
void     ui_seq_tick(uint32_t now_ms);      /* per-frame hold timers (SONGS 1 s slot hold, etc.) */
void     ui_seq_idle_tick(uint32_t now_ms); /* per-frame preview timeout & clock update even when not on seq screen */
int      h1_ui_accel(int enc, int d);       /* shared knob velocity acceleration (core/ui.c) */
uint32_t ui_seq_key_leds(void);
void     ui_seq_open_chain(void);        /* SEQ re-tap: GRID -> PATTERNS -> EUCLID -> GRID */
void     ui_seq_open_side(int from_home);/* FX re-tap: open SIDECHAIN (tab 2 of FX) */
void     ui_seq_cancel_side_home(void);  /* FX+W1..W4 punch: clear pending SIDECHAIN return-to-HOME */
void     ui_seq_open_tracks(int from_home); /* SEL: open TRACKS (tab 1 of SEL) */
void     ui_seq_open_songs(int from_home);  /* SAVE anywhere: open SONGS */
int      ui_seq_songs_from_home(void);
void     ui_seq_step_track(int d);       /* step picked track T1..T8 with hard end-stops */
int      ui_seq_saving(void);            /* 1 while SONGS save progress bar is visible */
uint32_t ui_seq_key_leds_mid(void);      /* secondary guides (beats, other lanes, empty tracks) */
uint32_t ui_seq_key_leds_ulow(void);     /* ultra-dim unselected drum BK1..BK11 guides on GRID */
uint32_t ui_seq_key_leds_hi(void);       /* bright accents ONLY (moving playhead, soloed tracks) */
uint8_t  ui_seq_orig(int knob);            /* SOUND / TRACKS: where knob 0..3 stood when the page (or its track) opened */
uint8_t  ui_seq_act(int trk);              /* TRACKS: how brightly track trk's activity mark glows now (0 off .. 9) */
int      ui_seq_punching(void);          /* the punch-in effects held just now, a bit each; 0 = none */
void     ui_seq_edit_used(void);         /* mark held EDIT consumed (e.g. EDIT+MASTER in ui.c) */
void     ui_seq_pat_fx_sync(void);       /* apply active pattern's saved FX snapshot on transition */
void     ui_seq_pat_fx_reload(void);     /* Elektron-style quick FX undo/redo snap-back */
void     ui_seq_pat_fx_save(void);       /* store live master FX onto active pattern A..D */
int      ui_seq_pat_fx_base(int k);      /* saved FX baseline 0..100 (or -1 if none) for PG_FX ticks */
int      ui_seq_pat_fx_dirty(void);      /* 1 if live master FX differs from active pattern's baseline */
uint8_t  ui_seq_pat(void);               /* currently viewed/active pattern 0..3 */
uint32_t ui_seq_away_lane_leds(uint32_t *hits, uint32_t *bk_mask); /* PG_FX away-mode drum black-key ladder */
