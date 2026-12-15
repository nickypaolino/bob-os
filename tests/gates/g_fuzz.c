/* Gate: all-instrument fuzz. Every instrument x algorithm x velocity {1,64,127} x MIDI note x knob corners.
 *   (a) InstDef level: raw voice (render + post) output must be finite everywhere (no NaN/Inf).
 *   (b) engine level (h1_midi in, h1_render out): output clipping fraction < 0.1% and no NaN in the mix.
 * Notes: 12..120 every FUZZ_STRIDE (default 6); FUZZ_FULL=1 for every note. */
#include "gate_common.h"

#define BLKS 192                         /* control blocks per raw render (~140 ms) */
static float mono[BLKS * CTRL], pl[BLKS * CTRL], pr[BLKS * CTRL];
extern uint32_t h1_fuzz_nan;

static const uint8_t KN[5][4] = {{0, 0, 0, 0}, {100, 100, 100, 100}, {0, 100, 0, 100}, {100, 0, 100, 0}, {50, 50, 50, 50}};

static int raw_finite(const InstDef *d, int algo, int note, int vel, const uint8_t *kn)
{
    Voice v;
    Blk b;
    int k, i, bad = 0;
    memset(&v, 0, sizeof v);
    memset(&b, 0, sizeof b);
    for (k = 0; k < 4; k++) b.k[k] = kn[k] / 100.f;
    b.algo = algo; b.sr = SRATE; b.isr = 1.f / SRATE; b.bpm = 120; b.step = CTRL / (float)SRATE;
    v.stage = 1; v.gate = 1; v.note = (uint8_t)note; v.pitch = (f32)note; v.target = (f32)note; v.vel = (uint8_t)vel;
    v.r1 = 0.3f; v.r2 = 0.7f; v.u[0] = 1; v.part = 1; v.vamp = 1.f; v.vk = 1.f;
    d->block(&b);
    d->note(&v, &b);
    v.env = 1;
    for (i = 0; i < BLKS; i++) {
        d->block(&b);
        d->render(&v, &b, mono + i * CTRL, CTRL);
        v.age += CTRL / (float)SRATE;
        b.time += b.step;
    }
    for (i = 0; i < BLKS * CTRL; i++) if (!isfinite(mono[i])) bad++;
    if (d->post) {
        memcpy(pl, mono, sizeof pl);
        memcpy(pr, mono, sizeof pr);
        for (i = 0; i < BLKS; i++) { d->block(&b); d->post(&b, pl + i * CTRL, pr + i * CTRL, CTRL); }
        for (i = 0; i < BLKS * CTRL; i++) if (!isfinite(pl[i]) || !isfinite(pr[i])) bad++;
    }
    return bad;
}

int main(void)
{
    int stride = getenv("FUZZ_FULL") ? 1 : getenv("FUZZ_STRIDE") ? atoi(getenv("FUZZ_STRIDE")) : 6;
    static const int vels[3] = {1, 64, 127};
    static float L[SRATE / 8], R[SRATE / 8];
    int inst, algo;
    if (stride < 1) stride = 1;
    for (inst = 0; inst < NINST; inst++)
        for (algo = 0; algo < algos_of(inst); algo++) {
            char it[48];
            long bad = 0, tot = 0, clip = 0, combos = 0, nanE = 0;
            int ks, vi, note, i;
            item_name(it, sizeof it, inst, algo);
            if (!gate_select(inst, algo)) continue;
            for (ks = 0; ks < 5; ks++)
                for (vi = 0; vi < 3; vi++)
                    for (note = 12; note <= 120; note += stride) {
                        bad += raw_finite(insts[inst], algo, note, vels[vi], KN[ks]);
                        combos++;
                    }
            /* engine level: a fresh engine per knob corner, every velocity and note */
            for (ks = 0; ks < 5; ks++) {
                gate_select(inst, algo);
                h1_fuzz_nan = 0;
                for (i = 0; i < 4; i++) h1_midi(0xB0, (uint8_t)(20 + i), (uint8_t)(KN[ks][i] * 127 / 100));
                for (vi = 0; vi < 3; vi++)
                    for (note = 12; note <= 120; note += stride) {
                        int j, ph;
                        for (ph = 0; ph < 2; ph++) {
                            int n = ph ? SRATE / 32 : SRATE / 8;
                            h1_midi(ph ? 0x80 : 0x90, (uint8_t)note, (uint8_t)(ph ? 0 : vels[vi]));
                            gate_render(L, R, (uint32_t)n);
                            for (j = 0; j < n; j++) {
                                tot += 2;
                                if (fabs(L[j]) >= CEIL * 0.999) clip++;
                                if (fabs(R[j]) >= CEIL * 0.999) clip++;
                            }
                        }
                    }
                nanE += h1_fuzz_nan;
            }
            gate_result(bad == 0, "fuzz_finite", it, "nonfinite", (double)bad);
            gate_result(nanE == 0, "fuzz_nan_mix", it, "nan", (double)nanE);
            gate_result(tot ? 100.0 * clip / tot < 0.1 : 1, "fuzz_clip", it, "clip_pct", tot ? 100.0 * clip / tot : 0);
            (void)combos;
        }
    return 0;
}
