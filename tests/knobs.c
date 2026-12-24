/* BOB-OS V08 knob, track strip, State v12 persistence, and GLO -> RST verification.
 * Run by tests/run_tests.sh: the core alone, its panel worked as a hand would. */
#define _POSIX_C_SOURCE 200809L
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/internal.h"
#include "../core/drums.h"
#include "../core/seq.h"
#include "../core/h1.h"

static uint32_t ms;
static int fails, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)

static void go(int msec)
{
    static int32_t out[512];
    int blocks = msec * 441 / 2560 + 1, i;
    for (i = 0; i < blocks; i++) {
        h1_render(out, 256);
        if (i % 3 == 0)
            h1_frame(ms += 17);
    }
}
static void tap(int b) { h1_button(b, 1); go(40); h1_button(b, 0); go(40); }
static void hold(int b, int msec) { h1_button(b, 1); go(msec); h1_button(b, 0); go(40); }

static int knob(int k) { return h1_control(H1_ENC_K1 + k, 0, 0, 0, 0); }
static void set4(int a, int b, int c, int d)
{
    h1_control_set(H1_ENC_K1, a);
    h1_control_set(H1_ENC_K2, b);
    h1_control_set(H1_ENC_K3, c);
    h1_control_set(H1_ENC_K4, d);
}
static int are(int a, int b, int c, int d) { return knob(0) == a && knob(1) == b && knob(2) == c && knob(3) == d; }
static int as_new(void)
{
    int in = h1_instrument(), a = h1_algorithm();
    const uint8_t *d = insts[in]->def.knob0;
    if (DR_IS(in)) {                             /* (a free knob is another page's: DEC, TYPE, DRIVE, CUTOFF) */
        const DrumAlgo *q = dr_algo(in, a);
        int k, v[4];
        for (k = 0; k < 4; k++) {
            int s = h1_src_amp(in, a, k);
            v[k] = s == 3 ? q->drv : s == DR_AMP_TYPE ? q->type : q->k[k].def;
        }
        return are(v[0], v[1], v[2], v[3]);
    }
    if (in == MACH_DT_SMP) return are(d[0], 24, 30, d[3]);   /* a wave: DETUNE and SUB */
    return are(d[0], d[1], d[2], d[3]);
}
static void to(int inst, int algo)
{
    h1_button(H1_BTN_EDIT, 1);
    h1_control_set(H1_ENC_PRESET, inst);
    h1_button(H1_BTN_EDIT, 0);
    h1_control_set(H1_ENC_ALGO, algo);
}

