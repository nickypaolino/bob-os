/* Gate: the sound path in and out of the sequencer (Fix round 1, stage 1; owner's test of 422ef53).
 *   1. Entering the sequencer picks the track that holds the instrument being played; leaving gives the hand its
 *      instrument and algorithm back (the sequencer swapped it every tick and never gave it back).
 *   2. The same note sounds the same at home and in the sequencer (dry, so the sequencer's one echo/reverb set
 *      cannot differ), whatever the home knobs stand at.
 *   3. Instrument change, clear + undo twice, and track changes while playing leave the sound what a fresh start
 *      of the same pattern makes.
 *   4. A busy 8-track pattern at full density: peak, clipped samples and CPU per block against the budget (INFO),
 *      and no bad numbers. */
#include "gate_common.h"
#include "../../core/seq.h"
#include "../../core/ui_seq.h"
#include <sys/wait.h>
#include <unistd.h>

#define IN_COZY 0
#define IN_BONK 6
#define IN_TWANG 8
#define IN_LAVA 9
#define IN_KNOT 10
#define IN_URCHIN 7

static float *cap_l, *cap_r;                     /* while set, go() keeps what it renders here (cap_n frames so far) */
static int cap_n, cap_max;
static void go(int frames)                       /* sound and frames, so that holds are timed */
{
    static uint32_t ms = 5000;
    static int32_t out[512];
    int i;
    for (i = 0; i < frames; i++) {
        h1_render(out, 256);
        if (cap_l && cap_n + 256 <= cap_max) {
            int j;
            for (j = 0; j < 256; j++) { cap_l[cap_n + j] = (float)(out[2 * j] / FS24); cap_r[cap_n + j] = (float)(out[2 * j + 1] / FS24); }
            cap_n += 256;
        }
        h1_frame(ms += 17);
    }
}
static void press(int b) { h1_button(b, 1); go(3); }
static void rel(int b) { h1_button(b, 0); go(3); }
static void tap_b(int b) { press(b); rel(b); }
static void key_tap(int k) { h1_key(k, 1); go(3); h1_key(k, 0); go(3); }
static void into_seq(void) { tap_b(H1_BTN_SEQ); }
static void out_of_seq(void) { tap_b(H1_BTN_HOME); }

static int picked_inst(void)
{
    uint8_t i, a;
    ui_seq_track(&i, &a);
    return i;
}

static void on_track(int trk, int inst)          /* a track plays this instrument (its notes kept as the engine does) */
{
    SeqPat *p = seq_edit_pat(0);
    seq_track_set_inst(p, (uint8_t)trk, (uint8_t)inst, 0);
    seq_commit_pat(0);
}

/* ---- 1. the way in and the way out ---- */
static void entry(void)
{
    static const int homes[3] = {IN_TWANG, IN_LAVA, IN_COZY};
    static const int track[3] = {2, 3, 4};       /* TWANG is put on T3; LAVA is T4 and COZY T5 as shipped */
    int i, ok_in = 1, ok_hand = 1, ok_out = 1, bad = 0;
    for (i = 0; i < 3; i++) {
        h1_init(SRATE);
        if (homes[i] == IN_TWANG) on_track(track[i], IN_TWANG);
        h1_control_set(H1_ENC_PRESET, homes[i]);
        h1_control_set(H1_ENC_ALGO, 3);
        go(50);
        into_seq();
        go(20);
        if (picked_inst() != homes[i]) ok_in = 0, bad = picked_inst();
        key_tap(7);
        if (h1_instrument() != homes[i]) ok_hand = 0;
        out_of_seq();
        go(20);
        if (!(h1_instrument() == homes[i] && h1_algorithm() == 0)) ok_out = 0;
    }
    gate_result(ok_in, "sound_path", "entry_picks_the_playing_instruments_track", "picked_inst", bad);
    gate_result(ok_hand, "sound_path", "keys_in_seq_play_the_home_instrument", "inst", h1_instrument());
    gate_result(ok_out, "sound_path", "leaving_keeps_the_picked_tracks_instrument_and_algo", "inst", h1_instrument());

    /* an instrument no track holds: entering SEQ never overwrites any track (stays on T1 BONK) */
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, IN_URCHIN);
    go(50);
    into_seq();
    go(20);
    ok_in = picked_inst() == 6;                  /* T1 BONK untouched */
    out_of_seq();
    go(20);
    gate_result(ok_in && h1_instrument() == 6, "sound_path", "no_track_has_it_never_overwrites_tracks", "inst", h1_instrument());

    /* a second visit picks again (not the track left on last time) */
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, IN_LAVA);
    go(50);
    into_seq(); go(20); out_of_seq(); go(20);
    h1_control_set(H1_ENC_PRESET, IN_COZY);
    go(20);
    into_seq(); go(20);
    ok_in = picked_inst() == IN_COZY;
    out_of_seq(); go(20);
    gate_result(ok_in && h1_instrument() == IN_COZY, "sound_path", "second_visit_picks_again", "inst", picked_inst());
}

