/* Stock Vita GPU path. All sceGxm work is owned by the command pump, including
 * video. The guest pointer is never handed to GXM. libvita2d (MIT) supplies
 * its stock precompiled shaders; no runtime compiler or external plugin. */
#include <vita2d.h>
#include <utils.h>
#include <shared.h>
#ifdef OT_MEDIA_LAB
#include <stdatomic.h>
static atomic_int movie_owns_screen;
void gx_movie_owns_screen(int on){atomic_store(&movie_owns_screen,on);}
#endif
#define MIB (1024u*1024u)
#ifdef OT_NATIVE
static int nat_full(void);static void nat_leave(void);static void nat_frame(void);static void nat_init(void);static void nat_report(void);
static U bytes(U fmt);static void attrib(U i,U fmt,B *p);
#endif
#define N_MAPS 1536
typedef struct Cached {
    U key,hash,dim,age;
    vita2d_texture view;
} Cached;
static Cached maps[N_MAPS];
static B *atlas;
static SceUID atlas_id;
static U capacity,used,serial,clear_px,clear_part,clear_h,clear_v,clear_pc,misses,drops,drawcalls,in_scene;
static SceGxmContext *context;
static Q wait_time,submit_time,pump_time,upload_time;
#ifdef OT_A3
static U dropped_movie,movie_frames,movie_tex_errors,cache_resets,decode_bytes;
static Q movie_copy_us;
#endif
static unsigned char *vpool;
static U verts,lasttint;
static vita2d_texture *bound;
#ifdef OT_DRAW_CHECK
static U draw_error_counts[4],first_draw_errors;
void ot_gxm_record_error(unsigned op,int rc){
    if(op<4)draw_error_counts[op]++;
    if(first_draw_errors++<12)
        trace("GXM API status op=%u code=%08x scene=%u texture=%08x fmt=%u depth=%x alpha=%x blend=%x:%x",
              op,(U)rc,serial,tex.base,tex.fmt,REG(0x354),REG(0x300),REG(0x344),REG(0x348));
}
#endif
static U movie_pixels[640*480] __attribute__((aligned(64)));
static volatile U movie_pending;
static pthread_mutex_t movie_lock=PTHREAD_MUTEX_INITIALIZER;
void gx_movie(const B *source,U pitch){
#ifdef OT_A3
    Q began=microseconds();
#endif
    pthread_mutex_lock(&movie_lock);
#ifdef OT_A3
    if(movie_pending)dropped_movie++;
#endif
    for(U y=0;y<480;y++){
        const U *src=(const U*)(source+y*pitch);
        U *dst=movie_pixels+y*640;
        for(U x=0;x<640;x++)dst[x]=swaprb(src[x])|0xff000000u;
    }
    movie_pending=1;
#ifdef OT_A3
    movie_copy_us+=microseconds()-began;
#endif
    pthread_mutex_unlock(&movie_lock);
}
void gx_init(void){
    if(vita2d_init_advanced(14*MIB) /* GX_POOL */<=0||!(context=vita2d_get_context()))stop_game(14);
    vita2d_set_vblank_wait(1);
#ifdef OT_NATIVE
    nat_classes();nat_init();
#endif
    for(capacity=28*MIB;capacity>=8*MIB;capacity-=4*MIB){
        atlas=gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,capacity,64,SCE_GXM_MEMORY_ATTRIB_READ,&atlas_id);
        if(atlas)break;
    }
    if(!atlas)stop_game(15);
    trace("GXM ready: stock clock, pool 14 MiB, atlas %u MiB",capacity/MIB);
}
static SceGxmDepthFunc z_func=(SceGxmDepthFunc)-1;
static void gx_z(U test,U write){
#ifdef OT_A3
    // The Xbox comparison codes 0x200..0x207 have the same order.
    SceGxmDepthFunc func=test?(SceGxmDepthFunc)((REG(0x354)&7)<<22):SCE_GXM_DEPTH_FUNC_ALWAYS;
#else
    SceGxmDepthFunc func=test?SCE_GXM_DEPTH_FUNC_LESS_EQUAL:SCE_GXM_DEPTH_FUNC_ALWAYS;
#endif
    static U last_write=~0u;
    if(z_func==func&&last_write==write)return;
    z_func=func;last_write=write;
    SceGxmDepthWriteMode w=write?SCE_GXM_DEPTH_WRITE_ENABLED:SCE_GXM_DEPTH_WRITE_DISABLED;
    sceGxmSetFrontDepthFunc(context,func);
    sceGxmSetBackDepthFunc(context,func);
    sceGxmSetFrontDepthWriteEnable(context,w);
    sceGxmSetBackDepthWriteEnable(context,w);
}
#ifdef OT_SELF_SHOT                                             /* test aid: shot.req in the data folder -> shot.raw (960x544 RGBA of the last finished picture) */
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
/* A thread of its own looks for the request once a second. Until T28a gx_begin did it before every 10th picture, after waiting for the GPU. */
static _Atomic int shot_wanted;
static int shot_thread(SceSize a,void *b){
    (void)a;(void)b;
    for(;;){SceIoStat st;sceKernelDelayThread(1000000);if(sceIoGetstat("ux0:/data/SSXTricky/shot.req",&st)>=0)atomic_store(&shot_wanted,1);}
    return 0;
}
static void shot_start(void){
    SceUID t=sceKernelCreateThread("ot_shot",shot_thread,160,0x2000,0,0x80000,NULL);if(t<0)t=sceKernelCreateThread("ot_shot",shot_thread,160,0x2000,0,0x10000,NULL);
    int rc=t<0?t:sceKernelStartThread(t,0,NULL);if(rc<0)trace("SELF SHOT thread unavailable %08x",(U)rc);
}
static void self_shot(void){
    static const char req[]="ux0:/data/SSXTricky/shot.req";
    SceUID f=sceIoOpen(req,SCE_O_RDONLY,0);if(f<0)return;
    sceIoClose(f);const void *p=vita2d_get_current_fb();
    f=sceIoOpen("ux0:/data/SSXTricky/shot.raw",SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0666);
    if(f>=0){if(p)sceIoWrite(f,p,960*544*4);sceIoClose(f);}
    sceIoRemove(req);trace("SELF SHOT scene=%u",serial);
}
#endif
/* Two frames in flight: the CPU builds one picture while the GPU draws the one before. Per-frame memory (vita2d's pool, the native ring) has two
 * halves; a half is written again only after the GPU has signalled the end of the frame that used it. Anything older than that (texture heaps,
 * which only grow) is reclaimed after a full wait. */
