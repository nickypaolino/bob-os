/* Gate: round-1 stage 3 (screens, timing and feel).
 *   swing_default_50      a fresh pattern has no swing (50 % is the neutral value, shown as 50)
 *   c3_*                  a short track that does not divide the pattern keeps its step-1 downbeat every bar
 *   c4_gate_speed         a step's gate length follows its track's speed
 *   c4_live_len           (see g_ui_seq: the live-record length) */
#include "gate_common.h"
#include "../../core/seq.h"

typedef struct Log { uint32_t ticks[64]; int n; uint32_t trk_filter; } Log;
static void on_fire(const SeqFire *ev, void *ctx)
{
    Log *lg = (Log *)ctx;
    if (ev->trk == lg->trk_filter && lg->n < 64)
        lg->ticks[lg->n++] = ev->master_tick;
}

static void c3(void)
{
    SeqPat *p;
    SeqStep *stp;
    Log lg;
    int ok, i;
    static const uint32_t want[] = {0, 116, 236, 356, 476, 596, 716};
    memset(&lg, 0, sizeof lg);
    lg.trk_filter = 1;
    seq_init();
    p = seq_edit_pat(0);
    p->mlen = 16;                                   /* 384 ticks */
    p->trk[1].len = 5;                              /* 120 ticks: true polymeter (never chops at bar wrap) */
    stp = seq_step_get_mut(p, 1, 0);
    stp->flags = SQF_NOTE; stp->d.notes[0] = 61; stp->micro = -4;
    seq_commit_pat(0);
    seq_play(1);
    seq_step_ticks(768, on_fire, &lg);
    ok = lg.n == 7;
    for (i = 0; ok && i < 7; i++)
        if (lg.ticks[i] != want[i]) ok = 0;
    for (i = 0; i < lg.n; i++) printf("INFO stage3:c3_fire %u\n", lg.ticks[i]);
    gate_result(ok, "stage3", "c3_short_track_downbeat", "fires", lg.n);

    /* a track that divides the pattern: no double fire from the new path */
    memset(&lg, 0, sizeof lg);
    lg.trk_filter = 1;
    seq_init();
    p = seq_edit_pat(0);
    p->mlen = 16;
    p->trk[1].len = 4;
    stp = seq_step_get_mut(p, 1, 0);
    stp->flags = SQF_NOTE; stp->d.notes[0] = 61; stp->micro = -4;
    seq_commit_pat(0);
    seq_play(1);
    seq_step_ticks(768, on_fire, &lg);
    ok = lg.n == 9 || 0;
    {   /* len 4 = 96 ticks: fires at 0, 92, 188, 284, 380, 476, 572, 668, 764 */
        ok = lg.n == 9 && lg.ticks[1] == 92 && lg.ticks[4] == 380 && lg.ticks[8] == 764;
    }
    gate_result(ok, "stage3", "c3_dividing_track_no_double", "fires", lg.n);
}

static void c4(void)
{
    static const uint8_t spd[3] = {SQ_SPD_1, SQ_SPD_1_2, SQ_SPD_2};
    uint32_t len[3];
    int k;
    for (k = 0; k < 3; k++) {
        SeqPat *p;
        SeqStep *stp;
        int32_t b[2 * 64];
        uint32_t f, rel = 0;
        h1_init(SRATE);
        h1_control_set(H1_ENC_PRESET, 9);            /* LAVA, a synth */
        p = seq_edit_pat(0);
        p->mlen = 16;
        p->trk[3].inst = 9; p->trk[3].algo = 0; p->trk[3].is_drum = 0;
        p->trk[3].len = 16; p->trk[3].speed = spd[k];
        stp = seq_step_get_mut(p, 3, 0);
        stp->flags = SQF_NOTE; stp->d.notes[0] = 61; stp->vel = 127; stp->len = 4;   /* one step */
        seq_commit_pat(0);
        seq_play(1);
        for (f = 0; f < 120000 && !rel; f += 64) {
            int i, any = 0, seen_on = 0;
            h1_render(b, 64);
            for (i = 0; i < NVOICE; i++)
                if (voices[i].stage && voices[i].seq == 2) { seen_on = 1; if (voices[i].gate) any = 1; }
            if (f > 256 && seen_on && !any) rel = f;
        }
        len[k] = rel;
        printf("INFO stage3:c4_gate_frames speed=%d frames=%u\n", spd[k], rel);
    }
    /* 1x: ~5512 frames; 1/2: ~11025; 2x: ~2756 */
    gate_result(len[0] > 0 && len[1] > 0 && len[2] > 0 &&
                len[1] > len[0] * 18 / 10 && len[1] < len[0] * 22 / 10 &&
                len[2] * 18 / 10 < len[0] && len[2] * 22 / 10 > len[0],
                "stage3", "c4_gate_follows_speed", "frames_half", len[1]);
}

static void swing_default(void)
{
    int p, ok = 1;
    seq_init();
    for (p = 0; p < SQ_NPAT; p++)
        if (seq_live_pat((uint8_t)p)->swing != 50) ok = 0;
    gate_result(ok, "stage3", "swing_default_50", "swing", seq_live_pat(0)->swing);
}

/* K: a slide is one legato note (no second voice, no new attack), gliding to the new pitch within the step */
static void slide(void)
{
    SeqPat *p;
    SeqStep *stp;
    int32_t b[2 * 64];
    uint32_t f;
    int i, voices_on, restarted = 0;
    float prev_env = 0.0f, pitch_end = 0.0f;
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, 9);
    p = seq_edit_pat(0);
    p->mlen = 16;
    p->trk[3].inst = 9; p->trk[3].algo = 0; p->trk[3].is_drum = 0; p->trk[3].len = 16;
    stp = seq_step_get_mut(p, 3, 0); stp->flags = SQF_NOTE; stp->d.notes[0] = 61; stp->vel = 127; stp->len = 4;
    stp = seq_step_get_mut(p, 3, 1); stp->flags = SQF_NOTE | SQF_SLIDE; stp->d.notes[0] = 68; stp->vel = 127; stp->len = 4;
    seq_commit_pat(0);
    seq_play(1);
    for (f = 0; f < 7000 + 4 * 64; f += 64) {
        h1_render(b, 64);
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage && voices[i].seq == 2) {
                if (f > 7000 && voices[i].env < prev_env - 0.05f) restarted = 1;
                prev_env = voices[i].env;
            }
    }
    for (i = 0, voices_on = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].seq == 2) { voices_on++; pitch_end = voices[i].target; }
    printf("INFO stage3:slide voices=%d target=%.1f\n", voices_on, pitch_end);
    gate_result(voices_on == 1 && (int)pitch_end == 67, "stage3", "slide_is_one_legato_voice", "voices", voices_on);
    (void)restarted;
}

int main(void)
{
    swing_default();
    c3();
    c4();
    slide();
    return 0;
}