/* ---- 2. the same note, at home and in the sequencer ---- */
#define NR 22050
static float HL[NR], HR[NR], SL[NR], SR[NR];

typedef struct Meas { double peak, rms, jump; uint32_t clip; } Meas;
static Meas measure(const float *L, const float *R, int n)
{
    Meas m = {0, 0, 0, 0};
    double s = 0;
    int i;
    for (i = 0; i < n; i++) {
        double a = fabs(L[i]), b = fabs(R[i]);
        if (a > m.peak) m.peak = a;
        if (b > m.peak) m.peak = b;
        if (a >= CEIL - 1e-4) m.clip++;
        if (b >= CEIL - 1e-4) m.clip++;
        s += L[i] * (double)L[i] + R[i] * (double)R[i];
        if (i) {
            double j = fabs(L[i] - L[i - 1]);
            if (j > m.jump) m.jump = j;
        }
    }
    m.rms = sqrt(s / (2.0 * n));
    return m;
}

/* How far two renders of the same notes are apart in loudness over time: windows of 512 frames, their RMS compared.
 * (Free-running motion inside an instrument moves the waveform from run to run; a lost, doubled or silent note moves
 * the envelope.) 0 = the same, 1 = as far as silence from the signal. */
static double env_diff(const float *aL, const float *aR, const float *bL, const float *bR, int n)
{
    double d = 0, ref = 0;
    int w, i;
    for (w = 0; w + 512 <= n; w += 512) {
        double ea = 0, eb = 0;
        for (i = w; i < w + 512; i++) {
            ea += aL[i] * (double)aL[i] + aR[i] * (double)aR[i];
            eb += bL[i] * (double)bL[i] + bR[i] * (double)bR[i];
        }
        d += fabs(sqrt(ea / 1024) - sqrt(eb / 1024));
        ref += sqrt(eb / 1024);
    }
    return ref > 0 ? d / ref : 9;
}

static void dry_and_knobs(int inst, int a, int kv)
{
    int k;
    for (k = 0; k < 4; k++) {
        st.ip[inst].fx[k] = 0;
        KNOBS(inst, a)[k] = (uint8_t)(kv + k * 7);
    }
}

/* h1_init does not reset every static, so each scenario runs in a child process of its own and hands back its audio */
static void forked(int kind, float *L, float *R, int n, void (*fn)(int, float *, float *))
{
    int fd[2];
    pid_t pid;
    size_t want = 2 * (size_t)n * sizeof(float);
    int got = 0;
    float *buf;
    fflush(stdout);
    if (pipe(fd)) return;
    pid = fork();
    if (pid == 0) {
        fn(kind, L, R);
        fflush(stdout);
        if (write(fd[1], L, (size_t)n * sizeof(float)) < 0 || write(fd[1], R, (size_t)n * sizeof(float)) < 0) _exit(1);
        _exit(0);
    }
    close(fd[1]);
    buf = malloc(want);
    while ((size_t)got < want) {
        ssize_t r = read(fd[0], (char *)buf + got, want - (size_t)got);
        if (r <= 0) break;
        got += (int)r;
    }
    if ((size_t)got == want) { memcpy(L, buf, (size_t)n * 4); memcpy(R, buf + n, (size_t)n * 4); }
    else memset(L, 0, (size_t)n * 4), memset(R, 0, (size_t)n * 4);
    free(buf);
    close(fd[0]);
    waitpid(pid, NULL, 0);
}

