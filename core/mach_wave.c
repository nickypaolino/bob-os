/* BOB-OS V08 — M8: WAVE-SCW (2D Interpolated Wavetable + Pitch-Tapered West-Coast Wavefolder).
 *
 * Silicon Laws enforced:
 *  - Core-0 wave_prefetch() builds/caches the two active 128-sample int8_t wavetable frames in
 *    SRAM wave_cache[NTRK][2][128] (2 KB in .pool) BEFORE c2_run().
 *  - Core-2-safe .c1_text wave_render() performs ZERO XIP Flash reads, uses strictly H1_INL
 *    mathx.h/dsp.h (zero bare <math.h>), applies pitch-tapered West-Coast wavefolding
 *    `fold *= clampf((108.0f - pitch) * (1.0f/36.0f), 0.15f, 1.0f)`, and OVERWRITES out[i] = sig. */
#include "internal.h"
#include "dsp.h"

#define WT_LEN 128u
#define WT_FRAMES 16u

/* Per-voice 2-frame SRAM wavetable cache (14 * 2 * 128 = 3,584 B in .pool — zero poly/P-lock thrash!) */
static int8_t wave_cache[NVOICE][2][WT_LEN] H1_POOL;
static uint8_t wave_cache_bank[NVOICE];
static uint8_t wave_cache_f0[NVOICE];
static uint8_t wave_cache_ready;

static void wave_cache_reset(void)
{
    int i;
    for (i = 0; i < NVOICE; i++) {
        wave_cache_bank[i] = 0xFFu;
        wave_cache_f0[i] = 0xFFu;
    }
    wave_cache_ready = 1u;
}

