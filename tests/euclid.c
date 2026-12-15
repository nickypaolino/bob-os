/* tests/euclid.c - Euclidean Sequencer (PM_EUCLID Combo 3) verification */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "h1.h"
#include "internal.h"
#include "seq.h"

static uint32_t g_ms = 100u;

static void step_ms(uint32_t dt)
{
    g_ms += dt;
    h1_frame(g_ms);
}

static void go(int n)
{
    int32_t b[256];
    while (n > 0) {
        int m = n > 128 ? 128 : n;
        h1_render(b, (uint32_t)m);
        n -= m;
    }
}

static int pop64(uint64_t x)
{
    int c = 0;
    while (x) { c += (int)(x & 1ULL); x >>= 1; }
    return c;
}

static void tap_btn(int btn)
{
    h1_button(btn, 1);
    go(128);
    step_ms(40u);
    h1_button(btn, 0);
    go(128);
    step_ms(40u);
}

static void chord_btn(int a, int b)
{
    h1_button(a, 1);
    go(64);
    step_ms(30u);
    h1_button(b, 1);
    go(128);
    step_ms(30u);
    h1_button(b, 0);
    h1_button(a, 0);
    go(128);
    step_ms(40u);
}

int main(void)
{
    int i, hits;
    uint32_t leds;

    h1_init(44100u);
    go(256);
    step_ms(16u);

    /* 1. Bjorklund mask invariants */
    assert(sq_bjorklund_mask(0, 16) == 0ULL);
    assert(sq_bjorklund_mask(16, 16) == 0xFFFFULL);
    assert(sq_bjorklund_mask(4, 16) == 0x1111ULL);
    assert(pop64(sq_bjorklund_mask(3, 8)) == 3);
    assert(pop64(sq_bjorklund_mask(5, 16)) == 5);
    assert(pop64(sq_bjorklund_mask(7, 16)) == 7);
    assert(pop64(sq_bjorklund_mask(13, 64)) == 13);

    /* 2. Bare ARP still opens PG_ARP (non-regression of step3.c) */
    tap_btn(H1_BTN_ARP);
    assert(h1_page() == PG_ARP);
    tap_btn(H1_BTN_HOME);
    assert(h1_page() == PG_HOME);

    /* 3. Switch to Track 2 (COZY, synth) and enter PM_EUCLID via SEQ + ARP */
    sq_post(SQ_SELECT, 1, 0, 0);
    go(256);
    assert(!sq_is_drum(1));

    chord_btn(H1_BTN_SEQ, H1_BTN_ARP);
    assert(h1_page() == PG_HOME);
    leds = h1_button_leds();
    assert((leds & (1u << H1_BTN_SEQ)) != 0u);
    assert((leds & (1u << H1_BTN_ARP)) != 0u);

    /* Play a 3-note motif on keys -> populates live pool & writes 5 pulses on 16 steps */
    h1_key(7, 1);  go(128); h1_key(7, 0);  go(128); /* C4 (60) */
    h1_key(11, 1); go(128); h1_key(11, 0); go(128); /* E4 (64) */
    h1_key(14, 1); go(128); h1_key(14, 0); go(128); /* G4 (67) */
    go(256);

    hits = 0;
    for (i = 0; i < 16; i++)
        if (sq_step(1, i)->flags & SQF_TRIG)
            hits++;
    assert(hits == 5);

    /* Switch ORDER (K4) to CHORD (5 clicks from PLAYED=0 -> CHORD=5) */
    for (i = 0; i < 5; i++) {
        h1_encoder(H1_ENC_K4, 1);
        go(128);
    }
    go(256);
    for (i = 0; i < 16; i++) {
        const SqStep *q = sq_step(1, i);
        if (q->flags & SQF_TRIG) {
            assert(q->note[0] != 0 && q->note[1] != 0 && q->note[2] != 0);
            break;
        }
    }
    assert(i < 16);

    /* Render synth CORE & SPICE frames headlessly */
    step_ms(16u);
    {
        const uint8_t *fb = h1_framebuffer();
        int nz = 0;
        for (i = 0; i < 240 * 240; i++)
            if (fb[i]) nz++;
        assert(nz > 1000);
    }
    tap_btn(H1_BTN_EDIT); /* toggle to SPICE */
    h1_encoder(H1_ENC_K1, -10); /* PROB < 100% */
    h1_encoder(H1_ENC_K3, 50);  /* SLIDE % */
    go(256);
    step_ms(16u);

    /* Atomic EDIT + OCT- undo reverts the entire Euclidean session on Track 2! */
    chord_btn(H1_BTN_EDIT, H1_BTN_OCTDN);
    go(256);
    hits = 0;
    for (i = 0; i < 16; i++)
        if (sq_step(1, i)->flags & SQF_TRIG)
            hits++;
    assert(hits == 0);

    /* Exit PM_EUCLID via HOME */
    tap_btn(H1_BTN_HOME);
    leds = h1_button_leds();
    assert((leds & (1u << H1_BTN_ARP)) == 0u);

    /* 4. Drum track (Track 1, BONK): non-destructive layering + per-lane ratchets */
    sq_post(SQ_SELECT, 0, 0, 0);
    go(256);
    assert(sq_is_drum(0));

    /* Place manual Snare (drum 2) on step 4 */
    sq_post(SQ_DRUM, 4, 2, 1);
    go(256);
    assert((sq_drum_bits(sq_step(0, 4)) & (1 << 2)) != 0);

    /* Enter PM_EUCLID on Drum track, pick Kick (BK1 = key 1), turn K2 (PULSES) */
    chord_btn(H1_BTN_SEQ, H1_BTN_ARP);
    h1_key(1, 1); go(64); h1_key(1, 0); go(64); /* BK1 = Kick (lane 0) */
    h1_encoder(H1_ENC_K2, -1); /* 5 -> 4 pulses (4-on-the-floor: steps 0, 4, 8, 12) */
    go(256);

    /* Verify Kick is on steps 0, 4, 8, 12 AND Snare on step 4 is STILL preserved! */
    assert((sq_drum_bits(sq_step(0, 0)) & (1 << 0)) != 0);
    assert((sq_drum_bits(sq_step(0, 4)) & (1 << 0)) != 0);
    assert((sq_drum_bits(sq_step(0, 4)) & (1 << 2)) != 0); /* Snare preserved! */

    /* Tap EDIT -> SPICE, turn K3 (RATCHET) to 2 (2X) */
    tap_btn(H1_BTN_EDIT);
    h1_encoder(H1_ENC_K3, 1);
    h1_encoder(H1_ENC_K3, 1);
    go(256);
    assert(sq_lock_get(0, 0, SQP_DRUM_RAT(0)) == 2);

    /* Render drum SPICE & CORE frames headlessly */
    step_ms(16u);
    tap_btn(H1_BTN_EDIT);
    step_ms(16u);

    printf("euclid: ALL PASS\n");
    return 0;
}
