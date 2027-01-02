/* bobOS V08 — Saira Bitmap Font Renderer, Bit-0 Palette Tables, Header & 4-Knob Strip.
 * Pure C99 integer rendering, zero libm, zero double, zero SRAM buffers (all tables const Flash). */
#include "ui_font.h"
#include "ui_font_data.h"
#include "gfx.h"

static uint8_t glyph_idx(char ch)
{
    uint8_t gi;
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
    if (ch >= UI_FONT_CH_MIN && ch <= UI_FONT_CH_MAX) {
        gi = UI_FONT_LUT[(unsigned char)ch - UI_FONT_CH_MIN];
        if (gi != 255u) return gi;
    }
    return UI_FONT_LUT['-' - UI_FONT_CH_MIN];
}

int ui_font_cap(int font)
{
    if ((unsigned)font >= UI_FONT_COUNT) font = UI_FONT_S16;
    return (int)UI_FONT_CAP[font];
}

int ui_font_w256(int font, const char *s, unsigned flags)
{
    int w256 = 0;
    if (!s) return 0;
    if ((unsigned)font >= UI_FONT_COUNT) font = UI_FONT_S16;
    for (; *s; s++) {
        char ch = *s;
        if (ch == ' ') {
            w256 += (int)UI_FONT_SPACE256[font];
        } else if (ch == '#' && (flags & UI_TEXT_NARROW_HASH) && font == UI_FONT_S16) {
            w256 += 7 * 256;
        } else {
            w256 += (int)UI_FONT_GLYPHS[font][glyph_idx(ch)].adv256;
        }
    }
    return w256;
}

int ui_font_w(int font, const char *s)
{
    return (ui_font_w256(font, s, 0u) + 128) >> 8;
}

static inline int round_q8(int x256)
{
    return x256 >= 0 ? ((x256 + 128) >> 8) : -((-x256 + 127) >> 8);
}

static void draw_clip_q8(int font, int x256, int y, const char *s, uint8_t ink, int align,
                         unsigned flags, int clip_x0, int clip_x1)
{
    int cap;
    if (!s || !*s) return;
    if ((unsigned)font >= UI_FONT_COUNT) font = UI_FONT_S16;
    G_POLL();
    cap = (int)UI_FONT_CAP[font];
    if (align == 1)      x256 -= ui_font_w256(font, s, flags) >> 1;
    else if (align == 2) x256 -= ui_font_w256(font, s, flags);

    for (; *s; s++) {
        char ch = *s;
        if (ch == ' ') {
            x256 += (int)UI_FONT_SPACE256[font];
            continue;
        }
        if (ch == '#' && (flags & UI_TEXT_NARROW_HASH) && font == UI_FONT_S16) {
            int rx = round_q8(x256);
            g_rect_i(rx + 1, y + 2, 1, 12, ink);
            g_rect_i(rx + 4, y + 2, 1, 12, ink);
            g_rect_i(rx,     y + 5, 6, 2,  ink);
            g_rect_i(rx,     y + 10, 6, 2, ink);
            x256 += 7 * 256;
            continue;
        }
        {
            const UiGlyph *g = &UI_FONT_GLYPHS[font][glyph_idx(ch)];
            const uint8_t *rp = UI_FONT_RLE + g->off;
            int gx = round_q8(x256) + (int)g->xo;
            int gy = y + cap + (int)g->yo;
            int gw = (int)g->w, gh = (int)g->h;
            int total = gw * gh;
            int px = 0, py = 0, done = 0;

            while (done < total) {
                uint8_t b = *rp++;
                int gray = (int)(b >> 4);
                int run = (int)(b & 15u) + 1;
                done += run;
                if (!gray) {
                    px += run;
                    while (px >= gw) { px -= gw; py++; }
                    continue;
                }
                {
                    int cov = (gray == 15) ? 256 : (gray * 17);
                    while (run > 0) {
                        int take = gw - px;
                        int yy = gy + py;
                        if (take > run) take = run;
                        if ((unsigned)yy < FB_H) {
                            int xa = gx + px, xb = xa + take;
                            if (xa < clip_x0) xa = clip_x0;
                            if (xb > clip_x1) xb = clip_x1;
                            if (xa < xb)
                                g_ink_span(yy, xa, xb, cov, ink);
                        }
                        px += take;
                        run -= take;
                        if (px >= gw) { px = 0; py++; }
                    }
                }
            }
            x256 += (int)g->adv256;
        }
    }
}

