/* T59, parts 2 to 4. Included by late.inc (after waits.inc). Needs game code g22 (sndobj.py g21 g22 t59): the strong sub_X_b here take the place of the translated ones, which stay as sub_X_o.
 * 2. Snow trails (sub_00042B10): the main thread copies the places of the trail, counts its ribbons, reserves their vertices and writes their list entries, as the game does. The vertices
 *    themselves (sub_00042B10 + sub_00101A90) are computed by the late sending thread, through the ring of cj.inc: always before the lists are sent. The copy is needed: the next step moves the trail.
 * 3. The same for the three ribbon layers of the snow spray (sub_00040A7F). The translated function runs with a place count of 1: it draws its first quad and sets its states, but no layer;
 *    the layers follow that quad in sub_00101A90. And the bones of a rider (sub_000FDF30): the main thread copies the bones, whoever does the rider's first shadow job blends them (sb_* in shadow_job.inc).
 * 4. The last thing a picture's sending does is to lock the four vertex buffers of the next picture (sub_000FF8C0). It stood there until the drawing thread had finished the picture before
 *    (3 ms, up to one picture in seven, and the main thread stood with it). Now the lock gives the address at once and the wait is made up before the first vertex is written.
 * OT_RB_CHECK: the translated code runs as well; records, list entries, counters and every vertex are compared. */