static struct { int inst, trk, kv, in_seq; } TP;
static void tone_in(int inst, int trk, int kv, float *L, float *R, int in_seq)
{
    h1_init(SRATE);
    if (trk >= 0) on_track(trk, inst);
    h1_control_set(H1_ENC_PRESET, inst);
    h1_control_set(H1_ENC_ALGO, 0);
    dry_and_knobs(inst, 0, kv);
    go(30);
    if (in_seq) {
        into_seq(); go(30);
        /* (a drum track's grid writes steps for white keys and plays nothing: the drum sounds through LIVE REC) */
        if (trk < 0 && inst == IN_BONK) { press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC); go(10); }
    }
    else go(36);                                 /* (the same time on the clock: into_seq() is 6 frames + 30) */
    eng_rng = 0x2F6E2B1u;
    {
        int k = (in_seq && trk < 0 && inst == IN_BONK) ? 1 : (trk < 0 && inst == IN_BONK ? 7 : 12); /* BK1 = BD (60) in drum LIVE REC, C4 (60) on HOME */
        h1_key(k, 1);
        gate_render(L, R, NR);
        h1_key(k, 0);
    }
}

static void tone_run(int unused, float *L, float *R) { (void)unused; tone_in(TP.inst, TP.trk, TP.kv, L, R, TP.in_seq); }
static void tone(int inst, int trk, int kv, float *L, float *R, int in_seq)
{
    TP.inst = inst, TP.trk = trk, TP.kv = kv, TP.in_seq = in_seq;
    forked(0, L, R, NR, tone_run);
}

static void tones(void)
{
    static const struct { int inst, trk; const char *name; } C[3] = {{IN_TWANG, 2, "twang"}, {IN_COZY, -1, "cozy"}, {IN_BONK, -1, "bonk"}};
    static const int KV[2] = {50, 85};
    int c, v;
    for (c = 0; c < 3; c++)
        for (v = 0; v < 2; v++) {
            Meas a, b;
            double d = 0, ref = 0;
            int i;
            char nm[48];
            tone(C[c].inst, C[c].trk, KV[v], HL, HR, 0);
            tone(C[c].inst, C[c].trk, KV[v], SL, SR, 1);
            a = measure(HL, HR, NR);
            b = measure(SL, SR, NR);
            for (i = 0; i < NR; i++) {
                d += fabs(HL[i] - SL[i]);
                ref += fabs(HL[i]);
            }
            printf("INFO sound_path:tone_%s_k%d home_rms=%.5f seq_rms=%.5f home_peak=%.4f seq_peak=%.4f diff_ratio=%.4f\n",
                   C[c].name, KV[v], a.rms, b.rms, a.peak, b.peak, ref > 0 ? d / ref : -1.0);
            snprintf(nm, sizeof nm, "same_tone_%s_knobs_%d", C[c].name, KV[v]);
            gate_result(a.rms > 0.001 && fabs(b.rms - a.rms) <= 0.02 * a.rms && ref > 0 && d / ref < 0.05, "sound_path", nm, "diff_ratio", ref > 0 ? d / ref : 9);
        }
}

/* ---- 3. disturbed, then the same pattern from the top: what is heard must be what a fresh start makes ---- */
static void hit(SeqPat *p, int trk, int step, int what)   /* a drum lane or a note on a step */
{
    SeqStep *stp = seq_step_get_mut(p, (uint8_t)trk, (uint8_t)step);
    stp->flags = SQF_NOTE;
    stp->vel = 110;
    stp->len = 4;
    if (p->trk[trk].is_drum) stp->d.lane_mask = (uint16_t)(1u << what);
    else stp->d.notes[0] = (uint8_t)(what + 1);
}

static void pattern(void)
{
    SeqPat *p = seq_edit_pat(0);
    int i;
    p->mlen = 16;
    for (i = 0; i < 16; i += 4) hit(p, 0, i, 0);          /* T1 BONK kick */
    for (i = 2; i < 16; i += 4) hit(p, 0, i, 2);          /* and snare/hat */
    for (i = 0; i < 16; i += 2) hit(p, 7, i, 1);          /* T8 TILT (D3: T1 & T8 drums) */
    for (i = 0; i < 16; i += 4) hit(p, 2, i, 36 + (i & 7)); /* T3 LAVA */
    for (i = 0; i < 16; i += 8) hit(p, 3, i, 60);         /* T4 COZY */
    seq_commit_pat(0);
}

static void quiet_fx(void)
{
    int i, k;
    for (i = 0; i < NINST; i++)
        for (k = 0; k < 4; k++) st.ip[i].fx[k] = 0;
}

