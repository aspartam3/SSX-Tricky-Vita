/* T58: the five loops of the game's own mixer that take 70 % of the time under the sound lock (T57), as native code with the same results.
 * The old bodies stay in the objects as sub_X_o (sndobj.py makes sub_X_b weak, these are the strong ones). ot_snd_new = 0: the old ones run.
 * Same results: every number that reaches the 16 bit output is formed by the same operations in the same order with one rounding each. The only difference allowed: numbers below
 * 1.2e-38 may be 0 (NEON); they are 380 dB below the smallest step of the output.
 * Not kept: scratch memory of the old loops (0x1C52D0-0x1C531F, the stack below esp, xmm registers); nobody reads them afterwards. Odd arguments go the old way (sn_odd). */
#include <arm_neon.h>
typedef uint32_t SnU;
#define ot_snd_new (bp_mode>=6)
static volatile SnU sn_odd[5],sn_calls[5];
#define SNP(a) ((uint8_t*)((uintptr_t)((SnU)(a)&0x07ffffffu)+mo))
#define SNR(a) (*(volatile SnU*)SNP(a))
#define SNF(a) (*(volatile float*)SNP(a))
#define SN_FN(n) uint64_t n(GuestRegisters *b,ptrdiff_t mo,SnU esp,SnU ecx)
#define SN_RET(sp,ax) return (uint64_t)(SnU)(sp)<<32|(SnU)(ax)
#define SN_OLD(k,n) do{sn_odd[k]++;return n(b,mo,esp,ecx);}while(0)
extern SN_FN(sub_00157BB0_o);extern SN_FN(sub_00157C50_o);extern SN_FN(sub_00157F50_o);extern SN_FN(sub_00019040_o);extern SN_FN(sub_00017C8B_o);
static inline int sn_apart(SnU a,SnU na,SnU c,SnU nc){a&=0x07ffffffu;c&=0x07ffffffu;return a+na<=c||c+nc<=a;}

#ifdef OT_SND_CHECK                              /* both ways on the same data, compared (snd58chk.inc has the sub_X_b) */
#define SN_NEW(x) static SN_FN(sub_##x##_n)
static volatile SnU sn_ok[5],sn_bad[5],sn_tiny;static void sn_ref16(const float *was,int n,float k,const int16_t *o,const float *s);
#else
#define SN_NEW(x) SN_FN(sub_##x##_b)
#endif
/* sub_00157BB0(n, gain, src, dst): dst += src*gain */
SN_NEW(00157BB0){
    const int n=(int)SNR(esp+4);const SnU s=SNR(esp+12),d=SNR(esp+16);sn_calls[0]++;
    if(!ot_snd_new||n<=0||n>0x10000||((s|d)&3)||(s!=d&&!sn_apart(s,n*4,d,n*4)))SN_OLD(0,sub_00157BB0_o);
    const float gs=SNF(esp+8);const float32x4_t g=vdupq_n_f32(gs);const float *p=(const float*)SNP(s);float *q=(float*)SNP(d);int i=0;
    for(;i+16<=n;i+=16){
        __builtin_prefetch(p+i+32);__builtin_prefetch(q+i+32);
        float32x4_t a=vld1q_f32(p+i),c=vld1q_f32(p+i+4),e=vld1q_f32(p+i+8),f=vld1q_f32(p+i+12);
        a=vmulq_f32(a,g);c=vmulq_f32(c,g);e=vmulq_f32(e,g);f=vmulq_f32(f,g);
        a=vaddq_f32(a,vld1q_f32(q+i));c=vaddq_f32(c,vld1q_f32(q+i+4));e=vaddq_f32(e,vld1q_f32(q+i+8));f=vaddq_f32(f,vld1q_f32(q+i+12));
        vst1q_f32(q+i,a);vst1q_f32(q+i+4,c);vst1q_f32(q+i+8,e);vst1q_f32(q+i+12,f);
    }
    for(;i+4<=n;i+=4)vst1q_f32(q+i,vaddq_f32(vmulq_f32(vld1q_f32(p+i),g),vld1q_f32(q+i)));
    for(;i<n;i++){const float t=p[i]*gs;q[i]=t+q[i];}
    SN_RET(esp+4,b->reg_eax);
}
/* sub_00017C8B, the second half of sub_00017C20: up to 32 samples of a voice (esi) into every output, the volume walking to its new value in steps, a new one for each sample.
 * The old loop called the mixing function above for every single sample. esp still has the frame of sub_00017C20: saved ebx, 0x14 bytes, return address. */
