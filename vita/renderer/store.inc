/* #1: models stay in GPU memory. A vertex range (address, length) of the programs that draw scenery is copied once it was the same in two pictures and is
 * used in place from then on. Every picture that uses it compares three of its vertices; all of it at the 1st, 2nd, 4th, ... use and every 64th. A change takes it out; it has to earn its place again.
 * With the model come its bounds: a model with nothing on the screen is not drawn (O_CULL).
 * #2: index lists the game sends again and again stay too (nat_lists, filled through marker commands of the Direct3D library, see ot_list_* below). */
#define STORE_N 16384u
#ifndef STORE_BYTES
#define STORE_BYTES (32*MIB)
#endif
#define STATIC_VS (1u<<2|1u<<7|1u<<8)                            /* terrain, objects, scenery; their position is attribute 0 times the matrix in registers 11..14 */
#define HELPER_VS (1u<<10|1u<<12|1u<<15)                         /* riders, boards, shadow volumes */
#ifndef STORE_VS
#define STORE_VS() ((nat_opt&O_RES?STATIC_VS:0)|(nat_opt&O_MIRROR?HELPER_VS:0))      /* replay: the copies of the helper are taken as kept models */
#endif
typedef struct {U from,len,stride,age,uses,run,wait,sig[3];const B *at;B *mem;U blk,drawn;Q sum;float mid[3],ext[3];} NatModel;
static NatModel nat_models[STORE_N];static B *nat_store[2];static U nat_sat[2],nat_mcount,nat_mclear;
static struct {U hit,made,changed,full,bytes,listed,lists,ldiff;} nat_m;
static HpBlk nat_mb[STORE_N];static U nat_m_age(I i){return nat_models[i].drawn;}
static void nat_m_drop(I i){nat_models[i].at=NULL;nat_models[i].mem=NULL;}      /* the entry stays: it is copied again when it is seen again */
static Heap64 nat_mh={.b=nat_mb,.n=STORE_N,.cap=STORE_BYTES,.age=nat_m_age,.drop=nat_m_drop};static U nat_mnew,nat_mput,nat_mrest;
#ifndef STORE_KEEP
#define STORE_KEEP 120u
#endif
#define STORE_NEW (768u*1024u)                                    /* copied into the store per picture at most; the rest is drawn from a copy of this picture, as before */
#define GONE (~0u)
static void nat_sweep(void){                                     /* a few entries per picture: those without memory that nobody has asked for in 15 seconds */
    static U at;for(U i=0;i<64;i++,at=(at+1)&(STORE_N-1)){NatModel *m=&nat_models[at];if(!m->len||m->len==GONE||m->mem||serial-m->age<900)continue;
        m->len=m->from=GONE;U j=at;if(!nat_models[(j+1)&(STORE_N-1)].len)while(nat_models[j].len==GONE){nat_models[j].len=nat_models[j].from=0;nat_mcount--;j=(j-1)&(STORE_N-1);}}
}
static void nat_three(const B *p,U len,U stride,U *s){           /* the first, a middle and the last vertex, all of it: some models move only their texture */
    const U n=len/stride,w=stride>128?32:stride/4;
    if(T65(2)){__builtin_prefetch(p+n/2*stride);__builtin_prefetch(p+(n?n-1:0)*stride);if(stride>32){__builtin_prefetch(p+32);__builtin_prefetch(p+n/2*stride+32);__builtin_prefetch(p+(n?n-1:0)*stride+32);}}
    for(U i=0;i<3;i++){const U *x=(const U*)(p+(i==0?0:i==1?n/2*stride:(n?n-1:0)*stride));U h=0;for(U k=0;k<w;k++)h=(h^x[k])*0x9E3779B1u+(h>>15);s[i]=h;}
}
static Q nat_sum(const B *p,U len){                               /* of all bytes; GPU memory is uncached, reading it back for a comparison is slow */
    uint32x4_t a=vdupq_n_u32(0x811C9DC5u),b=vdupq_n_u32(0x9E3779B1u),c=vdupq_n_u32(0x85EBCA77u),d=vdupq_n_u32(len);const uint32x4_t k=vdupq_n_u32(16777619u);
    for(;len>=64;len-=64,p+=64){__builtin_prefetch(p+192);
        a=vmulq_u32(veorq_u32(a,vld1q_u32((const U*)p)),k);b=vmulq_u32(veorq_u32(b,vld1q_u32((const U*)(p+16))),k);
        c=vmulq_u32(veorq_u32(c,vld1q_u32((const U*)(p+32))),k);d=vmulq_u32(veorq_u32(d,vld1q_u32((const U*)(p+48))),k);}
    if(len){U t[16]={0};memcpy(t,p,len);a=vmulq_u32(veorq_u32(a,vld1q_u32(t)),k);b=vmulq_u32(veorq_u32(b,vld1q_u32(t+4)),k);c=vmulq_u32(veorq_u32(c,vld1q_u32(t+8)),k);d=vmulq_u32(veorq_u32(d,vld1q_u32(t+12)),k);}
    U s[16];vst1q_u32(s,a);vst1q_u32(s+4,b);vst1q_u32(s+8,c);vst1q_u32(s+12,d);Q h=14695981039346656037ull;for(U i=0;i<16;i++)h=(h^s[i])*1099511628211ull;return h;
}
static void nat_bounds(NatModel *m,const B *p){
    const U n=m->len/m->stride+(m->len%m->stride>=12);float32x4_t a=vdupq_n_f32(1e30f),b=vdupq_n_f32(-1e30f);
    for(U i=0;i<n;i++,p+=m->stride){float f[4]={0};memcpy(f,p,12);const float32x4_t v=vld1q_f32(f);a=vminq_f32(a,v);b=vmaxq_f32(b,v);}
    float l[4],h[4];vst1q_f32(l,a);vst1q_f32(h,b);for(U i=0;i<3;i++){m->mid[i]=(l[i]+h[i])*.5f;m->ext[i]=(h[i]-l[i])*.5f;}
}
static NatModel *nat_model(U from,U len,U stride){               /* NULL: not resident (yet), copy it as before */
    if(!nat_store[0]||stride<12||len<12||from+len>VRAM)return NULL;
#ifdef OT_NOKEEP
    if(((from>>6)*2654435761u>>20)%5==0)return NULL;         /* test: this model never stays */
#endif
    U h=((from>>4)*2654435761u^len*40503u)>>18;NatModel *m,*gone=NULL;
    for(U j=0;;j++,h=(h+1)&(STORE_N-1)){if(j==48){nat_m.full++;nat_mclear=1;return NULL;}m=&nat_models[h];if(m->len==GONE){if(!gone)gone=m;continue;}if(!m->len||(m->from==from&&m->len==len&&m->stride==stride))break;}
    const B *p=ram+from;
    if(!m->len){if(gone)m=gone;else{if(nat_mcount>=STORE_N*3/4)nat_mclear=1;nat_mcount++;}*m=(NatModel){.from=from,.len=len,.stride=stride,.age=serial,.wait=1};nat_three(p,len,stride,m->sig);return NULL;}
    if(m->age==serial){if(!m->at)return NULL;m->drawn=serial;nat_m.hit++;return m;}   /* looked at in this picture already */
    U s[3];m->age=serial;nat_three(p,len,stride,s);
    if(s[0]!=m->sig[0]||s[1]!=m->sig[1]||s[2]!=m->sig[2]||(m->at&&(++m->uses,m->uses<64?!(m->uses&(m->uses-1)):!((m->uses+h)&63))&&nat_sum(p,len)!=m->sum)){
        memcpy(m->sig,s,12);if(m->at&&m->uses<200&&m->wait<128)m->wait*=2;       /* one that changes again and again has to stand still for longer */
        m->at=NULL;m->run=0;nat_m.changed++;return NULL;}
    if(!m->at){
        if(++m->run<m->wait)return NULL;
        m->uses=0;
        if(nat_mnew+len>STORE_NEW&&nat_mnew)return NULL;
        if(!m->mem||serial-m->drawn<=3){                         /* its old place may still be read by a picture in flight */
            if(m->mem)return NULL;
            if((I)(serial-nat_mrest)<0)return NULL;
            const I b=hp_take(&nat_mh,len,(I)(m-nat_models),STORE_KEEP,2048);if(b<0){nat_mrest=serial+30;return NULL;}
            m->blk=(U)b;m->mem=nat_store[0]+nat_mb[b].at;nat_mput++;
        }
        memcpy(m->mem,p,len);m->at=m->mem;m->sum=nat_sum(p,len);nat_bounds(m,p);nat_m.made++;nat_m.bytes+=len;nat_mnew+=len;
    }
#ifdef OT_STORE_CHECK
    {static U told,seen;if(memcmp(p,m->at,len)&&told++<40)trace("STORE CHECK differs from=%x len=%u stride=%u uses=%u",from,len,stride,m->uses);if(++seen%200000==0)trace("STORE CHECK %u uses compared, %u different",seen,told);}
#endif
    m->drawn=serial;nat_m.hit++;return m;
}
/* 1: nothing of the box is on the screen. Every plane is a linear function of the position: if its largest value over the box is negative, the whole model is
 * outside, also where it reaches behind the eye. One pixel of margin. */
