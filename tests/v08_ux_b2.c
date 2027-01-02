/* BOB-OS V08 UX Build 2 Verification Gate:
 *   1. Bit-0 dual-ramp palette (ICE / DUSK / WHITE, pal[0]==pal[1]==0, BRIGHT scaling, force_full)
 *   2. ALL Bit-0 gfx.c & ui.c rules (G_MAX, G_PAINT zero gray rim & white-on-accent, G_ADD, put_soft, g_fade, shade_disc)
 *   3. Saira Condensed / Extra Condensed font pack (all 5 sizes, narrow #, 24->17->16 auto-step, header overflow)
 *   4. Reference header (y 0..30) & 4-knob strip (y 181..239) PPM renders + live screen band/hairline audit
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/gfx.h"
#include "../core/ui_font.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"

static int pass_n, fail_n;
#define CHECK(cond, ...) do { \
    if (cond) { pass_n++; } \
    else { fail_n++; fprintf(stderr, "FAIL (line %d): ", __LINE__); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } \
} while (0)

static const uint8_t WKEY[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const uint8_t BK[11]   = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};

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

static void dummy_blit(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }

static int count_orphaned_one(const uint8_t *fb)
{
    int i, n = 0;
    for (i = 0; i < FB_W * FB_H; i++)
        if (fb[i] == 1u) n++;
    return n;
}

static void dump_ppm_raw(const char *path, const uint8_t *fb, const uint16_t *pal)
{
    FILE *f = fopen(path, "wb");
    int i;
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", FB_W, FB_H);
    for (i = 0; i < FB_W * FB_H; i++) {
        uint16_t c = pal[fb[i]];
        uint8_t rgb[3];
        rgb[0] = (uint8_t)((((c >> 11) & 31u) * 255u + 15u) / 31u);
        rgb[1] = (uint8_t)((((c >> 5)  & 63u) * 255u + 31u) / 63u);
        rgb[2] = (uint8_t)(((c & 31u) * 255u + 15u) / 31u);
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void check_live_chrome(const char *name)
{
    const uint8_t *fb = h1_framebuffer();
    int x, y, hdr_bad = 0, strip_bad = 0, div_bad = 0, mid_lit = 0, ones = 0;
    for (x = 0; x < FB_W; x++) {
        if (fb[30 * FB_W + x] != G_G2) hdr_bad++;
        if (fb[181 * FB_W + x] != G_G2) strip_bad++;
    }
    for (y = 182; y < FB_H; y++) {
        if (fb[y * FB_W + 60] != G_G2) div_bad++;
        if (fb[y * FB_W + 120] != G_G2) div_bad++;
        if (fb[y * FB_W + 180] != G_G2) div_bad++;
    }
    for (y = 31; y < 181; y++)
        for (x = 0; x < FB_W; x++)
            if (fb[y * FB_W + x] > 1u) mid_lit++;
    ones = count_orphaned_one(fb);
    CHECK(hdr_bad == 0, "%s: y=30 header hairline intact (bad=%d)", name, hdr_bad);
    CHECK(strip_bad == 0, "%s: y=181 strip hairline intact (bad=%d)", name, strip_bad);
    CHECK(div_bad == 0, "%s: strip dividers x=60,120,180 intact (bad=%d)", name, div_bad);
    CHECK(mid_lit > 0, "%s: middle picture draws inside y=31..180 (lit=%d)", name, mid_lit);
    CHECK(ones == 0, "%s: zero orphaned 1 pixels in framebuffer (got %d)", name, ones);
}

int main(int argc, char **argv)
{
    const char *outdir = argc > 1 ? argv[1] : 0;
    char path[256];

    /* ==== 1. Bit-0 Dual-Ramp Palette Tables & Brightness Scaling ==== */
    {
        uint16_t p[256];
        int ci, bp;
        ui_pal_fill(p, UI_PAL_ICE, 100);
        CHECK(p[0] == 0x0000u && p[1] == 0x0000u, "ICE 100%%: pal[0]==pal[1]==0x0000");
        CHECK(p[G_G2]  == 0x3186u, "ICE 100%%: G_G2(50)==0x3186 (got 0x%04x)", p[G_G2]);
        CHECK(p[G_DK3] == 0x7BEFu, "ICE 100%%: G_DK3(128)==0x7BEF (got 0x%04x)", p[G_DK3]);
        CHECK(p[G_G1]  == 0xA513u, "ICE 100%%: G_G1(168)==0xA513 (got 0x%04x)", p[G_G1]);
        CHECK(p[G_WH]  == 0xF7BDu, "ICE 100%%: G_WH(254)==0xF7BD (got 0x%04x)", p[G_WH]);
        CHECK(p[G_AC]  == 0x8E3Du, "ICE 100%%: G_AC(255)==0x8E3D (got 0x%04x)", p[G_AC]);

        ui_pal_fill(p, UI_PAL_DUSK, 100);
        CHECK(p[0] == 0x0000u && p[1] == 0x0000u, "DUSK 100%%: pal[0]==pal[1]==0x0000");
        CHECK(p[G_WH] == 0xF7BDu, "DUSK 100%%: G_WH(254)==0xF7BD");
        CHECK(p[G_AC] == 0x7BDAu, "DUSK 100%%: G_AC(255)==0x7BDA (got 0x%04x)", p[G_AC]);

        ui_pal_fill(p, UI_PAL_WHITE, 100);
        CHECK(p[0] == 0x0000u && p[1] == 0x0000u, "WHITE 100%%: pal[0]==pal[1]==0x0000");
        CHECK(p[G_WH] == 0xF7BDu && p[G_AC] == 0xF7BDu, "WHITE 100%%: G_WH==G_AC==0xF7BD");

        for (ci = 0; ci < 3; ci++) {
            uint16_t p20[256], p50[256], p100[256];
            ui_pal_fill(p20, ci, 20);
            ui_pal_fill(p50, ci, 50);
            ui_pal_fill(p100, ci, 100);
            for (bp = 20; bp <= 100; bp += 5) {
                ui_pal_fill(p, ci, bp);
                CHECK(p[0] == 0x0000u && p[1] == 0x0000u, "pal[%d] bright=%d keeps 0 & 1 black", ci, bp);
            }
            CHECK((p20[254] >> 11) < (p50[254] >> 11) && (p50[254] >> 11) < (p100[254] >> 11),
                  "pal[%d] brightness scales monotonically", ci);
        }
    }

    /* ==== 2. ALL Bit-0 gfx.c Rules ==== */
    {
        int x, y, bad_white = 0, bad_acc = 0, rim_bad = 0;

        /* G_MAX: white draws even-only, accent draws odd-only (never 1) */
        g_clear();
        g_mode(G_MAX);
        g_color(G_WHITE);
        g_rect(10.0f, 10.0f, 40.0f, 20.0f, 1.0f);
        g_line(10.0f, 40.0f, 90.0f, 65.0f, 2.0f, 0.7f);
        g_disc(60.0f, 80.0f, 12.0f, 0.9f);
        for (y = 0; y < 110; y++)
            for (x = 0; x < 110; x++) {
                uint8_t v = g_fb[y * FB_W + x];
                if (v && (v & 1u)) bad_white++;
            }
        CHECK(bad_white == 0 && count_orphaned_one(g_fb) == 0, "G_MAX white emits zero odd pixels");

        g_clear();
        g_mode(G_MAX);
        g_color(G_ACCENT);
        g_rect(10.0f, 10.0f, 40.0f, 20.0f, 1.0f);
        g_line(10.0f, 40.0f, 90.0f, 65.0f, 2.0f, 0.7f);
        g_disc(60.0f, 80.0f, 12.0f, 0.9f);
        for (y = 0; y < 110; y++)
            for (x = 0; x < 110; x++) {
                uint8_t v = g_fb[y * FB_W + x];
                if (v && !(v & 1u)) bad_acc++;
            }
        CHECK(bad_acc == 0 && count_orphaned_one(g_fb) == 0, "G_MAX accent emits zero even non-zero & zero 1s");

        /* G_PAINT: black text over full accent (255) must have ZERO gray rim (no even non-zero pixels!) */
        g_clear();
        g_mode(G_PAINT);
        g_rect_i(0, 0, 120, 30, G_AC);
        ui_font_draw(UI_FONT_H17, 60, 7, "STEP 7", G_K0, 1);
        for (y = 0; y < 30; y++)
            for (x = 0; x < 120; x++) {
                uint8_t v = g_fb[y * FB_W + x];
                if (v && !(v & 1u)) rim_bad++;
            }
        CHECK(rim_bad == 0 && count_orphaned_one(g_fb) == 0,
              "G_PAINT black text on full accent has ZERO gray rim pixels (bad=%d)", rim_bad);

        /* G_PAINT: black text over full white (254) must have ZERO accent pixels */
        g_clear();
        g_mode(G_PAINT);
        g_rect_i(0, 0, 80, 30, G_WH);
        ui_font_draw(UI_FONT_H17, 40, 7, "5", G_K0, 1);
        rim_bad = 0;
        for (y = 0; y < 30; y++)
            for (x = 0; x < 80; x++) {
                uint8_t v = g_fb[y * FB_W + x];
                if (v & 1u) rim_bad++;
            }
        CHECK(rim_bad == 0, "G_PAINT black text on full white has ZERO odd pixels (bad=%d)", rim_bad);

        /* White on full accent: G_MAX cannot overwrite 255 with 254, G_PAINT MUST overwrite with 254! */
        g_clear();
        g_fb[10 * FB_W + 10] = G_AC;
        g_mode(G_MAX);
        g_ink_pixel(10, 10, 256, G_WH);
        CHECK(g_fb[10 * FB_W + 10] == G_AC, "G_MAX white(254) over accent(255) keeps 255 (rule confirmed)");
        g_mode(G_PAINT);
        g_ink_pixel(10, 10, 256, G_WH);
        CHECK(g_fb[10 * FB_W + 10] == G_WH, "G_PAINT white(254) over accent(255) writes 254");

        /* G_PAINT color crossover: ink_b*cov > bg_b*(256-cov) */
        g_fb[10 * FB_W + 11] = (uint8_t)((80u << 1) | 0u);  /* bg=white 80 */
        g_mode(G_PAINT);
        g_ink_pixel(11, 10, 200, (uint8_t)((120u << 1) | 1u)); /* ink=accent 120, cov=200 -> 24000 > 4480 -> accent */
        CHECK((g_fb[10 * FB_W + 11] & 1u) == 1u, "G_PAINT dominant ink selects ink color");
        g_fb[10 * FB_W + 12] = (uint8_t)((100u << 1) | 0u); /* bg=white 100 */
        g_ink_pixel(12, 10, 32, (uint8_t)((60u << 1) | 1u)); /* 1920 < 22400 -> keeps bg white */
        CHECK((g_fb[10 * FB_W + 12] & 1u) == 0u, "G_PAINT dominant bg keeps bg color");

        /* G_ADD: light adds & clamps to 127; dominant contributor selects bit 0 */
        g_fb[10 * FB_W + 20] = (uint8_t)((40u << 1) | 0u);  /* white 40 */
        g_mode(G_ADD);
        g_ink_pixel(20, 10, 256, (uint8_t)((60u << 1) | 1u)); /* dv=60 > 40 -> accent, b=100 -> 201 */
        CHECK(g_fb[10 * FB_W + 20] == (uint8_t)((100u << 1) | 1u), "G_ADD dv>bg picks ink color (got %u)", g_fb[10 * FB_W + 20]);
        g_fb[10 * FB_W + 21] = (uint8_t)((80u << 1) | 0u);  /* white 80 */
        g_ink_pixel(21, 10, 256, (uint8_t)((60u << 1) | 1u)); /* dv=60 <= 80 -> keeps white, b=127 -> 254 */
        CHECK(g_fb[10 * FB_W + 21] == 254u, "G_ADD clamps at 127 & keeps bg color when dv<=bg (got %u)", g_fb[10 * FB_W + 21]);

        /* put_soft (g_glow & g_beam): preserves bit-0, never writes 1 */
        g_clear();
        g_mode(G_MAX);
        g_color(G_ACCENT);
        g_glow(50.0f, 50.0f, 18.0f, 0.9f);
        g_beam(20.0f, 90.0f, 120.0f, 100.0f, 8.0f, 8.0f, 0.8f, 0.8f, 4.0f);
        CHECK(count_orphaned_one(g_fb) == 0, "put_soft G_MAX accent writes zero 1s");
        g_mode(G_ADD);
        g_color(G_WHITE);
        g_glow(52.0f, 52.0f, 14.0f, 0.6f);
        CHECK(count_orphaned_one(g_fb) == 0, "put_soft G_ADD white over accent writes zero 1s");
        g_mode(G_PAINT);
        g_glow(50.0f, 50.0f, 10.0f, 0.0f);
        CHECK(count_orphaned_one(g_fb) == 0, "put_soft G_PAINT writes zero 1s");

        /* g_fade: preserves bit-0 on every surviving pixel and NEVER leaves a 1 behind */
        g_clear();
        for (x = 0; x < 240; x++) {
            g_fb[0 * FB_W + x] = (x & 1) ? G_AC : G_WH;
            g_fb[1 * FB_W + x] = (x & 1) ? 3u : 2u; /* minimal non-zero values */
        }
        g_fade(128);
        CHECK(count_orphaned_one(g_fb) == 0, "g_fade(128) leaves zero 1 pixels");
        CHECK((g_fb[0 * FB_W + 0] & 1u) == 0u && (g_fb[0 * FB_W + 1] & 1u) == 1u,
              "g_fade(128) preserves bit-0 for white & accent");
        CHECK(g_fb[1 * FB_W + 0] == 0u && g_fb[1 * FB_W + 1] == 0u,
              "g_fade(128) drops dim accent(3) to pure 0 (not 1)");
        g_fade(3);
        CHECK(count_orphaned_one(g_fb) == 0, "g_fade(3) leaves zero 1 pixels");
        g_fade(0);
        CHECK(count_orphaned_one(g_fb) == 0 && g_fb[0] == 0u && g_fb[1] == 0u, "g_fade(0) clears to pure 0");
    }

    /* ==== 3. Saira Font Pack, Auto-Step Sizing & Header Overflow ==== */
    {
        int x, y;
        CHECK(ui_font_cap(UI_FONT_S16) == 16 && ui_font_cap(UI_FONT_H17) == 17 &&
              ui_font_cap(UI_FONT_V24) == 24 && ui_font_cap(UI_FONT_P30) == 30 &&
              ui_font_cap(UI_FONT_P60) == 59, "All 5 Saira font cap heights match spec");
        CHECK(ui_font_w256(UI_FONT_S16, "#", UI_TEXT_NARROW_HASH) == 7 * 256, "Narrow # is exactly 7 px");
        CHECK(ui_font_w256(UI_FONT_S16, "C#3", UI_TEXT_NARROW_HASH) <= 27 * 256, "C#3 fits inside 27 px step block");
        CHECK(ui_font_w(UI_FONT_P60, "125") > 40 && ui_font_w(UI_FONT_P30, "CUTOFF") > 40,
              "P30 & P60 font widths non-zero");

        /* Strip4 auto-step sizing: V24 (y=210..233), H17 (y=214..230), S16 (y=213..228) */
        {
            const char *lbl[4] = {"A", "B", "C", "D"};
            const char *val[4] = {"38", "DIODE", "SAW RAT", "CHORUS II"};
            int miny[4] = {240, 240, 240, 240}, maxy[4] = {0, 0, 0, 0}, col;
            g_clear();
            ui_draw_strip4(lbl, val, 0u, 0, -1);
            for (col = 0; col < 4; col++) {
                for (y = 206; y < 240; y++)
                    for (x = col * 60 + 1; x < (col + 1) * 60; x++)
                        if (g_fb[y * FB_W + x] > 10u) {
                            if (y < miny[col]) miny[col] = y;
                            if (y > maxy[col]) maxy[col] = y;
                        }
            }
            CHECK(ui_font_w(UI_FONT_V24, val[0]) <= 54 && (maxy[0] - miny[0]) >= 22,
                  "Strip4 col0 '38' uses V24 (span %d..%d)", miny[0], maxy[0]);
            CHECK(ui_font_w(UI_FONT_V24, val[1]) > 54 && ui_font_w(UI_FONT_H17, val[1]) <= 56 &&
                  miny[1] >= 213 && (maxy[1] - miny[1]) >= 15 && (maxy[1] - miny[1]) <= 20,
                  "Strip4 col1 'DIODE' steps down to H17 (span %d..%d)", miny[1], maxy[1]);
            CHECK(ui_font_w(UI_FONT_H17, val[3]) > 56 &&
                  miny[3] >= 212 && (maxy[3] - miny[3]) <= 18,
                  "Strip4 col3 'CHORUS II' steps down to S16 (span %d..%d)", miny[3], maxy[3]);
        }

        /* Header overflow protection: STEP 16 + CYMBAL + NOT SUPPORTED shortens tile to "16" & right to S16 */
        {
            int tw_long = imax(30, ui_font_w(UI_FONT_H17, "STEP 16") + 14);
            int tile_end = 0;
            g_clear();
            ui_draw_header("STEP 16", "16", G_AC, "CYMBAL", "NOT SUPPORTED", 1u);
            for (x = 0; x < 120; x++)
                if (g_fb[2 * FB_W + x] == G_AC) tile_end = x + 1;
            CHECK(tw_long > 70 && tile_end == 34,
                  "Header overflow shortens STEP 16 -> 16 (w=34, got %d) keeping CYMBAL intact", tile_end);
            CHECK(count_orphaned_one(g_fb) == 0, "Header overflow emits zero 1s");
        }
    }

    /* ==== 4. Reference Header & Strip PPM Renders (Exact Spec Scenarios) ==== */
    if (outdir) {
        uint16_t p[256];

        /* page_sound (ICE, DUSK, WHITE) */
        {
            const char *lbl[4] = {"CUTOFF", "RESO", "ENV", "DECAY"};
            const char *val[4] = {"38", "79", "67", "50"};
            g_clear();
            ui_draw_header("5", 0, G_WH, "BASS", "SAW RAT", 0u);
            ui_draw_strip4(lbl, val, 0u, 0, -1);
            ui_pal_fill(p, UI_PAL_ICE, 100);
            snprintf(path, sizeof path, "%s/b2_page_sound.ppm", outdir);
            dump_ppm_raw(path, g_fb, p);
            ui_pal_fill(p, UI_PAL_DUSK, 100);
            snprintf(path, sizeof path, "%s/b2_page_sound_dusk.ppm", outdir);
            dump_ppm_raw(path, g_fb, p);
            ui_pal_fill(p, UI_PAL_WHITE, 100);
            snprintf(path, sizeof path, "%s/b2_page_sound_white.ppm", outdir);
            dump_ppm_raw(path, g_fb, p);
        }

        /* page_filter (ALGO LP4) */
        {
            const char *lbl[4] = {"CUTOFF", "RESO", "ENV", "DECAY"};
            const char *val[4] = {"38", "79", "+30", "50"};
            g_clear();
            ui_draw_header_ex("5", 0, G_WH, "FILTER", "LP4", 0u, 1);
            ui_draw_strip4(lbl, val, 0u, 0, -1);
            ui_pal_fill(p, UI_PAL_ICE, 100);
            snprintf(path, sizeof path, "%s/b2_page_filter.ppm", outdir);
            dump_ppm_raw(path, g_fb, p);
        }

        /* page_echo (ALGO TAPE) */
        {
            const char *lbl[4] = {"TIME", "FEEDB", "TONE", "WOW"};
            const char *val[4] = {"1/4", "58", "60", "30"};
            g_clear();
            ui_draw_header_ex("5", 0, G_WH, "ECHO", "TAPE", 0u, 1);
            ui_draw_strip4(lbl, val, 0u, 0, -1);
            ui_pal_fill(p, UI_PAL_ICE, 100);
            snprintf(path, sizeof path, "%s/b2_page_echo.ppm", outdir);
            dump_ppm_raw(path, g_fb, p);
        }

        /* page_step (held STEP 7 accent tile + locked CUTOFF/DECAY) */
        {
            const char *lbl[4] = {"CUTOFF", "RESO", "ENV", "DECAY"};
            const char *val[4] = {"64", "79", "67", "22"};
            g_clear();
            ui_draw_header("STEP 7", "7", G_AC, "BASS", 0, 0u);
            ui_draw_strip4(lbl, val, (uint8_t)((1u << 0) | (1u << 3)), 1, -1);
            ui_pal_fill(p, UI_PAL_ICE, 100);
            snprintf(path, sizeof path, "%s/b2_page_step.ppm", outdir);
            dump_ppm_raw(path, g_fb, p);
        }
    }

    /* ==== 5. Live Firmware Palette, force_full, shade_disc & Chrome Band Audit ==== */
    {
        uint32_t bytes;
        const uint16_t *pal;
        h1_init(44100);
        step_ms(64u);

        /* Default ICE palette */
        pal = h1_palette();
        CHECK(pal[0] == 0x0000u && pal[1] == 0x0000u && pal[254] == 0xF7BDu && pal[255] == 0x8E3Du,
              "Live boot palette is ICE (pal[255]=0x%04x)", pal[255]);
        (void)h1_present(dummy_blit);
        step_ms(16u);
        (void)h1_present(dummy_blit);

        /* Changing COLOR via st.v08_pad[0] triggers force_full = 1 (full-screen present) */
        st.v08_pad[0] = (uint8_t)((st.v08_pad[0] & ~3u) | UI_PAL_DUSK);
        step_ms(16u);
        bytes = h1_present(dummy_blit);
        pal = h1_palette();
        CHECK(pal[255] == 0x7BDAu && pal[0] == 0u && pal[1] == 0u, "Live COLOR->DUSK updates pal[255]=0x7BDA");
        CHECK(bytes >= (uint32_t)(FB_W * FB_H * 2), "COLOR change forces full-screen present (bytes=%u)", (unsigned)bytes);

        /* Changing COLOR->WHITE triggers force_full = 1 */
        st.v08_pad[0] = (uint8_t)((st.v08_pad[0] & ~3u) | UI_PAL_WHITE);
        step_ms(16u);
        bytes = h1_present(dummy_blit);
        pal = h1_palette();
        CHECK(pal[255] == 0xF7BDu && pal[254] == 0xF7BDu, "Live COLOR->WHITE updates pal[255]=0xF7BD");
        CHECK(bytes >= (uint32_t)(FB_W * FB_H * 2), "COLOR->WHITE forces full-screen present (bytes=%u)", (unsigned)bytes);

        /* Changing BRIGHT triggers force_full = 1 & keeps 0/1 black */
        st.v08_pad[0] = (uint8_t)((st.v08_pad[0] & ~3u) | UI_PAL_ICE);
        st.glo[3] = 50u;
        step_ms(16u);
        bytes = h1_present(dummy_blit);
        pal = h1_palette();
        CHECK(pal[0] == 0u && pal[1] == 0u && pal[255] != 0x8E3Du, "Live BRIGHT=50 scales palette, keeps 0/1 black");
        CHECK(bytes >= (uint32_t)(FB_W * FB_H * 2), "BRIGHT change forces full-screen present (bytes=%u)", (unsigned)bytes);
        st.glo[3] = 100u;
        step_ms(16u);

        /* Volume overlay (shade_disc) leaves zero orphaned 1 pixels */
        h1_master(500);
        step_ms(16u);
        h1_master(750);
        step_ms(32u);
        CHECK(count_orphaned_one(h1_framebuffer()) == 0, "Volume overlay (shade_disc) emits zero 1 pixels");
        step_ms(1600u); /* let volume overlay fade away */

        /* Live screens chrome & middle-zone integrity */
        tap_key(BK[4]); /* T5 BASS */
        step_ms(64u);
        check_live_chrome("HOME_T5");
        if (outdir) {
            snprintf(path, sizeof path, "%s/b2_live_home.ppm", outdir);
            dump_ppm_raw(path, h1_framebuffer(), h1_palette());
        }

        tap_btn(H1_BTN_ENV); /* PG_FLTR */
        check_live_chrome("PG_FLTR");
        tap_btn(H1_BTN_ENV); /* PG_ENV */
        check_live_chrome("PG_ENV");
        tap_btn(H1_BTN_LFO); /* PG_LFO */
        check_live_chrome("PG_LFO");
        tap_btn(H1_BTN_FX);  /* PG_ECHO */
        check_live_chrome("PG_ECHO");
        tap_btn(H1_BTN_FX);  /* PG_SPACE */
        check_live_chrome("PG_SPACE");
        tap_btn(H1_BTN_FX);  /* PG_MFLT */
        check_live_chrome("PG_MFLT");
        tap_btn(H1_BTN_ARP); /* PG_ARP */
        check_live_chrome("PG_ARP");
        tap_btn(H1_BTN_GLO); /* PG_GLO */
        check_live_chrome("PG_GLO");
        tap_btn(H1_BTN_SEQ); /* UISQ_GRID */
        check_live_chrome("UISQ_GRID");
        if (outdir) {
            snprintf(path, sizeof path, "%s/b2_live_grid.ppm", outdir);
            dump_ppm_raw(path, h1_framebuffer(), h1_palette());
        }

        /* Held step in GRID: hold >= 300ms for hold_step==6 -> accent header tile with ZERO gray rim pixels */
        h1_key(WKEY[6], 1);
        step_ms(320u);
        {
            const uint8_t *fb = h1_framebuffer();
            int x, y, rim_bad = 0;
            CHECK(ui_seq_hold_step() == 6, "Holding WKEY[6] 320ms on GRID enters hold_step==6 (got %d)", ui_seq_hold_step());
            check_live_chrome("UISQ_GRID_HOLD_STEP7");
            for (y = 0; y < 30; y++)
                for (x = 0; x < 70; x++) {
                    uint8_t v = fb[y * FB_W + x];
                    if (v && !(v & 1u)) rim_bad++;
                }
            CHECK(rim_bad == 0, "Live held STEP 7 accent tile has ZERO gray-rim pixels (bad=%d)", rim_bad);
        }
        h1_key(WKEY[6], 0);
        step_ms(32u);

        tap_btn(H1_BTN_SEL); /* UISQ_TRACKS */
        check_live_chrome("UISQ_TRACKS");
        tap_btn(H1_BTN_SEL); /* PG_KEYS */
        check_live_chrome("PG_KEYS");
        tap_btn(H1_BTN_FX);  /* enter FX cycle */
        tap_btn(H1_BTN_SEQ); /* back to GRID */
        tap_btn(H1_BTN_SAVE); /* UISQ_SONG */
        check_live_chrome("UISQ_SONG");
    }

    printf("v08_ux_b2: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