enum {RB_TRAIL=0xFFFFFFF1u,RB_SPRAY,RB_N=4096,RS_N=1024};
struct RbPlace {float32x4_t a,b;float s1,s0;U end,u;};
struct RsPlace {float32x4_t p[4];float f80,f84,f88,f8c;U u;float f94;U x98,end;};
static struct RbPlace rb_pool[RB_N] __attribute__((aligned(32)));static struct RsPlace rs_pool[RS_N] __attribute__((aligned(32)));static U rb_at,rs_at,rb_pic;
static struct {U t,at,n,head;} rb_last;extern volatile U ot_t68;
static volatile U rb_jobs[2],rb_verts,rb_old[6],rb_cut,rb_same,rb_us,rb_most,rs_most,vp_fence[4],vp_put,vp_main,vp_main_us,vp_late,vp_late_us,vp_early;   /* rb_old, the old way because: 0 another renderer, no texture or drawing off, 1 ring full, 2 copies full, 3 odd size */
extern SN_FN(sub_00042B10_o);extern SN_FN(sub_00040A7F_o);extern SN_FN(sub_00101A90_o);extern SN_FN(sub_000FDF30_o);extern SN_FN(sub_0016B070_q);
extern SN_FN(sub_000FBAE0_o);extern SN_FN(sub_000FBB30_o);extern SN_FN(sub_00101E90_o);extern SN_FN(sub_00102180_o);extern SN_FN(sub_001025B0_o);extern SN_FN(sub_00102936_o);extern SN_FN(sub_00100EA0_o);
/* ---- part 4: the buffers of the next picture ---- */
SN_FN(sub_0016B070_o){                             /* the lock when something is not as simple as usual (d3d_native.py): mostly because the fence of the buffer has not passed */
    if(T59(8)&&!SNR(esp+20)&&wide_on&&(wide_state()==4||(T60(1)&&late_level()>=30))){
        const U out=SNR(esp+16),o=out-(R(R(0x1E3C7C)+0x720)+0x15808u);
        if(o<=60&&!(o%20)){
            const U vb=SNR(esp+4),w=SNR(vb),l=SNR(vb+8);
            if(!(w&0x780000)&&(w&0x70000)!=0x50000&&l&&l!=R(R(0x1776C0)+0x1C)&&!vs_free(l)){   /* only a fence that is already in the stream: that one passes by itself */
                const U a=(SNR(vb+4)|0x80000000u)+SNR(esp+8);SNR(out)=a;__sync_synchronize();vp_fence[o/20]=l;vp_put++;b->reg_ecx=out;SN_RET(esp+24,a);}
        }
    }
    return sub_0016B070_q(b,mo,esp,ecx);
}
static __attribute__((noinline,cold)) void vp_wait(U k,U late){
    const U l=vp_fence[k];if(!l)return;
    if(!vs_free(l)){const Q t=microseconds();draw_kick();do pause_us(30);while(!vs_free(l));const U e=(U)(microseconds()-t);TL(TLK_MWAIT,(U)t,e,late?11:10);if(late){vp_late++;vp_late_us+=e;}else{vp_main++;vp_main_us+=e;}}
    else vp_early++;
    __sync_synchronize();vp_fence[k]=0;
}
#define VP_USE(k) do{if(__builtin_expect(vp_fence[k]!=0,0))vp_wait(k,0);}while(0)
#define VP_FN(x,k) SN_FN(sub_##x##_b){VP_USE(k);return sub_##x##_o(b,mo,esp,ecx);}
VP_FN(000FBAE0,0) VP_FN(00101E90,0) VP_FN(00102180,0) VP_FN(001025B0,0) VP_FN(00102936,0) VP_FN(000FBB30,1) VP_FN(00100EA0,1)
/* ---- the vertices, late sending thread ---- */
CJ_IN U rb_clamp(I v){return v<=0?0:v>=128?255u:(U)v*2;}                    /* sub_00101A90: twice the value, 0 to 255 */
CJ_IN I rb_int(double v){return __builtin_fabs(v)<2147483647.0?(I)v:(I)(int64_t)v;}   /* sub_0015CA68 */
CJ_IN void rb_vert(B *o,float32x4_t p,U col,U u,U v){cj_st(o,p);CW(o,0x10)=col;CW(o,0x14)=u;CW(o,0x18)=v;}
static __attribute__((hot)) void rb_trail(const struct CjJob *j,B *o){
    const struct RbPlace *p=rb_pool+j->l[0],*const e=p+j->l[1];const float amp=j->l[2]?128.0f:-64.0f;const float32x4_t off=j->m[0];U left=j->l[3],n=0,odd=0;int side=-1;
    for(;p!=e&&left;p++){
        __builtin_prefetch(p+4);__builtin_prefetch(o+96,1);__builtin_prefetch(o+128,1);
        I x=(I)(amp*p->s0),y=(I)(amp*p->s1);if(x<0)x=0;if(y<0)y=0;const int to=x<=y;
        if(side!=to){if(side!=-1){if(n){CW(o,-48)=0xFFFFFF;CW(o,-16)=0xFFFFFF;}x=y=0;}side=to;}
        const U v=odd?0x3F800000u:0;
        rb_vert(o,vsubq_f32(p->a,off),0xFFFFFFu|rb_clamp(x)<<24,to?p->u:0,v);rb_vert(o+32,vsubq_f32(p->b,off),0xFFFFFFu|rb_clamp(y)<<24,to?0:p->u,v);
        o+=64;n+=2;odd^=1;
        if((p->end&255)&&p!=rb_pool+j->l[0]+(j->ex0?0:-1)){if(n>2)left-=n;else o-=n*32;n=0;}      /* ex0: the first place is the moving end, its mark does not count */
    }
}
static __attribute__((hot)) void rb_spray(const struct CjJob *j,B *o){
    const struct RsPlace *const p0=rs_pool+j->l[0],*const e=p0+j->l[1];U left=j->l[3];const double kc=CJ_K(0x188B84),ka=CJ_K(0x188B80),k70=CJ_K(0x188A70),one=CJ_K(0x1A9F30),kv=CJ_K(0x188B90),kt=CJ_K(0x1887F8);
    U col[75];const double inv=one/k70;
    for(const struct RsPlace *p=p0;p!=e;p++){
        const float s=(float)((k70-(double)p->f94)*inv);const U r=rb_clamp(rb_int((double)p->f84*kc)),g=rb_clamp(rb_int((double)p->f88*kc)),b=rb_clamp(rb_int((double)p->f8c*kc)),a=rb_clamp(rb_int((double)s*(double)p->f80*ka));
        col[p-p0]=a<<24|r<<16|g<<8|b;}
    for(int k=1;k<4;k++){
        const float t0=(float)(kt-(double)(float)(k-1)*kv),t1=(float)(kt-(double)(float)k*kv);U v0,v1,n=0;memcpy(&v0,&t0,4);memcpy(&v1,&t1,4);
        for(const struct RsPlace *p=p0;p!=e&&left;p++){
            __builtin_prefetch(p+3);__builtin_prefetch(o+96,1);__builtin_prefetch(o+128,1);
            rb_vert(o,p->p[k-1],col[p-p0],p->u,v0);rb_vert(o+32,p->p[k],col[p-p0],p->u,v1);o+=64;n+=2;
            if(p->end&255){if(n>2)left-=n;else o-=n*32;n=0;}
        }
        if(!left)break;
        if(n>2)left-=n;else o-=n*32;
    }
}
#ifdef OT_RB_CHECK
static volatile U rc_same,rc_diff,rc_vsame,rc_vdiff;static B rc_buf[64*320] __attribute__((aligned(32)));static struct CjJob rc_job;static U rc_posted;
#endif
static void rb_run(const struct CjJob *j){
    if(vp_fence[0])vp_wait(0,1);
    const U t=(U)microseconds();B *const o=CJP(j->blk);
#ifdef OT_RB_CHECK
    const U len=j->l[3]*32;if(len+4096>sizeof rc_buf){rc_vdiff++;return;}
    memcpy(rc_buf,o,len);if(j->cam==RB_TRAIL)rb_trail(j,rc_buf);else rb_spray(j,rc_buf);
    if(memcmp(rc_buf,o,len)){static U told;rc_vdiff++;if(told++<30){U i=0;while(CW(rc_buf,i)==CW(o,i))i+=4;trace("RIBBON DIFFERENT %s vertex %u of %u +%x job %08x game %08x",j->cam==RB_TRAIL?"trail":"spray",i/32,len/32,i%32,CW(rc_buf,i),CW(o,i));}}else rc_vsame++;
#else
    if(j->cam==RB_TRAIL)rb_trail(j,o);else rb_spray(j,o);
#endif
    rb_verts+=j->l[3];rb_us+=(U)microseconds()-t;
}
/* ---- main thread ---- */
static void rb_begin(void){if(rb_at>rb_most)rb_most=rb_at;if(rs_at>rs_most)rs_most=rs_at;rb_at=rs_at=0;rb_last.t=0;}
static __attribute__((noinline)) U rb_set(GuestRegisters *b,U ctx,U sp){const GuestRegisters keep=*b;W(sp-64,0);b->reg_esp=sp-64;b->reg_ecx=ctx;sub_000FB5A0();const U s=b->reg_eax;*b=keep;return s;}
/* one ribbon of n points: the record, the vertices' places, the list entry (sub_00101A90 without its loop). 0: the game's own limit is reached */
static int rb_emit(GuestRegisters *b,B *c,U ctx,U sp,U n){
    const U rg=CW(c,0x18E5B4);CW(c,0x18E5B4)=rg+0x10;if((I)((rg+0x10-CW(c,CW(c,0x196008)*4+0x18E600))&~15u)>=0x8000)return 0;
    const U set=__builtin_expect(c[0x196000],0)?rb_set(b,ctx,sp):CW(c,0x196004);
    const U start=CW(c,0x15804),top=CW(c,0x157F4);U e=start+n;e+=e&1;CW(c,0x15804)=e;CW(c,0x157F4)=(I)top>(I)e?top:e;
    const B *const st=CJP(CW(c,0x156D0));B *const rec=CJP(rg),*const g=CJP(set);const U l=CW(g,0x808);B *const q=CJP(l);
    CW(rec,12)=start;CW(rec,8)=n;CW(rec,4)=0;vst1q_u8(q+4,vld1q_u8(st));CW(q,20)=CW(st,16);CW(g,0x808)=l+0x18;CW(q,0)=rg;CW(c,0x195FD8)+=n-2;return 1;
}
static int rb_ready(const B *c){                   /* the renderer as known, drawing on, a texture set */
    if(CW(c,0)!=0x1A2B38||(*CJP(0x1EAC24)&1)||*(const int16_t*)CJP(CW(c,0x156D0)+0xC)<0){rb_old[0]++;return 0;}
    if(cj_prod-cj_done>=CJ_RING-1){rb_old[1]++;return 0;}
    return 1;
}
static void rb_post(struct CjJob *j,U kind,U at,U left){
    j->cam=kind;j->l[3]=left;
#ifdef OT_RB_CHECK
    rc_job=*j;rc_job.blk=at;rc_posted=1;return;
#endif
    cj_ring[cj_prod%CJ_RING].blk=at;__sync_synchronize();cj_prod=cj_prod+1;if(cj_sleep){cj_sleep=0;sceKernelSignalSema(late_go,1);}
}
static int rb_do_trail(GuestRegisters *b,ptrdiff_t mo,U esp,U ecx){
    const U ctx=R(R(0x1E3C7C)+0x720);B *const c=CJP(ctx);const B *const t=CJP(ecx);if(!rb_ready(c))return 0;
    const I cnt=(I)CW(t,0x1944)-1;const U first=t[0x1950]!=0,places=(cnt>0?(U)cnt:0)+first,head=CW(t,0x1940);I i=(I)head-1;if(cnt>100||i<-1||i>=100){rb_old[3]++;return 0;}
    if(places<2)return 1;                                        /* no ribbon of more than two points */
    U k,n=0,left=0,open=1;const U at0=CW(c,0x15804);
    if(rb_last.t==ecx&&rb_last.n==places&&rb_last.head==head)k=rb_last.at;else{if(rb_at+places>RB_N){rb_old[2]++;return 0;}k=~0u;}
    struct RbPlace *d=rb_pool+(k==~0u?rb_at:k);
    if(k==~0u){
        k=rb_at;rb_at+=places;rb_last.t=ecx;rb_last.n=places;rb_last.head=head;rb_last.at=k;
        if(first){d->a=cj_ld(t);d->b=cj_ld(t+16);vst1q_u32((U*)&d->s1,vld1q_lane_u32((const U*)(t+0x2C),vld1q_u32((const U*)(t+0x30)),1));d++;}
        const I far_=ot_t68&8?448:192;                              /* T68: two lines a place, and early enough */
        for(I x=0;x<cnt;x++,i--,d++){
            if(i<0)i+=100;
            const B *const e=t+i*64+0x40;__builtin_prefetch(e-far_);if(far_>192)__builtin_prefetch(e-far_+32);__builtin_prefetch(d+3,1);d->a=cj_ld(e);d->b=cj_ld(e+16);vst1q_u32((U*)&d->s1,vld1q_lane_u32((const U*)(e+0x2C),vld1q_u32((const U*)(e+0x30)),1));}
        d=rb_pool+k;
    }else rb_same++;
    b->reg_ecx=ctx;b->reg_esp=esp-64;W(esp-64,0);{recomp_func_t f=recomp_resolve_icall(CW(CJP(0x1A2B38),0x7C));if(!f){rb_old[0]++;return 0;}f();}
    struct CjJob *const j=&cj_ring[cj_prod%CJ_RING];j->m[0]=vmulq_n_f32(cj_ld(CJP(b->reg_eax)+0x20),CJ_K(0x188A98));b->reg_esp=esp;b->reg_ecx=ecx;
    for(U x=0;x<places&&open;x++){n+=2;if((d[x].end&255)&&!(first&&!x)){if(n>2){if(rb_emit(b,c,ctx,esp,n))left+=n;else open=0;}n=0;}}
    if(open&&n>2){if(rb_emit(b,c,ctx,esp,n))left+=n;else open=0;}
    if(!open)rb_cut++;
    if(left){j->l[0]=k;j->l[1]=places;j->l[2]=SNP(esp+4)[0];j->ex0=first;rb_jobs[0]++;rb_post(j,RB_TRAIL,(at0<<5)+CW(c,0x15808),left);}
    return 1;
}
static void rb_do_spray(GuestRegisters *b,U esp,U obj,U cnt){
    const U ctx=R(R(0x1E3C7C)+0x720);B *const c=CJP(ctx);const B *const s=CJP(obj);const U places=cnt-1,k=rs_at;rs_at+=places;struct RsPlace *d=rs_pool+k;U x=CW(s,0x54),left=0,open=1,at0=CW(c,0x15804);
    for(U i=0;i<places;i++,x++,d++){
        if(x>=75)x-=75;
        const B *const e=s+x*160+0x60;__builtin_prefetch(e+320);__builtin_prefetch(e+384);
        d->p[0]=cj_ld(e);d->p[1]=cj_ld(e+16);d->p[2]=cj_ld(e+32);d->p[3]=cj_ld(e+48);vst1q_u8((B*)&d->f80,vld1q_u8(e+0x80));vst1q_u8((B*)&d->u,vld1q_u8(e+0x90));}
    d=rs_pool+k;
    for(int l=0;l<3&&open;l++){U n=0;for(U i=0;i<places&&open;i++){n+=2;if(d[i].end&255){if(n>2){if(rb_emit(b,c,ctx,esp,n))left+=n;else open=0;}n=0;}}if(open&&n>2){if(rb_emit(b,c,ctx,esp,n))left+=n;else open=0;}}
    if(!open)rb_cut++;
    if(left){struct CjJob *const j=&cj_ring[cj_prod%CJ_RING];j->l[0]=k;j->l[1]=places;j->l[2]=0;rb_jobs[1]++;rb_post(j,RB_SPRAY,(at0<<5)+CW(c,0x15808),left);}
}
#ifdef OT_RB_CHECK
/* What the main thread writes: once by the code above, then put back and once by the translated code. */
struct RcState {U rg,at,top,sum,set,l;B rec[1024],ent[1536];};
static void rc_take(B *c,struct RcState *s,U rg0,U l0){s->rg=CW(c,0x18E5B4);s->at=CW(c,0x15804);s->top=CW(c,0x157F4);s->sum=CW(c,0x195FD8);s->set=CW(c,0x196004);s->l=CW(CJP(s->set),0x808);memcpy(s->rec,CJP(rg0),sizeof s->rec);memcpy(s->ent,CJP(l0),sizeof s->ent);}
static void rc_back(B *c,const struct RcState *s){CW(c,0x18E5B4)=s->rg;CW(c,0x15804)=s->at;CW(c,0x157F4)=s->top;CW(c,0x195FD8)=s->sum;CW(CJP(s->set),0x808)=s->l;memcpy(CJP(s->rg),s->rec,sizeof s->rec);memcpy(CJP(s->l),s->ent,sizeof s->ent);}
static void rc_verdict(const char *what,const struct RcState *n,const struct RcState *o){static U told;if(memcmp(n,o,sizeof *n)){rc_diff++;if(told++<30)trace("RIBBON LISTS DIFFERENT %s record %x %x vertices %u %u top %u %u sum %u %u list %x %x data %d %d",what,n->rg,o->rg,n->at,o->at,n->top,o->top,n->sum,o->sum,n->l,o->l,memcmp(n->rec,o->rec,sizeof n->rec),memcmp(n->ent,o->ent,sizeof n->ent));}else rc_same++;}
static void rc_send(void){if(!rc_posted)return;rc_posted=0;cj_ring[cj_prod%CJ_RING]=rc_job;__sync_synchronize();cj_prod=cj_prod+1;if(cj_sleep){cj_sleep=0;sceKernelSignalSema(late_go,1);}}
#endif
SN_FN(sub_00042B10_b){
    if(!cj_on||b!=cj_bank||!T59(2))return sub_00042B10_o(b,mo,esp,ecx);
#ifdef OT_RB_CHECK
    {const U ctx=R(R(0x1E3C7C)+0x720);B *const c=CJP(ctx);if(c[0x196000])rb_set(b,ctx,esp);static struct RcState s0,s1,s2;const U rg=CW(c,0x18E5B4),l=CW(CJP(CW(c,0x196004)),0x808);rc_take(c,&s0,rg,l);const GuestRegisters keep=*b;rc_posted=0;
     const int done=rb_do_trail(b,mo,esp,ecx);rc_take(c,&s1,rg,l);rc_back(c,&s0);*b=keep;VP_USE(0);const uint64_t r=sub_00042B10_o(b,mo,esp,ecx);if(done){rc_take(c,&s2,rg,l);rc_verdict("trail",&s1,&s2);rc_send();}return r;}
#endif
    if(!rb_do_trail(b,mo,esp,ecx))return sub_00042B10_o(b,mo,esp,ecx);
    SN_RET(esp+8,b->reg_eax);
}
static U rs_obj,rs_cnt;
SN_FN(sub_00101A90_b){
    if(__builtin_expect(rs_obj!=0,0)&&b==cj_bank){const U o=rs_obj,sp=esp-128;rs_obj=0;const uint64_t r=sub_00101A90_o(b,mo,esp,ecx);const GuestRegisters keep=*b;rb_do_spray(b,sp,o,rs_cnt);*b=keep;return r;}
    return sub_00101A90_o(b,mo,esp,ecx);
}
SN_FN(sub_00040A7F_b){
    if(cj_on&&b==cj_bank&&T59(4)){
        const U obj=SNR(esp+0x28),cnt=SNR(obj+0x50);
        if((I)cnt>1){
            if(cnt>75||SNR(obj+0x54)>=75)rb_old[3]++;
            else if(rs_at+cnt>RS_N)rb_old[2]++;
            else if(rb_ready(CJP(R(R(0x1E3C7C)+0x720)))){
#ifdef OT_RB_CHECK
                {   /* new: the quad and the layers; put back; old: all of it */
                 const U ctx=R(R(0x1E3C7C)+0x720);B *const c=CJP(ctx);if(c[0x196000])rb_set(b,ctx,esp-0x400);static struct RcState s0,s1,s2;static B stk[0x2000];const U rg=CW(c,0x18E5B4),l=CW(CJP(CW(c,0x196004)),0x808);const U lo=esp&~15u;
                 static B st0[0x40];memcpy(st0,CJP(CW(c,0x156D0)),0x40);
                 rc_take(c,&s0,rg,l);const GuestRegisters keep=*b;memcpy(stk,CJP(lo),sizeof stk);rc_posted=0;rs_obj=obj;rs_cnt=cnt;SNR(obj+0x50)=1;sub_00040A7F_o(b,mo,esp,ecx);SNR(obj+0x50)=cnt;rs_obj=0;
                 rc_take(c,&s1,rg,l);rc_back(c,&s0);*b=keep;memcpy(CJP(lo),stk,sizeof stk);memcpy(CJP(CW(c,0x156D0)),st0,0x40);const uint64_t r=sub_00040A7F_o(b,mo,esp,ecx);rc_take(c,&s2,rg,l);rc_verdict("spray",&s1,&s2);rc_send();return r;}
#endif
                rs_obj=obj;rs_cnt=cnt;SNR(obj+0x50)=1;const uint64_t r=sub_00040A7F_o(b,mo,esp,ecx);SNR(obj+0x50)=cnt;
                if(rs_obj){rs_obj=0;static U told;if(told++<5)trace("spray: the first quad was not drawn");}
                return r;
            }
        }
    }
    return sub_00040A7F_o(b,mo,esp,ecx);
}
/* the bones of a rider: bones, tables, joints, their number, where to (0 = the renderer's place) */
SN_FN(sub_000FDF30_b){
    sb_have=sb_stale=0;
    if(cj_on&&b==cj_bank&&T59(4)&&sj_on&&!SNR(esp+20)&&SNR(esp+4)==0x1F7660u&&!R(0x1EACE0)&&SNR(esp+16)-1<SJ_NMAT&&(ot_sj_mode&127)==127){
        sb_keep(SNP(0x1F7660),SNP(SNR(esp+8)),SNR(esp+12),SNR(esp+16));
#ifdef OT_RB_CHECK
        sub_000FDF30_o(b,mo,esp,ecx);memcpy(sb_want[sb_s],ram+(ot_shadow_mats&0x3ffffff),SNR(esp+16)*64);memset(ram+(ot_shadow_mats&0x3ffffff),0x7f,SNR(esp+16)*64);
#endif
        ot_shadow_mats=SNR(ecx+0x1A784);ot_shadow_nmat=SNR(esp+16);SN_RET(esp+24,b->reg_eax);
    }
    return sub_000FDF30_o(b,mo,esp,ecx);
}
static void rb_tell(void){
    if(rb_jobs[0]||rb_jobs[1]||rb_old[0]||rb_old[1]||rb_old[2]||rb_old[3])trace("RIBBONS trails=%u (copy used again %u) sprays=%u vertices=%u us=%u at the game's limit=%u most places %u %u | the old way: state=%u ring=%u copies=%u size=%u",rb_jobs[0],rb_same,rb_jobs[1],rb_verts,rb_us,rb_cut,rb_most,rs_most,rb_old[0],rb_old[1],rb_old[2],rb_old[3]);
    if(vp_put)trace("NEXT BUFFERS locked without waiting=%u, free at the first use=%u, main thread waited %u times %u us, sending thread %u times %u us",vp_put,vp_early,vp_main,vp_main_us,vp_late,vp_late_us);
    if(sb_kept)trace("BONES kept=%u blended by a job=%u at once=%u us=%u wrong number=%u",sb_kept,sb_done,sb_forced,sb_us,sb_odd);
    if(sj_holds||sj_helped[2])trace("HOLD sendings with shadow jobs held back=%u, jobs left at that moment=%u, the helper called back=%u | second helper: jobs=%u us=%u, on core 1=%u 2=%u 3=%u, mask %x",sj_holds,sj_hold_left,sj_poked_n,sj2_jobs,sj_helped[2],sj2_on[1],sj2_on[2],sj2_on[3],sj2_mask);
#ifdef OT_RB_CHECK
    trace("RIBBON CHECK lists same=%u DIFFERENT=%u vertices same=%u DIFFERENT=%u bones same=%u DIFFERENT=%u",rc_same,rc_diff,rc_vsame,rc_vdiff,sb_same,sb_diff);
#endif
    rb_jobs[0]=rb_jobs[1]=rb_same=rb_verts=rb_us=rb_cut=rb_most=rs_most=vp_put=vp_early=vp_main=vp_main_us=vp_late=vp_late_us=sb_kept=sb_done=sb_forced=sb_us=sj_holds=sj_hold_left=sj_poked_n=sj2_jobs=sj_helped[2]=0;for(U i=0;i<4;i++)rb_old[i]=sj2_on[i]=0;
}
