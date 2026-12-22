/* T55: two waits of the main thread less (mode 4).
 * 1. Meshes that move (flags, banners: class 0x1A2AF4) are written anew in every step, into the one of two vertex buffers that is not shown. The game gives them three
 *    (sub_000FE100) and leaves the third alone. When the buffer to be written still has a draw to come, it changes places with the third: only the two headers' data
 *    addresses and fences, so every buffer still belongs to the set and is freed with it. The caller writes the whole mesh, as always.
 * 2. The sound's own work of a picture (sub_00115EE0, first thing in sub_000AB610) needs the lock 0x205C00 that the game's sound threads hold too. When it is taken at that
 *    moment, the work is done after the lists of the same picture, with the same arguments. */
static volatile U vs_try,vs_done,vs_busy,vs_other,sd_calls,sd_late,sd_late_us;
static int vs_free(U l){const U c=R(0x1776C0);const U now=R(c+0x1C);__sync_synchronize();const U done=R(R(c+0x3F0));return !(now-l<now-done);}   /* as ot_late_lock */
#ifdef OT_VS_TELL
static void vs_tell(U vb,U out){
    static U n;if(n++>=40)return;const U m=R(R(0x1E3C7C)+0x720),i=(vb-m-0x18FE40u)/16;const U o=out-0x28;const int ok=(o&0x7fffffffu)-0x10000u<=0x7fe0000u;
    char l[260];int at=0;const U *sp=__builtin_frame_address(0);extern void _init(void);extern const B __exidx_start[];const U lo=(U)(uintptr_t)_init,hi=(U)(uintptr_t)__exidx_start;
    for(U j=0,k=0;j<700&&k<14;j++){const U v=sp[j];if(!(v&1)||v-1<lo+4||v>=hi)continue;const uint16_t *q=(const uint16_t*)(uintptr_t)(v-1);const U a=q[-2],b=q[-1];if(((a&0xf800)==0xf000&&((b&0xd000)==0xd000||(b&0xd001)==0xc000))||(b&0xff87)==0x4780){at+=snprintf(l+at,sizeof l-at," %x",v-1);k++;}}
    trace("MESH vb=%x set=%d copy=%d edi=%x esi=%x table=%x state=%x its set=%x flags=%x data=%x fence=%x third=%x |%s",vb,(int)(i/3),(int)(i%3),out,ot_late_bank->reg_esi,ok?R(o):0,ok?R(o+0x20):0,ok?R(o+0x24):0,R(vb),R(vb+4),R(vb+8),i<0x600?R(vb+4+16*(2-i%3)):0,l);
}
#else
#define vs_tell(a,b) ((void)0)
#endif
static int vs_swap(U vb){                          /* main thread, while its lists are being sent. 1: vb has a buffer nobody uses */
    const U out=ot_late_bank->reg_edi,o=out-0x28;vs_try++;   /* sub_000FE330 keeps in edi where the address goes: the mesh's own table */
    if((o&0x7fffffffu)-0x10000u>0x7fe0000u||(o&3)||R(o)!=0x1A2AF4u){vs_other++;vs_tell(vb,out);return 0;}
    const U k=!R(o+0x20),h=R(o+4)+0x18FE40u+48*R(o+0x24),t=h+32,a=R(t+4);
    if(R(o+0x24)>=0x200u||R(o+0x20)>1||vb!=h+16*k||!a||(R(t)&0x780000)){vs_other++;vs_tell(vb,out);return 0;}
    const U l=R(t+8);if(l&&!vs_free(l)){vs_busy++;return 0;}
    W(t+4,R(vb+4));W(t+8,R(vb+8));W(vb+4,a);W(vb+8,0);vs_done++;return 1;
}
uint64_t __real_sub_00115EE0_b(GuestRegisters *b,ptrdiff_t mo,U esp,U ecx);extern void sub_00115EE0(void);
static pthread_mutex_t *section(U key);
static U sd_on,sd_arg,sd_wait;
#ifdef OT_SND_WHO
#define SK_LOCK(m) do{sw_lock(m);sw_unlock_keep();}while(0)
static void sw_unlock_keep(void);
#else
#define SK_LOCK(m) pthread_mutex_lock(m)
#endif
/* T60: the sound's own work takes the lock about 25 times; each time a sound thread could be in it. It keeps it now from the first to the last. Every kernel call that is not about this lock (files,
 * waiting for another thread) lets go of it first (service in kernel.c), and the rest goes on as before. */
