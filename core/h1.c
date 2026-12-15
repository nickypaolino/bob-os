/* h1 - the public calls that are not the UI's or the engine's own: start-up and saved state. */
#include "internal.h"
#include "seq.h"

SMALL const uint8_t *h1_knob_default(int inst, int algo)
{
    /* Targeted sweet-spot overrides for specialized algorithms where def.knob0 lands on a boundary */
    static const uint8_t K_URCHIN_BASS[4]  = {24, 52, 50, 30}; /* 1 FM BASS  */
    static const uint8_t K_URCHIN_DUB[4]   = {26, 44, 50, 20}; /* 2 DUB CHORD */
    static const uint8_t K_URCHIN_ACID[4]  = {22, 62, 50, 32}; /* 3 ACID FM  */
    static const uint8_t K_URCHIN_BRASS[4] = {24, 48, 50, 22}; /* 4 FM BRASS */
    static const uint8_t K_URCHIN_BELL[4]  = {32, 40, 50, 16}; /* 5 FM BELL  */
    static const uint8_t K_URCHIN_CHAOS[4] = {28, 56, 50, 26}; /* 6 FM CHAOS */
    static const uint8_t K_URCHIN_COMB[4]  = {25, 42, 28, 30}; /* 7 FM COMB  */
    static const uint8_t K_URCHIN_SWARM[4] = {30, 48, 50, 24}; /* 8 FM SWARM */
    static const uint8_t K_BUSH_GROWL[4]   = {38, 48, 42, 48};
    static const uint8_t K_BUSH_OXIDE[4]   = {45, 42, 50, 32};
    static const uint8_t K_BUSH_SPEC[4]    = {32, 30, 74, 38};
    static const uint8_t K_BUSH_COMB[4]    = {35, 55, 65, 35};
    static const uint8_t K_BUSH_RAVE[4]    = {42, 62, 72, 40};
    static const uint8_t K_SLAB_TINE[4]    = {68, 22, 48, 28};
    static const uint8_t K_ORBIT_SHUT[4]   = {52, 58, 45, 35};
    if (inst == 7) {                             /* ELEKTRIK URCHIN */
        if (algo == 1) return K_URCHIN_BASS;
        if (algo == 2) return K_URCHIN_DUB;
        if (algo == 3) return K_URCHIN_ACID;
        if (algo == 4) return K_URCHIN_BRASS;
        if (algo == 5) return K_URCHIN_BELL;
        if (algo == 6) return K_URCHIN_CHAOS;
        if (algo == 7) return K_URCHIN_COMB;
        if (algo == 8) return K_URCHIN_SWARM;
    } else if (inst == 15) {                     /* BUSH */
        if (algo == 3) return K_BUSH_GROWL;
        if (algo == 4) return K_BUSH_OXIDE;
        if (algo == 6) return K_BUSH_SPEC;
        if (algo == 7) return K_BUSH_COMB;
        if (algo == 8) return K_BUSH_RAVE;
    } else if (inst == 14 && algo == 7)          /* SLAB TINE m7 */
        return K_SLAB_TINE;
    else if (inst == 1 && algo == 8)             /* ORBIT SHUTTER */
        return K_ORBIT_SHUT;
    return insts[inst]->def.knob0;
}

SMALL void knobs_default(int inst, int algo)
{
    int a, k;
    for (a = 0; a < NALGO; a++)
        if (algo < 0 || a == algo) {
            const uint8_t *d = h1_knob_default(inst, a);
            for (k = 0; k < 4; k++)
                KNOBS(inst, a)[k] = d[k];
        }
}

SMALL void inst_mod_default(int i)
{
    st.lfo2[i][0] = 0; st.lfo2[i][1] = 55; st.lfo2[i][2] = 0; st.lfo2[i][3] = 0;
    st.lfo_cfg[i][0] = 0; st.lfo_cfg[i][1] = 0; st.lfo_cfg[i][2] = 0; st.lfo_cfg[i][3] = 0;
    st.env_mod[i][0] = 0; st.env_mod[i][1] = 35; st.env_mod[i][2] = 0; st.env_mod[i][3] = 50;
}

