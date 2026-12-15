/* tests/settings.c - Unified 5-Tab Settings Hub (Mock C, EDIT+GLO) + PG_MIDI/PG_PLAY 1/2 Latch */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "h1.h"
#include "internal.h"

static uint32_t g_ms = 100u;
static void step_ms(uint32_t dt) { g_ms += dt; h1_frame(g_ms); }
static void go(int n)
{
    int32_t b[256];
    while (n > 0) {
        int m = n > 128 ? 128 : n;
        h1_render(b, (uint32_t)m);
        n -= m;
    }
}

static int lit_pixels(void)
{
    const uint8_t *fb = h1_framebuffer();
    int i, nz = 0;
    for (i = 0; i < 240 * 240; i++)
        if (fb[i]) nz++;
    return nz;
}

int main(void)
{
    int tab;
    h1_init(44100u);
    go(256);
    step_ms(16u);

    /* 1. Open Settings Hub via EDIT + GLO */
    assert(h1_settings_open() == 0);
    h1_button(H1_BTN_EDIT, 1); step_ms(20u);
    h1_button(H1_BTN_GLO, 1); step_ms(20u);
    h1_button(H1_BTN_GLO, 0); h1_button(H1_BTN_EDIT, 0);
    assert(h1_settings_open() == 1);
    assert(h1_page() <= 10);

    /* 2. Render all 5 tabs via OCT+ / SELECT and verify non-blank Mock C canvas */
    for (tab = 0; tab < 5; tab++) {
        step_ms(32u);
        assert(lit_pixels() > 2000);
        if (tab < 4) {
            h1_button(H1_BTN_OCTUP, 1); step_ms(20u);
            h1_button(H1_BTN_OCTUP, 0); step_ms(20u);
        }
    }

    /* 3. Tab 4 (SYS) + HOLD EDIT -> K1 toggles OPT_EGGS, K3 (-1) ignored, K3 (+1 twice) resets instrument */
    h1_button(H1_BTN_EDIT, 1); step_ms(20u);
    h1_encoder(H1_ENC_K1, 1); step_ms(20u);
    assert(opt[OPT_EGGS] == 1);
    h1_encoder(H1_ENC_K3, -1); step_ms(20u); /* CCW bump ignored */
    assert(h1_settings_open() == 1 && h1_boot_stage() == 0);
    h1_encoder(H1_ENC_K3, 1); step_ms(20u);  /* 1st CW turn arms RESET INST */
    h1_encoder(H1_ENC_K3, 1); step_ms(20u);  /* 2nd CW turn confirms RESET INST */
    h1_button(H1_BTN_EDIT, 0);
    assert(h1_settings_open() == 1);
    /* Close Settings Hub via HOME (on release), then tap SAVE to open Cartridge Bay */
    h1_button(H1_BTN_HOME, 1); step_ms(20u); h1_button(H1_BTN_HOME, 0); step_ms(20u);
    assert(h1_settings_open() == 0);
    h1_button(H1_BTN_SAVE, 1); step_ms(20u); h1_button(H1_BTN_SAVE, 0); step_ms(20u);
    assert(h1_boot_stage() == 2);
    h1_button(H1_BTN_HOME, 1); step_ms(20u); h1_button(H1_BTN_HOME, 0); step_ms(20u);
    assert(h1_boot_stage() == 0);

    /* 4. Re-open Settings Hub, switch to Tab 1 (STUDIO) & Tab 2 (DSP), edit MIDI & 6T/16V */
    h1_button(H1_BTN_EDIT, 1); step_ms(20u);
    h1_button(H1_BTN_GLO, 1); step_ms(20u);
    h1_button(H1_BTN_GLO, 0); h1_button(H1_BTN_EDIT, 0);
    assert(h1_settings_open() == 1);
    /* Currently on Tab 4 -> wrap to Tab 0 -> Tab 1 (STUDIO) via SELECT */
    h1_encoder(H1_ENC_SELECT, 1); /* 4 -> 0 */
    h1_encoder(H1_ENC_SELECT, 1); /* 0 -> 1 (STUDIO) */
    h1_encoder(H1_ENC_K1, 1);     /* MODE = MULTI */
    h1_encoder(H1_ENC_K2, -1);    /* AUTO wraps 0 (OFF) -> 16 (CH16) in 1 CCW click */
    assert(opt[OPT_AUTO_CH] == 16);
    h1_encoder(H1_ENC_K2, 1);     /* 16 -> 0 */
    assert(opt[OPT_AUTO_CH] == 0);
    h1_encoder(H1_ENC_K2, 16);    /* 0 -> 1 (1 turn = +1 detent) */
    h1_encoder(H1_ENC_K3, 3);     /* CLK = EXT+T */
    h1_encoder(H1_ENC_K4, 1);     /* MAP = GM */
    assert(opt[OPT_MIDI_MODE] == 1);
    assert(opt[OPT_AUTO_CH] == 1); /* 1 turn = +1 detent */
    assert(opt[OPT_CLK] == 1);
    assert(opt[OPT_MAP] == 1);
    step_ms(32u);
    assert(lit_pixels() > 2500);

    /* Tab 2 (DSP): toggle 6T/16V & CC16 macro */
    h1_encoder(H1_ENC_SELECT, 1); /* 1 -> 2 (DSP) */
    h1_encoder(H1_ENC_K1, 1);     /* LAYOUT = 6T/16V */
    h1_encoder(H1_ENC_K2, 1);     /* MACRO = MIX */
    go(256);
    assert(opt[OPT_LAYOUT] == 1);
    assert(opt[OPT_MACRO] == 1);
    assert(sq_tracks_active() == 6);
    step_ms(32u);

    /* 4b. Verify Settings Hub opt[] edits persist across h1_state() -> h1_state_load() */
    {
        uint32_t sz = 0;
        const void *blob = h1_state(&sz);
        static uint8_t copy[8192];
        assert(sz > 0 && sz <= sizeof copy);
        for (tab = 0; tab < (int)sz; tab++)
            copy[tab] = ((const uint8_t *)blob)[tab];
        h1_button(H1_BTN_HOME, 1); h1_button(H1_BTN_HOME, 0);
        h1_init(44100u);
        assert(h1_state_load(copy, sz) == 0);
        assert(opt[OPT_MIDI_MODE] == 1);
        assert(opt[OPT_AUTO_CH] == 1);
        assert(opt[OPT_CLK] == 1);
        assert(opt[OPT_MAP] == 1);
        assert(opt[OPT_LAYOUT] == 1);
        assert(opt[OPT_MACRO] == 1);
        /* Re-open Settings Hub for remaining checks */
        h1_button(H1_BTN_EDIT, 1); step_ms(20u);
        h1_button(H1_BTN_GLO, 1); step_ms(20u);
        h1_button(H1_BTN_GLO, 0); h1_button(H1_BTN_EDIT, 0);
        assert(h1_settings_open() == 1);
    }

    /* 5. Keys remain live playable inside Settings Hub */
    h1_key(7, 1); go(256);
    assert(h1_voices_active() > 0u);
    h1_key(7, 0); go(256);

    /* 6. HOME closes Settings Hub cleanly */
    h1_button(H1_BTN_HOME, 1); h1_button(H1_BTN_HOME, 0);
    assert(h1_settings_open() == 0);

    /* 7. PG_MIDI OCT+ 1/2 sub-page latch works without breaking SELECT page ring */
    h1_button(H1_BTN_ARP, 1); step_ms(20u); h1_button(H1_BTN_ARP, 0); step_ms(20u);
    h1_encoder(H1_ENC_SELECT, 1); /* PG_ARP -> PG_SEQ */
    h1_encoder(H1_ENC_SELECT, 1); /* PG_SEQ -> PG_MIDI */
    assert(h1_page() == PG_MIDI);
    h1_button(H1_BTN_OCTUP, 1); step_ms(20u); h1_button(H1_BTN_OCTUP, 0); step_ms(20u); /* latch MIDI 2 */
    h1_encoder(H1_ENC_K1, -1); /* MODE: 1 -> 0 (LEG) via latched MIDI 2! */
    assert(opt[OPT_MIDI_MODE] == 0);

    printf("settings: ALL PASS\n");
    return 0;
}
