/* BOB-OS V08 — Unified 8-Track Digitakt + Syntakt Audio Engine (core/synth.c).
 *
 * Key V08 Upgrades over V07:
 *  - Reclaimed +32 KB SRAM (ks_line deleted) + +1 KB SRAM (smp_mu_ram deleted) + removed Voice.lay / lay_fx_on.
 *  - Unified 14-voice pool (voices[0..13]) with VMODE_MONO / MONO_LEGATO / CHORD1 / POLY, VF_PROTECT,
 *    and T3 -> T4 choke group support.
 *  - Per-track unified channel strip (SRC + Multimode ZDF SVF FLTR + AMP/Overdrive + BPM-synced LFO
 *    with FREE/TRIG/ONE-SHOT modes) running in zero-wait .c1_text with Core-0 ADPCM/SCW prefetch.
 *  - Preserves V07's split dry-drum bus (sc_dl/sc_dr), Punch-In FX, 10-ch USB audio stems, and 1-CTRL-block lookahead limiter. */
#include "internal.h"
#include "cal.h"
#include "dsp.h"
#include "seq.h"
#include "drums.h"
#include "juno.h"
#include "mach_synth.h"
#include "mach_stab.h"
#include "mach_fm.h"
#include "reverb.h"

void fx_init(f32 sr);
void fx_begin(void);
f32 fx_sc_curve(const ScParams *p);
void fx_sc_apply(f32 *l, f32 *r);
f32 fx_sc_gr(void);
int fx_punch_active(void);
void fx_punch_block(f32 *l, f32 *r, uint8_t mask, f32 bpm);

#ifndef H1_TSIN_BV
f32 sin_tab[SIN_N + 1];
#endif
H1State st;
Voice voices[NVOICE];
VJob vj_tab[NVOICE];
uint32_t eng_rng = 0x2F6E2B1u;
f32 eng_vside[NVSIDE][CTRL];
int8_t eng_vside_slot[NVOICE];
static f32 vside_tail[NVOICE];                   /* 64 B: ~4 ms stereo side-channel steal declick tail (I6) */

static f32 ch_g0[NTRK], ch_g1[NTRK];             /* each track's way into the CHORUS, this block */
static uint8_t ch_open, ch_mask;                 /* Global Juno BBD Chorus send gate & track mask for current block */

static SMALL void vside_free(int vi)
{
    if ((uint32_t)vi < NVOICE) eng_vside_slot[vi] = -1;
}

static SMALL void vside_alloc(int vi)
{
    uint8_t used = 0u;
    int i, s, best_v = -1;
    uint32_t best_st = 0xFFFFFFFFu;
    if ((uint32_t)vi >= NVOICE) return;
    if (eng_vside_slot[vi] >= 0) return;
    for (i = 0; i < NVOICE; i++)
        if (eng_vside_slot[i] >= 0 && voices[i].stage)
            used |= (uint8_t)(1u << eng_vside_slot[i]);
        else if (eng_vside_slot[i] >= 0)
            eng_vside_slot[i] = -1;
    for (s = 0; s < NVSIDE; s++)
        if (!(used >> s & 1u)) {
            eng_vside_slot[vi] = (int8_t)s;
            return;
        }
    for (i = 0; i < NVOICE; i++)
        if (i != vi && eng_vside_slot[i] >= 0 && voices[i].stamp < best_st) {
            best_st = voices[i].stamp;
            best_v = i;
        }
    if (best_v >= 0) {
        s = eng_vside_slot[best_v];
        if (voices[best_v].stage && (voices[best_v].flags2 & VF2_STEREO))
            vside_tail[best_v] = eng_vside[s][CTRL - 1];
        eng_vside_slot[best_v] = -1;
        voices[best_v].flags2 &= (uint8_t)~VF2_STEREO;
        eng_vside_slot[vi] = (int8_t)s;
    }
}

static f32 v_gain[NVOICE];
static uint8_t v_gain_ok[NVOICE];
static f32 v_lk_s[NVOICE][4];
static uint8_t v_lk_ok[NVOICE];
static uint8_t poly_pan_idx[NTRK];
static f32 vout[NVOICE][CTRL];                   /* what each voice made */
static f32 sc_rumble_amt;
static f32 v_cal[NVOICE];                        /* the voice's calibration (cal.h), read at its note-on on core 0 */
void eng_rumble_set(f32 amt) { sc_rumble_amt = clampf(amt, 0.0f, 1.0f); }
static f32 jg[NTRK];                             /* a JUNO track's LEVEL, smoothed; its sends */
static uint8_t jg_ok[NTRK];
static f32 SR = 44100.0f, ISR = 1.0f / 44100.0f;
static int cur_i;
static Blk blk;

/* ---- per-track runtime state (T1..T8) ------------------------------------------------- */
typedef struct Lfo { f32 ph, sh, drift; uint8_t done; } Lfo;
typedef struct TrackRun {
    Blk b;
    f32 src_s[4];                /* smoothed SRC K1..K4 */
    f32 cut_s, res_s, fenv_s, drv_s;
    f32 att, kd, sus, kr;
    f32 lfo_val, lfo_hz, bpm_c;
    f32 bend;
    f32 vol_mod, pan_mod;
    f32 last_pitch;
    Lfo lf;
    uint32_t rates_c;            /* the knobs lfo_hz, att, kd and kr were made from, with bpm_c and the sound */
    uint16_t rates_s;
    uint32_t at;
    uint32_t adv;
} TrackRun;

static TrackRun trun[NTRK];
static uint32_t blkno = 16;
static uint32_t lfo_rng = 0x1F0C1F0Cu;
static f32 run_time, blk_time;
static uint32_t stamp_ctr;
static f32 last_pitch = 60.0f;
static volatile uint32_t note_count, hand_count;
static volatile f32 hand_pitch;
static volatile f32 level_out;
static volatile f32 trk_peak[NTRK];
static volatile f32 lfo_out, lfo_ph_out;
static volatile f32 beat_out;

/* ---- lock-free event queue (main loop -> audio ISR) ----------------------------------- */
static volatile uint32_t evq[64];
static volatile uint32_t ev_w, ev_r;

static void post(uint32_t e)
{
    uint32_t w = ev_w, nx = (w + 1u) & 63u;
    if (nx == ev_r)
        return;
    evq[w] = e;
    ev_w = nx;
}
void eng_post(int type, int a) { post(((uint32_t)type << 8) | ((uint32_t)a & 255u)); }
void eng_post_trk_lock(int trk, int slot, int val)
{
    post(((uint32_t)EV_TRK_LOCK << 8) | ((uint32_t)val & 255u) |
         (((uint32_t)slot & 31u) << 16) | (((uint32_t)trk & 7u) << 21));
}
void eng_post_note(int on, int note, int vel, int from_midi)
{
    post(((uint32_t)(on ? EV_NOTE_ON : EV_NOTE_OFF) << 8) | ((uint32_t)note & 127u) |
         ((uint32_t)iclamp(vel, 1, 127) << 16) | (from_midi ? 1u << 23 : 0u));
}

/* ---- MIDI out (single-writer Core-0 Audio ISR) ---------------------------------------- */
void (*eng_midi_fn)(uint8_t status, uint8_t d1, uint8_t d2);

#define MIDI_OUT_SLOTS  24
#define LIVE_MIDI_SLOTS 16
typedef struct MidiOutSlot {
    uint8_t  trk, ch, note, active;
    uint32_t rem;
} MidiOutSlot;                                   /* 8 B x 24 = 192 B */
typedef struct LiveMidiSlot {
    uint8_t trk, ch, note;
} LiveMidiSlot;                                  /* 3 B x 16 = 48 B */

static MidiOutSlot  midi_slots[MIDI_OUT_SLOTS];
static LiveMidiSlot live_midi[LIVE_MIDI_SLOTS];
static uint8_t      live_midi_n;
static uint8_t      midi_last_cc[SQ_NTRK][6];    /* CC 20,21,22,23,74,71 */
static uint8_t      midi_plk_dirty[SQ_NTRK];
static volatile uint8_t midi_trk_act[SQ_NTRK];
static uint8_t      midi_pat_was = 0xFFu;

static void eng_mout_ch(uint8_t ch, uint8_t status_hi, uint8_t d1, uint8_t d2)
{
    void (*fn)(uint8_t, uint8_t, uint8_t) = eng_midi_fn;
    if (fn) fn((uint8_t)(status_hi | (ch & 15u)), d1, d2);
}
static void eng_mout_rt(uint8_t rt)
{
    void (*fn)(uint8_t, uint8_t, uint8_t) = eng_midi_fn;
    if (fn) fn(rt, 0u, 0u);
}
void eng_mout3(uint8_t status, uint8_t d1, uint8_t d2)
{
    eng_mout_ch(opt[OPT_CHAN] ? (uint8_t)((opt[OPT_CHAN] - 1u) & 15u) : 0u, status, d1, d2);
}
SMALL void eng_post_midi_flush(int trk)
{
    post(((uint32_t)EV_MIDI_FLUSH << 8) | ((uint32_t)trk & 0xFFu));
}
SMALL void eng_post_midi_cc(int trk, int k_idx, uint8_t val7)
{
    post(((uint32_t)EV_MIDI_CC << 8) | ((uint32_t)(trk & 7) << 13) |
         ((uint32_t)(k_idx & 3) << 16) | (uint32_t)(val7 & 127u));
}
SMALL uint8_t eng_midi_trk_act(int trk)
{
    return (trk >= 0 && trk < SQ_NTRK) ? midi_trk_act[trk] : 0u;
}
SMALL void eng_midi_reset_paused(void)
{
    eng_post_midi_flush(0xFE);
}

static SMALL void midi_cc_reset(int trk)
{
    int t, k;
    for (t = 0; t < SQ_NTRK; t++) {
        if (trk >= 0 && t != trk) continue;
        for (k = 0; k < 6; k++) midi_last_cc[t][k] = 0xFFu;
        midi_plk_dirty[t] = 0u;
    }
}
static void midi_slot_flush_trk(int trk)
{
    int i;
    for (i = 0; i < MIDI_OUT_SLOTS; i++) {
        MidiOutSlot *s = &midi_slots[i];
        if (!s->active) continue;
        if (trk >= 0 && (int)s->trk != trk) continue;
        eng_mout_ch(s->ch, 0x80u, s->note, 0u);
        s->active = 0u;
        s->rem = 0u;
    }
}
static void live_midi_flush(int trk)
{
    int i, j = 0;
    for (i = 0; i < (int)live_midi_n; i++) {
        LiveMidiSlot *m = &live_midi[i];
        if (trk < 0 || (int)m->trk == trk) {
            eng_mout_ch(m->ch, 0x80u, m->note, 0u);
        } else {
            live_midi[j++] = *m;
        }
    }
    live_midi_n = (uint8_t)j;
}
static SMALL void midi_slot_on(uint8_t trk, uint8_t ch, uint8_t note, uint8_t vel, uint32_t gframes, int overlap_slide)
{
    int i, pick = -1;
    uint32_t min_rem = 0xFFFFFFFFu;
    if (note >= 128u) return;
    for (i = 0; i < MIDI_OUT_SLOTS; i++) {
        MidiOutSlot *s = &midi_slots[i];
        if (!s->active) {
            if (pick < 0) pick = i;
            continue;
        }
        if (s->trk == trk && s->ch == ch) {
            if (s->note == note) {
                eng_mout_ch(s->ch, 0x80u, s->note, 0u);
                s->active = 0u;
                pick = i;
            } else if (overlap_slide && s->rem > CTRL) {
                s->rem = CTRL;                   /* 1-block (0.725 ms) overlap triggers legato glide on mono external synths */
            }
        }
    }
    if (pick < 0) {
        pick = 0;
        for (i = 0; i < MIDI_OUT_SLOTS; i++)
            if (midi_slots[i].rem < min_rem) { min_rem = midi_slots[i].rem; pick = i; }
        eng_mout_ch(midi_slots[pick].ch, 0x80u, midi_slots[pick].note, 0u);
    }
    midi_slots[pick].trk = trk;
    midi_slots[pick].ch = ch;
    midi_slots[pick].note = note;
    midi_slots[pick].active = 1u;
    midi_slots[pick].rem = gframes >= CTRL ? gframes : CTRL;
    eng_mout_ch(ch, 0x90u, note, (uint8_t)iclamp(vel, 1, 127));
    midi_trk_act[trk]++;
}
static void midi_slot_tick(void)
{
    int i;
    for (i = 0; i < MIDI_OUT_SLOTS; i++) {
        MidiOutSlot *s = &midi_slots[i];
        if (!s->active) continue;
        if (s->rem <= CTRL) {
            eng_mout_ch(s->ch, 0x80u, s->note, 0u);
            s->active = 0u;
            s->rem = 0u;
        } else {
            s->rem -= CTRL;
        }
    }
}
static SMALL int live_midi_on(uint8_t trk, uint8_t note, uint8_t vel)
{
    uint8_t cfg, mch, ch;
    int i;
    if (trk >= SQ_NTRK || note >= 128u) return 0;
    cfg = seq_chain_live()->midi_cfg[trk];
    mch = MIDI_CFG_CH(cfg);
    if (MIDI_CFG_MODE(cfg) == MIDI_TRK_INT || mch == 0u || mch > 16u) return 0;
    ch = (uint8_t)(mch - 1u);
    for (i = 0; i < (int)live_midi_n; i++) {
        if (live_midi[i].trk == trk && live_midi[i].note == note) {
            eng_mout_ch(live_midi[i].ch, 0x80u, note, 0u);
            live_midi[i].ch = ch;
            eng_mout_ch(ch, 0x90u, note, (uint8_t)iclamp(vel, 1, 127));
            midi_trk_act[trk]++;
            return 1;
        }
    }
    if (live_midi_n >= LIVE_MIDI_SLOTS) {
        eng_mout_ch(live_midi[0].ch, 0x80u, live_midi[0].note, 0u);
        for (i = 0; i + 1 < LIVE_MIDI_SLOTS; i++) live_midi[i] = live_midi[i + 1];
        live_midi_n = LIVE_MIDI_SLOTS - 1u;
    }
    live_midi[live_midi_n].trk = trk;
    live_midi[live_midi_n].ch = ch;
    live_midi[live_midi_n].note = note;
    live_midi_n++;
    eng_mout_ch(ch, 0x90u, note, (uint8_t)iclamp(vel, 1, 127));
    midi_trk_act[trk]++;
    return 1;
}
static SMALL void live_midi_off(int trk, uint8_t note)
{
    int i, hit = -1;
    for (i = 0; i < (int)live_midi_n; i++)
        if (live_midi[i].note == note && (trk < 0 || (int)live_midi[i].trk == trk)) { hit = i; break; }
    if (hit < 0 && trk >= 0) {
        for (i = 0; i < (int)live_midi_n; i++)
            if (live_midi[i].note == note) { hit = i; break; }
    }
    if (hit < 0) return;
    eng_mout_ch(live_midi[hit].ch, 0x80u, live_midi[hit].note, 0u);
    for (i = hit; i + 1 < (int)live_midi_n; i++) live_midi[i] = live_midi[i + 1];
    live_midi_n--;
}
static void seq_clk_out(uint8_t rt)
{
    if ((seq_chain_live()->midi_g[0] & 3u) != MIDI_CLK_OFF)
        eng_mout_rt(rt);
}

SMALL void dsp_init(void)
{
#ifndef H1_TSIN_BV
    int i;
    for (i = 0; i <= SIN_N; i++)
        sin_tab[i] = sin_turns((f32)i / (f32)SIN_N);
#endif
    dtsmp_dsp_init();
}

/* ---- scales --------------------------------------------------------------------------- */
static const uint16_t SCALE_MASK[] = {
    0xFFF, 0xAB5, 0x5AD, 0x295, 0x4A9, 0x4E9, 0x6AD, 0x555
};
SMALL int scale_snap(int note)
{
    uint32_t mask = SCALE_MASK[st.keys[1] < 8 ? st.keys[1] : 0];
    int root = st.keys[0] % 12, i;
    for (i = 0; i < 12; i++) {
        int pc = ((note - i - root) % 12 + 12) % 12;
        if (mask & (1u << pc))
            return note - i;
    }
    return note;
}

/* ---- CPU load guard & per-voice state ------------------------------------------------- */
volatile f32 eng_bend, eng_wheel;
static volatile int vcap = NVOICE;
#define SHED_AT 86.0f                            /* the load (%) voices go at, and the one they come back under: eng_load */
#define ROOM_AT 76.0f
static volatile int jcap = JUNO_ALL_VOICES;      /* the JUNO's own: it is thinned out before the pattern loses anything */
static int fast_rel;
static f32 load_s;
static uint32_t load_t;
static uint8_t load_rest, load_over;
static uint16_t jcap_ok_t, jcap_probe_t;         /* clean turns at 82..83.5% for jcap recovery; post-probe stability window */
static uint8_t jcap_backoff = 1u;                /* exponential anti-flap backoff in seconds: 1 -> 2 -> 4 */
static uint8_t jcap_latched;                     /* 1 = repeated probe failure on this scene; stop probing until relief/reset */

static uint32_t sq_gate[NVOICE];
static uint8_t sq_drum_cut[NVOICE];
static uint8_t jnew_ttl[NVOICE];                 /* remaining CTRL blocks (~50 ms) until a new JUNO voice settles in load_s */
#define JUNO_NEW_BLKS 69u
#define JCAP_SEC_TURNS 172u                      /* ~1.0 s @ 44.1 kHz / 256-sample turn */
#define JCAP_PROBE_TURNS 345u                    /* ~2.0 s post-probe stability window */
static f32 v_aud[NVOICE];                        /* per-voice smoothed audible peak for musical voice stealing */
#define V_SEQ 2
/* A JUNO voice takes 6% of a core and its track's bus 3 or 8, a drum 3 to 22: the JUNO's go first, what is dying away,
 * then the pattern's oldest, then a hand's, and one stays */
#define JUNO_LOAD 4.0f                           /* what one more adds to the load, the two cores sharing (measured) */
/* A key holds it: a live one, or one on a sequencer page (those come as the sequencer's: V_SEQ) */
static APART int by_hand(const Voice *v)
{
    return v->stage && v->stage != 4 && v->gate && (v->seq != V_SEQ || ui_seq_note_held(v->part, v->trk & 7, v->note));
}
/* A JUNO note a hand holds: the pattern leaves it alone */
static APART int hand_drum(const Voice *v) { return TRK_OWN(PART_INST(v->part)) && (v->flags2 & VH_HAND) != 0; }   /* (drums.h) */
static APART int juno_held(int i) { return PART_INST(voices[i].part) == MACH_JUNO && by_hand(&voices[i]); }
/* Any note with a pitch that a hand holds (a JUNO's, a 303's during LIVE REC, a SAMPLER's wave): the pattern waits. Not DR_HAND */
static APART int tune_held(int i) { return juno_held(i) || (!(voices[i].flags & VF_DRUM_BUS) && by_hand(&voices[i]) && !(voices[i].flags2 & VH_HAND)); }
static APART int juno_pick(void)
{
    int i, n = 0, best = -1, br = 9;
    f32 bk = 0.0f;
    for (i = 0; i < NVOICE; i++) {
        const Voice *v = &voices[i];
        int r;
        f32 k;
        if (!v->stage || sq_drum_cut[i] || PART_INST(v->part) != MACH_JUNO) continue;
        n++;
        r = v->stage == 4 ? 0 : 1 + by_hand(v);
        k = r ? -(f32)(stamp_ctr - v->stamp) : eng_voice_level(i);
        if (r < br || (r == br && k < bk)) { br = r; bk = k; best = i; }
    }
    return n > 1 ? best : -1;
}
/* How many the JUNO may have now: what it has, and what there is room for (a new one is not in load_s for some 50 ms) */
static APART int juno_room(void)
{
    f32 l = load_s + JUNO_LOAD;
    const f32 lim = (jcap < JUNO_ALL_VOICES) ? 86.0f : 92.0f;
    int i, n = 0, room;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && PART_INST(voices[i].part) == MACH_JUNO && !sq_drum_cut[i]) {
            n++;
            if (jnew_ttl[i]) l += JUNO_LOAD;
        }
    for (room = n; room < JUNO_ALL_VOICES && l <= lim; l += JUNO_LOAD) room++;
    return imax(1, imin(room, jcap));
}
/* Musical voice shed selector:
 *   Tier 1: releasing (stage==4) or decayed AD tail (lvl < 0.05 past 25ms attack), quietest first
 *   Tier 2: chord thinning on multi-voice tracks (tn>2, then tn>1; non-JUNO before JUNO when !cut), quietest first
 *   Tier 3: last resort sole-voice tracks (tn==1), pattern before hand, VF_PROTECT (kick/snare/303) last */
static APART int shed_pick(int cut)
{
    uint8_t tn[NTRK] = {0};
    int i, best = -1, br = 12;
    f32 bk = 1e9f;
    uint32_t best_age = 0u;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && !sq_drum_cut[i]) tn[voices[i].trk & 7u]++;
    for (i = 0; i < NVOICE; i++) {
        const Voice *v = &voices[i];
        int r, vt, prot, jv, held;
        f32 lvl;
        uint32_t age;
        if (!v->stage || sq_drum_cut[i]) continue;
        vt = v->trk & 7u;
        lvl = eng_voice_level(i);
        prot = (v->flags & VF_PROTECT) != 0u;
        jv = PART_INST(v->part) == MACH_JUNO;
        held = tune_held(i);
        age = stamp_ctr - v->stamp;
        if (v->stage == 4) r = 0;
        else if (!held && v->age > 0.025f && lvl < 0.05f) r = 1;
        else if (!held && !prot && tn[vt] > 2u) r = (!cut && jv) ? 3 : 2;
        else if (!held && !prot && tn[vt] > 1u) r = (!cut && jv) ? 5 : 4;
        else if (!held && !prot) r = (v->trk & VT_SEQ) ? 6 : 7;
        else if (held && !prot) r = 8;
        else r = 9;
        if (r < br || (r == br && (lvl < bk - 1.0e-4f || (absf(lvl - bk) <= 1.0e-4f && age > best_age)))) {
            br = r; bk = lvl; best_age = age; best = i;
        }
    }
    return best;
}
/* After every turn of h1_render (the same interrupt): its share of its time, or H1_LOAD_CUT for one that ran out of it.
 * Unified !cut hysteresis: transient spikes are absorbed by the 5.8 ms DMA cushion (neither vcap nor jcap drops on
 * 78/96 or 77/92 transients); non-cut shedding requires sustained overload (load_s>=88 & over>=10 for vcap with floor>=9,
 * sustained severe load for jcap); H1_LOAD_CUT emergency protection remains immediate on turn 1. */
SMALL void eng_load(int pct)
{
    const int cut = pct >= H1_LOAD_CUT;
    const int p = cut ? 100 : iclamp(pct, 0, 200);
    if (jcap_probe_t && --jcap_probe_t == 0u) jcap_backoff = 1u;
    if (cut || p >= 88) {
        if (load_over < 255u) load_over++;
    } else {
        load_over = 0u;
    }
    load_s += ((f32)p - load_s) * ((cut || (p >= 95 && load_s > ROOM_AT && load_over >= 3u)) ? 0.38f : 0.15f);
    if (load_rest) load_rest--;
    if (!load_rest && (cut || (load_s >= 88.0f && load_over >= 5u))) {
        int n = 0, i, jn = 0, thin = 0, j_dropped = 0, k = cut ? 2 : 1, j_hit = juno_pick();
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage && !sq_drum_cut[i]) { n++; jn += PART_INST(voices[i].part) == MACH_JUNO; }
        if (!cut) {
            if (j_hit >= 0) {
                /* Do NOT drop jcap on !cut spikes: shed JUNO only on sustained severe overload */
                int j_severe = (p >= 95 && load_s >= 92.0f && load_over >= 5u) ||
                               (load_s >= 94.0f && load_over >= 6u) ||
                               (load_s >= 90.0f && load_over >= 10u);
                if (!j_severe) return;
            } else {
                int vfloor = load_s >= 94.0f ? 2 : 9;
                if (load_s < 88.0f || load_over < 10u || n <= vfloor) return;
            }
        }
        while (k-- && n > 2) {
            if ((i = juno_pick()) >= 0) { jcap = --jn; thin = 1; j_dropped = 1; }
            else if ((i = shed_pick(cut)) >= 0) thin = 0;
            else break;
            voices[i].gate = 0;
            voices[i].stage = 4;
            sq_gate[i] = 0u;
            sq_drum_cut[i] = 1u;                 /* (gone in a few ms, faded) */
            jnew_ttl[i] = 0u;
            n--;
        }
        if (j_dropped || (cut && jcap_probe_t)) {
            if (jcap_probe_t) {                  /* probe triggered another shed/overrun: widen 1s->2s->4s then latch */
                if (jcap_backoff >= 4u) jcap_latched = 1u;
                else jcap_backoff = (uint8_t)(jcap_backoff * 2u);
                jcap_probe_t = 0u;
            }
            jcap_ok_t = 0u;
        }
        if (!thin) {
            int vfloor = load_s >= 94.0f ? 2 : (cut ? 8 : 9);
            int nvcap = cut ? n : imin(vcap - 1, n);
            vcap = iclamp(nvcap, vfloor, NVOICE);
        }
        load_over = 0u;
        load_rest = cut ? 3u : 8u;               /* (until those are gone and the average shows it) */
        load_t = 0u;
        return;
    }
    if (load_s < ROOM_AT) {
        jcap_latched = 0u;
        if (!jcap_probe_t) jcap_backoff = 1u;
    }
    if ((cut || p >= 96) && load_s >= SHED_AT - JUNO_LOAD) load_t = 0u;
    /* 0.14 s a voice; where one more just fits, 0.25 s. It used to wait for ROOM_AT there: a pattern with a reverb and a bass
     * stands between the two for good, and one spike took its notes away for as long as it played (Nick, 335edc5) */
    if (++load_t >= (load_s < ROOM_AT ? 24u : 43u)) {
        load_t = 0u;
        if (load_s < SHED_AT - JUNO_LOAD) {
            int i, n = 0;
            for (i = 0; i < NVOICE; i++) n += voices[i].stage != 0;
            if (!jcap_latched && (vcap == NVOICE || n < vcap) && jcap < JUNO_ALL_VOICES) {
                jcap++;                          /* (a limit nobody meets costs nothing to raise) */
                jcap_ok_t = 0u;
                jcap_backoff = 1u;
            }
            if (vcap < NVOICE) vcap++;
        } else if (vcap < NTRK && load_s < 87.0f && load_over == 0u && !cut && p < 96) {
            vcap++;                              /* restore 8-track floor so DUB STAB / synths aren't stranded below 8 */
        }
    }
    /* Bounded jcap recovery in the 82..83.5% operating band (peak-gated <94%, latches after 1s->2s->4s probe failure):
     * prevents a single overrun spike on Pattern 3 (~83%) from stranding jcap at 1 forever, while stopping infinite
     * overrun pumping on heavy 85/114% scenes. */
    if (jcap < JUNO_ALL_VOICES && !jcap_latched) {
        if (cut || p >= 94 || load_s >= 86.0f || load_over >= 3u) {
            jcap_ok_t = 0u;
        } else if (load_s < 83.5f && load_over == 0u) {
            uint16_t need = (uint16_t)(JCAP_SEC_TURNS * (jcap_backoff ? jcap_backoff : 1u));
            if (++jcap_ok_t >= need) {
                jcap_ok_t = 0u;
                jcap++;
                jcap_probe_t = JCAP_PROBE_TURNS;
            }
        }
    } else {
        jcap_ok_t = 0u;
    }
}
int eng_vcap(void) { return vcap; }
int eng_jcap(void) { return jcap; }
SMALL int eng_active_voices(void)
{
    int i, nv = 0;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage) nv++;
    return nv;
}

