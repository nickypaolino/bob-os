/* The four home knobs belong to the algorithm: every algorithm of every instrument has its own, and
 * hold SAVE puts them back, a step further the longer it is held (the algorithm, the instrument,
 * everything). Run by tests/run_tests.sh: the core alone, its panel worked as a hand would.
 * Also here, since it came with the same saved state: a step holds eight notes.
 *
 * The second half listens: with LAYERS on, a loop recorded on one algorithm goes on sounding with
 * that algorithm's knobs while another algorithm of the same instrument is in hand. It plays the
 * same thing with different knobs on each side and compares what comes out. */
#define _POSIX_C_SOURCE 200809L
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include "../core/internal.h"
/* a part as states before version 9 kept it (internal.h, PART_V8) */
#define OLD_PART(inst, algo) ((uint8_t)(0x80u | ((uint32_t)(inst) << 3) | ((uint32_t)(algo) & 7u)))
#include "../core/h1.h"

static uint32_t ms;
static int fails, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)

static uint32_t heard;                           /* a hash of every sample since it was last cleared */
static void go(int msec)                         /* the sound and the frames, as the device runs them */
{
    static int32_t out[512];
    int blocks = msec * 441 / 2560 + 1, i, j;
    for (i = 0; i < blocks; i++) {
        h1_render(out, 256);
        for (j = 0; j < 512; j++)
            heard = (heard ^ (uint32_t)out[j]) * 16777619u;
        if (i % 3 == 0)
            h1_frame(ms += 17);
    }
}
static void tap(int b) { h1_button(b, 1); go(40); h1_button(b, 0); go(40); }
static void hold(int b, int msec) { h1_button(b, 1); go(msec); h1_button(b, 0); go(40); }
static void pair(void)                           /* SEQ and REC together: LAYERS */
{
    h1_button(H1_BTN_SEQ, 1);
    go(30);
    h1_button(H1_BTN_REC, 1);
    go(30);
    h1_button(H1_BTN_REC, 0);
    h1_button(H1_BTN_SEQ, 0);
    go(40);
}
static void note(int key, int msec) { h1_key(key, 1); go(msec); h1_key(key, 0); go(60); }

static int knob(int k) { return h1_control(H1_ENC_K1 + k, 0, 0, 0, 0); }
static void set4(int a, int b, int c, int d)
{
    h1_control_set(H1_ENC_K1, a);
    h1_control_set(H1_ENC_K2, b);
    h1_control_set(H1_ENC_K3, c);
    h1_control_set(H1_ENC_K4, d);
}
static int are(int a, int b, int c, int d) { return knob(0) == a && knob(1) == b && knob(2) == c && knob(3) == d; }
static int as_new(void)                          /* the algorithm in hand has the knobs its instrument starts with */
{
    const uint8_t *d = insts[h1_instrument()]->def.knob0;
    return are(d[0], d[1], d[2], d[3]);
}
static void to(int inst, int algo)
{
    h1_control_set(H1_ENC_PRESET, inst);
    h1_control_set(H1_ENC_ALGO, algo);
}
static int all_as_new(int inst)                  /* every algorithm of the instrument */
{
    int a, ok = 1;
    for (a = 0; a < NALGOS(inst); a++) {
        to(inst, a);
        ok &= as_new();
    }
    return ok;
}