static SMALL void inst_default(int i)
{
    st.ip[i] = insts[i]->def;
    knobs_default(i, -1);
    inst_mod_default(i);
    st.ink[i][0] = insts[i]->ink[0];
    st.ink[i][1] = insts[i]->ink[1];
    st.ink[i][2] = insts[i]->ink[2];
    if (i == 7)
        urchin_load_preset(st.ip[7].algo);
    if (i == 15) {
        static const uint8_t Z[sizeof(BushPatch)] = {0};
        bush_state_unpack(Z);
    }
}

static SMALL void defaults(void)
{
    int i;
    uint8_t *p = (uint8_t *)&st;
    for (i = 0; i < (int)sizeof st; i++)
        p[i] = 0;
    st.magic = H1_MAGIC;
    st.version = H1_VERSION;
    st.glo[0] = 112;                             /* tempo */
    st.glo[2] = 50;                              /* tune: centre */
    st.glo[3] = 100;                             /* bright */
    st.seq[0] = SEQ_STEP;                        /* the pattern sequencer (the loop recorder is gone) */
    st.seq[1] = 1;                               /* (the old step pattern's bars: 2, for sq_import_old) */
    st.seq[3] = 1;                               /* live recording snaps to 1/16 */
    st.seq[4] = 1;                               /* steps of 1/16 */
    st.ninst = NINST;
    for (i = 0; i < NSLOT; i++)
        inst_mod_default(i);
    for (i = 0; i < NINST; i++)
        inst_default(i);
}

uint8_t opt[NOPT];
static const uint8_t OPT_MAX[NOPT] = {
    16, 2, 1, 1, 1, 1, 2, 7, 1, 8, 6, 24,
    1, 16, 3, 1, 2, 1
};
const uint8_t KEYVEL[7] = {127, 112, 96, 80, 64, 48, 32};

/* rsv[0]: the channel (0 all, 1..16), PEDAL << 5, WHEEL << 6, LEDS << 7. rsv[1]: BEND, ANIM << 2, EGGS << 3,
 * SCREEN << 4, FX << 6, LEDS' SCALE << 7 (0.4.0). rsv[2]: MAXVOL, KEYVEL << 4. rsv[3]: TRANS + 4 (0.4.0; never
 * 0, so an older state's 0 reads as no transpose). */

SMALL void opt_unpack(void)
{
    int i;
    opt[OPT_CHAN] = st.rsv[0] & 31u;
    opt[OPT_PEDAL] = st.rsv[0] >> 5 & 1u;
    opt[OPT_WHEEL] = st.rsv[0] >> 6 & 1u;
    opt[OPT_LEDS] = st.rsv[0] >> 7 & 1u;
    opt[OPT_BEND] = st.rsv[1] & 3u;
    opt[OPT_ANIM] = st.rsv[1] >> 2 & 1u;
    opt[OPT_EGGS] = st.rsv[1] >> 3 & 1u;
    opt[OPT_SCREEN] = st.rsv[1] >> 4 & 3u;
    opt[OPT_FX] = st.rsv[1] >> 6 & 1u;
    if (st.rsv[1] >> 7)
        opt[OPT_LEDS] = 2;
    if (st.rsv[3] >> 5)                          /* (LEDS 3..7: in TRANSP's spare bits) */
        opt[OPT_LEDS] = (uint8_t)((st.rsv[3] >> 5) + 2);
    opt[OPT_MAXVOL] = st.rsv[2] & 15u;
    opt[OPT_KEYVEL] = st.rsv[2] >> 4 & 15u;
    opt[OPT_TRANS] = st.rsv[3] ? (uint8_t)((st.rsv[3] & 31u) - 4u) : TRANS_MID;
    opt[OPT_MIDI_MODE] = st.opt_v11[0];
    opt[OPT_AUTO_CH] = st.opt_v11[1];
    opt[OPT_CLK] = st.opt_v11[2];
    opt[OPT_MAP] = st.opt_v11[3];
    opt[OPT_MACRO] = st.opt_v11[4];
    opt[OPT_LAYOUT] = st.opt_v11[5];
    for (i = 0; i < NOPT; i++)
        if (opt[i] > OPT_MAX[i])
            opt[i] = i == OPT_TRANS ? TRANS_MID : 0;
    urchin_state_unpack(&st.opt_v11[6], st.ip[7].algo);
    bush_state_unpack((const uint8_t *)&st.layer[0]);
    opt_pack();
}

