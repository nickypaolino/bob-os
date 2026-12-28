/* The hardware test sheet, pressed from start to end without a restart, as Nick will: tests/v08_press.txt has a line a step
 * (docs' sheet_fixes.py writes it together with the sheet's text, and checks that both name the same buttons). A token
 * with "?" must hold; (PLAY) is pressed only if it plays; HP is refused while it plays. */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/reverb.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
f32 fx_sc_gr(void); int fx_test_asleep(void);
static const uint8_t WK[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26}, BK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
static const struct { const char *n; int b; } BT[] = {{"HOME",H1_BTN_HOME},{"SEQ",H1_BTN_SEQ},{"SEL",H1_BTN_SEL},{"FX",H1_BTN_FX},{"GLO",H1_BTN_GLO},{"EDIT",H1_BTN_EDIT},{"PLAY",H1_BTN_PLAY},{"SAVE",H1_BTN_SAVE},{"REC",H1_BTN_REC},{"ARP",H1_BTN_ARP},{"OCT-",H1_BTN_OCTDN},{"OCT+",H1_BTN_OCTUP},{"ENV",H1_BTN_ENV}};
static int spk=1; static double und; static int vol; static int32_t pcm[2*CTRL]; static uint32_t ms; static int frac, fails, nchk, heldmin, st0;
/* the flash, for SONGS */
static uint8_t obj[SQ_STORE_OBJS][SQ_PART_MAX], iob[SQ_PART_MAX]; static int olen[SQ_STORE_OBJS];
static int ord(uint32_t o,void*d,uint32_t m){ if(o>=SQ_STORE_OBJS||olen[o]<=0||(uint32_t)olen[o]>m) return -1; memcpy(d,obj[o],(size_t)olen[o]); return olen[o]; }
static int owr(uint32_t o,const void*s,uint32_t n){ if(o>=SQ_STORE_OBJS||n>SQ_PART_MAX) return -1; memcpy(obj[o],s,n); olen[o]=(int)n; return 0; }
static double go(int t){ double e=0; long n=0; int i; for(;t>0;t--){ if(++ms%16u==0u) { h1_master(vol); h1_frame(ms); h1_song_poll(h1_silent()&&!h1_voices_active()&&!h1_seq_playing()); } for(frac+=44118;frac>=32000;frac-=32000){ h1_render(pcm,CTRL); for(i=0;i<2*CTRL;i++){ double x=pcm[i]/8388608.0; e+=x*x; n++; } } } return 10*log10(e/(double)(n?n:1)+1e-20); }
static int bt(const char*s){ int i; for(i=0;i<(int)(sizeof BT/sizeof*BT);i++) if(!strcmp(s,BT[i].n)) return BT[i].b; printf("?? %s\n",s); exit(2); }
static void btn(int b){ h1_button(b,1); go(60); h1_button(b,0); go(120); }
static void key(int k){ h1_key(k,1); go(60); h1_key(k,0); go(120); }
static const char*txt(int e){ int a=0,b=0,v; const char*n="",*t=""; static char o[24]; v=h1_control(e,&a,&b,&n,&t); if(getenv("KT")) printf("[%d:%s]",v,t); if(t&&*t) return t; snprintf(o,24,"%d",v); return o; }
static int von(int t,int gate){ int i,n=0; for(i=0;i<NVOICE;i++) n+=voices[i].stage&&(int)(voices[i].trk&7u)==t&&(!gate||voices[i].gate); return n; }
static int steps(int p){ return seq_live_pat(p)->step_used; }
static void ck(const char*code,const char*t,int ok,double v){ nchk++; if(!ok){ fails++; printf("FAIL %s %s (%.1f)\n",code,t,v); } }
static int solo(void){ int i,m=0; for(i=0;i<8;i++) m|=seq_live_pat(seq_cur_pat())->trk[i].solo<<i; return m; }
/* the bass band between T1's kicks, dB (tests/v08_nick.c between(): 35..150 Hz sub-rumble pocket) */
static double under(void){ const double kl=1-exp(-6.28318531*150/44118),kh=1-exp(-6.28318531*35/44118); double l1=0,l2=0,h1=0,h2=0,e=0; long k=0; int t,i; for(t=6000;t>0;t--){ if(++ms%16u==0u){h1_master(vol);h1_frame(ms);} for(frac+=44118;frac>=32000;frac-=32000){ h1_render(pcm,CTRL); for(i=0;i<CTRL;i++){ double x=pcm[2*i]/8388608.0,y; l1+=(x-l1)*kl; l2+=(l1-l2)*kl; h1+=(l2-h1)*kh; y=l2-h1; h2+=(y-h2)*kh; y-=h2; if((seq_pat_tick()/SQ_PPQ16)&3){e+=y*y;k++;} } } } return 10*log10(e/(double)(k?k:1)+1e-20); }
int main(int c,char**v){ static char line[2000]; FILE*f=fopen(c>1?v[1]:"tests/v08_press.txt","r"); if(!f) return 2; h1_init(44118); h1_song_io(ord,owr,iob); h1_speaker(1); go(500);
 while(fgets(line,sizeof line,f)){ char*code=strtok(line," \n"),*t; heldmin=99; st0=steps(3);
  while((t=strtok(0," \n"))){ int e; char*p;
   if(*t=='?'){ double l; char*a=strchr(t,':'); int x=a?atoi(a+1):0; if(a)a++;
    if(!strncmp(t,"?play",5)) ck(code,t,seq_playing()&&(*a=='*'||seq_cur_pat()==*a-'A'),seq_playing()*10+seq_cur_pat());
    else if(!strcmp(t,"?stop")) ck(code,t,!seq_playing(),1);
    else if(!strcmp(t,"?saved")) ck(code,t,olen[0]>0||olen[2]>0,0);
    else if(!strcmp(t,"?silent")) { l=go(500); ck(code,t,l<-110,l); }
    else if(!strcmp(t,"?loud")) { l=go(2200); ck(code,t,l>-40,l); }
    else if(!strcmp(t,"?quiet")) { l=go(2200); ck(code,t,l<-47,l); }
    else if(!strncmp(t,"?quietv",7)) ck(code,t,!von(x-1,0),von(x-1,0));
    else if(!strncmp(t,"?only",5)) { int m=0,q; for(;a;a=strchr(a,',')){ if(*a==',')a++; m|=1<<(atoi(a)-1); } for(q=0;q<8;q++) if(!(m>>q&1)) ck(code,t,!von(q,0),q+1); { int on=0; for(q=0;q<8;q++) on|=!seq_trk_silent(seq_live_pat(seq_cur_pat()),q)<<q; ck(code,t,on==m,on); } }
    else if(!strncmp(t,"?shape",6)) ck(code,t,seq_chain_live()->sc[3]==x,seq_chain_live()->sc[3]);
    else if(!strncmp(t,"?mode",5)) ck(code,t,ui_seq_mode()==x,ui_seq_mode());
    else if(!strncmp(t,"?rec",4)) ck(code,t,ui_seq_rec()==x,ui_seq_rec());
    else if(!strncmp(t,"?solos",6)) ck(code,t,solo()==x,solo());
    else if(!strncmp(t,"?gone",5)) { int q,n=0; for(q=0;q<3000;q++){ go(1); n+=von(x-1,1); } ck(code,t,!n,n); }
    else if(!strncmp(t,"?hears",6)) { int q,n=0; for(q=0;q<3000;q++){ go(1); n+=von(x-1,0)>0; } ck(code,t,n>50,n); }
    else if(!strncmp(t,"?lit",4)) ck(code,t,((h1_key_leds()|h1_key_leds_hi()|h1_key_leds_mid())>>BK[x-1]&1u)!=0,x);
    else if(!strncmp(t,"?dark",5)) ck(code,t,!((h1_key_leds()|h1_key_leds_hi()|h1_key_leds_mid())>>BK[x-1]&1u),x);
    else if(!strncmp(t,"?arp",4)) ck(code,t,(st.ip[st.inst].arp[0]!=0)==x,st.ip[st.inst].arp[0]);
    else if(!strcmp(t,"?chrmoff")) ck(code,t,!strcmp(h1_toast_now(),"CHRM OFF"),0);
    else if(!strcmp(t,"?all")) ck(code,t,!solo(),solo());
    else if(!strncmp(t,"?pump",5)) ck(code,t,seq_chain_live()->sc[0]==x,seq_chain_live()->sc[0]);
    else if(!strcmp(t,"?under")) und=under();
    else if(!strncmp(t,"?rumbles:",9)) { l=under(); ck(code,t,l-und>x,l-und); printf("%s RUMBLE adds %.1f dB between the kicks\n",code,l-und); }
    else if(!strncmp(t,"?rumble",7)) ck(code,t,seq_chain_live()->rumble==x,seq_chain_live()->rumble);
    else if(!strncmp(t,"?filter",7)) ck(code,t,mflt_knob[0]==x,mflt_knob[0]);
    else if(!strncmp(t,"?type",5)) ck(code,t,rvb_type==x,rvb_type);
    else if(!strncmp(t,"?sound:",7)) { const SeqTrack*q=&seq_live_pat(ui_seq_pat())->trk[st.active_trk&7]; char nm[32]; int i; snprintf(nm,32,"%s",h1_algo_name(q->inst,q->algo)); for(i=0;nm[i];i++) if(nm[i]==' ') nm[i]='_'; ck(code,t,!strcmp(nm,t+7),q->algo); }
    else if(!strncmp(t,"?knobs:",7)) { const SeqTrack*q=&seq_live_pat(ui_seq_pat())->trk[st.active_trk&7]; char nm[64]; snprintf(nm,64,"%s,%s,%s,%s",h1_src_name(q->inst,q->algo,0),h1_src_name(q->inst,q->algo,1),h1_src_name(q->inst,q->algo,2),h1_src_name(q->inst,q->algo,3)); ck(code,t,!strcmp(nm,t+7),0); }
    else if(!strncmp(t,"?page",5)) ck(code,t,ui_page()==x,ui_page());
    else if(!strcmp(t,"?sends")) { const SeqPat*s=seq_live_pat(seq_cur_pat()); ck(code,t,s->trk[1].rev_send==100&&s->trk[4].rev_send==100&&s->trk[7].rev_send==100,0); }
    else if(!strcmp(t,"?asleep")) ck(code,t,fx_test_asleep(),0);
    else if(!strncmp(t,"?perf",5)) ck(code,t,ui_perf_on()==x&&strncmp(h1_toast_now(),"PERF",4),ui_perf_on());
    else if(!strncmp(t,"?chrm",5)) ck(code,t,ui_seq_chromatic()==x&&!strcmp(h1_toast_now(),"CHRM ON"),ui_seq_chromatic());
    else if(!strncmp(t,"?held",5)) ck(code,t,heldmin==atoi(strchr(a,',')+1),heldmin);
    else if(!strncmp(t,"?steps",6)) ck(code,t,steps(3)==st0,steps(3));
    else if(!strcmp(t,"?open")) ck(code,t,fx_sc_gr()>.95f,fx_sc_gr());
    else { printf("?? %s\n",t); return 2; } continue; }
   if(!strncmp(t,"MUTE:",5)||!strncmp(t,"SOLO:",5)) { h1_button(H1_BTN_EDIT,1); go(60); for(p=t+4;p;p=strchr(p,',')) { p++; h1_key(BK[atoi(p)-1],1); go(*t=='S'?500:60); h1_key(BK[atoi(p)-1],0); go(60); } h1_button(H1_BTN_EDIT,0); go(60); }
   else if(!strncmp(t,"ALGO:",5)) { int n; for(n=0;n<abs(atoi(t+5));n++){ const int was=h1_page()==PG_MIDI?h1_control(H1_ENC_ALGO,0,0,0,0):seq_live_pat(ui_seq_pat())->trk[st.active_trk&7].algo; h1_encoder(H1_ENC_ALGO,t[5]=='-'?-1:1); go(300); ck(code,t,(h1_page()==PG_MIDI?h1_control(H1_ENC_ALGO,0,0,0,0):seq_live_pat(ui_seq_pat())->trk[st.active_trk&7].algo)!=was,was); } }
  else if(!strncmp(t,"PRESET:",7)) { int n; for(n=0;n<abs(atoi(t+7));n++){ h1_encoder(H1_ENC_PRESET,t[7]=='-'?-1:1); go(200); } }
   else if(!strcmp(t,"(PLAY)")){ if(seq_playing()) btn(H1_BTN_PLAY); }
   else if(!strcmp(t,"SPK")) { h1_speaker(spk=1); go(200); } else if(!strcmp(t,"HP")) { ck(code,"plug in while stopped",!seq_playing(),0); h1_speaker(spk=0); go(200); }
   else if(!strncmp(t,"WAIT:",5)) go(atoi(t+5));
   else if(!strncmp(t,"VOL:",4)) { int to=atoi(t+4); while(vol!=to){ vol+=vol<to?(to-vol<10?to-vol:10):-(vol-to<10?vol-to:10); go(16); } go(100); }
   else if(!strncmp(t,"DOWN:",5)) { h1_button(bt(t+5),1); go(80); } else if(!strncmp(t,"UP:",3)) { h1_button(bt(t+3),0); go(80); }
   else if(!strncmp(t,"HOLD:",5)) { int k[8],n=0,q; const int tr=st.active_trk&7; for(p=t+5;p;p=strchr(p,',')){ if(*p==',')p++; k[n++]=WK[atoi(p)-1]; } for(q=0;q<n;q++) h1_key(k[q],1); go(120); heldmin=99; for(q=0;q<2500;q++){ go(1); { int h=von(tr,1); if(h<heldmin) heldmin=h; } } for(q=0;q<n;q++) h1_key(k[q],0); go(100); }
   else if(!strncmp(t,"TWO:",4)) { const int tr=st.active_trk&7,a=WK[atoi(t+4)-1],b=WK[atoi(strchr(t,',')+1)-1]; uint32_t f=0,g=0; int q;
     h1_key(a,1); go(700); for(q=0;q<NVOICE;q++) if(voices[q].stage&&voices[q].gate&&(voices[q].trk&7)==tr) f=voices[q].note;
     h1_key(b,1); go(700); for(q=0;q<NVOICE;q++) if(voices[q].stage&&voices[q].gate&&(voices[q].trk&7)==tr) g=voices[q].note; ck(code,"the second key sounds",g>f,g);
     h1_key(b,0); go(700); g=0; for(q=0;q<NVOICE;q++) if(voices[q].stage&&voices[q].gate&&(voices[q].trk&7)==tr) g=voices[q].note; ck(code,"the first is back",f&&g==f,g);
     h1_key(a,0); go(200); ck(code,"and ends",!von(tr,1),0); }
   else if(!strncmp(t,"PRESS:",6)||!strncmp(t,"LIFT:",5)) { for(p=strchr(t,':');p;p=strchr(p,',')) { p++; h1_key(WK[atoi(p)-1],*t=='P'); } go(150); }
   else if(*t=='W') key(WK[atoi(t+1)-1]);
   else if(*t=='B') key(BK[atoi(t+2)-1]);
   else if(*t=='K'||!strncmp(t,"SELECT",6)) { int n; e=*t=='K'?H1_ENC_K1+t[1]-'1':H1_ENC_SELECT; p=*t=='K'?t+2:t+6;
     if(*p=='>'||*p=='<'){ for(n=0;n<400&&strcmp(txt(e),p+1);n++){ h1_encoder(e,*p=='>'?1:-1); go(strcmp(p+1,"OFF")?20:200); } ck(code,t,!strcmp(txt(e),p+1),n); }
     else { int d=atoi(p); for(n=0;n<abs(d);n++){ h1_encoder(e,d>0?1:-1); go(20); } } }
   else btn(bt(t)); }
  { int pl=seq_playing(); double l=go(1500); printf("%s  %s %c  %s  %6.1f dB  mode %d page %d T%d solo %02x TYPE %d\n",code,pl?"plays":"stop ",'A'+seq_cur_pat(),"",l,(int)ui_seq_mode(),ui_page(),st.active_trk+1,solo(),rvb_type); } }
 printf("v08_press: %d checks, %d failed\n",nchk,fails); return fails||nchk<40; }
