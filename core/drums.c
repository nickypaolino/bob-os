/* BOB-OS V08 drums: the seven banks, and what they share: the hit, the drive stage, the level. drums.h says how it fits
 * together; the sounds are the dr_*.c adapters' (other people's published DSP, third_party/). */
#include "drums.h"

/* a knob: its range in the source's units, and the source's own value, which is where the panel starts */
#define K(nm, id, lo, mid, hi) {nm, id, lo, mid, hi, (uint8_t)((((mid) - (lo)) * 200 + ((hi) - (lo))) / (2 * ((hi) - (lo))))}
/* the same with a narrower travel, without the ends that change nothing (measured); the default stays where P7 puts it */
#define PT(nm, id, lo, mid, hi) {nm, id, lo, mid, hi, (uint8_t)(((mid) * 200 + 127) / 254)}
#define PMT(nm, id, lo, mid, hi) {nm, id, lo, mid, hi, (uint8_t)((mid) / 10)}
#define DRV {"DRIVE", DR_ID_DRIVE, 0, 0, 1, 0}    /* (h1_src_at: the AMP page's) */
#define TYP {"TYPE", DR_ID_TYPE, 0, 0, 1, 0}
#define CUT {"CUTOFF", DR_ID_CUT, 0, 0, 1, 100}   /* (the FLTR page's; the track has its own LEVEL: no drum shows one) */
#define DEC {"DECAY", DR_ID_DEC, 0, 0, 1, 96}
#define SEMI K("TUNE", DR_ID_SEMI, -24, 0, 24)
#define HTUNE(mid) K("TUNE", 0, -24, mid, 24)
#define P7(nm, id, mid) K(nm, id, 0, mid, 127)
#define PM(nm, id, mid) K(nm, id, 0, mid, 1000)
#define PC(nm, id, mid) K(nm, id, 0, mid, 100)
#define SIZE(id) K("SIZE", id, 0, 0, 2)
#define OWN DRF_OWNDRV

