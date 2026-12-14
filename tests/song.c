/* tests/song.c - Carbon Song Mode v2 (PM_SONG, Flat 16-Row Elektron Playlist + H1SQ v5 + Voice-Tail Freeze) */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "h1.h"
#include "internal.h"
#include "seq.h"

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

static void chord_btn(int a, int b)
{
    h1_button(a, 1); go(64); step_ms(25u);
    h1_button(b, 1); go(128); step_ms(25u);
    h1_button(b, 0); h1_button(a, 0); go(128); step_ms(25u);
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
    const SqSong *sg;
    SqInfo si;
    int prow = 0, prep = 0, pq = -1;
    uint32_t leds, sz;
    uint8_t *blob;

    h1_init(44100u);
    go(256);
    step_ms(16u);

    /* 1. Put a kick on P1 step 0 and a snare on P2 step 0 so both patterns are used */
    sq_post(SQ_DRUM, 0, 0, 1);
    go(256);
    sq_post(SQ_PATTERN, 1, 0, 0);
    go(256);
    sq_post(SQ_DRUM, 0, 2, 1);
    go(256);
    sq_post(SQ_PATTERN, 0, 0, 0);
    go(256);

    /* 2. Enter PM_SONG via SEQ + REC */
    chord_btn(H1_BTN_SEQ, H1_BTN_REC);
    leds = h1_button_leds();
    assert((leds & (1u << H1_BTN_SEQ)) != 0u);
    assert((leds & (1u << H1_BTN_REC)) != 0u);
    step_ms(32u);
    assert(lit_pixels() > 1500); /* empty state renders cleanly */

    /* 3. Build 4 rows: W1 adds Row 01 (P1, auto-enables SONG mode), BK5 adds Rows 02..04 */
    h1_key(0, 1); h1_key(0, 0); go(256); /* W1 -> Row 01: P1 2X */
    sg = sq_song();
    assert(sg->len == 1 && sg->mode == SQ_SONG_PLAY && sg->row[0].pat == 0 && sg->row[0].reps == 2);

    /* Change Row 01 reps to 1X via K2 (-1) so playback advances quickly in test */
    h1_encoder(H1_ENC_K2, -1); go(256);
    assert(sg->row[0].reps == 1);

    /* BK5 (key 10) -> Row 02: defaults to P2 1X */
    h1_key(10, 1); h1_key(10, 0); go(256);
    assert(sg->len == 2 && sg->cur == 1 && sg->row[1].pat == 1);

    /* BK5 -> Row 03, set PAT = P2 via BK2 (key 3), FILL = LAST via BK10 (key 22) */
    h1_key(10, 1); h1_key(10, 0); go(256);
    h1_key(3, 1); h1_key(3, 0); go(256);
    h1_key(22, 1); h1_key(22, 0); go(256);
    assert(sg->len == 3 && sg->row[2].pat == 1 && sg->row[2].flags == 1);

    /* BK5 -> Row 04, set PAT = P1 via BK1 (key 1) */
    h1_key(10, 1); h1_key(10, 0); go(256);
    h1_key(1, 1); h1_key(1, 0); go(256);
    assert(sg->len == 4 && sg->row[3].pat == 0);

    /* 4. Per-row track mutes on Row 01 via EDIT + W2 (key 2), without mutating PAT->trk[1].mute */
    h1_key(0, 1); h1_key(0, 0); go(256); /* select Row 01 */
    assert(sg->cur == 0);
    h1_button(H1_BTN_EDIT, 1); step_ms(20u);
    h1_key(2, 1); h1_key(2, 0); go(256); /* W2 = Track 2 mute */
    h1_button(H1_BTN_EDIT, 0); step_ms(20u);
    assert((sg->row[0].mute & (1u << 1)) != 0u);
    assert((sq_pattern()->trk[1].mute & 1u) == 0u); /* underlying pattern untouched! */

    /* Render PM_SONG with 4 rows & mutes */
    step_ms(32u);
    assert(lit_pixels() > 3000);

    /* 5. Play Song -> verify auto-step from Row 01 (P1) into Row 02 (P2) */
    h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0);
    go(1024);
    sq_song_state(&prow, &prep, &pq);
    assert(prow == 0);

    /* At 112 BPM, 16 steps (1 bar) = 4 beats = 4 * 60/112 * 44100 ~= 94500 samples */
    go(100000);
    sq_song_state(&prow, &prep, &pq);
    sq_info(&si);
    assert(prow == 1 && si.pat == 1); /* auto-advanced to Row 02 (P2)! */

    /* 6. Queue live jump to Row 04 via W4 (key 6) -> verify Q> and bar-quantized transition */
    h1_key(6, 1); h1_key(6, 0); go(256);
    sq_song_state(&prow, &prep, &pq);
    assert(pq == 3);
    go(100000);
    sq_song_state(&prow, &prep, &pq);
    sq_info(&si);
    assert(prow == 3 && pq == -1 && si.pat == 0); /* jumped cleanly to Row 04 (P1)! */

    /* 7. HOME returns to live synth screen while Song keeps playing with HUD badge */
    h1_button(H1_BTN_HOME, 1); h1_button(H1_BTN_HOME, 0);
    step_ms(32u);
    sq_info(&si);
    assert(si.playing == 1);
    assert(lit_pixels() > 1500);

    /* Stop playback */
    h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0);
    go(256);

    /* 8. H1SQ v5 save/reload roundtrip preserves SqSong completely */
    sz = h1_bank_size();
    blob = (uint8_t *)malloc(sz);
    assert(blob != NULL);
    h1_bank_read(0, blob, sz);
    assert(blob[4] == 5);

    h1_bank_clear();
    assert(sq_song()->len == 0 && sq_song()->mode == SQ_SONG_OFF);

    /* 9. Empty-song MUTE EDIT guard: tapping EDIT on 00/16 must not block W1 adding Row 01 */
    h1_button(H1_BTN_SEQ, 1); step_ms(20u);
    h1_button(H1_BTN_REC, 1); step_ms(20u);
    h1_button(H1_BTN_REC, 0); h1_button(H1_BTN_SEQ, 0); step_ms(20u);
    h1_button(H1_BTN_EDIT, 1); step_ms(20u); h1_button(H1_BTN_EDIT, 0); step_ms(20u);
    h1_key(0, 1); h1_key(0, 0); go(256);
    assert(sq_song()->len == 1);
    h1_bank_clear();

    assert(h1_bank_load(blob, sz) == 0);
    sg = sq_song();
    assert(sg->len == 4 && sg->mode == SQ_SONG_PLAY);
    assert(sg->row[0].pat == 0 && sg->row[0].reps == 1 && (sg->row[0].mute & (1u << 1)) != 0u);
    assert(sg->row[2].pat == 1 && sg->row[2].flags == 1);
    assert(sg->row[3].pat == 0);
    free(blob);

    printf("song: ALL PASS\n");
    return 0;
}
