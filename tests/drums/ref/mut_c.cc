#include <cstring>
#include <cstdint>
#define private public
#include "braids/digital_oscillator.h"
#include "braids/envelope.h"
#undef private
using namespace braids;
static DigitalOscillator d; static Envelope ev; static uint16_t gain_lp; static int TM,CO,PI,DE;
extern "C" void ref_cyinit(void){memset((void*)&d,0,sizeof d);memset((void*)&ev,0,sizeof ev);d.Init();int sh=0;while(DigitalOscillator::fn_table_[sh]!=&DigitalOscillator::RenderCymbal)sh++;d.shape_=d.previous_shape_=(DigitalOscillatorShape)sh;ev.Init();ev.segment_=2;gain_lp=0;}
extern "C" void ref_cyset(int p,int t,int c,int de){PI=p;TM=t;CO=c;DE=de;d.pitch_=0;}
extern "C" void ref_cy(int trig,int16_t*o){ /* braids.cc RenderBlock's lines */
  uint8_t sync[24]={0}; ev.Update(0,DE); uint32_t ad_value=ev.Render(); d.set_parameters(TM,CO); d.set_pitch(PI);
  if(trig){d.Strike();ev.Trigger(ENV_SEGMENT_ATTACK);} d.set_pitch(PI); d.Render(sync,o,24); int32_t gain=ad_value;
  for(int i=0;i<24;i++){int16_t s=o[i]*gain_lp>>16;gain_lp+=(gain-gain_lp)>>4;o[i]=s;}}