/* {name, source, its number, cost, flags, DRIVE, TYPE, picture, gain, {knobs}} */
static const DrumAlgo KICK[] = {
    {"909", DRS_X909, 0, 4, OWN | DRF_VOICED, 0, 0, 0, 0.70f, {P7("TUNE", 0, 20), P7("DECAY", 2, 68), P7("ATTACK", 1, 8), P7("SWEEP", 4, 28)}},
    {"808", DRS_X808, 0, 5, OWN, 0, 0, 1, 7.32f, {P7("TUNE", 1, 32), P7("DECAY", 2, 108), P7("TONE", 7, 24), P7("ATTACK", 8, 10)}},
    {"ANALOG", DRS_MUT, 0, 8, 0, 0, 0, 5, 2.35f, {K("TUNE", DR_ID_SEMI, -24, -2, 24), PM("DECAY", 3, 640), PM("TONE", 2, 280), PM("PUNCH", 1, 400)}},
    {"SYNTHETIC", DRS_MUT, 1, 8, 0, 0, 0, 4, 2.55f, {K("TUNE", DR_ID_SEMI, -24, -2, 24), PMT("DECAY", 3, 100, 620, 1000), PMT("TONE", 2, 0, 300, 840), PM("DIRT", 1, 160)}},
    {"FM", DRS_HORT, 0, 5, DRF_CONT, 0, 0, 6, 2.44f, {HTUNE(-14), PT("DECAY", 1, 0, 82, 109), P7("RAMP", 2, 22), P7("MOD", 4, 20)}},
    {"PUNCH", DRS_HORT, 1, 8, DRF_CONT, 22, 2, 0, 3.24f, {HTUNE(-6), PT("DECAY", 1, 25, 86, 112), PT("SWEEP", 2, 12, 44, 127), P7("PUNCH", 4, 24)}},
    {"BOOM", DRS_HORT, 2, 5, DRF_CONT, 0, 0, 1, 1.70f, {HTUNE(-7), PT("DECAY", 1, 15, 90, 97), P7("RAMP", 2, 20), PT("DIRT", 6, 0, 14, 102)}},
    {"606", DRS_SLP, 0, 5, 0, 16, 2, 4, 0.86f, {K("TUNE", 1, -12, -3, 12), K("DECAY", 2, -4, 2, 3), P7("DIRT", 3, 10), DRV}},
};
static const DrumAlgo SNARE[] = {
    {"909", DRS_X909, 1, 6, OWN, 28, 0, 0, 0.70f, {P7("TUNE", 0, 64), PT("DECAY", 2, 0, 41, 110), P7("SNAPPY", 11, 64), P7("TONE", 10, 68)}},
    {"808", DRS_X808, 1, 6, OWN, 0, 0, 1, 2.70f, {P7("TUNE", 1, 64), P7("DECAY", 2, 108), P7("SNAPPY", 7, 89), P7("TONE", 8, 64)}},
    {"606", DRS_SLP, 2, 6, 0, 0, 0, 5, 0.67f, {K("TUNE", 1, -12, 0, 12), K("DECAY", 2, -4, 0, 3), P7("DIRT", 3, 0), DRV}},
    {"ANALOG", DRS_MUT, 2, 8, 0, 0, 0, 1, 1.27f, {SEMI, PM("DECAY", 3, 500), PM("SNAPPY", 1, 600), PM("TONE", 2, 500)}},
    {"SYNTHETIC", DRS_MUT, 3, 7, 0, 0, 0, 0, 1.26f, {SEMI, PM("DECAY", 3, 500), PM("SNAPPY", 1, 600), PM("FM", 2, 400)}},
    {"DIGITAL", DRS_HORT, 3, 8, DRF_CONT, 0, 0, 5, 4.92f, {HTUNE(0), P7("DECAY", 1, 7), P7("SNAP", 2, 127), P7("CLIP", 6, 92)}},
    {"FM NOISE", DRS_HORT, 4, 5, DRF_CONT, 0, 0, 6, 34.03f, {HTUNE(-9), P7("DECAY", 1, 60), P7("NOISE", 2, 14), PT("N DEC", 3, 17, 79, 127)}},
    {"SHELL", DRS_RAV, 0, 10, 0, 0, 0, 1, 1.08f, {P7("TUNE", 0, 60), P7("DECAY", 1, 50), P7("HARD", 2, 64), PT("WIRES", 5, 58, 80, 127)}},
    {"SIMMONS", DRS_FOMA, 0, 7, DRF_CORE0, 0, 0, 5, 1.78f, {P7("TUNE", 0, 64), P7("DECAY", 1, 64), PT("TONE", 2, 12, 64, 95), P7("SNAPPY", 3, 64)}},
};
static const DrumAlgo CLAP[] = {
    {"909", DRS_X909, 2, 4, OWN, 24, 0, 2, 1.11f, {P7("TUNE", 0, 63), P7("TAIL", 12, 63), CUT, DRV}},
    {"808", DRS_X808, 2, 5, OWN, 0, 0, 3, 1.81f, {P7("TUNE", 1, 64), P7("DECAY", 2, 64), CUT, DRV}},
    {"DIGITAL", DRS_HORT, 5, 5, DRF_CONT, 0, 0, 2, 2.41f, {HTUNE(10), P7("DECAY", 1, 127), PT("CLAPS", 2, 15, 56, 102), PT("ROOM", 5, 0, 56, 78)}},
    {"FM", DRS_HORT, 6, 5, DRF_CONT, 0, 0, 3, 8.28f, {HTUNE(24), P7("DECAY", 1, 45), P7("CLAPS", 2, 91), P7("C DEC", 3, 30)}},
    {"909 RIM", DRS_X909, 3, 4, OWN, 19, 0, 4, 0.66f, {P7("TUNE", 0, 62), DEC, TYP, DRV}},
    {"808 RIM", DRS_X808, 3, 5, OWN, 0, 0, 4, 1.51f, {P7("TUNE", 1, 64), P7("DECAY", 2, 40), CUT, DRV}},
    {"DIGI RIM", DRS_HORT, 7, 3, DRF_CONT, 0, 0, 4, 3.62f, {HTUNE(-4), P7("DECAY", 1, 0), P7("DIST", 2, 0), DRV}},
};
static const DrumAlgo HATS[] = {
    {"909 CLOSED", DRS_X909, 4, 2, OWN, 0, 0, 0, 1.79f, {P7("TUNE", 0, 64), P7("DECAY", 2, 84), CUT, DRV}},
    {"909 OPEN", DRS_X909, 5, 2, OWN, 0, 0, 1, 1.15f, {P7("TUNE", 0, 64), P7("DECAY", 2, 97), CUT, DRV}},
    {"808 CLOSED", DRS_X808, 4, 8, DRF_CONT, 0, 0, 0, 2.29f, {P7("TUNE", 1, 64), P7("DECAY", 2, 47), CUT, DRV}},
    {"808 OPEN", DRS_X808, 5, 9, DRF_CONT, 0, 0, 1, 1.30f, {P7("TUNE", 1, 64), P7("DECAY", 2, 74), CUT, DRV}},
    {"606 CLOSED", DRS_SLP, 4, 6, DRF_CONT, 0, 0, 0, 0.85f, {K("TUNE", 1, -12, 0, 12), K("DECAY", 2, -4, 0, 3), P7("DIRT", 3, 0), DRV}},
    {"606 OPEN", DRS_SLP, 5, 5, DRF_CONT, 2, 2, 1, 0.90f, {K("TUNE", 1, -12, 0, 12), {"DECAY", 2, -4, 1, 3, 68}, {"DIRT", 3, 0, 57, 112, 51}, DRV}},
    {"SQUARE", DRS_MUT, 4, 7, DRF_CONT, 0, 0, 0, 0.63f, {SEMI, PM("DECAY", 3, 500), PM("TONE", 2, 600), PM("NOISE", 1, 300)}},
    {"RING MOD", DRS_MUT, 5, 10, DRF_CONT, 0, 0, 2, 0.47f, {SEMI, PM("DECAY", 3, 500), PM("TONE", 2, 600), PM("NOISE", 1, 300)}},
    {"DIGI CLOSED", DRS_HORT, 8, 4, DRF_CONT, 0, 0, 0, 13.15f, {HTUNE(0), P7("DECAY", 1, 8), PT("HPF", 3, 0, 0, 115), PT("METAL", 5, 0, 0, 115)}},
    {"DIGI OPEN", DRS_HORT, 9, 4, DRF_CONT, 0, 0, 1, 6.80f, {HTUNE(0), {"DECAY", 1, 0, 86, 127, 68}, {"GAP", 2, 0, 76, 127, 60}, {"METAL", 5, 0, 35, 115, 30}}},
    {"FM", DRS_HORT, 10, 4, DRF_CONT, 0, 0, 2, 21.92f, {HTUNE(-2), P7("DECAY", 1, 52), P7("MOD", 4, 3), P7("M FREQ", 5, 12)}},
    {"MODELLED", DRS_RAV, 1, 10, 0, 0, 0, 0, 0.43f, {P7("TUNE", 0, 64), P7("DECAY", 1, 40), P7("RING", 3, 64), P7("CLOSE", 7, 20)}},
};
static const DrumAlgo CYMBAL[] = {
    {"909 RIDE", DRS_X909, 6, 2, OWN, 0, 0, 4, 0.98f, {P7("TUNE", 0, 64), P7("DECAY", 2, 108), CUT, DRV}},
    {"808", DRS_X808, 6, 18, OWN, 0, 0, 4, 1.74f, {P7("TUNE", 1, 64), P7("DECAY", 2, 70), CUT, DRV}},
    {"606", DRS_SLP, 11, 6, 0, 0, 0, 4, 0.97f, {K("TUNE", 1, -12, 0, 12), K("DECAY", 2, -4, 0, 3), P7("DIRT", 3, 0), DRV}},
    {"DIGITAL", DRS_HORT, 11, 10, DRF_CONT, 0, 0, 4, 5.69f, {HTUNE(0), P7("DECAY", 1, 35), P7("RICH", 2, 127), P7("TOP", 3, 93)}},
    {"FM", DRS_HORT, 12, 12, DRF_CONT, 0, 0, 3, 4.66f, {HTUNE(-2), P7("DECAY", 1, 93), PT("HPF", 3, 10, 107, 113), P7("MOD", 4, 76)}},
    {"RIDE MODEL", DRS_RAV, 2, 9, 0, 0, 0, 7, 0.42f, {P7("TUNE", 0, 64), P7("DECAY", 1, 100), P7("HARD", 2, 40), P7("RING", 3, 80)}},
    {"CRASH MODEL", DRS_RAV, 3, 9, 0, 0, 0, 4, 0.48f, {P7("TUNE", 0, 64), P7("DECAY", 1, 100), P7("HARD", 2, 80), P7("RING", 3, 60)}},
    {"BRAIDS", DRS_MUT, 8, 14, 0, 0, 0, 7, 1.21f, {SEMI, P7("DECAY", 3, 100), {"TONE", 1, 5900, 16384, 32767, 50}, K("NOISE", 2, 0, 16384, 32767)}},
    /* stand-ins until Nick picks the final ones */
    {"DIGI CRASH", DRS_HORT, 19, 11, DRF_CONT, 0, 0, 4, 9.65f, {HTUNE(0), P7("DECAY", 1, 0), PT("RICH", 2, 0, 0, 107), P7("TOP", 3, 100)}},
    {"SIZZLE", DRS_HORT, 20, 11, DRF_CONT, 0, 0, 4, 5.83f, {HTUNE(5), P7("DECAY", 1, 81), P7("HPF", 3, 119), P7("M FREQ", 5, 40)}},
};
static const DrumAlgo TOM[] = {
    {"909", DRS_X909, 8, 5, 0, 32, 0, 0, 0.89f, {P7("TUNE", 0, 66), {"DECAY", 2, 0, 102, 127, 80}, {"SIZE", 200, 0, 0, 2, 25}, P7("ATTACK", 1, 64)}},
    {"808", DRS_X808, 7, 6, 0, 55, 0, 0, 3.39f, {P7("TUNE", 1, 64), {"DECAY", 2, 37, 82, 127, 50}, {"SIZE", 200, 0, 0, 2, 25}, DRV}},
    {"606", DRS_SLP, 9, 5, 0, 0, 0, 0, 0.76f, {K("TUNE", 1, -12, 0, 12), K("DECAY", 2, -4, 0, 3), K("SIZE", 4, 0, 0, 1), P7("DIRT", 3, 0)}},
    {"DIGITAL", DRS_HORT, 13, 4, DRF_CONT, 0, 0, 7, 4.24f, {HTUNE(0), PT("DECAY", 1, 0, 48, 117), P7("RAMP", 2, 48), P7("R DEC", 3, 102)}},
    {"FM", DRS_HORT, 14, 5, DRF_CONT, 0, 0, 7, 0.52f, {HTUNE(12), PT("DECAY", 1, 0, 85, 110), P7("RAMP", 2, 62), P7("MOD", 4, 64)}},
    {"DRUM HEAD", DRS_HORT, 15, 13, DRF_CONT, 0, 0, 1, 1.90f, {HTUNE(0), P7("DECAY", 1, 60), PT("TONE", 2, 0, 64, 107), P7("BEND", 5, 30)}},
    {"SHELL", DRS_RAV, 4, 7, 0, 0, 0, 1, 1.15f, {{"TUNE", 0, 0, 51, 127, 40}, {"DECAY", 1, 0, 0, 127, 0}, {"HARD", 2, 10, 46, 82, 50}, {"SIZE", 6, 0, 76, 127, 60}}},
    {"SIMMONS", DRS_FOMA, 1, 5, DRF_CORE0, 0, 0, 6, 0.85f, {P7("TUNE", 0, 64), P7("DECAY", 1, 64), P7("TONE", 2, 64), SIZE(4)}},
};
static const DrumAlgo PERC[] = {
    {"808 CONGA", DRS_X808, 8, 7, 0, 0, 0, 1, 4.79f, {P7("TUNE", 1, 64), P7("DECAY", 2, 58), SIZE(200), DRV}},
    {"DIGI CONGA", DRS_HORT, 16, 4, DRF_CONT, 0, 0, 1, 6.20f, {HTUNE(11), P7("DECAY", 1, 15), P7("RAMP", 2, 30), PT("R DEC", 3, 0, 29, 110)}},
    {"HAND DRUM", DRS_HORT, 15, 12, DRF_CONT, 0, 0, 5, 2.38f, {HTUNE(0), P7("DECAY", 1, 60), PT("POS", 4, 0, 40, 115), P7("STICK", 6, 24)}},
    {"BONGOS", DRS_FOMA, 2, 5, DRF_CORE0, 0, 0, 2, 1.42f, {P7("TUNE", 0, 64), P7("DECAY", 1, 64), P7("TONE", 2, 64), K("SIZE", 4, 0, 0, 1)}},
    {"808 COWBELL", DRS_X808, 9, 7, 0, 0, 0, 13, 2.23f, {P7("TUNE", 1, 64), P7("DECAY", 2, 62), CUT, DRV}},
    {"FM COWBELL", DRS_HORT, 17, 5, DRF_CONT, 0, 0, 13, 4.78f, {HTUNE(-2), P7("DECAY", 1, 61), P7("SNAP", 2, 92), P7("FB", 3, 56)}},
    {"CLAVES", DRS_X808, 10, 6, 0, 0, 0, 3, 3.64f, {P7("TUNE", 1, 64), P7("DECAY", 2, 64), CUT, DRV}},
    {"WOOD+BELLS", DRS_MUT, 6, 15, 0, 0, 0, 4, 1.06f, {SEMI, PM("DECAY", 3, 600), PM("BRIGHT", 2, 500), PM("SHAPE", 1, 400)}},
    {"CLANG", DRS_LOOM, 1, 4, 0, 0, 0, 11, 2.07f, {P7("TUNE", 0, 45), P7("DECAY", 1, 60), P7("COLOR", 2, 64), P7("METAL", 3, 90)}},
    {"FM DRUM", DRS_MUT, 7, 7, 0, 0, 0, 7, 0.68f, {K("TUNE", 1, 0, 5200, 32767), K("DECAY", 3, 0, 21000, 32767), K("FM", 2, 0, 23500, 32767), K("NOISE", 4, 0, 800, 32767)}},
    {"FM PERC", DRS_HORT, 18, 3, DRF_CONT, 0, 0, 7, 2.34f, {HTUNE(9), P7("DECAY", 1, 26), PT("INDEX", 2, 0, 84, 110), K("RATIO", 3, 0, 7, 15)}},
    /* stand-ins until Nick picks the final ones */
    {"GONG", DRS_HORT, 21, 5, DRF_CONT, 0, 0, 11, 2.43f, {HTUNE(-11), P7("DECAY", 1, 92), P7("MOD", 4, 126), P7("M FREQ", 5, 24)}},
    {"NOISE ZAP", DRS_HORT, 22, 4, DRF_CONT, 0, 0, 6, 2.09f, {HTUNE(24), PT("DECAY", 1, 0, 49, 110), P7("RAMP", 2, 35), PT("R DEC", 3, 0, 44, 107)}},
};
#define N(a) (uint8_t)(sizeof(a) / sizeof(a[0]))
const DrumAlgo *const dr_bank[DR_NENG] = {KICK, SNARE, CLAP, HATS, CYMBAL, TOM, PERC};
#include "cal.h"
_Static_assert(N(KICK) == CAL_NR_KICK && N(SNARE) == CAL_NR_SNARE && N(CLAP) == CAL_NR_CLAP && N(HATS) == CAL_NR_HATS && N(CYMBAL) == CAL_NR_CYMBAL && N(TOM) == CAL_NR_TOM && N(PERC) == CAL_NR_PERC, "a new drum: run tools/loud gen");
const uint8_t dr_count[DR_NENG] = {N(KICK), N(SNARE), N(CLAP), N(HATS), N(CYMBAL), N(TOM), N(PERC)};
_Static_assert(N(PERC) <= NALGO, "a bank is NALGO at most");

