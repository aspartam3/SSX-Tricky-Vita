/* T53: the constants of a mesh part (sub_001013D0: matrices, lights) on core 3 while the main thread goes on building the picture's lists.
 * The main thread keeps what the lists need (entry, sort key, buffer) and hands over a job that needs nothing of the game's memory later on: the part's matrix, copies of the lights and of the
 * camera. The late sending thread does the jobs as they come and always finishes them before it sends the lists, so no draw can read a block that is not ready.
 * The arithmetic is that of vita/part_native.py (T49), equal bit for bit to the translated code. OT_CJ_CHECK: the translated code runs as well and both results are compared. */
#ifndef CJP
#define CJP(a) (ram+((U)(a)&0x7ffffff))                        /* as the game code: its stacks lie above 64 MB */
#endif
#define CJ_RING 1024u
#define CJ_LIGHTS 1024u                                         /* copies in one picture */
#define CJ_MAP 4096u                                            /* numbers of lights a course may have (Snowdream has more than 256) */
#define CJ_CAMS 32u
#define CJ_BATCH 24u
#define CW(p,o) (*(U*)((p)+(o)))
#define CF(p,o) (*(const float*)((p)+(o)))
#define CJ_IN static inline __attribute__((always_inline))
enum {CJ_NONE=0xFFFFFFFFu,CJ_COLOUR=0x40000000u};
struct CjJob {float32x4_t m[4];U l[4],blk,ex0,ex1,cam;};
static struct CjJob cj_ring[CJ_RING] __attribute__((aligned(32)));
static B cj_light[CJ_LIGHTS][64] __attribute__((aligned(32)));static float cj_cam[CJ_CAMS][32] __attribute__((aligned(32)));
static struct{uint16_t at,pic;} cj_map[CJ_MAP];static uint16_t cj_pic;static U cj_nl,cj_nc,cj_col[CJ_LIGHTS];static GuestRegisters *cj_bank;
static volatile U cj_on,cj_prod,cj_done,cj_sleep;
static volatile U cj_n,cj_old,cj_left,cj_us,cj_runs,cj_same,cj_diff,cj_most_l,cj_most_c,cj_waits,cj_top,cj_why[6];   /* why the old way: 0 another class of renderer or of lights, 1 ring full, 2 number of a light too high, 3 too many lights, 4 too many cameras */
CJ_IN float32x4_t cj_ld(const void *p){return vreinterpretq_f32_u8(vld1q_u8(p));}
CJ_IN void cj_st(void *p,float32x4_t v){vst1q_u8(p,vreinterpretq_u8_f32(v));}
CJ_IN float32x4_t cj_row(float32x4_t b,const float32x4_t *t){  /* sub_0004AF10, one row: the same order of additions */
    float32x4_t r=vmulq_lane_f32(t[3],vget_high_f32(b),1);r=vmlaq_lane_f32(r,t[2],vget_high_f32(b),0);r=vmlaq_lane_f32(r,t[1],vget_low_f32(b),1);return vmlaq_lane_f32(r,t[0],vget_low_f32(b),0);
}
CJ_IN void cj_mul(float32x4_t o[4],const float32x4_t b[4],const void *q){
    const B *const p=q;const float32x4_t t[4]={cj_ld(p),cj_ld(p+16),cj_ld(p+32),cj_ld(p+48)};for(int i=0;i<4;i++)o[i]=cj_row(b[i],t);
}
CJ_IN void cj_turn(float32x4_t m[4]){
    const float32x4x2_t a=vtrnq_f32(m[0],m[1]),b=vtrnq_f32(m[2],m[3]);
    m[0]=vcombine_f32(vget_low_f32(a.val[0]),vget_low_f32(b.val[0]));m[1]=vcombine_f32(vget_low_f32(a.val[1]),vget_low_f32(b.val[1]));
    m[2]=vcombine_f32(vget_high_f32(a.val[0]),vget_high_f32(b.val[0]));m[3]=vcombine_f32(vget_high_f32(a.val[1]),vget_high_f32(b.val[1]));
}
CJ_IN float32x4_t cj_sum(float32x4_t d){d=vmulq_f32(d,d);d=vaddq_f32(d,vrev64q_f32(d));return vaddq_f32(d,vcombine_f32(vget_high_f32(d),vget_low_f32(d)));}
CJ_IN void cj_turned(float *o,const float *m,const B *l){       /* sub_00037560 */
    const double a=CF(l,0),b=CF(l,4),c=CF(l,8);
    for(int i=0;i<3;i++){const double v=(double)m[i*4+2]*c+(double)m[i*4+1]*b+(double)m[i*4]*a;o[i]=(float)-(double)(float)v;}
}
#define CJ_K(a) (*(const float*)CJP(a))                          /* numbers in the game's image, never written */
CJ_IN void cj_lights(const U *list,const float *m,float *o){     /* sub_000FCC00 */
    int k=0;for(int i=0;i<4;i++){
        const U w=list[i];if(w==CJ_NONE)continue;
        if(w&CJ_COLOUR){const U v=cj_col[w&~CJ_COLOUR];const double q=CJ_K(0x1A2A1C);for(int c=0;c<3;c++)o[12+c]=(float)((double)(int)((v>>(16-8*c))&0xFF)*q);continue;}
        const B *const l=cj_light[w];const U kind=CW(l,0xC);const double r=CF(l,0x24),g=CF(l,0x28),b=CF(l,0x2C);
        if(!kind){o[12]=(float)(r+r);o[13]=(float)(g+g);o[14]=(float)(b+b);continue;}
        if(kind==1){cj_turned(o+k*4,m,l);o[16+k]=(float)r;o[20+k]=(float)g;o[24+k]=(float)b;k++;continue;}
        const float one=CJ_K(0x1A9F30);const double zero=CJ_K(0x1A9F34);const U fall=CW(l,0x30);
        const float32x4_t d=vsubq_f32((float32x4_t){CF(l,0x10),CF(l,0x14),CF(l,0x18),one},vld1q_f32(m+12)),q=cj_sum(d);
        double a=__builtin_sqrtf(vgetq_lane_f32(q,0));if(a<(double)one)a=one;
        a*=(double)CJ_K(0x18880C);
        if(kind==3){
            cj_turned(o+k*4,m,l);
            if(!fall)a=(double)one/(double)one;else{if(fall==2)a=a*a;else if(fall==3)a=a*(a*a);if(a!=zero)a=(double)one/a;}
        }else{
            float e=(float)a;
            if(!fall)e=1.0f;else if(fall==2)e=(float)((double)e*(double)e);else if(fall==3)e=(float)((double)e*(double)e*(double)e);
            if(!fall||(double)e!=zero)e=(float)((double)one/(double)e);
            a=e;float32x4_t v=q;
            if((double)vgetq_lane_f32(q,0)!=zero){               /* sub_0001E750: length 1 */
                const float32x4_t h=(float32x4_t){1.0f/__builtin_sqrtf(vgetq_lane_f32(q,0)),1.0f/__builtin_sqrtf(vgetq_lane_f32(q,1)),1.0f/__builtin_sqrtf(vgetq_lane_f32(q,2)),1.0f/__builtin_sqrtf(vgetq_lane_f32(q,3))},t=vmulq_f32(vmulq_f32(q,h),h);
                v=vmulq_f32(vmulq_f32(vmulq_f32(vsubq_f32(cj_ld(CJP(0x1FAE20)),t),h),cj_ld(CJP(0x1FAE30))),d);
            }
            o[k*4]=vgetq_lane_f32(v,0);o[k*4+1]=vgetq_lane_f32(v,1);o[k*4+2]=vgetq_lane_f32(v,2);
        }
        o[16+k]=(float)(a*r);o[20+k]=(float)(a*g);o[24+k]=(float)(a*b);k++;
    }
}
static __attribute__((hot)) void cj_one(const struct CjJob *j,B *blk){
    union{float f[28];float32x4_t q[7];}o;union{float f[16];float32x4_t q[4];}w;float32x4_t m[4],p[4];
    for(int k=0;k<7;k++)o.q[k]=vdupq_n_f32(0);
    for(int k=0;k<4;k++)w.q[k]=j->m[k];
    cj_lights(j->l,w.f,o.f);
    const float *const c=cj_cam[j->cam];cj_mul(m,w.q,c);cj_mul(p,m,c+16);cj_turn(p);cj_turn(m);
    for(int k=0;k<7;k++)cj_st(blk+k*16,o.q[k]);
    cj_st(blk+0x70,m[2]);for(int k=0;k<4;k++)cj_st(blk+0x80+k*16,p[k]);
    CW(blk,0xC0)=j->ex0;CW(blk,0xC4)=j->ex1;
}
static void rb_run(const struct CjJob *j);                       /* rib59.inc: snow trails and spray */
static void cj_drain(void){                                      /* the late sending thread only */
    U d=cj_done;if(d==cj_prod)return;
    const Q t=microseconds();const U d0=d;
    do{
        __sync_synchronize();const U e=cj_prod;
        for(;d!=e;d++){
            const struct CjJob *const j=&cj_ring[d%CJ_RING];__builtin_prefetch(&cj_ring[(d+2)%CJ_RING]);B *const blk=CJP(j->blk);if(j->cam>=CJ_CAMS){rb_run(j);__sync_synchronize();cj_done=d+1;continue;}
#ifdef OT_CJ_CHECK
            B x[0xC8] __attribute__((aligned(16)));cj_one(j,x);
            if(memcmp(x,blk,0xC8)){static U told;cj_diff++;if(told++<40){U i=0;while(CW(x,i)==CW(blk,i))i+=4;trace("PARTS DIFFERENT at +%x job %08x game %08x lights %x %x %x %x",i,CW(x,i),CW(blk,i),j->l[0],j->l[1],j->l[2],j->l[3]);}}else cj_same++;
#else
            __builtin_prefetch(blk,1);__builtin_prefetch(blk+0x40,1);__builtin_prefetch(blk+0x80,1);cj_one(j,blk);
#endif
            __sync_synchronize();cj_done=d+1;
        }
    }while(d!=cj_prod);
    const U e=(U)(microseconds()-t);cj_us+=e;cj_runs++;TL(20,(U)t,e,d-d0);
}
/* one light as it is now; equal ones are kept once per picture */
CJ_IN U cj_keep(U a,U i){
    if(i>cj_top)cj_top=i;
    if(i>=CJ_MAP){cj_why[2]++;return CJ_NONE-1;}
    const B *const s=CJP(a+(i<<6));const uint32x4_t s0=vld1q_u32((const U*)s),s1=vld1q_u32((const U*)(s+16)),s2=vld1q_u32((const U*)(s+32)),s3=vld1q_u32((const U*)(s+48));
    U k=cj_map[i].at;if(cj_map[i].pic==cj_pic){
        const U *const h=(const U*)cj_light[k];const uint32x4_t x=vorrq_u32(vorrq_u32(veorq_u32(s0,vld1q_u32(h)),veorq_u32(s1,vld1q_u32(h+4))),vorrq_u32(veorq_u32(s2,vld1q_u32(h+8)),veorq_u32(s3,vld1q_u32(h+12))));
        const uint32x2_t y=vorr_u32(vget_low_u32(x),vget_high_u32(x));if(!(vget_lane_u32(y,0)|vget_lane_u32(y,1)))return k;
    }
    if(cj_nl>=CJ_LIGHTS){cj_why[3]++;return CJ_NONE-1;}
    k=cj_nl++;U *const h=(U*)cj_light[k];vst1q_u32(h,s0);vst1q_u32(h+4,s1);vst1q_u32(h+8,s2);vst1q_u32(h+12,s3);cj_map[i].at=(uint16_t)k;cj_map[i].pic=cj_pic;return k;
}
static int cj_take(struct CjJob *j,const B *c,U list,const B *w,const B *own,U ex){
    const U mgr=R(0x1E98C8);const B *const g=CJP(mgr),*const l=CJP(list);if(CW(g,0)!=0x1A2E90){cj_why[0]++;return 0;}
    const U at=CW(g,0x10);
    for(U i=0;i<4;i++){const U v=CW(l,i*4);
        if(!i&&(v&0xFF000000u)){static U last,lk;if(lk>=cj_nl||v!=last||cj_col[lk]!=v){if(cj_nl>=CJ_LIGHTS){cj_why[3]++;return 0;}lk=cj_nl++;cj_col[lk]=last=v;}j->l[0]=CJ_COLOUR|lk;continue;}
        if(v>>31){j->l[i]=CJ_NONE;continue;}
        const U k=cj_keep(at,v);if(k==CJ_NONE-1)return 0;j->l[i]=k;}
    const float *const cam=(const float*)(c+0x1A580),*const ca2=(const float*)(c+0x1A600);U k=cj_nc;   /* the two that are used; another matrix lies between them */
    if(k){const float *h=cj_cam[k-1];uint32x4_t x=vdupq_n_u32(0);for(U i=0;i<16;i+=4){x=vorrq_u32(x,veorq_u32(vreinterpretq_u32_f32(vld1q_f32(cam+i)),vreinterpretq_u32_f32(vld1q_f32(h+i))));x=vorrq_u32(x,veorq_u32(vreinterpretq_u32_f32(vld1q_f32(ca2+i)),vreinterpretq_u32_f32(vld1q_f32(h+16+i))));}
        const uint32x2_t y=vorr_u32(vget_low_u32(x),vget_high_u32(x));if(vget_lane_u32(y,0)|vget_lane_u32(y,1))k=0;}
    if(!k){if(cj_nc>=CJ_CAMS){cj_why[4]++;return 0;}memcpy(cj_cam[cj_nc],cam,64);memcpy(cj_cam[cj_nc]+16,ca2,64);k=++cj_nc;}
    j->cam=k-1;
    float32x4_t m[4];for(int i=0;i<4;i++)m[i]=cj_ld((own?own:w)+i*16);
    if(own)cj_mul(m,m,w);
    for(int i=0;i<4;i++)j->m[i]=m[i];
    if(ex){const B *const e=CJP(ex);j->ex0=CW(e,0);j->ex1=CW(e,4);}else j->ex0=j->ex1=0;
    return 1;
}
static inline void cj_post(U blk){
    cj_ring[cj_prod%CJ_RING].blk=blk;__sync_synchronize();const U p=cj_prod+1;cj_prod=p;cj_n++;
    if(cj_sleep&&p-cj_done>=CJ_BATCH){cj_sleep=0;sceKernelSignalSema(late_go,1);}
}
/* T60: what cj_part needs of a mesh part's own data: the number of polygons (a sum over all its strips, two far memory reads each) and the place of its material. Emptied at the start of a race; the
 * strip list's address and length must still be the same. */
