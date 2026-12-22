/* T65: a record names all its draws in advance, so what each of them has to look at (kept index list, its first, middle and last bytes, the model's entry, its three vertices, the texture) can be
 * fetched while the draws before it are on their way: about ten cache misses a draw, one after the other until now. Only hints: nothing here decides anything. */
#define BA_MAX 1024u
static struct {U ptr,off;I tex;NatModel *m;const BpList *l;} ba[BA_MAX];static U ba_n;
#define PF(p) __builtin_prefetch((const void*)(p))
static void ba_list(U i,U terrain){                              /* 1: the entry of the list, the head of the list itself, the texture's entry */
    const U p=ba[i].ptr;const BpList *q=&bp_lists[((p>>1)*2654435761u)>>19];ba[i].l=q;PF(q);PF((const B*)q+52);
    if(p<VRAM)PF(ram+p);
    const I t=ba[i].tex;if(!terrain&&t>=0&&(U)t<BP_TEX)PF(&bp_texs[0][t]);
}
static void ba_model(U i,U base,U width,U ext,U terrain){        /* 2: middle and end of the list, the model's entry */
    const BpList *q=ba[i].l;ba[i].m=NULL;if(q->ptr!=ba[i].ptr||q->epoch!=bp_epoch)return;
    const U n=q->l.count;if(q->serial!=serial&&n>=4){PF(ram+ba[i].ptr+n);PF(ram+ba[i].ptr+2*n-8);}
    const U from=base+ba[i].off+q->l.lo*width,len=(q->l.hi-q->l.lo)*width+ext;
    NatModel *m=&nat_models[(((from>>4)*2654435761u)^len*40503u)>>18];ba[i].m=m;PF(m);PF((const B*)m+52);
    const I t=ba[i].tex;if(!terrain&&t>=0&&(U)t<BP_TEX){const NatTex *x=bp_texs[0][t].t;if(x)PF(x);}
}
static void ba_vertices(U i){                                    /* 3: the first, a middle and the last vertex */
    const NatModel *m=ba[i].m;if(!m||!m->len||m->len==GONE||m->age==serial||m->from+m->len>VRAM||m->from+m->len<m->from||!m->stride)return;
    const U n=m->len/m->stride,s=m->stride;const B *p=ram+m->from;PF(p);PF(p+n/2*s);PF(p+(n?n-1:0)*s);
    if(s>32||(m->from&31)){PF(p+s-4);PF(p+n/2*s+s-4);PF(p+(n?n-1:0)*s+s-4);}
}
#define BA_A 6u
#define BA_B 4u
#define BA_C 2u
static void ba_begin(const U *w,U n,U terrain,U base,U width,U ext){
    U at=4,k=0;
    if(terrain)for(;at+4<=n&&k<BA_MAX;at+=4){ba[k].ptr=PHYS(w[at+1]);ba[k].off=w[at]-w[1];ba[k++].tex=0;}
    else while(at+3<=n){U c=w[at];const U dv=w[at+1]-w[1];at+=3;for(;c&&at+2<=n&&k<BA_MAX;c--,at+=2){ba[k].ptr=PHYS(w[at]);ba[k].off=dv;ba[k++].tex=(I)w[at+1];}if(k==BA_MAX)break;}
    ba_n=k;
    for(U i=0;i<BA_A&&i<k;i++)ba_list(i,terrain);for(U i=0;i<BA_B&&i<k;i++)ba_model(i,base,width,ext,terrain);for(U i=0;i<BA_C&&i<k;i++)ba_vertices(i);
}
static inline void ba_step(U i,U base,U width,U ext,U terrain){  /* before draw i */
    if(!i)return;
    if(i+BA_A-1<ba_n)ba_list(i+BA_A-1,terrain);if(i+BA_B-1<ba_n)ba_model(i+BA_B-1,base,width,ext,terrain);if(i+BA_C-1<ba_n)ba_vertices(i+BA_C-1);
}
