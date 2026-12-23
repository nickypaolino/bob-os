/* Overload: h1_render out of time gives faded silence and comes back without a click; h1_load lets voices go at once,
 * the kick last; the sound returns when there is room. (The clock is the test's: h1_late_fn.) */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/drums.h"
#include "../app/turn.h"
#include <math.h>
#include <stdio.h>
static int32_t pcm[512];
static int checks, fails;
#define CHECK(x, m) do { checks++; if (!(x)) { fails++; printf("FAIL: %s (line %d)\n", m, __LINE__); } } while (0)
static int late_from = 99, asked;                        /* the 32-frame block of the 256 where time is up */
static int late(void) { return asked++ >= late_from; }
static double pk, jump, last;
static void turn(int n, int pct)
{
    int i;
    pk = jump = 0;
    while (n--) {
        asked = 0;
        h1_render(pcm, 256);
        for (i = 0; i < 256; i++) {
            double x = pcm[2 * i] / 8388608.0;
            if (fabs(x) > pk) pk = fabs(x);
            if (fabs(x - last) > jump) jump = fabs(x - last);
            last = x;
        }
        h1_load(pct);
    }
}
static int playing(void) { int i, n = 0; for (i = 0; i < NVOICE; i++) n += voices[i].stage && voices[i].stage != 4; return n; }
static void demo(int p) { SeqChain *c; h1_init(44118); eng_view_pat(p); c = seq_chain_work(); c->start_pat = (uint8_t)p; seq_chain_commit(); turn(40, 10); seq_play(1); turn(170, 10); }
int main(void)
{
    int i, bad = 0, low;
    double still;
    h1_late_fn(late);
    /* a held Juno note, and every place where the time can run out */
    h1_init(44118); turn(20, 10);
    { SeqPat *p = seq_edit_pat(0); seq_track_set_inst(p, 7, MACH_JUNO, 0); p->trk[7].strip.src[2] = 0; seq_commit_pat(0); }
    eng_post_sq(1, PART(MACH_JUNO, 0), 7, 48, 110); turn(170, 10); turn(80, 10);
    still = jump;
    CHECK(pk > 0.003, "(it sounds)");
    for (i = 7; i >= 1; i--) {
        late_from = i; turn(1, 10); if (jump > still * 1.5 + pk * 0.15) bad++;
        late_from = 99; turn(3, 10); if (jump > still * 1.5 + pk * 0.15) bad++;
    }
    CHECK(!bad, "out of time and back: faded, no step");
    late_from = 0; turn(4, 10); turn(4, 10); CHECK(pk < 1e-5, "no time at all: silence, not old sound");
    late_from = 99; turn(8, 10); CHECK(pk > 0.003, "and it is still there after");
    /* the governor, on the demo that froze the unit */
    demo(3);
    { int before = (int)eng_voices(), after;
      turn(1, 140); turn(3, 60);
      CHECK((int)eng_voices() >= before - 1 && eng_vcap() == NVOICE, "one long turn is nothing: every voice stays");
      demo(3); before = (int)eng_voices();
      turn(1, H1_LOAD_CUT); turn(3, 60); after = (int)eng_voices();
      printf("  %d voices, then %d\n", before, after);
      CHECK(before >= 4 && after <= before - 2, "a turn cut short lets two voices go"); }
    turn(100, 95); low = eng_vcap();
    CHECK(low <= 3 && playing() <= 3, "always over: down to two or three voices");
    CHECK(pk > 0.01, "which still sound");
    turn(420, 40); CHECK(eng_vcap() == NVOICE, "with room again every voice is back within 2.5 s");
    demo(3); turn(400, 80); CHECK(eng_vcap() == NVOICE, "80% is left alone");
    /* the whole loop, with app/turn.h and a clock (544 ticks a frame): a block costs a base and so much a voice, and
     * every 21st turn (a step) twice that. Whatever the amount, it must settle with no turn cut short, the main loop must
     * have its tenth over any half a second, and no turn may end a whole block late */
    { int per, starved = 0, dry = 0;
      for (per = 4; per <= 40; per += per < 6 ? 1 : 2) {
          Turn u = {0};
          uint32_t clk = 0;
          double behind = 0, half = 0, worst = 0;
          int t, cut = 0, b, held = 0;
          demo(3); late_from = 99;
          for (t = 0; t < 1400; t++) {
              int over = 0; uint32_t used = 0, cost = (uint32_t)((20.0 + per * (int)eng_voices() / 4.0) * 139.264 * (t % 21 ? 1.0 : 2.0));
              turn_begin(&u, clk, 256);
              for (b = 0; b < 8; b++) { if (turn_late(&u, clk + used)) { over = 1; break; } used += cost; }
              clk += used; turn_end(&u, clk, 256);
              late_from = over ? b : 99;
              turn(1, over ? H1_LOAD_CUT : (int)(used * 100u / 139264u));
              behind += used / 139264.0 - 1.0; if (behind < 0) behind = 0;
              if (behind > worst) worst = behind;
              half += used / 139264.0; if (t % 86 == 85) { if (half > 86 * 0.93) starved++; half = 0; }
              if (t >= 1000) { cut += over; held += (int)eng_voices(); }
          }
          late_from = 99;
          if (worst > 0.9) dry++;
          printf("  %d a voice: %d of 400 turns cut, %.1f voices, latest %.2f of a block\n", per, cut, held / 400.0, worst);
          if (cut > 8) bad++;
      }
      CHECK(!bad, "at every load the governor ends the cutting");
      CHECK(!starved, "the screen and the buttons always get their tenth");
      CHECK(!dry, "no turn ends a block late: no hole in the sound"); }
    /* the kick stays */
    h1_init(44118); turn(20, 10);
    eng_post_sq(1, PART(MACH_KICK, 0), 0, 60, 127); turn(1, 10);
    for (i = 0; i < 3; i++) eng_post_sq(1, PART(MACH_JUNO, 0), 7, 48 + 4 * i, 110);
    turn(3, 10); turn(40, 95);
    { int k = 0; for (i = 0; i < NVOICE; i++) k += voices[i].stage && voices[i].stage != 4 && PART_INST(voices[i].part) == MACH_KICK; CHECK(k == 1, "the kick goes last"); }
    /* what a hand plays stays while the pattern's own notes can go */
    h1_init(44118); turn(20, 10);
    eng_post_sq(1, PART(MACH_BASS_303, 0), 4, 40, 100); eng_post_sq(1, PART(MACH_PERC, 0), 2, 60, 100); eng_post_sq(1, PART(MACH_HATS, 0), 1, 60, 100);
    turn(1, 10); h1_key(17, 1); h1_key(17, 0); h1_key(4, 1); turn(2, 10); turn(1, H1_LOAD_CUT); turn(2, 60);
    { int k = 0; for (i = 0; i < NVOICE; i++) k += voices[i].stage && voices[i].stage != 4 && (voices[i].trk & 7) == 7; CHECK(k == 1, "a note under the finger stays"); }
    { double was = -1; int ok = h1_taper(0.0f) == 0.0f && fabs(h1_taper(1.0f) - 1.0) < 1e-3;
      for (i = 1; i <= 100; i++) { double g = 20 * log10(h1_taper(i * 0.01f)); if (i > 3 && fabs(g - was - 0.4) > 0.02) ok = 0; was = g; }
      CHECK(ok, "MASTER: 0.4 dB a click all the way, silent only at 0"); }
    printf("v08_guard: %d passed, %d failed\n", checks - fails, fails);
    return fails != 0;
}
