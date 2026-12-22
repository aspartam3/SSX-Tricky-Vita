/* #3: what changed since the last draw. Each Xbox register belongs to the parts of a draw that read it; a register written with the value it
 * already has marks nothing. nat_opt switches the steps on and off at run time, so one build can measure each of them. */
enum{O_STATE=1,O_RES=2,O_MIRROR=4,O_CULL=8,O_OPAQUE=16,O_SHADER=32,O_INDEX=64,O_VRAM=128,O_VSHADER=256};
#ifndef NAT_OPT
#define NAT_OPT (O_STATE)
#endif
static U nat_opt=NAT_OPT;
#ifndef OT_T65
#define OT_T65 15u
#endif
volatile U ot_t65=OT_T65;static U nat_65=OT_T65;                 /* the kernel may switch between pictures; taken over at the start of one */
#define T65(p) (nat_65&(p))
enum{D_PS=1,D_VA=2,D_TEX=4,D_VU=8,D_FU=16,D_ST=32,D_CALL=128};    /* pixel program and blending, vertex arrays, textures, vertex / pixel constants, fixed state, needs method() */
static B nat_cls[2048];static U nat_dirt=~0u,layout_dirty=1;
#include <stdatomic.h>
#define SETF(dst,v) do{U *d_=(U*)(void*)&(dst);if(*d_!=(v)){*d_=(v);nat_dirt|=D_VU;}}while(0)
#include <arm_neon.h>
static inline void nat_constants(float *d,const U *s,U n){
    uint32x4_t diff=vdupq_n_u32(0);U *o=(U*)(void*)d;
    for(;n;n--,o+=4,s+=4){uint32x4_t x=vld1q_u32(s);diff=vorrq_u32(diff,veorq_u32(x,vld1q_u32(o)));vst1q_u32(o,x);}
    uint32x2_t t=vorr_u32(vget_low_u32(diff),vget_high_u32(diff));if(vget_lane_u32(vorr_u32(t,vrev64_u32(t)),0))nat_dirt|=D_VU;
}
static void nat_mark(U a,U b,U c){for(U m=a;m<b;m+=4)nat_cls[(m>>2)&2047]|=(B)c;}
static void nat_classes(void){
    static const uint16_t ps[]={0x1e60,0x1e70,0x1e78,0x288,0x28c,0x33c,0x300,0x358,0x304,0x344,0x348,0x350},
        vu[]={0x398,0x2a4,0x29c,0x9c0,0x9c4,0x43c,0x318},fu[]={0x1e20,0x1e24,0x2a8,0x340},
        st[]={0x380,0x30c,0x354,0x35c,0x308,0x3a0,0x39c,0x32c,0x360,0x364,0x368,0x36c,0x370,0x374,0x378,0x2c0,0x2e0,0x2b4},
        call[]={0x210,0x1d94,0x1d70,0x100,0x1e9c,0x1ea0,0x1ea4,0x17fc,0x1800,0x1804,0x1808,0x180c,0x1810,0x1814,0x1818,0x17d0};
    for(U i=0;i<sizeof ps/2;i++)nat_mark(ps[i],ps[i]+4,D_PS);for(U i=0;i<sizeof vu/2;i++)nat_mark(vu[i],vu[i]+4,D_VU);
    for(U i=0;i<sizeof fu/2;i++)nat_mark(fu[i],fu[i]+4,D_FU);for(U i=0;i<sizeof st/2;i++)nat_mark(st[i],st[i]+4,D_ST);
    for(U i=0;i<sizeof call/2;i++)nat_mark(call[i],call[i]+4,D_CALL);
    nat_mark(0xac0,0xae0,D_PS);nat_mark(0x1e40,0x1e60,D_PS);nat_mark(0x260,0x280,D_PS);nat_mark(0xaa0,0xac0,D_PS);
    nat_mark(0xa60,0xaa0,D_FU);nat_mark(0x1720,0x17a0,D_VA);nat_mark(0x1760,0x17a0,D_VU);   /* D_VU: a constant attribute may become an array and back */
    nat_mark(0x1b00,0x1c00,D_TEX);
    for(U i=0;i<4;i++){U b=0x1b00+64*i;nat_mark(b+4,b+8,D_PS|D_FU);nat_mark(b+12,b+16,D_PS);nat_mark(b+28,b+32,D_FU);}
    nat_mark(0x440,0x6c0,D_CALL);nat_mark(0xa20,0xa30,D_CALL);nat_mark(0xaf0,0xc00,D_CALL);   /* constants */
    nat_mark(0x1500,0x1720,D_CALL);nat_mark(0x1880,0x1b00,D_CALL);                            /* vertex data in the stream */
}
