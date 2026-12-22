/* T48: the helper's work with less memory traffic, and shared. Included by shadow_job.inc. ot_sj_mode bits (3 = T46):
 *  4  the outline from a small table of positions (16 bytes a vertex); the turned/not turned marks lie in a table of our own, the game's edge table is only read
 *  8  vertices written once, into GPU memory, and only what the GPU reads: position, two directions, texture place, and the position of the pushed-out copy (80 bytes
 *     instead of 2 x 128). The game's own buffer is then out of date; mirror.inc knows that
 * 16  the outline list straight into GPU memory, without the game's list
 * 32  the main thread and the drawing thread take the next job instead of waiting for it
 * 64  the matrices of a rider copied once, not for every part of the body
 * Nothing here runs translated code, so any thread can do it. */
#define SJ_VMAX 4096u
#define SJ_EMAX 16384u
static struct SWork {float pos[SJ_VMAX*4+16];uint16_t flag[SJ_EMAX+16];B face[SJ_EMAX+16];} sj_work[4] __attribute__((aligned(64)));
static struct {U jobs,verts,verts_us,edge_us,faces,edges,out,odd;} sj_part[4][6];
static U sj_cls(U mode){return !(mode&4)?0:mode&32?5:mode&16?4:mode&8?3:mode&64?2:1;}
static struct {U obj,faces,nf;} sj_good[256];                    /* objects whose faces point at first copies only (a property of the model): other threads may do them */
static int sj_known(U ob){const U h=(ob>>4)*2654435761u>>24;return sj_good[h].obj==ob&&sj_good[h].faces==R(ob+0x14)&&sj_good[h].nf==R(ob+0x28);}
static int sj_can(const struct SJob *j){
    const U ob=j->obj,ne=R(ob+0x20),nf=R(ob+0x28);
    return ne&&nf&&nf<=SJ_EMAX&&ne<=SJ_EMAX&&j->bytes<=64*SJ_VMAX&&!R(0x1EAC60);
}
/* q: positions go here. g: GPU memory, 128 bytes a vertex. lean: the game's buffer is left alone and g gets only what is read */
static void sj_lean_verts(const struct SJob *j,float *q,float *g){
    const B *s=ram+(j->src&0x3ffffff);U n=j->bytes/64,cur=0;
    const float32x4_t C=vld1q_f32(j->c);float32x4_t m0=C,m1=C,m2=C,m3=C;
    for(;n;n--,s+=64,g+=32,q+=4){
        const U p=*(const U*)(s+0x3c);__builtin_prefetch(s+0x100);__builtin_prefetch(s+0x120);
        if(p!=cur){
            const U k=p-j->mats;const float *t;
            if(k<j->nmat*64&&!(k&63))t=j->m+k/4;else{t=(const float*)(ram+(p&0x3ffffff));sj_outside=1;}
            m0=vld1q_f32(t);m1=vld1q_f32(t+4);m2=vld1q_f32(t+8);m3=vld1q_f32(t+12);cur=p;
        }
        const float32x4_t P=vld1q_f32((const float*)s),T=vld1q_f32((const float*)(s+16)),N=vld1q_f32((const float*)(s+32)),X=vld1q_f32((const float*)(s+48));
        float32x4_t a=vmulq_lane_f32(m0,vget_low_f32(P),0),b=vmulq_lane_f32(m0,vget_low_f32(T),0),c=vmulq_lane_f32(m0,vget_low_f32(N),0);
        a=vaddq_f32(a,m3);b=vmlaq_lane_f32(b,m1,vget_low_f32(T),1);c=vmlaq_lane_f32(c,m1,vget_low_f32(N),1);
        a=vmlaq_lane_f32(a,m1,vget_low_f32(P),1);b=vmlaq_lane_f32(b,m2,vget_high_f32(T),0);c=vmlaq_lane_f32(c,m2,vget_high_f32(N),0);
        a=vmlaq_lane_f32(a,m2,vget_high_f32(P),0);
        vst1q_f32(q,a);vst1q_f32(g,a);vst1q_f32(g+4,b);vst1q_f32(g+8,c);vst1q_f32(g+12,X);vst1q_f32(g+16,vaddq_f32(a,C));
    }
}
/* Which faces are turned to the light (sub_000FB8C0, same operations in the same order as ot_hl_faces). Returns the OR of all vertex numbers; below 16: every one is a first copy. */
static U sj_faces(const B *r,const B *v,U nf,float32x4_t l,B *out){
    const float32x4_t lx=vdupq_lane_f32(vget_low_f32(l),0),ly=vdupq_lane_f32(vget_low_f32(l),1),lz=vdupq_lane_f32(vget_high_f32(l),0),zero=vdupq_n_f32(0.0f);U any=0;
    for(U n=0;n<nf;n+=4,r+=80,out+=4){
        const B *f1=r+20,*f2=r+40,*f3=r+60;if(nf-n<4){f3=nf-n>2?f2:nf-n>1?f1:r;if(nf-n<3)f2=f3;if(nf-n<2)f1=f3;}
        __builtin_prefetch(r+160);__builtin_prefetch(r+192);__builtin_prefetch(r+224);
        float32x4_t X[3],Y[3],Z[3];
        for(U c=0;c<3;c++){
            const U i0=((const uint16_t*)r)[c],i1=((const uint16_t*)f1)[c],i2=((const uint16_t*)f2)[c],i3=((const uint16_t*)f3)[c];any|=i0|i1|i2|i3;
            #define AT(i) vld1q_f32((const float*)(v+((i)&0xfff0u)))
            const float32x4x2_t p=vtrnq_f32(AT(i0),AT(i1)),q=vtrnq_f32(AT(i2),AT(i3));
            #undef AT
            X[c]=vcombine_f32(vget_low_f32(p.val[0]),vget_low_f32(q.val[0]));Y[c]=vcombine_f32(vget_low_f32(p.val[1]),vget_low_f32(q.val[1]));Z[c]=vcombine_f32(vget_high_f32(p.val[0]),vget_high_f32(q.val[0]));
        }
        const float32x4_t ax=vsubq_f32(X[1],X[0]),ay=vsubq_f32(Y[1],Y[0]),az=vsubq_f32(Z[1],Z[0]),bx=vsubq_f32(X[2],X[0]),by=vsubq_f32(Y[2],Y[0]),bz=vsubq_f32(Z[2],Z[0]);
        float32x4_t s=vmulq_f32(vmlsq_f32(vmulq_f32(ay,bz),by,az),lx);
        s=vmlaq_f32(s,vmlsq_f32(vmulq_f32(az,bx),bz,ax),ly);s=vmlaq_f32(s,vmlsq_f32(vmulq_f32(ax,by),bx,ay),lz);
        const uint16x4_t m=vmvn_u16(vmovn_u32(vcgtq_f32(s,zero)));
        vst1_lane_u32((uint32_t*)(void*)out,vreinterpret_u32_u8(vmovn_u16(vcombine_u16(m,m))),0);      /* kept for the second pass: no way back from NEON to the ARM side here */
    }
    return any;
}
/* Returns 0: not done, nothing has been written that the old code does not write again (the caller does the job the old way). */
static int sj_lean(struct SJob *j,U id,U who){
    if(!sj_can(j))return 0;
    struct SWork *w=&sj_work[who];const U ob=j->obj,ne=R(ob+0x20),nf=R(ob+0x28),cls=j->cls,verts=j->bytes/32,t0=(U)microseconds();
    const B *r=ram+(R(ob+0x14)&0x3ffffff);
    U tok;float *g=j->mode&8?(float*)ot_mirror_open(j->dst,j->bytes*2,1,&tok):NULL;const int lean=g!=NULL;
    if(lean){sj_lean_verts(j,w->pos,g);}else sj_verts(j,w->pos);
    const U t1=(U)microseconds();
    const float32x4_t l=vmulq_f32(vsetq_lane_f32(0.0f,vld1q_f32(j->light),3),vld1q_dup_f32((const float*)(ram+0x1C093C)));
    const U any=sj_faces(r,(const B*)w->pos,nf,l,w->face);
    if((any&15)||(any>>4)>=SJ_VMAX){                             /* never seen: a face that uses the pushed-out copy */
        if(lean){ot_mirror_close(tok,128);sj_verts(j,NULL);}
        sj_part[who][cls].odd++;return 0;
    }
    vst1q_f32((float*)(ram+(ob&0x3ffffff)),l);
    const uint16_t *e=(const uint16_t*)(ram+(R(ob+0x10)&0x3ffffff));const U eb=R(ob+0x10);B *const fl=(B*)w->flag;
    if(R(0x1EAC68))memset(fl,0,ne*2+8);
    else for(U i=0;i<ne;i+=8){__builtin_prefetch(e+4*i+96);__builtin_prefetch(e+4*i+112);vst1q_u16(w->flag+i,vld4q_u16(e+4*i).val[0]);}      /* an edge with one face keeps the other mark it was made with */
    {const B *t=r+8,*f=w->face;for(U i=0;i<nf;i++,t+=20){const U *p=(const U*)t;const B m=f[i];
        for(U c=0;c<3;c++){const U x=p[c]-eb;if((x>>3)<ne&&(x&7)<2)fl[(x>>2)|(x&1)]=m;else{ram[p[c]&0x3ffffff]=m;sj_part[who][cls].odd++;}}}}
    const U list=R(ob+j->list*4+0x18);uint16_t *d=(j->mode&16)&&j->late?ot_late_open(id,list,ne,verts):NULL;U n=0,sum=2166136261u;
    if(d){
        uint16_t q[48] __attribute__((aligned(16)));U k=0,top=0;uint16_t *o=d;
        for(U i=0;i<ne;i+=2){
            const U x=*(const U*)(w->flag+i);if(!((x^x>>8)&0xff00ffu))continue;                          /* both edges lie between two faces of a kind */
            if(!(i&6))__builtin_prefetch(e+4*i+64);
            for(U c=i;c<i+2&&c<ne;c++){
                const U t=(w->flag[c]+1u)&0x300;if(!t)continue;
                const U a=e[4*c+1+(t>>9)]>>3,b=e[4*c+2+(t>>9)]>>3;top|=0;if(a>top)top=a;if(b>top)top=b;
                uint16_t *z=q+k;z[0]=a;z[1]=b;z[2]=b+1;z[3]=a;z[4]=b+1;z[5]=a+1;n++;
#ifdef OT_STORE_CHECK
                sum=(sum^a)*16777619u;sum=(sum^b)*16777619u;sum=(sum^(b+1))*16777619u;sum=(sum^(a+1))*16777619u;
#endif
                if((k+=6)==48){for(U y=0;y<6;y++)vst1q_u16(o+8*y,vld1q_u16(q+8*y));o+=48;k=0;}
            }
        }
        if(k)memcpy(o,q,2*k);
        R(ob+0x24)=n;
        if(top+1>=verts&&n){sj_part[who][cls].odd++;n=0;}        /* never seen; the draw is left out */
        ot_late_close(id,n,verts,sum);j->own=1;
    }else{
        Q *const out=(Q*)(ram+(list&0x3ffffff)),*at=out;
        for(U c=0;c<ne;c++){const U t=(w->flag[c]+1u)&0x300;if(!t)continue;
            const U a=e[4*c+1+(t>>9)]>>3,b=e[4*c+2+(t>>9)]>>3;((U*)at)[0]=a|b<<16;((U*)at)[1]=(b+1)|(a+1)<<16;at++;}
        n=(U)(at-out);R(ob+0x24)=n;
        if(j->late)ot_late_list(id,list,n,verts);
    }
#ifdef OT_LEAN_POISON      /* before the close, which takes its sample words from here */
    if(lean){U *o=(U*)(ram+(j->dst&0x3ffffff));for(U i=0;i<j->bytes/2;i++)o[i]=0x7fc00000u;}
#endif
    if(lean)ot_mirror_close(tok,128);
    if(!who){const U h=(ob>>4)*2654435761u>>24;sj_good[h].obj=ob;sj_good[h].faces=R(ob+0x14);sj_good[h].nf=nf;}
    const U t2=(U)microseconds();
    sj_part[who][cls].jobs++;sj_part[who][cls].verts+=j->bytes/64;sj_part[who][cls].verts_us+=t1-t0;sj_part[who][cls].edge_us+=t2-t1;sj_part[who][cls].faces+=nf;sj_part[who][cls].edges+=ne;sj_part[who][cls].out+=n;
#if defined OT_STORE_CHECK&&!defined OT_LEAN_POISON
    {   /* the old code once more, and everything the GPU reads compared */
        static _Atomic U told,seen;extern int ot_late_compare(U,U);const int own=j->own;
        const U h=own?0:sj_hash(sj_hash(1,ob,16),list,n*8)^n;
        sj_verts(j,NULL);int bad=0;
        if(lean){const B *o=ram+(j->dst&0x3ffffff),*m=(const B*)g;for(U i=0;i<j->bytes/64&&!bad;i++,o+=128,m+=128)if(memcmp(o,m,56)||memcmp(o+64,m+64,12)){bad=1;if(atomic_fetch_add(&told,1)<40)trace("LEAN CHECK job %u vertex %u of %u differs",id,i,j->bytes/64);}}
        if(!who){
            const U light=sj_guest+0x10000,sp=g_esp;sj_list=j->list;memcpy(ram+light,j->light,16);g_ecx=ob;PUSH32(g_esp,j->dst);PUSH32(g_esp,light);PUSH32(g_esp,0);sub_000FB8C0();g_esp=sp;
            const U n2=R(ob+0x24);if(own?!ot_late_compare(id,n2):h!=(sj_hash(sj_hash(1,ob,16),list,n2*8)^n2))if(atomic_fetch_add(&told,1)<40)trace("LEAN CHECK job %u outline differs, edges %u, old code %u",id,n,n2);
        }
        if((atomic_fetch_add(&seen,1)+1)%5000==0)trace("LEAN CHECK %u jobs compared, %u different",atomic_load(&seen),atomic_load(&told));
    }
#endif
#ifdef OT_LEAN_POISON
    if(j->own)memset(ram+(list&0x3ffffff),0,ne*8);
#endif
    return 1;
}
