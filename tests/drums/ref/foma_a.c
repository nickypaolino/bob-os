#include "drums.c"
#include <string.h>
song_t song; volatile uint16_t hits[TRACKS];
int32_t sine(uint32_t phase) { int32_t x = (int32_t)phase >> 16, ax = x < 0 ? -x : x, y, ay; y = (x * (32768 - ax)) >> 13; ay = y < 0 ? -y : y; y += ((((y * ay) >> 15) - y) * 7373) >> 15; return y > 32767 ? 32767 : y < -32767 ? -32767 : y; }
void ref_set(int a,int b,int c,int d);
void ref_init(int m){memset(dv,0,sizeof dv);memset(&song,0,sizeof song);xr=2463534242u;song.track[0].machine=m;song.track[0].level=127;ref_set(64,64,64,64);}
void ref_set(int a,int b,int c,int d){track_t*t=&song.track[0];t->tune=a;t->decay=b;t->tone=c;t->extra=d;}
void ref_hit(int v,int vel){drum_hit(0,v,vel);}
void ref_render(int32_t*o,int n){memset(o,0,n*4);drums_render(0,o,n);}
const uint8_t *store_data(uint32_t *n){*n=0;return 0;}
int synth_count(void){return 0;}
const char *synth_name(int e){return "";}
const char *synth_label(int e){return "";}
