/* BOB-OS V08 drums: the seven banks, and what they share: the hit, the drive stage, the level. drums.h says how it fits
 * together; the sounds are the dr_*.c adapters' (other people's published DSP, third_party/). */
#include "drums.h"

/* a knob: its range in the source's units, and the source's own value, which is where the panel starts */
#define K(nm, id, lo, mid, hi) {nm, id, lo, mid, hi, (uint8_t)((((mid) - (lo)) * 200 + ((hi) - (lo))) / (2 * ((hi) - (lo))))}
#define DRV {"DRIVE", DR_ID_DRIVE, 0, 0, 1, 0}    /* (h1_src_at: the AMP page's) */
#define TYP {"TYPE", DR_ID_TYPE, 0, 0, 1, 0}
#define SEMI K("TUNE", DR_ID_SEMI, -24, 0, 24)
#define HTUNE(mid) K("TUNE", 0, -24, mid, 24)
#define P7(nm, id, mid) K(nm, id, 0, mid, 127)
#define PM(nm, id, mid) K(nm, id, 0, mid, 1000)
#define PC(nm, id, mid) K(nm, id, 0, mid, 100)
#define LTUNE K("TUNE", 27, -50, 0, 50)          /* LOAF's kick TUNE */
#define SIZE(id) K("SIZE", id, 0, 0, 2)
#define OWN DRF_OWNDRV

