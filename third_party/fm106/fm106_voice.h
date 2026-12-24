/* SPDX-License-Identifier: GPL-3.0-only */
/* FM-106's voice, cut from firmware/src/fm106_engine.h (PatttF, GPL-3.0-only; commit in THIRD_PARTY_NOTICES.md).
 * Changed for bobOS: the engine's one panel is a struct a voice points at, the LFO buffer is an argument, output is one
 * voice as floats of the same whole numbers, pitch arrives with the bend in it, no hold pedal; and three additions that
 * do nothing at their neutral values: KR-106's oscillator, its per-voice trims, and a cutoff between slider steps.
 * tests/juno/run.sh compares it with the untouched engine. */
#pragma once
#include <stdint.h>
#include "fm106_tables.h"
#include "fm106_osc.h"
#include "fm106_vcf.h"
#include "fm106_adsr.h"
#include "fm106_chorus.h"
#include "../kr106/kr106_osc.h"
#ifndef FM106_KR_OSC
#define FM106_KR_OSC 1
#endif

typedef struct {
    uint8_t note;               /* MIDI note (0..127), 255 = unassigned */
    uint8_t gate;               /* 1 = held, 0 = released */
    uint8_t vel;                /* velocity (1..127) */
    uint8_t gliding;            /* 1 = exponential legato portamento curr_inc -> base_inc */
    uint8_t seq_vel;            /* 0 = non-seq (pure Juno invariant), 1..127 = seq step vel */
    uint8_t seq_accent;         /* 1 = seq ACCENT step (Roland VCF+VCA emphasis) */
    uint32_t age;               /* note-on age for voice stealing */
    uint32_t base_inc;          /* target pitch phase step */
    uint32_t curr_inc;          /* live slewed pitch phase step during legato slide */
    fm106_dco_t dco;
    kr106_osc_t kr;             /* bobOS: the second oscillator */
    fm106_vcf_t vcf;
    fm106_adsr_t adsr;
    float dc_post_osc;
    float dc_post_vcf;
    int32_t vca_slew;           /* Q15 VCA RC slew filter state (tau = 687 us) */
    int32_t vcf_slew;           /* 14-bit VCF cutoff CV RC slew state (tau = 522 us) */
} fm106_voice_t;

typedef struct {
    uint16_t vcf_cutoff14;      /* cutoff slider << 7 */
    uint8_t vcf_resonance, vcf_env_mod, vcf_env_polarity, vcf_lfo_mod, vcf_kbd_track;
    uint8_t dco_lfo_depth, dco_pwm_depth, dco_pwm_mode;
    uint8_t vca_mode;
    uint8_t osc_kr;             /* 0 = fm-106's oscillator, 1 = KR-106's */
    float trim_vca, trim_width, trim_freq;   /* 1, 1, 0 = none */
    int32_t trim_pw_lo;         /* 0 = none: pulse width at slider 0, off 50%, in 2^-32 turns */
    uint32_t pw_step;           /* FM106_PW_STEP = none: pulse width per slider step */
} fm106_panel_t;

/* Calculate phase step inc for MIDI note and octave range */
static inline __attribute__((always_inline)) uint32_t fm106_calc_inc(uint32_t note, int8_t oct_shift, uint8_t range)
{
    int32_t n = (int32_t)note + (oct_shift * 12);
    if (range == 0) n -= 12;        /* 16' (-1 oct) */
    else if (range == 2) n += 12;   /* 4'  (+1 oct) */

    if (n < 0) n = 0;
    if (n > 127) n = 127;

    uint32_t semi = (uint32_t)n % 12u;
    uint32_t oct = (uint32_t)n / 12u;
    uint32_t inc = FM106_INC_C9[semi];
    if (oct < 10u) {
        inc >>= (10u - oct);
    } else if (oct > 10u) {
        inc <<= (oct - 10u);
    }
    return inc;
}

/* A key, as fm106_note_on has it for POLY I (retrigger: the voice still sounds). base_inc comes from the caller. */
static void fm106_voice_on(fm106_voice_t *v, const fm106_panel_t *e, uint32_t note, int is_retrigger)
{
    v->note = (uint8_t)note;
    v->gate = 1;
    v->gliding = 0;
    v->curr_inc = v->base_inc;
    if (!is_retrigger) {
        fm106_dco_reset(&v->dco);
        kr106_osc_reset(&v->kr, &v->dco);
        v->vca_slew = 0;
    }
    if (!v->dco.saw_on && !v->dco.pulse_on && !v->dco.sub_on && v->dco.noise_level == 0 && e->vcf_resonance > 80) {
        if (v->vcf.z[0] == 0.0f && v->vcf.z[1] == 0.0f) v->vcf.z[0] = 50.0f * (1.0f / 32768.0f);
    }
    fm106_adsr_gate_on(&v->adsr);
}

