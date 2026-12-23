/* BOB-OS V08 — M2: SD-CLAP (Dual-Modal Snare / Rimshot / 4-Tap 11 ms Handclap Engine).
 *
 * V08 recovery: the original engine from 0424647, DSP unchanged. Only the ALGO order differs, so saved
 * patterns keep pointing at the same kind of drum when the upstream ports land in the same slots.
 *
 * Silicon Laws enforced:
 *  - Core-0 sd_note() unpacks variant constants from XIP .rodata into SRAM Voice.s[].
 *  - Core-2-safe .c1_text sd_render() performs ZERO XIP Flash reads, uses strictly H1_INL
 *    mathx.h/dsp.h (zero bare <math.h>), and OVERWRITES out[i] = sig (never +=). */
#include "internal.h"
#include "dsp.h"

typedef struct SdCfg {
    f32 f_mul;       /* modal shell frequency multiplier */
    f32 ratio;       /* 2nd modal frequency ratio */
    f32 body_mix;    /* pitched shell level */
    f32 nz_mix;      /* wire / clap noise level */
    f32 bp_q;        /* crack bandpass Q */
    f32 dec_mul;     /* noise/tail decay scale */
    f32 clap_ms;     /* >0 = authentic 4-tap handclap spacing in ms */
    uint8_t flags;   /* bit 0 = FM electro mode, bit 1 = soft brush attack */
} SdCfg;

/* Unpacked ONLY on Core 0 inside sd_note() — never read from Core 2! */
static const SdCfg SD_CFG[NALGO] = {
    /* 0: 909 SNARE */ {1.00f, 1.755f, 0.72f, 0.90f, 1.35f, 0.95f,  0.0f, 0},
    /* 1: 808 SNARE */ {0.94f, 1.835f, 0.85f, 0.74f, 1.15f, 0.85f,  0.0f, 0},
    /* 2: 909 CLAP  */ {1.45f, 0.28f,  0.00f, 1.18f, 1.95f, 0.95f, 12.2f, 4}, /* bright crisp 1.8kHz + airy sheen + 4-tap */
    /* 3: 808 CLAP  */ {0.72f, 0.04f,  0.00f, 1.24f, 3.65f, 1.48f,  9.4f, 8}, /* woody hollow 1.0kHz high-Q + 3-tap + lush reverb tail */
    /* 4: TIGHT RIM */ {2.15f, 1.980f, 1.05f, 0.28f, 2.40f, 0.32f,  0.0f, 0},
    /* 5: ELECTRO   */ {1.25f, 2.715f, 0.88f, 0.85f, 1.90f, 0.78f,  0.0f, 1},
    /* 6: BRUSH     */ {1.02f, 1.720f, 0.22f, 0.95f, 0.95f, 1.55f,  0.0f, 2},
    /* 7: FAT CRACK */ {0.88f, 1.620f, 0.82f, 1.10f, 1.65f, 1.05f,  0.0f, 0}
};

static void sd_block(const Blk *b) { (void)b; }

static void sd_note(Voice *v, const Blk *b)
{
    int a = (b->algo >= 0 && b->algo < NALGO) ? b->algo : 0;
    const SdCfg *c = &SD_CFG[a];
    v->ph[0] = 0.0f;
    v->ph[1] = 0.0f;
    v->s[0] = 1.0f;                              /* body_env */
    v->s[1] = 1.0f;                              /* nz_env (retriggered on clap taps) */
    v->s[2] = 1.0f;                              /* penv (shell pitch drop) */
    v->s[3] = (c->flags & 2u) ? 0.0f : 1.0f;     /* brush soft-attack ramp */
    v->s[4] = 0.0f;                              /* crack BP ic1 */
    v->s[5] = 0.0f;                              /* crack BP ic2 */
    v->s[6] = 0.0f;                              /* noise HPF state */
    v->s[7] = c->f_mul;
    v->s[8] = c->ratio;
    v->s[9] = c->body_mix;
    v->s[10] = c->nz_mix;
    v->s[11] = c->bp_q;
    v->s[12] = c->dec_mul;
    v->s[13] = c->clap_ms;
    v->u[0] = 0x517CC1B7u ^ ((uint32_t)v->idx * 2654435761u) ^ (v->serial * 3266489917u);
    v->u[1] = 0u;                                /* sample counter for exact multi-tap clap */
    v->u[2] = (uint32_t)c->flags;                /* low 8 bits: mode flags; bits 8..11: monotonic taps fired */
}