static uint8_t view_pat;
static const SeqPat *trk_pat(void) { return seq_live_pat(seq_playing() ? seq_cur_pat() : view_pat); }
static uint8_t trk_lk[SQ_NTRK][SQLP_COUNT];
static uint8_t voice_lk[NVOICE][SQLP_COUNT];
static uint8_t mfx[4], mfx_set, mfx_open;
static int8_t note_trk = -1;
static uint8_t sq_was, sq_paused;
static int8_t off_pat = -1;                      /* the pattern off_was is of, or -1 */
static uint8_t off_was;                          /* its silent tracks, a block ago */
static uint8_t sq_prev_note[SQ_NTRK];
static volatile uint8_t trk_fires[SQ_NTRK];

static f32 sck[CTRL];
static f32 sc_dl[CTRL], sc_dr[CTRL];
static f32 sc_sub_l, sc_sub_r;
static uint8_t sc_used, sc_live;                 /* a voice went to the drums' own bus in this block; and it is not silent */
static ScParams sc;
static uint8_t sc_hit;                           /* T1 was struck: the KICK trigger of PUMP (2: by a drum) */
static uint8_t sc_rest;                          /* STOP, and no kick by hand since: PUMP opens */
static f32 v_dbus[NVOICE];                       /* Wave 1.2: per-voice smooth 0..1 dry-bus crossfade (zero teleport pops) */
static volatile uint8_t punch_mask;

SMALL void eng_punch_set(uint8_t mask) { punch_mask = (uint8_t)(mask & 0x0Fu); }
uint8_t eng_trk_fires(int trk) { return trk >= 0 && trk < SQ_NTRK ? trk_fires[trk] : 0u; }

H1_INL f32 vol_gain(int pct)
{
    f32 v = (f32)iclamp(pct, 0, 100) * 0.01f;
    return v * (0.45f + 0.55f * v);              /* exact 0..1 unity at 100: zero ceiling slam when all tracks are at 100 */
}

static SMALL void locks_off(void)
{
    int t, k;
    for (t = 0; t < SQ_NTRK; t++)
        for (k = 0; k < SQLP_COUNT; k++)
            trk_lk[t][k] = 0xFFu;
    for (t = 0; t < NVOICE; t++)
        for (k = 0; k < SQLP_COUNT; k++)
            voice_lk[t][k] = 0xFFu;
}

static SMALL void vel_set(Voice *v, int vel, int is_drum_bus)
{
    f32 x, fc;
    vel = iclamp(vel, 1, 127);
    v->vel = (uint8_t)vel;
    if (vel >= 127) {
        v->vamp = 1.0f;
        v->vk = 1.0f;
        return;
    }
    x = (f32)vel * (1.0f / 127.0f);
    v->vamp = 0.18f + 0.82f * x * sqrtfx(x);
    if (is_drum_bus) {
        v->vk = 1.0f;
    } else {
        fc = 14000.0f * exp2fx((x - 1.0f) * 3.0f);
        v->vk = 1.0f - exp2fx(-H1_TAU * fc * ISR * 1.442695f);
    }
}

/* Cold knob-move rate recalculation (7x exp2fx) split out of H1_RAM_DSP track_touch() into Flash SMALL */
static __attribute__((noinline)) SMALL void track_rates_update(TrackRun *r, const SeqTrack *st_, f32 bpm, uint32_t c, uint16_t snd)
{
    const TrackStrip *ts = &st_->strip;
    f32 dt = (f32)CTRL * ISR, brate = SR / (f32)CTRL;
    int k;
    if (snd != r->rates_s) {             /* preset/machine change on ANY track: snap knobs & filter, zero slew burst */
        for (k = 0; k < 4; k++) r->src_s[k] = (f32)ts->src[k] * 0.01f;
        r->cut_s = (f32)ts->flt[0] * 0.01f;
        r->res_s = (f32)ts->flt[1] * 0.01f;
        r->fenv_s = ((f32)ts->flt[2] - 50.0f) * 0.02f;
        r->drv_s = (f32)ts->amp[3] * 0.01f;
        if (r->rates_s) {
            jcap_latched = 0u;
            jcap_backoff = 1u;
            jcap_ok_t = 0u;
            jcap_probe_t = 0u;
        }
    }
    r->rates_c = c;
    r->rates_s = snd;
    r->bpm_c = bpm;
    /* BPM-synced LFO frequency: speed 0..100 -> 0.08 Hz .. ~14 Hz scaled by BPM/120 (supports SQLP_LFO_SPD lock) */
    r->lfo_hz = (bpm * (1.0f / 120.0f)) * 0.08f * exp2fx((f32)(c & 0xFFu) * 0.0745f);
    /* AMP envelope rates: ATK 0..100, DEC 0..94 = AD decay to 0 / 95..100 = INF sustain 1.0, REL 0..100 */
    r->att = dt / (0.0012f * exp2fx(fit_atk(ts->amp[0]) * 0.105f));
    if (ts->amp[1] >= 95u) {
        r->sus = 1.0f;
        r->kd = 0.05f;
    } else {
        r->sus = 0.0f;
        r->kd = onepole_k(0.015f * exp2fx(fit_dec(fit_of(st_->inst, st_->algo)->dec, ts->amp[1]) * 0.082f), brate);
    }
    r->kr = onepole_k(0.010f * exp2fx((f32)ts->amp[2] * 0.085f), brate);
}

/* ---- per-track strip & BPM-synced LFO evaluation (hot path in RAM, cold rates in Flash) */
static __attribute__((noinline)) H1_RAM_DSP void track_touch(int t, const SeqTrack *st_, f32 bpm)
{
    TrackRun *r = &trun[t];
    const TrackStrip *ts = &st_->strip;
    f32 dt = (f32)CTRL * ISR;
    f32 lfo, depth, freq;
    int k, dest;

    if (r->at == blkno)
        return;
    if (r->at != blkno - 1u) {
        for (k = 0; k < 4; k++)
            r->src_s[k] = (f32)ts->src[k] * 0.01f;
        r->cut_s = (f32)ts->flt[0] * 0.01f;
        r->res_s = (f32)ts->flt[1] * 0.01f;
        r->fenv_s = ((f32)ts->flt[2] - 50.0f) * 0.02f;
        r->drv_s = (f32)ts->amp[3] * 0.01f;
    }
    r->at = blkno;

    {                                            /* seven exponentials: only when one of their knobs moves */
        const uint8_t lspd = trk_lk[t][SQLP_LFO_SPD] <= 100u ? trk_lk[t][SQLP_LFO_SPD] : ts->lfo[1];
        uint32_t c = (uint32_t)lspd | (uint32_t)ts->amp[0] << 8 | (uint32_t)ts->amp[1] << 16 | (uint32_t)ts->amp[2] << 24;
        const uint16_t snd = (uint16_t)(st_->inst << 8 | st_->algo);
        if (c != r->rates_c || bpm != r->bpm_c || snd != r->rates_s)
            H1_FAR(track_rates_update)(r, st_, bpm, c, snd);
    }
    {
    const uint8_t lwave = trk_lk[t][SQLP_LFO_WAVE] <= 5u ? trk_lk[t][SQLP_LFO_WAVE] : ts->lfo[0];
    const uint8_t ldep  = trk_lk[t][SQLP_LFO_DEP] <= 100u ? trk_lk[t][SQLP_LFO_DEP] : ts->lfo[2];
    const uint8_t lmode = trk_lk[t][SQLP_LFO_MODE] < LFO_NMODES ? trk_lk[t][SQLP_LFO_MODE] : ts->lfo_mode;
    depth = ((f32)ldep - 50.0f) * 0.02f;   /* bipolar -1..+1, 50 = 0 */
    if (t == (int)st.active_trk && eng_wheel > 0.0f)
        depth = clampf(depth + eng_wheel * 0.35f, -1.0f, 1.0f);
    if (depth == 0.0f && t != (int)st.active_trk) {
        if (r->lfo_val != 0.0f) {
            f32 slew = (lwave <= 1u) ? 0.30f : 0.18f;
            r->lfo_val *= (1.0f - slew);
            if (absf(r->lfo_val) < 1.0e-5f) r->lfo_val = 0.0f;
        }
        lfo = 0.0f;
    } else {
        freq = r->lfo_hz;
        if (!(lmode == LFO_ONE && r->lf.done)) {
            r->lf.ph += freq * dt;
            if (r->lf.ph >= 1.0f) {
                if (lmode == LFO_ONE) {
                    r->lf.ph = 1.0f;
                    r->lf.done = 1u;
                } else {
                    r->lf.ph -= (f32)ifloor(r->lf.ph);
                    r->lf.sh = rng_s(&lfo_rng);
                }
            }
        }
        r->lf.drift += (r->lf.sh - r->lf.drift) * minf(1.0f, freq * dt * 3.0f);
        switch (lwave) {
        case 1: lfo = 4.0f * absf(r->lf.ph - 0.5f) - 1.0f; break;
        case 2: lfo = 1.0f - 2.0f * r->lf.ph; break;
        case 3: lfo = r->lf.ph < 0.5f ? 1.0f : -1.0f; break;
        case 4: lfo = r->lf.sh; break;
        case 5: lfo = clampf(r->lf.drift * 1.6f, -1.0f, 1.0f); break;
        default: lfo = tsin(r->lf.ph); break;
        }
        /* Smooth LFO output across blocks (gentler slew on stepped SQR/RAMP/RND so high SPEED never clips SVF) */
        {
            f32 slew = (lwave <= 1u) ? 0.30f : 0.18f;
            r->lfo_val += (lfo * depth - r->lfo_val) * slew;
        }
        if (t == (int)st.active_trk) {
            lfo_out = r->lfo_val;
            lfo_ph_out = r->lf.ph;
        }
    }
    }

    for (k = 0; k < 4; k++) {
        if ((st_->inst == MACH_SYNTH && H1_FAR(syn_is_stepped)(st_->algo, k)) ||
            (st_->inst == MACH_STAB && k == 0) ||
            (st_->inst == MACH_FM && k == 0))
            r->src_s[k] = (f32)ts->src[k] * 0.01f;   /* stepped enum knobs: snap without intermediate glitch */
        else
            r->src_s[k] += ((f32)ts->src[k] * 0.01f - r->src_s[k]) * 0.10f;
    }
    r->cut_s += ((f32)ts->flt[0] * 0.01f - r->cut_s) * 0.12f;
    r->res_s += ((f32)ts->flt[1] * 0.01f - r->res_s) * 0.12f;
    r->fenv_s += (((f32)ts->flt[2] - 50.0f) * 0.02f - r->fenv_s) * 0.12f;
    r->drv_s += ((f32)ts->amp[3] * 0.01f - r->drv_s) * 0.12f;

    r->vol_mod = 1.0f;
    r->pan_mod = 0.0f;
    r->bend = ((f32)st.glo[2] - 50.0f) * 0.01f + (t == (int)st.active_trk ? eng_bend : 0.0f);
    for (k = 0; k < 4; k++)
        r->b.k[k] = r->src_s[k];

    dest = trk_lk[t][SQLP_LFO_DEST] < LFOD_COUNT ? trk_lk[t][SQLP_LFO_DEST] : ts->lfo[3];
    if (dest == LFOD_PITCH)
        r->bend += r->lfo_val * 12.0f;
    else if (dest >= LFOD_K1 && dest <= LFOD_K4)
        r->b.k[dest - LFOD_K1] = sat(r->b.k[dest - LFOD_K1] + r->lfo_val * 0.5f);
    else if (dest == LFOD_AMP)
        r->vol_mod = clampf(1.0f - absf(depth) * (0.5f + 0.5f * (depth >= 0.0f ? lfo : -lfo)), 0.0f, 1.0f);
    else if (dest == LFOD_PAN)
        r->pan_mod = r->lfo_val;

    r->b.algo = st_->algo;
    r->b.sr = SR;
    r->b.isr = ISR;
    r->b.lfo = r->lfo_val;
    r->b.bend = r->bend;
    r->b.time = blk_time;
    r->b.bpm = bpm;
    r->b.step = r->adv == blkno ? 0.0f : dt;
    r->b.post_g = 1.0f;
    r->adv = blkno;
}

/* ---- Unified 16-Voice Allocator (Section 4.1) ----------------------------------------- */
static int is_hat_track(const SeqTrack *tr)
{
    if (tr->inst == MACH_HATS)
        return 1;
    if (tr->inst == MACH_DT_SMP) {
        uint8_t cat = dtsmp_sample_cat(tr->algo);
        return cat == SMP_CAT_CH || cat == SMP_CAT_OH;
    }
    return 0;
}

static int8_t fire_slide = -1;                   /* a step being played: its SLIDE; -1: a hand's note */

static uint8_t fire_acc;                         /* and its ACCENT */

/* A JUNO voice's panel for this block: its track's pages as they move, or the patch's own settings when a step or an
 * audition borrows the sound; then the step's locks and the track's LFO. fresh: from here, no slew. */
#define JV_BORROW 4u
static f32 jk_s[JUNO_VSLOTS][7];
static APART H1_RAM_DSP void juno_set(int i, const SeqTrack *tr, int lead, int fresh)
{
    static const uint8_t LK[7] = {0, 1, 2, SQLP_CUTOFF, SQLP_RESO, SQLP_FENV, 0}, AT[7] = {0, 1, 2, 4, 5, 6, 0};
    const int js_i = H1_FAR(juno_vslot)(i);
    const Voice *v = &voices[i];
    const uint8_t *lk = voice_lk[i];
    const int vt = v->trk & 7;
    const TrackRun *r = &trun[vt];
    const int borrow = (v->flags2 & JV_BORROW) != 0;
    const int dest = trk_lk[vt][SQLP_LFO_DEST] < LFOD_COUNT ? trk_lk[vt][SQLP_LFO_DEST] : tr->strip.lfo[3];
    TrackStrip d;
    JunoKnobs x;
    int k;
    if (borrow) {
        H1_FAR(juno_strip)(&d, v->sample);
        juno_knobs(&x, &d);
    } else {
        if (tr->inst != MACH_JUNO) return;       /* another machine on its track: held note rings on cleanly */
        if (tr->algo != v->sample) return;
        juno_knobs(&x, &tr->strip);
        for (k = 0; k < 3; k++) x.v[k] = r->src_s[k] * 100.0f;
        x.v[4] = r->cut_s * 100.0f;
        x.v[5] = r->res_s * 100.0f;
        x.v[6] = r->fenv_s * 50.0f + 50.0f;
    }
    if (lk[3] <= 100u) x.v[3] = (f32)lk[3];
    else if (lk[SQLP_CHORUS] <= 1u) x.v[3] = lk[SQLP_CHORUS] ? (x.v[3] > 0.0f ? x.v[3] : 50.0f) : 0.0f;
    for (k = 0; k < 6; k++) {
        f32 to = x.v[AT[k]], *z = &jk_s[js_i][k];
        int l = lk[LK[k]];
        if (l <= 100) *z = fresh ? (f32)l : *z + ((f32)l - *z) * 0.28f;
        else *z = to;
        x.v[AT[k]] = *z;
    }
    if (lk[SQLP_FTYPE] <= 3u) x.v[7] = (f32)lk[SQLP_FTYPE];
    if (dest == LFOD_CUTOFF) x.v[4] = clampf(x.v[4] + r->lfo_val * 50.0f, 0.0f, 100.0f);
    else if (dest >= LFOD_K1 && dest <= LFOD_K4)
        x.v[dest - LFOD_K1] = clampf(x.v[dest - LFOD_K1] + r->lfo_val * 50.0f, 0.0f, 100.0f);
    if (lk[SQLP_ATTACK] <= 100u) x.v[8] = (f32)lk[SQLP_ATTACK];
    if (lk[SQLP_DECAY] <= 100u) x.v[9] = (f32)lk[SQLP_DECAY];
    if (lk[SQLP_DTYPE] <= 100u) x.v[10] = (f32)lk[SQLP_DTYPE];
    if (lk[SQLP_DRIVE] <= 100u) x.v[11] = (f32)lk[SQLP_DRIVE];
    if (fast_rel) x.v[11] = minf(x.v[11], 40.0f);                         /* (the CPU guard) */
    juno_panel(i, vt, v->sample, &x, lead);
}
/* a JUNO voice's slot goes to something else: what it sounds now fades in its track's bus */
static void juno_leave(const Voice *v)
{
    if (v->stage && PART_INST(v->part) == MACH_JUNO) {
        if (v->age > 0.0f) juno_cut(v->trk & 7, vout[v->idx][CTRL - 1] * v->env);
        juno_free(v->idx);
    }
    jnew_ttl[v->idx] = 0u;
}
f32 eng_voice_level(int i)
{
    const Voice *v = &voices[i];
    const int in = PART_INST(v->part);
    f32 el = in == MACH_JUNO ? v->env * juno_level(i)
           : in == MACH_SYNTH ? v->env * H1_FAR(syn_level)(i)
           : in == MACH_STAB ? v->env * H1_FAR(stab_level)(v)
           : in == MACH_FM ? v->env * H1_FAR(fm_level)(v)
           : v->env;
    /* Drums, basses, samplers & AD tails stay in stage==2 with v->env==1.0 after decaying below -26 dB:
     * incorporate actual rendered audible peak past 25 ms attack so quiet tails always recycle first. */
    if (in != MACH_JUNO && in != MACH_SYNTH && v->age > 0.025f) {
        f32 al = v->env * minf(v_aud[i] * 8.0f, 1.0f);
        if (al < el) el = al;
    }
    return el;
}

H1_INL uint32_t drum_type(const SeqTrack *tr, int inst, int algo)
{
    return tr->inst == inst && tr->algo == algo ? tr->strip.amp[DR_AMP_TYPE] : dr_algo(inst, algo)->type;
}
H1_INL int is_mach_oh(int inst, int algo)
{
    return inst == MACH_HATS && (algo == 1 || algo == 3 || algo == 5 || algo == 9);
}
H1_INL int is_mach_ch(int inst, int algo)
{
    return inst == MACH_HATS && !is_mach_oh(inst, algo);
}

/* A bass's own panel: SRC K1..K4 as the voice has them, and the AMP page's four (ACCENT, ACCENT DECAY, SLIDE and DRIVE on
 * the 303, SUS, REL, SLIDE and DRIVE on the others): the sound's own ones when a step borrows it on another sound's track */
static __attribute__((noinline)) SMALL void bass_amp(int algo, uint8_t amp[4])
{
    TrackStrip d;
    strip_algo(&d, MACH_BASS, algo, -1);
    for (algo = 0; algo < 4; algo++) amp[algo] = d.amp[algo];
}
H1_INL int bass_of(const SeqTrack *tr, int algo)  /* the track's knobs are this bass's (the first six 303s share theirs) */
{
    return tr->inst == MACH_BASS && BASS_SHARE(algo, tr->algo);
}
static __attribute__((noinline)) SMALL void bass_set(int bt, int t, const SeqTrack *tr, const f32 k[4], const uint8_t *lk, int algo)
{
    const int same = bass_of(tr, algo);
    const uint8_t *p = same ? tr->strip.amp : mach_meta[MACH_BASS].def_amp;
    uint8_t own[4];
    f32 a[4];
    int i;
    if (!same && algo >= BASS_N303) { bass_amp(algo, own); p = own; }
    for (i = 0; i < 4; i++) a[i] = (f32)p[i] * 0.01f;
    if (lk[SQLP_ATTACK] <= 100u) a[0] = (f32)lk[SQLP_ATTACK] * 0.01f;
    if (lk[SQLP_DECAY] <= 100u)  a[1] = (f32)lk[SQLP_DECAY] * 0.01f;
    if (lk[SQLP_DTYPE] <= 100u)  a[2] = (f32)lk[SQLP_DTYPE] * 0.01f;
    if (lk[SQLP_DRIVE] <= 100u)  a[3] = (f32)lk[SQLP_DRIVE] * 0.01f;
    bass_panel(bt, k, a, algo, trun[t].bend);
}

