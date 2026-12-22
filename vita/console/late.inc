/* T50: sub_00105CE0 (sends the finished lists of a picture, about 4.7 ms) on its own thread on core 3. Only in a running race. The main thread waits for its end (ot_late_join)
 * at the start of the next picture, or earlier at a guard: Direct3D library, free, large memset, files. */
#ifndef OT_LATE_ON
#define OT_LATE_ON 1
#endif
static volatile U late_on=OT_LATE_ON;static int late_ok,late_pending;static SceUID late_go=-1,late_fin=-1;static GuestRegisters late_regs;static U late_stack,late_steady,late_w;
static U late_vb[64],late_vbn,late_locks,late_bad;static volatile U late_done,late_spin,late_why[5],late_spins,late_spin_us;
#ifndef OT_BP_MODE
#define OT_BP_MODE 0
#endif
#ifdef OT_BP_CHECK
#define OT_BP_KIND 2u
#else
#define OT_BP_KIND 1u
#endif
static volatile U bp_mode=OT_BP_MODE;volatile U ot_bp_on;   /* mode 0: as T50; 1: + a lock during the sending waits only for the buffer's own fence; 2: + records instead of commands for objects and terrain */
static U late_n,late_wait_us,late_early,late_run_us,late_max;static struct {U ra,n;} late_site[8];
extern void sub_00105CE0(void);
static volatile U late_req;static volatile SceUID late_tid=-1;   /* for the samples */
#include "cj.inc"
/* T56: which core. Only this thread changes its own mask (pin_set leaves it out). late_ran: sendings by the core they really started on; late_lost: found on the wrong core and put right. */
#ifndef OT_LATE_MASK
#define OT_LATE_MASK 0x80000u                          /* the emulator has no core 3: 0x40000u there tests the change itself */
#endif
static U late_prio=101,late_mask=0x80000;static volatile U late_ran[4],late_moved,late_lost,late_refused;
static void late_core(int sending){
    const U pr=T60(2)?99:101;if(pr!=late_prio){sceKernelChangeThreadPriority(0,pr);late_prio=pr;}   /* T60: before the shadow helper (100) */
    const U want=bp_mode>=5?OT_LATE_MASK:0x10000u;if(!sending&&want==late_mask)return;int c=sceKernelGetCpuId();
    if(want!=late_mask){if(sceKernelChangeThreadCpuAffinityMask(late_tid,want)>=0){late_mask=want;late_moved++;c=sceKernelGetCpuId();}else late_refused++;}
    else if(sending&&!(want>>16>>(c&3)&1)){late_lost++;if(sceKernelChangeThreadCpuAffinityMask(late_tid,want)<0)late_refused++;c=sceKernelGetCpuId();}
    if(sending)late_ran[c&3]++;
}
static void *late_thread(void *arg){
    ot_guest_gradual_underflow(NULL);install_stack_watch();sceKernelChangeThreadPriority(0,101);late_tid=sceKernelGetThreadId();      /* below the shadow helper: it waits for its jobs */
    const int rc=sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(),0x80000);
#ifdef OT_PAD_TEST
    late_ok=1;
#else
    late_ok=rc>=0;
