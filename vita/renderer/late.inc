/* T46: shadow volumes are drawn from lists the helper on core 3 has finished itself. The main thread only puts the number of the job into the command stream;
 * the drawing thread waits for that job if it has to. Nothing is copied on either of them. The lists lie in a ring of GPU memory: 6 indices per outline edge
 * instead of the game's 4 (quads), counted from the first vertex of the buffer. Main thread's side: shadow_job.inc. */
#define LT_N 256u
#define LT_BYTES (4*MIB)
typedef struct {volatile U id,used;U edges,list,pic,pos,len,sum,own;NatList l;} LateList;
static LateList lt[LT_N];static U lt_at;
extern U ot_shadow_wait_job(U k16);                              /* kernel.c: waits until the job is done, gives its full number */
static U lt_sum(const uint16_t *g,U e){U h=2166136261u;for(U i=0;i<4*e;i++)h=(h^g[i])*16777619u;return h;}
static volatile int lt_lock;static uint16_t lt_q[LT_N];static U lt_q0,lt_q1;                /* the places in use, oldest first */
/* A place for a list, oldest ones given back as needed. NULL: the GPU may still read what lies there. */
static uint16_t *lt_take(LateList *o,U len){
    uint16_t *d=NULL;sj_lock(&lt_lock);
    /* this job's entry was used by a job 256 ago: it and everything older leaves the queue */
    if(o->len)while(lt_q0!=lt_q1){LateList *t=&lt[lt_q[lt_q0++%LT_N]];t->len=0;if(t==o)break;}
    const U at=lt_at+len>LT_BYTES?0:lt_at;int ok=1;
    if(!at&&lt_at)while(lt_q0!=lt_q1){                           /* the rest of the ring is skipped: what lies there is the oldest */
        LateList *t=&lt[lt_q[lt_q0%LT_N]];if(t->pos<lt_at)break;
        if(serial-t->pic<8||!mir_done(t->used)){ok=0;break;}
        t->id=~t->id;t->len=0;lt_q0++;}
    while(ok&&lt_q0!=lt_q1){LateList *t=&lt[lt_q[lt_q0%LT_N]];
        if(t->pos>=at+len||at>=t->pos+t->len)break;
        if(serial-t->pic<8||!mir_done(t->used)){ok=0;break;}
        t->id=~t->id;t->len=0;lt_q0++;}
    if(ok){o->pos=at;o->len=len;lt_q[lt_q1++%LT_N]=(uint16_t)(o-lt);lt_at=at+len;if(lt_at>lt_m.peak)lt_m.peak=lt_at;d=(uint16_t*)(lt_heap+at);}
    sj_unlock(&lt_lock);return d;
}
static void lt_shrink(LateList *o,U len){                        /* the end of the place was not needed */
    sj_lock(&lt_lock);if(len<64)len=64;if(lt_at==o->pos+o->len){lt_at=o->pos+len;o->len=len;}sj_unlock(&lt_lock);
}
static void lt_begin(U job,LateList *o,U list,U edges){
    o->id=~job;__sync_synchronize();o->edges=edges;o->list=PHYS(list);o->used=0;o->pic=serial;o->l.ix=NULL;o->own=0;
}
static void lt_end(U job,LateList *o,U edges,U verts){o->l.count=o->l.ni=edges*6;o->l.lo=0;o->l.hi=verts-1;lt_m.made++;(void)job;}
void ot_late_list(U job,U list,U edges,U verts){                 /* helper, after a job: the game's list of edges -> a list for the GPU */
    LateList *o=&lt[job%LT_N];lt_begin(job,o,list,edges);
#ifdef OT_STORE_CHECK
    o->sum=lt_sum((const uint16_t*)(ram+o->list),edges);       /* the game's list as this job left it */
#endif
    const U len=(edges*12+63)&~63u;uint16_t *d;
    if(lt_heap&&gx_signal&&edges&&len<=LT_BYTES/4&&verts&&verts<=65536&&o->list+edges*8<=VRAM&&(d=lt_take(o,len))){
            const uint16_t *const d0=d;const B *s=ram+o->list;uint16x4_t top=vdup_n_u16(0);U e=edges;
            static const uint8_t f0[8]={0,1,2,3,4,5,0,1},f1[8]={4,5,6,7,4,5,6,7};const uint8x8_t i0=vld1_u8(f0),i1=vld1_u8(f1);
            while(e){                                            /* edge a b c d -> a b c, a c d; in blocks, the memory is not cached */
                uint16_t q[48];const U k=e<8?e:8;
                for(U j=0;j<k;j++,s+=8){const uint8x8_t v=vld1_u8(s);top=vmax_u16(top,vreinterpret_u16_u8(v));vst1_u8((B*)(q+6*j),vtbl1_u8(v,i0));vst1_lane_u32((uint32_t*)(void*)(q+6*j+4),vreinterpret_u32_u8(vtbl1_u8(v,i1)),0);}
                if(k==8){for(U j=0;j<6;j++)vst1q_u16(d+8*j,vld1q_u16(q+8*j));}else memcpy(d,q,12*k);
                d+=6*k;e-=k;
            }
            top=vpmax_u16(top,top);top=vpmax_u16(top,top);
            if(vget_lane_u16(top,0)<verts){lt_end(job,o,edges,verts);o->l.ix=d0;}
    }
    __asm__ volatile("dsb");o->id=job;__sync_synchronize();
}
/* The same without the game's list: the caller writes 6 indices per edge itself. open: room for `most` edges, or NULL (then nothing has happened); close: how many there are. */
uint16_t *ot_late_open(U job,U list,U most,U verts){
    LateList *o=&lt[job%LT_N];const U len=(most*12+63)&~63u;if(!lt_heap||!gx_signal||!most||len>LT_BYTES/4||!verts||verts>65536)return NULL;
    lt_begin(job,o,list,0);uint16_t *d=lt_take(o,len);if(!d)return NULL;
    o->own=1;o->l.ix=d;return d;
}
void ot_late_close(U job,U edges,U verts,U sum){
    LateList *o=&lt[job%LT_N];lt_shrink(o,(edges*12+63)&~63u);o->edges=edges;o->sum=sum;lt_end(job,o,edges,verts);
    __asm__ volatile("dsb");o->id=job;__sync_synchronize();
}
int ot_late_compare(U job,U edges){                              /* test: our own list against the game's, which the old code has just written */
    LateList *o=&lt[job%LT_N];if(o->edges!=edges)return 0;if(!edges)return 1;const uint16_t *g=(const uint16_t*)(ram+o->list),*x=o->l.ix;
    for(U i=0;i<edges;i++,g+=4,x+=6)if(x[0]!=g[0]||x[1]!=g[1]||x[2]!=g[2]||x[3]!=g[0]||x[4]!=g[2]||x[5]!=g[3])return 0;
    return 1;
}
/* Main thread, rare: the game draws from its own list although the job wrote only ours. Returns 0 if the job's list is gone. */
int ot_late_to_game(U job){
    LateList *o=&lt[job%LT_N];if(o->id!=job||!o->own||!o->l.ix)return 0;
    uint16_t *g=(uint16_t*)(ram+o->list);const uint16_t *x=o->l.ix;for(U i=0;i<o->edges;i++,g+=4,x+=6){g[0]=x[0];g[1]=x[1];g[2]=x[2];g[3]=x[5];}
    return 1;
}
static void late_draw(U k16){                                    /* drawing thread, between the begin and the end of a draw */
    const U k=ot_shadow_wait_job(k16);LateList *o=&lt[k%LT_N];
    if(!nat_defer||nat_n||o->id!=k){lt_m.lost++;static U told;if(told++<20)trace("shadow list of job %u is not there (%x), draw left out",k,o->id);lt_none=1;return;}
    if(!o->edges){lt_m.empty++;lt_none=1;return;}
#ifdef OT_STORE_CHECK
    {   /* ours against the sum taken when the job was done. The game's own list may hold the next picture's by now (counted as refilled): it is not the measure */
        static U told,seen,bad,big;const uint16_t *x=o->l.ix;if(o->edges>big)big=o->edges;
        const int old=!o->own&&lt_sum((const uint16_t*)(ram+o->list),o->edges)!=o->sum;lt_m.refilled+=old;
        if(x){U h=2166136261u;int ok=1;for(U i=0;i<o->edges;i++,x+=6){h=(h^x[0])*16777619u;h=(h^x[1])*16777619u;h=(h^x[2])*16777619u;h=(h^x[5])*16777619u;ok&=x[3]==x[0]&&x[4]==x[2];}
            if(h!=o->sum||!ok){bad++;if(told++<40)trace("LATE CHECK job %u, %u edges: our list is WRONG",k,o->edges);}}
        else if(old&&told++<40)trace("LATE CHECK job %u, %u edges: no list of ours and the game's is refilled",k,o->edges);
        if(++seen%5000==0)trace("LATE CHECK %u lists compared, %u wrong, %u refilled by the game, longest %u edges",seen,bad,lt_m.refilled,big);}
#endif
    if(o->l.ix){o->used=serial+1;prim=nat_prim=5;nat_cur=&o->l;lt_m.drawn++;return;}
    lt_m.game++;const uint16_t *g=(const uint16_t*)(ram+o->list);for(U i=0;i<4*o->edges;i++)nat_index(g[i]);   /* no room: as before */
}