/* Core-0 bandlimited single-frame synthesizer for banks 0..6 (runs ONLY when bank or frame changes!) */
static void build_wt_frame(int bank, int frame, int8_t dst[WT_LEN])
{
    f32 tmp[WT_LEN];
    f32 u = (f32)frame * (1.0f / (f32)(WT_FRAMES - 1u));
    f32 pk = 0.001f;
    uint32_t i;

    if (bank == 7) {
        /* ALGO 7: SCW BANK — smoothly scans curated SCWs from scw_rom_pcm[] (0..31 -> 16 pairs) */
        int scw_i = (frame * 2) % (int)SCW_COUNT;
        const int16_t *src = scw_rom_pcm[scw_i];
        for (i = 0; i < WT_LEN; i++) {
            int32_t v = ((int32_t)src[i * 2u] + (int32_t)src[i * 2u + 1u]) >> 9;
            if (v > 127) v = 127;
            else if (v < -127) v = -127;
            dst[i] = (int8_t)v;
        }
        return;
    }

    for (i = 0; i < WT_LEN; i++) {
        f32 p = (f32)i * (1.0f / (f32)WT_LEN);
        f32 y = 0.0f;
        int h;

        if (bank == 0) {
            /* 0: BASIC->HARSH (Sine -> Tri -> Warm Saw -> Saw -> Pulse -> Bright Harmonics) */
            f32 s1 = sin_turns(p);
            f32 tri = 1.0f - 4.0f * absf(p - 0.5f);
            f32 sw = 0.0f;
            for (h = 1; h <= 10; h++)
                sw += sin_turns(p * (f32)h) * (1.0f / (f32)h) * (h <= 4 ? 1.0f : u);
            if (u < 0.33f)      y = lerpf(s1, tri, u * 3.0f);
            else if (u < 0.67f) y = lerpf(tri, sw * 0.65f, (u - 0.33f) * 3.0f);
            else                y = lerpf(sw * 0.65f, softclip(sw * 1.6f) + 0.3f * sin_turns(p * 7.0f), (u - 0.67f) * 3.0f);
        } else if (bank == 1) {
            /* 1: FORMANT (Vocal A -> E -> I -> O -> U resonant harmonic peaks) */
            f32 f1 = 2.0f + 6.0f * u;
            f32 f2 = 9.0f - 5.0f * absf(u - 0.5f) * 2.0f;
            for (h = 1; h <= 14; h++) {
                f32 d1 = (f32)h - f1, d2 = (f32)h - f2;
                f32 w = 1.0f / (1.0f + d1 * d1 * 0.8f) + 0.75f / (1.0f + d2 * d2 * 0.6f);
                y += sin_turns(p * (f32)h) * w;
            }
        } else if (bank == 2) {
            /* 2: PPG DIGITAL (Glassy crystalline PPG Wave 2.2 odd/prime overtones) */
            f32 shift = 1.0f + u * 8.0f;
            y = sin_turns(p) * (1.0f - 0.4f * u);
            for (h = 2; h <= 12; h++) {
                f32 d = (f32)h - shift;
                f32 w = (0.75f / (1.0f + d * d * 0.5f)) * ((h & 1) ? 1.0f : 0.55f);
                y += sin_turns(p * (f32)h + 0.12f * (f32)h) * w;
            }
        } else if (bank == 3) {
            /* 3: ORGAN->BELL (Warm drawbar organ morphing into metallic tubular bell) */
            f32 org = sin_turns(p) + 0.65f * sin_turns(p * 2.0f) + 0.45f * sin_turns(p * 3.0f) + 0.25f * sin_turns(p * 4.0f);
            f32 bel = sin_turns(p) * 0.7f + 0.6f * sin_turns(p * 3.0f) + 0.55f * sin_turns(p * 5.0f) +
                      0.45f * sin_turns(p * 7.0f) + 0.35f * sin_turns(p * 11.0f);
            y = lerpf(org * 0.45f, bel * 0.45f, u);
        } else if (bank == 4) {
            /* 4: ACID MORPH (Sweeping resonant formant spike over sawtooth body) */
            f32 peak_h = 2.0f + u * 11.0f;
            for (h = 1; h <= 14; h++) {
                f32 d = (f32)h - peak_h;
                f32 amp = (0.65f / (f32)h) + 0.95f / (1.0f + d * d * 0.7f);
                y += sin_turns(p * (f32)h) * amp;
            }
        } else if (bank == 5) {
            /* 5: PWM TABLE (Bandlimited variable pulse width 50% -> 8% -> hollow) */
            f32 duty = 0.50f - 0.42f * u;
            for (h = 1; h <= 12; h++)
                y += sin_turns(p * (f32)h) * sin_turns(duty * (f32)h) * (1.0f / (f32)h);
        } else {
            /* 6: METALLIC (Industrial FM-ish sideband spectrum) */
            f32 idx = 0.3f + u * 2.4f;
            y = sin_turns(p + idx * sin_turns(p * 3.0f) * 0.45f) * 0.7f +
                sin_turns(p * 2.0f + idx * sin_turns(p * 5.0f) * 0.35f) * (0.3f + 0.4f * u);
        }
        tmp[i] = y;
        if (absf(y) > pk) pk = absf(y);
    }

    /* Remove any tiny DC bias and normalize cleanly to int8_t (-122..+122) */
    {
        f32 mean = 0.0f, sc;
        for (i = 0; i < WT_LEN; i++) mean += tmp[i];
        mean *= (1.0f / (f32)WT_LEN);
        pk = 0.001f;
        for (i = 0; i < WT_LEN; i++) {
            tmp[i] -= mean;
            if (absf(tmp[i]) > pk) pk = absf(tmp[i]);
        }
        sc = 122.0f / pk;
        for (i = 0; i < WT_LEN; i++) {
            int v = (int)(tmp[i] * sc);
            if (v > 127) v = 127;
            else if (v < -127) v = -127;
            dst[i] = (int8_t)v;
        }
    }
}

static void wave_block(const Blk *b) { (void)b; }

static void wave_note(Voice *v, const Blk *b)
{
    (void)b;
    if (!wave_cache_ready) wave_cache_reset();
    v->ph[0] = 0.0f;                             /* main wavetable phase */
    v->ph[1] = 0.0f;                             /* -1 oct sub phase */
    v->s[0] = 0.0f;                              /* gentle post-folder smoothing LP */
}

/* Core-0 per-CTRL-block prefetch (runs BEFORE c2_run()): guarantees Core 2 reads ONLY SRAM! */
void wave_prefetch(Voice *v, const Blk *b, VJob *j, int slot)
{
    int bank = (v->sample < NALGO) ? (int)v->sample : 0;
    int s = (slot >= 0 && slot < NVOICE) ? slot : 0;
    f32 fpos = clampf(b->k[0], 0.0f, 1.0f) * (f32)(WT_FRAMES - 1u);
    int f0 = (int)fpos;
    int f1 = f0 + 1 < (int)WT_FRAMES ? f0 + 1 : (int)WT_FRAMES - 1;

    if (!wave_cache_ready) wave_cache_reset();
    if (wave_cache_bank[s] != (uint8_t)bank || wave_cache_f0[s] != (uint8_t)f0) {
        build_wt_frame(bank, f0, wave_cache[s][0]);
        build_wt_frame(bank, f1, wave_cache[s][1]);
        wave_cache_bank[s] = (uint8_t)bank;
        wave_cache_f0[s] = (uint8_t)f0;
    }
    j->wt0 = wave_cache[s][0];
    j->wt1 = wave_cache[s][1];
    j->wt_frac = fpos - (f32)f0;
}