void ui_font_draw_q8(int font, int x256, int y, const char *s, uint8_t ink, int align, unsigned flags)
{
    draw_clip_q8(font, x256, y, s, ink, align, flags, 0, FB_W);
}

void ui_font_draw_ex(int font, int x, int y, const char *s, uint8_t ink, int align, unsigned flags)
{
    draw_clip_q8(font, x << 8, y, s, ink, align, flags, 0, FB_W);
}

void ui_font_draw(int font, int x, int y, const char *s, uint8_t ink, int align)
{
    draw_clip_q8(font, x << 8, y, s, ink, align, 0u, 0, FB_W);
}

void ui_pal_fill(uint16_t out[256], int color_idx, int bright_pct)
{
    const uint16_t *src;
    int i;
    if ((unsigned)color_idx > 2u) color_idx = UI_PAL_ICE;
    src = UI_PAL_BASE[color_idx];
    out[0] = 0x0000u;
    out[1] = 0x0000u;
    if (bright_pct >= 100) {
        for (i = 2; i < 256; i++)
            out[i] = src[i];
        return;
    }
    {
        int bp = bright_pct < 28 ? 28 : bright_pct;
        uint32_t sc = (uint32_t)((bp * 256 + 50) / 100);
        for (i = 2; i < 256; i++) {
            uint16_t c = src[i];
            uint32_t r = ((((uint32_t)c >> 11) & 31u) * sc + 128u) >> 8;
            uint32_t g = ((((uint32_t)c >> 5)  & 63u) * sc + 128u) >> 8;
            uint32_t b = (((uint32_t)c & 31u) * sc + 128u) >> 8;
            if (r > 31u) r = 31u;
            if (g > 63u) g = 63u;
            if (b > 31u) b = 31u;
            out[i] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }
}

void ui_draw_header_ex(const char *tile, const char *short_tile, uint8_t tile_bg,
                       const char *name, const char *right_txt, uint8_t right_accent,
                       int algo_prefix)
{
    const char *use_tile = (tile && tile[0]) ? tile : 0;
    int tile_w = use_tile ? imax(30, ui_font_w(UI_FONT_H17, use_tile) + 14) : 0;
    int name_x = tile_w ? (tile_w + 8) : 8;
    int name_w = (name && name[0]) ? ui_font_w(UI_FONT_H17, name) : 0;
    int rf = right_accent ? UI_FONT_H17 : UI_FONT_S16;
    int show_algo = 0;
    int rw = 0;

    if (right_txt && right_txt[0]) {
        if (algo_prefix && !right_accent) {
            int algo_w = ui_font_w(UI_FONT_S16, "ALGO");
            rf = UI_FONT_S16;
            rw = ui_font_w(UI_FONT_S16, right_txt);
            if (name_x + name_w + 8 > 232 - rw && short_tile && short_tile[0]) {
                use_tile = short_tile;
                tile_w = imax(30, ui_font_w(UI_FONT_H17, use_tile) + 14);
                name_x = tile_w + 8;
            }
            show_algo = (232 - rw - 6 - algo_w >= name_x + name_w + 8);
        } else {
            if (right_accent && ui_font_w(UI_FONT_H17, right_txt) > 112)
                rf = UI_FONT_S16;
            rw = ui_font_w(rf, right_txt);
            /* Overflow protection (§3): keep >= 8 px between name and right word.
             * 1) Step right word down to 16 px first.
             * 2) If still tight, shorten tile (e.g. "16" instead of "STEP 16"). Never cut track name. */
            if (rf == UI_FONT_H17 && name_x + name_w + 8 > 232 - rw) {
                rf = UI_FONT_S16;
                rw = ui_font_w(rf, right_txt);
            }
            if (name_x + name_w + 8 > 232 - rw && short_tile && short_tile[0]) {
                use_tile = short_tile;
                tile_w = imax(30, ui_font_w(UI_FONT_H17, use_tile) + 14);
                name_x = tile_w + 8;
            }
        }
    }

    g_mode(G_PAINT);
    g_rect_i(0, 0, 240, 30, G_K0);
    g_rect_i(0, 30, 240, 1, G_G2);

    if (tile_w > 0) {
        g_rect_i(0, 0, tile_w, 30, tile_bg);
        ui_font_draw_q8(UI_FONT_H17, tile_w << 7, 7, use_tile, G_K0, 1, 0u);
    }
    if (name && name[0])
        ui_font_draw(UI_FONT_H17, name_x, 7, name, G_WH, 0);

    if (right_txt && right_txt[0]) {
        if (algo_prefix && !right_accent) {
            int type_w256 = ui_font_w256(UI_FONT_S16, right_txt, 0u);
            ui_font_draw(UI_FONT_S16, 232, 8, right_txt, G_WH, 2);
            if (show_algo)
                ui_font_draw_q8(UI_FONT_S16, (232 << 8) - type_w256 - (6 << 8), 8, "ALGO", G_G1, 2, 0u);
        } else {
            int ry = (rf == UI_FONT_H17) ? 7 : 8;
            uint8_t rc = right_accent ? G_AC : G_G1;
            ui_font_draw(rf, 232, ry, right_txt, rc, 2);
        }
    }

    g_mode(G_MAX);
    g_color(G_WHITE);
}

void ui_draw_header(const char *tile, const char *short_tile, uint8_t tile_bg,
                    const char *name, const char *right_txt, uint8_t right_accent)
{
    ui_draw_header_ex(tile, short_tile, tile_bg, name, right_txt, right_accent, 0);
}

void ui_draw_strip4(const char *const lbl[4], const char *const val[4],
                    uint8_t lock_mask, int step_held, int hot_col)
{
    int i;
    g_mode(G_PAINT);
    g_rect_i(0, 181, 240, 59, G_K0);
    g_rect_i(0, 181, 240, 1, G_G2);
    for (i = 1; i < 4; i++)
        g_rect_i(i * 60, 182, 1, 58, G_G2);

    for (i = 0; i < 4; i++) {
        int x0 = i * 60 + (i ? 1 : 0);
        int x1 = (i + 1) * 60;
        int cx = i * 60 + 30;
        int lk = (lock_mask >> i) & 1;
        uint8_t cn = step_held ? (lk ? G_AC : G_DK3) : (i == hot_col ? G_WH : G_G1);
        uint8_t cv = step_held ? (lk ? G_AC : G_DK3) : G_WH;

        if (lbl[i] && lbl[i][0])
            draw_clip_q8(UI_FONT_S16, cx << 8, 187, lbl[i], cn, 1, 0u, x0, x1);
        if (val[i] && val[i][0]) {
            int vf, vy;
            if (ui_font_w(UI_FONT_V24, val[i]) <= 54) {
                vf = UI_FONT_V24; vy = 210;
            } else if (ui_font_w(UI_FONT_H17, val[i]) <= 56) {
                vf = UI_FONT_H17; vy = 214;
            } else {
                vf = UI_FONT_S16; vy = 213;
            }
            draw_clip_q8(vf, cx << 8, vy, val[i], cv, 1, 0u, x0, x1);
        }
    }

    g_mode(G_MAX);
    g_color(G_WHITE);
}
