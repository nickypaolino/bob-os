/* Gate: the sequencer's text does not collide. (1) the FILL badge (held ARP) overlaps no other text on any screen, the header
 * title above all ('SIDECHAIN' used to read 'SIDECHAFINL'); (2) the conditional-step 'IF' marker sits inside its step card, clear of
 * the hold hints and the y=194 hairline; (3) the SONGS status prompt keeps >= 5 px above the hairline. Text boxes are measured as
 * the sequencer draws them (run_gates.sh builds ui_seq.c with g_text -> gate_text, as for step3); every word obeys gate_text's bounds. */
#include "gate_common.h"
#include "../../core/gfx.h"
#include "../../core/seq.h"
#include "../../core/ui_seq.h"

static uint32_t ms_now = 5000;
static void go(int frames) { static int32_t out[512]; int i; for (i = 0; i < frames; i++) { h1_render(out, 256); h1_frame(ms_now += 6); } }
static void press(int b) { h1_button(b, 1); go(3); }
static void rel(int b) { h1_button(b, 0); go(3); }
static void tap_b(int b) { press(b); rel(b); }
static void key_tap(int k) { h1_key(k, 1); go(3); h1_key(k, 0); go(3); }
static void fresh(void) { h1_init(SRATE); h1_control_set(H1_ENC_PRESET, 6); st.glo[0] = 120; go(20); tap_b(H1_BTN_SEQ); tap_b(H1_BTN_SEQ); go(20); }

