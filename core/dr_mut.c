/* Mutable Instruments' drums (Emilie Gillet, MIT): Plaits' analog and synthetic kick and snare, its two hi-hats and its
 * modal voice, Peaks' FM drum, Braids' CYMB: third_party/mutable. They run at their modules' own rates in their own
 * block sizes, so every number in them stands as published; rs48.h brings them to bobOS's rate. */
#include "drums.h"
#define MI_RAM H1_RAM_DSP                        /* from RAM, as RS48 is (a row of it a sample): from flash an instruction took 3.3
                                                  * cycles on the FM-1, where what runs from RAM takes 2.3 */
#define MI_FAR(f) H1_FAR(f)
#include "../third_party/mutable/mutable_drums.h"
#include "rs48.h"
#define MB 12                                    /* plaits kBlockSize */
enum { MU_ABD, MU_SBD, MU_ASD, MU_SSD, MU_HSQ, MU_HRM, MU_MODAL, MU_PFM, MU_CYMB, MU_N };
typedef struct {
    union { mi_abd ab; mi_sbd sb; mi_asd as; mi_ssd ss; mi_hh hh; mi_modal mo; mi_fmd fm;
            struct { mi_cym c; int16_t z[34 + 24]; } cy; } u;
    uint32_t rng;
    uint8_t trig, quiet, rd, fill, ph;
    f32 b[19 + MB];
} mst_t;
_Static_assert(sizeof(mst_t) <= DR_STATE_BYTES, "Mutable state");
/* the MIDI notes of the drums at C4 on bobOS: 50, 50, 180, 180, 414, 414 Hz, C4; less the 4.6 cents between the module's
 * real clock, which its note table is made for, and 48 kHz */
static const f32 MU_NOTE[7] = {31.304f, 31.304f, 53.480f, 53.480f, 67.900f, 67.900f, 59.954f};
/* knob ids. Plaits: 1 HARMONICS, 2 TIMBRE, 3 MORPH, 0..1000. Peaks: 1 FREQUENCY, 2 FM, 3 DECAY, 4 NOISE, 0..32767 (half
 * the module's 16 bits). Braids: 1 TIMBRE, 2 COLOR 0..32767, 3 the envelope's DECAY 0..127 */