SN_NEW(00017C8B){
    const SnU v=b->reg_esi;const int n=(int)b->reg_ebx,nc=SNP(0x2062A5)[0];sn_calls[1]++;
    if(!ot_snd_new||SNR(0x206480)!=0x157BB0u||SNR(0x2062B4)||n<1||n>32||nc>6)SN_OLD(1,sub_00017C8B_o);
    const SnU src=SNR(0x2063B8);if(src&3)SN_OLD(1,sub_00017C8B_o);
    for(int c=0;c<nc;c++){const SnU d=SNR(0x2063D4+4*c);const int from=(int)SNR(v+0x14+4*c),to=(int)SNR(v+0x2C+4*c);
        if((d&3)||(d!=src&&!sn_apart(src,n*4,d,n*4))||(d==src&&nc>1)||(SnU)(from+0x1000000)>0x2000000u||(SnU)(to+0x1000000)>0x2000000u)SN_OLD(1,sub_00017C8B_o);}   /* up to 2^24 a float holds the volume exactly */
    const float *const s=(const float*)SNP(src);const float k=SNF(0x1A9F2C);static const int32_t one4[4]={1,2,3,4};
    for(int c=0;c<nc;c++){
        const int from=(int)SNR(v+0x14+4*c),to=(int)SNR(v+0x2C+4*c),st=(to-from)/n;float *d=(float*)SNP(SNR(0x2063D4+4*c));int i=0;
        int32x4_t w=vmlaq_n_s32(vdupq_n_s32(from),vld1q_s32(one4),st);const int32x4_t st4=vdupq_n_s32(st*4);
        for(;i+4<=n;i+=4){const float32x4_t g=vmulq_n_f32(vcvtq_f32_s32(w),k);w=vaddq_s32(w,st4);vst1q_f32(d+i,vaddq_f32(vmulq_f32(vld1q_f32(s+i),g),vld1q_f32(d+i)));}
        for(;i<n;i++){const float g=(float)(from+st*(i+1))*k,t=s[i]*g;d[i]=t+d[i];}
        SNR(v+0x14+4*c)=(SnU)to;
    }
    if(nc){const int st=((int)(SNR(v+0x10)-SNR(v+0xC)))/n;const int t=(int)(SNR(v+4)*(SNR(v+0xC)+(SnU)st*(SnU)n))>>15;SNR(v+8)=(SnU)(t+(t>>1));}
    SNR(v+0xC)=SNR(v+0x10);b->reg_ebx=SNR(esp);SN_RET(esp+0x1C,n);
}
/* sub_00157C50(n, src, dst, &place, &fraction, step, step of the fraction): resampling, a straight line between two samples. The old loop drops the lowest bit of the fraction after
 * every sample; so the fraction walks in even steps, and only the last one keeps the step's lowest bit. */
