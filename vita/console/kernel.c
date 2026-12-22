/* Xbox user ABI adapter for OpenTricky. Handles are private indices, never host pointers. */
#include <stdatomic.h>
#include <psp2/kernel/threadmgr.h>
#include "runtime.h"
typedef struct {U va,n;const char *name;recomp_func_t fn;} Import;
static void dispatch_kernel(U n,U bytes);
#include "imports.h"
#define COUNT(a) (sizeof(a)/sizeof(*(a)))
static recomp_func_t calls[512];
#define THUNK 0xfe000000u
recomp_func_t recomp_lookup_kernel(U va){return (va-THUNK < 4*sizeof(calls)/sizeof(*calls))?calls[(va-THUNK)>>2]:NULL;}
recomp_func_t recomp_lookup_manual(U va){return NULL;}
/* The original small overlapping backwards copy is a suffix jump table.
   The lifter sees the jump but not each suffix. ECX is -wordcount. */
static void short_reverse(void){
    U n=0u-g_ecx;if(n>7)stop_game(12);
    for(U k=0;k<n;k++){g_eax=R(g_esi);R(g_edi)=g_eax;g_esi-=4;g_edi-=4;}
    g_eax=0u-4*n;sub_0015DDD7();
}
static recomp_func_t tz_pick(U,recomp_func_t),wide_pick(U,recomp_func_t);
/* Indirect calls: one probe of an (address, function) table instead of a hash, an index table and the function list. Built before any guest code. */
struct ot_fast_entry {U va;recomp_func_t fn;} ot_fast_fn[32768]; /* also read by translated code (mem_fast.h) */
#define fast_fn ot_fast_fn
static U fast_count;extern size_t recomp_get_count(void);
static void fast_calls(void){
    for(U va=0x10000;va<0x400000;va++){
        if((va>=0x15dd94&&va<=0x15ddcc)||va==0xad4a0||va==0xab610||va==0xb2750)continue; /* special cases stay below */
        recomp_func_t f=recomp_lookup(va);if(!f)continue;f=wide_pick(va,f);
        U p=(va*2654435761u)>>17;while(fast_fn[p].va)p=(p+1)&32767;
        fast_fn[p].fn=f;fast_fn[p].va=va;fast_count++;
    }
    trace("fast calls=%u of %u",fast_count,(U)recomp_get_count());
}
recomp_func_t recomp_resolve_icall(U va){
    for(U p=(va*2654435761u)>>17;fast_fn[p].va;p=(p+1)&32767)if(fast_fn[p].va==va)return fast_fn[p].fn;
    if(va>=0x15dd94&&va<=0x15ddcc&&!((va-0x15dd94)&7))return short_reverse;
    if(va>=THUNK)return recomp_lookup_kernel(va);
    return tz_pick(va,recomp_lookup(va));
}
U xbox_io_port_read(uint16_t port,int width){static B pin;return port==0x80c0?(pin^=32):0;}
void xbox_io_port_write(uint16_t port,int width,U value){}
static U invoke(U va,U n,U *args){
    recomp_func_t fn=recomp_resolve_icall(va);
    if(!fn){trace("no callback for %08x",va);return 0;}
    U sp=g_esp,regs[]={g_eax,g_ecx,g_edx,g_ebx,g_esi,g_edi,g_seh_ebp,g_cmp_a,g_cmp_b,g_cmp_test};
    while(n){n--;PUSH32(g_esp,args[n]);}PUSH32(g_esp,0);fn();
    U rc=g_eax;
    g_esp=sp;g_eax=regs[0];g_ecx=regs[1];g_edx=regs[2];g_ebx=regs[3];g_esi=regs[4];g_edi=regs[5];g_seh_ebp=regs[6];
    g_cmp_a=regs[7];g_cmp_b=regs[8];g_cmp_test=regs[9];return rc;
}
#define LOCK(x) pthread_mutex_lock(&(x))
#define UNLOCK(x) pthread_mutex_unlock(&(x))
static pthread_mutex_t mem=PTHREAD_MUTEX_INITIALIZER;
static U spill=0x4240000,high=0x4000000,low=0x214000;
typedef struct {U base,n,area,freed;} Block;
static Block blocks[8192];static U block_count;
static U alloc_at(U amount,U align,U arena){
    if(!amount||amount>0x4000000)return 0;
    if(align<16||(align&(align-1)))align=16;
    if(align>0x4000000)return 0;
    U sz=(amount+align-1)&-align,addr=0;
    LOCK(mem);
    for(U i=0;i<block_count;i++){
        Block *b=&blocks[i];
        if(b->freed&&b->n>=sz&&b->area==arena&&!(b->base&(align-1))){
            b->freed=0;addr=b->base;goto done;
        }
    }
    if(block_count==COUNT(blocks))goto done;
    switch(arena){
    case 0:if(((spill+align-1)&-align)+sz<=0x4c00000){addr=(spill+align-1)&-align;spill=addr+sz;}break;
    case 1:if(((low+align-1)&-align)+sz<=high){addr=(low+align-1)&-align;low=addr+sz;}break;
    case 2:if(sz<=high && ((high-sz)&-align)>=low)addr=high=(high-sz)&-align;break;
    }
    if(addr)blocks[block_count++]=(Block){addr,sz,arena,0};
done:
    UNLOCK(mem);
    if(!addr||sz>=0x10000)trace("alloc area=%u %x align=%x -> %x remaining=%x",arena,sz,align,addr,high-low);
    if(addr)memset(ram+addr,0,sz);
    return addr;
}
static U query(U base,U release){
    base&=0x7fffffff;U result=0;LOCK(mem);
    for(U i=0;i<block_count;i++){
        Block *b=&blocks[i];if(b->base==base&&!b->freed){result=b->n;b->freed=release;break;}
    }
    UNLOCK(mem);return result;
}
static pthread_mutex_t state=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutexattr_t recur;
static struct CS {U key;pthread_mutex_t mx;} cs[512];
static pthread_mutex_t *section(U key){
    pthread_mutex_t *ret=NULL;LOCK(state);
    for(U i=0;i<COUNT(cs);i++){
        if(!cs[i].key){cs[i].key=key;pthread_mutex_init(&cs[i].mx,&recur);}
        if(cs[i].key==key){ret=&cs[i].mx;break;}
    }
    UNLOCK(state);if(!ret)stop_game(91);return ret;
}
typedef struct {U h,manual,signaled,dpc,period;Q due;} Event;
static Event events[512];
static Event *event(U h,int create){
    Event *free_ev=NULL;for(U i=0;i<COUNT(events);i++){
        if(events[i].h==h&&h)return events+i;
        if(!events[i].h&&!free_ev)free_ev=events+i;
    }
    if(create&&free_ev){*free_ev=(Event){.h=h?h:0x4108000+16*(free_ev-events)};return free_ev;}
    return NULL;
}
static void signal_event(U h){LOCK(state);Event *e=event(h,1);if(e)e->signaled=1;UNLOCK(state);}
void signal_guest(U h){if(h!=0x174b30u+0x24f0u)signal_event(h);} /* the vertical blank comes from clock_thread, not from gpu_tick */
static Q time_us(Q due){
    if(!due)return 0;
    if((int64_t)due<0)return (0-due)/10;
    Q epoch=(11644473600ULL+time(NULL))*10000000;
    return due>epoch?(due-epoch)/10:0;
}
static U wait_for(U count,U *ids,U any,U timeout){
    if(count>64||!count)return BADARG;
    Q deadline=timeout?microseconds()+time_us(MEM64(timeout)):UINT64_MAX;
    U loops=0;
    for(;;){
        LOCK(state);U ready=0,idx=0;
        for(U i=0;i<count;i++){
            Event *e=event(ids[i],0);
            if((e&&e->signaled)||(!e&&ids[i]>=0x49000000u)){ready++;idx=i;if(any)break;}
        }
        if(ready==count||(any&&ready)){
            for(U i=0;i<count;i++)if(!any||idx==i){
                Event *e=event(ids[i],0);if(e&&!e->manual)e->signaled=0;
            }
            UNLOCK(state);return any?idx:0;
        }
        UNLOCK(state);if(microseconds()>=deadline)return 0x102;
        if(!(++loops%2000))trace("waiting %x count %u any %u",ids[0],count,any);
        pause_us(500);
    }
}
static void tib(U id,U bottom,U top){
    U t=g_xbox_tib_va=0x4110000+id*0x800;
    R(t)=~0u;R(t+4)=t+0x500;R(t+8)=bottom;
    R(t+0x18)=R(t+0x1c)=t;R(t+0x20)=t+0x28;R(t+0x28)=t+0x300;R(t+0x278)=0;
    R(t+0x31c)=top;R(t+0x320)=bottom;R(t+0x328)=t+0x500;g_esp=top-16;
}
static void dpc(U ptr,U a,U b){U args[]={ptr,R(ptr+16),a,b};invoke(R(ptr+12),4,args);}
/* T20: the game's clock has its own thread. Before, KeTickCount, the 60 Hz frame timer (a one-shot the callback re-arms) and the display's
 * vertical blank were served by the drawing thread between two GPU jobs of 20-60 ms, so timer expiries came late in bunches. */
