/* Gate: the small sequencer defects of docs/rebuild/REVIEW_OPUS.md section 1 (D2, D3, D5, D8, D10).
 * Each check starts from h1_init. */
#include "gate_common.h"
#include "../../core/seq.h"

static void frames(uint32_t n)                   /* sound, no panel */
{
    gate_render(NULL, NULL, n);
}

static int gated(int note)
{
    int i, n = 0;
    for (i = 0; i < NVOICE; i++)
        n += voices[i].stage && voices[i].gate && voices[i].note == note;
    return n;
}

/* D2: the sequencer runs at the device TEMPO, gate lengths with it */
static void tempo(void)
{
    SeqPat *p;
    SeqStep *s;
    uint32_t tick;
    int held, gone;
    h1_init(SRATE);
    st.glo[0] = 60;
    p = seq_edit_pat(0);
    s = seq_step_get_mut(p, 3, 0);
    s->flags = SQF_NOTE; s->d.notes[0] = 61; s->len = 4;   /* one step: 250 ms at 60 BPM */
    seq_commit_pat(0);
    seq_play(1);
    frames(SRATE * 18 / 100);
    held = gated(60);
    frames(SRATE * 14 / 100);
    gone = !gated(60);
    frames(SRATE - SRATE * 32 / 100);
    tick = seq_master_tick();                              /* 96 a second at 60 BPM */
    seq_play(0);
    gate_result(tick >= 95 && tick <= 98, "quick", "clock_follows_tempo", "ticks_in_1s_at_60bpm", tick);
    gate_result(held && gone, "quick", "gate_follows_tempo", "wrong", !held + !gone);
}

/* D3: every track plays its own full length, and a chain moves on after the longest one */
static uint32_t fired[SQ_NPAT][SQ_NTRK], first_b;
static uint64_t fired_steps[SQ_NTRK];
static void on_fire(const SeqFire *ev, void *ctx)
{
    (void)ctx;
    fired[ev->pat][ev->trk]++;
    fired_steps[ev->trk] |= 1ull << ev->step;
    if (ev->pat == 1 && !first_b) first_b = ev->master_tick;
}

static void put(uint8_t pat, int trk, int len, int spd, int step)
{
    SeqPat *p = seq_edit_pat(pat);
    SeqStep *s = seq_step_get_mut(p, (uint8_t)trk, (uint8_t)step);
    p->trk[trk].len = (uint8_t)len;
    p->trk[trk].speed = (uint8_t)spd;
    s->flags = SQF_NOTE; s->d.lane_mask = 1;
    seq_commit_pat(pat);
}

static void lengths(void)
{
    SeqChain *ch;
    int i;
    h1_init(SRATE);
    put(0, 0, 32, SQ_SPD_1, 16);
    for (i = 0; i < 16; i += 4) put(0, 1, 16, SQ_SPD_1_2, i);
    seq_play(1);
    seq_step_ticks(32 * 24, on_fire, NULL);
    seq_play(0);
    gate_result(fired[0][0] == 1, "quick", "len_32_plays_page_2", "missed", fired[0][0] != 1);
    gate_result(fired_steps[1] == 0x1111u && fired[0][1] == 4, "quick", "half_speed_plays_all_16", "steps_missed", __builtin_popcountll(0x1111u & ~fired_steps[1]));

    h1_init(SRATE);                                  /* A (32 steps long) then B */
    ch = seq_chain_work();
    seq_chain_clear(ch, 0);
    seq_chain_push(ch, 0);
    seq_chain_push(ch, 1);
    seq_chain_commit();
    put(0, 0, 32, SQ_SPD_1, 0);
    put(1, 0, 16, SQ_SPD_1, 0);
    memset(fired, 0, sizeof fired);
    first_b = 0;
    seq_play(1);
    seq_step_ticks(32 * 24 + 16 * 24, on_fire, NULL);
    seq_play(0);
    gate_result(first_b == 32 * 24, "quick", "chain_waits_for_the_longest_track", "b_starts_at_tick", first_b);
}

/* D5: EDIT held + a step key keeps the note on the step; only an empty step becomes lock-only */
static void panel(int frames_n)                  /* sound and frames, so that the panel is read */
{
    static uint32_t ms = 5000;
    static int32_t out[512];
    int i;
    for (i = 0; i < frames_n; i++) {
        h1_render(out, 256);
        h1_frame(ms += 17);
    }
}
static void press(int b) { h1_button(b, 1); panel(3); }
static void rel(int b) { h1_button(b, 0); panel(3); }
static void tap_b(int b) { press(b); rel(b); }
static void key_tap(int k) { h1_key(k, 1); panel(3); h1_key(k, 0); panel(3); }
static void enter_seq(void) { press(H1_BTN_SEL); tap_b(H1_BTN_SEQ); rel(H1_BTN_SEL); }

static void edit_hold(void)
{
    const SeqStep *a, *b;
    int kept, locked;
    h1_init(SRATE);
    panel(50);
    enter_seq();
    key_tap(0);                                   /* step 1: the kick */
    press(H1_BTN_EDIT);
    key_tap(0);
    rel(H1_BTN_EDIT);
    a = seq_step_get(seq_live_pat(0), 0, 0);
    kept = a && (a->flags & SQF_NOTE) && (a->d.lane_mask & 1u);
    tap_b(H1_BTN_HOME);
    enter_seq();
    press(H1_BTN_EDIT);
    key_tap(2);                                   /* step 2, empty */
    rel(H1_BTN_EDIT);
    b = seq_step_get(seq_live_pat(0), 0, 1);
    locked = b && b->flags == SQF_LOCK;
    gate_result(kept, "quick", "edit_hold_keeps_the_note", "lost", !kept);
    gate_result(locked, "quick", "edit_hold_locks_an_empty_step", "wrong", !locked);
}

int main(void)
{
    tempo();
    lengths();
    edit_hold();
    return 0;
}
