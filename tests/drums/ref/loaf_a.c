#include <string.h>
#include "kick.h"
#include "perc.h"
static int16_t rb[4096]; static kick_t K; static int8_t Y[KS_N]; static perc_t T; static uint8_t X[PX_N], B[PL_N]; static int V;
void ref_k(int pre,const int8_t*syn,float glide){memset(rb,0,sizeof rb);kick_init();kick_rumble_buf(rb,4096);kick_defaults(&K);kick_preset(&K,pre);memcpy(Y,syn,KS_N);kick_set_synth(Y);kick_set(&K);kick_set_bass(glide,0,0,0);}
void ref_kp(int id,float p){if(id<16){kick_layer_t*l=&K.l[id>>2];p*=.001f;if((id&3)==0)l->level=p;else if((id&3)==1)l->pitch=p;else if((id&3)==2)l->decay=p;else l->tone=p;}else if(id==16)K.intensity=p*.001f;else if(id==17)KICK_TERROR(&K)=(uint8_t)p;else Y[id-20]=(int8_t)p;kick_set_synth(Y);kick_set(&K);}
void ref_kr(float*o,int n,int hit,const float*pm){uint16_t a=0;kick_pitches(pm);kick_render(o,n,&a,hit);}
void ref_p(int v,int pre,const uint8_t*x,const uint8_t*l){V=v;perc_init();perc_defaults(&T);perc_preset(&T.v[v],v,pre);memcpy(X,x,PX_N);memcpy(B,l,PL_N);perc_set_x(v,X);perc_set_lab(v,B);perc_set(&T);}
void ref_pp(int id,float p){if(id<6)(&T.v[V].level)[id]=p*.001f;else if(id<20)X[id-10]=(uint8_t)p;else B[id-20]=(uint8_t)(int8_t)p;perc_set_x(V,X);perc_set_lab(V,B);perc_set(&T);}
void ref_pr(float*o,int n,int hit){uint16_t a=0;uint8_t w=1u<<V;perc_render(o,n,&a,&w,hit);}
