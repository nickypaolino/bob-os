/* LOOM-8's tambourine (Charles Vestal, MPL-2.0) and its clang, digisophie (Matt Estela, MIT): third_party/loom. */
#include "drums.h"
#include "../third_party/x0x/fastmath.h"
#include "../third_party/loom/digisophie.c"
#define LOOM_NO_TAMB 1
#define noise lm_noise
#define start lm_start
#include "../third_party/loom/loom_drum.h"
#undef noise
#undef start
_Static_assert(sizeof(dvoice_t) <= DR_STATE_BYTES, "LOOM state");
/* DrumAlgo.sub: DM_TAMB, DM_CLANG; knob ids 0..3 the model's four, 4..7 its second page (clang: MODEL 0..3, SWEEP 64 +-,
 * FEEDBACK, FOLD), 0..127 */
static f32 hitlm(void *vst, const DrumHit *h)
{
    dvoice_t *v = (dvoice_t *)vst;
    f32 kn[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    uint8_t k2[4] = {0, 64, 40, 0};
    int k, vel = (int)(h->vel * 127.0f + 0.5f);
    for (k = 0; k < 4; k++) {
        int id = h->a->k[k].id;
        if (id < 4) kn[id] = (f32)(int)(h->p[k] + 0.5f) * (1.0f / 127.0f);
        else if (id < 8) k2[id - 4] = (uint8_t)(h->p[k] + 0.5f);
    }
    if (h->fresh) v->rng = h->seed;
    /* (the tambourine's jingles are up to 12 kHz: an octave more and they pass the sample rate's half) */
    loom_start(v, h->a->sub, vel < 1 ? 1 : vel, h->a->sub == DM_TAMB && h->semi > 12.0f ? 12.0f : h->semi, kn[0], kn[1], kn[2], kn[3], k2);
    return 1.0f;
}
static int renlm(void *vst, const DrumHit *h, f32 *out, int n)
{
    dvoice_t *v = (dvoice_t *)vst;
    (void)h;
    loom_render(v, out, n);
    return v->on;
}
const DrumSrc dr_loom = {hitlm, renlm, sizeof(dvoice_t)};
