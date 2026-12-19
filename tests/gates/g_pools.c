/* Gate: voice pools. 8 synth notes (PIP) + 6 drum notes (BONK) all sound at once, in their own slots; a 9th synth
 * note or a 7th drum note steals only inside its own pool. */
#include "gate_common.h"
#include "../../core/seq.h"

static int count(int lo, int hi, int inst)
{
    int i, n = 0;
    for (i = lo; i < hi; i++)
        if (voices[i].stage && PART_INST(voices[i].part) == inst) n++;
    return n;
}

int main(void)
{
    static float L[2048], R[2048];
    int pip = 5, bonk = 6, k, i;
    for (i = 0; i < NINST; i++) {
        if (!strcmp(inst_name(i), "PIP")) pip = i;
        if (!strcmp(inst_name(i), "BONK")) bonk = i;
    }
    gate_select(pip, 0);
    for (k = 0; k < 8; k++) h1_midi(0x90, (uint8_t)(48 + k), 100);
    gate_render(L, R, 64);
    h1_control_set(H1_ENC_PRESET, bonk);
    for (k = 0; k < 6; k++) h1_midi(0x90, (uint8_t)(36 + k), 100);
    gate_render(L, R, 64);
    gate_result(count(0, NSYN, pip) == 8, "pools", "8_synth_voices_in_synth_pool", "sounding", count(0, NSYN, pip));
    gate_result(count(NSYN, NVOICE, bonk) == 6, "pools", "6_drum_voices_in_drum_pool", "sounding", count(NSYN, NVOICE, bonk));
    gate_result(count(0, NSYN, bonk) == 0 && count(NSYN, NVOICE, pip) == 0, "pools", "no_cross_pool_slots", "strays",
                count(0, NSYN, bonk) + count(NSYN, NVOICE, pip));
    h1_midi(0x90, 60, 100);                      /* a 7th drum note: steals a drum, not a synth */
    gate_render(L, R, 64);
    gate_result(count(0, NSYN, pip) == 8 && count(NSYN, NVOICE, bonk) == 6, "pools", "7th_drum_steals_drum", "synth_held", count(0, NSYN, pip));
    h1_control_set(H1_ENC_PRESET, pip);
    h1_midi(0x90, 90, 100);                      /* a 9th synth note: steals a synth, not a drum */
    gate_render(L, R, 64);
    gate_result(count(0, NSYN, pip) == 8 && count(NSYN, NVOICE, bonk) == 6, "pools", "9th_synth_steals_synth", "drum_held", count(NSYN, NVOICE, bonk));

    /* Drum steal priority: BD (lane 0) on sequencer track is protected even when oldest and 6-slot drum pool overflows */
    {
        SeqPat *pat;
        SeqStep *s;
        int has_bd = 0;
        h1_init(44100);
        seq_init();
        pat = seq_edit_pat(0);
        pat->trk[0].len = 16;
        /* Step 0: BD (oldest) + 5 other lanes = 6/6 full */
        s = seq_step_get_mut(pat, 0, 0); s->flags = SQF_NOTE; s->d.lane_mask = (1u<<0)|(1u<<1)|(1u<<2)|(1u<<3)|(1u<<4)|(1u<<6); s->vel = 100; s->len = 4;
        /* Step 1: 2 more distinct lanes (7, 8) overflow 6-slot pool -> must steal non-BD/SD lanes, keeping BD alive */
        s = seq_step_get_mut(pat, 0, 1); s->flags = SQF_NOTE; s->d.lane_mask = (1u<<7)|(1u<<8); s->vel = 100; s->len = 4;
        seq_commit_pat(0);
        seq_play(1);
        for (k = 0; k < 6; k++) gate_render(L, R, 1500);
        for (i = NSYN; i < NVOICE; i++)
            if (voices[i].stage && (voices[i].note % 12) == 0) has_bd = 1;
        seq_play(0);
        gate_result(has_bd == 1, "pools", "bd_protected_on_drum_overflow", "has_bd", has_bd);
    }

    /* Fair per-track synth stealing: Track 2 (1 voice, oldest) is NOT stolen when Track 3 holds 4 voices */
    {
        SeqPat *pat;
        SeqStep *s;
        int t2_alive = 0, t3_cnt = 0;
        h1_init(44100);
        seq_init();
        pat = seq_edit_pat(0);
        pat->trk[2].len = 16; pat->trk[3].len = 16; pat->trk[4].len = 16; pat->trk[5].len = 16;
        /* Step 0: Track 2 plays 1 long note (oldest!) */
        s = seq_step_get_mut(pat, 2, 0); s->flags = SQF_NOTE; s->d.notes[0] = 61; s->vel = 100; s->len = 16;
        /* Step 1: Track 3 plays 4-note chord + Track 4 plays 3-note chord = 8 voices full */
        s = seq_step_get_mut(pat, 3, 1); s->flags = SQF_NOTE; s->d.notes[0] = 49; s->d.notes[1] = 53; s->d.notes[2] = 56; s->d.notes[3] = 61; s->vel = 100; s->len = 16;
        s = seq_step_get_mut(pat, 4, 1); s->flags = SQF_NOTE; s->d.notes[0] = 65; s->d.notes[1] = 68; s->d.notes[2] = 72; s->vel = 100; s->len = 16;
        /* Step 2: Track 5 plays 1 note -> must steal from Track 3 (4 voices), NOT Track 2's sole voice */
        s = seq_step_get_mut(pat, 5, 2); s->flags = SQF_NOTE; s->d.notes[0] = 75; s->vel = 100; s->len = 16;
        seq_commit_pat(0);
        seq_play(1);
        for (k = 0; k < 10; k++) gate_render(L, R, 1500);
        for (i = 0; i < NSYN; i++) {
            if (!voices[i].stage) continue;
            if (voices[i].trk == (uint8_t)(VT_SEQ | 2)) t2_alive++;
            if (voices[i].trk == (uint8_t)(VT_SEQ | 3)) t3_cnt++;
        }
        seq_play(0);
        gate_result(t2_alive == 1 && t3_cnt == 3, "pools", "fair_per_track_synth_stealing", "t2_alive", t2_alive);

        /* Same-lane sequencer drum choke: repeated CH hits reuse 1 drum slot and never steal BD */
        h1_init(44100);
        seq_init();
        pat = seq_edit_pat(0);
        pat->trk[0].len = 16;
        s = seq_step_get_mut(pat, 0, 0); s->flags = SQF_NOTE; s->d.lane_mask = (1u << 0) | (1u << 6); s->vel = 100; s->len = 2;
        for (k = 1; k < 8; k++) {
            s = seq_step_get_mut(pat, 0, (uint8_t)k);
            s->flags = SQF_NOTE; s->d.lane_mask = (1u << 6); s->vel = 100; s->len = 2;
        }
        seq_commit_pat(0);
        seq_play(1);
        for (k = 0; k < 20; k++) gate_render(L, R, 1500);
        {
            int ch_slots = 0, bd_alive = 0;
            for (i = NSYN; i < NVOICE; i++) {
                if (!voices[i].stage) continue;
                if ((voices[i].note % 12) == 6) ch_slots++;
                if ((voices[i].note % 12) == 0) bd_alive++;
            }
            seq_play(0);
            gate_result(ch_slots == 1 && bd_alive <= 1, "pools", "same_lane_drum_choke_reuses_one_slot", "ch_slots", ch_slots);
        }
    }
    return 0;
}
