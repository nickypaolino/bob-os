/* Elixir's MICRO, ten kinds of glitch (dmajka, GPL-3.0; after ttreu's GLITCH), and its LXR-02 cymbal voice (Erica Synths,
 * GPL-3.0): third_party/elixir. Elixir's block is two of bobOS's. */
#include "drums.h"
#define softclip ex_softclip
#include "../third_party/elixir/elixir_drum.h"
#undef softclip
typedef struct {
    union { micro_t m; cym_t c; } u;
    int16_t b[BLOCK];
    uint8_t at;                                  /* BLOCK: the block is used up */
} est_t;
_Static_assert(sizeof(est_t) <= DR_STATE_BYTES, "Elixir state");
_Static_assert(BLOCK % CTRL == 0, "Elixir block");
/* DrumAlgo.sub: 0..9 a MICRO kind (MI_*), 10 the cymbal. Knob ids, MICRO: 1 LENGTH, 2 COLOUR, 3 JITTER, 4 REVERSE,
 * 5 TENSION 0..127, 6 the kind 0..9; the cymbal: 1 DECAY, 2 and 3 the two modulators, 4 CUTOFF, 0..127 */
static uint32_t eq16(int v) { return v >= 127 ? 65536u : (uint32_t)v * 65536u / 127u; }   /* sound.c q16_of */
static f32 hite(void *vst, const DrumHit *h)
{
    est_t *s = (est_t *)vst;
    int k, p[7] = {0, 0, 0, 0, 0, 0, 0};
    p[6] = h->a->sub;
    for (k = 0; k < 4; k++) {
        int id = h->a->k[k].id;
        if (id >= 1 && id <= 6) p[id] = (int)(h->p[k] + 0.5f);
    }
    s->at = BLOCK;
    if (h->a->sub < NMICRO) {
        micro_t *m = &s->u.m;
        if (h->fresh) m->rng = h->seed ? h->seed : 1u;
        m->type = (uint8_t)(p[6] + 1);
        m->len = (uint8_t)p[1]; m->col = (uint8_t)p[2]; m->jit = (uint8_t)p[3]; m->rev = (uint8_t)p[4]; m->tens = (uint8_t)p[5];
        m->strike = 1;
        m->vel = (uint8_t)(h->vel * 127.0f + 0.5f);
        return dr_velgain(h->vel);
    } else {
        cym_t *c = &s->u.c;
        int note = 60 + (int)(h->semi + (h->semi < 0.0f ? -0.5f : 0.5f)), v = (int)(h->vel * 127.0f + 0.5f);
        if (h->fresh) {                          /* the LXR-02's factory kit "Assembly": its cymbal */
            c->osc.midi_freq = 72 << 8 | 0x00;
            c->mod.midi_freq = 70 << 8 | 0x40;
            c->mod2.midi_freq = 103 << 8 | 0x40;
            c->aeg.atk = EG_ONE;
            c->aeg.k = -64999;
            c->aeg.ik = 7939786;
            c->flt.q = 65536;
            c->flt.drive = 1638;
            c->vol = 12900;
            c->dk = 34;
        }
        c->aeg.dec = EG_DEC[p[1] > 120 ? 120 : p[1]];
        c->fm1 = (int32_t)(eq16(p[2]) >> 1);
        c->fm2 = (int32_t)(eq16(p[3]) >> 1);
        c->flt.fval = eq16(p[4]);
        c->flt.dirty = 1;
        cym_trigger(c, (uint32_t)(v < 1 ? 1 : v), (uint32_t)(note < 0 ? 0 : note));
        return 1.0f;
    }
}
static int rene(void *vst, const DrumHit *h, f32 *out, int n)
{
    est_t *s = (est_t *)vst;
    int i, micro = h->a->sub < NMICRO;
    if (s->at >= BLOCK) {
        if (micro) {
            mi_voice_t v;
            f32 o = h->semi * (65536.0f / 12.0f);
            v.osc.inc = (uint32_t)(((uint64_t)MI_C4 * (uint32_t)exp2_q16((int32_t)o)) >> 16);
            mi_run(&s->u.m, &v, s->b);
        } else cym_block(&s->u.c, s->b);
        s->at = 0;
    }
    for (i = 0; i < n; i++) out[i] = (f32)s->b[s->at + i] * (1.0f / 32768.0f);
    s->at = (uint8_t)(s->at + n);
    if (s->at < BLOCK) return 1;
    if (!micro) return 1;                        /* the LXR's voice never stops: its next hit starts from the filter as it is then */
    return s->u.m.on || s->u.m.strike || s->u.m.ten >> 5 != 0;     /* (TENSION still falling: the next hit reads it) */
}
const DrumSrc dr_elx = {hite, rene, sizeof(est_t)};
