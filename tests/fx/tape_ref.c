/* third_party/elixir/tape.h against Elixir's own lines (firmware/src/fxbus.c, cut out untouched by run.sh, but for
 * the block: 32 samples): no number may differ, in both modes, while every knob turns, to the end of the tail. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../third_party/elixir/tape.h"
/* ---- what their lines take from the rest of their file */
#define FXBUF_SIZE ELX_TAPE_LEN
#define FXBUF_MASK (FXBUF_SIZE - 1u)
#define DELAY_NORMAL 0
static int16_t fxbuf[FXBUF_SIZE], fx_l[BLOCK], fx_r[BLOCK];
static int32_t mix_l[BLOCK], mix_r[BLOCK], rev_in[BLOCK], r_tgt;
static uint32_t rev_fed, fx_bpm_x10 = 1200;
static struct {
    uint8_t delay_type, freeze, band, d_pitch;
    int32_t d_wow, d_tone, d_sat, d_fb, push, lfo_fb, lfo_band, bd_c, bd[2][2], d_echorev, d_glitch, dl_g, dl_e;
} fx;
static int32_t sat16(int32_t v) { return clamp32(v, -32768, 32767); }
static int fx_stereo(void) { return 1; }
static int32_t *fx_side(void) { return mix_l; }
static int dly_loop(void) { return 0; }
static int32_t dl_gain(void) { return 32768; }
static int32_t mulr16(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b + 32768) >> 16); }     /* (BAND: off here) */
static int32_t exp2_q16(int32_t y) { return y; }
static int32_t cham_coef(int32_t w) { return w; }
#define TP ref_tp
#define tape_max ref_max
#define div27 ref_div27
#define tape_sat ref_sat
#define tape_run ref_run
#define tape_mono ref_mono
#define tape_pp ref_pp
#undef TP_MIN
#define _Static_assert(a, b) extern int ref_no_assert
static int32_t tape_target(void);
#include "ref_tape.inc"
#undef _Static_assert
static int32_t tape_target(void) { return r_tgt; }
#undef tape_max
#undef tape_mono
#undef tape_pp

static uint32_t rs = 7;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; return rs ^= rs << 5; }
static elx_tape_t me;
int main(int argc, char **argv)
{
    int pp, k, runs = argc > 1 ? atoi(argv[1]) : 32;
    long bad = 0;
    for (pp = 0; pp < 2; pp++) {
        long n = 0, b = 0, loud = 0, full = 0;
        for (k = 0; k < runs; k++) {
            elx_tape_set_t q = {0};
            uint32_t ph = 0;
            int blk, env = 0, kind = k & 3;
            memset(&me, 0, sizeof me); memset(&tp, 0, sizeof tp); memset(fxbuf, 0, sizeof fxbuf); memset(&fx, 0, sizeof fx);
            me.rng = tp.rng = rnd();
            fx.delay_type = pp ? DELAY_TAPEPP : DELAY_TAPE; fx.dl_e = 32768; q.pp = pp;
            for (blk = 0; blk < 8192; blk++) {       /* 5.9 s, the last third its tail */
                int32_t il[32], ir[32], l[32], r[32];
                int i, on = blk < 5461;
                if (!(blk & 511)) {                  /* the knobs: their ends as often as anywhere */
#define KNOB(m) (rnd() & 3u ? (int32_t)(rnd() % ((uint32_t)(m) + 1u)) : rnd() & 1u ? (int32_t)(m) : 0)
                    q.fb = KNOB(65536); q.tone = 1311 + KNOB(64225); q.wow = KNOB(65536); q.sat = KNOB(127);
                    q.time = (int32_t)TP_MIN + KNOB((tape_max(pp) << 16) - TP_MIN);
                    fx.d_fb = q.fb; fx.d_tone = q.tone; fx.d_wow = q.wow; fx.d_sat = q.sat; r_tgt = q.time;
                }
                if (on && !(blk % 341)) env = 32767;
                for (i = 0; i < 32; i++) {
                    int32_t x = (int32_t)(rnd() >> 16) - 32768, y = (int32_t)(rnd() >> 16) - 32768;
                    ph += 5000000u;
                    il[i] = !on ? 0 : kind == 0 ? (x * env) >> 15 : kind == 1 ? x >> 2 : kind == 2 ? (x < 0 ? -32768 : 32767) : (int32_t)(ph >> 16) - 32768;
                    ir[i] = !on ? 0 : kind == 0 ? il[i] : kind == 1 ? y >> 2 : kind == 2 ? (y < 0 ? -32768 : 32767) : -il[i] / 2;
                    fx_l[i] = (int16_t)il[i]; fx_r[i] = (int16_t)ir[i];
                }
                env -= env >> 4;
                memset(mix_l, 0, sizeof mix_l); memset(mix_r, 0, sizeof mix_r);
                fx_tape();
                if (pp) tape_pp(&me, &q, il, ir, l, r); else tape_mono(&me, &q, il, ir, l, r);
                for (i = 0; i < 32; i++) {
                    b += l[i] != mix_l[i] || r[i] != mix_r[i];
                    if (labs((long)l[i]) > loud) loud = labs((long)l[i]);
                    n++;
                }
                full += l[0] != r[0];
            }
            b += memcmp(me.line, fxbuf, sizeof fxbuf) != 0;
        }
        printf("%-7s %5u samples of tape: %ld samples, %ld differ (loudest %ld)\n", pp ? "TAPE PP" : "TAPE", (unsigned)ELX_TAPE_LEN, n, b, loud);
        bad += b + (loud < 1000) + (pp ? full == 0 : full != 0);
    }
    puts(bad ? "FAIL" : "PASS");
    return bad != 0;
}
