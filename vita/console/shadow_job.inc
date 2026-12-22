/* Shadow volumes on another core; the calls come from vita/shadow_job.py. Jobs run in order on one helper thread with its own guest stack. */
#include <arm_neon.h>
#define SJ_NMAT 256u
#define SJ_RING 64u                        /* with 16 and 20 jobs a picture the main thread could be held up here */
#ifndef OT_SJ_MODE
#define OT_SJ_MODE 127
#endif
volatile U ot_sj_mode=OT_SJ_MODE,ot_in_picture;static U sj_sync,sj_marked;volatile U ot_draw_sj;
extern void ot_late_list(U job,U list,U edges,U verts);
U ot_shadow_mats,ot_shadow_nmat;            /* the blended matrices of the current rider, written again for the next one (sub_000FDF30) */
#define SJ_CHECKS 200u
extern void sub_000FB8C0(void);
static U sj_hash(U h,U at,U n){const U *p=(const U*)(ram+(at&0x3ffffff));for(n/=4;n;n--)h=(h^*p++)*16777619u+(h>>15);return h;}
void ot_pause50(void){pause_us(50);}
static float sj_mat[SJ_RING][SJ_NMAT*16] __attribute__((aligned(64)));static U sj_mset,sj_mused[SJ_RING];static volatile U sj_mbytes;
static struct SJob {float light[4] __attribute__((aligned(16))),c[4];const float *m;U obj,src,bytes,dst,mats,nmat,list,late,mode,cls,share,own;volatile U fin;} sj_ring[SJ_RING];
volatile U ot_shadow_open;                  /* jobs posted since the last join */
static volatile U sj_head,sj_claim,sj_done;static int sj_on=1,sj_outside;static SceUID sj_wake=-1;static U sj_turn,sj_checks,sj_bad,sj_guest;
static U sj_count,sj_wait,sj_busy;static volatile U sj_total,sj_helped[3];
#include "sb59.inc"
#ifdef OT_AUD_STAT
static U sj_posted[SJ_RING],sj_lat_sum,sj_lat_max,sj_lat_h[6],sj_run_max,sj_wait_max,sj_waits; /* hand-over to finished */
#endif
extern B *ot_mirror_open(U base,U len,U lean,U *tok);extern void ot_mirror_close(U tok,U stride);
extern uint16_t *ot_late_open(U job,U list,U most,U verts);extern void ot_late_close(U job,U edges,U verts,U sum);extern int ot_late_to_game(U job);
static void sj_verts(const struct SJob *j,float *q){
    U tok;float *g=(float*)ot_mirror_open(j->dst,j->bytes*2,0,&tok);
    const B *s=ram+(j->src&0x3ffffff);float *o=(float*)(ram+(j->dst&0x3ffffff));U n=j->bytes/64,cur=0;
    const float32x4_t C=vld1q_f32(j->c);float32x4_t m0=C,m1=C,m2=C,m3=C;
    for(;n;n--,s+=64,o+=32){
        const U p=*(const U*)(s+0x3c);__builtin_prefetch(s+0x100);__builtin_prefetch(s+0x120);
        if(p!=cur){
            const U k=p-j->mats;const float *t;
            if(k<j->nmat*64&&!(k&63))t=j->m+k/4;else{t=(const float*)(ram+(p&0x3ffffff));sj_outside=1;}
            m0=vld1q_f32(t);m1=vld1q_f32(t+4);m2=vld1q_f32(t+8);m3=vld1q_f32(t+12);cur=p;
        }
        const float32x4_t P=vld1q_f32((const float*)s),T=vld1q_f32((const float*)(s+16)),N=vld1q_f32((const float*)(s+32));
        /* same order of operations as ot_hl_verts */
        float32x4_t a=vmulq_lane_f32(m0,vget_low_f32(P),0),b=vmulq_lane_f32(m0,vget_low_f32(T),0),c=vmulq_lane_f32(m0,vget_low_f32(N),0);
        a=vaddq_f32(a,m3);b=vmlaq_lane_f32(b,m1,vget_low_f32(T),1);c=vmlaq_lane_f32(c,m1,vget_low_f32(N),1);
        a=vmlaq_lane_f32(a,m1,vget_low_f32(P),1);b=vmlaq_lane_f32(b,m2,vget_high_f32(T),0);c=vmlaq_lane_f32(c,m2,vget_high_f32(N),0);
        a=vmlaq_lane_f32(a,m2,vget_high_f32(P),0);
        const float32x4_t e=vaddq_f32(a,C);vst1q_f32(o,a);vst1q_f32(o+4,b);vst1q_f32(o+8,c);vst1q_f32(o+16,e);vst1q_f32(o+20,b);if(q){vst1q_f32(q,a);q+=4;}
        if(g){                                                    /* the same vertex for the GPU, all 128 bytes in order; the rest of it stands in the game's buffer */
            vst1q_f32(g,a);vst1q_f32(g+4,b);vst1q_f32(g+8,c);vst1q_f32(g+12,vld1q_f32(o+12));
            vst1q_f32(g+16,e);vst1q_f32(g+20,b);vst1q_f32(g+24,vld1q_f32(o+24));vst1q_f32(g+28,vld1q_f32(o+28));g+=32;}
    }
    if(g)ot_mirror_close(tok,128);
}
/* Which of an object's two edge lists to fill (sub_000FB8C0). The game switches to the other one and back during a frame, so the value of the hand-over counts. */
static U sj_list;
U ot_shadow_list(U now){return g_xbox_tib_va==0x4110000u+31*0x800?sj_list:now;}
#include "shadow_fast.inc"
static int sj_fin(U k){return sj_ring[k%SJ_RING].fin==k+1;}
/* The next job for this thread (0 = the helper): its number + 1, or 0. Jobs of one object stay in order. */
static U sj_take(U who){
    for(;;){
        const U c=sj_claim;if(c==sj_head)return 0;
        __sync_synchronize();const struct SJob *j=&sj_ring[c%SJ_RING];
        if(!who){if(sj_hold&&j->share)return 0;}   /* T59: core 3 is sending, the others go on */
        else if(!j->share){if(sj_hold&&sj_poked!=c){sj_poked=c;sj_poked_n++;sceKernelSignalSema(sj_wake,1);}return 0;}
        const U ob=j->obj;U k=sj_done;for(;k!=c&&(int)(c-k)>0;k++)if(!sj_fin(k)&&sj_ring[k%SJ_RING].obj==ob)break;
        if(k!=c&&(int)(c-k)>0){if(who)return 0;U n=0;while(!sj_fin(k)&&(int)(sj_done-k)<=0)if(++n>2000)pause_us(50);continue;}
        if(__sync_bool_compare_and_swap(&sj_claim,c,c+1))return c+1;
    }
}
static void sj_run(U id,U who){
    struct SJob *j=&sj_ring[id%SJ_RING];const Q t=microseconds();{const U s=(U)(j->m-sj_mat[0])/(SJ_NMAT*16);if(sb[s].state!=2)sb_get(s);}
    if(!((j->mode&4)&&sj_lean(j,id,who))){
        if(who)trace("shadow job %u could not be done by thread %u",id,who);
        else{
            const U light=sj_guest+0x10000,t0=(U)microseconds();sj_list=j->list;sj_verts(j,NULL);memcpy(ram+light,j->light,16);const U t1=(U)microseconds();
            const U sp=g_esp;g_ecx=j->obj;PUSH32(g_esp,j->dst);PUSH32(g_esp,light);PUSH32(g_esp,0);sub_000FB8C0();g_esp=sp;
            if(j->late)ot_late_list(id,R(j->obj+j->list*4+0x18),R(j->obj+0x24),j->bytes/32);
            sj_part[0][0].jobs++;sj_part[0][0].verts+=j->bytes/64;sj_part[0][0].verts_us+=t1-t0;sj_part[0][0].edge_us+=(U)microseconds()-t1;sj_part[0][0].faces+=R(j->obj+0x28);sj_part[0][0].edges+=R(j->obj+0x20);sj_part[0][0].out+=R(j->obj+0x24);
        }
    }
    {const U e=(U)(microseconds()-t);if(!who){sj_busy+=e;sj_total+=e;}else{sj_helped[who-1]+=e;if(who==3){sj2_jobs++;sj2_on[sceKernelGetCpuId()&3]++;}}TL(who==3?21:TLK_JOB+who,(U)t,e,id);}
    __sync_synchronize();j->fin=id+1;__sync_synchronize();
    for(U d;d=sj_done,d!=sj_claim&&sj_fin(d);)(void)__sync_bool_compare_and_swap(&sj_done,d,d+1);
}
/* instead of waiting: one job, if the one waited for has not been started yet. Returns 1 if it did something. */
static int sj_help(U upto,U who){
    if(!(ot_sj_mode&32)||(int)(sj_claim-upto)>=0)return 0;
    const U k=sj_take(who);if(!k)return 0;
    sj_run(k-1,who);return 1;
}
/* T35: the fourth core is there only with CapUnlocker; without it the call fails and the helper stays with the sound on core 0. */
static volatile SceUID sj_tid=-1;static volatile int sj_core=0x10000;
int ot_shadow_core3(int on){
    const int m=on?0x80000:0x10000;if(sj_tid<0)return -1; /* not started yet */
    if(m!=sj_core){if(sceKernelChangeThreadCpuAffinityMask(sj_tid,m)>=0)sj_core=m;}
    return sj_core==0x80000;
}
/* T60: called by the sending thread. on: core 3 is needed, a job in hand goes on on core 2 (the drawing thread has nothing or little to do then); off: back. */
#ifdef OT_PAD_TEST
#define SJ_ASIDE 1                                 /* the emulator has no core 3: from core 0 to 2 and back tests the change itself */
#else
#define SJ_ASIDE (sj_core==0x80000)
#endif
static void sj_aside(int on){
    if(on){if((sj1_job||T61(1))&&!sj1_moved&&SJ_ASIDE&&sceKernelChangeThreadCpuAffinityMask(sj_tid,0x40000)>=0){sj1_moved=1;sj1_moves++;}}
    else if(sj1_moved){sceKernelChangeThreadCpuAffinityMask(sj_tid,sj_core);sj1_moved=0;}
}
static void *sj_thread(void *arg){
    ot_guest_gradual_underflow(NULL);install_stack_watch();
    sceKernelChangeThreadPriority(0,100);sj_tid=sceKernelGetThreadId();
    tib(31,sj_guest,sj_guest+0x10000);
    for(;;){
        sj1_job=1;__sync_synchronize();U k=sj_take(0);if(k){sj_run(k-1,0);continue;}
        sj1_job=0;sj1_sleep=1;__sync_synchronize();                            /* who posts a job writes it first and looks at sj1_sleep afterwards */
        if(sj_claim!=sj_head&&!sj_hold){sj1_sleep=0;continue;}
        sceKernelWaitSema(sj_wake,1,NULL);sj1_sleep=0;
    }
    return NULL;
}
#include "lift64.inc"
/* T59: the second helper. It runs no translated code and has no guest stack. */
static void *sj_thread2(void *arg){
    ot_guest_gradual_underflow(NULL);install_stack_watch();sceKernelChangeThreadPriority(0,175);const SceUID me=sceKernelGetThreadId();sj_tid2=me;__sync_synchronize();   /* first: pin_set leaves it alone from here on */
    static const U M[3]={0xE0000,0x60000,0x40000};for(U i=0;i<3;i++)if(sceKernelChangeThreadCpuAffinityMask(me,M[i])>=0){sj2_mask=M[i];break;}
    trace("second shadow helper: cores %x",sj2_mask);
    for(;;){
        lift_back();U k=T59(1)?sj_take(3):0;if(k){sj2_cur=k;__sync_synchronize();sj_run(k-1,3);sj2_cur=0;__sync_synchronize();lift_back();continue;}
        if(T59(1)&&sj_claim!=sj_head){pause_us(100);continue;}                 /* the next one is not for this thread, or not yet */
        sj2_sleep=1;__sync_synchronize();if(!(T59(1)&&sj_claim!=sj_head))sceKernelWaitSema(sj_wake2,1,NULL);sj2_sleep=0;
    }
    return NULL;
}
void ot_shadow_start(void){
    for(U i=0;i<SJ_RING;i++)sb[i].state=2;
    sj_guest=alloc_at(0x10040,64,0);sj_wake=sceKernelCreateSema("ot_shadow",0,0,64,NULL);
    pthread_t th;pthread_attr_t attr;pthread_attr_init(&attr);pthread_attr_setstacksize(&attr,0x20000);
    if(!sj_guest||sj_wake<0||pthread_create(&th,&attr,sj_thread,NULL)){sj_on=0;trace("shadow helper unavailable");}
    sj_wake2=sceKernelCreateSema("ot_shadow2",0,0,64,NULL);if(sj_on&&(sj_wake2<0||pthread_create(&th,&attr,sj_thread2,NULL)))trace("second shadow helper unavailable");
    pthread_attr_destroy(&attr);
}
#ifdef OT_PICS
static struct {U ra,n,us;} sj_site[12];static U sj_ra;
static void sj_site_add(U us){const U k=sj_cls(ot_sj_mode)<<28|(sj_ra&0xfffffff);for(U i=0;i<12;i++){if(!sj_site[i].ra)sj_site[i].ra=k;if(sj_site[i].ra==k){sj_site[i].n++;sj_site[i].us+=us;return;}}}
static void sj_sites(void){for(U i=0;i<12&&sj_site[i].ra;i++)trace("SHADOW WAIT at %08x mode %u: n=%u us=%u",0x80000000u|(sj_site[i].ra&0xfffffff),sj_site[i].ra>>28,sj_site[i].n,sj_site[i].us);memset(sj_site,0,sizeof sj_site);}
#define SJ_RA() (sj_ra=(U)(uintptr_t)__builtin_return_address(0))
#else
#define SJ_RA() ((void)0)
#define sj_sites() ((void)0)
#endif
/* T61: somebody waits for jobs up to `upto`. The second helper (175) may have been interrupted in the middle of one: it goes before the game and the drawing thread until that job is done. */
static void sj_lift(U upto){
    const U c=sj2_cur;if(!T61(4)||!c||sj2_up||(int)(upto-c)<0)return;
    lift_up(c);
}
static void sj_wait_for(U upto){
    if((int)(sj_done-upto)>=0)return;
    const int low=T61(1)&&T60(2)&&sceKernelGetThreadId()==late_tid;if(low){sceKernelChangeThreadPriority(0,101);sj_low++;}   /* the sending thread: below the first helper while it waits */
    const Q t=microseconds();U n=0;MW_IN(1);
#ifdef OT_PICS
    if(!pm.join_first&&pm_at)pm.join_first=(U)t-pm_at;
#endif
    while((int)(sj_done-upto)<0)if(sj_help(upto,1))n=0;else if(++n>(T59(1)?2000u:20000u)){sj_lift(upto);pause_us(50);}
    if(low)sceKernelChangeThreadPriority(0,99);
    MW_OUT(w_shadow);
    sj_wait+=(U)(microseconds()-t);
#ifdef OT_PICS
    sj_site_add((U)(microseconds()-t));
#endif
#ifdef OT_SYNC_TEST
    pic_waited+=(U)(microseconds()-t);
#endif
#ifdef OT_AUD_STAT
    {const U w=(U)(microseconds()-t);sj_waits++;if(w>sj_wait_max)sj_wait_max=w;}
#endif
}
void ot_shadow_join(void){SJ_RA();sj_wait_for(sj_head);__sync_synchronize();ot_shadow_open=0;if(sj_outside&&sj_on){sj_on=0;trace("shadow helper off: a matrix outside the rider's list");}}
void ot_shadow_join_src(U src){
    SJ_RA();
    for(U k=sj_done;k!=sj_head;k++)if(sj_ring[k%SJ_RING].src==src){sj_wait_for(k+1);__sync_synchronize();}
}
/* A vertex buffer is bound for a draw (SetStreamSource, the one way to read it): the body of a rider uses the same vertices as the shadow. */
void ot_shadow_join_vb(U vb){
    if(!vb)return;
    SJ_RA();
    const U at=R(vb+4)&0x3ffffff;
    const U done=sj_done;                       /* one reading: the helper moves it meanwhile */
    if(done==sj_head&&g_xbox_tib_va==0x4110000u){ot_shadow_join();return;}      /* all finished: nothing to look for until the next job */
    for(U k=sj_head;k!=done;k--)if((sj_ring[(k-1)%SJ_RING].dst&0x3ffffff)==at){
        if((ot_sj_mode&1)&&g_xbox_tib_va==0x4110000u){          /* the drawing thread waits, where it reads them */
            if((int)(sj_marked-k)>=0)return;                    /* it has passed a later mark by then */
            const U c=R(0x1776C0),p=c?R(c):0;
            if(c&&p<R(c+4)&&!(R(c+0xC)&4)){W(p,0x40100);W(p+4,0x534A0000u|((k-1)&0xffff));__sync_synchronize();W(c,p+8);sj_marked=k;return;}
        }
sj_wait_for(k);__sync_synchronize();return;}
}
/* The draw of a volume (sub_000FF3D0): nothing to wait for with the marks */
void ot_shadow_join_draw(void){if(ot_shadow_open&&!(ot_sj_mode&1))ot_shadow_join();}
/* sub_000FF680 counts how full the game's lists are, between the hand-over and the draws. Outside of a picture (a course is set up) it waits as before. */
void ot_shadow_join_note(void){if(!(ot_sj_mode&1)||!ot_in_picture||g_xbox_tib_va!=0x4110000u)ot_shadow_join();}
/* How many outline edges has the object? With the marks: 0x20000000 | number of its last job, which DrawIndexedVertices turns into a mark */
U ot_shadow_edges(U obj){
    if((ot_sj_mode&1)&&g_xbox_tib_va==0x4110000u){
        const U now=R(R(R(0x1E3C7C)+0x720)+0x196008),c=R(0x1776C0);
        for(U k=sj_head;k&&sj_head-k<SJ_RING-4&&(int)(k-sj_sync)>0;k--){const struct SJob *j=&sj_ring[(k-1)%SJ_RING];
            if(j->obj!=obj)continue;
            if(!j->late||j->list!=now||!c||(R(c+0xC)&4))break;
            return 0x20000000u|((k-1)&0xffff);}
    }
    if(ot_shadow_open)ot_shadow_join();
    {   /* the game's own list is used: fill it if its last job wrote only ours */
        const U now=R(R(R(0x1E3C7C)+0x720)+0x196008);
        for(U k=sj_head;k&&sj_head-k<SJ_RING;k--){struct SJob *j=&sj_ring[(k-1)%SJ_RING];if(j->obj!=obj||j->list!=now)continue;
            if(j->own){static U told;const int ok=ot_late_to_game(k-1);j->own=0;if(told++<20)trace("shadow job %u: the game's own list is used, %s",k-1,ok?"filled":"NOT THERE");}break;}
    }
    return R(obj+0x24);
}
U ot_shadow_wait_job(U k16){                                    /* drawing thread; a job's number wraps at 16 bits in the stream */
    const U d=sj_done,k=d+(U)(int)(int16_t)(uint16_t)(k16-d);
    if((int)(d-k)<=0){
        const Q t=microseconds();U n=0;
        while((int)(sj_done-k)<=0)if(sj_help(k+1,2))n=0;else if(++n>2000){sj_lift(k+1);pause_us(50);}
        ot_draw_sj+=(U)(microseconds()-t);TL(TLK_SJWAIT,(U)t,(U)(microseconds()-t),k);
    }
    __sync_synchronize();return k;
}
/* 0: old code, 1: hand it over, 2: old code, then the same work by the helper and a comparison */
int ot_shadow_begin(U bytes){
    if(!sj_on||g_xbox_tib_va!=0x4110000u||bytes<64||(bytes&63)||!(ot_shadow_nmat&0xffff)||(ot_shadow_nmat&0xffff)>SJ_NMAT){if(T61(2)&&g_xbox_tib_va==0x4110000u)sj_wait_for(late_head);sb_force();sj_sync=sj_head;return 0;}
    const int how=sj_checks<SJ_CHECKS||(!(++sj_turn&255)&&!(ot_sj_mode&2))?2:1;if(how==2){sj_wait_for(late_head);sb_force();}return how;                /* the first jobs, then one in 256 */
}
static U sj_checking;
void ot_shadow_post(U obj,U src,U bytes,U dst){
    SJ_RA();
    if(sj_head-sj_done>=SJ_RING)sj_wait_for(sj_head-SJ_RING+1);
    if((int)(late_head-sj_done)>0){                               /* T61: jobs of the picture before are not done yet. Same vertices or same list: that one first */
        const U l=R(R(R(0x1E3C7C)+0x720)+0x196008);
        for(U k=late_head;(int)(k-sj_done)>0;k--){const struct SJob *q=&sj_ring[(k-1)%SJ_RING];if(!sj_fin(k-1)&&(q->dst==dst||(q->obj==obj&&q->list==l))){sj_same++;sj_wait_for(k);break;}}
    }
    struct SJob *j=&sj_ring[sj_head%SJ_RING];
    const U mode=sj_checking?ot_sj_mode&3:ot_sj_mode;
    j->mats=ot_shadow_mats;j->nmat=ot_shadow_nmat&0xffff;
    if(!(mode&64)||!(ot_shadow_nmat>>16)){                       /* a new rider: sub_000FDF30 has set the number again, without the mark */
        const U s=++sj_mset%SJ_RING;if((int)(sj_done-sj_mused[s])<0)sj_wait_for(sj_mused[s]);
        if(sb_have&&s==sb_s)sb_have=0;                            /* the bones are here; the first job of the rider blends them */
        else{memcpy(sj_mat[s],ram+(j->mats&0x3ffffff),j->nmat*64);sb[s].state=2;sb[s].cap=0;sj_mbytes+=j->nmat*64;}ot_shadow_nmat=j->nmat|0x10000;
    }
#ifdef OT_STORE_CHECK
    else if(!sb[sj_mset%SJ_RING].cap){static U told;if(memcmp(sj_mat[sj_mset%SJ_RING],ram+(j->mats&0x3ffffff),j->nmat*64)&&told++<20)trace("MATRIX CHECK the matrices of job %u have changed",sj_head);}
#endif
    sj_mused[sj_mset%SJ_RING]=sj_head+1;j->m=sj_mat[sj_mset%SJ_RING];memcpy(j->light,ram+0x1C0AA0,16);memcpy(j->c,ram+0x1EAD40,16);
    j->list=R(R(R(0x1E3C7C)+0x720)+0x196008);j->obj=obj;j->src=src;j->bytes=bytes;j->dst=dst;j->late=ot_sj_mode&1;j->mode=mode;j->cls=sj_cls(mode);j->own=0;j->share=(mode&36)==36&&sj_known(obj)&&sj_can(j);
#ifdef OT_AUD_STAT
    sj_posted[sj_head%SJ_RING]=(U)microseconds();
#endif
#ifdef OT_PICS
    if(pm_at){const U e=(U)microseconds()-pm_at;pm.jobs++;if(!pm.post_first)pm.post_first=e;pm.post_last=e;}
#endif
    __sync_synchronize();sj_head++;ot_shadow_open=1;sj_count++;if(!sj_hold){if(!T60(4)||sj1_sleep)sceKernelSignalSema(sj_wake,1);else sj1_saved++;}if(sj2_sleep&&T59(1))sceKernelSignalSema(sj_wake2,1);
}
static U sj_sum(U obj,U bytes,U dst,U list){U h=sj_hash(2166136261u,dst,bytes*2);h=sj_hash(h,list,R(obj+0x24)*8);h=sj_hash(h,R(obj+0x10),R(obj+0x20)*8);return (h^R(obj+0x24))*16777619u;}
void ot_shadow_check(U obj,U src,U bytes,U dst){
    const U list=R(obj+R(R(R(0x1E3C7C)+0x720)+0x196008)*4+0x18),edges=R(obj+0x24),h=sj_sum(obj,bytes,dst,list);
    for(U k=0;k<bytes*2;k+=128){memset(ram+((dst+k)&0x3ffffff),0xa5,48);memset(ram+((dst+k+64)&0x3ffffff),0xa5,32);}
    memset(ram+(list&0x3ffffff),0xa5,edges*8);R(obj+0x24)=0xa5a5a5a5u;
    sj_checking=1;ot_shadow_post(obj,src,bytes,dst);sj_checking=0;ot_shadow_join();
    const U g=sj_sum(obj,bytes,dst,list);sj_checks++;
    if(g!=h||edges!=R(obj+0x24)){sj_bad++;sj_on=0;trace("shadow helper off: job %u differs, %08x %08x edges %u %u",sj_checks,h,g,edges,R(obj+0x24));}
    if(sj_checks==SJ_CHECKS)trace("shadow helper: %u jobs compared, %u different",sj_checks,sj_bad);
}

void ot_shadow_tell(U base){   /* test aid: is this vertex buffer one of the last jobs, and what does its object hold now */
    const U done=sj_done,head=sj_head;trace("  jobs posted=%u done=%u open=%u idx=%u",head,done,ot_shadow_open,R(R(R(0x1E3C7C)+0x720)+0x196008));
    for(U k=head;k&&k+SJ_RING>head;k--){const struct SJob *j=&sj_ring[(k-1)%SJ_RING];if(((j->dst^base)&0x3ffffff)>=j->bytes*2)continue;
        trace("  job %u obj=%x src=%x bytes=%u dst=%x edges=%u of %u faces=%u list=%x %x table=%x",k-1,j->obj,j->src,j->bytes,j->dst,R(j->obj+0x24),R(j->obj+0x20),R(j->obj+0x28),R(j->obj+0x18),R(j->obj+0x1c),R(j->obj+0x10));}
}
