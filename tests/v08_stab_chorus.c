/* Sprint 16 Gate: M11 BOB STAB (5 modes, 12 chords, Mid/Side stereo + mono fold-down, velocity/accent)
 * + Global Juno MN3009 BBD Chorus (OFF/I/II/I+II, 100% wet zero dry-doubling, W1..W8 toggles, 1-core == 2-core). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include <sys/wait.h>
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/mach_stab.h"
#include "../core/reverb.h"

static int pass_n, fail_n;
#define CHECK(cond, ...) do { \
    if (cond) { pass_n++; } \
    else { fail_n++; printf("FAIL (line %d): ", __LINE__); printf(__VA_ARGS__); printf("\n"); } \
} while (0)

static uint32_t sim_ms;
static int32_t lr_buf[44118 * 2];

static void render_ms(int ms, double *rms_l, double *rms_r, double *rms_s, double *rms_m, double *pk)
{
    int total = (ms * 44118) / 1000;
    int done = 0;
    double sl = 0, sr = 0, ss = 0, sm = 0, mx = 0;
    while (done < total) {
        int chunk = total - done > 512 ? 512 : total - done;
        int i;
        h1_render(lr_buf, (uint32_t)chunk);
        sim_ms += (uint32_t)((chunk * 1000) / 44118);
        h1_frame(sim_ms);
        for (i = 0; i < chunk; i++) {
            double l = (double)lr_buf[i * 2] / 8220835.0;
            double r = (double)lr_buf[i * 2 + 1] / 8220835.0;
            double m = 0.5 * (l + r), s = 0.5 * (l - r);
            sl += l * l; sr += r * r; sm += m * m; ss += s * s;
            if (fabs(l) > mx) mx = fabs(l);
            if (fabs(r) > mx) mx = fabs(r);
        }
        done += chunk;
    }
    if (rms_l) *rms_l = sqrt(sl / total);
    if (rms_r) *rms_r = sqrt(sr / total);
    if (rms_s) *rms_s = sqrt(ss / total);
    if (rms_m) *rms_m = sqrt(sm / total);
    if (pk)    *pk    = mx;
}

static void (*c2_fn_saved)(uint32_t);
static uint32_t c2_arg_saved;
static int c2_sim_run(void (*fn)(uint32_t), uint32_t arg) { c2_fn_saved = fn; c2_arg_saved = arg; return 1; }
static int c2_sim_wait(void) { if (c2_fn_saved) { c2_fn_saved(c2_arg_saved); c2_fn_saved = 0; } return 0; }

int main(void)
{
    int m, c;
    double rl, rr, rs, rm, pk;

    /* 1. All 20 lightweight STAB modes sound cleanly, have zero NaN, decay to silence & free vside slots */
    for (m = 0; m < STAB_COUNT; m++) {
        int i, slots_busy = 0;
        h1_init(44118); sim_ms = 0;
        {
            SeqPat *ep = seq_edit_pat(0);
            seq_track_set_inst(ep, 6, MACH_STAB, (uint8_t)m);
            seq_commit_pat(0);
        }
        ui_seq_set_trk(6);
        h1_frame(sim_ms += 16);
        eng_post_sq(1, PART(MACH_STAB, m), 6, 48, 105);
        render_ms(450, &rl, &rr, &rs, &rm, &pk);
        eng_post_sq(0, PART(MACH_STAB, m), 6, 48, 0);
        CHECK(rm > 0.025 && pk < 0.98, "STAB mode %d (%s) sounds cleanly (mid_rms=%.4f pk=%.3f)", m, stab_name(m), rm, pk);
        if (m == STAB_DUB1_WHEEL)
            CHECK(rs > 0.004, "STAB DUB-1 WHEEL has Leslie stereo rotor width (side_rms=%.4f)", rs);
        render_ms(1400, 0, 0, 0, 0, 0);          /* let natural release finish */
        render_ms(200, &rl, &rr, &rs, &rm, &pk);
        for (i = 0; i < NVOICE; i++) if (eng_vside_slot[i] >= 0) slots_busy++;
        CHECK(pk < 0.002 && slots_busy == 0, "STAB mode %d (%s) decays silent & frees vside (pk=%.5f busy=%d)", m, stab_name(m), pk, slots_busy);
    }

    /* 2. All 12 chord voicings round-trip cleanly on SRC K1 SHAPE + ADPCM 1SH labels */
    for (c = 0; c < STAB_NCHORDS; c++) {
        int k = stab_chord_knob(c);
        CHECK(stab_chord_of(k) == c, "chord %d (%s) round-trips via knob=%d", c, stab_chord_name(c), k);
    }
    CHECK(strcmp(stab_src_text(STAB_RAVE93_ADPCM, 0, 0), "MIN 1SH") == 0, "RAVE93 ADPCM shows MIN 1SH");
    CHECK(strcmp(stab_src_text(STAB_UKG_ADPCM, 0, 0), "MIN9 1SH") == 0, "UKG ADPCM shows MIN9 1SH");

    /* 3. DUB-1 WHEEL STEREO=0 vs STEREO=85: mono fold-down (L+R)/2 stays phase-coherent! */
    {
        double m0, s0, m1, s1;
        h1_init(44118); sim_ms = 0;
        {
            SeqPat *ep = seq_edit_pat(0);
            seq_track_set_inst(ep, 6, MACH_STAB, STAB_DUB1_WHEEL);
            ep->trk[6].strip.amp[2] = 0u; /* STEREO = 0 */
            seq_commit_pat(0);
        }
        eng_post_sq(1, PART(MACH_STAB, STAB_DUB1_WHEEL), 6, 48, 110);
        render_ms(300, &rl, &rr, &s0, &m0, &pk);
        CHECK(s0 < 1e-5, "STAB WHEEL STEREO=0 is pure mono (side_rms=%.6f)", s0);

        h1_init(44118); sim_ms = 0;
        {
            SeqPat *ep = seq_edit_pat(0);
            seq_track_set_inst(ep, 6, MACH_STAB, STAB_DUB1_WHEEL);
            ep->trk[6].strip.amp[2] = 85u; /* STEREO = 85 */
            seq_commit_pat(0);
        }
        eng_post_sq(1, PART(MACH_STAB, STAB_DUB1_WHEEL), 6, 48, 110);
        render_ms(300, &rl, &rr, &s1, &m1, &pk);
        CHECK(s1 > 0.008 && fabs(m1 - m0) / (m0 + 1e-9) < 0.08,
              "STAB WHEEL STEREO=85 Leslie stereo w/ coherent mono fold-down (m0=%.4f m1=%.4f s1=%.4f)", m0, m1, s1);
    }

    /* 4. Dynamic velocity/accent: vel=127 brighter/louder than vel=70 */
    {
        double m_lo, m_hi;
        h1_init(44118); sim_ms = 0;
        {
            SeqPat *ep = seq_edit_pat(0);
            seq_track_set_inst(ep, 6, MACH_STAB, STAB_DUB_MIN7);
            seq_commit_pat(0);
        }
        eng_post_sq(1, PART(MACH_STAB, STAB_DUB_MIN7), 6, 48, 70);
        render_ms(250, 0, 0, 0, &m_lo, 0);

        h1_init(44118); sim_ms = 0;
        {
            SeqPat *ep = seq_edit_pat(0);
            seq_track_set_inst(ep, 6, MACH_STAB, STAB_DUB_MIN7);
            seq_commit_pat(0);
        }
        eng_post_sq(1, PART(MACH_STAB, STAB_DUB_MIN7), 6, 48, 127);
        render_ms(250, 0, 0, 0, &m_hi, 0);
        CHECK(m_hi > m_lo * 1.12, "STAB accent vel=127 louder/brighter than vel=70 (%.4f vs %.4f)", m_hi, m_lo);
    }

    /* 5. Global Juno MN3009 BBD Chorus: OFF vs I/II/I+II, per-track mask, zero dry-doubling */
    {
        double dry_m, dry_s;
        h1_init(44118); sim_ms = 0;
        {
            SeqPat *ep = seq_edit_pat(0);
            seq_track_set_inst(ep, 5, MACH_BASS, 21); /* MOOG BASS on T6 (mono source) */
            seq_commit_pat(0);
        }
        eng_post_sq(1, PART(MACH_BASS, 21), 5, 48, 110);
        render_ms(400, 0, 0, &dry_s, &dry_m, 0);
        CHECK(dry_m > 0.03 && dry_s < 5e-4, "dry mono bass baseline (mid=%.4f side=%.6f)", dry_m, dry_s);

        for (m = 1; m <= 3; m++) {
            double cm, cs;
            h1_init(44118); sim_ms = 0;
            {
                SeqPat *ep = seq_edit_pat(0);
                SeqChain *cw = seq_chain_work();
                seq_track_set_inst(ep, 5, MACH_BASS, 21);
                seq_commit_pat(0);
                cw->chorus_mode = (uint8_t)m;
                cw->chorus_amt = 80u;
                cw->chorus_mask = (uint8_t)(1u << 5); /* T6 enabled */
                seq_chain_commit();
            }
            eng_post_sq(1, PART(MACH_BASS, 21), 5, 48, 110);
            render_ms(400, 0, 0, &cs, &cm, &pk);
            CHECK(cs > 0.008 && cm < dry_m * 1.45 && pk < 0.96,
                  "Global Chorus mode %d wide stereo & zero +4.5dB dry-doubling (dry=%.4f mid=%.4f side=%.4f pk=%.3f)",
                  m, dry_m, cm, cs, pk);
        }

        /* Disabled track stays 100% dry */
        {
            double cm, cs;
            h1_init(44118); sim_ms = 0;
            {
                SeqPat *ep = seq_edit_pat(0);
                SeqChain *cw = seq_chain_work();
                seq_track_set_inst(ep, 5, MACH_BASS, 21);
                seq_commit_pat(0);
                cw->chorus_mode = 2u;
                cw->chorus_amt = 100u;
                cw->chorus_mask = 0u; /* T6 disabled */
                seq_chain_commit();
            }
            eng_post_sq(1, PART(MACH_BASS, 21), 5, 48, 110);
            render_ms(400, 0, 0, &cs, &cm, 0);
            CHECK(cs < 5e-4, "Global Chorus skips tracks disabled in chorus_mask (side=%.6f)", cs);
        }
    }

    /* 6. 1-core == 2-core bit-identical with STAB + Global Chorus + VERB running simultaneously (fresh process via fork) */
    {
        static int32_t out1[4096 * 2], out2[4096 * 2];
        int pfd[2], diff = 0, i;
        if (pipe(pfd) == 0) {
            int pass;
            for (pass = 0; pass < 2; pass++) {
                pid_t pid = fork();
                if (pid == 0) {
                    static int32_t tmp[4096 * 2];
                    ssize_t w = 0, tot = (ssize_t)sizeof(tmp);
                    const uint8_t *bp = (const uint8_t *)tmp;
                    close(pfd[0]);
                    h1_init(44118);
                    h1_two_cores(pass ? c2_sim_run : 0, pass ? c2_sim_wait : 0);
                    {
                        SeqPat *ep = seq_edit_pat(0);
                        SeqChain *cw = seq_chain_work();
                        seq_track_set_inst(ep, 6, MACH_STAB, STAB_RAVE93_ADPCM);
                        ep->trk[6].rev_send = 45u;
                        seq_commit_pat(0);
                        rvb_type = RVB_HALL;
                        cw->chorus_mode = 1u;
                        cw->chorus_amt = 75u;
                        cw->chorus_mask = 0xFFu;
                        seq_chain_commit();
                    }
                    eng_post_sq(1, PART(MACH_STAB, STAB_RAVE93_ADPCM), 6, 48, 127);
                    eng_post_sq(1, PART(MACH_KICK, 0), 0, 60, 127);
                    h1_render(tmp, 4096);
                    while (w < tot) {
                        ssize_t r = write(pfd[1], bp + w, (size_t)(tot - w));
                        if (r <= 0) break;
                        w += r;
                    }
                    close(pfd[1]);
                    _exit(0);
                } else {
                    int32_t *dst = pass ? out2 : out1;
                    ssize_t r = 0, tot = (ssize_t)sizeof(out1);
                    uint8_t *bp = (uint8_t *)dst;
                    while (r < tot) {
                        ssize_t k = read(pfd[0], bp + r, (size_t)(tot - r));
                        if (k <= 0) break;
                        r += k;
                    }
                    waitpid(pid, 0, 0);
                }
            }
            close(pfd[0]);
            close(pfd[1]);
        }
        for (i = 0; i < 4096 * 2; i++) if (out1[i] != out2[i]) diff++;
        CHECK(diff == 0, "1-core == 2-core bit-identical with STAB + Global Chorus + VERB (diff=%d)", diff);
    }

    printf("v08_stab_chorus: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n != 0;
}
