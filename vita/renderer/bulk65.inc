/* T65: blocks of vertex program words and of four-part vertex constants in one go; word by word they were two thirds of all calls of method(). Same state afterwards (OT_T65_CHECK compares). 1: done */
static int bulk_do(U m,const U *w,U n){
    if((m&15)||(n&3)||!n)return 0;
    if(m>=0xb00&&m+4*n<=0xb80){
        if(loadp+n/4>VSHCPU_SLOTS)return 0;
        uint32x4_t diff=vdupq_n_u32(0);U *o=pcode[loadp];for(U i=0;i<n;i+=4){const uint32x4_t x=vld1q_u32(w+i);diff=vorrq_u32(diff,veorq_u32(x,vld1q_u32(o+i)));vst1q_u32(o+i,x);vst1q_u32(&REG(m+4*i),x);}
        const uint32x2_t t=vorr_u32(vget_low_u32(diff),vget_high_u32(diff));if(vget_lane_u32(vorr_u32(t,vrev64_u32(t)),0))nat_gen++;
        loadp+=n/4;dirty=1;return 1;
    }
    if(m>=0x1a10&&m+4*n<=0x1b00&&!nat_defer){
        const U a=(m-0x1a00)/16;for(U i=0;i<n;i+=4){const uint32x4_t x=vld1q_u32(w+i);vst1q_f32(attr[a+i/4],vreinterpretq_f32_u32(x));vst1q_u32(&REG(m+4*i),x);}
        nat_constants(generic[a],w,n/4);return 1;
    }
    return 0;
}
#ifdef OT_T65_CHECK
static struct BulkSnap {U reg[2048],pcode[VSHCPU_SLOTS][4];float g[16][4],a[16][4],c[VSHCPU_CONSTANTS][4];U lp,lc,dirty,dirt,gen,lay;} bk_a,bk_b;
static void bk_save(struct BulkSnap *s){memcpy(s->reg,reg,sizeof s->reg);memcpy(s->pcode,pcode,sizeof s->pcode);memcpy(s->g,generic,sizeof s->g);memcpy(s->a,attr,sizeof s->a);memcpy(s->c,ctable,sizeof s->c);s->lp=loadp;s->lc=loadc;s->dirty=dirty;s->dirt=nat_dirt;s->gen=nat_gen;s->lay=layout_dirty;}
static int bulk(U m,const U *w,U n){
    static U k,bad;if(++k%23||nat_defer)return bulk_do(m,w,n);
    bk_save(&bk_a);if(!bulk_do(m,w,n))return 0;bk_save(&bk_b);
    memcpy(reg,bk_a.reg,sizeof bk_a.reg);memcpy(pcode,bk_a.pcode,sizeof bk_a.pcode);memcpy(generic,bk_a.g,sizeof bk_a.g);memcpy(attr,bk_a.a,sizeof bk_a.a);memcpy(ctable,bk_a.c,sizeof bk_a.c);loadp=bk_a.lp;loadc=bk_a.lc;dirty=bk_a.dirty;nat_dirt=bk_a.dirt;nat_gen=bk_a.gen;layout_dirty=bk_a.lay;
    const U c=cmd;for(U i=0;i<n;i++)method(m+4*i,w[i]);cmd=c;
    const int g=(nat_gen!=bk_a.gen)==(bk_b.gen!=bk_a.gen);nat_gen=bk_b.gen;nat_dirt&=~D_CALL;bk_b.dirt&=~D_CALL;bk_save(&bk_a);
    static U n_[2];n_[m>=0x1a00]++;
    if(!g||memcmp(&bk_a,&bk_b,sizeof bk_a)){if(bad++<20)trace("BULK CHECK differs m=%x n=%u",m,n);}
    if((n_[0]+n_[1])%2000==0)trace("BULK CHECK %u programs, %u constants compared, %u different",n_[0],n_[1],bad);
    return 1;
}
#else
#define bulk bulk_do
#endif