SMALL void opt_pack(void)
{
    st.rsv[0] = (uint8_t)(opt[OPT_CHAN] | opt[OPT_PEDAL] << 5 | opt[OPT_WHEEL] << 6 | (opt[OPT_LEDS] == 1) << 7);
    st.rsv[1] = (uint8_t)(opt[OPT_BEND] | opt[OPT_ANIM] << 2 | opt[OPT_EGGS] << 3 | opt[OPT_SCREEN] << 4
                          | opt[OPT_FX] << 6 | (opt[OPT_LEDS] == 2) << 7);
    st.rsv[2] = (uint8_t)(opt[OPT_MAXVOL] | opt[OPT_KEYVEL] << 4);
    st.rsv[3] = (uint8_t)((opt[OPT_TRANS] + 4u) | (opt[OPT_LEDS] > 2 ? (opt[OPT_LEDS] - 2u) << 5 : 0u));  /* (4..28: never 0, so 0 is an older state's "none") */
    st.opt_v11[0] = opt[OPT_MIDI_MODE];
    st.opt_v11[1] = opt[OPT_AUTO_CH];
    st.opt_v11[2] = opt[OPT_CLK];
    st.opt_v11[3] = opt[OPT_MAP];
    st.opt_v11[4] = opt[OPT_MACRO];
    st.opt_v11[5] = opt[OPT_LAYOUT];
    urchin_state_pack(&st.opt_v11[6]);
    bush_state_pack((uint8_t *)&st.layer[0]);
}

SMALL void h1_init(uint32_t sample_rate)
{
    defaults();
    opt_unpack();
    eng_init(sample_rate);
    sq_enter();
    ui_init();
}

SMALL void h1_frame(uint32_t now_ms) { ui_frame(now_ms); }
SMALL void h1_render(int32_t *lr, uint32_t n) { eng_render(lr, n); }
SMALL void h1_stems(int16_t *(*get)(uint32_t off, uint32_t *run), uint32_t stride) { eng_stems(get, stride); }

SMALL const void *h1_state(uint32_t *size)
{
    urchin_state_pack(&st.opt_v11[6]);
    bush_state_pack((uint8_t *)&st.layer[0]);
    if (size)
        *size = (uint32_t)sizeof st;
    return &st;
}

/* Take a saved blob. Call it right after h1_init, before the audio starts. Anything that does not
 * look like a state of this version or of one it can read (4, 5, 6 and 8) is refused, and every value is clamped to
 * its range.
 *
 * The blob is bytes at any address: it is copied out a byte at a time and nothing is read from it as
 * a word. (A byte buffer may sit at an odd address, and the FM-1's CPU stops on a word read from one:
 * reading the magic straight out of the blob kept the first h1 from starting once it had saved.) */
typedef char v4_is_664_bytes[H1_VERSION_4_SIZE == 664u ? 1 : -1];   /* what the FM-1s out there hold: these */
typedef char v5_is_920_bytes[H1_VERSION_5_SIZE == 920u ? 1 : -1];   /* must not move with the layout */
typedef char v6_is_1880_bytes[H1_VERSION_6_SIZE == 1880u ? 1 : -1];
typedef char v8_is_3160_bytes[H1_VERSION_8_SIZE == 3160u ? 1 : -1];
typedef char v9_is_3344_bytes[H1_VERSION_9_SIZE == 3344u ? 1 : -1];
typedef char v10_is_3536_bytes[H1_VERSION_10_SIZE == 3536u ? 1 : -1];
typedef char old_head_is_the_same[offsetof(H1Old, ip) == offsetof(H1State, ip) ? 1 : -1];
typedef char the_slots_hold_the_instruments[NINST <= NSLOT && NSLOT * NALGO < 255 ? 1 : -1];
typedef char v11_fits_a_store_object[sizeof(H1State) <= 3840u ? 1 : -1];
typedef char bush_patch_fits_layer[sizeof(BushPatch) <= sizeof(((H1State *)0)->layer) ? 1 : -1];
static SMALL void bytes(void *to, const uint8_t *from, uint32_t n)
{
    uint8_t *d = (uint8_t *)to;
    while (n--)
        *d++ = *from++;
}