static __attribute__((noinline)) SMALL void voice_on_part(int note, int part, int seq, int vel, int trk_id, int sample_ov)
{
    const SeqPat *pat = trk_pat();
    int t = (trk_id >= 0 && trk_id < NTRK) ? trk_id : (int)(st.active_trk & 7u);
    const SeqTrack *tr = &pat->trk[t];
    int inst = PART_INST(part);
    int sample = sample_ov >= 0 ? sample_ov : (int)tr->algo;
    int vmode = (seq == V_SEQ) ? (int)tr->vmode : (int)tr->vmode;
    int smp_drum = (inst == MACH_DT_SMP) ? dtsmp_sample_is_drum(sample) : 1;
    int drum_bus = (inst != tr->inst ? (int)mach_meta[inst].def_drum_bus : (int)tr->drum_bus) && smp_drum;
    const int hand = seq != V_SEQ || ui_seq_note_held(part, t, note);
    uint8_t vt = (seq == V_SEQ) ? (uint8_t)(VT_SEQ | t) : (uint8_t)t;
    /* a drum (not KICK) or live-jam BASS (when LIVE REC is OFF) uses DR_HAND beside the running pattern;
     * during LIVE REC, BASS uses clean 1-voice mono takeover so recording/replacing stays tight */
    const int beside = ((DR_IS(inst) && inst != MACH_KICK) || (inst == MACH_BASS && ui_seq_rec() < 2)) &&
                       hand && fire_slide < 0 && seq_playing();
    Voice *v = 0;
    f32 was, was_side;
    int i, j, active_n = 0, own, ring = 0, cont = 0, slide = 0, juno = inst == MACH_JUNO, jring;

    if (note < 0 || note > 127 || inst < 0 || inst >= NINST)
        return;
    if (sample < 0 || sample >= NALGOS(inst)) sample = 0;    /* the track got another machine while the note was in the queue */
    if (seq != V_SEQ && sq_paused)
        sq_paused = 0;
    if (t == 0)
        sc_hit |= drum_bus || DR_IS(inst) ? 3u : 1u;     /* PUMP hears the note itself, so a silent T1 still pumps */
    /* Silent track guard. RUMBLE is made from T1's sound, so T1 keeps running for it at LEVEL 0. */
    if (tr->level == 0u && !(t == 0 && sc_rumble_amt > 0.0f))
        return;

    /* Per-machine bus & voice-mode resolution (must precede !hand guard so 1-voice SYNTH never spawns duplicate Flash voices) */
    own = TRK_OWN(inst);
    if (DR_IS(inst)) { drum_bus = 1; vmode = VMODE_MONO; }
    else if (inst == MACH_SYNTH) { drum_bus = 0; vmode = H1_FAR(syn_is_poly)(sample) ? VMODE_POLY : VMODE_CHORD1; }
    else if (inst == MACH_STAB) { drum_bus = 0; vmode = VMODE_CHORD1; }
    else if (inst == MACH_FM) {
        drum_bus = 0;
        vmode = H1_FAR(fm_is_chord)(sample) ? VMODE_CHORD1
              : H1_FAR(fm_is_poly)(sample)  ? VMODE_POLY
              : VMODE_MONO;
    }

    /* Global PLAY VOICE override for melodic poly machines */
    if (!drum_bus && opt[OPT_VOICE] == VOICE_MONO)
        vmode = VMODE_MONO;
    else if (!drum_bus && opt[OPT_VOICE] == VOICE_LEGATO)
        vmode = VMODE_MONO_LEGATO;

    /* A note that a hand holds stays the hand's: the pattern doesn't take the same note over, nor cut it in MONO, nor
     * with a drum or another sound its step borrows on that track. A 303 has its track's one voice to itself. */
    if (!hand) {
        for (i = 0; i < NVOICE; i++)
            if (tune_held(i) && (voices[i].trk & 7u) == (uint8_t)t &&
                ((PART_INST(voices[i].part) == inst && (vmode != VMODE_POLY || voices[i].note == (uint8_t)note)) ||
                 (TRK_OWN(inst) && TRK_OWN(PART_INST(voices[i].part)))))
                return;
    }

    /* T3 -> T4 Choke Group: strictly between hats so T3 hat never chokes PERC on T4 */
    if ((pat->choke_flags & 1u) && !beside && t == 2 && is_hat_track(tr) && is_hat_track(&pat->trk[3])) {
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage && (voices[i].trk & 7u) == 3u && !hand_drum(&voices[i])) {
                voices[i].gate = 0;
                voices[i].stage = 4;
                sq_drum_cut[i] = 1u;
            }
    }

    /* Reset track LFO if TRIG or ONE-SHOT mode (honors SQLP_LFO_MODE step lock) */
    {
        uint8_t lm = trk_lk[t][SQLP_LFO_MODE] < LFO_NMODES ? trk_lk[t][SQLP_LFO_MODE] : tr->strip.lfo_mode;
        if (lm == LFO_TRIG || lm == LFO_ONE) {
            trun[t].lf.ph = 0.0f;
            trun[t].lf.done = 0u;
        }
    }

    /* 1. MONO_LEGATO held glide: slides reliably whenever first note is held (even if AD decay dipped!) */
    if (vmode == VMODE_MONO_LEGATO && !own) {
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage > 0 && voices[i].gate && (voices[i].trk & 7u) == (uint8_t)t && (hand || !tune_held(i))) {
                Voice *pv = &voices[i];
                pv->target = (f32)note;
                pv->note = (uint8_t)note;
                pv->gate = 1;
                pv->glide = 1;
                if (pv->stage == 4) pv->stage = 2;
                if (pv->env < 0.40f) pv->env = 0.40f; /* keep sustained 303 slide clearly audible */
                vel_set(pv, vel, drum_bus);
                if (vel >= 115 && insts[PART_INST(pv->part)]->accent)
                    insts[PART_INST(pv->part)]->accent(pv);
                if (seq == V_SEQ) {
                    for (j = 0; j < SQLP_COUNT; j++)
                        if (trk_lk[t][j] != 0xFFu) voice_lk[pv->idx][j] = trk_lk[t][j];
                }
                if (PART_INST(pv->part) == MACH_JUNO) {
                    pv->vamp = pv->vk = 1.0f;
                    pv->pitch = (f32)note;
                    pv->glide = 0;
                    juno_slide(i, t, note, vel, 0);
                }
                trun[t].last_pitch = (f32)note;
                pv->serial++;
                if (t == (int)st.active_trk) {
                    last_pitch = (f32)note;
                    note_count++;
                    if (!seq) { hand_pitch = (f32)note; hand_count++; }
                }
                return;
            }
    }

    {
        int trk_n = 0;
        for (i = 0; i < NVOICE; i++) {
            if (voices[i].stage) {
                active_n++;
                if ((voices[i].trk & 7u) == (uint8_t)t) trk_n++;
            }
        }

        /* Priority 1: MONO / CHORD1 track voice management; POLY 8-voice per-track cap keeps 8 slots free for drums+bass! */
        if (own) {
            /* A drum or a 303 lives in its track, so its voice is used again and the hit lands on what still sounds */
            for (i = 0; i < NVOICE; i++)
                if (voices[i].stage && hand_drum(&voices[i])) {          /* the hand's place: its next hit, on any track */
                    if (beside) v = &voices[i];
                } else if (beside && voices[i].stage && TRK_OWN(PART_INST(voices[i].part))) {
                    continue;                                            /* the pattern's rings on */
                } else if (voices[i].stage && (voices[i].trk & 7u) == (uint8_t)t && (hand || !tune_held(i))) {
                    if (!v && !beside && TRK_OWN(PART_INST(voices[i].part))) v = &voices[i];
                    else { voices[i].gate = 0; voices[i].stage = 4; sq_drum_cut[i] = 1u; }
                }
            ring = v && (v->trk & 7u) == (uint8_t)t && dr_same(beside ? DR_HAND : t, inst, sample);
            cont = ring && dr_cont(inst, sample) && v->env > 0.98f && (inst == MACH_BASS || tr->strip.amp[0] == 0u);
            /* Non-303 basses use Minimoog glide+retrigger on SLIDE>0; 303 & VOICE=LEGATO use legato slide */
            slide = fire_slide >= 0 ? fire_slide
                  : (v && v->gate && vmode == VMODE_MONO_LEGATO &&
                     (inst != MACH_BASS || BASS_IS_303(sample) || opt[OPT_VOICE] == VOICE_LEGATO));
        } else if (vmode == VMODE_MONO || vmode == VMODE_MONO_LEGATO || vmode == VMODE_CHORD1) {
            if (drum_bus || inst == MACH_STAB || (inst == MACH_FM && vmode == VMODE_CHORD1)) {
                /* Clean ~3.6 ms fast-fade choke onto fresh slot: zero Mid/Side retrigger pop on rapid hits! */
                Voice *fading = 0, *sounding = 0;
                for (i = 0; i < NVOICE; i++)
                    if (voices[i].stage && (voices[i].trk & 7u) == (uint8_t)t && (hand || !tune_held(i))) {
                        if (voices[i].stage == 4 && sq_drum_cut[i]) {
                            if (!fading) fading = &voices[i];
                            else { voices[i].env = 0.0f; voices[i].stage = 0; }
                        } else {
                            if (!sounding) sounding = &voices[i];
                            voices[i].gate = 0;
                            voices[i].stage = 4;
                            sq_drum_cut[i] = 1u;
                        }
                    }
                if (fading) v = fading;
                else if (sounding && (active_n >= vcap - 1 || (vmode == VMODE_CHORD1 && load_s >= 78.0f))) v = sounding;
            } else {
                for (i = 0; i < NVOICE; i++)
                    if (voices[i].stage && (voices[i].trk & 7u) == (uint8_t)t && (hand || !tune_held(i))) {
                        if (!v) v = &voices[i];
                        else { voices[i].gate = 0; voices[i].stage = 4; sq_drum_cut[i] = 1u; }
                    }
            }
        } else {
            /* POLY same track + same MIDI note reuses its slot cleanly */
            for (i = 0; i < NVOICE && !v; i++)
                if (voices[i].stage && (voices[i].trk & 7u) == (uint8_t)t && voices[i].note == note)
                    v = &voices[i];
            if (juno) {                          /* 4 notes (fewer when time is short): the quietest released one goes, else the
                                                  * pattern's oldest, else a hand's; but a held one never for the pattern's */
                int jt_n = 0, ja_n = 0, all, full = -juno_room(), best_h = 2, kept = 0;
                for (i = 0; i < NVOICE; i++)
                    if (voices[i].stage && PART_INST(voices[i].part) == MACH_JUNO) {
                        ja_n++;
                        full += !sq_drum_cut[i];
                        jt_n += (voices[i].trk & 7u) == (uint8_t)t;
                    }
                all = jt_n < JUNO_TRK_VOICES;
                if (full >= 0 && v && sq_drum_cut[v->idx]) v = 0;        /* (what the CPU guard took stays away) */
                if (!v && (!all || ja_n >= JUNO_ALL_VOICES || full >= 0)) {
                    f32 best_e = 999.0f;
                    uint32_t best_st = 0xFFFFFFFFu;
                    for (i = 0; i < NVOICE && full < 0; i++)
                        if (voices[i].stage == 4 && sq_drum_cut[i] && PART_INST(voices[i].part) == MACH_JUNO &&
                            (all || (voices[i].trk & 7u) == (uint8_t)t) && eng_voice_level(i) < best_e) {
                            best_e = eng_voice_level(i);
                            v = &voices[i];
                        }
                    for (i = 0; i < NVOICE && best_e > 900.0f; i++)
                        if (voices[i].stage == 4 && PART_INST(voices[i].part) == MACH_JUNO && !(full >= 0 && sq_drum_cut[i]) &&
                            (all || (voices[i].trk & 7u) == (uint8_t)t) && eng_voice_level(i) < best_e) {
                            best_e = eng_voice_level(i);
                            v = &voices[i];
                        }
                    for (i = 0; i < NVOICE && best_e > 900.0f; i++)
                        if (voices[i].stage && PART_INST(voices[i].part) == MACH_JUNO && !(full >= 0 && sq_drum_cut[i]) &&
                            (all || (voices[i].trk & 7u) == (uint8_t)t)) {
                            const int h = by_hand(&voices[i]);
                            if (h && !hand) { kept = 1; continue; }
                            if (h < best_h || (h == best_h && voices[i].stamp < best_st)) {
                                best_h = h;
                                best_st = voices[i].stamp;
                                v = &voices[i];
                            }
                        }
                    if (!v && kept) return;      /* (the hands have them all) */
                }
            }
            /* Fast-fade lingering sequencer notes on poly SYNTH when hand keys press in so chords never carry dead seq tails */
            if (hand && inst == MACH_SYNTH) {
                for (i = 0; i < NVOICE; i++)
                    if (voices[i].stage && (voices[i].trk & 7u) == (uint8_t)t && !tune_held(i) && &voices[i] != v) {
                        voices[i].gate = 0;
                        voices[i].stage = 4;
                        sq_drum_cut[i] = 1u;
                    }
            }
            /* Per-track poly cap: 3v for E-Pianos & FM-4BOB, 2v for Organs (syn_poly_cap), 8v for others */
            int tcap = (inst == MACH_SYNTH) ? H1_FAR(syn_poly_cap)(sample) : (inst == MACH_FM) ? 3 : 8;
            if (!v && trk_n >= tcap) {
                f32 best_e = 999.0f;
                for (i = 0; i < NVOICE; i++)
                    if (voices[i].stage == 4 && (voices[i].trk & 7u) == (uint8_t)t && eng_voice_level(i) < best_e) {
                        best_e = eng_voice_level(i);
                        v = &voices[i];
                    }
                if (!v) {
                    uint32_t best_st = 0xFFFFFFFFu;
                    for (i = 0; i < NVOICE; i++)
                        if (voices[i].stage && (voices[i].trk & 7u) == (uint8_t)t && voices[i].stamp < best_st && (hand || !tune_held(i))) {
                            best_st = voices[i].stamp;
                            v = &voices[i];
                        }
                }
                if (!v && !hand) return;         /* hands hold all tcap voices: sequencer step yields cleanly */
            }
        }
    }

    /* Priority 2: Free slot below vcap */
    for (i = 0; i < NVOICE && !v && active_n < vcap; i++)
        if (!voices[i].stage)
            v = &voices[i];

    /* Priority 3: Quietest releasing (stage==4) OR decayed AD tail (lvl < 0.05 past 25 ms attack) */
    if (!v) {
        f32 best_e = 999.0f;
        for (i = 0; i < NVOICE; i++) {
            if (!voices[i].stage) continue;
            f32 lvl = eng_voice_level(i);
            int decayed = (voices[i].stage == 4) ||
                          (!tune_held(i) && voices[i].age > 0.025f && lvl < 0.05f);
            if (decayed && lvl < best_e) {
                best_e = lvl;
                v = &voices[i];
            }
        }
    }

    /* Priority 4: Musical chord thinning before sole-voice tracks:
     *   same-track excess -> tn>2 non-JUNO -> tn>1 non-JUNO -> tn>2 JUNO -> tn>1 JUNO ->
     *   tn==1 non-protected -> hand-held (if hand) -> VF_PROTECT (kick/snare/303) -> hand-held (if seq) */
    if (!v) {
        uint8_t tn[NTRK] = {0};
        uint32_t best_age = 0u;
        f32 best_lvl = 1e9f;
        int best_r = 12;
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage) tn[voices[i].trk & 7u]++;
        for (i = 0; i < NVOICE; i++) {
            if (!voices[i].stage) continue;
            const int vt_i = voices[i].trk & 7u;
            const int same = vt_i == t;
            const int held = tune_held(i);
            const int prot = (voices[i].flags & VF_PROTECT) != 0u;
            const int jv = PART_INST(voices[i].part) == MACH_JUNO;
            const f32 lvl = eng_voice_level(i);
            const uint32_t age = stamp_ctr - voices[i].stamp;
            int rk;
            if (held && !hand) rk = 8;
            else if (same && !held) rk = 0;
            else if (!held && !prot && tn[vt_i] > 2u) rk = jv ? 3 : 1;
            else if (!held && !prot && tn[vt_i] > 1u) rk = jv ? 4 : 2;
            else if (!held && !prot) rk = 5;
            else if (held) rk = 6;
            else rk = 7;
            if (rk < best_r || (rk == best_r && (lvl < best_lvl - 1.0e-4f || (absf(lvl - best_lvl) <= 1.0e-4f && age > best_age)))) {
                best_r = rk;
                best_lvl = lvl;
                best_age = age;
                v = &voices[i];
            }
        }
        if (best_r == 8 && juno) return;
    }

    /* Universal MACH_HATS Closed-Hat -> Open-Hat Choke Group:
     * Any Closed Hat (step, live key/pad, DR_HAND, INIT kit, or BK9 Sound Pool lock) chokes any ringing
     * Open Hat across all voices/tracks with a ~2.2 ms (96-sample) click-free linear micro-fade. */
    if (is_mach_ch(inst, sample)) {
        for (i = 0; i < NVOICE; i++)
            if (&voices[i] != v && voices[i].stage &&
                is_mach_oh(PART_INST(voices[i].part), voices[i].sample)) {
                voices[i].gate = 0;
                voices[i].stage = 4;
                sq_drum_cut[i] = 2u;
            }
    }

    /* a JUNO voice of this track & SAME patch goes on from where it is for same source (jring=1) or exact-same-pitch
     * cross-source takeover (jring=2, continuous VCA/phase, zero dropout); different-pitch cross-source steals start fresh */
    {
        const int was_juno = v->stage && PART_INST(v->part) == MACH_JUNO && !sq_drum_cut[v->idx];
        const uint8_t prev_jttl = was_juno ? jnew_ttl[v->idx] : 0u;
        const int jbase = juno && was_juno && (v->trk & 7u) == (uint8_t)t && v->sample == sample && v->env > 0.999f;
        jring = jbase ? (v->seq == (uint8_t)seq ? 1 : v->note == (uint8_t)note ? 2 : 0) : 0;
        if (!jring) juno_leave(v);
        if (v->stage && PART_INST(v->part) == MACH_SYNTH && !(inst == MACH_SYNTH && (v->trk & 7u) == (uint8_t)t && v->sample == sample))
            H1_FAR(syn_leave)(v->idx);
        if (v->stage && PART_INST(v->part) == MACH_FM)
            H1_FAR(fm_leave)(v->idx);
        was = v->stage ? v->last : 0.0f;
        was_side = (v->stage && eng_vside_slot[v->idx] >= 0 && (v->flags2 & VF2_STEREO))
                   ? eng_vside[eng_vside_slot[v->idx]][CTRL - 1] : vside_tail[v->idx];
        if (inst != MACH_STAB && inst != MACH_FM) vside_free(v->idx);
        {
            uint32_t serial = v->serial;
            uint8_t idx = v->idx, *p = (uint8_t *)v, ft = v->flags;
            f32 keep[8] = {v->flt_s[0], v->flt_s[1], v->flt_s[2], v->flt_s[3], v->flt_g, v->flt_k, v->vlp[0], v->vlp[1]};
            f32 tail0 = v->tail;
            for (j = 0; j < (int)sizeof(Voice); j++)
                p[j] = 0;
            v->serial = serial;
            v->idx = idx;
            v->flags = (uint8_t)(7u << VF_FTYPE_SHIFT);  /* uninitialized filter-type tag */
            if (ring) {                              /* the same sound goes on: so does its filter */
                for (j = 0; j < 4; j++) v->flt_s[j] = keep[j];
                v->flt_g = keep[4]; v->flt_k = keep[5]; v->vlp[0] = keep[6]; v->vlp[1] = keep[7];
                v->flags = (uint8_t)(ft & (VF_FTYPE_MASK | VF_DJ_HP));
                v->flags2 = 1u;
            }
            if (cont) v->tail = tail0;
        }
        jnew_ttl[v->idx] = juno ? (was_juno ? prev_jttl : (uint8_t)JUNO_NEW_BLKS) : 0u;
    }
    v->last = was;
    if (!cont) vside_tail[v->idx] = was_side;
    v->declick = (was != 0.0f || was_side != 0.0f) && !cont;
    v->part = (uint8_t)part;
    v->sample = (uint8_t)sample;
    v_cal[v->idx] = H1_FAR(cal_of)(inst, sample);
    v->seq = (uint8_t)seq;
    v->trk = vt;
    if (beside) v->flags2 |= VH_HAND;
    if (mach_meta[inst].protect) v->flags |= VF_PROTECT;
    if (drum_bus) v->flags |= VF_DRUM_BUS;
    sq_gate[v->idx] = 0u;
    sq_drum_cut[v->idx] = 0u;
    v_aud[v->idx] = 1.0f;
    for (j = 0; j < SQLP_COUNT; j++)
        voice_lk[v->idx][j] = (seq == V_SEQ) ? trk_lk[t][j] : 0xFFu;
    v->glide = 0;
    vel_set(v, vel, drum_bus);
    v->target = (f32)note;
    v->pitch = (st.keys[2] && !drum_bus && trun[t].last_pitch > 0.0f) ? trun[t].last_pitch : (f32)note;
    trun[t].last_pitch = (f32)note;
    v->note = (uint8_t)note;
    v->gate = 1;
    v->stage = 1;
    v->env = 0.0f;
    v->env_prev = 0.0f;
    v->age = 0.0f;
    if (!cont) v_gain_ok[v->idx] = 0u;
    v_lk_ok[v->idx] = 0u;
    v->stamp = ++stamp_ctr;
    /* Balanced Stereo Placement: Bass/Mono/Drums/DubChord sit 100% dead-center (0.0);
     * Poly synths use zero-bias paired L/R chord spread (2/4/6/8-note chords sum to exact 0.0!) */
    if (drum_bus || vmode != VMODE_POLY) {
        v->pan = 0.0f;
    } else {
        /* Center-first symmetric stereo spread: 1/3/4/6/8-note chords sum to exact 0.00 center! */
        static const f32 POLY_SPREAD[8] = {0.0f, -0.10f, 0.10f, 0.0f, -0.16f, 0.16f, -0.08f, 0.08f};
        int act_t = 0;
        /* Count ONLY actively gated voices so mono melodies with long release tails stay 0.00 dB centered! */
        for (j = 0; j < NVOICE; j++)
            if (voices[j].stage && voices[j].gate && (voices[j].trk & 7u) == (uint8_t)t) act_t++;
        if (act_t <= 1) poly_pan_idx[t] = 0u;
        v->pan = POLY_SPREAD[poly_pan_idx[t]++ & 7u];
    }
    v->r1 = rng_f(&eng_rng);
    v->r2 = rng_f(&eng_rng);

    {
        int had_trk_v = 0;
        for (j = 0; j < NVOICE; j++)
            if (j != v->idx && voices[j].stage && (voices[j].trk & 7u) == (uint8_t)t) { had_trk_v = 1; break; }
        if (!had_trk_v) {
            const TrackStrip *ts0 = &trk_pat()->trk[t].strip;
            for (j = 0; j < 4; j++) trun[t].src_s[j] = (f32)ts0->src[j] * 0.01f;
            trun[t].cut_s  = (f32)ts0->flt[0] * 0.01f;
            trun[t].res_s  = (f32)ts0->flt[1] * 0.01f;
            trun[t].fenv_s = ((f32)ts0->flt[2] - 50.0f) * 0.02f;
            trun[t].drv_s  = (f32)ts0->amp[3] * 0.01f;
        }
    }
    H1_FAR(track_touch)(t, &trk_pat()->trk[t], (f32)iclamp(st.glo[0], 40, 240));
    {
        Blk nb = trun[t].b;
        nb.algo = sample;
        for (j = 0; j < 4; j++)
            nb.k[j] = (f32)(voice_lk[v->idx][j] != 0xFFu ? voice_lk[v->idx][j] : tr->strip.src[j]) * 0.01f;
        if (own)                                 /* the LFO on a knob, as it stands at this hit */
            for (j = 0; j < 4; j++) nb.k[j] = sat(nb.k[j] + (trun[t].b.k[j] - trun[t].src_s[j]));
        if (inst == MACH_BASS) {
            const int bt = beside ? DR_HAND : t;
            v->vamp = v->vk = 1.0f;              /* a 303 has no velocity, only its accent; the others have it inside */
            bass_open(bt, ring, sample);
            H1_FAR(bass_set)(bt, t, tr, nb.k, voice_lk[v->idx], sample);
            bass_hit(bt, note, vel, slide, sample);
        }
        if (juno) {
            v->vamp = v->vk = 1.0f;              /* (fm-106 has its own velocity and accent) */
            if (tr->inst != MACH_JUNO || tr->algo != sample) v->flags2 = JV_BORROW;
            H1_FAR(juno_set)(v->idx, tr, 1, 1);
            H1_FAR(juno_pitch)(v->idx, note, v->pitch - (f32)note + nb.bend);
            juno_on(v->idx, t, note, vel, fire_acc, jring);
        }
        if (inst == MACH_SYNTH) {
            f32 amp4[4];
            const uint8_t *lk = voice_lk[v->idx];
            int m, syn_others = 0;
            v->vamp = v->vk = 1.0f;
            for (m = 0; m < NVOICE; m++)
                if (m != v->idx && voices[m].stage && voices[m].gate && (voices[m].trk & 7u) == (uint8_t)t && PART_INST(voices[m].part) == MACH_SYNTH)
                    syn_others = 1;
            if (tr->inst == MACH_SYNTH && tr->algo == sample) {
                for (m = 0; m < 4; m++) amp4[m] = (f32)tr->strip.amp[m] * 0.01f;
            } else {
                TrackStrip d;
                H1_FAR(syn_strip)(&d, sample);
                for (m = 0; m < 4; m++) amp4[m] = (f32)d.amp[m] * 0.01f;
            }
            if (lk[SQLP_ATTACK] <= 100u) amp4[0] = (f32)lk[SQLP_ATTACK] * 0.01f;
            if (lk[SQLP_DECAY] <= 100u)  amp4[1] = (f32)lk[SQLP_DECAY] * 0.01f;
            if (lk[SQLP_DTYPE] <= 100u)  amp4[2] = (f32)lk[SQLP_DTYPE] * 0.01f;
            if (lk[SQLP_DRIVE] <= 100u)  amp4[3] = (f32)lk[SQLP_DRIVE] * 0.01f;
            H1_FAR(syn_panel)(t, nb.k, amp4, sample, nb.bend);
            H1_FAR(syn_on)(v->idx, t, sample, note, vel, syn_others);
        }
        if (inst == MACH_STAB) {
            v->vamp = v->vk = 1.0f;              /* dynamic velocity + accent handled inside stab_render() */
            if (sample == STAB_DUB1_WHEEL) vside_alloc(v->idx);      /* (the only one with a side) */
            else vside_free(v->idx);
        } else if (inst == MACH_FM) {
            v->vamp = v->vk = 1.0f;              /* dynamic velocity + mod scaling handled inside fm_render() */
            if (H1_FAR(fm_is_chord)(sample) || (sample >= 4 && sample <= 6))
                vside_alloc(v->idx);
            else
                vside_free(v->idx);
        }
        insts[inst]->note(v, &nb);
    }
    v->serial++;
    if (t == (int)st.active_trk) {
        last_pitch = (f32)note;
        note_count++;
        if (!seq) {
            hand_pitch = (f32)note;
            hand_count++;
        }
    }
}

static APART void voice_off_part(int note, int part, int trk_id)
{
    int i;
    (void)part;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate && voices[i].note == note &&
            (trk_id < 0 || (voices[i].trk & 7u) == (uint8_t)trk_id)) {
            /* P0-1: non-looping drum-bus one-shots finish their natural decay instead of chopping on lift */
            if ((voices[i].flags & VF_DRUM_BUS) && !(voices[i].flags & (VF_LOOP | VF_IS_SCW)))
                continue;
            voices[i].gate = 0;
            voices[i].stage = 4;
        }
}

SMALL int eng_one_voice(int trk)
{
    const SeqTrack *tr = &trk_pat()->trk[trk & 7];
    const int inst = tr->inst;
    if (DR_IS(inst) || (tr->drum_bus && (inst != MACH_DT_SMP || dtsmp_sample_is_drum((int)tr->algo)))) return 0;
    return inst == MACH_BASS || (inst == MACH_SYNTH && !syn_is_poly((int)tr->algo)) ||
           (inst == MACH_FM && !fm_is_poly((int)tr->algo) && !fm_is_chord((int)tr->algo)) ||
           opt[OPT_VOICE] == VOICE_MONO || opt[OPT_VOICE] == VOICE_LEGATO || tr->vmode != VMODE_POLY;
}

static void voice_on(int note, int vel)
{
    int t = (int)(st.active_trk & 7u);
    const SeqTrack *tr = &trk_pat()->trk[t];
    voice_on_part(note, PART(tr->inst, tr->algo), 0, vel, t, (int)tr->algo);
}

static void voice_off(int note)
{
    int i;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate && !voices[i].seq && voices[i].note == note) {
            if ((voices[i].flags & VF_DRUM_BUS) && !(voices[i].flags & (VF_LOOP | VF_IS_SCW)))
                continue;
            voices[i].gate = 0;
            voices[i].stage = 4;
        }
}

/* ---- arpeggiator ---------------------------------------------------------------------- */
static uint8_t held[16], held_vel[16];
static uint32_t direct[4];
static int nheld, arp_i, arp_stepn, arp_ncur, arp_was;
static f32 arp_acc = 1e9f, arp_off;
static uint8_t arp_cur[16];
static const f32 RATE_TICKS[6] = {96.0f, 48.0f, 32.0f, 24.0f, 16.0f, 12.0f};

/* The keys down, oldest first (HOME's; SEQ's are ui_seq.c's sq_held): on a track with one voice, letting go of the key
 * that sounds goes back to the one before it */
static struct { uint8_t note, vel, trk; } keyd[8];
static int ndown;
static uint32_t latched[4], sus_keep[4];

static void down_del(int note)
{
    int i, j;
    for (i = j = 0; i < ndown; i++)
        if (keyd[i].note != (uint8_t)note) keyd[j++] = keyd[i];
    ndown = j;
}
static void down_add(int note, int vel)
{
    down_del(note);
    if (ndown == 8) down_del(keyd[0].note);
    keyd[ndown].note = (uint8_t)note;
    keyd[ndown].vel = (uint8_t)vel;
    keyd[ndown++].trk = st.active_trk & 7u;
}
static SMALL void down_back(int note)            /* note is let go */
{
    const int t = (int)(st.active_trk & 7u);
    int i;
    down_del(note);
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate && !voices[i].seq && voices[i].note == note && (voices[i].trk & 7u) == (uint8_t)t) break;
    if (i == NVOICE || !eng_one_voice(t)) return;
    for (i = ndown - 1; i >= 0; i--) {
        const uint32_t n = keyd[i].note;         /* (not one that only HOLD or the pedal keeps: those go together) */
        if (keyd[i].trk == (uint8_t)t && !((latched[n >> 5] | sus_keep[n >> 5]) >> (n & 31u) & 1u)) {
            voice_on((int)n, keyd[i].vel);
            return;
        }
    }
}

static SMALL void arp_release(void)
{
    int i;
    for (i = 0; i < arp_ncur; i++) {
        voice_off(arp_cur[i]);
        live_midi_off(-1, arp_cur[i]);
    }
    arp_ncur = 0;
}

static APART void arp_play(int note, int vel)
{
    int t = (int)(st.active_trk & 7u);
    uint8_t cfg = seq_chain_live()->midi_cfg[t];
    int do_int = MIDI_CFG_MODE(cfg) != MIDI_TRK_EXT;
    if (do_int) {
        voice_on(note, vel);
    } else if (t == 0) {
        const SeqTrack *tr = &trk_pat()->trk[0];
        sc_hit |= (tr->drum_bus || DR_IS(tr->inst)) ? 3u : 1u;
    }
    live_midi_on((uint8_t)t, (uint8_t)note, (uint8_t)vel);
    arp_cur[arp_ncur++] = (uint8_t)note;
}

static SMALL void arp_fire(const InstParams *ip, f32 len)
{
    uint8_t s[16], sv[16];
    int n = nheld, i, j, range = iclamp(ip->arp[2], 1, 4), total, idx = 0, mode = ip->arp[0];
    f32 gate = (f32)ip->arp[3] * 0.01f;
    arp_release();
    if (!n) return;
    for (i = 0; i < n; i++) { s[i] = held[i]; sv[i] = held_vel[i]; }
    if (mode != 5)
        for (i = 1; i < n; i++) {
            uint8_t x = s[i], xv = sv[i];
            for (j = i; j > 0 && s[j - 1] > x; j--) { s[j] = s[j - 1]; sv[j] = sv[j - 1]; }
            s[j] = x; sv[j] = xv;
        }
    total = n * range;
    if (mode == 6) {
        int oct = arp_i % range;
        for (i = 0; i < n; i++) {
            int note = s[i] + 12 * oct;
            if (note <= 127) arp_play(note, sv[i]);
        }
        arp_i++;
    } else {
        int note;
        switch (mode) {
        case 2: idx = total - 1 - (arp_i % total); break;
        case 3: { int per = total > 1 ? 2 * total - 2 : 1, p = arp_i % per; idx = p < total ? p : per - p; break; }
        case 4: idx = (int)(rng_next(&eng_rng) % (uint32_t)total); break;
        default: idx = arp_i % total; break;
        }
        arp_i++;
        note = s[idx % n] + 12 * (idx / n);
        if (note <= 127) arp_play(note, sv[idx % n]);
    }
    arp_off = gate >= 0.995f ? 1e9f : len * maxf(0.06f, gate);
}

