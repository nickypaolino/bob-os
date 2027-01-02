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
    /* a spike, and then 80 for good (a pattern, a reverb and a bass): the voices come back there too, JUNO's with them; at 84,
     * where one more would not fit, they wait */
    demo(3); turn(100, 95); low = eng_vcap(); turn(4, 80);
    CHECK(low < 6, "(the spike took voices)");
    turn(800, 80); CHECK(eng_vcap() == NVOICE && eng_jcap() == 4, "a spike, then 80%: every voice is back within 5 s");
    demo(3); turn(100, 95); turn(20, 84); low = eng_vcap(); turn(800, 84); CHECK(eng_vcap() == 8 && eng_vcap() < NVOICE, "at 84% vcap recovers to 8-track floor and waits below NVOICE");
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
    /* a hand's JUNO chord over the busiest pattern, the load by a model (a base, a drum 3, the first JUNO note 8 more, each 5):
     * the JUNO is thinned out, the pattern plays on as it does without it, and the newest note stays */
    { int chord, base; double drums[2] = {0, 0};
      for (base = 40; base <= 50; base += 5)
      for (chord = 0; chord < 2; chord++) {
          int t, k, n = 0, over = 0, cap = NVOICE, jmin = 9, jmax = 0, newest = 1;
          demo(3); st.active_trk = 7;
          { SeqPat *p = seq_edit_pat(3); int q; seq_track_set_inst(p, 7, MACH_JUNO, 0);
            for (q = 0; q < SQ_NSTEP; q++) seq_step_clear(p, 7, (uint8_t)q);     /* (its own chords would take turns with the hand's) */
            seq_commit_pat(3); }
          drums[chord] = 0;
          for (t = 0; t < 1200; t++) {
              int d = 0, j = 0, l, has = 0;
              if (chord && t >= 200 && t < 230 && t % 10 == 0) eng_post_note(1, 48 + (t - 200) / 10 * 4, 100, 0);
              if (chord && t == 230) eng_post_note(1, 60, 100, 0);
              for (k = 0; k < NVOICE; k++) if (voices[k].stage) {
                  if (PART_INST(voices[k].part) == MACH_JUNO) { if (voices[k].env > 0.99f) { j++; has |= voices[k].note == 60; } } else d++;
              }
              l = base + 3 * d + (j ? 8 : 0) + 5 * j;
              turn(1, l);
              if (t < 300) continue;
              n++; drums[chord] += d; over += l > 100;
              if (eng_vcap() < cap) cap = eng_vcap();
              if (j < jmin) jmin = j;
              if (j > jmax) jmax = j;
              newest &= has;
          }
          drums[chord] /= n;
          if (!chord) continue;
          printf("  base %d: pattern voices %.2f alone, %.2f under a chord of 4 (%d..%d of it sound), cap %d\n", base, drums[0], drums[1], jmin, jmax, cap);
          CHECK(fabs(drums[1] - drums[0]) < 0.02 && cap == NVOICE, "a JUNO chord takes nothing from the pattern");
          CHECK(jmin >= 1 && newest, "and its newest note stays");
          CHECK(!over, "and no turn is over");
      } }
    /* two JUNO tracks (no pattern is made so; one from outside is put right as it loads), a chord held on each: the two
     * share the JUNO's limit, and the pattern still plays on */
    { int t, k, n = 0, over = 0, cap = NVOICE, jmax = 0, jmin = 99; double drums = 0;
      demo(3); st.active_trk = 7;
      { SeqPat *p = seq_edit_pat(3); int q, y;
        for (y = 6; y < 8; y++) { seq_track_set_inst(p, (uint8_t)y, MACH_JUNO, 0); for (q = 0; q < SQ_NSTEP; q++) seq_step_clear(p, (uint8_t)y, (uint8_t)q); }
        seq_commit_pat(3); }
      for (t = 0; t < 1200; t++) {
          int d = 0, j = 0, l;
          if (t >= 200 && t < 280 && t % 10 == 0) eng_post_sq(1, PART(MACH_JUNO, 0), 6 + (t / 10 & 1), 48 + (t - 200) / 10 * 3, 100);
          for (k = 0; k < NVOICE; k++) if (voices[k].stage) {
              if (PART_INST(voices[k].part) == MACH_JUNO) j += voices[k].env > 0.99f; else d++;
          }
          l = 42 + 3 * d + (j ? 16 : 0) + 5 * j;
          turn(1, l);
          if (t < 400) continue;
          n++; drums += d; over += l > 100;
          if (eng_vcap() < cap) cap = eng_vcap();
          if (j > jmax) jmax = j;
          if (j < jmin) jmin = j;
      }
      printf("  two JUNO tracks: %d..%d of their 8 notes sound, pattern voices %.2f, cap %d, %d turns over\n", jmin, jmax, drums / n, cap, over);
      CHECK(cap == NVOICE && drums / n > 1.0, "two JUNO tracks take nothing from the pattern");
      CHECK(jmin >= 1 && !over, "and stay under the limit"); }
    /* with room, all four sound; and the limit goes again once the load is down */
    h1_init(44118); turn(20, 10);
    { SeqPat *p = seq_edit_pat(0); seq_track_set_inst(p, 7, MACH_JUNO, 0); seq_commit_pat(0); }
    for (i = 0; i < 4; i++) eng_post_sq(1, PART(MACH_JUNO, 0), 7, 48 + 4 * i, 110);
    turn(40, 60); CHECK((int)eng_voices() == 4, "at 60% a chord has its four notes");
    turn(60, 95); CHECK(eng_voices() == 2 && eng_jcap() == 2, "always over: down to two voices");
    turn(420, 40); CHECK(eng_jcap() == 4, "with room again it may have four");
    /* what the guard took does not come back with the pattern's next chord */
    demo(3); turn(1, H1_LOAD_CUT);
    { int most = 0, k, j;
      for (k = 0; k < 60; k++) { turn(1, 84); for (i = j = 0; i < NVOICE; i++) j += voices[i].stage && PART_INST(voices[i].part) == MACH_JUNO && voices[i].env > 0.99f; if (k > 2 && j > most) most = j; }
      CHECK(eng_jcap() == 1 && most == 1, "a pattern's chord keeps to the guard's limit"); }
    /* the kick stays */
    h1_init(44118); turn(20, 10);
    eng_post_sq(1, PART(MACH_KICK, 0), 0, 60, 127); turn(1, 10);
    for (i = 0; i < 3; i++) eng_post_sq(1, PART(MACH_JUNO, 0), 7, 48 + 4 * i, 110);
    turn(3, 10); turn(40, 95);
    { int k = 0; for (i = 0; i < NVOICE; i++) k += voices[i].stage && voices[i].stage != 4 && PART_INST(voices[i].part) == MACH_KICK; CHECK(k == 1, "the kick goes last"); }
    /* what a hand plays stays while the pattern's own notes can go */
    h1_init(44118); turn(20, 10);
    eng_post_sq(1, PART(MACH_BASS, 0), 4, 40, 100); eng_post_sq(1, PART(MACH_PERC, 0), 2, 60, 100); eng_post_sq(1, PART(MACH_HATS, 0), 1, 60, 100);
    turn(1, 10); h1_key(17, 1); h1_key(17, 0); h1_key(4, 1); turn(2, 10); turn(1, H1_LOAD_CUT); turn(2, 60);
    { int k = 0; for (i = 0; i < NVOICE; i++) k += voices[i].stage && voices[i].stage != 4 && (voices[i].trk & 7) == 7; CHECK(k == 1, "a note under the finger stays"); }
    /* held JUNO notes against a pattern whose own track plays chords (D's T8): the hand's stay, whatever the pattern does */
    { static const struct { int n, notes[4], how; const char *what; } H[6] = {   /* how: 1 MONO, 2 every voice taken, 3 borrowed drums */
          {4, {50, 57, 62, 69}, 0, "four held notes stay over the pattern's chords"},
          {1, {0, 0, 0, 0}, 0, "a held note the pattern plays too stays the hand's"},
          {1, {52, 0, 0, 0}, 1, "MONO: a held note stays"},
          {2, {50, 57, 0, 0}, 0, "two held notes stay"},
          {4, {50, 57, 62, 69}, 2, "every voice taken: the held notes stay"},
          {4, {50, 57, 62, 69}, 3, "a kick, a 303 or a sample borrowed on the JUNO's track: the held notes stay"}};
      int c, t, k, q;
      for (c = 0; c < 6; c++) {
          int most = 0, kicks = 0, note[4], lost = 0, others = 0, after = 0;
          demo(3); st.active_trk = 7;
          { SeqPat *p = seq_edit_pat(3); int first = 0;
            for (q = 0; q < SQ_NSTEP && !first; q++) { const SeqStep *x = seq_step_get(p, 7, (uint8_t)q); first = x && (x->flags & SQF_NOTE) ? x->notes[0] : 0; }
            if (H[c].how == 1) p->trk[7].vmode = VMODE_MONO;
            for (i = 5; H[c].how == 2 && i < 7; i++) {   /* two samplers playing chords */
                seq_track_set_inst(p, (uint8_t)i, MACH_DT_SMP, 0); p->trk[i].vmode = VMODE_POLY; p->trk[i].drum_bus = 0;
                for (q = 0; q < 16; q++) { SeqStep *x = seq_step_get_mut(p, (uint8_t)i, (uint8_t)q);
                    if (x) { x->flags |= SQF_NOTE; for (k = 0; k < 4; k++) x->notes[k] = (uint8_t)(41 + (q * 5 + i) % 17 + 4 * k); } }
            }
            for (q = 0; H[c].how == 3 && q < 16; q++) {
                int id, want = q % 3 == 0 ? MACH_KICK : q % 3 == 1 ? MACH_BASS : MACH_DT_SMP;
                for (id = 0; id < SOUND_POOL_COUNT && sound_pool[id].inst != want; id++) { }
                if (id == SOUND_POOL_COUNT) continue;
                seq_step_clear(p, 7, (uint8_t)q);
                { SeqStep *x = seq_step_get_mut(p, 7, (uint8_t)q); if (x) { x->flags = SQF_NOTE; x->notes[0] = 61; x->vel = 110; x->len = 4; } }
                seq_lock_set(p, 7, (uint8_t)q, SQLP_SOUND, (uint8_t)(0x80 | id));
            }
            seq_commit_pat(3);
            CHECK(first, "(the pattern's JUNO track has steps)");
            for (k = 0; k < H[c].n; k++) note[k] = H[c].notes[k] ? H[c].notes[k] : first - 1; }
          for (k = 0; k < H[c].n; k++) eng_post_note(1, note[k], 100, 0);
          turn(4, 10);
          for (t = 0; t < 1400; t++) {                   /* 8 s: four bars */
              turn(1, 10);
              for (k = 0; k < H[c].n; k++) {
                  int has = 0;
                  for (i = 0; i < NVOICE; i++)
                      has |= voices[i].stage && voices[i].stage != 4 && voices[i].gate && voices[i].seq != 2 && voices[i].note == note[k];
                  lost += !has;
              }
              for (i = k = 0; i < NVOICE; i++) { k += voices[i].stage != 0; kicks += voices[i].stage && (voices[i].trk & 7) == 7 && PART_INST(voices[i].part) != MACH_JUNO; }
              if (k > most) most = k;
              for (i = 0; i < NVOICE; i++)
                  others += voices[i].stage && voices[i].gate && voices[i].seq == 2 && PART_INST(voices[i].part) == MACH_JUNO;
          }
          printf("  held %d: %d turns without one of them, %d turns of the pattern's own, %d of what it borrows, %d voices at most\n", H[c].n, lost, others, kicks, most);
          CHECK(!lost, H[c].what);
          CHECK(H[c].n == 4 || H[c].how == 1 ? !others : others > 100, "and the pattern has the voices that are left");
          CHECK(H[c].how != 2 || most == NVOICE, "(every voice was taken)");
          CHECK(H[c].how != 3 || kicks > 100, "(the borrowed sounds play)");
          for (k = 0; k < H[c].n; k++) eng_post_note(0, note[k], 0, 0);
          for (t = 0; t < 700; t++) {
              turn(1, 10);
              for (i = 0; i < NVOICE; i++)
                  after += voices[i].stage && voices[i].gate && voices[i].seq == 2 && PART_INST(voices[i].part) == MACH_JUNO;
          }
          CHECK(H[c].how == 3 || after > 100, "let go, and the pattern plays its chords again");
      } }
    /* 16 notes that go on sounding on two other tracks, then a chord of four by hand: each key gets a voice of theirs, not
     * the key's before it */
    { static const int N[4] = {50, 57, 62, 69};
      int a, k, had = 0, full = 0;
      h1_init(44118); turn(20, 10); st.active_trk = 7;
      for (a = 0; a < NALGOS(MACH_DT_SMP) && dtsmp_sample_is_drum(a); a++) { }
      { SeqPat *p = seq_edit_pat(0); seq_track_set_inst(p, 7, MACH_JUNO, 0); p->trk[7].vmode = VMODE_POLY;
        for (i = 5; i < 7; i++) { seq_track_set_inst(p, (uint8_t)i, MACH_DT_SMP, (uint8_t)a); p->trk[i].vmode = VMODE_POLY; p->trk[i].drum_bus = 0; }
        seq_commit_pat(0); }
      turn(2, 10);
      for (i = 0; i < 16; i++) { eng_post_sq(1, PART(MACH_DT_SMP, a), 5 + (i & 1), 40 + i, 100); turn(1, 10); }
      for (i = 0; i < NVOICE; i++) full += voices[i].stage && voices[i].stage != 4 && voices[i].gate;
      CHECK(full == NVOICE, "(16 notes go on sounding)");
      for (k = 0; k < 4; k++) { eng_post_note(1, N[k], 100, 0); turn(2, 10); }
      for (k = 0; k < 4; k++) for (i = 0; i < NVOICE; i++)
          had += voices[i].stage && voices[i].stage != 4 && voices[i].gate && PART_INST(voices[i].part) == MACH_JUNO && voices[i].note == N[k];
      printf("  a chord of 4 into %d sounding notes: %d of it sound\n", full, had);
      CHECK(had == 4, "every voice taken: a chord's own keys don't take each other"); }
    { double was = 0.0; int ok = h1_taper(0.0f) == 0.0f && fabs(h1_taper(1.0f) - 1.0) < 1e-6 &&
          h1_taper(0.25f) >= 0.16f && h1_taper(0.25f) <= 0.20f &&
          h1_taper(0.50f) >= 0.35f && h1_taper(0.50f) <= 0.45f;
      for (i = 1; i <= 100; i++) { double g = h1_taper(i * 0.01f); if (g <= was) ok = 0; was = g; }
      CHECK(ok, "MASTER: smooth monotonic perceptual taper, audible at 25%/50%, exact 0..1"); }
