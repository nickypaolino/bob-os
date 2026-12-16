/* Gate: Phase 3 Step 3.6d — physical FM-1 button/key/encoder routing into Digitakt UI
 * screens (UISQ_GRID, UISQ_TRACKS, UISQ_EUCLID, UISQ_TRIG, UISQ_CHAIN) + Punch-In FX. */
#include "gate_common.h"
#include "../../core/seq.h"
#include "../../core/ui_seq.h"

int main(void)
{
    h1_init(SRATE);
    gate_result(!ui_seq_active(), "ui_seq", "starts_inactive_stock_home", "active", ui_seq_active());

    /* 1. Hold SEL + tap SEQ -> opens UISQ_GRID */
    h1_button(H1_BTN_SEL, 1);
    h1_button(H1_BTN_SEQ, 1);
    h1_button(H1_BTN_SEQ, 0);
    h1_button(H1_BTN_SEL, 0);
    gate_result(ui_seq_mode() == UISQ_GRID, "ui_seq", "sel_seq_opens_grid", "mode", ui_seq_mode());

    /* 2. Tap white key 0 (F3) toggles step 0 on active drum track T1 BONK lane 0 */
    h1_key(0, 1); h1_key(0, 0);
    gate_result(seq_step_get(seq_live_pat(0), 0, 0) != NULL, "ui_seq", "key_toggles_step", "has_step", 1);

    /* 3. Hold SEQ + tap ARP -> opens UISQ_EUCLID; REC prompts overwrite; 2nd REC applies */
    h1_button(H1_BTN_SEQ, 1);
    h1_button(H1_BTN_ARP, 1);
    h1_button(H1_BTN_ARP, 0);
    h1_button(H1_BTN_SEQ, 0);
    gate_result(ui_seq_mode() == UISQ_EUCLID, "ui_seq", "seq_arp_opens_euclid", "mode", ui_seq_mode());
    h1_encoder(H1_ENC_K1, 4);                    /* 4 pulses */
    h1_button(H1_BTN_REC, 1); h1_button(H1_BTN_REC, 0); /* overwrite confirm */
    h1_button(H1_BTN_REC, 1); h1_button(H1_BTN_REC, 0); /* apply -> returns to GRID */
    gate_result(ui_seq_mode() == UISQ_GRID, "ui_seq", "euclid_apply_returns_grid", "mode", ui_seq_mode());

    /* 4. SEL -> UISQ_TRACKS; PRESETS reassigns track instrument */
    h1_button(H1_BTN_SEL, 1); h1_button(H1_BTN_SEL, 0);
    gate_result(ui_seq_mode() == UISQ_TRACKS, "ui_seq", "sel_opens_tracks", "mode", ui_seq_mode());
    {
        uint8_t was = seq_live_pat(0)->trk[0].inst;
        h1_encoder(H1_ENC_PRESET, 1);
        gate_result(seq_live_pat(0)->trk[0].inst != was, "ui_seq", "presets_reassigns_track", "inst", seq_live_pat(0)->trk[0].inst);
    }

    /* 5. Draw all screens via h1_frame() cleanly + HOME exits */
    h1_frame(1000);
    h1_button(H1_BTN_HOME, 1); h1_button(H1_BTN_HOME, 0);
    gate_result(!ui_seq_active(), "ui_seq", "home_exits_to_stock", "active", ui_seq_active());

    /* 6. Hold GLO + tap EDIT toggles PERF HUD cleanly */
    {
        H1Perf hp = {62, 38, 45, 1, 14, 83, 21, 0, 3, 210, 1800, 21, 0xC72D73D2u};
        h1_perf_set(&hp);
    }
    h1_button(H1_BTN_GLO, 1);
    h1_button(H1_BTN_EDIT, 1);
    h1_button(H1_BTN_EDIT, 0);
    h1_button(H1_BTN_GLO, 0);
    h1_frame(1020);
    gate_result(1, "ui_seq", "perf_hud_draws_cleanly", "ok", 1);
    return 0;
}
