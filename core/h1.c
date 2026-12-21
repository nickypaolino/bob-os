/* h1 - the public calls that are not the UI's or the engine's own: start-up and saved state. */
#include "internal.h"

SMALL void knobs_default(int inst, int algo)
{
    int a, k;
    for (a = 0; a < NALGO; a++)
        if (algo < 0 || a == algo)
            for (k = 0; k < 4; k++)
                KNOBS(inst, a)[k] = insts[inst]->def.knob0[k];
}

SMALL static void inst_default(int i)
{
    st.ip[i] = insts[i]->def;
    knobs_default(i, -1);
    st.ink[i][0] = insts[i]->ink[0];
    st.ink[i][1] = insts[i]->ink[1];
    st.ink[i][2] = insts[i]->ink[2];
}

SMALL static void defaults(void)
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
    st.seq[5] = CLICK_REC;                       /* click */
    st.ninst = NINST;
    for (i = 0; i < NINST; i++)
        inst_default(i);
}

uint8_t opt[NOPT];
static const uint8_t OPT_MAX[NOPT] = {16, 2, 1, 1, 1, 1, 2, 6, 1, 10, 7, 24, 3, 1};
const uint8_t KEYVEL[8] = {127, 112, 96, 80, 64, 48, 32, 16};

/* rsv[0]: the channel (0 all, 1..16), PEDAL << 5, WHEEL << 6, LEDS << 7. rsv[1]: BEND, ANIM << 2, EGGS << 3,
 * SCREEN << 4, FX << 6, LEDS' SCALE << 7 (0.4.0). rsv[2]: MAXVOL, KEYVEL << 4, RECSTART << 7. rsv[3]: TRANS + 4
 * (bits 0..4) | VOICE << 5 | LEDS bit 2 << 7. */

SMALL void opt_unpack(void)
{
    int i;
    opt[OPT_CHAN] = st.rsv[0] & 31u;
    opt[OPT_PEDAL] = st.rsv[0] >> 5 & 1u;
    opt[OPT_WHEEL] = st.rsv[0] >> 6 & 1u;
    opt[OPT_LEDS] = (uint8_t)((st.rsv[0] >> 7 & 1u) | ((st.rsv[1] >> 7 & 1u) << 1) | ((st.rsv[3] >> 7 & 1u) << 2));
    opt[OPT_BEND] = st.rsv[1] & 3u;
    opt[OPT_ANIM] = st.rsv[1] >> 2 & 1u;
    opt[OPT_EGGS] = 0;                           /* Easter eggs permanently compiled out (EGGS_ON = 0) */
    opt[OPT_RECSTART] = st.rsv[2] >> 7 & 1u;     /* V07: rsv[2] bit 7 (unused above KEYVEL 0..7; guaranteed 0 on old flash) */
    opt[OPT_SCREEN] = st.rsv[1] >> 4 & 3u;
    opt[OPT_FX] = st.rsv[1] >> 6 & 1u;
    opt[OPT_MAXVOL] = st.rsv[2] & 15u;
    opt[OPT_KEYVEL] = st.rsv[2] >> 4 & 7u;
    opt[OPT_TRANS] = (st.rsv[3] & 31u) ? (uint8_t)((st.rsv[3] & 31u) - 4u) : TRANS_MID;
    opt[OPT_VOICE] = st.rsv[3] >> 5 & 3u;
    for (i = 0; i < NOPT; i++)
        if (opt[i] > OPT_MAX[i])
            opt[i] = i == OPT_TRANS ? TRANS_MID : 0;
    opt_pack();
}

SMALL void opt_pack(void)
{
    st.rsv[0] = (uint8_t)(opt[OPT_CHAN] | opt[OPT_PEDAL] << 5 | opt[OPT_WHEEL] << 6 | ((opt[OPT_LEDS] & 1u) << 7));
    st.rsv[1] = (uint8_t)(opt[OPT_BEND] | opt[OPT_ANIM] << 2 | opt[OPT_SCREEN] << 4
                          | opt[OPT_FX] << 6 | (((opt[OPT_LEDS] >> 1) & 1u) << 7));
    st.rsv[2] = (uint8_t)(opt[OPT_MAXVOL] | ((opt[OPT_KEYVEL] & 7u) << 4) | ((opt[OPT_RECSTART] & 1u) << 7));
    st.rsv[3] = (uint8_t)((opt[OPT_TRANS] + 4u) | ((opt[OPT_VOICE] & 3u) << 5) | (((opt[OPT_LEDS] >> 2) & 1u) << 7));
}

SMALL void h1_init(uint32_t sample_rate)
{
    defaults();
    opt_unpack();
    eng_init(sample_rate);
    ui_init();
}

void h1_frame(uint32_t now_ms) { ui_frame(now_ms); }
void h1_render(int32_t *lr, uint32_t n) { eng_render(lr, n); }
void h1_stems(int16_t *(*get)(uint32_t off, uint32_t *run), uint32_t stride) { eng_stems(get, stride); }