/* {name, source, its number, cost, flags, DRIVE, TYPE, picture, gain, {knobs}} */
static const DrumAlgo KICK[] = {
    {"909", DRS_X909, 0, 8, OWN, 0, 0, 0, 0.47f, {P7("TUNE", 0, 34), P7("DECAY", 2, 90), P7("ATTACK", 1, 13), P7("SWEEP", 4, 0)}},
    {"808", DRS_X808, 0, 15, OWN, 0, 0, 1, 2.65f, {P7("TUNE", 1, 64), P7("DECAY", 2, 87), P7("TONE", 7, 42), P7("ATTACK", 8, 24)}},
    {"RUMBLE", DRS_LOAFK, 4, 21, DRF_CONT, 0, 0, 2, 0.86f, {LTUNE, PM("DECAY", 2, 580), K("RUMBLE", 24, 0, 35, 50), K("LENGTH", 25, -50, 20, 50)}},
    {"TECHNO", DRS_LOAFK, 1, 18, DRF_CONT, 0, 0, 3, 0.99f, {LTUNE, PM("DECAY", 2, 580), PM("PUNCH", 4, 600), PM("DRIVE", 16, 350)}},
    {"ROTTERDAM", DRS_LOAFK, 2, 18, DRF_CONT, 0, 0, 7, 0.76f, {LTUNE, PM("DECAY", 2, 600), PM("GRIT", 8, 550), PM("DRIVE", 16, 850)}},
    {"TERROR", DRS_LOAFK, 3, 20, DRF_CONT, 0, 0, 7, 0.84f, {LTUNE, PM("DECAY", 2, 920), K("DROP", 20, -50, 20, 50), PC("TERROR", 17, 30)}},
    {"SLIDE", DRS_LOAFK, 5, 23, DRF_CONT, 0, 0, 5, 0.99f, {LTUNE, PM("DECAY", 2, 580), K("GLIDE", 30, 0, 120, 500), PM("DRIVE", 16, 350)}},
    {"ANALOG", DRS_MUT, 0, 8, 0, 0, 0, 5, 1.60f, {SEMI, PM("DECAY", 3, 500), PM("TONE", 2, 500), PM("PUNCH", 1, 250)}},
    {"SYNTHETIC", DRS_MUT, 1, 8, 0, 0, 0, 4, 1.26f, {SEMI, PM("DECAY", 3, 500), PM("TONE", 2, 500), PM("DIRT", 1, 250)}},
    {"FM", DRS_HORT, 0, 4, DRF_CONT, 0, 0, 6, 1.84f, {HTUNE(-13), P7("DECAY", 1, 68), P7("RAMP", 2, 10), P7("MOD", 4, 29)}},
    {"PUNCH", DRS_HORT, 1, 4, DRF_CONT, 0, 0, 0, 1.17f, {HTUNE(-4), P7("DECAY", 1, 68), P7("SWEEP", 2, 35), P7("PUNCH", 4, 14)}},
    {"BOOM", DRS_HORT, 2, 4, DRF_CONT, 0, 0, 1, 1.15f, {HTUNE(-1), P7("DECAY", 1, 74), P7("RAMP", 2, 33), P7("DIRT", 6, 31)}},
    {"606", DRS_SLP, 0, 5, 0, 0, 0, 4, 0.29f, {K("TUNE", 1, -12, 0, 12), K("DECAY", 2, -4, 0, 3), P7("DIRT", 3, 0), DRV}},
};
static const DrumAlgo SNARE[] = {
    {"909", DRS_X909, 1, 8, OWN, 28, 0, 0, 0.49f, {P7("TUNE", 0, 64), P7("DECAY", 2, 41), P7("SNAPPY", 11, 64), P7("TONE", 10, 68)}},
    {"808", DRS_X808, 1, 8, OWN, 0, 0, 1, 1.91f, {P7("TUNE", 1, 64), P7("DECAY", 2, 108), P7("SNAPPY", 7, 89), P7("TONE", 8, 64)}},
    {"606", DRS_SLP, 2, 4, 0, 0, 0, 5, 0.33f, {K("TUNE", 1, -12, 0, 12), K("DECAY", 2, -4, 0, 3), P7("DIRT", 3, 0), DRV}},
    {"ANALOG", DRS_MUT, 2, 9, 0, 0, 0, 1, 0.91f, {SEMI, PM("DECAY", 3, 500), PM("SNAPPY", 1, 600), PM("TONE", 2, 500)}},
    {"SYNTHETIC", DRS_MUT, 3, 9, 0, 0, 0, 0, 0.93f, {SEMI, PM("DECAY", 3, 500), PM("SNAPPY", 1, 600), PM("FM", 2, 400)}},
    {"DIGITAL", DRS_HORT, 3, 6, DRF_CONT, 0, 0, 5, 2.98f, {HTUNE(0), P7("DECAY", 1, 7), P7("SNAP", 2, 127), P7("CLIP", 6, 92)}},
    {"FM NOISE", DRS_HORT, 4, 6, DRF_CONT, 0, 0, 6, 8.00f, {HTUNE(-9), P7("DECAY", 1, 60), P7("NOISE", 2, 14), P7("N DEC", 3, 79)}},
    {"GABBER", DRS_LOAFP, 0, 13, DRF_CORE0, 0, 0, 7, 0.46f, {PM("TUNE", 1, 550), PM("DECAY", 2, 450), PM("SNAP", 4, 750), PM("DRIVE", 5, 850)}},
    {"SNR+CLAP", DRS_LOAFP, 1, 14, DRF_CORE0, 0, 0, 7, 0.94f, {PM("TUNE", 1, 360), PM("DECAY", 2, 500), PM("SNAP", 4, 600), PC("CLAP", 32, 70)}},
    {"GATED 80S", DRS_LOAFP, 2, 14, DRF_CORE0, 0, 0, 6, 0.51f, {PM("TUNE", 1, 250), PC("GATE", 40, 40), PC("ROOM", 14, 70), PM("TONE", 3, 350)}},
    {"SHELL", DRS_RAV, 0, 8, 0, 0, 0, 1, 0.76f, {P7("TUNE", 0, 60), P7("DECAY", 1, 50), P7("HARD", 2, 64), P7("WIRES", 5, 80)}},
    {"SIMMONS", DRS_FOMA, 0, 6, DRF_CORE0, 0, 0, 5, 1.26f, {P7("TUNE", 0, 64), P7("DECAY", 1, 64), P7("TONE", 2, 64), P7("SNAPPY", 3, 64)}},
};
static const DrumAlgo CLAP[] = {
    {"909", DRS_X909, 2, 6, OWN, 24, 0, 2, 0.65f, {P7("TUNE", 0, 63), P7("TAIL", 12, 63), P7("LEVEL", 3, 122), DRV}},
    {"808", DRS_X808, 2, 7, OWN, 0, 0, 3, 1.04f, {P7("TUNE", 1, 64), P7("DECAY", 2, 64), P7("LEVEL", 0, 64), DRV}},
    {"TIGHT", DRS_LOAFP, 4, 9, DRF_CORE0, 0, 0, 2, 0.88f, {PM("TUNE", 1, 360), PM("DECAY", 2, 480), PM("TONE", 3, 500), PM("SNAP", 4, 430)}},
    {"BIG", DRS_LOAFP, 3, 9, DRF_CORE0, 0, 0, 3, 0.66f, {PM("TUNE", 1, 300), PM("DECAY", 2, 650), PM("TONE", 3, 350), PM("SNAP", 4, 700)}},
    {"DIGITAL", DRS_HORT, 5, 6, DRF_CONT, 0, 0, 2, 1.40f, {HTUNE(10), P7("DECAY", 1, 127), P7("CLAPS", 2, 56), P7("ROOM", 5, 56)}},
    {"FM", DRS_HORT, 6, 6, DRF_CONT, 0, 0, 3, 4.84f, {HTUNE(24), P7("DECAY", 1, 45), P7("CLAPS", 2, 91), P7("C DEC", 3, 30)}},
    {"909 RIM", DRS_X909, 3, 5, OWN, 19, 0, 4, 0.45f, {P7("TUNE", 0, 62), P7("LEVEL", 3, 103), TYP, DRV}},
    {"808 RIM", DRS_X808, 3, 4, OWN, 0, 0, 4, 1.03f, {P7("TUNE", 1, 64), P7("DECAY", 2, 40), P7("LEVEL", 0, 64), DRV}},
    {"DIGI RIM", DRS_HORT, 7, 3, DRF_CONT, 0, 0, 4, 2.48f, {HTUNE(-4), P7("DECAY", 1, 0), P7("DIST", 2, 0), DRV}},
};
static const DrumAlgo HATS[] = {
    {"909 CLOSED", DRS_X909, 4, 2, OWN, 0, 0, 0, 1.04f, {P7("TUNE", 0, 64), P7("DECAY", 2, 84), P7("LEVEL", 3, 89), DRV}},
    {"909 OPEN", DRS_X909, 5, 2, OWN, 0, 0, 1, 0.61f, {P7("TUNE", 0, 64), P7("DECAY", 2, 97), P7("LEVEL", 3, 80), DRV}},
    {"808 CLOSED", DRS_X808, 4, 9, OWN, 0, 0, 0, 1.33f, {P7("TUNE", 1, 64), P7("DECAY", 2, 47), P7("LEVEL", 0, 64), DRV}},
    {"808 OPEN", DRS_X808, 5, 9, OWN, 0, 0, 1, 0.69f, {P7("TUNE", 1, 64), P7("DECAY", 2, 74), P7("LEVEL", 0, 64), DRV}},
    {"606 CLOSED", DRS_SLP, 4, 7, 0, 0, 0, 0, 0.37f, {K("TUNE", 1, -12, 0, 12), K("DECAY", 2, -4, 0, 3), P7("DIRT", 3, 0), DRV}},
    {"606 OPEN", DRS_SLP, 5, 7, 0, 0, 0, 1, 0.58f, {K("TUNE", 1, -12, 0, 12), K("DECAY", 2, -4, 0, 3), P7("DIRT", 3, 0), DRV}},
    {"SQUARE", DRS_MUT, 4, 8, 0, 0, 0, 0, 0.36f, {SEMI, PM("DECAY", 3, 500), PM("TONE", 2, 600), PM("NOISE", 1, 300)}},
    {"RING MOD", DRS_MUT, 5, 8, 0, 0, 0, 2, 0.27f, {SEMI, PM("DECAY", 3, 500), PM("TONE", 2, 600), PM("NOISE", 1, 300)}},
    {"DIGI CLOSED", DRS_HORT, 8, 8, DRF_CONT, 0, 0, 0, 7.63f, {HTUNE(0), P7("DECAY", 1, 8), P7("HPF", 3, 0), P7("METAL", 5, 0)}},
    {"DIGI OPEN", DRS_HORT, 9, 8, DRF_CONT, 0, 0, 1, 5.33f, {HTUNE(0), P7("DECAY", 1, 61), P7("GAP", 2, 57), P7("METAL", 5, 0)}},
    {"FM", DRS_HORT, 10, 6, DRF_CONT, 0, 0, 2, 8.00f, {HTUNE(-2), P7("DECAY", 1, 52), P7("MOD", 4, 3), P7("M FREQ", 5, 12)}},
    {"MODELLED", DRS_RAV, 1, 6, 0, 0, 0, 0, 0.22f, {P7("TUNE", 0, 64), P7("DECAY", 1, 40), P7("RING", 3, 64), P7("CLOSE", 7, 20)}},
};
static const DrumAlgo CYMBAL[] = {
    {"909 RIDE", DRS_X909, 6, 2, OWN, 0, 0, 4, 0.52f, {P7("TUNE", 0, 64), P7("DECAY", 2, 108), P7("LEVEL", 3, 47), DRV}},
    {"808", DRS_X808, 6, 12, OWN, 0, 0, 4, 0.93f, {P7("TUNE", 1, 64), P7("DECAY", 2, 70), P7("LEVEL", 0, 64), DRV}},
    {"606", DRS_SLP, 11, 8, 0, 0, 0, 4, 0.56f, {K("TUNE", 1, -12, 0, 12), K("DECAY", 2, -4, 0, 3), P7("DIRT", 3, 0), DRV}},
    {"DIGITAL", DRS_HORT, 11, 11, DRF_CONT, 0, 0, 4, 3.00f, {HTUNE(0), P7("DECAY", 1, 35), P7("RICH", 2, 127), P7("TOP", 3, 93)}},
    {"FM", DRS_HORT, 12, 9, DRF_CONT, 0, 0, 3, 2.48f, {HTUNE(-2), P7("DECAY", 1, 93), P7("HPF", 3, 107), P7("MOD", 4, 76)}},
    {"RIDE MODEL", DRS_RAV, 2, 9, 0, 0, 0, 7, 0.23f, {P7("TUNE", 0, 64), P7("DECAY", 1, 100), P7("HARD", 2, 40), P7("RING", 3, 80)}},
    {"CRASH MODEL", DRS_RAV, 3, 9, 0, 0, 0, 4, 0.25f, {P7("TUNE", 0, 64), P7("DECAY", 1, 100), P7("HARD", 2, 80), P7("RING", 3, 60)}},
    {"BRAIDS", DRS_MUT, 8, 9, 0, 0, 0, 7, 0.64f, {SEMI, P7("DECAY", 3, 100), K("TONE", 1, 0, 16384, 32767), K("NOISE", 2, 0, 16384, 32767)}},
    /* stand-ins until Nick picks the final ones */
    {"DIGI CRASH", DRS_HORT, 19, 11, DRF_CONT, 0, 0, 4, 5.10f, {HTUNE(0), P7("DECAY", 1, 0), P7("RICH", 2, 0), P7("TOP", 3, 100)}},
    {"SIZZLE", DRS_HORT, 20, 9, DRF_CONT, 0, 0, 4, 3.11f, {HTUNE(5), P7("DECAY", 1, 81), P7("HPF", 3, 119), P7("M FREQ", 5, 40)}},
};
static const DrumAlgo TOM[] = {
    {"909", DRS_X909, 8, 8, OWN, 32, 0, 0, 0.71f, {P7("TUNE", 0, 66), P7("DECAY", 2, 111), SIZE(200), P7("LEVEL", 3, 52)}},
    {"808", DRS_X808, 7, 7, OWN, 0, 0, 0, 2.80f, {P7("TUNE", 1, 64), P7("DECAY", 2, 68), SIZE(200), P7("LEVEL", 0, 64)}},
    {"606", DRS_SLP, 9, 4, 0, 0, 0, 0, 0.65f, {K("TUNE", 1, -12, 0, 12), K("DECAY", 2, -4, 0, 3), K("SIZE", 4, 0, 0, 1), P7("DIRT", 3, 0)}},
    {"DIGITAL", DRS_HORT, 13, 5, DRF_CONT, 0, 0, 7, 3.70f, {HTUNE(0), P7("DECAY", 1, 48), P7("RAMP", 2, 48), P7("R DEC", 3, 102)}},
    {"FM", DRS_HORT, 14, 5, DRF_CONT, 0, 0, 7, 0.45f, {HTUNE(12), P7("DECAY", 1, 85), P7("RAMP", 2, 62), P7("MOD", 4, 64)}},
    {"DRUM HEAD", DRS_HORT, 15, 9, DRF_CONT, 0, 0, 1, 1.32f, {HTUNE(0), P7("DECAY", 1, 60), P7("TONE", 2, 64), P7("BEND", 5, 30)}},
    {"SHELL", DRS_RAV, 4, 8, 0, 0, 0, 1, 0.97f, {P7("TUNE", 0, 50), P7("DECAY", 1, 64), P7("HARD", 2, 64), P7("SIZE", 6, 64)}},
    {"SIMMONS", DRS_FOMA, 1, 5, DRF_CORE0, 0, 0, 6, 0.74f, {P7("TUNE", 0, 64), P7("DECAY", 1, 64), P7("TONE", 2, 64), SIZE(4)}},
};
static const DrumAlgo PERC[] = {
    {"808 CONGA", DRS_X808, 8, 7, OWN, 0, 0, 1, 1.75f, {P7("TUNE", 1, 64), P7("DECAY", 2, 58), SIZE(200), P7("LEVEL", 0, 64)}},
    {"DIGI CONGA", DRS_HORT, 16, 5, DRF_CONT, 0, 0, 1, 3.10f, {HTUNE(11), P7("DECAY", 1, 15), P7("RAMP", 2, 30), P7("R DEC", 3, 29)}},
    {"HAND DRUM", DRS_HORT, 15, 9, DRF_CONT, 0, 0, 5, 0.86f, {HTUNE(0), P7("DECAY", 1, 60), P7("POS", 4, 40), P7("STICK", 6, 24)}},
    {"BONGOS", DRS_FOMA, 2, 5, DRF_CORE0, 0, 0, 2, 0.53f, {P7("TUNE", 0, 64), P7("DECAY", 1, 64), P7("TONE", 2, 64), K("SIZE", 4, 0, 0, 1)}},
    {"808 COWBELL", DRS_X808, 9, 8, OWN, 0, 0, 13, 0.93f, {P7("TUNE", 1, 64), P7("DECAY", 2, 62), P7("LEVEL", 0, 64), DRV}},
    {"FM COWBELL", DRS_HORT, 17, 5, DRF_CONT, 0, 0, 13, 1.56f, {HTUNE(-2), P7("DECAY", 1, 61), P7("SNAP", 2, 92), P7("FB", 3, 56)}},
    {"CLAVES", DRS_X808, 10, 4, OWN, 0, 0, 3, 1.24f, {P7("TUNE", 1, 64), P7("DECAY", 2, 64), P7("LEVEL", 0, 64), DRV}},
    {"MARACAS", DRS_X808, 11, 4, OWN, 0, 0, 14, 1.55f, {P7("TUNE", 1, 64), P7("DECAY", 2, 51), P7("ATTACK", 7, 32), P7("LEVEL", 0, 64)}},
    {"SHAKER", DRS_RAV, 5, 6, 0, 0, 0, 14, 0.34f, {P7("DECAY", 0, 50), P7("GRAINS", 1, 64), P7("SIZE", 3, 64), P7("HARD", 4, 64)}},
    {"TAMBOURINE", DRS_LOOM, 0, 4, 0, 0, 0, 14, 1.40f, {P7("TONE", 0, 80), P7("DECAY", 1, 34), P7("JINGLE", 2, 72), P7("HISS", 3, 56)}},
    {"WOOD+BELLS", DRS_MUT, 6, 12, 0, 0, 0, 4, 0.38f, {SEMI, PM("DECAY", 3, 600), PM("BRIGHT", 2, 500), PM("SHAPE", 1, 400)}},
    {"CLANG", DRS_LOOM, 1, 5, 0, 0, 0, 11, 0.75f, {P7("TUNE", 0, 45), P7("DECAY", 1, 60), P7("COLOR", 2, 64), P7("METAL", 3, 90)}},
    {"FM DRUM", DRS_MUT, 7, 4, 0, 0, 0, 7, 0.27f, {K("TUNE", 1, 0, 10000, 32767), K("DECAY", 3, 0, 17500, 32767), K("FM", 2, 0, 15000, 32767), K("NOISE", 4, 0, 4000, 32767)}},
    {"FM PERC", DRS_HORT, 18, 6, DRF_CONT, 0, 0, 7, 0.93f, {HTUNE(0), P7("DECAY", 1, 50), P7("INDEX", 2, 60), K("RATIO", 3, 0, 2, 15)}},
    /* stand-ins until Nick picks the final ones */
    {"GONG", DRS_HORT, 21, 5, DRF_CONT, 0, 0, 11, 0.88f, {HTUNE(-11), P7("DECAY", 1, 92), P7("MOD", 4, 126), P7("M FREQ", 5, 24)}},
    {"NOISE ZAP", DRS_HORT, 22, 4, DRF_CONT, 0, 0, 6, 0.76f, {HTUNE(24), P7("DECAY", 1, 49), P7("RAMP", 2, 35), P7("R DEC", 3, 44)}},
};
#define N(a) (uint8_t)(sizeof(a) / sizeof(a[0]))
const DrumAlgo *const dr_bank[DR_NENG] = {KICK, SNARE, CLAP, HATS, CYMBAL, TOM, PERC};
const uint8_t dr_count[DR_NENG] = {N(KICK), N(SNARE), N(CLAP), N(HATS), N(CYMBAL), N(TOM), N(PERC)};
_Static_assert(N(PERC) <= NALGO, "a bank is NALGO at most");

