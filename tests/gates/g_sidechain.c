/* Gate: Sidechain compressor (step 1.10 + T1/T2 un-ducked drum bus update).
 * Holds a synth note (PIP on track 2) and fires a kick (BONK on T1 or TILT on T2) at t = 0.5 s.
 * Verifies:
 *   - T1 (BONK) and T2 (TILT) KIK both trigger gain reduction >= 6 dB (min_gr <= 0.5)
 *   - Synth bus ducks by >= 3 dB (measured by subtracting un-ducked drum-only reference)
 *   - Dry drum punch is preserved (drum-only RMS stays within 0.5 dB between mix=0 and mix=1)
 *   - Recovers to within 0.5 dB of unity by t = 1.6..1.8 s
 *   - No NaN/Inf, no discontinuous click */
#include <sys/wait.h>
#include <unistd.h>
#include "gate_common.h"
#include "../../core/seq.h"

#define TOT (SRATE * 2)
static float L[TOT], R[TOT], DL[TOT], DR[TOT];

typedef struct Res {
    double rms_pre, rms_duck, rms_rec, rms_drum, min_gr, end_gr, max_step;
    int nan;
} Res;

static void render_case(int drum_trk, const char *drum_name, int with_synth, float mix,
                        float *out_l, float *out_r, double *min_gr_out, double *end_gr_out)
{
    int pip = 5, drm = 6, i;
    ScParams sc = {0, 0.05f, 10.0f, 2.0f, 120.0f, mix};
    double mg = 1.0;
    h1_init(SRATE);
    for (i = 0; i < NINST; i++) {
        if (!strcmp(inst_name(i), "PIP")) pip = i;
        if (!strcmp(inst_name(i), drum_name)) drm = i;
    }
    eng_inst_track(pip, 2);
    eng_inst_track(drm, drum_trk);
    eng_sc_set(&sc);
    if (with_synth) {
        h1_control_set(H1_ENC_PRESET, pip);
        h1_control_set(H1_ENC_ALGO, 0);
        st.ip[pip].fx[0] = 0; st.ip[pip].fx[2] = 0;
        st.ip[pip].env[2] = 100;                 /* full sustain so PIP holds steady through recovery */
        h1_midi(0x90, 60, 100);
    }
    for (i = 0; i < SRATE / 2; i += 64) {
        int k = (SRATE / 2 - i) < 64 ? (SRATE / 2 - i) : 64;
        gate_render(out_l + i, out_r + i, (uint32_t)k);
    }
    h1_control_set(H1_ENC_PRESET, drm);
    h1_control_set(H1_ENC_ALGO, 0);
    st.ip[drm].fx[0] = 0; st.ip[drm].fx[2] = 0; st.ip[drm].fx[3] = 25; /* non-neutral dark TONE tests drum bus EQ parity */
    h1_midi(0x90, 60, 127);                      /* lane 0 = KIK */
    for (i = SRATE / 2; i < TOT; i += 64) {
        int k = (TOT - i) < 64 ? (TOT - i) : 64;
        f32 gr;
        if (i == SRATE / 2 + 2048) h1_midi(0x80, 60, 0);
        gate_render(out_l + i, out_r + i, (uint32_t)k);
        gr = eng_sc_gr();
        if (gr < mg) mg = gr;
    }
    if (min_gr_out) *min_gr_out = mg;
    if (end_gr_out) *end_gr_out = eng_sc_gr();
}

static Res run_sc(int drum_trk, const char *drum_name, float mix)
{
    int fd[2];
    Res r;
    pid_t pid;
    memset(&r, 0, sizeof r);
    fflush(stdout);
    if (pipe(fd)) return r;
    pid = fork();
    if (pid == 0) {
        double s_pre = 0, s_duck = 0, s_rec = 0, s_drm = 0, ms = 0.0;
        int n_pre = 0, n_duck = 0, n_rec = 0, n_drm = 0, i;
        render_case(drum_trk, drum_name, 0, mix, DL, DR, 0, 0);
        render_case(drum_trk, drum_name, 1, mix, L, R, &r.min_gr, &r.end_gr);
        for (i = 0; i < TOT; i++) {
            double x = L[i], y = R[i], sx = x - DL[i], sy = y - DR[i];
            if (!isfinite(x) || !isfinite(y)) { r.nan++; continue; }
            if (i > 0) {
                double dl = fabs(x - L[i - 1]), dr = fabs(y - R[i - 1]);
                if (dl > ms) ms = dl;
                if (dr > ms) ms = dr;
            }
            if (i >= SRATE / 4 && i < SRATE / 2) { s_pre += sx * sx + sy * sy; n_pre += 2; }
            if (i >= (int)(SRATE * 0.53) && i < (int)(SRATE * 0.65)) {
                s_duck += sx * sx + sy * sy; n_duck += 2;
                s_drm += (double)DL[i] * DL[i] + (double)DR[i] * DR[i]; n_drm += 2;
            }
            if (i >= (int)(SRATE * 1.6) && i < (int)(SRATE * 1.8)) { s_rec += sx * sx + sy * sy; n_rec += 2; }
        }
        r.rms_pre = 10.0 * log10(s_pre / n_pre + 1e-30);
        r.rms_duck = 10.0 * log10(s_duck / n_duck + 1e-30);
        r.rms_rec = 10.0 * log10(s_rec / n_rec + 1e-30);
        r.rms_drum = 10.0 * log10(s_drm / n_drm + 1e-30);
        r.max_step = ms;
        if (write(fd[1], &r, sizeof r) != (ssize_t)sizeof r) _exit(1);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], &r, sizeof r) != (ssize_t)sizeof r) r.nan = 999;
    close(fd[0]);
    waitpid(pid, NULL, 0);
    return r;
}

