/* SLOOP 3's 606 kit (isod89, GPL-3.0): its synthesised drum voice, word for word (third_party/sloop3). */
#include "drums.h"
#define memset __builtin_memset
#include "../third_party/sloop3/sloop3_drum.h"
typedef struct { gb_voice v; gb_patch p; } stl_t;
_Static_assert(sizeof(stl_t) <= DR_STATE_BYTES, "SLOOP state");
_Static_assert(GB_BLOCK == CTRL, "SLOOP block");
/* DrumAlgo.sub: the kit's lane (0 KICK 2 SNARE 3 CLAP 4 HAT 5 OPENHAT 7 RIM 9 LOWTOM 10 HITOM 11 CRASH 12 RIDE);
 * knob ids: 1 TUNE -12..12, 2 DECAY -4..3, 3 DRIVE 0..127, 4 the high tom instead of the low one */
static f32 hitl(void *vst, const DrumHit *h)
{
    stl_t *s = (stl_t *)vst;
    int k, lane = h->a->sub;
    s->p.e[0] = s->p.e[1] = s->p.e[2] = s->p.e[3] = 0;
    for (k = 0; k < 4; k++) {
        int id = h->a->k[k].id, q = (int)(h->p[k] + (h->p[k] < 0.0f ? -0.5f : 0.5f));
        if (id >= 1 && id <= 3) s->p.e[id] = q;
        else if (id == 4 && q) lane = 10;
    }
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
    (void)h; (void)n;
    return synth_render(&s->v, &s->p, out);
}
const DrumSrc dr_slp = {hitl, renl, sizeof(stl_t)};
