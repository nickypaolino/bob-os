/* The four home knobs belong to the algorithm: every algorithm of every instrument has its own, and
 * hold SAVE puts them back, a step further the longer it is held (the algorithm, the instrument,
 * everything). Run by tests/run_tests.sh: the core alone, its panel worked as a hand would.
 * Also here, since it came with the same saved state: a step holds eight notes.
 * (What a trig on another algorithm hears, now the loop recorder is gone: tests/step3.c.) */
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
/* (the keys play notes here: KEYS mode, where the sequencer's grid would have them as steps; and COZY
 * in hand, as h1 started before track 1 kept its drums) */
#define h1_init(sr) (h1_init(sr), h1_keys_mode(1), h1_control_set(H1_ENC_PRESET, 0))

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
    const uint8_t *d = h1_knob_default(h1_instrument(), h1_algorithm());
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
    /* (the panel then shows track 1's sound: the pattern bank, saved apart, says which; here it is empty) */
    CHECK(st.ip[2].algo == 1 && KNOBS(2, 1)[0] == 91 && KNOBS(2, 1)[1] == 100 && KNOBS(2, 1)[2] == 73 && KNOBS(2, 1)[3] == 64,
          "an algorithm's knobs are saved");
    to(2, 0);
    CHECK(are(11, 22, 33, 44), "each algorithm's");

    /* the state before this (version 5: one set of knobs to an instrument, four notes to a step, 920 bytes):
     * it loads, every algorithm starts from where the instrument's knobs stood, and the steps keep their
     * notes and the part of each */
    {
        static uint8_t blob5[sizeof(H1State)];
        const size_t body = offsetof(H1Old, steps);
        int j, ok = 1;
        s->version = 5;
        for (i = 0; i < NINST; i++)
            for (a = 0; a < 4; a++)
                s->ip[i].knob0[a] = (uint8_t)(10 + i * 5 + a);
        memset(blob5, 0xFF, sizeof blob5);       /* (its padding, and what is past its end, may hold anything) */
        memcpy(blob5, blob, offsetof(H1Old, ip) + H1_OLD_NINST * sizeof(InstParams));   /* (fourteen instruments then) */
        memcpy(blob5 + offsetof(H1Old, ink), s->ink, H1_OLD_NINST * 3u);
        memset(blob5 + body, 0, NSTEP * 8u);
        for (j = 0; j < 4; j++) {                /* step 3: two notes; step 63: four */
            blob5[body + 63u * 4u + (size_t)j] = (uint8_t)(50 + j);
            blob5[body + NSTEP * 4u + 63u * 4u + (size_t)j] = OLD_PART(j, j + 1);
        }
        blob5[body + 3u * 4u] = 61;
        blob5[body + 3u * 4u + 1u] = 65;
        blob5[body + NSTEP * 4u + 3u * 4u] = OLD_PART(2, 1);
        blob5[body + NSTEP * 4u + 3u * 4u + 1u] = OLD_PART(4, 6);
        h1_init(44100);
        CHECK(H1_VERSION_5_SIZE == 920u, "a version 5 state is 920 bytes");
        CHECK(h1_state_load(blob5, (uint32_t)H1_VERSION_5_SIZE) == 0, "a version 5 state loads");
        for (i = 0; i < (int)H1_OLD_NINST; i += 5)
            for (a = 0; a < (int)H1_OLD_NALGO; a++) {
                to(i, a);
                CHECK(are(10 + i * 5, 11 + i * 5, 12 + i * 5, 13 + i * 5), "every algorithm starts from the instrument's old knobs");
            }
        CHECK(st.steps[3][0] == 61 && st.steps[3][1] == 65 && st.step_part[3][0] == PART(2, 1) && st.step_part[3][1] == PART(4, 6),
              "a step keeps its notes and their parts");
        for (j = 0; j < NSNOTE; j++) {
            ok &= st.steps[63][j] == (j < 4 ? 50 + j : 0) && st.step_part[63][j] == (j < 4 ? PART(j, j + 1) : 0);
            ok &= j < 2 || (st.steps[3][j] == 0 && st.step_part[3][j] == 0);
        }
        for (i = 0; i < NSTEP; i++)
            for (j = 0; j < NSNOTE; j++)
                ok &= i == 3 || i == 63 || (st.steps[i][j] == 0 && st.step_part[i][j] == 0);
        CHECK(ok, "and holds nothing it did not hold before");
        CHECK(h1_state_load(blob5, (uint32_t)H1_VERSION_5_SIZE - 1u) != 0, "a state of the wrong size is refused");
        CHECK(h1_state_load(blob5, (uint32_t)sizeof blob5) != 0, "a version 5 state of this version's size is refused");
        blob5[4] = 6;
        CHECK(h1_state_load(blob5, (uint32_t)H1_VERSION_5_SIZE) != 0, "and this version's of a version 5 state's size");
    }

    /* the state of fourteen instruments (version 6, 1880 bytes): everything in it comes back, and the two
     * instruments that came after it are as new */
    {
        static uint8_t blob6[sizeof(H1Old) + 8];
        int ok = 1, k;
        s->version = 6;
        for (i = 0; i < (int)H1_OLD_NINST; i++)
            for (a = 0; a < (int)H1_OLD_NALGO; a++)
                for (k = 0; k < 4; k++)
                    s->knob[i][a][k] = (uint8_t)((i * 7 + a * 3 + k) % 101);
        s->ip[13].algo = 5;
        s->ink[13][1] = 77;
        s->steps[9][7] = 64;
        s->step_part[9][7] = OLD_PART(13, 5);
        memset(blob6, 0xFF, sizeof blob6);
        memcpy(blob6 + 1, blob, offsetof(H1Old, ip) + H1_OLD_NINST * sizeof(InstParams));
        memcpy(blob6 + 1 + offsetof(H1Old, ink), s->ink, H1_OLD_NINST * 3u);
        memcpy(blob6 + 1 + offsetof(H1Old, rsv), s->rsv, sizeof s->rsv);
        memcpy(blob6 + 1 + offsetof(H1Old, steps), s->steps, sizeof s->steps);
        memcpy(blob6 + 1 + offsetof(H1Old, step_part), s->step_part, sizeof s->step_part);
        for (i = 0; i < (int)H1_OLD_NINST; i++)               /* (eight algorithms to an instrument then) */
            memcpy(blob6 + 1 + offsetof(H1Old, knob) + (size_t)i * H1_OLD_NALGO * 4u, s->knob[i], H1_OLD_NALGO * 4u);
        h1_init(44100);
        st.knob[14][2][1] = 3;                   /* (what is there now must not show through) */
        st.ip[15].algo = 6;
        CHECK(H1_VERSION_6_SIZE == 1880u, "a version 6 state is 1880 bytes");
        CHECK(h1_state_load(blob6 + 1, 1880u) == 0, "a version 6 state loads, from an odd address");
        for (i = 0; i < (int)H1_OLD_NINST; i++)
            for (a = 0; a < (int)H1_OLD_NALGO; a++)
                for (k = 0; k < 4; k++)
                    ok &= st.knob[i][a][k] == (uint8_t)((i * 7 + a * 3 + k) % 101);
        CHECK(ok, "every algorithm of the fourteen has its knobs");
        CHECK(st.ip[13].algo == 5 && st.ink[13][1] == 77 && st.steps[9][7] == 64 && st.step_part[9][7] == PART(13, 5),
              "the last of the fourteen, its ink and a step's eighth note are where they were");
        ok = st.version == H1_VERSION;
        for (i = (int)H1_OLD_NINST; i < NINST; i++) {
            ok &= st.ip[i].algo == 0 && st.ink[i][0] == insts[i]->ink[0];
            for (a = 0; a < NALGO; a++)
                for (k = 0; k < 4; k++)
                    ok &= st.knob[i][a][k] == h1_knob_default(i, a)[k];
        }
        CHECK(ok, "TILT and SLAB come up as new");
        CHECK(h1_state_load(blob6 + 1, 1879u) != 0, "a version 6 state of the wrong size is refused");

        /* and version 8, the same fourteen with each step note's velocity and layer and the layers after */
        blob6[1 + offsetof(H1Old, version)] = 8;
        memset(blob6 + 1 + offsetof(H1Old, step_vel), 0, sizeof(H1Old) - offsetof(H1Old, step_vel));
        blob6[1 + offsetof(H1Old, step_vel) + 9 * NSNOTE + 7] = 40;
        blob6[1 + offsetof(H1Old, step_lay) + 9 * NSNOTE + 7] = 3;
        blob6[1 + offsetof(H1Old, layer) + 2 * sizeof(Layer)] = OLD_PART(13, 5);
        blob6[1 + offsetof(H1Old, layer) + 2 * sizeof(Layer) + 2] = 61;
        h1_init(44100);
        CHECK(H1_VERSION_8_SIZE == 3160u, "a version 8 state is 3160 bytes");
        CHECK(h1_state_load(blob6 + 1, 3160u) == 0, "a version 8 state loads");
        CHECK(st.step_vel[9][7] == 40, "a step note's velocity is where it was");
        CHECK(st.step_lay[9][7] == 0 && st.layer[2].part == 0, "and the layers it had are emptied (the loop is gone)");
        CHECK(st.knob[13][7][3] == (uint8_t)((13 * 7 + 7 * 3 + 3) % 101) && st.ip[13].algo == 5 && st.steps[9][7] == 64,
              "with the fourteen's knobs and steps");
        ok = st.version == H1_VERSION;
        for (i = (int)H1_OLD_NINST; i < NINST; i++)
            ok &= st.ip[i].algo == 0 && st.knob[i][3][2] == h1_knob_default(i, 3)[2];
        CHECK(ok, "and TILT and SLAB as new");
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
    CHECK(h1_boot_stage() == 2 && are(5, 6, 7, 8), "tap SAVE opens Cartridge Bay and resets nothing");
    tap(H1_BTN_HOME);
    hold(H1_BTN_SAVE, 1300);
    CHECK(are(5, 6, 7, 8), "hold SAVE quick-saves and never factory-resets");
    /* Instrument reset now lives safely in SETTINGS -> SYS ALT K3 (2 CW turns) */
    h1_button(H1_BTN_EDIT, 1); go(20); h1_button(H1_BTN_GLO, 1); go(20);
    h1_button(H1_BTN_GLO, 0); h1_button(H1_BTN_EDIT, 0); go(20);
    h1_encoder(H1_ENC_SELECT, -1); /* Tab 0 -> Tab 4 (SYS) */
    h1_button(H1_BTN_EDIT, 1); go(20);
    h1_encoder(H1_ENC_K3, 1); go(20);
    h1_encoder(H1_ENC_K3, 1); go(20);
    h1_button(H1_BTN_EDIT, 0); go(20);
    tap(H1_BTN_HOME); go(20);
    CHECK(h1_instrument() == 4 && all_as_new(4), "SYS ALT RESET resets every algorithm of current instrument");
    tap(H1_BTN_FX);
    CHECK(knob(0) == 77, "the FX page is the pattern's: an instrument's reset leaves it");
    tap(H1_BTN_HOME);
    to(7, 3);
    CHECK(are(9, 9, 9, 9), "and another instrument is left alone");

    /* (a reset says the algorithm's or the instrument's name and " RESET": it must fit the toast) */
    for (i = 0; i < NINST; i++) {
        if ((int)strlen(insts[i]->name) > longest) longest = (int)strlen(insts[i]->name);
        for (a = 0; a < NALGOS(i); a++)
            if ((int)strlen(insts[i]->algo[a]) > longest) longest = (int)strlen(insts[i]->algo[a]);
    }
    CHECK(longest + 6 < 24, "the longest name and RESET fit the toast");

    /* (a step's notes: tests/pattern.c. The old step grid is only read now, to bring a pattern across) */

    /* ---- Version 10 state layout, v9 migration, ENV, Dual-LFO, MOD ENV, UI ---- */
    {
        static uint8_t blob9[sizeof(H1State) + 8], blob10[sizeof(H1State)];
        static int32_t b32[64];
        const char *tx = 0, *nm = 0;
        int lo = 0, hi = 0;
        Vis vcheck;
        /* v9 -> v10 migration */
        h1_init(44100);
        to(2, 1);
        st.lfo2[2][0] = 6; st.lfo2[2][2] = 77;
        lfo_cfg_set(&st.lfo_cfg[2][0], &st.lfo_cfg[2][1], 1, 2, 12, 45);
        st.env_mod[2][0] = 10; st.env_mod[2][1] = 60; st.env_mod[2][2] = 1; st.env_mod[2][3] = 85;
        memcpy(blob10, h1_state(&size), size);
        CHECK(size == 3552u && H1_VERSION == 11u && H1_VERSION_10_SIZE == 3536u && H1_VERSION_9_SIZE == 3344u,
              "v11 state is 3552 bytes (v10 is 3536, v9 is 3344)");
        h1_init(44100);
        CHECK(h1_state_load(blob10, size) == 0, "v11 state loads");
        CHECK(st.lfo2[2][0] == 6 && st.lfo2[2][2] == 77, "v11 roundtrip keeps LFO 2");
        CHECK(lfo_cfg_mode(st.lfo_cfg[2][0]) == 1 && lfo_cfg_pol(st.lfo_cfg[2][0]) == 2 &&
              lfo_cfg_phase(st.lfo_cfg[2][0], st.lfo_cfg[2][1]) == 12 && lfo_cfg_slew(st.lfo_cfg[2][1]) == 45,
              "v11 roundtrip keeps LFO cfg");
        CHECK(st.env_mod[2][0] == 10 && st.env_mod[2][2] == 1 && st.env_mod[2][3] == 85, "v11 roundtrip keeps MOD ENV");
        /* v10 -> v11 odd-address migration */
        memset(blob9, 0xCC, sizeof blob9);
        memcpy(blob9 + 1, blob10, H1_VERSION_10_SIZE);
        blob9[1 + offsetof(H1State, version)] = 10;
        h1_init(44100);
        CHECK(h1_state_load(blob9 + 1, (uint32_t)H1_VERSION_10_SIZE) == 0, "v10 state loads from odd address");
        CHECK(st.version == H1_VERSION && opt[OPT_MIDI_MODE] == 0 && opt[OPT_LAYOUT] == 0, "v10 migration sets clean v11 defaults");
        memset(blob9, 0xCC, sizeof blob9);
        memcpy(blob9 + 1, blob10, H1_VERSION_9_SIZE);
        blob9[1 + offsetof(H1State, version)] = 9;
        h1_init(44100);
        CHECK(h1_state_load(blob9 + 1, (uint32_t)H1_VERSION_9_SIZE) == 0, "v9 state loads from odd address");
        CHECK(st.version == H1_VERSION && st.lfo2[2][1] == 55 && st.lfo2[2][2] == 0 &&
              st.lfo_cfg[2][0] == 0 && st.env_mod[2][1] == 35 && st.env_mod[2][2] == 0 && st.env_mod[2][3] == 50,
              "v9 migration sets clean LFO2/cfg/MOD ENV defaults");

        /* ENV: 1-block instant attack at ATK=0, clean SUS=0 stage-2 termination, tight DEC/REL */
        h1_init(44100);
        to(5, 0); /* PIP */
        st.ip[5].env[0] = 0; st.ip[5].env[1] = 0; st.ip[5].env[2] = 0; st.ip[5].env[3] = 0;
        go(20);
        h1_key(7, 1);
        h1_render(b32, 32);
        {
            int active = 0;
            f32 ev = 0.0f;
            for (i = 0; i < NVOICE; i++)
                if (voices[i].stage) { active++; ev = voices[i].env; }
            CHECK(active == 1 && ev > 0.8f, "ENV ATK=0 reaches full level on block 0");
        }
        go(100);
        CHECK(h1_voices_active() == 0, "ENV SUS=0 terminates stage 2 cleanly with key still held");
        h1_key(7, 0);
        go(20);

        /* LFO: STEP/DRIFT cold-start active from beat 1, dotted 1/4D continuity, 1-SHOT & KEY SYNC */
        h1_init(44100);
        to(0, 0);
        st.ip[0].lfo[0] = 4; st.ip[0].lfo[1] = 10; st.ip[0].lfo[2] = 100; st.ip[0].lfo[3] = 1;
        h1_render(b32, 32);
        eng_snapshot(&vcheck);
        CHECK(vcheck.lfo != 0.0f, "LFO STEP is non-zero from beat 1");
        /* Dual-LFO + MOD ENV simultaneous modulation */
        st.ip[0].lfo[0] = 6; st.ip[0].lfo[1] = 108; st.ip[0].lfo[2] = 80; st.ip[0].lfo[3] = 1; /* SAW UP 1/4D -> K1 */
        st.lfo2[0][0] = 7; st.lfo2[0][1] = 60; st.lfo2[0][2] = 50; st.lfo2[0][3] = 6;          /* EXP DECAY -> PAN */
        lfo_cfg_set(&st.lfo_cfg[0][2], &st.lfo_cfg[0][3], 2, 1, 0, 20); /* LFO 2: 1-SHOT +UNI */
        st.env_mod[0][0] = 0; st.env_mod[0][1] = 30; st.env_mod[0][2] = 5; st.env_mod[0][3] = 80; /* MOD ENV -> PITCH */
        h1_key(7, 1);
        h1_render(b32, 32);
        {
            f32 mv = 0.0f;
            for (i = 0; i < NVOICE; i++)
                if (voices[i].stage) mv = voices[i].menv;
            CHECK(mv > 0.5f, "MOD ENV retriggers cleanly on note-on");
        }
        go(400);
        h1_key(7, 0);
        go(100);

        /* UI: HOME->LFO1->LFO2->HOME, EDIT+LFO/ENV, HOLD_EDIT suppression, HOLD EDIT+K1..K4, ms/s readouts */
        h1_init(44100);
        go(30);
        tap(H1_BTN_ENV);
        CHECK(h1_page() == PG_ENV, "1x ENV opens ENV");
        h1_control(H1_ENC_K1, &lo, &hi, &nm, &tx);
        CHECK(!strcmp(tx, "0MS"), "PG_ENV ATK=0 reads 0MS");
        h1_control_set(H1_ENC_K2, 0);
        h1_control(H1_ENC_K2, &lo, &hi, &nm, &tx);
        CHECK(!strcmp(tx, "4MS"), "PG_ENV DEC=0 reads 4MS");
        h1_button(H1_BTN_EDIT, 1); go(450); /* past HOLD_EDIT */
        CHECK(h1_page() == PG_ENV, "HOLD_EDIT on PG_ENV does NOT open Track Mix");
        h1_button(H1_BTN_EDIT, 0); go(30);
        tap(H1_BTN_ENV);
        CHECK(h1_page() == PG_ENV, "2x ENV stays on PG_ENV (MOD ENV subview)");
        h1_control(H1_ENC_SELECT, &lo, &hi, &nm, &tx);
        CHECK(!strcmp(tx, "M ENV"), "MOD ENV subview title is M ENV");
        tap(H1_BTN_ENV);
        CHECK(h1_page() == PG_HOME, "3x ENV closes to HOME");

        tap(H1_BTN_LFO);
        CHECK(h1_page() == PG_LFO, "1x LFO opens LFO 1");
        h1_control(H1_ENC_SELECT, &lo, &hi, &nm, &tx);
        CHECK(!strcmp(tx, "LFO 1"), "LFO 1 title is LFO 1");
        h1_button(H1_BTN_EDIT, 1); go(450);
        CHECK(h1_page() == PG_LFO, "HOLD_EDIT on PG_LFO does NOT open Track Mix");
        h1_encoder(H1_ENC_K1, 1); /* MODE -> KEY */
        h1_encoder(H1_ENC_K2, 1); /* POL -> +UNI */
        h1_control(H1_ENC_K1, &lo, &hi, &nm, &tx);
        CHECK(!strcmp(tx, "KEY") && lfo_cfg_mode(st.lfo_cfg[st.inst][0]) == 1, "HOLD EDIT + K1 sets LFO MODE");
        h1_control(H1_ENC_K2, &lo, &hi, &nm, &tx);
        CHECK(!strcmp(tx, "+UNI") && lfo_cfg_pol(st.lfo_cfg[st.inst][0]) == 1, "HOLD EDIT + K2 sets LFO POL");
        h1_button(H1_BTN_EDIT, 0); go(30);
        tap(H1_BTN_LFO);
        h1_control(H1_ENC_SELECT, &lo, &hi, &nm, &tx);
        CHECK(h1_page() == PG_LFO && !strcmp(tx, "LFO 2"), "2x LFO switches to LFO 2");
        tap(H1_BTN_LFO);
        CHECK(h1_page() == PG_HOME, "3x LFO closes to HOME");
        h1_button(H1_BTN_EDIT, 1); tap(H1_BTN_LFO); h1_button(H1_BTN_EDIT, 0);
        h1_control(H1_ENC_SELECT, &lo, &hi, &nm, &tx);
        CHECK(h1_page() == PG_LFO && !strcmp(tx, "LFO 2"), "EDIT + LFO opens LFO 2 directly");
        /* Dotted 1/4D sync (108) continuity across 4-bar boundary */
        h1_init(44100);
        st.glo[0] = 120; /* 2 beats/sec = 192 ticks/sec; 4 bars = 1536 ticks = 8.0s; 1/4D = 144 ticks = 0.75s */
        to(0, 0);
        st.ip[0].lfo[0] = 2; st.ip[0].lfo[1] = 108; st.ip[0].lfo[2] = 100; st.ip[0].lfo[3] = 5;
        h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0);
        go(7900);
        eng_snapshot(&vcheck);
        {
            f32 prev_lfo = vcheck.lfo, max_jump = 0.0f;
            int step_i;
            for (step_i = 0; step_i < 25; step_i++) {
                h1_render(b32, 32);
                h1_render(b32, 32);
                h1_render(b32, 32);
                h1_render(b32, 32);
                h1_render(b32, 32);
                h1_render(b32, 32);
                h1_render(b32, 32);
                h1_render(b32, 32);
                eng_snapshot(&vcheck);
                if (absf(vcheck.lfo - prev_lfo) > max_jump)
                    max_jump = absf(vcheck.lfo - prev_lfo);
                prev_lfo = vcheck.lfo;
            }
            /* Across 8.0s (4-bar boundary), 1/4D (144 ticks) is at phase 1536/144 = 10.667, NOT wrapping! */
            CHECK(max_jump < 0.25f, "1/4D sync stays continuous across 4-bar boundary");
        }
        h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0);
        go(50);

        /* MOD ENV -> K1 (ACID cutoff) & SAVE reset check */
        h1_init(44100);
        to(8, 0); /* ACID */
        st.env_mod[8][0] = 0; st.env_mod[8][1] = 35; st.env_mod[8][2] = 1; st.env_mod[8][3] = 90; /* +80% -> K1 */
        h1_key(5, 1);
        h1_render(b32, 32);
        {
            f32 mv = 0.0f;
            for (i = 0; i < NVOICE; i++)
                if (voices[i].stage) mv = voices[i].menv;
            CHECK(mv > 0.5f, "MOD ENV -> K1 runs on ACID");
        }
        h1_key(5, 0);
        go(100);
        h1_button(H1_BTN_EDIT, 1); go(20); h1_button(H1_BTN_GLO, 1); go(20);
        h1_button(H1_BTN_GLO, 0); h1_button(H1_BTN_EDIT, 0); go(20);
        h1_button(H1_BTN_EDIT, 1); go(20);
        h1_encoder(H1_ENC_K3, 1); go(20);
        h1_encoder(H1_ENC_K3, 1); go(20);
        h1_button(H1_BTN_EDIT, 0); go(20);
        tap(H1_BTN_HOME); go(20);
        CHECK(st.env_mod[8][2] == 0 && st.env_mod[8][3] == 50, "SYS ALT RESET restores MOD ENV defaults");

        tap(H1_BTN_HOME);
    }

    printf("knobs: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
