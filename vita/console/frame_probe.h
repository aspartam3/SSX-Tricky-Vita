/* Opt-in console diagnostics for stock-clock OpenTricky. One compact line
 * every ~2 s of visible game scenes. No threads, extra buffers or per-draw
 * timers; movies and empty presents never enter an FPS sample. */
#include <stdatomic.h>
#ifndef OT_GXM
/* Kernel TU. The first guest spawn runs synchronously on the entry thread. */
SceUID otfp_main;
_Alignas(64) _Atomic U otfp_waits[4];
static U otfp_class(U n, const U *a) {
    switch(n) {
    case 99: case 151: return 2;
    case 158: case 235: return 1;
    case 159: case 233: case 234:
        return (*a == 0x174b30+0x24f0 || *a == 0x174b30+0x2500) ? 0 : 1;
    case 277: return 3;
    default: return 4;
    }
}
static U otfp_service(U n,U *a) {
    U k=otfp_class(n,a);
    if(k==4 || g_xbox_tib_va!=0x4110000u) return service(n,a);
    Q start=microseconds();
    U result=service(n,a);
    atomic_fetch_add_explicit(otfp_waits+k,(U)(microseconds()-start),memory_order_relaxed);
    return result;
}
#else
/* Render TU. One writer: the existing timer/command thread. */
extern SceUID otfp_main;
extern _Atomic U otfp_waits[4];
typedef struct { Q wait,swap,tex; U draws,drops; } OTFPScene;
static OTFPScene otfp_last;
static struct {
    Q t0,parse_at,last_tick,last_frame,main_raw,render_raw;
    U gap_max,late_ticks,num_submit,wait0[4],cmd0;
    U frames,pump,wait,swap,tex,draws,drops,verts,tris,vis,fallback;
    U accepted,inside_game,xforms;
} otfp;
static void otfp_tick(void) {
    Q now=microseconds(), gap=now-otfp.last_tick;
    if(otfp.last_tick && gap<UINT32_MAX) {
        if(gap>otfp.gap_max) otfp.gap_max=(U)gap;
        if(gap>16667) otfp.late_ticks++;
    }
    otfp.last_tick=now;
}
static void otfp_start(Q now) { otfp.parse_at=now; otfp.num_submit++; }
static void otfp_close(Q now) {
    if(otfp.parse_at) otfp.pump+=(U)(now-otfp.parse_at);
    otfp.parse_at=0;
}
static void otfp_reset(void) {
    Q stamp=otfp.parse_at;
    otfp=(__typeof__(otfp)){.parse_at=stamp};
}
static void otfp_scene(U seq,Q wait,Q swap,Q tex,U draws,U drops) {
    OTFPScene prev=otfp_last;
    otfp_last=seq%120u ? (OTFPScene){wait,swap,tex,draws,drops} : (OTFPScene){0};
    if(!otfp.inside_game) { otfp_reset(); return; }
    otfp.accepted=1;
    otfp.wait+=(U)(wait-prev.wait); otfp.swap+=(U)(swap-prev.swap);
    otfp.tex+=(U)(tex-prev.tex); otfp.draws+=draws-prev.draws; otfp.drops+=drops-prev.drops;
}
static Q otfp_raw(SceUID id) {
    SceKernelThreadInfo info={.size=sizeof(info)};
    return sceKernelGetThreadInfo(id,&info)==0 ? info.runClocks : UINT64_MAX;
}
static long long otfp_diff(Q now,Q prev) {
    return (now==UINT64_MAX || prev==UINT64_MAX || now<prev) ? -1LL : (long long)(now-prev);
}
static void otfp_frame(U frame,U commands,U vertices,U tris,U vis) {
    Q now=microseconds();
    otfp_close(now);
    if(!otfp.accepted || !vis) {
        otfp_reset(); otfp.parse_at=now; return;
    }
    otfp.accepted=otfp.inside_game=0;
    Q elapsed=now-otfp.t0;
    if(otfp.t0 && now-otfp.last_frame>5000000) {
        otfp_reset(); otfp.parse_at=now; return;
    }
    otfp.last_frame=now;
    if(otfp.t0) {
        otfp.frames++; otfp.verts+=vertices; otfp.tris+=tris; otfp.vis+=vis;
        if(elapsed<2000000 && otfp.frames<180) { otfp.parse_at=now; return; }
    }
    Q main_roc=otfp_raw(otfp_main),timer_roc=otfp_raw(0);
    U w[4];
    for(int j=0;j<4;j++) w[j]=atomic_load_explicit(otfp_waits+j,memory_order_relaxed);
    if(otfp.t0) {
        trace("FPSP flip=%u n=%u wall=%llu parse=%u wait=%u swap=%u upload=%u submits=%u cmd=%u draws=%u drops=%u vertices=%u triangles=%u visible=%u xforms=%u fallback=%u tickmax=%u late=%u mainRaw=%lld timerRaw=%lld fence=%u events=%u delay=%u locks=%u",
            frame,otfp.frames,(unsigned long long)elapsed,otfp.pump,otfp.wait,otfp.swap,otfp.tex,
            otfp.num_submit,commands-otfp.cmd0,otfp.draws,otfp.drops,
            otfp.verts,otfp.tris,otfp.vis,otfp.xforms,otfp.fallback,otfp.gap_max,otfp.late_ticks,
            otfp_diff(main_roc,otfp.main_raw),otfp_diff(timer_roc,otfp.render_raw),
            w[0]-otfp.wait0[0],w[1]-otfp.wait0[1],w[2]-otfp.wait0[2],w[3]-otfp.wait0[3]);
    }
    otfp_reset(); otfp.t0=otfp.last_frame=otfp.parse_at=now;
    otfp.cmd0=commands; otfp.main_raw=main_roc; otfp.render_raw=timer_roc;
    for(int j=0;j<4;j++) otfp.wait0[j]=w[j];
}
#endif

