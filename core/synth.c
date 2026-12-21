/* h1 - the engine: voices, envelopes, LFO, arpeggiator, the sequencer (a loop recorder and a step
 * sequencer, one at a time) and the block loop that
 * calls the current instrument. Runs in the audio interrupt; the main loop talks to it through a
 * small lock-free queue (eng_post) and reads back plain floats for the picture. */
#include "internal.h"
#include "dsp.h"
#include "seq.h"

void fx_init(f32 sr);
void fx_block(f32 *l, f32 *r, const InstParams *ip, f32 bpm);
void fx_tone_apply(f32 *l, f32 *r, f32 s[2][2], uint8_t fx3);
void fx_set_sends(const f32 *dl, const f32 *dr, const f32 *rl, const f32 *rr);
void fx_sc_block(f32 *l, f32 *r, const f32 *sl, const f32 *sr, const ScParams *p);
f32 fx_sc_gr(void);
int fx_punch_active(void);
void fx_punch_block(f32 *l, f32 *r, uint8_t mask, f32 bpm);

f32 sin_tab[SIN_N + 1];
H1State st;
Voice voices[NVOICE];
static f32 v_gain[NVOICE];                       /* per-voice smoothed mix gain (eliminates level/lvol step clicks) */
static uint8_t v_gain_ok[NVOICE];
static f32 syn_hg = 1.0f;                        /* smooth multi-track synth bus headroom (1.0 for 0-1 synth tracks -> bit-exact parity) */
f32 ks_line[NKS][2][KS_LEN] H1_POOL;   /* (only the synth pool: the string engines are not drums) */
uint32_t eng_rng = 0x2F6E2B1u;

const InstDef *const insts[NINST] = {&inst_cozy, &inst_orbit, &inst_koi, &inst_haunt, &inst_tide,
                                     &inst_pip, &inst_bonk, &inst_urchin, &inst_twang, &inst_lava,
                                     &inst_knot, &inst_ink, &inst_turbo, &inst_tilt};

/* Each algorithm against the rest, so that turning the encoder through the instruments is not a ride on
 * the volume: measured on the same phrase played on every one of them (the order is insts[]'s). */
static const f32 algo_gain[NINST][NALGO] = {           /* (0: an algorithm the instrument does not have) */
    /* COZY   */ {1.334f, 1.413f, 1.000f, 0.794f, 1.334f, 1.189f, 1.334f, 1.334f, 0.000f},
    /* ORBIT  */ {1.122f, 0.794f, 0.794f, 0.794f, 0.794f, 0.668f, 0.668f, 0.750f, 0.000f},
    /* KOI    */ {1.000f, 1.000f, 1.189f, 1.189f, 1.122f, 1.000f, 0.750f, 1.259f, 0.000f},
    /* HAUNT  */ {0.794f, 0.841f, 0.750f, 1.679f, 0.668f, 1.413f, 1.000f, 1.000f, 0.000f},
    /* TIDE   */ {1.000f, 1.000f, 1.334f, 1.259f, 0.891f, 1.334f, 1.259f, 0.841f, 0.000f},
    /* PIP    */ {0.841f, 1.000f, 1.000f, 1.000f, 0.841f, 1.585f, 1.000f, 1.000f, 0.000f},
    /* BONK   */ {0.794f, 1.000f, 1.000f, 1.000f, 0.668f, 0.794f, 0.708f, 1.000f, 0.000f},
    /* URCHIN */ {1.000f, 1.122f, 0.891f, 1.122f, 1.413f, 1.189f, 1.189f, 1.000f, 0.000f},
    /* TWANG  */ {1.000f, 1.189f, 0.841f, 0.750f, 1.000f, 1.000f, 1.000f, 1.000f, 0.000f},
    /* LAVA   */ {0.841f, 0.794f, 1.000f, 0.891f, 1.000f, 0.891f, 1.496f, 1.000f, 1.426f},
    /* KNOT   */ {1.000f, 0.891f, 1.000f, 0.668f, 0.841f, 1.259f, 0.841f, 0.841f, 0.000f},
    /* INK    */ {1.122f, 0.750f, 1.000f, 1.000f, 1.000f, 1.000f, 1.000f, 0.841f, 0.000f},
    /* TURBO  */ {1.189f, 1.000f, 1.000f, 1.189f, 1.585f, 1.000f, 1.259f, 1.000f, 0.000f},
    /* TILT   */ {0.750f, 0.668f, 0.750f, 0.750f, 1.059f, 1.000f, 1.189f, 0.447f, 0.000f},
};

static f32 SR = 44100.0f, ISR = 1.0f / 44100.0f;
static const InstDef *cur;
static int cur_i;
static volatile int pending_i = -1;
static int fade_blocks;
static Blk blk;                                  /* the numbers of the instrument in hand, for the picture */

/* What the engine keeps for each instrument while it sounds. With LAYERS on, notes that were recorded on
 * other instruments go on sounding beside the one in hand, so every one of them needs its own eased
 * knobs, LFO and envelope rates. */
typedef struct Lfo { f32 ph, sh, drift; } Lfo;
typedef struct Mod {                             /* what the LFO and ENV pages make of a control block */
    f32 kmod;                                    /* what the LFO adds to a knob, and which (-1: none) */
    int kmod_k;
    f32 vol, panmod, bend, lfo;
    f32 att, kd, sus, kr;                        /* the envelope's rates */
} Mod;
typedef struct IRun {
    Blk b;                                       /* its numbers for this control block */
    f32 knob_s[4];                               /* the knobs of the algorithm in hand, eased */
    Mod m;
    Lfo lf;                                      /* its own LFO, while it is not the one in hand */
    f32 ig;                                      /* its own volume (INST_VOL) as a gain, eased: what the mix takes of it */
    f32 last_pitch;
    uint32_t at;                                 /* the control block b is for */
    uint32_t adv;                                /* the control block its own clocks last moved in */
    uint16_t linger;                             /* control blocks its post still runs after its last voice */
    uint8_t owner;                               /* the part its block() was last called for */
} IRun;
#define LINGER 400                               /* 0.3 s */
static IRun ir[NINST];
/* a closed layer's numbers: its own LFO, envelope and knobs, as they were left (lay_set) */
typedef struct LRun { Blk b; Mod m; Lfo lf; uint32_t at; f32 g; } LRun;
static LRun lrun[NLAYER];
static uint32_t blkno = 16;
static Lfo lfo_live;                             /* the LFO of the instrument in hand: one clock across instruments */
static uint32_t lfo_rng = 0x1F0C1F0Cu;
static int lay_was;
static f32 run_time;
static uint32_t stamp_ctr;
static f32 last_pitch = 60.0f;
static volatile uint32_t note_count, hand_count;
static volatile f32 hand_pitch;
static volatile f32 level_out;
static volatile f32 lfo_out;
static volatile f32 beat_out;

static f32 scope[SCOPE_N];
static volatile uint32_t scope_w;

/* ---- the queue from the main loop ------------------------------------------------------ */
static volatile uint32_t evq[64];
static volatile uint32_t ev_w, ev_r;

static void post(uint32_t e)
{
    uint32_t w = ev_w, nx = (w + 1u) & 63u;
    if (nx == ev_r)
        return;                                  /* full: drop (64 events inside one block) */
    evq[w] = e;
    ev_w = nx;
}
void eng_post(int type, int a) { post(((uint32_t)type << 8) | ((uint32_t)a & 255u)); }
/* bits 16..22 the velocity, bit 23 "it came in over MIDI" */
void eng_post_note(int on, int note, int vel, int from_midi)
{
    post(((uint32_t)(on ? EV_NOTE_ON : EV_NOTE_OFF) << 8) | ((uint32_t)note & 127u) |
         ((uint32_t)iclamp(vel, 1, 127) << 16) | (from_midi ? 1u << 23 : 0u));
}

/* ---- MIDI out: what is played on the keys, the arpeggiator and the sequencer, on channel 1 (or MIDI's
 * CHAN). Not what came in over MIDI (a computer that sends a note in would hear it echoed back). ------ */
void (*eng_midi_fn)(uint8_t status, uint8_t d1, uint8_t d2);
void eng_mout3(uint8_t status, uint8_t d1, uint8_t d2)
{
    void (*fn)(uint8_t, uint8_t, uint8_t) = eng_midi_fn;
    if (fn)
        fn((uint8_t)(status | (opt[OPT_CHAN] ? (opt[OPT_CHAN] - 1u) & 15u : 0u)), d1, d2);
}
static void mout(int on, int note, int vel)
{
    if (note >= 0 && note < 128)
        eng_mout3(on ? 0x90u : 0x80u, (uint8_t)note, (uint8_t)(on ? iclamp(vel, 1, 127) : 0));
}

SMALL void dsp_init(void)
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
static int layers(void) { return st.seq[6] == 1; }
static uint8_t live_part(void) { return PART(cur_i, st.ip[cur_i].algo < NALGOS(cur_i) ? st.ip[cur_i].algo : 0); }
static const Blk *part_set(int part);

/* Velocity: louder, and brighter. The gain is a curve with about 20 dB between the softest note and the
 * hardest; the brightness is a low-pass on the voice (two poles, 12 dB an octave), wide open at 127, near
 * 6 kHz at 100, 2 kHz at 64 and 400 Hz at 1. The panel's keys play at 127, so they sound as they always
 * have, to the bit. */
static void vel_set(Voice *v, int vel)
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
    if (v->trk & VT_SEQ) {                       /* sequencer steps: musical x^1.5 curve & crisp drum ghost-notes (stock MIDI stays golden bit-exact) */
        v->vamp = 0.18f + 0.82f * x * sqrtfx(x);
        if (seq_inst_is_drum(PART_INST(v->part))) {
            v->vk = 1.0f;                        /* drums keep full transient snap at ghost-note velocities */
        } else {
            fc = 14000.0f * exp2fx((x - 1.0f) * 3.0f);
            v->vk = 1.0f - exp2fx(-H1_TAU * fc * ISR * 1.442695f);
        }
        return;
    }
    v->vamp = 0.1f + 0.9f * x * x;
    fc = 12000.0f * exp2fx((x - 1.0f) * 5.0f);
    v->vk = 1.0f - exp2fx(-H1_TAU * fc * ISR * 1.442695f);
}

/* A note starts, on a part: an instrument and one of its algorithms. A voice that last sounded another
 * instrument is emptied first: what an instrument keeps in a voice means nothing to the next. */
static const Blk *part_set(int part);
static const Blk *lay_set(int part, int lay);
/* The CPU guard: the port says how much of each block's time the sound took (h1_load). Kept over ~72 % for
 * a moment, fewer voices may sound at once (a new note takes over the oldest, and what is letting go dies
 * away quicker); back under 52 %, they come back one at a time (a smoothed share, a step every 24 blocks).
 * Four instruments layered on a loop could take more than the block and crackle (#66). Without a port that
 * tells it, it never steps in. */
volatile f32 eng_bend, eng_wheel;
static volatile int vcap = NVOICE;
static int fast_rel;
static f32 load_s;
static uint32_t load_t;
void eng_load(int pct)
{
    load_s += ((f32)iclamp(pct, 0, 400) - load_s) * 0.10f;
    if (pct >= 100 && vcap > 5) {                /* sustained real overrun valve down to 5 protects watchdog without yo-yoing */
        if (++load_t >= 6u) {
            load_t = 0;
            vcap--;
        }
        return;
    }
    ++load_t;
    if (load_t >= 18u && load_s > 88.0f && vcap > 8) {
        load_t = 0;
        vcap--;
    } else if (load_t >= 40u) {                  /* calm hysteresis: never oscillate vcap back and forth every beat */
        load_t = 0;
        if (load_s < 70.0f && vcap < NVOICE)
            vcap++;
    }
}
int eng_vcap(void) { return vcap; }
SMALL int eng_active_voices(void)
{
    int i, nv = 0;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage) nv++;
    return nv;
}
static int voice_key(const Voice *v);
static const Blk *trk_set(int part, int code);
static uint8_t view_pat;                         /* the pattern whose tracks a hand's notes take, while stopped */
static void locks_off(void);
static void sc_take(void);
static const SeqPat *trk_pat(void);
static uint8_t trk_of[NINST];                    /* the track each instrument was last put on; VT_NONE = none (the
                                                  * sends take it as T1; the sidechain does not hear it) */
static uint8_t trk_lk[SQ_NTRK][4];               /* each track's knobs as its last trig locked them; 0xFF: not */
static uint8_t voice_lk[NVOICE][4];              /* per-voice latched p-locks (G12): ringing voices keep their own */
/* The sequencer's echo and reverb: one set, whatever track is picked, and they stay through a stop. Taken from
 * the instrument in hand the first time, turned on the FX page from then on */
static uint8_t  mfx[4], mfx_set, mfx_open;
static uint16_t mfx_tail;                        /* blocks the set still rules after a stop or leaving, so its tail
                                                  * rings out as it was; the hand playing ends it */
#define MFX_TAIL ((uint16_t)(5.0f * SR / (f32)CTRL))
static int8_t note_trk = -1;                     /* the track the note being started or let go belongs to, -1 none */
static uint32_t sq_gate[NVOICE];                 /* remaining gate frames for Phase 3 seq voices (cleared when a slot is taken) */
static uint8_t  sq_drum_cut[NVOICE];             /* 1: sequencer drum step with LEN < 4 fast-releases on gate-off */
static uint8_t  sq_was;                          /* the sequencer ran in the last block: when it stops, its held notes let go */
static uint8_t  sq_paused;                       /* 1 after stopping sequencer playback until next live note or restart */
/* Voice pools: the synth instruments share slots 0..NSYN-1; the drum instruments (BONK, TILT) have their own
 * NDRM, so drums never steal a synth's voice and the other way round. The CPU guard's cap (vcap, of NVOICE) is
 * shared out in proportion. With only synth notes playing this is exactly stock's allocation on 8 voices. */
static int is_drum(int inst) { return seq_inst_is_drum(inst); }
static int pool_lo(int inst) { return is_drum(inst) ? NSYN : 0; }
static int is_string(int inst) { return insts[inst] == &inst_twang; }
static int pool_hi(int inst) { return is_drum(inst) ? NVOICE : is_string(inst) ? NKS : NSYN; }
static int drum_cap(void) { return vcap >= NVOICE ? NDRM : iclamp((vcap * NDRM) / NVOICE, 1, NDRM); }
static int synth_cap(void) { return vcap >= NVOICE ? NSYN : iclamp(vcap - drum_cap(), 1, NSYN); }
static int pool_cap(int inst)
{
    if (is_drum(inst))
        return drum_cap();
    int sc_ = synth_cap();
    return is_string(inst) ? (sc_ < NKS ? sc_ : NKS) : sc_;
}

static int drum_steal_prio(const Voice *v)
{
    int lane = (int)(v->note % 12u);
    if (lane == 0) return 2;                     /* BD (kick): stolen dead last */
    if (lane == 2) return 1;                     /* SD (snare): protected over hats/toms/perc */
    return 0;
}

