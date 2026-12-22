/* T31: the sound output thread runs ahead of the shadow helper (priority 100, same core), the mixer right behind it but ahead of the game's other
 * threads. A smaller number goes first; the game's clock keeps 96. Until T30 both had the default priority, and a run of shadow jobs at character select
 * held the output up for 10-20 ms, longer than the sound device's reserve. The mixer has 21 ms in its queue, so it can wait for a shadow job; putting it
 * ahead too makes the game wait for its shadows (measured: 1.5-3 ms longer per picture in a race). */
static SceUID aud_thr[2]={-1,-1};static int aud_old[2];         /* 0 output, 1 mixer */
static const int aud_set[3][2]={{0,0},{97,98},{97,101}};        /* 0 as before, 1 both ahead of the shadow helper (100), 2 only the output */
#define aud_new aud_set[aud_mode]
#ifndef OT_AUD_FIRST
#define OT_AUD_FIRST 2
#endif
static int aud_mode=OT_AUD_FIRST;
static void aud_thread(U k){
    SceKernelThreadInfo i={.size=sizeof i};const SceUID t=sceKernelGetThreadId();
    sceKernelGetThreadInfo(t,&i);aud_old[k]=i.currentPriority;
    const int rc=aud_mode?sceKernelChangeThreadPriority(t,aud_new[k]):0;
    trace("audio thread %s priority %d -> %d rc=%x",k?"mixer":"output",aud_old[k],aud_mode?aud_new[k]:aud_old[k],(U)rc);
    __sync_synchronize();aud_thr[k]=t;
}
#ifdef OT_AUD_STAT
/* Measuring, test builds only. */
static struct AudStat {
    U calls,late_max,late_sum,late_h[6];                        /* output thread: returned from the port later than the device allows */
    U losses,lost_us,lost_max;                                  /* the device had nothing to play: its time line moved for good */
    U away_max,empty,over_max;                                           /* longest time between two port calls; queue empty at a call */
    U wakes,wake_sum,wake_max,wake_h[6];                        /* mixer: from the signal "there is room" to running */
    U blocks,wall_sum,wall_max,cpu_sum,cpu_max,held_max;        /* mixer: one 256-sample block; held_max: wall minus CPU */
    U lock_sum,lock_max;                                        /* mixer waiting for the sound state's lock */
} ast;
static volatile U aud_sig;
static void aud_bin(U *h,U v){h[v<500?0:v<1000?1:v<2000?2:v<5000?3:v<10000?4:5]++;}
static U aud_cpu(void){SceKernelThreadInfo i={.size=sizeof i};return sceKernelGetThreadInfo(0,&i)==0?(U)i.runClocks:0;}
#define MAXI(a,b) do{const U _b=(b);if(_b>(a))(a)=_b;}while(0)
/* The device plays one port block every P us. pos = return time - n*P stays at a fixed floor however late the thread wakes up, as long as
 * the next block arrives in time; a gap in the sound raises the floor for good. Floor = minimum over 8 calls (85 ms). */
static void aud_returned(Q c,Q done){
    static Q t0,prev;static U n,k;static int64_t low=INT64_MAX,floor_=INT64_MIN;
    const Q P3=(Q)PORT_FRAMES*1000000u;                         /* times 48000 */
    if(prev)MAXI(ast.away_max,(U)(c-prev));
    if(prev&&done-prev>P3/48000u)MAXI(ast.over_max,(U)(done-prev-P3/48000u));  /* the port call came back this much later than one block after the last */
    if(!t0||done-prev>500000){t0=done;n=k=0;low=INT64_MAX;floor_=INT64_MIN;}
    const int64_t pos=(int64_t)(done-t0)-(int64_t)(n*P3/48000u);n++;prev=done;ast.calls++;
    if(floor_!=INT64_MIN){const U late=pos>floor_?(U)(pos-floor_):0;MAXI(ast.late_max,late);ast.late_sum+=late;aud_bin(ast.late_h,late);}
    if(pos<low)low=pos;
    if(++k==8){
        if(floor_!=INT64_MIN&&low-floor_>300){const U l=(U)(low-floor_);ast.losses++;ast.lost_us+=l;MAXI(ast.lost_max,l);}
        floor_=low;low=INT64_MAX;k=0;
    }
}
void ot_aud_log(U phase,U span){
    static Q last[2];U cpu[2]={0};struct AudStat a=ast;memset(&ast,0,sizeof ast);
    for(U k=0;k<2;k++){SceKernelThreadInfo i={.size=sizeof i};if(aud_thr[k]>=0&&sceKernelGetThreadInfo(aud_thr[k],&i)==0){cpu[k]=(U)((i.runClocks-last[k])*1000/(span?span:1));last[k]=i.runClocks;}}
    trace("ASTAT phase=%u prio=%d out calls=%u late_avg=%u late_max=%u late=%u,%u,%u,%u,%u,%u losses=%u lost_us=%u lost_max=%u away_max=%u empty=%u over_max=%u cpu=%u.%u%%",phase,aud_mode,
        a.calls,a.calls?a.late_sum/a.calls:0,a.late_max,a.late_h[0],a.late_h[1],a.late_h[2],a.late_h[3],a.late_h[4],a.late_h[5],a.losses,a.lost_us,a.lost_max,a.away_max,a.empty,a.over_max,cpu[0]/10,cpu[0]%10);
    trace("MSTAT phase=%u prio=%d mix blocks=%u wall_avg=%u wall_max=%u cpu_avg=%u cpu_max=%u held_max=%u wakes=%u wake_avg=%u wake_max=%u wake=%u,%u,%u,%u,%u,%u lock_us=%u lock_max=%u cpu=%u.%u%%",phase,aud_mode,
        a.blocks,a.blocks?a.wall_sum/a.blocks:0,a.wall_max,a.blocks?a.cpu_sum/a.blocks:0,a.cpu_max,a.held_max,a.wakes,a.wakes?a.wake_sum/a.wakes:0,a.wake_max,
        a.wake_h[0],a.wake_h[1],a.wake_h[2],a.wake_h[3],a.wake_h[4],a.wake_h[5],a.lock_sum,a.lock_max,cpu[1]/10,cpu[1]%10);
}
void ot_aud_mode(int on){                                      /* comparison inside one run */
    if(aud_thr[0]<0||aud_thr[1]<0||on==aud_mode)return;
    for(U k=0;k<2;k++)sceKernelChangeThreadPriority(aud_thr[k],on?aud_set[on][k]:aud_old[k]);
    aud_mode=on;
}
SceUID ot_aud_mixer(void){return aud_thr[1];}
#endif
