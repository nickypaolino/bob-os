/* Two cores: h1_two_cores hands every other voice to a second core, and the sound must be the same
 * to the bit as on one. Here the second core is a real thread, so two voices' renders do run at the
 * same time. It prints a hash of every section of the same playing; tests/run_tests.sh runs it on
 * one core (no argument) and on two (argument 2) and compares. Any instrument whose render leans on
 * another voice, or on memory two voices share, comes out different. (Build it with -fsanitize=thread to see what two renders share: the
 * `sounding` flags of COZY and BARD, which both only ever set, are all there is.) */
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/reverb.h"

/* ---- the second core: one job at a time, waited for ---- */
static void (*job_fn)(uint32_t);
static uint32_t job_arg;
static atomic_int job_state;                     /* 0 idle, 1 a job is out, 2 stop */
static unsigned long jobs;

static void *core2(void *x)
{
    (void)x;
    for (;;) {
        int s = atomic_load(&job_state);
        if (s == 2)
            return 0;
        if (s == 1) {
            job_fn(job_arg);
            atomic_store(&job_state, 0);
        } else
            sched_yield();
    }
}
static int run2(void (*fn)(uint32_t), uint32_t arg)
{
    job_fn = fn;
    job_arg = arg;
    jobs++;
    atomic_store(&job_state, 1);
    return 1;
}
static int wait2(void)
{
    while (atomic_load(&job_state) == 1)
        ;
    return 0;
}

/* ---- the same playing, hashed in sections ---- */
#define NSEC 320
static uint64_t sec[NSEC];
static int nsec;
static uint64_t h;
static uint32_t ms;

static void run(int blocks)
{
    static int32_t b[512];
    int i, k;
    for (k = 0; k < blocks; k++) {
        h1_render(b, 256);
        for (i = 0; i < 512; i++) {
            h ^= (uint32_t)b[i];
            h *= 1099511628211ull;
        }
        if (k % 3 == 2)
            h1_frame(ms += 17);
    }
}
static void mark(void)
{
    if (nsec < NSEC)
        sec[nsec++] = h;
    h = 1469598103934665603ull;
}
static void tap(int b) { h1_button(b, 1); run(6); h1_button(b, 0); run(6); }

/* The V08 8-track sequencer with ADPCM, SCW, and synth machines filling the 14-voice pool */
static int most_voices;
static void seq_section(void)
{
    static const uint8_t INST[8] = {
        MACH_DT_SMP, MACH_DT_SMP, MACH_KICK, MACH_JUNO,
        MACH_SNARE, MACH_PERC, MACH_DT_SMP, MACH_BASS
    };
    static const uint8_t ALGO[8] = {0, 6, 0, 0, 0, 0, 18, 0};
    static const uint8_t CHORD[8] = {1, 3, 1, 4, 4, 3, 1, 3};
    SeqPat *p;
    int t, s, n, i;
    h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0); run(6);
    eng_post(EV_PANIC, 0);
    run(200);
    p = seq_edit_pat(0);
    p->mlen = 16;
    p->bpm = 140;
    for (t = 0; t < 8; t++) {
        SeqTrack *tr = &p->trk[t];
        seq_track_set_inst(p, (uint8_t)t, INST[t], ALGO[t]);
        tr->len = 16;
        tr->rev_send = (uint8_t)(t * 10);
        tr->del_send = (uint8_t)(t * 8);
        for (s = (t & 3); s < 16; s += 4) {
            SeqStep *stp = seq_step_get_mut(p, (uint8_t)t, (uint8_t)s);
            stp->flags = SQF_NOTE;
            stp->vel = 110;
            stp->len = 16;
            for (n = 0; n < (int)CHORD[t]; n++)
                stp->notes[n] = (uint8_t)(46 + 2 * t + 5 * n);
        }
    }
    seq_commit_pat(0);
    seq_play(1);
    h1_key(10, 1);
    for (i = 0; i < 12; i++) {
        for (n = 0; n < 50; n++) {
            run(3);
            if (eng_active_voices() > most_voices)
                most_voices = eng_active_voices();
        }
        mark();
    }
    h1_key(10, 0);
    seq_play(0);
    run(300);
    mark();
}

/* All 80 drums and the 303s, eight tracks at a time, 16ths with LOCKs of nothing: their sounds live in the tracks, some
 * of their sources share a generator, and hits land on what still rings */
static void drum_section(int presets)            /* (the 303's presets on their own) */
{
    int in[96], al[96], n = 0, i, t, s, g;
    for (i = presets ? MACH_BASS : MACH_KICK; i <= MACH_BASS; i++)
        for (s = presets ? BASS_PRE0 : 0; s < (presets || i != MACH_BASS ? NALGOS(i) : BASS_PRE0); s++) { in[n] = i; al[n++] = s; }
    for (g = 0; g < n; g += 8) {
        SeqPat *p;
        seq_play(0);
        run(20);
        p = seq_edit_pat(0);
        for (t = 0; t < 8; t++) {
            /* 31 is prime to n: neighbours on the tracks come from different sources */
            int k = ((g + t) * 31) % n;
            seq_track_set_inst(p, (uint8_t)t, (uint8_t)in[k], (uint8_t)al[k]);
            p->trk[t].len = 16;
            for (s = 0; s < 16; s++) {
                SeqStep *stp = seq_step_get_mut(p, (uint8_t)t, (uint8_t)s);
                if (!stp) continue;              /* (the pattern's pool of steps is full) */
                stp->flags = (s * (t + 3)) % 5 < 3 ? SQF_NOTE : 0;
                stp->notes[0] = (uint8_t)(40 + (s * 7 + t) % 24);
                stp->notes[1] = stp->notes[2] = stp->notes[3] = 0;
                stp->vel = (uint8_t)(60 + (s * 23) % 68);
                stp->len = 4;
            }
        }
        seq_commit_pat(0);
        seq_play(1);
        run(500);
        mark();
    }
    seq_play(0);
    run(100);
}

