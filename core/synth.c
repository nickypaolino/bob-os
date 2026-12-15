/* h1 - the engine: voices, envelopes, LFO, arpeggiator, the pattern sequencer's side (seq.c) and the
 * block loop that
 * calls the current instrument. Runs in the audio interrupt; the main loop talks to it through a
 * small lock-free queue (eng_post) and reads back plain floats for the picture. */
#include "internal.h"
#include "seq.h"
#include "dsp.h"

void fx_init(f32 sr);
void fx_block(f32 *l, f32 *r, const InstParams *ip, f32 bpm);

f32 sin_tab[SIN_N + 1];
H1State st;
Voice voices[NVOICE];
uint32_t eng_rng = 0x2F6E2B1u;

const InstDef *const insts[NINST] = {&inst_cozy, &inst_orbit, &inst_koi, &inst_haunt, &inst_tide,
                                     &inst_pip, &inst_bonk, &inst_urchin, &inst_acid, &inst_lava,
                                     &inst_knot, &inst_ink, &inst_turbo, &inst_tilt, &inst_slab,
                                     &inst_shrub};

/* Each algorithm against the rest, so that turning the encoder through the instruments is not a ride on
 * the volume: measured on the same phrase played on every one of them (the order is insts[]'s). */
static const f32 algo_gain[NINST][NALGO] = {           /* (0: an algorithm the instrument does not have) */
    /* COZY   */ {1.334f, 1.413f, 1.000f, 0.794f, 1.334f, 1.189f, 1.334f, 1.334f, 1.189f},
    /* ORBIT  */ {1.122f, 0.794f, 0.794f, 0.794f, 0.794f, 0.668f, 0.668f, 0.750f, 0.841f},
    /* KOI    */ {1.000f, 1.000f, 1.189f, 1.189f, 1.122f, 1.000f, 0.750f, 1.259f, 1.059f},
    /* HAUNT  */ {0.794f, 0.841f, 0.750f, 1.679f, 0.668f, 1.413f, 1.000f, 1.000f, 0.891f},
    /* TIDE   */ {1.000f, 1.000f, 1.334f, 1.259f, 0.891f, 1.334f, 1.259f, 0.841f, 0.944f},
    /* PIP    */ {0.841f, 1.000f, 1.000f, 1.000f, 0.841f, 1.585f, 1.000f, 1.000f, 0.944f},
    /* BONK   */ {0.794f, 1.000f, 1.000f, 1.000f, 0.668f, 0.891f, 0.891f, 1.000f, 0.794f},
    /* URCHIN */ {0.944f, 0.944f, 0.891f, 0.944f, 0.841f, 0.891f, 1.000f, 0.944f, 0.891f},
    /* ACID   */ {1.059f, 1.059f, 0.750f, 0.708f, 0.841f, 0.944f, 1.259f, 0.750f, 0.708f},
    /* LAVA   */ {0.841f, 0.794f, 1.000f, 0.891f, 1.000f, 0.891f, 1.496f, 1.000f, 1.426f},
    /* KNOT   */ {1.000f, 0.891f, 1.000f, 0.668f, 0.841f, 1.259f, 0.841f, 0.841f, 0.944f},
    /* INK    */ {1.122f, 0.750f, 1.000f, 0.944f, 1.000f, 1.000f, 1.000f, 0.841f, 0.891f},
    /* TURBO  */ {1.189f, 1.000f, 1.000f, 1.189f, 1.059f, 1.000f, 1.259f, 1.000f, 0.944f},
    /* TILT   */ {0.750f, 0.841f, 0.750f, 0.750f, 1.059f, 1.000f, 1.189f, 0.447f, 0.562f},
    /* SLAB   */ {1.059f, 1.059f, 1.059f, 0.944f, 1.000f, 1.000f, 1.189f, 1.059f, 1.122f},
    /* SHRUB  */ {1.493f, 1.750f, 1.445f, 1.413f, 1.059f, 0.931f, 1.163f, 1.477f, 1.905f},
};

static f32 SR = 44100.0f, ISR = 1.0f / 44100.0f;
static const InstDef *cur;
static int cur_i;
static Blk blk;                                  /* the numbers of the instrument in hand, for the picture */

/* What the engine keeps for each instrument while it sounds. The sequencer's tracks on other instruments
 * go on sounding beside the one in hand, so every one of them needs its own eased
 * knobs, LFO and envelope rates. */
typedef struct Lfo {
    f32 ph, sh, drift, out, cycle_pos;
    uint8_t init, active, mode_was;
} Lfo;
typedef struct ModSmooth {
    f32 kmod[4], bend;
    uint8_t init;
} ModSmooth;
typedef struct Mod {                             /* what the LFO and ENV pages make of a control block */
    f32 kmod[4];                                 /* what the LFOs add to each knob */
    f32 vol, panmod, bend, lfo, lfo2;
    f32 att, kd, sus, kr;                        /* the envelope's rates */
    f32 matt, mdec, menv_amt;                    /* mod envelope rates & amount */
    int8_t menv_dest;                            /* 0=OFF, 1..4=K1..K4, 5=PITCH */
} Mod;
typedef struct IRun {
    Blk b;                                       /* its numbers for this control block */
    f32 knob_s[4];                               /* the knobs of the algorithm in hand, eased */
    Mod m;
    Lfo lf, lf2;                                 /* its own LFOs, while it is not the one in hand */
    ModSmooth ms;
    f32 ig;                                      /* its own volume (INST_VOL) as a gain, eased: what the mix takes of it */
    f32 last_pitch;
    uint32_t at;                                 /* the control block b is for */
    uint32_t adv;                                /* the control block its own clocks last moved in */
    uint16_t linger;                             /* control blocks its post still runs after its last voice */
    uint8_t owner;                               /* the part its block() was last called for */
    uint8_t retrig;                              /* key sync / 1-shot LFO retrig pending in this block */
} IRun;
#define LINGER 400                               /* 0.3 s */
static IRun ir[NINST];
static uint32_t blkno = 16;
static Lfo lfo_live, lfo2_live;                  /* the LFOs of the instrument in hand: one clock across instruments */
static ModSmooth lfo_live_ms;
static uint32_t lfo_rng = 0x1F0C1F0Cu, lfo2_rng = 0x5A3C961Bu;
static f32 run_time;
static uint32_t stamp_ctr;
static f32 last_pitch = 60.0f;
static volatile uint32_t note_count, hand_count;
static volatile f32 hand_pitch;
static volatile f32 level_out;
static volatile f32 lfo_out, lfo2_out, lfo_ph_out[2];
static volatile f32 beat_out;

static f32 scope[SCOPE_N];
static volatile uint32_t scope_w;

/* ---- the queue from the main loop ------------------------------------------------------ */
#define EVQ_N 128u
static volatile uint32_t evq[EVQ_N];
static volatile uint32_t ev_w, ev_r;

static SMALL void post(uint32_t e)
{
    uint32_t w = ev_w, nx = (w + 1u) & (EVQ_N - 1u);
    if (nx == ev_r)
        return;                                  /* full: drop (128 events inside one block) */
    evq[w] = e;
    __asm__ volatile("" ::: "memory");
    ev_w = nx;
}
void eng_post(int type, int a) { post(((uint32_t)type << 8) | ((uint32_t)a & 255u)); }
void sq_post(int op, int a, int b, int c)
{
    post(((uint32_t)op << 8) | ((uint32_t)a & 255u) | ((uint32_t)b & 255u) << 16 | ((uint32_t)c & 255u) << 24);
}
/* bits 16..22 velocity, bit 23 from_midi, bits 24..27 trk (0..7 or 0xF = active track) */
SMALL void eng_post_note_ch(int on, int note, int vel, int from_midi, int trk)
{
    post(((uint32_t)(on ? EV_NOTE_ON : EV_NOTE_OFF) << 8) | ((uint32_t)note & 127u) |
         ((uint32_t)(on ? iclamp(vel, 1, 127) : 0) << 16) | (from_midi ? 1u << 23 : 0u) |
         (((uint32_t)trk & 15u) << 24));
}
SMALL void eng_post_note(int on, int note, int vel, int from_midi)
{
    eng_post_note_ch(on, note, vel, from_midi, 15);
}
SMALL void eng_post_midi_cc(int cc, int val, int trk)
{
    post(((uint32_t)EV_MIDI_CC << 8) | ((uint32_t)cc & 127u) |
         (((uint32_t)val & 127u) << 16) | (((uint32_t)trk & 15u) << 24));
}
SMALL void eng_post_midi_pc(int prog, int from_midi, int trk)
{
    post(((uint32_t)EV_MIDI_PC << 8) | ((uint32_t)prog & 127u) |
         (((uint32_t)(from_midi & 1)) << 16) | (((uint32_t)trk & 15u) << 24));
}
SMALL void eng_post_midi_at(int val, int trk)
{
    post(((uint32_t)EV_MIDI_AT << 8) | ((uint32_t)val & 127u) | (((uint32_t)trk & 15u) << 24));
}
SMALL void eng_post_midi_clk(uint8_t status, uint16_t dt_q)
{
    post(((uint32_t)EV_MIDI_CLK << 8) | (uint32_t)status | ((uint32_t)dt_q << 16));
}
SMALL void eng_layout_changed(void)
{
    eng_post(EV_RELEASE_MIDI, 1);
}
SMALL void eng_bush_release_held(void)
{
    eng_post(EV_RELEASE_MIDI + 1, 0);
}
uint32_t eng_voice_lock_mask(int vi)
{
    return ((unsigned)vi < NVOICE && voices[vi].seq) ? sq_voice[vi].mask : 0u;
}

/* SHRUB-aligned GM Drum Map (35..59 <-> BONK/TILT lanes 0..11) */
static const uint8_t GM_DRUM_IN[25] = {
    0, 0, 1, 2, 3, 2, 4, 6, 4, 6, 5, 10, 5, 7, 11, 7, 11, 11, 9, 8, 11, 9, 11, 8, 11
};
static const uint8_t GM_DRUM_OUT[12] = {36, 37, 38, 39, 41, 45, 42, 48, 54, 56, 46, 49};

static int bonk_gm_in(int note)
{
    if (note >= 35 && note <= 59)
        return 60 + (int)GM_DRUM_IN[note - 35];
    return note;
}
static int bonk_gm_out(int note)
{
    int lane = note % 12;
    if (lane < 0) lane += 12;
    return (int)GM_DRUM_OUT[lane];
}

/* ---- MIDI out: what is played on the keys, the arpeggiator and the sequencer, on channel 1 (or MIDI's
 * CHAN). Not what came in over MIDI (a computer that sends a note in would hear it echoed back). ------ */
void (*eng_midi_fn)(uint8_t status, uint8_t d1, uint8_t d2);
SMALL void eng_mout3(uint8_t status, uint8_t d1, uint8_t d2)
{
    void (*fn)(uint8_t, uint8_t, uint8_t) = eng_midi_fn;
    if (fn) {
        uint8_t ch = opt[OPT_CHAN] ? (uint8_t)((opt[OPT_CHAN] - 1u) & 15u)
                                   : (opt[OPT_MIDI_MODE] ? (uint8_t)(sq_sel() & 15u) : 0u);
        fn((uint8_t)(status | ch), d1, d2);
    }
}
static SMALL void mout_ch(int on, int note, int vel, int trk)
{
    void (*fn)(uint8_t, uint8_t, uint8_t) = eng_midi_fn;
    if (fn && note >= 0 && note < 128) {
        int out_note = (opt[OPT_MAP] == 1 && sq_is_drum(trk)) ? bonk_gm_out(note) : note;
        uint8_t ch = (opt[OPT_MIDI_MODE] || !opt[OPT_CHAN])
                   ? (uint8_t)((trk >= 0 && trk < SQ_TRACKS ? trk : 0) & 15u)
                   : (uint8_t)((opt[OPT_CHAN] - 1u) & 15u);
        fn((uint8_t)((on ? 0x90u : 0x80u) | ch), (uint8_t)out_note, (uint8_t)(on ? iclamp(vel, 1, 127) : 0));
    }
}
static void mout(int on, int note, int vel) { mout_ch(on, note, vel, sq_sel()); }
static void mout_rt(uint8_t rt)
{
    void (*fn)(uint8_t, uint8_t, uint8_t) = eng_midi_fn;
    if (fn && opt[OPT_CLK] >= 2)
        fn(rt, 0u, 0u);
}

void dsp_init(void)
{
    int i;
    for (i = 0; i <= SIN_N; i++)
        sin_tab[i] = sin_turns((f32)i / (f32)SIN_N);
}

/* ---- scales --------------------------------------------------------------------------- */
static const uint16_t SCALE_MASK[] = {
    0xFFF,      /* CHROMA */
    0xAB5,      /* MAJOR   1 0 1 0 1 1 0 1 0 1 0 1 */
    0x5AD,      /* MINOR   1 0 1 1 0 1 0 1 1 0 1 0 */
    0x295,      /* PENTA   major pentatonic */
    0x4A9,      /* MINPENT minor pentatonic */
    0x4E9,      /* BLUES */
    0x6AD,      /* DORIAN */
    0x555,      /* WHOLE */
};

int scale_snap(int note)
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

/* ---- voices --------------------------------------------------------------------------- */
static uint8_t live_part(void) { return PART(cur_i, st.ip[cur_i].algo < NALGOS(cur_i) ? st.ip[cur_i].algo : 0); }
static SMALL const Blk *part_set(int part);

/* Velocity: louder, and brighter. The gain is a curve with about 20 dB between the softest note and the
 * hardest; the brightness is a low-pass on the voice (two poles, 12 dB an octave), wide open at 127, near
 * 6 kHz at 100, 2 kHz at 64 and 400 Hz at 1. The panel's keys play at 127, so they sound as they always
 * have, to the bit. */
static SMALL void vel_set(Voice *v, int vel)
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
    v->vamp = 0.1f + 0.9f * x * x;
    fc = 12000.0f * exp2fx((x - 1.0f) * 5.0f);
    v->vk = 1.0f - exp2fx(-H1_TAU * fc * ISR * 1.442695f);
}

/* A note starts, on a part: an instrument and one of its algorithms. A voice that last sounded another
 * instrument is emptied first: what an instrument keeps in a voice means nothing to the next. */
static SMALL const Blk *part_set(int part);
/* The CPU guard: the port says how much of each block's time the sound took (h1_load). Kept over ~88 % for
 * a moment, fewer voices may sound at once (a new note takes over the oldest, and what is letting go dies
 * away quicker); back under 60 %, they come back one at a time. Four instruments at once could
 * take more than the block and crackle (#66). Without a port that tells it, it never steps in. */
volatile f32 eng_bend, eng_wheel;
static f32 midi_at_tgt, midi_at_s;
static f32 clk_ext_bpm, clk_ext_phase, clk_tx_acc;
f32 eng_ext_bpm(void) { return clk_ext_bpm; }
static uint32_t clk_ext_age;
static int clk_tx_was_playing;
static f32 att_tab[101], kd_tab[101], kr_tab[101], matt_tab[101], mdec_tab[101];
static volatile int vcap = 12;
static int fast_rel, dense_rel;
static f32 load_s;
static uint32_t load_t;
int eng_vcap_max(void) { return opt[OPT_LAYOUT] ? NVOICE : 12; }
void eng_load(int pct)
{
    int vmax = eng_vcap_max();
    load_s += ((f32)iclamp(pct, 0, 400) - load_s) * 0.05f;
    if (++load_t < 48u)
        return;
    load_t = 0;
    if (load_s > 110.0f && vcap > 3)
        vcap = imax(3, vcap - 2);
    else if (load_s > 88.0f && vcap > 3)
        vcap--;
    else if (load_s < 40.0f && vcap < vmax)
        vcap = imin(vmax, vcap + 2);
    else if (load_s < 60.0f && vcap < vmax)
        vcap++;
    if (vcap > vmax)
        vcap = vmax;
}
int eng_vcap(void) { return vcap; }
static int voice_key(const Voice *v);
static void lfo_retrig(Lfo *lf, uint8_t c0, uint32_t *rng)
{
    int mode = lfo_cfg_mode(c0);
    if (!mode)
        return;
    lf->init = 1;
    lf->active = 1;
    lf->mode_was = (uint8_t)mode;
    lf->ph = 0.0f;
    lf->cycle_pos = 0.0f;
    lf->sh = rng_s(rng);
    if (lf->sh == 0.0f)
        lf->sh = 0.5f;
}

