/* M9: MACH_SYNTH unit tests — SLOOP 3 e-pianos/organs, Clipper MACRO, Mini-Tone SY CHIP (16 presets). */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/mach_synth.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int checks, fails;
#define CHECK(x, ...) do { checks++; if (!(x)) { fails++; printf("FAIL (line %d): ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int32_t pcm[512];
static float X[90000];
static int nx, keep;

static void go(int n)
{
    int i;
    for (; n > 0; n -= 256) {
        h1_render(pcm, 256);
        if (keep) for (i = 0; i < 256 && nx < 90000; i++)
            X[nx++] = (float)((pcm[2 * i] + (double)pcm[2 * i + 1]) / 16777216.0);
    }
}
static double rms_db(int a, int b)
{
    double e = 0;
    int i;
    for (i = a; i < b && i < nx; i++) e += (double)X[i] * (double)X[i];
    return 10.0 * log10(e / (b - a) + 1e-14);
}
static double peak_db(void)
{
    double p = 0;
    int i;
    for (i = 0; i < nx; i++) p = fmax(p, fabs((double)X[i]));
    return 20.0 * log10(p + 1e-9);
}
static SeqTrack *T(void) { return &seq_edit_pat(0)->trk[6]; }
static void put(int a)
{
    SeqPat *p = seq_edit_pat(0);
    seq_track_set_inst(p, 6, MACH_SYNTH, (uint8_t)a);
    p->trk[6].level = 80;
    seq_commit_pat(0);
    go(2000);
}
static void on(int a, int n, int v) { eng_post_sq(1, PART(MACH_SYNTH, a), 6, (uint8_t)n, (uint8_t)v); }
static void off(int a, int n) { eng_post_sq(0, PART(MACH_SYNTH, a), 6, (uint8_t)n, 0); }

