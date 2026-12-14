/* Step 3 of the sequencer's Digitakt-style workflow, on the core alone, through the panel. Run by
 * tests/run_tests.sh.
 *
 *   voices        one voice per melodic track: its own let-go voice before a free one; then free, the
 *                 oldest let-go one of the same track, the oldest let-go one anywhere, the oldest held one of the same track, the
 *                 oldest held one overall
 *   ALGORITHM     a trig held: an algorithm lock, on the instrument of its sound lock if it has one
 *   audition      a trig held and PLAY, stopped: it sounds, the transport stays stopped, it ends
 *   live          REC held + PLAY and PLAY held + REC both record; running, PLAY stops on the way up,
 *                 and not when REC went down while it was held; the grid stays as it was
 *   live erase    CLEAR (the top black key) held while recording: a key held wipes its note, a knob
 *                 touched wipes its locks, from the steps the playhead passes, until CLEAR goes up
 *   drum lanes    SELECT picks the lane and is heard when stopped
 *   headers       S05 TRIG, T01 TRACK, T01 GRID; P1>2, CH 1-2, P1 LIVE, P1 PLAY */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/seq.h"

static uint32_t ms;
static int fails, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)

static void go(int msec)
{
    static int32_t out[64];
    static uint32_t blk;
    int n = msec * 441 / 320 + 1, i;              /* 32 frames at a time */
    for (i = 0; i < n; i++) {
        h1_render(out, 32);
        if (++blk % 23 == 0)
            h1_frame(ms += 17);
    }
}
static void tap(int b) { h1_button(b, 1); go(30); h1_button(b, 0); go(30); }
static void key(int k, int down) { h1_key(k, down); go(15); }
static void press(int k) { key(k, 1); key(k, 0); }
static const int W[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const int BK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
enum { TRK, PTN, PAGE, MUTE, FILL, COPY, PASTE, CLEAR, NOTE, TRIG, TAP };
static SqInfo info(void) { SqInfo q; sq_info(&q); return q; }
static void enc(int e, int d) { h1_encoder(e, d); go(120); }
static void stop(void) { if (info().playing) tap(H1_BTN_PLAY); go(100); }
static int seq_sounding(void)
{
    int v, n = 0;
    for (v = 0; v < NVOICE; v++)
        n += voices[v].stage && voices[v].gate && sq_voice[v].trk;
    return n;
}
static int voice_of(int note)
{
    int v;
    for (v = 0; v < NVOICE; v++)
        if (voices[v].stage && voices[v].note == note)
            return v;
    return -1;
}
/* a fresh h1 with track 1 on COZY (it starts on the drums), grid recording off */
static void fresh(void)
{
    h1_init(44100);
    sq_enter();
    go(200);
    h1_control_set(H1_ENC_PRESET, 0);
    go(100);
}

int main(void)
{
    int i, v;
    SqVoice s1, s2;

    /* ---- voices: a track eats its own first ---- */
    h1_init(44100);
    go(100);
    memset(&s1, 0, sizeof s1);
    memset(&s2, 0, sizeof s2);
    s1.trk = 1; s1.grp = NLAYER + 1;
    s2.trk = 2; s2.grp = NLAYER + 2;
    eng_sq_on(30, PART(0, 0), 100, &s1);         /* one voice per track: a let-go one is the track's next */
    v = voice_of(30);
    eng_sq_off(0, 30);
    eng_sq_on(31, PART(0, 0), 100, &s1);
    CHECK(voice_of(31) == v && voice_of(30) < 0, "a melodic track's new note takes its own let-go voice, with free ones about");
    eng_sq_on(32, PART(0, 0), 100, &s1);
    CHECK(voice_of(32) >= 0 && voice_of(32) != v && voice_of(31) == v, "a note while one is held (a chord): another voice");
    eng_sq_off(-1, -1);
    go(3000);
    eng_sq_on(40, PART(0, 0), 100, &s2);         /* the oldest: track 2 */
    eng_sq_on(41, PART(0, 0), 100, &s1);         /* then track 1 */
    for (i = 0; i < NVOICE - 2; i++)
        eng_sq_on(50 + i, PART(0, 0), 100, i & 1 ? &s1 : &s2);
    eng_sq_off(1, 40);                           /* both let go: track 2's the older */
    eng_sq_off(0, 41);
    v = voice_of(41);
    eng_sq_on(70, PART(0, 0), 100, &s1);
    CHECK(voice_of(70) == v, "track 1's new note takes track 1's let-go voice, not track 2's older one");
    v = voice_of(40);
    eng_sq_on(71, PART(0, 0), 100, &s1);
    CHECK(voice_of(71) == v, "none of its own let go: the oldest let-go voice anywhere");
    for (i = 0; i < NVOICE && voices[i].gate; i++)
        ;
    CHECK(i == NVOICE, "(every voice held now)");
    {
        uint32_t best = 0xFFFFFFFFu;
        for (i = 0, v = -1; i < NVOICE; i++)
            if (sq_voice[i].trk == 1 && voices[i].stamp < best) {
                best = voices[i].stamp;
                v = i;
            }
        eng_sq_on(72, PART(0, 0), 100, &s1);
        CHECK(voice_of(72) == v, "all held: the oldest held voice of the same track, not track 2's older ones");
    }
    eng_sq_off(-1, -1);
    {
        uint32_t best = 0xFFFFFFFFu;
        go(3000);
        for (i = 0; i < NVOICE; i++)
            eng_sq_on(80 + i, PART(0, 0), 100, &s2);
        for (i = 0, v = -1; i < NVOICE; i++)
            if (voices[i].stamp < best) {
                best = voices[i].stamp;
                v = i;
            }
        eng_sq_on(90, PART(0, 0), 100, &s1);
        CHECK(voice_of(90) == v, "none of its own at all: the oldest held voice overall");
        eng_sq_off(-1, -1);
    }

    /* ---- ALGORITHM with a trig held: an algorithm lock ---- */
    fresh();
    tap(H1_BTN_REC);                             /* the grid */
    {
        int base = sq_pattern()->trk[0].part, bi = PART_INST(base), ba = PART_ALGO(base), lk;
        int next = (ba + 1) % NALGOS(bi);
        key(W[0], 1);                            /* (a new trig) */
        if (ba + 1 < NALGOS(bi))
            enc(H1_ENC_ALGO, 1);
        else
            enc(H1_ENC_ALGO, -1), next = ba - 1;
        key(W[0], 0);
        lk = sq_lock_get(0, 0, SQP_SOUND);
        CHECK(lk == PART(bi, next), "an algorithm lock on the track's instrument");
        CHECK(sq_pattern()->trk[0].part == base, "the track's own sound is left");
        CHECK(sq_step_used(0, 0), "the trig stays (it was not a tap)");
        key(W[0], 1);
        enc(H1_ENC_ALGO, next > ba ? -1 : 1);
        key(W[0], 0);
        CHECK(sq_lock_get(0, 0, SQP_SOUND) < 0, "back on the track's algorithm: no lock");
        key(W[0], 1);
        enc(H1_ENC_PRESET, 1);                   /* a sound lock: another instrument */
        lk = sq_lock_get(0, 0, SQP_SOUND);
        enc(H1_ENC_ALGO, 1);
        key(W[0], 0);
        CHECK(lk >= 0 && PART_INST(sq_lock_get(0, 0, SQP_SOUND)) == PART_INST(lk),
              "on a sound-locked trig ALGORITHM keeps the locked instrument");
        CHECK(PART_ALGO(sq_lock_get(0, 0, SQP_SOUND)) == (PART_ALGO(lk) + 1 < NALGOS(PART_INST(lk)) ? PART_ALGO(lk) + 1 : PART_ALGO(lk)),
              "and moves its algorithm");
        CHECK(sq_step(0, 0)->note[0] == 61, "the pitch is left alone");
    }

    /* ---- a trig held and PLAY, stopped: heard, not played ---- */
    {
        int most = 0;
        key(W[0], 1);
        h1_button(H1_BTN_PLAY, 1);
        go(20);
        most = seq_sounding();
        h1_button(H1_BTN_PLAY, 0);
        key(W[0], 0);
        CHECK(most > 0, "the held trig sounds");
        CHECK(!info().playing, "and the transport stays stopped");
        CHECK(sq_step_used(0, 0), "and the trig is still there");
        go(1500);
        CHECK(seq_sounding() == 0, "its length ends it");
    }

    /* ---- live recording: either order; PLAY stops on the way up ---- */
    fresh();
    h1_button(H1_BTN_REC, 1); go(20); h1_button(H1_BTN_PLAY, 1); go(20);
    h1_button(H1_BTN_PLAY, 0); h1_button(H1_BTN_REC, 0); go(30);
    CHECK(info().live && info().playing, "REC held + PLAY: live recording");
    tap(H1_BTN_REC);
    CHECK(!info().live && info().playing, "REC: recording off, playing on");
    h1_button(H1_BTN_PLAY, 1); go(100);
    CHECK(info().playing, "running: PLAY down does not stop yet");
    h1_button(H1_BTN_REC, 1); go(20); h1_button(H1_BTN_REC, 0); go(20);
    h1_button(H1_BTN_PLAY, 0); go(30);
    CHECK(info().live && info().playing, "PLAY held + REC: live recording, and no stop");
    tap(H1_BTN_PLAY);
    CHECK(!info().playing && !info().live, "PLAY alone: stops on the way up");
    h1_button(H1_BTN_PLAY, 1); go(20);
    CHECK(info().playing, "stopped: PLAY starts on the way down");
    h1_button(H1_BTN_REC, 1); go(20); h1_button(H1_BTN_REC, 0); go(20);
    h1_button(H1_BTN_PLAY, 0); go(30);
    CHECK(info().live && info().playing, "PLAY held from stopped + REC: live recording");
    tap(H1_BTN_REC);
    stop();
    tap(H1_BTN_REC);                             /* the grid on */
    CHECK(info().sel == 0 && h1_page() == 0, "(the grid)");
    h1_button(H1_BTN_REC, 1); go(20); h1_button(H1_BTN_PLAY, 1); go(20);
    h1_button(H1_BTN_PLAY, 0); h1_button(H1_BTN_REC, 0); go(30);
    CHECK(info().live && !strcmp(h1_grid_header(1), "P1 LIVE"), "from the grid: live, and the header says so");
    key(W[3], 1); go(100);
    CHECK(seq_sounding() >= 0 && h1_voices_active() > 0, "on the grid the keys play while recording");
    key(W[3], 0);
    tap(H1_BTN_REC);
    stop();

    /* ---- live erase: CLEAR + a key, CLEAR + a knob ---- */
    fresh();
    tap(H1_BTN_REC);                             /* the grid: four trigs, with a lock on two */
    for (i = 0; i < 16; i += 4)
        press(W[i]);
    key(W[0], 1); enc(H1_ENC_K2, 5); key(W[0], 0);
    key(W[8], 1); enc(H1_ENC_K2, 5); key(W[8], 0);
    CHECK(sq_lock_get(0, 0, SQP_K2) >= 0 && sq_lock_get(0, 8, SQP_K2) >= 0, "(two locks)");
    {
        int note = sq_step(0, 0)->note[0] - 1, k, n;
        /* the key that plays that note */
        for (k = 0; k < H1_NKEYS; k++)
            if (iclamp(scale_snap(53 + k + 12 * st.octave) + opt[OPT_TRANS] - TRANS_MID, 0, 127) == note)
                break;
        CHECK(k < H1_NKEYS, "(a key plays the trigs' note)");
        h1_button(H1_BTN_REC, 1); go(20); h1_button(H1_BTN_PLAY, 1); go(20);
        h1_button(H1_BTN_PLAY, 0); h1_button(H1_BTN_REC, 0); go(30);
        h1_button(H1_BTN_EDIT, 1); go(20);
        CHECK(info().erasing == 0, "EDIT alone erases nothing yet");
        enc(H1_ENC_K2, 1);                       /* the knob touched: its locks go */
        go(2300);                                /* (a whole pass of 16 steps at 112) */
        CHECK(sq_lock_get(0, 0, SQP_K2) < 0 && sq_lock_get(0, 8, SQP_K2) < 0, "EDIT + a knob: its locks wiped as the playhead passes");
        for (i = n = 0; i < 16; i++) n += (sq_step(0, i)->flags & SQF_TRIG) != 0;
        CHECK(n == 4, "and the trigs left");
        key(k, 1);
        go(2300);
        key(k, 0);
        for (i = n = 0; i < 16; i++) n += sq_step_used(0, i) != 0;
        CHECK(n == 0, "EDIT + the key: its note wiped from every step passed");
        h1_button(H1_BTN_EDIT, 0); go(30);
        CHECK(!info().erasing, "EDIT up: erasing ends");
        press(k);
        go(300);
        for (i = n = 0; i < 16; i++) n += (sq_step(0, i)->flags & SQF_TRIG) != 0;
        CHECK(n == 1, "and a key records again");
        enc(H1_ENC_K2, 6);
        go(300);
        for (i = n = 0; i < 16; i++) n += sq_lock_get(0, i, SQP_K2) >= 0;
        CHECK(n >= 1, "and a knob records locks again");
        tap(H1_BTN_REC);
        stop();
        h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_SAVE); h1_button(H1_BTN_EDIT, 0); go(60);
        h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_SAVE); h1_button(H1_BTN_EDIT, 0); go(60);
    }

    /* ---- a drum track: SELECT picks the lane, heard when stopped ---- */
    h1_init(44100);
    sq_enter();
    go(200);
    tap(H1_BTN_REC);
    CHECK(sq_is_drum(0), "(track 1 plays the drums)");
    h1_encoder(H1_ENC_SELECT, 1);
    go(10);
    for (i = v = 0; i < NVOICE; i++)
        v |= voices[i].stage != 0;
    CHECK(v, "SELECT on a drum track: the lane's drum is struck");
    CHECK(!strcmp(h1_toast_now(), "SNARE"), "and named (the second lane)");
    go(500);
    press(W[1]);
    CHECK(sq_drum_bits(sq_step(0, 1)) == 1 << 2, "a white key puts that lane's drum on the step");

    /* ---- headers & rebuilt Digitakt UX ---- */
    fresh();
    CHECK(h1_page() == 0, "boots on home");
    key(W[0], 1); go(30);
    CHECK(h1_voices_active() > 0, "boots in PLAY mode: keys play notes right away");
    key(W[0], 0); go(30);
    tap(H1_BTN_REC);
    CHECK(!strcmp(h1_grid_header(0), "T01 GRID") && !strcmp(h1_grid_header(1), "P1"), "the grid: T01 GRID, P1");
    press(W[0]);
    press(BK[CLEAR]); go(30);
    CHECK(sq_step_used(0, 0), "bare CLEAR tap does NOT wipe the page");
    key(W[4], 1);
    CHECK(!strcmp(h1_grid_header(0), "S05 TRIG"), "a trig held: S05 TRIG");
    key(W[4], 0);
    press(BK[TRIG]);
    CHECK(!strcmp(h1_grid_header(0), "T01 TRACK"), "TRIG black key, no trig: track settings, T01 TRACK");
    press(BK[TRIG]); press(BK[TRIG]);
    h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0); go(100);
    CHECK(!strcmp(h1_grid_header(1), "P1 PLAY"), "playing: P1 PLAY");
    key(BK[PTN], 1); press(W[1]); key(BK[PTN], 0); go(30);
    CHECK(!strcmp(h1_grid_header(1), "P1>2"), "a pattern queued: P1>2");
    go(5000);
    stop();
    key(BK[PTN], 1); press(W[0]); press(W[1]); key(BK[PTN], 0); go(30);
    CHECK(!strcmp(h1_grid_header(1), "CH 1-2"), "a chain: CH 1-2");
    /* Live rec records black keys too! */
    h1_button(H1_BTN_REC, 1); go(20); h1_button(H1_BTN_PLAY, 1); go(20);
    h1_button(H1_BTN_PLAY, 0); h1_button(H1_BTN_REC, 0); go(30);
    key(BK[0], 1); go(100); key(BK[0], 0); go(60);
    tap(H1_BTN_REC); stop();
    {
        int found = 0;
        for (i = 0; i < 16; i++)
            if (sq_step(0, i)->flags & SQF_TRIG)
                found = 1;
        CHECK(found, "live rec records black keys (sharps/flats) cleanly");
    }
    /* Step rec records all 27 keys */
    fresh();
    h1_button(H1_BTN_SEQ, 1); go(20); tap(H1_BTN_REC); h1_button(H1_BTN_SEQ, 0); go(30);
    CHECK(info().steprec, "SEQ + REC enters step recording");
    press(BK[0]); go(30);
    CHECK(sq_step_used(0, 0) && info().cursor == 1, "step rec writes black keys and advances cursor");
    tap(H1_BTN_REC);
    CHECK(!info().steprec, "REC exits step recording");
    /* PG_SEQ K1 edits TRK LEN */
    tap(H1_BTN_SEQ);
    for (i = 0; i < 4; i++) enc(H1_ENC_K1, -1);
    CHECK(sq_pattern()->trk[0].len == 12, "PG_SEQ K1 sets TRK LEN");
    tap(H1_BTN_HOME);
    /* Drum kits BONK, TILT, PLUNK all recognized */
    for (i = 0; i < NINST; i++)
        if (insts[i] == &inst_tilt || insts[i] == &inst_plunk) {
            h1_control_set(H1_ENC_PRESET, i);
            go(100);
            CHECK(sq_is_drum(0), "TILT and PLUNK recognized as drum tracks");
        }
    /* P0 fixes: EDIT combo no volume ring, SEQ+B4 picks pattern 4 on drum track, ARP page plays notes, tap-EDIT clears lock */
    h1_init(44100);
    sq_enter();
    go(1200);
    h1_button(H1_BTN_SEQ, 1); go(30); press(BK[3]); h1_button(H1_BTN_SEQ, 0); go(30);
    CHECK(info().pat == 3 && sq_drum_mutes(0) == 0, "SEQ + Black 4 on drum track selects Pattern 4");
    h1_button(H1_BTN_SEQ, 1); go(30); press(BK[0]); h1_button(H1_BTN_SEQ, 0); go(30);
    tap(H1_BTN_REC);
    h1_button(H1_BTN_EDIT, 1); go(450); press(W[0]);
    CHECK(h1_volume_ring() == 0, "EDIT sequencer combo does NOT raise the volume ring");
    h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(h1_volume_ring() == 0, "and stays off after release");
    h1_control_set(H1_ENC_PRESET, 0); go(100);
    press(W[0]);
    key(W[0], 1); enc(H1_ENC_K1, 5);
    CHECK(sq_lock_get(0, 0, SQP_K1) >= 0, "p-lock set while holding trig");
    tap(H1_BTN_EDIT);
    CHECK(h1_volume_ring() == 0, "tap EDIT while holding trig does not raise volume ring");
    enc(H1_ENC_K1, 1);
    key(W[0], 0);
    CHECK(sq_lock_get(0, 0, SQP_K1) < 0 && sq_step_used(0, 0), "hold trig + tap EDIT + turn knob clears p-lock");
    tap(H1_BTN_ARP);
    press(W[1]);
    CHECK(!sq_step_used(0, 1), "non-lockable page (ARP) in Grid lets keys play without editing steps");
    tap(H1_BTN_HOME);
    /* P1+P2 QOL: Temp Save + Reload/Redo + NOTHING TO UNDO, CLIP EMPTY, TRACK 2, LEDs, headers */
    fresh();
    tap(H1_BTN_REC);
    h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_SAVE); h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(!strcmp(h1_toast_now(), "NOTHING TO UNDO"), "clean pattern undo says NOTHING TO UNDO");
    key(BK[PASTE], 1); press(W[0]); key(BK[PASTE], 0); go(30);
    CHECK(!strcmp(h1_toast_now(), "CLIP EMPTY"), "empty paste says CLIP EMPTY");
    press(W[0]);
    key(BK[PTN], 1); tap(H1_BTN_SAVE); key(BK[PTN], 0); go(30);
    CHECK(!strcmp(h1_toast_now(), "TEMP SAVED"), "PTN + SAVE temp saves pattern");
    press(W[4]);
    CHECK(sq_step_used(0, 4), "step 5 added after temp save");
    h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_SAVE); h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(!sq_step_used(0, 4) && !strcmp(h1_toast_now(), "UNDO"), "EDIT + SAVE reloads temp save");
    h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_SAVE); h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(sq_step_used(0, 4) && !strcmp(h1_toast_now(), "REDO"), "second EDIT + SAVE redoes");
    /* Multi-trig header */
    key(W[0], 1); key(W[4], 1);
    CHECK(!strcmp(h1_grid_header(0), "S01+1 TRIG"), "multi-trig hold header shows S01+1 TRIG");
    key(W[4], 0); key(W[0], 0);
    /* TRACK 2: SWING, QUANT, BPM + OCT page LEDs */
    press(BK[TRIG]); press(BK[TRIG]);
    enc(H1_ENC_K2, 5);
    CHECK(st.glo[1] > 0, "TRACK 2 K2 adjusts SWING");
    enc(H1_ENC_K3, 1);
    CHECK(st.seq[3] == 2, "TRACK 2 K3 adjusts QUANT");
    enc(H1_ENC_K4, 4);
    CHECK(st.glo[0] > 112, "TRACK 2 K4 adjusts BPM");
    press(BK[TRIG]);
    sq_post(SQ_TRACK_SET, 0, SQT_LEN, 32); go(30);
    CHECK((h1_button_leds() >> H1_BTN_OCTUP & 1u) && !(h1_button_leds() >> H1_BTN_OCTDN & 1u), "page 1 of 2 lights OCT+");
    tap(H1_BTN_OCTUP);
    CHECK(!(h1_button_leds() >> H1_BTN_OCTUP & 1u) && (h1_button_leds() >> H1_BTN_OCTDN & 1u), "page 2 of 2 lights OCT-");
    /* PLAY mode SEQ-held key LEDs & Step Rec header */
    tap(H1_BTN_REC);
    h1_button(H1_BTN_SEQ, 1); go(30);
    CHECK((h1_key_leds() >> W[8] & 1u) && (h1_key_leds() >> BK[0] & 1u), "PLAY + SEQ lights mute/pattern LEDs");
    h1_button(H1_BTN_SEQ, 0); go(30);
    h1_button(H1_BTN_SEQ, 1); go(20); tap(H1_BTN_REC); h1_button(H1_BTN_SEQ, 0); go(30);
    CHECK(!strcmp(h1_grid_header(0), "S01 STEP"), "Step Rec header shows cursor step");
    tap(H1_BTN_REC);

    printf("step3: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
