/* Overload: h1_render out of time gives faded silence and comes back without a click; h1_load lets voices go at once,
 * the kick last; the sound returns when there is room. (The clock is the test's: h1_late_fn.) */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/drums.h"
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
      turn(1, 95); turn(3, 60); after = (int)eng_voices();
      printf("  %d voices, then %d\n", before, after);
      CHECK(before >= 4 && after <= before - 2, "one turn over the limit lets two voices go"); }
    turn(60, 95); low = eng_vcap();
    CHECK(low <= 3 && playing() <= 3, "always over: down to two or three voices");
    CHECK(pk > 0.01, "which still sound");
    turn(3000, 40); CHECK(eng_vcap() == NVOICE, "with room again every voice is back");
    demo(3); turn(400, 80); CHECK(eng_vcap() == NVOICE, "80% is left alone");
    /* the kick stays */
    h1_init(44118); turn(20, 10);
    eng_post_sq(1, PART(MACH_KICK, 0), 0, 60, 127); turn(1, 10);
    for (i = 0; i < 3; i++) eng_post_sq(1, PART(MACH_JUNO, 0), 7, 48 + 4 * i, 110);
    turn(3, 10); turn(3, 95);
    { int k = 0; for (i = 0; i < NVOICE; i++) k += voices[i].stage && voices[i].stage != 4 && PART_INST(voices[i].part) == MACH_KICK; CHECK(k == 1, "the kick goes last"); }
    printf("v08_guard: %d passed, %d failed\n", checks - fails, fails);
    return fails != 0;
}
