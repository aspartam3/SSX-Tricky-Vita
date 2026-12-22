/* Physical Vita control mapping. No auto-input in the Vita binary. */
#include "runtime.h"
#define PAD_TYPE 0x17fb40u
#define PAD_HANDLE 0x4104000u
#define ARG(n) R(g_esp+4+4*(n))
static U packet;
static void finish(U result,U bytes){g_eax=result;g_esp+=bytes+4;}
void pad_init(void){
#ifdef VITA
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK,SCE_TOUCH_SAMPLING_STATE_START);
#endif
}
void sub_0017FF2C(void){finish(0,8);}
void sub_00180C59(void){
    U p=ARG(0),mask=p==PAD_TYPE;
    if(p){R(p)=R(p+8)=mask;R(p+4)=0;}finish(mask,4);
}
void sub_00180C7B(void){
    U p=ARG(0),mask=p==PAD_TYPE,old=p?R(p+8):0;
    W(ARG(1),mask&~old);W(ARG(2),old&~mask);if(p)R(p+8)=mask;
    finish(mask!=old,12);
}
void sub_00180916(void){trace("XInputOpen %x:%u",ARG(0),ARG(1));finish((ARG(0)==PAD_TYPE&&!ARG(1))?PAD_HANDLE:0,16);}
void sub_0018098B(void){finish(0,4);}
void sub_00180997(void){
    U p=ARG(1);if(ARG(0)!=PAD_HANDLE||!p){finish(1167,8);return;}
    memset(PTR(p),0,25);M(p)=1;MEM16(p+3)=0xff;memset(PTR(p+5),255,16);finish(0,8);
}
#ifdef VITA
static int16_t axis(U x){int v=(int)x-128;return abs(v)<16?0:v*255;}
#endif
void sub_00180B89(void){
    U p=ARG(1);if(!p||ARG(0)!=PAD_HANDLE){finish(1167,8);return;}
    memset(PTR(p),0,22);R(p)=++packet;
    if(packet==1)trace("First pad poll");
#ifndef VITA
    static Q begin;
    if(!begin)begin=microseconds();
    Q age=microseconds()-begin;
    if(getenv("OT_PAD_TEST")&&age>5100000&&age<88500000&&age%1800000<200000){
        if(age<10000000)MEM16(p+4)|=16;else M(p+6)=255;
    }
#endif
#ifdef VITA
    SceCtrlData d={0};if(sceCtrlPeekBufferPositive(0,&d,1)>0){
#ifdef OT_EMU_PROBE
        // This timed input exists only in the PC emulator fixture package.
        static Q input_start;
        if(!input_start)input_start=microseconds();
        Q test_ms=(microseconds()-input_start)/1000;
        if(test_ms>8000&&test_ms<65000&&test_ms%1400<200)d.buttons|=SCE_CTRL_START;
        if(test_ms>37000&&test_ms<90000&&test_ms%19500<180)d.buttons|=SCE_CTRL_CROSS;
#endif
#ifdef OT_MEDIA_INPUT_TEST
        extern U movie_emulator_input(void);
        d.buttons|=movie_emulator_input();
#endif
        U mask[]={SCE_CTRL_UP,SCE_CTRL_DOWN,SCE_CTRL_LEFT,SCE_CTRL_RIGHT,SCE_CTRL_START,SCE_CTRL_SELECT};
        U buttons[]={SCE_CTRL_CROSS,SCE_CTRL_CIRCLE,SCE_CTRL_SQUARE,SCE_CTRL_TRIANGLE,0,0,SCE_CTRL_LTRIGGER,SCE_CTRL_RTRIGGER};
        for(U i=0;i<6;i++)if(d.buttons&mask[i])MEM16(p+4)|=1u<<i;
        for(U i=0;i<8;i++)M(p+6+i)=(d.buttons&buttons[i])?255:0;
        MEM16(p+14)=axis(d.lx);MEM16(p+16)=-axis(d.ly);
        MEM16(p+18)=axis(d.rx);MEM16(p+20)=-axis(d.ry);
        SceTouchData t={0};if(sceTouchPeek(SCE_TOUCH_PORT_BACK,&t,1)>0){
            for(U j=0;j<t.reportNum;j++)M(p+10+(t.report[j].x<960))=255;
        }
    }
#endif
    finish(0,8);
}
void sub_00180BFA(void){W(ARG(1),0);finish(ARG(0)==PAD_HANDLE?997:1167,8);}
#ifdef OT_GXM
extern void gx_init(void);
extern void gx_movie(const B *source,U pitch);
#elif defined(VITA)
static U *fb;static U side;
#endif
void video_init(void){
    R(0xfe802054)=R(0xfe802060)=R(0xfe80206c)=0xffff;
#ifdef OT_GXM
    gx_init();
#elif defined(VITA)
    SceUID id=sceKernelAllocMemBlock("OT_Framebuffer",SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,4*1024*1024,NULL);
    if(id<0||sceKernelGetMemBlockBase(id,(void**)&fb)<0)stop_game(9);
    memset(fb,0,4*1024*1024);
#endif
}
static volatile U movie_active;
void present_rgb(const U *src,U w,U h){
    if((U)microseconds()-movie_active<160000 && movie_active)return;
#if defined(VITA) && !defined(OT_GXM)
    U *dst=fb+side*960*544;
    for(U y=0;y<544;y++){
        const U *row=src+(y*h/544)*w;
        for(U x=0;x<724;x++)dst[y*960+x+118]=row[x*w/724]|0xff000000u;
    }
    SceDisplayFrameBuf f={.size=sizeof(f),.base=dst,.pitch=960,.pixelformat=SCE_DISPLAY_PIXELFORMAT_A8B8G8R8,.width=960,.height=544};
    sceDisplaySetFrameBuf(&f,SCE_DISPLAY_SETBUF_NEXTFRAME);sceDisplayWaitVblankStart();side^=1;
#endif
}
void front_copy(U va,U pitch){
    movie_active=(U)microseconds();
    static U prev,prev_stride,num;
    if(++num<=4)trace("CPU lock %x pitch=%u",va,pitch);
    if(prev&&prev_stride>=2560&&prev_stride<=4096&&prev+prev_stride*480<=0x4000000){
#ifndef VITA
        static U changed,last;U hash=2166136261u,lit=0;
        for(U y=0;y<480;y+=8){
            U *row=(U*)(ram+prev+prev_stride*y);
            for(U x=0;x<640;x+=8){U value=row[x]&0xffffff;hash=(hash^value)*16777619u;lit+=!!value;}
        }
        if(hash!=last){changed++;last=hash;}
        if(num<=7||!(num%30))trace("movie surface %u RGB hash=%08x nonblack=%u/4800 distinct changes=%u",num,hash,lit,changed);
#endif
#ifdef OT_GXM
        gx_movie(ram+prev,prev_stride);
#elif defined(VITA)
        U *dst=fb+side*960*544;
        for(U y=0;y<544;y++){
            U *src=(U*)(ram+prev+(y*480/544)*prev_stride);
            for(U x=0;x<724;x++){
                U c=src[x*640/724];dst[y*960+x+118]=0xff000000u|(c&0xff00)|((c&255)<<16)|((c>>16)&255);
            }
        }
        SceDisplayFrameBuf f={.size=sizeof(f),.base=dst,.pitch=960,.pixelformat=SCE_DISPLAY_PIXELFORMAT_A8B8G8R8,.width=960,.height=544};
        sceDisplaySetFrameBuf(&f,SCE_DISPLAY_SETBUF_NEXTFRAME);sceDisplayWaitVblankStart();side^=1;
#endif
    }
    prev=va&0x3ffffff;prev_stride=pitch;
}
/* Device scheduler. Presentation of CPU-locked surfaces above is independent of NV097. */
void gpu_tick(void){
    Q ticks=microseconds()*233;
    R(0xfd000000)=0x02a000a2;R(0xfd10020c)=0x4000000;R(0xfd680514)=0xe8000000;
    R(0xfd009400)=ticks<<5;R(0xfd009410)=ticks>>27;
    static Q deadline;
    Q now=microseconds();
    if(now>=deadline){
        deadline=(!deadline||now-deadline>16666)?now+16667:deadline+16667;
        signal_guest(0x174b30+0x24f0);
    }
    U c=R(0x1776c0);
    if(c==0x174b30){
        U get=R(c+0x3f0),put=R(c+0x1c),fifo=R(c+0x2304),wp=R(c);
        gpu_submit(c,wp);
        if(get&&(get&0x7fffffffu)<=0x3fffffc)R(get)=put;
        if(fifo==0xfd800000){
            R(fifo+0x44)=wp;
            /* Long D3D BlockOnTime path uses an event rather than polling the fence word. */
            signal_guest(c+0x2500);
        }
        R(c+0x2518)=R(c+0x2b60);
    }else R(0xfd800044)=R(0xfd800040);
    R(0xfd800010)=0x7ff;
    R(0xfd6013da)=(U)(microseconds()%16667)>14500?8:0;

}