static void unlatch(void);
static void arp_tick(const InstParams *ip, f32 dticks)
{
    f32 step, sw, len;
    if (ip->arp[0] == 0) {
        if (arp_was) {
            arp_release();
            arp_was = 0;
            nheld = 0;
            if (st.keys[3] == 2) unlatch();
        }
        return;
    }
    arp_was = 1;
    if (arp_ncur) {
        arp_off -= dticks;
        if (arp_off <= 0.0f) arp_release();
    }
    if (!nheld) { arp_acc = 1e9f; arp_i = 0; return; }
    step = RATE_TICKS[ip->arp[1] < 6 ? ip->arp[1] : 3];
    sw = (f32)st.glo[1] * 0.01f * 0.34f;
    len = ((arp_stepn - 1) & 1) ? step * (1.0f - sw) : step * (1.0f + sw);
    arp_acc += dticks;
    if (arp_acc >= len) {
        if (arp_acc > 1e8f) { arp_acc = 0.0f; arp_stepn = 0; }
        else arp_acc -= len;
        arp_fire(ip, (arp_stepn & 1) ? step * (1.0f - sw) : step * (1.0f + sw));
        arp_stepn++;
    }
}

static __attribute__((noinline)) SMALL void route(int note, int on, int vel, int from_midi)
{
    int i;
    uint32_t bit = 1u << (note & 31);
    if (!on) {
        /* P2-3: always scrub released note from arp held[] even if track switched away from arp */
        for (i = 0; i < nheld; i++)
            if (held[i] == note) {
                for (; i + 1 < nheld; i++) { held[i] = held[i + 1]; held_vel[i] = held_vel[i + 1]; }
                nheld--;
                break;
            }
    }
    if (!on && ((direct[note >> 5 & 3] & bit) || st.ip[cur_i].arp[0] == 0)) {
        direct[note >> 5 & 3] &= ~bit;
        down_back(note);
        voice_off(note);
        if (!from_midi) live_midi_off(-1, (uint8_t)note);
        if (st.ip[cur_i].arp[0] == 0) return;
    }
    if (on) {
        int t_cl = (int)(st.active_trk & 7u), k_cl;
        for (k_cl = 0; k_cl < SQLP_COUNT; k_cl++) trk_lk[t_cl][k_cl] = 0xFFu;
    }
    if (st.ip[cur_i].arp[0] == 0) {
        int t = (int)(st.active_trk & 7u);
        uint8_t cfg = seq_chain_live()->midi_cfg[t];
        int do_int = MIDI_CFG_MODE(cfg) != MIDI_TRK_EXT;
        if (do_int) {
            voice_on(note, vel);
            down_add(note, vel);
        } else if (t == 0) {
            const SeqTrack *tr = &trk_pat()->trk[0];
            sc_hit |= (tr->drum_bus || DR_IS(tr->inst)) ? 3u : 1u;
        }
        direct[note >> 5 & 3] |= bit;
        if (!from_midi) live_midi_on((uint8_t)t, (uint8_t)note, (uint8_t)vel);
        return;
    }
    if (on) {
        for (i = 0; i < nheld; i++)
            if (held[i] == note) { held_vel[i] = (uint8_t)vel; return; }
        if (nheld < 16) { held_vel[nheld] = (uint8_t)vel; held[nheld++] = (uint8_t)note; }
    } else {
        for (i = 0; i < nheld; i++)
            if (held[i] == note) {
                for (; i + 1 < nheld; i++) { held[i] = held[i + 1]; held_vel[i] = held_vel[i + 1]; }
                nheld--;
                break;
            }
    }
}

/* ---- metronome & 26 Hz subsonic DC/rumble blocker ------------------------------------- */
static f32 click_env, click_ph, click_ph2, click_f, click_pe, click_lp, click_amp;
static f32 sub_l, sub_r;
#define SUB_K (H1_TAU * 26.0f * ISR)

/* ---- Audio-Clock Sample-Accurate Live Beat-Roll (BK10, zero 60 Hz UI jitter!) --------- */
static const uint8_t ENG_ROLL_TICKS[7] = {48, 32, 24, 16, 12, 8, 6}; /* 1/8..1/64 */
static volatile int8_t  roll_eng_trk = -1;
static volatile uint8_t roll_eng_rate = 2u;      /* default 1/16 */
static volatile uint8_t roll_eng_curve = 2u;     /* default DN */
static volatile uint8_t roll_eng_arm;            /* 1 = fire immediately on next audio block */
static uint8_t  roll_eng_idx;
static uint8_t  roll_eng_prev_rate = 2u;
static uint32_t roll_eng_next_tick;
static uint32_t roll_eng_last_mt;
static f32      roll_eng_frames;
static uint8_t  roll_eng_was_play;

SMALL void eng_live_roll_set(int trk, uint8_t rate, uint8_t curve)
{
    uint8_t r = rate < 7u ? rate : 2u;
    uint8_t c = curve & 3u;
    roll_eng_rate = r;
    roll_eng_curve = c;
    if (trk < 0 || trk >= NTRK) {
        roll_eng_trk = -1;
        roll_eng_arm = 0u;
    } else {
        if ((int)roll_eng_trk != trk) {
            int was_active = (roll_eng_trk >= 0);
            roll_eng_trk = (int8_t)trk;
            /* Seamless live track swap keeps beat-grid lock with ZERO gap when playing; fires cleanly when stopped */
            if (!was_active || !seq_playing()) roll_eng_arm = 1u;
        }
    }
}

static SMALL void live_roll_audio_tick(f32 bpm)
{
    int t = (int)roll_eng_trk;
    uint8_t rate, curve;
    uint32_t ticks;
    int play_now, fire = 0, rate_chg;
    if (t < 0 || t >= NTRK) {
        roll_eng_was_play = 0u;
        return;
    }
    rate = roll_eng_rate < 7u ? roll_eng_rate : 2u;
    curve = roll_eng_curve & 3u;
    ticks = ENG_ROLL_TICKS[rate];
    play_now = seq_playing();
    rate_chg = (rate != roll_eng_prev_rate);
    roll_eng_prev_rate = rate;

    if (roll_eng_arm) {
        roll_eng_arm = 0u;
        roll_eng_idx = 0u;
        roll_eng_was_play = (uint8_t)play_now;
        if (play_now) {
            uint32_t mt = seq_master_tick();
            uint32_t pt = seq_pat_pos_ticks();
            uint32_t rem = ticks - (pt % ticks);
            uint32_t next_g = mt + rem;
            roll_eng_last_mt = mt;
            /* Lock strictly to pattern beat grid: fire immediately only when >= 1/2 step from next edge (no double-flam!) */
            if (rem * 2u < ticks) {
                roll_eng_next_tick = next_g;
                fire = 0;
            } else {
                fire = 1;
                roll_eng_next_tick = next_g;
            }
        } else {
            fire = 1;
            roll_eng_frames = SR * (60.0f / bpm) * ((f32)ticks * (1.0f / 96.0f));
        }
    } else if (play_now) {
        uint32_t mt = seq_master_tick();
        if (!roll_eng_was_play || mt < roll_eng_last_mt || rate_chg) {
            uint32_t pt = seq_pat_pos_ticks();
            uint32_t rem = ticks - (pt % ticks);
            roll_eng_was_play = 1u;
            roll_eng_next_tick = mt + rem;
        }
        roll_eng_last_mt = mt;
        if ((int32_t)(mt - roll_eng_next_tick) >= 0) {
            fire = 1;
            do { roll_eng_next_tick += ticks; } while ((int32_t)(mt - roll_eng_next_tick) >= 0);
        }
    } else {
        f32 per_f = SR * (60.0f / bpm) * ((f32)ticks * (1.0f / 96.0f));
        if (per_f < (f32)CTRL * 2.0f) per_f = (f32)CTRL * 2.0f;
        if (roll_eng_was_play) {
            roll_eng_was_play = 0u;
            roll_eng_frames = per_f;
        } else if (rate_chg && roll_eng_frames > per_f) {
            roll_eng_frames = per_f;
        }
        roll_eng_frames -= (f32)CTRL;
        if (roll_eng_frames <= 0.0f) {
            fire = 1;
            roll_eng_frames += per_f;
            if (roll_eng_frames < 0.0f) roll_eng_frames = per_f;
        }
    }

    if (fire) {
        static const uint8_t CRV_UP[4]   = {28, 56, 88, 127};
        static const uint8_t CRV_DN[4]   = {127, 84, 52, 24};
        static const uint8_t CRV_ACNT[4] = {127, 46, 62, 127};
        const SeqPat *pat = trk_pat();
        const SeqTrack *tr = &pat->trk[t];
        uint8_t mcfg = seq_chain_live()->midi_cfg[t];
        uint8_t mch = MIDI_CFG_CH(mcfg);
        int do_int = MIDI_CFG_MODE(mcfg) != MIDI_TRK_EXT;
        int do_ext = MIDI_CFG_MODE(mcfg) != MIDI_TRK_INT && mch >= 1u && mch <= 16u;
        int k, vi, v = 118;
        uint8_t ph = roll_eng_idx & 3u;
        f32 per_f = SR * (60.0f / bpm) * ((f32)ticks * (1.0f / 96.0f));
        uint32_t gf = (uint32_t)(per_f * 0.72f);
        if (gf < CTRL) gf = CTRL;
        if (curve == 1u) v = CRV_UP[ph];
        else if (curve == 2u) v = CRV_DN[ph];
        else if (curve == 3u) v = CRV_ACNT[ph];
        roll_eng_idx++;
        if (do_ext)
            midi_slot_on((uint8_t)t, (uint8_t)(mch - 1u), 60u, (uint8_t)iclamp(v, 1, 127), gf, 0);
        if (do_int) {
            /* Clear existing voice gate so MONO_LEGATO (BASS-303) retriggers every roll hit cleanly! */
            for (vi = 0; vi < NVOICE; vi++)
                if (voices[vi].stage && (voices[vi].trk & 7u) == (uint8_t)t)
                    voices[vi].gate = 0;
            note_trk = (int8_t)t;
            for (k = 0; k < SQLP_COUNT; k++) trk_lk[t][k] = 0xFFu;
            voice_on_part(60, PART(tr->inst, tr->algo), V_SEQ, iclamp(v, 1, 127), t, (int)tr->algo);
            for (vi = 0; vi < NVOICE; vi++)
                if (voices[vi].stage && voices[vi].gate && voices[vi].seq == V_SEQ &&
                    (voices[vi].trk & 7u) == (uint8_t)t) {
                    if (!(voices[vi].flags & VF_DRUM_BUS) || (voices[vi].flags & (VF_LOOP | VF_IS_SCW)))
                        sq_gate[vi] = gf;
                }
            note_trk = -1;
        } else if (t == 0) {
            sc_hit |= (tr->drum_bus || DR_IS(tr->inst)) ? 3u : 1u;
        }
        trk_fires[t]++;
    }
}

static uint32_t click_rng = 0x7407C0DEu;
static int click_at = -1;
static f32 free_pos;
static int free_on;
static uint32_t cue_count;
uint32_t eng_cues(void) { return cue_count; }

static int click_mode(void) { return st.seq[5] < 3 ? st.seq[5] : CLICK_REC; }
static void click_run(f32 pos, int sound)
{
    int tick = (int)pos % 384, e = (int)pos / 24;
    if (e != click_at && sound && ((tick - tick % 24) % 96 == 0)) {
        click_env = 1.0f; click_pe = 1.0f; click_ph = click_ph2 = 0.0f;
        click_f = tick < 24 ? 392.0f : 294.0f;
        click_amp = tick < 24 ? 0.3f : 0.23f;
    }
    click_at = e;
}
static void free_tick(f32 dticks)
{
    if (click_mode() != CLICK_ON) { free_on = 0; return; }
    if (!free_on) { free_on = 1; free_pos = 0.0f; click_at = -1; }
    else {
        free_pos += dticks;
        if (free_pos >= 384.0f) { free_pos -= 384.0f; click_at = -1; }
    }
    click_run(free_pos, 1);
}

/* ---- live notes, latch & sustain ------------------------------------------------------ */
static uint32_t latched_midi[4];
static int phys_down, sus_on;

static void unlatch(void)
{
    int n;
    for (n = 0; n < 128; n++)
        if (latched[n >> 5] & (1u << (n & 31)))
            route(n, 0, 0, (int)(latched_midi[n >> 5] >> (n & 31) & 1u));
    latched[0] = latched[1] = latched[2] = latched[3] = 0;
    latched_midi[0] = latched_midi[1] = latched_midi[2] = latched_midi[3] = 0;
}

static void live_note(int note, int on, int vel, int from_midi);
static void sustain(int down)
{
    int n;
    sus_on = down;
    if (down) return;
    for (n = 0; n < 128; n++)
        if (sus_keep[n >> 5] & (1u << (n & 31))) {
            sus_keep[n >> 5] &= ~(1u << (n & 31));
            live_note(n, 0, 0, 0);
        }
}
static int hold_on(void) { return st.keys[3] == 1 || (st.keys[3] == 2 && st.ip[cur_i].arp[0]); }
static void live_note(int note, int on, int vel, int from_midi)
{
    uint32_t bit = 1u << (note & 31);
    if (on) sus_keep[note >> 5 & 3] &= ~bit;
    else if (sus_on) { sus_keep[note >> 5 & 3] |= bit; return; }
    if (!hold_on()) { route(note, on, vel, from_midi); return; }
    if (on) {
        if (phys_down == 0) unlatch();
        phys_down++;
        if (!(latched[note >> 5] & bit)) {
            latched[note >> 5] |= bit;
            if (from_midi) latched_midi[note >> 5] |= bit;
            route(note, 1, vel, from_midi);
        }
    } else if (phys_down > 0) phys_down--;
}

static SMALL void panic(int from_midi)
{
    int i;
    midi_slot_flush_trk(-1);
    live_midi_flush(-1);
    if (eng_midi_fn && !from_midi) {
        const SeqChain *ch = seq_chain_live();
        uint16_t sent = 0u;
        for (i = 0; i < SQ_NTRK; i++) {
            uint8_t mch = MIDI_CFG_CH(ch->midi_cfg[i]);
            if (MIDI_CFG_MODE(ch->midi_cfg[i]) != MIDI_TRK_INT && mch >= 1u && mch <= 16u) {
                uint8_t c0 = (uint8_t)(mch - 1u);
                if (!(sent >> c0 & 1u)) {
                    sent |= (uint16_t)(1u << c0);
                    eng_mout_ch(c0, 0xB0u, 123u, 0u);
                }
            }
        }
    }
    unlatch();
    nheld = ndown = 0;
    direct[0] = direct[1] = direct[2] = direct[3] = 0;
    sus_keep[0] = sus_keep[1] = sus_keep[2] = sus_keep[3] = 0;
    sus_on = 0;
    arp_release();
    phys_down = 0;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage) {
            voices[i].gate = 0;
            voices[i].stage = 4;
            if (PART_INST(voices[i].part) == MACH_JUNO || PART_INST(voices[i].part) == MACH_SYNTH || PART_INST(voices[i].part) == MACH_STAB || PART_INST(voices[i].part) == MACH_FM)
                sq_drum_cut[i] = 1u; /* (long releases cut cleanly) */
            jnew_ttl[i] = 0u;
        }
    fx_chorus_panic();
    fx_echo_panic();
    fm_panic();
    jcap_latched = 0u;
    jcap_backoff = 1u;
    jcap_ok_t = 0u;
    jcap_probe_t = 0u;
    {
        int t_k, s_k;
        for (t_k = 0; t_k < NTRK; t_k++)
            for (s_k = 0; s_k < SQLP_COUNT; s_k++)
                trk_lk[t_k][s_k] = 0xFFu;
    }
}

SMALL void eng_master_open(int on)
{
    mfx_open = (uint8_t)on;
}
SMALL void eng_master_get(uint8_t v[5])
{
    int k;
    v[0] = mfx_set;
    for (k = 0; k < 4; k++) v[k + 1] = mfx[k];
}
SMALL void eng_master_put(const uint8_t v[5])
{
    int k;
    mfx_set = v[0] != 0;
    for (k = 0; k < 4; k++)
        mfx[k] = (uint8_t)(v[k + 1] > (k == 1 ? 7 : 100) ? (k == 1 ? 7 : 100) : v[k + 1]);
}
SMALL uint8_t *eng_master_fx(void)
{
    int k;
    if (!mfx_open && !seq_playing()) return 0;
    if (!mfx_set) {
        for (k = 0; k < 4; k++) mfx[k] = st.ip[cur_i].fx[k];
        mfx_set = 1;
    }
    return mfx;
}
SMALL void eng_master_fx_sync(int slot, uint8_t val)
{
    int k;
    if (slot < 0 || slot >= 4) return;
    if (!mfx_set) {
        for (k = 0; k < 4; k++) mfx[k] = st.ip[cur_i].fx[k];
        mfx_set = 1;
    }
    mfx[slot] = val;
}

SMALL void eng_post_sq(int on, int part, int trk, int note, int vel)
{
    post(((uint32_t)part & 255u) << 24 | ((uint32_t)vel & 127u) << 16 | ((uint32_t)trk & 7u) << 13 |
         (uint32_t)(on ? EV_SQ_ON : EV_SQ_OFF) << 8 | ((uint32_t)note & 127u));
}

SMALL void eng_audition_pool(uint8_t trk, uint8_t pid)
{
    if (pid >= SOUND_POOL_COUNT) return;
    post(((uint32_t)EV_POOL_AUD << 8) | ((uint32_t)(trk & 7u) << 13) | ((uint32_t)pid & 127u));
}

/* a preset's settings as locks on the track's next note; a Juno patch has its own (juno_set) */
static void preset_locks(int t, const SoundPreset *sp)
{
    if (sp->inst == MACH_JUNO || sp->inst == MACH_SYNTH) return;
    sound_preset_src(sp, trk_lk[t], &trk_lk[t][SQLP_DRIVE]);
    trk_lk[t][SQLP_CUTOFF] = sp->flt[0];
    trk_lk[t][SQLP_RESO]   = sp->flt[1];
    trk_lk[t][SQLP_FENV]   = sp->flt[2];
    trk_lk[t][SQLP_FTYPE]  = sp->flt[3] < FLT_NTYPES ? sp->flt[3] : FLT_LP2;
    trk_lk[t][SQLP_DECAY]  = sp->amp_dec;
}

static __attribute__((noinline)) SMALL void handle(uint32_t e)
{
    int type = (int)(e >> 8 & 31u), a = (int)(e & 255u), vel = (int)(e >> 16 & 127u), midi = (int)(e >> 23 & 1u);
    switch (type) {
    case EV_NOTE_ON:  live_note(a & 127, 1, vel ? vel : 127, midi); break;
    case EV_NOTE_OFF: live_note(a & 127, 0, 0, midi); break;
    case EV_SQ_ON:
    case EV_SQ_OFF: {
        int t = (int)(e >> 13 & 7u);
        int pt = (int)(e >> 24);
        int k;
        uint8_t mcfg = seq_chain_live()->midi_cfg[t];
        int do_int = MIDI_CFG_MODE(mcfg) != MIDI_TRK_EXT;
        note_trk = (int8_t)t;
        if (type == EV_SQ_ON) {
            /* P1-4: clear stale step P-locks so live taps / rolls never inherit last seq step locks */
            for (k = 0; k < SQLP_COUNT; k++) trk_lk[t][k] = 0xFFu;
            if (do_int) {
                voice_on_part(a & 127, pt, V_SEQ, vel ? vel : 127, t, -1);
            } else if (t == 0) {
                const SeqTrack *tr = &trk_pat()->trk[0];
                sc_hit |= (tr->drum_bus || DR_IS(tr->inst)) ? 3u : 1u;
            }
            live_midi_on((uint8_t)t, (uint8_t)(a & 127), (uint8_t)(vel ? vel : 127));
        } else {
            voice_off_part(a & 127, pt, t);
            live_midi_off(t, (uint8_t)(a & 127));
        }
        note_trk = -1;
        break;
    }
    case EV_POOL_AUD: {
        /* P0-2: exact Sound Pool preset audition with finite 300 ms gate on melodic/SCW presets */
        int t = (int)(e >> 13 & 7u);
        uint8_t pid = (uint8_t)(a & 127);
        if (pid < SOUND_POOL_COUNT) {
            const SoundPreset *sp = &sound_pool[pid];
            int inst = sp->inst < NINST ? (int)sp->inst : MACH_DT_SMP;
            int algo = sp->algo < NALGOS(inst) ? (int)sp->algo : 0;
            uint8_t mcfg = seq_chain_live()->midi_cfg[t];
            uint8_t mch = MIDI_CFG_CH(mcfg);
            int do_int = MIDI_CFG_MODE(mcfg) != MIDI_TRK_EXT;
            int do_ext = MIDI_CFG_MODE(mcfg) != MIDI_TRK_INT && mch >= 1u && mch <= 16u;
            int k, vi;
            if (do_ext)
                midi_slot_on((uint8_t)t, (uint8_t)(mch - 1u), 60u, 127u, (uint32_t)(0.30f * SR), 0);
            if (do_int) {
                note_trk = (int8_t)t;
                for (k = 0; k < SQLP_COUNT; k++) trk_lk[t][k] = 0xFFu;
                preset_locks(t, sp);
                voice_on_part(60, PART(inst, algo), V_SEQ, 127, t, algo);
                for (vi = 0; vi < NVOICE; vi++)
                    if (voices[vi].stage && voices[vi].gate && voices[vi].seq == V_SEQ &&
                        (voices[vi].trk & 7u) == (uint8_t)t) {
                        if (!(voices[vi].flags & VF_DRUM_BUS) || (voices[vi].flags & (VF_LOOP | VF_IS_SCW)))
                            sq_gate[vi] = (uint32_t)(0.30f * SR);
                    }
                note_trk = -1;
            } else if (t == 0) {
                const SeqTrack *tr = &trk_pat()->trk[0];
                sc_hit |= (tr->drum_bus || DR_IS(inst)) ? 3u : 1u;
            }
        }
        break;
    }
    case EV_PANIC: panic(a & 1); break;
    case EV_CUE: cue_count++; break;
    case EV_SUSTAIN: sustain(a & 1); break;
    case EV_UNLATCH: unlatch(); phys_down = 0; break;
    case EV_INST:
        if (a < NINST) cur_i = a;
        break;
    case EV_TRK_LOCK: {
        int trk = (int)((e >> 21) & 7u);
        int slot = (int)((e >> 16) & 31u);
        int val = (int)(e & 255u);
        if (slot == 31) {
            int k, vi;
            for (k = 0; k < SQLP_COUNT; k++) trk_lk[trk][k] = 0xFFu;
            for (vi = 0; vi < NVOICE; vi++)
                if (voices[vi].stage && (voices[vi].trk & 7u) == (uint8_t)trk)
                    for (k = 0; k < SQLP_COUNT; k++) voice_lk[vi][k] = 0xFFu;
        } else {
            eng_trk_lock(trk, slot, val);
        }
        break;
    }
    case EV_MIDI_FLUSH:
        if (a < SQ_NTRK) {
            midi_slot_flush_trk(a);
            live_midi_flush(a);
            midi_cc_reset(a);
        } else {
            midi_slot_flush_trk(-1);
            live_midi_flush(-1);
            midi_cc_reset(-1);
            if (a == 0xFE) sq_paused = 0;
        }
        break;
    case EV_MIDI_CC: {
        int t = (int)(e >> 13 & 7u);
        int k = (int)(e >> 16 & 3u);
        uint8_t val7 = (uint8_t)(a & 127u);
        const SeqChain *ch = seq_chain_live();
        uint8_t cfg = ch->midi_cfg[t];
        uint8_t mch = MIDI_CFG_CH(cfg);
        uint8_t cc_mode = (ch->midi_g[0] >> 2) & 3u;
        if (cc_mode >= MIDI_CC_KNOB && MIDI_CFG_MODE(cfg) != MIDI_TRK_INT && mch >= 1u && mch <= 16u) {
            if (midi_last_cc[t][k] != val7) {
                midi_last_cc[t][k] = val7;
                eng_mout_ch((uint8_t)(mch - 1u), 0xB0u, (uint8_t)(20u + k), val7);
            }
        }
        break;
    }
    default: break;
    }
}

/* ---- sequencer fire callback ---------------------------------------------------------- */
static SMALL void midi_plock_emit(uint8_t trk, uint8_t ch, const SeqTrack *tr)
{
    static const uint8_t CC_MAP[6] = {20u, 21u, 22u, 23u, 74u, 71u};
    int k;
    if (((seq_chain_live()->midi_g[0] >> 2) & 3u) != MIDI_CC_PLK) return;
    for (k = 0; k < 6; k++) {
        uint8_t lv = trk_lk[trk][k];
        uint8_t val7;
        if (lv <= 100u) {
            val7 = (uint8_t)((lv * 127u + 50u) / 100u);
            midi_plk_dirty[trk] |= (uint8_t)(1u << k);
        } else if (midi_plk_dirty[trk] >> k & 1u) {
            uint8_t bv = k < 4 ? tr->strip.src[k] : (k == 4 ? tr->strip.flt[0] : tr->strip.flt[1]);
            val7 = (uint8_t)((bv * 127u + 50u) / 100u);
            midi_plk_dirty[trk] &= (uint8_t)~(1u << k);
        } else {
            continue;
        }
        if (midi_last_cc[trk][k] != val7) {
            midi_last_cc[trk][k] = val7;
            eng_mout_ch(ch, 0xB0u, CC_MAP[k], val7);
        }
    }
}

