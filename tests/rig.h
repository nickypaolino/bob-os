#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/reverb.h"
#define FS 44117.647
static const char*const MN[8]={"OFF","TAPE","PP","MLT","ANLG","OTAP","LOFI","REV"};
static double g_out[2][CTRL];
static double saw(double f,double t){double p=f*t;return 2*(p-floor(p))-1;}
/* one block; in: amplitude of a chord (C3 Eb3 G3 saws, decaying) */
static int blk(int mode,int fr,int k0,int k1,int k2,int k3,const float*in){ int k,c; f32 l[CTRL]={0},r[CTRL]={0};
  c=fx_echo_ready(mode,fr,k0,k1,k2,k3,120.f); if(c) fx_echo_job();
  fx_echo_open(); if(in){ for(k=0;k<CTRL;k++){echo_in_l[k]=in[k];echo_in_r[k]=in[k];} echo_fed=1; }
  if(c) fx_echo_mix(l,r); for(k=0;k<CTRL;k++){g_out[0][k]=l[k];g_out[1][k]=r[k];} return c; }
static void chord(float*b,long n0,double amp,double dec){ int k; for(k=0;k<CTRL;k++){ double t=(n0+k)/FS; double e=amp*exp(-t/dec)*(t<.002?t/.002:1); b[k]=(float)(e*(saw(130.8,t)+saw(155.6,t)+saw(196,t))/3);} }
void fx_init(f32 sr);
