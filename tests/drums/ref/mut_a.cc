#include <cstring>
#include <cstdint>
#include <new>
#define private public
#include "plaits/dsp/engine/bass_drum_engine.h"
#include "plaits/dsp/engine/snare_drum_engine.h"
#include "plaits/dsp/engine/hi_hat_engine.h"
#include "plaits/dsp/engine/modal_engine.h"
#include "peaks/drums/fm_drum.h"
#undef private
#include "stmlib/utils/random.h"
using namespace plaits;
static BassDrumEngine bd; static SnareDrumEngine sd; static HiHatEngine hh; static ModalEngine mo; static peaks::FmDrum fd;
static char ram[65536]; static Engine* E[4]={&bd,&sd,&hh,&mo};
extern "C" void ref_init(int e,float harm,uint32_t seed){
  if(e<4){ switch(e){case 0:memset((void*)&bd,0,sizeof bd);new(&bd)BassDrumEngine;break;case 1:memset((void*)&sd,0,sizeof sd);new(&sd)SnareDrumEngine;break;case 2:memset((void*)&hh,0,sizeof hh);new(&hh)HiHatEngine;break;default:memset((void*)&mo,0,sizeof mo);new(&mo)ModalEngine;}
    stmlib::BufferAllocator al(ram,65536);E[e]->Init(&al);E[e]->Reset();if(e==3)mo.harmonics_lp_=harm;}
  else{memset((void*)&fd,0,sizeof fd);fd.Init();fd.aux_envelope_phase_=0xffffffff;}
  stmlib::Random::Seed(seed);}
extern "C" void ref_run(int e,int trig,float note,float h,float t,float m,float acc,float*o,float*a,int n){
  EngineParameters p;p.trigger=trig?TRIGGER_RISING_EDGE:TRIGGER_LOW;p.note=note;p.harmonics=h;p.timbre=t;p.morph=m;p.accent=acc;bool en=false;E[e]->Render(p,o,a,n,&en);}
extern "C" void ref_fmset(int f,int fm,int d,int n){uint16_t p[4]={(uint16_t)f,(uint16_t)fm,(uint16_t)d,(uint16_t)n};fd.Configure(p,peaks::CONTROL_MODE_FULL);}
extern "C" void ref_fm(int trig,int16_t*o,int n){peaks::GateFlags g[64];for(int i=0;i<n;i++)g[i]=peaks::GATE_FLAG_LOW;if(trig)g[0]=peaks::GATE_FLAG_RISING;fd.Process(g,o,n);}
