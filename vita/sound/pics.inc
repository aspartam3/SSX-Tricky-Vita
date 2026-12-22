/* OT_PICS (test builds): one record per picture from the main thread, one per scene from the drawing thread, one per scene from the GPU's clock.
 * Written to ux0:/data/SSXTricky/pics.bin once per phase by the timer thread (core 0). Read by pics45.py. Times in us. */
#pragma once
#define PIC_MAX 1024u
struct PicMain {U t,steps,step_us,render_us,pace_us,w_shadow,w_get,w_fence,jobs,post_first,post_last,join_first,helper_us,due;};   /* post/join: from the start of the drawing part, 0 = none */
struct PicDraw {U t,serial,wall_us,idle_us,gpu_us,swap_us,draws,tris,cmd,sj_us;};                                                 /* busy = wall - idle - gpu - swap */
struct PicGpu {U t,serial,busy_us,geo_us,pix_us,held;};
extern struct PicMain ot_pic_main[PIC_MAX];extern struct PicDraw ot_pic_draw[PIC_MAX];extern struct PicGpu ot_pic_gpu[PIC_MAX];
extern _Atomic U ot_pic_mn,ot_pic_dn,ot_pic_gn;extern volatile U ot_draw_idle;
/* T48: the timeline. One record per piece of work or wait, put down when it ends, all threads and the GPU on the same clock. Kind 3 in pics.bin, read by tl48.py. */
#define TL_MAX 32768u
struct TlRec {U t,us,what;};                                     /* start, length, kind<<24 | number */
enum {TLK_STEP=1,TLK_DRAW,TLK_PACE,TLK_MWAIT,                     /* main thread; MWAIT: 1 shadow, 2 room in the command ring, 3 fence */
      TLK_GPUWAIT=8,TLK_IDLE,TLK_SWAP,TLK_SJWAIT,TLK_SCENE,       /* drawing thread */
      TLK_JOB=16,                                                 /* +0 helper, +1 main thread, +2 drawing thread */
      TLK_GEO=24,TLK_PIX,TLK_MIX=32};
extern struct TlRec ot_tl[TL_MAX];extern _Atomic U ot_tl_n;
static inline void tl_put(U kind,U t,U us,U arg){const U i=atomic_fetch_add_explicit(&ot_tl_n,1,memory_order_relaxed)%TL_MAX;ot_tl[i]=(struct TlRec){t,us,kind<<24|(arg&0xffffff)};}
