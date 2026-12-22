/* #1 for what moves: the helper on core 3 computes the vertices of riders, boards and shadow volumes anyway. It writes them a second time, straight into GPU
 * memory, so the drawing thread copies nothing. Every vertex buffer of the game has two places here in turn, and the game itself turns three buffers, so a
 * place is written again after six pictures. If a picture that used it were still being drawn, the helper does not wait: that buffer is copied as before.
 * The helper owns the table; the drawing thread reads `now` and writes `used`. */
#define MIR_N 192u
#define MIR_BYTES (16*MIB)
static U mir_base[MIR_N],mir_len[MIR_N];
static struct {B *buf[2];volatile U used[2],now,sig[3],lean,prev;} nat_mir[MIR_N];
static B *nat_mheap;static volatile U mir_n;static U mir_at,mir_drain;
static struct {volatile U made,busy,none,hit,odd;} nat_mm;
static volatile U lean_lo=~0u,lean_hi;static struct {volatile U other,stale,odd;} nat_lean;   /* lean: the game's own vertices are out of date; lean_lo..hi: where that can be */
static volatile int mir_lock;extern void ot_pause50(void);
static void sj_lock(volatile int *l){U n=0;while(__sync_lock_test_and_set(l,1))if(++n>400)ot_pause50();}
static void sj_unlock(volatile int *l){__sync_lock_release(l);}
static int mir_done(U s){const U a=gx_signal[0],b=gx_signal[1];return !s||(int)(a-s)>=0||(int)(b-s)>=0;}   /* pictures end in order */
/* where to write, or NULL; *tok goes to ot_mirror_close. lean: only what the GPU reads is written, and the game's buffer is left as it is */
static B *mir_begin(U base,U len,U lean,U *tok){
    U mir_open=~0u,mir_slot;*tok=~0u;
    if(!(nat_opt&O_MIRROR)||!nat_mheap||!gx_signal||!len)return NULL;
    U i,n=mir_n;base=PHYS(base);
    if(mir_drain){                                               /* full: start again once the GPU has finished with all of them */
        for(i=0;i<n;i++)if(!mir_done(nat_mir[i].used[0])||!mir_done(nat_mir[i].used[1])){for(i=0;i<n;i++)if(base<mir_base[i]+mir_len[i]&&mir_base[i]<base+len)nat_mir[i].now=nat_mir[i].lean=0;return NULL;}
        /* this buffer is now written in full by the caller: its old copy is out of date, all others stay good */
        for(i=0;i<n;i++)if(base<mir_base[i]+mir_len[i]&&mir_base[i]<base+len)nat_mir[i].now=nat_mir[i].lean=0;
        if(++mir_drain<400)return NULL;                          /* and nobody is about to use one: some pictures later */
        mir_n=n=0;mir_at=0;mir_drain=0;lean_lo=~0u;lean_hi=0;
    }
    for(i=0;i<n&&(mir_base[i]!=base||mir_len[i]!=len);i++)if(base<mir_base[i]+mir_len[i]&&mir_base[i]<base+len)nat_mir[i].now=nat_mir[i].lean=0;   /* another use of the same memory: whoever writes now answers for all of it */
    if(i==n){
        const U room=(len+127)&~127u;
        if(n==MIR_N||mir_at+2*room>MIR_BYTES){mir_drain=1;return NULL;}
        mir_base[i]=base;mir_len[i]=len;memset(&nat_mir[i],0,sizeof nat_mir[i]);nat_mir[i].buf[0]=nat_mheap+mir_at;nat_mir[i].buf[1]=nat_mheap+mir_at+room;mir_at+=2*room;
        __sync_synchronize();mir_n=n+1;
    }
    const U last=nat_mir[i].now;mir_slot=last==1;nat_mir[i].prev=last;nat_mir[i].now=nat_mir[i].lean=0;
    if(!mir_done(nat_mir[i].used[mir_slot])){nat_mm.busy++;return NULL;}
    nat_mir[i].lean=lean;
    if(lean){if(base<lean_lo)lean_lo=base;if(base+len>lean_hi)lean_hi=base+len;}
    *tok=i<<1|mir_slot;return nat_mir[i].buf[mir_slot];
}
B *ot_mirror_open(U base,U len,U lean,U *tok){sj_lock(&mir_lock);B *p=mir_begin(base,len,lean,tok);sj_unlock(&mir_lock);return p;}
void ot_mirror_close(U tok,U stride){
    if(tok==~0u)return;
    const U i=tok>>1,mir_slot=tok&1;U s[3];nat_three(ram+mir_base[i],mir_len[i],stride,s);for(U k=0;k<3;k++)nat_mir[i].sig[k]=s[k];
    __asm__ volatile("dsb");nat_mir[i].now=mir_slot+1;nat_mm.made++;
}
static const B *nat_mirror(U base,U from,U len,int known){       /* drawing thread; known: a vertex program for riders, boards, volumes */
    static U hint;const U n=mir_n;
    for(U k=0;k<n;k++){
        const U i=k?(k<=hint?k-1:k):hint<n?hint:0;
        if(from-mir_base[i]>=mir_len[i]||from+len>mir_base[i]+mir_len[i])continue;
        const U now=nat_mir[i].now;if(!now){
            if(!nat_mir[i].lean)continue;                        /* an old place, or the game's buffer is good */
            const U pv=nat_mir[i].prev;nat_lean.stale++;if(!pv)break;   /* being written this moment: the finished copy before it */
            nat_mir[i].used[pv-1]=serial;return nat_mir[i].buf[pv-1]+(from-mir_base[i]);}
        if(!known){if(!nat_mir[i].lean)break;nat_lean.other++;}
        __sync_synchronize();U s[3];nat_three(ram+mir_base[i],mir_len[i],128,s);
        if(s[0]!=nat_mir[i].sig[0]||s[1]!=nat_mir[i].sig[1]||s[2]!=nat_mir[i].sig[2]){nat_mm.odd++;if(nat_mir[i].lean)nat_lean.odd++;break;}   /* somebody else wrote there */
        hint=i;nat_mir[i].used[now-1]=serial;nat_mm.hit++;const B *p=nat_mir[i].buf[now-1]+(from-mir_base[i]);
#ifdef OT_STORE_CHECK
        {static U told,seen;if(!nat_mir[i].lean&&memcmp(ram+from,p,len)&&told++<40){U a=0;while(ram[from+a]==p[a])a++;trace("MIRROR CHECK differs base=%x from=%x len=%u at=%u",mir_base[i],from,len,a);}if(++seen%100000==0)trace("MIRROR CHECK %u uses compared, %u different",seen,told);}
#endif
        return p;
    }
    (void)base;nat_mm.none++;return NULL;
}
/* #2, the main thread's side: which index lists does the drawing thread have. A list counts when the same address brought the same list three times; an address
 * whose lists change is left alone. 0: send it in full. Bit 31: it is there, the number alone is enough. Otherwise send the number and the list; that is also how
 * every 64th use checks the kept one. */
