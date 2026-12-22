/* T68, part 3: the search for the ground under a rider (sub_0013F480 -> sub_0013FFA8) tests hundreds of boxes, one after the other, and waits for the memory of each. These pass over the ones that cannot
 * be hit, four at a time; whatever may be a hit is left to the translated code, which tests it again. q: the box of the search, upper corner at +20, lower at +30. */
#pragma once
extern volatile uint32_t ot_t68;
#define H8_IN static inline __attribute__((always_inline))
H8_IN float32x4_t h8_ld(const void *p){return vreinterpretq_f32_u8(vld1q_u8((const uint8_t*)p));}
H8_IN uint16x4_t h8_hit(float32x4_t mn,float32x4_t mx,float32x4_t lo,float32x4_t hi){   /* lanes 0 to 2 all set: lo < mx and not mn >= hi */
    return vset_lane_u16(0xFFFF,vmovn_u32(vbicq_u32(vcgtq_f32(mx,lo),vcgeq_f32(mn,hi))),3);}
H8_IN uint64_t h8_four(uint16x4_t a,uint16x4_t b,uint16x4_t c,uint16x4_t d,uint16x4_t more){
    return vget_lane_u64(vreinterpret_u64_u16(vorr_u16(more,vpmin_u16(vpmin_u16(a,b),vpmin_u16(c,d)))),0);}
#define H8_RET(k,v) return (k)+((uint32_t)__builtin_ctzll(v)>>4)
/* cells of a patch: 64 bytes each, lower corner at +20 (0x501502F9: not worked out yet), upper at +30 */
static __attribute__((hot,noinline)) uint32_t h8_cells(const uint8_t *c,uint32_t n,const uint8_t *q){
    const float32x4_t lo=h8_ld(q+0x30),hi=h8_ld(q+0x20);const uint32x4_t none=vdupq_n_u32(0x501502F9);uint32_t k=0;
    __builtin_prefetch(c+0x60);__builtin_prefetch(c+0xA0);__builtin_prefetch(c+0xE0);
    #define H8_C(i) const float32x4_t n##i=h8_ld(c+i*64+0x20);const uint16x4_t h##i=h8_hit(n##i,h8_ld(c+i*64+0x30),lo,hi),m##i=vmovn_u32(vceqq_u32(vreinterpretq_u32_f32(n##i),none));
    for(;k+4<=n;k+=4,c+=256){
        __builtin_prefetch(c+0x220);__builtin_prefetch(c+0x260);__builtin_prefetch(c+0x2A0);__builtin_prefetch(c+0x2E0);
        H8_C(0) H8_C(1) H8_C(2) H8_C(3)
        const uint16x4_t m=vreinterpret_u16_u32(vtrn_u32(vreinterpret_u32_u16(vtrn_u16(m0,m1).val[0]),vreinterpret_u32_u16(vtrn_u16(m2,m3).val[0])).val[0]);
        const uint64_t v=h8_four(h0,h1,h2,h3,m);if(v)H8_RET(k,v);
    }
    for(;k<n;k++,c+=64){H8_C(0) if(vget_lane_u16(m0,0)||vget_lane_u16(vpmin_u16(vpmin_u16(h0,h0),h0),0))return k;}
    #undef H8_C
    return n;
}
/* boxes behind pointers: lower corner at +a, upper at +b (three numbers each) */
#define H8_PTR(name,A,B_) static __attribute__((hot,noinline)) uint32_t name(const uint8_t *ram_,const uint32_t *l,uint32_t n,const uint8_t *q){\
    const float32x4_t lo=h8_ld(q+0x30),hi=h8_ld(q+0x20);uint32_t k=0;const uint16x4_t zero=vdup_n_u16(0);\
    for(uint32_t i=0;i<n&&i<4;i++){const uint8_t *p=ram_+(l[i]&0x7ffffff);__builtin_prefetch(p+(A));__builtin_prefetch(p+(B_)+8);}\
    for(;k+4<=n;k+=4){\
        for(uint32_t i=k+4;i<n&&i<k+8;i++){const uint8_t *p=ram_+(l[i]&0x7ffffff);__builtin_prefetch(p+(A));__builtin_prefetch(p+(B_)+8);}\
        const uint8_t *p0=ram_+(l[k]&0x7ffffff),*p1=ram_+(l[k+1]&0x7ffffff),*p2=ram_+(l[k+2]&0x7ffffff),*p3=ram_+(l[k+3]&0x7ffffff);\
        const uint64_t v=h8_four(h8_hit(h8_ld(p0+(A)),h8_ld(p0+(B_)),lo,hi),h8_hit(h8_ld(p1+(A)),h8_ld(p1+(B_)),lo,hi),h8_hit(h8_ld(p2+(A)),h8_ld(p2+(B_)),lo,hi),h8_hit(h8_ld(p3+(A)),h8_ld(p3+(B_)),lo,hi),zero);if(v)H8_RET(k,v);}\
    for(;k<n;k++){const uint8_t *p=ram_+(l[k]&0x7ffffff);const uint16x4_t h=h8_hit(h8_ld(p+(A)),h8_ld(p+(B_)),lo,hi);if(vget_lane_u16(vpmin_u16(vpmin_u16(h,h),h),0))return k;}\
    return n;}
H8_PTR(h8_patches,0x150,0x15C)
H8_PTR(h8_things,0x4C,0x58)
/* pieces of a square: 0x4C bytes each, lower corner at +0, upper at +C */
static __attribute__((hot,noinline)) uint32_t h8_pieces(const uint8_t *c,uint32_t n,const uint8_t *q){
    const float32x4_t lo=h8_ld(q+0x30),hi=h8_ld(q+0x20);uint32_t k=0;const uint16x4_t zero=vdup_n_u16(0);
    __builtin_prefetch(c+0x4C);__builtin_prefetch(c+0x98);__builtin_prefetch(c+0xE4);
    #define H8_P(i) h8_hit(h8_ld(c+i*0x4C),h8_ld(c+i*0x4C+0xC),lo,hi)
    for(;k+4<=n;k+=4,c+=4*0x4C){for(uint32_t i=4;i<8;i++)__builtin_prefetch(c+i*0x4C);const uint64_t v=h8_four(H8_P(0),H8_P(1),H8_P(2),H8_P(3),zero);if(v)H8_RET(k,v);}
    for(;k<n;k++,c+=0x4C){const uint16x4_t h=H8_P(0);if(vget_lane_u16(vpmin_u16(vpmin_u16(h,h),h),0))return k;}
    #undef H8_P
    return n;
}
#ifdef OT_T68_CHECK
extern volatile uint32_t ot_t68_skip,ot_t68_bad;
static void h8_one(const uint8_t *mn,const uint8_t *mx,const uint8_t *q,int open){          /* the test of the translated code, plainly */
    int in=1;for(int i=0;i<3;i++){const float a=((const float*)(q+0x30))[i],b=((const float*)mx)[i],c=((const float*)mn)[i],d=((const float*)(q+0x20))[i];if(!(a<b)||c>=d)in=0;}
    ot_t68_skip++;if(in||open)ot_t68_bad++;}
#define H8_CHECK(x) x
#else
#define H8_CHECK(x)
#endif