static H1_RAM_DSP void wave_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const VJob *j = &vj_tab[v->idx];
    const int8_t *t0 = j->wt0;
    const int8_t *t1 = j->wt1;
    f32 wfr = j->wt_frac;
    f32 pitch = v->pitch + b->bend;
    f32 freq = mtof(pitch);
    f32 dt0 = clampf(freq * b->isr, 0.0001f, 0.45f);
    f32 dt_sub = dt0 * 0.5f;

    /* Spec §3.2 exact anti-alias pitch taper for West-Coast wavefolder! */
    f32 ptaper = clampf((108.0f - pitch) * (1.0f / 36.0f), 0.15f, 1.0f);
    f32 fold = b->k[1] * ptaper;
    f32 warp = b->k[2];                          /* K3 WARP: phase distortion / symmetry skew */
    f32 sub_k = b->k[3];                         /* K4 SUB: -1 oct sine/tri foundation */
    /* Phase distortion breakpoint: 0.50 = linear, down to 0.14 = dramatic Serge/CZ asymmetry */
    f32 w_mid = 0.50f - warp * 0.36f;
    f32 inv_a = 0.5f / w_mid;
    f32 inv_b = 0.5f / (1.0f - w_mid);

    f32 p0 = v->ph[0], p1 = v->ph[1];
    f32 flp = v->s[0];
    int i;

    if (!t0 || !t1) {
        for (i = 0; i < n; i++) out[i] = 0.0f;
        return;
    }

    for (i = 0; i < n; i++) {
        f32 wp, fidx, a0, a1, b0, b1, s0, s1, sig, sub;
        uint32_t i0, i1;
        f32 fr;

        p0 += dt0; if (p0 >= 1.0f) p0 -= 1.0f;
        p1 += dt_sub; if (p1 >= 1.0f) p1 -= 1.0f;

        /* K3 WARP: piecewise-linear phase distortion (Casio CZ / West-Coast skew) */
        if (warp > 0.01f)
            wp = (p0 < w_mid) ? (p0 * inv_a) : (0.5f + (p0 - w_mid) * inv_b);
        else
            wp = p0;

        /* 2D Linear Interpolation (frame wfr x sample phase fr) from SRAM wave_cache! */
        fidx = wp * (f32)WT_LEN;
        i0 = (uint32_t)fidx & (WT_LEN - 1u);
        i1 = (i0 + 1u) & (WT_LEN - 1u);
        fr = fidx - (f32)(uint32_t)fidx;

        a0 = (f32)t0[i0]; a1 = (f32)t0[i1];
        b0 = (f32)t1[i0]; b1 = (f32)t1[i1];
        s0 = (a0 + (a1 - a0) * fr) * (1.0f / 128.0f);
        s1 = (b0 + (b1 - b0) * fr) * (1.0f / 128.0f);
        sig = s0 + (s1 - s0) * wfr;

        /* K2 FOLD: West-Coast Buchla/Lockhart sine wavefolder with pitch taper */
        if (fold > 0.01f) {
            f32 drive = 1.0f + fold * 3.8f;
            f32 folded = sin_turns(sig * drive * 0.36f);
            sig = sig * (1.0f - fold * 0.72f) + folded * (fold * 0.88f);
            /* Subtle post-folder smoothing curbs ultra-high fold harmonics */
            flp += (sig - flp) * 0.72f;
            sig = flp;
        }

        /* K4 SUB: pure -1 octave sine/tri foundation */
        if (sub_k > 0.01f) {
            sub = sin_turns(p1) * 0.75f + (1.0f - 4.0f * absf(p1 - 0.5f)) * 0.25f;
            sig = sig * (1.0f - sub_k * 0.28f) + sub * (sub_k * 0.62f);
        }

        out[i] = softclip(sig * 0.88f);          /* overwrite vt[i], never += */
    }

    if (absf(flp) < 1.0e-7f) flp = 0.0f;
    v->ph[0] = p0; v->ph[1] = p1; v->s[0] = flp;
}

static void wave_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

const InstDef mach_wave_scw = {
    "WAVESCW", {240, 240, 240},
    {"POS", "FOLD", "WARP", "SUB"},
    {"BASIC", "FORMANT", "PPG DIGI", "ORG BELL", "ACID WT", "PWM TBL", "METALLIC", "SCW BANK"},
    {{24, 28, 18, 22}, 0, {4, 96, 36, 4}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.23f, wave_block, wave_note, wave_render, 0, wave_draw
};