static struct {U ptr,count,sig,id;B seen,bad;uint16_t uses;} ml[LIST_N];static U ml_next,ml_odd,ml_calls,ml_last;
U ot_list_known(U ptr,U n,U kind){
    if(!(nat_opt&O_INDEX)||n<24||n>60000||kind==8)return 0;
    if((ot_list_full||ml_odd>300)&&ml_calls-ml_last>1000000){memset(ml,0,sizeof ml);ml_odd=0;ml_last=ml_calls;ot_list_full=0;ot_list_new=++ml_next;__sync_synchronize();}   /* another track: start again */
    ml_calls++;ptr=PHYS(ptr);
    const B *p=ram+ptr;U h=((ptr>>1)*2654435761u)>>20,j=0;Q a,b,c;memcpy(&a,p,8);memcpy(&b,p+(n&~3u),8);memcpy(&c,p+2*n-8,8);
    a=(a*31+b)*31+c;const U sig=(U)a^(U)(a>>32)*2654435761u;
    while(ml[h].ptr&&ml[h].ptr!=ptr){if(++j==8)return 0;h=(h+1)&(LIST_N-1);}
    if(!ml[h].ptr){ml[h].ptr=ptr;ml[h].count=n;ml[h].sig=sig;return 0;}
    if(ml[h].bad>=4)return 0;
    if(ml[h].count!=n||ml[h].sig!=sig){if(++ml[h].bad==4&&ml[h].id)ml_odd++;ml[h].count=n;ml[h].sig=sig;ml[h].seen=0;ml[h].id=0;return 0;}
    if(ml[h].seen<2){ml[h].seen++;return 0;}
    if(!ml[h].id){ml[h].id=(++ml_next&0x7ffff)<<12|h;ml[h].uses=0;return ml[h].id;}
    const U u=++ml[h].uses;if(ot_lists[h].ready==ml[h].id)return u&63?ml[h].id|0x80000000u:ml[h].id;
    return u&15?0:ml[h].id;                                      /* not kept yet, or taken out */
}