enum { D_NONE, D_PRESETS, D_CLEAR_UNDO2, D_TRACKS, D_SWAP, D_ALL };

/* a key tapped in the sequencer: a drum track's white key writes a step (and plays nothing), so it is tapped twice, on an
 * empty step, to write it and take it out again and leave the pattern as it was; a synth track just plays it */
static void play_key(void)
{
    if (seq_inst_is_drum(picked_inst())) { key_tap(2); key_tap(2); }   /* (a drum machine, as PRESETS cycles them; step 2 is empty: written, then taken out) */
    else key_tap(7);
}
static void rec_hold_clear(void) { tap_b(H1_BTN_REC); press(H1_BTN_REC); go(140); rel(H1_BTN_REC); }
static void rec_undo(void) { press(H1_BTN_REC); tap_b(H1_BTN_EDIT); rel(H1_BTN_REC); }

static void disturb(int kind)
{
    int i;
    if (kind == D_PRESETS || kind == D_ALL) {
        for (i = 0; i < 5; i++) { h1_encoder(H1_ENC_PRESET, 1); go(20); play_key(); }
        for (i = 0; i < 5; i++) { h1_encoder(H1_ENC_PRESET, -1); go(20); play_key(); }
    }
    if (kind == D_CLEAR_UNDO2 || kind == D_ALL) {
        rec_hold_clear();
        go(120);
        rec_undo(); go(60);                              /* (undo: back) */
        rec_undo(); go(60);                              /* (undo again: and forth) */
        rec_undo(); go(60);                              /* (and back) */
    }
    if (kind == D_TRACKS || kind == D_ALL) {
        for (i = 0; i < 12; i++) { h1_encoder(H1_ENC_PRESET, i < 6 ? 1 : -1); play_key(); go(10); }
    }
    if (kind == D_SWAP || kind == D_ALL) {                 /* an instrument change on a track, and back, while playing */
        SeqPat *p = seq_edit_pat(0);
        seq_track_set_inst(p, 4, IN_TWANG, 0); seq_commit_pat(0); go(60);
        seq_track_set_inst(p, 4, IN_COZY, 0); seq_commit_pat(0); go(60);
    }
}

#define ND (2 * NR)
static float DL[ND], DR[ND], EL[ND], ER[ND];

/* what is heard: first the pattern from the top (NR frames), then one key at home (NR frames) */
static void disturbed_in(int kind, float *L, float *R)
{
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, IN_BONK);
    quiet_fx();
    st.glo[0] = 120;
    pattern();
    go(30);
    into_seq();
    go(10);
    tap_b(H1_BTN_PLAY);
    go(100);
    disturb(kind);
    tap_b(H1_BTN_PLAY);                                  /* stop */
    go(20);
    out_of_seq();
    go(600);                                             /* silence, tails gone */
    eng_rng = 0x2F6E2B1u;
    seq_play(1);
    gate_render(L, R, NR);
    seq_play(0);
    gate_render(L + NR, R + NR, NR / 4);                 /* (the pattern's tail) */
    eng_rng = 0x2F6E2B1u;
    h1_key(12, 1);                                       /* and the hand, at home */
    gate_render(L + NR + NR / 4, R + NR + NR / 4, NR - NR / 4);
    h1_key(12, 0);
}

static void disturbed(void)
{
    static const char *const NAME[] = {"none", "presets_while_playing", "clear_undo_twice", "track_changes", "instrument_swap", "all"};
    int k;
    forked(D_NONE, DL, DR, ND, disturbed_in);
    printf("INFO sound_path:fresh_pattern rms=%.5f peak=%.4f\n", measure(DL, DR, NR).rms, measure(DL, DR, NR).peak);
    for (k = 1; k <= D_ALL; k++) {
        double e1, e2, r1, r2;
        char nm[64];
        forked(k, EL, ER, ND, disturbed_in);
        e1 = env_diff(EL, ER, DL, DR, NR);                         /* the pattern */
        e2 = env_diff(EL + NR, ER + NR, DL + NR, DR + NR, NR);      /* the key at home */
        r1 = measure(EL, ER, NR).rms, r2 = measure(EL + NR, ER + NR, NR).rms;
        printf("INFO sound_path:after_%s pattern_env_diff=%.4f home_env_diff=%.4f pattern_rms=%.5f home_rms=%.5f\n", NAME[k], e1, e2, r1, r2);
        snprintf(nm, sizeof nm, "after_%s_sounds_as_a_fresh_start", NAME[k]);
        gate_result(measure(DL, DR, NR).rms > 0.001 && e1 < 0.03 && e2 < 0.03, "sound_path", nm, "env_diff", e1 > e2 ? e1 : e2);
    }
}