extern void ot_guest_gradual_underflow(const char *site);
#define VBLANK_EVENT (0x174b30u+0x24f0u)
#define KE_TICKS R(0x04100000+156*4)
static _Atomic U ck_late,ck_fired;
/* The game waits for a fence: the drawing thread must not be asleep then. */
#include <psp2/gxm.h>
#include <psp2/display.h>
static volatile int pace_calls;
#ifdef OT_SND_WHO
static int sw_lock(pthread_mutex_t *m);static int sw_unlock(pthread_mutex_t *m);
#define SND_WHO(f) if(arg==0x205C00)return f(section(arg));
#else
#define SND_WHO(f)
#endif
extern GuestRegisters *volatile ot_late_bank;extern void ot_late_join(void);static void late_start(void);
#define ot_bank_get() (&ot_registers)                     /* the same bank translated code uses; slow look-up */
static volatile SceUID late_tid;static volatile U mw_kind,mw_sp;                  /* main thread only */
#ifdef OT_PICS
#include "pics.inc"
struct PicMain ot_pic_main[PIC_MAX];struct PicDraw ot_pic_draw[PIC_MAX];struct PicGpu ot_pic_gpu[PIC_MAX];_Atomic U ot_pic_mn,ot_pic_dn,ot_pic_gn,ot_tl_n;struct TlRec ot_tl[TL_MAX];volatile U ot_draw_idle;
static struct PicMain pm;static U pm_at,pm_due;
#define MW_IN(k) const Q mw_t=microseconds();const int mw_l=sceKernelGetThreadId()==late_tid;const U mw_k=!mw_l?(k):(k)==3?7u:(k)==2?8u:9u;if(!mw_l){mw_sp=(U)(uintptr_t)__builtin_frame_address(0);mw_kind=(k);}   /* the sending thread: 7 fence, 8 room in the ring, 9 shadow */
#define TL(k,t,us,a) tl_put(k,t,us,a)
#define MW_OUT(f) do{const U mw_e=(U)(microseconds()-mw_t);if(!mw_l){mw_kind=0;if(!ot_late_bank)pm.f+=mw_e;}if(mw_e>20)tl_put(TLK_MWAIT,(U)mw_t,mw_e,mw_k);}while(0)
#else
#define TL(k,t,us,a) ((void)0)
#define MW_IN(k) do{}while(0)
#define MW_OUT(f) do{}while(0)
#endif
#ifdef OT_STALL_LOG
static U *volatile stall_esp;
#endif
static SceUID draw_wake=-1;
static void draw_kick(void){if(draw_wake>=0)sceKernelSignalSema(draw_wake,1);}
static __attribute__((noinline,cold)) void draw_hang(volatile U *get,U seen,Q waited){
    extern volatile U ot_draw_stage;const volatile U *sig=sceGxmGetNotificationRegion();
    trace("DRAWING STANDS for %u ms: draw stage=%u gpu ended=%u/%u get=%x seen=%x shown=%d vcount=%d",(U)(waited/1000),ot_draw_stage,sig[0],sig[1],*get,seen,pace_calls,sceDisplayGetVcount());
#ifdef OT_HANG_TEST
    trace("hang test done, on purpose: check failed");
#endif
}
void __wrap_xbox_pfifo_get_wait(volatile U *get,U seen,U spins){
    static Q from,next;static U told;
#ifdef OT_PICS
    static Q mark;static Q gs;if(!spins){if(gs&&mark-gs>20)tl_put(TLK_MWAIT,(U)gs,(U)(mark-gs),sceKernelGetThreadId()==late_tid?8:2);gs=mark=microseconds();}else if(!(spins&7)){const Q n=microseconds();if(!ot_late_bank)pm.w_get+=(U)(n-mark);mark=n;}
#endif
    if(!spins){draw_kick();from=0;return;}
    if(spins&63)return;
#ifdef OT_PICS
    const int late=sceKernelGetThreadId()==late_tid;if(!late){mw_sp=(U)(uintptr_t)__builtin_frame_address(0);mw_kind=2;}
    pause_us(30);if(!late)mw_kind=0;
#else
    pause_us(30);
#endif
    const Q now=microseconds();
    if(!from){from=now;next=now+2000000;}
    else if(now>next&&told<40){told++;next=now+2000000;draw_hang(get,seen,now-from);}
}
/* 0016B655 waits for the GPU's interrupt event and does not look at the fence again. Here: until the fence itself (argument of 0016B590) has passed. */
static U fence_wait(U fence){
    const U c=0x174b30;Q end=microseconds()+1000000;draw_kick();MW_IN(3);
    for(;;){
        U put=R(c+0x1c),get=R(R(c+0x3f0));if(put-fence>=put-get){MW_OUT(w_fence);return 0;}
        if(microseconds()>end){extern volatile U ot_draw_stage;const volatile U *sig=sceGxmGetNotificationRegion();trace("fence %x late, put=%x get=%x draw stage=%u gpu ended=%u/%u shown=%d vcount=%d",fence,put,get,ot_draw_stage,sig[0],sig[1],pace_calls,sceDisplayGetVcount());end+=1000000;}
        pause_us(30);
    }
}
static void *clock_thread(void *arg){
    ot_guest_gradual_underflow("clock");install_stack_watch();
    sceKernelChangeThreadPriority(0,96); /* short jobs: ahead of the mixer and file threads on core 0 */
    tib(1,0x4120000,0x4140000);
    Q vblank=microseconds();
    for(;;){
        Q now=microseconds();KE_TICKS=(U)(now/1000);
        if(now>=vblank){signal_event(VBLANK_EVENT);vblank=now-vblank>100000?now+16667:vblank+16667;}
        LOCK(state);
        now=microseconds();
        for(U i=0;i<COUNT(events);i++){
            Event *e=events+i;
            if(!e->due||e->due>now)continue;
            U late=(U)(now-e->due);if(late>atomic_load_explicit(&ck_late,memory_order_relaxed))atomic_store_explicit(&ck_late,late,memory_order_relaxed);
            atomic_fetch_add_explicit(&ck_fired,1,memory_order_relaxed);
            e->signaled=1;e->due=e->period?now+1000ULL*e->period:0;
            U ptr=e->dpc;if(ptr){UNLOCK(state);KE_TICKS=(U)(microseconds()/1000);dpc(ptr,0,0);LOCK(state);now=microseconds();}
        }
        Q next=(microseconds()/1000+1)*1000;if(vblank<next)next=vblank;
        for(U i=0;i<COUNT(events);i++)if(events[i].due&&events[i].due<next)next=events[i].due;
        UNLOCK(state);
        now=microseconds();pause_us(next>now+100?(U)(next-now):100);
    }
    return NULL;
}
/* gpu_tick of platform.c without its own vertical blank, and with the right fence: put is the number the NEXT fence will get, so after everything up to
 * wp has been handled the last finished one is put-2 (as sub_0016B4AA has it). Reporting put let the game write into buffers of draws still to come. */