static pthread_mutex_t *volatile sk_held;static volatile U sk_kept,sk_gone;
static void sk_drop(void){pthread_mutex_t *const m=sk_held;if(m){sk_held=NULL;pthread_mutex_unlock(m);}}
static U sk_n[8],sk_c[8];
static int sk_call(U n,U *a){                      /* every kernel call while sk_held is set, any thread. 1: done here */
    if(sceKernelGetThreadId()!=otfp_main||n==294||n==129||n==160||n==161||n==125||n==98)return 0;
    if(n==277){if(*a==0x205C00||!sk_held)return 0;if(!pthread_mutex_trylock(section(*a)))return 1;}   /* another lock: only if it is free, else in the old order */
    for(U i=0;i<8;i++)if(sk_n[i]==n||!sk_c[i]){sk_n[i]=n;sk_c[i]++;break;}
    sk_gone++;sk_drop();return 0;
}
static uint64_t sk_run(uint64_t (*f)(GuestRegisters*,ptrdiff_t,U,U),GuestRegisters *b,ptrdiff_t mo,U esp,U ecx,pthread_mutex_t *m){   /* the lock is held by this thread */
    if(!T60(4)){pthread_mutex_unlock(m);return f(b,mo,esp,ecx);}
    sk_held=m;sk_kept++;const uint64_t r=f(b,mo,esp,ecx);sk_drop();return r;
}
uint64_t __wrap_sub_00115EE0_b(GuestRegisters *b,ptrdiff_t mo,U esp,U ecx){
    if(sd_on){                                     /* only from tz_picture, main thread */
        static pthread_mutex_t *m;if(!m)m=section(0x205C00);
        sd_on=0;sd_calls++;
        if(ecx==R(0x1F82F4)&&R(esp+8)==1){if(pthread_mutex_trylock(m)){sd_arg=R(esp+4);sd_wait=1;sd_late++;return (uint64_t)(esp+12)<<32;}return sk_run(__real_sub_00115EE0_b,b,mo,esp,ecx,m);}
    }
    return __real_sub_00115EE0_b(b,mo,esp,ecx);
}
static void sd_after(void){                        /* what was put off; the registers stay those the picture's function returned */
    sd_on=0;if(!sd_wait)return;
    sd_wait=0;const Q t=microseconds();GuestRegisters *const b=ot_bank_get(),keep=*b;const U esp=b->reg_esp-12;
    W(esp,0);W(esp+4,sd_arg);W(esp+8,1);b->reg_esp=esp;b->reg_ecx=R(0x1F82F4);
    if(T60(4)){pthread_mutex_t *const m=section(0x205C00);SK_LOCK(m);sk_held=m;sk_kept++;}
    sub_00115EE0();sk_drop();*b=keep;sd_late_us+=(U)(microseconds()-t);
}
/* T58 (mode 6). 3. The service of the sound streams (sub_00013150, once a step) needs the same lock; half of what the main thread still stood for it (T57). In a race, when the lock is
 * taken, it is done after the lists of the same picture; if the lock is taken then too, with the next step, and that one waits as always. So it is never more than one step late. */