static struct { Lfo was, now, was2, now2; ModSmooth ms_was, ms_now; uint32_t at; } sql[SQ_TRACKS];
static SMALL const Blk *sq_set(int part, int vi);
static SqVoice sq_next;                         /* what the voice about to start carries: eng_sq_on */
/* the oldest sounding voice that is held (gated 1) or let go (0); same: only those of sq_next's track */
static SMALL Voice *voice_oldest(int gated, int same)
{
    Voice *v = 0;
    uint32_t best = 0xFFFFFFFFu;
    int i;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && (voices[i].gate != 0) == gated && (!same || sq_voice[i].trk == sq_next.trk) &&
            voices[i].stamp < best) {
            best = voices[i].stamp;
            v = &voices[i];
        }
    return v;
}
static SMALL void voice_on_part(int note, int part, int seq, int vel)
{
    Voice *v = 0;
    const Blk *b;
    f32 was;
    int i, j, g, inst = PART_INST(part);
    if (note < 0 || note > 127)
        return;
    for (i = 0; i < NVOICE && !v; i++)
        if (voices[i].stage && voices[i].gate && voices[i].note == note && voices[i].part == part &&
            sq_voice[i].trk == sq_next.trk)
            v = &voices[i];
    for (i = j = g = 0; i < NVOICE; i++) {
        j += voices[i].stage != 0;
        g += voices[i].stage && voices[i].gate;
    }
    /* One voice per track (a melodic sequencer track, as on the Digitakt): a new trig takes over the track's
     * own let-go voice before a free one, so its tail is choked (declicked, below) and the track never
     * spreads over the other tracks' voices. A chord's notes are all held, so they still take free ones.
     * On drum tracks: closed hat (6) chokes open hat (10), and a repeated drum reuses its own let-go voice. */
    if (!v && sq_next.trk) {
        if (seq && !sq_part_is_drum(part))
            v = voice_oldest(0, 1);
        else if (sq_part_is_drum(part)) {
            int dr = note % 12;
            for (i = 0; i < NVOICE; i++) {
                if (!voices[i].stage || sq_voice[i].trk != sq_next.trk)
                    continue;
                if (dr == 6 && (voices[i].note % 12) == 10) {
                    voices[i].gate = 0;
                    voices[i].stage = 4;
                    if (!v)
                        v = &voices[i];
                } else if (seq && voices[i].seq && !voices[i].gate && (voices[i].note % 12) == dr && !v)
                    v = &voices[i];
            }
        }
    }
    /* ELEKTRIK URCHIN (inst 7): cap at 4 concurrent voices; BUSH (inst 15): cap at 4 (3 when OSC B active)
     * whenever the global pool is busy (or OSC B is on) so drums never drop out while solo pads keep polyphony. */
    if (!v && (inst == 7 || (inst == 15 && (bush_osc_b_active() || j >= vcap - 4)))) {
        int cap = (inst == 15 && bush_osc_b_active()) ? 3 : 4;
        int uc = 0;
        Voice *u_rel = 0, *u_held = 0;
        for (i = 0; i < NVOICE; i++) {
            if (voices[i].stage && PART_INST(voices[i].part) == inst) {
                uc++;
                if (!voices[i].gate) {
                    if (!u_rel || voices[i].stamp < u_rel->stamp) u_rel = &voices[i];
                } else {
                    if (!u_held || voices[i].stamp < u_held->stamp) u_held = &voices[i];
                }
            }
        }
        if (uc >= cap)
            v = u_rel ? u_rel : u_held;
    }
    for (i = 0; i < NVOICE && !v && j < vcap; i++)     /* (past the CPU guard's cap: one is taken over instead) */
        if (!voices[i].stage)
            v = &voices[i];
    /* Taken over when none is free: reclaim the same track's oldest let-go voice FIRST so melodic chords
     * eat their own tails before stealing releasing drum cymbals/open-hats; then soft drum-steal guard;
     * then oldest let-go anywhere; then oldest held of same track; then global held (protecting Kick). */
    if (!v && g < vcap)
        v = voice_oldest(0, 1);
    if (!v && !sq_part_is_drum(part)) {
        uint32_t old = ~0u;
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage && !voices[i].gate && sq_part_is_drum(voices[i].part) && voices[i].stamp < old) {
                old = voices[i].stamp;
                v = &voices[i];
            }
    }
    if (!v && g < vcap)
        v = voice_oldest(0, 0);
    if (!v)
        v = voice_oldest(1, 1);
    if (!v) {
        /* Protect gated Kick drum (dr == 0) on global held-voice steal if any non-Kick held voice exists. */
        uint32_t best = 0xFFFFFFFFu;
        for (i = 0; i < NVOICE; i++) {
            if (!voices[i].stage || !voices[i].gate)
                continue;
            if (sq_part_is_drum(voices[i].part) && (voices[i].note % 12) == 0)
                continue;
            if (voices[i].stamp < best) {
                best = voices[i].stamp;
                v = &voices[i];
            }
        }
    }
    if (!v)
        v = voice_oldest(1, 0);
    /* Taken over while it still sounds: what it was last putting out is kept, and the new note starts from
     * there and lets go of the difference over a millisecond or two (the mix, in block()). Without that a
     * stolen voice jumps, and a fast run on eight voices crackles. */
    was = v->stage ? v->last : 0.0f;
    if (v->part && PART_INST(v->part) != inst) {
        uint32_t serial = v->serial;
        uint8_t idx = v->idx, *p = (uint8_t *)v;
        for (j = 0; j < (int)sizeof(Voice); j++)
            p[j] = 0;
        v->serial = serial;
        v->idx = idx;
    }
    v->last = was;
    v->declick = was != 0.0f;
    v->part = (uint8_t)part;
    v->seq = (uint8_t)seq;
    sq_voice[v - voices] = sq_next;
    vel_set(v, vel);
    v->target = (f32)note;
    if (inst == cur_i) {
        v->pitch = st.keys[2] ? last_pitch : (f32)note;
        last_pitch = (f32)note;
    } else                                       /* (a glide is from the instrument's own last note) */
        v->pitch = st.keys[2] && ir[inst].last_pitch > 0.0f ? ir[inst].last_pitch : (f32)note;
    ir[inst].last_pitch = (f32)note;
    v->note = (uint8_t)note;
    v->gate = 1;
    v->stage = 1;
    v->menv = 0.0f;
    v->mstage = 1;
    v->age = 0.0f;
    v->stamp = ++stamp_ctr;
    v->pan = clampf(((f32)note - 64.0f) * (1.0f / 40.0f), -0.45f, 0.45f);
    v->r1 = rng_f(&eng_rng);
    v->r2 = rng_f(&eng_rng);
    if (seq && sq_next.trk) {
        int t = (sq_next.trk - 1) & (SQ_TRACKS - 1);
        if (sql[t].at != blkno) {
            sql[t].was = sql[t].now;
            sql[t].was2 = sql[t].now2;
            sql[t].ms_was = sql[t].ms_now;
            sql[t].at = blkno;
        }
        lfo_retrig(&sql[t].was, st.lfo_cfg[inst][0], &lfo_rng);
        lfo_retrig(&sql[t].was2, st.lfo_cfg[inst][2], &lfo2_rng);
        b = sq_set(part, (int)(v - voices));
    } else {
        Lfo *lf1 = (inst == cur_i) ? &lfo_live : &ir[inst].lf;
        Lfo *lf2 = (inst == cur_i) ? &lfo2_live : &ir[inst].lf2;
        lfo_retrig(lf1, st.lfo_cfg[inst][0], inst == cur_i ? &eng_rng : &lfo_rng);
        lfo_retrig(lf2, st.lfo_cfg[inst][2], &lfo2_rng);
        ir[inst].retrig = 1;
        ir[inst].owner = 0;
        b = part_set(part);
    }
    insts[inst]->note(v, b);
    v->serial++;
    if (inst == cur_i) {
        note_count++;                            /* (the picture's count: the notes of the instrument it shows) */
        if (!seq) {
            hand_pitch = (f32)note;
            hand_count++;
        }
    }
}

static SMALL void voice_on(int note, int vel)
{
    sq_next.trk = (uint8_t)(sq_sel() + 1);
    sq_next.grp = 0;
    sq_next.mask = 0;
    sq_next.slide = 0;
    voice_on_part(note, live_part(), 0, vel);
    sq_next.trk = 0;
}

/* a note played by hand, or by the arpeggiator, ends: whatever algorithm it began on */
static SMALL void voice_off(int note)
{
    int i;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate && !voices[i].seq && voices[i].note == note && PART_INST(voices[i].part) == cur_i) {
            voices[i].gate = 0;
            voices[i].stage = 4;
        }
}

/* ---- arpeggiator ---------------------------------------------------------------------- */
static uint8_t held[16], held_vel[16];
static uint32_t direct[4];        /* notes sounding from a key without the ARP (route) */
static int nheld;
static int arp_i, arp_stepn;
static f32 arp_acc = 1e9f, arp_off;
static uint8_t arp_cur[16];
static int arp_ncur;
static int arp_was, arp_firing;
static const f32 RATE_TICKS[6] = {96.0f, 48.0f, 32.0f, 24.0f, 16.0f, 12.0f};

static SMALL void arp_take(int note, int on, int vel);  /* (the sequencer's live recording, below) */

static SMALL void arp_release(void)
{
    int i;
    for (i = 0; i < arp_ncur; i++) {
        voice_off(arp_cur[i]);
        mout(0, arp_cur[i], 0);
        arp_take(arp_cur[i], 0, 0);
    }
    arp_ncur = 0;
}

static SMALL void arp_play(int note, int vel)
{
    voice_on(note, vel);
    mout(1, note, vel);
    arp_take(note, 1, vel);
    arp_cur[arp_ncur++] = (uint8_t)note;
}

static SMALL void arp_fire(const InstParams *ip, f32 len)
{
    uint8_t s[16], sv[16];
    int n = nheld, i, j, range = iclamp(ip->arp[2], 1, 4), total, idx = 0, mode = ip->arp[0];
    f32 gate = (f32)ip->arp[3] * 0.01f;
    arp_release();
    if (!n)
        return;
    for (i = 0; i < n; i++) {
        s[i] = held[i];
        sv[i] = held_vel[i];
    }
    if (mode != 5)
        for (i = 1; i < n; i++) {                /* sort ascending */
            uint8_t x = s[i], xv = sv[i];
            for (j = i; j > 0 && s[j - 1] > x; j--) {
                s[j] = s[j - 1];
                sv[j] = sv[j - 1];
            }
            s[j] = x;
            sv[j] = xv;
        }
    total = n * range;
    if (mode == 6) {                             /* CHORD: everything held, octave walking */
        int oct = arp_i % range;
        for (i = 0; i < n; i++) {
            int note = s[i] + 12 * oct;
            if (note <= 127)
                arp_play(note, sv[i]);
        }
        arp_i++;
    } else {
        int note;
        switch (mode) {
        case 2: idx = total - 1 - (arp_i % total); break;
        case 3: {
            int period = total > 1 ? 2 * total - 2 : 1, p = arp_i % period;
            idx = p < total ? p : period - p;
            break;
        }
        case 4: idx = (int)(rng_next(&eng_rng) % (uint32_t)total); break;
        default: idx = arp_i % total; break;
        }
        arp_i++;
        note = s[idx % n] + 12 * (idx / n);
        if (note <= 127)
            arp_play(note, sv[idx % n]);
    }
    arp_off = gate >= 0.995f ? 1e9f : len * maxf(0.06f, gate);
}

static SMALL void unlatch(void);
static SMALL void arp_tick(const InstParams *ip, f32 dticks)
{
    f32 step, sw, len;
    if (ip->arp[0] == 0) {
        if (arp_was) {
            arp_release();
            arp_was = 0;
            nheld = 0;
            if (st.keys[3] == 2)
                unlatch();                       /* (HOLD ARP: what it held goes with the ARP) */
        }
        return;
    }
    arp_was = 1;
    if (arp_ncur) {
        arp_off -= dticks;
        if (arp_off <= 0.0f)
            arp_release();
    }
    if (!nheld) {
        arp_acc = 1e9f;
        arp_i = 0;
        return;
    }
    step = RATE_TICKS[ip->arp[1] < 6 ? ip->arp[1] : 3];
    sw = (f32)st.glo[1] * 0.01f * 0.34f;
    len = ((arp_stepn - 1) & 1) ? step * (1.0f - sw) : step * (1.0f + sw);
    arp_acc += dticks;
    if (arp_acc >= len) {
        if (arp_acc > 1e8f) {
            f32 phase = 0.0f;
            if (sq_playing() && step > 0.0f) {
                f32 mp = sq_mpos();
                phase = mp - step * (f32)ifloor(mp / step);
                if (phase > step * 0.5f)
                    phase = step * 0.5f;
            }
            arp_acc = phase;
            arp_stepn = 0;
        } else
            arp_acc -= len;
        arp_firing = 1;
        arp_fire(ip, (arp_stepn & 1) ? step * (1.0f - sw) : step * (1.0f + sw));
        arp_firing = 0;
        arp_stepn++;
    }
}

/* a note after the latch and the sequencer: to the arpeggiator when it runs, else to a voice (and out, unless
 * it came in over MIDI) */
static SMALL void route(int note, int on, int vel, int from_midi)
{
    int i;
    uint32_t bit = 1u << (note & 31);
    /* A note started straight (ARP off) is ended straight, whatever ARP has become since: the ARP turned on
     * while the key was down took its release into the held list, and the voice rang on (#56). */
    if (!on && ((direct[note >> 5 & 3] & bit) || st.ip[cur_i].arp[0] == 0)) {
        direct[note >> 5 & 3] &= ~bit;
        voice_off(note);
        if (!from_midi)
            mout(0, note, 0);
        if (st.ip[cur_i].arp[0] == 0)
            return;
    }
    if (st.ip[cur_i].arp[0] == 0) {
        voice_on(note, vel);
        direct[note >> 5 & 3] |= bit;
        if (!from_midi)
            mout(1, note, vel);
        return;
    }
    if (on) {
        for (i = 0; i < nheld; i++)
            if (held[i] == note) {
                held_vel[i] = (uint8_t)vel;
                return;
            }
        if (nheld < 16) {
            held_vel[nheld] = (uint8_t)vel;
            held[nheld++] = (uint8_t)note;
        }
    } else {
        for (i = 0; i < nheld; i++)
            if (held[i] == note) {
                for (; i + 1 < nheld; i++) {
                    held[i] = held[i + 1];
                    held_vel[i] = held_vel[i + 1];
                }
                nheld--;
                break;
            }
    }
}

/* ---- the sequencer's clock: bars, meters, grids -------------------------------------------- */
static const uint16_t METER_TICKS[5] = {384, 288, 480, 288, 336};      /* 4/4 3/4 5/4 6/8 7/8 */
static const uint8_t GRID_TICKS[3] = {48, 24, 12};                     /* 1/8 1/16 1/32 */

int seq_bar_ticks(void) { return METER_TICKS[st.seq[2] < 5 ? st.seq[2] : 0]; }
int seq_grid_ticks(void) { return GRID_TICKS[st.seq[4] < 3 ? st.seq[4] : 1]; }

