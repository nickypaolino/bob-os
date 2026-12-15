/* LAVA's ninth algorithm, HOOVER, and what it took: an instrument may have nine algorithms, so a part
 * (an instrument and its algorithm, what a recorded note remembers) is counted, not packed in bits, the
 * state is version 9. Run by tests/run_tests.sh: the core alone.
 *
 *   ALGORITHM     LAVA turns through nine, every other instrument through eight
 *   HOOVER        sounds, about as loud as LAVA's other algorithms
 *   version 8     a 0.2.2 state loads: its knobs and its steps' parts read the old way (its layers emptied:
 *                 the loop recorder is gone)
 *   slots         a version 9 state saved with fewer instruments: the ones after come up as new
 *   round trip    HOOVER and its knobs come back from a save, and it plays */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/internal.h"
#include "../core/h1.h"
/* (the keys play notes here: KEYS mode, where the sequencer's grid would have them as steps; and COZY
 * in hand, as h1 started before track 1 kept its drums) */
#define h1_init(sr) (h1_init(sr), h1_keys_mode(1), h1_control_set(H1_ENC_PRESET, 0))
#include "../core/seq.h"

#define OLD_PART(inst, algo) ((uint8_t)(0x80u | ((uint32_t)(inst) << 3) | ((uint32_t)(algo) & 7u)))
#define LAVA 9

static uint32_t ms;
static int fails, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)

static double energy;
static int32_t peak;
static void go(int msec)
{
    static int32_t out[512];
    int blocks = msec * 441 / 2560 + 1, i, j;
    for (i = 0; i < blocks; i++) {
        h1_render(out, 256);
        for (j = 0; j < 512; j += 2) {
            int32_t s = out[j], a = s < 0 ? -s : s;
            energy += (double)s * (double)s;
            if (a > peak) peak = a;
        }
        if (i % 3 == 0)
            h1_frame(ms += 17);
    }
}
static void tap(int b) { h1_button(b, 1); go(40); h1_button(b, 0); go(40); }
static void to(int inst, int algo) { h1_control_set(H1_ENC_PRESET, inst); h1_control_set(H1_ENC_ALGO, algo); }

static double phrase(int algo)                   /* the same notes on one of LAVA's algorithms: how loud */
{
    int k;
    h1_init(44100);
    to(LAVA, algo);
    go(200);
    energy = 0.0;
    peak = 0;
    for (k = 0; k < 4; k++) {
        h1_key(5 + k * 3, 1);
        go(350);
        h1_key(5 + k * 3, 0);
        go(80);
    }
    return energy;
}

static uint8_t blob[4096];

