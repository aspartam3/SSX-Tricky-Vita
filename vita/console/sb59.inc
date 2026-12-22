/* T59, included by shadow_job.inc. Part 1: a second helper for the shadow jobs, and core 3 free for the sending.
 * The sending thread (101) shares core 3 with the shadow helper (100). At the hand-over the helper still had 6-9 jobs, so the sending started 2-4 ms late and the main thread stood for its end;
 * the drawing thread's core was idle meanwhile. Now the helper finishes the job in hand and takes no more until the lists are sent (sj_hold); a second helper does them wherever a core has
 * nothing to do (priority 175: below the game, the drawing thread and both threads of core 3). The main and the drawing thread still take jobs themselves instead of waiting.
 * A job only the first helper can do (no `share`) lifts the hold for that job: nobody can wait for something that never comes.
 * Part 3: the bones of a rider are blended by whoever does the rider's first job (sb_*). */
#ifndef OT_T59_OFF
#define OT_T59_OFF 0
#endif
static volatile U bp_mode;                         /* late.inc. 176 = T58; 177: the waits (parts 1 and 4); 178: everything */
#define T59(p) (!((p)&(OT_T59_OFF))&&(bp_mode>=8||(bp_mode==7&&((p)&9))))
#ifndef OT_T60_OFF
#define OT_T60_OFF 0
#endif
#define T60(p) (bp_mode>=9&&!((p)&(OT_T60_OFF)))
#ifndef OT_T61_OFF
#define OT_T61_OFF 0
#endif
#define T61(p) (bp_mode>=10&&!((p)&(OT_T61_OFF)))
static volatile U sj2_cur,sj2_up,sj2_ups,late_head,late_head1,late_left,late_lefts,sj_same,sj_low;   /* second helper: job in hand + 1, lifted; the jobs of the last / the one before last picture sent end here */
static volatile SceUID late_tid;
static volatile U sj1_sleep,sj1_job,sj1_moved,sj1_moves,sj1_saved;   /* the first helper: asleep, in a job, sent to core 2 */
static volatile U sj_hold,sj2_sleep,sj2_jobs,sj2_on[4],sj2_mask,sj_holds,sj_hold_left,sj_poked_n;static U sj_poked=~0u;static volatile SceUID sj_tid2=-1;static SceUID sj_wake2=-1;
static struct SBones {float m[50*16] __attribute__((aligned(16)));U tab[32],joints,n;volatile U state;U cap;} sb[SJ_RING];   /* state 1: to be blended, 3: being done, 2: ready */
static U sb_have,sb_stale,sb_s;                      /* have: no job of the rider yet; stale: the game's own memory does not hold the blended bones */
static volatile U sb_kept,sb_done,sb_forced,sb_us,sb_odd;
#ifdef OT_RB_CHECK
static B sb_want[SJ_RING][SJ_NMAT*64];static volatile U sb_same,sb_diff;
#endif
#define SBP(a) (ram+((U)(a)&0x7ffffff))
static void sb_blend(const struct SBones *q,float *o){           /* sub_000FDF30, the same order of operations; it starts at 0 (the old code: at 0 x what was there) */
    const B *j=SBP(q->joints);const float part=*(const float*)SBP(0x18880C);
    for(U i=0;i<q->n;i++,j+=12,o+=16){
        const int k=(int)*(const U*)j;const B *l=SBP(*(const U*)(j+4));float32x4_t a=vdupq_n_f32(0),b=a,c=a,e=a;__builtin_prefetch(o+32,1);__builtin_prefetch(SBP(*(const U*)(j+16)));
        for(int x=0;x<k;x++,l+=4){U z=q->tab[l[3]&31]+l[2];if(z>=50||l[3]>31){sb_odd++;z=0;}const float *m=q->m+z*16;const float w=(float)*(const int16_t*)l*part;
            a=vmlaq_n_f32(a,vld1q_f32(m),w);b=vmlaq_n_f32(b,vld1q_f32(m+4),w);c=vmlaq_n_f32(c,vld1q_f32(m+8),w);e=vmlaq_n_f32(e,vld1q_f32(m+12),w);}
        vst1q_f32(o,a);vst1q_f32(o+4,b);vst1q_f32(o+8,c);vst1q_f32(o+12,e);
    }
}
static void sj_wait_for(U upto);static void sb_keep(const B *bones,const B *tab,U joints,U n){   /* main thread */
    const U s=(sj_mset+1)%SJ_RING;if((int)(sj_done-sj_mused[s])<0)sj_wait_for(sj_mused[s]);
    struct SBones *q=&sb[s];memcpy(q->m,bones,sizeof q->m);memcpy(q->tab,tab,sizeof q->tab);q->joints=joints;q->n=n;q->state=1;q->cap=1;sb_s=s;sb_have=sb_stale=1;sb_kept++;
}
static void sb_force(void){if(!sb_stale)return;sb_have=sb_stale=0;sb_forced++;sb_blend(&sb[sb_s],(float*)(ram+(ot_shadow_mats&0x3ffffff)));}   /* the old code goes on with this rider: it needs them in the game's memory */
static __attribute__((noinline)) void sb_get(U s){
    struct SBones *q=&sb[s];
    if(__sync_bool_compare_and_swap(&q->state,1,3)){
        const U t=(U)microseconds();sb_blend(q,sj_mat[s]);
#ifdef OT_RB_CHECK
        {const float *x=sj_mat[s],*y=(const float*)sb_want[s];U bad=0;for(U i=0;i<q->n*16;i++)if(x[i]!=y[i]){static U told;if(!bad++&&told++<20)trace("BONES DIFFERENT matrix %u of %u number %u: %08x %08x",i/16,q->n,i%16,((const U*)x)[i],((const U*)y)[i]);}if(bad)sb_diff++;else sb_same++;}
#endif
        __sync_synchronize();q->state=2;sb_done++;sb_us+=(U)microseconds()-t;
    }else{U n=0;while(q->state!=2)if(++n>500)pause_us(50);}
    __sync_synchronize();
}