static const DrumSrc *const SRC[DRS_N] = {&dr_x808, &dr_x909, &dr_loafk, &dr_loafp, &dr_mut, &dr_hort, &dr_rav,
                                          &dr_loom, &dr_slp, &dr_foma};
static DrumTrk dtrk[NTRK] H1_POOL;

const DrumAlgo *dr_algo(int inst, int algo)
{
    int e = inst - MACH_KICK;
    if (e < 0 || e >= DR_NENG) return 0;
    return &dr_bank[e][algo >= 0 && algo < dr_count[e] ? algo : 0];
}
const char *dr_knob_name(int inst, int algo, int k)
{
    const char *n = dr_algo(inst, algo)->k[k & 3].nm;
    return n[0] ? n : "-";
}
int dr_core0(int inst, int algo) { return (dr_algo(inst, algo)->flags & DRF_CORE0) != 0; }
int dr_cost(int inst, int algo) { return (dr_algo(inst, algo)->cost + 1) >> 1; }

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
    dr_loafk_init();
    dr_loafp_init();
}
/* after the block's notes, before its voices */
void dr_block_begin(int n)
{
    int t;
    dr_x_noise(n);
    dr_hort_block();
    for (t = 0; t < NTRK; t++)
        if (dtrk[t].h.a == &b303_mark && !dtrk[t].live) b303_rest(t, n);
}

