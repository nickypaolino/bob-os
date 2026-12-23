#include "engine/engine.h"
#include <string.h>
extern const gb_engine gb_eng_drum;
static gb_voice v; static gb_patch p; static gb_mod m; static int DE,on;
void ref_init(void){DE=0;while(gb_engines[DE]!=&gb_eng_drum)DE++;gb_tables_init();memset(&v,0,sizeof v);on=0;}
void ref_hit(int lane,int tune,int dec,int drv,float vel,uint32_t seed){memset(&p,0,sizeof p);gb_patch_default(&p,DE);gb_patch_set(&p,SP_E0,2+GB_KIT_SAMPLED);gb_patch_set(&p,SP_E0+1,tune);gb_patch_set(&p,SP_E0+2,dec);gb_patch_set(&p,SP_E0+3,drv);v.eng=DE;v.note=(uint8_t)(48+lane);v.vel=vel;v.seed=seed;gb_eng_drum.start(&v,&p,1);on=1;}
void ref_render(float*o,int n){if(on)on=gb_eng_drum.render(&v,&p,&m,o);else memset(o,0,n*4);}
