/* Gate: voice pools. 8 synth notes (PIP) + 6 drum notes (BONK) all sound at once, in their own slots; a 9th synth
 * note or a 7th drum note steals only inside its own pool. */
#include "gate_common.h"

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
    return 0;
}