int main(void)
{
    int a, i, k;
    h1_init(44118); go(4000);

    CHECK(NALGOS(MACH_SYNTH) == SYNTH_COUNT && SYNTH_COUNT == 16, "16 SYNTH presets (%d)", NALGOS(MACH_SYNTH));
    for (i = 0; i < SYNTH_COUNT; i++)
        for (k = 0; k < i; k++)
            CHECK(strcmp(h1_algo_name(MACH_SYNTH, i), h1_algo_name(MACH_SYNTH, k)) != 0, "%s duplicated", h1_algo_name(MACH_SYNTH, i));

    /* Every preset: audible, balanced, clean peak, clean silence after release, zero tail hiss */
    for (a = 0; a < SYNTH_COUNT; a++) {
        const char *nm = h1_algo_name(MACH_SYNTH, a);
        const int cap = syn_poly_cap(a);
        const int poly = syn_is_poly(a);
        put(a);
        CHECK((poly ? seq_live_pat(0)->trk[6].vmode == VMODE_POLY : seq_live_pat(0)->trk[6].vmode == VMODE_CHORD1),
              "%s vmode (%d)", nm, seq_live_pat(0)->trk[6].vmode);
        nx = 0; keep = 1;
        on(a, 60, 100);
        if (cap >= 2) on(a, 63, 100);
        if (cap >= 3) on(a, 67, 100);
        go(16000);
        off(a, 60);
        if (cap >= 2) off(a, 63);
        if (cap >= 3) off(a, 67);
        go(20000);
        keep = 0;
        {
            double lv = rms_db(0, 16000), pk = peak_db();
            CHECK(lv > -32.0 && lv < -12.0 && pk < -1.0, "%s level %.1f dB, peak %.1f dB", nm, lv, pk);
            printf("  %-11s (%dv): rms %.1f dB, peak %.1f dB\n", nm, cap, lv, pk);
        }
        go(120000);
        CHECK(h1_silent(), "%s ends silent (vact=%u)", nm, h1_voices_active());
    }

    /* Polyphony caps: 3v for E-Pianos (RHODES..WURLI), 2v for Organs (HOUSE ORGN..REGGAE ORG) */
    for (a = SYN_RHODES; a <= SYN_REGGAE_ORG; a++) {
        unsigned cap = (unsigned)syn_poly_cap(a);
        put(a);
        on(a, 60, 100); on(a, 64, 100); on(a, 67, 100); on(a, 71, 100);
        go(4000);
        CHECK(h1_voices_active() <= cap, "%s caps polyphony at %u (got %u)", syn_name(a), cap, h1_voices_active());
        off(a, 60); off(a, 64); off(a, 67); off(a, 71);
        go(120000);
        CHECK(h1_silent(), "%s 4-note chord releases cleanly", syn_name(a));
    }

    /* Wave 2A/2B fixes: organ CLICK=0 at launch, sustaining 2-note REGGAE ORG */
    for (a = SYN_HOUSE_ORGN; a <= SYN_REGGAE_ORG; a++) {
        put(a);
        CHECK(seq_live_pat(0)->trk[6].strip.src[1] == 0u, "%s CLICK starts at 0 (%u)", syn_name(a), seq_live_pat(0)->trk[6].strip.src[1]);
    }
    {
        /* REGGAE ORG sustains a 2-note chord past 500 ms */
        put(SYN_REGGAE_ORG);
        on(SYN_REGGAE_ORG, 60, 100); go(8000); on(SYN_REGGAE_ORG, 64, 100);
        nx = 0; keep = 1; go(12000); keep = 0;
        CHECK(h1_voices_active() == 2u && rms_db(0, 12000) > -32.0, "REGGAE ORG holds 2-note chord (vact=%u, rms=%.1f dB)", h1_voices_active(), rms_db(0, 12000));
        off(SYN_REGGAE_ORG, 60); off(SYN_REGGAE_ORG, 64); go(120000);
        CHECK(h1_silent(), "REGGAE ORG 2-note chord ends silent");
    }

    /* 1-voice MACRO and SY CHIP: pressing a 2nd note stays at most 1 voice on track */
    for (a = 0; a < SYNTH_COUNT; a++) {
        if (syn_is_poly(a)) continue;
        put(a);
        on(a, 60, 100); go(2000); on(a, 65, 100); go(4000);
        CHECK(h1_voices_active() <= 1u, "%s stays 1-voice (got %u)", syn_name(a), h1_voices_active());
        off(a, 60); off(a, 65); go(120000);
        CHECK(h1_silent(), "%s 1v ends silent", syn_name(a));
    }

    /* MACRO & SY CHIP knob labels and stepped enums */
    CHECK(!strcmp(h1_src_name(MACH_SYNTH, SYN_MAC_CHORD, 0), "CHORD") &&
          !strcmp(h1_src_text(MACH_SYNTH, SYN_MAC_CHORD, 0, 0), "OCT") &&
          !strcmp(h1_src_text(MACH_SYNTH, SYN_MAC_CHORD, 0, 100), "MAJ"), "MACRO CHORD labels");
    CHECK(!strcmp(h1_src_name(MACH_SYNTH, SYN_MAC_SPEAK, 0), "WORD") &&
          !strcmp(h1_src_text(MACH_SYNTH, SYN_MAC_SPEAK, 0, 0), "AI") &&
          !strcmp(h1_src_text(MACH_SYNTH, SYN_MAC_SPEAK, 0, 100), "MAMA"), "MACRO SPEECH labels");
    CHECK(!strcmp(h1_src_name(MACH_SYNTH, SYN_CHIP_MAJ, 0), "WAVE") &&
          !strcmp(h1_src_name(MACH_SYNTH, SYN_CHIP_MAJ, 1), "SPEED") &&
          !strcmp(h1_src_text(MACH_SYNTH, SYN_CHIP_MAJ, 0, 0), "SINE") &&
          !strcmp(h1_src_text(MACH_SYNTH, SYN_CHIP_MAJ, 1, 0), "1/2") &&
          !strcmp(h1_src_name(MACH_SYNTH, SYN_CHIP_RESO, 3), "CUTOFF"), "SY CHIP labels");

    /* WHEEL organ PERC and ROTOR enum text & step-turn */
    CHECK(!strcmp(h1_src_name(MACH_SYNTH, SYN_GOSPEL, 0), "PERC") && !strcmp(h1_src_name(MACH_SYNTH, SYN_GOSPEL, 3), "ROTOR"), "organ knob names");
    CHECK(!strcmp(h1_src_text(MACH_SYNTH, SYN_GOSPEL, 3, 0), "OFF") &&
          !strcmp(h1_src_text(MACH_SYNTH, SYN_GOSPEL, 3, 50), "SLOW") &&
          !strcmp(h1_src_text(MACH_SYNTH, SYN_GOSPEL, 3, 100), "FAST"), "organ rotor labels");
    CHECK(h1_src_turn(MACH_SYNTH, SYN_GOSPEL, 3, 0, 1) == 50 && h1_src_turn(MACH_SYNTH, SYN_GOSPEL, 3, 50, 1) == 100, "organ rotor turns");

    /* Rapid preset switching mid-note (300 iterations): zero clicks above 0 dBFS, clean silence after panic */
    {
        double worst = -99.0;
        uint32_t seed = 42u;
        for (i = 0; i < 300; i++) {
            int s;
            seed = (seed * 1103515245u + 12345u) & 0x7FFFFFFFu;
            s = (int)((seed >> 9) % SYNTH_COUNT);
            { SeqPat *p = seq_edit_pat(0); seq_track_set_inst(p, 6, MACH_SYNTH, (uint8_t)s); seq_commit_pat(0); }
            nx = 0; keep = 1;
            on(s, 48 + (int)((seed >> 5) % 24), 100);
            go(256 + (int)((seed >> 12) % 3000));
            worst = fmax(worst, peak_db());
        }
        keep = 0; eng_post(EV_PANIC, 0); go(120000);
        CHECK(worst < 0.0 && h1_silent(), "300 random SYNTH switches: peak %.1f dB, silent", worst);
    }

    /* Multi-track coexistence: SYNTH on T7 + JUNO on T8 + BASS on T5/T6 simultaneously */
    {
        SeqPat *p = seq_edit_pat(0);
        seq_track_set_inst(p, 6, MACH_SYNTH, SYN_RHODES);
        seq_commit_pat(0);
        eng_post_sq(1, PART(MACH_SYNTH, SYN_RHODES), 6, 60, 100);
        eng_post_sq(1, PART(MACH_SYNTH, SYN_RHODES), 6, 64, 100);
        eng_post_sq(1, PART(MACH_SYNTH, SYN_RHODES), 6, 67, 100);
        eng_post_sq(1, PART(MACH_JUNO, 0), 7, 60, 90);
        eng_post_sq(1, PART(MACH_BASS, 21), 5, 36, 100);
        nx = 0; keep = 1; go(12000); keep = 0;
        CHECK(peak_db() < 0.0 && rms_db(0, 12000) > -35.0, "SYNTH + JUNO + BASS together: rms %.1f dB, pk %.1f dB", rms_db(0, 12000), peak_db());
        eng_post(EV_PANIC, 0); go(120000);
        CHECK(h1_silent(), "multi-track coexistence ends silent");
    }

    /* H1_ENC_ALGO browsing: updates vmode (POLY <-> CHORD1) cleanly */
    {
        h1_init(44118); go(2000);
        { SeqPat *p = seq_edit_pat(0); seq_track_set_inst(p, 6, MACH_SYNTH, SYN_RHODES); seq_commit_pat(0); }
        ui_seq_set_trk(6); st.active_trk = 6; go(500);
        CHECK(seq_live_pat(0)->trk[6].vmode == VMODE_POLY, "RHODES starts POLY");
        h1_encoder(H1_ENC_ALGO, 6); go(500);
        CHECK(seq_live_pat(0)->trk[6].algo == SYN_MAC_CHORD && seq_live_pat(0)->trk[6].vmode == VMODE_CHORD1,
              "ALGO to MAC CHORD switches vmode to CHORD1");
        h1_encoder(H1_ENC_ALGO, -6); go(500);
        CHECK(seq_live_pat(0)->trk[6].algo == SYN_RHODES && seq_live_pat(0)->trk[6].vmode == VMODE_POLY,
              "ALGO back to RHODES switches vmode to POLY");
    }

    /* EV_PANIC cuts REL=100 SYNTH cleanly (< 0.5 s, not 10 s), and retrigger after cut starts fresh */
    {
        put(SYN_RHODES);
        T()->strip.amp[3] = 100; seq_commit_pat(0); go(500);
        on(SYN_RHODES, 60, 100); go(4000);
        eng_post(EV_PANIC, 0);
        go(22050); /* 0.5 s */
        CHECK(h1_voices_active() == 0u, "EV_PANIC cuts REL=100 SYNTH within 0.5s (vact=%u)", h1_voices_active());
        /* Retrigger same slot cleanly */
        on(SYN_RHODES, 60, 100); nx = 0; keep = 1; go(8000); keep = 0;
        CHECK(rms_db(0, 8000) > -42.0 && peak_db() < 0.0, "retrigger after EV_PANIC sounds clean (%.1f dB)", rms_db(0, 8000));
        eng_post(EV_PANIC, 0); go(22050);
    }

    /* eng_voice_level tracks SYNTH release decay (not pinned at 1.0) */
    {
        int vi = -1;
        f32 lv0 = 0.0f, lv1 = 0.0f;
        put(SYN_GOSPEL);
        on(SYN_GOSPEL, 60, 100); go(4000);
        for (i = 0; i < NVOICE; i++) if (voices[i].stage && PART_INST(voices[i].part) == MACH_SYNTH) vi = i;
        CHECK(vi >= 0, "GOSPEL voice allocated");
        if (vi >= 0) lv0 = eng_voice_level(vi);
        off(SYN_GOSPEL, 60); go(8000);
        if (vi >= 0) lv1 = eng_voice_level(vi);
        CHECK(lv0 > 0.5f && lv1 < lv0, "eng_voice_level decays during SYNTH release (%.3f -> %.3f)", (double)lv0, (double)lv1);
        eng_post(EV_PANIC, 0); go(22050);
    }

    /* Machine-swap default track level & clean unity fader curve (80 -> 100 = +3.0 dB, unity at 100) */
    {
        double lv80, lv100;
        h1_init(44118); go(2000);
        CHECK(seq_live_pat(0)->trk[6].level == 80u, "T7 CYMBAL starts at 80 (%u)", seq_live_pat(0)->trk[6].level);
        { SeqPat *p = seq_edit_pat(0); seq_track_set_inst(p, 6, MACH_SYNTH, SYN_DX_RHODES); seq_commit_pat(0); }
        CHECK(seq_live_pat(0)->trk[6].level == 82u, "Swapping T7 CYMBAL->SYNTH sets healthy default level 82 (%u)", seq_live_pat(0)->trk[6].level);
        { SeqPat *p = seq_edit_pat(0); p->trk[6].level = 80u; seq_commit_pat(0); }
        go(4000);
        nx = 0; keep = 1; on(SYN_DX_RHODES, 60, 100); go(12000); off(SYN_DX_RHODES, 60); keep = 0;
        lv80 = rms_db(0, 12000); go(60000);
        { SeqPat *p = seq_edit_pat(0); p->trk[6].level = 100u; seq_commit_pat(0); }
        go(4000);
        nx = 0; keep = 1; on(SYN_DX_RHODES, 60, 100); go(12000); off(SYN_DX_RHODES, 60); keep = 0;
        lv100 = rms_db(0, 12000); go(60000);
        CHECK(lv100 - lv80 > 2.6 && lv100 - lv80 < 3.4, "Fader 80->100 gives clean +3.0 dB to unity (%.2f dB)", lv100 - lv80);
    }

    /* Organ ROTOR FAST->OFF->SLOW spinup settles cleanly */
    {
        put(SYN_GOSPEL);
        on(SYN_GOSPEL, 60, 100); go(20000);
        T()->strip.src[3] = 0; seq_commit_pat(0); go(32000);   /* FAST -> OFF: rwet drains & resets rsp[] */
        T()->strip.src[3] = 50; seq_commit_pat(0); go(8000);  /* OFF -> SLOW: clean spin-up */
        off(SYN_GOSPEL, 60); go(80000);
        CHECK(h1_silent(), "GOSPEL ROTOR FAST->OFF->SLOW ends silent");
    }

    printf("v08_synth: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