#endif
    trace("late sending thread: core 3 rc=%x, %s",rc,late_ok?"on":"off");
    for(;;){
        cj_sleep=1;__sync_synchronize();if(cj_prod==cj_done&&!late_req)sceKernelWaitSema(late_go,1,NULL);
        cj_sleep=0;late_core(0);cj_drain();if(!late_req)continue;
        late_req=0;__sync_synchronize();late_core(1);if(T60(2)&&sj_hold)sj_aside(1);const U on=(U)sceKernelGetCpuId();const Q t=microseconds();cj_left+=cj_prod-cj_done;cj_drain();
        GuestRegisters *const b=ot_bank_get();*b=late_regs;b->reg_esp=late_stack+0x20000-64;
        sub_00105CE0();if(sj_hold){sj_hold=0;__sync_synchronize();sj_aside(0);sceKernelSignalSema(sj_wake,1);}
        if(T61(2)){const U l=sj_head-sj_done;if(l){late_left+=l;late_lefts++;}}else if(ot_shadow_open)ot_shadow_join();ot_in_picture=0;
        const U e=(U)(microseconds()-t);late_run_us+=e;TL(TLK_JOB+3,(U)t,e,on);__sync_synchronize();late_done=1;sceKernelSignalSema(late_fin,1);
    }
    return NULL;
}
static void late_start(void){
    late_stack=alloc_at(0x20040,64,0);late_go=sceKernelCreateSema("ot_late",0,0,4,NULL);late_fin=sceKernelCreateSema("ot_late_fin",0,0,4,NULL);
    pthread_t th;pthread_attr_t attr;pthread_attr_init(&attr);pthread_attr_setstacksize(&attr,0x80000);
    if(!late_stack||late_go<0||late_fin<0||pthread_create(&th,&attr,late_thread,NULL))trace("late sending unavailable");
    pthread_attr_destroy(&attr);
}
static U late_four,late_grid;                      /* pictures in a row in state 4 / handed over before it */
static int late_st;static U late_level(void){                        /* pictures in a row in which the fast paths may run; they need 30. T60: from the start grid (2) and the countdown (3) on */
    const int s=wide_on?wide_state():0;if(s!=late_st){if(s<late_st)late_steady=late_four=0;late_st=s;}   /* back to the grid: a restart, count anew */
    return s==4?(T60(1)?late_steady:late_four):T60(1)&&(s==2||s==3)?late_steady:0;
}
static int late_try0(void){                        /* main thread, in place of sub_00105CE0; 1 = handed over */
    late_level();const int st=wide_on?wide_state():0;if(st<2||st>4){late_steady=late_four=0;ot_bp_on=0;return 0;}
    if(st!=4)late_four=0;
    ot_bp_on=late_level()>=30&&bp_mode>=2?OT_BP_KIND:0;late_steady++;if(st==4)late_four++;
    if(late_level()<30||!late_on||!late_ok||!ot_in_picture||late_pending||!(ot_sj_mode&1))return 0;
    GuestRegisters *const b=ot_bank_get();late_regs=*b;b->reg_esp+=4;late_head1=late_head;late_head=sj_head;late_pending=1;late_done=0;late_n++;if(st!=4)late_grid++;__sync_synchronize();ot_late_bank=b;__sync_synchronize();cj_on=0;if(T59(1)&&sj_tid2>=0&&(sj_claim!=sj_head||(T60(2)&&sj1_job))){sj_hold_left+=sj_head-sj_claim;sj_holds++;sj_hold=1;}late_req=1;__sync_synchronize();sceKernelSignalSema(late_go,1);return 1;
}
static int late_try(void){if(late_try0())return 1;cj_finish();return 0;}   /* the lists are sent at once: their constants first */
static U cj_wanted(void){return bp_mode>=3&&late_level()>=30&&late_on&&late_ok;}
GuestRegisters *volatile ot_late_bank;
#include "waits.inc"
#include "rib59.inc"
#include "tr68.inc"
            /* registers of the main thread while its lists are being sent, else 0 */
static void late_end(void){
    if(!late_pending)return;
    const Q t=microseconds();mw_sp=(U)(uintptr_t)__builtin_frame_address(0);mw_kind=4;sceKernelWaitSema(late_fin,1,NULL);mw_kind=0;__sync_synchronize();ot_late_bank=NULL;late_pending=0;
    for(U i=0;i<late_vbn;i++)if((R(late_vb[i])&0x780000)||R(late_vb[i]+8)){static U told;late_bad++;if(told++<20)trace("LATE LOCK of a buffer the sending used: %x",late_vb[i]);}
    late_vbn=0;
    const U e=(U)(microseconds()-t);late_w+=e;late_wait_us+=e;if(e>late_max)late_max=e;if(e>20)TL(TLK_MWAIT,(U)t,e,4);
}
void ot_late_join(void){const int p=late_pending;late_end();if(p)sj_wait_for(late_head);}   /* a guard: the shadows of that picture too (with T61 they may still be going on) */
static void late_next(void){late_end();sj_wait_for(late_head1);}                            /* the next picture begins: only what lies two pictures back */
/* Lock of a vertex buffer by the main thread during the sending. 1: free at once, as sub_0016B890 would find it (not bound, its last draw is finished); 0: after the end of the sending, the usual way.
 * The command 0x41710 (vertex cache) the library adds is left out: the renderer does not know it. late_end checks afterwards that the sending has not used the buffer either. */
