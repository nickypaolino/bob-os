/* BOB-OS V08 Gate 3: Digitakt [TRK 1..8] Keybed, BK11 CHROMATIC, 4-Tier Additive LEDs,
 * FLTR | AMP (ENV 2-pill), LFO, & 240x240 Monochrome Elektron OLED PPM Proof Generator. */
#include <stdio.h>
#include <string.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"

static int pass_n, fail_n;
#define CHECK(cond, msg) do { \
    if (cond) { pass_n++; } \
    else { fail_n++; fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); } \
} while (0)

static const uint8_t WKEY[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const uint8_t BK[11]   = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};

static uint32_t ms = 100;
static int32_t abuf[256 * 2];

static void step_ms(uint32_t dt)
{
    uint32_t end = ms + dt;
    while (ms < end) {
        h1_render(abuf, 256);
        ms += 16;
        h1_frame(ms);
    }
}
static void tap_btn(int b) { h1_button(b, 1); step_ms(32); h1_button(b, 0); step_ms(32); }
static void tap_key(int k) { h1_key(k, 1); step_ms(32); h1_key(k, 0); step_ms(32); }

static void dump_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    const uint8_t *fb = h1_framebuffer();
    const uint16_t *pal = h1_palette();
    int i;
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", H1_W, H1_H);
    for (i = 0; i < H1_W * H1_H; i++) {
        uint16_t c = pal[fb[i]];
        uint8_t rgb[3] = {
            (uint8_t)((c >> 11) * 255 / 31),
            (uint8_t)(((c >> 5) & 63) * 255 / 63),
            (uint8_t)((c & 31) * 255 / 31)
        };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *outdir = argc > 1 ? argv[1] : 0;
    char path[256];

    h1_init(44100);
    step_ms(64);

    /* 0. Verify pure black background palette (pal[0] == 0x0000) */
    CHECK(h1_palette()[0] == 0x0000u, "pal[0] == 0x0000 pure OLED black");

    /* Dump HOME DT-SMP ADPCM OLED proof (trigger T1 kick so playhead & telemetry flash!) */
    h1_key(7, 1); step_ms(32);
    if (outdir) { snprintf(path, sizeof path, "%s/v08_home_dtsmp.ppm", outdir); dump_ppm(path); }
    h1_key(7, 0); step_ms(48);

    /* 1. Enter SEQ GRID via SEQ tap, verify BK1..BK8 select/audition/mute/clear */
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "SEQ opens UISQ_GRID");

    /* Put steps on T1 (W1, W5, W9, W13) */
    tap_key(WKEY[0]); tap_key(WKEY[4]); tap_key(WKEY[8]); tap_key(WKEY[12]);
    CHECK(seq_step_get(seq_live_pat(0), 0, 0) != 0 && seq_step_get(seq_live_pat(0), 0, 4) != 0,
          "W1..W16 toggle steps on T1");

    /* Tap BK5 -> switches to T5 (SCW 303SW) */
    tap_key(BK[4]);
    CHECK(ui_seq_trk() == 4 && st.active_trk == 4, "BK5 selects T5 directly on SEQ GRID");

    /* Hold EDIT + BK5 -> instant Track 5 Mute / Unmute */
    h1_button(H1_BTN_EDIT, 1); step_ms(32);
    tap_key(BK[4]);
    h1_button(H1_BTN_EDIT, 0); step_ms(32);
    CHECK(seq_live_pat(0)->trk[4].mute == 1u, "Hold EDIT + BK5 mutes T5");
    h1_button(H1_BTN_EDIT, 1); step_ms(32);
    tap_key(BK[4]);
    h1_button(H1_BTN_EDIT, 0); step_ms(32);
    CHECK(seq_live_pat(0)->trk[4].mute == 0u, "Hold EDIT + BK5 unmutes T5");

    /* Hold REC + BK1 -> clears T1 steps, re-tap while holding REC restores T1! */
    h1_button(H1_BTN_REC, 1); step_ms(32);
    tap_key(BK[0]);
    CHECK(seq_step_get(seq_live_pat(0), 0, 0) == 0, "Hold REC + BK1 clears T1 trigs");
    tap_key(BK[0]);
    h1_button(H1_BTN_REC, 0); step_ms(32);
    CHECK(seq_step_get(seq_live_pat(0), 0, 0) != 0, "Re-tap Hold REC + BK1 restores T1 trigs via undo");

    /* 2. Verify 4-tier ADDITIVE LED ladder while playing over an active step! */
    tap_btn(H1_BTN_PLAY);
    step_ms(48);
    {
        uint32_t hi = h1_key_leds_hi();
        uint32_t nm = h1_key_leds();
        uint32_t ul = h1_key_leds_ulow();
        /* Active playhead bit MUST be set in BOTH hi and nm (never XOR-blanked on active step 0!) */
        CHECK((hi & (1u << BK[0])) != 0u, "Tier 1 HI highlights selected track BK1");
        CHECK((nm & (1u << WKEY[0])) != 0u, "Additive LED: active step W1 never XOR-blanked");
        CHECK((ul & (1u << BK[10])) != 0u, "Tier 4 ULOW lights utility black keys BK9..BK11");
    }
    if (outdir) { snprintf(path, sizeof path, "%s/v08_grid.ppm", outdir); dump_ppm(path); }
    tap_btn(H1_BTN_PLAY);
    step_ms(32);

    /* 3. BK11 = 27-key CHROMATIC mode toggle & exit via SEQ tap */
    tap_key(BK[10]);
    CHECK(ui_seq_chromatic() == 1, "BK11 toggles 27-key CHROMATIC ON");
    CHECK((h1_key_leds_hi() & (1u << BK[10])) != 0u, "BK11 LED bright when CHROMATIC ON");
    /* Play chromatic key (white key W2) -> triggers voice without toggling step 2! */
    h1_key(WKEY[1], 1); step_ms(32);
    CHECK(h1_voices_active() > 0u, "CHROMATIC mode plays active track via 27-key keybed");
    CHECK(seq_step_get(seq_live_pat(0), 0, 1) == 0, "CHROMATIC mode does not toggle step W2");
    h1_key(WKEY[1], 0); step_ms(32);
    /* Tap SEQ exits CHROMATIC back to step grid */
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_chromatic() == 0 && ui_seq_mode() == UISQ_GRID, "SEQ tap exits CHROMATIC back to GRID");

    /* 4. Universal SELECT volume + SONGS no-op */
    h1_encoder(H1_ENC_SELECT, -10); step_ms(32);
    CHECK(seq_live_pat(0)->trk[0].level == 90, "SELECT encoder adjusts active track volume");
    tap_btn(H1_BTN_SAVE);
    CHECK(ui_seq_mode() == UISQ_SONG, "SAVE opens SONGS");
    h1_encoder(H1_ENC_SELECT, -20); step_ms(32);
    CHECK(seq_live_pat(0)->trk[0].level == 90, "SELECT is consumed no-op on SONGS");

    /* 5. Instant 0 ms HOME exit + 700 ms hold HUSH panic */
    h1_button(H1_BTN_HOME, 1); step_ms(32);
    CHECK(ui_seq_mode() == UISQ_NONE && h1_page() == PG_HOME, "HOME exits SEQ at 0 ms press");
    step_ms(750);
    CHECK(strcmp(h1_toast_now(), "HUSH") == 0, "HOME hold >= 700 ms fires HUSH panic");
    h1_button(H1_BTN_HOME, 0); step_ms(32);

    /* Select T5 (SCW 303SW) & dump HOME SCW + FLTR + AMP + LFO PNG proofs */
    ui_seq_set_trk(4);
    step_ms(64);
    if (outdir) { snprintf(path, sizeof path, "%s/v08_home_scw.ppm", outdir); dump_ppm(path); }

    /* 6. ENV 2-Pill FLTR | AMP + LFO mode cycle */
    tap_btn(H1_BTN_ENV);
    CHECK(h1_page() == PG_FLTR, "ENV tap 1 opens PG_FLTR (Pill 1 of FLTR | AMP)");
    if (outdir) { snprintf(path, sizeof path, "%s/v08_fltr.ppm", outdir); dump_ppm(path); }
    tap_btn(H1_BTN_ENV);
    CHECK(h1_page() == PG_ENV, "ENV tap 2 opens PG_ENV (Pill 2 AMP of FLTR | AMP)");
    if (outdir) { snprintf(path, sizeof path, "%s/v08_amp.ppm", outdir); dump_ppm(path); }
    tap_btn(H1_BTN_ENV);
    CHECK(h1_page() == PG_FLTR, "ENV tap 3 rotates AMP -> FLTR (HOME exits)");
    tap_btn(H1_BTN_HOME);
    CHECK(h1_page() == PG_HOME, "HOME exits FLTR/AMP cleanly back to HOME");

    tap_btn(H1_BTN_LFO);
    CHECK(h1_page() == PG_LFO, "LFO tap 1 opens PG_LFO");
    h1_encoder(H1_ENC_K3, 15); step_ms(48);
    tap_btn(H1_BTN_LFO);
    CHECK(seq_live_pat(0)->trk[4].strip.lfo_mode == LFO_TRIG, "LFO tap 2 cycles FREE -> TRIG");
    if (outdir) { snprintf(path, sizeof path, "%s/v08_lfo.ppm", outdir); dump_ppm(path); }

    /* 7. ARP | KEYS 2-pill + Pure SEL TRACKS toggle + bounded machine swap */
    tap_btn(H1_BTN_ARP);
    CHECK(h1_page() == PG_ARP, "ARP tap 1 opens PG_ARP");
    tap_btn(H1_BTN_ARP);
    CHECK(h1_page() == PG_KEYS, "ARP tap 2 opens PG_KEYS");
    tap_btn(H1_BTN_SEL);
    CHECK(ui_seq_mode() == UISQ_TRACKS, "SEL opens TRACKS directly");
    /* Swap machine across all 9 universal machines without infinite loop! */
    h1_key(WKEY[4], 1); step_ms(32);
    {
        int i;
        for (i = 0; i < NINST + 2; i++)
            h1_encoder(H1_ENC_PRESET, 1);
    }
    h1_key(WKEY[4], 0); step_ms(32);
    CHECK(seq_live_pat(0)->trk[4].inst < NINST, "TRACKS W5+PRESETS cycles all 9 universal machines cleanly");
    tap_btn(H1_BTN_SEL);
    CHECK(ui_seq_mode() == UISQ_NONE, "SEL tap 2 returns cleanly to HOME (no 3-state KEYS detour)");

    /* 8. Ironclad UI Law: returning to SEQ from EVERY page ALWAYS lands on UISQ_GRID! */
    /* 8a. From FLTR opened while on HOME */
    tap_btn(H1_BTN_ENV);
    CHECK(h1_page() == PG_FLTR && ui_seq_mode() == UISQ_NONE, "ENV from HOME opens FLTR");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active() && h1_page() == PG_HOME,
          "SEQ from HOME->FLTR lands on GRID");
    /* 8b. From FLTR opened while on SEQ GRID (must NOT double-fire into EUCLID!) */
    tap_btn(H1_BTN_ENV);
    CHECK(h1_page() == PG_FLTR && ui_seq_away(), "ENV from SEQ GRID opens FLTR away");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active() && h1_page() == PG_HOME,
          "SEQ from SEQ->FLTR lands on GRID (never EUCLID)");
    /* 8c. From AMP opened while on EUCLID */
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_EUCLID, "SEQ tap while on GRID enters EUCLID");
    tap_btn(H1_BTN_ENV); tap_btn(H1_BTN_ENV);
    CHECK(h1_page() == PG_ENV && ui_seq_away(), "ENVx2 from EUCLID opens AMP away");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active() && h1_page() == PG_HOME,
          "SEQ from EUCLID->AMP resets cleanly to GRID");
    /* 8d. From LFO opened while on CHAIN (Patterns) */
    tap_btn(H1_BTN_SEQ); tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_CHAIN, "SEQx2 while on GRID enters CHAIN/Patterns");
    tap_btn(H1_BTN_LFO);
    CHECK(h1_page() == PG_LFO && ui_seq_away(), "LFO from CHAIN opens LFO away");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active() && h1_page() == PG_HOME,
          "SEQ from CHAIN->LFO resets cleanly to GRID");
    /* 8e. From FX, GLO, ARP, TRACKS, SONGS, SIDE, TRIG, and CHROMATIC->TRACKS */
    tap_btn(H1_BTN_FX); tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "SEQ from FX lands on GRID");
    tap_btn(H1_BTN_GLO); tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "SEQ from GLO lands on GRID");
    tap_btn(H1_BTN_ARP); tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "SEQ from ARP lands on GRID");
    tap_btn(H1_BTN_SEL);
    CHECK(ui_seq_mode() == UISQ_TRACKS, "SEL opens TRACKS");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "SEQ from TRACKS lands on GRID");
    tap_btn(H1_BTN_SAVE);
    CHECK(ui_seq_mode() == UISQ_SONG, "SAVE opens SONGS");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "SEQ from SONGS lands on GRID");
    tap_btn(H1_BTN_FX); tap_btn(H1_BTN_FX);
    CHECK(ui_seq_mode() == UISQ_SIDE, "FXx2 opens SIDE");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "SEQ from SIDE lands on GRID");
    tap_btn(H1_BTN_EDIT);
    CHECK(ui_seq_mode() == UISQ_TRIG, "Short EDIT opens TRIG");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "SEQ from TRIG lands on GRID");
    tap_key(BK[10]); tap_btn(H1_BTN_SEL); tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && !ui_seq_chromatic() && ui_seq_active(),
          "SEQ from CHROMATIC->TRACKS returns cleanly to GRID step mode");

    /* 9. Option A M3 (PRESETS) Consistency: bare M3 = T1..T8 everywhere; Hold EDIT + M3 = Machine everywhere */
    tap_btn(H1_BTN_HOME);
    ui_seq_set_trk(0);
    step_ms(32);
    /* Bare M3 on HOME switches tracks T1 -> T6 without altering T1's machine */
    h1_encoder(H1_ENC_PRESET, 5); step_ms(32);
    CHECK(st.active_trk == 5 && ui_seq_trk() == 5 && seq_live_pat(0)->trk[0].inst == MACH_DT_SMP,
          "Bare M3 (PRESETS) on HOME switches T1->T6 without touching T1 machine");
    /* Bare M3 on FLTR switches T6 -> T5 */
    tap_btn(H1_BTN_ENV);
    h1_encoder(H1_ENC_PRESET, -1); step_ms(32);
    CHECK(st.active_trk == 4 && h1_page() == PG_FLTR, "Bare M3 (PRESETS) on FLTR switches T6->T5");
    /* Hold EDIT + M3 on FLTR swaps T5 machine +1 without toggling HUD or leaving FLTR! */
    {
        uint8_t m0 = seq_live_pat(0)->trk[4].inst;
        uint8_t m1 = (uint8_t)((m0 + 1u) % NINST);
        h1_button(H1_BTN_EDIT, 1); step_ms(16);
        h1_encoder(H1_ENC_PRESET, 1); step_ms(16);
        h1_button(H1_BTN_EDIT, 0); step_ms(32);
        CHECK(seq_live_pat(0)->trk[4].inst == m1 && h1_page() == PG_FLTR,
              "Hold EDIT + M3 on FLTR swaps T5 machine without exiting FLTR");
        /* Hold EDIT + M3 in SEQ GRID swaps T5 machine back without opening TRIG on release! */
        tap_btn(H1_BTN_SEQ);
        h1_button(H1_BTN_EDIT, 1); step_ms(16);
        h1_encoder(H1_ENC_PRESET, -1); step_ms(16);
        h1_button(H1_BTN_EDIT, 0); step_ms(32);
        CHECK(seq_live_pat(0)->trk[4].inst == m0 && ui_seq_mode() == UISQ_GRID,
              "Hold EDIT + M3 on SEQ GRID swaps T5 machine back without opening TRIG");
    }
    /* Bare M3 on SONGS is a safe no-op */
    tap_btn(H1_BTN_SAVE);
    CHECK(ui_seq_mode() == UISQ_SONG, "SAVE opens SONGS");
    h1_encoder(H1_ENC_PRESET, 3); step_ms(32);
    CHECK(ui_seq_trk() == 4, "Bare M3 (PRESETS) is a safe no-op on SONGS");

    /* 10. Carbon Audit P0-1, P1-2, P1-4 & P2-1 Regressions */
    /* P0-1: Holding a note on T6 (INF-sustain SCW) while twisting bare M3 -> T7 and releasing MUST NOT drone! */
    tap_btn(H1_BTN_HOME);
    ui_seq_set_trk(5);                           /* T6: 088 SCW SAW */
    step_ms(32);
    h1_key(WKEY[4], 1); step_ms(64);
    CHECK(h1_voices_active() > 0u, "T6 live note sounding before M3 switch");
    h1_encoder(H1_ENC_PRESET, 1); step_ms(32);   /* switch to T7 while key still held! */
    h1_key(WKEY[4], 0); step_ms(4000);           /* release key and let ~1.4 s of audio finish amp release */
    CHECK(h1_voices_active() == 0u, "P0-1: Releasing key after M3 track switch stops voice (zero stuck drone)");

    /* P1-4: Exiting SEQ via HOME while CHROMATIC ON clears st.chromatic (no stuck CHRM pill on HOME) */
    tap_btn(H1_BTN_SEQ);
    tap_key(BK[10]);
    CHECK(ui_seq_chromatic() == 1 && st.chromatic == 1u, "BK11 enables CHROMATIC");
    tap_btn(H1_BTN_HOME);
    CHECK(ui_seq_mode() == UISQ_NONE && !ui_seq_chromatic() && st.chromatic == 0u,
          "P1-4: HOME exit clears CHROMATIC badge");

    /* P2-1: Tapping EDIT on away sub-page returns cleanly to SEQ GRID (no zombie away==1 on HOME) */
    tap_btn(H1_BTN_SEQ);
    tap_btn(H1_BTN_ENV);
    CHECK(h1_page() == PG_FLTR && ui_seq_away(), "FLTR opened away from SEQ");
    tap_btn(H1_BTN_EDIT);
    CHECK(!ui_seq_away() && ui_seq_mode() == UISQ_GRID && h1_page() == PG_HOME,
          "P2-1: EDIT tap on away sub-page returns cleanly to GRID");

    /* P1-2: Bare M3 ignored while holding step in SEQ GRID */
    h1_key(WKEY[0], 1); step_ms(32);
    {
        uint8_t t_before = ui_seq_trk();
        h1_encoder(H1_ENC_PRESET, 1); step_ms(16);
        CHECK(ui_seq_trk() == t_before, "P1-2: Bare M3 ignored during held-step P-lock in GRID");
    }
    h1_key(WKEY[0], 0); step_ms(32);

    printf("v08_ux: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