int main(void)
{
    static uint8_t blob[sizeof(H1State)];
    uint32_t size = 0;
    int i, a, longest = 0;

    h1_init(44100);
    go(100);

    /* ---- Every V08 machine loads with its default TrackStrip src[0..3] ---- */
    { SeqPat *p = seq_edit_pat(0); seq_track_set_inst(p, 7, MACH_KICK, 0); seq_commit_pat(0); }    /* (one JUNO a pattern) */
    for (i = 0; i < NINST; i++) {
        to(i, 0);
        if (!as_new()) printf("  %s: %d %d %d %d\n", insts[h1_instrument()]->name, seq_live_pat(0)->trk[st.active_trk].strip.src[0], seq_live_pat(0)->trk[st.active_trk].strip.src[1], seq_live_pat(0)->trk[st.active_trk].strip.src[2], seq_live_pat(0)->trk[st.active_trk].strip.src[3]);
        CHECK(as_new(), "a new machine starts on its default home knobs");
    }

    /* ---- Digitakt track model: scrolling ALGO/SAMPLE preserves track strip knobs ---- */
    to(MACH_BASS_303, 0);
    set4(11, 22, 33, 44);
    h1_encoder(H1_ENC_ALGO, 1);
    go(60);
    CHECK(are(11, 22, 33, 44), "scrolling the 303's variant preserves active track strip knobs");
    h1_midi(0xB0, 21, 127);                      /* CC 21: K2 */
    CHECK(are(11, 100, 33, 44), "MIDI CC 21 updates K2 on the active track");

    /* ---- State v12 save & load round-trip ---- */
    to(MACH_CLAP, 2);
    set4(91, 82, 73, 64);
    memcpy(blob, h1_state(&size), sizeof blob);
    CHECK(size == sizeof(H1State), "the state is one H1State");
    h1_init(44100);
    CHECK(h1_state_load(blob, size) == 0, "State v12 loads cleanly");
    CHECK(h1_instrument() == MACH_CLAP && h1_algorithm() == 2 && are(91, 82, 73, 64),
          "machine, algo, and track knobs persist across State v12 load");

    /* ---- Legacy sizes & mismatched versions refused cleanly ---- */
    CHECK(H1_VERSION_5_SIZE == 920u, "a version 5 state is 920 bytes");
    CHECK(H1_VERSION_6_SIZE == 1880u, "a version 6 state is 1880 bytes");
    CHECK(H1_VERSION_8_SIZE == 3160u, "a version 8 state is 3160 bytes");
    CHECK(H1_VERSION_10_SIZE == 3344u, "a version 10 state is 3344 bytes");
    CHECK(H1_VERSION_11_SIZE == 1040u, "a version 11 state is 1040 bytes");
    CHECK(h1_state_load(blob, size - 1u) != 0, "wrong size is refused");
    {
        uint8_t bad[sizeof(H1State)];
        memcpy(bad, blob, sizeof bad);
        bad[offsetof(H1State, version)] = 99;
        CHECK(h1_state_load(bad, size) != 0, "unknown version is refused");
    }

    /* ---- GLO -> RST: TRK / PAT / ALL (SAVE tap blocked on ALL; 3s SAVE hold wipes ALL) ---- */
    h1_init(44100);
    go(100);
    to(MACH_BASS_303, 2);
    set4(5, 6, 7, 8);
    tap(H1_BTN_SAVE);
    tap(H1_BTN_HOME);
    CHECK(are(5, 6, 7, 8), "a tap of SAVE resets nothing");
    hold(H1_BTN_SAVE, 5000);
    tap(H1_BTN_HOME);
    CHECK(are(5, 6, 7, 8), "holding SAVE 5s from HOME resets nothing (B8 / L11)");

    /* GLO -> RST -> TRK + SAVE resets active track strip to machine defaults */
    {
        int g;
        for (g = 0; g < 5; g++) tap(H1_BTN_GLO); /* SYS -> PLAY -> MIDI -> SET -> RST */
        h1_encoder(H1_ENC_K1, 1);                /* TRK */
        tap(H1_BTN_SAVE);
        tap(H1_BTN_HOME);
    }
    CHECK(as_new() && h1_algorithm() == 2, "RESET TRK + SAVE restores active track knobs to defaults");

    /* GLO -> RST -> ALL requires 3.0 s SAVE hold */
    set4(15, 25, 35, 45);
    {
        int g;
        for (g = 0; g < 5; g++) tap(H1_BTN_GLO);
        h1_encoder(H1_ENC_K1, 3);                /* ALL */
        tap(H1_BTN_SAVE);
        CHECK(!as_new(), "RESET ALL: quick SAVE tap is blocked");
        h1_button(H1_BTN_SAVE, 1); go(2000); h1_button(H1_BTN_SAVE, 0); go(60);
        CHECK(!as_new(), "RESET ALL: 2s SAVE hold is blocked");
        h1_button(H1_BTN_SAVE, 1); go(3200); h1_button(H1_BTN_SAVE, 0); go(60);
        tap(H1_BTN_HOME);
    }
    CHECK(h1_instrument() == MACH_KICK && as_new(), "RESET ALL + 3s SAVE hold restores factory state");

    /* Every machine name and every algorithm/sample name fits the toast */
    for (i = 0; i < NINST; i++) {
        if ((int)strlen(insts[i]->name) > longest) longest = (int)strlen(insts[i]->name);
        for (a = 0; a < NALGOS(i); a++) {
            const char *an = h1_algo_name(i, a);
            if ((int)strlen(an) > longest) longest = (int)strlen(an);
        }
    }
    CHECK(longest + 6 < 24, "the longest machine/sample name and RESET fit the toast");

    printf("knobs: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
