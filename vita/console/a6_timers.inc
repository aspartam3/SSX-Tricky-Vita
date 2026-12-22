#if defined OT_BP_AB||defined OT_CJ_AB||defined OT_WT_AB||defined OT_CORE_AB||defined OT_SND_AB||defined OT_T59_AB||defined OT_T60_AB||defined OT_T61_AB||defined OT_T65_AB||defined OT_T68_AB
#define OT_AB_MODE (170u+bp_mode)
#elif defined OT_LATE_AB
#define OT_AB_MODE (160u+late_on)
#elif defined OT_STACKS
#define OT_AB_MODE (170u+bp_mode)
#else
#define OT_AB_MODE ot_sj_mode
#endif
/* Timers and, in the test builds, measurements.
 *
 * 1. Exact zones: the original main-thread calls to the game tick 0xAD4A0,
 *    render producer 0xAB610 and frame pacing 0xB2750, reached through the
 *    ordinary indirect-call resolver. Count, wall and thread CPU time.
 * 2. A 500 Hz sampler reads the shared guest_ip and the main thread's
 *    scheduler state. Samples are split by zone and by XBE section:
 *    game .text, the D3D library section, other Xbox libraries, or blocked.
 *    guest_ip is written by every guest thread, so the split is approximate.
 * 3. Clock A/B: alternates stock (333/222/111/111) and raised
 *    (444/222/222/166) every 20 s through the standard power API.
 *
 * No guest registers, game state, renderer or timing API is changed. */
