/* Test aid: how long the GPU itself is busy with each picture. A thread on core 3 watches the two end signals of a scene (geometry done, pixels
 * done) every 0.1 ms. The pixels of a scene may also have to wait until its picture buffer leaves the screen; that time is not counted
 * (ot_buffer_free is told by the display callback). With OT_GPU_AB the 3D picture is drawn at three sizes in turn, 48 scenes each. */
static const void *gp_fb[3];static U gp_swaps;
/* Half width and half height of the three picture sizes, around (480,272) or (480,256), on tile borders. The viewport alone does not cut anything off:
 * scenery that the game sends beyond the edge of its picture is then drawn in the margin (first run, t29g), so the region clip goes with it. */
static const short gp_half[3][3]={{480,272,272},{352,192,256},{128,64,256}};
typedef struct {U serial,half,mode,draws,tris;const void *fb;Q end;} GpScene;
static GpScene gp_ring[8];static _Atomic U gp_made;static U gp_d0,gp_t0,gp_mode;
static struct {const void *_Atomic fb;_Atomic U at;} gp_free[4];
typedef struct {U n,v,vm,f,fm,b,bm,hold,held,draws,tris,h[6];} GpSum;
void ot_buffer_free(const void *fb){
    for(U i=0;i<4;i++){const void *x=atomic_load(&gp_free[i].fb);if(!x)atomic_store(&gp_free[i].fb,x=fb);if(x==fb){atomic_store(&gp_free[i].at,(U)microseconds());return;}}
}
static int gp_wait(volatile unsigned *s,U want,Q *t){
    for(Q from=microseconds();;){int d=(int)(*s-want);*t=microseconds();if(!d)return 1;if(d>0&&d<64)return 0;if(*t-from>500000)return 0;sceKernelDelayThread(100);}
}
static int gp_thread(SceSize a,void *b){
    static GpSum s[3];U next=0,skip=2,seen=0;U ve=0,fe=0,began=(U)microseconds(),p0=0;(void)a;(void)b;
    for(;;){
        if(atomic_load_explicit(&gp_made,memory_order_acquire)==next){sceKernelDelayThread(100);continue;}
        if(atomic_load(&gp_made)-next>4){next=atomic_load(&gp_made)-1;skip=2;}
        GpScene c=gp_ring[next&7];next++;Q t1,t2;
        int ok=gp_wait(gx_signal+2+c.half,c.serial,&t1)&&gp_wait(gx_signal+c.half,c.serial,&t2);
        if(!ok){skip=2;p0++;continue;}
        U e=(U)c.end,v1=(U)t1,f1=(U)t2,fr=0;
#define GP_MAX(x,y) ((int)((x)-(y))>0?(x):(y))
        for(U i=0;i<4;i++)if(atomic_load(&gp_free[i].fb)==c.fb)fr=atomic_load(&gp_free[i].at);
        U vs=GP_MAX(e,ve),ready=GP_MAX(v1,fe),fs=ready;int held=0;
        if(fr&&(int)(fr-ready)>0&&(int)(f1-fr)>0){fs=fr;held=1;}
        U cov=fe,busy=0,x=GP_MAX(vs,cov);if((int)(v1-x)>0){busy+=v1-x;cov=v1;}x=GP_MAX(fs,cov);if((int)(f1-x)>0)busy+=f1-x;
        ve=v1;fe=f1;static U mode;if(mode!=c.mode){mode=c.mode;skip=2;}
#ifdef OT_PICS
        {const U i=atomic_load_explicit(&ot_pic_gn,memory_order_relaxed);ot_pic_gpu[i%PIC_MAX]=(struct PicGpu){f1,c.serial,busy,v1-vs,f1-fs,(U)held};atomic_store_explicit(&ot_pic_gn,i+1,memory_order_release);tl_put(TLK_GEO,vs,v1-vs,c.serial);tl_put(TLK_PIX,fs,f1-fs,c.serial);}
#endif
#ifdef OT_OPT_RIDE
        or_gpu(c.mode,v1-vs,f1-fs,busy,held);continue;
#endif
        if(skip){skip--;continue;}
        GpSum *m=&s[c.mode];U v=v1-vs,f=f1-fs;m->n++;m->v+=v;m->f+=f;m->b+=busy;if(v>m->vm)m->vm=v;if(f>m->fm)m->fm=f;if(busy>m->bm)m->bm=busy;
        m->hold+=held?fs-ready:0;m->held+=held;m->draws+=c.draws;m->tris+=c.tris;
        m->h[busy<8000?0:busy<12000?1:busy<16600?2:busy<25000?3:busy<33300?4:5]++;
        if(++seen>=288){
            for(U i=0;i<3;i++)if(s[i].n){U n=s[i].n;GpSum *q=&s[i];
                trace("GPUTIME area=%u%% scenes=%u busy_us=%u/%u geometry_us=%u/%u pixels_us=%u/%u held=%u held_us=%u draws=%u tris=%u hist=%u,%u,%u,%u,%u,%u span_us=%u lost=%u",
                    (U)gp_half[i][0]*gp_half[i][1]*100/(480*272),n,q->b/n,q->bm,q->v/n,q->vm,q->f/n,q->fm,q->held,q->hold/n,q->draws/n,q->tris/n,q->h[0],q->h[1],q->h[2],q->h[3],q->h[4],q->h[5],(U)microseconds()-began,p0);}
            memset(s,0,sizeof s);seen=0;p0=0;skip=2;began=(U)microseconds();
        }
    }
    return 0;
}
static int gp_clip(void){        /* 1: this picture is a small one and has its own clip */
#ifdef OT_GPU_AB
    const short *k=gp_half[gp_mode];if(gp_mode){sceGxmSetRegionClip(context,SCE_GXM_REGION_CLIP_OUTSIDE,480-k[0],k[2]-k[1],479+k[0],k[2]+k[1]-1);return 1;}
#endif
    return 0;
}
#ifdef OT_FPS40
static U gp_hold=2;extern void ot_pace_picture(const void *fb,U hold);
#endif
static void gp_begin(void){
#ifdef OT_GPU_TIME
    extern volatile SceUID ot_gpu_timer;static U on;if(!on){on=1;SceUID t=sceKernelCreateThread("ot_gputime",gp_thread,64,0x4000,0,0x80000,NULL);if(t<0)t=sceKernelCreateThread("ot_gputime",gp_thread,64,0x4000,0,0x10000,NULL);/* the emulator has no core 3 */ot_gpu_timer=t;int rc=t<0?t:sceKernelStartThread(t,0,NULL);trace("GPUTIME thread %08x start %08x",(U)t,(U)rc);}
#endif
#ifdef OT_FPS40
    {extern volatile U ot_pace_hold;gp_hold=ot_pace_hold;}
#endif
    gp_d0=nat_f.draws;gp_t0=nat_f.tris;gp_mode=0;
#ifdef OT_OPT_RIDE
    gp_mode=or_win;
#endif
#ifdef OT_GPU_AB
    gp_mode=serial/48%3;const short *k=gp_half[gp_mode];sceGxmSetViewport(context,480.f,k[0],k[2],-(float)k[1],.5f,.5f);gp_clip();
#endif
}
static void gp_end(void){
#ifdef OT_FPS40
    ot_pace_picture(gp_fb[gp_swaps%3],gp_hold);
#endif
    U at=atomic_load(&gp_made);gp_ring[at&7]=(GpScene){serial,gx_half,gp_mode,nat_f.draws-gp_d0,nat_f.tris-gp_t0,gp_fb[gp_swaps%3],microseconds()};
    atomic_store_explicit(&gp_made,at+1,memory_order_release);
}
static void gp_swap(void){gp_fb[gp_swaps++%3]=vita2d_get_current_fb();}   /* three buffers in turn: the next scene draws into the one of three swaps ago */