int seq_accent(int tick)
{
    if (tick == 0)
        return 2;
    switch (st.seq[2]) {
    case 3: return tick == 144;                              /* 6/8: two groups of three */
    case 4: return tick == 96 || tick == 192;                /* 7/8: 2 + 2 + 3 */
    default: return tick % 96 == 0;
    }
}

static f32 click_env, click_ph, click_ph2, click_f, click_pe, click_lp, click_amp;
static f32 sub_l, sub_r;                         /* what is below hearing in the mix, to take off it */
#define SUB_K (H1_TAU * 18.0f * ISR)             /* 18 Hz */
static uint32_t click_rng = 0x7407C0DEu;
static int click_at = -1;
static f32 free_pos;                             /* the metronome's own bar, when nothing is running under it */
static int free_on;

/* ---- cues (internal.h): one at a time, a few segments each. A segment is a wave that slides from one
 * note to another while its level goes from one value to another; the noise takes its note as where it is
 * cut off. ------------------------------------------------------------------------------------------- */
enum { CW_SIN, CW_SQR, CW_SAW, CW_NOISE, CW_CHOP = 4, CW_VIB = 8, CW_END = 255 };
/* wave, from note, to note, hundredths of a second, level: from << 4 | to */
static const uint8_t CUES[] = {
    CW_SAW | CW_CHOP, 38, 38, 75, 0xEE, CW_SAW, 38, 33, 12, 0xE0, CW_END,                        /* TILT: the buzzer */
    CW_SQR, 72, 72, 6, 0x99, CW_SQR, 76, 76, 6, 0x99, CW_SQR, 79, 79, 6, 0x99,                   /* PIP: one up */
    CW_SQR, 84, 84, 6, 0x99, CW_SQR, 88, 88, 32, 0x90, CW_END,
    CW_SQR, 69, 76, 28, 0x66, CW_SQR, 76, 69, 28, 0x66, CW_SQR, 69, 76, 28, 0x66,                /* TURBO: the siren */
    CW_SQR, 76, 69, 28, 0x66, CW_SQR, 69, 76, 28, 0x64, CW_SQR, 76, 69, 44, 0x40, CW_END,
    CW_SIN | CW_VIB, 86, 74, 60, 0x4B, CW_SIN | CW_VIB, 74, 93, 130, 0xB0, CW_END,               /* ORBIT: the answer */
    CW_NOISE, 112, 86, 9, 0xF6, CW_SIN, 98, 98, 5, 0xA3, CW_SIN, 105, 105, 5, 0x92,              /* COZY: the pot */
    CW_SIN, 93, 93, 24, 0x80, CW_END,
    CW_SQR | CW_CHOP, 45, 43, 13, 0xCC, CW_SQR, 43, 43, 7, 0x00,                                 /* KOI: the frog */
    CW_SQR | CW_CHOP, 47, 44, 22, 0xD0, CW_END,
    CW_NOISE, 112, 98, 5, 0xB8, CW_NOISE, 74, 52, 60, 0xF9, CW_NOISE, 52, 40, 170, 0x90, CW_END, /* HAUNT: thunder */
};
#define CUE_AMP 0.3f
static const uint8_t *cue_p;                     /* the segment sounding, 0: none */
static uint32_t cue_n, cue_count, cue_rng = 0xC0E5EEDu;
static f32 cue_ph, cue_mod, cue_g, cue_lp;

static APART void cue_start(int i)
{
    const uint8_t *p = CUES;
    if (i >= NCUE)
        return;
    for (; i; i--) {
        while (*p != CW_END)
            p += 5;
        p++;
    }
    cue_p = p;
    cue_n = 0;
    cue_count++;
}
uint32_t eng_cues(void) { return cue_count; }

static APART void cue_block(f32 *L, f32 *R)
{
    const uint8_t *s = cue_p;
    f32 len = (f32)s[3] * 0.01f * SR, u = (f32)cue_n / len, note = (f32)s[1] + (f32)((int)s[2] - (int)s[1]) * u;
    f32 amp = ((f32)(s[4] >> 4) + (f32)((int)(s[4] & 15) - (int)(s[4] >> 4)) * u) * (CUE_AMP / 15.0f), inc, g = cue_g, ph = cue_ph, x;
    int n, wave = s[0] & 3;
    cue_mod = fractf(cue_mod + (s[0] & CW_VIB ? 9.0f : 32.0f) * (f32)CTRL * ISR);
    if (s[0] & CW_VIB)
        note += 1.5f * tsin(cue_mod);
    if ((s[0] & CW_CHOP) && cue_mod > 0.5f)
        amp *= 0.15f;
    inc = mtof(note) * ISR;
    if (wave == CW_NOISE) {                      /* (cut low, it is brought back up to be heard) */
        inc = minf(1.0f, H1_TAU * inc);
        amp *= minf(4.0f, rsqrtf(inc));
    }
    for (n = 0; n < CTRL; n++) {
        g += (amp - g) * 0.02f;                  /* (no step in level is a click) */
        if (wave == CW_NOISE) {
            cue_lp += (noise_s(&cue_rng) - cue_lp) * inc;
            x = cue_lp;
        } else {
            ph += inc;
            if (ph >= 1.0f) ph -= 1.0f;
            x = wave == CW_SIN ? tsin(ph) : (wave == CW_SQR ? (ph < 0.5f ? 0.6f : -0.6f) : ph * 1.4f - 0.7f);
        }
        x *= g;
        L[n] += x;
        R[n] += x;
    }
    cue_ph = ph;
    cue_g = g;
    cue_n += CTRL;
    if ((f32)cue_n >= len) {
        cue_n = 0;
        cue_p = s[5] == CW_END ? 0 : s + 5;
    }
}

/* ---- the metronome: a soft knock on the meter's beats, a little higher on the one ------------- */
static int click_mode(void) { return st.seq[5] < 3 ? st.seq[5] : CLICK_REC; }

static void click_run(f32 pos, int sound)
{
    int bt = seq_bar_ticks(), tick = (int)pos % bt, e = (int)pos / 24;
    if (e != click_at && sound && seq_accent(tick - tick % 24)) {
        click_env = 1.0f;
        click_pe = 1.0f;
        click_ph = click_ph2 = 0.0f;
        click_f = tick < 24 ? 392.0f : 294.0f;
        click_amp = tick < 24 ? 0.3f : 0.23f;
    }
    click_at = e;
}

/* With the ARP on, what the sequencer records is what the arpeggiator played, not the keys that were held */
static SMALL void arp_take(int note, int on, int vel)
{
    if (st.ip[cur_i].arp[0] && sq_recording())
        sq_note(note, on, vel);
}

/* ---- the pattern sequencer (seq.c): what it asks of the engine ---------------------------- */
int eng_live_part(void) { return live_part(); }
void eng_click_restart(void)
{
    click_at = -1;
    if (!arp_firing && !nheld)
        arp_acc = 1e9f;
}

/* the notes each track has sent out over MIDI and not yet let go of: kept apart from the voices, since a voice
 * taken over by another note (eight voices, eight tracks) would otherwise never send its note-off */
static uint32_t sq_mout[SQ_TRACKS][4];

SMALL void eng_sq_on(int note, int part, int vel, const SqVoice *sv)
{
    int t = sv->trk - 1;
    if (!part_ok((uint32_t)part) || note < 0 || note > 127)
        return;
    if (t >= 0 && t < SQ_TRACKS) {
        uint32_t bit = 1u << (note & 31);
        if (sq_mout[t][note >> 5] & bit)
            mout_ch(0, note, 0, t);              /* (sounded again: the last one let go first) */
        sq_mout[t][note >> 5] |= bit;
    }
    sq_next = *sv;
    voice_on_part(note, part, 1, vel);
    sq_next.trk = 0;
    sq_next.grp = 0;
    sq_next.mask = 0;
    sq_next.slide = 0;
    mout_ch(1, note, vel, t);
}

SMALL void eng_sq_off(int trk, int note)
{
    int i, t, n;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate && voices[i].seq && sq_voice[i].trk && (trk < 0 || sq_voice[i].trk == trk + 1) &&
            (note < 0 || voices[i].note == note)) {
            voices[i].gate = 0;
            voices[i].stage = 4;
        }
    for (t = 0; t < SQ_TRACKS; t++) {            /* MIDI: every note the track sent, whatever its voice became */
        if (trk >= 0 && t != trk)
            continue;
        for (n = note < 0 ? 0 : note & 127; n < (note < 0 ? 128 : (note & 127) + 1); n++)
            if (sq_mout[t][n >> 5] >> (n & 31) & 1u) {
                sq_mout[t][n >> 5] &= ~(1u << (n & 31));
                mout_ch(0, n, 0, t);
            }
    }
}

static SMALL void unlatch(void);
SMALL void eng_sq_select(int inst)                     /* another track in hand: at once, what sounds goes on */
{
    int i;
    if (inst == cur_i || inst < 0 || inst >= NINST)
        return;
    unlatch();
    nheld = 0;
    arp_release();
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate && !voices[i].seq) {
            voices[i].gate = 0;
            voices[i].stage = 4;
        }
    cur_i = inst;
    cur = insts[inst];
}

/* with nothing playing, the metronome keeps its own bar, if it is ON */
static SMALL void free_tick(f32 dticks)
{
    if (sq_playing() || click_mode() != CLICK_ON) {
        free_on = 0;
        return;
    }
    if (!free_on) {
        free_on = 1;
        free_pos = 0.0f;
        click_at = -1;
    } else {
        free_pos += dticks;
        if (free_pos >= (f32)seq_bar_ticks()) {
            free_pos -= (f32)seq_bar_ticks();
            click_at = -1;
        }
    }
    click_run(free_pos, 1);
}

/* ---- live notes: the latch, then the sequencer's recording, then route ------------------- */
static uint32_t latched[4];
static int phys_down;

static SMALL void eff_note(int note, int on, int vel, int from_midi)
{
    if (!st.ip[cur_i].arp[0] || !sq_recording())   /* (with the ARP on, what it plays is recorded) */
        sq_note(note, on, vel);
    route(note, on, vel, from_midi);
}

static uint32_t latched_midi[4];                 /* (which latched notes came in over MIDI: their note-off is not sent) */
static SMALL void unlatch(void)
{
    int n;
    for (n = 0; n < 128; n++)
        if (latched[n >> 5] & (1u << (n & 31)))
            eff_note(n, 0, 0, (int)(latched_midi[n >> 5] >> (n & 31) & 1u));
    latched[0] = latched[1] = latched[2] = latched[3] = 0;
    latched_midi[0] = latched_midi[1] = latched_midi[2] = latched_midi[3] = 0;
}

/* MIDI's sustain pedal (MIDI page, PEDAL): while it is down a key let go of goes on sounding, as if it
 * were still held; the pedal up lets them all go. (Before HOLD and the sequencer: a take records what
 * was heard.) */
static uint32_t sus_keep[4], sus_midi[4];
static int sus_on;
static SMALL void live_note(int note, int on, int vel, int from_midi);
static SMALL void sustain(int down)
{
    int n;
    sus_on = down;
    if (down)
        return;
    for (n = 0; n < 128; n++)
        if (sus_keep[n >> 5] & (1u << (n & 31))) {
            int fm = (int)(sus_midi[n >> 5] >> (n & 31) & 1u);
            sus_keep[n >> 5] &= ~(1u << (n & 31));
            sus_midi[n >> 5] &= ~(1u << (n & 31));
            live_note(n, 0, 0, fm);
        }
}

/* Multi-timbral external MIDI note on a specific track t != sq_sel() (never echoes back, never killed by sq_stop) */
static SMALL void midi_trk_note(int trk, int note, int on, int vel)
{
    int i, t = trk & (SQ_TRACKS - 1);
    int part = sq_track_part(t);
    if (opt[OPT_MAP] == 1 && sq_part_is_drum(part))
        note = bonk_gm_in(note);
    if (on) {
        sq_next.trk = (uint8_t)(t + 1);
        sq_next.grp = (uint8_t)(NLAYER + 1 + t);
        sq_next.mask = 0;
        sq_next.slide = 0;
        voice_on_part(note, part, 0, vel ? vel : 127);
        sq_next.trk = 0;
        sq_next.grp = 0;
    } else {
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage && voices[i].gate && !voices[i].seq &&
                sq_voice[i].trk == (uint8_t)(t + 1) && voices[i].note == (uint8_t)note) {
                voices[i].gate = 0;
                voices[i].stage = 4;
            }
    }
}

/* KEYS HOLD: OFF, ON (what is played stays until the next), ARP (the same, only while the ARP runs) */
static int hold_on(void) { return st.keys[3] == 1 || (st.keys[3] == 2 && st.ip[cur_i].arp[0]); }

static SMALL void live_note(int note, int on, int vel, int from_midi)
{
    uint32_t bit = 1u << (note & 31);
    if (on) {
        sus_keep[note >> 5 & 3] &= ~bit;
        sus_midi[note >> 5 & 3] &= ~bit;
    } else if (sus_on) {
        sus_keep[note >> 5 & 3] |= bit;
        if (from_midi)
            sus_midi[note >> 5 & 3] |= bit;
        else
            sus_midi[note >> 5 & 3] &= ~bit;
        return;
    }
    if (!hold_on()) {
        eff_note(note, on, vel, from_midi);
        return;
    }
    if (on) {
        if (phys_down == 0)
            unlatch();                           /* a new gesture replaces what was held */
        phys_down++;
        if (!(latched[note >> 5] & (1u << (note & 31)))) {
            latched[note >> 5] |= 1u << (note & 31);
            if (from_midi)
                latched_midi[note >> 5] |= 1u << (note & 31);
            eff_note(note, 1, vel, from_midi);
        }
    } else if (phys_down > 0)
        phys_down--;
}

static SMALL void panic(int from_midi)
{
    int i;
    if (eng_midi_fn && !from_midi)               /* (all notes off, out too; not back to where a CC 123 came from:
                                                  * a computer that passes MIDI through would send it back, and
                                                  * the two would trade it for ever) */
        eng_mout3(0xB0u, 123u, 0u);
    unlatch();
    if (sq_playing())
        sq_stop();
    nheld = 0;
    direct[0] = direct[1] = direct[2] = direct[3] = 0;
    sus_keep[0] = sus_keep[1] = sus_keep[2] = sus_keep[3] = 0;
    sus_on = 0;
    arp_release();
    phys_down = 0;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage) {
            voices[i].gate = 0;
            voices[i].stage = 4;
        }
}

