/* SLOOP 3's 606 kit (isod89, GPL-3.0): its synthesised drum voice, word for word (third_party/sloop3). */
#include "drums.h"
#define memset __builtin_memset
#include "../third_party/sloop3/sloop3_drum.h"
typedef struct { gb_voice v; gb_patch p; f32 dirt, dirt_prev, hp_prev; uint8_t smooth_hat; } stl_t;
_Static_assert(sizeof(stl_t) <= DR_STATE_BYTES, "SLOOP state");
_Static_assert(GB_BLOCK == CTRL, "SLOOP block");
/* DrumAlgo.sub: the kit's lane (0 KICK 2 SNARE 3 CLAP 4 HAT 5 OPENHAT 7 RIM 9 LOWTOM 10 HITOM 11 CRASH 12 RIDE);
 * knob ids: 1 TUNE -12..12, 2 DECAY -4..3, 3 DRIVE 0..127, 4 the high tom instead of the low one */
static f32 hitl(void *vst, const DrumHit *h)
{
    stl_t *s = (stl_t *)vst;
    int k, lane = h->a->sub;
    s->p.e[0] = s->p.e[1] = s->p.e[2] = s->p.e[3] = 0;
    s->smooth_hat = (uint8_t)(lane == 4 || lane == 5);
    s->dirt = 0.0f;
    for (k = 0; k < 4; k++) {
        int id = h->a->k[k].id, q = (int)(h->p[k] + (h->p[k] < 0.0f ? -0.5f : 0.5f));
        if (id == 3 && s->smooth_hat) {
            f32 inv = (lane == 5) ? (1.0f / 112.0f) : (1.0f / 127.0f);
            s->dirt = clampf(h->p[k] * inv, 0.0f, 1.0f);
        } else if (id >= 1 && id <= 3) {
            s->p.e[id] = q;
        } else if (id == 4 && q) {
            lane = 10;
        }
    }
    if (h->fresh) { s->dirt_prev = s->dirt; s->hp_prev = 0.0f; }
    s->p.e[1] += (int)(h->semi + (h->semi < 0.0f ? -0.5f : 0.5f));
    s->v.note = (uint8_t)(48 + lane);
    s->v.vel = h->vel;
    s->v.seed = h->seed;
    drum_start(&s->v, &s->p, h->fresh);
    if (h->fresh && (lane == 4 || lane == 5 || lane == 11)) {
        /* Balanced 3-high / 3-low initial metal phases: exact 0.00 DC sum at sample 0 (eliminates fresh-hit click!) */
        static const uint32_t ph0[6] = {
            0x15555555u, 0x95555555u, 0x3FFFFFFFu, 0xBFFFFFFFu, 0x6AAAAAAAu, 0xEAAAAAAAu
        };
        for (k = 0; k < 6; k++)
            s->v.s.drum.mph[k] = ph0[k] + ((h->seed * (uint32_t)(k + 1) * 2654435761u) & 0x0FFFFFFFu);
    }
    return 1.0f;
}
static int renl(void *vst, const DrumHit *h, f32 *out, int n)
{
    stl_t *s = (stl_t *)vst;
    int on, i;
    on = synth_render(&s->v, &s->p, out);
    if (s->smooth_hat) {
        f32 inv = (h->sub == 5u) ? (1.0f / 112.0f) : (1.0f / 127.0f);
        s->dirt = clampf(h->p[2] * inv, 0.0f, 1.0f);
    }
    if (s->smooth_hat && (s->dirt > 1.0e-4f || s->dirt_prev > 1.0e-4f)) {
        /* Per-sample interpolated musical analog grit + metallic shimmer for 606 hats (audible across 0..100, zero clicks) */
        f32 d0 = s->dirt_prev, dd = (s->dirt - d0) * (1.0f / (f32)n);
        f32 prev = s->hp_prev;
        for (i = 0; i < n; i++) {
            f32 d = d0 + dd * (f32)(i + 1);
            f32 x = out[i];
            f32 wu = minf(d * 8.0f, 1.0f);
            f32 w = wu * wu * (3.0f - 2.0f * wu);
            f32 drv = 1.0f + d * 8.5f;
            f32 u = x * drv + (0.25f * d) * (x * drv) * (x * drv);
            f32 sat_y = tanh_fast(u) * ((0.42f + 0.35f * d) / (1.0f + d * 1.4f));
            f32 edge = (x - prev) * (0.55f * d * d + 0.20f * d);
            prev = x;
            f32 grit = x * (1.0f - 0.40f * d) + sat_y + edge;
            out[i] = x + (grit - x) * w;
        }
        s->hp_prev = prev;
        s->dirt_prev = s->dirt;
    } else if (s->smooth_hat && n > 0) {
        s->hp_prev = out[n - 1];
    }
    return on;
}
const DrumSrc dr_slp = {hitl, renl, sizeof(stl_t)};