int dr_same(int t, int inst, int algo)
{
    return dtrk[t & 7].h.a == (inst == MACH_BASS_303 ? &b303_mark : dr_algo(inst, algo));
}
int dr_cont(int inst, int algo) { return inst == MACH_BASS_303 || (dr_algo(inst, algo)->flags & DRF_CONT) != 0; }
void *dr_state(int t) { return &dtrk[t & 7].st; }
void dr_ended(Voice *v)
{
    dtrk[v->trk & 7].live = 0;
    v->gate = 0;
    v->stage = 4;
    v->env = 0.0f;
}

/* Another sound than the track's last starts from a clean state, and so does one whose voice was cut while it rang;
 * the same one is struck as it is. */
int dr_take(int t, const DrumAlgo *a, int ringing)
{
    DrumTrk *d = &dtrk[t & 7];
    int fresh = d->h.a != a || (d->live && !ringing);
    uint32_t i;
    if (fresh) {
        dr_loafk_drop(&d->st);
        dr_loafp_drop(&d->st);
        for (i = 0; i < DR_STATE_BYTES / 4u; i++) d->st.w[i] = 0u;
        d->shp_t = d->shp_d = 0u;
        for (i = 0; i < 7u; i++) d->shp[i] = 0.0f;
        d->crush[0] = d->crush[1] = 0.0f;
    }
    d->h.a = a;
    d->live = 1;
    return fresh;
}

