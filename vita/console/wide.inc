/* T37: widescreen in races. The rules are those of port/src/aspect.c and hud_anchor.c at 16:9 with the menus at 4:3.
 * The race's render 000AB610 sets up its camera before RenderFrame 00105CE0, so a picture's shape is chosen at whichever of the two comes first. */
extern void sub_000F9EA0(void),sub_00103D40(void),sub_00105CE0(void),sub_0016B920(void);
static U wide_on,wide_chosen,wide_renderer;       /* game thread only */
static int wide_state(void){                      /* RaceState: 1 riders' intro, 2 start grid, 3 countdown, 4 race, 5 end; -1 out of a level */
    U p=R(0x1E3C7C);if(p<0x1000||(p=R(p+0x72C))<0x1000||(p=R(p+0x1C))<0x1000)return -1;
    p=R(p+0x1C);return p>0xffff?0xffff:(int)p;
}
static void wide_scale(void){if(wide_renderer)W(wide_renderer+0x53C,wide_on?0x3F400000u:0x3F800000u);}
static void wide_choose(void){
#ifdef OT_WIDE_ALL
    const int st=wide_state();const U on=1;
#else
    const int st=wide_state();const U on=st>=2;
#endif
    const U c=R(0x1776C0);
    if(c&&!(R(c+0xC)&4)){                         /* not while a command list is recorded */
        const U sp=g_esp,a=g_eax,x=g_ecx,d=g_edx;
        PUSH32(g_esp,c);PUSH32(g_esp,0);sub_0016B920();                              /* makes room, returns the write position */
        const U p=g_eax;W(p,0x40100);W(p+4,0x57440000u|on);__sync_synchronize();W(c,p+8);
        g_esp=sp;g_eax=a;g_ecx=x;g_edx=d;
        if(on!=wide_on){wide_on=on;trace("picture shape %s, race state %d, renderer %08x mode %u",on?"16:9":"4:3",st,wide_renderer,wide_renderer?R(wide_renderer+0x530):0);}
    }
    wide_scale();
}
static void wide_screen_mode(void){const U self=g_ecx,mode=R(g_esp+4);sub_000F9EA0();if(mode==2){wide_renderer=self;wide_scale();}else if(self==wide_renderer)wide_renderer=0;trace("screen mode %u",mode);}
static void wide_screen_params(void){const U self=g_ecx;sub_00103D40();if(self==wide_renderer&&R(self+0x530)==2)wide_scale();}  /* a saved block can hold the other shape's scale */
#include "late.inc"
static void wide_frame(void){if(!wide_chosen)wide_choose();wide_chosen=0;if(!late_try())sub_00105CE0();}
static recomp_func_t wide_pick(U va,recomp_func_t f){
    if(va==0xF9EA0)return wide_screen_mode;
    if(va==0x103D40)return wide_screen_params;
    if(va==0x105CE0)return wide_frame;
    return f;
}
#ifdef OT_PAD_TEST
#include <psp2/ctrl.h>
/* emulator: START past the videos and the title, then CROSS through the menus until the race runs */
extern int __real_sceCtrlPeekBufferPositive(int port,SceCtrlData *d,int n);
int __wrap_sceCtrlPeekBufferPositive(int port,SceCtrlData *d,int n){
    const int rc=__real_sceCtrlPeekBufferPositive(port,d,n);static U told;
    const U ms=(U)(microseconds()/1000),s=ms/1000;const int st=wide_state();
#ifdef OT_PAD_LIVE
    {static U next,held,until,seen;                /* pad.txt: "number buttons(hex) ms"; a new number presses the buttons for that time */
     if(ms>=next){next=ms+100;FILE *f=fopen(DATA_DIR "pad.txt","r");if(f){U k=0,b=0,l=0;if(fscanf(f,"%u %x %u",(unsigned*)&k,(unsigned*)&b,(unsigned*)&l)==3&&k!=seen){seen=k;held=b;until=ms+l;trace("pad %u: %x",k,b);}fclose(f);}}
     if(d&&ms<until)d->buttons|=held;return rc;}
#endif
    if(d&&s>=14&&(st<3||OT_PAD_TEST>1)&&ms%3000<250)d->buttons|=s<45?SCE_CTRL_START:SCE_CTRL_CROSS;
#ifdef OT_PAD_RIGHT
    if(d&&ms>=50100&&ms<50350)d->buttons|=SCE_CTRL_RIGHT;            /* the venue screen: Snowdream in place of Garibaldi */
#endif
    if(s/10!=told){told=s/10;trace("pad test %u s, race state %d",s,st);}
    return rc;
}
#endif
