#include <stdio.h>
#include "engine_host.h"
void ref_micro(int type,const int*k,uint32_t seed){static int up;if(!up){engine_init();up=1;}memset(&mi[0],0,sizeof mi[0]);mi[0].type=type+1;mi[0].len=k[0];mi[0].col=k[1];mi[0].jit=k[2];mi[0].rev=k[3];mi[0].tens=k[4];mi[0].rng=seed;}
void ref_mhit(int vel,uint32_t inc){vc[0].osc.inc=inc;mi_trigger(0,vel);}
void ref_mblock(int16_t*b){mi_block(0,&vc[0],b);}
uint32_t ref_exp(int y){return exp2_q16(y);}
void ref_cym(const int*k){int i;int32_t w[2*BLOCK];voice_t*v=&vc[V_CYM];engine_init();kit_factory_load(60);
 for(i=0;i<20;i++)engine_block(w);
 if(k){par_set(PAR_VELOD5,k[0]);par_set(PAR_MOD_OSC_GAIN1_CYM,k[1]);par_set(PAR_MOD_OSC_GAIN2_CYM,k[2]);par_set(PAR_FILTER_FREQ_5,k[3]);}
 for(i=0;i<20;i++)engine_block(w);
 for(i=0;i<NVOICE;i++)lfo_mod[i].amount=lfo2_mod[i].amount=0;
 {static const int D[4]={74,94,88,93};const int*q=k?k:D;snd_apply(PAR_VELOD5,q[0],q16_of(q[0]),0);snd_apply(PAR_MOD_OSC_GAIN1_CYM,q[1],q16_of(q[1]),0);snd_apply(PAR_MOD_OSC_GAIN2_CYM,q[2],q16_of(q[2]),0);}
 v->flt.fval=k?q16_of(k[3]):q16_of(93);v->flt.dirty=1;               /* (the kit's LFO on the cutoff left out) */
 v->flt.s1=v->flt.s2=0;v->aeg.value=0;v->aeg.state=EG_STOPPED;}
void ref_chit(int vel,int note){voice_trigger(V_CYM,vel,note);vc[V_CYM].rp=65536;}
void ref_cblock(int16_t*b){voice_async(V_CYM);metal_block(&vc[V_CYM],b,32768);}
void ref_cdump(void){voice_t*v=&vc[V_CYM];printf("REF osc %x inc %u ni %u mf %x mod %x %u mf %x mod2 %x %u mf %x fm %d %d vol %d velo %d gain %d aeg %d st %d atk %u dec %u k %d ik %d flt f %u q %d dr %d s %d %d g %d R %d dk %d trw %d vol %d pmod %u sh %d\n",v->osc.phase,v->osc.inc,v->osc.note_inc,v->osc.midi_freq,v->mod.phase,v->mod.inc,v->mod.midi_freq,v->mod2.phase,v->mod2.inc,v->mod2.midi_freq,v->fm1,v->fm2,v->vol,v->velo,v->gain,v->aeg.value,v->aeg.state,v->aeg.atk,v->aeg.dec,v->aeg.k,v->aeg.ik,v->flt.fval,v->flt.q,v->flt.drive,v->flt.s1,v->flt.s2,v->flt.g,v->flt.R,v->dk,v->tr.wave,v->tr.vol,v->pmod,v->shape);}