static __attribute__((noinline)) SMALL void seq_on_fire(const SeqFire *ev, void *ctx)
{
    const SeqPat *pat = seq_live_pat(ev->pat);
    const SeqTrack *tr = &pat->trk[ev->trk];
    SeqLockEntry lk;
    int has_lk = seq_step_lock_unpack(pat, ev->st, &lk);
    const SeqChain *ch_live = seq_chain_live();
    uint8_t mcfg = ch_live->midi_cfg[ev->trk];
    uint8_t mch = MIDI_CFG_CH(mcfg);
    int do_int = MIDI_CFG_MODE(mcfg) != MIDI_TRK_EXT;
    int do_ext = MIDI_CFG_MODE(mcfg) != MIDI_TRK_INT && mch >= 1u && mch <= 16u;
    int t, part, i, sample_ov = -1, fire_inst = tr->inst, n_poly = 0;
    uint8_t fire_vel = ev->vel_ov ? ev->vel_ov : (ev->st->vel ? ev->st->vel : 127u);
    unsigned skip;
    uint32_t gframes, midi_gframes;
    (void)ctx;

    if (seq_trk_silent(pat, ev->trk)) return;
    if (nheld && ev->trk == (st.active_trk & 7u) && st.ip[cur_i].arp[0] && !DR_IS(tr->inst) &&
        !(tr->drum_bus && (tr->inst != MACH_DT_SMP || dtsmp_sample_is_drum((int)tr->algo))))
        return;                                  /* the hand's ARP has the track: the pattern waits, as for a held note */

    if (midi_pat_was != ev->pat) {
        midi_pat_was = ev->pat;
        if (((ch_live->midi_g[0] >> 2) & 3u) == MIDI_CC_PLK)
            for (t = 0; t < SQ_NTRK; t++) midi_plk_dirty[t] = 0x3Fu;
    }

    note_trk = (int8_t)ev->trk;
    for (i = 0; i < SQLP_COUNT; i++)
        trk_lk[ev->trk][i] = 0xFFu;
    if (has_lk) {
        uint8_t sl = lk.v[SQLP_SOUND];
        /* Sound Pool Preset Lock (bit 7 set -> index 0..31 into sound_pool[]) applied first as base */
        if (sl != 0xFFu && (sl & 0x80u) != 0u) {
            uint8_t pid = (uint8_t)(sl & 0x7Fu);
            if (pid < SOUND_POOL_COUNT && !seq_juno_barred(pat, ev->trk, pid, 0)) {
                const SoundPreset *sp = &sound_pool[pid];
                fire_inst = sp->inst < NINST ? sp->inst : MACH_DT_SMP;
                sample_ov = sp->algo < NALGOS(fire_inst) ? (int)sp->algo : 0;
                preset_locks(ev->trk, sp);
            }
        } else if (sl != 0xFFu && sl < NALGOS(tr->inst)) {
            sample_ov = (int)sl;
            if (sl != tr->algo && (DR_IS(tr->inst) || tr->inst == MACH_SYNTH || (tr->inst == MACH_BASS && !BASS_SHARE(sample_ov, tr->algo)))) {
                TrackStrip d;                                        /* another drum or bass, with its own settings */
                strip_algo(&d, tr->inst, sample_ov, -1);
                for (i = 0; i < 4; i++) trk_lk[ev->trk][i] = d.src[i];
                trk_lk[ev->trk][SQLP_DRIVE] = d.amp[3];
            }
        }
        /* Explicit step P-locks (all 24 settings) override both TrackStrip and Sound Pool preset defaults */
        for (i = 0; i < SQLP_COUNT; i++) {
            if (i == SQLP_SOUND || i == SQLP_RETRIG) continue;
            if (lk.v[i] != 0xFFu) trk_lk[ev->trk][i] = lk.v[i];
        }
    }

    if (do_ext)
        midi_plock_emit(ev->trk, (uint8_t)(mch - 1u), tr);

    if (!(ev->st->flags & SQF_NOTE)) {
        /* Lock-only trig: modulate sounding voices on this track without amp retrigger */
        if (do_int) {
            for (t = 0; t < NVOICE; t++)
                if (voices[t].stage && (voices[t].trk & 7u) == ev->trk) {
                    for (i = 0; i < SQLP_COUNT; i++)
                        if (trk_lk[ev->trk][i] != 0xFFu)
                            voice_lk[t][i] = trk_lk[ev->trk][i];
                }
        }
        note_trk = -1;
        return;
    }

    part = PART(fire_inst, sample_ov >= 0 ? sample_ov : (int)tr->algo);
    trk_fires[ev->trk]++;
    if (!do_int && ev->trk == 0u)
        sc_hit |= (tr->drum_bus || DR_IS(fire_inst)) ? 3u : 1u;

    skip = seq_skip_get(ev->trk, ev->step, ev->master_tick);
    for (i = 0; i < SQ_NPOLY; i++)
        if (ev->st->notes[i] && !(skip >> i & 1u)) n_poly++;

    gframes = (uint32_t)(((f32)(ev->st->len ? ev->st->len : 4u) * 0.25f) *
                         (60.0f / (f32)iclamp(st.glo[0], 40, 240) * 0.25f) * SR);
    gframes = gframes * seq_speed_ticks(tr->speed) / (uint32_t)SQ_PPQ16;
    if (gframes < CTRL) gframes = CTRL;
    midi_gframes = gframes;
    if (do_ext) {
        uint8_t rb = has_lk ? lk.v[SQLP_RETRIG] : 0u;
        int is_retrig = rb != 0u || ev->st->ratchet > 1u;
        if (is_retrig) {
            static const uint8_t RT_T[7] = {48u, 32u, 24u, 16u, 12u, 8u, 6u};
            static const uint8_t RA_T[3] = {24u, 12u, 6u};
            uint32_t per_ticks = rb != 0u
                ? RT_T[(rb & 7u) < 7u ? (rb & 7u) : 2u]
                : RA_T[ev->st->rat_rate < 3u ? ev->st->rat_rate : 0u];
            f32 per_f = (f32)per_ticks * (60.0f / (f32)iclamp(st.glo[0], 40, 240) * (1.0f / 96.0f)) * SR;
            uint32_t cap = (uint32_t)(per_f * 0.72f);
            if (cap < CTRL) cap = CTRL;
            if (midi_gframes > cap) midi_gframes = cap;
        } else if (n_poly == 1) {
            uint32_t len = ev->st->len ? ev->st->len : 4u, tl = tr->len ? tr->len : 16u;
            const SeqStep *nx = seq_step_get(pat, ev->trk, (uint8_t)((ev->step + (len + 3u) / 4u) % tl));
            if (nx && (nx->flags & (SQF_NOTE | SQF_SLIDE)) == (SQF_NOTE | SQF_SLIDE))
                midi_gframes += 2u * CTRL;       /* overlap into mono SQF_SLIDE step for external legato glide */
        }
    }
    if (do_int && fire_inst == MACH_BASS && ev->vel_ov == (ev->st->flags & SQF_ACC ? 127u : 0u)) {
        /* the note before a SLIDE is held into it, as on the machine */
        uint32_t len = ev->st->len ? ev->st->len : 4u, tl = tr->len ? tr->len : 16u;
        const SeqStep *nx = seq_step_get(pat, ev->trk, (uint8_t)((ev->step + (len + 3u) / 4u) % tl));
        if (nx && (nx->flags & (SQF_NOTE | SQF_SLIDE)) == (SQF_NOTE | SQF_SLIDE))
            gframes += gframes * 4u / len;
    }

    for (i = 0; i < SQ_NPOLY; i++) {
        uint8_t nv = ev->st->notes[i];
        int note;
        if (!nv || (skip >> i & 1u)) continue;
        note = (int)nv - 1;
        if (ui_seq_note_held(part, ev->trk, note)) continue;
        if (do_ext)
            midi_slot_on(ev->trk, (uint8_t)(mch - 1u), (uint8_t)note, fire_vel, midi_gframes,
                         n_poly == 1 && ev->slide && ev->ratchet_idx == 0u);
        if (!do_int || (i > 0 && TRK_OWN(fire_inst))) {
            if (i == 0) sq_prev_note[ev->trk] = nv;
            continue;
        }
        if (!TRK_OWN(fire_inst) &&
            i == 0 && ev->slide && sq_prev_note[ev->trk] && sq_prev_note[ev->trk] != nv) {
            for (t = 0; t < NVOICE; t++) {
                Voice *pv = &voices[t];
                if (pv->stage && pv->seq == V_SEQ && (pv->trk & 7u) == ev->trk &&
                    pv->note == sq_prev_note[ev->trk] - 1 && eng_voice_level(t) > 0.02f &&
                    !tune_held(t) && !sq_drum_cut[t]) {      /* (what is being cut is on its way out) */
                    int k;
                    pv->target = (f32)note;
                    pv->glide = 1;
                    pv->note = (uint8_t)note;
                    pv->gate = 1;
                    vel_set(pv, fire_vel, (pv->flags & VF_DRUM_BUS) != 0u);
                    if (fire_vel >= 115u && insts[PART_INST(pv->part)]->accent)
                        insts[PART_INST(pv->part)]->accent(pv);
                    if (pv->stage == 4) pv->stage = 3;
                    if (PART_INST(pv->part) == MACH_JUNO) {      /* its own slide */
                        pv->vamp = pv->vk = 1.0f;
                        pv->pitch = (f32)note;
                        pv->glide = 0;
                        juno_slide(t, ev->trk, note, fire_vel, (ev->st->flags & SQF_ACC) != 0);
                    }
                    if (PART_INST(pv->part) == MACH_SYNTH) {     /* applies velocity internally */
                        pv->vamp = pv->vk = 1.0f;
                    }
                    for (k = 0; k < SQLP_COUNT; k++)
                        if (trk_lk[ev->trk][k] != 0xFFu) voice_lk[t][k] = trk_lk[ev->trk][k];
                    sq_gate[t] = gframes;
                    pv->serial++;
                    sq_prev_note[ev->trk] = nv;
                    break;
                }
            }
            if (t < NVOICE) continue;
        }
        fire_slide = (int8_t)(ev->slide && ev->ratchet_idx == 0u && sq_prev_note[ev->trk]);
        fire_acc = (uint8_t)((ev->st->flags & SQF_ACC) && fire_vel >= 115u);
        voice_on_part(note, part, V_SEQ, fire_vel, ev->trk, sample_ov);
        fire_slide = -1;
        fire_acc = 0u;
        for (t = 0; t < NVOICE; t++)
            if (voices[t].stage && voices[t].gate && voices[t].seq == V_SEQ && !hand_drum(&voices[t]) &&
                voices[t].note == note && (voices[t].trk & 7u) == ev->trk) {
                int is_oneshot_drum = (voices[t].flags & VF_DRUM_BUS) && !(voices[t].flags & (VF_LOOP | VF_IS_SCW));
                if (ev->slide && sq_prev_note[ev->trk] && sq_prev_note[ev->trk] != nv) {
                    voices[t].pitch = (f32)(sq_prev_note[ev->trk] - 1);
                    voices[t].glide = 1;
                }
                /* P0-1: non-looping drums run full natural decay unless step LEN explicitly shortened (< 4) */
                if (is_oneshot_drum && (ev->st->len == 0u || ev->st->len >= 4u)) {
                    sq_gate[t] = 0u;
                    sq_drum_cut[t] = 0u;
                } else {
                    sq_gate[t] = gframes;
                    sq_drum_cut[t] = (is_oneshot_drum && ev->st->len > 0u && ev->st->len < 4u) ? 1u : 0u;
                }
            }
        if (i == 0) sq_prev_note[ev->trk] = nv;
        if (!do_ext && TRK_OWN(fire_inst)) break;           /* one voice: one note (internal only) */
    }
    note_trk = -1;
}

void eng_inst_track(int inst, int trk) { (void)inst; (void)trk; }
void eng_view_pat(int pat) { view_pat = (uint8_t)(pat & 3); }

static APART void sc_take(void)
{
    const SeqChain *ch = seq_chain_live();
    sc.amount = (f32)(ch->sc[0] <= 100u ? ch->sc[0] : 100u) * 0.01f;
    sc.trig = ch->sc[1] < PUMP_NTRIG ? ch->sc[1] : (uint8_t)PUMP_KICK;
    sc.length = (f32)ch->sc[2] * 0.01f;
    sc.shape = ch->sc[3] & 3u;
    eng_rumble_set((f32)(ch->rumble <= 100u ? ch->rumble : 100u) * 0.01f);
}

SMALL void eng_trk_lock(int trk, int k, int val)
{
    int i;
    if (trk >= 0 && trk < SQ_NTRK && k >= 0 && k < SQLP_COUNT) {
        uint8_t lv = (val == 0xFF) ? 0xFFu : (uint8_t)iclamp(val, 0, (int)seq_lock_max_val((uint8_t)k));
        trk_lk[trk][k] = lv;
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage && (voices[i].trk & 7u) == (uint8_t)trk)
                voice_lk[i][k] = lv;
    }
}
SMALL f32 eng_sc_gr(void) { return sc.amount > 0.0f ? fx_sc_gr() : 1.0f; }

/* ---- Dual-Core Voice Execution (.c1_text, ZERO bare <math.h>) ------------------------- */
#ifdef H1_FUZZ
f32 *eng_test_voice(int i) { return vout[i]; }     /* (tests/v08_drums.c) */
int eng_test_cut(int i) { return sq_drum_cut[i]; } /* (tests/v08_guard.c) */
f32 eng_test_lim_g(void);                          /* (tools/loud.c) */
#endif
static Blk vblk[NVOICE];
static int (*c2_run)(void (*fn)(uint32_t), uint32_t arg);
static int (*c2_wait)(void);

SMALL void eng_two_cores(int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void))
{
    c2_run = run;
    c2_wait = wait;
}

/* Per-voice Zero-Div Multimode ZDF SVF + Asymmetric Overdrive (.c1_text, H1_INL only, zero zipper/pops).
 * Endpoint-interpolates (a1, a2, a3, k) across the 32-sample CTRL block (2 fdiv.s instead of 32!)
 * and uses zero-div tanh_fast() inside the sample loop -> ~65% lower audio CPU on AC7911B! */
static __attribute__((noinline)) H1_RAM_DSP f32 strip_tanh(f32 x) { return tanh_fast(x); }
static __attribute__((noinline)) H1_RAM_DSP void voice_channel_strip(Voice *v, const VJob *j, f32 *buf, int n)
{
    f32 cut_n = fit_cut(j->cut_q, clampf(j->flt_cut + j->flt_env_amt * v->env * 0.65f, 0.0f, 1.0f));
    f32 reso = j->flt_reso;
    f32 drv = j->drive;
    uint8_t ftype = j->flt_type < FLT_NTYPES ? j->flt_type : FLT_LP2;
    uint8_t prev_ft = (uint8_t)((v->flags & VF_FTYPE_MASK) >> VF_FTYPE_SHIFT);
    int need_flt = 1;
    int i;

    /* Click-free filter-type switch while holding notes: damp resonant integrators + declick */
    if (prev_ft != ftype) {
        v->flags = (uint8_t)((v->flags & (uint8_t)~VF_FTYPE_MASK) | ((ftype & 7u) << VF_FTYPE_SHIFT));
        if (prev_ft < FLT_NTYPES) {
            v->flt_s[0] *= 0.25f; v->flt_s[1] *= 0.25f;
            v->flt_s[2] *= 0.25f; v->flt_s[3] *= 0.25f;
            v->declick = 1;
        }
        v->flt_g = 0.0f;
    }

    if (ftype == FLT_LP2 && cut_n >= 0.995f && reso <= 0.01f && v->flt_g <= 0.0f) {
        need_flt = 0;
        if (n > 0) { v->flt_s[0] = 0.0f; v->flt_s[1] = buf[n - 1]; }
    }

    if (need_flt) {
        Svf f;
        f32 q = (ftype == FLT_LP4) ? (0.7071f + reso * reso * 2.5f) : (0.7071f + reso * reso * 5.0f);
        f32 rcomp = (ftype == FLT_LP4) ? (1.0f / (1.0f + reso * 0.55f)) : (1.0f / (1.0f + reso * 1.05f));
        f32 pre_att = 1.0f / (1.0f + reso * 0.35f);
        f32 s0 = v->flt_s[0], s1 = v->flt_s[1];
        f32 s2 = v->flt_s[2], s3 = v->flt_s[3];
        f32 fc, x_fc, g_tgt, k_tgt, g0, k0;
        f32 a1_0, a2_0, a3_0, da1 = 0.0f, da2 = 0.0f, da3 = 0.0f, dk = 0.0f;
        f32 wet = 1.0f, is_hp = 0.0f;
        f32 inv_n = 1.0f / (f32)n;

        {
            f32 fbase = 28.0f, fexp = cut_n * 9.33f; /* 28 Hz .. 18 kHz */
            if (ftype == FLT_DJ) {
                f32 c = sat(cut_n);
                if (c < 0.5f) {
                    fexp = (c * 2.0f) * 9.3f;
                    wet = clampf((0.50f - c) * 20.0f, 0.0f, 1.0f);
                    is_hp = 0.0f;
                } else {
                    fbase = 24.0f;
                    fexp = ((c - 0.5f) * 2.0f) * 8.7f;
                    wet = clampf((c - 0.50f) * 20.0f, 0.0f, 1.0f);
                    is_hp = 1.0f;
                }
            }
            fc = fbase * exp2fx(fexp);
        }

        x_fc = clampf(fc * j->b->isr, 0.0002f, 0.42f);
        g_tgt = tanfx(H1_PI * x_fc);
        k_tgt = 1.0f / q;
        if (ftype == FLT_DJ) {
            uint8_t cur_hp = is_hp > 0.5f ? VF_DJ_HP : 0u;
            if ((v->flags & VF_DJ_HP) != cur_hp) {
                v->flags = (uint8_t)((v->flags & (uint8_t)~VF_DJ_HP) | cur_hp);
                /* Snap cleanly across LP<->HP neutral crossing (zero 15 kHz -> 27 Hz resonant chirp!) */
                v->flt_g = g_tgt;
                v->flt_k = k_tgt;
                s0 *= 0.25f; s1 *= 0.25f;
            }
        }
        if (v->flt_g <= 0.0f) {
            v->flt_g = g_tgt;
            v->flt_k = k_tgt;
        }
        g0 = v->flt_g;
        k0 = v->flt_k;
        a1_0 = 1.0f / (1.0f + g0 * (g0 + k0));
        a2_0 = g0 * a1_0;
        a3_0 = g0 * a2_0;

        if ((absf(g_tgt - g0) > 0.0004f) || (absf(k_tgt - k0) > 0.001f)) {
            f32 a1_1 = 1.0f / (1.0f + g_tgt * (g_tgt + k_tgt));
            f32 a2_1 = g_tgt * a1_1;
            f32 a3_1 = g_tgt * a2_1;
            da1 = (a1_1 - a1_0) * inv_n;
            da2 = (a2_1 - a2_0) * inv_n;
            da3 = (a3_1 - a3_0) * inv_n;
            dk  = (k_tgt - k0) * inv_n;
        }

        f.g = g0; f.k = k0; f.a1 = a1_0; f.a2 = a2_0; f.a3 = a3_0;

        if (ftype == FLT_LP4) {
#if defined(__clang__)
            _Pragma("clang loop unroll(disable)")
#endif
            for (i = 0; i < n; i++) {
                f32 lp, bp, lp2, bp2;
                f32 st0[2] = {s0, s1}, st1[2] = {s2, s3};
                f.a1 += da1; f.a2 += da2; f.a3 += da3; f.k += dk;
                SVF_TICK(f, st0, buf[i] * pre_att, lp, bp);
                s0 = st0[0]; s1 = st0[1];
                lp = strip_tanh(lp * rcomp);
                SVF_TICK(f, st1, lp, lp2, bp2);
                s2 = st1[0]; s3 = st1[1];
                (void)bp; (void)bp2;
                buf[i] = strip_tanh(lp2 * rcomp);
            }
        } else { /* FLT_LP2, FLT_HP2, FLT_BP, FLT_DJ */
            const int sel = (ftype == FLT_BP) ? 1
                          : (ftype == FLT_HP2 || (ftype == FLT_DJ && is_hp > 0.5f)) ? 2 : 0;
#if defined(__clang__)
            _Pragma("clang loop unroll(disable)")
#endif
            for (i = 0; i < n; i++) {
                f32 xin = buf[i], x = xin * pre_att, lp, bp, y;
                f32 st0[2] = {s0, s1};
                f.a1 += da1; f.a2 += da2; f.a3 += da3; f.k += dk;
                SVF_TICK(f, st0, x, lp, bp);
                s0 = st0[0]; s1 = st0[1];
                y = (sel == 0) ? lp : (sel == 1) ? bp : (x - f.k * bp - lp);
                y = strip_tanh(y * rcomp);
                buf[i] = (ftype == FLT_DJ) ? (xin + (y - xin) * wet) : y;
            }
        }
        v->flt_s[0] = s0; v->flt_s[1] = s1;
        v->flt_s[2] = s2; v->flt_s[3] = s3;
        v->flt_g = g_tgt; v->flt_k = k_tgt;
    }

    if (drv > 0.005f) {
        f32 g = 1.0f + drv * 4.5f;
        f32 comp = 1.0f / (1.0f + 0.24f * drv * 4.5f);
        f32 asym = 0.07f * drv;
#if defined(__clang__)
        _Pragma("clang loop unroll(disable)")
#endif
        for (i = 0; i < n; i++) {
            f32 x = buf[i];
            buf[i] = strip_tanh(x * g + asym * x * x) * comp;
        }
    }
}

static H1_RAM_DSP void voice_block(int i)
{
    Voice *v = &voices[i];
    const VJob *j = &vj_tab[i];
    f32 e0 = v->env;
    if (j->drum >= 2u && !sq_drum_cut[i]) {      /* the 303 and the JUNO open and close themselves */
        e0 = 1.0f;
        v->env = 1.0f;
        if (v->stage == 1) v->stage = 2;
    } else if (j->drum && v->stage == 1 && j->fast_atk) {
        e0 = 1.0f;                               /* a drum starts as its source does */
        v->env = 1.0f;
        v->stage = 2;
    } else if (j->fast_atk) {
        /* P2-10: one-shot drums at ATK=0 open immediately on block 0 w/ 12-sample (~0.27 ms) de-click ramp */
        e0 = 1.0f;
        v->env = 1.0f;
        v->stage = 2;
    } else {
        switch (v->stage) {
        case 1:
            v->env += j->att;
            if (v->env >= 1.0f) { v->env = 1.0f; v->stage = 2; }
            break;
        case 2:
        case 3:
            v->env += (j->sus - v->env) * j->kd;
            if (j->sus <= 0.0001f && v->env <= 0.0003f) {
                v->env = 0.0f;
                v->gate = 0;
                v->stage = 4;
            }
            break;
        default:
            if (sq_drum_cut[i] == 2u) {
                v->env = maxf(0.0f, v->env - 0.34f);
            } else {
                v->env -= v->env * (sq_drum_cut[i] ? maxf(j->kr, 0.55f) : (fast_rel ? maxf(j->kr, 0.085f) : j->kr)) + 0.00002f;
                if (v->env <= (fast_rel ? 0.002f : 0.0003f))
                    v->env = 0.0f;
            }
            break;
        }
    }
    v->env_prev = e0;
    v->pitch += (v->target - v->pitch) * (v->glide ? j->kslide : j->kg);
    j->render(v, j->b, vout[i], CTRL);
    if (j->drum == 3u) {                         /* its filter and level are its own */
        v->age += j->dt;
        return;
    }
    /* Fast-path transparent bypass when track filter is completely open (LP2, CUT=100, RES=0, FENV>=0, DRV=0)
     * and filter has never been engaged on this voice: avoids voice_channel_strip() call + fit_cut() completely! */
    {
        uint8_t prev_ft = (uint8_t)((v->flags & VF_FTYPE_MASK) >> VF_FTYPE_SHIFT);
        if (j->flt_type == FLT_LP2 && j->flt_cut >= 1.0f && j->flt_env_amt >= 0.0f &&
            j->flt_reso <= 0.01f && j->drive <= 0.005f && v->flt_g <= 0.0f &&
            (prev_ft == FLT_LP2 || prev_ft >= FLT_NTYPES)) {
            v->flags = (uint8_t)((v->flags & (uint8_t)~VF_FTYPE_MASK) | ((FLT_LP2 & 7u) << VF_FTYPE_SHIFT));
            v->flt_s[0] = 0.0f;
            v->flt_s[1] = vout[i][CTRL - 1];
        } else {
            voice_channel_strip(v, j, vout[i], CTRL);
        }
    }
    if (j->fast_atk && !j->drum) {
        int f;
        for (f = 0; f < 12; f++)
            vout[i][f] *= (f32)(f + 1) * (1.0f / 12.0f);
    }
    v->age += j->dt;
}

/* A voice's own part of the mix (its envelope, level, pan and tail) is made with the voice, by the core that made it:
 * voice_mix, into buffers of its own. Core 0 adds the voices up when both cores are done (voice_out), in the voices'
 * order, so the sum is the same to the bit on one core or two.
 * All from RAM, in short loops of few values each (16 registers) and with what does not change in a block decided outside
 * them: a taken branch costs 8 cycles */
#if defined(__clang__) && !defined(__OPTIMIZE_SIZE__)
#define MIX_UNROLL _Pragma("clang loop unroll_count(4)")
#else
#define MIX_UNROLL
#endif
typedef struct {
    f32 l[CTRL], r[CTRL];                        /* with its level and pan (before them, RUMBLE's key: vout) */
    f32 pk;                                      /* its peak */
} VoiceMix;
static VoiceMix vmix[NVOICE];
static const SeqPat *mix_pat;                    /* the pattern this block is mixed with: LEVEL and PAN */
typedef struct { f32 e, de, vk, lp, lp2, gl, gr, dgl, dgr, tail, pl, pr; } MixV;
static __attribute__((noinline)) H1_RAM_DSP void mix_voice(f32 *x, MixV *m, VoiceMix *o)      /* x: what the voice made, and then with its envelope */
{
    f32 *l = o->l, *r = o->r;
    int n;
    {                                            /* its envelope and velocity's low-pass */
        f32 e0 = m->e;
        const f32 de = m->de, vk = m->vk;
        if (vk < 1.0f) {
            f32 lp = m->lp, lp2 = m->lp2;
            MIX_UNROLL
            for (n = 0; n < CTRL; n++) {
                lp += (x[n] * e0 - lp) * vk;
                e0 += de;
                lp2 += (lp - lp2) * vk;
                x[n] = lp2;
            }
            m->lp = lp; m->lp2 = lp2;
        } else {
            MIX_UNROLL
            for (n = 0; n < CTRL; n++) { x[n] *= e0; e0 += de; }
        }
    }
    {                                            /* its level and pan */
        f32 gl = m->gl, gr = m->gr;
        const f32 dgl = m->dgl, dgr = m->dgr;
        if (m->tail != 0.0f) {
            f32 tail = m->tail;
            const f32 pl = m->pl, pr = m->pr;
            for (n = 0; n < CTRL; n++) {
                l[n] = x[n] * gl + tail * pl;
                r[n] = x[n] * gr + tail * pr;
                gl += dgl;
                gr += dgr;
                tail *= 0.945f;                  /* ~0.40 ms click-only decay: zero <150 Hz mono-retrig DC thump! */
            }
            m->tail = tail;
        } else {
            MIX_UNROLL
            for (n = 0; n < CTRL; n++) {
                l[n] = x[n] * gl;
                r[n] = x[n] * gr;
                gl += dgl;
                gr += dgr;
            }
        }
    }
    {
        f32 pk = 0.0f;
        for (n = 0; n < CTRL; n++) {
            f32 am = absf(l[n]) + absf(r[n]);
            if (am > pk) pk = am;
        }
        o->pk = pk;
    }
}
/* RESO: the strip goes down by (1 + 1.05 r)(1 + 0.35 r), a 24 dB low pass by (1 + 0.55 r)^2 (1 + 0.35 r), so that the peak never
 * runs into its curve. Given back here, after it (level only), as far as the filter is open: near the sound the peak itself
 * makes up for it (measured, 7 sounds, CUTOFF 0..100). A band pass keeps its loudness as it is */