#define GX_POOL (14*MIB)
#ifdef OT_PICS
#include "pics.inc"
static U pd_wait,pd_swap;
static void pd_scene(void);
#endif
static volatile unsigned *gx_signal;static SceGxmNotification gx_fence[2];static U gx_half;
extern volatile SceUID ot_draw_thread;
static U gx_pool_left(void){U n=vita2d_pool_free_space(),r=gx_half?0:GX_POOL/2;return n>r?n-r:0;}
static int gp_clip(void);static void gp_begin(void),gp_end(void),gp_swap(void);
/* T37: shape of the pictures. The marker in the command stream sets wide_next; it counts from the next scene on. 16:9 = the same coordinates (a 4:3 picture
 * of 724 columns), drawn through a viewport wider by 960/724, so every shader and the old path stay as they are. */
static U wide_now,wide_last;
static void gx_begin(void){
    wide_last=wide_now;wide_now=wide_next;
    Q ts=microseconds();
    if(!gx_signal){gx_signal=sceGxmGetNotificationRegion();ot_draw_thread=sceKernelGetThreadId();}
    gx_half=(serial+1)&1;
    ot_draw_stage=1;if(gx_fence[gx_half].address)sceGxmNotificationWait(&gx_fence[gx_half]);
    ot_draw_stage=2;
#ifdef OT_SELF_SHOT
    static int shot_on;if(!shot_on){shot_on=1;shot_start();}
    const int shot=atomic_exchange(&shot_wanted,0);
#endif
    if(used>capacity*7/8||nat_full()
#ifdef OT_SELF_SHOT
        ||shot
#endif
        )vita2d_wait_rendering_done();
    wait_time+=microseconds()-ts;ot_draw_stage=3;
#ifdef OT_PICS
    {const U e=(U)(microseconds()-ts);pd_wait+=e;if(e>20)tl_put(TLK_GPUWAIT,(U)ts,e,serial);}
#endif
#ifdef OT_SELF_SHOT
    if(shot)self_shot();
#endif
    if(used>capacity*7/8){
        memset(maps,0,sizeof(maps));used=0;
#ifdef OT_A3
        cache_resets++;
#endif
    }
    serial++;in_scene=1;
#ifdef OT_NATIVE
    nat_frame();
#endif
    ot_draw_stage=4;vita2d_start_drawing();ot_draw_stage=5;
    sceGxmSetViewport(context,480.f,wide_now?480.f*960.f/724.f:480.f,272.f,-272.f,.5f,.5f);
    if(gx_half)vita2d_pool_memalign(GX_POOL/2,64);
    vita2d_set_blend_mode_add(0);
    gx_z(0,1);
    vita2d_set_clear_color(clear_px|0xff000000u);
    vita2d_clear_screen();
    gx_z(0,0);
    if(clear_part){                                         /* letterbox: the game clears only its picture area */
        float x0=118+(clear_h&0xffff)*(724/640.f),x1=118+((clear_h>>16)+1)*(724/640.f),y0=(clear_v&0xffff)*(544/480.f),y1=((clear_v>>16)+1)*(544/480.f);
        if(x1>842)x1=842;if(y1>544)y1=544;
        if(x1>x0&&y1>y0)vita2d_draw_rectangle(x0,y0,x1-x0,y1-y0,clear_pc|0xff000000u);
        static U told;if(!told){told=1;trace("clear rectangle %08x %08x colour %08x",clear_h,clear_v,clear_pc);}
    }
    verts=0;gp_begin();
}
#ifdef NR_OPTS
static Q nr_end;static U nr_want;
#endif
static void gx_end(void){
    if(!in_scene)return;
#ifdef OT_NATIVE
    nat_leave();
#endif
    vita2d_set_blend_mode_add(0);
    gx_z(0,0);
    gx_fence[gx_half]=(SceGxmNotification){gx_signal+gx_half,serial};
    SceGxmNotification vn={gx_signal+2+gx_half,serial};gp_end();
    ot_draw_stage=6;sceGxmEndScene(context,&vn,&gx_fence[gx_half]);
#ifdef NR_OPTS
    nr_end=microseconds();nr_want=serial;
#endif
    ot_draw_stage=7;        /* vita2d_end_drawing() with a signal */
    Q ts=microseconds();
#ifdef OT_MEDIA_LAB
    if(!atomic_load(&movie_owns_screen))
#endif
    {vita2d_swap_buffers();gp_swap();}ot_draw_stage=8;
    submit_time+=microseconds()-ts;
    in_scene=0;
#ifdef OT_PICS
    {const U e=(U)(microseconds()-ts);pd_swap+=e;if(e>20)tl_put(TLK_SWAP,(U)ts,e,serial);}pd_scene();
#endif
#ifdef OT_DRAW_CHECK
    if(serial%30==0){
        trace("GXM API last 30 scenes draw=%u bind_tex=%u reserve_vtx=%u reserve_frag=%u",
              draw_error_counts[0],draw_error_counts[1],draw_error_counts[2],draw_error_counts[3]);
        memset(draw_error_counts,0,sizeof(draw_error_counts));
    }
#endif

#ifdef OT_FRAME_PROBE
    otfp_scene(serial,wait_time,submit_time,upload_time,drawcalls,drops);
#endif
    if(serial%120==0){
        trace("GXM 120 scenes draws=%u decodes=%u drops=%u pump_wall_us=%u gpu_wait_us=%u swap_us=%u",drawcalls,misses,drops,(U)pump_time,(U)wait_time,(U)submit_time);
#ifdef OT_A3
        trace("GXM detail tex_upload_us=%u tex_upload_bytes=%u atlas_resets=%u atlas_used=%u",
              (U)upload_time,decode_bytes,cache_resets,used);
#ifdef OT_NATIVE
        nat_report();
#endif
        cache_resets=decode_bytes=0;upload_time=0;
#endif
        drawcalls=misses=drops=0;pump_time=wait_time=submit_time=0;
    }
}
static void gx_pump_movie(void){
#ifdef OT_MEDIA_LAB
    if(atomic_load(&movie_owns_screen))return;
#endif
    if(!movie_pending||in_scene)return;
    gx_begin();
    U *pixels=vita2d_pool_memalign(sizeof(movie_pixels),64);
    if(pixels){
        pthread_mutex_lock(&movie_lock);
        memcpy(pixels,movie_pixels,sizeof(movie_pixels));movie_pending=0;
        pthread_mutex_unlock(&movie_lock);
        vita2d_texture movie={0};
        int rc=sceGxmTextureInitLinear(&movie.gxm_tex,pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,640,480,1);
        if(!rc)vita2d_draw_texture_scale(&movie,118.f,0,724.f/640.f,544.f/480.f);
#ifdef OT_A3
        movie_tex_errors+=(rc<0);
        if(++movie_frames%30==0){
            pthread_mutex_lock(&movie_lock);
            U dropped=dropped_movie;Q copy=movie_copy_us;movie_copy_us=0;dropped_movie=0;
            pthread_mutex_unlock(&movie_lock);
            trace("movie 30 presents superseded=%u tex_errors=%u rgb_stage_us=%llu",
                   dropped,movie_tex_errors,(unsigned long long)copy);
            movie_tex_errors=0;
        }
#endif
    }
    gx_end();
}
static U quickhash(const Map *m){
    U hash=2166136261u;
    U bc=m->fmt==12||m->fmt==14||m->fmt==15;
    U span=bc?((m->w+3)/4)*((m->h+3)/4)*(m->fmt==12?8:16):m->stride*m->h*m->px;
    for(U i=0;i<8;i++){
        U v=0,at=i*(span/8);
        memcpy(&v,ram+m->base+at,span-at>=4?4:span-at);
        hash=(hash^v)*16777619u;
    }
    return hash;
}
static vita2d_texture *gx_texture(void){
    U key=tex.base|(tex.fmt<<26),hash=quickhash(&tex),dim=tex.w*65536+tex.h;
    U l=((key*2654435761u)>>16)%N_MAPS;
    Cached *c=NULL;
    for(U j=0;j<12;j++){
        Cached *q=&maps[(l+j)%N_MAPS];
        if(q->key==key&&q->dim==dim&&q->hash==hash){q->age=serial;return &q->view;}
        if(!c||c->age>q->age)c=q;
        if(!q->key)break;
    }
    U width=(tex.w+7)&~7u,bytes=(width*tex.h*4+63)&~63u;
    if(!c||bytes>capacity-used){drops++;return NULL;}
    U *dst=(U*)(atlas+used);
#ifdef OT_A3
    Q started=microseconds();
    decode_bytes+=bytes;
#endif
    used+=bytes;misses++;
    if(tex.fmt==12||tex.fmt==14||tex.fmt==15){
        U unit=tex.fmt==12?8:16;
        for(U y=0;y<tex.h;y+=4)for(U x=0;x<tex.w;x+=4){
            U scratch[16];
            B *base=ram+tex.base+((y/4)*((tex.w+3)/4)+x/4)*unit;
            if(tex.fmt==12)bcdec_bc1(base,scratch,16);
            else if(tex.fmt==14)bcdec_bc2(base,scratch,16);
            else bcdec_bc3(base,scratch,16);
            for(U k=0;k<4&&y+k<tex.h;k++)memcpy(dst+(y+k)*width+x,scratch+4*k,16);
        }
    }else{
        for(U y=0;y<tex.h;y++)for(U x=0;x<tex.w;x++)
            dst[y*width+x]=texel(x,y);
    }
    int rc=sceGxmTextureInitLinear(&c->view.gxm_tex,dst,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,tex.w,tex.h,1);
#ifdef OT_A3
    upload_time+=microseconds()-started;
#endif
    if(rc<0){c->key=0;drops++;return NULL;}
    c->key=key;c->hash=hash;c->dim=dim;c->age=serial;
    sceGxmTextureSetMagFilter(&c->view.gxm_tex,SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetMinFilter(&c->view.gxm_tex,SCE_GXM_TEXTURE_FILTER_LINEAR);
    if(!tex.linear){
        sceGxmTextureSetUAddrMode(&c->view.gxm_tex,SCE_GXM_TEXTURE_ADDR_REPEAT);
        sceGxmTextureSetVAddrMode(&c->view.gxm_tex,SCE_GXM_TEXTURE_ADDR_REPEAT);
    }
    return &c->view;
}
static void gx_flush(void){
    if(!verts)return;
    if(bound)vita2d_draw_array_textured(bound,SCE_GXM_PRIMITIVE_TRIANGLES,(const vita2d_texture_vertex*)vpool,verts,lasttint);
    else vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES,(const vita2d_color_vertex*)vpool,verts);
    drawcalls++;verts=0;vpool=NULL;
}
static void gx_triangle(Vert a,Vert b,Vert c){
    if(!in_scene)gx_begin();
    if(!verts){
#ifdef OT_NATIVE
        nat_leave();
#endif
        if(gx_pool_left()<4096){drops++;return;}
        lasttint=a.c;
        bound=tex.base?gx_texture():NULL;
        if(!REG(0x304)||REG(0x348)==0)lasttint|=0xff000000u;
        // Do not write an opaque substitute for a failed texture or use its depth.
        if(tex.base&&!bound)return;
        gx_z(REG(0x30c)&&REG(0x354)!=0x207,REG(0x30c)&&REG(0x35c));
#ifdef OT_A3
        extern void ot_set_blend_mode(unsigned int);
        const U blend_src=REG(0x344),blend_dst=REG(0x348);
        if(!REG(0x304)||(blend_src==1&&!blend_dst))ot_set_blend_mode(2);
        else if(blend_dst==1&&blend_src==0){bound=NULL;return;}
        else if(blend_dst==1&&blend_src==0x302)ot_set_blend_mode(3);
        else ot_set_blend_mode(blend_dst==1);
#else
        vita2d_set_blend_mode_add(REG(0x304)&&REG(0x348)==1);
#endif
        // Each vertex occupies at most 20 bytes. Stream only as many as the draw uses.
        vpool=NULL;
    }
    U size=bound?sizeof(vita2d_texture_vertex):sizeof(vita2d_color_vertex);
    if(gx_pool_left()<size*3+512){drops++;return;}
    void *ptr=vita2d_pool_memalign(size*3,4);
    if(!ptr){drops++;return;}
    if(!vpool)vpool=ptr;
    Vert vs[3]={a,b,c};
    for(U i=0;i<3;i++){
        Vert p=vs[i];
        float x=p.x*(724.f/320.f)+118,y=p.y*(544.f/240.f),z=1.f-clamp(p.z/16777215.f);
        if(bound){
            float u=tex.linear?p.u/tex.w:p.u,v=tex.linear?p.v/tex.h:p.v;
            ((vita2d_texture_vertex*)ptr)[i]=(vita2d_texture_vertex){x,y,z,u,v};
        }else{
            U col=p.c;
            if(!REG(0x304)||!REG(0x348))col|=0xff000000u;
            else if(REG(0x344)==0&&REG(0x348)==0x302)col=(~p.c)&0xff000000u;
            ((vita2d_color_vertex*)ptr)[i]=(vita2d_color_vertex){x,y,z,col};
        }
    }
    verts+=3;if(verts>=65532)gx_flush();
}
#ifdef OT_NATIVE
#include "native.inc"
#include "gputime.inc"
#ifdef OT_PICS
static void pd_scene(void){                       /* drawing thread, after a picture is handed over */
    static U at,idle,d0,t0;static U c0;const U now=(U)microseconds(),i=ot_draw_idle,d=nat_f.draws,t=nat_f.tris;if(d<d0)d0=t0=0;       /* nat_report starts them again */
    const U k=atomic_load_explicit(&ot_pic_dn,memory_order_relaxed);tl_put(TLK_SCENE,at,now-at,serial);
    extern volatile U ot_draw_sj;static U sj0;const U sj=ot_draw_sj;
    ot_pic_draw[k%PIC_MAX]=(struct PicDraw){now,serial,now-at,i-idle,pd_wait,pd_swap,d-d0,t-t0,(cmd-c0)|(nat_65?1u<<31:0),sj-sj0};sj0=sj;atomic_store_explicit(&ot_pic_dn,k+1,memory_order_release);
    at=now;idle=i;d0=d;t0=t;c0=cmd;pd_wait=pd_swap=0;
}
#endif
#endif
#ifdef OT_EMU_PROBE
static void snapshot_gxm(void){
    static U count;
    if(frames<330||frames%30||count>=36)return;
    count++;
    vita2d_wait_rendering_done();
    const U *base=vita2d_get_current_fb();
    SceDisplayFrameBuf info={.size=sizeof info};
    if(sceDisplayGetFrameBuf(&info,SCE_DISPLAY_SETBUF_NEXTFRAME)<0||!base)return;
    U stride=info.pitch;
    if(stride<960||stride>2048)return;
    char path[85];
#ifdef OT_MEDIA_LAB
    snprintf(path,sizeof path,DATA_DIR "media-gxm-%05u.ppm",frames);
#else
    snprintf(path,sizeof path,DATA_DIR "gxm-%05u.ppm",frames);
#endif
    FILE *f=fopen(path,"wb");
    if(!f)return;
    fputs("P6\n960 544\n255\n",f);
    B row[960*3];
    for(U i=0;i<544;i++){
        const U *line=base+i*stride;
        for(U j=0;j<960;j++){U px=line[j];row[j*3]=px;row[j*3+1]=px>>8;row[j*3+2]=px>>16;}
        fwrite(row,1,sizeof row,f);
    }
    fclose(f);
    trace("emulator-only Frame %u capture complete",frames);
}
#endif
static void gx_present(void){
    gx_flush();
    if(in_scene){
#ifdef OT_NATIVE
        nat_leave();
#endif
        // Prevent overscan geometry from intruding into the two 4:3 side mattes.
        if(!wide_now&&gx_pool_left()>512){
            vita2d_set_blend_mode_add(0);gx_z(0,0);
            vita2d_draw_rectangle(0,0,118,544,0xff000000u);
            vita2d_draw_rectangle(842,0,118,544,0xff000000u);
        }
        gx_end();
#ifdef OT_EMU_PROBE
        snapshot_gxm();
#endif
    }
}