#ifdef H1_FUZZ
    /* a slide never takes up a note that is being cut: silenced a moment before the slide, and back, it is struck anew */
    { extern int eng_test_cut(int i);
      int at, v, hits = 0, bad_ = 0;
      for (at = 0; at < 60; at++) {
          SeqPat *p; int k, fresh = 0;
          h1_init(44118); turn(8, 10);
          p = seq_edit_pat(0); seq_track_set_inst(p, 7, MACH_JUNO, 0);
          for (k = 0; k < 2; k++) { SeqStep *x = seq_step_get_mut(p, 7, (uint8_t)k); x->flags = (uint8_t)(SQF_NOTE | (k ? SQF_SLIDE : 0)); x->notes[0] = (uint8_t)(49 + 5 * k); x->vel = 110; x->len = 24; }
          seq_commit_pat(0); seq_play(1);
          for (k = 0; k < 400; k++) {
              if (k == 140 + at || k == 142 + at) { p = seq_edit_pat(0); p->trk[7].mute = k == 140 + at; seq_commit_pat(0); }
              asked = 0;
              h1_render(pcm, CTRL);
              for (v = 0; v < NVOICE; v++) if (voices[v].stage && voices[v].stage != 4 && (voices[v].trk & 7u) == 7u) { if (eng_test_cut(v)) bad_++; else if (k > 143 + at && voices[v].note == 53) fresh = 1; }
          }
          hits += fresh;
      }
      printf("  a slide just after a mute: struck in %d of 60 runs, on a note being cut in %d blocks\n", hits, bad_);
      CHECK(hits > 20 && !bad_, "a slide doesn't take up a note that is being cut"); }
#endif
    printf("v08_guard: %d passed, %d failed\n", checks - fails, fails);
    return fails != 0;
}