static struct {U pg,list,cnt_mat,sum;} cm_t[4096] __attribute__((aligned(16)));static volatile U cm_hit,cm_new,cm_diff;static int vs_free(U l);
CJ_IN U cm_sum(const B *L,U cnt){U s=0;for(U k=0;k<cnt;k++)s+=*(const uint16_t*)CJP(CW(CJP(CW(L,k*4)),8)+2);return s;}
CJ_IN int cj_lock(U vb,U *at){                                   /* 0016B070 with flags 0 when the buffer is free (d3d_native.py). The command 0x41710 is left out, as in ot_late_lock: the renderer does not know it */
    B *const v=CJP(vb);const U w=CW(v,0),l=CW(v,8);if((w&0x780000)||(w&0x70000)==0x50000)return 0;
    if(l){if(!vs_free(l))return 0;CW(v,8)=0;}
    *at=CW(v,4)|0x80000000u;return 1;
}
extern void __real_sub_001013D0(void);extern void sub_000FB5A0(void);extern void sub_0016B070(void);
/* stack at entry: return, object, part number, materials, parts (24 bytes each), world matrix, lights, matrices of the parts or 0, two words or 0 */
static __attribute__((hot)) void cj_part(void){
    GuestRegisters *const b=cj_bank;const U sp=b->reg_esp,ctx=b->reg_ecx;const B *const s=CJP(sp);B *const c=CJP(ctx);
    struct CjJob *const j=&cj_ring[cj_prod%CJ_RING];__builtin_prefetch(j,1);__builtin_prefetch((B*)j+32,1);__builtin_prefetch((B*)j+64,1);
    const U i=CW(s,8),mats=CW(s,12),rg=CW(c,0x18E5A8),pg=R(CW(s,16)+i*24+4),own=CW(s,28);
    const int full=cj_prod-cj_done>=CJ_RING-1,odd=CW(c,0)!=0x1A2B38;if(odd)cj_why[0]++;else if(full)cj_why[1]++;
    if(odd||full||(pg&&!cj_take(j,c,CW(s,24),CJP(CW(s,20)),own?CJP(own+i*64):NULL,CW(s,32)))){cj_old++;__real_sub_001013D0();return;}
#ifdef OT_CJ_CHECK
    __real_sub_001013D0();if(pg)cj_post(R(rg+0x5C));return;
#endif
    B *const rec=CJP(rg);CW(c,0x18E5A8)=rg+0x60;CW(rec,0x54)=pg;if(!pg){b->reg_esp=sp+36;return;}
    const B *const part=CJP(pg);__builtin_prefetch(part);__builtin_prefetch(rec+0x60,1);__builtin_prefetch(rec+0xB0,1);
    U set;if(__builtin_expect(c[0x196000],0)){CW(CJP(sp-64),0)=0;b->reg_esp=sp-64;b->reg_ecx=ctx;sub_000FB5A0();set=b->reg_eax;}else set=CW(c,0x196004);
    const U n=CW(c,0x1A788);
    {B *const a=CJP(sp-64);CW(a,0)=0;CW(a,4)=ctx+0x1A858+(n+CW(c,0x196010)*0x6A4)*0xE0;CW(a,8)=0;CW(a,12)=0;CW(a,16)=rg+0x5C;CW(a,20)=0;}
    if(!T60(4)||!cj_lock(CW(CJP(sp-64),4),&CW(rec,0x5C))){b->reg_esp=sp-64;b->reg_ecx=ctx;sub_0016B070();}CW(c,0x1A788)=n+1;CW(rec,0x58)=mats;
    const U cnt=CW(part,0x20);const B *const L=CJP(CW(part,0x28));U where;
    if(T60(4)&&cnt-1<0xFFFFu){
        const U h=(pg>>4)*2654435761u>>20,li=CW(part,0x28);if(cm_t[h].pg!=pg||cm_t[h].list!=li||(cm_t[h].cnt_mat>>16)!=cnt||(cm_t[h].cnt_mat&0xFFFF)==0xFFFF){
            const U m=R(CW(L,0)+4);cm_t[h].pg=pg;cm_t[h].list=li;cm_t[h].cnt_mat=cnt<<16|(m<0xFFFF?m:0xFFFF);cm_t[h].sum=cm_sum(L,cnt);cm_new++;}else cm_hit++;
        CW(c,0x195FD8)+=cm_t[h].sum;where=cm_t[h].cnt_mat&0xFFFF;if(where==0xFFFF)where=R(CW(L,0)+4);
#ifdef OT_STORE_CHECK
        if(where!=R(CW(L,0)+4)||cm_t[h].sum!=cm_sum(L,cnt)){static U told;cm_diff++;if(told++<20)trace("MESH TABLE DIFFERENT part %x material %x %x sum %u %u",pg,where,R(CW(L,0)+4),cm_t[h].sum,cm_sum(L,cnt));}
#endif
    }else{where=R(CW(L,0)+4);if((I)cnt>0){U sum=CW(c,0x195FD8);for(U k=0;k<cnt;k++)sum+=*(const uint16_t*)CJP(CW(CJP(CW(L,k*4)),8)+2);CW(c,0x195FD8)=sum;}}
    const B *const mat=CJP(R(mats+where*4));const U fl=CW(mat,0x40);
    CW(rec,0x50)=R(CW(s,4)+0x10);
    B *const st=CJP(CW(c,0x156D0));
    {const I id=*(const int16_t*)mat;R(0x1EAC20)=(U)id;*(uint16_t*)(st+0xC)=(uint16_t)(id>=0&&id<(I)CW(c,0x9B4C)?id:-1);}
    U mode=(fl>>17)&1,z=0;
    if(fl&0x40000){                                              /* sorted by depth: the one number of the product the list needs now */
        const float32x4_t t[4]={cj_ld(c+0x1A580),cj_ld(c+0x1A590),cj_ld(c+0x1A5A0),cj_ld(c+0x1A5B0)};const float far=vgetq_lane_f32(cj_row(j->m[3],t),2);
        mode=2;const double v=(float)((double)CJ_K(0x1A2AE8)-(double)far);z=__builtin_fabs(v)<2147483647.0?(U)(I)v:(U)(int64_t)v;}
    const U s0=(CW(st,0)&0xFFFF3FFFu)|mode<<14,s2=(CW(st,8)&0xFF000000u)|(z>0xFFFFFFu?0xFFFFFFu:z);CW(st,0)=s0;CW(st,8)=s2;
    const U s1=CW(st,4),s3=CW(st,12),s4=CW(st,16);
    if(s2==CW(c,0x195E48)&&s0==CW(c,0x195E40)&&CW(c,0x195E58)==set)CW(CJP(CW(c,0x195E54)),4)=rg;
    else{B *const g=CJP(set);const U at=CW(g,0x808);B *const e=CJP(at);CW(e,4)=s0;CW(e,8)=s1;CW(e,12)=s2;CW(e,16)=s3;CW(e,20)=s4;CW(g,0x808)=at+0x18;CW(e,0)=rg;}
    CW(rec,4)=0;CW(c,0x195E54)=rg;CW(c,0x195E40)=s0;CW(c,0x195E44)=s1;CW(c,0x195E48)=s2;CW(c,0x195E4C)=s3;CW(c,0x195E50)=s4;CW(c,0x195E58)=set;
    b->reg_esp=sp+36;cj_post(CW(rec,0x5C));
}
void __wrap_sub_001013D0(void){if(cj_on)cj_part();else __real_sub_001013D0();}
/* main thread */
static U cj_was;
static void cj_begin(U on){if(on&&!cj_was)memset(cm_t,0,sizeof cm_t);cj_was=on;if(cj_nl>cj_most_l)cj_most_l=cj_nl;if(cj_nc>cj_most_c)cj_most_c=cj_nc;cj_nl=cj_nc=0;if(!++cj_pic){memset(cj_map,0,sizeof cj_map);cj_pic=1;}cj_bank=ot_bank_get();cj_on=on;}
static void cj_finish(void){cj_on=0;if(cj_prod==cj_done)return;cj_waits++;sceKernelSignalSema(late_go,1);extern void ot_pause50(void);while(cj_prod!=cj_done)ot_pause50();__sync_synchronize();}
static void cj_tell(void){
    const U n=cj_n;if(!n&&!cj_old)return;
    trace("PARTS jobs=%u done in %u us (%u runs, per 100 jobs %u us) left at the sending=%u the old way=%u waits=%u most lights=%u cameras=%u",n,cj_us,cj_runs,n?(U)((Q)cj_us*100/n):0,cj_left,cj_old,cj_waits,cj_most_l,cj_most_c);
    if(cj_old)trace("PARTS the old way because: class=%u ring full=%u number too high=%u (highest %u) lights=%u cameras=%u",cj_why[0],cj_why[1],cj_why[2],cj_top,cj_why[3],cj_why[4]);
    for(U i=0;i<6;i++)cj_why[i]=0;
#ifdef OT_CJ_CHECK
    trace("PARTS CHECK same=%u DIFFERENT=%u",cj_same,cj_diff);
#endif
    cj_n=cj_us=cj_runs=cj_left=cj_old=cj_waits=cj_most_l=cj_most_c=0;
}
