/* BOB-OS V08 UX Build 1 Regression Gate: core/ui.c:1316 SEQ Hold Missing Braces Fix
 *   Verifies UX_FINAL_SPEC_V08.md §15:
 *   1. On a non-bass (drum) track while on PG_FLTR, PG_ENV, PG_LFO, PG_SPACE, PG_MFLT, PG_ECHO,
 *      holding SEQ >= 380 ms (450 ms) and releasing NEVER jumps to PG_HOME (page stays intact).
 *   2. Short-tapping SEQ (< 380 ms) on a non-bass track from PG_FLTR still opens UISQ_GRID -> PG_HOME.
 *   3. On a bass track (MACH_BASS) while on PG_FLTR, holding SEQ >= 380 ms opens TB-3PO (UISQ_TB3PO)
 *      and clears ui_page() to PG_HOME cleanly, remaining on TB-3PO after release.
 */
#include <stdint.h>
#include <stdio.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"

static int pass_n, fail_n;
#define CHECK(cond, msg) do { \
    if (cond) { pass_n++; } \
    else { fail_n++; fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); } \
} while (0)

static const uint8_t BK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};

static uint32_t sim_ms = 100u;
static int32_t abuf[256 * 2];

static void step_ms(uint32_t dt)
{
    uint32_t end = sim_ms + dt;
    while (sim_ms < end) {
        h1_render(abuf, 256);
        sim_ms += 16u;
        h1_frame(sim_ms);
    }
}

static void tap_btn(int b)
{
    h1_button(b, 1);
    step_ms(32u);
    h1_button(b, 0);
    step_ms(32u);
}

static void tap_key(int k)
{
    h1_key(k, 1);
    step_ms(32u);
    h1_key(k, 0);
    step_ms(32u);
}

static void hold_seq_release(uint32_t hold_ms, int expect_page, int expect_mode, const char *label)
{
    h1_button(H1_BTN_SEQ, 1);
    step_ms(hold_ms);
    CHECK(ui_page() == expect_page && ui_seq_mode() == expect_mode, label);
    h1_button(H1_BTN_SEQ, 0);
    step_ms(48u);
    CHECK(ui_page() == expect_page && ui_seq_mode() == expect_mode, label);
}

int main(void)
{
    h1_init(44100);
    step_ms(64u);

    /* Sanity: Track 1 (index 0) is drum (non-bass), Track 5 (index 4) is MACH_BASS */
    CHECK(st.active_trk == 0u, "initial active track is T1");
    CHECK(seq_live_pat(0)->trk[0].inst != MACH_BASS, "T1 is non-bass drum track");
    CHECK(seq_live_pat(0)->trk[4].inst == MACH_BASS, "T5 is MACH_BASS track");
    CHECK(ui_page() == PG_HOME && ui_seq_mode() == UISQ_NONE, "starts on HOME outside SEQ");

    /* 1. Drum track T1 on PG_FLTR (FILTER): Hold SEQ 450 ms must keep PG_FLTR */
    tap_btn(H1_BTN_ENV);
    CHECK(ui_page() == PG_FLTR && ui_seq_mode() == UISQ_NONE, "ENV tap enters PG_FLTR");
    hold_seq_release(450u, PG_FLTR, UISQ_NONE, "Drum T1: Hold SEQ 450ms stays on PG_FLTR");

    /* 2. Drum track T1 on PG_ENV (AMP): Hold SEQ 450 ms must keep PG_ENV */
    tap_btn(H1_BTN_ENV);
    CHECK(ui_page() == PG_ENV && ui_seq_mode() == UISQ_NONE, "2nd ENV tap enters PG_ENV (AMP)");
    hold_seq_release(450u, PG_ENV, UISQ_NONE, "Drum T1: Hold SEQ 450ms stays on PG_ENV");

    /* 3. Drum track T1 on PG_LFO: Hold SEQ 450 ms must keep PG_LFO */
    tap_btn(H1_BTN_LFO);
    CHECK(ui_page() == PG_LFO && ui_seq_mode() == UISQ_NONE, "LFO tap enters PG_LFO");
    hold_seq_release(450u, PG_LFO, UISQ_NONE, "Drum T1: Hold SEQ 450ms stays on PG_LFO");

    /* 4. Drum track T1 on PG_SPACE, PG_MFLT, PG_ECHO: Hold SEQ 450 ms must keep each FX page */
    tap_btn(H1_BTN_HOME);
    CHECK(ui_page() == PG_HOME && ui_seq_mode() == UISQ_NONE, "HOME returns to PG_HOME");
    tap_btn(H1_BTN_FX); /* PUMP */
    tap_btn(H1_BTN_FX); /* MASTER */
    tap_btn(H1_BTN_FX); /* SPACE */
    CHECK(ui_page() == PG_SPACE && ui_seq_mode() == UISQ_NONE, "FX x3 enters PG_SPACE");
    hold_seq_release(450u, PG_SPACE, UISQ_NONE, "Drum T1: Hold SEQ 450ms stays on PG_SPACE");

    tap_btn(H1_BTN_FX); /* MFLT */
    CHECK(ui_page() == PG_MFLT && ui_seq_mode() == UISQ_NONE, "FX x4 enters PG_MFLT");
    hold_seq_release(450u, PG_MFLT, UISQ_NONE, "Drum T1: Hold SEQ 450ms stays on PG_MFLT");

    tap_btn(H1_BTN_FX); /* ECHO */
    CHECK(ui_page() == PG_ECHO && ui_seq_mode() == UISQ_NONE, "FX x5 enters PG_ECHO");
    hold_seq_release(450u, PG_ECHO, UISQ_NONE, "Drum T1: Hold SEQ 450ms stays on PG_ECHO");

    /* 5. Short SEQ tap (< 380 ms) on drum T1 from PG_FLTR still enters UISQ_GRID -> PG_HOME */
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_ENV);
    CHECK(ui_page() == PG_FLTR, "re-entered PG_FLTR on drum T1");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_page() == PG_HOME, "Short SEQ tap from PG_FLTR enters UISQ_GRID + PG_HOME");
    tap_btn(H1_BTN_HOME);
    CHECK(ui_seq_mode() == UISQ_NONE && ui_page() == PG_HOME, "HOME exits SEQ cleanly");

    /* 6. Bass track T5 on PG_FLTR: Hold SEQ 450 ms MUST open TB-3PO and clear page to PG_HOME */
    tap_key(BK[4]);
    CHECK(st.active_trk == 4u && seq_live_pat(0)->trk[4].inst == MACH_BASS, "BK5 selects bass T5");
    tap_btn(H1_BTN_ENV);
    CHECK(ui_page() == PG_FLTR && ui_seq_mode() == UISQ_NONE, "Bass T5 enters PG_FLTR");
    hold_seq_release(450u, PG_HOME, UISQ_TB3PO, "Bass T5: Hold SEQ 450ms opens UISQ_TB3PO + clears page to PG_HOME");
    CHECK(!ui_seq_away(), "Bass T5: TB-3PO is active (not away)");

    /* 7. Hold SEQ 450 ms while on TB-3PO toggles cleanly back to UISQ_GRID with PG_HOME */
    hold_seq_release(450u, PG_HOME, UISQ_GRID, "Bass T5: Hold SEQ 450ms on TB-3PO returns to UISQ_GRID + PG_HOME");

    printf("v08_ux_b1: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