#ifdef OT_MEDIA_LAB
#include <arm_neon.h>
/* NV12 limited-range BT.601 to the same ABGR texture format already exercised
   by the legacy movie presenter. Work in eight pixels per vector. */
static void gx_video_row(B *out,const B *y,int16x8_t u,int16x8_t v){
    int16x8_t yy=vreinterpretq_s16_u16(vmovl_u8(vqsub_u8(vld1_u8(y),vdup_n_u8(16))));
    int16x8_t base=vmulq_n_s16(yy,74);
    uint8x8x4_t c;
    c.val[0]=vqrshrun_n_s16(vqaddq_s16(base,vmulq_n_s16(v,102)),6);
    c.val[1]=vqrshrun_n_s16(vsubq_s16(vsubq_s16(base,vmulq_n_s16(u,25)),vmulq_n_s16(v,52)),6);
    c.val[2]=vqrshrun_n_s16(vqaddq_s16(base,vmulq_n_s16(u,129)),6);
    c.val[3]=vdup_n_u8(255);
    vst4_u8(out,c);
}
static void gx_convert_video(B *dst,const B *src,U width,U height){
    const B *uv=src+width*height;
    for(U y=0;y<height;y+=2)for(U x=0;x<width;x+=16){
        uint8x8x2_t p=vld2_u8(uv+y/2*width+x);
        uint8x8x2_t uu=vzip_u8(p.val[0],p.val[0]),vv=vzip_u8(p.val[1],p.val[1]);
        for(U i=0;i<2;i++){
            int16x8_t u=vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(uu.val[i])),vdupq_n_s16(128));
            int16x8_t v=vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(vv.val[i])),vdupq_n_s16(128));
            U at=y*width+x+i*8;
            gx_video_row(dst+at*4,src+at,u,v);
            gx_video_row(dst+(at+width)*4,src+at+width,u,v);
        }
    }
}
static U *movie_scan;
static U movie_side;
static U scaled_pixels[576u*432u] __attribute__((aligned(64)));
static int gx_native_draw(const B *nv12,U width,U height){
    if(in_scene)gx_present();
    if(!movie_scan){
        // Match the legacy display backend: two 960x544 scanout buffers.
        SceUID uid=sceKernelAllocMemBlock("openTrickyMovie",
            SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,17u*256u*1024u,NULL);
        if(uid<0||sceKernelGetMemBlockBase(uid,(void**)&movie_scan)<0){
            if(uid>=0)sceKernelFreeMemBlock(uid);
            movie_scan=NULL;return -1;
        }
        memset(movie_scan,0,2u*960u*544u*4u);
    }
    static unsigned short xx[724],yy[544];static int computed;
    if(!computed){
        for(U x=0;x<724;x++)xx[x]=x*576/724;
        for(U y=0;y<544;y++)yy[y]=y*432/544;
        computed=1;
    }
    Q tick=microseconds();
    gx_convert_video((B*)scaled_pixels,nv12,width,height);
    U *screen=movie_scan+movie_side*960u*544u;
    for(U y=0;y<544;y++){
        U *out=screen+y*960+118,*row=scaled_pixels+yy[y]*width;
        for(U x=0;x<724;x++)out[x]=row[xx[x]];
    }
    Q convert_time=microseconds()-tick;
    SceDisplayFrameBuf f={.size=sizeof f,.base=screen,.pitch=960,
        .pixelformat=SCE_DISPLAY_PIXELFORMAT_A8B8G8R8,.width=960,.height=544};
    int rc=sceDisplaySetFrameBuf(&f,SCE_DISPLAY_SETBUF_NEXTFRAME);
    if(rc<0)return rc;
    sceDisplayWaitVblankStart();movie_side^=1;
    static U n;
    n++;
    if(n==15||n==55||n==175){
        U mean=0;
        for(U i=0;i<width*height;i+=64)mean+=nv12[i];
        SceDisplayFrameBuf queued={.size=sizeof queued};
        int query=sceDisplayGetFrameBuf(&queued,SCE_DISPLAY_SETBUF_NEXTFRAME);
        trace("native movie video sample frame=%u average_y_x10=%u convert_us=%u queued_scan=%d",n,
              mean*10/((width*height+63)/64),(U)convert_time,query>=0&&queued.base==screen);
        #ifdef OT_EMU_PROBE
        char path[72];snprintf(path,sizeof path,DATA_DIR "media-scan-%05u.ppm",n);
        FILE *out=fopen(path,"wb");
        if(out){
            fputs("P6\n960 544\n255\n",out);
            B scan[960*3];
            for(U y=0;y<544;y++){
                for(U x=0;x<960;x++){U v=screen[y*960+x];scan[x*3]=v;scan[x*3+1]=v>>8;scan[x*3+2]=v>>16;}
                fwrite(scan,1,sizeof scan,out);
            }
            fclose(out);
        }
        #endif
    }
    return 0;
}
/* One queue slot; only the timer's GPU command thread uses the GXM context.
   The decoder may reuse its memory as soon as its caller gets the result. */
static pthread_mutex_t native_video_lock=PTHREAD_MUTEX_INITIALIZER;
static const B *native_pixels;
static U native_w,native_h;
static int native_result;
static void gx_pump_native(void){
    pthread_mutex_lock(&native_video_lock);
    if(native_pixels){
        native_result=gx_native_draw(native_pixels,native_w,native_h);
        native_pixels=NULL;
    }
    pthread_mutex_unlock(&native_video_lock);
}
int gx_native_video(const B *nv12,U width,U height){
    Q until=microseconds()+700000;
    pthread_mutex_lock(&native_video_lock);
    native_pixels=nv12;native_w=width;native_h=height;native_result=-1;
    for(;;){
        if(!native_pixels||microseconds()>=until){
            int rc=native_result;native_pixels=NULL;
            pthread_mutex_unlock(&native_video_lock);return rc;
        }
        pthread_mutex_unlock(&native_video_lock);
        pause_us(500);
        pthread_mutex_lock(&native_video_lock);
    }
}
#endif
