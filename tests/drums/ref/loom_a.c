#define PLAT_HOST 1
#include <string.h>
#include "drumline.c"
static uint8_t P[8192]; static dvoice_t V; static drumline_t D;
void ref_init(int model,uint32_t seed){int i;memset(P,0,sizeof P);memset(&V,0,sizeof V);memset(&D,0,sizeof D);D.par=P;P[TP_DRUM(0,DP_MODEL)]=model?DM_CLANG:DM_TAMB;P[TP_R]=64;P[TP_DRUM(0,DP_DECAY)]=127;V.rng=seed;}
void ref_set(const uint8_t*k,const uint8_t*k2){int i;for(i=0;i<4;i++){P[TP_DRUM(0,DP_K1+i)]=k[i];P[TP_DRUMX(0,i)]=k2[i];}}
void ref_hit(int vel,int semi){start(&D,&V,0,vel,semi,0,1);}
int ref_render(float*o){if(!V.on){memset(o,0,128);return 0;}render_voice(&V,0,0,-1,0,o,32);return V.on;}
