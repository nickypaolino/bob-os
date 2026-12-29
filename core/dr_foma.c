/* FOMAJAM's modelled Simmons SDS and CR-78 (konsumer, GPL-3.0), word for word (third_party/fomajam). Its noise is one
 * generator for all voices: these drums stay on core 0 (DRF_CORE0), each track keeps its own place in it. */
#include "drums.h"
#define FOMA_BOBOS_ONLY 1
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wexcess-initializers"   /* (its table is cut to the row used) */
#endif
#include "../third_party/fomajam/foma_drum.h"
typedef struct { dv_t v; uint32_t xr; } stf_t;
_Static_assert(sizeof(stf_t) <= DR_STATE_BYTES, "FOMAJAM state");
/* DrumAlgo.sub: machine, voice; knob ids: 0 tune 1 decay 2 tone 3 extra (0..127, 64 as modelled), 4 the voice's size: + 0..2 */
static const uint8_t FM[][2] = {{M_SDS, V_SD}, {M_SDS, V_LT}, {M_CR78, V_MC}};
static f32 hitf(void *vst, const DrumHit *h)
{
    stf_t *s = (stf_t *)vst;
    track_t t;
    uint8_t kn[4] = {64, 64, 64, 64};
    int k, m = FM[h->a->sub][0], vc = FM[h->a->sub][1];
    for (k = 0; k < 4; k++) {
        int id = h->a->k[k].id, q = (int)(h->p[k] + 0.5f);
        if (id < 4) kn[id] = (uint8_t)q;
        else if (id == 4) vc += q;
    }
    t.tune = kn[0]; t.decay = kn[1]; t.tone = kn[2]; t.extra = kn[3];
    if (h->fresh) s->xr = 2463534242u;
    voice_start(&s->v, &t, m, vc, (int)(h->semi + (h->semi < 0.0f ? -0.5f : 0.5f)));
    s->v.gain = (int32_t)(((int64_t)(127 * (int)(h->vel * 127.0f + 0.5f) * 2) * foma_gain(m, vc)) >> 15);   /* (drum_hit) */
    s->v.on = 1;
    return 1.0f;
}
static int renf(void *vst, const DrumHit *h, f32 *out, int n)
{
    stf_t *s = (stf_t *)vst;
    int32_t b[CTRL];
    uint32_t r = xr;
    int i;
    (void)h;
    for (i = 0; i < n; i++) b[i] = 0;
    if (s->v.on) { xr = s->xr; voice_render(&s->v, b, (uint32_t)n); s->xr = xr; xr = r; }
    for (i = 0; i < n; i++) out[i] = (f32)b[i] * (1.0f / 32768.0f);
    return s->v.on;
}
const DrumSrc dr_foma = {hitf, renf, sizeof(stf_t)};