int main(void)
{
    const uint8_t *p;
    uint32_t size;
    int i, a;
    double e[NALGO], lo = 1e300, hi = 0.0;

    /* ---- ALGORITHM ---- */
    h1_init(44100);
    CHECK(NALGOS(LAVA) == 9 && !strcmp(insts[LAVA]->algo[8], "HOOVER 666"), "LAVA has nine algorithms, the ninth HOOVER 666");
    for (i = 0; i < NINST; i++)
        CHECK(NALGOS(i) == 8 || NALGOS(i) == 9, "every instrument has eight or nine algorithms");
    to(LAVA, 7);
    h1_encoder(H1_ENC_ALGO, 1);
    CHECK(h1_algorithm() == 8, "on LAVA ALGORITHM turns on from QUAKE to HOOVER");
    h1_encoder(H1_ENC_ALGO, 1);
    CHECK(h1_algorithm() == 0, "and from HOOVER round to MOLTEN");
    to(3, 7);                                    /* HAUNT also has nine algorithms now (IMPACT) */
    h1_encoder(H1_ENC_ALGO, 1);
    CHECK(h1_algorithm() == 8, "on HAUNT ALGORITHM turns on from the eighth to the ninth");
    h1_encoder(H1_ENC_ALGO, 1);
    CHECK(h1_algorithm() == 0, "and from the ninth round to the first");
    h1_control_set(H1_ENC_ALGO, 8);
    CHECK(h1_algorithm() == 8, "and can be set to the ninth");
    CHECK(1u + 15u * NALGO + 8u <= 255u && PART_INST(PART(13, 8)) == 13 && PART_ALGO(PART(13, 8)) == 8 && !PART_SOME(0),
          "a part fits sixteen instruments of nine in a byte, and 0 is none");
    CHECK(part_ok(PART(3, 8)) && part_ok(PART(LAVA, 8)) && !part_ok(PART(NINST, 0)),
          "a ninth algorithm is a part where there is one, and out-of-range instrument is not");

    /* ---- HOOVER sounds, as loud as the rest ---- */
    for (a = 0; a < NALGO; a++) {
        e[a] = phrase(a);
        if (a == 8)
            continue;
        if (e[a] < lo) lo = e[a];
        if (e[a] > hi) hi = e[a];
    }
    CHECK(peak > 400000, "HOOVER is heard");
    CHECK(e[8] > lo * 0.5 && e[8] < hi * 2.0, "and sits among LAVA's others, within 3 dB of their range");

    /* ---- a version 8 state (0.2.2): fourteen instruments of eight algorithms, its parts in bits ---- */
    h1_init(44100);
    to(LAVA, 3);
    h1_midi(0xB0, 20, 127);                      /* GROWL's first knob, as saved */
    p = (const uint8_t *)h1_state(&size);
    memset(blob, 0xAA, sizeof blob);
    {
        const H1State *c = (const H1State *)(const void *)p;
        H1Old *o = (H1Old *)(void *)blob;        /* (the host does not mind: the device never does this) */
        memcpy(blob, p, offsetof(H1Old, ip));
        memcpy(o->ip, c->ip, sizeof o->ip);
        memcpy(o->ink, c->ink, sizeof o->ink);
        memcpy(o->steps, c->steps, sizeof o->steps);
        memset(o->step_part, 0, sizeof o->step_part);
        for (i = 0; i < (int)H1_OLD_NINST; i++)
            memcpy(o->knob[i], c->knob[i], sizeof o->knob[i]);
        memcpy(o->step_vel, c->step_vel, sizeof o->step_vel);
        memcpy(o->step_lay, c->step_lay, sizeof o->step_lay);
        memcpy(o->layer, c->layer, sizeof o->layer);
        o->version = 8;
        o->step_part[5][0] = OLD_PART(4, 6);
        o->steps[5][0] = 61;
        o->layer[2].part = OLD_PART(LAVA, 3);
        o->knob[13][7][2] = 42;                  /* the last of the fourteen's last knob table entry */
    }
    h1_init(44100);
    st.knob[14][1][0] = 7;                       /* (a slot past the fourteen: what is there now must not show through) */
    CHECK(h1_state_load(blob, (uint32_t)H1_VERSION_8_SIZE) == 0, "a version 8 state loads");
    CHECK(st.ip[LAVA].algo == 3, "with what it held");
    CHECK(sq_pattern()->trk[0].part == PART(4, 6) && h1_instrument() == 4 && h1_algorithm() == 6,
          "its old steps brought into pattern 1, whose track 1 sound the panel then shows");
    CHECK(KNOBS(LAVA, 3)[0] == 100, "its knobs kept");
    CHECK(st.step_part[5][0] == PART(4, 6), "a step's part read the old way");
    CHECK(st.layer[2].part == 0, "its layers emptied (no loop to play them)");
    CHECK(!memcmp(st.knob[LAVA][8], insts[LAVA]->def.knob0, 4), "HOOVER's knobs as new");
    CHECK(st.knob[13][7][2] == 42, "the knob table read across, instrument by instrument");
    CHECK(st.knob[14][1][0] == (NINST > 14 ? insts[NINST > 14 ? 14 : 0]->def.knob0[0] : 0) && st.ninst == NINST,
          "the slot past the fourteen as new (or empty), and the count saved");
    for (i = 0; i < NLAYER; i++)
        CHECK(st.layer[i].part == 0, "every layer empty");

    /* ---- HOOVER saved and back ---- */
    h1_init(44100);
    to(LAVA, 8);
    h1_midi(0xB0, 21, 127);                      /* HEAT */
    go(100);
    p = (const uint8_t *)h1_state(&size);
    CHECK(size == sizeof(H1State), "the state is version 9's size");
    memcpy(blob, p, size);
    h1_init(44100);
    CHECK(h1_state_load(blob + 0, size) == 0, "it loads again");
    CHECK(st.ip[LAVA].algo == 8 && st.knob[LAVA][8][1] == 100, "on HOOVER, its knobs where they were");
    to(LAVA, 8);                                 /* (in hand again: the panel shows track 1's sound after a load) */
    energy = 0.0;
    h1_key(9, 1); go(300); h1_key(9, 0);
    go(500);
    CHECK(energy > 0.0, "and it plays");

    /* ---- a version 9 state saved with fewer instruments than there are now (as a 0.3.0 state will be once
     * instruments are added): the ones after come up as new, the rest as saved ---- */
    h1_init(44100);
    to(12, 2);
    h1_midi(0xB0, 21, 0);
    to(11, 4);
    h1_midi(0xB0, 22, 0);
    memcpy(blob, h1_state(&size), size);
    CHECK(size == sizeof(H1State) && size == 3552u && H1_VERSION_10_SIZE == 3536u && H1_VERSION_9_SIZE == 3344u,
          "a version 11 state is 3552 bytes (v10 was 3536, v9 was 3344)");
    ((H1State *)(void *)blob)->ninst = 12;
    h1_init(44100);
    CHECK(h1_state_load(blob, size) == 0, "it loads");
    CHECK(st.knob[11][4][2] == 0 && st.ip[11].algo == 4, "the twelve as saved");
    CHECK(st.ip[12].algo == 0 && !memcmp(st.knob[12][2], insts[12]->def.knob0, 4) && st.ink[12][0] == insts[12]->ink[0],
          "the thirteenth as new");
    CHECK(st.ninst == NINST, "and the count is now's");

    printf("ninth: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