static int nat_outside(const NatModel *m){
    /* a register may also come from an array that stands still (stride 0) */
    const float *row[4];for(U i=0;i<4;i++){const U f=REG(0x1760+4*(11+i));row[i]=generic[11+i];if(bytes(f)){attrib(11+i,f,ram+PHYS(REG(0x1720+4*(11+i))));row[i]=attr[11+i];}}
    const float *X=row[0],*Y=row[1],*W=row[3],sx=ctable[58][0],sy=ctable[58][1],tx=ctable[59][0],ty=ctable[59][1];
    for(U k=0;k<5;k++){
        float mid=0,ext=0;
        for(U i=0;i<4;i++){
            const float a=k==0?X[i]*sx+(tx+1.f)*W[i]:k==1?(641.f-tx)*W[i]-X[i]*sx:k==2?Y[i]*sy+(ty+1.f)*W[i]:k==3?(481.f-ty)*W[i]-Y[i]*sy:W[i];
            if(i<3){mid+=a*m->mid[i];ext+=fabsf(a)*m->ext[i];}else mid+=a;
        }
        if(mid+ext<0)return 1;
    }
    return 0;
}
/* The main thread owns the numbers of the lists; a list is stored when its marker comes along with the list itself, and only then is it ready. */
#define LIST_N 4096u
#define LIST_BYTES (3*MIB)
typedef struct {volatile U ready;U count,ni,lo,hi;const uint16_t *ix;} NatList;
NatList ot_lists[LIST_N];static volatile U ot_list_full,ot_list_new;static B *nat_lheap;static U nat_lat,nat_lhalf;static const NatList *nat_cur;static B *lt_heap;static struct {volatile U made,game,drawn,lost,peak,refilled,empty;} lt_m;static U nat_put,nat_putid;
static U bp_epoch=1;
static void nat_list_reset(void){bp_epoch++;nat_lhalf^=1;nat_lat=0;for(U i=0;i<LIST_N;i++)ot_lists[i].ready=0;}
static void nat_list_put(U slot,U id,const uint16_t *ix,U ni,U n,U lo,U hi){    /* ix: rebased, in the ring */
    static U epoch;const U e=ot_list_new;if(e!=epoch&&((id>>12)-e&0x7ffff)<0x40000){epoch=e;nat_list_reset();}   /* the main thread has started again */
    NatList *l=&ot_lists[slot&(LIST_N-1)];const U room=(ni*2+31)&~15u;
    if(l->ready==id){                                            /* a check of a stored list */
        if(l->ni!=ni||l->lo!=lo||l->hi!=hi||memcmp(l->ix,ix,ni*2)){l->ready=0;nat_m.ldiff++;static U told;if(told++<20)trace("index list %u changed without a sign, taken out",slot);}
        return;}
    if(!nat_lheap)return;
    if(room>LIST_BYTES-nat_lat){ot_list_full=1;return;}
    B *d=nat_lheap+nat_lhalf*LIST_BYTES+nat_lat;nat_lat+=room;memcpy(d,ix,ni*2);
    l->count=n;l->ni=ni;l->lo=lo;l->hi=hi;l->ix=(const uint16_t*)d;__sync_synchronize();l->ready=id;nat_m.lists++;
}
