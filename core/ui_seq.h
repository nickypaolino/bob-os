/* h1 - BOB-OS V08 Elektron Digitakt + Syntakt Sequencer UI API. */
#pragma once
#include <stdint.h>
#include "seq.h"

enum {
    UISQ_NONE = 0,
    UISQ_GRID,       /* 16-step grid + BK1..BK8 [TRK 1..8] + BK9 POOL + BK10 RETRIG */
    UISQ_TRACKS,     /* 8-track select / mix / mute / solo / machine assign */
    UISQ_TB3PO,      /* Hold SEQ on BASS tracks: TB-3PO live bassline generator */
    UISQ_TRIG,       /* step trig / cond / p-locks inspector */
    UISQ_CHAIN,      /* 4-pattern A/B/C/D selector & chain queue */
    UISQ_SOUND,      /* track SRC/Machine view */
    UISQ_SIDE,       /* FX | SIDE | MASTER tab 2: Sidechain Ducking */
    UISQ_MASTER,     /* FX | SIDE | MASTER tab 3: Master Bus Comp + Sub Rumble */
    UISQ_SONG,       /* SAVE -> SONGS */
    UISQ_POOL        /* BK9 -> 32-Preset Factory Sound Pool Browser */
};

typedef struct UiSeqView {
    uint8_t mode;
    uint8_t pat;
    uint8_t trk;
    uint8_t page;
    uint8_t lane;
    uint8_t step;
    uint8_t trig_page;
    uint8_t rec_mode;     /* 0 = off, 1 = GRID REC, 2 = LIVE REC */
    uint8_t tb_page;      /* 0 = GEN, 1 = KEY */
    uint8_t play_step;
    uint8_t hold_step;
} UiSeqView;

void        ui_seq_draw(const UiSeqView *v);
void        ui_seq_init(void);
const char *ui_seq_lane_name(int inst, int algo, int lane);
const char *ui_seq_lane_full(int lane);
uint8_t     ui_seq_lane(void);
void        h1_vol_ring(const char *label, int pct);
void        h1_state_touch(void);
void        ui_seq_toggle(void);
void        ui_seq_enter_grid(void);
int         ui_seq_active(void);
int         ui_seq_away(void);
void        ui_seq_leave(void);
void        ui_seq_return(void);
void        ui_seq_track(uint8_t *inst, uint8_t *algo);
uint8_t     ui_seq_trk(void);
void        ui_seq_set_trk(uint8_t trk);
void ui_seq_brush_clear(int t);                   /* the last note of a track (-1: of all) is forgotten */
void        ui_seq_pick(uint8_t inst);
uint8_t     ui_seq_mode(void);
int         ui_seq_rec(void);
int         ui_seq_motion_rec(void);
void        ui_seq_rec_toggle(void);
void        ui_seq_rec_stop(void);
void        ui_seq_on_play(void);
int         ui_seq_live_undo(void);
int         ui_seq_live_midi(int note, int down, int vel);
int         ui_seq_live_lock(int enc, uint8_t slot, int base_v, int d, int coarse, int src_k);
int         ui_seq_live_lock_ex(int enc, uint8_t slot, int base_v, int lo, int hi, int d, int coarse, int src_k, int is_enum);
int         ui_seq_live_lock_set(uint8_t slot, uint8_t val);
int         ui_seq_live_lock_val(uint8_t trk, uint8_t slot);
int         ui_seq_step_held(void);
int         ui_seq_hold_step(void);
int         ui_seq_hold_lock(int enc, uint8_t slot, int base_v, int lo, int hi, int d, int coarse, int src_k, int is_enum);
int         ui_seq_hold_lock_set(uint8_t slot, uint8_t val);
int         ui_seq_hold_lock_val(uint8_t trk, uint8_t slot);
int         ui_seq_chromatic(void);
void        ui_seq_set_chromatic(int on);
int         ui_seq_chrm_key(int key, uint32_t btn_held, int *on);
void        ui_seq_show_steps(void);
void        ui_seq_draw_active(void);
int         ui_seq_button(int btn, int down, uint32_t btn_held);
int ui_seq_mute_key(int key, int down, uint32_t btn_held, uint32_t ms);    /* EDIT + BK1..BK8: mute, solo */
int         ui_seq_key(int key, int down, uint32_t btn_held, uint32_t ms);
void        ui_seq_key_lost(int key);            /* let go where its own screen does not see it: nothing is held by it any more */
int         ui_seq_live(int key, int down, int note, int vel, uint32_t btn_held);
int         ui_seq_encoder(int enc, int d);
int         ui_seq_control(int enc, int *v, int *lo, int *hi, const char **name, const char **text);
int         ui_seq_control_set(int enc, int v);
void        ui_seq_hold(uint32_t rec_ms);
void        ui_seq_tick(uint32_t now_ms);
void        ui_seq_idle_tick(uint32_t now_ms);
int         h1_ui_accel(int enc, int d);
int         h1_ui_step_snap(int enc, int cur, int d, int lo, int hi, int coarse, const int *marks, int nmarks);
int         h1_ui_edit_held(void);
uint32_t    ui_seq_playhead_led(void);
uint32_t    ui_seq_key_leds(void);
void        ui_seq_open_chain(void);
int         ui_seq_open_tb3po(void);
void        ui_seq_tb3po_flip(void);
void        ui_seq_open_side(int from_home);
void        ui_seq_cancel_side_home(void);
void        ui_seq_open_tracks(int from_home);
void        ui_seq_open_songs(int from_home);
void        ui_seq_open_pool(int from_home);
int         ui_seq_global_key(int key, int down, uint32_t btn_held, uint32_t ms);
int         ui_seq_global_encoder(int enc, int d);
uint32_t    ui_seq_global_leds_hi(void);
uint32_t    ui_seq_global_leds(void);
uint32_t    ui_seq_global_leds_mid(void);
uint32_t    ui_seq_global_leds_ulow(void);
int         ui_seq_songs_from_home(void);
void        ui_seq_step_track(int d);
int         ui_seq_saving(void);
uint32_t    ui_seq_key_leds_mid(void);
uint32_t    ui_seq_key_leds_ulow(void);
uint32_t    ui_seq_key_leds_hi(void);
uint8_t     ui_seq_orig(int knob);
uint8_t     ui_seq_act(int trk);
int         ui_seq_punching(void);
void        ui_seq_edit_used(void);
void        ui_seq_pat_fx_sync(void);
void        ui_seq_pat_fx_reload(void);
void        ui_seq_pat_fx_save(void);
int         ui_seq_pat_fx_base(int k);
int         ui_seq_pat_fx_dirty(void);
uint8_t     ui_seq_pat(void);
uint32_t    ui_seq_away_lane_leds(uint32_t *hits, uint32_t *bk_mask);
void        ui_seq_sync_track_strip(uint8_t trk);
