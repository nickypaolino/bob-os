/* The pattern sequencer (core/seq.c, core/ui_pattern.inc), on the core alone, through the panel. Run by
 * tests/run_tests.sh. Timing is read from MIDI out, in samples rendered. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/seq.h"

static uint32_t ms, samples;
static int fails, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)

typedef struct { uint32_t at; uint8_t note, vel; } On;
static On ons[4096];
static int nons;
static void midi(uint8_t status, uint8_t d1, uint8_t d2)
{
    if ((status & 0xF0) == 0x90 && d2 && nons < 4096) {
        ons[nons].at = samples;
        ons[nons].note = d1;
        ons[nons++].vel = d2;
    }
}

static double loudest;
static void go(int msec)
{
    static int32_t out[64];
    static uint32_t blk;
    int n = msec * 441 / 320 + 1, i, k;           /* 32 frames at a time */
    for (i = 0; i < n; i++) {
        h1_render(out, 32);
        samples += 32;
        for (k = 0; k < 64; k++) {
            double a = out[k] < 0 ? -(double)out[k] : (double)out[k];
            if (a > loudest) loudest = a;
        }
        if (++blk % 23 == 0)
            h1_frame(ms += 17);
    }
}
static void tap(int b) { h1_button(b, 1); go(30); h1_button(b, 0); go(30); }
static void key(int k, int down) { h1_key(k, down); go(15); }
static void press(int k) { key(k, 1); key(k, 0); }

