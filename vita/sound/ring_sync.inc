/* T34. The mixer's side of the game's sound loop. */
#include "ot_ring.h"
#include <psp2/io/stat.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/sysmem.h>
volatile uint32_t ot_ring_w;
extern volatile SceUID ot_refill_thread;extern volatile int ot_refill_old;   /* kernel.c */
static const struct {int ahead,even,sync,core3;} ring_sets[6]={{0,0,0,0},{1,0,0,0},{1,1,0,0},{1,0,1,0},{0,0,1,0},{1,0,1,1}};
extern int ot_shadow_core3(int on);   /* kernel.c: 1 when the helper runs there */
#ifndef OT_RING_SET
#define OT_RING_SET 5
#endif
static int ring_set=-1,ring_want=OT_RING_SET;static volatile U ring_empty,ring_waiting;static SceUID ring_sema=-1;
static int rg_start,rg_min;static U rg_stale,rg_waited,rg_gave,rg_last;
void ot_ring_ready(void){if(ring_waiting&&ring_sema>=0)sceKernelSignalSema(ring_sema,1);}
static int ring_look(void){pthread_mutex_lock(&g_state->lock);const int f=ot_ring_fresh();pthread_mutex_unlock(&g_state->lock);return f;}
static void ring_use(void){
    if(ring_set==ring_want||ot_refill_thread<0)return;
    static int told=-1;static U tries;int c=ot_shadow_core3(ring_sets[ring_want].core3);
    if(c<0){if(++tries<400)return;c=0;}                         /* the helper has not started yet; after 2 s: there is none */
    if(ring_sets[ring_want].core3&&!c)ring_want=4;              /* no fourth core (CapUnlocker is missing): only the mixer waits */
    const int s=ring_want,rc=sceKernelChangeThreadPriority(ot_refill_thread,ring_sets[s].ahead?98:ot_refill_old);   /* behind the output thread (97), ahead of the shadow helper (100) and the mixer (101) */
    if(told!=s){told=s;trace("sound setting %c, shadow helper on core %d, refill priority rc=%x",'A'+s,c?3:0,(U)rc);}
    ring_set=s;
}
#ifdef OT_SYNC_TEST
#include "sync_test.inc"
#endif
static void ring_before(void){
#ifdef OT_SYNC_TEST
    st_before();
#endif
    ring_use();rg_waited=rg_gave=rg_stale=0;rg_min=RING_NONE;
    const int s=ring_set<0?0:ring_set;
    if(ring_sets[s].even&&pcmq.n){const U a=(U)microseconds()-rg_last;if(a<3500)pause_us(3500-a);}  /* at most 1.5 times as fast as the device */
    if(ring_sets[s].sync){
        if(ring_sema<0)ring_sema=sceKernelCreateSema("ot_ring",0,0,8,NULL);
        const Q t=microseconds();
        for(;;){
            ring_waiting=1;__sync_synchronize();const int f=ring_look();if(f>=PCM_FRAMES)break;      /* also RING_NONE */
            rg_waited=(U)(microseconds()-t);if((!pcmq.n&&rg_waited>2000)||rg_waited>30000){rg_gave=1;break;}   /* old sound is better than none */
            SceUInt w=1000;sceKernelWaitSema(ring_sema,1,&w);
        }
        ring_waiting=0;
    }
    rg_last=(U)microseconds();rg_start=ring_look();
}
static void ring_step(void){    /* the chip's lock is held; 32 samples are about to be taken */
    const int f=ot_ring_fresh();if(f==RING_NONE)return;if(f<rg_min)rg_min=f;rg_stale+=f>=32?0:f<=0?32:32-f;
}
#ifndef OT_SYNC_TEST
#define ring_after(p,t,d) ((void)0)
#else
static void ring_after(AudioBlock pcm,U t,U dt){st_after(pcm,t,dt);}
#endif
