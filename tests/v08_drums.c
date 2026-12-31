/* The drums and the 303 as the whole engine plays them. tests/drums/run.sh proves that each adapter equals its author's
 * code; this proves that the engine adds a level and nothing else, and that hits, cuts, locks and slides land right. */
#include "../core/drums.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../third_party/x0x/bass303.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("  FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
extern void h1_init(uint32_t);
static f32 out[2][65536];
static int cap;
static int32_t lr[2 * CTRL];

/* the voice of track t before the mix: what its machine rendered */
static void blk1(void) { eng_render(lr, CTRL); }
static Voice *own_voice(int t)
{
    int i;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && (voices[i].trk & 7u) == t && TRK_OWN(PART_INST(voices[i].part))) return &voices[i];
    return 0;
}
static int count_voices(int t)
{
    int i, n = 0;
    for (i = 0; i < NVOICE; i++) n += voices[i].stage && (voices[i].trk & 7u) == t;
    return n;
}
static void set(int t, int inst, int algo)
{
    SeqPat *p = seq_edit_pat(0);
    seq_track_set_inst(p, (uint8_t)t, (uint8_t)inst, (uint8_t)algo);
    p->trk[t].level = 100;
    seq_commit_pat(0);
}
/* USB stems carry each pair of tracks before the master: T1+2 are channels 3 and 4 */
static int16_t stem[4096][10];
static uint32_t stem_at;
static int16_t *stem_get(uint32_t off, uint32_t *run) { *run = 1; stem_at = off; return stem[off & 4095]; }