static const DrumSrc *const SRC[DRS_N] = {&dr_x808, &dr_x909, &dr_mut, &dr_hort, &dr_rav,
                                          &dr_loom, &dr_slp, &dr_foma};
static DrumTrk dtrk[NTRK + 1] H1_POOL;           /* the tracks', and the hand's (DR_HAND) */

SMALL const DrumAlgo *dr_algo(int inst, int algo)
{
    int e = inst - MACH_KICK;
    if (e < 0 || e >= DR_NENG) return 0;
    return &dr_bank[e][algo >= 0 && algo < dr_count[e] ? algo : 0];
}
SMALL const char *dr_knob_name(int inst, int algo, int k)
{
    const char *n = dr_algo(inst, algo)->k[k & 3].nm;
    return n[0] ? n : "-";
}
SMALL int dr_core0(int inst, int algo)
{
    const DrumAlgo *a = dr_algo(inst, algo);
    if (a->flags & DRF_CORE0) return 1;
    if (a->src == DRS_HORT)
        return !(a->sub == 1 || a->sub == 5 || a->sub == 8 || a->sub == 9 || a->sub == 11 || a->sub == 19);
    return a->src != DRS_X909 && a->src != DRS_MUT;
}
SMALL int dr_core0_voice(int t, int inst, int algo)
{
    const DrumTrk *d = &dtrk[(uint32_t)t <= DR_HAND ? (uint32_t)t : 0u];
    uint8_t src, sub, flags;
    if (d->h.a) {
        src = d->h.src; sub = d->h.sub; flags = d->h.flags;
    } else {
        const DrumAlgo *a = dr_algo(inst, algo);
        src = a->src; sub = a->sub; flags = a->flags;
    }
    if (flags & DRF_CORE0) return 1;
    if (src == DRS_HORT) {
        if (!(sub == 1 || sub == 5 || sub == 8 || sub == 9 || sub == 11 || sub == 19)) return 1;
    } else if (src != DRS_X909 && src != DRS_MUT) {
        return 1;
    }
    /* Non-OWNDRV DIODE (type 0) reads Flash x0x_tanh_tab: keep that rare case on Core 0 so Core 2 reads 0 Flash */
    if (!(flags & DRF_OWNDRV) && d->h.drive >= (0.5f / 127.0f) && d->h.type == 0u) return 1;
    return 0;
}
SMALL int dr_cost(int inst, int algo) { return dr_algo(inst, algo)->cost; }