uint32_t ot_late_lock(uint32_t vb,uint32_t fl){
    const U w=R(vb),c=R(0x1776C0);
    if((w&0x780000)||(w&0x70000)==0x50000||late_vbn>=64||!c){late_why[w&0x780000?0:late_vbn>=64?1:2]++;goto wait;}
    if(!(fl&0xA0)){const U l=R(vb+8);if(l){const U now=R(c+0x1C);__sync_synchronize();const U done=R(R(c+0x3F0));if(now-l<now-done){
        late_why[3]++;if(!bp_mode)goto wait;if(bp_mode>=4&&vs_swap(vb))goto free;
        const Q t=microseconds();extern void ot_pause50(void);U ok=0;
        while(!late_done){const U d=R(R(c+0x3F0)),k=R(c+0x1C);if(!(k-l<k-d)){ok=1;break;}ot_pause50();}
        const U e=(U)(microseconds()-t);late_spin_us+=e;late_spins++;TL(TLK_MWAIT,(U)t,e,5);if(!ok){late_why[4]++;goto wait;}}}}
free:
    W(vb+8,0);late_vb[late_vbn++]=vb;late_locks++;return 1;
wait:
    late_early++;ot_late_join();return 0;
}
static __attribute__((used)) void late_guard_c(U ra,U esp){
    if(esp&&R(esp+12)<=1024)return;               /* a small memset: new objects of 400 and 684 bytes in every sixth picture; what the sending reads is freed or cleared in larger pieces */
#ifdef OT_PAD_TEST
    if(esp){static U told;if(told++<60)trace("LATE MEMSET at %x size %u, race state %d",R(esp+4),R(esp+12),wide_state());}
#endif
    late_early++;for(U i=0;i<8;i++){if(!late_site[i].ra)late_site[i].ra=ra;if(late_site[i].ra==ra){late_site[i].n++;break;}}
    ot_late_join();
}
#define LATE_GUARD(first) __asm__ volatile("push {r0-r4,lr}\n" first "\tmov r0,lr\n\tmov r4,sp\n\tbic r3,r4,#7\n\tmov sp,r3\n\tvpush {d0-d7}\n\tvpush {d16-d31}\n\tbl late_guard_c\n\tvpop {d16-d31}\n\tvpop {d0-d7}\n\tmov sp,r4\n\tpop {r0-r4,pc}")
__attribute__((naked)) void ot_late_guard(void){LATE_GUARD("\tmovs r1,#0\n");}
__attribute__((naked)) void ot_late_guard_set(void){LATE_GUARD("\tmov r1,ip\n");}
static void late_tell(void){                      /* once per phase, timer thread */
    const U n=late_n,w=late_wait_us,e=late_early,r=late_run_us,m=late_max;late_n=late_wait_us=late_early=late_run_us=late_max=0;
    if(n)trace("LATE SENDING pictures=%u run_avg=%u wait_avg=%u wait_max=%u early=%u locks=%u bad=%u",n,r/n,w/n,m,e,late_locks,late_bad);late_locks=0;
    if(n)trace("LATE LOCKS bound=%u many=%u odd=%u fence=%u until_the_end=%u spins=%u spin_avg=%u",late_why[0],late_why[1],late_why[2],late_why[3],late_why[4],late_spins,late_spins?late_spin_us/late_spins:0);
    if(n)trace("LATE CORE mode=%u sendings on core 0=%u 1=%u 2=%u 3=%u moved=%u found on the wrong core=%u refused=%u",bp_mode,late_ran[0],late_ran[1],late_ran[2],late_ran[3],late_moved,late_lost,late_refused);
    for(U i=0;i<4;i++)late_ran[i]=0;late_moved=late_lost=late_refused=0;
    if(late_grid||sj1_moves||sj1_saved)trace("T60 sendings before the start=%u, shadow job in hand moved to core 2=%u, signals saved=%u, mesh table: hits=%u new=%u DIFFERENT=%u, sound lock kept=%u let go=%u",late_grid,sj1_moves,sj1_saved,cm_hit,cm_new,cm_diff,sk_kept,sk_gone);if(sk_c[0])trace("T60 sound lock let go for kernel calls %u:%u %u:%u %u:%u %u:%u",sk_n[0],sk_c[0],sk_n[1],sk_c[1],sk_n[2],sk_c[2],sk_n[3],sk_c[3]);late_grid=sj1_moves=sj1_saved=cm_hit=cm_new=sk_kept=sk_gone=0;
    if(late_lefts||sj2_ups||sj_same||sj_low)trace("T61 sendings done before their shadows=%u, jobs left then=%u, waited for the same buffer=%u, second helper lifted=%u, sending thread waited below the helper=%u",late_lefts,late_left,sj_same,sj2_ups,sj_low);
    trace("second helper: priority now %d, state %u, put back %u times, found raised without a mark %u",lift_prio(),sj2_up,lift_backs,lift_odd);lift_backs=0;late_lefts=late_left=sj_same=sj2_ups=sj_low=0;
    cj_tell();waits_tell();rb_tell();tr_tell();late_spins=late_spin_us=0;for(U i=0;i<5;i++)late_why[i]=0;
    {extern U ot_bp_stat[16];U *b=ot_bp_stat;if(b[0]+b[2]+b[3]+b[4])trace("RECORDS objects: calls joined to the record before=%u started anew=%u without texture=%u | terrain near=%u refused=%u far=%u refused=%u | anew because: other draw or start=%u commands between=%u state waiting=%u flags=%x",b[1],b[0],b[2],b[4],b[3],b[6],b[5],b[8],b[9],b[10],b[11]);memset(b,0,sizeof ot_bp_stat);}
    for(U i=0;i<8&&late_site[i].ra;i++)trace("LATE GUARD at %08x n=%u",late_site[i].ra,late_site[i].n);
    memset(late_site,0,sizeof late_site);
}