SMALL const void *h1_state(uint32_t *size)
{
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
typedef char v10_is_3344_bytes[H1_VERSION_10_SIZE == 3344u ? 1 : -1];
typedef char old_head_is_the_same[offsetof(H1Old, ip) == offsetof(H1State, ip) ? 1 : -1];
typedef char v10_head_is_the_same[offsetof(H1V10, steps) == offsetof(H1State, knob) ? 1 : -1];
typedef char the_slots_hold_the_instruments[NINST <= NSLOT && NSLOT * NALGO < 255 ? 1 : -1];
typedef char v11_fits_a_store_object[sizeof(H1State) <= 3840u ? 1 : -1];
SMALL static void bytes(void *to, const uint8_t *from, uint32_t n)
{
    uint8_t *d = (uint8_t *)to;
    while (n--)
        *d++ = *from++;
}

SMALL int h1_state_load(const void *blob, uint32_t size)
{
    const uint8_t *b = (const uint8_t *)blob;
    uint8_t *d = (uint8_t *)&st;
    uint32_t magic = 0, was, n;
    int i, j, pg, a, had;
    if (!blob)
        return -1;
    if (size == sizeof st) {
        uint8_t bv = b[offsetof(H1State, version)];
        was = bv == H1_VERSION ? bv : 0u;
    } else if (size == H1_VERSION_10_SIZE) {
        uint8_t bv = b[offsetof(H1V10, version)];
        was = (bv == 10u || bv == 9u) ? bv : 0u;
    } else {
        was = size == H1_VERSION_8_SIZE ? 8u : size == H1_VERSION_6_SIZE ? 6u
            : size == H1_VERSION_5_SIZE ? 5u : size == H1_VERSION_4_SIZE ? 4u : 0u;
    }
    if (!was)
        return -1;
    for (n = 0; n < 4u; n++)
        ((uint8_t *)&magic)[n] = b[n];
    if (magic != H1_MAGIC || b[offsetof(H1State, version)] != was)
        return -1;                               /* (refused: nothing has been touched) */
    if (was >= 11u) {
        bytes(d, b, (uint32_t)sizeof st);
        had = st.ninst <= NSLOT ? st.ninst : NSLOT;
    } else if (was >= 9u) {
        /* v9 / v10 (3344 B): copy head (magic..rsv) and knob table, skipping dropped legacy step/layer arrays */
        for (n = 0; n < sizeof st; n++)
            d[n] = 0;
        bytes(d, b, (uint32_t)offsetof(H1V10, steps));
        bytes(st.knob, b + offsetof(H1V10, knob), (uint32_t)sizeof st.knob);
        had = st.ninst <= NSLOT ? st.ninst : NSLOT;
    } else {
        /* v4..v8 (H1Old): copy head, 14 instruments, inks, and knobs (ignoring retired steps/layers) */
        for (n = 0; n < sizeof st; n++)
            d[n] = 0;
        bytes(d, b, (uint32_t)offsetof(H1Old, ip));
        bytes(st.ip, b + offsetof(H1Old, ip), H1_OLD_NINST * (uint32_t)sizeof(InstParams));
        bytes(st.ink, b + offsetof(H1Old, ink), H1_OLD_NINST * 3u);
        if (was >= 6u) {
            for (i = 0; i < (int)H1_OLD_NINST; i++)
                for (a = 0; a < (int)H1_OLD_NALGO; a++)
                    bytes(st.knob[i][a], b + offsetof(H1Old, knob) + ((uint32_t)i * H1_OLD_NALGO + (uint32_t)a) * 4u, 4u);
        } else {
            for (i = 0; i < (int)H1_OLD_NINST; i++)
                for (a = 0; a < (int)H1_OLD_NALGO; a++)
                    for (j = 0; j < 4; j++)
                        st.knob[i][a][j] = st.ip[i].knob0[j];
        }
        had = (int)H1_OLD_NINST;
    }
    if (was < 10u) {
        /* Pre-v10 states had BARD at slot 12 (TURBO=13, TILT=14): drop slot 12 and shift 13.. down */
        if (had > 12) {
            for (i = 12; i + 1 < had && i < NINST; i++) {
                st.ip[i] = st.ip[i + 1];
                for (j = 0; j < 3; j++)
                    st.ink[i][j] = st.ink[i + 1][j];
                for (a = 0; a < NALGO; a++)
                    for (j = 0; j < 4; j++)
                        st.knob[i][a][j] = st.knob[i + 1][a][j];
            }
            had = had - 1;
        }
        if (st.inst == 12u)
            st.inst = 8u;                        /* BARD -> TWANG */
        else if (st.inst > 12u)
            st.inst--;
        if (was < 9u) {
            for (i = 0; i < had && i < NINST; i++)
                for (a = (int)H1_OLD_NALGO; a < NALGO; a++)
                    knobs_default(i, a);
        }
    }
    if (had > NINST)
        had = NINST;
    for (i = had; i < NSLOT; i++) {              /* instruments that came after the state was saved: as new */
        uint8_t *p = (uint8_t *)&st.ip[i];
        for (n = 0; n < sizeof st.ip[i]; n++)
            p[n] = 0;
        for (n = 0; n < 3u; n++)
            st.ink[i][n] = 0;
        for (a = 0; a < NALGO; a++)
            for (j = 0; j < 4; j++)
                st.knob[i][a][j] = 0;
        if (i < NINST)
            inst_default(i);
    }
    opt_unpack();                                /* (0.3.0 and before kept zeros there: every setting as it was) */
    if (opt[OPT_MAXVOL] >= 10u) {
        opt[OPT_MAXVOL] = 9u;                    /* D9/P2-12: cold boot never starts silently at MAX VOL = OFF */
        opt_pack();
    }
    st.ninst = NINST;
    st.version = H1_VERSION;
    if (st.inst >= NINST) st.inst = 0;
    st.octave = (int8_t)iclamp(st.octave, -2, 2);
    st.hud = 0;                                  /* default clean HOME art (EDIT tap still toggles st.hud) */
    if (st.seq[5] > 2) st.seq[5] = CLICK_REC;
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
        st.inst = keep;
    }
    eng_init(0);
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