H1_INL f32 reso_up(const VJob *j, f32 env)
{
    const f32 r = j->flt_reso;
    f32 c, w, a;
    if (r <= 0.01f || j->drum == 3u) return 1.0f;
    c = fit_cut(j->cut_q, clampf(j->flt_cut + j->flt_env_amt * env * 0.65f, 0.0f, 1.0f));
    w = j->flt_type == FLT_LP2 ? (c - 0.5f) * 2.0f : j->flt_type == FLT_LP4 ? (c - 0.68f) * 3.125f : j->flt_type == FLT_HP2 ? (0.35f - c) * 5.0f : 0.0f;
    if (j->flt_type == FLT_DJ) {                 /* two filters around the middle, mixed in over a twentieth of the knob */
        const f32 wet = minf(absf(c - 0.5f) * 20.0f, 1.0f);
        w = c < 0.5f ? (2.0f * c - 0.5f) * 2.0f : (0.35f - (c - 0.5f) * 2.0f) * 5.0f;
        if (w <= 0.0f) return 1.0f;
        a = 1.0f / ((1.0f + 1.05f * r) * (1.0f + 0.35f * r));
        return 1.0f + minf(w, 1.0f) * (1.0f / (1.0f - wet + wet * a) - 1.0f);
    }
    if (w <= 0.0f) return 1.0f;
    a = j->flt_type == FLT_LP4 ? (1.0f + 0.55f * r) * (1.0f + 0.55f * r) : 1.0f + 1.05f * r;
    return 1.0f + minf(w, 1.0f) * (a * (1.0f + 0.35f * r) - 1.0f);
}
/* v_gain_ok[] is only read here (voice_out sets it): it says a voice is new until core 0 has added it up */
static __attribute__((noinline)) H1_RAM_DSP void voice_mix(int i)
{
    Voice *v = &voices[i];
    VoiceMix *o = &vmix[i];
    const int t = v->trk & 7;
    const SeqTrack *st_ = &mix_pat->trk[t];
    const TrackRun *r = &trun[t];
    f32 g, g0, g1, pan, ang, pl, pr, tail;
    MixV m;

    {
        const uint8_t *lk = voice_lk[i];
        uint8_t lv = lk[SQLP_LEVEL] <= 100u ? lk[SQLP_LEVEL] : st_->level;
        f32 p_base = lk[SQLP_PAN] <= 100u ? ((f32)lk[SQLP_PAN] - 50.0f) * (1.0f / 50.0f)
                                          : (f32)st_->pan * (1.0f / 50.0f);
        g = v_cal[i] * r->vol_mod * v->vamp * vol_gain(lv) * reso_up(&vj_tab[i], v->env);
        /* Constant-power pan law (exact unity center at pan == 0, smooth volume across L..R!) */
        pan = clampf(v->pan + r->pan_mod + p_base, -1.0f, 1.0f);
    }
    ang = (pan + 1.0f) * 0.125f;
    pl = tsin(0.25f - ang) * 1.4142135f;
    pr = tsin(ang) * 1.4142135f;

    g0 = v_gain_ok[i] ? v_gain[i] : g;
    g1 = g0 + (g - g0) * 0.12f;
    if (absf(g - g1) < 1.0e-5f) g1 = g;
    v_gain[i] = g1;

    m.e = v->env_prev;
    m.de = (v->env - v->env_prev) * (1.0f / (f32)CTRL);
    m.vk = v->vk;
    m.lp = v->vlp[0];
    m.lp2 = v->vlp[1];
    {
        const int vs = eng_vside_slot[i];
        const int has_side = vs >= 0 && (v->flags2 & VF2_STEREO) != 0u;
        if (v->declick) {                        /* (the voice itself may have asked for it in this block) */
            f32 s0 = vout[i][0] * m.e;
            if (m.vk < 1.0f) {
                f32 q = m.lp + (s0 - m.lp) * m.vk;
                s0 = m.lp2 + (q - m.lp2) * m.vk;
            }
            v->tail = v->last - s0 * g0;
            if (has_side) {
                const f32 flt_att = vj_tab[i].flt_type <= FLT_LP4 ? sat(vj_tab[i].flt_cut * 1.15f) : 1.0f;
                vside_tail[i] -= eng_vside[vs][0] * m.e * flt_att * g0;
            }
            v->declick = 0;
        }
        m.tail = v->tail;
        m.pl = pl;
        m.pr = pr;
        m.gl = g0 * pl;
        m.gr = g0 * pr;
        m.dgl = (g1 - g0) * pl * (1.0f / (f32)CTRL);
        m.dgr = (g1 - g0) * pr * (1.0f / (f32)CTRL);
        mix_voice(vout[i], &m, o);
        if (vj_tab[i].drum == 1u) {
            /* Global drum long-decay / rapid-retrigger anti-clip ceiling: stereo-linked, exact identity <= 0.46, max 0.54 (< LIM_T 0.623) */
            f32 pk = 0.0f;
            int n;
            for (n = 0; n < CTRL; n++) {
                f32 xl = o->l[n], al = absf(xl), xr = o->r[n], ar = absf(xr);
                f32 am = al > ar ? al : ar;
                if (am > 0.46f) {
                    f32 u = (am - 0.46f) * 12.5f;
                    f32 sg = (0.46f + 0.08f * (u / (1.0f + u))) / am;
                    xl *= sg;
                    xr *= sg;
                    o->l[n] = xl;
                    o->r[n] = xr;
                }
                { f32 sm = absf(xl) + absf(xr); if (sm > pk) pk = sm; }
            }
            o->pk = pk;
        }
        /* Mid/Side stereo voice reconstruction (zero phase cancel on mono speaker: (L+R)/2 == Mid!)
         * + ~4 ms side-channel steal declick tail (I6) for click-free FM-4BOB/STAB voice steals */
        if (has_side) {
            f32 *sd = eng_vside[vs];
            f32 e0 = v->env_prev;
            const f32 de = (v->env - v->env_prev) * (1.0f / (f32)CTRL);
            f32 gl = g0 * pl, gr = g0 * pr;
            const f32 dgl = (g1 - g0) * pl * (1.0f / (f32)CTRL);
            const f32 dgr = (g1 - g0) * pr * (1.0f / (f32)CTRL);
            const f32 flt_att = vj_tab[i].flt_type <= FLT_LP4 ? sat(vj_tab[i].flt_cut * 1.15f) : 1.0f;
            f32 pk = o->pk, s = 0.0f;
            int n;
            for (n = 0; n < CTRL; n++) {
                s = sd[n] * e0 * flt_att;
                f32 sl = o->l[n] + s * gl;
                f32 sr = o->r[n] - s * gr;
                f32 am = absf(sl) + absf(sr);
                o->l[n] = sl;
                o->r[n] = sr;
                if (am > pk) pk = am;
                e0 += de;
                gl += dgl;
                gr += dgr;
            }
            sd[CTRL - 1] = s * g1 + vside_tail[i] * 0.4906f;  /* 0.978^32 */
            o->pk = pk;
        }
        if (vside_tail[i] != 0.0f) {
            f32 stail = vside_tail[i], pk = o->pk;
            int n;
            for (n = 0; n < CTRL; n++) {
                f32 sl = o->l[n] + stail * pl;
                f32 sr = o->r[n] - stail * pr;
                f32 am = absf(sl) + absf(sr);
                o->l[n] = sl;
                o->r[n] = sr;
                if (am > pk) pk = am;
                stail *= 0.978f;
            }
            if (absf(stail) < 1.0e-6f) stail = 0.0f;
            vside_tail[i] = stail;
            o->pk = pk;
        }
    }
    v->vlp[0] = m.lp;
    v->vlp[1] = m.lp2;
    tail = m.tail;
    if (absf(tail) < 1.0e-6f) tail = 0.0f;
    v->tail = tail;
    v->last = vout[i][CTRL - 1] * g1 + tail;
}

/* A core's share of a block: voices (bits 0..15), each with its own part of the mix (a JUNO's goes with its track's bus,
 * juno_mix), and of the block before the JUNO tracks' buses (from bit 16), SPACE (bit 24), Global Chorus (bit 25) and Echo (bit 26) */
static H1_RAM_DSP void voices_job(uint32_t mask)
{
    int i;
    if (mask >> 24 & 1u) rvb_job();
    if (mask >> 25 & 1u) fx_chorus_job();
    if (mask >> 26 & 1u) fx_echo_job();
    if (mask >> 16 & 0xFFu) juno_job(mask >> 16 & 0xFFu);
    for (i = 0; i < NVOICE; i++)
        if (mask >> i & 1u) {
            voice_block(i);
            if (vj_tab[i].drum != 3u) voice_mix(i);
        }
}

/* ---- USB Audio 10-channel stems (Ch 1-2 Master + Ch 3-10 four stereo stems) ----------- */
#define NSTEM 4
static f32 stem_b[2][NSTEM][2][CTRL];
static uint8_t stem_ok[2], stem_w;
static int stem_on;
static int16_t *(*stem_get)(uint32_t off, uint32_t *run);
static uint32_t stem_stride;

void eng_stems(int16_t *(*get)(uint32_t off, uint32_t *run), uint32_t stride)
{
    stem_get = get;
    stem_stride = stride;
}

/* Two sides onto a bus, and onto SPACE as one, the amount going from g0 to g1 (core 0 alone) */
static __attribute__((noinline)) H1_RAM_DSP void add_to(f32 *l, f32 *r, const f32 *a, const f32 *b)
{
    int n;
    MIX_UNROLL
    for (n = 0; n < CTRL; n++) { l[n] += a[n]; r[n] += b[n]; }
}
static __attribute__((noinline)) H1_RAM_DSP void send_to(const f32 *a, const f32 *b, f32 g0, f32 g1)
{
    const f32 dg = (g1 - g0) * (0.5f / (f32)CTRL);
    int n;
    g0 *= 0.5f;
    rvb_fed = 1u;
    MIX_UNROLL
    for (n = 0; n < CTRL; n++) { rvb_in[n] += (a[n] + b[n]) * g0; g0 += dg; }
}
static __attribute__((noinline)) H1_RAM_DSP void send_chorus(const f32 *a, const f32 *b, f32 g0, f32 g1)
{
    int n;
    chorus_fed = 1u;
    if (g0 != 1.0f || g1 != 1.0f) {              /* a track comes in or goes: over 12 ms, or it clicks */
        const f32 dg = (g1 - g0) * (0.5f / (f32)CTRL);
        g0 *= 0.5f;
        for (n = 0; n < CTRL; n++) { chorus_in[n] += (a[n] + b[n]) * g0; g0 += dg; }
        return;
    }
    MIX_UNROLL
    for (n = 0; n < CTRL; n++) chorus_in[n] += (a[n] + b[n]) * 0.5f;
}
static __attribute__((noinline)) H1_RAM_DSP void send_echo(const f32 *a, const f32 *b, f32 g0, f32 g1)
{
    const f32 dg = (g1 - g0) * (1.0f / (f32)CTRL);
    int n;
    echo_fed = 1u;
    MIX_UNROLL
    for (n = 0; n < CTRL; n++) { echo_in_l[n] += a[n] * g0; echo_in_r[n] += b[n] * g0; g0 += dg; }
}
static __attribute__((noinline)) H1_RAM_DSP void add_x(f32 *to, const f32 *x, f32 g)
{
    int n;
    MIX_UNROLL
    for (n = 0; n < CTRL; n++) to[n] += x[n] * g;
}
/* crossing between the main bus and the drums' own; how far it is now */
static __attribute__((noinline)) H1_RAM_DSP f32 add_cross(f32 *L, f32 *R, const f32 *a, const f32 *b, f32 db, f32 db_tgt)
{
    int n;
    for (n = 0; n < CTRL; n++) {
        f32 sl = a[n], sr = b[n];
        if (db != db_tgt) {
            db += (db_tgt - db) * 0.002f;
            if (absf(db_tgt - db) < 0.0005f) db = db_tgt;
        }
        if (db <= 0.0005f) {
            L[n] += sl;
            R[n] += sr;
        } else if (db >= 0.9995f) {
            sc_dl[n] += sl;
            sc_dr[n] += sr;
        } else {
            f32 m_g = 1.0f - db;
            L[n] += sl * m_g;
            R[n] += sr * m_g;
            sc_dl[n] += sl * db;
            sc_dr[n] += sr * db;
        }
    }
    return db;
}

static f32 mx_l[CTRL], mx_r[CTRL];               /* (core 0's) */
static uint8_t jtrim[NTRK];                      /* the patch each JUNO track last played */
/* A JUNO track's bus runs a block after its voices, with the next ones: 0.7 ms later, and core 0 need not wait for it.
 * Its block goes out with the LEVEL and PAN it was made with */
typedef struct { f32 g0, dg, pl, pr, key, rv0, rv, rv_base, ec0, ec, ec_base; } JunoMix;
static JunoMix jmx[NTRK];
static uint32_t jpend;                           /* the tracks whose block is on its way */
static uint8_t rv_open, ec_open;                 /* SPACE / ECHO active: the tracks send */
static f32 v_send[NVOICE], v_esend[NVOICE];
/* a voice's SPACE / ECHO: its step's lock, or its track's */
H1_INL f32 send_of(const uint8_t *lk, const SeqTrack *tr)
{
    return (f32)(lk[SQLP_SEND_RV] <= 100u ? lk[SQLP_SEND_RV] : tr->rev_send) * 0.01f;
}
H1_INL f32 esend_of(const uint8_t *lk, const SeqTrack *tr)
{
    return (f32)(lk[SQLP_SEND_EC] <= 100u ? lk[SQLP_SEND_EC] : tr->del_send) * 0.01f;
}
/* its voices are made: kept for the bus; those that ended go */
static __attribute__((noinline)) SMALL void juno_ready(int i, const SeqTrack *st_, uint32_t mask, int lead, f32 sc_rv_g)
{
    JunoMix *m = &jmx[i];
    const uint8_t prev_p = jtrim[i];
    f32 g, g0, pan, ang;
    int k;
    if (lead >= 0) jtrim[i] = voices[lead].sample;
    H1_FAR(juno_sum)(i, mask, vout, (int)jtrim[i]);
    for (k = 0; k < NVOICE; k++) {
        Voice *v = &voices[k];
        if ((mask >> k & 1u) && ((v->stage == 4 && v->env <= 0.0f) || (!v->gate && juno_done(k)))) {
            v->stage = 0;
            v->gate = 0;
            v->last = v->tail = 0.0f;
            v_gain_ok[k] = 0u;
            jnew_ttl[k] = 0u;
            juno_free(k);
        }
    }
    {
        const uint8_t *jlk = lead >= 0 ? voice_lk[lead] : 0;
        uint8_t jlv = (jlk && jlk[SQLP_LEVEL] <= 100u) ? jlk[SQLP_LEVEL] : st_->level;
        f32 jpan = (jlk && jlk[SQLP_PAN] <= 100u) ? ((f32)jlk[SQLP_PAN] - 50.0f) * (1.0f / 50.0f)
                                                  : (f32)st_->pan * (1.0f / 50.0f);
        g = mach_juno.gain * H1_FAR(juno_trim)(jtrim[i]) * trun[i].vol_mod * vol_gain(jlv);
        if (!jg_ok[i] || (prev_p != jtrim[i] && g < jg[i])) {
            g0 = g;                              /* trim drop: snap down immediately so new loud chord never blasts */
        } else {
            g0 = jg[i];                          /* trim rise: smooth slew lets old chorus BBD tail flush cleanly */
            g = absf(g - g0) < 1.0e-9f ? g : g0 + (g - g0) * 0.12f;
        }
        jg[i] = g;
        jg_ok[i] = 1u;
        pan = clampf(trun[i].pan_mod + jpan, -1.0f, 1.0f);
    }
    ang = (pan + 1.0f) * 0.125f;
    m->g0 = g0;
    m->dg = (g - g0) * (1.0f / (f32)CTRL);
    m->pl = tsin(0.25f - ang) * 1.4142135f;
    m->pr = tsin(ang) * 1.4142135f;
    m->key = sc_rumble_amt > 0.0f && i == 0 ? mach_juno.gain * 0.5f : 0.0f;
    m->rv0 = m->rv;
    if (lead >= 0) m->rv_base = send_of(voice_lk[lead], st_);
    m->rv = m->rv_base * sc_rv_g;
    m->ec0 = m->ec;
    if (lead >= 0) m->ec_base = esend_of(voice_lk[lead], st_);
    m->ec = m->ec_base;
}
/* its bus is made (juno_job): onto the mix and the stems; its peak */
static APART H1_RAM_DSP f32 juno_mix(int i, const f32 *jl, const f32 *jr, f32 *L, f32 *R)
{
    const JunoMix *m = &jmx[i];
    const f32 dg = m->dg, pl = m->pl, pr = m->pr;
    f32 pk = 0.0f, g0 = m->g0;
    int n;
    if (!jl || !jr) return 0.0f;
    for (n = 0; n < CTRL; n++) {
        f32 sl = jl[n] * g0 * pl, sr = jr[n] * g0 * pr;
        g0 += dg;
        pk = maxf(pk, absf(sl) + absf(sr));
        mx_l[n] = sl;
        mx_r[n] = sr;
    }
    add_to(L, R, mx_l, mx_r);
    if (ch_g0[i] > 0.0f || ch_g1[i] > 0.0f) send_chorus(mx_l, mx_r, ch_g0[i], ch_g1[i]);
    if (stem_on) add_to(stem_b[stem_w][i >> 1][0], stem_b[stem_w][i >> 1][1], mx_l, mx_r);
    return pk;
}

/* a voice's, for the core split: percent of a core (calibrated to real AC701N XIP + SRAM measurements) */
static APART uint8_t voice_cost(int inst, int algo)
{
    static const uint8_t C303[6] = {9, 10, 10, 11, 6, 7};
    static const uint8_t CNEW[BASS_NBG + BASS_NMT] = {17, 15, 11, 15, 17, 12, 11, 6};   /* Flash -Os on Core 0, ANALOG SAW in .c1_text */
    if (inst == MACH_BASS) {
        int vi;
        if (BASS_IS_303(algo)) return C303[bass_303_of(algo)];
        vi = BASS_VOX_IDX(algo);
        return vi >= BASS_NFM ? CNEW[vi - BASS_NFM] : 7u;   /* FMini-1 in zero-wait .c1_text SRAM */
    }
    if (inst == MACH_SYNTH) return H1_FAR(syn_cost)(algo);
    if (inst == MACH_STAB)  return H1_FAR(stab_cost)(algo);
    if (inst == MACH_FM)    return H1_FAR(fm_cost)(algo);
    return DR_IS(inst) ? (uint8_t)dr_cost(inst, algo) : mach_meta[inst].cost;
}
static APART uint8_t jpend_cost(void)
{
    int i, c = 0;
    for (i = 0; i < NTRK; i++) if (jpend >> i & 1u) c += juno_bus_cost(i);
    return (uint8_t)imin(c, 255);
}

static f32 cut_kr;                               /* REL 20's rate (eng_init) */
/* Cold voice_ready() branches split to Flash SMALL (decay-lock exp2fx, STAB/FM/DT-SMP/SYNTH/BASS/DRUM setup) */
static __attribute__((noinline)) SMALL void voice_ready_decay_lk(int i, int inst, uint8_t d)
{
    vj_tab[i].sus = d >= 95u ? 1.0f : 0.0f;
    vj_tab[i].kd = d >= 95u ? 0.05f : onepole_k(0.015f * exp2fx(fit_dec(fit_of(inst, voices[i].sample)->dec, d) * 0.082f), SR / (f32)CTRL);
}
static __attribute__((noinline)) SMALL void voice_ready_amp_lk(int i, f32 dt)
{
    if (voice_lk[i][SQLP_ATTACK] <= 100u)
        vj_tab[i].att = dt / (0.0012f * exp2fx(fit_atk(voice_lk[i][SQLP_ATTACK]) * 0.105f));
    if (voice_lk[i][SQLP_DTYPE] <= 100u && !vj_tab[i].drum)
        vj_tab[i].kr = onepole_k(0.010f * exp2fx((f32)voice_lk[i][SQLP_DTYPE] * 0.085f), SR / (f32)CTRL);
}
static __attribute__((noinline)) SMALL void voice_ready_src(int i, const SeqTrack *tr, int inst)
{
    Voice *v = &voices[i];
    const int t = v->trk & 7;
    const TrackStrip *ts = &tr->strip;
    if (vj_tab[i].drum == 4u) {
        if (!v->gate) syn_off(i);
        vj_tab[i].drive = 0.0f;
    } else if (vj_tab[i].drum == 5u) {
        uint8_t a0, a1, a2, a3;
        if (tr->inst == MACH_STAB && tr->algo == v->sample) {
            a0 = ts->amp[0]; a1 = ts->amp[1]; a2 = ts->amp[2]; a3 = ts->amp[3];
        } else {
            TrackStrip d;
            stab_strip(&d, v->sample);
            a0 = d.amp[0]; a1 = d.amp[1]; a2 = d.amp[2]; a3 = d.amp[3];
        }
        if (voice_lk[i][SQLP_ATTACK] <= 100u) a0 = voice_lk[i][SQLP_ATTACK];
        if (voice_lk[i][SQLP_DTYPE] <= 100u)  a2 = voice_lk[i][SQLP_DTYPE];
        if (voice_lk[i][SQLP_DRIVE] <= 100u)  a3 = voice_lk[i][SQLP_DRIVE];
        if (voice_lk[i][SQLP_DECAY] <= 100u)  vblk[i].k[3] = (f32)voice_lk[i][SQLP_DECAY] * 0.01f;
        v->u[2] = (uint32_t)a0 | ((uint32_t)a1 << 8) | ((uint32_t)a2 << 16) | ((uint32_t)a3 << 24);
        if (stab_is_pcm(v->sample)) stab_pcm_prefetch(v, &vblk[i]);
        vj_tab[i].drive = 0.0f;
    } else if (vj_tab[i].drum == 6u) {
        uint8_t a0, a1, a2, a3;
        if (tr->inst == MACH_FM && tr->algo == v->sample) {
            a0 = ts->amp[0]; a1 = ts->amp[1]; a2 = ts->amp[2]; a3 = ts->amp[3];
        } else {
            TrackStrip d;
            fm_strip(&d, v->sample);
            a0 = d.amp[0]; a1 = d.amp[1]; a2 = d.amp[2]; a3 = d.amp[3];
        }
        if (voice_lk[i][SQLP_ATTACK] <= 100u) a0 = voice_lk[i][SQLP_ATTACK];
        if (voice_lk[i][SQLP_DECAY] <= 100u)  a1 = voice_lk[i][SQLP_DECAY];
        if (voice_lk[i][SQLP_DTYPE] <= 100u)  a2 = voice_lk[i][SQLP_DTYPE];
        if (voice_lk[i][SQLP_DRIVE] <= 100u)  a3 = voice_lk[i][SQLP_DRIVE];
        v->u[2] = (uint32_t)a0 | ((uint32_t)a1 << 8) | ((uint32_t)a2 << 16) | ((uint32_t)a3 << 24);
        vj_tab[i].drive = 0.0f;
    } else if (vj_tab[i].drum) {             /* DRIVE is the source's own */
        if (inst == MACH_BASS) {             /* (the track has another sound by now: it rings on as it was, unless a step borrowed it) */
            const uint8_t *lk = voice_lk[i];
            if (bass_of(tr, v->sample) || (lk[0] <= 100u && lk[1] <= 100u && lk[2] <= 100u && lk[3] <= 100u))
                bass_set(DR_PLACE(v), t, tr, vblk[i].k, lk, v->sample);
        } else {
            const int same_dr = (tr->inst == inst && tr->algo == v->sample);
            if (same_dr) {
                int dt_v = voice_lk[i][SQLP_DTYPE] <= 6u ? (int)voice_lk[i][SQLP_DTYPE] : (int)drum_type(tr, inst, v->sample);
                dr_live(DR_PLACE(v), &vblk[i]);
                dr_drive(DR_PLACE(v), vj_tab[i].drive, dt_v);
            } else if (voice_lk[i][SQLP_DRIVE] <= 100u || voice_lk[i][SQLP_DTYPE] <= 6u) {
                int dt_v = voice_lk[i][SQLP_DTYPE] <= 6u ? (int)voice_lk[i][SQLP_DTYPE] : (int)drum_type(tr, inst, v->sample);
                f32 dr_v = voice_lk[i][SQLP_DRIVE] <= 100u ? vj_tab[i].drive : (f32)dr_algo(inst, v->sample)->drv * 0.01f;
                dr_drive(DR_PLACE(v), dr_v, dt_v);
            }
        }
        vj_tab[i].drive = 0.0f;
    }
    if (inst == MACH_DT_SMP) {
#if ADPCM_COUNT > 0
        uint8_t raw_len = voice_lk[i][2] <= 100u ? voice_lk[i][2] : ts->src[2];
        vj_tab[i].dtsmp_loop_req = (raw_len >= 100u) ? 1u : 0u;
        vj_tab[i].dtsmp_full_req = (raw_len == 99u) ? 1u : 0u;
#endif
        dtsmp_prefetch(v, &vblk[i], &vj_tab[i], i);
    }
}