/* the sequencer's settings brought into range, and what only the loop recorder used (the layers, the steps'
 * layers, LAYERS) emptied: the state keeps their room so an older state still loads, and the old steps
 * (sq_import_old) */
SMALL static void seq_tidy(void)
{
    uint32_t n;
    int i, j;
    st.seq[0] = SEQ_STEP;
    if (st.seq[1] > 7) st.seq[1] = 1;
    if (st.seq[3] > 2) st.seq[3] = 1;
    if (st.seq[4] > 2) st.seq[4] = 1;
    if (st.seq[5] > 2) st.seq[5] = CLICK_REC;
    st.seq[6] = st.seq[7] = 0;
    for (i = 0; i < NSTEP; i++)
        for (j = 0; j < NSNOTE; j++) {
            if (st.steps[i][j] > 128) st.steps[i][j] = 0;
            if (st.step_vel[i][j] > 127) st.step_vel[i][j] = 127;
            if (!part_ok(st.step_part[i][j])) st.step_part[i][j] = 0;
            st.step_lay[i][j] = 0;
        }
    for (n = 0; n < sizeof st.layer; n++)
        ((uint8_t *)st.layer)[n] = 0;
}

SMALL int h1_state_load(const void *blob, uint32_t size)
{
    const uint8_t *b = (const uint8_t *)blob;
    uint8_t *d = (uint8_t *)&st;
    uint32_t magic = 0, was, n;
    int i, j, pg, a, had;
    if (!blob)
        return -1;
    was = size == sizeof st ? H1_VERSION : size == H1_VERSION_10_SIZE ? 10u : size == H1_VERSION_9_SIZE ? 9u
        : size == H1_VERSION_8_SIZE ? 8u : size == H1_VERSION_6_SIZE ? 6u
        : size == H1_VERSION_5_SIZE ? 5u : size == H1_VERSION_4_SIZE ? 4u : 0u;
    if (!was)
        return -1;
    for (n = 0; n < 4u; n++)
        ((uint8_t *)&magic)[n] = b[n];
    if (magic != H1_MAGIC || b[offsetof(H1State, version)] != was)
        return -1;                               /* (refused: nothing has been touched) */
    if (was == H1_VERSION) {
        bytes(d, b, (uint32_t)sizeof st);
        had = st.ninst < NINST ? st.ninst : NINST;
    } else if (was == 10u) {
        for (n = 0; n < sizeof st; n++)
            d[n] = 0;
        bytes(d, b, (uint32_t)H1_VERSION_10_SIZE);
        had = st.ninst < NINST ? st.ninst : NINST;
    } else if (was == 9u) {
        for (n = 0; n < sizeof st; n++)
            d[n] = 0;
        bytes(d, b, (uint32_t)H1_VERSION_9_SIZE);
        for (i = 0; i < NSLOT; i++)
            inst_mod_default(i);
        had = st.ninst < NINST ? st.ninst : NINST;
    } else {
        /* An older state, of fourteen instruments of eight algorithms: each of its tables goes to the start
         * of this one's, and its parts are counted now. Before version 8 a step's notes have no velocity
         * (they play at full, as they did). Before version 6 a
         * step held four notes, with in version 5 the part of each after all the notes, and an
         * instrument's algorithms shared four knobs, so every algorithm starts from where those stood and
         * nothing sounds different after the update. The ninth algorithm (HOOVER) starts as new. */
        const uint8_t *notes = b + offsetof(H1Old, steps);
        for (n = 0; n < sizeof st; n++)
            d[n] = 0;
        bytes(d, b, (uint32_t)offsetof(H1Old, ip));
        bytes(st.ip, b + offsetof(H1Old, ip), H1_OLD_NINST * (uint32_t)sizeof(InstParams));
        bytes(st.ink, b + offsetof(H1Old, ink), H1_OLD_NINST * 3u);
        if (was >= 6u) {
            bytes(st.steps, notes, (uint32_t)sizeof st.steps);
            bytes(st.step_part, b + offsetof(H1Old, step_part), (uint32_t)sizeof st.step_part);
            for (i = 0; i < (int)H1_OLD_NINST; i++)
                for (a = 0; a < (int)H1_OLD_NALGO; a++)
                    bytes(st.knob[i][a], b + offsetof(H1Old, knob) + ((uint32_t)i * H1_OLD_NALGO + (uint32_t)a) * 4u, 4u);
        } else {
            const uint8_t *parts = was >= 5u ? notes + NSTEP * H1_OLD_SNOTE : 0;
            for (i = 0; i < NSTEP; i++)
                for (j = 0; j < NSNOTE; j++) {
                    st.steps[i][j] = j < (int)H1_OLD_SNOTE ? notes[(uint32_t)i * H1_OLD_SNOTE + (uint32_t)j] : 0;
                    st.step_part[i][j] = parts && j < (int)H1_OLD_SNOTE ? parts[(uint32_t)i * H1_OLD_SNOTE + (uint32_t)j] : 0;
                }
            for (i = 0; i < (int)H1_OLD_NINST; i++)
                for (a = 0; a < (int)H1_OLD_NALGO; a++)
                    for (j = 0; j < 4; j++)
                        st.knob[i][a][j] = st.ip[i].knob0[j];
        }
        if (was >= 8u)
            bytes(st.step_vel, b + offsetof(H1Old, step_vel), (uint32_t)sizeof st.step_vel);
        for (i = 0; i < NSTEP; i++)
            for (j = 0; j < NSNOTE; j++)
                st.step_part[i][j] = PART_V8(st.step_part[i][j]);
        for (i = 0; i < (int)H1_OLD_NINST && i < NINST; i++)
            for (a = (int)H1_OLD_NALGO; a < NALGO; a++)
                knobs_default(i, a);
        for (i = 0; i < NSLOT; i++)
            inst_mod_default(i);
        had = (int)H1_OLD_NINST < NINST ? (int)H1_OLD_NINST : NINST;
    }
    for (i = had; i < NSLOT; i++) {              /* instruments that came after the state was saved: as new */
        uint8_t *p = (uint8_t *)&st.ip[i];
        for (n = 0; n < sizeof st.ip[i]; n++)
            p[n] = 0;
        for (n = 0; n < 3u; n++)
            st.ink[i][n] = 0;
        for (a = 0; a < NALGO; a++)
            for (j = 0; j < 4; j++)
                st.knob[i][a][j] = 0;
        inst_mod_default(i);
        if (i < NINST)
            inst_default(i);
    }
    if (was < H1_VERSION) {
        for (n = 0; n < sizeof st.layer; n++)
            ((uint8_t *)st.layer)[n] = 0;
        st.ip[0].mix[1] = 0;
    } else {
        st.ip[0].mix[1] &= 1u;
    }
    opt_unpack();                                /* (0.3.0 and before kept zeros there: every setting as it was) */
    st.ninst = NINST;
    st.version = H1_VERSION;
    if (st.inst >= NINST) st.inst = 0;
    st.octave = (int8_t)iclamp(st.octave, -2, 2);
    st.hud &= 1;
    for (i = 0; i < NINST; i++) {
        uint8_t keep = st.inst;
        st.inst = (uint8_t)i;
        for (j = 0; j < 4; j++) {
            if (st.ip[i].knob0[j] > 100) st.ip[i].knob0[j] = 100;
            for (a = 0; a < NALGO; a++)
                if (KNOBS(i, a)[j] > 100) KNOBS(i, a)[j] = 100;
        }
        if (st.ip[i].algo >= NALGOS(i)) st.ip[i].algo = 0;
        if (st.ip[i].mix[IP_CUT] > 100) st.ip[i].mix[IP_CUT] = 0;           /* (not a volume: full, rather than an instrument gone quiet) */
        for (pg = 1; pg < NPAGE; pg++)
            for (j = 0; j < 4; j++) {
                uint8_t *v = page_value(pg, j);
                *v = (uint8_t)iclamp(*v, page_param(pg, j)->min, page_param(pg, j)->max);
            }
        st.lfo2[i][0] = (uint8_t)iclamp(st.lfo2[i][0], 0, 7);
        st.lfo2[i][1] = (uint8_t)iclamp(st.lfo2[i][1], 0, 100 + LFO_NSYNC);
        st.lfo2[i][2] = (uint8_t)iclamp(st.lfo2[i][2], 0, 100);
        st.lfo2[i][3] = (uint8_t)iclamp(st.lfo2[i][3], 0, 6);
        for (j = 0; j < 2; j++) {
            uint8_t *c0 = &st.lfo_cfg[i][j * 2], *c1 = &st.lfo_cfg[i][j * 2 + 1];
            lfo_cfg_set(c0, c1, lfo_cfg_mode(*c0), lfo_cfg_pol(*c0), lfo_cfg_phase(*c0, *c1), lfo_cfg_slew(*c1));
        }
        st.env_mod[i][0] = (uint8_t)iclamp(st.env_mod[i][0], 0, 100);
        st.env_mod[i][1] = (uint8_t)iclamp(st.env_mod[i][1], 0, 100);
        st.env_mod[i][2] = (uint8_t)iclamp(st.env_mod[i][2], 0, 5);
        st.env_mod[i][3] = (uint8_t)iclamp(st.env_mod[i][3], 0, 100);
        st.inst = keep;
    }
    seq_tidy();
    eng_init(0);
    sq_import_old();                             /* a step pattern from before the pattern sequencer */
    sq_enter();
    ui_init();
    return 0;
}