/* A hit, on core 0 */
void dr_note(Voice *v, const Blk *b)
{
    int t = v->trk & 7, k;
    DrumTrk *d = &dtrk[t];
    DrumHit *h = &d->h;
    const DrumAlgo *a = dr_algo(PART_INST(v->part), v->sample);
    h->fresh = (uint8_t)dr_take(t, a, v->flags2);
    h->at_def = 0;
    h->semi = clampf((v->pitch - 60.0f) + b->bend, -24.0f, 36.0f);
    for (k = 0; k < 4; k++) {
        const DrumKnob *q = &a->k[k];
        f32 off = b->k[k] * 100.0f - (f32)q->def;
        if (q->id == DR_ID_DRIVE || q->id == DR_ID_TYPE) { h->at_def |= (uint8_t)(1u << k); h->p[k] = 0.0f; continue; }
        if (absf(off) < 0.01f) { h->at_def |= (uint8_t)(1u << k); h->p[k] = (f32)q->mid; }
        else h->p[k] = dr_kmap(q, b->k[k]);
        if (q->id == DR_ID_SEMI) h->semi += h->p[k];
    }
    h->vel = (f32)v->vel * (1.0f / 127.0f);
    h->seed = eng_rng ^ (v->stamp * 2654435761u);
    if (h->fresh) { h->drive = (f32)a->drv * 0.01f; h->type = a->type; }
    d->post = SRC[a->src]->hit(&d->st, h) * a->gain;
    v->vamp = 1.0f;                              /* (the velocity is in the drum) */
}