static H1_RAM_DSP void sd_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr = b->isr;
    f32 semi = clampf((v->pitch - 60.0f) + b->bend, -24.0f, 36.0f);
    f32 pitch_mul = exp2fx(semi * (1.0f / 12.0f));
    f32 f1 = (90.0f + b->k[0] * 390.0f) * v->s[7] * pitch_mul;
    f32 snap = b->k[1];
    f32 noise_k = b->k[2];
    f32 dec_s = (0.032f * exp2fx(b->k[3] * 4.8f)) * v->s[12];
    f32 body_mix = v->s[9];
    f32 nz_mix = v->s[10];
    f32 clap_ms = v->s[13];
    uint32_t flags = v->u[2] & 0xFFu;
    uint32_t taps_done = (v->u[2] >> 8) & 0x0Fu;
    int is_clap = (clap_ms > 0.5f);
    int flam_on = (!is_clap && snap > 0.55f);
    uint32_t max_taps = is_clap ? ((flags & 8u) ? 2u : 3u) : 2u; /* 909 = 4-hit (0+3), 808 = 3-hit (0+2) */

    /* Bandpass crack center frequency: on claps, K1 TUNE sweeps 2.5+ octaves dramatically! */
    f32 bp_fc = is_clap
        ? clampf((680.0f * exp2fx(noise_k * 1.45f)) * v->s[7] * (0.42f * exp2fx(b->k[0] * 2.45f)) * pitch_mul, 360.0f, 6800.0f)
        : clampf((450.0f * exp2fx(noise_k * 3.4f)) * (0.68f + 0.64f * b->k[0]), 300.0f, 7500.0f);
    Svf bp;
    f32 dbod = exp2fx(-1.442695f * isr / maxf(0.018f, dec_s * (0.38f + 0.25f * (1.0f - snap))));
    f32 dnz_tail = exp2fx(-1.442695f * isr / maxf(0.028f, dec_s));
    f32 dnz_burst = exp2fx(-1.442695f * isr / 0.0038f);  /* razor-crisp 3.8 ms gap between clap taps */
    f32 dp = exp2fx(-1.442695f * isr / 0.0095f);
    uint32_t tap_n = 0u;

    svf_set(&bp, bp_fc, v->s[11], isr);
    if (is_clap) {
        /* 4-tap / 3-tap handclap spacing cleanly scaled by K2 SNAP (8..18 ms), monotonic so live sweeps never miss taps! */
        f32 sp_ms = clap_ms * (0.75f + 0.70f * snap);
        tap_n = (uint32_t)(sp_ms * 0.001f * b->sr);
        if (tap_n < 280u) tap_n = 280u;
    } else if (flam_on) {
        tap_n = (uint32_t)(0.011f * b->sr);
    }

    {
        f32 ph0 = v->ph[0], ph1 = v->ph[1];
        f32 benv = v->s[0], nenv = v->s[1], penv = v->s[2], aenv = v->s[3];
        f32 st0[2] = {v->s[4], v->s[5]};
        f32 hps = v->s[6];
        uint32_t rng = v->u[0], scnt = v->u[1];
        f32 air_mix = is_clap ? (v->s[8] * (0.18f + 0.82f * b->k[0])) : (0.18f + 0.25f * snap);
        f32 wire_gain = is_clap ? (0.78f + 0.35f * noise_k) : (0.45f + 0.75f * noise_k);
        int i;

        for (i = 0; i < n; i++) {
            f32 nz, lp_o, bp_o, wire, body = 0.0f, sig;
            f32 dnz = dnz_tail;

            /* Monotonic handclap burst retriggers (gate snare flam to initial burst window so late K2 sweeps never pop!) */
            if (tap_n > 0u && taps_done < max_taps) {
                if (is_clap || scnt < tap_n * 3u) {
                    if (scnt >= (taps_done + 1u) * tap_n) {
                        taps_done++;
                        nenv = is_clap ? 1.0f : maxf(nenv, 0.72f * (snap - 0.50f) * 2.0f);
                    }
                    if (is_clap && taps_done < max_taps)
                        dnz = dnz_burst;
                } else {
                    taps_done = max_taps;
                }
            }

            /* Dual-modal resonant snare shell (or FM electro clang) */
            if (body_mix > 0.01f) {
                f32 fm_f = f1 * (1.0f + 0.65f * penv * penv);
                if (fm_f > 7000.0f) fm_f = 7000.0f;
                ph0 += fm_f * isr;
                if (ph0 >= 1.0f) ph0 -= (f32)ifloor(ph0);
                ph1 += fm_f * v->s[8] * isr;
                if (ph1 >= 1.0f) ph1 -= (f32)ifloor(ph1);
                if (flags & 1u) {
                    f32 mod = tsin(ph1) * (0.45f + 1.4f * snap) * penv;
                    body = tsin(ph0 + mod * 0.35f) * benv * body_mix;
                } else {
                    f32 m1 = tsin(ph0);
                    f32 m2 = tsin(ph1);
                    body = (m1 * 0.68f + m2 * 0.32f) * benv * body_mix;
                }
            }

            /* Filtered snare wire / handclap crack noise */
            nz = noise_s(&rng);
            hps += (nz - hps) * 0.06f;           /* strip sub-DC */
            SVF_TICK(bp, st0, nz - hps, lp_o, bp_o);
            (void)lp_o;
            wire = (bp_o * (is_clap ? 1.38f : 1.15f) + (nz - hps) * air_mix) * nenv * nz_mix;

            if (flags & 2u && aenv < 1.0f) {
                aenv += isr * 65.0f;             /* 15 ms soft brush swish attack */
                if (aenv > 1.0f) aenv = 1.0f;
            }

            sig = tanh_fast((body + wire * wire_gain) * aenv * 0.92f);
            benv *= dbod;
            nenv *= dnz;
            penv *= dp;
            scnt++;
            out[i] = sig;                        /* overwrite vt[i], never += */
        }

        if (benv < 0.0003f) benv = 0.0f;
        if (nenv < 0.0003f) nenv = 0.0f;
        if (penv < 0.0003f) penv = 0.0f;
        if (absf(st0[0]) < 1.0e-7f) st0[0] = 0.0f;
        if (absf(st0[1]) < 1.0e-7f) st0[1] = 0.0f;
        if (absf(hps) < 1.0e-7f) hps = 0.0f;

        v->ph[0] = ph0; v->ph[1] = ph1;
        v->s[0] = benv; v->s[1] = nenv; v->s[2] = penv; v->s[3] = aenv;
        v->s[4] = st0[0]; v->s[5] = st0[1]; v->s[6] = hps;
        v->u[0] = rng; v->u[1] = scnt;
        v->u[2] = flags | ((taps_done & 0x0Fu) << 8);
        if (benv == 0.0f && nenv == 0.0f && (tap_n == 0u || taps_done >= max_taps)) {
            v->gate = 0;
            v->stage = 4;
            v->env = 0.0f;
        }
    }
}

static void sd_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

const InstDef mach_sd_clap = {
    "SNARE", {240, 240, 240},
    {"TUNE", "SNAP", "NOISE", "DECAY"},
    {"909 SNARE", "808 SNARE", "909 CLAP", "808 CLAP", "TIGHT RIM", "ELECTRO", "BRUSH", "FAT CRACK"},
    {{42, 40, 58, 48}, 0, {0, 96, 20, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.27f, sd_block, sd_note, sd_render, 0, sd_draw, 0
};
