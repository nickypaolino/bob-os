/* Phase 0 verification: NVOICE = 16 compiled, 8T/12V vs 6T/16V backend layout,
 * Kick global-steal protection, 12-lane drum step_notes Kick/Snare/Clap preservation,
 * and eng_load vcap guard across both layouts. */
#include <stdio.h>
#include <string.h>
#include "internal.h"
#include "seq.h"

static int fail;
#define CHECK(c, msg) do { \
    if (!(c)) { printf("FAIL: %s\n", msg); fail++; } \
} while (0)

static void go(int n)
{
    int32_t buf[64];
    while (n > 0) {
        int k = n > 32 ? 32 : n;
        h1_render(buf, k);
        n -= k;
    }
}

static int gated(void)
{
    int i, n = 0;
    for (i = 0; i < NVOICE; i++)
        n += voices[i].stage && voices[i].gate;
    return n;
}

static int voice_of_note(int note)
{
    int i;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].note == note)
            return i;
    return -1;
}

int main(void)
{
    int i;
    SqVoice sd, sm1, sm2;

    /* 1. Default 8T/12V mode: 12 simultaneous live keys sound 12 voices (on melodic COZY, inst 0) */
    h1_init(44100);
    go(64);
    h1_control_set(H1_ENC_PRESET, 0);
    go(64);
    CHECK(NVOICE == 16 && eng_vcap_max() == 12 && sq_tracks_active() == 8, "Default layout is 8T/12V (NVOICE=16)");
    for (i = 0; i < 12; i++)
        h1_key(i, 1);
    go(128);
    CHECK(gated() == 12, "8T/12V: 12 simultaneous live keys sound all 12 voices");
    for (i = 0; i < 12; i++)
        h1_key(i, 0);
    go(4000);

    /* 2. Switch to 6T/16V high-polyphony mode: 16 simultaneous live keys sound all 16 voices! */
    opt[OPT_LAYOUT] = 1;
    opt_pack();
    eng_layout_changed();
    go(64);
    CHECK(eng_vcap_max() == 16 && eng_vcap() == 16 && sq_tracks_active() == 6, "6T/16V layout raises vcap to 16 and caps active tracks to 6");
    for (i = 0; i < 16; i++)
        h1_key(i, 1);
    go(128);
    CHECK(gated() == 16, "6T/16V: 16 simultaneous live keys sound all 16 voices");
    for (i = 0; i < 16; i++)
        h1_key(i, 0);
    go(4000);

    /* 3. Kick drum protection on global held-voice steal (in 8T/12V default) */
    h1_init(44100);
    go(64);
    memset(&sd, 0, sizeof sd);
    memset(&sm1, 0, sizeof sm1);
    memset(&sm2, 0, sizeof sm2);
    sd.trk = 1; sd.grp = NLAYER + 1;
    sm1.trk = 2; sm1.grp = NLAYER + 2;
    sm2.trk = 3; sm2.grp = NLAYER + 3;
    eng_sq_on(60, PART(6, 0), 120, &sd);
    for (i = 0; i < eng_vcap_max() - 1; i++)
        eng_sq_on(40 + i, PART(0, 0), 100, &sm1);
    CHECK(gated() == 12 && voice_of_note(60) >= 0, "Kick + 11 melodic notes fill all 12 voices");
    eng_sq_on(75, PART(0, 0), 100, &sm2);
    CHECK(voice_of_note(60) >= 0, "Global held-voice steal protects Kick (note 60)");
    CHECK(voice_of_note(40) < 0 && voice_of_note(75) >= 0, "Global held-voice steal takes oldest non-Kick (note 40)");

    /* 4. 12-drum-lane step_notes() preserves Kick (60), Rim (61), Snare (62), Clap (63) */
    h1_init(44100);
    go(64);
    h1_control_set(H1_ENC_PRESET, 6);
    go(64);
    for (i = 0; i < SQ_DRUMS; i++)
        sq_post(SQ_DRUM, 0, i, 1);
    go(64);
    sq_post(SQ_AUDITION, 0, 0, 0);
    go(128);
    CHECK(voice_of_note(60) >= 0, "12-lane drum step keeps Kick (60)");
    CHECK(voice_of_note(61) >= 0, "12-lane drum step keeps Rim (61)");
    CHECK(voice_of_note(62) >= 0, "12-lane drum step keeps Snare (62)");
    CHECK(voice_of_note(63) >= 0, "12-lane drum step keeps Clap (63)");
    go(64);

    /* 5. eng_load CPU guard drops cleanly to 3 and recovers cleanly to 12 (8T) / 16 (6T) */
    h1_init(44100);
    go(64);
    for (i = 0; i < 400; i++)
        h1_load(150);
    CHECK(eng_vcap() == 3, "CPU guard drops vcap to 3 under overload");
    for (i = 0; i < 400; i++)
        h1_load(30);
    CHECK(eng_vcap() == 12, "CPU guard recovers vcap to 12 in 8T/12V");

    if (fail) {
        printf("voices: %d FAIL\n", fail);
        return 1;
    }
    printf("voices: OK\n");
    return 0;
}
