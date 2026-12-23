/* KR-106's untouched oscillator and voice differences (its commented DC line in: run.sh) */
#include <cstdint>
#include <cmath>
#include "KR106Osc_dc.h"
static kr106::Oscillators o;
extern "C" void refk_init() { o = kr106::Oscillators(); o.mSwitchRamp = 1.f - expf(-1.f / (0.00145f * 44100.f)); o.mPulseInvert = true;
    o.mSawAmp = kr106::kSawAmpJ106; o.mPulseAmp = kr106::kPulseAmpJ106; o.mSubAmp = kr106::kSubAmpJ106; }
extern "C" float refk_run(float cps, float pw, int s, int p, int b, float l) { bool y = false; return o.Process(cps, pw, s, p, b, l, 0.f, y); }
extern "C" float refk_ramp() { return o.mSwitchRamp; }
/* InitVariance, its lines */
extern "C" void refk_var(int voiceIndex, float *q) {
#include "KR106Var.inc"
}