/* ---- while playing: clear, undo, undo, undo: the notes and the loudness bar by bar (a lost or doubled note shows) ---- */
#define BAR 88200
static float BL[8], BR[8];
static uint32_t triggers(void)                   /* note starts so far, all voices */
{
    uint32_t n = 0;
    int i;
    for (i = 0; i < NVOICE; i++) n += voices[i].serial;
    return n;
}
static void bar(float *L, float *R, int i)       /* one 2 s bar at 120 bpm: starts into L[i], rms into R[i] */
{
    static int32_t o[512];
    uint32_t t0 = triggers(), f, j, n = 0;
    double s = 0;
    for (f = 0; f < BAR; f += 256) {
        h1_render(o, 256);
        h1_frame(2000000u + 17u * (f / 256) + 100000u * (uint32_t)i);
        for (j = 0; j < 512; j++) { double v = o[j] / FS24; s += v * v; n++; }
    }
    L[i] = (float)(triggers() - t0);
    R[i] = (float)sqrt(s / n);
}
static void bars_in(int kind, float *L, float *R)
{
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, IN_BONK);
    quiet_fx();
    st.glo[0] = 120;
    pattern();
    go(30);
    into_seq(); go(10);
    if (kind) { tap_b(H1_BTN_PLAY); go(30); }
    else seq_play(1);
    bar(L, R, 0);
    rec_hold_clear();
    bar(L, R, 1);
    rec_undo();
    bar(L, R, 2);
    rec_undo();
    bar(L, R, 3);
    rec_undo();
    bar(L, R, 4);
}
static void bars(void)
{
    int i, ok = 1;
    forked(1, BL, BR, 8, bars_in);
    printf("INFO sound_path:undo_bars starts=%g,%g,%g,%g,%g rms=%.4f,%.4f,%.4f,%.4f,%.4f\n", BL[0], BL[1], BL[2], BL[3], BL[4],
           BR[0], BR[1], BR[2], BR[3], BR[4]);
    for (i = 0; i < 5; i++)                       /* playing, cleared, undone, redone (cleared again), undone */
        if (BL[i] != ((i == 1 || i == 3) ? BL[1] : BL[0])) ok = 0;
    gate_result(ok && BL[0] > BL[1] && BL[1] > 0, "sound_path", "clear_and_undo_fire_each_note_once", "starts_bar1", BL[0]);
    gate_result(fabs(BR[2] - BR[0]) < 0.15 * BR[0] && fabs(BR[4] - BR[0]) < 0.15 * BR[0] && BR[1] < 0.8 * BR[0] && BR[3] < 0.8 * BR[0],
                "sound_path", "undo_brings_back_the_same_loudness", "rms_after_undo", BR[2]);
}