static f32 hitm(void *vst, const DrumHit *h)
{
    mst_t *s = (mst_t *)vst;
    f32 p[5] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, f0 = 0.0f, a, b, c;
    int k, sub = h->a->sub;
    for (k = 0; k < 4; k++) {
        int id = h->a->k[k].id;
        if (id >= 1 && id <= 4) p[id] = h->p[k];
    }
    if (h->fresh) {
        s->rng = h->seed;
        s->fill = 19;                            /* the filter's past: silence */
        switch (sub) {
        case MU_ABD: mi_abd_init(&s->u.ab); break;
        case MU_SBD: mi_sbd_init(&s->u.sb); break;
        case MU_ASD: mi_asd_init(&s->u.as); break;
        case MU_SSD: mi_ssd_init(&s->u.ss); break;
        case MU_HSQ: case MU_HRM: mi_hh_init(&s->u.hh, sub == MU_HRM); break;
        case MU_MODAL: mi_modal_init(&s->u.mo); s->u.mo.harm_lp = p[1] * 0.001f; break;   /* (the pot where it stands) */
        case MU_PFM: mi_fmd_init(&s->u.fm); break;
        default: mi_cym_init(&s->u.cy.c); break;
        }
    }
    a = p[1] * 0.001f; b = p[2] * 0.001f; c = p[3] * 0.001f;
    if (sub <= MU_MODAL) f0 = mi_note_f(MU_NOTE[sub] + h->semi);
    s->trig = 1;
    s->quiet = 0;
    switch (sub) {
    case MU_ABD: mi_abd_set(&s->u.ab, f0, a, b, c, h->vel); return 1.0f;
    case MU_SBD: mi_sbd_set(&s->u.sb, f0, a, b, c, h->vel); return 1.0f;
    case MU_ASD: mi_asd_set(&s->u.as, f0, a, b, c, h->vel); return 1.0f;
    case MU_SSD: mi_ssd_set(&s->u.ss, f0, a, b, c, h->vel); return 1.0f;
    case MU_HSQ: case MU_HRM: mi_hh_set(&s->u.hh, sub == MU_HRM, f0, a, b, c, h->vel); return 1.0f;
    case MU_MODAL: mi_modal_set(&s->u.mo, f0, a, b, c, h->vel); return 1.0f;
    case MU_PFM: {
        f32 f = p[1] * 2.0f + h->semi * (65536.0f / 72.0f);   /* FREQUENCY: 72 semitones over the pot */
        f = f < 0.0f ? 0.0f : f > 65535.0f ? 65535.0f : f;
        mi_fmd_set(&s->u.fm, (uint16_t)f, (uint16_t)(p[2] * 2.0f), (uint16_t)(p[3] * 2.0f), (uint16_t)(p[4] * 2.0f));
        break;
    }
    default: mi_cym_set(&s->u.cy.c, (int)((60.0f + h->semi) * 128.0f), (int)p[1], (int)p[2], 0, (int)p[3]); break;
    }
    return dr_velgain(h->vel);
}
/* one of the module's blocks: 12 samples at 48 kHz */
static H1_RAM_DSP void mu_block(mst_t *s, int sub, f32 *o)
{
    int i, k, trig = s->trig;
    s->trig = 0;
    switch (sub) {
    case MU_ABD: mi_abd_run(&s->u.ab, trig, o, MB); break;
    case MU_SBD: mi_sbd_run(&s->u.sb, &s->rng, trig, o, MB); break;
    case MU_ASD: mi_asd_run(&s->u.as, &s->rng, trig, o, MB); break;
    case MU_SSD: mi_ssd_run(&s->u.ss, &s->rng, trig, o, MB); break;
    case MU_HSQ: mi_hh_run(&s->u.hh, 0, &s->rng, trig, o, MB); break;
    case MU_HRM: mi_hh_run(&s->u.hh, 1, &s->rng, trig, o, MB); break;
    case MU_MODAL: mi_modal_run(&s->u.mo, trig, o, MB); break;
    case MU_PFM: {
        int16_t x[MB];
        mi_fmd_run(&s->u.fm, &s->rng, trig, x, MB);
        for (i = 0; i < MB; i++) o[i] = (f32)x[i] * (1.0f / 32768.0f);
        break;
    }
    default: {                                   /* 24 at 96 kHz, through the half-band */
        int16_t *z = s->u.cy.z;
        for (i = 0; i < 34; i++) z[i] = z[i + 24];
        mi_cym_run(&s->u.cy.c, trig, z + 34);
        for (i = 0; i < MB; i++) {
            const int16_t *m = z + 2 * i + 18;
            f32 y = 0.5f * (f32)m[0];
            for (k = 0; k < 9; k++) y += HB96[k] * (f32)(m[2 * k + 1] + m[-2 * k - 1]);
            o[i] = y * (1.0f / 32768.0f);
        }
        break;
    }
    }
}
static H1_RAM_DSP int renm(void *vst, const DrumHit *h, f32 *out, int n)
{
    mst_t *s = (mst_t *)vst;
    int i, j, sub = h->sub;
    for (i = 0; i < n; i++) {
        const f32 *x;
        if (s->rd + 20 > s->fill) {
            f32 pk = 0.0f;
            int left = s->fill - s->rd;
            for (j = 0; j < left; j++) s->b[j] = s->b[s->rd + j];
            mu_block(s, sub, s->b + left);
            for (j = left; j < left + MB; j++) { f32 v = s->b[j] < 0.0f ? -s->b[j] : s->b[j]; if (v > pk) pk = v; }
            s->quiet = pk < 1.5e-5f ? (uint8_t)(s->quiet + (s->quiet < 255)) : 0;   /* half a 16-bit step */
            s->rd = 0;
            s->fill = (uint8_t)(left + MB);
        }
        x = s->b + s->rd;
        {
            f32 yo, yi;
            if (s->ph < 63) {
                const int16_t *c = RS48[s->ph];
                yo = ((((f32)c[0] * x[0] + (f32)c[1] * x[1]) + (f32)c[2] * x[2]) + (f32)c[3] * x[3])
                   + ((((f32)c[4] * x[4] + (f32)c[5] * x[5]) + (f32)c[6] * x[6]) + (f32)c[7] * x[7])
                   + ((((f32)c[12] * x[12] + (f32)c[13] * x[13]) + (f32)c[14] * x[14]) + (f32)c[15] * x[15])
                   + ((((f32)c[16] * x[16] + (f32)c[17] * x[17]) + (f32)c[18] * x[18]) + (f32)c[19] * x[19]);
                yi = (((f32)c[8] * x[8] + (f32)c[9] * x[9]) + (f32)c[10] * x[10]) + (f32)c[11] * x[11];
            } else {
                const int16_t *c = RS48[125 - s->ph];
                yo = ((((f32)c[19] * x[0] + (f32)c[18] * x[1]) + (f32)c[17] * x[2]) + (f32)c[16] * x[3])
                   + ((((f32)c[15] * x[4] + (f32)c[14] * x[5]) + (f32)c[13] * x[6]) + (f32)c[12] * x[7])
                   + ((((f32)c[7] * x[12] + (f32)c[6] * x[13]) + (f32)c[5] * x[14]) + (f32)c[4] * x[15])
                   + ((((f32)c[3] * x[16] + (f32)c[2] * x[17]) + (f32)c[1] * x[18]) + (f32)c[0] * x[19]);
                yi = (((f32)c[11] * x[8] + (f32)c[10] * x[9]) + (f32)c[9] * x[10]) + (f32)c[8] * x[11];
            }
            out[i] = (yi + yo * 0.125f) * (1.0f / 32767.0f);
        }
        s->rd++;
        s->ph = (uint8_t)(s->ph + 11);
        if (s->ph >= 125) { s->ph = (uint8_t)(s->ph - 125); s->rd++; }
    }
    return s->quiet < 160;                       /* 40 ms of nothing */
}
const DrumSrc dr_mut = {hitm, renm, sizeof(mst_t)};
