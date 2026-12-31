/* SLOOP 3's 606 kit (isod89, GPL-3.0): its synthesised drum voice, word for word (third_party/sloop3). */
#include "drums.h"
#define memset __builtin_memset
#include "../third_party/sloop3/sloop3_drum.h"
typedef struct { gb_voice v; gb_patch p; f32 dirt, dirt_prev; uint8_t smooth_hat; } stl_t;
_Static_assert(sizeof(stl_t) <= DR_STATE_BYTES, "SLOOP state");
_Static_assert(GB_BLOCK == CTRL, "SLOOP block");
/* DrumAlgo.sub: the kit's lane (0 KICK 2 SNARE 3 CLAP 4 HAT 5 OPENHAT 7 RIM 9 LOWTOM 10 HITOM 11 CRASH 12 RIDE);
 * knob ids: 1 TUNE -12..12, 2 DECAY -4..3, 3 DRIVE 0..127, 4 the high tom instead of the low one */
static f32 hitl(void *vst, const DrumHit *h)
{
    stl_t *s = (stl_t *)vst;
    int k, lane = h->a->sub;
    s->p.e[0] = s->p.e[1] = s->p.e[2] = s->p.e[3] = 0;
    s->smooth_hat = (uint8_t)(lane == 5);
    s->dirt = 0.0f;
    for (k = 0; k < 4; k++) {
        int id = h->a->k[k].id, q = (int)(h->p[k] + (h->p[k] < 0.0f ? -0.5f : 0.5f));
        if (id == 3 && s->smooth_hat) {
            s->dirt = clampf(h->p[k] * (1.0f / 112.0f), 0.0f, 1.0f);
        } else if (id >= 1 && id <= 3) {
            s->p.e[id] = q;
        } else if (id == 4 && q) {
            lane = 10;
        }
    }
    if (h->fresh) s->dirt_prev = s->dirt;
    s->p.e[1] += (int)(h->semi + (h->semi < 0.0f ? -0.5f : 0.5f));
    s->v.note = (uint8_t)(48 + lane);
    s->v.vel = h->vel;
    s->v.seed = h->seed;
    drum_start(&s->v, &s->p, h->fresh);
    return 1.0f;
}
static int renl(void *vst, const DrumHit *h, f32 *out, int n)
{
    stl_t *s = (stl_t *)vst;
    int on, i;
    (void)h;
    on = synth_render(&s->v, &s->p, out);
    if (s->smooth_hat && (s->dirt > 1.0e-4f || s->dirt_prev > 1.0e-4f)) {
        /* Gain-compensated smooth analog grit for 606 OPEN: replaces uncompensated blocky cubic clip */
        f32 d0 = s->dirt_prev, dd = (s->dirt - d0) * (1.0f / (f32)n);
        for (i = 0; i < n; i++) {
            f32 d = d0 + dd * (f32)(i + 1);
            f32 x = out[i] * 0.55f;
            f32 dg = 1.0f + d * 2.6f;
            f32 comp = (1.0f / (1.0f + d * 1.45f)) * (1.0f / 0.55f);
            out[i] = tanh_fast(x * dg + 0.10f * d * x * x) * comp;
        }
        s->dirt_prev = s->dirt;
    }
    return on;
}
const DrumSrc dr_slp = {hitl, renl, sizeof(stl_t)};
