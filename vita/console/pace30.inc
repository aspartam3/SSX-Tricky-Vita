/* T26: locked 30 pictures a second. The game runs as many 60 Hz steps as are due and then draws one picture; without a limit the pictures come at
 * uneven times (25-36 ms). Here: wait until two steps are due, run exactly the steps that were due then, draw; and the display keeps every picture
 * for at least two refreshes. Steps are never dropped or made longer, so the speed of the game does not change. Calls come from vita/pace30.py. */
#include <psp2/display.h>
extern int __real_sceDisplayWaitVblankStart(void);
static volatile U pace_at;                        /* ms of the last call of the gate: 0 before the main loop runs (the intro videos) */
static _Atomic U pace_shown[4];                   /* pictures that stayed 1, 2, 3 and more refreshes */
#ifdef OT_AUD_STAT
static volatile U pace_worst,pace_long;           /* longest picture in refreshes, pictures of 5 and more */
#endif
static U pace_held;                               /* us the main thread waited for the second step */
#ifdef OT_FPS40
/* 1 and 2 steps in turn make 40 pictures a second. A picture stays on the screen for as many refreshes as the next one has steps. */
static U pace_need=2;volatile U ot_pace_hold=2;
static struct {const void *_Atomic fb;_Atomic U hold;} pace_fb[4];
void ot_pace_picture(const void *fb,U hold){     /* drawing thread, before it hands the picture over */
    if(fb)for(U i=0;i<4;i++){const void *x=atomic_load(&pace_fb[i].fb);if(!x)atomic_store(&pace_fb[i].fb,x=fb);if(x==fb){atomic_store(&pace_fb[i].hold,hold);return;}}
}
static U pace_hold(void){                         /* of the picture that has just come to the screen */
    SceDisplayFrameBuf f={.size=sizeof f};
    if(sceDisplayGetFrameBuf(&f,SCE_DISPLAY_SETBUF_NEXTFRAME)>=0)for(U i=0;i<4;i++)if(atomic_load(&pace_fb[i].fb)==f.base)return atomic_load(&pace_fb[i].hold);
    return 2;
}
#elif defined(OT_FREE)
enum {pace_need=1};
#else
enum {pace_need=2};
#endif
U ot_tick_gate(U made,U run,U size){
    const U due=size?(made+size-run)%size:made-run;
    pace_at=(U)(microseconds()/1000)|1;
    if(due>=pace_need){
#ifdef OT_PICS
        pm_due=due;
#endif
#ifdef OT_FPS40
        ot_pace_hold=pace_need=due>=2?1:2;
#endif
        return due;
    }
    const Q t=microseconds();pause_us(150);pace_held+=(U)(microseconds()-t);
#ifdef OT_SYNC_TEST
    pic_held+=(U)(microseconds()-t);
#endif
    return 0;
}
/* Called by vita2d's display callback after it has queued a picture for the next refresh, and by the direct video player. */
extern void ot_buffer_free(const void *fb);
static int pace_done(int rc){                     /* the picture buffer that was on the screen before is free now */
    static const void *on;SceDisplayFrameBuf f={.size=sizeof f};if(sceDisplayGetFrameBuf(&f,SCE_DISPLAY_SETBUF_NEXTFRAME)>=0&&f.base!=on){if(on)ot_buffer_free(on);on=f.base;}return rc;
}
int __wrap_sceDisplayWaitVblankStart(void){
    int rc=__real_sceDisplayWaitVblankStart();
    pace_calls++;static int last;const U at=pace_at;
    if(!at||(int)((U)(microseconds()/1000)-at)>250)return pace_done(rc);
    const int now=sceDisplayGetVcount();U d=(U)(now-last);last=now;
#ifdef OT_SYNC_TEST
    if(d&&ot_pics&&ot_pic_n<ot_pic_max){ot_pics[ot_pic_n]=(struct OtPic){(U)microseconds(),d,pic_held,pic_waited};ot_pic_n++;}
#endif
    if(d)atomic_fetch_add_explicit(&pace_shown[d>3?3:d-1],1,memory_order_relaxed);
#ifdef OT_AUD_STAT
    if(d>pace_worst)pace_worst=d;if(d>4)pace_long++;
#endif
#ifdef OT_FPS40
    if(pace_hold()<2)return pace_done(rc);
#endif
#ifdef OT_FREE
    return pace_done(rc);
#endif
    return pace_done(__real_sceDisplayWaitVblankStart());
}
static void pace_log(U phase){
#ifdef OT_AUD_STAT
    trace("PSTAT phase=%u worst=%u over4=%u",phase,pace_worst,pace_long);pace_worst=pace_long=0;
#endif
    trace("PACE phase=%u refreshes 1:%u 2:%u 3:%u more:%u held_us=%u",phase,atomic_exchange(&pace_shown[0],0),atomic_exchange(&pace_shown[1],0),atomic_exchange(&pace_shown[2],0),atomic_exchange(&pace_shown[3],0),pace_held);pace_held=0;
}