#include <psp2/power.h>
#include <psp2/kernel/cpu.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
enum {TZ_PHASE_US=10000000u,TZ_PERIOD_US=20000u,TZ_BUCKETS=0x214};
static _Atomic U tz_pub[3][3];
static _Atomic U tz_now;
static _Atomic U tz_main; /* CPU time of the main thread at the end of its last step or drawing */
static __thread U tz_active;
static Q tz_cpu(void){
 SceKernelThreadInfo i={.size=sizeof i};
 return sceKernelGetThreadInfo(0,&i)==0?i.runClocks:0;
}
static void tz_one(U k,recomp_func_t orig){
 if(tz_active){orig();return;}
 tz_active=1;
 atomic_store_explicit(&tz_now,k+1,memory_order_relaxed);
 const Q w0=microseconds(),c0=tz_cpu();
#ifdef OT_PICS
 if(k==1)pm_at=(U)w0;
#endif
 orig();
 const Q c1=tz_cpu(),c=c1-c0,w=microseconds()-w0;atomic_store_explicit(&tz_main,(U)c1,memory_order_relaxed);
 atomic_store_explicit(&tz_now,0,memory_order_relaxed);
 tz_active=0;
 atomic_fetch_add_explicit(&tz_pub[k][0],1,memory_order_relaxed);
 atomic_fetch_add_explicit(&tz_pub[k][1],(U)w,memory_order_relaxed);
 atomic_fetch_add_explicit(&tz_pub[k][2],(U)c,memory_order_relaxed);
#ifdef OT_PICS
 tl_put(k==0?TLK_STEP:k==2?TLK_PACE:TLK_DRAW,(U)w0,(U)w,k==1?sj_cls(ot_sj_mode):0);
 if(k==0){pm.steps++;pm.step_us+=(U)w;}else if(k==2)pm.pace_us+=(U)w;
 else{static U h0;const U h=sj_total;pm.helper_us=h-h0;h0=h;pm.render_us=(U)w+late_w;pm.t=(U)(w0+w);pm.due=pm_due|OT_AB_MODE<<16;pm_at=0;const U i=atomic_load_explicit(&ot_pic_mn,memory_order_relaxed);ot_pic_main[i%PIC_MAX]=pm;atomic_store_explicit(&ot_pic_mn,i+1,memory_order_release);memset(&pm,0,sizeof pm);}
#endif
}
static void tz_tick(void){tz_one(0,sub_000AD4A0);}
#ifdef OT_SJ_AB
static void sj_ab(void){                          /* every picture starts with no job open */
 static const B set[6]={3,7,71,79,95,127};static U n,at,seed=777;static B o[6]={0,1,2,3,4,5};
 if(n++%30)return;
 if(at%6==0)for(U i=5;i;i--){seed=seed*1103515245u+12345u;const U j=(seed>>16)%(i+1);const B x=o[i];o[i]=o[j];o[j]=x;}
 ot_sj_mode=set[o[at++%6]];
}
#elif defined OT_T68_AB       /* 180 (T67) and 181 (T68) in turn, blocks of 30 pictures */
extern volatile U ot_t68;
static void sj_ab(void){static U n,seed=777,first;if(n%30==0){if(n/30%2==0){seed=seed*1103515245u+12345u;first=seed>>16&1;}const U x=first^(n/30&1);bp_mode=10+x;ot_t68=x?15u:0;}n++;}
#elif defined OT_T65_AB       /* 180 (T64) and 181 (T65) in turn, blocks of 30 pictures */
extern volatile U ot_t65;
static void sj_ab(void){static U n,seed=777,first;if(n%30==0){if(n/30%2==0){seed=seed*1103515245u+12345u;first=seed>>16&1;}const U x=first^(n/30&1);bp_mode=10+x;ot_t65=x?15u:0;}n++;}
#elif defined OT_T61_AB       /* 178 (T59) and 180 (T61) in turn, blocks of 30 pictures */
static void sj_ab(void){static U n,seed=777,first;if(n%30==0){if(n/30%2==0){seed=seed*1103515245u+12345u;first=seed>>16&1;}bp_mode=8+2*(first^(n/30&1));}n++;}
#elif defined OT_T60_AB       /* 178 and 179 in turn, blocks of 30 pictures */
static void sj_ab(void){static U n,seed=777,first;if(n%30==0){if(n/30%2==0){seed=seed*1103515245u+12345u;first=seed>>16&1;}bp_mode=8+(first^(n/30&1));}n++;}
#elif defined OT_T59_AB       /* 176, 177, 178, 178 in every four blocks of 30 pictures, in a new order each time */
static void sj_ab(void){static U n,seed=777;static B o[4]={6,7,8,8};if(n%30==0){const U k=n/30%4;if(!k)for(U i=3;i;i--){seed=seed*1103515245u+12345u;const U j=(seed>>16)%(i+1);const B x=o[i];o[i]=o[j];o[j]=x;}bp_mode=o[k];}n++;}
#elif defined OT_SND_AB
static void sj_ab(void){static U n,seed=777,first;if(n%30==0){if(n/30%2==0){seed=seed*1103515245u+12345u;first=seed>>16&1;}bp_mode=5+(first^(n/30&1));}n++;}
#elif defined OT_CORE_AB
static void sj_ab(void){static U n,seed=777,first;if(n%30==0){if(n/30%2==0){seed=seed*1103515245u+12345u;first=seed>>16&1;}bp_mode=4+(first^(n/30&1));}n++;}
#elif defined OT_WT_AB
static void sj_ab(void){static U n,seed=777,first;if(n%30==0){if(n/30%2==0){seed=seed*1103515245u+12345u;first=seed>>16&1;}bp_mode=3+(first^(n/30&1));}n++;}
#elif defined OT_CJ_AB
static void sj_ab(void){static U n,seed=777,first;if(n%30==0){if(n/30%2==0){seed=seed*1103515245u+12345u;first=seed>>16&1;}bp_mode=2+(first^(n/30&1));}n++;}
#elif defined OT_BP_AB
static void sj_ab(void){static U n,seed=777;static B o[3]={0,1,2};if(n%30==0){const U k=n/30%3;if(!k)for(U i=2;i;i--){seed=seed*1103515245u+12345u;const U j=(seed>>16)%(i+1);const B x=o[i];o[i]=o[j];o[j]=x;}bp_mode=o[k];}n++;}
#elif defined OT_LATE_AB
static void sj_ab(void){static U n,seed=777,first;if(n%30==0){if(n/30%2==0){seed=seed*1103515245u+12345u;first=seed>>16&1;}late_on=first^(n/30&1);}n++;}
#else
#define sj_ab() ((void)0)
#endif
static void tz_picture(void){ot_in_picture=1;sd_on=bp_mode>=4&&cj_wanted();rb_begin();cj_begin(cj_wanted());sub_000AB610();sd_after();sp_after();if(late_pending)return;cj_finish();if(ot_shadow_open)ot_shadow_join();ot_in_picture=0;}   /* the last wait belongs to the picture's time */
static void tz_render(void){late_w=0;late_next();sj_ab();wide_choose();wide_chosen=1;tz_one(1,tz_picture);wide_chosen=0;if(!late_pending&&ot_shadow_open)ot_shadow_join();}
static void tz_pace(void){tz_one(2,sub_000B2750);}
static recomp_func_t tz_pick(U va,recomp_func_t f){
 if((va!=0xad4a0u&&va!=0xab610u&&va!=0xb2750u)||g_xbox_tib_va!=0x4110000u)return f; /* the thread check is a slow emulated-TLS lookup */
 switch(va){
 case 0xad4a0u: if(f==sub_000AD4A0)return tz_tick;break;
 case 0xab610u: if(f==sub_000AB610)return tz_render;break;
 case 0xb2750u: if(f==sub_000B2750)return tz_pace;break;
 }
 return f;
}
/* XBE section classes from the tested US default.xbe headers. */
static U tz_class(U ip){
 if(ip-0x166f80u<0x10758u)return 1;          /* D3D */
 if(ip-0x1776e0u<0x1872ccu-0x1776e0u)return 2; /* D3DX, XGRPH, DSOUND, XPP */
 return 0;                                     /* game .text and other */
}
static void tz_clock(U raised){
 if(raised){
  scePowerSetArmClockFrequency(444);scePowerSetBusClockFrequency(222);
  scePowerSetGpuClockFrequency(222);scePowerSetGpuXbarClockFrequency(166);
 }else{
  scePowerSetArmClockFrequency(333);scePowerSetBusClockFrequency(222);
  scePowerSetGpuClockFrequency(111);scePowerSetGpuXbarClockFrequency(111);
 }
}
static U tz_hist[2][TZ_BUCKETS];
static void tz_top(const char *name,U *h){
 U idx[6]={0},val[6]={0};
 for(U b=0;b<TZ_BUCKETS;b++){
  U v=h[b];if(!v)continue;
  for(U j=0;j<6;j++)if(v>val[j]){
   for(U m=5;m>j;m--){val[m]=val[m-1];idx[m]=idx[m-1];}
   val[j]=v;idx[j]=b;break;
  }
 }
 trace("TZHOT %s %05x:%u %05x:%u %05x:%u %05x:%u %05x:%u %05x:%u",name,
  idx[0]<<12,val[0],idx[1]<<12,val[1],idx[2]<<12,val[2],
  idx[3]<<12,val[3],idx[4]<<12,val[4],idx[5]<<12,val[5]);
 memset(h,0,TZ_BUCKETS*sizeof *h);
}
#include "pc_sampler.inc"
#include "trace_async.inc"
/* Threads on fixed cores (game 1, drawing 2, the rest 0). A thread that belongs elsewhere MUST be named here: the sending thread was not, from T50 to T55 (late_core in late.inc). */
static void pin_set(U on){
 U k=atomic_load(&pc_nthr);if(k>48)k=48;
 for(U j=0;j<k;j++)if(pc_thr[j].id!=late_tid&&pc_thr[j].id!=sj_tid2&&!(pc_thr[j].id==sj_tid&&sj1_moved))sceKernelChangeThreadCpuAffinityMask(pc_thr[j].id,!on?0x70000:pc_thr[j].id==ot_draw_thread?0x40000:pc_thr[j].id==sj_tid?sj_core:pc_thr[j].id==ot_gpu_timer?0x80000:0x10000);
 sceKernelChangeThreadCpuAffinityMask(otfp_main,on?0x20000:0x70000);
}
#ifdef OT_OPT_RIDE
void ot_ride_times(U *t){                        /* for optride.inc; CPU time, waiting is not in it */
 t[0]=atomic_load(&tz_pub[0][2]);t[1]=atomic_load(&tz_pub[1][2]);t[2]=atomic_load(&tz_pub[1][0]);
 t[3]=atomic_load(&tz_main);t[4]=sj_total;     /* each thread tells its own time: nobody asks about a thread that is running */
}
#endif
#ifdef OT_STALL_LOG
static void stall_watch(void){
 extern volatile U ot_draw_stage;extern void ot_draw_state(U*);static U last,told;static Q since;U s[8];ot_draw_state(s);const Q now=microseconds();
 if(s[0]!=last||s[7]){last=s[0];since=now;told=0;return;}
 if(now-since<3000000u*(told+1)||told>=3)return;
 told++;const volatile U *sig=sceGxmGetNotificationRegion();SceKernelThreadInfo a={.size=sizeof a},b={.size=sizeof b};sceKernelGetThreadInfo(ot_draw_thread,&a);sceKernelGetThreadInfo(otfp_main,&b);
 trace("STALL scene=%u in_scene=%u draw stage=%u parse_at=%x get=%x put=%x m=%x gpu ended=%u,%u geometry=%u,%u half=%u drawing status=%x wait=%x id=%x main status=%x wait=%x id=%x",s[0],s[1],ot_draw_stage,s[2],s[3],s[4],s[5],sig[0],sig[1],sig[2],sig[3],s[6],a.status,a.waitType,a.waitId,b.status,b.waitType,b.waitId);
 if(stall_esp){U e=*stall_esp,n=0;char l[400];l[0]=0;for(U i=0;i<400&&n<24;i++){const U v=e+4*i<0x8000000u?R(e+4*i):0;if(v>=0x11000&&v<0x1a0000){snprintf(l+strlen(l),12," %x",v);n++;}}trace("STALL main esp=%x code on its stack:%s",e,l);}
}
#endif
static U pin_mode,pin_n,pin_last[2][2],pin_sum[2][2][2];
static void pin_step(void){
 if(++pin_n%50)return;
 for(U k=0;k<2;k++)for(U j=0;j<2;j++){U x=atomic_load_explicit(&tz_pub[k][j],memory_order_relaxed);pin_sum[pin_mode][k][j]+=x-pin_last[k][j];pin_last[k][j]=x;}
 pin_mode=1;pin_set(1); /* measured in T16, same race, alternating: fixed cores make a tick 7 % and a render 8 % shorter. Repeated for threads started later. */
}
#ifdef OT_PROFILE_GEN /* build that counts the paths taken in the translated game code (guest_pgo.py gen); writes the counts during a race */
struct gcov_info;extern const struct gcov_info *const __start_ot_gcov_info[],*const __stop_ot_gcov_info[];
void __gcov_info_to_gcda(const struct gcov_info*,void(*)(const char*,void*),void(*)(const void*,unsigned,void*),void*(*)(unsigned,void*),void*);
static B pg_buf[65536];static U pg_n;static SceUID pg_f;static int pg_bad;
static void pg_flush(void){if(pg_n&&sceIoWrite(pg_f,pg_buf+0,pg_n)!=(int)pg_n)pg_bad=1;pg_n=0;}
static void pg_put(U t,const void *d,U n){
 U h[2]={t,n};if(pg_n+8>sizeof pg_buf)pg_flush();memcpy(pg_buf+pg_n,h,8);pg_n+=8;
 for(const B *p=d;n;){U k=sizeof pg_buf-pg_n;if(!k){pg_flush();continue;}if(k>n)k=n;memcpy(pg_buf+pg_n,p,k);pg_n+=k;p+=k;n-=k;}
}
static void pg_name(const char *s,void *a){pg_put(1,s,strlen(s)+1);}
static void pg_data(const void *d,unsigned n,void *a){pg_put(2,d,n);}
static void *pg_mem(unsigned n,void *a){return malloc(n);}
static void pg_write(void){
 static U done;const Q t=microseconds();pg_bad=0;pg_n=0;
 const char *tmp="ux0:/data/SSXTricky/pgo.tmp",*out="ux0:/data/SSXTricky/pgo.bin";
 pg_f=sceIoOpen(tmp,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0666);if(pg_f<0){trace("PGO open %x",pg_f);return;}
 for(const struct gcov_info *const *i=__start_ot_gcov_info;i<__stop_ot_gcov_info;i++)__gcov_info_to_gcda(*i,pg_name,pg_data,pg_mem,NULL);
 pg_put(3,"",0);pg_flush();sceIoClose(pg_f);
 if(!pg_bad){sceIoRemove(out);sceIoRename(tmp,out);}
 trace("PGO %u written bad=%d units=%u ms=%u",++done,pg_bad,(U)(__stop_ot_gcov_info-__start_ot_gcov_info),(U)((microseconds()-t)/1000));
}
#endif
#ifdef OT_PICS
static void pics_write(U phase){                  /* blocks: magic, kind, phase, records, words per record, wide */
 static U done[4],opened;SceUID f=sceIoOpen("ux0:/data/SSXTricky/pics.bin",SCE_O_WRONLY|SCE_O_CREAT|(opened?SCE_O_APPEND:SCE_O_TRUNC),0666);opened=1;if(f<0)return;
 const void *base[4]={ot_pic_main,ot_pic_draw,ot_pic_gpu,ot_tl};const U size[4]={sizeof ot_pic_main[0],sizeof ot_pic_draw[0],sizeof ot_pic_gpu[0],sizeof ot_tl[0]},made[4]={atomic_load(&ot_pic_mn),atomic_load(&ot_pic_dn),atomic_load(&ot_pic_gn),atomic_load(&ot_tl_n)};
 for(U k=0;k<4;k++){const U M=k==3?TL_MAX:PIC_MAX;
  if(made[k]-done[k]>M-64)done[k]=made[k]-(M-64);
  U a=done[k],n=made[k]-a;const U h[6]={0x35434950,k,phase,n,size[k]/4,wide_on|pc_go<<1};sceIoWrite(f,h,sizeof h);
  while(n){U i=a%M,m=M-i;if(m>n)m=n;sceIoWrite(f,(const B*)base[k]+i*size[k],m*size[k]);a+=m;n-=m;}
  done[k]=a;
 }
 sceIoClose(f);
}
#endif
static int tz_sampler(SceSize n,void *arg){
 (void)n;(void)arg;
 U phase=0,raised=1,last[3][3]={{0}};
 /* zone 0 none,1 tick,2 render,3 pace; class 0 game,1 D3D,2 libs,3 blocked,4 ready */
 U s[4][5];
 memset(s,0,sizeof s);
 tz_clock(1);                                          /* T8: raised clocks throughout */
 trace("TZINFO A6-T24 phase_us=%u period_us=%u arm=%d bus=%d gpu=%d xbar=%d",TZ_PHASE_US,TZ_PERIOD_US,
  scePowerGetArmClockFrequency(),scePowerGetBusClockFrequency(),
  scePowerGetGpuClockFrequency(),scePowerGetGpuXbarClockFrequency());
 Q start=microseconds();
 for(;;){
#ifdef OT_STALL_LOG
  stall_watch();
#endif
  sceKernelDelayThread(TZ_PERIOD_US);pin_step();{extern void ot_aud_report(void);ot_aud_report();}
#ifdef OT_SYNC_TEST
  {extern void ot_sync_start(void);static int on;if(!on){on=1;ot_sync_start();}}
#endif
#ifdef OT_CLIP_TEST /* test build only: the first race left goes through the game's own rank-up step (mode 0x30, path at 0x1DF89C), as sub_000DA0B0 sets it */
  {static U was;extern volatile U ot_clip_started;U v=R(0x1DF3F4);
   if(v!=was){trace("next mode %x -> %x",was,v);was=v;}
   if(!ot_clip_started&&v&&v!=0x30&&atomic_load_explicit(&tz_pub[0][0],memory_order_relaxed)>60){
    strcpy(PTR(0x1DF89C),"data/video/rr_Mac.mpc");R(0x1DF3F4)=was=0x30;trace("clip test: rank-up step requested, mode was %x",v);}}
#endif
#ifdef OT_PROFILE_PC
  const U z=atomic_load_explicit(&tz_now,memory_order_relaxed);
  const U ip=guest_ip;
  SceKernelThreadInfo i={.size=sizeof i};
  U c=tz_class(ip);
  if(0&&otfp_main && sceKernelGetThreadInfo(otfp_main,&i)==0){ /* T45: not used, and it asks about a running thread */
   if(i.status&(SCE_THREAD_WAITING|SCE_THREAD_STANDBY))c=3;
   else if(i.status&SCE_THREAD_READY)c=4;
  }
  s[z<4?z:0][c]++;
  if(c<3 && (z==1||z==2) && (ip>>12)<TZ_BUCKETS)tz_hist[z-1][ip>>12]++;
#endif
  const Q now=microseconds();
  if(now-start<TZ_PHASE_US)continue;
  U w[3][3];
  for(U k=0;k<3;k++)for(U j=0;j<3;j++)w[k][j]=atomic_load_explicit(&tz_pub[k][j],memory_order_relaxed);
  trace("TZONE phase=%u clock=%s arm=%d gpu=%d us=%llu "
   "tick=%u/%u/%u render=%u/%u/%u pace=%u/%u/%u "
   "s_none=%u,%u,%u,%u,%u s_tick=%u,%u,%u,%u,%u s_render=%u,%u,%u,%u,%u s_pace=%u,%u,%u,%u,%u",
   phase,raised?"raised":"stock",scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency(),
   (unsigned long long)(now-start),
   w[0][0]-last[0][0],w[0][1]-last[0][1],w[0][2]-last[0][2],
   w[1][0]-last[1][0],w[1][1]-last[1][1],w[1][2]-last[1][2],
   w[2][0]-last[2][0],w[2][1]-last[2][1],w[2][2]-last[2][2],
   s[0][0],s[0][1],s[0][2],s[0][3],s[0][4],s[1][0],s[1][1],s[1][2],s[1][3],s[1][4],
   s[2][0],s[2][1],s[2][2],s[2][3],s[2][4],s[3][0],s[3][1],s[3][2],s[3][3],s[3][4]);
  {static Q idle[4];SceKernelSystemInfo y={.size=sizeof y};SceKernelFreeMemorySizeInfo m={.size=sizeof m};U b[4]={0};
   if(sceKernelGetSystemInfo(&y)>=0)for(U k=0;k<4;k++){Q x=y.cpuInfo[k].idleClock,d=x-idle[k],t=now-start;idle[k]=x;b[k]=d<t?(U)(100-d*100/t):0;}
   sceKernelGetFreeMemorySize(&m);
   trace("LOAD phase=%u core0=%u%% core1=%u%% core2=%u%% core3=%u%% free ram=%u KiB cdram=%u KiB phycont=%u KiB",phase,b[0],b[1],b[2],b[3],m.size_user>>10,m.size_cdram>>10,m.size_phycont>>10);}
#ifdef OT_AUD_STAT
  const U jobs=sj_count;
#endif
  {static U made;U app=R(0x1E3C7C);trace("SHADOW phase=%u jobs=%u waited_us=%u helper_us=%u on=%d checked=%u",phase,sj_count,sj_wait,sj_busy,sj_on,sj_checks);sj_count=sj_wait=sj_busy=0;late_tell();sj_sites();
   {static const char *const N[6]={"as T46","outline","+matrices","+lean vertices","+direct list","+shared"};static U b0;const U mb=sj_mbytes;
    for(U c=0;c<6;c++)for(U w=0;w<4;w++)if(sj_part[w][c].jobs||sj_part[w][c].odd)trace("SHADOW PARTS %u %s thread=%u jobs=%u vertices=%u verts_us=%u outline_us=%u faces=%u edges=%u out=%u odd=%u",c,N[c],w,sj_part[w][c].jobs,sj_part[w][c].verts,sj_part[w][c].verts_us,sj_part[w][c].edge_us,sj_part[w][c].faces,sj_part[w][c].edges,sj_part[w][c].out,sj_part[w][c].odd);
    memset(sj_part,0,sizeof sj_part);trace("SHADOW MATRICES copied=%u",mb-b0);b0=mb;}
   if(app){U m=R(app+0x14),q=R(app+0x28);trace("CLOCK phase=%u us=%llu made=%u run=%u max=%u per=%08x queue=%u fired=%u latest=%u",phase,(unsigned long long)(now-start),m-made,w[0][0]-last[0][0],R(app+0x18),R(app+0x1c),q?R(q+8):0,atomic_exchange(&ck_fired,0),atomic_exchange(&ck_late,0));made=m;}}
#ifdef OT_PICS
  pics_write(phase);
#endif
#ifdef OT_STACKS
  pc_go=w[0][0]-last[0][0]>300&&(phase&1);     /* the next phase is sampled: even numbers */
  st_flush(phase);
#else
  {static U r;if(w[0][0]-last[0][0]>30){pc_go=++r>=7&&r<=12;}else r=0,pc_go=0;}
#endif
  pace_log(phase);
#ifdef OT_AUD_STAT
  trace("JSTAT phase=%u lat_avg=%u lat_max=%u lat=%u,%u,%u,%u,%u,%u run_max=%u waits=%u wait_max=%u",phase,jobs?sj_lat_sum/jobs:0,sj_lat_max,sj_lat_h[0],sj_lat_h[1],sj_lat_h[2],sj_lat_h[3],sj_lat_h[4],sj_lat_h[5],sj_run_max,sj_waits,sj_wait_max);
  sj_lat_sum=sj_lat_max=sj_run_max=sj_waits=sj_wait_max=0;memset(sj_lat_h,0,sizeof sj_lat_h);
  {extern void ot_aud_log(U,U);ot_aud_log(phase,(U)(now-start));}
#endif
  pc_flush(phase,(U)(now-start));
  trace("PIN phase=%u free tick=%u/%u render=%u/%u fixed tick=%u/%u render=%u/%u",phase,pin_sum[0][0][0],pin_sum[0][0][1],pin_sum[0][1][0],pin_sum[0][1][1],pin_sum[1][0][0],pin_sum[1][0][1],pin_sum[1][1][0],pin_sum[1][1][1]);memset(pin_sum,0,sizeof pin_sum);
#ifdef OT_PROFILE_GEN
  {static U n;if((w[0][0]-last[0][0]>30&&++n>=3&&n%2)||phase==1)pg_write();} /* 30, 50, 70 s into the race */
#endif
  memcpy(last,w,sizeof w);memset(s,0,sizeof s);
  phase++;
#ifdef OT_AUD_AB /* test build: old and new priorities in turn, one phase each */
  {extern void ot_aud_mode(int);ot_aud_mode((phase+OT_AUD_AB)%3);}
#endif
  start=microseconds();
 }
 return 0;
}
static void tz_start(void){
#ifdef OT_PROFILE_PC
 pc_start(); /* stops the game thread 1000 times a second: never in a build for playing */
#endif
 SceUID t=__real_sceKernelCreateThread("ot_a6t1",tz_sampler,64,0x4000,0,0,NULL);
 if(t<0||sceKernelStartThread(t,0,NULL)<0)trace("TZINFO sampler unavailable %08x",(U)t);
}