SMALL void dr_strip_default(TrackStrip *ts, int inst, int algo)
{
    const DrumAlgo *a = dr_algo(inst, algo);
    int k;
    for (k = 0; k < 4; k++) ts->src[k] = a->k[k].def;
    ts->amp[DR_AMP_TYPE] = a->type;
    ts->amp[3] = a->drv;
}

SMALL void dr_init(void)
{
    uint8_t *p = (uint8_t *)dtrk;
    uint32_t i;
    for (i = 0; i < sizeof dtrk; i++) p[i] = 0;
    dr_x0x_init();
    dr_hort_init();
}
/* after the block's notes, before its voices */
SMALL void dr_block_begin(int n)
{
    int t;
    dr_x_noise(n);
    dr_hort_block();
    for (t = 0; t <= DR_HAND; t++)
        if (dtrk[t].h.a == &b303_mark && !dtrk[t].live) b303_rest(t, n);
}

SMALL int dr_same(int t, int inst, int algo)
{
    const int idx = (uint32_t)t <= DR_HAND ? t : 0;
    if (inst == MACH_BASS) return dtrk[idx].h.a == bass_mark(algo) && bass_same(idx, algo);
    return dtrk[idx].h.a == dr_algo(inst, algo);
}
SMALL int dr_cont(int inst, int algo) { return inst == MACH_BASS || (dr_algo(inst, algo)->flags & DRF_CONT) != 0; }
SMALL void *dr_state(int t) { return &dtrk[(uint32_t)t <= DR_HAND ? (uint32_t)t : 0u].st; }
H1_RAM_DSP void *dr_state_hot(int t) { return &dtrk[(uint32_t)t <= DR_HAND ? (uint32_t)t : 0u].st; }
SMALL void dr_ended(Voice *v)
{
    if (TRK_OWN(PART_INST(v->part)))
        dtrk[DR_PLACE(v)].live = 0;
    v->gate = 0;
    v->stage = 4;
    v->env = 0.0f;
}
H1_RAM_DSP void dr_ended_hot(Voice *v)
{
    dtrk[DR_PLACE(v)].live = 0;
    v->gate = 0;
    v->stage = 4;
    v->env = 0.0f;
}

