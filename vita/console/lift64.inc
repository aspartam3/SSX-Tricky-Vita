/* T64: sj2_up: 0 at 175, 1 somebody is raising it, 2 raised to 150. Whoever raises it writes 2 after the call; only the second helper itself goes back, and it waits for a raise that is under way. */
#ifndef LIFT_API
#define LIFT_API
static int lift_set(int p){return sceKernelChangeThreadPriority(p==175?0:sj_tid2,p);}
static int lift_prio(void){SceKernelThreadInfo i={.size=sizeof i};return sceKernelGetThreadInfo(sj_tid2,&i)<0?-1:i.currentPriority;}
#endif
static volatile U lift_backs,lift_odd;
static void lift_up(U c){                                        /* c: the job (number + 1) somebody waits for */
    if(!__sync_bool_compare_and_swap(&sj2_up,0,1))return;
    __sync_synchronize();
    if(sj2_cur!=c||lift_set(150)<0){__sync_synchronize();sj2_up=0;return;}       /* done meanwhile: nothing to raise */
    __sync_synchronize();sj2_up=2;sj2_ups++;
}
static void lift_back(void){                                     /* the second helper, between two jobs */
    U s,n=0;while((s=sj2_up)==1)if(++n>50)pause_us(20);
    if(s==2){lift_set(175);__sync_synchronize();sj2_up=0;lift_backs++;}
}