int main(void)
{
    Res dry = run_sc(0, "BONK", 0.0f), wet = run_sc(0, "BONK", 1.0f);
    Res t2_wet = run_sc(1, "TILT", 1.0f);
    double gr_db = -20.0 * log10(wet.min_gr > 1e-6 ? wet.min_gr : 1e-6);
    double t2_gr_db = -20.0 * log10(t2_wet.min_gr > 1e-6 ? t2_wet.min_gr : 1e-6);
    double duck_db = dry.rms_duck - wet.rms_duck;
    double drum_diff = fabs(dry.rms_drum - wet.rms_drum);
    double rec_diff = fabs(dry.rms_rec - wet.rms_rec);
    printf("INFO sidechain:gr_dB=%.2f t2_gr_dB=%.2f duck_dB=%.2f drum_diff_dB=%.3f end_gr=%.4f rec_diff_dB=%.3f max_step=%.4f\n",
           gr_db, t2_gr_db, duck_db, drum_diff, wet.end_gr, rec_diff, wet.max_step);
    gate_result(wet.nan == 0 && dry.nan == 0 && t2_wet.nan == 0, "sidechain", "finite", "nan", wet.nan + dry.nan + t2_wet.nan);
    gate_result(gr_db >= 6.0, "sidechain", "kick_triggers_duck_gr", "gr_dB", gr_db);
    gate_result(t2_gr_db >= 6.0, "sidechain", "t2_kick_triggers_duck_gr", "t2_gr_dB", t2_gr_db);
    gate_result(duck_db >= 3.0, "sidechain", "mix_ducks_on_kick", "duck_dB", duck_db);
    gate_result(drum_diff <= 0.5, "sidechain", "drums_stay_unducked", "drum_diff_dB", drum_diff);
    gate_result(wet.end_gr >= 0.95 && rec_diff <= 0.5, "sidechain", "recovers_after_release", "rec_diff_dB", rec_diff);
    gate_result(wet.max_step < 0.35, "sidechain", "no_click", "max_step", wet.max_step);

    /* Sequencer default sc (-30 dB, 8:1, 120 ms, MIX 100%) with BONK JUNK (algo 7) BD vel=100 + sustained COZY */
    {
        SeqPat *pat;
        SeqStep *s;
        SeqChain *ch;
        double min_gr = 1.0, junk_db;
        int k;
        h1_init(SRATE);
        seq_init();
        pat = seq_edit_pat(0);
        pat->trk[0].algo = 7; /* JUNK */
        s = seq_step_get_mut(pat, 0, 0); s->flags = SQF_NOTE; s->d.lane_mask = 1u; s->vel = 100; s->len = 4;
        s = seq_step_get_mut(pat, 4, 0); s->flags = SQF_NOTE; s->d.notes[0] = 61; s->vel = 100; s->len = 16;
        seq_commit_pat(0);
        ch = seq_chain_work();
        ch->sc[3] = 100; /* MIX 100% with default THR=-30dB, RAT=8:1, REL=120ms */
        seq_chain_commit();
        seq_play(1);
        for (k = 0; k < 200; k++) {
            gate_render(L, R, 64);
            if (eng_sc_gr() < min_gr) min_gr = eng_sc_gr();
        }
        seq_play(0);
        junk_db = -20.0 * log10(min_gr > 1e-6 ? min_gr : 1e-6);
        printf("INFO sidechain:seq_junk_bd_gr_dB=%.2f\n", junk_db);
        gate_result(junk_db >= 6.0, "sidechain", "seq_default_junk_bd_ducks_strongly", "gr_dB", junk_db);
    }
    return 0;
}