static SMALL void handle(uint32_t e)
{
    int type = (int)(e >> 8 & 255u), a = (int)(e & 255u), vel = (int)(e >> 16 & 127u), midi = (int)(e >> 23 & 1u), i;
    int trk = (int)(e >> 24 & 15u);
    if (type >= SQ_SELECT && type < SQ_END) {
        sq_handle(type, a, (int)(e >> 16 & 255u), (int)(e >> 24));
        return;
    }
    switch (type) {
    case EV_NOTE_ON:
    case EV_NOTE_OFF: {
        int on = (type == EV_NOTE_ON);
        int note = a & 127;
        if (trk < SQ_TRACKS && trk != sq_sel()) {
            if (trk < sq_tracks_active())
                midi_trk_note(trk, note, on, vel);
        } else {
            if (midi && opt[OPT_MAP] == 1 && sq_part_is_drum(live_part()))
                note = bonk_gm_in(note);
            live_note(note, on, on ? (vel ? vel : 127) : 0, midi);
        }
        break;
    }
    case EV_MIDI_CC: {
        int cc = a & 127, val = (int)(e >> 16 & 127u);
        int t = (trk < SQ_TRACKS) ? trk : sq_sel();
        int pct = (val * 100 + 63) / 127;
        if (t >= sq_tracks_active())
            break;
        if (cc >= 20 && cc <= 23) {
            sq_midi_set_knob(t, cc - 20, pct);
        } else if (cc >= 16 && cc <= 19) {
            if (opt[OPT_MACRO] == 2)
                sq_midi_set_knob(t, cc - 16, pct);
            else if (opt[OPT_MACRO] == 1) {
                if (cc == 16) eng_trk_fx_set(t, pct, -1);
                else if (cc == 17) eng_trk_fx_set(t, -1, pct);
                else if (cc == 18) eng_master_fx_set(pct, -1);
                else eng_master_fx_set(-1, pct);
            }
        } else if (cc == 7) sq_midi_set_track(t, SQT_LEVEL, pct);
        else if (cc == 10) sq_midi_set_track(t, SQT_PAN, pct);
        else if (cc == 14) sq_midi_set_part(t, -1, (val * 9) / 128);
        else if (cc == 15) sq_midi_set_track(t, SQT_MUTE, val >= 64 ? 1 : 0);
        else if (cc == 71) eng_trk_fx_set(t, pct, -1);
        else if (cc == 74) eng_trk_fx_set(t, -1, pct);
        else if (cc == 91) sq_midi_set_track(t, SQT_SEND_SPACE, pct);
        else if (cc == 94) sq_midi_set_track(t, SQT_SEND_ECHO, pct);
        break;
    }
    case EV_MIDI_PC: {
        int prog = a & 127;
        int t = (trk < SQ_TRACKS) ? trk : sq_sel();
        if (t < sq_tracks_active() && prog < NINST)
            sq_midi_set_part(t, prog, -1);
        break;
    }
    case EV_MIDI_AT:
        midi_at_tgt = (f32)(a & 127) * (1.0f / 127.0f);
        break;
    case EV_MIDI_CLK: {
        uint8_t rt = (uint8_t)a;
        uint16_t dt_q = (uint16_t)(e >> 16);
        int ext = (opt[OPT_CLK] == 1 || opt[OPT_CLK] == 3);
        if (!ext)
            break;
        if (rt == 0xFAu) {
            clk_ext_phase = 0.0f;
            sq_stop();
            sq_play();
        } else if (rt == 0xFBu) {
            clk_ext_phase = 0.0f;
            sq_continue();
        } else if (rt == 0xFCu) {
            sq_stop();
        } else if (rt == 0xF8u) {
            if (dt_q >= 2250u && dt_q <= 65000u) {
                f32 bpm_in = 60.0f / ((f32)dt_q * 1.333333e-6f * 24.0f);
                bpm_in = clampf(bpm_in, 40.0f, 240.0f);
                clk_ext_bpm = clk_ext_bpm > 1.0f ? clk_ext_bpm + (bpm_in - clk_ext_bpm) * 0.25f : bpm_in;
            }
            clk_ext_phase += 4.0f;
            clk_ext_age = 0;
        }
        break;
    }
    case EV_RELEASE_MIDI: {
        int vmax = eng_vcap_max();
        if (vcap > vmax) vcap = vmax;
        else if (load_s < 60.0f) vcap = vmax;
        if (opt[OPT_LAYOUT]) {
            for (i = 0; i < NVOICE; i++)
                if (voices[i].stage && sq_voice[i].trk > 6) {
                    voices[i].gate = 0;
                    voices[i].stage = 4;
                }
            if (sq_sel() >= 6)
                sq_handle(SQ_SELECT, 5, 0, 0);
        }
        break;
    }
    case EV_PANIC: panic(a & 1); cue_p = 0; break;
    case EV_CUE: cue_start(a); break;
    case EV_SUSTAIN: sustain(a & 1); break;
    case EV_UNLATCH: unlatch(); phys_down = 0; break;
    case EV_INST:
        if (a < NINST && a != cur_i) {
            unlatch();
            nheld = 0;
            arp_release();
            for (i = 0; i < NVOICE; i++)         /* at once: what the sequencer sounds keeps its own instrument */
                if (voices[i].stage && voices[i].gate && !voices[i].seq) {
                    voices[i].gate = 0;
                    voices[i].stage = 4;
                }
            cur_i = a;
            cur = insts[a];
        }
        break;
    case EV_PLAY:
        if (sq_playing()) {
            sq_stop();
            for (i = 0; i < NVOICE; i++)         /* V2.32: ensure STOP cleanly releases any latched/held BUSH voices */
                if (voices[i].stage && voices[i].gate && PART_INST(voices[i].part) == 15 && !phys_down) {
                    voices[i].gate = 0;
                    voices[i].stage = 4;
                }
        } else
            sq_play();
        break;
    case EV_RELEASE_MIDI + 1:                    /* clean BUSH voice release on preset/init switch */
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage && voices[i].gate && PART_INST(voices[i].part) == 15) {
                voices[i].gate = 0;
                voices[i].stage = 4;
            }
        break;
    case EV_CLEAR: {                             /* the pattern playing, all of it */
        SqInfo q;
        sq_info(&q);
        sq_handle(SQ_CLEAR, SQC_PATTERN, q.pat, 0);
        break;
    }
    default: break;
    }
}

SMALL void eng_seq_info(SeqInfo *si)
{
    SqInfo q;
    sq_info(&q);
    si->playing = q.playing;
    si->write = q.steprec;
    si->per_bar = 16;
    si->bars = (q.len + 15) / 16;
    si->nsteps = q.len;
    si->cursor = q.cursor;
    si->at = q.at;
}

/* The sequencer on the keys, as the stock firmware shows it: the sixteen white keys are the pattern from
 * left to right. One key a step up to sixteen steps, two steps a key up to thirty-two, and so on up. A key
 * is lit where its steps hold notes, and the one being played is turned over (a lit one goes dark, a dark
 * one lights), so the place runs across the keyboard.
 * Returns 0 when the keys are not the sequencer's (then they show what is sounding). */