/* A slide, as fm106_note_slide_voice */
static void fm106_voice_slide(fm106_voice_t *v, const fm106_panel_t *e, uint32_t new_note, uint32_t base_inc, uint8_t accent)
{
    if (!v->curr_inc) v->curr_inc = v->base_inc;
    v->note = (uint8_t)new_note;
    v->gate = 1;
    v->base_inc = base_inc;
    v->gliding = (v->curr_inc != v->base_inc) ? 1u : 0u;
    if (v->adsr.stage == FM106_ENV_IDLE || v->adsr.stage == FM106_ENV_RELEASE ||
        accent || (e->vca_mode == 0u && v->adsr.env14 < 1024u)) {
        fm106_adsr_gate_on(&v->adsr);
    }
}

static FM106_RAM_FUNC void fm106_render_voice(const fm106_panel_t *e, fm106_voice_t *v, const int16_t *g_lfo_buf, float *sum, uint32_t n)
{
    if (v->adsr.stage == FM106_ENV_IDLE && !v->gate && v->vca_slew <= 10) {
        v->vca_slew = 0;
        for (uint32_t i = 0; i < n; i++) sum[i] = 0;
        return;   /* Voice silent */
    }

    /* VCF base parameters for this voice (0x3F80 / 127 == 128, 254 / 127 == 2) */
    uint16_t vcfCutoff  = e->vcf_cutoff14;      /* bobOS: the slider << 7, or between two of its steps */
    uint8_t lfoToVcf    = (uint8_t)(e->vcf_lfo_mod << 1);
    uint8_t vcfEnvMod   = (uint8_t)(e->vcf_env_mod << 1);
    uint8_t vcfKeyTrack = (uint8_t)(e->vcf_kbd_track << 1);
    uint8_t envPol      = (e->vcf_env_polarity == 0) ? 1u : 0u;
    uint16_t pitch88    = (uint16_t)((uint32_t)v->note << 8);
    uint8_t vcf_res     = e->vcf_resonance;
    uint8_t pw_depth    = e->dco_pwm_depth;
    uint8_t pw_mode     = e->dco_pwm_mode;
    uint8_t dco_lfo     = e->dco_lfo_depth;
    uint8_t vca_mode    = e->vca_mode;

    /* Sequencer per-step dynamics & accent (100% invariant 1.0x for keys/arp/MIDI) */
    float vca_norm = 1.0f / 32768.0f;
    if (v->seq_vel != 0u) {
        if (v->seq_accent) {
            uint32_t boosted = (uint32_t)vcfCutoff + 1400u;
            vcfCutoff = (uint16_t)(boosted > 0x3FFFu ? 0x3FFFu : boosted);
            vca_norm = 1.22f * (1.0f / 32768.0f);
        } else if (v->seq_vel < 96u) {
            float g = 0.25f + 0.75f * ((float)v->seq_vel * (1.0f / 96.0f));
            vca_norm = g * (1.0f / 32768.0f);
        } else if (v->seq_vel > 100u) {
            float t = (float)(v->seq_vel - 100u) * (1.0f / 27.0f);
            uint32_t boosted = (uint32_t)vcfCutoff + (uint32_t)(t * 900.0f);
            vcfCutoff = (uint16_t)(boosted > 0x3FFFu ? 0x3FFFu : boosted);
            vca_norm = (1.0f + 0.16f * t) * (1.0f / 32768.0f);
        }
    }

    vca_norm *= e->trim_vca;             /* KR-106's voice differences (kr106_osc.h); 1.0 = none */
    float trim_width = e->trim_width, trim_freq = e->trim_freq;
    int32_t pw_lo = e->trim_pw_lo;
    uint32_t pw_step = e->pw_step;
#if FM106_KR_OSC
    uint8_t kr = e->osc_kr;
#else
    enum { kr = 0 };            /* bobOS: left out of the build */
#endif

    /* When DCO LFO depth is 0 and not gliding, eff_inc and 1/eff_inc are invariant across the block */
    uint32_t base_inc = v->base_inc;
    uint8_t gliding = v->gliding;
    float glide_inc = gliding ? (float)(v->curr_inc ? v->curr_inc : base_inc) : 0.0f;
    float target_inc = (float)base_inc;
    uint32_t static_inc = base_inc;
    uint32_t static_blep_inc = (static_inc < 2u) ? 0u : static_inc;
    float static_inv_inc = static_blep_inc ? (1.0f / (float)static_blep_inc) : 0.0f;
    uint16_t dac_slewed = (uint16_t)v->vcf_slew;   /* held VCF CV, refreshed every 4th sample */

    for (uint32_t i = 0; i < n; i++) {
        int32_t lfo_s = (int32_t)g_lfo_buf[i];

        uint32_t eff_inc;
        uint32_t blep_inc;
        float inv_inc;
        if (gliding || dco_lfo > 0) {
            if (gliding) {
                glide_inc += (target_inc - glide_inc) * 0.00055f;
                eff_inc = (uint32_t)glide_inc;
            } else {
                eff_inc = base_inc;
            }
            if (dco_lfo > 0) {
                /* Continuous per-sample DCO LFO modulation (~±1 semitone at full depth) */
                int32_t pitch_mod = (lfo_s * (int32_t)dco_lfo) >> 15;
                eff_inc = (uint32_t)((int32_t)eff_inc + ((pitch_mod * (int32_t)(eff_inc >> 8)) >> 3));
            }
            blep_inc = (eff_inc < 2u) ? 0u : eff_inc;
            inv_inc = blep_inc ? (1.0f / (float)blep_inc) : 0.0f;
        } else {
            eff_inc  = static_inc;
            blep_inc = static_blep_inc;
            inv_inc  = static_inv_inc;
        }

        /* Continuous per-sample VCF LFO modulation */
        uint16_t vcfLfoSignal = 0;
        uint8_t lfoPol = 0;
        if (lfoToVcf > 0) {
            uint16_t lfoVal = (uint16_t)(((lfo_s < 0 ? -lfo_s : lfo_s) * 0x1FFFu) >> 15);
            vcfLfoSignal = (uint16_t)(((uint32_t)lfoToVcf * lfoVal) >> 9);
            lfoPol = (lfo_s < 0) ? 1u : 0u;
        }

        /* ADSR envelope */
        int32_t env_q15 = fm106_adsr_process(&v->adsr);

        /* VCA level using hardware 2SA1015/BA662 exponential curve with RC slew filter
         * Models C58 (0.1µF) || R106 (10K) || R105 (22K) -> tau = 687 us (1.51 ms rise/fall) */
        uint32_t vca_idx = (uint32_t)env_q15 >> 7;   /* 0..255 */
        if (vca_idx > 255u) vca_idx = 255u;
        int32_t vca_hw = FM106_VCA_HW[vca_idx];
        int32_t vca_target = (vca_mode == 1) ? (v->gate ? 32767 : 0) : vca_hw;
        v->vca_slew += ((vca_target - v->vca_slew) * 1064) >> 15;
        int32_t vca_gain = v->vca_slew;

        /* DCO audio sample with FPU reciprocal PolyBLEP */
        int32_t dco_s = kr ? kr106_dco_process(&v->kr, &v->dco, eff_inc, pw_depth, pw_mode, lfo_s, pw_lo, pw_step)
                           : fm106_dco_process_fast(&v->dco, eff_inc, blep_inc, inv_inc, pw_depth, pw_mode, lfo_s, pw_lo, pw_step);

        /* Post-DCO DC blocker (1.59 Hz, models 10µF coupling cap between DCO and VCF) */
        dco_s = fm106_dc_block(dco_s, &v->dc_post_osc);

        /* VCF Cutoff calculated via genuine D7811G DAC calculation, updated at 11.025 kHz
         * (every 4th sample; the original voice CPU updated its cutoff DAC at ~236 Hz).
         * Holding the CV for 4 samples lets fm106_vcf_process reuse its cached
         * coefficients (g1, k, 1/(1+kG)) on 3 of every 4 samples while the cutoff is
         * moving, instead of recomputing (incl. a float divide) on every sample of every
         * voice during envelope/LFO sweeps. n is a multiple of 4, so i == 0 always updates. */
        if ((i & 3u) == 0u) {
            uint16_t env14_interp = (uint16_t)(env_q15 >> 1);
            uint16_t dac = fm106_calc_vcf_freq(
                vcfCutoff, vcfLfoSignal, 0, vcfEnvMod, vcfKeyTrack,
                lfoPol, 0, envPol, env14_interp, pitch88);
            if (trim_width != 1.0f) dac = kr106_trim_dac(dac, trim_freq, trim_width);

            /* VCF Cutoff CV analog RC slew filter: tau = 522 us. Per-sample Q15 coefficient
             * 1393 compounded over the 4-sample step: 1 - (1 - 1393/32768)^4 = 0.15951 -> 5227 */
            if (v->vcf_slew == 0) {
                v->vcf_slew = (int32_t)dac;
            } else {
                v->vcf_slew += (int32_t)(((int32_t)dac - v->vcf_slew) * 5227) >> 15;
            }
            dac_slewed = (uint16_t)v->vcf_slew;
        }

        /* 4-pole TPT ladder filter process (hardware single-precision FPU) */
        int32_t vcf_s = fm106_vcf_process(&v->vcf, dco_s, dac_slewed, vcf_res);

        /* Post-VCF DC blocker (1.59 Hz, models 1µF/100K coupling cap between VCF and VCA) */
        vcf_s = fm106_dc_block(vcf_s, &v->dc_post_vcf);

        /* VCA scaling via FPU (prevents 32-bit overflow on resonant VCF peaks without int64 math) */
        int32_t out_s = (int32_t)((float)vcf_s * ((float)vca_gain * vca_norm));
        sum[i] = (float)out_s;
    }

    if (gliding) {
        float diff = target_inc - glide_inc;
        if (diff < 0.0f) diff = -diff;
        if (diff <= target_inc * 0.0005f + 1.0f) {
            v->curr_inc = base_inc;
            v->gliding = 0;
        } else {
            v->curr_inc = (uint32_t)glide_inc;
        }
    }
}