/* Another sound than the track's last starts from a clean state, and so does one whose voice was cut while it rang;
 * the same one is struck as it is. */
SMALL int dr_take(int t, const DrumAlgo *a, int ringing)
{
    DrumTrk *d = &dtrk[t];
    int fresh = d->h.a != a || (d->live && !ringing);
    uint32_t i;
    if (fresh) {
        for (i = 0; i < DR_STATE_BYTES / 4u; i++) d->st.w[i] = 0u;
        d->shp_t = d->shp_d = 0u;
        for (i = 0; i < 7u; i++) d->shp[i] = 0.0f;
        d->crush[0] = d->crush[1] = 0.0f;
        d->drv_prev = 0.0f;
        d->mk_prev = 1.0f;
    }
    d->h.a = a;
    d->live = 1;
    return fresh;
}

/* A hit, on core 0 */
SMALL void dr_note(Voice *v, const Blk *b)
{
    int t = DR_PLACE(v), k;
    DrumTrk *d = &dtrk[t];
    DrumHit *h = &d->h;
    const int inst = PART_INST(v->part);
    const DrumAlgo *a = dr_algo(inst, v->sample);
    h->fresh = (uint8_t)dr_take(t, a, v->flags2 & 1);
    h->src = a->src;
    h->sub = a->sub;
    h->flags = (uint8_t)(a->flags | ((inst == MACH_TOM || inst == MACH_PERC) ? DRF_SOFTDRV : 0u));
    d->ren = SRC[a->src]->render;
    h->at_def = 0;
    h->semi = clampf((v->pitch - 60.0f) + b->bend, -24.0f, 36.0f);
    for (k = 0; k < 4; k++) {
        const DrumKnob *q = &a->k[k];
        f32 off = b->k[k] * 100.0f - (f32)q->def;
        if (DR_ID_PAGE(q->id)) { h->at_def |= (uint8_t)(1u << k); h->p[k] = 0.0f; continue; }
        if (absf(off) < 0.01f) { if (!(a->flags & DRF_VOICED)) h->at_def |= (uint8_t)(1u << k); h->p[k] = (f32)q->mid; }
        else h->p[k] = dr_kmap(q, b->k[k]);
        if (q->id == DR_ID_SEMI) h->semi += h->p[k];
    }
    h->vel = (f32)v->vel * (1.0f / 127.0f);
    h->seed = eng_rng ^ (v->stamp * 2654435761u);
    if (h->fresh) { h->drive = (f32)a->drv * 0.01f; h->type = a->type; }
    if (!(h->flags & DRF_OWNDRV) && h->drive > 1.0e-5f)
        dr_shape_prep(d, h->type, h->drive);
    if (h->fresh) {
        d->drv_prev = h->drive;
        d->mk_prev = (!(h->flags & DRF_OWNDRV) && h->drive > 1.0e-5f) ? d->shp[2] : 1.0f;
    }
    d->post = SRC[a->src]->hit(&d->st, h) * a->gain;
    v->vamp = 1.0f;                              /* (the velocity is in the drum) */
}