#define V_SEQ 2                                  /* Voice.seq of a sequencer track's note: the loop's and the steps' are 1 */
static void voice_on_part(int note, int part, int seq, int lay, int vel)
{
    Voice *v = 0;
    const Blk *b;
    f32 was;
    int i, j, g, inst = PART_INST(part);
    int lo = pool_lo(inst), hi = pool_hi(inst), pcap = pool_cap(inst);
    if (note < 0 || note > 127)
        return;
    if (seq != V_SEQ && sq_paused)
        sq_paused = 0;
    uint8_t vt = note_trk >= 0 ? (uint8_t)(VT_SEQ | note_trk) : trk_of[inst];
    static uint8_t unison_dup;
    static int unison_slot = -1;
    int vmode = (!is_drum(inst) && !unison_dup) ? opt[OPT_VOICE] : VOICE_POLY;
    int legato_fresh = 0;
    if (unison_dup && unison_slot >= 0)
        v = &voices[unison_slot];
    if (note_trk < 0)
        mfx_tail = 0;
    if (vmode == VOICE_LEGATO) {
        /* Fingered legato: if a note on this (part, track) is still held, slide to the new pitch
         * without retriggering the envelope. Otherwise start fresh with no glide from an old phrase. */
        int best_leg = -1;
        uint32_t best_st = 0;
        for (i = lo; i < hi; i++)
            if (voices[i].stage && voices[i].gate && voices[i].part == part && voices[i].trk == vt &&
                voices[i].env > 0.002f && voices[i].stamp >= best_st) {
                best_st = voices[i].stamp;
                best_leg = i;
            }
        if (best_leg >= 0) {
            Voice *pv = &voices[best_leg];
            pv->target = (f32)note;
            pv->note = (uint8_t)note;
            pv->gate = 1;
            vel_set(pv, vel);
            ir[inst].last_pitch = (f32)note;
            pv->serial++;
            if (inst == cur_i) {
                last_pitch = (f32)note;
                note_count++;
                if (!seq) { hand_pitch = (f32)note; hand_count++; }
            }
            return;
        }
        legato_fresh = 1;
    }
    if (vmode == VOICE_MONO || vmode == VOICE_LEGATO) {
        /* Mono/detached-legato: reuse the active voice on this (part, track) and release any extras. */
        int best_m = -1;
        uint32_t best_st = 0;
        for (i = lo; i < hi; i++)
            if (voices[i].stage && voices[i].part == part && voices[i].trk == vt) {
                if (best_m < 0 || (voices[i].gate && !voices[best_m].gate) ||
                    (voices[i].gate == voices[best_m].gate && voices[i].stamp >= best_st)) {
                    best_st = voices[i].stamp;
                    best_m = i;
                }
            }
        if (best_m >= 0) {
            v = &voices[best_m];
            v->env = 0.0f;                       /* clean attack from 0 while v->declick smooths v->last */
            for (i = lo; i < hi; i++)
                if (i != best_m && voices[i].stage && voices[i].part == part && voices[i].trk == vt) {
                    voices[i].gate = 0;
                    voices[i].stage = 4;
                }
        }
    }
    /* Same-note / same-lane choke: on sequencer tracks (VT_SEQ), a re-hit on the same note/lane reuses
     * its own releasing slot smoothly (v->declick) so looping chords and 16th hats never double-stack.
     * Stock MIDI/HOME notes keep exact gated-only reuse so g_golden and g_pools stay bit-exact. */
    if (!unison_dup)
        for (i = lo; i < hi && !v; i++)
            if (voices[i].stage && (voices[i].gate || (vt & VT_SEQ)) &&
                voices[i].note == note && voices[i].part == part && voices[i].trk == vt)
                v = &voices[i];
    for (i = lo, j = g = 0; i < hi; i++) {
        j += voices[i].stage != 0;
        g += voices[i].stage && voices[i].gate;
    }
    for (i = lo; i < hi && !v && j < pcap; i++)     /* (past the CPU guard's cap: one is taken over instead) */
        if (!voices[i].stage)
            v = &voices[i];
    if (v && is_string(inst)) {
        /* String engines (BARD/TWANG) live in 0..NKS-1, so count all synth slots 0..NSYN-1 against synth_cap() */
        int j_all = 0, sc_ = synth_cap();
        for (i = 0; i < NSYN; i++)
            j_all += voices[i].stage != 0;
        if (j_all >= sc_) {
            int vic = -1;
            uint32_t best = 0xFFFFFFFFu;
            for (i = NKS; i < NSYN; i++)
                if (voices[i].stage && !voices[i].gate && voices[i].stamp < best) {
                    best = voices[i].stamp; vic = i;
                }
            if (vic < 0)
                for (i = NKS; i < NSYN; i++)
                    if (voices[i].stage && voices[i].stamp < best) {
                        best = voices[i].stamp; vic = i;
                    }
            if (vic >= 0) {
                voices[vic].gate = 0;
                voices[vic].stage = 4;
            }
        }
    }
    if (!v && is_drum(inst) && (vt & VT_SEQ)) {
        /* Sequencer drum stealing priority: lower lane priority (hats/toms/perc < SD < BD), releasing before held, oldest stamp */
        int best_key = 999;
        uint32_t best_st = 0xFFFFFFFFu;
        for (i = lo; i < hi; i++) {
            int key;
            if (!voices[i].stage) continue;
            key = drum_steal_prio(&voices[i]) * 2 + (voices[i].gate ? 1 : 0);
            if (key < best_key || (key == best_key && voices[i].stamp < best_st)) {
                best_key = key;
                best_st = voices[i].stamp;
                v = &voices[i];
            }
        }
    }
    if (!v && !is_drum(inst)) {
        /* Fair per-track synth stealing: count active voices per sequencer track + HOME hand overplay so playing
         * chords from HOME never mutes running sequencer tracks, and chord tracks trim before single-note tracks. */
        uint8_t tcnt[SQ_NTRK] = {0};
        int home_cnt = 0;
        int any_seq = (vt & VT_SEQ) != 0;
        for (i = lo; i < hi; i++)
            if (voices[i].stage) {
                if (voices[i].trk & VT_SEQ) {
                    tcnt[voices[i].trk & 7]++;
                    any_seq = 1;
                } else {
                    home_cnt++;
                }
            }
        if (any_seq) {
            /* Rank (lower = stolen first):
             *   0: releasing voice on HOME or a track holding >= 2 voices
             *   1: releasing voice on a single-voice track
             *   2: held HOME voice when HOME already has >= 2 voices (protects running SEQ tracks from HOME chords!)
             *   3: held voice on a track holding >= 2 voices (steal from busiest track first)
             *   4: sole held HOME voice
             *   5: sole held voice of a sequencer track (absolute last resort) */
            int best_rank = 99, best_cnt = -1;
            uint32_t best_st = 0xFFFFFFFFu;
            for (i = lo; i < hi; i++) {
                int is_sq, c, rank;
                if (!voices[i].stage) continue;
                is_sq = (voices[i].trk & VT_SEQ) != 0;
                c = is_sq ? (int)tcnt[voices[i].trk & 7] : home_cnt;
                if (!voices[i].gate)
                    rank = (!is_sq || c >= 2) ? 0 : 1;
                else if (!is_sq)
                    rank = (c >= 2) ? 2 : 4;
                else
                    rank = (c >= 2) ? 3 : 5;
                if (rank < best_rank ||
                    (rank == best_rank && rank == 3 && c > best_cnt) ||
                    (rank == best_rank && (rank != 3 || c == best_cnt) && voices[i].stamp < best_st)) {
                    best_rank = rank;
                    best_cnt = c;
                    best_st = voices[i].stamp;
                    v = &voices[i];
                }
            }
        }
    }
    if (!v && g < pcap) {                        /* (and with as many held as the cap, the oldest held one) */
        uint32_t best = 0xFFFFFFFFu;
        for (i = lo; i < hi; i++)
            if (voices[i].stage && !voices[i].gate && voices[i].stamp < best) {
                best = voices[i].stamp;
                v = &voices[i];
            }
    }
    if (!v) {
        uint32_t best = 0xFFFFFFFFu;
        for (i = lo; i < hi; i++)
            if (voices[i].stage && voices[i].stamp < best) {
                best = voices[i].stamp;
                v = &voices[i];
            }
    }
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
        if (idx < NKS)
            for (j = 0; j < KS_LEN; j++)
                ks_line[idx][0][j] = ks_line[idx][1][j] = 0.0f;
    }
    v->last = was;
    v->declick = was != 0.0f;
    v->part = (uint8_t)part;
    sq_gate[v->idx] = 0u;                        /* a stolen slot does not inherit the old note's gate */
    sq_drum_cut[v->idx] = 0u;
    v->seq = (uint8_t)seq;
    v->lay = (uint8_t)lay;
    v->trk = vt;
    for (j = 0; j < 4; j++)
        voice_lk[v->idx][j] = (vt & VT_SEQ) ? trk_lk[vt & 7][j] : 0xFFu;
    v->glide = 0;
    vel_set(v, vel);
    v->target = (f32)note;
    if (legato_fresh) {
        v->pitch = (f32)note;
        if (inst == cur_i) last_pitch = (f32)note;
    } else if (inst == cur_i) {
        v->pitch = st.keys[2] ? last_pitch : (f32)note;
        last_pitch = (f32)note;
    } else                                       /* (a glide is from the instrument's own last note) */
        v->pitch = st.keys[2] && ir[inst].last_pitch > 0.0f ? ir[inst].last_pitch : (f32)note;
    ir[inst].last_pitch = (f32)note;
    v->note = (uint8_t)note;
    v->gate = 1;
    v->stage = 1;
    v->age = 0.0f;
    v_gain_ok[v->idx] = 0u;
    v->stamp = ++stamp_ctr;
    v->pan = clampf(((f32)note - 64.0f) * (1.0f / 40.0f), -0.45f, 0.45f);
    v->r1 = rng_f(&eng_rng);
    v->r2 = rng_f(&eng_rng);
    /* (a closed layer's note starts on the layer's own settings, as it then sounds: an instrument that reads
     * its knobs at the note, as TILT's BOUNCE does, would take the hand's otherwise, #52) */
    i = voice_key(v) >> 8;
    b = i >= 32 ? trk_set(part, i - 32) : i ? lay_set(part, lay) : part_set(part);
    insts[inst]->note(v, b);
    v->serial++;
    if (inst == cur_i) {
        note_count++;                            /* (the picture's count: the notes of the instrument it shows) */
        if (!seq) {
            hand_pitch = (f32)note;
            hand_count++;
        }
    }
    if (vmode == VOICE_UNISON && !unison_dup && !is_string(inst)) {
        /* Stack a second slightly detuned equal-power voice (-3 dB each, zero +6 dB clipping).
         * Reuse any existing duplicate slot of this same note so rapid taps never exhaust pcap. */
        int active = 0, slot2 = -1, free_slot = -1;
        for (i = lo; i < hi; i++) {
            if (&voices[i] != v && voices[i].stage && voices[i].part == part &&
                voices[i].note == note && voices[i].trk == vt) {
                if (slot2 < 0) slot2 = i;
                else { voices[i].gate = 0; voices[i].stage = 4; }
            }
            if (voices[i].stage) active++;
            else if (free_slot < 0) free_slot = i;
        }
        if (slot2 < 0 && free_slot >= 0 && active < pcap)
            slot2 = free_slot;
        if (slot2 >= 0) {
            f32 base_pan = v->pan;
            f32 ug = (inst == 0) ? 0.42f : 0.62f; /* COZY unison gets -3.4 dB extra headroom so BONK/TILT kicks cut cleanly at VOL 100% */
            v->vamp *= ug;
            v->pan = clampf(base_pan - 0.18f, -0.45f, 0.45f);
            v->target = (f32)note - 0.05f;
            v->pitch -= 0.05f;
            unison_dup = 1;
            unison_slot = slot2;
            voice_on_part(note, part, seq, lay, vel);
            unison_slot = -1;
            unison_dup = 0;
            if (voices[slot2].stage && voices[slot2].part == part &&
                voices[slot2].note == note && voices[slot2].trk == vt) {
                voices[slot2].vamp *= ug;
                voices[slot2].target = (f32)note + 0.07f;
                voices[slot2].pitch += 0.07f;
                voices[slot2].pan = clampf(base_pan + 0.18f, -0.45f, 0.45f);
                voices[slot2].ph[0] = fractf(voices[slot2].ph[0] + 0.25f);
                voices[slot2].ph[1] = fractf(voices[slot2].ph[1] + 0.50f);
                voices[slot2].ph[2] = fractf(voices[slot2].ph[2] + 0.75f);
                voices[slot2].ph[3] = fractf(voices[slot2].ph[3] + 0.125f);
            }
        }
    }
}

static void voice_off_part(int note, int part, int lay)   /* the sequencer lets go of a note it started */
{
    int i;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate && voices[i].seq && voices[i].note == note && voices[i].part == part &&
            voices[i].lay == lay && (note_trk < 0 || voices[i].trk == (uint8_t)(VT_SEQ | note_trk))) {
            voices[i].gate = 0;
            voices[i].stage = 4;
        }
}

static void voice_on(int note, int vel) { voice_on_part(note, live_part(), 0, 0, vel); }

/* a note played by hand, or by the arpeggiator, ends: whatever algorithm it began on */
static void voice_off(int note)
{
    int i;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate && !voices[i].seq && voices[i].note == note && PART_INST(voices[i].part) == cur_i) {
            voices[i].gate = 0;
            voices[i].stage = 4;
        }
}

static void voices_release_all(void)
{
    int i;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage) {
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
static int arp_was;
static const f32 RATE_TICKS[6] = {96.0f, 48.0f, 32.0f, 24.0f, 16.0f, 12.0f};

static void arp_take(int note, int on, int vel);  /* (the loop recorder, below) */

static void arp_release(void)
{
    int i;
    for (i = 0; i < arp_ncur; i++) {
        voice_off(arp_cur[i]);
        mout(0, arp_cur[i], 0);
        arp_take(arp_cur[i], 0, 0);
    }
    arp_ncur = 0;
}

static void arp_play(int note, int vel)
{
    voice_on(note, vel);
    mout(1, note, vel);
    arp_take(note, 1, vel);
    arp_cur[arp_ncur++] = (uint8_t)note;
}

static void arp_fire(const InstParams *ip, f32 len)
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

static void unlatch(void);
static void arp_tick(const InstParams *ip, f32 dticks)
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
            arp_acc = 0.0f;
            arp_stepn = 0;
        } else
            arp_acc -= len;
        arp_fire(ip, (arp_stepn & 1) ? step * (1.0f - sw) : step * (1.0f + sw));
        arp_stepn++;
    }
}

/* a note after the latch and the loop: to the arpeggiator when it runs, else to a voice (and out, unless
 * it came in over MIDI) */
static void route(int note, int on, int vel, int from_midi)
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

static int step_per_bar(void) { return seq_bar_ticks() / seq_grid_ticks(); }
static int loop_bars(void) { return 1 << (st.seq[1] < 8 ? st.seq[1] : 1); }   /* 1, 2, 4 ... 128 */
static int step_bars(void)
{
    int bars = loop_bars(), pb = step_per_bar();
    while (bars > 1 && bars * pb > NSTEP)
        bars >>= 1;
    return bars;
}
static int step_count(void) { return imin(NSTEP, step_bars() * step_per_bar()); }

/* ---- loop recorder -------------------------------------------------------------------- */
/* on: bit 0 = on, bit 7 = recorded this pass; part: what it was played on; lay: the layer (0 none); vel: 1..127 */
typedef struct LEv { uint16_t tick; uint8_t note; uint8_t on; uint8_t part, lay, vel, rsv; } LEv;
/* The events are kept in order of tick (a new one goes in after those of its tick), so a block finds the
 * ones it plays by halving instead of reading them all: with 2048 of them, reading every one in every
 * block would cost the sound more than the loop itself. */
static struct { uint8_t head[12]; LEv ev[NLEV]; } loop_mem;   /* the saved loop's own bytes (eng_loop_blob) */
#define lev loop_mem.ev
static int nlev;
typedef char loop_max_is_h1s[H1_LOOP_MAX == 12u + 8u * NLEV ? 1 : -1];
typedef char lev_is_8_bytes[sizeof(LEv) == 8 && sizeof loop_mem == 12 + 8 * NLEV ? 1 : -1];
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "the loop's events are saved as they lie in RAM: little-endian only"
#endif
static volatile uint32_t loop_gen;               /* changes with what is recorded: the loop is saved when it moves */
static volatile uint32_t loop_full;              /* counts the note-ons a full loop turned away (the UI says so) */
static uint8_t rec_part[128], rec_lay[128];      /* where each note held in a take went in, for its note-off */
static uint32_t rec_open[4];                     /* notes whose note-on went in and whose note-off has room kept */
static int nopen;

static f32 take_len, take_left;                 /* a short take (take_fit): its length, what is left of it */
#define TAKE_TAG 1u                              /* LEv.rsv of a short take's notes, until it is repeated out */
static void take_close(void);
static void rec_forget(void)
{
    int i;
    rec_open[0] = rec_open[1] = rec_open[2] = rec_open[3] = 0;
    nopen = 0;
    if (take_left > 0.0f)                        /* (a short take given up: its notes stay, once, as recorded) */
        for (i = 0; i < nlev; i++)
            lev[i].rsv = 0;
    take_len = take_left = 0.0f;
}

