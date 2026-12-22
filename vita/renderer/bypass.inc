/* T52: GXM draws straight from the records of ot_bp_objects / ot_bp_terrain (end of game code unit 11). A record follows a draw that came the usual way, so program, state, constants and
 * formats are those of the registers; only the addresses, the textures and the index list change from draw to draw. The registers stay as the usual draw left them. A draw that needs more
 * (a model that is not kept yet, another kind of texture, state not set) is put into the registers and goes through nat_draw, and the registers are put back at the end of the record.
 * Record, objects:  tag, D0, C0, context, then per mesh part: strips, vertex data, constants block, per strip: index list, texture number
 *         terrain:  tag|1 (near) or 2 (far), offset0, 0, context, then per draw: offset of the vertices, index list, count | texture 2 << 16, texture 0 | texture 1 << 16 */
#define BP_LISTS 8192u
#define BP_TEX 1280u
typedef struct {U ptr,serial,uses,epoch;Q sig,sum;NatList l;} BpList;
static BpList bp_lists[BP_LISTS];
static struct {U serial,ctl;const NatTex *t;} bp_texs[3][BP_TEX];
static struct {volatile U copied,runs,draws,slow,culled,odd,lists,changed,temp,diff,same,unknown,nolist,kind[3];} bp_m;
static U bp_reg[16],bp_tr[3][4],bp_dirty;
static void bp_report(void){
    if(!bp_m.runs)return;
    trace("direct draws: records=%u draws=%u culled=%u through the registers=%u WITHOUT LIST=%u odd textures=%u lists new=%u changed=%u not kept=%u | from a copy=%u",bp_m.runs,bp_m.draws,bp_m.culled,bp_m.slow,bp_m.nolist,bp_m.odd,bp_m.lists,bp_m.changed,bp_m.temp,bp_m.copied);bp_m.copied=0;
#ifdef OT_BP_CHECK
    trace("DIRECT CHECK same=%u DIFFERENT=%u unknown=%u | same per vertex program: objects=%u near terrain=%u far terrain=%u",bp_m.same,bp_m.diff,bp_m.unknown,bp_m.kind[0],bp_m.kind[1],bp_m.kind[2]);
#endif
    bp_m.nolist=bp_m.runs=bp_m.draws=bp_m.culled=bp_m.slow=bp_m.odd=bp_m.lists=bp_m.changed=bp_m.temp=0;
}
static void bp_rebase(uint16_t *o,const uint16_t *s,U n,U lo){
    U i=0;const uint16x8_t b=vdupq_n_u16((uint16_t)lo);for(;i+8<=n;i+=8)vst1q_u16(o+i,vsubq_u16(vld1q_u16(s+i),b));for(;i<n;i++)o[i]=(uint16_t)(s[i]-lo);
}
static inline Q bp_sig(const uint16_t *s,U n){                   /* n >= 3: first, middle and last eight bytes */
    if(n<4)return s[0]|(Q)s[1]<<16|(Q)s[2]<<32;
    Q a,b,c;const U h=n/2<n-4?n/2:n-4;memcpy(&a,s,8);memcpy(&b,s+h,8);memcpy(&c,s+n-4,8);return (a*31+b)*31+c;
}
/* the list as GXM wants it. Kept ones are looked at once per picture they are used in, first, middle and last eight bytes; every 64th time all of it. */
static const NatList *bp_list(U ptr,U n){
    static NatList tmp;ptr=PHYS(ptr);if(n<3||n>=NAT_INDEX||ptr+2*n>VRAM)return NULL;
    const uint16_t *const s=(const uint16_t*)(ram+ptr);U h=((ptr>>1)*2654435761u)>>19;BpList *e=NULL,*q;
    for(U j=0;j<12;j++){
        q=&bp_lists[(h+j)&(BP_LISTS-1)];
        if(q->epoch!=bp_epoch){if(!e)e=q;break;}
        if(q->ptr==ptr&&q->l.count==n){
            if(q->serial==serial)return &q->l;
            q->serial=serial;++q->uses;if(bp_sig(s,n)==q->sig&&((q->uses&63)||nat_sum((const B*)s,2*n)==q->sum))return &q->l;
            bp_m.changed++;e=q;break;
        }
    }
    U lo=65535,hi=0;for(U i=0;i<n;i++){if(s[i]<lo)lo=s[i];if(s[i]>hi)hi=s[i];}
    const U room=(n*2+31)&~15u;NatList *l=&tmp;uint16_t *o;
    if(e&&nat_lheap&&room<=LIST_BYTES-nat_lat){
        o=(uint16_t*)(nat_lheap+nat_lhalf*LIST_BYTES+nat_lat);nat_lat+=room;l=&e->l;e->ptr=ptr;e->serial=serial;e->uses=0;e->epoch=bp_epoch;
        e->sig=bp_sig(s,n);e->sum=nat_sum((const B*)s,2*n);bp_m.lists++;
    }else{o=nat_take(room);bp_m.temp++;if(!o)return NULL;if(e)ot_list_full=1;}
    bp_rebase(o,s,n,lo);l->ready=1;l->count=l->ni=n;l->lo=lo;l->hi=hi;l->ix=o;return l;
}
/* the texture with number idx for one stage; NULL: not one the short way can take */
static const NatTex *bp_texture(U ctx,U stage,I idx,U was){
    if(idx<0||(U)idx>=BP_TEX)return NULL;
    const U b=0x1b00+64*stage,ctl=(REG(b+20)&0x0f3f0000)|(REG(b+8)&0xf0f);
    if(bp_texs[stage][idx].serial==serial&&bp_texs[stage][idx].ctl==ctl)return bp_texs[stage][idx].t;
    const U hdr=R(ctx+(U)idx*0x28+0x9B60),a=REG(b),f=REG(b+4);const NatTex *t=NULL;
    if(hdr&&!R(hdr+16)&&(R(hdr)&0x70000)==0x40000){
        const U nf=R(hdr+12),c0=was>>8&255,c1=nf>>8&255;
        if(!((nf^was)&0xf4)&&(c0<16)==(c1<16)){REG(b)=R(hdr+4);REG(b+4)=nf;const SceGxmTexture *g=nat_texture(stage);REG(b)=a;REG(b+4)=f;
            if(g){const NatTex *q=(const NatTex*)((const B*)g-offsetof(NatTex,t));if(q>=nat_maps&&q<nat_maps+NAT_MAPS)t=q;}}
    }
    if(!t)bp_m.odd++;
    bp_texs[stage][idx].serial=serial;bp_texs[stage][idx].ctl=ctl;bp_texs[stage][idx].t=t;return t;
}
static void bp_restore(void);
#ifdef OT_PICS
static U gd_now,gd_a,gd_b,gd_told;static struct {const NatTex *t,*old;U at;} gd_t[3][BP_TEX];
static void gd_texture(U s,I i,const NatTex *t){
    if(i<0||(U)i>=BP_TEX||gd_t[s][i].t==t)return;
    if(gd_t[s][i].t&&gd_t[s][i].old==t&&serial-gd_t[s][i].at<=12&&gd_told<60){gd_told++;trace("GROUND texture %d of stage %u was another one for %u pictures (up to picture %u): %08x format %08x instead of %08x format %08x",i,s,serial-gd_t[s][i].at,serial,gd_t[s][i].t->key,gd_t[s][i].t->fmt,t->key,t->fmt);}
    gd_t[s][i].old=gd_t[s][i].t;gd_t[s][i].t=t;gd_t[s][i].at=serial;
}
static void gd_frame(void){                                       /* a: two pictures ago, b: the last one */
    static U n;if(gd_a>=60&&gd_now>=60&&4*gd_b<3*(gd_a<gd_now?gd_a:gd_now)&&n++<60)trace("GROUND pieces drawn: %u, then %u, then %u (picture %u)",gd_a,gd_b,gd_now,serial);
    gd_a=gd_b;gd_b=gd_now;gd_now=0;
}
#endif
/* the usual way for one draw: dv, dc = how far vertices and constants block are from those in the registers */
static void bp_slow(U ctx,U dv,U dc,const NatList *l,const I *tex,U nt){
    int odd=0;
    for(U i=0;i<16;i++){const U f=REG(0x1760+4*i);if(bytes(f))REG(0x1720+4*i)=bp_reg[i]+(f>>8?dv:dc);}
    for(U i=0;i<nt;i++){const U b=0x1b00+64*i;
        if(tex[i]<0){REG(b+12)=0;odd=1;}else{const U hdr=R(ctx+(U)tex[i]*0x28+0x9B60);REG(b)=R(hdr+4);REG(b+4)=R(hdr+12);REG(b+12)=bp_tr[i][2];if((REG(b+4)^bp_tr[i][1])&0xf4)odd=1;}}
    nat_dirt|=D_VA|D_VU|D_TEX|D_PS|D_FU;layout_dirty=1;bp_dirty=1;bp_m.slow++;
    prim=nat_prim=6;nat_n=0;nat_put=0;nat_cur=l;nat_defer=1;nat_begin(0);
    if(odd)bp_restore();                                          /* its pixel program is not that of the others */
}
static void bp_restore(void){
    if(!bp_dirty)return;
    bp_dirty=0;for(U i=0;i<16;i++)REG(0x1720+4*i)=bp_reg[i];
    for(U i=0;i<3;i++){const U b=0x1b00+64*i;REG(b)=bp_tr[i][0];REG(b+4)=bp_tr[i][1];REG(b+12)=bp_tr[i][2];}
    nat_dirt|=D_VA|D_VU|D_TEX|D_PS|D_FU;layout_dirty=1;
}
/* only the texture's format was written since: the pixel program is looked up again, as nat_draw does it */
static void bp_refresh(int v){
    if(!(nat_dirt&D_PS)||(nat_dirt&(D_VA|D_ST)))return;
    if(!(REG(0x358)&0x1010101)||(REG(0x304)&&!REG(0x344)&&REG(0x348)==1))return;
    const int p=nat_pixel(v);if(p<0)return;
    SceGxmFragmentProgram *f=nat_fragment((U)p,0);if(!f)return;
    nc.mat=1;nc.v=v;nc.p=p;nc.fp=f;nat_dirt&=~D_PS;
}
static int bp_ready(int v){                                       /* what the last draw set is what the registers ask for */
    bp_refresh(v);
    return (nat_opt&O_STATE)&&in_scene&&nat_dirty&&nc.va&&nc.vv==v&&nc.vp&&nc.bvp==nc.vp&&nc.mat&&nc.v==v&&nc.fp&&nc.p>=0&&nc.fixed&&nc.colour==1&&!nc.points&&nc.ns==1&&!(nat_dirt&(D_PS|D_VA|D_ST));
}
/* the five planes of nat_outside for one matrix */
typedef struct {float a[5][4];} BpPlanes;
static void bp_planes(BpPlanes *o,const float *X,const float *Y,const float *W){
    const float sx=ctable[58][0],sy=ctable[58][1],tx=ctable[59][0],ty=ctable[59][1];
    for(U i=0;i<4;i++){o->a[0][i]=X[i]*sx+(tx+1.f)*W[i];o->a[1][i]=(641.f-tx)*W[i]-X[i]*sx;o->a[2][i]=Y[i]*sy+(ty+1.f)*W[i];o->a[3][i]=(481.f-ty)*W[i]-Y[i]*sy;o->a[4][i]=W[i];}
}
static inline int bp_outside(const BpPlanes *o,const NatModel *m){
    for(U k=0;k<5;k++){const float *a=o->a[k];float mid=0,ext=0;for(U i=0;i<3;i++){mid+=a[i]*m->mid[i];ext+=fabsf(a[i])*m->ext[i];}mid+=a[3];if(mid+ext<0)return 1;}
    return 0;
}
#ifdef OT_BP_CHECK
static struct BpWant {B how,seen;const void *fp,*vp,*src;U from,len;const uint16_t *ix;U ni,isum;SceGxmTexture t[3];float u[32][4];U ser,cb,ctx,tx;Q when;} bp_q[8192];static U bp_qa,bp_qn;
static U bp_isum(const uint16_t *x,U n){U h=n;for(U i=0;i<n;i++)h=(h^x[i])*16777619u;return h;}
static void bp_compare(int how,int v,int p,const void *fp,const void *vp,const void *src,const uint16_t *ix,U ni,const SceGxmTexture **t){
    static U told;if(bp_qa==bp_qn)return;
    struct BpWant *w=&bp_q[bp_qa++&8191];if(bp_qa==bp_qn)bp_qa=bp_qn=0;
    if(w->how==2){bp_m.unknown++;return;}
    U bad=0;if(w->how!=how)bad|=1;if(w->src?w->src!=src:how==1&&memcmp(ram+w->from,src,w->len))bad|=2;
    if(!bad&&how==1){
        if(w->fp!=fp)bad|=4;if(w->vp!=vp)bad|=8;if(w->ni!=ni||w->isum!=bp_isum(ix,ni))bad|=16;
        for(U i=0;i<3;i++)if((nat_ps[p].texmask>>i&1)&&memcmp(&w->t[i],t[i],sizeof*t[i]))bad|=32;
        static float u[32][4];const int keep=nat_volatile;nat_uniforms(u[0],nat_vs[v].k,nat_vs[v].nk);nat_volatile=keep;if(memcmp(u,w->u,nat_vs[v].nk*16))bad|=64;
    }
    if(bad&&told<60){static float u[32][4];const int keep=nat_volatile;nat_uniforms(u[0],nat_vs[v].k,nat_vs[v].nk);nat_volatile=keep;
        for(U i=0;i<nat_vs[v].nk;i++)if(memcmp(u[i],w->u[i],16)){const U a=nat_vs[v].k[i].n;const U *g=(const U*)u[i],*d=(const U*)w->u[i];
            trace("  constant %u kind %u number %u fmt %x at %x block %x: commands %08x %08x %08x %08x record %08x %08x %08x %08x",i,nat_vs[v].k[i].kind,a,REG(0x1760+4*(a&15)),PHYS(REG(0x1720+4*(a&15))),w->cb,g[0],g[1],g[2],g[3],d[0],d[1],d[2],d[3]);break;}
        if(bad&32){const U *a=(const U*)&w->t[0],*b=(const U*)t[0],h=R(w->ctx+w->tx*0x28+0x9B60);trace("  texture number %u: commands %08x %08x %08x %08x (reg %08x %08x) record %08x %08x %08x %08x, header now %08x %08x",w->tx,b[0],b[1],b[2],b[3],REG(0x1b00),REG(0x1b04),a[0],a[1],a[2],a[3],R(h+4),R(h+12));}
        trace("  picture %u/%u, %u us later, draw %u",w->ser,serial,(U)(microseconds()-w->when),nat_f.draws);}
    if(bad){bp_m.diff++;if(told++<60)trace("DIRECT CHECK differs %x v=%d how %u/%d src %p/%p ni %u/%u",bad,v,w->how,how,w->src,src,w->ni,ni);}else{bp_m.same++;bp_m.kind[v==7?0:v==2?1:2]++;}
}
#endif
#include "ahead65.inc"
static void bp_run(const U *w,U n){
    const U terrain=w[0]&3,ctx=w[3],nt=terrain?3:1;const int want=terrain==1?2:terrain==2?8:7;const U width=terrain==1?48:terrain==2?52:32;
    gx_flush();bp_m.runs++;
    for(U i=0;i<16;i++)bp_reg[i]=REG(0x1720+4*i);
    for(U i=0;i<3;i++){const U b=0x1b00+64*i;bp_tr[i][0]=REG(b);bp_tr[i][1]=REG(b+4);bp_tr[i][2]=REG(b+12);}
    const int v=nat_program();int good=v==want&&nat_on;
    /* constants: a copy of all of them, and which come from the constants block */
    float tpl[32][4] __attribute__((aligned(16)));struct {B at,two;uint16_t off;} cp[16];U ncp=0,row[4]={0,0,0,0},rows=0;const U c0=PHYS(w[2]);
    const NatK *const vk=v>=0?nat_vs[v].k:NULL;const U nk=v>=0?nat_vs[v].nk:0;
    if(good&&!terrain){
        for(U i=0;i<nk&&good;i++){
            if(vk[i].kind!=NK_V){nat_uniforms(tpl[i],vk+i,1);continue;}
            const U j=vk[i].n,f=REG(0x1760+4*j);if(!bytes(f)){vst1q_f32(tpl[i],vld1q_f32(generic[j]));continue;}
            const U o=PHYS(bp_reg[j])-c0;if((f!=0x42&&f!=0x22)||o>=0xe0){good=0;break;}
            cp[ncp].at=(B)i;cp[ncp].two=f==0x22;cp[ncp++].off=(uint16_t)o;
            if(j>=11&&j<=14){row[j-11]=o;rows|=1u<<(j-11);}
        }
        if((rows&11)!=11)good=0;
    }
    BpPlanes pl;
    if(good&&terrain){const float *r[4];for(U i=0;i<4;i++){const U f=REG(0x1760+4*(11+i));r[i]=generic[11+i];if(bytes(f)){attrib(11+i,f,ram+PHYS(REG(0x1720+4*(11+i))));r[i]=attr[11+i];}}bp_planes(&pl,r[0],r[1],r[3]);}
    /* the pixel programs: as it is, and for textures without a transparent texel (see nat_draw) */
    int rdy=0,p=-1,ps=-1;SceGxmFragmentProgram *fp=NULL,*fs=NULL;const SceGxmVertexProgram *vp=NULL;U ext=0;
    U bi=0;const U a65=T65(2)&&good&&v>=0,b65=PHYS(bp_reg[0]),e65=nc.ns?nc.st[0].ext:width;if(a65)ba_begin(w,n,terrain,b65,width,e65);
    const U cull=nat_opt&O_CULL;U at=4;U left=0,dv=0,dc=0,cb=0;int fresh=0,have=0;
    U draws=0,verts=0,tris=0,idx=0,culled=0;
    for(;;){
        U ptr,cnt;I tex[3];
        if(terrain){if(at+4>n)break;dv=w[at]-w[1];ptr=w[at+1];cnt=w[at+2]&0xffff;tex[2]=(int16_t)(w[at+2]>>16);tex[0]=(int16_t)w[at+3];tex[1]=(int16_t)(w[at+3]>>16);at+=4;}
        else{
            while(!left){if(at+3>n)goto end;left=w[at];dv=w[at+1]-w[1];dc=w[at+2]-w[2];cb=PHYS(w[at+2]);at+=3;fresh=1;have=0;__builtin_prefetch(ram+cb+0x80);__builtin_prefetch(ram+cb);__builtin_prefetch(ram+cb+0x40);}
            if(at+2>n)break;
            left--;ptr=w[at];tex[0]=(I)w[at+1];at+=2;tex[1]=tex[2]=0;cnt=*(const uint16_t*)(ram+PHYS(ptr)-2);
            if(left)__builtin_prefetch(ram+PHYS(w[at]));
        }
        if(a65)ba_step(bi,b65,width,e65,terrain);bi++;
        const NatList *l=bp_list(ptr,cnt);if(!l){                                                  /* never seen: every list of a record has three indices or more */
            bp_m.nolist++;drops++;
#ifdef OT_BP_CHECK
            bp_q[bp_qn++&8191].how=3;
#endif
            continue;}
        const NatTex *t[3];NatModel *m=NULL;const void *vb=NULL;int fast=good;
#ifdef OT_BP_CHECK
        U vf=0,vl=0;
#endif
        if(fast){
            for(U i=0;i<nt;i++)if(!(t[i]=bp_texture(ctx,i,tex[i],bp_tr[i][1])))fast=0;
        }
        if(fast&&!rdy){
#ifdef OT_BP_CHECK
            if(!bp_ready(v)||PHYS(REG(0x1720))!=nc.st[0].base||nc.st[0].stride!=width)fast=0;
#else
            if(!bp_ready(v)||nc.st[0].stride!=width)fast=0;
#endif
            else{
                rdy=1;p=nc.p;fp=(SceGxmFragmentProgram*)nc.fp;vp=nc.vp;ext=nc.st[0].ext;ps=-1;fs=NULL;
                if((nat_opt&O_OPAQUE)&&nat_ps[p].gxp==gxp_p44c655728167&&(REG(0x340)&255)<255&&(!REG(0x304)||(REG(0x344)==0x302&&REG(0x348)==0x303))){
                    static int q=-1;if(q<0)for(U i=0;i<NAT_NPS;i++)if(nat_ps[i].gxp==gxp_p380f733353f1)q=(int)i;
                    if(q>=0&&nat_ps[q].vs==nat_ps[p].vs){fs=nat_fragment((U)q,1);if(fs)ps=q;}}
                if(nat_ps[p].texmask&~(terrain?7u:1u)){rdy=0;good=0;fast=0;}
            }
        }
        if(fast){const U from=PHYS(bp_reg[0])+dv+l->lo*width,len=(l->hi-l->lo)*width+ext;m=(Q)from+len>VRAM?NULL:nat_model(from,len,width);
            if(m)vb=m->at;
            else if(T65(4)&&(Q)from+len<=VRAM&&!((nat_opt&O_MIRROR)&&from<lean_hi&&from+len>lean_lo)){      /* not kept (it moves, or is new): a copy of this picture, as nat_draw makes it */
                struct NatCopy *c=&nat_copies[((from>>4)*2654435761u^len*40503u)>>26];
#ifdef OT_BP_CHECK
                vf=from;vl=len;vb=c;
#else
                if(c->scene==serial&&c->from==from&&c->len>=len)vb=c->at;
                else{void *d=nat_take(len);if(d){memcpy(d,ram+from,len);nat_f.copy+=len;*c=(struct NatCopy){serial,from,len,d};vb=d;}else fast=0;}
#endif
                bp_m.copied++;
            }else fast=0;}
        if(!fast){
#ifdef OT_BP_CHECK
            bp_q[bp_qn++&8191].how=2;(void)bp_slow;
#else
            bp_slow(ctx,dv,dc,l,tex,nt);rdy=0;fresh=1;
#endif
            continue;
        }
        if(cull&&m){
            if(!terrain&&!have){have=1;bp_planes(&pl,(const float*)(ram+cb+row[0]),(const float*)(ram+cb+row[1]),(const float*)(ram+cb+row[3]));}
            if(bp_outside(&pl,m)){culled++;
#ifdef OT_BP_CHECK
                bp_q[bp_qn&8191].how=0;bp_q[bp_qn++&8191].src=m->at;
#endif
                continue;}
        }
        const int solid=fs&&t[0]->solid,pp=solid?ps:p;SceGxmFragmentProgram *const f=solid?fs:fp;
#ifdef OT_BP_CHECK
        {struct BpWant *q=&bp_q[bp_qn++&8191];q->how=1;q->fp=f;q->vp=vp;q->src=m?m->at:NULL;q->from=vf;q->len=vl;q->ser=serial;q->cb=cb;q->ctx=ctx;q->tx=(U)tex[0];q->when=microseconds();q->ix=l->ix;q->ni=l->ni;q->isum=bp_isum(l->ix,l->ni);for(U i=0;i<nt;i++)q->t[i]=t[i]->t;
            if(terrain)nat_uniforms(q->u[0],vk,nk);else{memcpy(q->u,tpl,nk*16);for(U i=0;i<ncp;i++){const float *s=(const float*)(ram+cb+cp[i].off);if(cp[i].two){q->u[cp[i].at][0]=s[0];q->u[cp[i].at][1]=s[1];q->u[cp[i].at][2]=0;q->u[cp[i].at][3]=1;}else memcpy(q->u[cp[i].at],s,16);}}}
        draws++;continue;
#endif
        void *u;
        if(terrain?(!nc.vu||(nat_dirt&D_VU))&&fresh!=2:fresh){
            if(sceGxmReserveVertexDefaultUniformBuffer(context,&u)<0){nat_unbind();rdy=0;drops++;continue;}
            float *o=(float*)u+nat_vk[NAT_WV][v];nat_f.vu++;
            if(terrain){nat_volatile=0;nat_uniforms(o,vk,nk);nc.vu=!nat_volatile;nat_dirt&=~D_VU;fresh=2;}
            else{
                for(U i=0;i<ncp;i++){const float *s=(const float*)(ram+cb+cp[i].off);vst1q_f32(tpl[cp[i].at],cp[i].two?vcombine_f32(vld1_f32(s),vcreate_f32(0x3f80000000000000ull)):vld1q_f32(s));}
                for(U i=0;i<nk;i++)vst1q_f32(o+4*i,vld1q_f32(tpl[i]));
                nc.vu=0;fresh=0;
            }
        }
        if(nc.bfp!=f){sceGxmSetFragmentProgram(context,f);nc.bfp=f;nc.fu=0;}
        if((!nc.fu||(nat_dirt&D_FU))&&nat_ps[pp].nk&&nat_pk[NAT_WP][pp]!=~0u){
            if(sceGxmReserveFragmentDefaultUniformBuffer(context,&u)<0){nat_unbind();rdy=0;fresh=1;drops++;continue;}
            nat_uniforms((float*)u+nat_pk[NAT_WP][pp],nat_ps[pp].k,nat_ps[pp].nk);nc.fu=1;nat_dirt&=~D_FU;nat_f.fu++;
        }
        for(U i=0;i<nt;i++)if((nat_ps[pp].texmask>>i&1)&&!((nc.btm>>i&1)&&!memcmp(&nc.bt[i],&t[i]->t,sizeof nc.bt[i]))){sceGxmSetFragmentTexture(context,i,&t[i]->t);nc.bt[i]=t[i]->t;nc.btm|=1u<<i;nat_f.tx++;}
        if(nc.bs[0]!=vb){sceGxmSetVertexStream(context,0,vb);nc.bs[0]=vb;}
        const int rc=sceGxmDraw(context,SCE_GXM_PRIMITIVE_TRIANGLE_STRIP,SCE_GXM_INDEX_FORMAT_U16,l->ix,l->ni);
        if(rc<0){nat_unbind();rdy=0;fresh=1;nat_note(10,"draw",(U)rc,l->ni);drops++;continue;}
#ifdef OT_PICS
        if(terrain){gd_now++;for(U i=0;i<nt;i++)gd_texture(i,tex[i],t[i]);}
#endif
        if(solid)nat_f.opaque++;
        draws++;verts+=l->hi-l->lo+1;tris+=l->ni-2;idx+=l->ni;
    }
end:
    bp_restore();
    bp_m.draws+=draws;bp_m.culled+=culled;
#ifndef OT_BP_CHECK
    if(!terrain&&draws)nc.vu=0;
    nat_f.cull+=culled;drawcalls+=draws;nat_f.draws+=draws;nat_f.idx+=idx;nat_f.verts+=verts;nat_f.tris+=tris;instances+=draws;submitted+=idx;triangles+=tris;drawn+=tris;
#endif
}
#ifdef NR_BP
static U bp_count(const U *w,U n){U c=0;if(w[0]&3)return (n-4)/4;for(U i=4;i+3<=n;i+=3+2*w[i])c+=w[i];return c;}
#endif