/* DRIVE and TYPE as the panel has them, before every block (core 0) */
SMALL void dr_live(int t, const Blk *b)
{
    DrumTrk *d = &dtrk[t];
    const DrumAlgo *a = d->h.a;
    int k;
    if (!d->live || !a) return;
    if (a->src == DRS_X808 && (a->sub == 4u || a->sub == 5u)) {
        for (k = 0; k < 2; k++) {
            const DrumKnob *q = &a->k[k];
            if (!DR_ID_PAGE(q->id)) d->h.p[k] = dr_kmap(q, b->k[k]);
        }
    } else if (a->src == DRS_SLP && (a->sub == 4u || a->sub == 5u)) {
        const DrumKnob *q = &a->k[2];
        if (!DR_ID_PAGE(q->id)) d->h.p[2] = dr_kmap(q, b->k[2]);
    }
}
SMALL void dr_drive(int t, f32 drive, int type)
{
    DrumTrk *d = &dtrk[t];
    uint8_t nt = (uint8_t)(type >= 0 && type < 7 ? type : 0);
    f32 dr = clampf(drive, 0.0f, 1.0f);
    uint8_t nd = (uint8_t)iclamp((int)(dr * 127.0f + 0.5f), 0, 127);
    d->h.drive = dr;
    if (dr > 1.0e-5f || d->drv_prev <= 1.0e-5f) d->h.type = nt;
    if (!(d->h.flags & DRF_OWNDRV)) {
        if (dr > 1.0e-5f && (d->shp_t != (uint8_t)(nt + 1u) || d->shp_d != nd || absf(dr - d->drv_prev) >= 1.0e-5f))
            dr_shape_prep(d, nt, dr);
        else if (dr <= 1.0e-5f && d->drv_prev <= 1.0e-5f && d->shp_d &&
                 !((d->h.flags & DRF_SOFTDRV) && absf(d->crush[0]) > 1.0e-6f))
            dr_shape_prep(d, nt, 0.0f);
    }
}

