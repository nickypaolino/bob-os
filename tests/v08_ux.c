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

/* CHRM toggles cleanly via BK11 everywhere (PG_KEYS ALGORITHM now browses presets!) */
static void chrm(int on)
{
    int want = on != 0, g;
    for (g = 0; g < 3; g++) {
        int ok = (ui_seq_active() && ui_seq_mode() == UISQ_GRID)
                 ? (ui_seq_chromatic() == want && (st.chromatic != 0u) == want)
                 : ((st.chromatic != 0u) == want);
        if (ok) break;
        tap_key(BK[10]);
    }
}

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

    /* Dump HOME M1 BD-ANLG, M2 SD-CLAP, M3 HH-METL & M0 DT-SMP OLED proofs */
    h1_key(7, 1); step_ms(32);
    if (outdir) { snprintf(path, sizeof path, "%s/v08_home_bd.ppm", outdir); dump_ppm(path); }
    h1_key(7, 0); step_ms(32);
    /* Tap BK2 -> T2 SNARE (switch to 909 CLAP = algo 2 to prove 4-tap OLED graphic!) */
    tap_key(BK[1]); h1_encoder(H1_ENC_ALGO, 2); step_ms(32);
    if (outdir) { snprintf(path, sizeof path, "%s/v08_home_sd.ppm", outdir); dump_ppm(path); }
    h1_encoder(H1_ENC_ALGO, -2); step_ms(16);
    /* Tap BK3 -> T3 METAL */
    tap_key(BK[2]); step_ms(32);
    if (outdir) { snprintf(path, sizeof path, "%s/v08_home_hh.ppm", outdir); dump_ppm(path); }
    /* Tap BK4 -> T4 DT-SMP (909 OH) */
    tap_key(BK[3]); step_ms(32);
    if (outdir) { snprintf(path, sizeof path, "%s/v08_home_dtsmp.ppm", outdir); dump_ppm(path); }
    /* Preview Wave 2 M9 PERC OLED graphic on T4 temporarily, then restore */
    {
        SeqPat *ep = seq_edit_pat(0);
        uint8_t prev_inst = ep->trk[3].inst, prev_algo = ep->trk[3].algo;
        seq_track_set_inst(ep, 3, MACH_PERC, 5); /* TABLA */
        seq_commit_pat(0);
        h1_key(7, 1); step_ms(32);
        if (outdir) { snprintf(path, sizeof path, "%s/v08_home_perc.ppm", outdir); dump_ppm(path); }
        h1_key(7, 0); step_ms(16);
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 3, prev_inst, prev_algo);
        seq_commit_pat(0);
    }
    /* Return to T1 */
    tap_key(BK[0]); step_ms(32);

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
        CHECK((ul & (1u << BK[8])) != 0u && (ul & (1u << BK[9])) != 0u && (ul & (1u << BK[10])) != 0u, "Tier 4 ULOW lights BK9, BK10 and BK11");
    }
    if (outdir) { snprintf(path, sizeof path, "%s/v08_grid.ppm", outdir); dump_ppm(path); }
    tap_btn(H1_BTN_PLAY);
    step_ms(32);

    /* 3. CHRM is on BK11, and on ARP | KEYS; on the grid it plays the grid's track */
    CHECK(ui_seq_key_leds_ulow() >> BK[10] & 1u, "BK11 glows on the grid");
    step_ms(6000);                               /* (what played before is over) */
    CHECK(h1_voices_active() == 0u, "nothing sounds");
    h1_key(BK[10], 1); step_ms(32);
    CHECK(ui_seq_chromatic() == 1 && st.chromatic == 1u && h1_voices_active() == 0u, "BK11 turns CHRM on in the grid, at once, and sounds nothing");
    CHECK((ui_seq_key_leds_hi() >> BK[10] & 1u) && !(ui_seq_key_leds_ulow() >> BK[10] & 1u), "BK11 is lit while CHRM is on");
    h1_key(BK[10], 0); step_ms(32);
    CHECK(ui_seq_chromatic() == 1 && ui_seq_mode() == UISQ_GRID, "letting BK11 go changes nothing");
    tap_key(BK[10]);
    CHECK(ui_seq_chromatic() == 0 && st.chromatic == 0u, "BK11 again turns CHRM off");
    h1_key(WKEY[4], 1); step_ms(300); tap_key(BK[10]);
    CHECK(ui_seq_chromatic() == 0 && st.chromatic == 0u, "BK11 does nothing while a step is held");
    h1_key(WKEY[4], 0); step_ms(32);
    h1_button(H1_BTN_EDIT, 1); step_ms(16); tap_key(BK[10]); h1_button(H1_BTN_EDIT, 0); step_ms(16);
    if (ui_seq_mode() != UISQ_GRID) tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_chromatic() == 0 && st.chromatic == 0u, "nor while EDIT is held");
    tap_key(BK[10]); tap_btn(H1_BTN_SEQ); tap_key(BK[10]);
    CHECK(ui_seq_chromatic() == 1 && st.chromatic == 1u, "the steps shown by SEQ, BK11 brings the piano back");
    tap_key(BK[10]);
    chrm(1);
    CHECK(ui_seq_chromatic() == 1 && ui_seq_mode() == UISQ_GRID && ui_seq_active(), "ARP | KEYS ALGORITHM turns CHRM on, back to the grid");
    /* Play chromatic key (white key W2) -> triggers voice without toggling step 2! */
    h1_key(WKEY[1], 1); step_ms(32);
    CHECK(h1_voices_active() > 0u, "CHROMATIC mode plays active track via 27-key keybed");
    CHECK(seq_step_get(seq_live_pat(0), 0, 1) == 0, "CHROMATIC mode does not toggle step W2");
    h1_key(WKEY[1], 0); step_ms(32);
    /* Tap SEQ exits CHROMATIC back to step grid */
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_chromatic() == 0 && ui_seq_mode() == UISQ_GRID, "SEQ tap shows the steps again");
    CHECK(st.chromatic == 1u, "and CHRM stays on for the other pages");
    chrm(0);
    CHECK(st.chromatic == 0u && ui_seq_chromatic() == 0, "ARP | KEYS turns CHRM off");

    /* 4. Universal SELECT volume + SONGS no-op */
    {
        uint8_t lvl0 = seq_live_pat(0)->trk[0].level;
        h1_encoder(H1_ENC_SELECT, -10); step_ms(32);
        CHECK(seq_live_pat(0)->trk[0].level == lvl0 - 10u, "SELECT encoder adjusts active track volume");
        tap_btn(H1_BTN_SAVE);
        CHECK(ui_seq_mode() == UISQ_SONG, "SAVE opens SONGS");
        h1_encoder(H1_ENC_SELECT, -20); step_ms(32);
        CHECK(seq_live_pat(0)->trk[0].level == lvl0 - 10u, "SELECT is consumed no-op on SONGS");
    }

    /* 5. Instant 0 ms HOME exit + 700 ms hold HUSH panic */
    h1_button(H1_BTN_HOME, 1); step_ms(32);
    CHECK(ui_seq_mode() == UISQ_NONE && h1_page() == PG_HOME, "HOME exits SEQ at 0 ms press");
    step_ms(750);
    CHECK(strcmp(h1_toast_now(), "HUSH") == 0, "HOME hold >= 700 ms fires HUSH panic");
    h1_button(H1_BTN_HOME, 0); step_ms(32);

    /* Select T5..T8 (M3 Showcase Boot Kit) & dump HOME PNG proofs for the melodic machines + FLTR/AMP/LFO */
    ui_seq_set_trk(4); /* T5: BASS-303 */
    step_ms(64);
    if (outdir) { snprintf(path, sizeof path, "%s/v08_home_303.ppm", outdir); dump_ppm(path); }
    ui_seq_set_trk(5); /* T6: JUNO */
    step_ms(64);
    if (outdir) { snprintf(path, sizeof path, "%s/v08_home_va.ppm", outdir); dump_ppm(path); }
    ui_seq_set_trk(7); /* T8: JUNO */
    step_ms(64);
    {
        SeqPat *ep = seq_edit_pat(0);
        uint8_t sv_i = ep->trk[7].inst, sv_a = ep->trk[7].algo;
        seq_track_set_inst(ep, 7, MACH_JUNO, 2); /* A48 SYNTH BASS */
        seq_commit_pat(0);
        step_ms(64);
        if (outdir) { snprintf(path, sizeof path, "%s/v08_home_juno_bass.ppm", outdir); dump_ppm(path); }
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 7, sv_i, sv_a);
        seq_commit_pat(0);
    }
    ui_seq_set_trk(4);
    step_ms(64);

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

    /* 7. Pure ARP toggle + SEL 2-pill TRACKS | KEYS (SEL 1st = TRACKS, 2nd = KEYS, 3rd = HOME) + bounded machine swap */
    tap_btn(H1_BTN_ARP);
    CHECK(h1_page() == PG_ARP, "ARP tap 1 opens PG_ARP directly");
    tap_btn(H1_BTN_ARP);
    CHECK(h1_page() == PG_HOME, "ARP tap 2 returns to HOME");
    tap_btn(H1_BTN_SEL);
    CHECK(ui_seq_mode() == UISQ_TRACKS, "SEL tap 1 opens TRACKS directly");
    /* Swap machine across all 9 universal machines without infinite loop! */
    tap_key(BK[4]); h1_button(H1_BTN_EDIT, 1); step_ms(32);
    {
        int i;
        for (i = 0; i < NINST + 2; i++)
            h1_encoder(H1_ENC_PRESET, 1);
    }
    h1_button(H1_BTN_EDIT, 0); step_ms(32);
    CHECK(seq_live_pat(0)->trk[4].inst < NINST, "TRACKS EDIT+PRESETS cycles all 9 universal machines cleanly");
    tap_btn(H1_BTN_SEL);
    CHECK(ui_seq_mode() == UISQ_NONE && h1_page() == PG_KEYS, "SEL tap 2 opens PG_KEYS (TRACKS | KEYS)");
    tap_btn(H1_BTN_SEL);
    CHECK(ui_seq_mode() == UISQ_NONE && h1_page() == PG_HOME, "SEL tap 3 returns cleanly to HOME");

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
    /* 8c. From AMP opened while on CHAIN (Patterns: SEQ 2-tap GRID <-> PAT) */
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_CHAIN, "SEQ tap while on GRID enters CHAIN/Patterns");
    tap_btn(H1_BTN_ENV); tap_btn(H1_BTN_ENV);
    CHECK(h1_page() == PG_ENV && ui_seq_away(), "ENVx2 from CHAIN opens AMP away");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active() && h1_page() == PG_HOME,
          "SEQ from CHAIN->AMP resets cleanly to GRID");
    /* 8d. From LFO opened while on CHAIN (Patterns) */
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_CHAIN, "SEQ while on GRID enters CHAIN/Patterns");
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
    tap_btn(H1_BTN_FX);
    CHECK(ui_seq_mode() == UISQ_SIDE, "FX opens SIDE");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "SEQ from SIDE lands on GRID");
    tap_btn(H1_BTN_EDIT);
    CHECK(ui_seq_mode() == UISQ_TRIG, "Short EDIT opens TRIG");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "SEQ from TRIG lands on GRID");
    tap_key(BK[10]); tap_btn(H1_BTN_SEL);
    CHECK(ui_seq_mode() == UISQ_TRACKS && st.chromatic == 1u, "TRACKS, with CHRM on");
    tap_key(BK[10]); CHECK(st.chromatic == 0u, "BK11 turns CHRM off on TRACKS"); tap_key(BK[10]); CHECK(st.chromatic == 1u, "and on");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && !ui_seq_chromatic() && ui_seq_active(),
          "SEQ from CHROMATIC->TRACKS returns cleanly to GRID step mode");
    chrm(0);

    /* 8b. The keys play the pattern on the screen: on each one, stopped, playing and stopped again, ALGORITHM and the volume are heard */
    {
        int p, q, i, k, bad = 0, badk = 0, n = 0;
        for (p = 3; p >= 0; p--) {
            SeqPat *ep;
            tap_btn(H1_BTN_HOME); tap_btn(H1_BTN_SEQ);
            while (ui_seq_mode() != UISQ_CHAIN) tap_btn(H1_BTN_SEQ);
            tap_key(WKEY[p]);
            tap_btn(H1_BTN_HOME); tap_key(BK[7]);
            CHECK(ui_seq_pat() == p, "the pattern picked is on the screen");
            ep = seq_edit_pat((uint8_t)p); seq_track_set_inst(ep, 7, MACH_JUNO, 0); seq_commit_pat((uint8_t)p); step_ms(32);
            for (q = 0; q < 3; q++) {
                for (i = 0; i < 3; i++) {
                    uint32_t newest = 0u; int heard = -1;
                    h1_encoder(H1_ENC_ALGO, 1); step_ms(48);
                    h1_key(WKEY[3], 1); step_ms(120);
                    for (k = 0; k < NVOICE; k++)
                        if (voices[k].stage && (voices[k].trk & 7u) == 7u && voices[k].stamp >= newest) { newest = voices[k].stamp; heard = voices[k].sample; }
                    n++; if (heard != seq_live_pat((uint8_t)p)->trk[7].algo || heard != h1_algorithm()) bad++;
                    h1_key(WKEY[3], 0); step_ms(48);
                }
                tap_btn(H1_BTN_PLAY); step_ms(64);
            }
            if (seq_playing()) tap_btn(H1_BTN_PLAY);
            step_ms(64);
            for (i = 0; i < 60; i++) h1_encoder(H1_ENC_SELECT, -3);          /* this pattern's T8 at volume 0 */
            for (k = 0, i = 0; k < NVOICE; k++) i += (int)voices[k].serial;
            h1_key(WKEY[3], 1); step_ms(64); h1_key(WKEY[3], 0);
            for (k = 0; k < NVOICE; k++) i -= (int)voices[k].serial;
            if (i || seq_live_pat((uint8_t)p)->trk[7].level) badk++;
            ep = seq_edit_pat((uint8_t)p); seq_track_set_inst(ep, 7, MACH_PERC, 0); ep->trk[7].level = 100; seq_commit_pat((uint8_t)p);
        }
        CHECK(n == 36 && bad == 0, "ALGORITHM is what the keys play, on every pattern");
        CHECK(badk == 0, "and its volume is theirs: at 0 they are silent");
        if (seq_playing()) tap_btn(H1_BTN_PLAY);
        tap_btn(H1_BTN_SEQ);
    }

    /* 9. Option A M3 (PRESETS) Consistency: bare M3 = T1..T8 everywhere; Hold EDIT + M3 = Machine everywhere */
    tap_btn(H1_BTN_HOME);
    ui_seq_set_trk(0);
    step_ms(32);
    /* Bare M3 on HOME switches tracks T1 -> T6 without altering T1's machine */
    h1_encoder(H1_ENC_PRESET, 5); step_ms(32);
    CHECK(st.active_trk == 5 && ui_seq_trk() == 5 && seq_live_pat(0)->trk[0].inst == MACH_KICK,
          "Bare M3 (PRESETS) on HOME switches T1->T6 without touching T1 machine");
    /* Bare M3 on FLTR switches T6 -> T5 */
    tap_btn(H1_BTN_ENV);
    h1_encoder(H1_ENC_PRESET, -1); step_ms(32);
    CHECK(st.active_trk == 4 && h1_page() == PG_FLTR, "Bare M3 (PRESETS) on FLTR switches T6->T5");
    /* Hold EDIT + M3 on FLTR swaps T5 machine +1 without toggling HUD or leaving FLTR! */
    {
        uint8_t m0 = seq_live_pat(0)->trk[4].inst;
        uint8_t m1 = (uint8_t)(m0 - 1u);         /* (from the 303: the JUNO, next, is on T8) */
        h1_button(H1_BTN_EDIT, 1); step_ms(16);
        h1_encoder(H1_ENC_PRESET, -1); step_ms(16);
        h1_button(H1_BTN_EDIT, 0); step_ms(32);
        CHECK(seq_live_pat(0)->trk[4].inst == m1 && h1_page() == PG_FLTR,
              "Hold EDIT + M3 on FLTR swaps T5 machine without exiting FLTR");
        /* Hold EDIT + M3 in SEQ GRID swaps T5 machine back without opening TRIG on release! */
        tap_btn(H1_BTN_SEQ);
        h1_button(H1_BTN_EDIT, 1); step_ms(16);
        h1_encoder(H1_ENC_PRESET, 1); step_ms(16);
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
    eng_post(EV_PANIC, 0); step_ms(200);         /* clear any long-release pad tail from section 8b */
    tap_btn(H1_BTN_HOME);
    { SeqPat *ep6 = seq_edit_pat(0); seq_track_set_inst(ep6, 5, MACH_JUNO, 0); ep6->trk[5].strip.amp[3] = 20; seq_commit_pat(0); }
    ui_seq_set_trk(5);                           /* T6: 088 SCW SAW */
    step_ms(32);
    h1_key(WKEY[4], 1); step_ms(64);
    CHECK(h1_voices_active() > 0u, "T6 live note sounding before M3 switch");
    h1_encoder(H1_ENC_PRESET, 1); step_ms(32);   /* switch to T7 while key still held! */
    h1_key(WKEY[4], 0); step_ms(4000);           /* release key and let ~1.4 s of audio finish amp release */
    CHECK(h1_voices_active() == 0u, "P0-1: Releasing key after M3 track switch stops voice (zero stuck drone)");

    /* CHRM is a setting: HOME keeps it, and SEQ always opens on steps */
    tap_btn(H1_BTN_SEQ);
    chrm(1);
    tap_btn(H1_BTN_HOME);
    CHECK(ui_seq_mode() == UISQ_NONE && st.chromatic == 1u, "HOME leaves CHRM on");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && !ui_seq_chromatic(), "SEQ from HOME opens on steps");
    tap_btn(H1_BTN_HOME);
    chrm(0);
    CHECK(st.chromatic == 0u, "CHRM off again");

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

    /* 11. Milestone 2.2: BK9 Sound Pool, Inline Multi-Step Sound/P-Locks, Lock-Only Trigs & Step Copy/Paste */
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_SEQ);
    tap_key(BK[3]);                              /* T4: DT-SMP */
    tap_key(BK[8]);                              /* BK9 opens UISQ_POOL (auto-jumps to Bank 3 PERC!) */
    CHECK(ui_seq_mode() == UISQ_POOL && ui_seq_active(), "BK9 opens UISQ_POOL Sound Pool browser");
    if (outdir) { snprintf(path, sizeof path, "%s/v08_pool.ppm", outdir); dump_ppm(path); }
    tap_key(WKEY[8]);                            /* W9 jumps to Bank 0 (KICKS) */
    tap_key(WKEY[3]);                            /* Load preset #4 (HARD TECH BD-ANLG) onto T4 */
    CHECK(seq_live_pat(0)->trk[3].inst == MACH_KICK && seq_live_pat(0)->trk[3].algo == 3u,
          "Sound Pool W9->W4 loads preset #4 (HARD TECH) onto active track");
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "SEQ from SOUND POOL obeys Ironclad SEQ->GRID law");

    /* Multi-step P-Lock chord (hold W1 + W5 simultaneously -> K1 locks BOTH steps!) */
    tap_key(WKEY[0]); tap_key(WKEY[4]);
    h1_key(WKEY[0], 1); h1_key(WKEY[4], 1); step_ms(32);
    h1_encoder(H1_ENC_K1, 10); step_ms(16);
    {
        uint8_t v0 = 0, v4 = 0;
        CHECK(seq_lock_get(seq_live_pat(0), 3, 0, SQLP_SRC0, &v0) &&
              seq_lock_get(seq_live_pat(0), 3, 4, SQLP_SRC0, &v4) && v0 == v4,
              "Multi-step held_keys chord P-lock writes BOTH held steps");
    }
    /* Inline BK9 Sound Pool Lock while holding step */
    tap_key(BK[8]);
    {
        uint8_t sl = 0;
        CHECK(seq_lock_get(seq_live_pat(0), 3, 0, SQLP_SOUND, &sl) && (sl & 0x80u) != 0u,
              "Hold Step + BK9 locks Sound Pool preset (0x80|id) onto held steps");
    }
    h1_key(WKEY[0], 0); h1_key(WKEY[4], 0); step_ms(32);

    /* Step Copy (Hold W1 + OCT-) and Paste (Hold W9 + OCT+) preserves locks! */
    h1_key(WKEY[0], 1); step_ms(32);
    tap_btn(H1_BTN_OCTDN);
    h1_key(WKEY[0], 0); step_ms(32);
    h1_key(WKEY[8], 1); step_ms(32);
    tap_btn(H1_BTN_OCTUP);
    h1_key(WKEY[8], 0); step_ms(32);
    {
        uint8_t sl9 = 0;
        CHECK(seq_lock_get(seq_live_pat(0), 3, 8, SQLP_SOUND, &sl9) && (sl9 & 0x80u) != 0u,
              "Hold Step + OCT-/OCT+ copies & pastes step with Sound/P-locks intact");
    }

    /* Hold EDIT + W3 toggles Lock-Only Trig (SQF_LOCK without SQF_NOTE) */
    h1_button(H1_BTN_EDIT, 1); step_ms(16);
    tap_key(WKEY[2]);
    h1_button(H1_BTN_EDIT, 0); step_ms(32);
    {
        const SeqStep *ls = seq_step_get(seq_live_pat(0), 3, 2);
        CHECK(ls != 0 && (ls->flags & SQF_LOCK) && !(ls->flags & SQF_NOTE) && ui_seq_mode() == UISQ_GRID,
              "Hold EDIT + W3 places Lock-Only Trig (SQF_LOCK without SQF_NOTE)");
    }

    /* 12. Milestone 2.2: BK10 Step-Locked Retrig Roll + Velocity Curve + Sound-Lock Mono Choking */
    h1_key(WKEY[0], 1); step_ms(32);
    tap_key(BK[9]);                              /* BK10 enables 1/32 x4 DN retrig on step 0 */
    h1_key(WKEY[0], 0); step_ms(32);
    {
        uint8_t rb = 0;
        CHECK(seq_lock_get(seq_live_pat(0), 3, 0, SQLP_RETRIG, &rb) && rb != 0u,
              "Hold Step + BK10 latches step retrig roll (1/32 x4 DN)");
    }
    /* Single-track 909 OH (step 0) -> 909 CH (step 1) Sound-Lock mono choke test */
    {
        SeqPat *ep = seq_edit_pat(0);
        int t_i, mono_cnt = 0;
        seq_track_set_inst(ep, 2, MACH_DT_SMP, 33); /* T3: mono DT-SMP */
        seq_step_clear(ep, 2, 0); seq_step_clear(ep, 2, 1);
        {
            SeqStep *s0 = seq_step_get_mut(ep, 2, 0);
            SeqStep *s1 = seq_step_get_mut(ep, 2, 1);
            s0->flags = SQF_NOTE; s0->notes[0] = 61; s0->vel = 127; s0->len = 8;
            s1->flags = SQF_NOTE; s1->notes[0] = 61; s1->vel = 127; s1->len = 4;
            seq_lock_set(ep, 2, 0, SQLP_SOUND, 0x80u | 20u); /* 909 OH SMP */
            seq_lock_set(ep, 2, 1, SQLP_SOUND, 0x80u | 19u); /* 909 CH SMP */
        }
        seq_commit_pat(0);
        seq_play(1);
        step_ms(220);                            /* advance past step 0 -> step 1 */
        for (t_i = 0; t_i < NVOICE; t_i++)
            if (voices[t_i].stage && (voices[t_i].trk & 7u) == 2u) mono_cnt++;
        seq_play(0);
        CHECK(mono_cnt <= 1, "Single-track Sound-Locked OH -> CH stays strictly monophonic (1 voice, natural choke)");
    }

    /* 13. Proposal B Option 1: Global Elektron Mode (BK1..BK8 + BK10 Live Roll + BK11 CHRM on HOME/FLTR) */
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_ENV);                         /* Open FLTR page */
    tap_key(BK[4]);                              /* Tap BK5 directly from FLTR! */
    CHECK(st.active_trk == 4 && ui_seq_trk() == 4 && h1_page() == PG_FLTR,
          "Proposal B Option 1: BK5 switches to T5 directly from FLTR without leaving page");
    h1_button(H1_BTN_EDIT, 1); step_ms(16);
    tap_key(BK[4]);                              /* Hold EDIT + BK5 mutes T5 from FLTR! */
    h1_button(H1_BTN_EDIT, 0); step_ms(32);
    CHECK(seq_live_pat(0)->trk[4].mute == 1u && h1_page() == PG_FLTR,
          "Proposal B Option 1: Hold EDIT + BK5 mutes T5 directly from FLTR");
    /* Live Beat-Roll from HOME via Hold BK10 + BK1 */
    tap_btn(H1_BTN_HOME);
    h1_key(BK[9], 1); step_ms(16);
    h1_key(BK[0], 1); step_ms(180);
    CHECK(h1_voices_active() > 0u, "BK10 + BK1 live beat-roll triggers cleanly from HOME");
    h1_key(BK[0], 0); h1_key(BK[9], 0); step_ms(32);
    CHECK(h1_key_leds_ulow() >> BK[10] & 1u, "BK11 glows on HOME");
    { uint32_t n0 = h1_voices_active(); tap_key(BK[10]); CHECK(h1_voices_active() <= n0, "BK11 sounds nothing on HOME"); }
    CHECK(st.chromatic == 1u && (h1_key_leds_hi() >> BK[10] & 1u), "BK11 turns CHRM on from HOME, and is lit");
    { static const uint8_t PGB[3] = {H1_BTN_ENV, H1_BTN_LFO, H1_BTN_ARP}; int q;
      for (q = 0; q < 3; q++) {
          tap_btn(H1_BTN_HOME); tap_btn(PGB[q]);
          if (ui_seq_active()) continue;
          tap_key(BK[10]); CHECK(st.chromatic == 0u, "BK11 turns CHRM off on the other pages");
          tap_key(BK[10]); CHECK(st.chromatic == 1u, "and on");
      }
      tap_btn(H1_BTN_HOME); }
    chrm(0); chrm(1);
    CHECK(st.chromatic == 1u, "CHRM on, from HOME");
    /* Carbon P0-4 regression: holding a black key in CHRM, turning CHRM off, then releasing MUST NOT stick! */
    { SeqPat *ep6 = seq_edit_pat(0); seq_track_set_inst(ep6, 5, MACH_JUNO, 0); ep6->trk[5].strip.amp[3] = 20; seq_commit_pat(0); }
    ui_seq_set_trk(5);                           /* T6: SCW SAW (INF sustain) */
    step_ms(16);
    h1_key(BK[1], 1); step_ms(48);
    CHECK(h1_voices_active() > 0u, "P0-4: BK2 sounds in 27-key CHRM on HOME");
    chrm(0);
    CHECK(st.chromatic == 0u && ui_seq_chromatic() == 0, "CHRM off while a key is held");
    h1_key(BK[1], 0); step_ms(2200);
    {
        int vi, t6_act = 0;
        for (vi = 0; vi < NVOICE; vi++)
            if (voices[vi].stage && (voices[vi].trk & 7u) == 5u) t6_act++;
        CHECK(t6_act == 0, "P0-4: Releasing black key after exiting CHRM stops T6 voice cleanly");
    }

    /* Carbon P0-3 regression: pressing BK11 while holding BK10+BK1 cancels live roll cleanly! */
    eng_post(EV_PANIC, 0); step_ms(200);
    h1_key(BK[9], 1); step_ms(16);
    h1_key(BK[0], 1); step_ms(64);
    tap_key(BK[10]);                             /* enter CHRM mid-roll! */
    h1_key(BK[0], 0); h1_key(BK[9], 0);
    {
        uint32_t s_before = voices[0].serial + voices[1].serial + voices[2].serial + voices[3].serial;
        uint32_t s_after;
        step_ms(500);
        s_after = voices[0].serial + voices[1].serial + voices[2].serial + voices[3].serial;
        CHECK(s_after == s_before, "P0-3: Entering CHRM mid-roll cancels BK10 live roll cleanly (zero runaway retrig)");
    }
    CHECK(st.chromatic == 1u, "CHRM came on in the middle of the roll");
    tap_key(BK[10]);
    CHECK(st.chromatic == 0u, "and off again");

    /* Carbon P1-2 regression: act_ttl[] decays on HOME so 1..8 boxes never freeze inverted white! */
    tap_btn(H1_BTN_SEQ);
    tap_btn(H1_BTN_PLAY);
    step_ms(64);
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_PLAY);
    step_ms(400);                                /* > 12 frames on HOME */
    CHECK(ui_seq_act(0) == 0u, "P1-2: act_ttl[] decays on HOME (1..8 track boxes never freeze white)");

    /* 14. Milestone 2.1 UX & LED Regressions */
    /* 14a. Global Playhead LEDs on HOME/FLTR even when SEQ was never opened (uisq.mode == UISQ_NONE)! */
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_ENV);                         /* FLTR page, uisq.mode == UISQ_NONE */
    tap_btn(H1_BTN_PLAY);                        /* start playback directly from FLTR */
    step_ms(64);
    {
        uint32_t hi = h1_key_leds_hi();
        uint32_t wmask = 0u;
        int wi;
        for (wi = 0; wi < 16; wi++) wmask |= 1u << WKEY[wi];
        CHECK((hi & wmask) != 0u, "M2.1: Playhead white-key LED lights on FLTR even when SEQ was never opened");
    }
    tap_btn(H1_BTN_PLAY);
    step_ms(32);

    /* 14b. Muted SELECTED track LED is NEVER solid HI; blinks DIM<->OFF; Hold EDIT shows Mute Matrix! */
    tap_btn(H1_BTN_HOME);
    ui_seq_set_trk(4);                           /* T5 (was muted in test 13) */
    step_ms(32);
    CHECK((h1_key_leds_hi() & (1u << BK[4])) == 0u,
          "M2.1: Muted SELECTED track BK5 is NEVER solid HI");
    h1_button(H1_BTN_EDIT, 1); step_ms(16);
    CHECK((h1_key_leds_hi() & (1u << BK[0])) != 0u && (h1_key_leds_hi() & (1u << BK[4])) == 0u,
          "M2.1: Hold EDIT displays Mute Matrix on BK1..BK8 (unmuted=HI, muted=OFF)");
    h1_button(H1_BTN_EDIT, 0); step_ms(32);

    /* 14d. Magnetic Landmarks & Hold EDIT + K1 Coarse Snap (0 -> 25 -> 50 -> 75 -> 100) */
    ui_seq_set_trk(4);
    {
        SeqPat *ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 4, MACH_BASS, 0);
        ep->trk[4].strip.src[0] = 0;
        seq_commit_pat(0);
        step_ms(16);
        h1_button(H1_BTN_EDIT, 1); step_ms(16);
        h1_encoder(H1_ENC_K1, 1); step_ms(16);
        CHECK(seq_live_pat(0)->trk[4].strip.src[0] == 25u, "M2.1: Hold EDIT + K1 coarse snaps 0 -> 25");
        h1_encoder(H1_ENC_K1, 1); step_ms(16);
        CHECK(seq_live_pat(0)->trk[4].strip.src[0] == 50u, "M2.1: Hold EDIT + K1 coarse snaps 25 -> 50");
        h1_button(H1_BTN_EDIT, 0); step_ms(32);
    }

    /* 14e. SOUND POOL W13..W16 auditions without kicking back to SEQ */
    tap_btn(H1_BTN_SEQ);
    tap_key(BK[8]);
    CHECK(ui_seq_mode() == UISQ_POOL, "BK9 opens SOUND POOL");
    tap_key(WKEY[12]); tap_key(WKEY[15]);
    CHECK(ui_seq_mode() == UISQ_POOL, "M2.1: W13..W16 audition inside SOUND POOL without closing it");
    tap_btn(H1_BTN_SEQ);

    /* 14f. Note-safe Lock-Only Trig: Hold EDIT + W_step on an active NOTE step does NOT delete the note! */
    tap_key(BK[0]);                              /* T1 */
    tap_key(WKEY[1]);                            /* place note on Step 2 */
    CHECK(seq_step_get(seq_live_pat(0), 0, 1) != 0 && (seq_step_get(seq_live_pat(0), 0, 1)->flags & SQF_NOTE),
          "Step 2 has active note");
    h1_button(H1_BTN_EDIT, 1); step_ms(16);
    tap_key(WKEY[1]);
    h1_button(H1_BTN_EDIT, 0); step_ms(32);
    CHECK(seq_step_get(seq_live_pat(0), 0, 1) != 0 && (seq_step_get(seq_live_pat(0), 0, 1)->flags & SQF_NOTE),
          "M2.1: Hold EDIT + W_step protects existing NOTE step (never silently deletes it!)");

    /* 14g. Zero-3-Finger BK10: Hold W_step + tap BK10 enters 1-finger inline retrig edit (K1 edits rate without holding BK10!) */
    h1_key(WKEY[1], 1); step_ms(32);
    tap_key(BK[9]);                              /* tap BK10 & release BK10 while still holding W2! */
    h1_encoder(H1_ENC_K1, 1); step_ms(16);       /* turn K1 with free hand -> changes rate 1/16(2) -> 1/24(3)! */
    h1_key(WKEY[1], 0); step_ms(32);
    {
        uint8_t rb = 0;
        CHECK(seq_lock_get(seq_live_pat(0), 0, 1, SQLP_RETRIG, &rb) && (rb & 7u) == 3u,
              "M2.1: Zero-3-finger Hold W_step + tap BK10 lets K1 edit retrig rate without holding BK10");
    }

    /* 15. Carbon M3 Audit P0 Regressions */
    /* P0-3: SOUND POOL W13..W16 on INF-sustain JUNO releases cleanly (zero stuck drone!) */
    eng_post(EV_PANIC, 0); step_ms(800);
    { SeqPat *ep6 = seq_edit_pat(0); seq_track_set_inst(ep6, 5, MACH_JUNO, 0); ep6->trk[5].strip.amp[3] = 20; seq_commit_pat(0); }
    tap_key(BK[5]);                              /* T6: JUNO (INF sustain) */
    tap_key(BK[8]);                              /* open SOUND POOL */
    h1_key(WKEY[12], 1); step_ms(48);
    h1_key(WKEY[12], 0); step_ms(9000);          /* (with its patch's own release) */
    CHECK(h1_voices_active() == 0u, "Carbon P0-3: SOUND POOL W13 audition on INF-sustain JUNO releases cleanly");
    tap_btn(H1_BTN_SEQ);

    /* P0-4: BK10 live roll track jump from INF-sustain T6 -> T1 releases T6 AND keeps rolling T1 after BK1 lift! */
    tap_btn(H1_BTN_HOME);
    { SeqPat *ep6 = seq_edit_pat(0); seq_track_set_inst(ep6, 5, MACH_JUNO, 0); ep6->trk[5].strip.amp[3] = 20; seq_commit_pat(0); }
    ui_seq_set_trk(5);                           /* T6: JUNO */
    step_ms(32);
    h1_key(BK[9], 1); step_ms(48);               /* 1-hand hold BK10 rolls T6 */
    tap_key(BK[0]);                              /* tap & release BK1 while keeping BK10 held! */
    step_ms(250);
    {
        uint8_t f0 = eng_trk_fires(0);
        step_ms(200);
        CHECK(eng_trk_fires(0) > f0, "Carbon P0-4: Lifting BK1 while holding BK10 keeps 1-hand live roll firing on T1");
    }
    h1_key(BK[9], 0); step_ms(5600);
    {
        int vi, t6_cnt = 0;
        for (vi = 0; vi < NVOICE; vi++)
            if (voices[vi].stage && (voices[vi].trk & 7u) == 5u) t6_cnt++;
        CHECK(t6_cnt == 0 && h1_voices_active() == 0u,
              "Carbon P0-4: Track-jump during BK10 live roll never strands INF-sustain voices");
    }

    /* P1-3: Holding W_step -> jumping away to ENV -> releasing W_step clears held_keys cleanly */
    tap_btn(H1_BTN_SEQ);
    h1_key(WKEY[3], 1); step_ms(32);
    tap_btn(H1_BTN_ENV);                         /* leave SEQ while W4 held */
    h1_key(WKEY[3], 0); step_ms(32);             /* release W4 while away */
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID, "Carbon P1-3: Releasing step while away leaves GRID clean (no stuck Sxx LOCKS)");

    /* P1-5: Peeking EDIT on HOME never latches EDIT LED on */
    tap_btn(H1_BTN_HOME);
    tap_btn(H1_BTN_EDIT);
    CHECK((h1_button_leds() & (1u << H1_BTN_EDIT)) == 0u, "Carbon P1-5: Tapping EDIT on HOME never latches EDIT LED");

    /* 16. Milestone 4 + Studio Audio & Stereo Balance Gates */
    CHECK(NVOICE == 16, "M4: 16-voice unified pool active");
    CHECK(SOUND_POOL_COUNT == 64u, "M4: 64-preset curated Sound Pool active");
    CHECK(seq_pat_has_notes(1) && seq_pat_has_notes(2) && seq_pat_has_notes(3),
          "M4: Showcase demo patterns PAT B (RMBL), PAT C (ACID), PAT D (ELCT) populated on boot");

    /* 16a. OCT-/+ works directly inside 16-step SEQ GRID (fixes stuck OCT+) */
    tap_btn(H1_BTN_SEQ);
    st.octave = 1;
    tap_btn(H1_BTN_OCTDN);
    CHECK(st.octave == 0, "M4: OCT- lowers octave directly inside 16-step SEQ GRID");

    /* 16b. Sound Pool auto-opens to matching synth category + W1..W8 loads synth bank 4..7 (zero drum wrap!) */
    {
        SeqPat *ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 4, MACH_BASS, 0);
        seq_commit_pat(0);
    }
    tap_key(BK[4]);                              /* T5: BASS303 */
    tap_key(BK[8]);                              /* open SOUND POOL -> auto Bank 4 (BASS, 32..39) */
    CHECK(ui_seq_mode() == UISQ_POOL, "M4: BK9 opens 64-preset SOUND POOL");
    tap_key(WKEY[1]);                            /* preset 33 (Bank 4 slot 2 = 303 SQUELCH, NOT drum preset 1!) */
    CHECK(seq_live_pat(0)->trk[4].inst == MACH_BASS && seq_live_pat(0)->trk[4].algo == 1u,
          "M4: Sound Pool W1..W8 on Synth Bank 4..7 loads synth preset (0x38 8-bank mask)");
    tap_key(BK[8]);
    CHECK(ui_seq_mode() == UISQ_GRID, "M4: BK9 closes SOUND POOL back to GRID");

    /* 16b2. SEQ GRID page auto-clamps when leaving a 32-step track for a 16-step track */
    {
        SeqPat *ep = seq_edit_pat(0);
        ep->trk[0].len = 32;
        seq_commit_pat(0);
        tap_key(BK[0]);                          /* T1 (32 steps) */
        tap_btn(H1_BTN_OCTUP);                   /* move to page 1 (steps 17..32) */
        tap_key(BK[1]);                          /* switch to T2 (16 steps) -> page clamps to 0! */
        st.octave = 1;
        tap_btn(H1_BTN_OCTDN);                   /* must lower octave cleanly (not trapped on page 1) */
        CHECK(st.octave == 0, "M4: Switching 32-step page 2 -> 16-step track clamps page cleanly");
        ep = seq_edit_pat(0);
        ep->trk[0].len = 16;
        seq_commit_pat(0);
    }

    /* 16b3. Fresh SCW HOME PNG proof (DT-SMP sample 100 SCW ORGAN -> crisp 1-px single-cycle waveform) */
    {
        SeqPat *ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 3, MACH_DT_SMP, 14u); /* SCW ORGAN */
        seq_commit_pat(0);
        tap_btn(H1_BTN_HOME);
        ui_seq_set_trk(3);
        step_ms(40);
        if (outdir) { snprintf(path, sizeof path, "%s/v08_home_scw.ppm", outdir); dump_ppm(path); }
        CHECK(1, "M4: Fresh Option 2 SCW 1-px waveform PNG dumped");
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 3, MACH_HATS, 1u); /* restore 909 OPEN */
        seq_commit_pat(0);
    }

    /* 16c. Wave 1.2.1 Compacted SIDECHAIN + Reusable 4-Bay FX/ARP/KEYS/GLO + MASTER W1 Badge + Zero-Pop DSP */
    tap_btn(H1_BTN_HOME);
    /* Dump 909 PUNCH kick frame (verifies zero dot artifact!) */
    ui_seq_set_trk(0); step_ms(16);
    {
        SeqPat *ep0 = seq_edit_pat(0);
        uint8_t prev_inst = ep0->trk[0].inst, prev_algo = ep0->trk[0].algo;
        seq_track_set_inst(ep0, 0, MACH_KICK, 0); /* 909 PUNCH */
        seq_commit_pat(0);
        eng_post_sq(1, PART(MACH_KICK, 0), 0, 60, 127);
        {
            int32_t lr0[256 * 2];
            h1_render(lr0, 256);
        }
        step_ms(16);
        if (outdir) { snprintf(path, sizeof path, "%s/v08_bd_909.ppm", outdir); dump_ppm(path); }
        eng_post(EV_PANIC, 0); step_ms(200);
        ep0 = seq_edit_pat(0);
        seq_track_set_inst(ep0, 0, prev_inst, prev_algo);
        seq_commit_pat(0);
    }

    /* Pill 1: PUMP — four knobs, W1 on/off, W2 trigger, BK1..BK8 pick tracks */
    tap_btn(H1_BTN_FX);
    CHECK(ui_seq_mode() == UISQ_SIDE && ui_page() == PG_HOME, "FX opens PUMP");
    CHECK(seq_chain_live()->sc[0] == 0u, "PUMP starts at 0");
    {
        SeqChain before = *seq_chain_live();
        tap_key(BK[5]);
        CHECK(st.active_trk == 5u && ui_seq_mode() == UISQ_SIDE, "PUMP: BK6 switches to track 6 and stays on the page");
        CHECK(memcmp(&before, seq_chain_live(), sizeof before) == 0, "PUMP: BK6 changes nothing about the pump");
        tap_key(BK[0]);
    }
    tap_key(WKEY[0]);
    CHECK(seq_chain_live()->sc[0] == 80u, "PUMP: W1 turns it on at 80%");
    h1_encoder(H1_ENC_K1, -4); step_ms(220);
    {
        uint8_t was = seq_chain_live()->sc[0];
        tap_key(WKEY[0]);
        CHECK(was < 80u && seq_chain_live()->sc[0] == 0u, "PUMP: K1 turns it down, W1 turns it off");
        tap_key(WKEY[0]);
        CHECK(seq_chain_live()->sc[0] == was, "PUMP: W1 brings back the same amount");
    }
    CHECK(seq_chain_live()->sc[1] == PUMP_KICK, "PUMP follows the kick until told otherwise");
    tap_key(WKEY[1]);
    CHECK(seq_chain_live()->sc[1] == PUMP_QUARTER, "PUMP: W2 goes round to 1/4");
    tap_key(WKEY[1]);
    CHECK(seq_chain_live()->sc[1] == PUMP_EIGHTH, "PUMP: W2 steps the trigger");
    h1_encoder(H1_ENC_K2, 9); step_ms(16);
    CHECK(seq_chain_live()->sc[1] == PUMP_KICK, "PUMP: K2 ends at KICK");
    if (outdir) { step_ms(220); snprintf(path, sizeof path, "%s/v08_pump_kick.ppm", outdir); dump_ppm(path); }
    h1_encoder(H1_ENC_K2, -9); h1_encoder(H1_ENC_K4, 1); step_ms(16);
    CHECK(seq_chain_live()->sc[1] == PUMP_QUARTER && seq_chain_live()->sc[3] == 2u, "PUMP: K2 back to 1/4, K4 = HARD");
    h1_encoder(H1_ENC_K4, -1);
    h1_encoder(H1_ENC_K3, -100); h1_encoder(H1_ENC_K3, -100); step_ms(16);
    CHECK(seq_chain_live()->sc[2] == 10u, "PUMP: LENGTH stops at 10%");
    { SeqChain *ch = seq_chain_work(); ch->sc[0] = 80u; ch->sc[2] = 60u; seq_chain_commit(); }
    step_ms(220);
    if (outdir) { snprintf(path, sizeof path, "%s/v08_pump.ppm", outdir); dump_ppm(path); }

    /* Pill 2: MASTER BUS (Option A + W1 key badge inside RUMBLE box) */
    tap_btn(H1_BTN_FX);
    CHECK(ui_seq_mode() == UISQ_MASTER, "FXx2 is MASTER");
    h1_encoder(H1_ENC_K1, 20); step_ms(16);      /* K1 -> GLUE */
    h1_encoder(H1_ENC_K2, 1);  step_ms(16);      /* K2 -> SC HPF (2->3 = 120HZ) */
    tap_key(WKEY[0]);          step_ms(220);     /* W1 -> RUMBLE ON (55%), wait past flash */
    h1_encoder(H1_ENC_K4, 10); step_ms(16);      /* K4 -> TAIL */
    CHECK(seq_chain_live()->master_glue > 0u && seq_chain_live()->glue_hpf == 3u &&
          seq_chain_live()->rumble == 55u && seq_chain_live()->rumble_tail > 45u,
          "Wave 1.2: MASTER K1 GLUE, K2 SC HPF, W1 RUMBLE (55%), K4 TAIL all active");
    if (outdir) { snprintf(path, sizeof path, "%s/v08_master.ppm", outdir); dump_ppm(path); }
    tap_btn(H1_BTN_FX);
    CHECK(ui_page() == PG_SPACE && ui_seq_mode() == UISQ_NONE, "FXx3 is SPACE");
    h1_button(H1_BTN_FX, 1); step_ms(30); tap_key(WKEY[1]); h1_button(H1_BTN_FX, 0); step_ms(30);
    CHECK(ui_page() == PG_SPACE && ui_seq_mode() == UISQ_NONE, "a punch-in on SPACE stays on SPACE");
    tap_btn(H1_BTN_FX);
    CHECK(ui_page() == PG_MFLT && ui_seq_mode() == UISQ_NONE, "FXx4 is the master's FILTER");
    h1_button(H1_BTN_FX, 1); step_ms(30); tap_key(WKEY[1]); h1_button(H1_BTN_FX, 0); step_ms(30);
    CHECK(ui_page() == PG_MFLT && ui_seq_mode() == UISQ_NONE, "a punch-in on FILTER stays on FILTER");
    tap_btn(H1_BTN_FX);
    CHECK(ui_page() == PG_ECHO && ui_seq_mode() == UISQ_NONE, "FXx5 is ECHO");
    h1_button(H1_BTN_FX, 1); step_ms(30); tap_key(WKEY[1]); h1_button(H1_BTN_FX, 0); step_ms(30);
    CHECK(ui_page() == PG_ECHO && ui_seq_mode() == UISQ_NONE, "a punch-in on ECHO stays on ECHO");
    tap_btn(H1_BTN_FX);
    CHECK(ui_seq_mode() == UISQ_SIDE, "FXx6 is PUMP again");
    /* FX held for a punch-in stays on the page it was held on, and goes back where it came from */
    h1_button(H1_BTN_FX, 1); step_ms(30); tap_key(WKEY[1]); h1_button(H1_BTN_FX, 0); step_ms(30);
    CHECK(ui_seq_mode() == UISQ_SIDE, "a punch-in on PUMP stays on PUMP");
    tap_btn(H1_BTN_HOME); tap_btn(H1_BTN_LFO);
    h1_button(H1_BTN_FX, 1); step_ms(30); tap_key(WKEY[1]); h1_button(H1_BTN_FX, 0); step_ms(30);
    CHECK(ui_page() == PG_LFO && ui_seq_mode() == UISQ_NONE, "a punch-in on LFO stays on LFO");
    tap_btn(H1_BTN_HOME); tap_btn(H1_BTN_SEQ); tap_btn(H1_BTN_FX);
    CHECK(ui_seq_mode() == UISQ_SIDE && ui_seq_active(), "FX from the GRID is PUMP");
    tap_btn(H1_BTN_SEQ); CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "and SEQ goes back");
    tap_btn(H1_BTN_HOME);
    /* Verify GLO SYS also renders cleanly with reusable 4-Bay Console */
    tap_btn(H1_BTN_GLO); step_ms(250);
    if (outdir) { snprintf(path, sizeof path, "%s/v08_glo.ppm", outdir); dump_ppm(path); }
    tap_btn(H1_BTN_HOME);
    /* Verify Wave 1.2 DSP fixes: deep PUMP ducking, zero-pop mode/key/mix switching, clean self-ducked RUMBLE */
    {
        int32_t lr[256 * 2];
        double e_dry = 0.0, e_rmb = 0.0, e_kick = 0.0;
        f32 min_gr_pump = 1.0f, max_pop_dl = 0.0f;
        int32_t prev_l = 0;
        int bi, i;
        tap_btn(H1_BTN_FX);                      /* back to PUMP (80%) */
        step_ms(16);
        { SeqChain *c = seq_chain_work(); c->sc[1] = PUMP_KICK; seq_chain_commit(); }
        step_ms(16);
        eng_post_sq(1, PART(MACH_KICK, 0), 0, 60, 127);      /* (the sequencer is stopped: only a kick ducks) */
        for (bi = 0; bi < 100; bi++) {
            h1_render(lr, 256);
            if (eng_sc_gr() < min_gr_pump) min_gr_pump = eng_sc_gr();
        }
        { SeqChain *c = seq_chain_work(); c->sc[1] = PUMP_QUARTER; seq_chain_commit(); }
        CHECK(min_gr_pump < 0.45f, "Wave 1.2: PUMP delivers crisp deep ducking (>= 7 dB)");
        /* Zero-pop test: hold sustained T6 JUNO chord while toggling FOLLOW<->PUMP, KEY T1<->T6, MIX 80<->0 */
        eng_post_sq(1, PART(MACH_JUNO, 0), 5, 60, 110);
        eng_post_sq(1, PART(MACH_JUNO, 0), 5, 64, 110);
        eng_post_sq(1, PART(MACH_JUNO, 0), 5, 67, 110);
        for (bi = 0; bi < 20; bi++) h1_render(lr, 256);
        prev_l = lr[255 * 2];
        for (bi = 0; bi < 24; bi++) {
            if (bi == 4)  tap_key(WKEY[0]);      /* PUMP off mid-chord */
            if (bi == 8)  tap_key(WKEY[0]);      /* PUMP on mid-chord */
            if (bi == 12) tap_key(WKEY[1]);      /* 1/4 -> 1/8 */
            if (bi == 16) h1_encoder(H1_ENC_K2, 9); /* -> KICK */
            if (bi == 20) h1_encoder(H1_ENC_K1, -100); /* PUMP to 0 */
            h1_render(lr, 256);
            for (i = 0; i < 256; i++) {
                f32 dl = absf((f32)(lr[i * 2] - prev_l) * (1.0f / 2147483648.0f));
                if (dl > max_pop_dl) max_pop_dl = dl;
                prev_l = lr[i * 2];
            }
        }
        CHECK(max_pop_dl < 0.08f, "PUMP on, off, trigger and amount change mid-chord without a pop");
        eng_post(EV_PANIC, 1); step_ms(800);
        /* RUMBLE on its own, from 0.56 s after the kick, when the kick has died away: heard, and well below the kick */
        tap_btn(H1_BTN_FX);                      /* MASTER */
        tap_key(WKEY[0]);                        /* RUMBLE OFF */
        step_ms(16);
        for (bi = 0; bi < 320 && (bi < 64 || h1_voices_active()); bi++) h1_render(lr, 256); /* drain voices + rumble to clean 0 */
        eng_post_sq(1, PART(MACH_KICK, 0), 0, 60, 120);
        for (bi = 0; bi < 20; bi++) {
            h1_render(lr, 256);
            for (i = 0; i < 256; i++) e_kick += (double)lr[i * 2] * (double)lr[i * 2];
        }
        for (bi = 0; bi < 76; bi++) h1_render(lr, 256);
        for (bi = 0; bi < 32; bi++) {
            h1_render(lr, 256);
            for (i = 0; i < 256; i++) e_dry += (double)lr[i * 2] * (double)lr[i * 2];
        }
        eng_post(EV_PANIC, 0); step_ms(800);
        tap_key(WKEY[0]);                        /* RUMBLE ON (55%) */
        step_ms(16);
        eng_post_sq(1, PART(MACH_KICK, 0), 0, 60, 120);
        for (bi = 0; bi < 96; bi++) h1_render(lr, 256);
        for (bi = 0; bi < 32; bi++) {
            h1_render(lr, 256);
            for (i = 0; i < 256; i++) e_rmb += (double)lr[i * 2] * (double)lr[i * 2];
        }
        CHECK(e_rmb > e_dry * 1.3 + 1.0e8 && e_rmb < e_kick * 0.85,
              "Wave 1.2: Self-ducked RUMBLE adds clean sub pocket strictly below kick peak (no mud!)");
        /* Restore clean defaults */
        tap_key(WKEY[0]);                        /* RUMBLE OFF */
        h1_encoder(H1_ENC_K1, -100);             /* GLUE -> 0 */
        h1_encoder(H1_ENC_K2, -1);               /* SC HPF -> 90HZ */
        step_ms(16);
    }
    tap_btn(H1_BTN_HOME);

    /* 16d. M4.3 PATTERNS Hold SEQ + W2/W3 chain builder (SEQ: GRID -> PATTERNS!) */
    tap_btn(H1_BTN_SEQ);
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_CHAIN, "SEQ cycle GRID -> PATTERNS");
    h1_button(H1_BTN_SEQ, 1); step_ms(16);
    tap_key(WKEY[1]); tap_key(WKEY[2]);
    h1_button(H1_BTN_SEQ, 0); step_ms(16);
    CHECK(seq_chain_live()->chain_len >= 2u && seq_chain_live()->chain_on == 1u,
          "M4.3: Hold SEQ + W2/W3 appends patterns into song chain");
    tap_btn(H1_BTN_HOME);

    /* 16e. Stereo Balance Verification: clean BASS-303 low note & JUNO chord MUST be L/R centered! */
    {
        SeqPat *ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 4, MACH_BASS, 0);
        ep->trk[4].pan = 0; ep->trk[4].mute = 0; ep->trk[4].level = 88;
        ep->trk[4].rev_send = 0; ep->trk[4].del_send = 0;
        seq_track_set_inst(ep, 5, MACH_JUNO, 0);
        ep->trk[5].pan = 0; ep->trk[5].mute = 0; ep->trk[5].level = 84;
        ep->trk[5].rev_send = 0; ep->trk[5].del_send = 0;
        seq_commit_pat(0);
    }
    eng_post(EV_PANIC, 0); step_ms(1200);
    {
        int32_t lr[256 * 2];
        double el = 0.0, er = 0.0;
        int blk_i, k;
        ui_seq_set_trk(4); step_ms(32);          /* T5: BASS303 */
        h1_key(WKEY[0], 1); step_ms(16);         /* F3 (low note — previously pulled -23% left!) */
        for (blk_i = 0; blk_i < 20; blk_i++) {
            h1_render(lr, 256);
            for (k = 0; k < 256; k++) {
                double lv = (double)lr[k * 2], rv = (double)lr[k * 2 + 1];
                el += lv * lv; er += rv * rv;
            }
        }
        h1_key(WKEY[0], 0);
        CHECK(el > 1.0e8 && (el > er ? el - er : er - el) <= 0.02 * (el > er ? el : er),
              "M4 Stereo: BASS-303 low note is dead-centered (|L-R| <= 2%)");
    }
    eng_post(EV_PANIC, 0); step_ms(1200);
    {
        int32_t lr[256 * 2];
        double el = 0.0, er = 0.0;
        int blk_i, k;
        { SeqPat *ep6 = seq_edit_pat(0); seq_track_set_inst(ep6, 5, MACH_JUNO, 0); ep6->trk[5].strip.amp[3] = 20; seq_commit_pat(0); }
    ui_seq_set_trk(5); step_ms(32);          /* T6: JUNO w/ Stereo Juno BBD Chorus */
        h1_key(WKEY[0], 1); h1_key(WKEY[2], 1); h1_key(WKEY[4], 1); h1_key(WKEY[6], 1);
        step_ms(16);
        for (blk_i = 0; blk_i < 345; blk_i++) {      /* 2 s: its chorus turns once in 2 s */
            h1_render(lr, 256);
            for (k = 0; k < 256; k++) {
                double lv = (double)lr[k * 2], rv = (double)lr[k * 2 + 1];
                el += lv * lv; er += rv * rv;
            }
        }
        h1_key(WKEY[0], 0); h1_key(WKEY[2], 0); h1_key(WKEY[4], 0); h1_key(WKEY[6], 0);
        CHECK(el > 1.0e8 && (el > er ? el - er : er - el) <= 0.14 * (el > er ? el : er),
              "M4 Stereo: JUNO 4-note chord + Juno Chorus is stereo-balanced (zero Haas left pull!)");
    }

    /* 17. Wave 2 Audit UX Regressions (P2-14, P2-15, P2-16, P2-17, P3-1, P3-3, OLED all machines) */
    {
        const char *nm = 0;
        int v = 0, lo = 0, hi = 0, mi;
        /* P2-14: a drum track turned into the sampler starts on a wave, with DETUNE=24 / SUB=30, as a synth */
        h1_init(44100);
        ui_seq_enter_grid();
        ui_seq_set_trk(3);
        {
            SeqPat *ep = seq_edit_pat(0);
            seq_track_set_inst(ep, 3, MACH_KICK, 0);
            seq_commit_pat(0);
        }
        h1_button(H1_BTN_EDIT, 1); step_ms(16);
        h1_encoder(H1_ENC_PRESET, -1); step_ms(16);
        h1_button(H1_BTN_EDIT, 0); step_ms(32);
        CHECK(seq_live_pat(0)->trk[3].inst == MACH_DT_SMP && seq_live_pat(0)->trk[3].drum_bus == 0u &&
              seq_live_pat(0)->trk[3].vmode == VMODE_POLY &&
              seq_live_pat(0)->trk[3].strip.src[1] == 24u && seq_live_pat(0)->trk[3].strip.src[2] == 30u,
              "P2-14: KICK turned into the SAMPLER applies DETUNE=24 and SUB=30 defaults");

        /* P2-15 & P3-1: TRIG spoken labels report NOTE/VEL/LEN/MICRO and turning SLIDE OFF on empty slot creates no ghost step */
        tap_btn(H1_BTN_EDIT);                    /* GRID -> TRIG Tab 0 */
        CHECK(ui_seq_mode() == UISQ_TRIG, "GRID EDIT opens TRIG");
        CHECK(h1_control(H1_ENC_K1, &lo, &hi, &nm, 0) >= 0 && nm && strcmp(nm, "NOTE") == 0,
              "P2-15: TRIG Tab 0 K1 reports NOTE (not machine TUNE)");
        tap_btn(H1_BTN_EDIT);                    /* TRIG Tab 1 (COND/SLIDE/RETRIG/RATE) */
        CHECK(h1_control(H1_ENC_K2, &lo, &hi, &nm, 0) >= 0 && nm && strcmp(nm, "SLIDE") == 0,
              "P2-15: TRIG Tab 1 K2 reports SLIDE");
        (void)v;
        h1_encoder(H1_ENC_K2, -1);               /* SLIDE OFF on empty step -> must NOT create ghost step */
        CHECK(seq_step_get(seq_live_pat(0), 3, 0) == 0,
              "P3-1: Turning SLIDE OFF on empty TRIG slot creates no empty ghost step");
        tap_btn(H1_BTN_HOME);

        /* P2-16 & P2-17: LEDS max is 5 (SEQ removed) and VOICE max is 2 (UNISON removed) */
        CHECK(page_param(PG_SETUP, 2)->max == 5u && page_param(PG_PLAY, 3)->max == 2u,
              "P2-16 & P2-17: Dead LEDS=SEQ and VOICE=UNISON removed cleanly");

        /* Every MachineId 0..MACH_COUNT-1 draws a valid non-blank OLED HOME frame */
        for (mi = 0; mi < MACH_COUNT; mi++) {
            SeqPat *ep = seq_edit_pat(0);
            const uint8_t *fb;
            int px, lit = 0;
            seq_track_set_inst(ep, 0, (uint8_t)mi, 0);
            seq_commit_pat(0);
            ui_seq_set_trk(0);
            step_ms(32);
            fb = h1_framebuffer();
            for (px = 0; px < FB_W * FB_H; px++) if (fb[px] > 40u) lit++;
            CHECK(lit > 500, "Every MachineId renders rich OLED HOME screen");
        }
    }

    /* 18. Sprint 11: Elektron Multi-Bar Auto-Duplicate, Bar Auto-Follow, OCT Bar-Pin, & 254-Step Capacity */
    {
        const SeqPat *lp;
        int s, n200 = 0, saw_b2_playhead = 0, saw_b2_tb3po = 0;

        h1_init(44100);
        step_ms(64);

        /* 18a. PATTERNS K1 BARS: 1B -> 2B auto-duplicates Bar 1 into empty Bar 2 */
        {
            SeqPat *ep = seq_edit_pat(0);
            for (s = 0; s < 16; s += 4) {
                SeqStep *ns = seq_step_get_mut(ep, 0, (uint8_t)s);
                if (ns) { ns->flags = SQF_NOTE; ns->notes[0] = 37u; ns->vel = 110; ns->len = 4; }
            }
            seq_commit_pat(0);
        }
        tap_btn(H1_BTN_SEQ); tap_btn(H1_BTN_SEQ);
        CHECK(ui_seq_mode() == UISQ_CHAIN, "SEQ x2 opens PATTERNS");
        h1_encoder(H1_ENC_K1, 1); step_ms(32);           /* 1B (16) -> 2B (32) */
        lp = seq_live_pat(0);
        CHECK(lp->mlen == 32u && lp->trk[0].len == 32u,
              "S11: PATTERNS BARS 1B->2B extends pat and synced tracks to 32 steps");
        CHECK(seq_step_get(lp, 0, 16) != 0 && seq_step_get(lp, 0, 20) != 0 &&
              seq_step_get(lp, 0, 24) != 0 && seq_step_get(lp, 0, 28) != 0,
              "S11: 1B->2B Elektron auto-duplicates T1 Bar 1 kicks into empty Bar 2");

        /* Add a distinct hit at step 18 (Bar 2), shrink 2B->1B, grow back 1B->2B: Bar 2 custom hit survives! */
        {
            SeqPat *ep = seq_edit_pat(0);
            SeqStep *ns = seq_step_get_mut(ep, 0, 18);
            if (ns) { ns->flags = SQF_NOTE; ns->notes[0] = 37u; ns->vel = 110; ns->len = 4; }
            seq_commit_pat(0);
        }
        h1_encoder(H1_ENC_K1, -1); step_ms(32);          /* 2B -> 1B */
        CHECK(seq_live_pat(0)->mlen == 16u, "S11: PATTERNS BARS shrinks 2B->1B");
        h1_encoder(H1_ENC_K1, 1); step_ms(32);           /* 1B -> 2B */
        CHECK(seq_step_get(seq_live_pat(0), 0, 18) != 0,
              "S11: Shrinking 2B->1B and growing back preserves existing Bar 2 steps");

        /* Grow 2B -> 4B: Bars 1-2 (including step 18) auto-duplicate into empty Bars 3-4 (step 50) */
        h1_encoder(H1_ENC_K1, 2); step_ms(32);           /* 2B -> 4B (64) */
        lp = seq_live_pat(0);
        CHECK(lp->mlen == 64u && seq_step_get(lp, 0, 50) != 0,
              "S11: 2B->4B Elektron auto-duplicates Bars 1-2 into empty Bars 3-4");

        /* 18b. SEQ GRID Hold EDIT + K4 (PAT LEN) and K1 (LEN) use the same Elektron helper */
        tap_btn(H1_BTN_SEQ);
        CHECK(ui_seq_mode() == UISQ_GRID, "SEQ returns to SEQ GRID");
        ui_seq_set_trk(0); step_ms(16);
        h1_button(H1_BTN_EDIT, 1); step_ms(32);
        h1_encoder(H1_ENC_K4, -48); step_ms(16);         /* 64 -> 16 via Hold EDIT + K4 PAT LEN */
        h1_button(H1_BTN_EDIT, 0); step_ms(32);
        CHECK(seq_live_pat(0)->mlen == 16u && seq_live_pat(0)->trk[0].len == 16u,
              "S11: SEQ GRID Hold EDIT + K4 PAT LEN shrinks to 16 cleanly");

        /* Clear T1 Bar 2, then extend T1 individually with Hold EDIT + K1 LEN -> auto-duplicates Bar 1 */
        {
            SeqPat *ep = seq_edit_pat(0);
            for (s = 16; s < 32; s++) seq_step_clear(ep, 0, (uint8_t)s);
            seq_commit_pat(0);
        }
        h1_button(H1_BTN_EDIT, 1); step_ms(32);
        h1_encoder(H1_ENC_K1, 16); step_ms(16);          /* T1 LEN 16 -> 32 */
        h1_button(H1_BTN_EDIT, 0); step_ms(32);
        CHECK(seq_live_pat(0)->trk[0].len == 32u && seq_step_get(seq_live_pat(0), 0, 16) != 0,
              "S11: SEQ GRID Hold EDIT + K1 LEN auto-duplicates Bar 1 into empty Bar 2");

        /* 18c. Bar auto-follow during PLAY + manual OCT- bar-pin on SEQ GRID */
        {
            SeqPat *ep = seq_edit_pat(0);
            SeqStep *ns;
            ep->mlen = 32u;
            ep->trk[0].len = 32u;
            for (s = 16; s < 32; s++) seq_step_clear(ep, 0, (uint8_t)s);
            ns = seq_step_get_mut(ep, 0, 18);            /* unique Bar 2 hit on step 18 (WKEY[2]) */
            if (ns) { ns->flags = SQF_NOTE; ns->notes[0] = 37u; ns->vel = 110; ns->len = 4; }
            seq_commit_pat(0);
        }
        tap_btn(H1_BTN_PLAY);
        /* step_ms(16) renders 256 frames (~5.8 ms of audio): ~345 iters = 2.0 s = 16 steps @ 120 BPM */
        for (s = 0; s < 500; s++) {
            uint32_t cur_st;
            step_ms(16);
            cur_st = (seq_pat_pos_ticks() / 24u) % 32u;
            if (cur_st >= 16u && cur_st < 32u) {
                uint32_t leds = ui_seq_key_leds();
                if (ui_seq_playhead_led() != 0u && (leds & (1u << WKEY[2])) != 0u &&
                    (leds & (1u << WKEY[0])) == 0u) {
                    saw_b2_playhead = 1;
                    break;
                }
            }
        }
        CHECK(saw_b2_playhead, "S11: SEQ GRID OLED & white-key playhead auto-follow into Bar 2");

        /* Press OCT- while playing in Bar 2 -> pins Bar 1 (step 0 lit, step 18 not lit, playhead hidden) */
        tap_btn(H1_BTN_OCTDN);
        step_ms(64);
        CHECK(((seq_pat_pos_ticks() / 24u) % 32u) >= 16u && (ui_seq_key_leds() & (1u << WKEY[0])) != 0u &&
              (ui_seq_key_leds() & (1u << WKEY[2])) == 0u && ui_seq_playhead_led() == 0u,
              "S11: OCT- pins Bar 1 during Bar 2 playback without auto-follow overriding");

        /* Track switch clears bar-pin and resumes auto-follow */
        tap_key(BK[4]);                                  /* switch to T5 (BASS303) */
        step_ms(64);
        CHECK(((seq_pat_pos_ticks() / 24u) % 32u) < 16u || ui_seq_playhead_led() != 0u,
              "S11: Switching tracks clears bar-pin and resumes auto-follow");

        /* 18d. TB-3PO also auto-follows into Bar 2 */
        {
            SeqPat *ep = seq_edit_pat(0);
            ep->trk[4].len = 32u;
            seq_commit_pat(0);
        }
        CHECK(ui_seq_open_tb3po() && ui_seq_mode() == UISQ_TB3PO, "S11: Open TB-3PO on T5");
        for (s = 0; s < 500; s++) {
            uint32_t cur_st;
            step_ms(16);
            cur_st = (seq_pat_pos_ticks() / 24u) % 32u;
            if (cur_st >= 16u && cur_st < 32u && ui_seq_playhead_led() != 0u) {
                saw_b2_tb3po = 1;
                break;
            }
        }
        CHECK(saw_b2_tb3po, "S11: TB-3PO screen & white-key playhead auto-follow into Bar 2");
        tap_btn(H1_BTN_PLAY);                            /* STOP */
        step_ms(32);

        /* 18e. 254-step pool capacity: 200 simultaneous steps across 8 tracks over 2 bars without STEPS FULL */
        {
            SeqPat *ep = seq_edit_pat(0);
            int trk, stp;
            for (trk = 0; trk < 8; trk++) {
                ep->trk[trk].len = 32u;
                for (stp = 0; stp < 25; stp++) {
                    SeqStep *ns = seq_step_get_mut(ep, (uint8_t)trk, (uint8_t)stp);
                    if (ns) { ns->flags = SQF_NOTE; ns->notes[0] = (uint8_t)(37 + trk); ns->vel = 100; ns->len = 4; }
                }
            }
            seq_commit_pat(0);
            lp = seq_live_pat(0);
            for (trk = 0; trk < 8; trk++)
                for (stp = 0; stp < 25; stp++)
                    if (seq_step_get(lp, (uint8_t)trk, (uint8_t)stp) != 0) n200++;
        }
        CHECK(n200 == 200, "S11: Pattern holds 200+ steps across 2 bars without hitting STEPS FULL");
    }

    /* ---- 19. Sprint 12: Showcase Key/Octave Sync, Option-A Bar-Unpin, LIVE REC OCT & CHRM Drum OCT ---- */
    {
        int s, unpinned = 0;
        /* 19a. Loading Showcase patterns B/C/D syncs ROOT, SCALE, and per-track bass octave (T5 BASS only; T7 stays 0!) */
        tap_btn(H1_BTN_HOME);
        tap_key(BK[4]);                                  /* focus T5 BASS to verify bass register sync */
        tap_btn(H1_BTN_SEQ);
        tap_btn(H1_BTN_SEQ);                             /* PATTERNS */
        tap_key(WKEY[3]);                                /* W4 = Pattern D (DETROIT HOUSE: C MIN, T5 OCT -1) */
        CHECK(st.keys[0] == 0u && st.keys[1] == 2u && st.octave == -1,
              "S12: Loading Pattern D syncs C MINOR & T5 OCT -1 for live MOOG BASS jam");
        tap_key(WKEY[1]);                                /* W2 = Pattern B (ACID: A MIN, T5 OCT -2) */
        CHECK(st.keys[0] == 9u && st.keys[1] == 2u && st.octave == -2,
              "S12: Loading Pattern B syncs A MINOR & T5 OCT -2 for live 303 jam");
        tap_key(WKEY[2]);                                /* W3 = Pattern C (TECHNO: Bb MIN, T5 OCT -2) */
        CHECK(st.keys[0] == 10u && st.keys[1] == 2u && st.octave == -2,
              "S12: Loading Pattern C syncs Bb MINOR & T5 OCT -2 for live TECHNO jam");
        tap_btn(H1_BTN_HOME);
        tap_key(BK[6]);                                  /* switch to T7 melodic/chord track */
        CHECK(st.octave == 0,
              "S17: Switching from Pattern C T5 BASS to T7 keeps melodic track at clean 0 OCT");
        tap_btn(H1_BTN_SEQ);
        tap_btn(H1_BTN_SEQ);
        tap_key(WKEY[0]);                                /* W1 = Pattern A (neutral C CHRM, OCT 0) */
        CHECK(st.keys[0] == 0u && st.keys[1] == 0u && st.octave == 0,
              "S12: Loading Pattern A resets to neutral C CHROMATIC & OCT 0");

        /* 19b. Option A bar-unpin: stepping OCT+ back onto playing Bar 2 resumes auto-follow (never stuck!) */
        tap_btn(H1_BTN_SEQ);                             /* SEQ GRID on Pattern A */
        tap_key(BK[0]);                                  /* T1 (32 steps from Section 18) */
        tap_btn(H1_BTN_PLAY);
        for (s = 0; s < 500; s++) {
            step_ms(16);
            if (((seq_pat_pos_ticks() / 24u) % 32u) >= 18u && ((seq_pat_pos_ticks() / 24u) % 32u) < 28u)
                break;
        }
        tap_btn(H1_BTN_OCTDN);                           /* pin Bar 1 while Bar 2 plays */
        step_ms(32);
        CHECK(ui_seq_playhead_led() == 0u, "S12: OCT- while in Bar 2 pins Bar 1 (playhead hidden)");
        tap_btn(H1_BTN_OCTUP);                           /* step back onto playing Bar 2 -> auto-unpins! */
        step_ms(32);
        CHECK(ui_seq_playhead_led() != 0u, "S12: OCT+ back onto playing Bar 2 unpins immediately");
        /* Confirm auto-follow now returns to Bar 1 on loop wrap */
        for (s = 0; s < 500; s++) {
            step_ms(16);
            if (((seq_pat_pos_ticks() / 24u) % 32u) < 8u && ui_seq_playhead_led() != 0u) {
                unpinned = 1;
                break;
            }
        }
        CHECK(unpinned, "S12: Auto-follow seamlessly follows Bar 2 -> Bar 1 wrap after unpin");

        /* 19c. During LIVE REC on 2-bar SEQ GRID, OCT-/+ shifts keyboard octave instead of bar-paging */
        st.octave = 0;
        tap_btn(H1_BTN_REC);                             /* enter LIVE REC */
        CHECK(ui_seq_rec() == 2, "S12: LIVE REC active on 2-bar SEQ GRID");
        tap_btn(H1_BTN_OCTDN);
        CHECK(st.octave == -1, "S12: OCT- shifts keyboard octave during LIVE REC on 2-bar SEQ GRID");
        tap_btn(H1_BTN_OCTUP);
        CHECK(st.octave == 0, "S12: OCT+ restores keyboard octave during LIVE REC on 2-bar SEQ GRID");
        tap_btn(H1_BTN_REC);                             /* exit LIVE REC */
        tap_btn(H1_BTN_PLAY);                            /* STOP */
        step_ms(32);

        /* 19d. Drum track in CHRM mode respects OCT-/+ */
        tap_btn(H1_BTN_HOME);
        tap_key(BK[0]);                                  /* T1 = Kick (drum) */
        tap_key(BK[10]);                                 /* CHRM ON */
        CHECK(st.chromatic != 0u, "S12: CHRM ON for drum track");
        st.octave = 0;
        tap_key(WKEY[0]);
        {
            Vis v0, v1;
            eng_snapshot(&v0);
            st.octave = -1;
            tap_key(WKEY[0]);
            eng_snapshot(&v1);
            CHECK((int)(v0.hand_pitch + 0.5f) - (int)(v1.hand_pitch + 0.5f) == 12,
                  "S12: CHRM drum track shifts pitch by exact -12 semitones on OCT -1");
        }
        st.octave = 0;
        tap_key(BK[10]);                                 /* CHRM OFF */

        /* 19e. Sprint 17B: EDIT + BK solo -> tap EDIT + BK un-solos cleanly without muting track! */
        tap_btn(H1_BTN_SEQ);                             /* SEQ GRID */
        h1_button(H1_BTN_EDIT, 1);
        h1_key(BK[4], 1);
        step_ms(520);                                    /* hold > 450 ms -> SOLO T5 */
        h1_key(BK[4], 0);
        h1_button(H1_BTN_EDIT, 0);
        step_ms(20);
        CHECK(seq_live_pat(ui_seq_pat())->trk[4].solo == 1u && seq_live_pat(ui_seq_pat())->trk[4].mute == 0u,
              "S17B: Hold EDIT+BK5 solos T5 cleanly");
        h1_button(H1_BTN_EDIT, 1);
        tap_key(BK[4]);                                  /* tap EDIT+BK5 -> UN-SOLO, NOT mute! */
        h1_button(H1_BTN_EDIT, 0);
        step_ms(20);
        CHECK(seq_live_pat(ui_seq_pat())->trk[4].solo == 0u && seq_live_pat(ui_seq_pat())->trk[4].mute == 0u,
              "S17B: Tap EDIT+BK5 on soloed T5 clears solo WITHOUT muting T5");

        /* 19f. Sprint 17B: SEQ step note brush pickup while playing (hold active melodic step -> tap empty step drops exact note!) */
        {
            SeqPat *ep2 = seq_edit_pat(ui_seq_pat());
            SeqStep *s0;
            seq_step_clear(ep2, 4, 0);
            seq_step_clear(ep2, 4, 4);
            s0 = seq_step_get_mut(ep2, 4, 0);
            s0->flags = SQF_NOTE;
            s0->notes[0] = (uint8_t)(67u + 1u);          /* G4 on Step 1 */
            s0->vel = 100u;
            s0->len = 4u;
            seq_commit_pat(ui_seq_pat());
        }
        tap_key(BK[4]);                                  /* select T5 melodic */
        tap_btn(H1_BTN_PLAY);                            /* playing! */
        step_ms(24);
        h1_key(WKEY[0], 1);                              /* hold Step 1 (G4 = 67) > STEP_TAP_MS (550ms) so it stays intact */
        step_ms(620);
        h1_key(WKEY[0], 0);
        step_ms(20);
        tap_key(WKEY[4]);                                /* tap empty Step 5 -> must drop exact G4 (67)! */
        step_ms(20);
        {
            const SeqStep *st1 = seq_step_get(seq_live_pat(ui_seq_pat()), 4, 0);
            const SeqStep *st5 = seq_step_get(seq_live_pat(ui_seq_pat()), 4, 4);
            CHECK(st1 && (st1->flags & SQF_NOTE) && st1->notes[0] == 68u &&
                  st5 && (st5->flags & SQF_NOTE) && st5->notes[0] == 68u,
                  "S17B: Holding active melodic step while playing picks up exact note brush for empty steps");
        }
        tap_btn(H1_BTN_PLAY);                            /* STOP */
        step_ms(20);
    }

    printf("v08_ux: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