/* SPACE, each number in turn, over the busiest demo: its own job, on whichever core has less to do */
static void space_section(void)
{
    SeqChain *c;
    SeqPat *p = seq_edit_pat(3);
    int t;
    for (t = 0; t < 8; t++) p->trk[t].rev_send = (uint8_t)(t ? 60 : 0);
    seq_commit_pat(3);
    c = seq_chain_work(); c->start_pat = 3; seq_chain_commit();
    seq_play(1);
    for (t = 1; t <= RVB_NTYPE; t++) {
        rvb_type = (uint8_t)(t % RVB_NTYPE);
        run(400);
        mark();
    }
    seq_play(0);
    run(100);
}

static void play(void)
{
    static const int pat[16] = {0, 7, 12, 4, 14, 7, 19, 11, 2, 9, 16, 5, 12, 21, 7, 24};
    int ni, inst, a, f, k;
    nsec = 0;
    ms = 0;
    h1_init(44100);
    h = 1469598103934665603ull;
    ni = h1_instrument_count();
    /* every algorithm of every instrument: chords of four, the knobs moved, tails overlapping */
    for (inst = 0; inst < ni; inst++) {
        for (a = 0; a < (NALGOS(inst) < 16 ? NALGOS(inst) : 16); a++) {
            for (f = 0; f < 24; f++) {
                if (f % 4 == 0)
                    for (k = 0; k < 4; k++) {
                        h1_key((pat[(f / 4 + 15) & 15] + k * 5) % 27, 0);
                        h1_key((pat[(f / 4) & 15] + k * 5) % 27, 1);
                    }
                if (f == 8)
                    for (k = 0; k < 4; k++)
                        h1_midi(0xB0, (uint8_t)(20 + k), (uint8_t)(k & 1 ? 10 : 120));
                if (f == 16)
                    for (k = 0; k < 4; k++)
                        h1_midi(0xB0, (uint8_t)(20 + k), (uint8_t)(k & 1 ? 127 : 0));
                run(3);
            }
            for (k = 0; k < 27; k++)
                h1_key(k, 0);
            run(30);
            for (k = 0; k < 4; k++)
                h1_midi(0xB0, (uint8_t)(20 + k), 50);
            mark();
            h1_encoder(H1_ENC_ALGO, 1);
            run(6);
        }
        h1_button(H1_BTN_EDIT, 1);
        h1_encoder(H1_ENC_PRESET, 1);
        h1_button(H1_BTN_EDIT, 0);
        run(12);
    }
    /* LAYERS: a loop of four instruments, then a key held over it */
    h1_button(H1_BTN_SEQ, 1);
    h1_button(H1_BTN_REC, 1);
    h1_button(H1_BTN_REC, 0);
    h1_button(H1_BTN_SEQ, 0);
    run(6);
    for (inst = 0; inst < 4; inst++) {
        h1_button(H1_BTN_EDIT, 1);
        h1_encoder(H1_ENC_PRESET, 3);
        h1_button(H1_BTN_EDIT, 0);
        h1_encoder(H1_ENC_ALGO, inst + 1);
        run(60);
        tap(H1_BTN_REC);
        for (f = 0; f < 8; f++) {
            h1_key(pat[f + inst], 1);
            h1_key(pat[f + inst] + 4, 1);
            run(30);
            h1_key(pat[f + inst], 0);
            h1_key(pat[f + inst] + 4, 0);
            run(8);
        }
        if (inst)
            tap(H1_BTN_REC);
        else
            run(500);
        mark();
    }
    h1_key(10, 1);
    run(1500);
    h1_key(10, 0);
    run(200);
    mark();
    seq_section();
    drum_section(0);
    space_section();
    drum_section(1);
}

int main(int argc, char **argv)
{
    pthread_t th;
    int i, two = argc > 1 && argv[1][0] == '2';
    if (two) {
        pthread_create(&th, 0, core2, 0);
        h1_two_cores(run2, wait2);
    }
    play();
    if (two) {
        atomic_store(&job_state, 2);
        pthread_join(th, 0);
        if (!jobs) {
            printf("FAIL: nothing went to the second core\n");
            return 1;
        }
    }
    if (most_voices < 12) {
        printf("FAIL: the sequencer section reached only %d voices\n", most_voices);
        return 1;
    }
    for (i = 0; i < nsec; i++)
        printf("%3d %016llx\n", i, (unsigned long long)sec[i]);
    return 0;
}
