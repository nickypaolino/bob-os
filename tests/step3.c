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
enum { SF_FILL = 4, SF_COPY, SF_PASTE, SF_CLEAR, SF_NOTE, SF_TAP };
static void grid(void) { if (h1_button_leds() & (1u << H1_BTN_SEQ)) tap(H1_BTN_HOME); else tap(H1_BTN_SEQ); go(30); }
static void seq_w(int w) { h1_button(H1_BTN_SEQ, 1); go(15); press(W[w]); h1_button(H1_BTN_SEQ, 0); go(30); }
static void seq_bk(int b) { h1_button(H1_BTN_SEQ, 1); go(15); press(BK[b]); h1_button(H1_BTN_SEQ, 0); go(30); }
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
    for (i = 0; i < eng_vcap_max() - 2; i++)
        eng_sq_on(50 + i, PART(0, 0), 100, i & 1 ? &s1 : &s2);
    eng_sq_off(1, 40);                           /* both let go: track 2's the older */
    eng_sq_off(0, 41);
    v = voice_of(41);
    eng_sq_on(70, PART(0, 0), 100, &s1);
    CHECK(voice_of(70) == v, "track 1's new note takes track 1's let-go voice, not track 2's older one");
    v = voice_of(40);
    eng_sq_on(71, PART(0, 0), 100, &s1);
    CHECK(voice_of(71) == v, "none of its own let go: the oldest let-go voice anywhere");
    {
        int held_n = 0;
        for (i = 0; i < NVOICE; i++)
            held_n += voices[i].stage && voices[i].gate;
        CHECK(held_n == eng_vcap_max(), "(every voice held now)");
    }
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
        for (i = 0; i < eng_vcap_max(); i++)
            eng_sq_on(80 + i, PART(0, 0), 100, &s2);
        for (i = 0, v = -1; i < NVOICE; i++)
            if (voices[i].stage && voices[i].stamp < best) {
                best = voices[i].stamp;
                v = i;
            }
        eng_sq_on(90, PART(0, 0), 100, &s1);
        CHECK(voice_of(90) == v, "none of its own at all: the oldest held voice overall");
        eng_sq_off(-1, -1);
    }

    /* ---- ALGORITHM with a trig held: an algorithm lock ---- */
    fresh();
    grid();                                      /* double-tap EDIT enters the grid */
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
    grid();                                      /* the grid on */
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
    grid();                                      /* the grid: four trigs, with a lock on two */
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
        h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_OCTDN); tap(H1_BTN_OCTUP); h1_button(H1_BTN_EDIT, 0); go(60);
    }

    /* ---- a drum track: single-tap SEQ enters Grid, SELECT & black keys pick lane, heard when stopped ---- */
    h1_init(44100);
    sq_enter();
    go(200);
    tap(H1_BTN_SEQ); go(30);
    CHECK(h1_page() == 0 && !strcmp(h1_grid_header(0), "T01 GRID"),
          "single-tap SEQ on BONK enters Grid immediately");
    CHECK(sq_is_drum(0), "(track 1 plays the drums)");
    h1_encoder(H1_ENC_SELECT, 1);
    go(10);
    for (i = v = 0; i < NVOICE; i++)
        v |= voices[i].stage != 0;
    CHECK(v, "SELECT on a drum track: the lane's drum is struck");
    {
        const char *nm = 0, *tx = 0;
        h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
        CHECK(!strcmp(nm, "DRUM") && !strcmp(tx, "SNARE"), "and named (the second lane)");
    }
    go(500);
    press(W[1]);
    CHECK(sq_drum_bits(sq_step(0, 1)) == 1 << 2, "a white key puts that lane's drum on the step");
    tap(H1_BTN_HOME); go(30);
    press(W[3]);
    CHECK(!sq_step_used(0, 3), "HOME on BONK exits Grid back to PLAY");

    /* ---- original REC armed, single vs double SEQ, long-hold SEQ, headers ---- */
    fresh();
    CHECK(h1_page() == 0, "boots on home");
    key(W[0], 1); go(30);
    CHECK(h1_voices_active() > 0, "boots in PLAY mode: keys play notes right away");
    key(W[0], 0); go(30);
    /* Single-tap REC arms live recording; first note starts transport and records onto step 1 */
    tap(H1_BTN_REC);
    CHECK(info().live == 2 && !info().playing && !strcmp(h1_toast_now(), "REC ARMED"), "single-tap REC arms live recording without starting transport");
    key(W[0], 1); go(60); key(W[0], 0); go(30);
    CHECK(info().live == 1 && info().playing && sq_step_used(0, 0), "first note press starts transport and records step 1");
    tap(H1_BTN_REC); stop();
    /* SEQ + OCT- clears active track; undoable via EDIT + OCT- */
    h1_button(H1_BTN_SEQ, 1); go(20); tap(H1_BTN_OCTDN); h1_button(H1_BTN_SEQ, 0); go(30);
    CHECK(!sq_track_used(0), "SEQ + OCT- clears active track pattern");
    h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_OCTDN); h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(sq_step_used(0, 0), "EDIT + OCT- undoes track clear");
    /* 1x EDIT opens Track Mix P1 (2x P2, 3x exit); 1x SEQ enters Grid directly; ARP+SELECT opens PG_SEQ */
    fresh();
    tap(H1_BTN_EDIT); press(W[0]);
    CHECK(!sq_step_used(0, 0), "single-tap EDIT opens Track Mix in PLAY without entering Grid");
    tap(H1_BTN_HOME);
    tap(H1_BTN_ARP); enc(H1_ENC_SELECT, 1);
    CHECK(h1_page() == 7, "ARP + SELECT opens PG_SEQ");
    tap(H1_BTN_HOME);
    grid();
    CHECK(!strcmp(h1_grid_header(0), "T01 GRID") && !strcmp(h1_grid_header(1), "P1"), "double-tap SEQ enters the grid: T01 GRID, P1");
    press(W[0]);
    press(BK[SF_CLEAR]); go(30);
    CHECK(sq_step_used(0, 0), "bare black key tap does NOT wipe the page");
    key(W[4], 1);
    CHECK(!strcmp(h1_grid_header(0), "S05 TRIG"), "a trig held: S05 TRIG");
    key(W[4], 0);
    tap(H1_BTN_EDIT);
    CHECK(!strcmp(h1_grid_header(0), "T01 GRID"), "tap EDIT in idle Grid stays T01 GRID (TRK/CLICK moved to Master Mixer)");
    h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0); go(100);
    CHECK(!strcmp(h1_grid_header(1), "P1 PLAY"), "playing: P1 PLAY");
    seq_bk(1);
    CHECK(!strcmp(h1_grid_header(1), "P1>2"), "a pattern queued: P1>2");
    go(5000);
    stop();
    h1_button(H1_BTN_SEQ, 1); go(15); press(BK[0]); press(BK[1]); h1_button(H1_BTN_SEQ, 0); go(30);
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
    /* PG_SEQ K1 edits TRK LEN (reached via ARP + SELECT) */
    fresh();
    tap(H1_BTN_ARP); enc(H1_ENC_SELECT, 1);
    for (i = 0; i < 4; i++) enc(H1_ENC_K1, -1);
    CHECK(sq_pattern()->trk[0].len == 12, "PG_SEQ K1 sets TRK LEN");
    tap(H1_BTN_HOME);
    /* Drum kits BONK and TILT recognized; SLAB and ACID are melodic */
    for (i = 0; i < NINST; i++) {
        if (insts[i] == &inst_bonk || insts[i] == &inst_tilt) {
            h1_control_set(H1_ENC_PRESET, i);
            go(100);
            CHECK(sq_is_drum(0), "BONK and TILT recognized as drum tracks");
        } else if (insts[i] == &inst_acid || insts[i] == &inst_slab) {
            h1_control_set(H1_ENC_PRESET, i);
            go(100);
            CHECK(!sq_is_drum(0), "ACID and SLAB recognized as melodic tracks");
        }
    }
    /* P0 fixes: EDIT combo no volume ring, SEQ+B4 picks pattern 4 on drum track, ARP page plays notes, tap-EDIT clears lock */
    h1_init(44100);
    sq_enter();
    go(1200);
    h1_button(H1_BTN_SEQ, 1); go(30); press(BK[3]); h1_button(H1_BTN_SEQ, 0); go(30);
    CHECK(info().pat == 3 && sq_drum_mutes(0) == 0, "SEQ + Black 4 on drum track selects Pattern 4");
    h1_button(H1_BTN_SEQ, 1); go(30); press(BK[0]); h1_button(H1_BTN_SEQ, 0); go(30);
    tap(H1_BTN_SEQ); go(30);
    h1_button(H1_BTN_EDIT, 1); go(450); press(W[0]);
    CHECK(h1_volume_ring() == 0, "EDIT sequencer combo does NOT raise the volume ring");
    h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(h1_volume_ring() == 0, "and stays off after release");
    h1_control_set(H1_ENC_PRESET, 0); go(100);
    press(W[0]); press(W[0]);                             /* latch then clear the trigless lock from line 359 */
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
    /* P1+P2 QOL: Temp Save + EDIT+OCT-/+ Undo/Redo, CLIP EMPTY, TRACK 2, LEDs, CRASH mute, 2x SEQ exit */
    fresh();
    grid();
    h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_OCTDN); h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(!strcmp(h1_toast_now(), "NOTHING TO UNDO"), "clean pattern undo says NOTHING TO UNDO");
    h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_OCTUP); h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(!strcmp(h1_toast_now(), "NOTHING TO REDO"), "clean pattern redo says NOTHING TO REDO");
    seq_bk(SF_PASTE);
    CHECK(!strcmp(h1_toast_now(), "CLIP EMPTY"), "empty paste says CLIP EMPTY");
    press(W[0]);
    h1_button(H1_BTN_SEQ, 1); go(15); tap(H1_BTN_SAVE); h1_button(H1_BTN_SEQ, 0); go(30);
    CHECK(!strcmp(h1_toast_now(), "TEMP SAVED"), "SEQ + SAVE temp saves pattern");
    press(W[4]);
    CHECK(sq_step_used(0, 4), "step 5 added after temp save");
    h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_OCTDN); h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(!sq_step_used(0, 4) && !strcmp(h1_toast_now(), "UNDO"), "EDIT + OCT- reloads temp save");
    h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_OCTDN); h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(!sq_step_used(0, 4) && !strcmp(h1_toast_now(), "NOTHING TO UNDO"), "second EDIT + OCT- does not redo");
    h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_OCTUP); h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(sq_step_used(0, 4) && !strcmp(h1_toast_now(), "REDO"), "EDIT + OCT+ redoes");
    /* Multi-trig header */
    key(W[0], 1); key(W[4], 1);
    CHECK(!strcmp(h1_grid_header(0), "S01+1 TRIG"), "multi-trig hold header shows S01+1 TRIG");
    key(W[4], 0); key(W[0], 0);
    /* 1x GLO (TEMPO, SWING, CLICK, QUANT) + 2x GLO -> Master Mixer (ECHO, TIME, SPACE, FILTER + ALT GLUE/WIDTH) */
    tap(H1_BTN_GLO); go(30);
    enc(H1_ENC_K1, 4); enc(H1_ENC_K2, 5); enc(H1_ENC_K3, 1); enc(H1_ENC_K4, 1);
    CHECK(st.glo[0] > 112 && st.glo[1] > 0 && st.seq[5] == 1 && st.seq[3] == 2, "1x GLO adjusts TEMPO, SWING, CLICK, QUANT");
    tap(H1_BTN_GLO); go(30);                      /* 2nd GLO tap enters Master Mixer Tab 0 (MASTER) */
    enc(H1_ENC_K4, -6);
    CHECK(sq_pattern()->fx[3] < 50, "MASTER Page 1 K4 adjusts FILTER");
    {
        uint8_t mg = 0, mw = 100;
        h1_button(H1_BTN_EDIT, 1); go(20);
        enc(H1_ENC_K1, 5); enc(H1_ENC_K2, -5);
        h1_button(H1_BTN_EDIT, 0); go(30);
        eng_master_fx_get(&mg, &mw);
        CHECK(mg > 0 && mw < 100, "MASTER Page 1 ALT K1/K2 adjust GLUE and WIDTH");
    }
    tap(H1_BTN_HOME); go(30);
    sq_post(SQ_TRACK_SET, 0, SQT_LEN, 32); go(30);
    CHECK((h1_button_leds() >> H1_BTN_OCTUP & 1u) && !(h1_button_leds() >> H1_BTN_OCTDN & 1u), "page 1 of 2 lights OCT+");
    tap(H1_BTN_OCTUP);
    CHECK(!(h1_button_leds() >> H1_BTN_OCTUP & 1u) && (h1_button_leds() >> H1_BTN_OCTDN & 1u), "page 2 of 2 lights OCT-");
    /* PLAY mode SEQ-held key LEDs (no mute LEDs in PLAY+SEQ), double-tap SEQ exits Grid, EDIT+OCT- inside Mixer */
    tap(H1_BTN_HOME);
    h1_button(H1_BTN_SEQ, 1);
    {
        uint32_t kl = 0;
        for (i = 0; i < 12; i++) { kl |= h1_key_leds(); go(40); }
        CHECK((kl >> W[0] & 1u) && !(kl >> W[8] & 1u) && (kl >> BK[0] & 1u),
              "PLAY + SEQ lights track/pattern LEDs without mute LEDs");
    }
    h1_button(H1_BTN_SEQ, 0); go(30);
    grid();
    tap(H1_BTN_OCTDN);
    press(W[8]);
    CHECK(sq_step_used(0, 8), "1x SEQ entered Grid cleanly");
    tap(H1_BTN_HOME); go(30);                     /* 1st HOME unlatches Synth P-Lock */
    tap(H1_BTN_HOME); go(30);                     /* 2nd HOME exits Grid back to PLAY */
    key(W[9], 1); go(20); key(W[9], 0);
    CHECK(!sq_step_used(0, 9), "HOME unlatches then exits Grid back to PLAY");
    h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_OCTDN); h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(sq_step_used(0, 0) && !sq_step_used(0, 8) && !strcmp(h1_toast_now(), "UNDO"), "EDIT + OCT- undoes in PLAY mode too");
    h1_button(H1_BTN_GLO, 1); go(650); h1_button(H1_BTN_GLO, 0); go(30);
    h1_button(H1_BTN_EDIT, 1); go(20); tap(H1_BTN_OCTUP); h1_button(H1_BTN_EDIT, 0); go(30);
    CHECK(sq_step_used(0, 8) && !strcmp(h1_toast_now(), "REDO"), "EDIT + OCT+ redoes inside Master Mixer too");
    tap(H1_BTN_HOME); go(30);

    /* ---- Master Mixer separation, sends, compressor/sidechain, drum isolation, bank round-trip ---- */
    {
        const char *nm = 0, *tx = 0;
        int32_t tmp[64];
        double rms_dry = 0.0, rms_duck = 0.0;
        int i, bonk_i = -1, tilt_i = -1, slab_i = -1;
        uint32_t bsz;
        uint8_t *buf;

        fresh();
        /* Mute/Solo exclusivity: must NEVER work outside Master Mixer */
        h1_button(H1_BTN_SEQ, 1); go(30); press(W[8]); h1_button(H1_BTN_SEQ, 0); go(30);
        CHECK(!(sq_pattern()->trk[0].mute & 1), "PLAY + SEQ + W9 does not mute track 1");
        grid();
        h1_button(H1_BTN_SEQ, 1); go(30); press(W[8]); h1_button(H1_BTN_SEQ, 0); go(30);
        CHECK(!(sq_pattern()->trk[0].mute & 1), "GRID + SEQ + W9 does not mute track 1");

        /* Hold GLO (> 400 ms) opens Master Mixer on Page 1 (MASTER: ECHO, TIME, SPACE, FILTER); tap GLO cycles 5 tabs, HOME closes */
        h1_button(H1_BTN_GLO, 1); go(650); h1_button(H1_BTN_GLO, 0); go(30);
        h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
        CHECK(!strcmp(nm, "MIX TAB") && !strcmp(tx, "MASTER"), "hold GLO opens Master Mixer on MASTER (Page 1)");
        h1_control(H1_ENC_K1, 0, 0, &nm, &tx);
        CHECK(!strcmp(nm, "ECHO"), "MASTER Page 1 K1 is ECHO");
        h1_control(H1_ENC_K4, 0, 0, &nm, &tx);
        CHECK(!strcmp(nm, "FILTER"), "MASTER Page 1 K4 is FILTER");
        enc(H1_ENC_K1, 3);
        CHECK(sq_pattern()->fx[0] > 0, "MASTER K1 adjusts ECHO");
        CHECK((h1_key_leds() >> W[0] & 1u) && !(h1_key_leds() >> W[8] & 1u), "Mixer key LEDs: unmuted lit, no solo lit");
        press(W[0]); go(30);
        CHECK((sq_pattern()->trk[0].mute & 1) && !(h1_key_leds() >> W[0] & 1u), "W1 mutes T1 in Mixer");
        press(W[8]); go(30);
        CHECK((info().solo == 1) && (h1_key_leds() >> W[8] & 1u), "W9 solos T1 in Mixer");
        tap(H1_BTN_EDIT);
        CHECK(info().solo == 0 && (sq_pattern()->trk[0].mute & 1), "first EDIT tap clears solos");
        tap(H1_BTN_EDIT);
        CHECK(!(sq_pattern()->trk[0].mute & 1), "second EDIT tap unmutes all tracks");
        tap(H1_BTN_GLO); go(30);
        h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
        CHECK(!strcmp(nm, "MIX TAB") && !strcmp(tx, "MIX 1-4"), "1st tap GLO inside Master Mixer cycles to MIX 1-4");
        h1_control(H1_ENC_K1, 0, 0, &nm, &tx);
        CHECK(!strcmp(nm, "T1 LVL"), "MIX 1-4 K1 is T1 LVL");
        tap(H1_BTN_GLO); go(30);
        h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
        CHECK(!strcmp(tx, "MIX 5-8"), "2nd tap GLO cycles to MIX 5-8");
        tap(H1_BTN_GLO); go(30);
        h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
        CHECK(!strcmp(tx, "COMP"), "3rd tap GLO cycles to COMP");
        tap(H1_BTN_GLO); go(30);
        h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
        CHECK(strcmp(nm, "MIX TAB") != 0, "4th tap GLO exits Master Mixer back to instrument");

        /* 1x GLO opens GLOBAL directly; 1x EDIT opens Track Mix P1, 2x EDIT -> P2 (DRIVE/FILT), 3x EDIT -> exit */
        fresh();
        tap(H1_BTN_GLO); go(30);
        CHECK(h1_page() == 5, "1x GLO opens GLOBAL page directly");
        tap(H1_BTN_HOME); go(30);
        tap(H1_BTN_EDIT); go(30);
        h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
        CHECK(!strcmp(nm, "TRACK MIX"), "1x EDIT opens Track Mix P1");
        enc(H1_ENC_SELECT, 1);
        CHECK(info().sel == 1, "Track Mix SELECT selects next track");
        {
            int was_i = h1_instrument();
            enc(H1_ENC_PRESET, 1);
            CHECK(h1_instrument() == (was_i + 1) % NINST, "Track Mix PRESETS swaps track instrument 1-handed");
            enc(H1_ENC_PRESET, -1);
            CHECK(h1_instrument() == was_i, "Track Mix PRESETS swaps back cleanly");
        }
        enc(H1_ENC_K1, -5); enc(H1_ENC_K2, 4); enc(H1_ENC_K3, -6); enc(H1_ENC_K4, -7);
        CHECK(sq_pattern()->trk[1].level < 100 && sq_pattern()->trk[1].pan > 50, "Track Mix K1/K2 set LEVEL and PAN");
        CHECK(sq_pattern()->trk[1].send_echo < 100 && sq_pattern()->trk[1].send_space < 100, "Track Mix K3/K4 set ECHO and SPACE sends");
        CHECK(sq_has_custom_sends(), "sq_has_custom_sends active when sends != 100");
        h1_control(H1_ENC_K3, 0, 0, &nm, &tx);
        CHECK(!strcmp(nm, "ECHO"), "Track Mix K3 reports ECHO");
        tap(H1_BTN_EDIT); go(30);                             /* 2nd EDIT tap -> Track Mix P2 (DRIVE/FILT) */
        h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
        CHECK(!strcmp(nm, "TRACK MIX"), "2nd EDIT tap stays in Track Mix (P2 DRIVE/FILT)");
        tap(H1_BTN_EDIT); go(30);                             /* 3rd EDIT tap -> Track Mix P3 (PATTERN: TRK LEN/SPEED/METER/MASTER) */
        h1_control(H1_ENC_K1, 0, 0, &nm, &tx);
        CHECK(!strcmp(nm, "TRK LEN"), "3rd EDIT tap enters Track Mix P3 (TRK LEN/SPEED/METER/MASTER)");
        tap(H1_BTN_EDIT); go(30);                             /* 4th EDIT tap -> exits Track Mix */
        h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
        CHECK(strcmp(nm, "TRACK MIX") != 0, "4th EDIT tap exits Track Mix back to instrument");
        /* EDIT + PRESETS held >450ms swaps instrument without opening Track Mix */
        {
            int was_i = h1_instrument();
            h1_button(H1_BTN_EDIT, 1); go(450);
            enc(H1_ENC_PRESET, 1);
            h1_button(H1_BTN_EDIT, 0); go(30);
            CHECK(h1_instrument() == (was_i + 1) % NINST, "slow EDIT(>450ms)+PRESETS swaps track instrument");
            h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
            CHECK(strcmp(nm, "TRACK MIX") != 0, "slow EDIT+PRESETS never opens Track Mix on release");
        }

        /* Tab 3 COMP + sidechain: duck T2 when T1 kick hits */
        h1_button(H1_BTN_GLO, 1); go(650); h1_button(H1_BTN_GLO, 0); go(30);
        press(BK[3]); go(30);
        h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
        CHECK(!strcmp(tx, "COMP"), "BK4 jumps to COMP tab");
        tap(H1_BTN_HOME); go(30);

        fresh();
        grid(); press(W[0]);                                  /* T1 kick/note on step 1 */
        seq_w(1); press(W[0]);                                /* T2 note on step 1 */
        h1_button(H1_BTN_GLO, 1); go(650); h1_button(H1_BTN_GLO, 0); go(30);
        press(BK[3]); go(30);
        /* Set THRESH=0, RATIO=0 (OFF) first to measure unducked T2 */
        h1_control_set(H1_ENC_K1, 0);
        h1_control_set(H1_ENC_K2, 0);
        h1_control_set(H1_ENC_K3, 1);                         /* SC SRC = T1 */
        h1_control_set(H1_ENC_K4, 100);
        tap(H1_BTN_HOME); go(30);
        tap(H1_BTN_PLAY);
        for (i = 0; i < 60; i++) {
            int k;
            h1_render(tmp, 32);
            for (k = 0; k < 64; k++) rms_dry += (double)tmp[k] * tmp[k];
        }
        stop(); go(80);
        /* Now enable RATIO = 5 (LIM) with SC SRC = T1 */
        sq_post(SQ_COMP, 1, 5, 0); go(30);
        tap(H1_BTN_PLAY);
        for (i = 0; i < 60; i++) {
            int k;
            h1_render(tmp, 32);
            for (k = 0; k < 64; k++) rms_duck += (double)tmp[k] * tmp[k];
        }
        stop();
        CHECK(rms_duck < rms_dry * 0.7, "sidechain comp (SC SRC=T1) measurably ducks T2 audio");

        /* TILT and BONK drum sequencer checks + SLAB melodic check */
        for (i = 0; i < NINST; i++) {
            if (insts[i] == &inst_bonk) bonk_i = i;
            if (insts[i] == &inst_tilt) tilt_i = i;
            if (insts[i] == &inst_slab) slab_i = i;
        }
        CHECK(bonk_i >= 0 && tilt_i >= 0 && slab_i >= 0, "found BONK, TILT, and SLAB instruments");
        fresh();
        h1_control_set(H1_ENC_PRESET, tilt_i); go(60);
        CHECK(sq_is_drum(0), "TILT is recognized as a drum machine track");
        st.hud = 1;
        tap(H1_BTN_SEQ); go(30);
        CHECK(h1_page() == 0 && !strcmp(h1_grid_header(0), "T01 GRID"), "single-tap SEQ on TILT immediately enters Drum Grid");
        st.hud = 0;
        press(BK[1]);                                         /* SNARE (drum 2) via black key 2 */
        h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
        CHECK(!strcmp(nm, "DRUM") && !strcmp(tx, "SNARE") && (h1_key_leds() >> BK[1] & 1u), "black key chooses SNARE on TILT");
        press(W[0]);
        CHECK(sq_step_used(0, 0) && (sq_drum_bits(sq_step(0, 0)) & (1 << 2)), "white key 1 places SNARE step on TILT");
        key(W[0], 1); enc(H1_ENC_K1, 6); enc(H1_ENC_SELECT, 4); key(W[0], 0); go(30);
        CHECK((sq_drum_bits(sq_step(0, 0)) & (1 << 2)) && sq_lock_get(0, 0, SQP_K1) > 50 && sq_step(0, 0)->micro == 4,
              "holding entered TILT step adjusts K1 and micro-timing without deleting step");
        h1_button(H1_BTN_EDIT, 1); press(BK[1]); h1_button(H1_BTN_EDIT, 0); go(30);
        CHECK((sq_drum_mutes(0) & (1 << 2)) && !(sq_pattern()->trk[0].mute & 1), "EDIT + black key mutes TILT lane without track mute");
        h1_button(H1_BTN_GLO, 1); go(650); h1_button(H1_BTN_GLO, 0); go(30);
        press(BK[0]); press(W[0]); tap(H1_BTN_HOME); go(30);
        CHECK((sq_pattern()->trk[0].mute & 1) && (sq_drum_mutes(0) & (1 << 2)), "Master Mixer mute does not clobber TILT drum lane mutes");
        tap(H1_BTN_HOME); go(30);
        press(W[5]);
        CHECK(!sq_step_used(0, 5), "HOME exits TILT Grid back to PLAY");

        h1_control_set(H1_ENC_PRESET, bonk_i); go(60);
        CHECK(sq_is_drum(0), "BONK is recognized as a drum machine track");
        tap(H1_BTN_ENV);
        tap(H1_BTN_SEQ); go(30);
        CHECK(h1_page() == 0 && !strcmp(h1_grid_header(0), "T01 GRID"), "single-tap SEQ on BONK from ENV enters Drum Grid");
        press(BK[2]);                                         /* HAT (drum 6) via black key 3 */
        h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
        CHECK(!strcmp(nm, "DRUM") && !strcmp(tx, "HAT") && (h1_key_leds() >> BK[2] & 1u), "black key chooses HAT on BONK");
        press(W[2]);
        CHECK(sq_step_used(0, 2) && (sq_drum_bits(sq_step(0, 2)) & (1 << 6)), "white key 3 places HAT step on BONK");
        key(W[2], 1); tap(H1_BTN_ENV); enc(H1_ENC_K2, 5); tap(H1_BTN_HOME); key(W[2], 0); go(30);
        CHECK((sq_drum_bits(sq_step(0, 2)) & (1 << 6)) && sq_lock_get(0, 2, SQP_DEC) > 50,
              "holding entered BONK step locks ENV DECAY without deleting step");
        /* CRASH (lane 11) mute via EDIT + SELECT */
        h1_control_set(H1_ENC_SELECT, 11); go(20);
        h1_button(H1_BTN_EDIT, 1); enc(H1_ENC_SELECT, 1); h1_button(H1_BTN_EDIT, 0); go(30);
        CHECK((sq_drum_mutes(0) & (1 << 11)) != 0, "EDIT + SELECT mutes CRASH lane");
        /* SEQ + OCT- clears BONK track without exiting/entering wrong mode */
        h1_button(H1_BTN_SEQ, 1); go(20); tap(H1_BTN_OCTDN); h1_button(H1_BTN_SEQ, 0); go(30);
        CHECK(!sq_track_used(0), "SEQ + OCT- on BONK clears active track");
        tap(H1_BTN_HOME); go(30);
        press(W[4]);
        CHECK(!sq_step_used(0, 4), "HOME exits BONK Grid back to PLAY");
        /* SLAB is a melodic chord synth: single-tap SEQ cycles GRID -> EUCLID -> SONG -> PLAY */
        h1_control_set(H1_ENC_PRESET, slab_i); go(60);
        CHECK(!sq_is_drum(0), "SLAB is recognized as a melodic track");
        go(420);
        tap(H1_BTN_SEQ); go(30);                              /* PLAY -> GRID */
        press(W[4]);
        CHECK(sq_step_used(0, 4), "single-tap SEQ on SLAB enters melodic Grid");
        tap(H1_BTN_SEQ); go(30);                              /* GRID -> EUCLID */
        tap(H1_BTN_SEQ); go(30);                              /* EUCLID -> SONG */
        tap(H1_BTN_SEQ); go(30);                              /* SONG -> PLAY */
        press(W[5]);
        CHECK(!sq_step_used(0, 5), "SEQ cycle returns to PLAY");
        sq_handle(SQ_CLEAR, SQC_PATTERN, 0, 0); go(30);

        /* Bank round-trip preserves sends & compressor */
        sq_post(SQ_TRACK_SET, 0, SQT_SEND_ECHO, 42);
        sq_post(SQ_TRACK_SET, 0, SQT_SEND_SPACE, 17);
        sq_post(SQ_COMP, 0, 75, 0);
        sq_post(SQ_COMP, 1, 3, 0);
        sq_post(SQ_COMP, 5, 2, 0);
        go(30);
        bsz = sq_bank_size();
        buf = (uint8_t *)malloc(bsz);
        CHECK(buf != 0, "bank buffer alloc");
        sq_bank_read(0, buf, bsz);
        fresh();
        CHECK(sq_bank_load(buf, bsz) == 0, "v4 bank round-trip loads");
        CHECK(sq_pattern()->trk[0].send_echo == 42 && sq_pattern()->trk[0].send_space == 17, "bank round-trip preserves track sends");
        CHECK(sq_comp()[0] == 75 && sq_comp()[1] == 3 && sq_comp()[5] == 2, "bank round-trip preserves comp & sidechain");
        free(buf);

        /* v3 -> v4 bank migration check: genuine 5928-byte SqPatternV3 payload migrates cleanly */
        {
            uint32_t v3sz = 16u + 5928u;
            uint8_t *v3 = (uint8_t *)calloc(1u, v3sz);
            CHECK(v3 != 0, "v3 bank buffer alloc");
            v3[0] = 'H'; v3[1] = '1'; v3[2] = 'S'; v3[3] = 'Q';
            v3[4] = 3;                           /* version 3 */
            v3[7] = 1;                           /* pattern 0 bit */
            v3[8] = 0x28; v3[9] = 0x17;          /* sizeof(SqPatternV3) = 5928 */
            v3[16 + 8 * 20 + 0] = 0;             /* fx[0] = 0 */
            v3[16 + 8 * 20 + 4] = 12;            /* mlen = 12 */
            v3[16 + 8 * 20 + 8] = 1;             /* step[0][0].flags = SQF_TRIG */
            v3[16 + 8 * 20 + 9] = 61;            /* step[0][0].note[0] = 61 */
            v3[16 + 8 * 20 + 13] = 100;          /* step[0][0].vel = 100 */
            v3[16 + 8 * 20 + 14] = 4;            /* step[0][0].len = 4 */
            fresh();
            CHECK(sq_bank_load(v3, v3sz) == 0, "v3 bank migrates cleanly to v4");
            CHECK(sq_pattern()->mlen == 12 && sq_step_used(0, 0), "v3 migration preserves mlen & steps");
            CHECK(sq_pattern()->trk[0].send_echo == 100 && sq_pattern()->trk[0].send_space == 100, "v3 migration defaults sends to 100");
            CHECK(sq_comp()[1] == 0 && sq_comp()[4] == 100, "v3 migration defaults comp cleanly");
            free(v3);
        }

        /* ---- Phase 1 integration checks: live->mixer, REC LED, disarm 2x SEQ, COMP EDIT hold, QUANT 1/8, FX lock release ---- */
        {
            f32 tm[SQ_TRACKS], cgr = 0.0f;
            int32_t out_hi[64], out_lo[64];
            double e_hi = 0.0, e_lo = 0.0;
            int j;

            /* 1. Live keyboard obeys active track Mixer LEVEL, drives VU meter, and survives sq_stop() */
            fresh();
            sq_post(SQ_TRACK_SET, 0, SQT_LEVEL, 100); go(30);
            h1_key(W[0], 1);
            for (j = 0; j < 20; j++) {
                int k;
                h1_render(out_hi, 32);
                for (k = 0; k < 64; k++) e_hi += (double)out_hi[k] * out_hi[k];
            }
            eng_mix_meters(tm, &cgr);
            CHECK(tm[0] > 0.01f, "live keyboard playing drives Track 1 Mixer VU meter");
            sq_stop();
            CHECK(h1_voices_active() > 0, "sq_stop() does not cut held live keyboard voice");
            h1_key(W[0], 0); go(120);

            sq_post(SQ_TRACK_SET, 0, SQT_LEVEL, 20); go(30);
            h1_key(W[0], 1);
            for (j = 0; j < 20; j++) {
                int k;
                h1_render(out_lo, 32);
                for (k = 0; k < 64; k++) e_lo += (double)out_lo[k] * out_lo[k];
            }
            h1_key(W[0], 0); go(60);
            CHECK(e_lo < e_hi * 0.25, "live keyboard playing obeys Track 1 Mixer LEVEL");

            /* 2. REC LED off in idle PM_GRID; 2x SEQ while REC ARMED disarms so keys toggle steps */
            fresh();
            tap(H1_BTN_REC);
            CHECK(info().live == 2, "REC ARMED before 2x SEQ");
            grid();
            CHECK(info().live == 0 && !(h1_button_leds() >> H1_BTN_REC & 1u), "2x SEQ disarms REC ARMED and REC LED is off in idle Grid");
            press(W[2]);
            CHECK(sq_step_used(0, 2) && !info().playing, "white key toggles step in Grid after disarm");

            /* 3. Holding EDIT > 350ms on Mixer COMP does NOT wipe solos/mutes on release */
            h1_button(H1_BTN_GLO, 1); go(650); h1_button(H1_BTN_GLO, 0); go(30);
            press(W[0]); go(30);
            CHECK((sq_pattern()->trk[0].mute & 1) != 0, "T1 muted in Mixer");
            press(BK[3]); go(30);
            h1_button(H1_BTN_EDIT, 1); go(420); h1_button(H1_BTN_EDIT, 0); go(30);
            CHECK((sq_pattern()->trk[0].mute & 1) != 0, "holding EDIT > 350ms on COMP preserves mutes");
            tap(H1_BTN_HOME); go(30);

            /* 4. QUANT = 1/8 snaps live-recorded hit to even step */
            fresh();
            st.seq[3] = 2; /* QUANT 1/8 */
            h1_button(H1_BTN_REC, 1); go(20); h1_button(H1_BTN_PLAY, 1); go(20);
            h1_button(H1_BTN_PLAY, 0); h1_button(H1_BTN_REC, 0);
            go(140); /* ~step 1.05 at 112 BPM -> should quantize to step 2 (even), not step 1 */
            key(W[0], 1); go(40); key(W[0], 0); go(40);
            tap(H1_BTN_REC); stop();
            CHECK(!sq_step_used(0, 1) && (sq_step_used(0, 0) || sq_step_used(0, 2)), "QUANT 1/8 snaps to even steps");

            /* 5. FX P-lock releases after step gate ends */
            fresh();
            grid();
            press(W[0]);
            sq_post(SQ_SET_LOCK, 0, SQP_ECHO, 88); go(30);
            tap(H1_BTN_PLAY);
            go(40);
            {
                uint8_t fx_now[4];
                sq_fx(fx_now);
                CHECK(fx_now[0] == 88, "FX P-lock applies during step 1");
                go(300); /* past step 1 gate */
                sq_fx(fx_now);
                CHECK(fx_now[0] == sq_pattern()->fx[0], "FX P-lock releases after step gate ends");
            }
            stop();

            /* 6. Live Punch-In Master FX: hold FX + white key shows FX preset name and doesn't open PG_FX */
            fresh();
            h1_button(H1_BTN_FX, 1); go(30);
            h1_key(W[4], 1); go(60);
            CHECK(!strcmp(h1_toast_now(), "FX: TAPE STOP"), "FX + W5 shows FX: TAPE STOP on screen");
            CHECK((h1_key_leds() >> W[4] & 1u) != 0, "FX + W5 lights active punch-in white key LED");
            h1_key(W[15], 1); go(60);
            CHECK(!strcmp(h1_toast_now(), "FX: WASH"), "FX + W16 shows FX: WASH on screen");
            h1_key(W[15], 0); go(30);
            CHECK(!strcmp(h1_toast_now(), "FX: TAPE STOP"), "releasing W16 restores still-held FX: TAPE STOP name");
            h1_key(W[4], 0);
            h1_button(H1_BTN_FX, 0); go(30);
            CHECK(h1_page() == 0, "releasing FX after punch-in does not open PG_FX");

            /* 7. SEQ + BK5 (FILL) works in PM_PLAY; HOLD SEQ while holding a trig does NOT wipe track */
            fresh();
            h1_button(H1_BTN_SEQ, 1); go(20); key(BK[SF_FILL], 1); go(30);
            CHECK(info().fill == 1 && !strcmp(h1_toast_now(), "FILL"), "SEQ + BK5 activates FILL in PM_PLAY");
            key(BK[SF_FILL], 0); h1_button(H1_BTN_SEQ, 0); go(30);
            grid();
            press(W[0]);
            h1_key(W[0], 1); go(40);
            h1_button(H1_BTN_SEQ, 1); go(950); h1_button(H1_BTN_SEQ, 0);
            h1_key(W[0], 0); go(30);
            CHECK(sq_step_used(0, 0), "HOLD SEQ while holding a step does NOT wipe the track");

            /* 8. Hands-free latched Synth Step Seq: tap latches, SELECT sweeps 8 pages, K1-K4 P-lock without holding key */
            fresh();
            h1_control_set(H1_ENC_PRESET, 1); go(60); /* melodic synth on T1 */
            grid();
            press(W[2]); go(30);                      /* place & latch step 3 */
            {
                const char *nm = 0, *tx = 0;
                h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
                CHECK(!strcmp(nm, "STEP PAGE") && !strcmp(tx, "SYN FX"), "tap empty synth step latches it on SYN FX page");
                enc(H1_ENC_SELECT, 1); enc(H1_ENC_SELECT, 1); enc(H1_ENC_SELECT, 1); /* SYNTH -> TRIG1 -> TRIG2 -> ENV */
                h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
                CHECK(!strcmp(tx, "ENV"), "SELECT sweeps latched synth step to ENV page");
                enc(H1_ENC_K1, 5);                    /* P-lock ATTACK hands-free without holding W[2] */
                CHECK(sq_lock_get(0, 2, SQP_ATK) >= 0, "K1 P-locks ENV ATTACK on latched step hands-free");
                press(BK[1]); go(30);
                h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
                CHECK(!strcmp(tx, "TRIG 1"), "BK2 jumps latched synth step directly to TRIG 1");
                press(W[2]); go(30);
                CHECK(!sq_step_used(0, 2), "second tap on already-latched synth step deletes it");
            }

            /* 9. Turning PRESETS switches isolated tracks (T1->T2) with ZERO step carry-over; EDIT+PRESETS swaps track instrument */
            fresh();
            grid();                                   /* T1 -> Step Seq */
            press(W[0]); go(30);                      /* place step 1 on T1 */
            CHECK(sq_step_used(0, 0) && !sq_step_used(1, 0), "T1 has step 1, T2 is empty");
            enc(H1_ENC_PRESET, 1); go(60);            /* turn PRESETS -> switches to Track 2 (LAVA) */
            CHECK(info().sel == 1 && !sq_step_used(1, 0) && sq_step_used(0, 0),
                  "turning PRESETS switches to T2 with zero step carry-over while keeping T1 intact");
            {
                int before = st.inst;
                h1_button(H1_BTN_EDIT, 1); go(20); enc(H1_ENC_PRESET, 1); h1_button(H1_BTN_EDIT, 0); go(60);
                CHECK(info().sel == 1 && st.inst != before, "EDIT + PRESETS swaps current track's instrument");
            }

            /* 10. Drum Latched P-Lock: W adds -> W opens latched P-Lock -> BK1..7 latch page on release -> K1..4 lock -> EDIT exits */
            h1_init(44100); sq_enter(); go(200);      /* T1 = BONK (drum track) */
            tap(H1_BTN_SEQ); go(30);                  /* single-tap SEQ -> Drum Grid */
            press(W[4]); go(30);                      /* add Kick on step 5 (stays in Drum Grid) */
            {
                const char *nm = 0, *tx = 0;
                h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
                CHECK(!strcmp(nm, "DRUM") && (sq_drum_bits(sq_step(0, 4)) & 1), "tap empty drum step adds hit and stays in Drum Grid");
                press(W[4]); go(30);                  /* press entered step 5 -> opens Latched P-Lock Menu */
                h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
                CHECK(!strcmp(nm, "STEP PAGE") && !strcmp(tx, "SYN FX"), "pressing entered drum step opens Latched P-Lock Menu");
                press(BK[3]); go(30);                 /* BK4 = ENV -> stays latched on release */
                h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
                CHECK(!strcmp(tx, "ENV"), "black key selects ENV P-lock page and remains latched on release");
                enc(H1_ENC_K1, 5);
                CHECK(sq_lock_get(0, 4, SQP_ATK) >= 0, "K1 sets ENV ATTACK P-lock hands-free in Drum P-Lock Menu");
                tap(H1_BTN_EDIT); go(30);             /* tap EDIT exits P-Lock Menu back to Drum Grid */
                h1_control(H1_ENC_SELECT, 0, 0, &nm, &tx);
                CHECK(!strcmp(nm, "DRUM"), "tap EDIT exits Drum P-Lock Menu back to Drum Grid");
                press(W[4]); go(30);                  /* re-open P-Lock, then BK11 clears step & exits */
                press(BK[10]); go(30);
                CHECK(!(sq_drum_bits(sq_step(0, 4)) & 1), "BK11 clears drum step and exits P-Lock Menu");
            }
        }
    }

    printf("step3: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
