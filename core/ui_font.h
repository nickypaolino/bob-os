/* bobOS V08 — Saira Condensed / Extra Condensed Bitmap Fonts, Bit-0 Palette & Chrome */
#pragma once
#include <stdint.h>

enum {
    UI_FONT_S16 = 0,   /* 16 px Saira Extra Condensed SemiBold */
    UI_FONT_H17 = 1,   /* 17 px Saira Condensed Bold */
    UI_FONT_V24 = 2,   /* 24 px Saira Condensed Bold */
    UI_FONT_P30 = 3,   /* 30 px Saira Condensed Bold */
    UI_FONT_P60 = 4    /* 60 px Saira Condensed Bold (cap 59) */
};

enum {
    UI_PAL_ICE   = 0,
    UI_PAL_DUSK  = 1,
    UI_PAL_WHITE = 2
};

#define UI_TEXT_NARROW_HASH 1u   /* draw '#' 7 px wide (for 27 px step blocks: C#3) */

int  ui_font_cap(int font);
int  ui_font_w256(int font, const char *s, unsigned flags);
int  ui_font_w(int font, const char *s);
void ui_font_draw_q8(int font, int x256, int y, const char *s, uint8_t ink, int align, unsigned flags);
void ui_font_draw_ex(int font, int x, int y, const char *s, uint8_t ink, int align, unsigned flags);
void ui_font_draw(int font, int x, int y, const char *s, uint8_t ink, int align);

/* Bit-0 dual-ramp palette fill (even=black..white, odd=black..accent; pal[0]=pal[1]=0x0000) */
void ui_pal_fill(uint16_t out[256], int color_idx, int bright_pct);

/* V08 Header (y 0..29, hairline y 30) & 4-Knob Strip (y 181..239) */
void ui_draw_header_ex(const char *tile, const char *short_tile, uint8_t tile_bg,
                       const char *name, const char *right_txt, uint8_t right_accent,
                       int algo_prefix);
void ui_draw_header(const char *tile, const char *short_tile, uint8_t tile_bg,
                    const char *name, const char *right_txt, uint8_t right_accent);
void ui_draw_strip4(const char *const lbl[4], const char *const val[4],
                    uint8_t lock_mask, int step_held, int hot_col);
