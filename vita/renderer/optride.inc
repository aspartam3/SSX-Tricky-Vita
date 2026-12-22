/* Test aid (OT_OPT_RIDE): switches the steps on and off during a ride, OR_LEN scenes each in a mixed order, and writes one line per window: the time of both threads
 * per picture and what was on the screen. Windows next to each other show nearly the same view. The first OR_SKIP scenes after a switch are not counted: the
 * main thread is ahead of the drawing thread. The GPU's time comes from gputime.inc (OT_GPU_TIME), with the same window number. */
#define OR_LEN 30u
#define OR_SKIP 5u
static const U or_set[]={0,1,6,64,71,87,119,375,383,0};         /* settings, models, lists, the three together, then opaque, pixel and vertex shaders on top, last with culling; base twice in every round; or_set[0] and the last are the same */
#define OR_N (sizeof or_set/sizeof*or_set)
static U or_win,or_draws,or_tris,or_culled;
extern void ot_ride_times(U *t);                                 /* kernel.c: step us, drawing us, drawings, main thread's clock, helper's clock */
static void or_read(U *t){
    ot_ride_times(t);SceKernelThreadInfo i={.size=sizeof i};t[5]=sceKernelGetThreadInfo(0,&i)==0?(U)i.runClocks:0;
    t[6]=(U)microseconds();t[7]=or_draws;t[8]=or_tris;t[9]=or_culled;
}
static void or_step(void){                                       /* drawing thread, before a scene is begun */
    static U n,at,seed=12345,a[10],b[10];static B order[OR_N];
    if(n==OR_SKIP)or_read(a);
    if(++n<=OR_LEN)return;
    or_read(b);U d[10];for(U i=0;i<10;i++)d[i]=b[i]-a[i];
    trace("OPTWIN win=%u opt=%u wide=%u scenes=%u step=%u drawing=%u renders=%u main=%u helper=%u draw=%u wall=%u draws=%u tris=%u culled=%u",
        or_win,nat_opt,wide_now,OR_LEN-OR_SKIP,d[0],d[1],d[2],d[3],d[4],d[5],d[6],d[7],d[8],d[9]);
    if(at%OR_N==0){for(U i=0;i<OR_N;i++)order[i]=(B)i;for(U i=OR_N-1;i;i--){seed=seed*1103515245u+12345u;const U j=(seed>>16)%(i+1);const B x=order[i];order[i]=order[j];order[j]=x;}}
    nat_opt=or_set[order[at++%OR_N]];or_win++;n=0;opt_changed();
    for(U i=0;i<mir_n;i++)nat_mir[i].now=0;                      /* copies from before the switch count no more */
    n=1;                                                         /* this scene is the first of the new window */
}
static void or_gpu(U win,U v,U f,U busy,int held){              /* gputime.inc's thread, once per scene */
    static U w=~0u,n,k,s[4];
    if(win!=w){if(n)trace("OPTGPU win=%u scenes=%u busy=%u geometry=%u pixels=%u held=%u",w,n,s[0]/n,s[1]/n,s[2]/n,s[3]);w=win;n=k=0;memset(s,0,sizeof s);}
    if(k++<OR_SKIP)return;
    n++;s[0]+=busy;s[1]+=v;s[2]+=f;s[3]+=(U)held;
}