extern void gpu_submit(U c,U wp);
static void draw_tick(void){
    const Q ticks=microseconds()*233;const U c=R(0x1776c0);
    R(0xfd000000)=0x02a000a2;R(0xfd10020c)=0x4000000;R(0xfd680514)=0xe8000000;R(0xfd009400)=(U)(ticks<<5);R(0xfd009410)=(U)(ticks>>27);
    if(c==0x174b30){
        const U get=R(c+0x3f0),put=R(c+0x1c),fifo=R(c+0x2304);__sync_synchronize();const U wp=R(c);
        gpu_submit(c,wp);__sync_synchronize();
        if(get&&(get&0x7fffffffu)<=0x3fffffc&&(int)(put-2-R(get))>0)R(get)=put-2;
        if(fifo==0xfd800000){R(fifo+0x44)=wp;signal_guest(c+0x2500);}
        R(c+0x2518)=R(c+0x2b60);
    }else R(0xfd800044)=R(0xfd800040);
    R(0xfd800010)=0x7ff;R(0xfd6013da)=(U)(microseconds()%16667)>14500?8:0;
}
/* Called by clock_main (entry.c), the drawing thread. Does not return: its own KeTickCount update would race with the clock's. */
void notify_tick(void){
    {extern void ot_shadow_start(void);ot_shadow_start();late_start();}
    draw_wake=sceKernelCreateSema("ot_draw_wake",0,0,1,NULL);
    pthread_t th;pthread_attr_t attr;pthread_attr_init(&attr);pthread_attr_setstacksize(&attr,0x80000);
    if(pthread_create(&th,&attr,clock_thread,NULL))stop_game(6);
    pthread_attr_destroy(&attr);
    for(;;){draw_tick();SceUInt t=400;
#ifdef OT_PICS
        const Q i=microseconds();sceKernelWaitSema(draw_wake,1,&t);{const U e=(U)(microseconds()-i);ot_draw_idle+=e;if(e>20)tl_put(TLK_IDLE,(U)i,e,0);}
#else
        sceKernelWaitSema(draw_wake,1,&t);
#endif
    }
}
typedef struct {U id,handle,stack,sz,start,ctx[2],started;} Worker;
static Worker workers[28];static U next;
extern void ot_guest_gradual_underflow(const char *site);
/* T34: the game's sound thread (000151F0) sleeps after every refill of its sound loop: there the loop is complete. */
#include "ot_ring.h"
volatile SceUID ot_refill_thread=-1;volatile int ot_refill_old=160;static U refill_tib;
#ifdef OT_SYNC_TEST
struct OtRefill {U woke,due,run;int16_t margin;uint16_t moved;} *volatile ot_refills;volatile U ot_refill_n;U ot_refill_max;
struct OtPic {U t,n,held,waited;} *volatile ot_pics;volatile U ot_pic_n;U ot_pic_max;static U pic_held,pic_waited;
static U rf_woke,rf_due;static int rf_margin=0;
#endif
static void refill_sleep(U us){
    const U w=R(0x205be8);
#ifdef OT_SYNC_TEST
    const U t=(U)microseconds();{struct OtRefill *r=ot_refills;const U n=ot_refill_n,z=R(0x205be0);if(r&&n<ot_refill_max&&z){r[n]=(struct OtRefill){rf_woke,rf_due,t-rf_woke,(int16_t)(rf_margin>32767?32767:rf_margin),(uint16_t)((w+z-ot_ring_w)%z)};ot_refill_n=n+1;}}
#endif
    __sync_synchronize();ot_ring_w=w;ot_ring_ready();
    pause_us(us);
#ifdef OT_SYNC_TEST
    rf_woke=(U)microseconds();rf_due=t+us;rf_margin=ot_ring_fresh();     /* how much was left when the thread got to run */
#endif
}
static void *threadproc(void *data){
    ot_guest_gradual_underflow(NULL);
    install_stack_watch();Worker *w=data;tib(w->id+2,w->stack,w->stack+w->sz);
    if(w->start==0x151f0||w->ctx[0]==0x151f0){SceKernelThreadInfo i={.size=sizeof i};const SceUID t=sceKernelGetThreadId();if(sceKernelGetThreadInfo(t,&i)>=0)ot_refill_old=i.currentPriority;refill_tib=g_xbox_tib_va;__sync_synchronize();ot_refill_thread=t;trace("refill thread %x priority %d",(U)t,ot_refill_old);}
    trace("start thread %x function %x",w->handle,w->start);
    invoke(w->start,2,w->ctx);signal_guest(w->handle);return NULL;
}
static U start_worker(Worker *w){
    if(w->started)return 0;
    pthread_t th;pthread_attr_t attr;pthread_attr_init(&attr);pthread_attr_setstacksize(&attr,0x80000);
    int rc=pthread_create(&th,&attr,threadproc,w);pthread_attr_destroy(&attr);
    if(rc)return BADMEM;
    pthread_detach(th);w->started=1;return 0;
}
static U spawn(U *a){
    if(next>=COUNT(workers))return BADMEM;
    U idx=next++;Worker *w=workers+idx;
    *w=(Worker){idx,0x4105000+idx*256,0,a[2]<0x10000?0x10000:a[2],a[9],{a[5],a[6]},0};
    W(a[0],w->handle);W(a[4],idx+1);LOCK(state);event(w->handle,1);UNLOCK(state);
    trace("thread %x routine %x context %x/%x suspended=%d",w->handle,w->start,a[5],a[6],a[7]);
    if(!idx){w->started=1;invoke(w->start,2,w->ctx);signal_guest(w->handle);return 0;}
    if(!(w->stack=alloc_at(w->sz,4096,0)))return BADMEM;
    return a[7]?0:start_worker(w);
}
#include "shadow_job.inc"
#include "pace30.inc"
static U audio_irq[3];static volatile int irq_lock;
extern volatile long g_apu_fe_trap_pending;
static void dispatch_audio_irq(void){
    if(!g_apu_fe_trap_pending||!audio_irq[0]||__sync_lock_test_and_set(&irq_lock,1))return;
    if(__sync_lock_test_and_set(&g_apu_fe_trap_pending,0)){
        R(0xfe801000)|=0x11;
        invoke(audio_irq[0],2,audio_irq+1);
        R(0xfe801000)=0;
    }
    __sync_lock_release(&irq_lock);
}
/* SHA-1 (XcSHAInit, Update, Final): the signature in a save game. State: 5 words, length in bytes, 64 bytes of data. */
typedef struct {U h[5];Q n;B b[64];} Sha;
static void sha_block(U *h,const B *p){
    U w[80],a=h[0],b=h[1],c=h[2],d=h[3],e=h[4];
#define ROL(x,k) ((x)<<(k)|(x)>>(32-(k)))
    for(int i=0;i<16;i++,p+=4)w[i]=(U)p[0]<<24|p[1]<<16|p[2]<<8|p[3];
    for(int i=16;i<80;i++){const U x=w[i-3]^w[i-8]^w[i-14]^w[i-16];w[i]=ROL(x,1);}
    for(int i=0;i<80;i++){
        const U f=i<20?((b&c)|(~b&d))+0x5A827999u:i<40?(b^c^d)+0x6ED9EBA1u:i<60?((b&c)|(b&d)|(c&d))+0x8F1BBCDCu:(b^c^d)+0xCA62C1D6u,t=ROL(a,5)+f+e+w[i];
        e=d;d=c;c=ROL(b,30);b=a;a=t;
    }
    h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;
}
static void sha_add(Sha *s,const B *p,U l){while(l--){s->b[s->n++&63]=*p++;if(!(s->n&63))sha_block(s->h,s->b);}}
static void sha_io(U n,U *a){
    Sha s;if(!a[0])return;
    if(n==335){s=(Sha){{0x67452301,0xEFCDAB89,0x98BADCFE,0x10325476,0xC3D2E1F0},0,{0}};memcpy(PTR(a[0]),&s,sizeof s);return;}
    memcpy(&s,PTR(a[0]),sizeof s);
    if(n==336)sha_add(&s,PTR(a[1]),a[2]);
    else{
        const Q bits=s.n*8;const B one=0x80,zero=0;B t[8];sha_add(&s,&one,1);while((s.n&63)!=56)sha_add(&s,&zero,1);
        for(int i=0;i<8;i++)t[i]=bits>>(56-8*i);
        sha_add(&s,t,8);B *o=PTR(a[1]);for(int i=0;i<20;i++)o[i]=s.h[i>>2]>>(24-8*(i&3));
    }
    memcpy(PTR(a[0]),&s,sizeof s);
}
static U win_error(U s){
    static const U m[][2]={{NOTFOUND,2},{0xc000000f,2},{0xc000003a,3},{0xc0000022,5},{0xc00000ba,5},{NOFILE,6},{BADMEM,8},{NOMORE,18},{0xc0000043,32},{XEOS,38},{BADARG,87},{0xc000007f,112},{0xc0000033,123},
     {0xc0000101,145},{0xc0000035,183},{0x80000005,234},{0xc0000103,267},{0x103,997},{0xc0000185,1117}};
    for(U i=0;i<COUNT(m);i++)if(m[i][0]==s)return m[i][1];
    return s?1:0;
}
static pthread_mutex_t *volatile sk_held;static int sk_call(U n,U *a);
static U service(U n,U *a){
    if(__builtin_expect(sk_held!=NULL,0)&&sk_call(n,a))return 0;   /* waits.inc */
    if(ot_late_bank&&((n>=165&&n<=166)||(n>=184&&n<=219)||n==14||n==15||n==17||n==171)&&ot_bank_get()==ot_late_bank)ot_late_join();    /* memory and files: not while the lists are read */
    U arg=*a,addr,len;
    switch(n){
    case 1:case 3:case 4:case 8:case 47:case 67:case 69:case 91:case 100:case 129:case 137:
    case 139:case 142:case 143:case 160:case 161:case 175:case 176:case 178:case 182:case 250:
    case 327:case 328:case 358:return 0;
    case 2:W(a[3],a[1]==6?0x00000101u:0);return 0;
    case 14:case 15:return alloc_at(arg,16,0);
    case 17:case 171:query(arg,1);return 0;
    case 23:case 180:return query(arg,0);
    case 24:if(arg==8||arg==7||arg==9){W(a[1],4);W(a[4],4);if(a[3]>=4)W(a[2],arg==7?1:arg==8?0x10000:0); /* 8: video settings, 0x10000 = the TV is 16:9 */ return 0;}return NOTFOUND;
    case 44:if(a[1])M(a[1])=26-(arg&15);return 48+arg;
    case 49:case 95:case 302:case 360:trace("title exit ordinal %u code %x",n,arg);stop_game(4);return BADFUNC;
    case 97:case 113:case 149:case 150:case 189:case 186:case 225:case 205:case 145:{
        LOCK(state);Event *e=event(n==189?0:arg,1);
        if(!e){UNLOCK(state);return BADMEM;}
        U ret=0;
        if(n==189){W(a[0],e->h);e->manual=!a[2];e->signaled=a[3]&1;}
        else if(n==97){ret=!!e->due;e->due=0;}
        else if(n==113){e->manual=!a[1];e->signaled=0;e->due=0;}
        else if(n==149||n==150){
            ret=!!e->due;e->due=microseconds()+time_us(a[1]|((Q)a[2]<<32));
            e->signaled=0;e->dpc=a[n==150?4:3];e->period=n==150?a[3]:0;
        }else{if(n==225||n==205)W(a[1],e->signaled);if(n==145)ret=e->signaled;e->signaled=n!=186;}
        UNLOCK(state);return ret;}
    case 98:return 1;
    case 99:{Q delay=a[2]?time_us(MEM64(a[2])):0;const U us=delay>5000000?5000000:(U)delay+1;if(refill_tib&&g_xbox_tib_va==refill_tib)refill_sleep(us);else pause_us(us);return 0;}
    case 107:R(arg+12)=a[1];R(arg+16)=a[2];return 0;
    case 109:if(a[3]==53){audio_irq[1]=arg;audio_irq[2]=a[2];audio_irq[0]=a[1];}R(arg+4)=a[1];R(arg+8)=a[2];return 0;
    case 119:dpc(arg,a[1],a[2]);return 1;
    case 125:{Q ticks=microseconds()*10;g_edx=ticks>>32;return ticks;}
    case 128:MEM64(arg)=(11644473600ULL+time(NULL))*10000000;return 0;
    case 151:pause_us(arg);return 0;
    case 153:return invoke(a[1],1,a+2);
    case 158:case 235:return wait_for(arg,PTR(a[1]),a[2],a[n==158?6:5]);
    case 159:if(arg==0x174b30u+0x2500u&&g_xbox_tib_va==0x4110000u)return fence_wait(a[10]);
    /* fall through */
    case 233:case 234:return wait_for(1,a,1,a[n==159?4:n==233?2:3]);
    case 165:case 166:{
        U align=(n==166&&a[3]>4096)?a[3]:4096;
        addr=alloc_at(arg,align,arg>=0x1000000?1:2);return addr?addr|0x80000000u:0;}
    case 168:W(a[1],0);return 0xff010000;
    case 173:return arg&0x7fffffff;
    case 179:return 4;
    case 184:len=(R(a[2])+4095)&~4095u;addr=R(arg);
        if(!addr)addr=alloc_at(len,4096,len>0x100000?1:0);
        if(!addr)return BADMEM;R(arg)=addr;R(a[2])=len;return 0;
    case 187:if(arg>=0x4105000&&arg<0x4110000){LOCK(state);Event*e=event(arg,0);if(e)*e=(Event){0};UNLOCK(state);return 0;}return file_service(n,a);
    case 190:case 196:case 200:case 198:case 202:case 207:case 211:case 218:case 219:case 226:case 236:return file_service(n,a);
    case 199:if(a[2]&0x8000)query(R(arg),1);return 0;
    case 203:case 215:return NOTFOUND;
    case 224:for(U i=0;i<next;i++)if(workers[i].handle==arg)return start_worker(workers+i);return NOFILE;
    case 246:W(a[2],arg);return 0;
    case 255:return spawn(a);
    case 258:if(g_xbox_tib_va>=0x4111000){U i=(g_xbox_tib_va-0x4111000)/0x800;if(i<next)signal_guest(workers[i].handle);}pthread_exit(NULL);return 0;
    case 269:{U i=0;while(i<a[1]&&R(arg+i)==a[2])i+=4;return i;}
    case 277:SND_WHO(sw_lock)return pthread_mutex_lock(section(arg));
    case 279:return MEM16(arg)==MEM16(a[1])&&!(a[2]?strncasecmp(PTR(R(arg+4)),PTR(R(a[1]+4)),MEM16(arg)):memcmp(PTR(R(arg+4)),PTR(R(a[1]+4)),MEM16(arg)));
    case 289:len=a[1]?strnlen(PTR(a[1]),65534):0;MEM16(arg)=len;MEM16(arg+2)=len+!!a[1];R(arg+4)=a[1];return 0;
    case 291:section(arg);R(arg+4)=~0u;return 0;
    case 294:SND_WHO(sw_unlock)return pthread_mutex_unlock(section(arg));
    case 305:{
        Q t=MEM64(arg);time_t sec=(time_t)(t/10000000-11644473600ULL);
        struct tm tm;if(!gmtime_r(&sec,&tm))return BADARG;
        uint16_t f[]={tm.tm_year+1900,tm.tm_mon+1,tm.tm_mday,tm.tm_hour,tm.tm_min,tm.tm_sec,(t/10000)%1000,tm.tm_wday};
        memcpy(PTR(a[1]),f,16);return 0;
    }
    case 301:return win_error(arg);
    case 335:case 336:case 337:sha_io(n,a);return 0;
    default:return BADFUNC;
    }
}

