/* BOB-OS V08 — M8: WAVE-SCW (Crystal-Clear 16-Bit 2D Wavetable + Smooth West-Coast Wavefolder).
 *
 * Silicon Laws & Studio DSP Upgrades:
 *  - Shared 8-slot 16-bit int16_t SRAM wavetable cache (wave_slot[8][2][128] = 4 KB in .pool),
 *    keyed by (bank, f0): an 8-note chord builds the pair ONCE via fast SRAM tsin() -> ZERO
 *    ISR CPU spike / ZERO clicks when turning K1 POS live!
 *  - Core-2-safe .c1_text wave_render() performs ZERO XIP Flash reads, uses strictly H1_INL
 *    tsin()/tanh_fast(), exponential K3 WARP across 0..100, and pre-smoothed West-Coast K2 FOLD. */
#include "internal.h"
#include "dsp.h"

#define WT_LEN    128u
#define WT_FRAMES 16u
#define WT_SLOTS  NVOICE

/* Shared 16-slot 16-bit SRAM wavetable cache (8,192 B in .pool — matches NVOICE so
 * in-block eviction of an earlier voice's wt0/wt1 buffer is mathematically impossible!) */
static int16_t wave_slot[WT_SLOTS][2][WT_LEN] H1_POOL;
static uint8_t wave_slot_bank[WT_SLOTS];
static uint8_t wave_slot_f0[WT_SLOTS];
static uint32_t wave_slot_age[WT_SLOTS];
static uint32_t wave_slot_blk[WT_SLOTS];
static uint32_t wave_slot_tick;
static uint32_t wave_blk_id;
static uint8_t wave_cache_ready;

static void wave_cache_reset(void)
{
    uint32_t i;
    for (i = 0; i < WT_SLOTS; i++) {
        wave_slot_bank[i] = 0xFFu;
        wave_slot_f0[i] = 0xFFu;
        wave_slot_age[i] = 0u;
        wave_slot_blk[i] = 0u;
    }
    wave_slot_tick = 1u;
    wave_blk_id = 1u;
    wave_cache_ready = 1u;
}

void wave_prefetch_begin(void)
{
    if (!wave_cache_ready) wave_cache_reset();
    if (++wave_blk_id == 0u) {
        uint32_t i;
        for (i = 0; i < WT_SLOTS; i++) wave_slot_blk[i] = 0u;
        wave_blk_id = 1u;
    }
}