__attribute__((noinline)) SMALL H1_RAM_DSP void dr_render(Voice *v, const Blk *b, f32 *out, int n)
{
    DrumTrk *d = &dtrk[DR_PLACE(v)];
    f32 g = d->post;
    int i, on = 0;
    const int do_drv = d->ren && !(d->h.flags & DRF_OWNDRV) &&
                       (d->h.drive > 1.0e-5f || d->drv_prev > 1.0e-5f ||
                        ((d->h.flags & DRF_SOFTDRV) && absf(d->crush[0]) > 1.0e-6f));
    (void)b;
    if (d->ren && d->live) on = d->ren(&d->st, &d->h, out, n);
    else for (i = 0; i < n; i++) out[i] = 0.0f;
    if (do_drv && ((d->h.flags & DRF_SOFTDRV) || (d->h.src == DRS_SLP && (d->h.sub == 4u || d->h.sub == 5u)))) {
        /* TOM/PERC and 606 hats enter DRIVE at calibrated level */
        for (i = 0; i < n; i++) out[i] *= g;
        dr_shape_apply(d, d->h.type, out, n);
    } else {
        if (do_drv) dr_shape_apply(d, d->h.type, out, n);
        for (i = 0; i < n; i++) out[i] *= g;
    }
    if (!on) dr_ended_hot(v);
}
static void dr_block(const Blk *b) { (void)b; }
static void dr_draw(const Vis *vis) { ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic); }

#define MACHINE(id, nm, d0, d1, d2, d3) \
    const InstDef id = {nm, {240, 240, 240}, {"TUNE", "DECAY", "K3", "K4"}, {0}, \
        {{d0, d1, d2, d3}, 0, {0, 96, 0, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}}, \
        0.27f, dr_block, dr_note, dr_render, 0, dr_draw, 0}
MACHINE(mach_kick, "KICK", 16, 54, 6, 22);
MACHINE(mach_snare, "SNARE", 50, 32, 50, 54);
MACHINE(mach_clap, "CLAP", 50, 50, 96, 0);
MACHINE(mach_hats, "HATS", 50, 66, 70, 0);
MACHINE(mach_cymbal, "CYMBAL", 50, 85, 37, 0);
MACHINE(mach_tom, "TOM", 52, 87, 0, 41);
MACHINE(mach_perc, "PERC", 50, 46, 0, 50);