/* DRIVE and TYPE as the panel has them, before every block (core 0) */
void dr_drive(int t, f32 drive, int type)
{
    dtrk[t & 7].h.drive = drive;
    dtrk[t & 7].h.type = (uint8_t)(type >= 0 && type < 7 ? type : 0);
}

void dr_render(Voice *v, const Blk *b, f32 *out, int n)
{
    DrumTrk *d = &dtrk[v->trk & 7];
    const DrumAlgo *a = d->h.a;
    f32 g = d->post;
    int i, on = 0;
    (void)b;
    if (a && d->live) on = SRC[a->src]->render(&d->st, &d->h, out, n);
    else for (i = 0; i < n; i++) out[i] = 0.0f;
    if (a && !(a->flags & DRF_OWNDRV)) dr_shape_block(d, d->h.type, d->h.drive, out, n);
    for (i = 0; i < n; i++) out[i] *= g;
    if (!on) dr_ended(v);
}
static void dr_block(const Blk *b) { (void)b; }
static void dr_draw(const Vis *vis) { ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic); }

#define MACHINE(id, nm, d0, d1, d2, d3) \
    const InstDef id = {nm, {240, 240, 240}, {"TUNE", "DECAY", "K3", "K4"}, {0}, \
        {{d0, d1, d2, d3}, 0, {0, 96, 0, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}}, \
        0.27f, dr_block, dr_note, dr_render, 0, dr_draw, 0}
MACHINE(mach_kick, "KICK", 27, 71, 10, 35);
MACHINE(mach_snare, "SNARE", 50, 32, 50, 54);
MACHINE(mach_clap, "CLAP", 50, 50, 96, 0);
MACHINE(mach_hats, "HATS", 50, 66, 70, 0);
MACHINE(mach_cymbal, "CYMBAL", 50, 85, 37, 0);
MACHINE(mach_tom, "TOM", 52, 87, 0, 41);
MACHINE(mach_perc, "PERC", 50, 46, 0, 50);