static const int W[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const int BK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
enum { PAGE1, PAGE2, PAGE3, PAGE4, FILL, MUTE, TRK, PTN, COPY, PASTE, CLEAR };

static SqInfo info(void) { SqInfo q; sq_info(&q); return q; }
static int sq_info_sel(void) { return info().sel; }
static void trig(int w) { press(W[w]); }
static void hold(int w) { key(W[w], 1); }
static void let(int w) { key(W[w], 0); }
static void enc(int e, int d) { h1_encoder(e, d); go(120); }   /* (slow: one click is one unit) */
static void combo(int bk, int w) { key(BK[bk], 1); press(W[w]); key(BK[bk], 0); }
static void stop(void) { if (info().playing) tap(H1_BTN_PLAY); go(100); }
static void clear_track(void) { key(BK[CLEAR], 1); press(BK[TRK]); key(BK[CLEAR], 0); go(30); }
/* play for a while, the note-ons from the start of it */
static void play(int msec)
{
    nons = 0;
    samples = 0;
    h1_button(H1_BTN_PLAY, 1);
    h1_button(H1_BTN_PLAY, 0);
    go(msec);
}
/* a tick in samples at the tempo the state holds (112) */
#define TICK (44100.0 * 60.0 / (112.0 * 96.0))
static int near(double a, double b) { return a - b < 140.0 && b - a < 140.0; }

int main(void)
{
    int i, n;
    h1_init(44100);
    h1_midi_out(midi);
    go(300);

    /* ---- into pattern mode, and the grid ---- */
    h1_button(H1_BTN_SEQ, 1); go(800); h1_button(H1_BTN_SEQ, 0); go(100);
    CHECK(st.seq[0] == SEQ_STEP, "holding SEQ goes to the pattern sequencer");
    CHECK(info().sel == 0 && st.inst == PART_INST(sq_pattern()->trk[0].part), "track 1's instrument is in hand");
    tap(H1_BTN_REC);
    for (i = 0; i < 16; i += 4)
        trig(i);
    for (i = 0; i < 16; i++)
        CHECK(!sq_step_used(0, i) == (i % 4 != 0), "a tap puts a trig, on the steps tapped only");
    CHECK(sq_step(0, 0)->note[0] == 61, "a new trig has C4");
    go(500); trig(8);
    CHECK(!sq_step_used(0, 8), "a second tap takes it away");
    trig(8);

    /* ---- playing: on time ---- */
    loudest = 0;
    play(2300);
    CHECK(nons >= 5, "the trigs sound");
    for (i = 1; i < nons && i < 5; i++)
        CHECK(near((double)(ons[i].at - ons[0].at), i * 4 * 24 * TICK), "quarter notes where they belong");
    CHECK(loudest > 20000.0, "and are heard");
    stop();
    n = nons; go(5000);
    CHECK(nons == n && h1_voices_active() == 0, "stop: nothing more, nothing hanging");

    /* ---- a parameter lock ---- */
    hold(4); enc(H1_ENC_K1, 5); enc(H1_ENC_K1, 5); let(4); go(30);
    CHECK(sq_step_used(0, 4), "locking a trig does not remove it");
    {
        int base = sq_base_value(0, SQP_K1), v = sq_lock_get(0, 4, SQP_K1);
        CHECK(v >= 0 && v != base, "a knob turned with a trig held locks that step");
        CHECK(sq_lock_get(0, 0, SQP_K1) < 0 && KNOBS_NOW(st.inst)[0] == base, "and no other, nor the sound");
        play(720);                                   /* step 4 has just sounded */
        for (i = n = 0; i < NVOICE; i++)
            if (voices[i].stage && sq_voice[i].trk == 1 && (sq_voice[i].mask & 1u) && sq_voice[i].val[0] == v)
                n++;
        CHECK(n == 1, "its voice carries the lock");
        stop();
    }
    hold(4); h1_button(H1_BTN_EDIT, 1); go(30); enc(H1_ENC_K1, 1); h1_button(H1_BTN_EDIT, 0); let(4); go(30);
    CHECK(sq_lock_get(0, 4, SQP_K1) < 0 && sq_step_used(0, 4), "EDIT and the knob take the lock away");
    CHECK(st.hud == 0, "(and EDIT did not do its tap)");

    /* ---- micro timing and pitch ---- */
    hold(4); enc(H1_ENC_SELECT, 8); enc(H1_ENC_ALGO, 7); let(4); go(30);
    CHECK(sq_step(0, 4)->micro == 8 && sq_step(0, 4)->note[0] == 68, "SELECT: micro timing, ALGORITHM: pitch");
    play(1000);
    CHECK(nons >= 2 && near((double)(ons[1].at - ons[0].at), (4 * 24 + 8) * TICK) && ons[1].note == 67, "it sounds late and higher");
    stop();

    /* ---- conditions ---- */
    clear_track();
    CHECK(!sq_track_used(0), "CLEAR + TRK empties the track");
    trig(0);
    tap(H1_BTN_SEQ);                                 /* the TRIG page */
    hold(0);
    for (i = 0; i < 30; i++) h1_encoder(H1_ENC_K4, 1), go(20);
    let(0); go(30);
    {
        char name[16];
        sq_cond_name(sq_step(0, 0)->cond, name);
        CHECK(!strcmp(name, "1 OF 2"), "COND reaches 1 OF 2");
    }
    tap(H1_BTN_SEQ); tap(H1_BTN_SEQ);                /* past TRIG 2, back to the grid */
    play(8 * 2143 - 300);                            /* 8 bars of 16 steps */
    CHECK(nons == 4, "1 OF 2 sounds on every other pass");
    stop();
    tap(H1_BTN_SEQ); hold(0); for (i = 0; i < 100; i++) h1_encoder(H1_ENC_K4, -1), go(3); h1_encoder(H1_ENC_K4, 1); go(20);
    let(0); tap(H1_BTN_SEQ); tap(H1_BTN_SEQ);
    CHECK(sq_step(0, 0)->cond == 1, "FILL");
    play(2000);
    CHECK(nons == 0, "a FILL trig is silent without fill");
    key(BK[FILL], 1); go(2000); key(BK[FILL], 0);
    CHECK(nons == 1, "and sounds while FILL is held");
    stop();

    /* ---- retrig ---- */
    clear_track(); trig(0);
    tap(H1_BTN_SEQ); tap(H1_BTN_SEQ); hold(0); enc(H1_ENC_K1, 1); enc(H1_ENC_K1, 1); enc(H1_ENC_K1, 1); let(0); tap(H1_BTN_SEQ);
    CHECK(sq_step(0, 0)->retrig == 3, "RETRIG 1/32");
    play(1500);
    CHECK(nons == 2 && near((double)(ons[1].at - ons[0].at), 12 * TICK), "a step long at 1/32: two hits");
    stop();

    /* ---- lock trig and slide ---- */
    clear_track(); trig(0);
    h1_button(H1_BTN_EDIT, 1); go(20); trig(8); h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(sq_step(0, 8)->flags == SQF_LOCK, "EDIT + trig: a lock trig");
    hold(8); enc(H1_ENC_K2, 9); let(8); go(30);
    hold(0); enc(H1_ENC_SELECT, 0); tap(H1_BTN_SEQ); tap(H1_BTN_SEQ); enc(H1_ENC_K2, 1); let(0); tap(H1_BTN_SEQ);
    CHECK(sq_step(0, 0)->flags & SQF_SLIDE, "SLIDE on");
    play(700);
    for (i = n = 0; i < NVOICE; i++)
        if (voices[i].stage && sq_voice[i].trk == 1 && sq_voice[i].slide)
            n++;
    CHECK(n == 1, "the voice glides to the next trig's lock");
    stop();

    /* ---- tracks: select, length, speed, mute ---- */
    clear_track();
    combo(TRK, 1); go(60);
    CHECK(info().sel == 1 && st.inst == PART_INST(sq_pattern()->trk[1].part), "TRK + 2: track 2 and its instrument");
    combo(TRK, 0); go(60); trig(0); combo(TRK, 1); go(60); trig(0);
    tap(H1_BTN_SEQ); enc(H1_ENC_K1, -4); enc(H1_ENC_K2, 1); enc(H1_ENC_K2, 1); tap(H1_BTN_SEQ); tap(H1_BTN_SEQ);
    CHECK(sq_pattern()->trk[1].len == 12 || sq_pattern()->trk[1].len < 16, "the track is shorter");
    CHECK(sq_pattern()->trk[1].speed == 6, "and at 2X");
    {
        int len = sq_pattern()->trk[1].len;
        play(4300);
        CHECK(nons > 4, "both tracks play");
        stop();
        combo(MUTE, 1); go(30);
        play(4200);
        CHECK(nons == 2, "a muted track is silent: track 1's two bars are left");
        stop();
        combo(MUTE, 1); go(30);
        CHECK(sq_pattern()->trk[1].len == len && !sq_pattern()->trk[1].mute, "unmuted");
    }
    clear_track(); combo(TRK, 0); go(60); clear_track();

    /* ---- live recording, with a knob ---- */
    tap(H1_BTN_REC);                                 /* out of the grid */
    CHECK(!sq_track_used(0), "empty before the take");
    h1_button(H1_BTN_REC, 1); go(20); h1_button(H1_BTN_PLAY, 1); go(20);
    h1_button(H1_BTN_PLAY, 0); h1_button(H1_BTN_REC, 0); go(10);
    CHECK(info().live && info().playing, "REC + PLAY records, playing");
    go(500); key(7, 1); go(250); key(7, 0);
    {
        int base = sq_base_value(0, SQP_K1);
        h1_encoder(H1_ENC_K1, 8); go(30); h1_encoder(H1_ENC_K1, 8); go(150);
        CHECK(KNOBS_NOW(st.inst)[0] == base, "a knob turned while recording leaves the sound as it was");
    }
    go(400);
    nons = 0;
    tap(H1_BTN_REC);
    CHECK(!info().live && info().playing, "REC ends the take and it plays on");
    go(2300);
    {
        int got = -1, locks = 0;
        for (i = 0; i < 16; i++) {
            if (sq_step(0, i)->flags & SQF_TRIG)
                got = i;
            if (sq_lock_get(0, i, SQP_K1) >= 0)
                locks++;
        }
        CHECK(got >= 2 && got <= 6 && sq_step(0, got)->note[0] != 0, "the note is on the step it was played at");
        CHECK(got >= 0 && sq_step(0, got)->len >= 6 && sq_step(0, got)->len <= 10, "about two steps long");
        CHECK(locks >= 1, "the knob's movement is in locks");
        CHECK(nons >= 1, "and the pattern plays it back");
    }
    stop();
    h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_SAVE); h1_button(H1_BTN_EDIT, 0); go(60);
    CHECK(!sq_track_used(0), "EDIT + SAVE undoes the take");

    /* ---- patterns: copy, paste, queue ---- */
    tap(H1_BTN_REC);
    trig(0); trig(2);
    key(BK[COPY], 1); press(BK[PTN]); key(BK[COPY], 0); go(30);      /* (PTN pressed alone: nothing copied) */
    key(BK[PTN], 1); key(BK[COPY], 1); press(W[0]); key(BK[COPY], 0); key(BK[PTN], 0); go(30);
    key(BK[PTN], 1); key(BK[PASTE], 1); press(W[1]); key(BK[PASTE], 0); key(BK[PTN], 0); go(30);
    CHECK(sq_pattern_used(1), "pattern 1 pasted onto pattern 2");
    play(300);
    combo(PTN, 1); go(30);
    CHECK(info().pat == 0 && info().queued == 1, "a pattern chosen while playing waits");
    go(2300);
    CHECK(info().pat == 1 && info().queued < 0, "and takes over at the end of the master length");
    stop();
    combo(PTN, 0); go(30);
    CHECK(info().pat == 0, "stopped: at once");

    /* ---- step copy, paste, clear ---- */
    hold(0); enc(H1_ENC_K3, 5); let(0); go(30);
    combo(COPY, 0); combo(PASTE, 9); go(30);
    CHECK(sq_step_used(0, 9) && sq_lock_get(0, 9, SQP_K3) == sq_lock_get(0, 0, SQP_K3), "a step pasted, its lock with it");
    combo(CLEAR, 9); go(30);
    CHECK(!sq_step_used(0, 9) && sq_lock_get(0, 9, SQP_K3) < 0, "and cleared, lock and all");

    /* ---- the bank, saved and loaded ---- */
    {
        static uint8_t blob[64 * 1024], sblob[8192];
        uint32_t size = h1_bank_size(), ssize, gen = h1_bank_gen();
        const void *sp = h1_state(&ssize);
        CHECK(size <= 32768 - 256, "the bank fits one of the device's slots");
        h1_bank_read(0, blob, size);
        memcpy(sblob, sp, ssize);
        h1_init(44100);
        CHECK(!sq_track_used(0), "a new start is empty");
        CHECK(h1_state_load(sblob, ssize) == 0 && h1_bank_load(blob, size) == 0, "state and bank load");
        CHECK(sq_step_used(0, 0) && sq_step_used(0, 2) && sq_lock_get(0, 0, SQP_K3) >= 0 && sq_pattern_used(1), "as they were");
        (void)gen;
        CHECK(h1_bank_load(blob, size - 1) != 0, "a short blob is refused");
        /* any bytes at all: nothing out of range afterwards (ASan and UBSan watch) */
        srand(5);
        for (n = 0; n < 40; n++) {
            uint32_t k;
            for (k = 16; k < size; k++)
                if (rand() % 7 == 0)
                    blob[k] = (uint8_t)rand();
            h1_bank_load(blob, size);
            h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0);
            go(400);
            h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0);
            go(20);
        }
    }

    /* ---- the pools: full, and undo giving way ---- */
    h1_init(44100);
    st.seq[0] = SEQ_STEP;
    eng_post(EV_SEQ_MODE, 0);
    go(200);
    {
        int t, k, made = 0;
        for (t = 0; t < SQ_TRACKS; t++) {        /* pattern 1: every step of every track, 512 */
            sq_handle(SQ_SELECT, t, 0, 0);
            for (k = 0; k < SQ_STEPS; k++)
                sq_handle(SQ_TOGGLE, k, 0, 0);
        }
        CHECK(sq_step_used(0, 0) && sq_step_used(7, 63), "a whole pattern of trigs");
        sq_handle(SQ_COPY, SQC_PATTERN, 0, 0);
        sq_handle(SQ_PASTE, SQC_PATTERN, 1, 0);      /* 1024 */
        sq_handle(SQ_PATTERN, 2, 0, 0);
        for (t = 0; t < SQ_TRACKS; t++) {            /* and 256 more in pattern 3 */
            sq_handle(SQ_SELECT, t, 0, 0);
            for (k = 0; k < SQ_STEPS; k++) {
                sq_handle(SQ_TOGGLE, k, 0, 0);
                made += sq_step_used(t, k) != 0;
            }
        }
        CHECK(made == SQ_TRIGS - 1024 && sq_trigs_full(), "the pool holds SQ_TRIGS, all patterns together");
        CHECK(!sq_paste_fits(3), "the panel can tell it will not fit");
        sq_handle(SQ_PASTE, SQC_PATTERN, 3, 0);
        CHECK(!sq_pattern_used(3), "a pattern that does not fit is not pasted in part");
        sq_handle(SQ_SELECT, 0, 0, 0);
        sq_handle(SQ_CLEAR, SQC_TRACK, 0, 0);       /* (no room for an undo copy of it either) */
        CHECK(!sq_can_undo(), "a pattern too big to keep a copy of says so");
        CHECK(!sq_trigs_full() && !sq_step_used(sq_info_sel(), 0), "clearing makes room");
        /* undo's copy gives way: mark a small pattern, fill the pool, and the trigs still go in */
        sq_handle(SQ_CLEAR, SQC_PATTERN, 0, 0);
        sq_handle(SQ_CLEAR, SQC_PATTERN, 1, 0);
        sq_handle(SQ_CLEAR, SQC_PATTERN, 2, 0);
        sq_handle(SQ_PATTERN, 0, 0, 0);
        sq_handle(SQ_SELECT, 0, 0, 0);
        sq_handle(SQ_TOGGLE, 0, 0, 0);
        sq_handle(SQ_CLEAR, SQC_TRACK, 0, 0);
        sq_handle(SQ_UNDO, 0, 0, 0);
        CHECK(sq_step_used(0, 0), "undo brings a cleared track back");
        sq_handle(SQ_UNDO, 0, 0, 0);
        CHECK(!sq_step_used(0, 0), "and a second undo clears it again");
        /* locks: fill the pool */
        for (k = 0; k < SQ_STEPS; k++)
            for (t = 0; t < SQP_N; t++)
                sq_handle(SQ_SET_LOCK, k, t, 1);
        CHECK(sq_locks_full() && sq_lock_count() == SQ_LOCKS, "and SQ_LOCKS locks");
        {
            static uint8_t blob[32 * 1024];
            uint32_t size = h1_bank_size();
            CHECK(size <= 32768 - 256, "a full pool still fits a slot");
            h1_bank_read(0, blob, size);
            sq_reset();
            CHECK(h1_bank_load(blob, size) == 0 && sq_lock_count() == SQ_LOCKS && sq_lock_get(0, 5, SQP_K2) == 1,
                  "and comes back");
        }
    }

    /* ---- undo of another pattern ---- */
    h1_init(44100);
    st.seq[0] = SEQ_STEP;
    eng_post(EV_SEQ_MODE, 0);
    go(200);
    sq_handle(SQ_PATTERN, 1, 0, 0);
    sq_handle(SQ_TOGGLE, 3, 0, 0);
    sq_handle(SQ_PATTERN, 0, 0, 0);
    sq_handle(SQ_TOGGLE, 1, 0, 0);
    sq_handle(SQ_CLEAR, SQC_PATTERN, 1, 0);
    CHECK(!sq_pattern_used(1) && sq_step_used(0, 1), "another pattern cleared");
    sq_handle(SQ_UNDO, 0, 0, 0);
    CHECK(sq_pattern_used(1) && sq_step_used(0, 1), "undo brings back that one, and leaves the one in hand");

    /* ---- locks follow their pattern ---- */
    h1_init(44100);
    st.seq[0] = SEQ_STEP;
    eng_post(EV_SEQ_MODE, 0);
    go(200);
    sq_handle(SQ_SET_LOCK, 40, SQP_K1, 7);
    sq_handle(SQ_PATTERN, 1, 0, 0);
    CHECK(sq_lock_get(0, 40, SQP_K1) == -1 && !sq_locked_mask(0, 40), "another pattern has none of them");
    sq_handle(SQ_PATTERN, 0, 0, 0);
    CHECK(sq_lock_get(0, 40, SQP_K1) == 7, "and they are there on the way back");
    sq_handle(SQ_CLEAR, SQC_STEP, 40, 0);
    CHECK(sq_lock_get(0, 40, SQP_K1) == -1, "cleared");
    sq_handle(SQ_UNDO, 0, 0, 0);
    CHECK(sq_can_undo() && sq_lock_get(0, 40, SQP_K1) == 7, "and undone");

    /* ---- the panel is the main loop's: the interrupt only asks ---- */
    h1_init(44100);
    st.seq[0] = SEQ_STEP;
    eng_post(EV_SEQ_MODE, 0);
    go(200);
    {
        static int32_t out[64];
        int was = st.inst, part = sq_pattern()->trk[1].part, n;
        sq_handle(SQ_SELECT, 1, 0, 0);
        for (n = 0; n < 50; n++)
            h1_render(out, 32);                       /* audio goes on, no frame yet */
        CHECK(st.inst == was, "another track in hand: the panel waits for the main loop");
        CHECK(sq_pattern()->trk[1].part == part, "and the old panel's sound is not taken for the new track's");
        h1_frame(100000);
        h1_render(out, 32);
        CHECK(st.inst == PART_INST(part) && sq_pattern()->trk[1].part == part, "a frame on, the panel has it");
    }

    /* ---- a chain of patterns ---- */
    h1_init(44100);
    st.seq[0] = SEQ_STEP;
    eng_post(EV_SEQ_MODE, 0);
    go(200);
    tap(H1_BTN_REC); trig(0);
    combo(PTN, 1); go(30); trig(4);
    combo(PTN, 0); go(30);
    key(BK[PTN], 1); press(W[0]); press(W[1]); key(BK[PTN], 0); go(30);
    play(300);
    {
        int seen1 = 0, back = 0;
        for (i = 0; i < 700 && !back; i++) {
            go(10);
            if (info().pat == 1) seen1 = 1;
            else if (seen1) back = 1;
        }
        CHECK(seen1 && back, "a chain plays pattern 1, 2 and round again");
    }
    stop();

    /* ---- eight tracks of the old step grid come across as tracks ---- */
    {
        static uint8_t sblob[8192];
        uint32_t ssize;
        const void *sp;
        h1_init(44100);
        go(200);
        st.seq[0] = SEQ_STEP;
        for (i = 0; i < 6; i++) {                /* a chord of six on one step, one instrument */
            st.steps[0][i] = (uint8_t)(61 + i);
            st.step_part[0][i] = PART(2, 1);
        }
        st.steps[4][0] = 49;
        st.step_part[4][0] = PART(4, 0);
        st.step_vel[4][0] = 90;
        sp = h1_state(&ssize);
        memcpy(sblob, sp, ssize);
        h1_init(44100);
        CHECK(h1_state_load(sblob, ssize) == 0, "an old pattern's state loads");
        CHECK(sq_pattern()->trk[0].part == PART(2, 1) && sq_pattern()->trk[1].part == PART(4, 0), "each part gets a track");
        CHECK(sq_step(0, 0)->note[3] == 64, "a step holds four notes: the first four of a bigger chord");
        CHECK(sq_step(1, 4)->note[0] == 49 && sq_step(1, 4)->vel == 90, "note and velocity kept");
        play(600);
        CHECK(nons >= 5, "and it plays");
        stop();
    }

    /* ---- any panel input in the sequencer ---- */
    h1_init(44100);
    st.seq[0] = SEQ_STEP;
    eng_post(EV_SEQ_MODE, 0);
    go(200);
    srand(11);
    for (n = 0; n < 40000; n++) {
        int r = rand() % 100;
        if (r < 45) h1_key(rand() % H1_NKEYS, rand() % 2);
        else if (r < 70) {
            int b = rand() % H1_NBTN;
            h1_button(b, rand() % 2);
        } else if (r < 92) h1_encoder(rand() % H1_NENC, rand() % 9 - 4);
        else h1_midi((uint8_t)(rand() % 2 ? 0x90 : 0x80), (uint8_t)(rand() % 128), (uint8_t)(rand() % 128));
        go(rand() % 25 == 0 ? 200 : 2);
        if (n % 4096 == 0)
            (void)h1_key_leds(), (void)h1_button_leds();
    }
    CHECK(sq_lock_count() <= SQ_LOCKS, "the lock count stays in range");

    printf("pattern: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