#define MAXT 64
static struct { float x0, x1, y0, y1; char s[40]; } T[MAXT];
static int nt, text_bad;
f32 gate_text(f32 x, f32 y, const char *s, f32 size, f32 w, f32 a, int align);
f32 gate_text(f32 x, f32 y, const char *s, f32 size, f32 w, f32 a, int align)
{
    f32 tw = g_text_w(s, size), x0 = align == 1 ? x - tw * 0.5f : align == 2 ? x - tw : x;
    const char *q;
    int bad = x0 < 1.0f || x0 + tw > 239.0f || (align == 0 && y >= 24.0f && y <= 36.0f && x0 + tw > 189.0f);
    for (q = s; *q; q++)
        if (!((*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9') || strchr(" -+./:%!?<>_=#", *q)))
            bad = 1;
    text_bad += bad;
    if (nt < MAXT && strlen(s) < sizeof T[0].s) {
        T[nt].x0 = x0; T[nt].x1 = x0 + tw; T[nt].y0 = y; T[nt].y1 = y + size;
        strcpy(T[nt].s, s);
        nt++;
    }
    return g_text(x, y, s, size, w, a, align);
}
static void frame(void) { nt = 0; go(1); }       /* (one frame's words) */
static int hit(int a, int b) { return T[a].x0 < T[b].x1 && T[b].x0 < T[a].x1 && T[a].y0 < T[b].y1 && T[b].y0 < T[a].y1; }

/* FILL held: the badge text against every other word of the screen. Returns the number of collisions (words touching the badge's box). */
static int fill_clash(void)
{
    int i, f = -1, n = 0;
    press(H1_BTN_ARP);
    frame();
    for (i = 0; i < nt; i++) if (!strcmp(T[i].s, "FILL")) f = i;
    if (f < 0) { rel(H1_BTN_ARP); return 99; }
    for (i = 0; i < nt; i++) {
        if (i == f) continue;
        if (getenv("LAYOUT_DBG")) fprintf(stderr, "%s [%.0f..%.0f x %.0f..%.0f]\n", T[i].s, T[i].x0, T[i].x1, T[i].y0, T[i].y1);
        n += hit(i, f) || (            /* (touching the word, or the badge's own rectangle, 176..210 x 8..24) */
            T[i].x0 < 210.0f && 176.0f < T[i].x1 && T[i].y0 < 24.0f && 8.0f < T[i].y1);
    }
    rel(H1_BTN_ARP);
    return n;
}

int main(void)
{
    static const int W[8] = {0, 2, 4, 6, 7, 9, 11, 12};
    char nm[80];
    int t, i, bad, scr;
    /* (1) FILL on every screen it can be held on */
    for (scr = 0; scr < 8; scr++) {
        static const char *const SN[8] = {"grid_t1", "tracks", "euclid", "sound", "sidechain", "songs", "chain", "grid_t8_rec_live"};
        int n;
        fresh();
        switch (scr) {
        case 1: tap_b(H1_BTN_SEL); break;
        case 2: press(H1_BTN_SEQ); tap_b(H1_BTN_ARP); rel(H1_BTN_SEQ); break;
        case 3: tap_b(H1_BTN_EDIT); break;
        case 4: tap_b(H1_BTN_SEL); tap_b(H1_BTN_EDIT); break;
        case 5: tap_b(H1_BTN_SAVE); break;
        case 6: press(H1_BTN_SEQ); key_tap(0); rel(H1_BTN_SEQ); break;
        case 7: tap_b(H1_BTN_SEL); key_tap(W[7]); tap_b(H1_BTN_SEL); press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC); go(10); break;
        }
        go(5);
        n = fill_clash();
        snprintf(nm, sizeof nm, "fill_badge_clear_on_%s", SN[scr]);
        gate_result(n == 0, "layout", nm, "collisions", n);
    }
    for (t = 0, bad = 0; t < 8; t++) {               /* every track's title (T8 URCHIN, a drum kit, ...) */
        fresh();
        tap_b(H1_BTN_SEL); key_tap(W[t]); tap_b(H1_BTN_SEL);
        go(5);
        bad += fill_clash() != 0;
    }
    gate_result(bad == 0, "layout", "fill_badge_clear_of_every_track_title", "tracks", bad);
    /* (2) the IF marker */
    fresh();
    {
        SeqPat *p = seq_edit_pat(0);
        for (i = 0; i < 16; i += 3) {
            SeqStep *s = seq_step_get_mut(p, 0, (uint8_t)i);
            s->flags |= SQF_NOTE; s->d.lane_mask |= 1u; s->cond = SQC_FILL;
        }
        seq_commit_pat(0);
    }
    go(5);
    frame();
    {
        int n_if = 0, inside = 0, clash = 0, j;
        for (i = 0; i < nt; i++) {
            float top;
            if (strcmp(T[i].s, "IF")) continue;
            n_if++;
            top = T[i].y0 < 100.0f ? 52.0f : 120.0f;
            if (T[i].y0 >= top + 9.0f && T[i].y1 <= top + 38.0f) inside++;     /* the card is y+9 .. y+39 */
            for (j = 0; j < nt; j++) if (j != i && hit(i, j)) clash++;
        }
        gate_result(n_if > 0 && inside == n_if, "layout", "if_marker_inside_its_step_card", "outside", n_if - inside);
        gate_result(n_if > 0 && clash == 0, "layout", "if_marker_touches_no_other_word", "clashes", clash);
    }
    /* (3) SONGS */
    fresh();
    tap_b(H1_BTN_SAVE);
    go(5);
    frame();
    {
        float bottom = 0; int found = 0;
        for (i = 0; i < nt; i++)
            if (strstr(T[i].s, "STOP FIRST")) { found = 1; bottom = T[i].y1; }
        gate_result(found && bottom <= 194.0f - 5.0f, "layout", "songs_prompt_keeps_5px_above_the_hairline", "bottom", bottom);
    }
    /* (4) the grid with REC off says how to record live, clear of every other word and of the hairline */
    fresh();
    frame();
    {
        int a = -1, clash = 0;
        for (i = 0; i < nt; i++)
            if (strstr(T[i].s, "REC+PLAY: LIVE")) a = i;
        for (i = 0; a >= 0 && i < nt; i++)
            if (i != a && hit(a, i)) clash++;
        gate_result(a >= 0 && clash == 0 && T[a].y1 <= 194.0f - 3.0f, "layout", "grid_hint_says_rec_play_live_clear_of_all", "clashes", a < 0 ? -1 : clash);
    }
    {   int a = -1, clash = 0, n;               /* the turn of the hint that names the track knob says PRESETS (the printed name) */
        for (n = 0; n < 20 && a < 0; n++) {
            go(60); frame();
            for (i = 0; i < nt; i++)
                if (strstr(T[i].s, "PRESETS")) a = i;
        }
        for (i = 0; a >= 0 && i < nt; i++)
            if (i != a && hit(a, i)) clash++;
        gate_result(a >= 0 && clash == 0 && T[a].y1 <= 194.0f - 3.0f && !strstr(T[a].s, "M3"), "layout", "grid_hint_names_presets_for_the_track_clear_of_all", "clashes", a < 0 ? -1 : clash);
    }
    gate_result(text_bad == 0, "layout", "every_word_is_in_the_font_and_in_bounds", "bad", text_bad);
    return 0;
}