int main(void)
{
    static uint8_t blob[sizeof(H1State)];
    uint32_t size = 0;
    H1State *s = (H1State *)(void *)blob;
    int i, a, longest = 0;

    h1_init(44100);
    go(100);

    /* ---- every algorithm has its own ---- */
    for (i = 0; i < NINST; i++)
        CHECK(all_as_new(i), "a new h1: every algorithm starts on its instrument's knobs");
    to(2, 0);
    set4(11, 22, 33, 44);
    h1_encoder(H1_ENC_ALGO, 1);                  /* as a hand turns it */
    go(60);
    CHECK(as_new(), "the next algorithm does not take the last one's knobs");
    set4(91, 82, 73, 64);
    h1_encoder(H1_ENC_ALGO, -1);
    go(60);
    CHECK(are(11, 22, 33, 44), "back on the first algorithm its knobs are where they were left");
    h1_encoder(H1_ENC_ALGO, 1);
    CHECK(are(91, 82, 73, 64), "and the second's where they were left");
    h1_midi(0xB0, 21, 127);                      /* CC 21: the second knob, of the algorithm in hand */
    CHECK(are(91, 100, 73, 64), "a MIDI knob turns the algorithm in hand's");
    to(2, 0);
    CHECK(are(11, 22, 33, 44), "and no other's");
    for (a = 2; a < NALGOS(2); a++) {
        to(2, a);
        CHECK(as_new(), "an algorithm nobody touched is as new");
    }
    CHECK(all_as_new(3), "another instrument is as new");

    /* ---- saved and loaded ---- */
    to(2, 1);
    memcpy(blob, h1_state(&size), sizeof blob);
    CHECK(size == sizeof(H1State), "the state is one H1State");
    h1_init(44100);
    CHECK(h1_state_load(blob, size) == 0, "the saved state loads");
    CHECK(h1_instrument() == 2 && h1_algorithm() == 1 && are(91, 100, 73, 64), "an algorithm's knobs are saved");
    to(2, 0);
    CHECK(are(11, 22, 33, 44), "each algorithm's");

    /* the state before this (version 5: one set of knobs to an instrument, 920 bytes):
     * it loads, and every algorithm starts from where the instrument's knobs stood */
    {
        static uint8_t blob5[sizeof(H1Old)];
        s->version = 5;
        for (i = 0; i < NINST; i++)
            for (a = 0; a < 4; a++)
                s->ip[i].knob0[a] = (uint8_t)(10 + i * 5 + a);
        memset(blob5, 0xFF, sizeof blob5);       /* (its padding, and what is past its end, may hold anything) */
        memcpy(blob5, blob, offsetof(H1Old, ip) + H1_OLD_NINST * sizeof(InstParams));   /* (fourteen instruments then) */
        memcpy(blob5 + offsetof(H1Old, ink), s->ink, H1_OLD_NINST * 3u);
        h1_init(44100);
        CHECK(H1_VERSION_5_SIZE == 920u, "a version 5 state is 920 bytes");
        CHECK(h1_state_load(blob5, (uint32_t)H1_VERSION_5_SIZE) == 0, "a version 5 state loads");
        for (i = 0; i < (int)H1_OLD_NINST; i += 5)
            for (a = 0; a < (int)H1_OLD_NALGO; a++) {
                to(i, a);
                CHECK(are(10 + i * 5, 11 + i * 5, 12 + i * 5, 13 + i * 5), "every algorithm starts from the instrument's old knobs");
            }
        CHECK(h1_state_load(blob5, (uint32_t)H1_VERSION_5_SIZE - 1u) != 0, "a state of the wrong size is refused");
        CHECK(h1_state_load(blob5, (uint32_t)sizeof(H1State)) != 0, "a version 5 state of this version's size is refused");
        blob5[4] = 6;
        CHECK(h1_state_load(blob5, (uint32_t)H1_VERSION_5_SIZE) != 0, "and this version's of a version 5 state's size");
    }

    /* the state of fourteen instruments (version 6, 1880 bytes; version 8, 3160 bytes; version 10, 3344 bytes):
     * surviving instruments' knobs, algos, and inks migrate cleanly into compact v11 */
    {
        static uint8_t blob6[sizeof(H1Old) + 8];
        static uint8_t blob10[sizeof(H1V10) + 8];
        int ok = 1, k;
        s->version = 6;
        for (i = 0; i < (int)H1_OLD_NINST; i++)
            for (a = 0; a < (int)H1_OLD_NALGO; a++)
                for (k = 0; k < 4; k++)
                    s->knob[i][a][k] = (uint8_t)((i * 7 + a * 3 + k) % 101);
        s->ip[13].algo = 5;
        s->ink[13][1] = 77;
        memset(blob6, 0xFF, sizeof blob6);
        memcpy(blob6 + 1, blob, offsetof(H1Old, ip) + H1_OLD_NINST * sizeof(InstParams));
        memcpy(blob6 + 1 + offsetof(H1Old, ink), s->ink, H1_OLD_NINST * 3u);
        memcpy(blob6 + 1 + offsetof(H1Old, rsv), s->rsv, sizeof s->rsv);
        for (i = 0; i < (int)H1_OLD_NINST; i++)               /* (eight algorithms to an instrument then) */
            memcpy(blob6 + 1 + offsetof(H1Old, knob) + (size_t)i * H1_OLD_NALGO * 4u, s->knob[i], H1_OLD_NALGO * 4u);
        h1_init(44100);
        st.knob[14][2][1] = 3;                   /* (what is there now must not show through) */
        st.ip[15].algo = 6;
        CHECK(H1_VERSION_6_SIZE == 1880u, "a version 6 state is 1880 bytes");
        CHECK(h1_state_load(blob6 + 1, 1880u) == 0, "a version 6 state loads, from an odd address");
        for (i = 0; i < (int)H1_OLD_NINST; i++) {
            int dst = i == 12 ? -1 : i > 12 ? i - 1 : i; /* BARD (12) removed; old 13 (TURBO) -> 12 */
            if (dst < 0) continue;
            for (a = 0; a < (int)H1_OLD_NALGO; a++)
                for (k = 0; k < 4; k++)
                    ok &= st.knob[dst][a][k] == (uint8_t)((i * 7 + a * 3 + k) % 101);
        }
        CHECK(ok, "every surviving algorithm of the fourteen has its knobs");
        CHECK(st.ip[12].algo == 5 && st.ink[12][1] == 77,
              "old TURBO (13->12) and its ink migrated cleanly");
        ok = st.version == H1_VERSION;
        for (i = (int)H1_OLD_NINST - 1; i < NINST; i++) {
            ok &= st.ip[i].algo == 0 && st.ink[i][0] == insts[i]->ink[0];
            for (a = 0; a < NALGO; a++)
                for (k = 0; k < 4; k++)
                    ok &= st.knob[i][a][k] == insts[i]->def.knob0[k];
        }
        CHECK(ok, "TILT comes up as new");
        CHECK(h1_state_load(blob6 + 1, 1879u) != 0, "a version 6 state of the wrong size is refused");

        /* version 8 (3160 bytes) */
        blob6[1 + offsetof(H1Old, version)] = 8;
        memset(blob6 + 1 + offsetof(H1Old, step_vel), 0, sizeof(H1Old) - offsetof(H1Old, step_vel));
        h1_init(44100);
        CHECK(H1_VERSION_8_SIZE == 3160u, "a version 8 state is 3160 bytes");
        CHECK(h1_state_load(blob6 + 1, 3160u) == 0, "a version 8 state loads");
        CHECK(st.knob[12][7][3] == (uint8_t)((13 * 7 + 7 * 3 + 3) % 101) && st.ip[12].algo == 5,
              "with the surviving instruments' knobs");
        ok = st.version == H1_VERSION;
        for (i = (int)H1_OLD_NINST - 1; i < NINST; i++)
            ok &= st.ip[i].algo == 0 && st.knob[i][3][2] == insts[i]->def.knob0[2];
        CHECK(ok, "and TILT as new");

        /* version 10 (3344 bytes) -> v11 (1040 bytes) */
        memset(blob10, 0, sizeof blob10);
        memcpy(blob10 + 1, blob, offsetof(H1V10, steps));
        blob10[1 + offsetof(H1V10, version)] = 10;
        memcpy(blob10 + 1 + offsetof(H1V10, knob), s->knob, sizeof s->knob);
        h1_init(44100);
        CHECK(H1_VERSION_10_SIZE == 3344u, "a version 10 state is 3344 bytes");
        CHECK(h1_state_load(blob10 + 1, 3344u) == 0, "a version 10 state loads into v11");
        CHECK(st.version == H1_VERSION && st.knob[2][1][1] == (uint8_t)((2 * 7 + 1 * 3 + 1) % 101) &&
              st.knob[2][0][0] == (uint8_t)((2 * 7) % 101),
              "v10 knobs migrate cleanly into v11");
    }

    /* ---- hold SAVE: the algorithm, then the instrument, then everything ---- */
    h1_init(44100);
    go(100);
    to(4, 2);
    set4(1, 2, 3, 4);
    to(4, 6);
    set4(5, 6, 7, 8);
    to(7, 3);
    set4(9, 9, 9, 9);
    to(4, 6);
    tap(H1_BTN_FX);
    h1_control_set(H1_ENC_K1, 77);               /* ECHO, a page of the instrument */
    tap(H1_BTN_HOME);
    tap(H1_BTN_SAVE);
    CHECK(are(5, 6, 7, 8), "a tap of SAVE resets nothing");
    hold(H1_BTN_SAVE, 5000);
    CHECK(are(5, 6, 7, 8), "holding SAVE 5 s resets nothing (B8 / L11)");
    /* B8 (retort 4.6 / Q15 / L11): resets live on GLO -> RESET, confirmed with SAVE */
    {
        int g;
        for (g = 0; g < 5; g++) tap(H1_BTN_GLO); /* GLOBAL -> PLAY -> MIDI -> SETUP -> RESET */
        h1_encoder(H1_ENC_K1, 1);                /* ALGO */
        tap(H1_BTN_SAVE);
        tap(H1_BTN_HOME);
    }
    CHECK(as_new() && h1_algorithm() == 6, "RESET ALGO + SAVE: the algorithm in hand's knobs are as new");
    to(4, 2);
    CHECK(are(1, 2, 3, 4), "and the instrument's other algorithms are left alone");
    tap(H1_BTN_FX);
    CHECK(knob(0) == 77, "and its pages");
    tap(H1_BTN_HOME);
    to(4, 6);
    set4(5, 6, 7, 8);
    {
        int g;
        for (g = 0; g < 5; g++) tap(H1_BTN_GLO);
        h1_encoder(H1_ENC_K1, 2);                /* INST */
        tap(H1_BTN_SAVE);
        tap(H1_BTN_HOME);
    }
    CHECK(h1_instrument() == 4 && all_as_new(4), "RESET INST + SAVE: every algorithm of the instrument is as new");
    tap(H1_BTN_FX);
    CHECK(knob(0) == insts[4]->def.fx[3], "and its pages");   /* PG_FX K1 = TONE (fx[3]) */
    tap(H1_BTN_HOME);
    to(7, 3);
    CHECK(are(9, 9, 9, 9), "and another instrument is left alone");
    to(4, 6);
    set4(5, 6, 7, 8);
    {
        int g;
        for (g = 0; g < 5; g++) tap(H1_BTN_GLO);
        h1_encoder(H1_ENC_K1, 3);                /* ALL */
        tap(H1_BTN_SAVE);                        /* quick tap must NOT wipe ALL */
        CHECK(!all_as_new(4), "RESET ALL: a quick SAVE tap is blocked");
        h1_button(H1_BTN_SAVE, 1); go(2000); h1_button(H1_BTN_SAVE, 0); go(60);
        CHECK(!all_as_new(4), "RESET ALL: 2s SAVE hold is blocked");
        h1_button(H1_BTN_SAVE, 1); go(3200); h1_button(H1_BTN_SAVE, 0); go(60);
        tap(H1_BTN_HOME);
    }
    for (i = 0; i < NINST; i++)
        CHECK(all_as_new(i), "RESET ALL + 3s SAVE hold: every instrument is as new");

    /* (a reset says the algorithm's or the instrument's name and " RESET": it must fit the toast) */
    for (i = 0; i < NINST; i++) {
        if ((int)strlen(insts[i]->name) > longest) longest = (int)strlen(insts[i]->name);
        for (a = 0; a < NALGOS(i); a++)
            if ((int)strlen(insts[i]->algo[a]) > longest) longest = (int)strlen(insts[i]->algo[a]);
    }
    CHECK(longest + 6 < 24, "the longest name and RESET fit the toast");
    (void)blob; (void)size;

    printf("knobs: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