/* ---- 4. a busy 8-track pattern at full density: level, clipping, and time per block against the budget ---- */
#define NB (SRATE * 4)
static float XL[NB], XR[NB];
static double blk_ms[4];                          /* [0] mean, [1] worst, [2] budget, [3] blocks over the budget */
static void busy_in(int kind, float *L, float *R)
{
    SeqPat *p;
    int t, i, n = 0;
    double sum = 0, worst = 0, over = 0;
    static int32_t o[512];
    h1_init(SRATE);
    if (kind == 0 || kind == 3) quiet_fx();                    /* 0: dry; 1: the effects as the instruments ship; 2: echo and reverb well up */
    if (kind == 2) { int q; for (q = 0; q < NINST; q++) st.ip[q].fx[0] = st.ip[q].fx[2] = 80; }
    st.glo[0] = 240;
    p = seq_edit_pat(0);
    p->mlen = 8;
    for (t = 0; t < 8; t++) {
        p->trk[t].len = 8;              /* (a pattern holds 64 steps in all: eight tracks of eight) */
        p->trk[t].speed = SQ_SPD_2;               /* the fastest a track runs */
        for (i = 0; i < 8; i++) {
            SeqStep *stp = seq_step_get_mut(p, t, (uint8_t)i);
            if (!stp) continue;
            stp->flags = SQF_NOTE;
            stp->vel = 127;
            stp->len = 8;
            if (p->trk[t].is_drum) stp->d.lane_mask = 0x0FFF;
            else { stp->d.notes[0] = (uint8_t)(48 + t * 3 + 1); stp->d.notes[1] = (uint8_t)(52 + t * 3 + 1);
                   stp->d.notes[2] = (uint8_t)(55 + t * 3 + 1); stp->d.notes[3] = (uint8_t)(60 + t * 3 + 1); }
        }
    }
    seq_commit_pat(0);
    seq_play(1);
    for (i = 0; i < NB; i += 256) {
        double t0 = now_ns(), ms;
        int j;
        h1_render(o, 256);
        ms = (now_ns() - t0) * 1e-6;
        if (kind == 3) h1_load(150);                  /* a port that says the blocks take one and a half times their time */
        sum += ms; n++;
        if (ms > worst) worst = ms;
        if (ms > 256.0 * 1000.0 / SRATE) over++;
        for (j = 0; j < 256; j++) { L[i + j] = (float)(o[2 * j] / FS24); R[i + j] = (float)(o[2 * j + 1] / FS24); }
        h1_frame(3000000u + 6u * (uint32_t)i);
    }
    if (kind == 3) L[0] = (float)eng_vcap();                    /* (for kind 3: where the guard left the voice cap, in the first sample) */
    blk_ms[0] = sum / n; blk_ms[1] = worst; blk_ms[2] = 256.0 * 1000.0 / SRATE; blk_ms[3] = over;
    printf("INFO sound_path:busy_cpu kind=%d mean_ms=%.3f worst_ms=%.3f budget_ms=%.3f blocks_over=%.0f voices=%d vcap=%d\n",
           kind, blk_ms[0], blk_ms[1], blk_ms[2], blk_ms[3], eng_active_voices(), eng_vcap());
}
static void busy(void)
{
    static const char *const FXN[3] = {"dry", "default_fx", "fx_up"};
    int k;
    for (k = 0; k < 3; k++) {
        Meas m;
        int i, nan = 0, near = 0;
        char nm[64];
        forked(k, XL, XR, NB, busy_in);
        m = measure(XL, XR, NB);
        for (i = 0; i < NB; i++) {
            if (!isfinite(XL[i]) || !isfinite(XR[i])) nan++;
            if (fabs(XL[i]) > 0.8 * CEIL || fabs(XR[i]) > 0.8 * CEIL) near++;
        }
        printf("INFO sound_path:busy_level_%s peak=%.4f ceiling=%.4f rms=%.4f clipped=%u above_80pct_of_ceiling=%d max_step=%.4f\n", FXN[k], m.peak,
               CEIL, m.rms, (unsigned)m.clip, near, m.jump);
        snprintf(nm, sizeof nm, "busy_pattern_%s_is_finite_and_under_the_ceiling", FXN[k]);
        gate_result(nan == 0 && m.peak > 0.05 && m.peak <= CEIL + 1e-5, "sound_path", nm, "peak", m.peak);
        snprintf(nm, sizeof nm, "busy_pattern_%s_clipped_samples", FXN[k]);
        gate_result(m.clip == 0, "sound_path", nm, "clipped", m.clip);
    }
}

/* ---- 5. several drums struck together by hand, in the sequencer and at home ---- */
static void hands_in(int kind, float *L, float *R)
{
    static const int KEYS[10] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    int i;
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, IN_BONK);
    go(30);
    if (kind) {
        into_seq(); go(30);
        press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC); go(10);   /* (LIVE REC: a drum grid's white keys write steps and play nothing) */
    }
    eng_rng = 0x2F6E2B1u;
    for (i = 0; i < 10; i++) h1_key(KEYS[i], 1);
    gate_render(L, R, NR);
    for (i = 0; i < 10; i++) h1_key(KEYS[i], 0);
}
static void hands(void)
{
    int k;
    for (k = 0; k < 2; k++) {
        Meas m;
        char nm[64];
        forked(k, HL, HR, NR, hands_in);
        m = measure(HL, HR, NR);
        printf("INFO sound_path:ten_drum_keys_%s peak=%.4f rms=%.4f clipped=%u\n", k ? "in_seq" : "at_home", m.peak, m.rms, (unsigned)m.clip);
        snprintf(nm, sizeof nm, "ten_drum_keys_%s_do_not_clip", k ? "in_seq" : "at_home");
        gate_result(m.peak > 0.02 && m.clip == 0, "sound_path", nm, "clipped", m.clip);
    }
}