/* the first event at or after tick t */
static int lev_find(f32 t)
{
    int lo = 0, hi = nlev;
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        if ((f32)lev[mid].tick < t)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

/* room for one more, in order: after every event of its tick or before (0: no room) */
static LEv *lev_insert(uint16_t tick)
{
    int i = nlev;
    if (nlev >= NLEV)
        return 0;
    while (i > 0 && lev[i - 1].tick > tick) {
        lev[i] = lev[i - 1];
        i--;
    }
    nlev++;
    return &lev[i];
}

/* ---- layers ----------------------------------------------------------------------------------
 * With LAYERS on, every take on a part is a layer of its own (st.layer): the part, and once the take is over
 * that part's knobs, ENV and LFO as they were. So a bass and a pad can both be COZY on the same algorithm,
 * each with its own envelope. Notes keep the layer they went in on (LEv.lay, st.step_lay). */
static void layer_snap(Layer *l)
{
    int inst = PART_INST(l->part), a = PART_ALGO(l->part), k;
    for (k = 0; k < 4; k++) {
        l->knob[k] = KNOBS(inst, a)[k];
        l->env[k] = st.ip[inst].env[k];
        l->lfo[k] = st.ip[inst].lfo[k];
    }
}

/* every open take ends: its layers keep the settings they have now */
static void layers_close(void)
{
    int i;
    for (i = 0; i < NLAYER; i++)
        if (st.layer[i].open) {
            layer_snap(&st.layer[i]);
            st.layer[i].open = 0;
        }
}

/* the layers no recorded note is on (in the loop or the steps) let go, all of their settings with them: after
 * a clear, so the layer view shows only what is there and a mute or solo left behind hushes nothing (#55, #71) */
/* a layer gone: out of SONG's parts (its slot taken again later is a new layer to the song) */
static void song_drop(int i)
{
    int j;
    songp.known &= (uint16_t)~(1u << i);
    for (j = 0; j < NSONG; j++)
        songp.mask[j] &= (uint16_t)~(1u << i);
}

static APART void layers_tidy(void)
{
    uint8_t used[NLAYER];
    int i, j;
    for (i = 0; i < NLAYER; i++)
        used[i] = 0;
    for (i = 0; i < nlev; i++)
        if (lev[i].lay)
            used[(lev[i].lay - 1) & (NLAYER - 1)] = 1;
    for (i = 0; i < NSTEP; i++)
        for (j = 0; j < NSNOTE; j++)
            if (st.steps[i][j] && st.step_lay[i][j])
                used[(st.step_lay[i][j] - 1) & (NLAYER - 1)] = 1;
    for (i = 0; i < NLAYER; i++)
        if (!used[i] && !st.layer[i].open) {
            uint8_t *p = (uint8_t *)&st.layer[i];
            song_drop(i);
            for (j = 0; j < (int)sizeof(Layer); j++)
                p[j] = 0;
        }
}

/* the layer what is played now goes into: the open one of the part in hand, or a new one. 0 when there is no
 * room (then the notes follow their part as it is, as they did before layers had settings) */
static int layer_take(void)
{
    int part = live_part(), i;
    for (i = 0; i < NLAYER; i++)
        if (st.layer[i].part == part && st.layer[i].open)
            return i + 1;
    for (i = 0; i < NLAYER && st.layer[i].part; i++)
        ;
    if (i == NLAYER) {                           /* full: the layers no recorded note is on any more are let go */
        layers_tidy();
        for (i = 0; i < NLAYER && st.layer[i].part; i++)
            ;
        if (i == NLAYER)
            return 0;
    }
    st.layer[i].part = (uint8_t)part;
    st.layer[i].open = 1;
    st.layer[i].rsv[0] = st.layer[i].rsv[1] = 0; /* (a new layer: at full, heard) */
    layer_snap(&st.layer[i]);
    return i + 1;
}

/* a recorded note's layer, if it is still the layer of that part */
static int layer_of(int lay, int part)
{
    return lay >= 1 && lay <= NLAYER && st.layer[lay - 1].part == part ? lay : 0;
}

/* The layer view (0.3.1): a layer muted, or another soloed, plays nothing (its notes are skipped, as a
 * muted track's are); its volume is a gain on its voices in the mix. Only with LAYERS on: off, every
 * note follows the hand, layers or not. */
static uint32_t lay_hushed;                      /* bit l - 1: layer l is not heard, as of this block */
SongParts songp;
static int song_cur;                             /* the part playing (not saved: a song starts at its first) */
SMALL int eng_song_part(void) { return songp.n ? song_cur % songp.n : 0; }
static void lay_hush_set(void);
static void song_next(void)
{
    if (songp.on && songp.n) {
        song_cur = (song_cur + 1) % songp.n;
        lay_hush_set();
    }
}
static void lay_hush_set(void)
{
    uint32_t solo = 0, mute = 0;
    int i;
    for (i = 0; i < NLAYER; i++)
        if (st.layer[i].part) {
            if (st.layer[i].rsv[1] & LAY_SOLO) solo |= 1u << i;
            if (st.layer[i].rsv[1] & LAY_MUTE) mute |= 1u << i;
        }
    if (songp.on && songp.n && !solo)            /* SONG: the part says what is heard (a solo still wins) */
        mute = songp.known & ~songp.mask[song_cur % songp.n];
    lay_hushed = layers() ? (solo ? ~solo : mute) : 0u;
}
static int lay_hush(int lay) { return lay >= 1 && lay <= NLAYER && (lay_hushed >> (lay - 1) & 1u); }
static f32 lay_gain(int lay)
{
    f32 c = (f32)(100 - iclamp(st.layer[(lay - 1) & (NLAYER - 1)].rsv[0], 0, 100)) * 0.01f;
    return c * c;
}
static volatile int loop_state = LOOP_EMPTY;
static volatile f32 loop_pos, loop_len = 768.0f;
static uint32_t loop_held[4];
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
static int loop_fresh;                           /* the take about to start replaces the loop */

static void loop_release(void)
{
    int n;
    for (n = 0; n < 128; n++)
        if (loop_held[n >> 5] & (1u << (n & 31)))
            route(n, 0, 0, 0);
    loop_held[0] = loop_held[1] = loop_held[2] = loop_held[3] = 0;
    for (n = 0; n < NVOICE; n++)                 /* and with LAYERS, the voices it started itself */
        if (voices[n].stage && voices[n].gate && voices[n].seq) {
            voices[n].gate = 0;
            voices[n].stage = 4;
            mout(0, voices[n].note, 0);
        }
}

static void loop_play_range(f32 a, f32 b)
{
    int i;
    for (i = lev_find(a); i < nlev && (f32)lev[i].tick < b; i++) {
        if (!(lev[i].on & 0x80)) {
            int n = lev[i].note, vel = lev[i].vel ? lev[i].vel : 127;
            if (layers()) {                      /* each note on the part it was played on, past the arpeggiator */
                int part = lev[i].part ? lev[i].part : live_part(), lay = layer_of(lev[i].lay, part);
                if (lev[i].on & 1) {
                    if (lay_hush(lay))
                        continue;
                    voice_on_part(n, part, 1, lay, vel);
                    mout(1, n, vel);
                } else {
                    voice_off_part(n, part, lay);
                    mout(0, n, 0);
                }
            } else if (lev[i].on & 1) {
                loop_held[n >> 5] |= 1u << (n & 31);
                route(n, 1, vel, 0);
            } else if (loop_held[n >> 5] & (1u << (n & 31))) {
                loop_held[n >> 5] &= ~(1u << (n & 31));
                route(n, 0, 0, 0);
            }
        }
    }
}

static void loop_tick(f32 dticks)
{
    f32 a, b;
    int i, s = loop_state;
    if (s != LOOP_REC && s != LOOP_PLAY && s != LOOP_DUB)
        return;
    a = loop_pos;
    b = a + dticks;
    if (s != LOOP_REC)
        loop_play_range(a, b);
    if (s == LOOP_DUB && take_left > 0.0f && (take_left -= dticks) <= 0.0f) {
        loop_pos = b < loop_len ? b : b - loop_len;   /* (the take's end, where its held notes end) */
        take_close();
    }
    click_run(b, s == LOOP_PLAY ? click_mode() == CLICK_ON : click_mode() != CLICK_OFF);
    if (b >= loop_len) {
        b -= loop_len;
        loop_release();
        for (i = 0; i < nlev; i++)
            lev[i].on &= 0x7F;
        if (s == LOOP_REC) {
            loop_state = LOOP_PLAY;
            rec_forget();
            layers_close();
        }
        click_at = -1;
        song_next();                             /* SONG: the next part, as it comes round */
        loop_play_range(0.0f, b);
    }
    loop_pos = b;
}

static int arp_recorded(void);
static void loop_record(int note, int on, int vel)
{
    static const f32 Q[3] = {0.0f, 24.0f, 48.0f};
    f32 t = loop_pos, q = Q[st.seq[3] < 3 ? st.seq[3] : 0];
    if (q > 0.0f && arp_recorded())              /* the arpeggiator's notes to its own RATE, not to SNAP's 1/16: its */
        q = RATE_TICKS[st.ip[cur_i].arp[1] < 6 ? st.ip[cur_i].arp[1] : 3];   /* triplets and 1/32s kept (#49) */
    int part, lay, kept;
    LEv *e;
    note &= 127;
    kept = (rec_open[note >> 5] >> (note & 31)) & 1;
    if (on) {                                    /* a note-on keeps room for its note-off: none ever goes missing */
        if (kept || nlev + nopen + 2 > NLEV) {
            if (!kept)
                loop_full++;
            return;
        }
    } else if (!kept && nlev + nopen + 1 > NLEV)
        return;
    if (on) {                                    /* (its note-off goes in where it did, whatever is in hand by then) */
        part = live_part();
        lay = layers() ? layer_take() : 0;
        rec_part[note] = (uint8_t)part;
        rec_lay[note] = (uint8_t)lay;
    } else {
        part = rec_part[note] ? rec_part[note] : live_part();
        lay = layer_of(rec_lay[note], part);     /* (a note-on from an earlier take: its layer may be another's now) */
    }
    if (on && q > 0.0f) {
        t = (f32)ifloor(t / q + 0.5f) * q;
        if (t >= loop_len)
            t -= loop_len;
    }
    if (kept) {                                  /* (the room it kept is the room it takes) */
        rec_open[note >> 5] &= ~(1u << (note & 31));
        nopen--;
    }
    e = lev_insert((uint16_t)t);
    if (!e)
        return;
    e->tick = (uint16_t)t;
    e->note = (uint8_t)note;
    e->on = (uint8_t)((on ? 1 : 0) | 0x80);
    e->part = (uint8_t)part;
    e->lay = (uint8_t)lay;
    e->vel = (uint8_t)(on ? iclamp(vel, 1, 127) : 0);
    e->rsv = take_left > 0.0f ? TAKE_TAG : 0u;
    if (on) {
        rec_open[note >> 5] |= 1u << (note & 31);
        nopen++;
    }
    loop_gen++;
}

/* ---- a take's own length (0.4.0, #69): with LAYERS on and a loop there, BARS is the next take's length.
 * Longer than the loop: the loop is repeated out to it first (each layer plays again, as it was) and the take
 * goes on over all of it. Shorter: the take closes itself once that long, and what it recorded is repeated
 * out over the loop (a 2-bar drum under 16 bars). Bars are powers of two, so one always divides the other;
 * a meter changed since (no whole number of takes in the loop) leaves the take as long as the loop. */

static void loop_extend(f32 want)               /* every event again, a loop's length on, out to want */
{
    int n0 = nlev, k, i, copies = (int)(want / loop_len + 0.5f);
    for (k = 1; k < copies; k++)
        for (i = 0; i < n0; i++) {
            if (nlev + nopen + 1 > NLEV) {
                loop_full++;
                goto done;
            }
            lev[nlev] = lev[i];                  /* (each copy after the last, a loop later: still in order) */
            lev[nlev].tick = (uint16_t)(lev[i].tick + (f32)k * loop_len);
            lev[nlev].on &= 0x7F;
            nlev++;
        }
done:
    loop_len = want;
    loop_gen++;
}

static void take_fit(void)                       /* at a take's start over a loop: BARS against the loop */
{
    f32 want = (f32)(loop_bars() * seq_bar_ticks()), r;
    take_len = take_left = 0.0f;
    if (!layers() || !nlev || want == loop_len)
        return;
    r = want > loop_len ? want / loop_len : loop_len / want;
    if (r != (f32)(int)r)
        return;
    if (want > loop_len)
        loop_extend(want);
    else
        take_len = take_left = want;
}

static void loop_record(int note, int on, int vel);
static void take_close(void)                     /* a short take, its length up: closed, and repeated out */
{
    int i, k, n, copies = (int)(loop_len / take_len + 0.5f);
    for (i = 0; i < 128; i++)                    /* (keys still down: their notes end here, in the take) */
        if (rec_open[i >> 5] >> (i & 31) & 1u)
            loop_record(i, 0, 0);
    n = nlev;
    for (i = 0; i < n; i++) {
        int j;
        LEv e;
        for (j = 0; j < nlev && lev[j].rsv != TAKE_TAG; j++)
            ;
        if (j == nlev)
            break;
        lev[j].rsv = 0;
        lev[j].on &= 0x7F;                       /* (heard from now on, as a closed take's notes are) */
        e = lev[j];
        for (k = 1; k < copies; k++) {
            f32 t = (f32)e.tick + (f32)k * take_len;
            LEv *d;
            if (t >= loop_len)
                t -= loop_len;
            if (nlev + nopen + 1 > NLEV) {
                loop_full++;
                break;
            }
            d = lev_insert((uint16_t)t);
            *d = e;
            d->tick = (uint16_t)t;
        }
    }
    take_len = take_left = 0.0f;
    loop_state = LOOP_PLAY;
    rec_forget();
    layers_close();
    loop_gen++;
}

/* With LAYERS a take is played back note for note, past the arpeggiator, so what goes into it is what
 * the arpeggiator played, not the keys that were held. */
static int arp_recorded(void) { return layers() && st.ip[cur_i].arp[0] != 0; }
static void arp_take(int note, int on, int vel)
{
    if (arp_recorded() && st.seq[0] != SEQ_STEP && (loop_state == LOOP_REC || loop_state == LOOP_DUB))
        loop_record(note, on, vel);
}

static void loop_stop(void)
{
    rec_forget();
    loop_release();
    loop_state = nlev ? LOOP_IDLE : LOOP_EMPTY;
    loop_pos = 0.0f;
    layers_close();
}

/* ---- step sequencer -------------------------------------------------------------------------
 * A row of steps, st.steps, up to four notes each. Stopped with WRITE on, a key (or a chord)
 * fills the step under the cursor and the cursor moves on when the hand lifts; running with
 * WRITE on, what is played lands on the nearest step. */
static volatile int step_playing, step_write, step_cursor, step_at;
static f32 step_acc, step_off;
static uint8_t step_snd[NSNOTE], step_sp[NSNOTE], step_sl[NSNOTE];   /* the notes the step holds, the part of each (0:
                                                                         * through route) and its layer */
static int step_nsnd, step_gesture;

static void step_release(void)
{
    int i;
    for (i = 0; i < step_nsnd; i++) {
        if (step_sp[i]) {
            voice_off_part(step_snd[i], step_sp[i], step_sl[i]);
            mout(0, step_snd[i], 0);
        } else
            route(step_snd[i], 0, 0, 0);
    }
    step_nsnd = 0;
}

static void step_fire(int i, f32 len)
{
    int j;
    step_release();
    for (j = 0; j < NSNOTE; j++)
        if (st.steps[i][j]) {
            int n = st.steps[i][j] - 1, part = 0, lay = 0, vel = st.step_vel[i][j] ? st.step_vel[i][j] : 127;
            if (layers()) {
                part = part_ok(st.step_part[i][j]) ? st.step_part[i][j] : live_part();
                lay = layer_of(st.step_lay[i][j], part);
                if (lay_hush(lay))
                    continue;
                voice_on_part(n, part, 1, lay, vel);
                mout(1, n, vel);
            } else
                route(n, 1, vel, 0);
            step_snd[step_nsnd] = (uint8_t)n;
            step_sl[step_nsnd] = (uint8_t)lay;
            step_sp[step_nsnd++] = (uint8_t)part;
        }
    step_off = len;
}

/* everything the sequencer holds, however it started it */
static void seq_release_all(void)
{
    loop_release();
    step_release();
}

static f32 step_len(int i)
{
    f32 g = (f32)seq_grid_ticks(), sw = st.seq[4] < 2 ? (f32)st.glo[1] * 0.01f * 0.34f : 0.0f;
    return (i & 1) ? g * (1.0f - sw) : g * (1.0f + sw);
}

static void step_stop(void)
{
    step_release();
    step_playing = 0;
    step_at = 0;
    step_acc = 0.0f;
}

static void step_tick(f32 dticks)
{
    int n = step_count();
    if (step_nsnd) {
        step_off -= dticks;
        if (step_off <= 0.0f)
            step_release();
    }
    if (step_cursor >= n)
        step_cursor = 0;
    if (!step_playing)
        return;
    step_acc += dticks;
    if (step_at >= n || step_acc >= step_len(step_at)) {
        int at = step_at;
        step_acc = at >= n ? 0.0f : step_acc - step_len(at);
        at = at + 1 >= n ? 0 : at + 1;
        if (at == 0) {
            click_at = -1;
            song_next();                         /* SONG: the next part, as the pattern comes round */
        }
        step_at = at;
        step_fire(at, step_len(at) * 0.85f);
    }
    click_run((f32)(step_at * seq_grid_ticks()) + step_acc, click_mode() == CLICK_ON);
}

/* with nothing playing, the metronome keeps its own bar: while a take is armed, or always if it is ON */
static void free_tick(f32 dticks)
{
    int cm = click_mode(), s = loop_state, run;
    if (st.seq[0] == SEQ_STEP)
        run = !step_playing && cm == CLICK_ON;
    else
        run = (s == LOOP_ARMED && cm != CLICK_OFF) || ((s == LOOP_EMPTY || s == LOOP_IDLE) && cm == CLICK_ON);
    if (!run) {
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

static void step_put(int i, int note, int vel)
{
    int j, part = live_part();
    for (j = 0; j < NSNOTE; j++)
        if (st.steps[i][j] == note + 1 && (!layers() || st.step_part[i][j] == part)) {
            st.step_vel[i][j] = (uint8_t)iclamp(vel, 1, 127);
            return;
        }
    for (j = 0; j < NSNOTE - 1 && st.steps[i][j]; j++)
        ;
    st.steps[i][j] = (uint8_t)(note + 1);
    st.step_part[i][j] = (uint8_t)part;
    st.step_vel[i][j] = (uint8_t)iclamp(vel, 1, 127);
    st.step_lay[i][j] = (uint8_t)(layers() ? layer_take() : 0);
}

static APART void step_clear(int i)
{
    int j;
    for (j = 0; j < NSNOTE; j++)
        st.steps[i][j] = st.step_part[i][j] = st.step_vel[i][j] = st.step_lay[i][j] = 0;
}

/* a note's instrument: the one it was played on, or with none kept, the one in hand */
static int tag_inst(int part) { return part_ok((uint32_t)part) ? PART_INST(part) : cur_i; }

/* only the notes of one instrument out of a step: the others close up */
static APART void step_clear_inst(int i, int inst)
{
    int j, k = 0;
    for (j = 0; j < NSNOTE; j++)
        if (st.steps[i][j] && tag_inst(st.step_part[i][j]) != inst) {
            st.steps[i][k] = st.steps[i][j];
            st.step_part[i][k] = st.step_part[i][j];
            st.step_vel[i][k] = st.step_vel[i][j];
            st.step_lay[i][k] = st.step_lay[i][j];
            k++;
        }
    for (; k < NSNOTE; k++)
        st.steps[i][k] = st.step_part[i][k] = st.step_vel[i][k] = st.step_lay[i][k] = 0;
}

/* a new chord on a step, or a rest: with LAYERS only the instrument in hand gives up its place there */
static void step_empty(int i)
{
    if (layers())
        step_clear_inst(i, cur_i);
    else
        step_clear(i);
}

static void step_record(int note, int on, int vel)
{
    int n = step_count();
    if (step_playing) {
        if (on) {
            int i = step_at;
            if (step_acc > step_len(i) * 0.5f)
                i = i + 1 >= n ? 0 : i + 1;
            step_put(i, note, vel);
        }
        return;
    }
    if (on) {
        if (step_gesture++ == 0)
            step_empty(step_cursor);
        step_put(step_cursor, note, vel);
    } else if (step_gesture > 0 && --step_gesture == 0)
        step_cursor = step_cursor + 1 >= n ? 0 : step_cursor + 1;
}

/* ---- live notes: the latch, then the recorder, then route -------------------------------- */
static uint32_t latched[4];
static int phys_down;

static void eff_note(int note, int on, int vel, int from_midi)
{
    if (st.seq[0] == SEQ_STEP) {
        if (step_write)
            step_record(note, on, vel);
        route(note, on, vel, from_midi);
        return;
    }
    if (on && loop_state == LOOP_ARMED && loop_fresh && nlev && layers()) {
        int i;                                   /* LAYERS: a take over a stopped loop joins it from the top, */
        for (i = 0; i < nlev; i++)               /* and nothing is erased (holding REC is what clears) */
            lev[i].on &= 0x7F;
        loop_pos = 0.0f;
        click_at = -1;
        loop_state = LOOP_DUB;
        arp_acc = 1e9f;
        song_cur = 0;
        take_fit();
    }
    if (on && loop_state == LOOP_ARMED) {
        if (loop_fresh) {
            nlev = 0;
            rec_forget();
            loop_gen++;
        }
        loop_len = (f32)(loop_bars() * seq_bar_ticks());
        loop_pos = 0.0f;
        click_at = -1;
        if (free_on && free_pos < (f32)(seq_bar_ticks() - 48)) {
            loop_pos = free_pos;                 /* the click was counting: the take starts on its bar, not on your first note */
            click_at = (int)free_pos / 24;
        }
        loop_state = LOOP_REC;
        arp_acc = 1e9f;
    }
    if ((loop_state == LOOP_REC || loop_state == LOOP_DUB) && !arp_recorded())
        loop_record(note, on, vel);
    route(note, on, vel, from_midi);
}

static uint32_t latched_midi[4];                 /* (which latched notes came in over MIDI: their note-off is not sent) */
static void unlatch(void)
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
static uint32_t sus_keep[4];
static int sus_on;
static void live_note(int note, int on, int vel, int from_midi);
static void sustain(int down)
{
    int n;
    sus_on = down;
    if (down)
        return;
    for (n = 0; n < 128; n++)
        if (sus_keep[n >> 5] & (1u << (n & 31))) {
            sus_keep[n >> 5] &= ~(1u << (n & 31));
            live_note(n, 0, 0, 0);
        }
}

/* KEYS HOLD: OFF, ON (what is played stays until the next), ARP (the same, only while the ARP runs) */
static int hold_on(void) { return st.keys[3] == 1 || (st.keys[3] == 2 && st.ip[cur_i].arp[0]); }

static void live_note(int note, int on, int vel, int from_midi)
{
    uint32_t bit = 1u << (note & 31);
    if (on)
        sus_keep[note >> 5 & 3] &= ~bit;
    else if (sus_on) {
        sus_keep[note >> 5 & 3] |= bit;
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

static void panic(int from_midi)
{
    int i;
    if (eng_midi_fn && !from_midi)               /* (all notes off, out too; not back to where a CC 123 came from:
                                                  * a computer that passes MIDI through would send it back, and
                                                  * the two would trade it for ever) */
        eng_mout3(0xB0u, 123u, 0u);
    unlatch();
    loop_release();
    step_release();
    step_gesture = 0;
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

/* one layer: its notes, in the loop and in the steps, and the layer itself (the layer view: a key and REC) */
static APART void clear_layer(int lay)
{
    int i, j, k;
    if (lay < 1 || lay > NLAYER)
        return;
    seq_release_all();
    for (i = k = 0; i < nlev; i++)
        if (lev[i].lay != lay)
            lev[k++] = lev[i];
    nlev = k;
    for (i = 0; i < NSTEP; i++) {
        for (j = k = 0; j < NSNOTE; j++)
            if (st.steps[i][j] && st.step_lay[i][j] != lay) {
                st.steps[i][k] = st.steps[i][j];
                st.step_part[i][k] = st.step_part[i][j];
                st.step_vel[i][k] = st.step_vel[i][j];
                st.step_lay[i][k] = st.step_lay[i][j];
                k++;
            }
        for (; k < NSNOTE; k++)
            st.steps[i][k] = st.step_part[i][k] = st.step_vel[i][k] = st.step_lay[i][k] = 0;
    }
    {
        uint8_t *p = (uint8_t *)&st.layer[lay - 1];
        for (i = 0; i < (int)sizeof(Layer); i++)
            p[i] = 0;
    }
    song_drop(lay - 1);
    rec_forget();
    loop_gen++;
    if (!nlev && (loop_state == LOOP_IDLE || loop_state == LOOP_PLAY)) {
        loop_pos = 0.0f;
        loop_state = LOOP_EMPTY;
    }
}

SMALL void eng_master_open(int on)
{
    if (mfx_open && !on) {
        int i;
        if (mfx_set)
            mfx_tail = MFX_TAIL;
        for (i = 0; i < NINST; i++)              /* (and what the hand plays is on no track: T1's does not duck the mix) */
            trk_of[i] = VT_NONE;
    }
    mfx_open = (uint8_t)on;
}
SMALL void eng_master_get(uint8_t v[5])
{
    int k;
    v[0] = mfx_set;
    for (k = 0; k < 4; k++)
        v[k + 1] = mfx[k];
}
SMALL void eng_master_put(const uint8_t v[5])
{
    int k;
    mfx_set = v[0] != 0;
    for (k = 0; k < 4; k++)
        mfx[k] = (uint8_t)(v[k + 1] > (k == 1 ? 7 : 100) ? (k == 1 ? 7 : 100) : v[k + 1]);   /* (a damaged song: in range) */
}
SMALL uint8_t *eng_master_fx(void)
{
    int k;
    if (!mfx_open && !seq_playing())
        return 0;
    if (!mfx_set) {
        for (k = 0; k < 4; k++)
            mfx[k] = st.ip[cur_i].fx[k];
        mfx_set = 1;
    }
    return mfx;
}

SMALL void eng_post_sq(int on, int part, int trk, int note, int vel)
{
    post(((uint32_t)part & 255u) << 24 | ((uint32_t)vel & 127u) << 16 | ((uint32_t)trk & 7u) << 13 |
         (uint32_t)(on ? EV_SQ_ON : EV_SQ_OFF) << 8 | ((uint32_t)note & 127u));
}

static void handle(uint32_t e)
{
    int type = (int)(e >> 8 & 31u), a = (int)(e & 255u), vel = (int)(e >> 16 & 127u), midi = (int)(e >> 23 & 1u);
    switch (type) {
    case EV_NOTE_ON: live_note(a & 127, 1, vel ? vel : 127, midi); break;
    case EV_NOTE_OFF: live_note(a & 127, 0, 0, midi); break;
    case EV_SQ_ON:
    case EV_SQ_OFF:
        note_trk = (int8_t)(e >> 13 & 7u);
        if (type == EV_SQ_ON)
            voice_on_part(a & 127, (int)(e >> 24), V_SEQ, 0, vel ? vel : 127);
        else
            voice_off_part(a & 127, (int)(e >> 24), 0);
        note_trk = -1;
        break;
    case EV_PANIC: panic(a & 1); cue_p = 0; break;
    case EV_CUE: cue_start(a); break;
    case EV_SUSTAIN: sustain(a & 1); break;
    case EV_CLEAR_LAY: clear_layer(a); break;
    case EV_UNLATCH: unlatch(); phys_down = 0; break;
    case EV_INST:
        if (a < NINST && a != cur_i) {
            unlatch();
            nheld = 0;
            arp_release();
            layers_close();                      /* (what is played on the next instrument is a layer of its own) */
            if (layers() || seq_playing()) {     /* at once: what sounds keeps its own instrument, and a take goes on */
                int i;
                for (i = 0; i < NVOICE; i++)
                    if (voices[i].stage && voices[i].gate && !voices[i].seq) {
                        voices[i].gate = 0;
                        voices[i].stage = 4;
                    }
                cur_i = a;
                cur = insts[a];
                break;
            }
            pending_i = a;
            fade_blocks = 0;
            voices_release_all();
        }
        break;
    case EV_SEQ_MODE:
        loop_stop();
        step_stop();
        step_write = 0;
        step_gesture = 0;
        layers_close();
        break;
    case EV_STEP_MOVE: {
        int n = step_count(), c = ((step_cursor + a - 128) % n + n) % n;
        step_cursor = c;
        step_gesture = 0;
        if (!step_playing)
            step_fire(c, 30.0f);                 /* hear what is there */
        break;
    }
    case EV_STEP_REST:
        if (step_playing)
            step_empty(step_at);
        else {
            int n = step_count();
            step_empty(step_cursor);
            step_cursor = step_cursor + 1 >= n ? 0 : step_cursor + 1;
        }
        break;
    case EV_REC:
        if (seq_playing())                       /* one transport: the old loop waits for the sequencer to stop */
            break;
        if (st.seq[0] == SEQ_STEP) {
            step_write = !step_write;
            step_gesture = 0;
            if (!step_write)
                layers_close();
            break;
        }
        switch (loop_state) {
        case LOOP_EMPTY:
        case LOOP_IDLE:
            loop_fresh = 1;                      /* a new take; REC while it plays adds to it instead */
            loop_state = LOOP_ARMED;
            break;
        case LOOP_ARMED: loop_state = nlev ? LOOP_IDLE : LOOP_EMPTY; break;
        case LOOP_REC: loop_state = LOOP_PLAY; rec_forget(); layers_close(); break;
        case LOOP_PLAY: loop_state = LOOP_DUB; take_fit(); break;
        default:
            if (take_left > 0.0f) {
                take_close();                    /* (closed early: what it has, repeated out all the same) */
                break;
            }
            loop_state = LOOP_PLAY; rec_forget(); layers_close(); break;
        }
        break;
    case EV_PLAY:
        if (seq_playing())
            break;
        if (st.seq[0] == SEQ_STEP) {
            if (step_playing)
                step_stop();
            else {
                step_playing = 1;
                step_at = 0;
                step_acc = 0.0f;
                song_cur = 0;
                click_at = -1;
                arp_acc = 1e9f;
                step_fire(0, step_len(0) * 0.85f);
            }
            break;
        }
        switch (loop_state) {
        case LOOP_EMPTY: break;
        case LOOP_IDLE: {
            int i;
            for (i = 0; i < nlev; i++)
                lev[i].on &= 0x7F;
            loop_pos = 0.0f;
            click_at = -1;
            arp_acc = 1e9f;
            song_cur = 0;
            loop_state = LOOP_PLAY;
            break;
        }
        case LOOP_ARMED: loop_state = nlev ? LOOP_IDLE : LOOP_EMPTY; break;
        default: loop_stop(); break;
        }
        break;
    case EV_CLEAR:
        if (a > 0 && a <= NINST) {               /* only what was played on one instrument */
            int i, k = 0, inst = a - 1;
            seq_release_all();
            if (st.seq[0] == SEQ_STEP) {
                for (i = 0; i < NSTEP; i++)
                    step_clear_inst(i, inst);
                layers_tidy();
                break;
            }
            for (i = 0; i < nlev; i++)
                if (tag_inst(lev[i].part) != inst)
                    lev[k++] = lev[i];
            nlev = k;
            rec_forget();
            loop_gen++;
            if (!nlev) {
                loop_pos = 0.0f;
                loop_state = LOOP_EMPTY;
            }
            layers_tidy();
            break;
        }
        if (st.seq[0] == SEQ_STEP) {
            int i;
            step_stop();
            for (i = 0; i < NSTEP; i++)
                step_clear(i);
            step_cursor = 0;
            layers_tidy();
            break;
        }
        loop_release();
        nlev = 0;
        rec_forget();
        loop_gen++;
        loop_pos = 0.0f;
        loop_state = LOOP_EMPTY;
        songp.on = songp.n = 0;
        songp.known = 0;
        song_cur = 0;
        layers_tidy();
        break;
    default: break;
    }
}

SMALL void eng_seq_info(SeqInfo *si)
{
    si->mode = st.seq[0] == SEQ_STEP ? SEQ_STEP : SEQ_LOOP;
    si->loop_state = loop_state;
    si->loop_pos = loop_len > 0.0f ? loop_pos / loop_len : 0.0f;
    si->playing = step_playing;
    si->write = step_write;
    si->per_bar = step_per_bar();
    si->bars = step_bars();
    si->nsteps = step_count();
    si->cursor = imin(step_cursor, si->nsteps - 1);
    si->at = imin(step_at, si->nsteps - 1);
}

/* The sequencer on the keys, as the stock firmware shows it: the sixteen white keys are the pattern from
 * left to right. One key a step up to sixteen steps, two steps a key up to thirty-two, and so on up. A key
 * is lit where its steps hold notes, and the one being played is turned over (a lit one goes dark, a dark
 * one lights), so the place runs across the keyboard. The loop is shown the same way, in sixteenths.
 * Returns 0 when the keys are not the sequencer's (then they show what is sounding). */
SMALL int eng_seq_leds(uint32_t *out, int page_open, int blink)
{
    static const uint8_t WHITE[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
    uint32_t m = 0;
    int n, per, at = -1, wr = -1, i;
    if (st.seq[0] == SEQ_STEP) {
        if (!step_playing && !step_write && !page_open)
            return 0;
        n = step_count();
        per = (n + 15) / 16;
        for (i = 0; i < n; i++)
            if (st.steps[i][0])
                m |= 1u << WHITE[i / per];
        if (step_playing)
            at = imin(step_at, n - 1) / per;
        else if (step_write)
            wr = imin(step_cursor, n - 1) / per;
    } else {
        int s = loop_state, ne = nlev;
        if (s != LOOP_REC && s != LOOP_PLAY && s != LOOP_DUB && !(page_open && s == LOOP_IDLE))
            return 0;
        n = imax(1, (int)loop_len / 24);
        per = (n + 15) / 16;
        for (i = 0; i < ne; i++)
            if (lev[i].on & 1)
                m |= 1u << WHITE[imin(lev[i].tick / 24, n - 1) / per];
        if (s != LOOP_IDLE)
            at = imin((int)loop_pos / 24, n - 1) / per;
    }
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

static void switch_instrument(int i)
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
        if (v < NKS)
            for (j = 0; j < KS_LEN; j++)
                ks_line[v][0][j] = ks_line[v][1][j] = 0.0f;
    }
    ir[i].at = blkno - 2u;                       /* (its knobs are taken as they stand, not eased from where they were) */
    for (j = 0; j < NINST; j++)
        ir[j].linger = 0;                        /* (every voice is gone: nothing of another instrument rings on) */
}

/* An instrument's numbers for this control block: the knobs of the algorithm it is on eased (~12 ms), its
 * LFO moved on and put on its target, its envelope rates. Once a block for each instrument that sounds.
 * (Every algorithm has its own four knobs. The eased ones are those of the algorithm in hand, the only
 * ones a hand can turn, and they ease across a change of algorithm too. A part that goes on sounding on
 * another algorithm takes its knobs as they stand: part_knobs.) */
static f32 blk_time;

/* An LFO moved on a control block and put on its target, and the envelope's rates: from an LFO page and an
 * ENV page (an instrument's, or a layer's as it was left) */
static void mod_run(Mod *m, const uint8_t *lfo_p, const uint8_t *env_p, Lfo *lf, uint32_t *rng, int live)
{
    f32 dt = (f32)CTRL * ISR, brate = SR / (f32)CTRL, lfo, depth, f;
    int target;
    f = 0.05f * exp2fx((f32)lfo_p[1] * 0.09f);
    lf->ph += f * dt;
    if (lf->ph >= 1.0f) {
        lf->ph -= (f32)ifloor(lf->ph);
        lf->sh = rng_s(rng);
    }
    lf->drift += (lf->sh - lf->drift) * minf(1.0f, f * dt * 3.0f);
    switch (lfo_p[0]) {
    case 1: lfo = 4.0f * absf(lf->ph - 0.5f) - 1.0f; break;
    case 2: lfo = 1.0f - 2.0f * lf->ph; break;
    case 3: lfo = lf->ph < 0.5f ? 1.0f : -1.0f; break;
    case 4: lfo = lf->sh; break;
    case 5: lfo = clampf(lf->drift * 1.6f, -1.0f, 1.0f); break;
    default: lfo = tsin(lf->ph); break;
    }
    depth = (f32)lfo_p[2] * 0.01f;
    if (live)                                    /* MIDI's mod wheel: more of the LFO (on PITCH, a vibrato) */
        depth = minf(1.0f, depth + eng_wheel * 0.35f);
    target = lfo_p[3];
    if (live)
        lfo_out = lfo * depth;
    m->vol = 1.0f;
    m->panmod = 0.0f;
    m->kmod_k = -1;
    m->kmod = 0.0f;
    m->lfo = lfo;
    m->bend = ((f32)st.glo[2] - 50.0f) * 0.01f + (live ? eng_bend : 0.0f);
    if (target == 0)
        m->bend += lfo * depth * depth * 12.0f;
    else if (target <= 4) {
        m->kmod_k = target - 1;
        m->kmod = lfo * depth * 0.5f;
    }
    else if (target == 5)
        m->vol = 1.0f - depth * (0.5f + 0.5f * lfo);
    else
        m->panmod = lfo * depth;
    m->att = dt / (0.0015f * exp2fx((f32)env_p[0] * 0.114f));
    m->kd = onepole_k(0.02f * exp2fx((f32)env_p[1] * 0.08f), brate);
    m->sus = (f32)env_p[2] * 0.01f;
    m->kr = onepole_k(0.015f * exp2fx((f32)env_p[3] * 0.084f), brate);
}

static void inst_touch(int i)
{
    IRun *r = &ir[i];
    const InstParams *ip = &st.ip[i];
    const uint8_t *kn = KNOBS_NOW(i);
    int k;
    if (r->at == blkno)
        return;
    if (r->at != blkno - 1u)                     /* it was silent: the knobs where they stand */
        for (k = 0; k < 4; k++)
            r->knob_s[k] = (f32)kn[k] * 0.01f;
    r->at = blkno;
    mod_run(&r->m, ip->lfo, ip->env, i == cur_i ? &lfo_live : &r->lf, i == cur_i ? &eng_rng : &lfo_rng, i == cur_i);
    for (k = 0; k < 4; k++)
        r->knob_s[k] += ((f32)kn[k] * 0.01f - r->knob_s[k]) * 0.06f;
    r->b.bend = r->m.bend;
    r->b.sr = SR;
    r->b.isr = ISR;
    r->b.lfo = r->m.lfo;
    r->b.time = blk_time;
    r->b.bpm = (f32)iclamp(st.glo[0], 40, 240);
    r->b.post_g = 1.0f;
}

/* The instrument's block() for a part, if what the instrument holds is another part's numbers or its
 * own clocks have not moved in this control block. They move once a block, whoever asks first. */
static const Blk *part_set(int part)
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
            r->b.k[k] = r->knob_s[k];
    else
        for (k = 0; k < 4; k++)
            r->b.k[k] = (f32)KNOBS(i, PART_ALGO(part))[k] * 0.01f;
    if (r->m.kmod_k >= 0)
        r->b.k[r->m.kmod_k] = sat(r->b.k[r->m.kmod_k] + r->m.kmod);
    r->b.step = r->adv == blkno ? 0.0f : (f32)CTRL * ISR;
    r->adv = blkno;
    r->owner = (uint8_t)part;
    insts[i]->block(&r->b);
    return &r->b;
}

/* The instrument's block() for a closed layer: the layer's own knobs, LFO and envelope, as it was left */
static const Blk *lay_set(int part, int lay)
{
    int i = PART_INST(part), k;
    IRun *r = &ir[i];
    LRun *l = &lrun[(lay - 1) & (NLAYER - 1)];
    const Layer *ly = &st.layer[(lay - 1) & (NLAYER - 1)];
    if (l->at != blkno) {
        if (l->at != blkno - 1u) {               /* (it was silent: its LFO starts where the instrument's stands) */
            l->lf = i == cur_i ? lfo_live : r->lf;
            l->g = lay_gain(lay);
        }
        l->at = blkno;
        mod_run(&l->m, ly->lfo, ly->env, &l->lf, &lfo_rng, 0);
    }
    l->b.algo = PART_ALGO(part);
    for (k = 0; k < 4; k++)
        l->b.k[k] = (f32)ly->knob[k] * 0.01f;
    if (l->m.kmod_k >= 0)
        l->b.k[l->m.kmod_k] = sat(l->b.k[l->m.kmod_k] + l->m.kmod);
    l->b.bend = l->m.bend;
    l->b.sr = SR;
    l->b.isr = ISR;
    l->b.lfo = l->m.lfo;
    l->b.time = blk_time;
    l->b.bpm = (f32)iclamp(st.glo[0], 40, 240);
    l->b.post_g = 1.0f;
    l->b.step = r->adv == blkno ? 0.0f : (f32)CTRL * ISR;
    r->adv = blkno;
    r->owner = 0;                                /* (what the instrument holds is no part's now) */
    insts[i]->block(&l->b);
    return &l->b;
}


static const SeqPat *trk_pat(void) { return seq_live_pat(seq_playing() ? seq_cur_pat() : view_pat); }

/* The instrument's block() for a track's (or a drum lane's, or a locked voice's) sound:
 * code < SQ_NTRK*13: track*13 + lane (unlocked custom sound); code >= SQ_NTRK*13: per-voice locked voice index.
 * V07 D9/P2-10: compact active smoothing cache (28 slots vs 104 static = ~1.6 KB SRAM saved) + trk_kpat anti-glide. */
#define TRK_KSLOTS 28
static f32 trk_ks[TRK_KSLOTS][4];
static uint32_t trk_kat[TRK_KSLOTS];
static uint16_t trk_kpart[TRK_KSLOTS];
static uint8_t trk_kkey[TRK_KSLOTS];
static uint8_t trk_kpat[TRK_KSLOTS];
static f32 cozy_ag[SQ_NTRK + 1] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};

static const Blk *trk_set(int part, int code)
{
    int i = PART_INST(part), k, trk, lane, vi = -1;
    IRun *r = &ir[i];
    const uint8_t *snd;
    if (code >= SQ_NTRK * 13) {
        vi = code - SQ_NTRK * 13;
        trk = voices[vi].trk & 7;
        lane = is_drum(i) ? (int)(voices[vi].note % 12u) : (int)SQ_SOUND_TRACK;
    } else {
        trk = code / 13;
        lane = code % 13;
    }
    snd = seq_sound_get(trk_pat(), (uint8_t)trk, (uint8_t)lane);
    inst_touch(i);
    r->b.algo = PART_ALGO(part);
    if (vi < 0) {
        int lane_c = (lane >= 0 && lane < 13) ? lane : 12;
        uint8_t key = (uint8_t)(((trk & 7) << 4) | (lane_c & 0x0F));
        uint8_t p_idx = (uint8_t)(seq_playing() ? seq_cur_pat() : view_pat);
        int s, slot = -1, stale = -1, oldest = 0, fresh_k, step_k;
        uint32_t max_age = 0u;
        for (s = 0; s < TRK_KSLOTS; s++) {
            if (trk_kkey[s] == key) { slot = s; break; }
            if (stale < 0 && (trk_kkey[s] == 0xFFu ||
                              (trk_kat[s] != blkno && trk_kat[s] != blkno - 1u)))
                stale = s;
            if (trk_kkey[s] != 0xFFu) {
                uint32_t age = blkno - trk_kat[s];
                if (age >= max_age) { max_age = age; oldest = s; }
            }
        }
        if (slot < 0) {
            slot = (stale >= 0) ? stale : oldest;
            trk_kkey[slot] = key;
            fresh_k = 1;
        } else {
            fresh_k = (trk_kpart[slot] != (uint16_t)part) ||
                      (trk_kpat[slot] != p_idx) ||
                      (trk_kat[slot] != blkno && trk_kat[slot] != blkno - 1u);
        }
        step_k = !fresh_k && (trk_kat[slot] == blkno - 1u);
        for (k = 0; k < 4; k++) {
            f32 tgt = snd ? (f32)snd[k] * 0.01f : (f32)KNOBS(i, PART_ALGO(part))[k] * 0.01f;
            if (fresh_k) trk_ks[slot][k] = tgt;
            else if (step_k) trk_ks[slot][k] += (tgt - trk_ks[slot][k]) * 0.08f;
            r->b.k[k] = trk_ks[slot][k];
        }
        trk_kpart[slot] = (uint16_t)part;
        trk_kpat[slot] = p_idx;
        trk_kat[slot] = blkno;
    } else {
        for (k = 0; k < 4; k++) {
            int lk = voice_lk[vi][k];
            r->b.k[k] = lk != 0xFF ? (f32)lk * 0.01f : snd ? (f32)snd[k] * 0.01f : (f32)KNOBS(i, PART_ALGO(part))[k] * 0.01f;
        }
    }
    if (r->m.kmod_k >= 0)
        r->b.k[r->m.kmod_k] = sat(r->b.k[r->m.kmod_k] + r->m.kmod);
    r->b.step = r->adv == blkno ? 0.0f : (f32)CTRL * ISR;
    r->adv = blkno;
    r->owner = 0;                                /* (what the instrument holds is no part's now) */
    insts[i]->block(&r->b);
    return &r->b;
}

/* ---- a part's voices, on one core or two ------------------------------------------------------
 * A voice's control block (its envelope, its glide, the instrument's render) touches the voice and
 * its own buffer and nothing else, so the voices of a part can be made in any order, or half of them
 * on a second core at the same time. They are mixed afterwards, in voice order, so the sound is the
 * same to the bit whichever core made which. */
/* Tracks (Digitakt-style mixer): a voice carries its track (Voice.trk). Its level and pan go in where it is mixed. A
 * track's sends take the instrument's finished output, as long as that is all one track's; two tracks sounding one
 * instrument take each voice as it is mixed (before the instrument's post), so neither gets the other's send. */
static f32 sck[CTRL];                            /* what the sidechain hears: T1/T2 kick (or keyed source) */
static f32 sc_dl[CTRL], sc_dr[CTRL];             /* un-ducked dry drum bus (T1+T2) added back after fx_sc_block */
static f32 sc_sub_l, sc_sub_r;                   /* DC blocker for sc_dl/sc_dr matching sub_l/sub_r */
static f32 sc_tone_s[2][2];                      /* 2-pole TONE filter state for sc_dl/sc_dr matching fx_block */
static volatile f32 trk_send[NTRK][2];           /* per track: [0] reverb send, [1] delay send, 0..1 (default 0) */
static uint16_t sq_ring[2];                      /* blocks the reverb and delay stay fed (with silence) after a stop */
static f32 sdl[CTRL], sdr[CTRL], srl[CTRL], srr[CTRL];
static ScParams sc;
static uint32_t sc_seen;                         /* the sequencer's four sidechain numbers as last taken up */
static f32 sc_tap[CTRL], sc_tap_lp[2], sc_tap_g; /* drums' feed to ECHO and SPACE: L+R, 180 Hz HPF, smooth crossfade */
static f32 sc_hpf_k;                             /* cached 180 Hz HPF coeff so audio block avoids onepole_k() */
static uint8_t  sc_was_split;                    /* drums were on their own bus in the last block */
static uint8_t  sc_drum_fx;                      /* 0 = W1 DRUMS DRY, 1 = W2 DRUMS TO FX (default) */
#define SC_SEEN_DEF (16u | 6u << 8 | 11u << 16)
static volatile uint8_t punch_mask;
static uint8_t  sq_prev_note[SQ_NTRK];           /* previous note per track for slide */
static InstParams lay_fx;                        /* master FX held while a loop or the sequencer plays (no preset-switch FX bleed/bleep) */
static uint8_t  lay_fx_on;
static uint8_t  fx_seen[4], fx_seen_i;           /* the hand's echo and reverb a block ago: an edit, not a look, takes */
SMALL void eng_punch_set(uint8_t mask) { punch_mask = (uint8_t)(mask & 0x0Fu); }

static volatile uint8_t trk_fires[SQ_NTRK];       /* notes the sequencer has played per track (for the TRACKS screen) */
uint8_t eng_trk_fires(int trk) { return trk >= 0 && trk < SQ_NTRK ? trk_fires[trk] : 0u; }

static void seq_on_fire(const SeqFire *ev, void *ctx)
{
    const SeqPat *pat = seq_live_pat(ev->pat);
    const SeqTrack *tr = &pat->trk[ev->trk];
    int any_solo = 0, t, part, i;
    unsigned skip;
    uint32_t gframes;
    (void)ctx;
    for (t = 0; t < SQ_NTRK; t++)
        if (pat->trk[t].solo) { any_solo = 1; break; }
    if (any_solo ? !tr->solo : tr->mute)
        return;
    eng_inst_track(tr->inst, ev->trk);
    note_trk = (int8_t)ev->trk;
    for (i = 0; i < 4; i++)                      /* a trig's locks, until the track's next one (before its notes) */
        trk_lk[ev->trk][i] = 0xFFu;
    for (i = ev->st->lock_head; i < SQ_NLOCKS; i = pat->locks[i].next)
        if (pat->locks[i].param < 4u)
            trk_lk[ev->trk][pat->locks[i].param] = pat->locks[i].val > 100 ? 100 : pat->locks[i].val;
    eng_track_send(ev->trk, 0, (f32)tr->rev_send * 0.01f);
    eng_track_send(ev->trk, 1, (f32)tr->del_send * 0.01f);
    if (!(ev->st->flags & SQF_NOTE)) {
        /* Lock-only trig: modulate currently sounding sequencer voices on this track */
        for (t = 0; t < NVOICE; t++)
            if (voices[t].stage && voices[t].seq == V_SEQ && voices[t].trk == (uint8_t)(VT_SEQ | ev->trk))
                for (i = 0; i < 4; i++)
                    if (trk_lk[ev->trk][i] != 0xFFu)
                        voice_lk[t][i] = trk_lk[ev->trk][i];
        note_trk = -1;
        return;
    }
    part = PART(tr->inst, tr->algo);
    trk_fires[ev->trk]++;
    skip = seq_skip_get(ev->trk, ev->step, ev->master_tick);   /* (just recorded live: heard already) */
    /* Gate length: st->len in 1/4-steps (4 = one 16th step) */
    gframes = (uint32_t)(((f32)(ev->st->len ? ev->st->len : 4u) * 0.25f) *
                         (60.0f / (f32)iclamp(st.glo[0], 40, 240) * 0.25f) * SR);
    gframes = gframes * seq_speed_ticks(tr->speed) / (uint32_t)SQ_PPQ16;   /* (a step is as long as its track's speed makes it) */
    if (gframes < CTRL) gframes = CTRL;
    if (tr->is_drum) {
        unsigned m = ev->st->d.lane_mask & ~(skip | SEQ_LMUTE(tr));
        for (i = 0; i < SQ_NLANE; i++) {
            if (m & (1u << i)) {
                int note = 60 + i;                  /* (C4 octave: as the keys play it at OCT 0) */
                voice_on_part(note, part, V_SEQ, 0, ev->st->vel);
                for (t = NSYN; t < NVOICE; t++)
                    if (voices[t].stage && voices[t].gate && voices[t].seq == V_SEQ && voices[t].note == note && voices[t].part == part &&
                        voices[t].trk == (uint8_t)(VT_SEQ | ev->trk)) {
                        sq_gate[t] = gframes;
                        sq_drum_cut[t] = (ev->st->len > 0u && ev->st->len < 4u) ? 1u : 0u;
                    }
            }
        }
    } else {
        for (i = 0; i < SQ_NPOLY; i++) {
            uint8_t nv = ev->st->d.notes[i];
            if (!nv || (skip >> i & 1u)) continue;
            {
                int note = (int)nv - 1;
                if (ui_seq_note_held(part, ev->trk, note))
                    continue;                    /* finger still holding live-recorded note: do not chop or retrigger */
                if (i == 0 && ev->slide && sq_prev_note[ev->trk] && sq_prev_note[ev->trk] != nv) {
                    /* a slide is one legato note: the voice still holding (or just letting go of) the last one
                     * glides to this pitch, with no new attack and no second voice ringing out beside it */
                    for (t = 0; t < NSYN; t++) {
                        Voice *pv = &voices[t];
                        if (pv->stage && pv->seq == V_SEQ && pv->trk == (uint8_t)(VT_SEQ | ev->trk) && pv->part == part &&
                            pv->note == sq_prev_note[ev->trk] - 1 && pv->env > 0.002f) {
                            pv->target = (f32)note;
                            pv->glide = 1;
                            pv->note = (uint8_t)note;
                            pv->gate = 1;
                            if (pv->stage == 4) pv->stage = 3;
                            sq_gate[t] = gframes;
                            pv->serial++;
                            sq_prev_note[ev->trk] = nv;
                            break;
                        }
                    }
                    if (t < NSYN)
                        continue;
                }
                voice_on_part(note, part, V_SEQ, 0, ev->st->vel);
                for (t = 0; t < NSYN; t++)
                    if (voices[t].stage && voices[t].gate && voices[t].seq == V_SEQ && voices[t].note == note && voices[t].part == part &&
                        voices[t].trk == (uint8_t)(VT_SEQ | ev->trk)) {
                        if (ev->slide && sq_prev_note[ev->trk] && sq_prev_note[ev->trk] != nv) {
                            voices[t].pitch = (f32)(sq_prev_note[ev->trk] - 1);
                            voices[t].glide = 1;   /* (with GLIDE off it would be there at once) */
                        }
                        sq_gate[t] = gframes;
                    }
                if (i == 0)
                    sq_prev_note[ev->trk] = nv;
            }
        }
    }
    note_trk = -1;
}
void eng_inst_track(int inst, int trk)
{
    if (inst >= 0 && inst < NINST && trk >= 0 && trk < NTRK)
        trk_of[inst] = (uint8_t)trk;
}
void eng_track_send(int trk, int which, f32 level)
{
    if (trk >= 0 && trk < NTRK && (which == 0 || which == 1))
        trk_send[trk][which] = level < 0.0f ? 0.0f : level > 1.0f ? 1.0f : level;
}
SMALL void eng_sc_set(const ScParams *p)
{
    if (!p) return;
    sc.src = p->src < -1 ? -1 : p->src >= NTRK ? (int8_t)(NTRK - 1) : p->src;
    sc.thresh = clampf(p->thresh, 0.01f, 1.0f);
    sc.ratio = clampf(p->ratio, 1.0f, 20.0f);
    sc.attack_ms = clampf(p->attack_ms, 0.5f, 100.0f);
    sc.release_ms = clampf(p->release_ms, 10.0f, 1000.0f);
    sc.mix = sat(p->mix);
}
void eng_view_pat(int pat) { view_pat = (uint8_t)pat; }
/* the SIDECHAIN screen's numbers, when they have changed */
static APART void sc_take(void)
{
    const uint8_t *c = seq_chain_work()->sc;
    uint32_t n = (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)c[3] << 24;
    ScParams p;
    if (n == sc_seen)
        return;
    sc_seen = n;
    p.src = 0;                                   /* T1 */
    p.thresh = exp2fx(((f32)c[0] - 40.0f) * 0.1661f);   /* dB to linear */
    p.ratio = (f32)c[1];
    p.attack_ms = 0.8f;                          /* fast peak catch for short percussive kicks (incl. JUNK BD) */
    p.release_ms = (f32)c[2] * 10.0f;
    p.mix = (f32)c[3] * 0.01f;
    eng_sc_set(&p);
}
SMALL void eng_trk_lock(int trk, int k, int val)
{
    int i;
    if (trk >= 0 && trk < SQ_NTRK && k >= 0 && k < 4) {
        uint8_t lv = (uint8_t)iclamp(val, 0, 100);
        trk_lk[trk][k] = lv;
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage && voices[i].seq == V_SEQ && voices[i].trk == (uint8_t)(VT_SEQ | trk))
                voice_lk[i][k] = lv;
    }
}
static void locks_off(void)
{
    int t, k;
    for (t = 0; t < SQ_NTRK; t++)
        for (k = 0; k < 4; k++)
            trk_lk[t][k] = 0xFFu;
    for (t = 0; t < NVOICE; t++)
        for (k = 0; k < 4; k++)
            voice_lk[t][k] = 0xFFu;
}
SMALL f32 eng_sc_gr(void) { return sc.mix > 0.0f ? fx_sc_gr() : 1.0f; }
SMALL void eng_sc_drum_fx_set(int on) { sc_drum_fx = on ? 1u : 0u; }
SMALL int eng_sc_drum_fx(void) { return (int)sc_drum_fx; }
static f32 vt[NVOICE][CTRL];                     /* each voice's block before it is mixed */
typedef struct VJob {                            /* per-voice block job: allows cross-instrument dual-core batching */
    const InstDef *def;
    const Blk *b;
    f32 att, kd, sus, kr, kg, kslide, dt;
} VJob;
static VJob vj_tab[NVOICE];
static int (*c2_run)(void (*fn)(uint32_t), uint32_t arg);
static int (*c2_wait)(void);

SMALL void eng_two_cores(int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void))
{
    c2_run = run;
    c2_wait = wait;
}

static H1_RAM_DSP void voice_block(int i)
{
    Voice *v = &voices[i];
    const VJob *j = &vj_tab[i];
    f32 e0 = v->env;
    switch (v->stage) {
    case 1:
        v->env += j->att;
        if (v->env >= 1.0f) {
            v->env = 1.0f;
            v->stage = 2;
        }
        break;
    case 2:
    case 3:
        v->env += (j->sus - v->env) * j->kd;
        break;
    default:
        v->env -= v->env * ((fast_rel || sq_drum_cut[i]) ? maxf(j->kr, 0.25f) : j->kr) + 0.00002f;
        if (v->env <= (fast_rel ? 0.002f : 0.0003f))
            v->env = 0.0f;
        break;
    }
    v->env_prev = e0;
    v->pitch += (v->target - v->pitch) * (v->glide ? j->kslide : j->kg);
    j->def->render(v, j->b, vt[i], CTRL);
    v->age += j->dt;
    /* Auto-free silent drum voices (BONK/TILT decay internally; don't burn DSP during silent ADSR release) */
    if (i >= NSYN && v->stage == 4 && v->age > 0.20f) {
        f32 pk = 0.0f;
        int k;
        for (k = 0; k < CTRL; k += 4) {
            f32 a = absf(vt[i][k]);
            if (a > pk) pk = a;
        }
        if (pk < 1.0e-4f)
            v->env = 0.0f;
    }
}

static H1_RAM_DSP void voices_job(uint32_t mask)            /* (this is what the second core is handed) */
{
    int i;
    for (i = 0; i < NVOICE; i++)
        if (mask >> i & 1u)
            voice_block(i);
}

/* the group a voice sounds in: its part, and above it its layer while that is closed (a layer still being
 * recorded sounds as the instrument does) */
static int voice_locked(int idx)
{
    return (voice_lk[idx][0] & voice_lk[idx][1] & voice_lk[idx][2] & voice_lk[idx][3]) != 0xFF;
}

static int voice_key(const Voice *v)
{
    int l = v->lay;
    if (v->trk & VT_SEQ) {                       /* a sequencer track's note, on a sound or p-lock of its own */
        int t = v->trk & 7, inst = PART_INST(v->part);
        unsigned lane = is_drum(inst) ? v->note % 12u : SQ_SOUND_TRACK;
        const SeqPat *p = trk_pat();
        if (p->trk[t].inst == inst) {
            if (voice_locked(v->idx))
                return v->part | (32 + SQ_NTRK * 13 + v->idx) << 8;
            if (seq_sound_get(p, (uint8_t)t, (uint8_t)lane))
                return v->part | (32 + t * 13 + (int)lane) << 8;
        }
    }
    if (l && l <= NLAYER && !st.layer[l - 1].open && st.layer[l - 1].part == v->part)
        return v->part | l << 8;
    return v->part;
}

/* ---- stems (USB audio's channels 3..10) --------------------------------------------------------
 * Four stereo stems beside the master, each an instrument after its post and its own volume, before what runs
 * over the whole mix (the rumble filter, TONE, ECHO, SPACE, the metronome, the cue): 3-4, 5-6 and 7-8 are the
 * instruments of the recorded layers in the layer view's order, then the instrument in hand, one pair each; 9-10
 * everything else. Two layers on one instrument share its pair (an instrument's post runs over all its voices at
 * once). A layer no note is on any more (the loop cleared, the layers kept) takes none; a muted one keeps its
 * own. The limiter's gain goes on them as on the master, so they add up to the master without its effects. Only
 * while a computer records (the port's get gives a frame, h1_stems); otherwise none of it runs. */
#define NSTEM 4
static f32 stem_b[2][NSTEM][2][CTRL];           /* two blocks: the one heard (the limiter looks a block ahead) and the next */
static uint8_t stem_ok[2], stem_w, stem_of[NINST];
static int stem_on;
static int16_t *(*stem_get)(uint32_t off, uint32_t *run);
static uint32_t stem_stride;
static volatile uint32_t lay_used = ~0u;         /* bit l - 1: layer l has notes (eng_layer_count, the main loop) */

void eng_stems(int16_t *(*get)(uint32_t off, uint32_t *run), uint32_t stride)
{
    stem_get = get;
    stem_stride = stride;
}

static APART void stem_map(void)
{
    int i, k = 0, in;
    for (i = 0; i < NINST; i++)
        stem_of[i] = 255;
    for (i = 0; i <= NLAYER; i++) {
        in = i < NLAYER ? (layers() && st.layer[i].part && (lay_used >> i & 1u) ? PART_INST(st.layer[i].part) : -1)
                        : cur_i;                 /* (a muted layer keeps its stem: a take in a DAW keeps its tracks) */
        if (in >= 0 && stem_of[in] == 255 && k < NSTEM - 1)
            stem_of[in] = (uint8_t)k++;
    }
    for (i = 0; i < NINST; i++)
        if (stem_of[i] == 255)
            stem_of[i] = NSTEM - 1;
}

static void block(f32 *L, f32 *R)
{
    static f32 bl[CTRL], br[CTRL];               /* one instrument's voices, before its post */
    const InstParams *ip;
    const Blk *b;
    f32 dt = (f32)CTRL * ISR, bpm, dticks, kg, peak = 0.0f;
    uint32_t imask = 0;
    int i, n, inst, lay = layers(), live;

    blkno++;
    if (lay != lay_was) {                        /* LAYERS switched: what the sequencer holds, it held the other way */
        lay_was = lay;
        seq_release_all();
        layers_close();
    }
    if (pending_i >= 0) {                        /* an instrument change: fade, then swap */
        int any = 0;
        for (i = 0; i < NVOICE; i++)
            any |= voices[i].stage;
        if (!any || ++fade_blocks > 24) {
            switch_instrument(pending_i);
            pending_i = -1;
        }
    }
    ip = &st.ip[cur_i];
    live = live_part();
    if (!lay)                                    /* without LAYERS a sounding note follows the algorithm in hand */
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage && PART_INST(voices[i].part) == cur_i) {
                voices[i].part = (uint8_t)live;
                voices[i].lay = 0;
            }
    bpm = (f32)iclamp(st.glo[0], 40, 240);
    dticks = bpm * (96.0f / 60.0f) * dt;
    beat_out = fractf(beat_out + dticks * (1.0f / 96.0f));

    blk_time = run_time;
    run_time += dt;
    blk = *part_set(live);                       /* the instrument in hand: its LFO, its knobs, its block() */

    /* the panel's events and the sequencers, after the instrument has its numbers for this block:
     * a note that starts in an instrument's very first block finds them set */
    while (pending_i < 0 && ev_r != ev_w) {
        uint32_t e = evq[ev_r];
        ev_r = (ev_r + 1u) & 63u;
        handle(e);
    }
    ip = &st.ip[cur_i];                          /* (LAYERS: an event may have changed the instrument in hand) */
    live = live_part();
    if (pending_i < 0) {
        if (st.seq[0] == SEQ_STEP) step_tick(dticks);
        else loop_tick(dticks);
        free_tick(dticks);
        arp_tick(ip, dticks);
    }

    kg = st.keys[2] ? onepole_k(0.004f * exp2fx((f32)st.keys[2] * 0.08f), SR / (f32)CTRL) : 1.0f;
    lay_hush_set();
    if (lay_hushed)                              /* a layer just muted: what it was sounding lets go */
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage && voices[i].gate && voices[i].seq && lay_hush(voices[i].lay)) {
                voices[i].gate = 0;
                voices[i].stage = 4;
                mout(0, voices[i].note, 0);
            }
    fast_rel = 0;
    if (vcap < NVOICE) {                         /* the CPU guard is in: shed excess voices per pool (drums never steal synths) */
        int sg = 0, dg = 0, scap = synth_cap(), dcap = drum_cap();
        for (i = n = 0; i < NVOICE; i++) {
            n += voices[i].stage != 0;
            if (voices[i].stage && voices[i].gate) {
                if (i < NSYN) sg++;
                else dg++;
            }
        }
        fast_rel = n > vcap || load_s > 86.0f;
        while (sg > scap) {
            /* Fair shedding: trim excess HOME overplay & chord tracks first — never mute sole sequencer track voices */
            uint8_t tcnt[SQ_NTRK] = {0};
            int home_cnt = 0, vic = -1, best_rank = 99, best_cnt = -1;
            uint32_t best_st = 0xFFFFFFFFu;
            for (i = 0; i < NSYN; i++)
                if (voices[i].stage && voices[i].gate) {
                    if (voices[i].trk & VT_SEQ) tcnt[voices[i].trk & 7]++;
                    else home_cnt++;
                }
            for (i = 0; i < NSYN; i++) {
                int is_sq, c, rank;
                if (!voices[i].stage || !voices[i].gate) continue;
                is_sq = (voices[i].trk & VT_SEQ) != 0;
                c = is_sq ? (int)tcnt[voices[i].trk & 7] : home_cnt;
                if (!is_sq) rank = (c >= 2) ? 0 : 2;
                else        rank = (c >= 2) ? 1 : 3;
                if (rank < best_rank ||
                    (rank == best_rank && rank == 1 && c > best_cnt) ||
                    (rank == best_rank && (rank != 1 || c == best_cnt) && voices[i].stamp < best_st)) {
                    best_rank = rank; best_cnt = c; best_st = voices[i].stamp; vic = i;
                }
            }
            if (vic < 0) break;
            voices[vic].gate = 0;
            voices[vic].stage = 4;
            sg--;
        }
        while (dg > dcap) {
            int vic = -1, best_prio = 99;
            uint32_t best_st = 0xFFFFFFFFu;
            for (i = NSYN; i < NVOICE; i++) {
                int prio;
                if (!voices[i].stage || !voices[i].gate) continue;
                prio = drum_steal_prio(&voices[i]);
                if (prio < best_prio || (prio == best_prio && voices[i].stamp < best_st)) {
                    best_prio = prio; best_st = voices[i].stamp; vic = i;
                }
            }
            if (vic < 0) break;
            voices[vic].gate = 0;
            voices[vic].stage = 4;
            dg--;
        }
    }

    {
        int sq_now = seq_playing();
        if (sq_was != sq_now)
            locks_off();
        if (sq_now) {                            /* one player at a time: the old loop and steps stop for this one */
            if (sq_paused) {                     /* clean resume after dry pause: flush DC blockers & idle voice gain latch */
                sub_l = sub_r = sc_sub_l = sc_sub_r = 0.0f;
                for (i = 0; i < NVOICE; i++)
                    if (!voices[i].stage) v_gain_ok[i] = 0u;
            }
            sq_paused = 0;
            if (step_playing)
                step_stop();
            if (loop_state == LOOP_ARMED)
                loop_state = nlev ? LOOP_IDLE : LOOP_EMPTY;
            else if (loop_state != LOOP_EMPTY && loop_state != LOOP_IDLE)
                loop_stop();
        }
        if (sq_was && !sq_now) {                 /* stopped: every note it holds lets go, and idle post noise stops */
            sq_paused = 1;
            if (mfx_set)
                mfx_tail = MFX_TAIL;
            for (i = 0; i < NVOICE; i++) {
                sq_gate[i] = 0u;
                if (voices[i].stage && voices[i].gate && voices[i].seq == V_SEQ) {   /* (not the loop's) */
                    voices[i].gate = 0;
                    voices[i].stage = 4;
                }
            }
            for (i = 0; i < NTRK; i++) {         /* and the tracks' sends and routing come off what the hand plays */
                for (n = 0; n < 2; n++) {
                    if (trk_send[i][n] != 0.0f)
                        sq_ring[n] = (uint16_t)(5.0f * SR / (f32)CTRL);   /* (their tails ring out) */
                    trk_send[i][n] = 0.0f;       /* (the next start's notes put them back) */
                }
            }
            for (i = 0; i < NINST; i++) {
                trk_of[i] = VT_NONE;
                if (ir[i].linger > 32)
                    ir[i].linger = 32;
            }
        }
        sq_was = (uint8_t)sq_now;
        if (sq_now) {
            const SeqPat *sp = seq_live_pat(seq_cur_pat());
            int any_solo = 0, t;
            for (t = 0; t < SQ_NTRK; t++)
                if (sp->trk[t].solo) { any_solo = 1; break; }
            for (i = 0; i < NVOICE; i++) {
                if (voices[i].stage && voices[i].gate && voices[i].seq == V_SEQ) {
                    int trk = voices[i].trk & 7;
                    if (any_solo ? !sp->trk[trk].solo : sp->trk[trk].mute) {
                        sq_gate[i] = 0u;
                        voices[i].gate = 0;
                        voices[i].stage = 4;
                    }
                }
                if (sq_gate[i] > 0u) {
                    if (i < NSYN && voices[i].stage && voices[i].gate &&
                        ui_seq_note_held(voices[i].part, voices[i].trk & 7, voices[i].note)) {
                        sq_gate[i] = 0u;         /* live key still held: let key-up control release */
                    } else if (sq_gate[i] <= CTRL) {
                        sq_gate[i] = 0u;
                        if (voices[i].stage && voices[i].gate && voices[i].seq == V_SEQ) {
                            voices[i].gate = 0;
                            voices[i].stage = 4;
                        }
                    } else {
                        sq_gate[i] -= CTRL;
                    }
                }
            }
            seq_advance_frames(CTRL, SR, seq_on_fire, 0);
        }
    }
    for (n = 0; n < CTRL; n++)
        L[n] = R[n] = 0.0f;
    int any_r = sq_ring[0] != 0, any_d = sq_ring[1] != 0;
    sc_take();
    const int sc_duck = sc.mix > 0.0f || fx_sc_mix() > 0.0f;
    /* Keep drums on their own bus while sidechain works, or under master FX when ECHO/SPACE is active
     * so W1 (dry) and W2 (180 Hz HPF feed) behave identically at MIX=0 and MIX>0 with zero transition pop. */
    const int sc_split = sc.src >= 0 && sc.src < NTRK &&
                         (sc_duck || ((eng_master_fx() || mfx_tail) && (mfx[0] || mfx[2])));
    if (sc_was_split && !sc_split) {             /* merge back into mix: fold filter states so sum never jumps */
        sub_l += sc_sub_l;
        sub_r += sc_sub_r;
        sc_sub_l = sc_sub_r = 0.0f;
        fx_tone_fold(sc_tone_s);
        sc_tap_lp[0] = sc_tap_lp[1] = 0.0f;
    }
    if (!sc_was_split)
        sc_tap_g = sc_drum_fx ? 1.0f : 0.0f;
    sc_was_split = (uint8_t)sc_split;
    const SeqPat *tp = trk_pat();
    for (i = 0; i < 2; i++)
        if (sq_ring[i]) sq_ring[i]--;
    for (i = 0; i < NTRK; i++) {
        any_r |= trk_send[i][0] != 0.0f;
        any_d |= trk_send[i][1] != 0.0f;
    }
    if (any_r || any_d)
        for (n = 0; n < CTRL; n++)
            sdl[n] = sdr[n] = srl[n] = srr[n] = 0.0f;
    if (sc_duck || sc_split)
        for (n = 0; n < CTRL; n++)
            sck[n] = sc_dl[n] = sc_dr[n] = 0.0f;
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

    /* Cross-instrument dual-core voice batch: single-part instruments (e.g. monophonic sequencer tracks) share
     * zero static K state with each other, so we prepare their block() once on Core 0 and balance ALL batched
     * voices across Core 0 (~45%) and Core 2 (~55%) using measured per-instrument cost weights (LPT). */
    {
        static const uint8_t INST_COST[NINST] = {
            5, 5, 4, 5, 4, 3, 9, 7, 8, 6, 6, 4, 7, 6  /* COZY..TILT (BONK=9, TWANG=8, URCHIN=7, TURBO=7, LAVA=6, KNOT=6, TILT=6) */
        };
        uint32_t batched_inst = 0, batched_all = 0, batched_vmask[NINST];
        uint32_t c2_other = 0;
        int total_bv = 0;
        static f32 kslide_c, kslide_bpm_c = -1.0f;
        f32 kslide;
        if (bpm != kslide_bpm_c) {
            kslide_bpm_c = bpm;
            kslide_c = onepole_k(5.0f / bpm, SR / (f32)CTRL);
        }
        kslide = kslide_c;
        for (inst = 0; inst < NINST; inst++) {
            int key0 = -1, multi = 0, cnt = 0;
            uint32_t vm = 0;
            batched_vmask[inst] = 0;
            if (!(imask >> inst & 1u))
                continue;
            for (i = 0; i < NVOICE; i++) {
                int key;
                if (!voices[i].stage || PART_INST(voices[i].part) != inst)
                    continue;
                key = voice_key(&voices[i]);
                if (key >> 8 > 0 && key >> 8 < 32) { multi = 1; break; }   /* legacy closed layers stay on per-part path */
                if (key0 < 0) key0 = key;
                else if (key != key0) { multi = 1; break; }
                vm |= 1u << i;
                cnt++;
            }
            if (!multi && vm && key0 >= 0) {
                int gl_lay = key0 >> 8;
                const Mod *m = &ir[inst].m;
                const Blk *bb = gl_lay >= 32 ? trk_set(key0 & 255, gl_lay - 32) : part_set(key0);
                f32 kr0 = pending_i >= 0 ? 0.3f : m->kr;
                for (i = 0; i < NVOICE; i++)
                    if (vm >> i & 1u) {
                        vj_tab[i].def = insts[inst];
                        vj_tab[i].b = bb;
                        vj_tab[i].att = m->att;
                        vj_tab[i].kd = m->kd;
                        vj_tab[i].sus = m->sus;
                        vj_tab[i].kr = kr0;
                        vj_tab[i].kg = kg;
                        vj_tab[i].kslide = kslide;
                        vj_tab[i].dt = dt;
                    }
                batched_inst |= 1u << inst;
                batched_vmask[inst] = vm;
                batched_all |= vm;
                total_bv += cnt;
            }
        }
        if (batched_all) {
            uint32_t mine = 0;
            if (c2_run && total_bv >= 2) {
                uint8_t vidx[NVOICE], vcost[NVOICE];
                int nv = 0, k, w0 = 0, w2 = 0, on2;
                for (i = 0; i < NVOICE; i++) {
                    if (batched_all >> i & 1u) {
                        uint8_t c = INST_COST[PART_INST(voices[i].part)];
                        for (k = nv; k > 0 && vcost[k - 1] < c; k--) {
                            vidx[k] = vidx[k - 1];
                            vcost[k] = vcost[k - 1];
                        }
                        vidx[k] = (uint8_t)i;
                        vcost[k] = c;
                        nv++;
                    }
                }
                /* LPT greedy balance: ~55% of voice weight to Core 2, ~45% to Core 0 (Core 0 also mixes + runs FX) */
                for (k = 0; k < nv; k++) {
                    if (w2 * 9 <= w0 * 11) {
                        c2_other |= 1u << vidx[k];
                        w2 += vcost[k];
                    } else {
                        mine |= 1u << vidx[k];
                        w0 += vcost[k];
                    }
                }
                if (c2_other) {
                    on2 = c2_run(voices_job, c2_other);
                    H1_FAR(voices_job)(mine);
                    if (!on2 || c2_wait() != 0)
                        H1_FAR(voices_job)(c2_other);
                } else {
                    H1_FAR(voices_job)(mine);
                }
            } else {
                H1_FAR(voices_job)(batched_all);
            }
        }

    /* Instrument by instrument: each part's voices into the instrument's own pair of buffers, then the
     * instrument's post over the lot. An instrument holds one part's numbers at a time, so its block()
     * runs again before each part, and the part in hand goes last: its numbers are what the post and
     * the next note find. A closed layer is a group of its own (key: the part, and the layer above it),
     * on its own settings. */
    {
        /* V07-4 (P1-5): per-track + hand COZY headroom, envelope-weighted, always smooth (no cross-track ducking,
         * no held-gate release swell, no >=0.999f hard-step click; bit-exact 1.0f on single-note tracks). */
        f32 te[SQ_NTRK + 1] = {0};
        uint8_t tc[SQ_NTRK + 1] = {0};
        int s;
        for (i = 0; i < NSYN; i++)
            if (voices[i].stage && PART_INST(voices[i].part) == 0) {
                int slot_t = (voices[i].trk & VT_SEQ) ? (voices[i].trk & 7) : SQ_NTRK;
                f32 w = (voices[i].stage < 4) ? 1.0f : clampf(voices[i].env, 0.0f, 1.0f);
                te[slot_t] += w;
                tc[slot_t]++;
            }
        for (s = 0; s <= SQ_NTRK; s++) {
            f32 eff = te[s];
            if (opt[OPT_VOICE] == VOICE_UNISON)
                eff *= 0.5f;                     /* VOICE_UNISON already applies ug=0.42f per voice */
            if (tc[s] == 0) {
                cozy_ag[s] = 1.0f;
            } else {
                f32 cag_t = eff <= 1.0f ? 1.0f : 1.0f / sqrtfx(eff);
                f32 coeff = cag_t < cozy_ag[s] ? 0.12f : 0.04f;
                cozy_ag[s] += (cag_t - cozy_ag[s]) * coeff;
            }
        }
        /* Smooth multi-track synth-bus headroom: 1.0f for 0-2 synth tracks (bit-exact 1 & 2-track linearity),
         * scaling smoothly by 1/sqrt(N-1) for 3..6 concurrent synth tracks so stacked jams never slam LIM_T and bury drums. */
        {
            uint8_t sm = 0u;
            int ns = 0;
            for (i = 0; i < NSYN; i++)
                if (voices[i].stage && (voices[i].trk & VT_SEQ))
                    sm |= (uint8_t)(1u << (voices[i].trk & 7));
            for (s = 0; s < SQ_NTRK; s++)
                if (sm >> s & 1u) ns++;
            if (ns <= 2) {
                syn_hg += (1.0f - syn_hg) * 0.04f;
                if (syn_hg > 0.9995f) syn_hg = 1.0f;
            } else {
                f32 tgt = 1.0f / sqrtfx((f32)(ns - 1));
                syn_hg += (tgt - syn_hg) * (tgt < syn_hg ? 0.12f : 0.04f);
            }
        }
    }
    for (inst = 0; inst < NINST; inst++) {
        IRun *r = &ir[inst];
        const InstDef *def = insts[inst];
        uint16_t parts[NVOICE + 1];
        f32 fade = 1.0f, kr;
        int np = 0, p, j, in_hand = inst == cur_i, has_live = 0, has_trk = 0;
        int is_batched = (int)(batched_inst >> inst & 1u);
        uint32_t tmask = 0;                      /* the tracks its voices are on (bit NTRK: none) */
        if (imask >> inst & 1u)
            r->linger = LINGER;
        else if (!in_hand || sq_paused) {
            if (!r->linger) {
                r->ig = (mfx_open || seq_playing()) ? 1.0f : inst_gain(inst);
                continue;
            }
            fade = (f32)r->linger * (1.0f / (f32)LINGER);     /* its post rings out, then it is left alone */
            r->linger--;
        }
        for (i = 0; i < NVOICE; i++) {
            int pt = voices[i].part, key;
            if (!voices[i].stage || PART_INST(pt) != inst)
                continue;
            j = voices[i].trk & 0x7F;
            tmask |= 1u << (j < NTRK ? j : (seq_playing() ? NTRK : 0));  /* bit NTRK = unassigned live play while seq runs */
            key = voice_key(&voices[i]);
            has_trk |= key >> 8 >= 32;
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
        b = &r->b;
        for (p = 0; p < np; p++) {
            uint32_t mine = 0, other = 0;
            int nv = 0, gl_lay = parts[p] >> 8;
            const Mod *m = gl_lay && gl_lay < 32 ? &lrun[(gl_lay - 1) & (NLAYER - 1)].m : &r->m;
            f32 lg = 1.0f;
            if (is_batched) {
                mine = batched_vmask[inst];
            } else {
                b = gl_lay >= 32 ? trk_set(parts[p] & 255, gl_lay - 32) : gl_lay ? lay_set(parts[p] & 255, gl_lay) : part_set(parts[p]);
                if (gl_lay && gl_lay < 32) {                    /* the layer's own volume, eased (~5 ms) */
                    LRun *lr = &lrun[(gl_lay - 1) & (NLAYER - 1)];
                    f32 t = lay_gain(gl_lay);
                    lr->g += (t - lr->g) * 0.15f;
                    if (absf(t - lr->g) < 0.0005f)
                        lr->g = t;
                    lg = lr->g;
                }
                kr = pending_i >= 0 ? 0.3f : m->kr;
                for (i = 0; i < NVOICE; i++)     /* every other voice of the part to the second core, if there is one */
                    if (voices[i].stage && voice_key(&voices[i]) == parts[p]) {
                        vj_tab[i].def = def;
                        vj_tab[i].b = b;
                        vj_tab[i].att = m->att;
                        vj_tab[i].kd = m->kd;
                        vj_tab[i].sus = m->sus;
                        vj_tab[i].kr = kr;
                        vj_tab[i].kg = kg;
                        vj_tab[i].kslide = kslide;
                        vj_tab[i].dt = dt;
                        if (c2_run && nv % 3 != 0)
                            other |= 1u << i;
                        else
                            mine |= 1u << i;
                        nv++;
                    }
                if (other) {
                    int on2 = c2_run(voices_job, other);
                    H1_FAR(voices_job)(mine);
                    if (!on2 || c2_wait() != 0)  /* it did not take them, or it dropped them: here, then */
                        H1_FAR(voices_job)(other);
                } else
                    H1_FAR(voices_job)(mine);
            }
            for (i = 0; i < NVOICE; i++) {
                Voice *v = &voices[i];
                const f32 *tmp = vt[i];
                f32 e0, e1, g, gl, gr, de, pan, pl, pr, s = 0.0f, tail, vk, y;
                if (!((mine | other) >> i & 1u))
                    continue;
                e0 = v->env_prev;
                e1 = v->env;
                g = def->gain * m->vol * algo_gain[inst][PART_ALGO(parts[p])] * v->vamp * lg;
                pan = clampf(v->pan + m->panmod, -1.0f, 1.0f);
                pl = 1.0f - maxf(0.0f, pan) * 0.8f;
                pr = 1.0f + minf(0.0f, pan) * 0.8f;
                if (inst == 0) {
                    int slot_t = (v->trk & VT_SEQ) ? (v->trk & 7) : SQ_NTRK;
                    g *= cozy_ag[slot_t];        /* per-track + hand COZY chord headroom (1.0f at 1 voice -> bit-exact single-note gates) */
                }
                if (v->trk & VT_SEQ) {           /* a sequencer track's note: bit-exact at 100% solo, smooth multi-track synth headroom */
                    const SeqTrack *st_ = &tp->trk[v->trk & 7];
                    f32 tf = (f32)st_->level * 0.01f;
                    g *= tf * (0.35f + 0.65f * tf); /* smooth audio taper (1.0 at 100%, -9 dB at 50%, clean low end) */
                    if (st_->is_drum) {
                        uint8_t lv = SEQ_LVOL_GET(st_, v->note % 12u);
                        if (lv < 15u) {
                            f32 lf = (f32)seq_lvol_pct(lv) * 0.01f;
                            g *= lf * lf;        /* audio taper: smooth low-end control on hats/drums, 1.0 at 100% */
                        }
                    } else {
                        g *= syn_hg;             /* 1.0f for 1 synth track; 1/sqrt(N) for 2+ so drums never get crushed by LIM_T */
                        if (is_string(inst))
                            g *= 0.56f;          /* tame TWANG (-5 dB) in sequencer mix to match other synths */
                    }
                    if (st_->pan != 0) {
                        f32 tpan = (f32)st_->pan * (1.0f / 50.0f);
                        f32 at = absf(tpan);
                        f32 ang = (tpan + 1.0f) * 0.125f;
                        f32 cpl = tsin(0.25f - ang) * 1.41421356f;
                        f32 cpr = tsin(ang) * 1.41421356f;
                        pl = pl * (1.0f - at) + cpl * at;
                        pr = pr * (1.0f - at) + cpr * at;
                    }
                } else if (seq_playing()) {
                    g *= 0.80f;                  /* unassigned live HOME overplay headroom over running mix */
                }
                {
                    f32 g0 = v_gain_ok[i] ? v_gain[i] : g;
                    f32 g1 = g0 + (g - g0) * 0.18f;
                    if (absf(g - g1) < 0.0005f) g1 = g;
                    v_gain[i] = g1;
                    v_gain_ok[i] = 1u;
                    g = g1;
                }
                gl = g * pl;
                gr = g * pr;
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
                if (vk >= 1.0f && tail == 0.0f)
                    for (n = 0; n < CTRL; n++) {
                        s = tmp[n] * e0;
                        e0 += de;
                        bl[n] += s * gl;
                        br[n] += s * gr;
                    }
                else {
                    f32 lp = v->vlp[0], lp2 = v->vlp[1];
                    for (n = 0; n < CTRL; n++) {
                        s = tmp[n] * e0;
                        e0 += de;
                        if (vk < 1.0f) {
                            lp += (s - lp) * vk;
                            lp2 += (lp - lp2) * vk;
                            s = lp2;
                        }
                        y = tail;
                        tail *= 0.985f;          /* (about 1.5 ms) */
                        bl[n] += s * gl + y * pl;
                        br[n] += s * gr + y * pr;
                    }
                    v->vlp[0] = lp;
                    v->vlp[1] = lp2;
                    if (absf(tail) < 1.0e-6f)
                        tail = 0.0f;
                    v->tail = tail;
                }
                v->last = s * g + tail;
                {                                /* what the sidechain and a shared instrument's sends take of it */
                    int t = v->trk & 0x7F;
                    f32 rv = 0.0f, dl = 0.0f, key = 0.0f;
                    if ((tmask & (tmask - 1u)) && (t < NTRK || !seq_playing())) {
                        int st_t = t < NTRK ? t : 0;
                        rv = trk_send[st_t][0] * r->ig;
                        dl = trk_send[st_t][1] * r->ig;
                    }
                    if (sc_duck && (t == sc.src || (sc.src == 0 && is_drum(inst))) &&
                        (!is_drum(inst) || (v->note % 12) == 0)) {
                        f32 kg_sc = def->gain * algo_gain[inst][PART_ALGO(parts[p])] * v->vamp;
                        key = kg_sc * 3.6f * exp2fx(-v->age * 16.0f); /* pre-fader ~90 ms BD key window */
                    }
                    if (rv != 0.0f || dl != 0.0f || key != 0.0f) {
                        f32 ev = v->env_prev;
                        for (n = 0; n < CTRL; n++) {
                            f32 x = tmp[n] * ev;
                            ev += de;
                            if (rv != 0.0f && any_r) { srl[n] += x * gl * rv; srr[n] += x * gr * rv; }
                            if (dl != 0.0f && any_d) { sdl[n] += x * gl * dl; sdr[n] += x * gr * dl; }
                            if (key != 0.0f) sck[n] += x * key;
                        }
                    }
                }
                if (v->stage == 4 && v->env <= 0.0f) {
                    v->stage = 0;
                    v->last = v->tail = v->vlp[0] = v->vlp[1] = 0.0f;
                    v_gain_ok[i] = 0u;
                }
            }
        }
        if (in_hand && !has_live && !has_trk)
            b = part_set(live);
        if (def->post) {
            if (mfx_open || seq_playing()) {
                f32 pg = 0.0f;
                int any_solo = 0, ti;
                for (ti = 0; ti < SQ_NTRK; ti++)
                    any_solo |= tp->trk[ti].solo;
                for (ti = 0; ti < SQ_NTRK; ti++) {
                    int match = tmask ? (int)(tmask >> ti & 1u) : (tp->trk[ti].inst == inst);
                    int heard = any_solo ? tp->trk[ti].solo : !tp->trk[ti].mute;
                    if (match && heard) {
                        f32 lv = (f32)tp->trk[ti].level * 0.01f;
                        if (lv > pg) pg = lv;
                    }
                }
                if (tmask >> NTRK & 1u)
                    pg = maxf(pg, 0.80f);
                if (sq_paused)
                    pg = 0.0f;
                r->b.post_g = pg;
            } else {
                r->b.post_g = 1.0f;
            }
            def->post(b, bl, br, CTRL);
        }
        {
            /* Into the mix at the instrument's own volume, after its post: turned down it is the same
             * sound, quieter. The gain eases (about 10 ms) and ramps across the block, so a turn of the
             * knob does not zip. At full, and that is how every instrument comes, the samples go in
             * untouched. */
            f32 tg = (mfx_open || has_trk) ? 1.0f : inst_gain(inst), g0 = r->ig, g1 = g0 + (tg - g0) * 0.07f;
            if (absf(tg - g1) < 0.0004f)
                g1 = tg;
            r->ig = g1;
            if (fade < 1.0f || g0 != 1.0f || g1 != 1.0f) {
                f32 g = g0 * fade, dg = (g1 - g0) * fade * (1.0f / (f32)CTRL);
                for (n = 0; n < CTRL; n++) {
                    bl[n] *= g;
                    br[n] *= g;
                    g += dg;
                }
            }
            if (sc_split && is_drum(inst)) {
                for (n = 0; n < CTRL; n++) {     /* T1+T2 dry drums bypass sidechain so kicks/hats stay 100% punchy */
                    sc_dl[n] += bl[n];
                    sc_dr[n] += br[n];
                }
            } else {
                for (n = 0; n < CTRL; n++) {
                    L[n] += bl[n];
                    R[n] += br[n];
                }
            }
            if (!(tmask & (tmask - 1u))) {       /* one track's (or its tail): that track's sends take it whole */
                int t = trk_of[inst];
                if (tmask)
                    for (t = 0; !(tmask >> t & 1u); t++)
                        ;
                if (t >= NTRK && !seq_playing())
                    t = 0;
                if (t < NTRK) {
                    f32 rv = trk_send[t][0], dl = trk_send[t][1];
                    if (rv != 0.0f && any_r)
                        for (n = 0; n < CTRL; n++) {
                            srl[n] += bl[n] * rv;
                            srr[n] += br[n] * rv;
                        }
                    if (dl != 0.0f && any_d)
                        for (n = 0; n < CTRL; n++) {
                            sdl[n] += bl[n] * dl;
                            sdr[n] += br[n] * dl;
                        }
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
    if (sc_split) {
        for (n = 0; n < CTRL; n++) {
            f32 x = sc_dl[n], y = sc_dr[n];
            sc_sub_l += SUB_K * (x - sc_sub_l);
            sc_sub_r += SUB_K * (y - sc_sub_r);
            if (absf(sc_sub_l) < 1.0e-12f) sc_sub_l = 0.0f;
            if (absf(sc_sub_r) < 1.0e-12f) sc_sub_r = 0.0f;
            sc_dl[n] = x - sc_sub_l;
            sc_dr[n] = y - sc_sub_r;
        }
    }

    {
        uint32_t w = scope_w;
        const int add_sc = sc_split;
        for (n = 0; n < CTRL; n++) {
            f32 xl = L[n] + (add_sc ? sc_dl[n] : 0.0f), xr = R[n] + (add_sc ? sc_dr[n] : 0.0f);
            f32 m = (xl + xr) * 0.5f, am = absf(m);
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
    }

    if (any_r || any_d)
        fx_set_sends(any_d ? sdl : 0, any_d ? sdr : 0, any_r ? srl : 0, any_r ? srr : 0);
    else
        fx_set_sends(0, 0, 0, 0);
    if (mfx_tail)
        mfx_tail--;
    {
        const InstParams *fip;
        uint8_t tone_fx3;
        const int keyed = sc_split;
        if (eng_master_fx() || mfx_tail) {
            int k;
            for (k = 0; k < 4; k++)
                lay_fx.fx[k] = mfx[k];
            lay_fx_on = 0;
            fip = &lay_fx;
        } else if (layers() && nlev > 0) {
            int k, turned = 0;
            for (k = 0; k < 4; k++) {
                turned |= fx_seen[k] != st.ip[cur_i].fx[k];
                fx_seen[k] = st.ip[cur_i].fx[k];
            }
            if (fx_seen_i != cur_i)              /* (another instrument in hand: nothing was turned) */
                turned = 0;
            fx_seen_i = (uint8_t)cur_i;
            if (!lay_fx_on) {                    /* keep the echo and reverb as the player has them now */
                lay_fx = st.ip[cur_i];
                lay_fx_on = 1;
            } else if (turned && ui_page() == PG_FX) {
                for (k = 0; k < 4; k++) lay_fx.fx[k] = st.ip[cur_i].fx[k];
            }
            fip = &lay_fx;
        } else {
            lay_fx_on = 0;
            fip = &st.ip[cur_i];
        }
        tone_fx3 = fip->fx[3];
        if (keyed) {
            H1_FAR(fx_tone_apply)(sc_dl, sc_dr, sc_tone_s, tone_fx3);
            if (sc_drum_fx || sc_tap_g > 0.0005f) {
                /* 2-pole 180 Hz HPF on W2 drum FX feed: keeps kick sub-bass out of reverb/delay mud & limiter */
                const f32 hk = sc_hpf_k ? sc_hpf_k : (sc_hpf_k = onepole_k(1.0f / (H1_TAU * 180.0f), SR));
                const f32 to = sc_drum_fx ? 1.0f : 0.0f;
                for (n = 0; n < CTRL; n++) {
                    f32 x = sc_dl[n] + sc_dr[n];
                    sc_tap_lp[0] += (x - sc_tap_lp[0]) * hk;
                    x -= sc_tap_lp[0];
                    sc_tap_lp[1] += (x - sc_tap_lp[1]) * hk;
                    sc_tap_g += (to - sc_tap_g) * 0.003f;   /* ~8 ms smooth W1/W2 crossfade */
                    sc_tap[n] = (x - sc_tap_lp[1]) * sc_tap_g;
                }
                fx_set_dry_tap(sc_tap);
            } else {
                sc_tap_g = sc_tap_lp[0] = sc_tap_lp[1] = 0.0f;
                fx_set_dry_tap(0);
            }
        } else {
            fx_set_dry_tap(0);
        }
        H1_FAR(fx_block)(L, R, fip, bpm);
        if (sc_duck)
            H1_FAR(fx_sc_block)(L, R, keyed ? sck : L, keyed ? sck : R, &sc);
        if (keyed)
            for (n = 0; n < CTRL; n++) {
                L[n] += sc_dl[n];
                R[n] += sc_dr[n];
            }
    }
    if (punch_mask || fx_punch_active())
        fx_punch_block(L, R, punch_mask, bpm);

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
#define LIM_REL 0.0072f                          /* a control block's step back towards 1 (about 100 ms) */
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
SMALL int eng_silent(void)
{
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
    for (i = 0; i < NTRK; i++)
        trk_send[i][0] = trk_send[i][1] = 0.0f;
    for (i = 0; i < TRK_KSLOTS; i++) {
        trk_kat[i] = 0xFFFFFFFFu;
        trk_kpart[i] = 0xFFFFu;
        trk_kkey[i] = 0xFFu;
        trk_kpat[i] = 0xFFu;
    }
    for (i = 0; i <= SQ_NTRK; i++)
        cozy_ag[i] = 1.0f;
    sq_ring[0] = sq_ring[1] = 0;
    for (i = 0; i < NINST; i++)
        trk_of[i] = VT_NONE;
    note_trk = -1;
    locks_off();
    view_pat = 0;
    sc_seen = SC_SEEN_DEF;
    sc_drum_fx = 1;                              /* W2 DRUMS TO FX default (180 Hz HPF'd drum feed) */
    sc_was_split = 0;
    sc_tap_lp[0] = sc_tap_lp[1] = sc_tap_g = 0.0f;
    sc_sub_l = sc_sub_r = 0.0f;
    sc_tone_s[0][0] = sc_tone_s[0][1] = sc_tone_s[1][0] = sc_tone_s[1][1] = 0.0f;
    fx_set_dry_tap(0);
    sc.src = 0; sc.thresh = exp2fx((16.0f - 40.0f) * 0.1661f); sc.ratio = 6.0f; sc.attack_ms = 0.8f; sc.release_ms = 110.0f; sc.mix = 0.0f;
    punch_mask = 0;
    lay_fx_on = mfx_set = mfx_open = 0;
    mfx_tail = 0;
    for (i = 0; i < NVOICE; i++) { sq_gate[i] = 0u; sq_drum_cut[i] = 0u; }
    sq_was = sq_paused = 0;
    for (i = 0; i < SQ_NTRK; i++) sq_prev_note[i] = 0u;
    seq_init();
    {
        uint8_t *p = (uint8_t *)ir;
        uint32_t k;
        for (k = 0; k < sizeof ir; k++)
            p[k] = 0;
    }
    for (i = 0; i < NINST; i++)
        ir[i].ig = inst_gain(i);
    {
        uint8_t *p = (uint8_t *)lrun;
        uint32_t k;
        for (k = 0; k < sizeof lrun; k++)
            p[k] = 0;
    }
    for (i = 0; i < 128; i++)
        rec_part[i] = rec_lay[i] = 0;
    for (i = 0; i < NLAYER; i++)                 /* (no take is going on) */
        if (st.layer[i].open) {
            layer_snap(&st.layer[i]);
            st.layer[i].open = 0;
        }
    lim_g = lim_need = 1.0f;
    lay_was = layers();
    switch_instrument(st.inst < NINST ? st.inst : 0);
    for (i = 0; i < NVOICE; i++) {               /* nothing sounds and nothing runs: as the power coming on leaves it */
        voices[i].serial = 0;
        voices[i].stage = 0;
        voices[i].gate = 0;
        voices[i].seq = 0;
    }
    loop_state = LOOP_EMPTY;
    nlev = 0;
    rec_forget();
    loop_pos = 0.0f;
    loop_held[0] = loop_held[1] = loop_held[2] = loop_held[3] = 0;
    latched[0] = latched[1] = latched[2] = latched[3] = 0;
    latched_midi[0] = latched_midi[1] = latched_midi[2] = latched_midi[3] = 0;
    phys_down = nheld = arp_ncur = 0;
    arp_acc = 1e9f;
    step_playing = step_write = step_cursor = step_at = 0;
    step_nsnd = step_gesture = 0;
    step_acc = step_off = 0.0f;
    free_on = 0;
    click_at = -1;
    ev_r = ev_w;                                 /* (and whatever the panel had asked for is not done) */
    cue_p = 0;
    pending_i = -1;
    fade_blocks = 0;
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
    vis->beat = beat_out;
    vis->notes = note_count;
    vis->last_pitch = last_pitch;
    vis->hand = hand_count;
    vis->hand_pitch = hand_pitch;
    for (i = 0; i < NVOICE; i++)                 /* the picture is the instrument in hand: other instruments never trigger it */
        if (PART_INST(voices[i].part) != cur_i) {
            vis->v[i].on = 0;
            vis->v[i].serial = 0;
        }
    vis->scope = scope;
    vis->scope_pos = (int)(scope_w & (SCOPE_N - 1));
}

SMALL uint32_t eng_sounding_lo(void)
{
    uint32_t m = 0;
    int i, base = 53 + 12 * st.octave + opt[OPT_TRANS] - TRANS_MID;   /* (TRANSPOSE: still on the key played) */
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate && !(voices[i].trk & VT_SEQ)) {
            int k = (int)voices[i].note - base;
            if (k >= 0 && k < H1_NKEYS)
                m |= 1u << k;
        }
    return m;
}

/* main loop: is anything recorded that was played on this instrument (LAYERS: what holding REC would clear) */
SMALL int eng_seq_has(int inst)
{
    int i, j, ne = nlev;
    if (st.seq[0] == SEQ_STEP) {
        for (i = 0; i < NSTEP; i++)
            for (j = 0; j < NSNOTE; j++)
                if (st.steps[i][j] && tag_inst(st.step_part[i][j]) == inst)
                    return 1;
        return 0;
    }
    for (i = 0; i < ne && i < NLEV; i++)
        if (tag_inst(lev[i].part) == inst)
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

/* ---- the loop, kept across a power-off (h1_loop) ----------------------------------------------
 * "H1LP", a version byte, the loop's length in ticks and its events, eight bytes each, written and read a
 * byte at a time (the blob may sit at any address). The layers the events name are in the state. */
#define LOOP_MAGIC 0x504C3148u                   /* "H1LP" */
#define LOOP_HEAD 12u

SMALL static void put16(uint8_t *d, uint32_t v) { d[0] = (uint8_t)v; d[1] = (uint8_t)(v >> 8); }
SMALL static uint32_t get16(const uint8_t *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8; }

/* The loop as it is saved: the header, then the events as they lie in RAM, so no copy of 16 KB is kept for
 * it. An event's bytes are tick (little-endian), note, on, part, layer, velocity, 0; bit 7 of on (played
 * this pass) is left as it is, since eng_loop_load masks it.
 * Main loop only. The events change only while a take records; bit 7 of on may still drop at the next
 * round after one, which a load ignores. */
SMALL const uint8_t *eng_loop_blob(uint32_t *size)
{
    int ne = nlev, i;
    uint8_t *h = loop_mem.head;
    for (i = 0; i < ne; i++)                     /* a layer let go since is no layer (as it plays already) */
        lev[i].lay = (uint8_t)layer_of(lev[i].lay, lev[i].part);
    put16(h, LOOP_MAGIC & 0xFFFFu);
    put16(h + 2, LOOP_MAGIC >> 16);
    h[4] = 3;                                    /* version: 3 post-BARD (14 inst), 2 pre-BARD (15 inst), 1 PART_V8 */
    h[5] = 0;
    put16(h + 6, (uint32_t)ne);
    put16(h + 8, (uint32_t)loop_len);
    put16(h + 10, 0);
    *size = LOOP_HEAD + (uint32_t)ne * 8u;
    return h;
}

static uint8_t loop_part_remap_15(uint8_t p)
{
    uint32_t idx, inst, algo;
    if (!p) return 0u;
    idx = (uint32_t)p - 1u;
    inst = idx / NALGO;
    algo = idx % NALGO;
    if (inst >= 15u) return 0u;
    if (inst == 12u) return PART(8, 0);          /* BARD -> TWANG algo 0 */
    if (inst > 12u) inst--;                      /* TURBO 13->12, TILT 14->13 */
    return PART(inst, algo);
}

/* After the state (h1_state_load), before the audio starts. Anything that does not read as a loop is refused
 * and the loop stays empty; every value is brought into range. */
SMALL int eng_loop_load(const uint8_t *b, uint32_t n)
{
    uint32_t ne, len, i, k = 0;
    if (!b || n < LOOP_HEAD || get16(b) != (LOOP_MAGIC & 0xFFFFu) || get16(b + 2) != (LOOP_MAGIC >> 16) || b[4] < 1 || b[4] > 3)
        return -1;
    ne = get16(b + 6);
    len = get16(b + 8);
    if (ne > NLEV || n < LOOP_HEAD + ne * 8u || len < 24u || len > 128u * 480u)
        return -1;
    loop_release();                              /* (what the loop it replaces held: let go) */
    for (i = 0; i < ne; i++) {
        const uint8_t *e = b + LOOP_HEAD + i * 8u;
        uint32_t tick = get16(e);
        if (tick >= len)
            continue;
        {                                        /* in order of tick: 0.2.2 and 0.3.0's first saves kept them as played */
            LEv *d;
            nlev = (int)k;
            d = lev_insert((uint16_t)tick);
            d->tick = (uint16_t)tick;
            d->note = e[2] & 127u;
            d->on = e[3] & 1u;
            d->part = b[4] == 1 ? loop_part_remap_15(PART_V8(e[4]))
                    : b[4] == 2 ? loop_part_remap_15(e[4])
                    : part_ok(e[4]) ? e[4] : 0u;
            if (d->part && e[5] >= 1 && e[5] <= NLAYER && !st.layer[e[5] - 1].part) {
                st.layer[e[5] - 1].part = d->part;  /* a layer the state lost (saved apart, before 0.3.3): back, at */
                layer_snap(&st.layer[e[5] - 1]);    /* full and heard, on the part's settings as they are now */
            }
            d->lay = (uint8_t)layer_of(e[5], d->part);
            d->vel = e[6] & 127u;
            d->rsv = 0;
        }
        k++;
    }
    nlev = (int)k;
    rec_forget();
    loop_len = (f32)len;
    loop_pos = 0.0f;
    loop_state = nlev ? LOOP_IDLE : LOOP_EMPTY;
    loop_gen++;
    layers_tidy();                               /* (layers a state kept that this loop has no note on) */
    return 0;
}

SMALL uint32_t eng_loop_gen(void) { return loop_gen; }

SMALL int eng_loop_taking(void)
{
    int s = loop_state;
    return s == LOOP_REC || s == LOOP_DUB;
}

SMALL int eng_loop_quiet(void)
{
    int s = loop_state;
    return s == LOOP_EMPTY || s == LOOP_IDLE;
}

/* main loop: the layers notes are on (in the loop or the steps, whichever is showing) */
SMALL int eng_layer_count(void)
{
    uint8_t used[NLAYER];
    uint32_t mask = 0;
    int i, j, n = 0, ne = nlev;
    for (i = 0; i < NLAYER; i++)
        used[i] = 0;
    if (st.seq[0] == SEQ_STEP) {
        for (i = 0; i < NSTEP; i++)
            for (j = 0; j < NSNOTE; j++)
                if (st.steps[i][j] && st.step_lay[i][j] && st.step_lay[i][j] <= NLAYER)
                    used[st.step_lay[i][j] - 1] = 1;
    } else
        for (i = 0; i < ne && i < NLEV; i++)
            if (lev[i].lay && lev[i].lay <= NLAYER)
                used[lev[i].lay - 1] = 1;
    for (i = 0; i < NLAYER; i++) {
        n += used[i];
        mask |= (uint32_t)used[i] << i;
    }
    lay_used = mask;                             /* (the stems: only a layer with notes takes one) */
    return n;
}

/* main loop: is a take going into a layer now (1..NLAYER), 0 if not */
SMALL int eng_layer_rec(void)
{
    int i;
    for (i = 0; i < NLAYER; i++)
        if (st.layer[i].open)
            return i + 1;
    return 0;
}
SMALL int eng_loop_used(void) { return nlev; }
SMALL uint32_t eng_loop_full(void) { return loop_full; }