/* A voice before each of its blocks, on core 0: hot fast path in RAM, cold source/lock branches in Flash */
static __attribute__((noinline)) H1_RAM_DSP void voice_ready(int i, const SeqTrack *tr, int lead, f32 kg, f32 kslide, f32 dt)
{
    Voice *v = &voices[i];
    const int t = v->trk & 7, inst = PART_INST(v->part);
    const TrackRun *r = &trun[t];
    const TrackStrip *ts = &tr->strip;
    int k;
    vblk[i].algo = v->sample;
    if (!v_lk_ok[i]) {
        const Fit *q = H1_FAR(fit_of)(inst, v->sample);
        for (k = 0; k < 4; k++) vj_tab[i].cut_q[k] = q->cut[k];
    }
    for (k = 0; k < 4; k++) {
        f32 tgt = (voice_lk[i][k] != 0xFFu) ? (f32)voice_lk[i][k] * 0.01f : r->b.k[k];
        if (!v_lk_ok[i]) v_lk_s[i][k] = tgt;
        else if (voice_lk[i][k] != 0xFFu) v_lk_s[i][k] += (tgt - v_lk_s[i][k]) * 0.28f;
        else v_lk_s[i][k] = tgt;
        vblk[i].k[k] = v_lk_s[i][k];
    }
    v_lk_ok[i] = 1u;

    vj_tab[i].def = insts[inst];
    vj_tab[i].render = insts[inst]->render;
    vj_tab[i].b = &vblk[i];
    {
        uint8_t atk_v = voice_lk[i][SQLP_ATTACK] <= 100u ? voice_lk[i][SQLP_ATTACK] : ts->amp[0];
        vj_tab[i].att = r->att;
        vj_tab[i].fast_atk = (uint8_t)((v->flags & VF_DRUM_BUS) && !(v->flags & (VF_LOOP | VF_IS_SCW)) &&
                                       atk_v == 0u && v->stage == 1 && v->age == 0.0f);
    }
    if (voice_lk[i][SQLP_DECAY] <= 100u) {
        H1_FAR(voice_ready_decay_lk)(i, inst, voice_lk[i][SQLP_DECAY]);
    } else {
        vj_tab[i].sus = r->sus;
        vj_tab[i].kd = r->kd;
    }
    vj_tab[i].kr = r->kr;
    vj_tab[i].drum = DR_IS(inst) ? 1u : inst == MACH_BASS ? 2u : inst == MACH_JUNO ? 3u : inst == MACH_SYNTH ? 4u : inst == MACH_STAB ? 5u : inst == MACH_FM ? 6u : 0u;
    if (voice_lk[i][SQLP_ATTACK] <= 100u || voice_lk[i][SQLP_DTYPE] <= 100u)
        H1_FAR(voice_ready_amp_lk)(i, dt);
    if (vj_tab[i].drum) {                    /* (the AMP page's K3 is TYPE or SLIDE: a cut is as REL 20) */
        vj_tab[i].kr = cut_kr;
    }
    if (vj_tab[i].drum < 2u && (tr->inst == MACH_BASS || tr->inst == MACH_JUNO || tr->inst == MACH_SYNTH || tr->inst == MACH_STAB || tr->inst == MACH_FM)) {
        /* (a sound borrowed on a 303's or a JUNO's track, whose AMP page is not ATK, DEC, REL, DRIVE) */
        vj_tab[i].kr = cut_kr;
        if (voice_lk[i][SQLP_ATTACK] > 100u) vj_tab[i].att = vj_tab[i].drum ? 1.0f : dt * (1.0f / 0.0012f);
        vj_tab[i].fast_atk = (uint8_t)(v->stage == 1 && (vj_tab[i].drum || ((v->flags & VF_DRUM_BUS) &&
                                       !(v->flags & (VF_LOOP | VF_IS_SCW)) && v->age == 0.0f)));
    }
    vj_tab[i].kg = kg;
    vj_tab[i].kslide = kslide;
    vj_tab[i].dt = dt;
    {
        uint8_t ldest = trk_lk[t][SQLP_LFO_DEST] < LFOD_COUNT ? trk_lk[t][SQLP_LFO_DEST] : ts->lfo[3];
        f32 cut = voice_lk[i][SQLP_CUTOFF] <= 100u ? (f32)voice_lk[i][SQLP_CUTOFF] * 0.01f : r->cut_s;
        if (ldest == LFOD_CUTOFF)
            cut = sat(cut + r->lfo_val * 0.5f);
        vj_tab[i].flt_cut = cut;
    }
    vj_tab[i].flt_reso = voice_lk[i][SQLP_RESO] <= 100u ? (f32)voice_lk[i][SQLP_RESO] * 0.01f : r->res_s;
    vj_tab[i].flt_env_amt = voice_lk[i][SQLP_FENV] <= 100u ? ((f32)voice_lk[i][SQLP_FENV] - 50.0f) * 0.02f : r->fenv_s;
    vj_tab[i].flt_type = voice_lk[i][SQLP_FTYPE] < FLT_NTYPES ? voice_lk[i][SQLP_FTYPE]
                                                              : (ts->flt[3] < FLT_NTYPES ? ts->flt[3] : FLT_LP2);
    vj_tab[i].drive = voice_lk[i][SQLP_DRIVE] <= 100u ? (f32)voice_lk[i][SQLP_DRIVE] * 0.01f : r->drv_s;
    if (vj_tab[i].drum == 3u) {
        juno_set(i, tr, lead, 0);
        juno_pitch(i, v->note, v->pitch - (f32)v->note + r->bend);
        if (!v->gate) H1_FAR(juno_off)(i);
    } else if (vj_tab[i].drum || inst == MACH_DT_SMP) {
        H1_FAR(voice_ready_src)(i, tr, inst);
    }
}

/* Speaker DSP removed (SL5316 has hardware AGC; app_render folds L+R to mono in 2 cycles) */
SMALL void eng_speaker(int on) { (void)on; }

/* ---- what the block's end needs beside the main mix: RUMBLE's key, the sends, PUMP's curve and RUMBLE itself. None of it
 * reads the main mix, so it runs on core 2 while core 0 adds the voices up (or before that, on one core: the same) ---- */
typedef struct {
    uint32_t act, fresh;                         /* the voices that sounded; those voice_out has not had yet */
    const SeqPat *tp;
    f32 rv_g, tail;
    ScParams sc;
    uint8_t duck, hit, rmb, nj;
    JunoMix jm[JUNO_BUS_SLOTS];                  /* (juno_ready writes the next block's meanwhile) */
    const f32 *jl[JUNO_BUS_SLOTS], *jr[JUNO_BUS_SLOTS];
} TailJob;
static TailJob tail_j;                           /* static .bss: 0 B IRQ stack growth, zero stack cacheline sharing */
static f32 rmb_out[CTRL];                        /* RUMBLE's block, both channels' */
static __attribute__((noinline)) H1_RAM_DSP void tail_sends(const TailJob *j)
{
    int i, k, n;
    if (!(j->act | j->nj)) return;               /* idle/paused: zero voices = zero sends */
    for (i = 0; i < NVOICE; i++) {
        const Voice *v = &voices[i];
        const VoiceMix *m = &vmix[i];
        const int t = v->trk & 7, fresh = (int)(j->fresh >> i & 1u);
        const SeqTrack *st_ = &j->tp->trk[t];
        if (!(j->act >> i & 1u) || vj_tab[i].drum == 3u) continue;
        if (sc_rumble_amt > 0.0f && t == 0) {    /* RUMBLE is always made from T1, before its fader */
            const f32 key = v_cal[i] * v->vamp;
            if (key > 0.0f) add_x(sck, vout[i], key);
        }
        if (ec_open) {
            const f32 ec = esend_of(voice_lk[i], st_), ec0 = fresh ? ec : v_esend[i];
            if (ec0 > 0.0f || ec > 0.0f) send_echo(m->l, m->r, ec0, ec);
            v_esend[i] = ec;
        }
        if (rv_open) {
            const f32 rv_raw = send_of(voice_lk[i], st_);
            const f32 rv = (v->flags & VF_DRUM_BUS) ? rv_raw : rv_raw * j->rv_g;
            const f32 rv0 = fresh ? rv : v_send[i];
            if (rv0 > 0.0f || rv > 0.0f) send_to(m->l, m->r, rv0, rv);
            v_send[i] = rv;
        }
    }
    for (k = 0; k < (int)j->nj; k++) {
        const JunoMix *m = &j->jm[k];
        const f32 *jl = j->jl[k], *jr = j->jr[k];
        const int ec = ec_open && (m->ec0 > 0.0f || m->ec > 0.0f);
        const int rv = rv_open && (m->rv0 > 0.0f || m->rv > 0.0f);
        if (ec | rv) {
            const f32 dg = m->dg, pl = m->pl, pr = m->pr;
            f32 a[CTRL], b[CTRL], g0 = m->g0;
            for (n = 0; n < CTRL; n++) { a[n] = jl[n] * g0 * pl; b[n] = jr[n] * g0 * pr; g0 += dg; }
            if (ec) send_echo(a, b, m->ec0, m->ec);
            if (rv) send_to(a, b, m->rv0, m->rv);
        }
        if (m->key > 0.0f) for (n = 0; n < CTRL; n++) sck[n] += (jl[n] + jr[n]) * m->key;
    }
}
static H1_RAM_DSP void tail_job(uint32_t x)
{
    TailJob *j = &tail_j;
    (void)x;
    tail_sends(j);
    {
        const f32 g = j->duck ? fx_sc_curve(&j->sc) : 1.0f;
        j->rmb = (uint8_t)fx_rumble_run(rmb_out, sck, sc_rumble_amt, j->tail, g, j->hit);
    }
}

/* A sounding voice, as voice_mix left it, onto the buses, SPACE and the stems (a JUNO's goes with its track, juno_mix);
 * tpk: the tracks' peaks */
static __attribute__((noinline)) H1_RAM_DSP void voice_out(int i, int sc_duck, f32 *tpk, f32 *L, f32 *R)
{
    Voice *v = &voices[i];
    const VoiceMix *m = &vmix[i];
    const int t = v->trk & 7, inst = PART_INST(v->part), fresh = !v_gain_ok[i];
    f32 db, db_tgt;
    int n;

    if (vj_tab[i].drum == 3u) {          /* (juno_mix) */
        if (v->declick) { v->tail = v->last; v->declick = 0; }
        if (v->tail != 0.0f || vside_tail[i] != 0.0f) {  /* what had this voice before (Mid + Side) */
            f32 tm = v->tail, ts = vside_tail[i];
            for (n = 0; n < CTRL; n++) { L[n] += tm + ts; R[n] += tm - ts; tm *= 0.945f; ts *= 0.978f; }
            v->tail = absf(tm) < 1.0e-6f ? 0.0f : tm;
            vside_tail[i] = absf(ts) < 1.0e-6f ? 0.0f : ts;
        }
        v->last = 0.0f;
        return;
    }
    v_gain_ok[i] = 1u;
    {
        f32 ap = m->pk;
        v_aud[i] = ap > v_aud[i] ? ap : v_aud[i] * 0.90f + ap * 0.10f;
    }
    db_tgt = sc_duck && (v->flags & VF_DRUM_BUS) != 0u ? 1.0f : 0.0f;
    db = fresh ? db_tgt : v_dbus[i];
    if (db != db_tgt) {
        sc_used = 1u;
        db = add_cross(L, R, m->l, m->r, db, db_tgt);
    } else if (db > 0.0f) {
        sc_used = 1u;
        add_to(sc_dl, sc_dr, m->l, m->r);
    } else {
        add_to(L, R, m->l, m->r);
    }
    v_dbus[i] = db;
    if (stem_on)                                 /* USB stems: T1+2 -> Ch3-4, T3+4 -> Ch5-6, T5+6 -> Ch7-8, T7+8 -> Ch9-10 */
        add_to(stem_b[stem_w][t >> 1][0], stem_b[stem_w][t >> 1][1], m->l, m->r);
    if (ch_g0[t] > 0.0f || ch_g1[t] > 0.0f)          /* (its own bus: core 0's, the other sends are tail_sends') */
        send_chorus(m->l, m->r, ch_g0[t], ch_g1[t]);
    if (m->pk > tpk[t]) tpk[t] = m->pk;

    if (v->stage == 4 && v->env <= 0.0f) {
        if (inst == MACH_SYNTH) H1_FAR(syn_leave)(i);
        if (inst == MACH_FM) H1_FAR(fm_leave)(i);
        if (TRK_OWN(inst)) dr_ended_hot(v);
        if (eng_vside_slot[i] >= 0) eng_vside_slot[i] = -1;
        v->stage = 0;
        v->last = v->tail = v->vlp[0] = v->vlp[1] = 0.0f;
        vside_tail[i] = 0.0f;
        v_gain_ok[i] = 0u;
    }
}

/* Fused stereo 18 Hz DC blocker + mono peak meter (1 pass over L/R instead of 4!) */
static __attribute__((noinline)) H1_RAM_DSP f32 bus_dc(f32 *L, f32 *R)
{
    f32 sl = sub_l, sr = sub_r, peak = 0.0f;
    int n;
    sc_live = sc_used || sc_sub_l != 0.0f || sc_sub_r != 0.0f;
    if (sc_live) {
        f32 dl = sc_sub_l, dr = sc_sub_r;
        for (n = 0; n < CTRL; n++) {
            f32 xl = L[n], xr = R[n], yl = sc_dl[n], yr = sc_dr[n], m;
            sl += SUB_K * (xl - sl); if (absf(sl) < 1.0e-12f) sl = 0.0f; xl -= sl; L[n] = xl;
            sr += SUB_K * (xr - sr); if (absf(sr) < 1.0e-12f) sr = 0.0f; xr -= sr; R[n] = xr;
            dl += SUB_K * (yl - dl); if (absf(dl) < 1.0e-12f) dl = 0.0f; yl -= dl; sc_dl[n] = yl;
            dr += SUB_K * (yr - dr); if (absf(dr) < 1.0e-12f) dr = 0.0f; yr -= dr; sc_dr[n] = yr;
            m = absf((xl + yl + xr + yr) * 0.5f);
            if (m > peak) peak = m;
        }
        sc_sub_l = dl;
        sc_sub_r = dr;
    } else {
        for (n = 0; n < CTRL; n++) {
            f32 xl = L[n], xr = R[n], m;
            sl += SUB_K * (xl - sl); if (absf(sl) < 1.0e-12f) sl = 0.0f; xl -= sl; L[n] = xl;
            sr += SUB_K * (xr - sr); if (absf(sr) < 1.0e-12f) sr = 0.0f; xr -= sr; R[n] = xr;
            m = absf((xl + xr) * 0.5f);
            if (m > peak) peak = m;
        }
    }
    sub_l = sl;
    sub_r = sr;
    return peak;
}

/* The time each stage of the blocks takes (h1.h H1_ST_*), since the port last asked */
static uint32_t (*clock_fn)(void);
static uint32_t stg_from, stg_t[H1_NSTAGE];
SMALL void eng_clock_fn(uint32_t (*ticks)(void)) { clock_fn = ticks; }
void eng_stage_take(uint32_t *t)
{
    int i;
    for (i = 0; i < H1_NSTAGE; i++) { t[i] = stg_t[i]; stg_t[i] = 0u; }
}
H1_INL void stage_done(int k)
{
    uint32_t t;
    if (!clock_fn) return;
    t = clock_fn();
    stg_t[k] += t - stg_from;
    stg_from = t;
}

static uint8_t juno_seen, rmb_was_on;            /* tracks with active/ringing Juno; RUMBLE active/fade state */

/* Cold transport start/stop edge split into SMALL Flash; per-block hot transport runs at -O2 */
static __attribute__((noinline)) SMALL void block_transport_edge(int sq_now)
{
    int i;
    locks_off();
    if (!sq_was && sq_now) {
        uint8_t clk_mode = seq_chain_live()->midi_g[0] & 3u;
        midi_cc_reset(-1);
        midi_pat_was = 0xFFu;
        if (clk_mode != MIDI_CLK_OFF)
            eng_mout_rt((clk_mode == MIDI_CLK_CONT && sq_paused) ? 0xFBu : 0xFAu);
    }
    if (sq_was && !sq_now) {
        sq_paused = sc_rest = 1;
        midi_slot_flush_trk(-1);
        if ((seq_chain_live()->midi_g[0] & 3u) != MIDI_CLK_OFF)
            eng_mout_rt(0xFCu);
        for (i = 0; i < SQ_NTRK; i++) sq_prev_note[i] = 0u;
        for (i = 0; i < NVOICE; i++) {
            sq_gate[i] = 0u;
            if (voices[i].stage && voices[i].gate && voices[i].seq == V_SEQ) {
                voices[i].gate = 0;
                voices[i].stage = 4;
            }
        }
    }
    sq_was = (uint8_t)sq_now;
    jcap_latched = 0u;
    jcap_backoff = 1u;
    jcap_ok_t = 0u;
    jcap_probe_t = 0u;
}

static void block_transport(f32 bpm)
{
    int sq_now = seq_playing(), i;
    if (sq_was != sq_now) block_transport_edge(sq_now);
    if (sq_now) {
        if (sq_paused) {
            sub_l = sub_r = sc_sub_l = sc_sub_r = 0.0f;
            for (i = 0; i < NVOICE; i++)
                if (!voices[i].stage) v_gain_ok[i] = 0u;
        }
        sq_paused = 0;
    }
    midi_slot_tick();
    /* P0-2: tick finite sq_gate[] timers even when stopped so Sound Pool auditions never drone! */
    for (i = 0; i < NVOICE; i++) {
        if (sq_gate[i] > 0u) {
            if (voices[i].stage && voices[i].gate &&
                ui_seq_note_held(voices[i].part, voices[i].trk & 7, voices[i].note)) {
                sq_gate[i] = 0u;
            } else if (sq_gate[i] <= CTRL) {
                sq_gate[i] = 0u;
                if (voices[i].stage && voices[i].gate && voices[i].seq == V_SEQ) {
                    voices[i].gate = 0; voices[i].stage = 4;
                }
            } else {
                sq_gate[i] -= CTRL;
            }
        }
    }
    {                                            /* (while stopped too: what still rings goes) */
        const int pi = sq_now ? seq_cur_pat() : view_pat;       /* (stopped: the pattern on the screen) */
        const SeqPat *sp = seq_live_pat(pi);
        int any_solo = 0, t;
        uint32_t off = 0u, cut;                  /* the tracks that are silent, and those a solo or a mute has just silenced */
        for (t = 0; t < SQ_NTRK; t++)
            if (sp->trk[t].solo) { any_solo = 1; break; }
        for (t = 0; t < SQ_NTRK; t++)
            if (any_solo ? !sp->trk[t].solo : sp->trk[t].mute) {
                off |= 1u << t;
                sq_prev_note[t] = 0u;        /* (no SLIDE from a note of before the mute) */
                midi_slot_flush_trk(t);
            }
        cut = off_pat == pi ? off & ~off_was : 0u;    /* (not what the chain's next pattern mutes: that rings out) */
        if (off_pat != pi) {
            jcap_latched = 0u;
            jcap_backoff = 1u;
            jcap_ok_t = 0u;
            jcap_probe_t = 0u;
        }
        off_pat = (int8_t)pi;
        if (off_was & ~off & 1u) fx_rumble_cut(0);       /* (T1 back before its RUMBLE was gone) */
        off_was = (uint8_t)off;
        if (cut & 1u) {                          /* T1's RUMBLE goes with it, unless a hand holds T1 */
            for (i = 0; i < NVOICE && !((voices[i].trk & 7u) == 0u && by_hand(&voices[i])); i++) {}
            if (i == NVOICE) fx_rumble_cut(1);
        }
        for (i = 0; i < NVOICE; i++) {
            const uint32_t b = 1u << (voices[i].trk & 7u);
            if (!voices[i].stage || voices[i].seq != V_SEQ || !(off & b)) continue;
            if (by_hand(&voices[i])) continue;                   /* a mute is the pattern's: keys play on, as on HOME */
            if (cut & b) {                                       /* gone in a few ms, whatever its RELEASE */
                sq_gate[i] = 0u; voices[i].gate = 0; voices[i].stage = 4;
                sq_drum_cut[i] = 1u;
                jnew_ttl[i] = 0u;
            } else if (sq_now && voices[i].gate) {
                sq_gate[i] = 0u; voices[i].gate = 0; voices[i].stage = 4;
            }
        }
    }
    if (sq_now) seq_advance_frames(CTRL, SR, seq_on_fire, 0);
    live_roll_audio_tick(bpm);
}

static void block_syn_fx_prep(const SeqPat *tp, f32 bpm, int *rv_cost, int *ch_cost, int *ec_cost)
{
    int i;
    uint8_t syn_m = 0u;
    int slead[NTRK];
    for (i = 0; i < NTRK; i++) slead[i] = -1;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && PART_INST(voices[i].part) == MACH_SYNTH) {
            int t = voices[i].trk & 7;
            syn_m |= (uint8_t)(1u << t);
            if (tp->trk[t].inst == MACH_SYNTH && tp->trk[t].algo == voices[i].sample &&
                (slead[t] < 0 || voices[i].stamp > voices[slead[t]].stamp))
                slead[t] = i;
        }
    for (i = 0; i < NTRK; i++)
        if (slead[i] >= 0) {
            const int vi = slead[i];
            const uint8_t *lk = voice_lk[vi];
            f32 amp4[4];
            int m;
            for (m = 0; m < 4; m++) amp4[m] = (f32)tp->trk[i].strip.amp[m] * 0.01f;
            if (lk[SQLP_ATTACK] <= 100u) amp4[0] = (f32)lk[SQLP_ATTACK] * 0.01f;
            if (lk[SQLP_DECAY] <= 100u)  amp4[1] = (f32)lk[SQLP_DECAY] * 0.01f;
            if (lk[SQLP_DTYPE] <= 100u)  amp4[2] = (f32)lk[SQLP_DTYPE] * 0.01f;
            if (lk[SQLP_DRIVE] <= 100u)  amp4[3] = (f32)lk[SQLP_DRIVE] * 0.01f;
            syn_panel(i, vblk[vi].k, amp4, tp->trk[i].algo, trun[i].bend);
        }
    if (syn_m) syn_block(syn_m, bpm);
    mix_pat = tp;
    *rv_cost = rvb_ready();                      /* SPACE, if it has work: one more job (bit 24) */
    {
        const SeqChain *chl_c = seq_chain_live();
        uint8_t ec_m = chl_c->fx_flags & ECHO_FLAG_MODE_MASK;
        const int base_open = (chl_c->chorus_mode != 0u && chl_c->chorus_amt > 0u);
        int any_ch = 0;
        ch_mask = chl_c->chorus_mask;
        for (i = 0; i < NTRK; i++) {
            const int use_lk_ch = (tp->trk[i].inst != MACH_JUNO) && (trk_lk[i][SQLP_CHORUS] <= 1u);
            const f32 to = use_lk_ch
                               ? (trk_lk[i][SQLP_CHORUS] ? 1.0f : 0.0f)
                               : ((base_open && ((ch_mask >> i) & 1u)) ? 1.0f : 0.0f);
            ch_g0[i] = ch_g1[i];
            ch_g1[i] = to > ch_g0[i] ? minf(ch_g0[i] + 0.0625f, 1.0f) : maxf(ch_g0[i] - 0.0625f, to);
            if (ch_g0[i] > 0.0f || ch_g1[i] > 0.0f) any_ch = 1;
        }
        {
            uint8_t eff_cm = chl_c->chorus_mode ? chl_c->chorus_mode : (any_ch ? 1u : 0u);
            uint8_t eff_ca = chl_c->chorus_amt > 0u ? chl_c->chorus_amt : (any_ch ? 70u : 0u);
            *ch_cost = fx_chorus_ready(eff_cm, (f32)eff_ca * 0.01f);
            ch_open = (uint8_t)(any_ch || base_open);
        }
        {                                        /* STOP lets the echo ring out: no key down, the sequencer standing */
            int down = seq_playing();
            for (i = 0; i < NVOICE; i++) down |= voices[i].stage && voices[i].gate;
            fx_echo_idle(!down);
        }
        *ec_cost = fx_echo_ready(ec_m, (chl_c->fx_flags & ECHO_FLAG_FREE) != 0u,
                                 chl_c->echo_time, chl_c->echo_fb, chl_c->echo_tone,
                                 chl_c->echo_wow_pp & 0x7Fu, bpm);
        ec_open = (uint8_t)(ec_m != ECHO_OFF);
    }
}

static void block_juno_next(const SeqPat *tp, uint32_t active_mask, const int8_t jlead[NTRK], f32 sc_rv_g)
{
    uint32_t jvm[NTRK];
    int i;
    for (i = 0; i < NTRK; i++) jvm[i] = 0u;
    for (i = 0; i < NVOICE; i++)
        if ((active_mask >> i & 1u) && vj_tab[i].drum == 3u) {
            int jt = voices[i].trk & 7;
            jvm[jt] |= 1u << i;
            juno_seen |= (uint8_t)(1u << jt);
        }
    jpend = 0u;
    for (i = 0; i < NTRK; i++) {
        if (!(juno_seen >> i & 1u)) continue;
        if (jvm[i] || juno_ringing(i)) {
            juno_ready(i, &tp->trk[i], jvm[i], jlead[i], sc_rv_g);
            jpend |= 1u << i;
        }
    }
}

static __attribute__((noinline)) SMALL void block_metronome(f32 *L, f32 *R)
{
    int n;
    for (n = 0; n < CTRL; n++) {
        f32 c;
        click_lp += (noise_s(&click_rng) - click_lp) * 0.2f;
        c = (tsin(click_ph) + 0.22f * click_pe * tsin(click_ph2) + 0.5f * click_pe * click_lp) * click_env * click_amp;
        click_ph += click_f * (1.0f + 1.3f * click_pe) * ISR;
        if (click_ph >= 1.0f) click_ph -= 1.0f;
        click_ph2 += click_f * 2.76f * ISR;
        if (click_ph2 >= 1.0f) click_ph2 -= 1.0f;
        click_pe *= 0.9972f;
        click_env *= 0.99925f;
        L[n] += c;
        R[n] += c;
    }
}