SMALL int h1_instrument(void) { return st.inst; }
SMALL const char *h1_instrument_name(int i) { return i >= 0 && i < NINST ? insts[i]->name : ""; }
SMALL int h1_algorithm(void) { return st.ip[st.inst].algo; }
SMALL int h1_page(void) { return ui_page(); }
SMALL int h1_instrument_volume(int inst) { return inst >= 0 && inst < NINST ? INST_VOL(inst) : 0; }
SMALL void h1_two_cores(int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void)) { eng_two_cores(run, wait); }
SMALL int h1_instrument_count(void) { return NINST; }
SMALL const char *h1_knob_name(int inst, int k) { return inst >= 0 && inst < NINST && k >= 0 && k < 4 ? insts[inst]->knob[k] : ""; }
SMALL const char *h1_algo_name(int inst, int a) { return inst >= 0 && inst < NINST && a >= 0 && a < NALGOS(inst) ? insts[inst]->algo[a] : ""; }
SMALL uint32_t h1_voices_active(void) { return eng_voices(); }
SMALL int h1_silent(void) { return eng_silent(); }
SMALL void h1_load(int pct) { eng_load(pct); }
SMALL int h1_screen(void) { return opt[OPT_SCREEN]; }
SMALL int h1_midi_channel(void) { return opt[OPT_CHAN]; }
SMALL int h1_volume_cap(void) { return 1000 - 100 * opt[OPT_MAXVOL]; }

SMALL void h1_ink(int inst, uint8_t rgb[3])
{
    int i;
    for (i = 0; i < 3; i++)
        rgb[i] = inst >= 0 && inst < NINST ? st.ink[inst][i] : 255;
}

SMALL void h1_set_ink(int inst, uint8_t r, uint8_t g, uint8_t b)
{
    if (inst < 0 || inst >= NINST)
        return;
    st.ink[inst][0] = r;
    st.ink[inst][1] = g;
    st.ink[inst][2] = b;
}

SMALL void h1_midi_out(void (*fn)(uint8_t status, uint8_t d1, uint8_t d2)) { eng_midi_fn = fn; }
