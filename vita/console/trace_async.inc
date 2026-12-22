/* T36: a log line costs about 5 ms on the memory card, at times 100. The caller now only writes it into a free slot; a thread with a low priority does
 * the rest. Nothing is lost: with all slots taken the caller writes the line itself, as before. Time, ip and sp at the start of a line are those of the
 * writing; a line that waited more than 20 ms says so at its end. Messages of entry.c itself (stop_game) still go straight to the file. */
#include <stdarg.h>
extern void __real_trace(const char *fmt,...);
#define TA_N 64u
static struct {_Atomic U seq;U at;char s[1012];} ta[TA_N];static _Atomic U ta_head,ta_state;static SceUID ta_sema=-1;   /* state 0 none, 1 starting, 2 runs, 3 failed */
static int ta_thread(SceSize n,void *a){
    (void)n;(void)a;
    for(U k=0;;k++){
        while(atomic_load_explicit(&ta[k%TA_N].seq,memory_order_acquire)!=k+1)sceKernelWaitSema(ta_sema,1,NULL);
        const U late=((U)microseconds()-ta[k%TA_N].at)/1000;
        if(late>20)__real_trace("%s (waited %u ms)",ta[k%TA_N].s,late);else __real_trace("%s",ta[k%TA_N].s);
        atomic_store_explicit(&ta[k%TA_N].seq,k+TA_N,memory_order_release);
    }
    return 0;
}
static void ta_start(void){
    U z=0;if(!atomic_compare_exchange_strong(&ta_state,&z,1))return;
    for(U i=0;i<TA_N;i++)atomic_store(&ta[i].seq,i);
    ta_sema=sceKernelCreateSema("ot_log",0,0,0x10000,NULL);
    const SceUID t=sceKernelCreateThread("ot_log",ta_thread,180,0x8000,0,0,NULL);
    atomic_store(&ta_state,ta_sema>=0&&t>=0&&sceKernelStartThread(t,0,NULL)>=0?2:3);
}
void __wrap_trace(const char *fmt,...){
    va_list v;va_start(v,fmt);
    if(!atomic_load(&ta_state))ta_start();
    if(atomic_load(&ta_state)==2)for(U k=atomic_load(&ta_head);;){
        const int d=(int)(atomic_load_explicit(&ta[k%TA_N].seq,memory_order_acquire)-k);
        if(d<0)break;                                           /* full */
        if(d>0){k=atomic_load(&ta_head);continue;}
        if(!atomic_compare_exchange_weak(&ta_head,&k,k+1))continue;
        ta[k%TA_N].at=(U)microseconds();vsnprintf(ta[k%TA_N].s,sizeof ta[0].s,fmt,v);
        atomic_store_explicit(&ta[k%TA_N].seq,k+1,memory_order_release);sceKernelSignalSema(ta_sema,1);va_end(v);return;
    }
    char s[1012];vsnprintf(s,sizeof s,fmt,v);va_end(v);__real_trace("%s",s);
}
