#include "drum_host.h"
static track_t *T;
int ref_find(const char *n){int m;for(m=0;m<NMODELS;m++)if(!strcmp(N_MODEL[m],n))return m;return -1;}
void ref_init(int m){host_init_live();dblock=0;dvage=0;T=&trk[0];drum_set_model(T,m);dvage=0;T->dtail=0;}
void ref_set(int i,int v){T->p[P_E0+i]=(int16_t)v;}
int ref_get(int i){return T->p[P_E0+i];}
void ref_min(int i,int*lo,int*hi){*lo=DMODELS[T->model].edit[i].min;*hi=DMODELS[T->model].edit[i].max;}
void ref_hit(int vel,int nt){drum_play(T,(uint32_t)vel,nt);}
void ref_render(int32_t*b,int n){drum_block_begin();track_render(T,b,(uint32_t)n);}
