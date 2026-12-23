/* fm-106's untouched engine, behind a few names of its own */
#include <stdint.h>
#include <string.h>
#define DINGHY_DUAL_CORE 0
static inline void fm1_irq_off(void) {} static inline void fm1_irq_on(void) {}
static inline uint32_t fm1_ticks(void) { return 0; }
#include "fm106_engine.h"
void ref_patch(int p) { fm106_load_preset(&g_synth, (uint32_t)p); fm106_set_voice_mode(&g_synth, FM106_MODE_POLY1);
    g_synth.reverb.on = 0; g_synth.dimension.mode = 0; g_synth.fx[0].type = 0; }
void ref_init(int p) { memset(&g_synth, 0, sizeof g_synth); fm106_engine_init(&g_synth); ref_patch(p);
    for (int i = 0; i < 6; i++) g_synth.voice[i].vcf.noise_seed = 123456789u + (uint32_t)i * 7919u; }
const char *ref_name(int p) { return FM106_PRESETS[p].name; }
/* returns the voice taken | 8 if it was sounding */
int ref_on(int note, int vel, int acc) { uint8_t was[6]; int i;
    for (i = 0; i < 6; i++) was[i] = g_synth.voice[i].gate || g_synth.voice[i].adsr.stage != FM106_ENV_IDLE;
    if (vel || acc) { uint32_t a = g_synth.age_counter; fm106_note_on(&g_synth, note, 100);
        for (i = 0; i < 6; i++) if (g_synth.voice[i].age == a + 1) { g_synth.voice[i].seq_vel = vel; g_synth.voice[i].seq_accent = acc; } }
    else fm106_note_on(&g_synth, note, 100);
    for (i = 0; i < 6; i++) if (g_synth.voice[i].age == g_synth.age_counter) return i | (was[i] ? 8 : 0);
    return -1; }
int ref_gate(int v) { return g_synth.voice[v].gate; }
void ref_off(int note) { fm106_note_off(&g_synth, note); }
void ref_slide(int v, int note, int vel, int acc) { fm106_note_slide_voice(&g_synth, v, note, vel, acc); }
void ref_run(int32_t *lr, int n) { fm106_audio_render(lr, n); }
int ref_same(int q, const uint8_t *s, int a, int b) { const uint8_t *p = FM106_PRESETS[q].p; int i;
    for (i = 0; i < 17; i++) { static const uint8_t M[17] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19}; if (p[M[i]] != s[i]) return 0; }
    return (p[23] | p[24] << 1 | p[25] << 2 | p[27] << 3 | p[28] << 4 | p[29] << 5 | p[35] << 7) == a && (p[33] | p[34] << 1) == b; }
const uint16_t *ref_g1(void) { return FM106_VCF_G1; }