/* The port must tell the guard how long its blocks take. app.c measures each block (the PERF HUD's numbers): the
 * call is one line there; the host cannot run the device's timer, so the gate reads the source. */
static void guard_wired(void)
{
    FILE *f = fopen("app/app.c", "r");
    char line[512];
    int calls = 0;
    if (f) {
        while (fgets(line, sizeof line, f))
            if (strstr(line, "h1_load(") && !strstr(line, "//") && !strstr(line, "/* h1_load")) calls++;
        fclose(f);
    }
    gate_result(f && calls >= 1, "sound_path", "app_tells_the_cpu_guard_the_block_load", "calls", calls);
}
static void guard_acts(void)
{
    Meas m;
    int vc;
    forked(3, XL, XR, NB, busy_in);
    vc = (int)XL[0];
    XL[0] = XL[1];
    m = measure(XL, XR, NB);
    printf("INFO sound_path:guard_at_150pct vcap=%d of %d peak=%.4f\n", vc, NVOICE, m.peak);
    gate_result(vc < NVOICE && vc >= 3 && m.peak <= CEIL + 1e-5, "sound_path", "cpu_guard_cuts_voices_when_told_the_blocks_run_long", "vcap", vc);
}

/* ---- 6. no click when the track moves under a playing note, or when the sequencer opens under one ---- */
#define NK (SRATE)
static float KL[NK], KR[NK];
static double worst_step(const float *L, const float *R, int from, int to)
{
    double w = 0;
    int i;
    for (i = from + 1; i < to; i++) {
        double a = fabs(L[i] - L[i - 1]), b = fabs(R[i] - R[i - 1]);
        if (a > w) w = a;
        if (b > w) w = b;
    }
    return w;
}
static void click_in(int kind, float *L, float *R)
{
    int i;
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, IN_LAVA);
    st.glo[0] = 120;
    if (kind != 1) pattern();
    go(30);
    if (kind == 2 || kind == 3) { into_seq(); go(20); out_of_seq(); go(1500); if (kind == 2) { st.ip[IN_LAVA].fx[0] = 80; st.ip[IN_LAVA].fx[2] = 70; } go(5); }
    else if (kind) { into_seq(); go(20); tap_b(H1_BTN_PLAY); go(100); }
    eng_rng = 0x2F6E2B1u;
    cap_l = L, cap_r = R, cap_n = 0, cap_max = NK;   /* from here every block is kept, the frames of the taps too */
    h1_key(7, 1);
    go(40);
    if (kind == 1) h1_encoder(H1_ENC_PRESET, 1);     /* T4 LAVA -> T5 COZY under the held note, the sequence playing */
    if (kind >= 2) into_seq();
    go(60);
    h1_key(7, 0);
    cap_l = 0;
    for (i = cap_n; i < NK; i++) L[i] = R[i] = 0;
}
static void clicks(void)
{
    static const char *const N[4] = {"idle", "track_moves_under_a_held_note", "sequencer_opens_under_a_held_note", "sequencer_opens_under_a_held_note_same_fx"};
    int k;
    double base[4];
    for (k = 0; k < 4; k++) {
        double w, w0;
        char nm[64];
        forked(k, KL, KR, NK, click_in);
        w = worst_step(KL, KR, 10240 - 64, 10240 + 6000);
        w0 = worst_step(KL, KR, 1000, 10240 - 64);
        base[k] = w;
        printf("INFO sound_path:click_%s step_at_the_moment=%.5f step_before=%.5f\n", N[k], w, w0);
        snprintf(nm, sizeof nm, "no_click_%s", N[k]);
        gate_result(w <= 3.0 * w0 + 0.01, "sound_path", nm, "step_at_the_moment", w);
    }
    (void)base;
}

int main(void)
{
    clicks();
    guard_wired();
    guard_acts();
    entry();
    tones();
    disturbed();
    bars();
    busy();
    hands();
    return g_fail ? 0 : 0;
}
