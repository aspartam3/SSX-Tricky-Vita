/* T68, included by late.inc after rib59.inc (game code g24: obj68.py). The main thread's work for the ground, in one piece.
 * 1. sub_001421B0 (which squares and pieces of the ground are in view) and sub_000F70E0 (each patch in view: fineness of its four edges, entry in the list of its texture). The translated code goes
 *    through a dozen small functions by pointers for every patch, although all but the patch is the same for the whole picture; it stood waiting for the memory of every patch in turn (2.3 ms, 3 in the
 *    worst stretches of Aloha Ice Jam). Same order of operations, same numbers, same entries in the same order.
 * 2. sub_000FB250, the box against the view, eight corners at once: also for riders and objects.
 * 4 (the search for the ground under a rider): hot68.c. OT_T68_CHECK: the translated code runs as well and everything it writes is compared. */
#ifndef OT_T68
#define OT_T68 15u
#endif
volatile U ot_t68=OT_T68;                          /* 1 lists, 2 box, 4 search for the ground, 8 copy of the trails */
extern SN_FN(sub_001421B0_o);extern SN_FN(sub_000F70E0_o);extern SN_FN(sub_000FB250_o);
enum {TR_VIEW=0x1A2B38,TR_LIST=0x1A2A50};
/* 0: a corner lies inside, 1: outside, 2: neither. m: rows of the matrix; lane 3 of mn is the w of all corners */
CJ_IN U bx_code(const float32x4_t m[4],float32x4_t mn,float32x4_t mx){
    const float32x4x2_t t=vtrnq_f32(mn,mx);const float32x2_t xl=vget_low_f32(t.val[0]),yl=vget_low_f32(t.val[1]),zl=vget_high_f32(t.val[0]);
    const float32x4_t x=vcombine_f32(xl,xl),y=vcombine_f32(vdup_lane_f32(yl,0),vdup_lane_f32(yl,1)),z0=vmulq_lane_f32(m[2],zl,0),z1=vmulq_lane_f32(m[2],zl,1),dw=vmulq_lane_f32(m[3],vget_high_f32(mn),1);
    float32x4_t a[4],b[4];
    #define BX_ROW(r,h,l) {const float32x4_t p=vaddq_f32(vmulq_lane_f32(y,vget_##h##_f32(m[1]),l),vmulq_lane_f32(x,vget_##h##_f32(m[0]),l)),d=vdupq_lane_f32(vget_##h##_f32(dw),l);\
        a[r]=vaddq_f32(d,vaddq_f32(vdupq_lane_f32(vget_##h##_f32(z0),l),p));b[r]=vaddq_f32(d,vaddq_f32(vdupq_lane_f32(vget_##h##_f32(z1),l),p));}
    BX_ROW(0,low,0) BX_ROW(1,low,1) BX_ROW(2,high,0) BX_ROW(3,high,1)
    #undef BX_ROW
    const float32x4_t na=vnegq_f32(a[3]),nb=vnegq_f32(b[3]);uint32x4_t aa=vdupq_n_u32(0),ab=aa,all[6];
    for(int r=0;r<3;r++){
        const uint32x4_t la=vcgtq_f32(na,a[r]),lb=vcgtq_f32(nb,b[r]),ha=vbicq_u32(vcgtq_f32(a[r],a[3]),la),hb=vbicq_u32(vcgtq_f32(b[r],b[3]),lb);
        aa=vorrq_u32(aa,vorrq_u32(la,ha));ab=vorrq_u32(ab,vorrq_u32(lb,hb));all[r*2]=vandq_u32(la,lb);all[r*2+1]=vandq_u32(ha,hb);}
    #define BX_P(q) vpmin_u32(vget_low_u32(q),vget_high_u32(q))
    const uint32x4_t any=vandq_u32(aa,ab);const uint32x2_t i=BX_P(any);
    const uint32x2_t o=vorr_u32(vorr_u32(vpmin_u32(BX_P(all[0]),BX_P(all[1])),vpmin_u32(BX_P(all[2]),BX_P(all[3]))),vpmin_u32(BX_P(all[4]),BX_P(all[5])));
    #undef BX_P
    const uint64_t v=vget_lane_u64(vreinterpret_u64_u32(vpadd_u32(vshr_n_u32(vpmin_u32(i,i),31),vshr_n_u32(vpmax_u32(o,o),31))),0);   /* low: twice "no corner inside", high: twice "all outside of one side" */
    return !(U)v?0:(U)(v>>32)?1:2;
}
CJ_IN void bx_matrix(const B *view,float32x4_t m[4]){float32x4_t a[4];const B *p=CJP(CW(view,0x224));for(int i=0;i<4;i++)a[i]=cj_ld(p+i*16);cj_mul(m,a,CJP(CW(view,0x220)));}
static __attribute__((hot)) U bx_view(const B *view,const B *mn,const B *mx){float32x4_t m[4];bx_matrix(view,m);return bx_code(m,cj_ld(mn),cj_ld(mx));}
#ifdef OT_T68_CHECK
static volatile U tc_box,tc_boxd,tc_cull,tc_culld,tc_list,tc_listd,tc_pieces,tc_find,tc_findh,tc_findd;volatile U ot_t68_skip,ot_t68_bad;
static void tr_tell(void){trace("T68 CHECK boxes same=%u DIFFERENT=%u views same=%u DIFFERENT=%u lists same=%u DIFFERENT=%u patches=%u ground boxes passed over=%u WRONGLY=%u searches same=%u (hits %u) DIFFERENT=%u",tc_box,tc_boxd,tc_cull,tc_culld,tc_list,tc_listd,tc_pieces,ot_t68_skip,ot_t68_bad,tc_find,tc_findh,tc_findd);}
#else
static void tr_tell(void){}
#endif
SN_FN(sub_000FB250_b){
    if(!(ot_t68&2))return sub_000FB250_o(b,mo,esp,ecx);
    const U r=bx_view(CJP(ecx),CJP(SNR(esp+4)),CJP(SNR(esp+8)));
#ifdef OT_T68_CHECK
    {const uint64_t o=sub_000FB250_o(b,mo,esp,ecx);if((U)o!=r||(U)(o>>32)!=esp+12){static U told;tc_boxd++;if(told++<20)trace("T68 BOX DIFFERENT %u game %u",r,(U)o);}else tc_box++;return o;}
#endif
    SN_RET(esp+12,r);
}
/* ---- the squares of the ground (up to 162) and their pieces: in view (+36, a bit a piece), wholly in view (+32) ---- */
static __attribute__((hot)) void tr_cull(const B *view,const B *list){
    float32x4_t m[4];bx_matrix(view,m);const float one=CJ_K(0x1A9F30);const I pieces=(I)CW(CJP(CW(CJP(0x1FAF88),4)),0x48);
    for(U i=0;i<0xA2;i++,list+=4){
        const U w=CW(list,0);if(!w)return;B *const s=CJP(w);U in=0,all=0;
        if(i<0xA0){const B *n=CJP(CW(list,8));__builtin_prefetch(n,1);__builtin_prefetch(n+0x20,1);}
        const U r=bx_code(m,vsetq_lane_f32(1.0f,cj_ld(s),3),cj_ld(s+0xC));      /* +18: only three numbers count of the upper corner */
        if(!r)in=all=0xFFFF;
        else if(r==2){
            const B *p=CJP(CW(s,0x38));
            for(I k=0;k<pieces;k++,p+=0x4C){
                __builtin_prefetch(p+0x98);__builtin_prefetch(p+0xB8);
                if(!(CW(p,0x24)|CW(p,0x28)|*(const uint16_t*)(p+0x2C)|CW(p,0x48)))continue;
                const U q=bx_code(m,vsetq_lane_f32(one,cj_ld(p),3),cj_ld(p+0xC));if(q==1)continue;
                const U bit=1u<<(k&31);in|=bit;if(!q)all|=bit;}
        }
        *(uint16_t*)(s+0x36)=(uint16_t)in;*(uint16_t*)(s+0x32)=(uint16_t)all;
    }
}
static int tr_known(const B *view){return CW(view,0)==TR_VIEW&&CW(CJP(CW(view,0x34)),0)==TR_LIST;}
SN_FN(sub_001421B0_b){
    const B *const view=CJP(R(R(0x1E3C7C)+0x720));
    if(!(ot_t68&1)||ecx!=0x1FAF88||!tr_known(view)||CW(CJP(CW(CJP(0x1FAF88),4)),0x48)>16)return sub_001421B0_o(b,mo,esp,ecx);
    tr_cull(view,CJP(ecx+0x3C));
#ifdef OT_T68_CHECK
    {static U was[0xA2];U n=0;const B *l=CJP(ecx+0x3C);for(;n<0xA2&&CW(l,n*4);n++){B *s=CJP(CW(l,n*4));was[n]=*(uint16_t*)(s+0x36)|(U)*(uint16_t*)(s+0x32)<<16;*(uint16_t*)(s+0x36)=*(uint16_t*)(s+0x32)=0x5A5A;}
     const uint64_t o=sub_001421B0_o(b,mo,esp,ecx);U bad=0;for(U i=0;i<n;i++){B *s=CJP(CW(l,i*4));const U g=*(uint16_t*)(s+0x36)|(U)*(uint16_t*)(s+0x32)<<16;if(g!=was[i]){static U told;if(!bad++&&told++<20)trace("T68 VIEW DIFFERENT square %u of %u: %08x game %08x",i,n,was[i],g);}}
     if(bad)tc_culld++;else tc_cull++;return o;}
#endif
    SN_RET(esp+12,0);
}
/* ---- the lists ---- */
static __attribute__((noinline)) double tr_call(GuestRegisters *b,U esp,U obj,U slot){   /* a function of the object that gives a number (ot_x87_ret) */
    const GuestRegisters keep=*b;W(esp-64,0);b->reg_esp=esp-64;b->reg_ecx=obj;SN_CALL(CW(CJP(CW(CJP(obj),0)),slot));
    const int top=b->reg_fp_top;const double v=keep.reg_fp_top-top>=1?b->reg_fp_stack[top&7]:b->reg_x87_st0;*b=keep;return v;
}
static __attribute__((hot)) void tr_lists(GuestRegisters *b,U esp,U viewa){
    B *const view=CJP(viewa);const U suba=CW(view,0x34);B *const sub=CJP(suba);const B *list=CJP(0x1FAF88+0x3C);
    float near2=(float)tr_call(b,esp,suba,0x14),far2=(float)tr_call(b,esp,suba,0x18);
    double t=(double)near2*(double)near2;near2=(float)(t+t);t=(double)far2*(double)far2;far2=(float)(t+t);
    const float k=(float)((double)CJ_K(0x1A9F38)/((double)far2-(double)near2)),c=(float)((double)CJ_K(0x18766C)-(double)k*(double)near2);
    float32x4_t m[4];bx_matrix(view,m);const float one=CJ_K(0x1A9F30);
    /* the place of the camera, turned (sub_0003D3A0) */
    float p[4];{const B *const a=CJP(CW(view,0x224));float v[4];vst1q_f32(v,vsubq_f32(cj_ld(CJP(0x1FAE10)),cj_ld(a+0x30)));const double x=v[0],y=v[1],z=v[2],w=v[3];
        p[0]=(float)(((CF(a,0xC)*w+CF(a,8)*z)+CF(a,4)*y)+CF(a,0)*x);p[1]=(float)(((CF(a,0x1C)*w+CF(a,0x10)*x)+CF(a,0x18)*z)+CF(a,0x14)*y);p[2]=(float)(((CF(a,0x2C)*w+CF(a,0x20)*x)+CF(a,0x28)*z)+CF(a,0x24)*y);p[3]=1.0f;}
    const float32x4_t px=vdupq_n_f32(p[0]),py=vdupq_n_f32(p[1]),pz=vdupq_n_f32(p[2]),kk=vdupq_n_f32(k),cc=vdupq_n_f32(c),two=vdupq_n_f32(2.0f);const uint32x4_t bits={1,2,4,8};
    const U race=CW(CJP(0x1DEC94),0);const int hide=race!=3&&race!=5;const I pieces=(I)CW(CJP(CW(CJP(0x1FAF88),4)),0x48);
    const I l0=(I)CW(CJP(0x1BD158),0),l1=(I)CW(CJP(0x1C0934),0),most=l0<l1?l1:l0;const U fixed=CW(CJP(0x1EAC5C),0),base=CW(view,0x18E5C8+4*CW(view,0x196008));
    B *set=NULL;U nearp=CW(view,0x18E598),farp=CW(view,0x18E594),sum=0,n=0;
    for(U i=0;i<0xA2;i++,list+=4){
        const U w=CW(list,0);if(!w)break;const B *const s=CJP(w);const U in=*(const uint16_t*)(s+0x36);if(!in)continue;
        const U all=*(const uint16_t*)(s+0x32);const B *q=CJP(CW(s,0x38));
        const U ins=(U)(I)(int16_t)in,alls=(U)(I)(int16_t)all;
        for(I j=0;j<pieces;j++,q+=0x4C){
            const I cnt=*(const int16_t*)(q+0x24);if(cnt<=0||!(1u<<(j&31)&ins))continue;
            const int cross=!(1u<<(j&31)&alls);const U *l=(const U*)CJP(CW(q,0x34)),*const e=l+cnt;
            for(const U *f=l;f!=e&&f<l+3;f++){const B *z=CJP(*f);__builtin_prefetch(z+0x180);__builtin_prefetch(z+0x1A0);__builtin_prefetch(z+0x1C0);__builtin_prefetch(z+0x2C8);if(cross)__builtin_prefetch(z+0x150);}
            for(;l!=e;l++){
                if(e-l>3){const B *z=CJP(l[3]);__builtin_prefetch(z+0x180);__builtin_prefetch(z+0x1A0);__builtin_prefetch(z+0x1C0);__builtin_prefetch(z+0x2C8);if(cross){__builtin_prefetch(z+0x150);__builtin_prefetch(z+0x160);}}
                const U pa=*l;const B *const z=CJP(pa);
                if((I)CW(z,0x2C8)<0&&hide)continue;
                if(cross&&bx_code(m,vsetq_lane_f32(one,cj_ld(z+0x150),3),cj_ld(z+0x15C))==1)continue;
                if(__builtin_expect(!set,0)){set=CJP(__builtin_expect(view[0x196000],0)?rb_set(b,viewa,esp):CW(view,0x196004));}
                const float32x4x4_t r=vld4q_f32((const float*)(z+0x180));
                const float32x4_t x=vsubq_f32(r.val[0],px),y=vsubq_f32(r.val[1],py),d=vsubq_f32(r.val[2],pz),g=vaddq_f32(vaddq_f32(vmulq_f32(x,x),vmulq_f32(y,y)),vmulq_f32(d,d));   /* corners 0 1 2 3 */
                const float32x2_t g0=vget_low_f32(g),g1=vget_high_f32(g);                                    /* edges 0-2, 2-3, 3-1, 1-0 */
                const float32x2_t e02=vtrn_f32(g0,g1).val[0],e31=vrev64_f32(vtrn_f32(g0,g1).val[1]),e23=g1,e10=vrev64_f32(g0);
                const float32x4_t a=vcombine_f32(e02,e31),h=vcombine_f32(e23,e10);                           /* 0 2 3 1 and 2 3 1 0 */
                const uint32x4_t fine=vandq_u32(vmvnq_u32(vcgtq_f32(two,vaddq_f32(vmulq_f32(vaddq_f32(a,h),kk),cc))),bits);
                const uint32x2_t o=vpadd_u32(vget_low_u32(fine),vget_high_u32(fine));const U edges=vget_lane_u32(vpadd_u32(o,o),0);
                const U head=(U)((I)*(const int16_t*)(z+0x1C0)*4);
                if(edges&&((I)(base-nearp+0x9FF0)>>4)<most){
                    B *const r_=CJP(nearp),*const at=set+head+0x404;CW(r_,8)=pa;CW(r_,12)=fixed?fixed:edges;CW(r_,4)=CW(at,0);CW(at,0)=nearp;nearp-=16;sum+=0x62;
                }else{B *const r_=CJP(farp),*const at=set+head+4;CW(r_,8)=pa;CW(r_,4)=CW(at,0);CW(at,0)=farp;farp+=16;sum+=0x16;}
                n++;
            }
        }
    }
    if(!n)return;
    CW(set,0)+=n;CW(view,0x18E598)=nearp;CW(view,0x18E594)=farp;CW(view,0x195FD8)+=sum;memcpy(sub+0x10,p,16);
#ifdef OT_T68_CHECK
    tc_pieces+=n;
#endif
}
#ifdef OT_T68_CHECK
struct TcState {U nearp,farp,sum;float pos[4];U set[0x201];B a[0x10000],z[0x10000];};
static void tc_take(const B *view,struct TcState *s,U n0,U f0,const B *set){s->nearp=CW(view,0x18E598);s->farp=CW(view,0x18E594);s->sum=CW(view,0x195FD8);memcpy(s->pos,CJP(CW(view,0x34))+0x10,16);memcpy(s->set,set,sizeof s->set);memcpy(s->a,CJP(n0+16-sizeof s->a),sizeof s->a);memcpy(s->z,CJP(f0),sizeof s->z);}
static void tc_back(B *view,const struct TcState *s,U n0,U f0,B *set){CW(view,0x18E598)=s->nearp;CW(view,0x18E594)=s->farp;CW(view,0x195FD8)=s->sum;memcpy(CJP(CW(view,0x34))+0x10,s->pos,16);memcpy(set,s->set,sizeof s->set);memcpy(CJP(n0+16-sizeof s->a),s->a,sizeof s->a);memcpy(CJP(f0),s->z,sizeof s->z);}
#endif
SN_FN(sub_000F70E0_b){
    const U va=R(R(0x1E3C7C)+0x720);B *const view=CJP(va);
    if(!(ot_t68&1)||ecx!=0x1FAF88||!tr_known(view)||CW(CJP(CW(CJP(0x1FAF88),4)),0x48)>16)return sub_000F70E0_o(b,mo,esp,ecx);
#ifdef OT_T68_CHECK
    {static struct TcState s0,s1,s2;if(view[0x196000])rb_set(b,va,esp);B *const set=CJP(CW(view,0x196004));const U n0=CW(view,0x18E598),f0=CW(view,0x18E594);tc_take(view,&s0,n0,f0,set);
     tr_lists(b,esp,va);tc_take(view,&s1,n0,f0,set);tc_back(view,&s0,n0,f0,set);const uint64_t o=sub_000F70E0_o(b,mo,esp,ecx);tc_take(view,&s2,n0,f0,set);
     if(memcmp(&s1,&s2,sizeof s1)||(U)(o>>32)!=esp+4){static U told;tc_listd++;if(told++<20)trace("T68 LISTS DIFFERENT near %x %x far %x %x sum %u %u place %d heads %d entries %d %d esp %x %x",s1.nearp,s2.nearp,s1.farp,s2.farp,s1.sum,s2.sum,memcmp(s1.pos,s2.pos,16),memcmp(s1.set,s2.set,sizeof s1.set),memcmp(s1.a,s2.a,sizeof s1.a),memcmp(s1.z,s2.z,sizeof s1.z),(U)(o>>32),esp);}
     else tc_list++;return o;}
#endif
    tr_lists(b,esp,va);SN_RET(esp+4,0);
}
#ifdef OT_T68_CHECK
/* the whole search for the ground, new and old: the number it returns, the place, the surface, the remembered square and patch */
extern SN_FN(sub_0013F480_n);extern SN_FN(sub_0013F480_o);
struct TcFind {double v;U top,esp,al;B hit[0x3C],mem[0x18];};
static __attribute__((noinline)) void tc_search(GuestRegisters *b,ptrdiff_t mo,U esp,U ecx,int neu,struct TcFind *f){
    const int before=b->reg_fp_top;const uint64_t r=neu?sub_0013F480_n(b,mo,esp,ecx):sub_0013F480_o(b,mo,esp,ecx);const int top=b->reg_fp_top;
    memset(f,0,sizeof *f);f->v=before-top>=1?b->reg_fp_stack[top&7]:b->reg_x87_st0;f->top=before-top;f->esp=(U)(r>>32);
    if(SNR(esp+8))memcpy(f->hit,CJP(SNR(esp+8)),sizeof f->hit);if(SNR(esp+12))memcpy(f->mem,CJP(SNR(esp+12)),sizeof f->mem);}
SN_FN(sub_0013F480_b){
    if(b!=cj_bank&&cj_bank)return sub_0013F480_o(b,mo,esp,ecx);
    struct TcFind f1,f2;B hit[0x3C],mem[0x18],arg[16];const GuestRegisters keep=*b;const U h=SNR(esp+8),m=SNR(esp+12);memcpy(arg,CJP(esp),16);if(h)memcpy(hit,CJP(h),sizeof hit);if(m)memcpy(mem,CJP(m),sizeof mem);
    ot_t68|=4;tc_search(b,mo,esp,ecx,1,&f1);*b=keep;memcpy(CJP(esp),arg,16);if(h)memcpy(CJP(h),hit,sizeof hit);if(m)memcpy(CJP(m),mem,sizeof mem);
    ot_t68&=~4u;tc_search(b,mo,esp,ecx,0,&f2);ot_t68|=4;
    if(memcmp(&f1,&f2,sizeof f1)){static U told;tc_findd++;if(told++<30)trace("T68 SEARCH DIFFERENT %d game %d (thousandths) top %u %u place %d memory %d",(I)(f1.v*1000),(I)(f2.v*1000),f1.top,f2.top,memcmp(f1.hit,f2.hit,sizeof f1.hit),memcmp(f1.mem,f2.mem,sizeof f1.mem));}
    else{tc_find++;if(f1.v>0)tc_findh++;}
    return (uint64_t)f2.esp<<32|b->reg_eax;
}
#endif