#ifdef OT_FRAME_PROBE
#include "frame_probe.h"
#endif
#include "wide.inc"
#include "a6_timers.inc"
static void dispatch_kernel(U n,U bytes){
    audio_commit();U sp=g_esp,*a=PTR(sp+4);
    static U seen[512];
    if(++seen[n]<=3)trace("kernel %03u: %08x %08x %08x %08x",n,a[0],a[1],a[2],a[3]);
#ifdef OT_FRAME_PROBE
    U rc=otfp_service(n,a);
#else
    U rc=service(n,a);
#endif
    g_eax=rc;g_esp=sp+4+bytes;dispatch_audio_irq();
    if(rc==BADFUNC&&seen[n]<=3)trace("unsupported %u",n);
}
void guest_init(void){
#ifdef OT_FRAME_PROBE
    otfp_main=sceKernelGetThreadId();
#ifdef OT_STALL_LOG
    stall_esp=&g_esp;
#endif
    tz_start();fast_calls();
#endif

    pthread_mutexattr_init(&recur);pthread_mutexattr_settype(&recur,PTHREAD_MUTEX_RECURSIVE);
    trace("dispatch reorder %u",(U)recomp_dispatch_init());tib(0,0x4140000,0x4240000);
    for(U i=0;i<COUNT(imports);i++){
        const Import *p=imports+i;calls[p->n]=p->fn;
        R(p->va)=p->fn?THUNK+p->n*4:0x4100000+p->n*4;
    }
    R(0x410103c)=0x80;R(0x4101080)=0x4550;
    R(0x4100000+356*4)=1;R(0x4100000+40*4)=3;
}
