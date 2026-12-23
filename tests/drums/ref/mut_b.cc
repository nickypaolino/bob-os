#include <cstring>
#include <cstdint>
#include <new>
#include "plaits/dsp/engine/engine.h"
#include <algorithm>
#include "stmlib/dsp/filter.h"
#include "plaits/dsp/drums/analog_bass_drum.h"
#include "plaits/dsp/drums/synthetic_bass_drum.h"
#include "plaits/dsp/drums/analog_snare_drum.h"
#include "plaits/dsp/drums/synthetic_snare_drum.h"
#include "plaits/dsp/drums/hi_hat.h"
using namespace plaits; using namespace std;
static SyntheticBassDrum sb;static AnalogSnareDrum as;static SyntheticSnareDrum ss;static HiHat<SquareNoise,SwingVCA,true,false>h1;static HiHat<RingModNoise,LinearVCA,false,true>h2;static float t1[64],t2[64];
extern "C" void refb_init(int s,uint32_t seed){memset((void*)&sb,0,sizeof sb);memset((void*)&as,0,sizeof as);memset((void*)&ss,0,sizeof ss);memset((void*)&h1,0,sizeof h1);memset((void*)&h2,0,sizeof h2);sb.Init();as.Init();ss.Init();h1.Init();h2.Init();stmlib::Random::Seed(seed);}
extern "C" void refb_run(int s,int trig,float note,float h,float t,float m,float a,float*o,int n){float f0=NoteToFrequency(note);
 switch(s){case 1:sb.Render(false,trig,a,f0,t,m,0.4f-0.25f*m*m,min(h*2.0f,1.0f),max(h*2.0f-1.0f,0.0f),o,n);break;
 case 2:as.Render(false,trig,a,f0,t,m,h,o,n);break;case 3:ss.Render(false,trig,a,f0,t,m,h,o,n);break;
 case 4:h1.Render(false,trig,a,f0,t,m,h,t1,t2,o,n);break;case 5:h2.Render(false,trig,a,f0,t,m,h,t1,t2,o,n);break;}}