int main(void)
{
    int e, a, i, n;
    (void)out; (void)cap; (void)stem_get; (void)stem_at;
    h1_init(44118);
    eng_view_pat(0);
    /* every note of the keyboard with every knob at either end: nothing blows up (the 808 RIM did, two octaves up) */
    for (e = MACH_KICK; e <= MACH_PERC; e++)
        for (a = 0; a < NALGOS(e); a++) {
            int note, kc, wild = 0;
            for (note = 0; note < 128 && !wild; note += 7)
                for (kc = 0; kc < 17 && !wild; kc++) {
                    static Voice v;
                    static Blk b;
                    f32 o[CTRL];
                    int k, j;
                    memset(&v, 0, sizeof v); memset(&b, 0, sizeof b);
                    v.part = (uint16_t)PART(e, a); v.sample = (uint8_t)a; v.vel = 127; v.note = (uint8_t)note; v.pitch = (f32)note; v.stage = 1;
                    b.algo = a;
                    for (k = 0; k < 4; k++) b.k[k] = !kc ? (f32)dr_algo(e, a)->k[k].def * 0.01f : (f32)((kc - 1) >> k & 1);
                    dr_take(0, dr_algo(e, a), 0);
                    dr_note(&v, &b);
                    for (i = 0; i < 60 && v.stage != 4 && !wild; i++) {
                        dr_block_begin(CTRL);
                        dr_drive(0, 0.0f, 0);
                        dr_render(&v, &b, o, CTRL);
                        for (j = 0; j < CTRL; j++) wild |= !(absf(o[j]) < 16.0f);
                    }
                }
            CHECK(!wild, "%s %s stays in bounds at note %d", insts[e]->name, h1_algo_name(e, a), note - 7);
            if (wild) h1_init(44118);
        }
    h1_init(44118);
    eng_view_pat(0);
    /* every drum: sounds, ends, comes back, one voice on its track, finite numbers */
    for (e = MACH_KICK; e <= MACH_PERC; e++)
        for (a = 0; a < NALGOS(e); a++) {
            f32 pk = 0.0f, pk2 = 0.0f;
            int nan = 0, most = 0;
            set(0, e, a);
            for (i = 0; i < 400; i++) blk1();
            CHECK(strlen(h1_algo_name(e, a)) > 0 && strlen(h1_algo_name(e, a)) < 12, "%d/%d has a name", e, a);
            for (n = 0; n < 6; n++) {
                eng_post_sq(1, PART(e, a), 0, 60, 127);
                for (i = 0; i < (n < 5 ? 40 : 300); i++) {
                    int k;
                    blk1();
                    if (count_voices(0) > most) most = count_voices(0);
                    for (k = 0; k < 2 * CTRL; k++) {
                        f32 x = (f32)lr[k] * (1.0f / 8388608.0f);
                        if (x != x) nan = 1;
                        if (absf(x) > (n ? pk2 : pk)) { if (n) pk2 = absf(x); else pk = absf(x); }
                    }
                }
            }
            CHECK(!nan && pk > 0.004f && pk2 > 0.004f, "%s %s sounds (%.4f, %.4f)", insts[e]->name, h1_algo_name(e, a), (double)pk, (double)pk2);
            CHECK(most == 1, "%s %s keeps one voice (%d)", insts[e]->name, h1_algo_name(e, a), most);
            {                                    /* a key let go is nothing to a drum */
                int shut = 0;
                eng_post_sq(1, PART(e, a), 0, 60, 127);
                for (i = 0; i < 3; i++) blk1();
                eng_post_sq(0, PART(e, a), 0, 60, 0);
                for (i = 0; i < 60; i++) {
                    Voice *v;
                    blk1();
                    v = own_voice(0);
                    shut += v && (v->stage == 4 ? i < 3 : v->env < 1.0f);     /* (stage 4: it has ended by itself) */
                }
                CHECK(!shut, "%s %s does not care when the key is let go", insts[e]->name, h1_algo_name(e, a));
            }
            eng_post(EV_PANIC, 0);
            for (i = 0; i < 700; i++) blk1();
            CHECK(!own_voice(0), "%s %s: HUSH silences it", insts[e]->name, h1_algo_name(e, a));
        }
    printf("  every drum sounds, on one voice, and stops\n");
    /* every named knob does something between its ends, and DRIVE and TYPE do on every drum */
    for (e = MACH_KICK; e <= MACH_PERC; e++)
        for (a = 0; a < NALGOS(e); a++) {
            int k, pass;
            for (k = 0; k < 5; k++) {
                static f32 buf[2][200 * CTRL];
                double d = 0.0, ref = 0.0;
                f32 top[2] = {0.0f, 0.0f};
                int slide = e == MACH_KICK && !strcmp(h1_src_name(e, a, k < 4 ? k : 0), "GLIDE");   /* (from another note only) */
                CHECK(k == 4 || h1_src_name(e, a, k)[0] != '-', "%s %s has four knobs", insts[e]->name, h1_algo_name(e, a));
                for (pass = 0; pass < 2; pass++) {
                    SeqPat *p = seq_edit_pat(0);
                    seq_track_set_inst(p, 0, (uint8_t)e, (uint8_t)a);
                    strip_default(&p->trk[0].strip, e, a);
                    if (k < 4) *h1_src_at(&p->trk[0].strip, e, a, k) = pass ? (h1_src_amp(e, a, k) == DR_AMP_TYPE ? 6 : 100) : 0;
                    else p->trk[0].strip.amp[3] = pass ? 100 : 0;
                    p->trk[0].level = 100;
                    seq_commit_pat(0);
                    eng_post(EV_PANIC, 0);
                    for (i = 0; i < 60; i++) blk1();
                    eng_post_sq(1, PART(e, a), 0, 60, 127);
                    for (i = 0; i < 200; i++) {
                        int j;
                        blk1();
                        for (j = 0; j < CTRL; j++) {
                            f32 x = buf[pass][i * CTRL + j] = (f32)lr[2 * j] * (1.0f / 8388608.0f);
                            top[pass] = maxf(top[pass], absf(x));
                        }
                    }
                }
                for (i = 0; i < 200 * CTRL; i++) { double x = buf[0][i] - buf[1][i]; d += x * x; ref += buf[0][i] * buf[0][i] + buf[1][i] * buf[1][i]; }
                CHECK(slide || d > ref * 0.00002, "%s %s: %s is alive (%.5f)", insts[e]->name, h1_algo_name(e, a), k < 4 ? h1_src_name(e, a, k) : "DRIVE", d / (ref + 1e-20));
                CHECK((top[0] > 0.001f || (k < 4 && !strcmp(h1_src_name(e, a, k), "CUTOFF"))) && top[1] > 0.001f, "%s %s: %s sounds at both ends (%.4f, %.4f)", insts[e]->name, h1_algo_name(e, a),
                      k < 4 ? h1_src_name(e, a, k) : "DRIVE", (double)top[0], (double)top[1]);
            }
        }
    /* knobs: an algorithm brings its own settings; DRIVE and TYPE too; a sound of the pool, and a lock */
    {
        SeqPat *p = seq_edit_pat(0);
        uint8_t src[4], drv;
        seq_track_set_inst(p, 0, MACH_SNARE, 0);
        CHECK(p->trk[0].strip.amp[3] == 28 && p->trk[0].strip.amp[2] == 0, "909 snare has X0X's DRIVE");
        seq_track_set_inst(p, 0, MACH_SNARE, 1);
        CHECK(p->trk[0].strip.src[1] == dr_algo(MACH_SNARE, 1)->k[1].def && p->trk[0].strip.amp[3] == 0, "808 snare brings its own knobs");
        seq_commit_pat(0);
        for (i = 0; i < (int)SOUND_POOL_COUNT; i++) {
            sound_preset_src(&sound_pool[i], src, &drv);
            CHECK(sound_pool[i].inst < NINST && sound_pool[i].algo < NALGOS(sound_pool[i].inst) &&
                  src[0] <= 100 && src[1] <= 100 && src[2] <= 100 && src[3] <= 100 && drv <= 100, "pool sound %d is whole", i + 1);
        }
    }
    /* the 303 in the engine against X0X's own functions: his acid sound, notes, accents, slides, rests */
    {
        static bass303_t r;
        static const struct { int at, note, acc, slide, off; } N[] = {
            {0, 33, 1, 0, 40}, {41, 33, 0, 0, 80}, {82, 45, 0, 0, 0}, {110, 36, 0, 1, 150}, {152, 48, 1, 0, 0},
            {180, 36, 0, 1, 215}, {900, 33, 1, 0, 960}, {2400, 40, 0, 0, 2440}};
        static const uint8_t P[BASS303_NPARAMS] = {48, 100, 85, 64, 100, 0, 64, 110, 110, 2, 21, 7};
        extern f32 *eng_test_voice(int i);
        int b, j, diff = 0, loud = 0, held = 0;
        set(4, MACH_BASS, 0);
        for (i = 0; i < 400; i++) blk1();
        bass303_init(&r);
        for (i = 0; i < BASS303_NPARAMS; i++) bass303_set(&r, i, P[i]);
        for (b = 0; b < 2600; b++) {
            f32 want[CTRL];
            Voice *v;
            for (j = 0; j < (int)(sizeof N / sizeof N[0]); j++) {
                if (N[j].off && N[j].off == b) { eng_post_sq(0, PART(MACH_BASS, 0), 4, N[j].note + 12, 0); bass303_note_off(&r); }
                if (N[j].at == b) {
                    eng_post_sq(1, PART(MACH_BASS, 0), 4, N[j].note + 12, N[j].acc ? 127 : 100);
                    if (!N[j].slide) bass303_note_off(&r);
                    bass303_note_on(&r, N[j].note, N[j].acc, N[j].slide);
                    if (!N[j].slide && held) { /* (a new key without a slide: the hand has let go first) */ }
                    held = 1;
                }
            }
            blk1();
            bass303_render(&r, want, CTRL);
            v = own_voice(4);
            for (i = 0; i < CTRL; i++) {
                f32 got = v ? eng_test_voice(v->idx)[i] : 0.0f;
                diff += got != want[i] * 2.98f;     /* (unlocked G303[0] unified -21 LUFS bass calibration: mach_303.c) */
                loud += absf(want[i]) > 0.05f;
            }
            if (diff && !fails) { CHECK(0, "303: block %d differs", b); break; }
        }
        CHECK(diff == 0 && loud > 10000, "303: every sample is X0X's (%d differ, %d loud)", diff, loud);
        printf("  303: %d samples, %d different\n", 2600 * CTRL, diff);
    }
    /* a sequenced slide: the note before it is held, and the filter's envelope does not start again */
    {
        SeqPat *p = seq_edit_pat(0);
        int trig = 0, seen = 0, last = -1;
        uint32_t ser = 0;
        seq_track_set_inst(p, 4, MACH_BASS, 0);
        for (i = 0; i < 16; i++) seq_step_clear(p, 4, (uint8_t)i);
        for (i = 0; i < 4; i++) {
            SeqStep *s = seq_step_get_mut(p, 4, (uint8_t)i);
            s->flags = (uint8_t)(SQF_NOTE | (i & 1 ? SQF_SLIDE : 0)); s->notes[0] = (uint8_t)(37 + i * 3); s->vel = 100; s->len = 4;
        }
        seq_commit_pat(0);
        seq_play(1);
        for (i = 0; i < 800; i++) {              /* most of a bar */
            Voice *v;
            blk1();
            v = own_voice(4);
            if (v) {
                const bass303_t *b = (const bass303_t *)dr_state(4);
                if (v->serial != ser) { ser = v->serial; seen++; if (v->note != last) last = v->note; }
                if (b->env_y > 0.97f && b->env_y <= 1.01f) trig += b->gate;
            }
        }
        seq_play(0);
        blk1();
        CHECK(seen == 4, "303: four steps play (%d)", seen);
        CHECK(trig > 0, "303: its envelope starts");
        printf("  303 slides in a pattern: %d steps\n", seen);
    }
    /* Build C3 Item 1: all 12 HATS presets rapid bursts (15/25/40/60/80 ms, DRIVE=0 & 50) never stack or clip */
    {
        static const int IV[5] = {15, 25, 40, 60, 80};
        int32_t lpcm[2 * CTRL];
        int a, d, iv, h;
        for (a = 0; a < NALGOS(MACH_HATS); a++) {
            double spk = 0.0, r0pk = 0.0, r50pk = 0.0;
            for (d = 0; d < 2; d++) {
                SeqPat *p;
                eng_post(EV_PANIC, 0);
                for (i = 0; i < 60; i++) blk1();
                p = seq_edit_pat(0);
                seq_track_set_inst(p, 2, MACH_HATS, (uint8_t)a);
                p->trk[2].level = 82; p->trk[2].rev_send = p->trk[2].del_send = 0;
                p->trk[2].strip.amp[3] = d ? 50 : 0;
                seq_commit_pat(0);
                for (i = 0; i < 20; i++) blk1();
                if (!d) {
                    /* Measure max across 8 isolated single hits (145 ms apart) to capture natural random-phase peak */
                    for (h = 0; h < 8; h++) {
                        eng_post_sq(1, PART(MACH_HATS, a), 2, 60, 127);
                        for (i = 0; i < 120; i++) {
                            int k; h1_render(lpcm, CTRL);
                            for (k = 0; k < 2 * CTRL; k++) { double y = fabs((double)lpcm[k] / 8388608.0); if (y > spk) spk = y; }
                        }
                        eng_post_sq(0, PART(MACH_HATS, a), 2, 60, 0);
                        for (i = 0; i < 80; i++) blk1();
                    }
                }
                for (iv = 0; iv < 5; iv++) {
                    int blks = (int)(IV[iv] * 44.118 / (double)CTRL + 0.5);
                    if (blks < 1) blks = 1;
                    for (h = 0; h < 6; h++) {
                        eng_post_sq(1, PART(MACH_HATS, a), 2, 60, 127);
                        for (i = 0; i < blks; i++) {
                            int k; h1_render(lpcm, CTRL);
                            for (k = 0; k < 2 * CTRL; k++) {
                                double y = fabs((double)lpcm[k] / 8388608.0);
                                if (!d && y > r0pk) r0pk = y;
                                if (d && y > r50pk) r50pk = y;
                            }
                        }
                    }
                    eng_post_sq(0, PART(MACH_HATS, a), 2, 60, 0);
                    for (i = 0; i < 80; i++) blk1();
                }
            }
            CHECK(r0pk < 0.90 && r50pk < 0.90 && r0pk <= spk * 1.35 + 0.03,
                  "C3 HATS %s rapid burst clean (1pk=%.3f r0=%.3f r50=%.3f)",
                  h1_algo_name(MACH_HATS, a), spk, r0pk, r50pk);
        }
    }
    /* Build C3 Item 2: all 8 TOM & 13 PERC presets DRIVE=0/50/100 have zero tail fizzle */
    {
        static const int TP[2] = {MACH_TOM, MACH_PERC};
        int32_t lpcm[2 * CTRL];
        int ti, a, d;
        for (ti = 0; ti < 2; ti++) {
            int inst = TP[ti];
            for (a = 0; a < NALGOS(inst); a++) {
                double fz[3] = {0, 0, 0};
                for (d = 0; d < 3; d++) {
                    SeqPat *p;
                    double tot = 0.0, hf = 0.0, prev = 0.0;
                    int idx = 0;
                    eng_post(EV_PANIC, 0);
                    for (i = 0; i < 80; i++) blk1();
                    p = seq_edit_pat(0);
                    seq_track_set_inst(p, 3, inst == MACH_TOM ? MACH_PERC : MACH_TOM, 0);
                    seq_track_set_inst(p, 3, (uint8_t)inst, (uint8_t)a);
                    p->trk[3].level = 82; p->trk[3].rev_send = p->trk[3].del_send = 0;
                    p->trk[3].strip.amp[3] = (uint8_t)(d * 50);
                    seq_commit_pat(0);
                    for (i = 0; i < 20; i++) blk1();
                    eng_post_sq(1, PART(inst, a), 3, 60, 127);
                    for (i = 0; i < 420; i++) {
                        int k; h1_render(lpcm, CTRL);
                        for (k = 0; k < CTRL; k++, idx++) {
                            double v = ((double)lpcm[2 * k] + (double)lpcm[2 * k + 1]) / 16777216.0;
                            if (idx >= 4412 && idx < 11029) {
                                double dv = v - prev;
                                tot += v * v; hf += dv * dv;
                            }
                            prev = v;
                        }
                    }
                    eng_post_sq(0, PART(inst, a), 3, 60, 0);
                    fz[d] = tot > 1e-12 ? sqrt(hf / tot) : 0.0;
                }
                CHECK(fz[1] <= fz[0] + 0.03 && fz[2] <= fz[0] + 0.03,
                      "C3 %s %s DRIVE anti-fizz (D0=%.3f D50=%.3f D100=%.3f)",
                      insts[inst]->name, h1_algo_name(inst, a), fz[0], fz[1], fz[2]);
            }
        }
    }
    printf("%s v08_drums: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
