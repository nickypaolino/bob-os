/* (core/ as it was at 628148b: run.sh) */
#include "fx.c"
f32 sin_tab[SIN_N + 1];
uint8_t *eng_master_fx(void) { return 0; }
void rf_init(void)
{
    int i;
    for (i = 0; i <= SIN_N; i++) sin_tab[i] = sin_turns((f32)i / (f32)SIN_N);
    fx_init(H1_SR_HZ);
}
void rf_run(const float *in, int knob, float *l, float *r)
{
    InstParams ip;
    int i;
    for (i = 0; i < 4; i++) ip.fx[i] = 0;
    ip.fx[2] = (uint8_t)knob;
    ip.fx[3] = 50;                       /* TONE in the middle */
    for (i = 0; i < CTRL; i++) l[i] = r[i] = 0.0f;
    fx_set_sends(0, 0, in, in);
    fx_block(l, r, &ip, 120.0f);
}