SN_NEW(00157C50){
    const int n=(int)SNR(esp+4);const SnU s=SNR(esp+8),d=SNR(esp+12),pp=SNR(esp+16),pf=SNR(esp+20),is=SNR(esp+24),fs=SNR(esp+28);sn_calls[2]++;
    if(!ot_snd_new||n<0||n>0x8000||((s|d)&3)||is>64)SN_OLD(2,sub_00157C50_o);
    if(!n)SN_RET(esp+4,b->reg_eax);
    SnU at=SNR(pp),f=SNR(pf);const SnU f0=f&~1u,fe=fs&~1u;
    if(at>0x100000||!sn_apart(d,n*4,s+at*4,(n*(is+1)+2)*4))SN_OLD(2,sub_00157C50_o);
    const float *p=(const float*)SNP(s)+at;float *q=(float*)SNP(d);int i=0;uint64_t w=f0;const uint64_t dw=(uint64_t)is<<32|fe;
    if(n>=4){
        const SnU w0[4]={f0,f0+fe,f0+2*fe,f0+3*fe};uint32x4_t F=vld1q_u32(w0);const uint32x4_t F4=vdupq_n_u32(4*fe);
        #define SN_HI(x) ((SnU)((x)>>32))
        for(;i+4<=n;i+=4){
            const float32x2_t a=vld1_f32(p+SN_HI(w));w+=dw;const float32x2_t c=vld1_f32(p+SN_HI(w));w+=dw;const float32x2_t e=vld1_f32(p+SN_HI(w));w+=dw;const float32x2_t h=vld1_f32(p+SN_HI(w));w+=dw;
            const float32x4x2_t z=vuzpq_f32(vcombine_f32(a,c),vcombine_f32(e,h));const float32x4_t t=vcvtq_n_f32_s32(vreinterpretq_s32_u32(vshrq_n_u32(F,1)),31);F=vaddq_u32(F,F4);
            vst1q_f32(q+i,vaddq_f32(vmulq_f32(vsubq_f32(z.val[1],z.val[0]),t),z.val[0]));
        }
    }
    const float k=SNF(0x1C52C0);
    for(;i<n;i++){const float *o=p+(SnU)(w>>32);const float t=(float)(int)((SnU)w>>1)*k,x=o[0];float y=o[1]-x;y=y*t;q[i]=x+y;w+=dw;}
    SNR(pf)=(SnU)w|(fs&1);SNR(pp)=at+(SnU)(w>>32);SN_RET(esp+4,b->reg_eax);
}
/* sub_00157F50(state): ADPCM, 15 bytes -> 28 samples. Every sample needs the two before it, so nothing goes side by side. */
SN_NEW(00157F50){
    const SnU s=SNR(esp+4);SnU in=SNR(s+0xC),out=SNR(s+0x10);int n=(int)SNR(s);sn_calls[3]++;
    if(!ot_snd_new||(out&3)||n>0x10000)SN_OLD(3,sub_00157F50_o);
    if(n>0){const SnU k=((SnU)n+27)/28;if(!sn_apart(in,k*15,out,k*112)||!sn_apart(s,0x14,out,k*112)||!sn_apart(0x1C67E4,0x60,out,k*112)||!sn_apart(0x2064A0,0x400,out,k*112))SN_OLD(3,sub_00157F50_o);}
    float a=SNF(s+4),c=SNF(s+8);const uint8_t *p=SNP(in);float *q=(float*)SNP(out);
    for(;n>0;n-=28,p+=15,q+=28,out+=112){
        const SnU h=p[0]>>4;const float k1=SNF(0x1C67E4+h*4),k2=SNF(0x1C67F4+h*4);const float *const t=(const float*)SNP(0x2064A0+((SnU)(p[0]&15)<<6));
        for(int i=0;i<14;i++){
            const SnU y=p[1+i];float u=a*k1;u=u+t[y>>4];c=c*k2;u=u+c;q[2*i]=u;                 /* a: the sample before, c: the one before that */
            const float o=a*k2;c=u;u=u*k1;u=u+t[y&15];u=u+o;q[2*i+1]=u;a=u;
        }
    }
    SNR(s)=(SnU)n;SNF(s+4)=a;SNF(s+8)=c;SNR(s+0x10)=out;SN_RET(esp+4,b->reg_eax);
}
/* sub_00019040(node, n, scratch, out): fetch samples from the node before it, then float -> 16 bit with limits. Adding 1.5*2^23 rounds; the sum goes back into the scratch buffer. */
static void sn_to16(int16_t *o,float *s,int n,float k){
    const float32x4_t K=vdupq_n_f32(k);const uint32x4_t m=vdupq_n_u32(0xFFFFF),hi=vdupq_n_u32(0x7FFF),lo=vdupq_n_u32(0xF8000),mid=vdupq_n_u32(0x80000),neg=vdupq_n_u32(0x8000);int i=0;
    #define SN_16(x) ({const uint32x4_t e=vandq_u32(vreinterpretq_u32_f32(x),m),cut=vandq_u32(vcgtq_u32(e,hi),vcltq_u32(e,lo));vmovn_u32(vbslq_u32(cut,vbslq_u32(vcltq_u32(e,mid),hi,neg),e));})
    for(;i+8<=n;i+=8){
        const float32x4_t a=vaddq_f32(vld1q_f32(s+i),K),c=vaddq_f32(vld1q_f32(s+i+4),K);vst1q_f32(s+i,a);vst1q_f32(s+i+4,c);
        const uint16x4_t x=SN_16(a),y=SN_16(c);vst1q_s16(o+i,vreinterpretq_s16_u16(vcombine_u16(x,y)));
    }
    for(;i<n;i++){const float x=s[i]+k;SnU e;s[i]=x;memcpy(&e,&x,4);e&=0xFFFFF;if(e>0x7FFF&&e<0xF8000)e=e<0x80000?0x7FFF:0x8000;o[i]=(int16_t)e;}
}
SN_NEW(00019040){
    const SnU node=SNR(esp+4),s=SNR(esp+12),o=SNR(esp+16);const int n=(int)SNR(esp+8);sn_calls[4]++;
    if(!ot_snd_new||n<0||n>0x10000||(s&3)||(o&1)||(o!=s&&!sn_apart(o,n*2,s,n*4)))SN_OLD(4,sub_00019040_o);
    const SnU from=SNR(node);
    if(from){
        const SnU sp=esp-32;SNR(sp+20)=(SnU)(int)*(volatile int16_t*)SNP(node+0xE);SNR(sp+16)=s;SNR(sp+12)=o;SNR(sp+8)=(SnU)n;SNR(sp+4)=from;SNR(sp)=0;
        b->reg_esp=sp;SN_CALL(SNR(from+4));const int r=(int)b->reg_eax;if(r<=0)SN_RET(esp+4,r);
    }
#ifdef OT_SND_CHECK
    static float was[4096];if(n<=4096&&o!=s){memcpy(was,SNP(s),n*4);sn_to16((int16_t*)SNP(o),(float*)SNP(s),n,SNF(0x1A9F3C));sn_ref16(was,n,SNF(0x1A9F3C),(int16_t*)SNP(o),(float*)SNP(s));SN_RET(esp+4,n);}
#endif
    sn_to16((int16_t*)SNP(o),(float*)SNP(s),n,SNF(0x1A9F3C));SN_RET(esp+4,n);
}
#ifdef OT_SND_CHECK
#include "snd58chk.inc"
#endif