int eng_seq_leds(uint32_t *out, int page_open, int blink)
{
    static const uint8_t WHITE[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
    uint32_t m = 0;
    int n, per, at = -1, wr = -1, i;
    SqInfo q;
    sq_info(&q);
    if (!q.playing && !q.steprec && !page_open)
        return 0;
    n = q.len;
    per = (n + 15) / 16;
    for (i = 0; i < n; i++)
        if (sq_step_used(q.sel, i))
            m |= 1u << WHITE[i / per];
    if (q.playing)
        at = q.at / per;
    else if (q.steprec)
        wr = q.cursor / per;
    if (at >= 0)
        m ^= 1u << WHITE[at];
    if (wr >= 0)                                            /* the step being written blinks */
        m = blink ? m | 1u << WHITE[wr] : m & ~(1u << WHITE[wr]);
    *out = m;
    return 1;
}

/* ---- the block ------------------------------------------------------------------------- */
/* An instrument's own volume as a gain: a square, as MASTER's is. */
static f32 inst_gain(int i)
{
    f32 v = (f32)INST_VOL(i) * 0.01f;
    return v * v;
}

static SMALL void switch_instrument(int i)
{
    int v, j;
    cur_i = i;
    cur = insts[i];
    for (v = 0; v < NVOICE; v++) {
        uint32_t serial = voices[v].serial;
        uint8_t *p = (uint8_t *)&voices[v];
        for (j = 0; j < (int)sizeof(Voice); j++)
            p[j] = 0;
        voices[v].serial = serial;
        voices[v].idx = (uint8_t)v;
    }
    ir[i].at = blkno - 2u;                       /* (its knobs are taken as they stand, not eased from where they were) */
    lfo_live_ms.init = 0;
    lfo_out = lfo2_out = 0.0f;
    for (j = 0; j < NINST; j++)
        ir[j].linger = 0;                        /* (every voice is gone: nothing of another instrument rings on) */
}

/* An instrument's numbers for this control block: the knobs of the algorithm it is on eased (~12 ms), its
 * LFO moved on and put on its target, its envelope rates. Once a block for each instrument that sounds.
 * (Every algorithm has its own four knobs. The eased ones are those of the algorithm in hand, the only
 * ones a hand can turn, and they ease across a change of algorithm too. A part that goes on sounding on
 * another algorithm takes its knobs as they stand: part_knobs.) */
static f32 blk_time;

/* ---- the LFO in time with the music (RATE above 100) --------------------------------------
 * Continuous fractional tick accumulator so dotted/triplet sync divisions never glitch on bar wraps. */
static uint32_t sync_tick_i;
static f32 sync_tick_f;
static int sync_run;
/* 101..107 preserved for legacy patch compatibility (4 BAR..1/16); 108..113: 1/4D, 1/4T, 1/8D, 1/8T, 1/16T, 1/32 */
static const uint8_t SYNC_DIV[LFO_NSYNC] = {0, 0, 0, 192, 96, 48, 24, 144, 64, 72, 32, 16, 12};
static uint32_t sync_ticks_i(int i)
{
    return i < 3 ? (uint32_t)((4 >> i) * seq_bar_ticks()) : (uint32_t)SYNC_DIV[i];
}

static SMALL void sync_tick(f32 dticks)
{
    int run = sq_playing();
    if (run && !sync_run) {
        sync_tick_i = 0;
        sync_tick_f = 0.0f;
    } else {
        sync_tick_f += dticks;
        while (sync_tick_f >= 1.0f) {
            sync_tick_f -= 1.0f;
            sync_tick_i++;
        }
    }
    sync_run = run;
}

static SMALL f32 lfo_step(Lfo *lf, const uint8_t *lfo_p, uint8_t c0, uint8_t c1, uint32_t *rng, f32 dt, f32 brate)
{
    int shape = lfo_p[0] < 8 ? lfo_p[0] : 0;
    int rate = lfo_p[1];
    int mode = lfo_cfg_mode(c0);
    int pol = lfo_cfg_pol(c0);
    f32 ph_off = (f32)lfo_cfg_phase(c0, c1) * (1.0f / 24.0f);
    int slew_p = lfo_cfg_slew(c1);
    int was_init = lf->init;
    f32 f, eval_ph, raw, slew_s;

    if (!was_init) {
        lf->init = 1;
        lf->mode_was = (uint8_t)mode;
        lf->active = (uint8_t)(mode != 2);
        lf->sh = rng_s(rng);
        if (lf->sh == 0.0f) lf->sh = 0.5f;
        lf->drift = 0.0f;
        lf->ph = 0.0f;
        lf->cycle_pos = 0.0f;
    } else {
        if (mode == 2 && lf->mode_was != 2)
            lf->active = 0;
        else if (mode != 2)
            lf->active = 1;
        lf->mode_was = (uint8_t)mode;
    }

    if (rate > 100) {
        int idx = imin(rate, 100 + LFO_NSYNC) - 101;
        uint32_t len_i = sync_ticks_i(idx);
        f = (f32)iclamp(st.glo[0], 40, 240) * (96.0f / 60.0f) / (f32)len_i;
        if (mode == 0) {
            if (sync_run) {
                f32 ph = ((f32)(sync_tick_i % len_i) + sync_tick_f) / (f32)len_i;
                if (ph < lf->ph) {
                    lf->sh = rng_s(rng);
                    if (lf->sh == 0.0f) lf->sh = 0.5f;
                }
                lf->ph = ph;
            } else if (dt > 0.0f) {
                f32 ph = lf->ph + f * dt;
                if (ph >= 1.0f) {
                    ph -= (f32)ifloor(ph);
                    lf->sh = rng_s(rng);
                    if (lf->sh == 0.0f) lf->sh = 0.5f;
                }
                lf->ph = ph;
            }
        } else if (lf->active && dt > 0.0f) {
            f32 adv = f * dt;
            lf->cycle_pos += adv;
            if (mode == 2 && lf->cycle_pos >= 1.0f) {
                lf->cycle_pos = 1.0f;
                lf->active = 0;
            }
            lf->ph += adv;
            if (lf->ph >= 1.0f) {
                lf->ph -= (f32)ifloor(lf->ph);
                lf->sh = rng_s(rng);
                if (lf->sh == 0.0f) lf->sh = 0.5f;
            }
        }
    } else {
        f = 0.04f * exp2fx((f32)rate * 0.09643856f);
        if ((mode == 0 || lf->active) && dt > 0.0f) {
            f32 adv = f * dt;
            if (mode == 2) {
                lf->cycle_pos += adv;
                if (lf->cycle_pos >= 1.0f) {
                    lf->cycle_pos = 1.0f;
                    lf->active = 0;
                }
            }
            lf->ph += adv;
            if (lf->ph >= 1.0f) {
                lf->ph -= (f32)ifloor(lf->ph);
                lf->sh = rng_s(rng);
                if (lf->sh == 0.0f) lf->sh = 0.5f;
            }
        }
    }

    if (dt > 0.0f)
        lf->drift += (lf->sh - lf->drift) * minf(1.0f, f * dt * 3.0f);

    if (mode == 2 && !lf->active) {
        raw = 0.0f;
    } else {
        eval_ph = fractf(lf->ph + ph_off);
        switch (shape) {
        case 1: raw = 4.0f * absf(eval_ph - 0.5f) - 1.0f; break;
        case 2: raw = 1.0f - 2.0f * eval_ph; break;
        case 3: raw = eval_ph < 0.5f ? 1.0f : -1.0f; break;
        case 4: raw = lf->sh; break;
        case 5: raw = clampf(lf->drift * 1.6f, -1.0f, 1.0f); break;
        case 6: raw = 2.0f * eval_ph - 1.0f; break;
        case 7: {
            f32 e = exp2fx(-eval_ph * 6.0f);
            raw = clampf(2.0f * (e - 0.015625f) * (1.0f / 0.984375f) - 1.0f, -1.0f, 1.0f);
            break;
        }
        default: raw = tsin(eval_ph); break;
        }
        switch (pol) {
        case 1: raw = 0.5f + 0.5f * raw; break;
        case 2: raw = -(0.5f + 0.5f * raw); break;
        case 3: raw = -raw; break;
        default: break;
        }
    }

    slew_s = slew_p ? (0.0015f * exp2fx((f32)slew_p * 0.084f))
                    : (mode == 2 && !lf->active ? 0.004f : (shape == 3 || shape == 4 ? 0.0015f : 0.0f));
    if (!was_init || slew_s <= 0.0f)
        lf->out = raw;
    else if (dt > 0.0f) {
        f32 sk = onepole_k(slew_s, brate);
        lf->out += (raw - lf->out) * sk;
    } else if (mode != 0)
        lf->out = raw;
    return lf->out;
}

static SMALL void apply_lfo_target(int target, f32 val, f32 depth, f32 kmod[4], f32 *bend, f32 *vol, f32 *panmod)
{
    if (depth <= 0.0f)
        return;
    if (target == 0)
        *bend += val * depth * depth * sqrtfx(depth) * 12.0f;
    else if (target <= 4)
        kmod[target - 1] += val * depth * 0.5f;
    else if (target == 5)
        *vol *= clampf(1.0f - depth * (0.5f + 0.5f * val), 0.0f, 1.0f);
    else
        *panmod += val * depth;
}

/* Both LFOs moved on a control block, combined onto targets, plus AMP ENV and MOD ENV rates */
static SMALL void mod_run(Mod *m, const uint8_t *lfo1_p, const uint8_t *lfo2_p, const uint8_t *cfg_p,
                    const uint8_t *env_p, const uint8_t *env_mod_p,
                    Lfo *lf1, Lfo *lf2, ModSmooth *ms, uint32_t *rng, int live, f32 dt_lfo)
{
    f32 brate = SR / (f32)CTRL, lfo1, lfo2, depth1, depth2;
    f32 tgt_kmod[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    f32 tgt_bend = ((f32)st.glo[2] - 50.0f) * 0.01f + (live ? eng_bend : 0.0f);
    f32 sus;
    int k;

    lfo1 = lfo_step(lf1, lfo1_p, cfg_p[0], cfg_p[1], rng, dt_lfo, brate);
    lfo2 = lfo_step(lf2, lfo2_p, cfg_p[2], cfg_p[3], &lfo2_rng, dt_lfo, brate);
    depth1 = (f32)lfo1_p[2] * 0.01f;
    if (live)                                    /* MIDI's mod wheel: more of LFO 1 */
        depth1 = minf(1.0f, depth1 + eng_wheel * 0.35f + midi_at_s * 0.35f);
    depth2 = (f32)lfo2_p[2] * 0.01f;

    if (live) {
        lfo_out = lfo1 * depth1;
        lfo2_out = lfo2 * depth2;
        lfo_ph_out[0] = fractf(lf1->ph + (f32)lfo_cfg_phase(cfg_p[0], cfg_p[1]) * (1.0f / 24.0f));
        lfo_ph_out[1] = fractf(lf2->ph + (f32)lfo_cfg_phase(cfg_p[2], cfg_p[3]) * (1.0f / 24.0f));
    }

    m->vol = 1.0f;
    m->panmod = 0.0f;
    m->lfo = lfo1;
    m->lfo2 = lfo2;
    apply_lfo_target(lfo1_p[3], lfo1, depth1, tgt_kmod, &tgt_bend, &m->vol, &m->panmod);
    apply_lfo_target(lfo2_p[3], lfo2, depth2, tgt_kmod, &tgt_bend, &m->vol, &m->panmod);

    if (!ms->init) {
        ms->init = 1;
        for (k = 0; k < 4; k++)
            ms->kmod[k] = tgt_kmod[k];
        ms->bend = tgt_bend;
    } else if (dt_lfo > 0.0f) {
        f32 mk = onepole_k(0.002f, brate);
        for (k = 0; k < 4; k++) {
            ms->kmod[k] += (tgt_kmod[k] - ms->kmod[k]) * mk;
            if (absf(ms->kmod[k]) < 1.0e-6f && tgt_kmod[k] == 0.0f)
                ms->kmod[k] = 0.0f;
        }
        ms->bend += (tgt_bend - ms->bend) * mk;
        if (absf(ms->bend) < 1.0e-6f && tgt_bend == 0.0f)
            ms->bend = 0.0f;
    } else {
        for (k = 0; k < 4; k++)
            ms->kmod[k] = tgt_kmod[k];
        ms->bend = tgt_bend;
    }
    for (k = 0; k < 4; k++)
        m->kmod[k] = ms->kmod[k];
    m->bend = ms->bend;

    m->att = att_tab[env_p[0] <= 100 ? env_p[0] : 100];
    m->kd = kd_tab[env_p[1] <= 100 ? env_p[1] : 100];
    sus = (f32)env_p[2] * 0.01f;
    m->sus = sus * sus;
    m->kr = kr_tab[env_p[3] <= 100 ? env_p[3] : 100];

    m->matt = matt_tab[env_mod_p[0] <= 100 ? env_mod_p[0] : 100];
    m->mdec = mdec_tab[env_mod_p[1] <= 100 ? env_mod_p[1] : 100];
    m->menv_dest = (int8_t)(env_mod_p[2] <= 5 ? env_mod_p[2] : 0);
    {
        f32 ma = ((f32)env_mod_p[3] - 50.0f) * 0.02f;
        m->menv_amt = m->menv_dest == 5 ? ma * absf(ma) * 24.0f : ma;
    }
}

static SMALL void inst_touch(int i)
{
    IRun *r = &ir[i];
    const InstParams *ip = &st.ip[i];
    const uint8_t *kn = KNOBS_NOW(i);
    int k, is_retrig = r->retrig;
    f32 dt_lfo;
    if (r->at == blkno && !is_retrig)
        return;
    r->retrig = 0;
    dt_lfo = (r->at == blkno) ? 0.0f : (f32)CTRL * ISR;
    if (r->at != blkno - 1u && r->at != blkno)   /* it was silent: the knobs where they stand */
        for (k = 0; k < 4; k++)
            r->knob_s[k] = (f32)kn[k] * 0.01f;
    r->at = blkno;
    mod_run(&r->m, ip->lfo, st.lfo2[i], st.lfo_cfg[i], ip->env, st.env_mod[i],
            i == cur_i ? &lfo_live : &r->lf, i == cur_i ? &lfo2_live : &r->lf2,
            i == cur_i ? &lfo_live_ms : &r->ms, i == cur_i ? &eng_rng : &lfo_rng, i == cur_i, dt_lfo);
    if (dt_lfo > 0.0f)
        for (k = 0; k < 4; k++)
            r->knob_s[k] += ((f32)kn[k] * 0.01f - r->knob_s[k]) * 0.06f;
    r->b.bend = r->m.bend;
    r->b.sr = SR;
    r->b.isr = ISR;
    r->b.lfo = r->m.lfo;
    r->b.time = blk_time;
    r->b.bpm = (f32)iclamp(st.glo[0], 40, 240);
}

/* The instrument's block() for a part, if what the instrument holds is another part's numbers or its
 * own clocks have not moved in this control block. They move once a block, whoever asks first. */
static SMALL const Blk *part_set(int part)
{
    int i = PART_INST(part), k;
    IRun *r = &ir[i];
    inst_touch(i);
    if (r->owner == part && r->adv == blkno)
        return &r->b;
    r->b.algo = PART_ALGO(part);
    /* the part's own four knobs: the eased ones on the algorithm the instrument is on, and as they
     * stand on any other */
    if (PART_ALGO(part) == (st.ip[i].algo < NALGOS(i) ? st.ip[i].algo : 0))
        for (k = 0; k < 4; k++)
            r->b.k[k] = sat(r->knob_s[k] + r->m.kmod[k]);
    else
        for (k = 0; k < 4; k++)
            r->b.k[k] = sat((f32)KNOBS(i, PART_ALGO(part))[k] * 0.01f + r->m.kmod[k]);
    r->b.step = r->adv == blkno ? 0.0f : (f32)CTRL * ISR;
    r->adv = blkno;
    r->owner = (uint8_t)part;
    insts[i]->block(&r->b);
    return &r->b;
}


/* The instrument's block() for a group of the pattern sequencer's voices: the track's sound with the
 * trig's locks on it (vi: any voice of the group). The track has LFOs of its own, moved once a block
 * however many groups it has. */
static struct { Blk b; Mod m; f32 level, pan; } sqg;
static SMALL const Blk *sq_set(int part, int vi)
{
    int i = PART_INST(part), k, t = (sq_voice[vi].trk - 1) & (SQ_TRACKS - 1);
    IRun *r = &ir[i];
    uint8_t knob[4], env[4], lfo[4];
    Lfo lf, lf2;
    ModSmooth ms;
    sq_resolve(vi, part, knob, env, lfo, &sqg.level, &sqg.pan);
    if (sql[t].at != blkno) {
        sql[t].was = sql[t].now;
        sql[t].was2 = sql[t].now2;
        sql[t].ms_was = sql[t].ms_now;
        sql[t].at = blkno;
    }
    lf = sql[t].was;
    lf2 = sql[t].was2;
    ms = sql[t].ms_was;
    mod_run(&sqg.m, lfo, st.lfo2[i], st.lfo_cfg[i], env, st.env_mod[i],
            &lf, &lf2, &ms, &lfo_rng, t == sq_sel() ? 2 : 0, (f32)CTRL * ISR);
    sql[t].now = lf;
    sql[t].now2 = lf2;
    sql[t].ms_now = ms;
    sqg.b.algo = PART_ALGO(part);
    for (k = 0; k < 4; k++)
        sqg.b.k[k] = sat((f32)knob[k] * 0.01f + sqg.m.kmod[k]);
    sqg.b.bend = sqg.m.bend;
    sqg.b.sr = SR;
    sqg.b.isr = ISR;
    sqg.b.lfo = sqg.m.lfo;
    sqg.b.time = blk_time;
    sqg.b.bpm = (f32)iclamp(st.glo[0], 40, 240);
    sqg.b.step = r->adv == blkno ? 0.0f : (f32)CTRL * ISR;
    r->adv = blkno;
    r->owner = 0;
    insts[i]->block(&sqg.b);
    r->b.algo = sqg.b.algo;                      /* what its post stage goes on with once the voices end */
    for (k = 0; k < 4; k++)                      /* (a field at a time: no memcpy in the core) */
        r->b.k[k] = sqg.b.k[k];
    r->b.bend = sqg.b.bend;
    r->b.sr = sqg.b.sr;
    r->b.isr = sqg.b.isr;
    r->b.lfo = sqg.b.lfo;
    r->b.time = sqg.b.time;
    r->b.bpm = sqg.b.bpm;
    r->b.step = sqg.b.step;
    return &sqg.b;
}

/* ---- a part's voices, on one core or two ------------------------------------------------------
 * A voice's control block (its envelope, its glide, the instrument's render) touches the voice and
 * its own buffer and nothing else, so the voices of a part can be made in any order, or half of them
 * on a second core at the same time. They are mixed afterwards, in voice order, so the sound is the
 * same to the bit whichever core made which. */
static f32 vt[NVOICE][CTRL];                     /* each voice's block before it is mixed */
typedef struct {                                 /* what a voice's block needs: set before any job is handed over */
    const InstDef *def;
    const Blk *b;
    f32 att, kd, sus, kr, kg, dt;
    f32 matt, mdec, menv_amt;
    int8_t menv_dest;
} VoiceJob;
static VoiceJob vj, vj_tab[NVOICE];
static int (*c2_run)(void (*fn)(uint32_t), uint32_t arg);
static int (*c2_wait)(void);

void eng_two_cores(int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void))
{
    c2_run = run;
    c2_wait = wait;
}

static void voice_block_job(int i, const VoiceJob *j)
{
    Voice *v = &voices[i];
    f32 e0 = v->env;
    switch (v->stage) {
    case 1:
        v->env += (1.15f - v->env) * j->att;
        if (v->env >= 1.0f) {
            v->env = 1.0f;
            v->stage = 2;
        }
        break;
    case 2:
    case 3:
        v->env += (j->sus - v->env) * j->kd;
        if (j->sus <= 0.0001f && v->env <= 0.0003f) {
            v->env = 0.0f;
            v->stage = 4;
        }
        break;
    default:
        v->env -= v->env * (fast_rel ? maxf(j->kr, 0.3f) : j->kr) + 0.00002f;
        if (v->env <= (dense_rel ? 0.0012f : 0.0003f))
            v->env = 0.0f;
        break;
    }
    switch (v->mstage) {
    case 1:
        v->menv += (1.15f - v->menv) * j->matt;
        if (v->menv >= 1.0f) {
            v->menv = 1.0f;
            v->mstage = 2;
        }
        break;
    case 2:
        v->menv -= v->menv * j->mdec;
        if (v->menv <= 0.0003f) {
            v->menv = 0.0f;
            v->mstage = 0;
        }
        break;
    default:
        v->menv = 0.0f;
        break;
    }
    v->env_prev = e0;
    v->pitch += (v->target - v->pitch) * j->kg;
    if (j->menv_dest >= 1 && j->menv_dest <= 4 && j->menv_amt != 0.0f) {
        Blk vb = *j->b;
        vb.k[j->menv_dest - 1] = sat(vb.k[j->menv_dest - 1] + v->menv * j->menv_amt);
        vb.step = 0.0f;
        j->def->block(&vb);
        j->def->render(v, &vb, vt[i], CTRL);
    } else if (j->menv_dest == 5 && j->menv_amt != 0.0f) {
        Blk vb = *j->b;
        vb.bend += v->menv * j->menv_amt;
        j->def->render(v, &vb, vt[i], CTRL);
    } else {
        j->def->render(v, j->b, vt[i], CTRL);
    }
    v->age += j->dt;
}

static void voices_job(uint32_t mask)            /* (this is what the second core is handed) */
{
    int i;
    for (i = 0; i < NVOICE; i++)
        if (mask >> i & 1u)
            voice_block_job(i, &vj);
}

static void voices_multi_job(uint32_t mask)      /* unified multi-track dispatch across distinct instruments */
{
    int i;
    for (i = 0; i < NVOICE; i++)
        if (mask >> i & 1u)
            voice_block_job(i, &vj_tab[i]);
}

/* the group a voice sounds in: its part, and above it the sequencer's group (a trig's locks, or its track) */
static int voice_key(const Voice *v)
{
    if (v->seq && sq_voice[v - voices].trk)
        return v->part | (int)sq_voice[v - voices].grp << 8;
    return v->part;
}

/* ---- stems (USB audio's channels 3..10) --------------------------------------------------------
 * Four stereo stems beside the master, each an instrument after its post and its own volume, before what runs
 * over the whole mix (the rumble filter, TONE, ECHO, SPACE, the metronome, the cue): 3-4, 5-6 and 7-8 are the
 * instruments of the pattern's first tracks in use, then the instrument in hand, one pair each; 9-10
 * everything else. Two tracks on one instrument share its pair (an instrument's post runs over all its voices at
 * once). The limiter's gain goes on them as on the master, so they add up to the master without its effects. Only
 * while a computer records (the port's get gives a frame, h1_stems); otherwise none of it runs. */
#define NSTEM 4
static f32 stem_b[2][NSTEM][2][CTRL];           /* two blocks: the one heard (the limiter looks a block ahead) and the next */
static uint8_t stem_ok[2], stem_w, stem_of[NINST];
static int stem_on;
static int16_t *(*stem_get)(uint32_t off, uint32_t *run);
static uint32_t stem_stride;

SMALL void eng_stems(int16_t *(*get)(uint32_t off, uint32_t *run), uint32_t stride)
{
    stem_get = get;
    stem_stride = stride;
}

static APART void stem_map(void)
{
    int i, k = 0, in;
    for (i = 0; i < NINST; i++)
        stem_of[i] = 255;
    for (i = 0; i <= SQ_TRACKS; i++) {          /* the pattern's: the instruments of its first tracks in use */
        in = i < SQ_TRACKS ? (sq_track_used(i) ? PART_INST(sq_pattern()->trk[i].part) : -1) : cur_i;
        if (in >= 0 && in < NINST && stem_of[in] == 255 && k < NSTEM - 1)
            stem_of[in] = (uint8_t)k++;
    }
    for (i = 0; i < NINST; i++)
        if (stem_of[i] == 255)
            stem_of[i] = NSTEM - 1;
}

static volatile f32 trk_meter_out[SQ_TRACKS], comp_gr_out;
static f32 comp_env, comp_g = 1.0f, comp_sc_lp;
static int comp_rel_last = -1;
static f32 comp_k_att, comp_k_rel, comp_k_hp;
static volatile uint8_t trk_drive[SQ_TRACKS], trk_filt[SQ_TRACKS];
static volatile uint8_t master_glue, master_width = 100;
static f32 trk_filt_s[NINST][2][2];
static f32 last_se[NINST], last_sr[NINST], v_gl[NVOICE], v_gr[NVOICE];
static uint32_t v_gl_ser[NVOICE];

void eng_trk_fx_get(int trk, uint8_t *drive, uint8_t *filt)
{
    int t = trk & (SQ_TRACKS - 1);
    if (drive) *drive = trk_drive[t];
    if (filt) *filt = trk_filt[t];
}
void eng_trk_fx_set(int trk, int drive, int filt)
{
    int t = trk & (SQ_TRACKS - 1);
    if (drive >= 0) trk_drive[t] = (uint8_t)iclamp(drive, 0, 100);
    if (filt >= 0) trk_filt[t] = (uint8_t)iclamp(filt, 0, 100);
}
void eng_master_fx_get(uint8_t *glue, uint8_t *width)
{
    if (glue) *glue = master_glue;
    if (width) *width = master_width;
}
void eng_master_fx_set(int glue, int width)
{
    if (glue >= 0) master_glue = (uint8_t)iclamp(glue, 0, 100);
    if (width >= 0) master_width = (uint8_t)iclamp(width, 0, 100);
}

static void block(f32 *L, f32 *R)
{
    static f32 bl[CTRL], br[CTRL];               /* one instrument's voices, before its post */
    static f32 del_l[CTRL], del_r[CTRL], rev_l[CTRL], rev_r[CTRL], sc_buf[CTRL];
    const InstParams *ip;
    const Blk *b;
    f32 dt = (f32)CTRL * ISR, bpm, dticks, kg, peak = 0.0f;
    f32 trk_pk[SQ_TRACKS];
    uint32_t imask = 0;
    int i, n, inst, live, cs, sc_trk;
    const uint8_t *cp;

    blkno++;
    midi_at_s += (midi_at_tgt - midi_at_s) * 0.12f;
    if (absf(midi_at_s) < 1.0e-4f && midi_at_tgt == 0.0f)
        midi_at_s = 0.0f;
    ip = &st.ip[cur_i];
    live = live_part();
    for (i = 0; i < NVOICE; i++)                 /* a note played by hand follows the algorithm in hand */
        if (voices[i].stage && PART_INST(voices[i].part) == cur_i && !voices[i].seq &&
            (!sq_voice[i].trk || sq_voice[i].trk == (uint8_t)(sq_sel() + 1)))
            voices[i].part = (uint8_t)live;
    bpm = (f32)iclamp(st.glo[0], 40, 240);
    if ((opt[OPT_CLK] == 1 || opt[OPT_CLK] == 3) && clk_ext_age < 700u && clk_ext_bpm > 1.0f) {
        f32 base_dt = clk_ext_bpm * (96.0f / 60.0f) * dt;
        f32 pull = clampf(clk_ext_phase * 0.25f, -base_dt * 0.5f, 4.0f);
        dticks = maxf(0.0f, base_dt + pull);
        clk_ext_phase = maxf(-4.0f, clk_ext_phase - dticks);
        clk_ext_age++;
        bpm = clk_ext_bpm;
    } else {
        dticks = bpm * (96.0f / 60.0f) * dt;
        if (clk_ext_age < 1000u) clk_ext_age++;
    }
    beat_out = fractf(beat_out + dticks * (1.0f / 96.0f));

    blk_time = run_time;
    run_time += dt;
    blk = *part_set(live);                       /* the instrument in hand: its LFO, its knobs, its block() */

    /* the panel's events and the sequencers, after the instrument has its numbers for this block:
     * a note that starts in an instrument's very first block finds them set */
    while (ev_r != ev_w) {
        uint32_t e = evq[ev_r];
        __asm__ volatile("" ::: "memory");
        ev_r = (ev_r + 1u) & (EVQ_N - 1u);
        handle(e);
    }
    sq_capture();                                /* the panel's settings are the track in hand's */
    {
        int now_playing = sq_playing();
        if (now_playing && !clk_tx_was_playing) {
            clk_tx_acc = 0.0f;
            mout_rt(0xFAu);
        } else if (!now_playing && clk_tx_was_playing) {
            mout_rt(0xFCu);
        }
        clk_tx_was_playing = now_playing;
        if (now_playing && opt[OPT_CLK] >= 2) {
            clk_tx_acc += dticks;
            while (clk_tx_acc >= 4.0f) {
                clk_tx_acc -= 4.0f;
                mout_rt(0xF8u);
            }
        }
    }
    sq_tick(dticks);
    if (sq_playing())
        click_run((f32)sq_click_tick(), click_mode() == CLICK_ON || (sq_recording() && click_mode() != CLICK_OFF));
    ip = &st.ip[cur_i];                          /* (an event may have changed the instrument in hand) */
    live = live_part();
    sync_tick(dticks);
    free_tick(dticks);
    arp_tick(ip, dticks);

    kg = st.keys[2] ? onepole_k(0.004f * exp2fx((f32)st.keys[2] * 0.08f), SR / (f32)CTRL) : 1.0f;
    for (i = n = 0; i < NVOICE; i++)
        n += voices[i].stage != 0;
    fast_rel = (vcap < eng_vcap_max()) && (n > vcap);
    dense_rel = (n > (opt[OPT_LAYOUT] ? 12 : 8));

    for (n = 0; n < CTRL; n++)
        L[n] = R[n] = 0.0f;
    cs = sq_has_custom_sends();
    cp = sq_comp();
    sc_trk = (cp[1] && cp[5] >= 1 && cp[5] <= SQ_TRACKS) ? (int)cp[5] - 1 : -1;
    for (i = 0; i < SQ_TRACKS; i++)
        trk_pk[i] = 0.0f;
    if (cs)
        for (n = 0; n < CTRL; n++)
            del_l[n] = del_r[n] = rev_l[n] = rev_r[n] = 0.0f;
    if (sc_trk >= 0)
        for (n = 0; n < CTRL; n++)
            sc_buf[n] = 0.0f;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage)
            imask |= 1u << PART_INST(voices[i].part);
    stem_ok[stem_w] = (uint8_t)stem_on;
    if (stem_on) {
        stem_map();
        f32 *z = &stem_b[stem_w][0][0][0];
        for (n = 0; n < NSTEM * 2 * CTRL; n++)
            z[n] = 0.0f;
    }

    /* Unified dual-core voice dispatch: when Core 2 is available, pre-render all voices of single-part
     * instruments (distinct instruments have independent static K state) in ONE balanced 50/50 split across
     * all active tracks, keeping Core 2 busy even when every track is monophonic. */
    uint32_t pre_inst = 0;
    static Blk pre_b[NINST];
    static Mod pre_m[NINST];
    static f32 pre_lg[NINST], pre_pan[NINST];
    if (c2_run && imask) {
        uint32_t pre_mine = 0, pre_other = 0;
        int n_mine = 0, n_other = 0;
        for (inst = 0; inst < NINST; inst++) {
            int key = -1, first = -1, multi = 0;
            if (!(imask >> inst & 1u))
                continue;
            for (i = 0; i < NVOICE; i++) {
                int vk;
                if (!voices[i].stage || PART_INST(voices[i].part) != inst)
                    continue;
                vk = voice_key(&voices[i]);
                if (key < 0) {
                    key = vk;
                    first = i;
                } else if (vk != key) {
                    multi = 1;
                    break;
                }
            }
            if (multi || key < 0)
                continue;
            {
                int grp = key >> 8;
                const Blk *pb = grp ? sq_set(key & 255, first) : part_set(key);
                const Mod *pm = grp ? &sqg.m : &ir[inst].m;
                int menv_k = (pm->menv_dest >= 1 && pm->menv_dest <= 4 && pm->menv_amt != 0.0f);
                int atomic_core = (menv_k && inst != 15) ? (n_mine <= n_other ? 0 : 1) : -1;
                pre_b[inst] = *pb;
                pre_m[inst] = *pm;
                pre_lg[inst] = grp ? sqg.level : 1.0f;
                pre_pan[inst] = grp ? sqg.pan : 0.0f;
                pre_inst |= 1u << inst;
                for (i = 0; i < NVOICE; i++) {
                    if (!voices[i].stage || PART_INST(voices[i].part) != inst)
                        continue;
                    vj_tab[i].def = insts[inst];
                    vj_tab[i].b = &pre_b[inst];
                    vj_tab[i].att = pm->att;
                    vj_tab[i].kd = pm->kd;
                    vj_tab[i].sus = pm->sus;
                    vj_tab[i].kr = pm->kr;
                    vj_tab[i].kg = kg;
                    vj_tab[i].dt = dt;
                    vj_tab[i].matt = pm->matt;
                    vj_tab[i].mdec = pm->mdec;
                    vj_tab[i].menv_dest = pm->menv_dest;
                    vj_tab[i].menv_amt = pm->menv_amt;
                    if (atomic_core == 1 || (atomic_core < 0 && n_other < n_mine)) {
                        pre_other |= 1u << i;
                        n_other++;
                    } else {
                        pre_mine |= 1u << i;
                        n_mine++;
                    }
                }
            }
        }
        if (pre_other) {
            int on2 = c2_run(voices_multi_job, pre_other);
            voices_multi_job(pre_mine);
            if (!on2 || c2_wait() != 0)
                voices_multi_job(pre_other);
        } else if (pre_mine) {
            voices_multi_job(pre_mine);
        }
    }

    /* Instrument by instrument: each part's voices into the instrument's own pair of buffers, then the
     * instrument's post over the lot. An instrument holds one part's numbers at a time, so its block()
     * runs again before each part, and the part in hand goes last: its numbers are what the post and
     * the next note find. A group of the sequencer's voices is a group of its own (key: the part, and
     * the group above it), on its track's settings and its trig's locks. */
    for (inst = 0; inst < NINST; inst++) {
        IRun *r = &ir[inst];
        const InstDef *def = insts[inst];
        uint16_t parts[NVOICE + 1];
        f32 fade = 1.0f, kr;
        static f32 idl[CTRL], idr[CTRL], irl[CTRL], irr[CTRL];
        int np = 0, p, j, in_hand = inst == cur_i, has_live = 0, same_sends = 1, nv_sends = 0, restore_blk = 0;
        f32 inst_se = -1.0f, inst_sr = -1.0f, sum_se = 0.0f, sum_sr = 0.0f;
        if (imask >> inst & 1u)
            r->linger = LINGER;
        else if (!in_hand) {
            if (!r->linger) {
                r->ig = inst_gain(inst);         /* (silent: its volume is where it stands when it next sounds) */
                continue;
            }
            fade = (f32)r->linger * (1.0f / (f32)LINGER);     /* its post rings out, then it is left alone */
            r->linger--;
        }
        for (i = 0; i < NVOICE; i++) {
            int pt = voices[i].part, key;
            if (!voices[i].stage || PART_INST(pt) != inst)
                continue;
            key = voice_key(&voices[i]);
            if (in_hand && key == live) {
                has_live = 1;
                continue;
            }
            for (j = 0; j < np && parts[j] != key; j++)
                ;
            if (j == np)
                parts[np++] = (uint16_t)key;
        }
        if (has_live)
            parts[np++] = (uint16_t)live;
        for (n = 0; n < CTRL; n++)
            bl[n] = br[n] = 0.0f;
        if (cs)
            for (n = 0; n < CTRL; n++)
                idl[n] = idr[n] = irl[n] = irr[n] = 0.0f;
        b = &r->b;
        for (p = 0; p < np; p++) {
            uint32_t mine = 0, other = 0;
            int nv = 0, grp = parts[p] >> 8;
            const Mod *m = &r->m;
            f32 lg = 1.0f, span = 0.0f;
            if (pre_inst >> inst & 1u) {         /* already rendered in the unified dual-core batch */
                b = &pre_b[inst];
                m = &pre_m[inst];
                lg = pre_lg[inst];
                span = pre_pan[inst];
                if (m->menv_dest >= 1 && m->menv_dest <= 4 && m->menv_amt != 0.0f)
                    restore_blk = 1;
                for (i = 0; i < NVOICE; i++)
                    if (voices[i].stage && voice_key(&voices[i]) == parts[p])
                        mine |= 1u << i;
            } else {
                if (grp) {                       /* the pattern sequencer's: its locks, level and pan */
                    for (i = 0; i < NVOICE - 1; i++)
                        if (voices[i].stage && voice_key(&voices[i]) == parts[p])
                            break;
                    b = sq_set(parts[p] & 255, i);
                    m = &sqg.m;
                    lg = sqg.level;
                    span = sqg.pan;
                } else
                    b = part_set(parts[p]);
                kr = m->kr;
                {
                    int need_blk = (inst != 15) && m->menv_dest >= 1 && m->menv_dest <= 4 && m->menv_amt != 0.0f;
                    if (need_blk)
                        restore_blk = 1;
                    for (i = 0; i < NVOICE; i++)     /* every other voice of the part to the second core, if there is one */
                        if (voices[i].stage && voice_key(&voices[i]) == parts[p]) {
                            if (!need_blk && c2_run && (nv & 1))
                                other |= 1u << i;
                            else
                                mine |= 1u << i;
                            nv++;
                        }
                }
                vj.def = def;
                vj.b = b;
                vj.att = m->att;
                vj.kd = m->kd;
                vj.sus = m->sus;
                vj.kr = kr;
                vj.kg = kg;
                vj.dt = dt;
                vj.matt = m->matt;
                vj.mdec = m->mdec;
                vj.menv_dest = m->menv_dest;
                vj.menv_amt = m->menv_amt;
                if (other) {
                    int on2 = c2_run(voices_job, other);
                    voices_job(mine);
                    if (!on2 || c2_wait() != 0)  /* it did not take them, or it dropped them: here, then */
                        voices_job(other);
                } else
                    voices_job(mine);
            }
            for (i = 0; i < NVOICE; i++) {
                Voice *v = &voices[i];
                const f32 *tmp = vt[i];
                f32 e0, e1, g, gl, gr, gl0, gr0, dgl, dgr, de, pan, pl, pr, s = 0.0f, tail, vk, y;
                if (!((mine | other) >> i & 1u))
                    continue;
                e0 = v->env_prev;
                e1 = v->env;
                {
                    f32 vlg = lg, vpan = grp && span != 0.0f ? span : v->pan;
                    if (!grp && sq_voice[i].trk) {
                        const SqTrack *tk = &sq_pattern()->trk[(sq_voice[i].trk - 1) & (SQ_TRACKS - 1)];
                        vlg = (f32)tk->level * 0.01f;
                        if (tk->pan != 50)
                            vpan = ((f32)tk->pan - 50.0f) * 0.02f;
                    }
                    g = def->gain * m->vol * algo_gain[inst][PART_ALGO(parts[p])] * v->vamp * vlg;
                    pan = clampf(vpan + m->panmod, -1.0f, 1.0f);
                }
                pl = 1.0f - maxf(0.0f, pan) * 0.8f;
                pr = 1.0f + minf(0.0f, pan) * 0.8f;
                gl = g * pl;
                gr = g * pr;
                if (v_gl_ser[i] != v->serial) {
                    gl0 = gl;
                    gr0 = gr;
                    v_gl_ser[i] = v->serial;
                } else {
                    gl0 = v_gl[i];
                    gr0 = v_gr[i];
                    if (gl != gl0) {
                        f32 ng = gl0 + (gl - gl0) * 0.25f;
                        gl = absf(gl - ng) < 1.0e-4f ? gl : ng;
                    }
                    if (gr != gr0) {
                        f32 ng = gr0 + (gr - gr0) * 0.25f;
                        gr = absf(gr - ng) < 1.0e-4f ? gr : ng;
                    }
                }
                v_gl[i] = gl;
                v_gr[i] = gr;
                dgl = (gl - gl0) * (1.0f / (f32)CTRL);
                dgr = (gr - gr0) * (1.0f / (f32)CTRL);
                de = (e1 - e0) * (1.0f / (f32)CTRL);
                vk = v->vk;
                if (v->declick) {                /* taken over: the new note starts where the old one was */
                    f32 s0 = tmp[0] * e0;
                    if (vk < 1.0f) {
                        f32 q = v->vlp[0] + (s0 - v->vlp[0]) * vk;
                        s0 = v->vlp[1] + (q - v->vlp[1]) * vk;
                    }
                    v->tail = v->last - s0 * g;
                    v->declick = 0;
                }
                tail = v->tail;
                {
                    int trk = (int)sq_voice[i].trk - 1;
                    f32 vp = 0.0f, vse = 1.0f, vsr = 1.0f;
                    if (cs) {
                        if (trk >= 0 && trk < SQ_TRACKS)
                            sq_track_sends(trk, &vse, &vsr);
                        sum_se += vse;
                        sum_sr += vsr;
                        nv_sends++;
                        if (inst_se < 0.0f) {
                            inst_se = vse;
                            inst_sr = vsr;
                        } else if (vse != inst_se || vsr != inst_sr)
                            same_sends = 0;
                    }
                    if (vk >= 1.0f && tail == 0.0f) {
                        if (!cs && trk != sc_trk && dgl == 0.0f && dgr == 0.0f) {
                            for (n = 0; n < CTRL; n++) {
                                s = tmp[n] * e0;
                                e0 += de;
                                bl[n] += s * gl;
                                br[n] += s * gr;
                                vp = maxf(vp, absf(s));
                            }
                        } else {
                            f32 cl = gl0, cr = gr0;
                            for (n = 0; n < CTRL; n++, cl += dgl, cr += dgr) {
                                f32 sl, sr;
                                s = tmp[n] * e0;
                                e0 += de;
                                sl = s * cl;
                                sr = s * cr;
                                bl[n] += sl;
                                br[n] += sr;
                                vp = maxf(vp, absf(s));
                                if (trk == sc_trk)
                                    sc_buf[n] += s * g * r->ig;
                                if (cs) {
                                    idl[n] += sl * vse;
                                    idr[n] += sr * vse;
                                    irl[n] += sl * vsr;
                                    irr[n] += sr * vsr;
                                }
                            }
                        }
                    } else {
                        f32 lp = v->vlp[0], lp2 = v->vlp[1];
                        if (!cs && trk != sc_trk && dgl == 0.0f && dgr == 0.0f) {
                            for (n = 0; n < CTRL; n++) {
                                s = tmp[n] * e0;
                                e0 += de;
                                if (vk < 1.0f) {
                                    lp += (s - lp) * vk;
                                    lp2 += (lp - lp2) * vk;
                                    s = lp2;
                                }
                                y = tail;
                                tail *= 0.996f;      /* (about 5.7 ms de-click) */
                                bl[n] += s * gl + y * pl;
                                br[n] += s * gr + y * pr;
                                vp = maxf(vp, absf(s));
                            }
                        } else {
                            f32 cl = gl0, cr = gr0;
                            for (n = 0; n < CTRL; n++, cl += dgl, cr += dgr) {
                                f32 sl, sr;
                                s = tmp[n] * e0;
                                e0 += de;
                                if (vk < 1.0f) {
                                    lp += (s - lp) * vk;
                                    lp2 += (lp - lp2) * vk;
                                    s = lp2;
                                }
                                y = tail;
                                tail *= 0.996f;      /* (about 5.7 ms de-click) */
                                sl = s * cl + y * pl;
                                sr = s * cr + y * pr;
                                bl[n] += sl;
                                br[n] += sr;
                                vp = maxf(vp, absf(s));
                                if (trk == sc_trk)
                                    sc_buf[n] += s * g * r->ig;
                                if (cs) {
                                    idl[n] += sl * vse;
                                    idr[n] += sr * vse;
                                    irl[n] += sl * vsr;
                                    irr[n] += sr * vsr;
                                }
                            }
                        }
                        if (absf(lp) < 1.0e-12f) lp = 0.0f;
                        if (absf(lp2) < 1.0e-12f) lp2 = 0.0f;
                        v->vlp[0] = lp;
                        v->vlp[1] = lp2;
                        if (absf(tail) < 1.0e-6f)
                            tail = 0.0f;
                        v->tail = tail;
                    }
                    if (trk >= 0 && trk < SQ_TRACKS)
                        trk_pk[trk] = maxf(trk_pk[trk], vp * g * r->ig);
                }
                v->last = absf(s * g + tail) < 1.0e-12f ? 0.0f : s * g + tail;
                if (v->stage == 4 && v->env <= 0.0f) {
                    v->stage = 0;
                    v->last = v->tail = v->vlp[0] = v->vlp[1] = 0.0f;
                    v_gl_ser[i] = 0;
                }
            }
        }
        if (in_hand && !has_live)
            b = part_set(live);
        else if (restore_blk) {
            Blk pb = *b;
            pb.step = 0.0f;
            def->block(&pb);
        }
        if (def->post) {
            if (cs && !same_sends && nv_sends > 0) {
                static f32 pre_l[CTRL], pre_r[CTRL];
                f32 ae = sum_se / (f32)nv_sends, ar = sum_sr / (f32)nv_sends;
                for (n = 0; n < CTRL; n++) { pre_l[n] = bl[n]; pre_r[n] = br[n]; }
                def->post(b, bl, br, CTRL);
                for (n = 0; n < CTRL; n++) {
                    f32 dl = bl[n] - pre_l[n], dr = br[n] - pre_r[n];
                    idl[n] += dl * ae;
                    idr[n] += dr * ae;
                    irl[n] += dl * ar;
                    irr[n] += dr * ar;
                }
            } else
                def->post(b, bl, br, CTRL);
        }
        {
            /* Into the mix at the instrument's own volume, after its post: turned down it is the same
             * sound, quieter. The gain eases (about 10 ms) and ramps across the block, so a turn of the
             * knob does not zip. At full, and that is how every instrument comes, the samples go in
             * untouched. */
            f32 tg = inst_gain(inst), g0 = r->ig, g1 = g0 + (tg - g0) * 0.07f;
            if (absf(tg - g1) < 0.0004f)
                g1 = tg;
            r->ig = g1;
            if (fade < 1.0f || g0 != 1.0f || g1 != 1.0f) {
                f32 g = g0 * fade, dg = (g1 - g0) * fade * (1.0f / (f32)CTRL);
                for (n = 0; n < CTRL; n++) {
                    bl[n] *= g;
                    br[n] *= g;
                    if (cs && !same_sends) {
                        idl[n] *= g;
                        idr[n] *= g;
                        irl[n] *= g;
                        irr[n] *= g;
                    }
                    g += dg;
                }
            }
            /* Per-track analog overdrive + bipolar DJ filter (smoothed, click-free; 0% CPU when bypassed) */
            {
                static f32 td_sm[SQ_TRACKS], tf_sm[SQ_TRACKS];
                static uint8_t tf_inited[SQ_TRACKS];
                const SqPattern *sp = sq_pattern();
                int trk_hit = -1, ti, sel = sq_sel();
                if (sel >= 0 && sel < SQ_TRACKS && PART_INST(sp->trk[sel].part) == inst)
                    trk_hit = sel;
                else
                    for (ti = 0; ti < SQ_TRACKS; ti++)
                        if (PART_INST(sp->trk[ti].part) == inst) { trk_hit = ti; break; }
                if (trk_hit >= 0) {
                    f32 tgt_td = (f32)trk_drive[trk_hit];
                    f32 tgt_tf = (f32)trk_filt[trk_hit];
                    f32 d0 = td_sm[trk_hit], d1 = d0 + (tgt_td - d0) * 0.18f;
                    f32 f0, f1;
                    if (!tf_inited[trk_hit]) { tf_sm[trk_hit] = 50.0f; tf_inited[trk_hit] = 1; }
                    f0 = tf_sm[trk_hit];
                    f1 = f0 + (tgt_tf - f0) * 0.18f;
                    if (absf(tgt_td - d1) < 0.05f) d1 = tgt_td;
                    if (absf(tgt_tf - f1) < 0.05f) f1 = tgt_tf;
                    td_sm[trk_hit] = d1;
                    tf_sm[trk_hit] = f1;
                    if (d0 > 0.05f || d1 > 0.05f) {
                        f32 d = d0, dd = (d1 - d0) * (1.0f / (f32)CTRL);
                        for (n = 0; n < CTRL; n++, d += dd) {
                            f32 drv = 1.0f + d * 0.055f;
                            f32 inv = 1.0f / (1.0f + d * 0.024f);
                            bl[n] = softclip(bl[n] * drv) * inv;
                            br[n] = softclip(br[n] * drv) * inv;
                        }
                    }
                    {
                        f32 dist = absf(f1 - 50.0f);
                        f32 fwet = sat((dist - 1.5f) * 0.25f);
                        if (fwet > 0.001f) {
                            f32 fc = f1 < 50.0f ? 140.0f * exp2fx((clampf(f1, 0.0f, 48.0f) / 48.0f) * 6.9f)
                                                : 40.0f * exp2fx((clampf(f1 - 52.0f, 0.0f, 48.0f) / 48.0f) * 7.2f);
                            f32 fk = onepole_k(1.0f / (H1_TAU * fc), SR);
                            if (f1 < 50.0f) {
                                for (n = 0; n < CTRL; n++) {
                                    trk_filt_s[inst][0][0] += (bl[n] - trk_filt_s[inst][0][0]) * fk;
                                    trk_filt_s[inst][0][1] += (trk_filt_s[inst][0][0] - trk_filt_s[inst][0][1]) * fk;
                                    trk_filt_s[inst][1][0] += (br[n] - trk_filt_s[inst][1][0]) * fk;
                                    trk_filt_s[inst][1][1] += (trk_filt_s[inst][1][0] - trk_filt_s[inst][1][1]) * fk;
                                    bl[n] += (trk_filt_s[inst][0][1] - bl[n]) * fwet;
                                    br[n] += (trk_filt_s[inst][1][1] - br[n]) * fwet;
                                }
                            } else {
                                for (n = 0; n < CTRL; n++) {
                                    trk_filt_s[inst][0][0] += (bl[n] - trk_filt_s[inst][0][0]) * fk;
                                    trk_filt_s[inst][0][1] += (trk_filt_s[inst][0][0] - trk_filt_s[inst][0][1]) * fk;
                                    trk_filt_s[inst][1][0] += (br[n] - trk_filt_s[inst][1][0]) * fk;
                                    trk_filt_s[inst][1][1] += (trk_filt_s[inst][1][0] - trk_filt_s[inst][1][1]) * fk;
                                    bl[n] -= trk_filt_s[inst][0][1] * fwet;
                                    br[n] -= trk_filt_s[inst][1][1] * fwet;
                                }
                            }
                        } else {
                            /* Keep filter state softly tracking signal at bypass so sweeping out never pops */
                            trk_filt_s[inst][0][0] = trk_filt_s[inst][0][1] = bl[CTRL - 1];
                            trk_filt_s[inst][1][0] = trk_filt_s[inst][1][1] = br[CTRL - 1];
                        }
                    }
                }
            }
            for (n = 0; n < CTRL; n++) {
                L[n] += bl[n];
                R[n] += br[n];
            }
            if (cs) {
                if (same_sends) {
                    f32 se = inst_se >= 0.0f ? inst_se : last_se[inst];
                    f32 sr = inst_sr >= 0.0f ? inst_sr : last_sr[inst];
                    last_se[inst] = se;
                    last_sr[inst] = sr;
                    for (n = 0; n < CTRL; n++) {
                        del_l[n] += bl[n] * se;
                        del_r[n] += br[n] * se;
                        rev_l[n] += bl[n] * sr;
                        rev_r[n] += br[n] * sr;
                    }
                } else
                    for (n = 0; n < CTRL; n++) {
                        del_l[n] += idl[n];
                        del_r[n] += idr[n];
                        rev_l[n] += irl[n];
                        rev_r[n] += irr[n];
                    }
            }
            if (stem_on) {                       /* and into its stem (USB audio) */
                f32 *sl = stem_b[stem_w][stem_of[inst]][0], *sr = stem_b[stem_w][stem_of[inst]][1];
                for (n = 0; n < CTRL; n++) {
                    sl[n] += bl[n];
                    sr[n] += br[n];
                }
            }
        }
    }

    /* Nothing below hearing goes on from here: an offset or a rumble is not a sound, but it is level, and it
     * would lean on the limiter at the end. */
    for (n = 0; n < CTRL; n++) {
        f32 x = L[n], y = R[n];
        sub_l += SUB_K * (x - sub_l);
        sub_r += SUB_K * (y - sub_r);
        if (absf(sub_l) < 1.0e-12f) sub_l = 0.0f;
        if (absf(sub_r) < 1.0e-12f) sub_r = 0.0f;
        L[n] = x - sub_l;
        R[n] = y - sub_r;
    }

    {
        uint32_t w = scope_w;
        for (n = 0; n < CTRL; n++) {
            f32 m = (L[n] + R[n]) * 0.5f, am = absf(m);
            scope[w & (SCOPE_N - 1)] = m;
            w++;
            if (am > peak)
                peak = am;
        }
        scope_w = w;
    }
    {
        f32 lv = level_out;
        lv += (peak - lv) * (peak > lv ? 0.5f : 0.02f);
        level_out = lv;
        for (i = 0; i < SQ_TRACKS; i++) {
            f32 tv = trk_meter_out[i];
            tv += (trk_pk[i] - tv) * (trk_pk[i] > tv ? 0.5f : 0.02f);
            trk_meter_out[i] = tv;
        }
        {                                        /* the pattern has FX of its own, and trigs lock them */
            static InstParams fxp;
            sq_fx(fxp.fx);
            fxp.mix[1] = st.ip[0].mix[1] & 1u;   /* fixed pattern-global LOFI Echo flag */
            fx_block_sends(L, R, cs ? del_l : 0, cs ? del_r : 0, cs ? rev_l : 0, cs ? rev_r : 0, &fxp, bpm);
        }
        if (cp[1] == 0) {
            comp_env = 0.0f;
            comp_gr_out *= 0.85f;
            if (comp_gr_out < 0.005f)
                comp_gr_out = 0.0f;
            if (comp_g != 1.0f) {
                f32 g0 = comp_g, g1 = g0 + (1.0f - g0) * 0.25f, dg, g;
                if (absf(1.0f - g1) < 0.001f)
                    g1 = 1.0f;
                dg = (g1 - g0) * (1.0f / (f32)CTRL);
                for (n = 0, g = g0; n < CTRL; n++, g += dg) {
                    L[n] *= g;
                    R[n] *= g;
                }
                if (stem_on) {
                    int k;
                    for (k = 0; k < NSTEM; k++) {
                        f32 *sl = stem_b[stem_w][k][0], *sr = stem_b[stem_w][k][1];
                        for (n = 0, g = g0; n < CTRL; n++, g += dg) {
                            sl[n] *= g;
                            sr[n] *= g;
                        }
                    }
                }
                comp_g = g1;
            }
        } else {
            static const f32 RATIOS[6] = {1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 100.0f};
            f32 inv_r = 1.0f / RATIOS[cp[1] < 6 ? cp[1] : 0];
            f32 thresh_db = -36.0f + (f32)cp[0] * 0.36f;
            f32 env = comp_env, env_db, over, gr_db, g_wet, mix, g0 = comp_g, g1, dg, g;
            if ((int)cp[2] != comp_rel_last) {
                f32 rel_s = 0.015f * exp2fx((f32)cp[2] * 0.0574f);
                comp_k_att = onepole_k(0.002f, SR);
                comp_k_rel = onepole_k(rel_s, SR);
                comp_k_hp = onepole_k(1.0f / (H1_TAU * 90.0f), SR);
                comp_rel_last = (int)cp[2];
            }
            for (n = 0; n < CTRL; n++) {
                f32 a;
                if (sc_trk >= 0) {
                    a = absf(sc_buf[n]);
                } else {
                    /* 90 Hz sidechain HPF on master bus so sub-bass does not pump the mids/highs */
                    f32 mono = (L[n] + R[n]) * 0.5f;
                    comp_sc_lp += (mono - comp_sc_lp) * comp_k_hp;
                    a = absf(mono - comp_sc_lp);
                }
                env += (a - env) * (a > env ? comp_k_att : comp_k_rel);
            }
            comp_env = env;
            env_db = 6.0206f * log2fx(maxf(env, 1.0e-6f));
            over = env_db - thresh_db;
            /* 6 dB soft knee (-3..+3 dB) for smooth analog bus glue */
            if (over <= -3.0f)
                gr_db = 0.0f;
            else if (over < 3.0f)
                gr_db = (over + 3.0f) * (over + 3.0f) * (1.0f / 12.0f) * (1.0f - inv_r);
            else
                gr_db = over * (1.0f - inv_r);
            g_wet = exp2fx(-gr_db * 0.1660964f) * exp2fx((f32)cp[3] * 0.02f);
            mix = (f32)cp[4] * 0.01f;
            g1 = 1.0f + (g_wet - 1.0f) * mix;
            dg = (g1 - g0) * (1.0f / (f32)CTRL);
            {
                f32 glue = mix * 0.55f;
                for (n = 0, g = g0; n < CTRL; n++, g += dg) {
                    f32 xl = L[n] * g, xr = R[n] * g;
                    if (glue > 0.01f) {
                        xl += (softclip(xl * 1.12f) * (1.0f / 1.12f) - xl) * glue;
                        xr += (softclip(xr * 1.12f) * (1.0f / 1.12f) - xr) * glue;
                    }
                    L[n] = xl;
                    R[n] = xr;
                }
            }
            if (stem_on && (g0 != 1.0f || g1 != 1.0f)) {
                int k;
                for (k = 0; k < NSTEM; k++) {
                    f32 *sl = stem_b[stem_w][k][0], *sr = stem_b[stem_w][k][1];
                    for (n = 0, g = g0; n < CTRL; n++, g += dg) {
                        sl[n] *= g;
                        sr[n] *= g;
                    }
                }
            }
            comp_g = g1;
            {
                f32 tgt_gr = sat(gr_db * (1.0f / 18.0f)), cg = comp_gr_out;
                cg += (tgt_gr - cg) * (tgt_gr > cg ? 0.5f : 0.08f);
                comp_gr_out = cg;
            }
        }
    }

    /* Master Bus GLUE (analog saturation) & WIDTH (M/S stereo width; smoothed, 0% CPU at defaults 0 / 100) */
    {
        static f32 mg_sm = 0.0f, mw_sm = 100.0f;
        f32 tgt_mg = (f32)master_glue, tgt_mw = (f32)master_width;
        f32 g0 = mg_sm, g1 = g0 + (tgt_mg - g0) * 0.18f;
        f32 w0 = mw_sm, w1 = w0 + (tgt_mw - w0) * 0.18f;
        if (absf(tgt_mg - g1) < 0.05f) g1 = tgt_mg;
        if (absf(tgt_mw - w1) < 0.05f) w1 = tgt_mw;
        mg_sm = g1;
        mw_sm = w1;
        if (g0 > 0.05f || g1 > 0.05f) {
            f32 g = g0, dg = (g1 - g0) * (1.0f / (f32)CTRL);
            for (n = 0; n < CTRL; n++, g += dg) {
                f32 drv = 1.0f + g * 0.032f;
                f32 inv = 1.0f / (1.0f + g * 0.015f);
                L[n] = softclip(L[n] * drv) * inv;
                R[n] = softclip(R[n] * drv) * inv;
            }
        }
        if (w0 < 99.95f || w1 < 99.95f) {
            f32 ws = w0 * 0.01f, dws = (w1 - w0) * (0.01f / (f32)CTRL);
            for (n = 0; n < CTRL; n++, ws += dws) {
                f32 mid = (L[n] + R[n]) * 0.5f;
                f32 side = (L[n] - R[n]) * 0.5f * ws;
                L[n] = mid + side;
                R[n] = mid - side;
            }
        }
    }

    if (cue_p)
        cue_block(L, R);
    if (click_env > 0.001f) {
        for (n = 0; n < CTRL; n++) {
            f32 c;                               /* wood, not a beep: the pitch drops as it lands, and it is gone in a twentieth of a second */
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
}

#ifdef H1_FUZZ
uint32_t h1_fuzz_nan;
#endif

/* The last thing before the converter. Up to half of full scale it does nothing at all, so a note or a
 * chord at an ordinary level goes out as it was made; above that it bends over into full scale and never
 * passes it. */
static inline f32 limit(f32 x)
{
    f32 a = absf(x);
    if (!(a > 0.5f))                             /* (and what is not a number is not above it: softclip makes it 0) */
        return a <= 0.5f ? x : 0.0f;
    a = 0.5f + 0.5f * softclip((a - 0.5f) * 2.0f);
    return x < 0.0f ? -a : a;
}

/* The limiter. Eight voices of most instruments, a chord with the echo up, come to two or three times full
 * scale, and the soft clip at the end then bends every peak: the crackle and the fuzz on loud chords. So the
 * mix is turned down for as long as it is too loud, and the soft clip only ever sees what is under LIM_T.
 * It looks one control block (0.7 ms) ahead: the gain that block needs is reached by the time it is heard,
 * in a straight line across the block before it, so no sample passes LIM_T and the gain never jumps. It
 * comes back up in about 100 ms. Under LIM_T (a note or two at an ordinary level) it does nothing at all. */
#define LIM_T 0.7f
#define LIM_REL 0.0145f                          /* a control block's step back towards 1 (about 50 ms) */
static f32 lim_g = 1.0f, lim_need = 1.0f;

static f32 lim_peak(const f32 *l, const f32 *r)
{
    f32 p = 0.0f;
    int i;
    for (i = 0; i < CTRL; i++) {
        f32 a = absf(l[i]), b = absf(r[i]);
        if (a > p) p = a;
        if (b > p) p = b;
    }
    return p > LIM_T ? LIM_T / p : 1.0f;         /* (not a number: 1, and limit() makes it silence) */
}

static void lim_block(f32 *L, f32 *R)
{
    static f32 NL[CTRL], NR[CTRL];               /* the next block: the one the gain looks at */
    f32 need_now = lim_need, g0 = lim_g, g1, dg;
    int i;
    for (i = 0; i < CTRL; i++) {
        L[i] = NL[i];
        R[i] = NR[i];
    }
    stem_w ^= 1u;                                /* (the stems: the block heard is the other one) */
    block(NL, NR);
    lim_need = lim_peak(NL, NR);
    g1 = g0 + (1.0f - g0) * LIM_REL;
    if (g1 > need_now) g1 = need_now;            /* this block's own peaks, and the next's */
    if (g1 > lim_need) g1 = lim_need;
    if (g1 > 0.99999f && g0 > 0.99999f) {
        lim_g = 1.0f;
        return;
    }
    dg = (g1 - g0) * (1.0f / (f32)CTRL);
    if (stem_ok[stem_w ^ 1u]) {                  /* the stems heard with this block: the same gain */
        int k;
        for (k = 0; k < 2 * NSTEM; k++) {
            f32 *x = stem_b[stem_w ^ 1u][k >> 1][k & 1], g = g0;
            for (i = 0; i < CTRL; i++) {
                g += dg;
                x[i] *= g;
            }
        }
    }
    for (i = 0; i < CTRL; i++) {
        g0 += dg;
        L[i] *= g0;
        R[i] *= g0;
    }
    lim_g = g1;
}

/* Silence, for what stalls the sound (a flash erase, ~17 ms): no voice, and the output under hearing for half a
 * second, or no voice for six (COZY's crackle never stops, and a long echo at the top of ECHO hangs on faintly:
 * by then a stall in it is lost in it). */
static volatile uint32_t quiet_n, novoice_n;     /* control blocks in a row: the output silent, no voice sounding */
int eng_silent(void)
{
    if (sq_playing())                            /* (a sparse pattern is quiet between its hits: a stall there
                                                  * would cut the next one) */
        return 0;
    return !eng_voices() && (quiet_n > (uint32_t)(SR * 0.5f) / CTRL || novoice_n > (uint32_t)(SR * 6.0f) / CTRL);
}

/* the stems of frames pos.. of the block heard, take of them, into the port's channels from frame at of this render */
static APART void stems_out(uint32_t at, uint32_t pos, uint32_t take)
{
    const f32 (*b)[2][CTRL] = stem_b[stem_w ^ 1u];
    uint32_t run = 0, i;
    int16_t *u = 0;
    if (!stem_ok[stem_w ^ 1u])
        return;                                  /* (the channels start at 0: silence) */
    for (i = 0; i < take; i++, run--, u += stem_stride) {
        int k;
        if (!run && !(u = stem_get(at + i, &run)))
            return;
        for (k = 0; k < 2 * NSTEM; k++) {
            f32 x = b[k >> 1][k & 1][pos + i] * 29491.0f;   /* 0.9 of full scale, as the master */
            int32_t v = (int32_t)(x < 0.0f ? x - 0.5f : x + 0.5f);
            u[k] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    }
}

void eng_render(int32_t *lr, uint32_t n)
{
    static f32 L[CTRL], R[CTRL];
    static uint32_t have, pos;                   /* frames of a block not yet handed out */
    uint32_t at = 0, run;
    stem_on = stem_get && stem_get(0, &run) != 0;   /* a computer records */
    while (n) {
        uint32_t take, i;
        if (!have) {
            f32 pk = 0.0f;
            lim_block(L, R);
            have = CTRL;
            pos = 0;
            for (i = 0; i < CTRL; i++)
                pk = maxf(pk, maxf(absf(L[i]), absf(R[i])));
            quiet_n = pk < 1.5e-4f ? quiet_n + 1u : 0u;     /* (about -76 dB: an echo's tail is gone to the ear) */
            novoice_n = eng_voices() ? 0u : novoice_n + 1u;
        }
        take = have < n ? have : n;
        if (stem_on)
            stems_out(at, pos, take);
        at += take;
        for (i = 0; i < take; i++) {
#ifdef H1_FUZZ
            if (L[pos + i] != L[pos + i] || R[pos + i] != R[pos + i])
                h1_fuzz_nan++;                   /* (tests/fuzz.c: a sound that stopped being numbers) */
#endif
            lr[0] = (int32_t)(limit(L[pos + i]) * 7549747.0f);        /* 0.9 of 24-bit full scale */
            lr[1] = (int32_t)(limit(R[pos + i]) * 7549747.0f);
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
    if (sample_rate) {                           /* 0: keep the rate (a state load) */
        SR = (f32)sample_rate;
        ISR = 1.0f / SR;
    }
    dsp_init();
    fx_init(SR);
    {
        uint8_t *p = (uint8_t *)ir;
        uint32_t k;
        for (k = 0; k < sizeof ir; k++)
            p[k] = 0;
        p = (uint8_t *)sql;
        for (k = 0; k < sizeof sql; k++)
            p[k] = 0;
        p = (uint8_t *)&lfo_live;
        for (k = 0; k < sizeof lfo_live; k++)
            p[k] = 0;
        p = (uint8_t *)&lfo2_live;
        for (k = 0; k < sizeof lfo2_live; k++)
            p[k] = 0;
        lfo_live_ms.init = 0;
    }
    for (i = 0; i < NINST; i++) {
        ir[i].ig = inst_gain(i);
        last_se[i] = last_sr[i] = 1.0f;
        trk_filt_s[i][0][0] = trk_filt_s[i][0][1] = trk_filt_s[i][1][0] = trk_filt_s[i][1][1] = 0.0f;
    }
    for (i = 0; i < SQ_TRACKS; i++) {
        trk_meter_out[i] = 0.0f;
        trk_drive[i] = 0;
        trk_filt[i] = 50;
    }
    comp_gr_out = 0.0f;
    comp_env = 0.0f;
    comp_g = 1.0f;
    comp_sc_lp = 0.0f;
    comp_rel_last = -1;
    master_glue = 0;
    master_width = 100;
    lim_g = lim_need = 1.0f;
    switch_instrument(st.inst < NINST ? st.inst : 0);
    for (i = 0; i < NVOICE; i++) {               /* nothing sounds and nothing runs: as the power coming on leaves it */
        voices[i].serial = 0;
        v_gl_ser[i] = 0;
        v_gl[i] = v_gr[i] = 0.0f;
        voices[i].stage = 0;
        voices[i].gate = 0;
        voices[i].seq = 0;
    }
    {
        f32 brate = SR / (f32)CTRL;
        for (i = 0; i <= 100; i++) {
            att_tab[i] = i ? onepole_k(0.002f * exp2fx((f32)i * 0.110f) * 0.491f, brate) : 1.0f;
            kd_tab[i] = onepole_k(0.004f * exp2fx((f32)i * 0.103f), brate);
            kr_tab[i] = onepole_k(0.0025f * exp2fx((f32)i * 0.109f), brate);
            matt_tab[i] = i ? onepole_k(0.001f * exp2fx((f32)i * 0.110f) * 0.491f, brate) : 1.0f;
            mdec_tab[i] = onepole_k(0.004f * exp2fx((f32)i * 0.103f), brate);
        }
    }
    vcap = eng_vcap_max();
    load_s = 0.0f;
    load_t = 0;
    midi_at_tgt = midi_at_s = 0.0f;
    clk_ext_bpm = 0.0f;
    clk_ext_phase = 0.0f;
    clk_ext_age = 1000u;
    clk_tx_acc = 0.0f;
    clk_tx_was_playing = 0;
    sus_on = 0;
    sus_keep[0] = sus_keep[1] = sus_keep[2] = sus_keep[3] = 0;
    sus_midi[0] = sus_midi[1] = sus_midi[2] = sus_midi[3] = 0;
    latched[0] = latched[1] = latched[2] = latched[3] = 0;
    latched_midi[0] = latched_midi[1] = latched_midi[2] = latched_midi[3] = 0;
    phys_down = nheld = arp_ncur = 0;
    arp_acc = 1e9f;
    sq_next.trk = 0;
    sync_tick_i = 0;
    sync_tick_f = 0.0f;
    sync_run = 0;
    lfo_ph_out[0] = lfo_ph_out[1] = 0.0f;
    sq_reset();
    free_on = 0;
    click_at = -1;
    ev_r = ev_w;                                 /* (and whatever the panel had asked for is not done) */
    cue_p = 0;
}

/* ---- for the main loop ------------------------------------------------------------------ */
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
        vis->v[i].serial = v->serial;
        vis->v[i].pitch = v->pitch;
        vis->v[i].env = v->env;
        vis->v[i].age = v->age;
    }
    for (i = 0; i < 4; i++)
        vis->k[i] = blk.k[i];
    vis->level = level_out;
    vis->lfo = lfo_out;
    vis->lfo2 = lfo2_out;
    vis->lfo_ph[0] = lfo_ph_out[0];
    vis->lfo_ph[1] = lfo_ph_out[1];
    vis->beat = beat_out;
    vis->notes = note_count;
    vis->last_pitch = last_pitch;
    vis->hand = hand_count;
    vis->hand_pitch = hand_pitch;
    for (i = 0; i < NVOICE; i++)                 /* the picture is the instrument in hand: its own notes move it */
        if (PART_INST(voices[i].part) != cur_i)
            vis->v[i].on = 0;
    vis->scope = scope;
    vis->scope_pos = (int)(scope_w & (SCOPE_N - 1));
}

void eng_mix_meters(f32 trk[8], f32 *comp_gr)
{
    int i;
    for (i = 0; i < SQ_TRACKS; i++)
        trk[i] = trk_meter_out[i];
    if (comp_gr)
        *comp_gr = comp_gr_out;
}

uint32_t eng_sounding_lo(void)
{
    uint32_t m = 0;
    int i, base = 53 + 12 * st.octave + opt[OPT_TRANS] - TRANS_MID;   /* (TRANSPOSE: still on the key played) */
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate) {
            int k = (int)voices[i].note - base;
            if (k >= 0 && k < H1_NKEYS)
                m |= 1u << k;
        }
    return m;
}

/* main loop: does a track of the pattern playing sound on this instrument */
int eng_seq_has(int inst)
{
    int j;
    for (j = 0; j < SQ_TRACKS; j++)
        if (sq_track_used(j) && PART_INST(sq_pattern()->trk[j].part) == inst)
            return 1;
    return 0;
}

uint32_t eng_voices(void)
{
    uint32_t n = 0;
    int i;
    for (i = 0; i < NVOICE; i++)
        n += voices[i].stage != 0;
    return n;
}
