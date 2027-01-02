/* BOB-OS V08 UX Build 1 + 1b Regression Gate:
 *   Build 1 (core/ui.c:1316): SEQ hold missing braces fix (UX_FINAL_SPEC_V08.md §15)
 *   Build 1b (core/ui_seq.c:2634 + core/ui.c:1046): away==1 SEQ down no longer sets btn_fired=1
 *     or jumps immediately to GRID before holds() can fire TB-3PO at 380 ms; short SEQ tap (<380 ms)
 *     while away==1 still returns cleanly to UISQ_GRID + PG_HOME.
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

static void hold_seq_release_ex(uint32_t hold_ms, int expect_page, int expect_mode, int expect_away, const char *label)
{
    h1_button(H1_BTN_SEQ, 1);
    step_ms(hold_ms);
    CHECK(ui_page() == expect_page && ui_seq_mode() == expect_mode && (ui_seq_away() != 0) == (expect_away != 0), label);
    h1_button(H1_BTN_SEQ, 0);
    step_ms(48u);
    CHECK(ui_page() == expect_page && ui_seq_mode() == expect_mode && (ui_seq_away() != 0) == (expect_away != 0), label);
}

static void hold_seq_release(uint32_t hold_ms, int expect_page, int expect_mode, const char *label)
{
    hold_seq_release_ex(hold_ms, expect_page, expect_mode, 0, label);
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

    /* 6. Bass track T5 on PG_FLTR (UISQ_NONE): Hold SEQ 450 ms opens TB-3PO and clears page to PG_HOME */
    tap_key(BK[4]);
    CHECK(st.active_trk == 4u && seq_live_pat(0)->trk[4].inst == MACH_BASS, "BK5 selects bass T5");
    tap_btn(H1_BTN_ENV);
    CHECK(ui_page() == PG_FLTR && ui_seq_mode() == UISQ_NONE, "Bass T5 enters PG_FLTR");
    hold_seq_release(450u, PG_HOME, UISQ_TB3PO, "Bass T5: Hold SEQ 450ms opens UISQ_TB3PO + clears page to PG_HOME");

    /* 7. Hold SEQ 450 ms while on TB-3PO toggles cleanly back to UISQ_GRID with PG_HOME */
    hold_seq_release(450u, PG_HOME, UISQ_GRID, "Bass T5: Hold SEQ 450ms on TB-3PO returns to UISQ_GRID + PG_HOME");

    /* ---- Build 1b: SEL / away == 1 SEQ Hold & Short-Tap Repro Matrix ---- */

    /* 8. Exact Nick FM-1 repro: Bass T5 -> SEQ (GRID) -> SEL (TRACKS) -> SEL (PG_KEYS, away==1) -> Hold SEQ 450ms */
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && !ui_seq_away(), "8: entered SEQ GRID on T5");
    tap_btn(H1_BTN_SEL);
    CHECK(ui_seq_mode() == UISQ_TRACKS && !ui_seq_away(), "8: SEL opens TRACKS");
    tap_btn(H1_BTN_SEL);
    CHECK(ui_page() == PG_KEYS && ui_seq_away(), "8: 2nd SEL opens PG_KEYS with away==1");
    hold_seq_release_ex(450u, PG_HOME, UISQ_TB3PO, 0,
                        "8 (Nick repro): Bass T5 PG_KEYS (away==1) Hold SEQ 450ms opens UISQ_TB3PO");

    /* 9. Bass T5 -> HOME -> SEL (TRACKS, away==0) -> ENV (PG_FLTR, away==1) -> Hold SEQ 450ms -> TB-3PO */
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_SEL);
    CHECK(ui_seq_mode() == UISQ_TRACKS && !ui_seq_away(), "9: HOME -> SEL opens TRACKS");
    tap_btn(H1_BTN_ENV);
    CHECK(ui_page() == PG_FLTR && ui_seq_away(), "9: SEL -> ENV enters PG_FLTR with away==1");
    hold_seq_release_ex(450u, PG_HOME, UISQ_TB3PO, 0,
                        "9: Bass T5 SEL -> PG_FLTR (away==1) Hold SEQ 450ms opens UISQ_TB3PO");

    /* 10. Bass T5 -> SEQ -> SEL -> ENV (PG_FLTR, away==1) -> Hold SEQ 450ms -> TB-3PO */
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_SEQ);
    tap_btn(H1_BTN_SEL);
    tap_btn(H1_BTN_ENV);
    CHECK(ui_page() == PG_FLTR && ui_seq_away(), "10: SEQ -> SEL -> ENV enters PG_FLTR with away==1");
    hold_seq_release_ex(450u, PG_HOME, UISQ_TB3PO, 0,
                        "10: Bass T5 SEQ -> SEL -> PG_FLTR (away==1) Hold SEQ 450ms opens UISQ_TB3PO");

    /* 11. Bass T5 directly on SEL (TRACKS, away==0) -> Hold SEQ 450ms -> TB-3PO */
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_SEL);
    CHECK(ui_seq_mode() == UISQ_TRACKS && !ui_seq_away(), "11: on SEL TRACKS (away==0)");
    hold_seq_release_ex(450u, PG_HOME, UISQ_TB3PO, 0,
                        "11: Bass T5 directly on SEL (away==0) Hold SEQ 450ms opens UISQ_TB3PO");

    /* 12. Bass T5 away==1 on PG_LFO and PG_ECHO -> Hold SEQ 450ms -> TB-3PO */
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_SEQ);
    tap_btn(H1_BTN_LFO);
    CHECK(ui_page() == PG_LFO && ui_seq_away(), "12: SEQ -> LFO enters PG_LFO with away==1");
    hold_seq_release_ex(450u, PG_HOME, UISQ_TB3PO, 0,
                        "12: Bass T5 PG_LFO (away==1) Hold SEQ 450ms opens UISQ_TB3PO");
    tap_btn(H1_BTN_FX); /* PUMP */
    tap_btn(H1_BTN_FX); /* MASTER */
    tap_btn(H1_BTN_FX); /* SPACE (away==1) */
    tap_btn(H1_BTN_FX); /* MFLT (away==1) */
    tap_btn(H1_BTN_FX); /* ECHO (away==1) */
    CHECK(ui_page() == PG_ECHO && ui_seq_away(), "12b: FX cycle from SEQ enters PG_ECHO with away==1");
    hold_seq_release_ex(450u, PG_HOME, UISQ_TB3PO, 0,
                        "12b: Bass T5 PG_ECHO (away==1) Hold SEQ 450ms opens UISQ_TB3PO");

    /* 13. Short tap SEQ (<380 ms) while away==1 (PG_KEYS and PG_FLTR) returns cleanly to UISQ_GRID + PG_HOME */
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_SEQ);
    tap_btn(H1_BTN_SEL);
    tap_btn(H1_BTN_SEL);
    CHECK(ui_page() == PG_KEYS && ui_seq_away(), "13a: PG_KEYS with away==1");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && !ui_seq_away() && ui_page() == PG_HOME,
          "13a: Short tap SEQ from PG_KEYS (away==1) returns to UISQ_GRID + PG_HOME");

    tap_btn(H1_BTN_ENV);
    CHECK(ui_page() == PG_FLTR && ui_seq_away(), "13b: PG_FLTR with away==1");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && !ui_seq_away() && ui_page() == PG_HOME,
          "13b: Short tap SEQ from PG_FLTR (away==1) returns to UISQ_GRID + PG_HOME");

    /* 14. Drum T1 -> SEQ -> SEL -> SEL (PG_KEYS, away==1) -> Hold SEQ 450ms stays on PG_KEYS (never HOME/GRID) */
    tap_btn(H1_BTN_HOME);
    tap_key(BK[0]);
    CHECK(st.active_trk == 0u && seq_live_pat(0)->trk[0].inst != MACH_BASS, "14: selected drum T1");
    tap_btn(H1_BTN_SEQ);
    tap_btn(H1_BTN_SEL);
    tap_btn(H1_BTN_SEL);
    CHECK(ui_page() == PG_KEYS && ui_seq_away(), "14: Drum T1 PG_KEYS with away==1");
    hold_seq_release_ex(450u, PG_KEYS, UISQ_GRID, 1,
                        "14: Drum T1 PG_KEYS (away==1) Hold SEQ 450ms stays on PG_KEYS");

    /* 15. Drum T1 -> SEQ -> ENV (PG_FLTR, away==1) -> Hold SEQ 450ms stays on PG_FLTR */
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_SEQ);
    tap_btn(H1_BTN_ENV);
    CHECK(ui_page() == PG_FLTR && ui_seq_away(), "15: Drum T1 PG_FLTR with away==1");
    hold_seq_release_ex(450u, PG_FLTR, UISQ_GRID, 1,
                        "15: Drum T1 PG_FLTR (away==1) Hold SEQ 450ms stays on PG_FLTR");

    /* 16. Drum T1 directly on SEL (TRACKS, away==0) -> Hold SEQ 450ms stays on TRACKS */
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_SEL);
    CHECK(ui_seq_mode() == UISQ_TRACKS && !ui_seq_away(), "16: Drum T1 on SEL TRACKS");
    hold_seq_release_ex(450u, PG_HOME, UISQ_TRACKS, 0,
                        "16: Drum T1 on SEL TRACKS Hold SEQ 450ms stays on TRACKS");

    printf("v08_ux_b1: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