#define SN_CALL(va) do{recomp_func_t f_=recomp_resolve_icall(va);if(f_)f_();else trace("sound: no function %08x",(U)(va));}while(0)
#include "snd58.inc"
extern SN_FN(sub_00013150_o);
static U sp_due;static ptrdiff_t sp_mo;static volatile U sp_calls,sp_off,sp_done,sp_forced;
SN_FN(sub_00013150_b){
    if(sceKernelGetThreadId()==otfp_main){
        sp_calls++;if(sp_due)sp_forced++;
        else if(bp_mode>=6&&cj_wanted()){pthread_mutex_t *const m=section(0x205C00);if(pthread_mutex_trylock(m)){sp_due=1;sp_mo=mo;sp_off++;SN_RET(esp+4,b->reg_eax);}sp_due=0;return sk_run(sub_00013150_o,b,mo,esp,ecx,m);}
        sp_due=0;
    }
    return sub_00013150_o(b,mo,esp,ecx);
}
static void sp_after(void){
    if(!sp_due)return;
    pthread_mutex_t *const m=section(0x205C00);if(pthread_mutex_trylock(m))return;
    sp_due=0;sp_done++;GuestRegisters *const b=ot_bank_get(),keep=*b;const U esp=b->reg_esp-4;W(esp,0);b->reg_esp=esp;sub_00013150_o(b,sp_mo,esp,b->reg_ecx);*b=keep;pthread_mutex_unlock(m);
}
static void sn_tell(void){
    if(sp_calls)trace("STREAM SERVICE calls=%u put off=%u done after the lists=%u waited one step later=%u",sp_calls,sp_off,sp_done,sp_forced);sp_calls=sp_off=sp_done=sp_forced=0;
    if(sn_calls[0])trace("SOUND LOOPS mode=%u calls %u %u %u %u %u, the old way because of odd arguments or mode 5: %u %u %u %u %u",bp_mode,sn_calls[0],sn_calls[1],sn_calls[2],sn_calls[3],sn_calls[4],sn_odd[0],sn_odd[1],sn_odd[2],sn_odd[3],sn_odd[4]);
    for(U i=0;i<5;i++)sn_calls[i]=sn_odd[i]=0;
#ifdef OT_SND_CHECK
    trace("SOUND CHECK same %u %u %u %u %u different %u %u %u %u %u, numbers below 2.4e-38: %u",sn_ok[0],sn_ok[1],sn_ok[2],sn_ok[3],sn_ok[4],sn_bad[0],sn_bad[1],sn_bad[2],sn_bad[3],sn_bad[4],sn_tiny);
#endif
}
#ifdef OT_SND_WHO /* measuring builds: who holds the lock, for how long, and how long the main thread stands */
static struct {U id,n,us,max,blocks;} sw[8];static volatile U sw_owner,sw_depth;static Q sw_t;static volatile U sw_waits,sw_us,sw_wmax;
static int sw_lock(pthread_mutex_t *m){
    const U me=(U)sceKernelGetThreadId();
    if(pthread_mutex_trylock(m)){
        const U o=sw_owner;const Q t=microseconds();
        if((SceUID)me==otfp_main){for(U i=0;i<8;i++)if(sw[i].id==o){sw[i].blocks++;break;}mw_kind=6;mw_sp=(U)(uintptr_t)__builtin_frame_address(0);}
        const int rc=pthread_mutex_lock(m);if(rc)return rc;
        if((SceUID)me==otfp_main){const U e=(U)(microseconds()-t);mw_kind=0;sw_waits++;sw_us+=e;if(e>sw_wmax)sw_wmax=e;if(e>20)TL(TLK_MWAIT,(U)t,e,6);}
    }
    if(!sw_depth++){sw_owner=me;sw_t=microseconds();}return 0;
}
static void sw_unlock_keep(void){if(sw_depth)--sw_depth;}   /* the wait was counted; the time it is held is not */
static int sw_unlock(pthread_mutex_t *m){
    if(sw_depth&&!--sw_depth){const U e=(U)(microseconds()-sw_t),me=sw_owner;for(U i=0;i<8;i++){if(!sw[i].id)sw[i].id=me;if(sw[i].id==me){sw[i].n++;sw[i].us+=e;if(e>sw[i].max)sw[i].max=e;break;}}}
    return pthread_mutex_unlock(m);
}
#endif
static void waits_tell(void){
    sn_tell();
    if(vs_try||sd_calls)trace("WAITS mesh buffer busy=%u swapped=%u third busy=%u not such a mesh=%u | sound work calls=%u put off=%u late_us=%u",vs_try,vs_done,vs_busy,vs_other,sd_calls,sd_late,sd_late_us);
    vs_try=vs_done=vs_busy=vs_other=sd_calls=sd_late=sd_late_us=0;
#ifdef OT_SND_WHO
    if(sw_waits)trace("SOUND LOCK main thread stood %u times, %u us, longest %u",sw_waits,sw_us,sw_wmax);sw_waits=sw_us=sw_wmax=0;
    for(U i=0;i<8&&sw[i].id;i++){if(sw[i].n){SceKernelThreadInfo a={.size=sizeof a};sceKernelGetThreadInfo((SceUID)sw[i].id,&a);trace("SOUND LOCK thread %x%s prio %d core mask %x: held %u times, %u us, longest %u, main thread met it %u times",sw[i].id,(SceUID)sw[i].id==otfp_main?" (main)":"",a.currentPriority,a.currentCpuAffinityMask,sw[i].n,sw[i].us,sw[i].max,sw[i].blocks);}sw[i].n=sw[i].us=sw[i].max=sw[i].blocks=0;}
#endif
}