static void block(f32 *L, f32 *R)
{
    const SeqPat *tp;
    f32 dt = (f32)CTRL * ISR, bpm, dticks, kg, kslide, peak = 0.0f;
    static f32 kslide_c, kslide_bpm_c = -1.0f;
    int i, n;
    uint32_t active_mask = 0u;
    int active_cnt = 0, has_dtsmp = 0, rv_cost, ch_cost, ec_cost;
    int8_t jlead[NTRK];

    if (clock_fn) stg_from = clock_fn();
    blkno++;
    bpm = (f32)iclamp(st.glo[0], 40, 240);
    dticks = bpm * (96.0f / 60.0f) * dt;
    beat_out = fractf(beat_out + dticks * (1.0f / 96.0f));
    blk_time = run_time;
    run_time += dt;

    if (bpm != kslide_bpm_c) {
        kslide_bpm_c = bpm;
        kslide_c = onepole_k(0.020f, SR / (f32)CTRL); /* authentic Roland TB-303 20 ms RC tau (~58 ms full slide!) */
    }
    kslide = kslide_c;

    for (i = 0; i < NVOICE; i++) {
        if (!voices[i].stage || sq_drum_cut[i]) jnew_ttl[i] = 0u;
        else if (jnew_ttl[i]) jnew_ttl[i]--;
    }

    while (ev_r != ev_w) {
        uint32_t e = evq[ev_r];
        ev_r = (ev_r + 1u) & 63u;
        handle(e);
    }

    free_tick(dticks);
    arp_tick(&st.ip[cur_i], dticks);
    kg = st.keys[2] ? onepole_k(0.004f * exp2fx((f32)st.keys[2] * 0.08f), SR / (f32)CTRL) : 1.0f;

    block_transport(bpm);
    stage_done(H1_ST_NOTES);

    tp = trk_pat();
    for (i = 0; i < NTRK; i++)
        H1_FAR(track_touch)(i, &tp->trk[i], bpm);
    blk = trun[st.active_trk & 7u].b;

    /* Proactive CPU guard check (only engage gentle fast_rel right below SHED_AT so normal 75-84% grooves never chop tails) */
    {
        int nact = 0;
        for (i = 0; i < NVOICE; i++) {
            if (voices[i].stage) {
                nact++;
                if (PART_INST(voices[i].part) == MACH_DT_SMP) has_dtsmp = 1;
            }
        }
        fast_rel = (nact > vcap) || (load_s > 85.5f);
    }

    dr_block_begin(CTRL);
#if JUNO_OSC_B
    juno_osc(opt[OPT_JOSC]);
#endif
    {                                            /* each JUNO track's newest voice, and whether a key is down */
        uint32_t down = 0u;
        for (i = 0; i < NTRK; i++) jlead[i] = -1;
        for (n = 0; n < NVOICE; n++)
            if (voices[n].stage && PART_INST(voices[n].part) == MACH_JUNO) {
                i = voices[n].trk & 7;
                if (voices[n].gate) down |= 1u << i;
                if (jlead[i] < 0 || voices[n].stamp > voices[jlead[i]].stamp) jlead[i] = (int8_t)n;
            }
        for (i = 0; i < NTRK; i++) if (jlead[i] >= 0) { juno_seen |= (uint8_t)(1u << i); juno_keys(i, (int)(down >> i & 1u)); }
    }
    /* Core-0 voice job preparation + ADPCM/SCW SRAM prefetch (BEFORE c2_run!) */
    if (has_dtsmp) dtsmp_begin_block();
    stab_begin_block();
    for (i = 0; i < NVOICE; i++) {
        int t = voices[i].trk & 7;
        if (!voices[i].stage) continue;
        {                                        /* (a struct's = is a call of memcpy, in the flash) */
            typedef char blk_4b_chk[(sizeof(Blk) % 4u == 0u) ? 1 : -1];
            typedef uint32_t __attribute__((__may_alias__)) u32_a;
            const u32_a *a = (const u32_a *)&trun[t].b;
            u32_a *b = (u32_a *)&vblk[i];
            uint32_t q;
            (void)sizeof(blk_4b_chk);
            for (q = 0; q < sizeof(Blk) / 4u; q++) b[q] = a[q];
        }
        H1_FAR(voice_ready)(i, &tp->trk[t], jlead[t] == i, kg, kslide, dt);
        active_mask |= 1u << i;
        active_cnt++;
    }

    for (i = 0; i < NTRK; i++)
        if (jlead[i] >= 0) H1_FAR(juno_lfo)(i);
    block_syn_fx_prep(tp, bpm, &rv_cost, &ch_cost, &ec_cost);
    stage_done(H1_ST_TRACKS);

    /* Core 0 + Core 2 LPT Dispatch (bit-identical on 1 core vs 2 cores!):
     * c2_run..c2_wait is a synchronous fork-join barrier (~14.5 us on AC701N), so w0 starts at Core 0's real
     * parallel-window ISR/XIP bias (7) plus true Flash XIP weights on pinned Core-0 voices, and we skip
     * dispatching tiny (<4%) jobs to Core 2 where IPC cost exceeds the parallel gain. */
#define CORE0_BASE_COST 4
    if (active_mask | jpend | (uint32_t)rv_cost | (uint32_t)ch_cost | (uint32_t)ec_cost) {
        if (c2_run && active_cnt + (jpend != 0u) + (rv_cost != 0) + (ch_cost != 0) + (ec_cost != 0) >= 2) {
            uint8_t vidx[NVOICE + 4], vcost[NVOICE + 4];         /* (JUNO 16.., SPACE 24, Chorus 25, Echo 26) */
            uint32_t mine = 0u, other = 0u;
            int nv = 0, k, w0 = CORE0_BASE_COST, w2 = 0, on2;
            for (i = 0; i <= NVOICE + 3; i++) {
                if (i == NVOICE ? jpend != 0u : i == NVOICE + 1 ? rv_cost != 0 : i == NVOICE + 2 ? ch_cost != 0 : i == NVOICE + 3 ? ec_cost != 0 : (int)(active_mask >> i & 1u)) {
                    int in = i >= NVOICE ? MACH_JUNO : PART_INST(voices[i].part);
                    uint8_t c = i == NVOICE ? jpend_cost() : i == NVOICE + 1 ? (uint8_t)rv_cost : i == NVOICE + 2 ? (uint8_t)ch_cost : i == NVOICE + 3 ? (uint8_t)ec_cost : voice_cost(in, voices[i].sample);
                    if (i < NVOICE && ((DR_IS(in) && dr_core0_voice(DR_PLACE(&voices[i]), in, voices[i].sample)) ||
                        (in == MACH_BASS && bass_core0(DR_PLACE(&voices[i]), voices[i].sample)) ||
                        (in == MACH_SYNTH && syn_core0(voices[i].sample)))) { mine |= 1u << i; w0 += c; continue; }
                    for (k = nv; k > 0 && vcost[k - 1] < c; k--) {
                        vidx[k] = vidx[k - 1]; vcost[k] = vcost[k - 1];
                    }
                    vidx[k] = (uint8_t)i; vcost[k] = c; nv++;
                }
            }
            for (k = 0; k < nv; k++) {
                const uint32_t b = vidx[k] == NVOICE ? jpend << 16 : vidx[k] == NVOICE + 1 ? 1u << 24 : vidx[k] == NVOICE + 2 ? 1u << 25 : vidx[k] == NVOICE + 3 ? 1u << 26 : 1u << vidx[k];
                if (w2 < w0) { other |= b; w2 += vcost[k]; }
                else         { mine  |= b; w0 += vcost[k]; }
            }
            if (other && w2 >= 4) {
                on2 = c2_run(voices_job, other);
                H1_FAR(voices_job)(mine);
                if (!on2 || c2_wait() != 0)
                    H1_FAR(voices_job)(other);
            } else {
                H1_FAR(voices_job)(mine | other);
            }
        } else {
            H1_FAR(voices_job)(active_mask | jpend << 16 | (rv_cost ? 1u << 24 : 0u) | (ch_cost ? 1u << 25 : 0u) | (ec_cost ? 1u << 26 : 0u));
        }
    }
    stage_done(H1_ST_VOICES);

    /* The voices onto the main bus, dry-drum bus (sc_dl/sc_dr), track sends, sidechain key, and 10-ch USB stems */
    for (n = 0; n < CTRL; n++) L[n] = R[n] = 0.0f;
    sc_take();
    {
        int on2 = 0;
        /* PUMP at 0: every track goes straight through the master effects, drums included.
         * PUMP up: drums cross (click-free, v_dbus) to a bus of their own that is never ducked. */
        const int sc_duck = sc.amount > 0.0f || fx_sc_mix() > 0.0f;
        const int need_tail = sc_rumble_amt > 0.0f || rmb_was_on || sc_duck || ((ec_open || rv_open) && (active_mask | jpend));
        const f32 *jbl[NTRK], *jbr[NTRK];
        if (sc_rumble_amt > 0.0f) for (n = 0; n < CTRL; n++) sck[n] = 0.0f;
        if (sc_duck || sc_sub_l != 0.0f || sc_sub_r != 0.0f)
            for (n = 0; n < CTRL; n++) sc_dl[n] = sc_dr[n] = 0.0f;
        sc_used = 0u;

        stem_ok[stem_w] = (uint8_t)stem_on;
        if (stem_on) {
            f32 *z = &stem_b[stem_w][0][0][0];
            for (n = 0; n < NSTEM * 2 * CTRL; n++) z[n] = 0.0f;
        }

        rv_open = (uint8_t)H1_FAR(rvb_open)();
        if (ch_open || chorus_fed) H1_FAR(fx_chorus_open)();
        if (ec_open || echo_fed)   H1_FAR(fx_echo_open)();
        {
            const f32 sc_rv_g = sc_duck ? fx_sc_gr() : 1.0f;
            f32 tpk[NTRK];
            if (jpend) {
                for (i = 0; i < NTRK; i++) {
                    if (jpend >> i & 1u) {
                        jbl[i] = juno_bus_out(i, 0);
                        jbr[i] = juno_bus_out(i, 1);
                    } else {
                        jbl[i] = jbr[i] = 0;
                    }
                }
            }
            /* the tail's job goes out with copies of what the sums below change; skip Core-2 IPC when idle/light! */
            fx_begin();
            if (need_tail) {
                tail_j.act = active_mask;
                tail_j.fresh = 0u;
                if (active_mask) {
                    for (i = 0; i < NVOICE; i++) if (!v_gain_ok[i]) tail_j.fresh |= 1u << i;
                }
                tail_j.tp = tp;
                tail_j.rv_g = sc_rv_g;
                tail_j.tail = (f32)seq_chain_live()->rumble_tail * 0.01f;
                tail_j.nj = 0u;
                if (jpend) {
                    for (i = 0; i < NTRK; i++)
                        if ((jpend >> i & 1u) && tail_j.nj < JUNO_BUS_SLOTS && jbl[i]) {
                            tail_j.jm[tail_j.nj] = jmx[i];
                            tail_j.jl[tail_j.nj] = jbl[i];
                            tail_j.jr[tail_j.nj++] = jbr[i];
                        }
                }
                tail_j.duck = (uint8_t)sc_duck;
                if (sc_duck) {
                    ScParams sc_run = sc;
                    sc_run.bpm = bpm;
                    sc_run.hit = seq_playing() ? sc_hit : sc_hit & 2u;       /* (stopped: a kick by hand, not a bass on T1) */
                    if (sc_run.hit || seq_playing()) sc_rest = 0u;
                    sc_run.rest = sc_rest;
                    sc_run.phase = -1.0f;
                    if (seq_playing() && sc.trig != PUMP_KICK) {
                        f32 beats = sc.trig == PUMP_EIGHTH ? 0.5f : sc.trig == PUMP_HALF ? 2.0f : 1.0f;
                        f32 ph0 = seq_cycle_phase(beats) - (bpm * (1.0f / 60.0f) * ISR) * (f32)CTRL / beats;
                        sc_run.phase = ph0 < 0.0f ? ph0 + 1.0f : ph0;
                    }
                    tail_j.sc = sc_run;
                }
                tail_j.hit = sc_hit != 0u;
                sc_hit = 0u;
                if (c2_run && (active_cnt + (jpend != 0u) >= 2))
                    on2 = c2_run(tail_job, 0u);
                if (!on2) H1_FAR(tail_job)(0u);
            } else {
                tail_j.rmb = 0u;
                sc_hit = 0u;
            }
            for (i = 0; i < NTRK; i++) tpk[i] = 0.0f;
            if (active_mask) {
                for (i = 0; i < NVOICE; i++)
                    if (active_mask >> i & 1u)
                        H1_FAR(voice_out)(i, sc_duck, tpk, L, R);
            }
            if (jpend) {
                for (i = 0; i < NTRK; i++)
                    if (jpend >> i & 1u) tpk[i] = maxf(tpk[i], H1_FAR(juno_mix)(i, jbl[i], jbr[i], L, R));
            }
            if (juno_seen || active_mask) block_juno_next(tp, active_mask, jlead, sc_rv_g);
            else jpend = 0u;
            for (i = 0; i < NTRK; i++) {
                f32 lv = trk_peak[i];
                f32 tgt = clampf(tpk[i] * 1.35f, 0.0f, 1.0f);
                lv += (tgt - lv) * (tgt > lv ? 0.65f : 0.09f);
                if (lv < 0.002f) lv = 0.0f;
                trk_peak[i] = lv;
            }
        }

        if (ch_cost) {                           /* Global Juno BBD Chorus: 100% wet pre-PUMP return into Synth bus! */
            H1_FAR(fx_chorus_mix)(L, R);
        }
        if (ec_cost) {                           /* Dual-Engine Global Echo: 100% wet pre-PUMP return into Synth bus! */
            H1_FAR(fx_echo_mix)(L, R);
        }
        if (rv_cost) {                           /* PUMP up: with the drums, past it. A tail that ducks is gone just where the chord lands */
            H1_FAR(rvb_mix)(sc_duck ? sc_dl : L, sc_duck ? sc_dr : R);
            if (sc_duck) sc_used = 1u;
        }
        if (active_mask || jpend || ch_cost || ec_cost || rv_cost ||
            sub_l != 0.0f || sub_r != 0.0f || sc_used || sc_sub_l != 0.0f || sc_sub_r != 0.0f) {
            peak = H1_FAR(bus_dc)(L, R);
        } else {
            sc_live = 0u;
            peak = 0.0f;
        }
        {
            f32 lv = level_out;
            lv += (peak - lv) * (peak > lv ? 0.5f : 0.02f);
            level_out = lv;
        }
        if (on2 && c2_wait() != 0) H1_FAR(tail_job)(0u);
        rmb_was_on = (uint8_t)((sc_rumble_amt > 0.0f) || (tail_j.rmb != 0u));
        stage_done(H1_ST_MIX);

        {
            if (sc_duck) H1_FAR(fx_sc_apply)(L, R);
            /* Dedicated 2 KB mono techno RUMBLE (always self-ducked under kick, band-limited 42..135 Hz) */
            {
                const SeqChain *chl = seq_chain_live();
                if (tail_j.rmb) H1_FAR(add_to)(L, R, rmb_out, rmb_out);
                if (sc_live) for (n = 0; n < CTRL; n++) { L[n] += sc_dl[n]; R[n] += sc_dr[n]; }
                /* Wave 1.2 Master GLUE (parallel RMS comp + SC HPF + unclipped warmth) + Master DC blocker */
                H1_FAR(fx_glue_block)(L, R, (f32)chl->master_glue * 0.01f, chl->glue_hpf);
                H1_FAR(mflt_block)(L, R);
            }
        }
    }

    if (punch_mask || fx_punch_active())
        fx_punch_block(L, R, punch_mask, bpm);

    if (click_env > 0.001f)
        block_metronome(L, R);
}

#ifdef H1_FUZZ
uint32_t h1_fuzz_nan;
static void (*raw_tap_fn)(const f32 *l, const f32 *r, int n);
void eng_test_raw_tap(void (*fn)(const f32 *l, const f32 *r, int n)) { raw_tap_fn = fn; }
#endif

H1_INL f32 limit(f32 x)
{
    f32 a = absf(x);
    if (!(a > 0.90f / MIX_UP))
        return a <= 0.90f / MIX_UP ? x : 0.0f;
    a = (0.90f + 0.10f * softclip((a * MIX_UP - 0.90f) * 10.0f)) * (1.0f / MIX_UP);
    return x < 0.0f ? -a : a;
}

static uint8_t gap;                              /* h1_render ran out of time: silence since */
#define LIM_T (0.88f / MIX_UP)
#define LIM_REL 0.024f
static f32 lim_g = 1.0f, lim_need = 1.0f;
static uint8_t lim_clr;
/* 32-pt smoothstep S-curve 3t^2 - 2t^3 in hot SRAM: eliminates block-edge gain-slope ticks (no pumping hold!) */
static const f32 LIM_S[CTRL] H1_HOT = {
    0.00286865f, 0.01123047f, 0.02471924f, 0.04296875f, 0.06561279f, 0.09228516f, 0.12261963f, 0.15625000f,
    0.19281006f, 0.23193359f, 0.27325439f, 0.31640625f, 0.36102295f, 0.40673828f, 0.45318604f, 0.50000000f,
    0.54681396f, 0.59326172f, 0.63897705f, 0.68359375f, 0.72674561f, 0.76806641f, 0.80718994f, 0.84375000f,
    0.87738037f, 0.90771484f, 0.93438721f, 0.95703125f, 0.97528076f, 0.98876953f, 0.99713135f, 1.00000000f,
};

H1_INL f32 lim_peak(const f32 *l, const f32 *r)
{
    f32 p = 0.0f;
    int i;
    for (i = 0; i < CTRL; i++) {
        f32 a = absf(l[i]), b = absf(r[i]);
        if (a > p) p = a;
        if (b > p) p = b;
    }
    return p > LIM_T ? LIM_T / p : 1.0f;
}

/* Cold USB-stem limiter gain ramp split out of .c1_text lim_block() (Core 0 only, runs only when USB recording) */
static __attribute__((noinline)) SMALL void lim_stems(f32 g0, f32 dg)
{
    int k, i;
    for (k = 0; k < 2 * NSTEM; k++) {
        f32 *x = stem_b[stem_w ^ 1u][k >> 1][k & 1];
        for (i = 0; i < CTRL; i++) x[i] *= g0 + dg * LIM_S[i];
    }
}

static __attribute__((noinline)) H1_RAM_DSP void lim_block(f32 *L, f32 *R)
{
    static f32 NL[CTRL], NR[CTRL];
    f32 need_now = lim_need, g0 = lim_g, g1, dg;
    int i;
    if (lim_clr) {
        for (i = 0; i < CTRL; i++) NL[i] = NR[i] = 0.0f;
        lim_clr = 0u;
    }
    for (i = 0; i < CTRL; i++) { L[i] = NL[i]; R[i] = NR[i]; }
    stem_w ^= 1u;
    H1_FAR(block)(NL, NR);
#ifdef H1_FUZZ
    if (raw_tap_fn) raw_tap_fn(NL, NR, CTRL);
#endif
    lim_need = lim_peak(NL, NR);
    g1 = g0 + (1.0f - g0) * LIM_REL;
    if (g1 > need_now) g1 = need_now;
    if (g1 > lim_need) g1 = lim_need;
    if (g1 > 0.99999f && g0 > 0.99999f) { lim_g = 1.0f; return; }
    dg = g1 - g0;
    if (stem_ok[stem_w ^ 1u]) H1_FAR(lim_stems)(g0, dg);
    for (i = 0; i < CTRL; i++) { f32 g = g0 + dg * LIM_S[i]; L[i] *= g; R[i] *= g; }
    lim_g = g1;
}
#ifdef H1_FUZZ
f32 eng_test_lim_g(void) { return lim_g; }
#endif

static volatile uint32_t quiet_n, novoice_n;
SMALL int eng_silent(void)
{
    return !eng_voices() && (quiet_n > (uint32_t)(SR * 0.5f) / CTRL || novoice_n > (uint32_t)(SR * ((rvb_rings() || fx_echo_rings()) ? 20.0f : 6.0f)) / CTRL);   /* (SPACE/ECHO tails first) */
}

static APART void stems_out(uint32_t at, uint32_t pos, uint32_t take)
{
    const f32 (*b)[2][CTRL] = stem_b[stem_w ^ 1u];
    uint32_t run = 0, i;
    int16_t *u = 0;
    if (!stem_ok[stem_w ^ 1u]) return;
    for (i = 0; i < take; i++, run--, u += stem_stride) {
        int k;
        if (!run && !(u = stem_get(at + i, &run))) return;
        for (k = 0; k < 2 * NSTEM; k++) {
            f32 x = b[k >> 1][k & 1][pos + i] * (MIX_UP * 32112.0f);
            if (!(x > -32767.0f)) x = x <= -32767.0f ? -32767.0f : 0.0f;
            else if (x > 32767.0f) x = 32767.0f;
            u[k] = (int16_t)(x < 0.0f ? x - 0.5f : x + 0.5f);
        }
    }
}

static int (*late_fn)(void);
SMALL void eng_late_fn(int (*late)(void)) { late_fn = late; }

/* No time for this block: what sounded last fades away (1 ms) */
static APART void gap_block(f32 *L, f32 *R)
{
    static f32 gl, gr;
    f32 *z = &stem_b[stem_w ^ 1u][0][0][0];
    int i;
    if (!gap) { gl = L[CTRL - 1]; gr = R[CTRL - 1]; }
    gap = 1u;
    for (i = 0; i < CTRL; i++) { L[i] = gl *= 0.90f; R[i] = gr *= 0.90f; }
    if (absf(gl) < 1.0e-6f) gl = 0.0f;
    if (absf(gr) < 1.0e-6f) gr = 0.0f;
    if (stem_on) for (i = 0; i < NSTEM * 2 * CTRL; i++) z[i] = 0.0f;
}

__attribute__((noinline)) H1_RAM_DSP void eng_render(int32_t *lr, uint32_t n)
{
    static f32 L[CTRL], R[CTRL];
    static uint32_t have, pos;
    uint32_t at = 0, run;
    stem_on = stem_get && stem_get(0, &run) != 0;
    while (n) {
        uint32_t take, i;
        if (!have) {
            f32 pk = 0.0f;
            if (late_fn && late_fn()) H1_FAR(gap_block)(L, R);
            else {
                lim_block(L, R);
                stage_done(H1_ST_FX);
                if (gap) {                       /* back again, faded in */
                    gap = 0u;
                    for (i = 0; i < CTRL; i++) { f32 g = (f32)(i + 1u) * (1.0f / (f32)CTRL); L[i] *= g; R[i] *= g; }
                }
            }
            have = CTRL;
            pos = 0;
            for (i = 0; i < CTRL; i++)
                pk = maxf(pk, maxf(absf(L[i]), absf(R[i])));
            quiet_n = pk < 1.5e-4f ? quiet_n + 1u : 0u;
            novoice_n = H1_FAR(eng_voices)() ? 0u : novoice_n + 1u;
        }
        take = have < n ? have : n;
        if (stem_on) H1_FAR(stems_out)(at, pos, take);
        at += take;
        for (i = 0; i < take; i++) {
#ifdef H1_FUZZ
            if (L[pos + i] != L[pos + i] || R[pos + i] != R[pos + i])
                h1_fuzz_nan++;
#endif
            lr[0] = (int32_t)(limit(L[pos + i]) * (8220835.0f * MIX_UP));
            lr[1] = (int32_t)(limit(R[pos + i]) * (8220835.0f * MIX_UP));
            lr += 2;
        }
        pos += take;
        have -= take;
        n -= take;
    }
}

SMALL void eng_init(uint32_t sample_rate)
{
    int i;
    if (sample_rate) {
        SR = (f32)sample_rate;
        ISR = 1.0f / SR;
    }
    cut_kr = onepole_k(0.010f * 3.249f, SR / (f32)CTRL);
    dsp_init();
    fx_init(SR);
    rvb_init();
    fx_echo_init(SR);
    for (i = 0; i < NTRK; i++) trk_peak[i] = 0.0f;
    note_trk = -1;
    locks_off();
    view_pat = 0;
    sc_hit = sc_rest = 0u;
    sc_sub_l = sc_sub_r = 0.0f;
    sc.amount = 0.0f; sc.trig = PUMP_KICK; sc.length = 0.60f; sc.shape = 1u;
    punch_mask = 0;
    mfx_set = mfx_open = 0;
    for (i = 0; i < NVOICE; i++) {
        uint8_t *p = (uint8_t *)&voices[i];
        uint32_t k;
        for (k = 0; k < sizeof(Voice); k++) p[k] = 0;
        voices[i].idx = (uint8_t)i;
        sq_gate[i] = 0u;
        sq_drum_cut[i] = 0u;
        jnew_ttl[i] = 0u;
        v_gain_ok[i] = 0u;
        v_lk_ok[i] = 0u;
        v_dbus[i] = 0.0f;
        eng_vside_slot[i] = -1;
        vside_tail[i] = 0.0f;
    }
    ch_open = ch_mask = ec_open = 0u;
    for (i = 0; i < NTRK; i++) ch_g0[i] = ch_g1[i] = 0.0f;
    for (i = 0; i < NTRK; i++) poly_pan_idx[i] = 0u;
    sc_rumble_amt = 0.0f;
    sq_was = sq_paused = 0;
    for (i = 0; i < SQ_NTRK; i++) { sq_prev_note[i] = 0u; midi_trk_act[i] = 0u; }
    for (i = 0; i < MIDI_OUT_SLOTS; i++) midi_slots[i].active = 0u;
    live_midi_n = 0u;
    midi_pat_was = 0xFFu;
    midi_cc_reset(-1);
    seq_init();
    seq_set_clk_fn(seq_clk_out);
    {
        uint8_t *p = (uint8_t *)trun;
        uint32_t k;
        for (k = 0; k < sizeof trun; k++) p[k] = 0;
    }
    dr_init();
    juno_init(SR);
    syn_init();
    lim_g = lim_need = 1.0f;
    lim_clr = 1u;
    { uint8_t *p = (uint8_t *)jmx; uint32_t k; for (k = 0; k < (uint32_t)sizeof(jmx); k++) p[k] = 0u; }
    roll_eng_trk = -1; roll_eng_arm = 0u; roll_eng_was_play = 0u; roll_eng_frames = 0.0f;
    roll_eng_prev_rate = 2u; roll_eng_last_mt = 0u;
    for (i = 0; i < NTRK; i++) jg_ok[i] = 0u;
    jpend = 0u;
    juno_seen = 0u;
    rmb_was_on = 0u;
    cur_i = st.inst < NINST ? st.inst : 0;
    latched[0] = latched[1] = latched[2] = latched[3] = 0;
    latched_midi[0] = latched_midi[1] = latched_midi[2] = latched_midi[3] = 0;
    phys_down = nheld = ndown = arp_ncur = 0;
    arp_acc = 1e9f;
    free_on = 0;
    click_at = -1;
    ev_r = ev_w;
    vcap = NVOICE;
    jcap = JUNO_ALL_VOICES;
    load_s = 0.0f;
    load_t = 0u;
    load_rest = 0u;
    load_over = 0u;
    jcap_ok_t = 0u;
    jcap_probe_t = 0u;
    jcap_backoff = 1u;
    jcap_latched = 0u;
}

SMALL void eng_snapshot(Vis *vis)
{
    int i;
    for (i = 0; i < NVOICE; i++) {
        const Voice *v = &voices[i];
        vis->v[i].on = v->stage != 0;
        vis->v[i].gate = v->gate;
        vis->v[i].note = v->note;
        vis->v[i].vel = v->vel;
        vis->v[i].seq = v->seq;
        vis->v[i].trk = v->trk & 7u;
        vis->v[i].sample = v->sample;
        vis->v[i].serial = v->serial;
        vis->v[i].pitch = v->pitch;
        vis->v[i].env = eng_voice_level(i);
        vis->v[i].age = v->age;
        vis->v[i].progress = (v->stage && PART_INST(v->part) == MACH_DT_SMP) ? dtsmp_voice_progress(v) : 0.0f;
    }
    for (i = 0; i < 4; i++)
        vis->k[i] = blk.k[i];
    vis->level = level_out;
    for (i = 0; i < NTRK; i++)
        vis->trk_lvl[i] = trk_peak[i];
    vis->lfo = lfo_out;
    vis->lfo_ph = lfo_ph_out;
    vis->beat = beat_out;
    vis->sc_gr = eng_sc_gr();
    vis->notes = note_count;
    vis->last_pitch = last_pitch;
    vis->hand = hand_count;
    vis->hand_pitch = hand_pitch;
    vis->scope = 0;
    vis->scope_pos = 0;
}

SMALL uint32_t eng_sounding_lo(void)
{
    uint32_t m = 0;
    int i, base = 53 + 12 * st.octave + opt[OPT_TRANS] - TRANS_MID;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate && !(voices[i].trk & VT_SEQ) && !(voices[i].flags & VF_DRUM_BUS)) {
            int k = (int)voices[i].note - base;
            if (k >= 0 && k < H1_NKEYS)
                m |= 1u << k;
        }
    return m;
}

SMALL uint32_t eng_voices(void)
{
    uint32_t n = 0;
    int i;
    for (i = 0; i < NVOICE; i++)
        n += voices[i].stage != 0;
    return n;
}