/* Fast Core-0 16-bit bandlimited single-frame builder using SRAM tsin() (5x faster, zero ISR hitch!) */
static void build_wt_frame(int bank, int frame, int16_t dst[WT_LEN])
{
    f32 tmp[WT_LEN];
    f32 u = (f32)frame * (1.0f / (f32)(WT_FRAMES - 1u));
    f32 pk = 0.001f;
    uint32_t i;

    if (bank == 7) {
        /* ALGO 7: SCW BANK — directly scans curated 16-bit SCWs from scw_rom_pcm[] */
        int scw_i = (frame * 2) % (int)SCW_COUNT;
        const int16_t *src = scw_rom_pcm[scw_i];
        for (i = 0; i < WT_LEN; i++)
            dst[i] = (int16_t)(((int32_t)src[i * 2u] + (int32_t)src[i * 2u + 1u]) >> 1);
        return;
    }

    for (i = 0; i < WT_LEN; i++) {
        f32 p = (f32)i * (1.0f / (f32)WT_LEN);
        f32 y = 0.0f;
        int h;

        if (bank == 0) {
            /* 0: BASIC->HARSH (Pure Sine -> Warm Tri -> Crisp Saw -> Bright Harmonics) */
            f32 s1 = tsin(p);
            f32 tri = 1.0f - 4.0f * absf(p - 0.5f);
            f32 sw = 0.0f;
            for (h = 1; h <= 10; h++)
                sw += tsin(p * (f32)h) * (1.0f / (f32)h) * (h <= 4 ? 1.0f : u);
            if (u < 0.33f)      y = lerpf(s1, tri, u * 3.0f);
            else if (u < 0.67f) y = lerpf(tri, sw * 0.65f, (u - 0.33f) * 3.0f);
            else                y = lerpf(sw * 0.65f, tanh_fast(sw * 1.4f) + 0.25f * tsin(p * 7.0f), (u - 0.67f) * 3.0f);
        } else if (bank == 1) {
            /* 1: FORMANT (Vocal A -> E -> I -> O -> U resonant harmonic peaks) */
            f32 f1 = 2.0f + 6.0f * u;
            f32 f2 = 9.0f - 5.0f * absf(u - 0.5f) * 2.0f;
            for (h = 1; h <= 12; h++) {
                f32 d1 = (f32)h - f1, d2 = (f32)h - f2;
                f32 w = 1.0f / (1.0f + d1 * d1 * 0.8f) + 0.75f / (1.0f + d2 * d2 * 0.6f);
                y += tsin(p * (f32)h) * w;
            }
        } else if (bank == 2) {
            /* 2: PPG DIGITAL (Glassy crystalline PPG Wave 2.2 odd/prime overtones) */
            f32 shift = 1.0f + u * 8.0f;
            y = tsin(p) * (1.0f - 0.35f * u);
            for (h = 2; h <= 12; h++) {
                f32 d = (f32)h - shift;
                f32 w = (0.75f / (1.0f + d * d * 0.5f)) * ((h & 1) ? 1.0f : 0.55f);
                y += tsin(p * (f32)h + 0.12f * (f32)h) * w;
            }
        } else if (bank == 3) {
            /* 3: ORGAN->BELL (Warm drawbar organ morphing into crystalline tubular bell) */
            f32 org = tsin(p) + 0.65f * tsin(p * 2.0f) + 0.45f * tsin(p * 3.0f) + 0.25f * tsin(p * 4.0f);
            f32 bel = tsin(p) * 0.7f + 0.6f * tsin(p * 3.0f) + 0.55f * tsin(p * 5.0f) +
                      0.45f * tsin(p * 7.0f) + 0.35f * tsin(p * 11.0f);
            y = lerpf(org * 0.45f, bel * 0.45f, u);
        } else if (bank == 4) {
            /* 4: ACID MORPH (Sweeping resonant formant spike over sawtooth body) */
            f32 peak_h = 2.0f + u * 10.0f;
            for (h = 1; h <= 12; h++) {
                f32 d = (f32)h - peak_h;
                f32 amp = (0.65f / (f32)h) + 0.90f / (1.0f + d * d * 0.7f);
                y += tsin(p * (f32)h) * amp;
            }
        } else if (bank == 5) {
            /* 5: PWM TABLE (Bandlimited variable pulse width 50% -> 8% -> hollow) */
            f32 duty = 0.50f - 0.42f * u;
            for (h = 1; h <= 12; h++)
                y += tsin(p * (f32)h) * tsin(duty * (f32)h) * (1.0f / (f32)h);
        } else {
            /* 6: METALLIC (Industrial FM-ish sideband spectrum) */
            f32 idx = 0.22f + u * 1.15f;
            y = tsin(p + idx * tsin(p * 3.0f) * 0.38f) * 0.7f +
                tsin(p * 2.0f + idx * tsin(p * 5.0f) * 0.30f) * (0.3f + 0.4f * u);
        }
        tmp[i] = y;
        if (absf(y) > pk) pk = absf(y);
    }

    /* Strip DC and normalize cleanly to 16-bit int16_t (-30000..+30000) */
    {
        f32 mean = 0.0f, sc;
        for (i = 0; i < WT_LEN; i++) mean += tmp[i];
        mean *= (1.0f / (f32)WT_LEN);
        pk = 0.001f;
        for (i = 0; i < WT_LEN; i++) {
            tmp[i] -= mean;
            if (absf(tmp[i]) > pk) pk = absf(tmp[i]);
        }
        sc = 30000.0f / pk;
        for (i = 0; i < WT_LEN; i++) {
            int32_t v = (int32_t)(tmp[i] * sc);
            if (v > 32000) v = 32000;
            else if (v < -32000) v = -32000;
            dst[i] = (int16_t)v;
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
    v->s[0] = 0.0f;                              /* pre-folder smoothing LP (kills harsh alias clip!) */
    v->s[1] = 0.0f;                              /* post-folder smoothing LP */
    v->s[2] = 0.0f;                              /* 95 Hz chord clarity HPF */
}

/* Core-0 per-CTRL-block shared-LRU prefetch (runs BEFORE c2_run()): chords share 1 build! */
void wave_prefetch(Voice *v, const Blk *b, VJob *j, int slot)
{
    int bank = (v->sample < NALGO) ? (int)v->sample : 0;
    f32 fpos = clampf(b->k[0], 0.0f, 1.0f) * (f32)(WT_FRAMES - 1u);
    int f0 = (int)fpos;
    int f1 = f0 + 1 < (int)WT_FRAMES ? f0 + 1 : (int)WT_FRAMES - 1;
    uint32_t i, pick = 0u, best_age = 0xFFFFFFFFu;
    int hit = -1;
    (void)slot;

    if (!wave_cache_ready) wave_cache_reset();
    if (++wave_slot_tick == 0u) {
        for (i = 0; i < WT_SLOTS; i++) wave_slot_age[i] = 0u;
        wave_slot_tick = 1u;
    }
    for (i = 0; i < WT_SLOTS; i++) {
        if (wave_slot_bank[i] == (uint8_t)bank && wave_slot_f0[i] == (uint8_t)f0) {
            hit = (int)i;
            break;
        }
        /* NEVER evict a slot already pinned by an earlier voice in the current CTRL block! */
        if (wave_slot_blk[i] != wave_blk_id && wave_slot_age[i] < best_age) {
            best_age = wave_slot_age[i];
            pick = i;
        }
    }
    if (hit < 0) {
        build_wt_frame(bank, f0, wave_slot[pick][0]);
        build_wt_frame(bank, f1, wave_slot[pick][1]);
        wave_slot_bank[pick] = (uint8_t)bank;
        wave_slot_f0[pick] = (uint8_t)f0;
        hit = (int)pick;
    }
    wave_slot_age[hit] = wave_slot_tick;
    wave_slot_blk[hit] = wave_blk_id;
    j->wt0 = wave_slot[hit][0];
    j->wt1 = wave_slot[hit][1];
    j->wt_frac = fpos - (f32)f0;
}

static H1_RAM_DSP void wave_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const VJob *j = &vj_tab[v->idx];
    const int16_t *t0 = j->wt0;
    const int16_t *t1 = j->wt1;
    f32 wfr = j->wt_frac;
    f32 pitch = v->pitch + b->bend;
    f32 freq = mtof(pitch);
    f32 dt0 = clampf(freq * b->isr, 0.0001f, 0.45f);
    f32 dt_sub = dt0 * 0.5f;

    /* Pitch anti-alias taper for silky West-Coast Buchla wavefolder */
    f32 ptaper = clampf((108.0f - pitch) * (1.0f / 36.0f), 0.15f, 1.0f);
    f32 fold = b->k[1] * ptaper;
    f32 warp = b->k[2];                          /* K3 WARP: exponential CZ/Serge phase distortion! */
    f32 sub_k = b->k[3];                         /* K4 SUB: pure -1 oct sine/tri foundation */
    /* Exponential warp curve: dramatic, smooth harmonic sweep starting right from K3 = 10..100! */
    f32 w_mid = 0.50f * exp2fx(-warp * 2.55f);   /* 0.50 -> 0.085 smoothly */
    f32 inv_a = 0.5f / w_mid;
    f32 inv_b = 0.5f / (1.0f - w_mid);
    f32 hpf_k = (pitch >= 54.0f && sub_k < 0.25f) ? (H1_TAU * 95.0f * b->isr) : 0.0f;

    f32 p0 = v->ph[0], p1 = v->ph[1];
    f32 flp_pre = v->s[0], flp_post = v->s[1], hpf_s = v->s[2];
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

        if (warp > 0.01f)
            wp = (p0 < w_mid) ? (p0 * inv_a) : (0.5f + (p0 - w_mid) * inv_b);
        else
            wp = p0;

        /* 2D Linear Interpolation from crystal-clear 16-bit SRAM wave_slot! */
        fidx = wp * (f32)WT_LEN;
        i0 = (uint32_t)fidx & (WT_LEN - 1u);
        i1 = (i0 + 1u) & (WT_LEN - 1u);
        fr = fidx - (f32)(uint32_t)fidx;

        a0 = (f32)t0[i0]; a1 = (f32)t0[i1];
        b0 = (f32)t1[i0]; b1 = (f32)t1[i1];
        s0 = (a0 + (a1 - a0) * fr) * (1.0f / 32768.0f);
        s1 = (b0 + (b1 - b0) * fr) * (1.0f / 32768.0f);
        sig = s0 + (s1 - s0) * wfr;

        /* K2 FOLD: pre-smoothed liquid Buchla sine wavefolder (zero harsh digital foldover clip!) */
        if (fold > 0.01f) {
            f32 drive = 0.85f + fold * 2.45f;
            f32 folded;
            flp_pre += (sig - flp_pre) * (0.48f - 0.18f * fold);
            folded = tsin(flp_pre * drive * 0.34f);
            sig = sig * (1.0f - fold * 0.72f) + folded * (fold * 0.74f);
            flp_post += (sig - flp_post) * 0.65f;
            sig = flp_post;
        } else {
            flp_pre = sig;
            flp_post = sig;
        }

        /* K4 SUB: pure -1 octave sine/tri foundation */
        if (sub_k > 0.01f) {
            sub = tsin(p1) * 0.78f + (1.0f - 4.0f * absf(p1 - 0.5f)) * 0.22f;
            sig = sig * (1.0f - sub_k * 0.25f) + sub * (sub_k * 0.56f);
        }
        if (hpf_k > 0.0f) {
            hpf_s += (sig - hpf_s) * hpf_k;
            sig -= hpf_s;
        }

        out[i] = tanh_fast(sig * 0.84f);         /* zero-div clean saturation; overwrite vt[i] */
    }

    if (absf(flp_pre) < 1.0e-7f) flp_pre = 0.0f;
    if (absf(flp_post) < 1.0e-7f) flp_post = 0.0f;
    if (absf(hpf_s) < 1.0e-7f) hpf_s = 0.0f;
    v->ph[0] = p0; v->ph[1] = p1;
    v->s[0] = flp_pre; v->s[1] = flp_post; v->s[2] = hpf_s;
}

static void wave_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

const InstDef mach_wave_scw = {
    "WAVESCW", {240, 240, 240},
    {"POS", "FOLD", "WARP", "SUB"},
    {"BASIC", "FORMANT", "PPG DIGI", "ORG BELL", "ACID WT", "PWM TBL", "METALLIC", "SCW BANK"},
    {{24, 24, 18, 12}, 0, {4, 96, 36, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.23f, wave_block, wave_note, wave_render, 0, wave_draw, 0
};
