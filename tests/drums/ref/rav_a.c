#define main ravel_main
#include "host/ravel_host.c"
#undef main
#include "firmware/app/ravel_app.c"
static perc_t V; static strike_t K; static track_t *T; static int isk;
static void z(void){memset(T->exc,0,sizeof T->exc);T->eff[TP_FINE]=0;T->eff[TP_PITCH]=0;}
void ref_p(int m){int s;ravel_start();T=&trk[0];isk=0;rv.tp[0][TP_KIND]=KIND_PERC;rv.tp[0][TP_S0]=m;track_src_defaults(0);for(s=0;s<16;s++)T->eff[TP_S0+s]=rv.tp[0][TP_S0+s];T->eff[TP_VELO]=64;z();memset(&V,0,sizeof V);}
void ref_s(int exc){int s;ravel_start();T=&trk[0];isk=1;rv.tp[0][TP_KIND]=KIND_STRIKE;track_src_defaults(0);for(s=0;s<16;s++)T->eff[TP_S0+s]=rv.tp[0][TP_S0+s];T->eff[TP_S0]=exc;z();memset(&K,0,sizeof K);K.rng=0;}
int ref_get(int i){return (int)T->eff[TP_S0+i];}
void ref_set(int i,float v){T->eff[TP_S0+i]=v;}
void ref_semi(float s){T->eff[TP_PITCH]=s;}
void ref_hit(float vel,uint32_t seed,int fresh){if(isk){if(fresh)K.rng=seed;strike_note_on(&K,60,vel,T->eff);K.gate=0;K.a.stage=AS_CONT;K.a.from=K.a.to=K.a.p=K.a.out=1.f;K.a.u=1.f;K.a.gate=1;K.cfg.sus=1.f;}else perc_note_on(&V,60,vel,T->eff,seed,-1,-1);}
void ref_render(float*o,int n){memset(o,0,n*4);if(isk){if(K.on)strike_render(&K,T,o,n);}else if(V.on)perc_render(&V,T,o,n);}
