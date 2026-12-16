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

int main(void)
{
    tempo();
    return 0;
}
