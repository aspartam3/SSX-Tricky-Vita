/* Native draws: an indexed Xbox draw goes to the GPU as one GXM draw, with the game's own vertex and pixel programs compiled by
 * libshacccg (native_tab.h). The CPU never touches a vertex. Anything not covered (inline vertices, unknown program, state or format)
 * returns 0 and takes the old path unchanged; each new reason is logged once. Included by gxm.inc. */
#include <arm_neon.h>
enum {NK_SCR,NK_C,NK_V,NK_FOG,NK_PT,NK_F0,NK_F1,NK_TS,NK_FOGC,NK_AREF};
typedef struct {B kind,n;} NatK;
typedef struct {Q hash;const void *gxp;const NatK *k;B nk,points,na;B attr[16][3];} NatVs;      /* attr: index, Xbox type, count */
typedef struct {Q key;const void *gxp;const NatK *k;B vs,nk,texmask;} NatPs;
#include "native_tab.h"
#include "fast_tab.h"
#include "dbg_tab.h"                                             /* gxp_red: a plain opaque program */
#define NAT_RING (10*MIB)
#ifndef NAT_TEX
#define NAT_TEX (32*MIB)
#endif
#define NAT_INDEX 65536u
static int nat_on=1,nat_defer;
static U nat_n,nat_prim,nat_idx[NAT_INDEX];
static B *nat_ring,*nat_heap;static U nat_at,nat_peak,nat_hat;
static SceGxmShaderPatcher *nat_patcher;
static SceGxmShaderPatcherId nat_vid[2][NAT_NVS],nat_pid[2][NAT_NPS];static const SceGxmProgram *nat_vg[2][NAT_NVS],*nat_pg[2][NAT_NPS];   /* [1]: the cheaper version, or the same */
#define NAT_WV ((nat_opt&O_VSHADER)!=0)
#define NAT_WP ((nat_opt&O_SHADER)!=0)
static U nat_vk[2][NAT_NVS],nat_pk[2][NAT_NPS];                        /* where k[] sits in each default uniform buffer, in floats */
static U nat_dirty;static U nat_st[12];                           /* GXM state left by native draws; cached values */
static struct {U draws,old,verts,tris,copy,idx,reject[12];Q us;U vu,fu,tx,cull,opaque;} nat_f;
static U nat_gen=1,nat_surf[4];
static void nat_note(U why,const char *what,Q a,U b){if(why==11){nat_f.reject[11]++;return;}              /* each distinct reason once, at most 64 lines */
    static Q seen[64];static U n;
    nat_f.reject[why]++;Q h=(a*1099511628211ull^b)*31+why;
    for(U i=0;i<n;i++)if(seen[i]==h)return;
    if(n<64){seen[n++]=h;trace("native draw not covered: %s %016llx %x",what,(unsigned long long)a,b);}
}
static void *nat_host_alloc(void *u,SceSize n){(void)u;return malloc(n);}
static void nat_host_free(void *u,void *p){(void)u;free(p);}
#include "heap64.inc"
#include "store.inc"
#include "mirror.inc"
static void nat_init(void){
    SceUID id,v,f,b;U vo,fo;
#ifdef NR_NONAT
    nat_on=0;return;
#endif
    nat_ring=gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,2*NAT_RING,64,SCE_GXM_MEMORY_ATTRIB_READ,&id);
    nat_store[0]=gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,STORE_BYTES,64,SCE_GXM_MEMORY_ATTRIB_READ,&id);
#ifdef NR_OPTS
    nat_store[1]=gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,STORE_BYTES,64,SCE_GXM_MEMORY_ATTRIB_READ,&id);
#else
    if(nat_opt&O_VRAM)nat_store[1]=gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,STORE_BYTES,64,SCE_GXM_MEMORY_ATTRIB_READ,&id);
#endif
    if(nat_opt&O_MIRROR)nat_mheap=gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,MIR_BYTES,64,SCE_GXM_MEMORY_ATTRIB_READ,&id);
    lt_heap=gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,4*MIB,64,SCE_GXM_MEMORY_ATTRIB_READ,&id);
    nat_lheap=gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,2*LIST_BYTES,64,SCE_GXM_MEMORY_ATTRIB_READ,&id);
    if((nat_opt&O_VRAM)&&!nat_store[1])nat_opt&=~O_VRAM;
    nat_heap=gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,NAT_TEX,64,SCE_GXM_MEMORY_ATTRIB_READ,&id);
    void *vu=vertex_usse_alloc(256*1024,&v,&vo),*fu=fragment_usse_alloc(512*1024,&f,&fo);
    void *bu=gpu_alloc(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,256*1024,64,SCE_GXM_MEMORY_ATTRIB_READ|SCE_GXM_MEMORY_ATTRIB_WRITE,&b);
    if(!nat_ring||!nat_heap||!vu||!fu||!bu){trace("native renderer: no memory, old path only");nat_on=0;return;}
    SceGxmShaderPatcherParams p;memset(&p,0,sizeof p);
    p.hostAllocCallback=nat_host_alloc;p.hostFreeCallback=nat_host_free;
    p.bufferMem=bu;p.bufferMemSize=256*1024;p.vertexUsseMem=vu;p.vertexUsseMemSize=256*1024;p.vertexUsseOffset=vo;
    p.fragmentUsseMem=fu;p.fragmentUsseMemSize=512*1024;p.fragmentUsseOffset=fo;
    int rc=sceGxmShaderPatcherCreate(&p,&nat_patcher);
    for(U w=0;w<2;w++)for(U i=0;i<NAT_NVS+NAT_NPS&&rc>=0;i++){
        int ps=i>=NAT_NVS;U j=ps?i-NAT_NVS:i;const SceGxmProgram *g=ps?nat_ps[j].gxp:nat_vs[j].gxp;
        if(w){const SceGxmProgram *q=NULL;for(U k=0;k<sizeof nat_fast/sizeof*nat_fast;k++)if(nat_fast[k].old==(const void*)g)q=nat_fast[k].fast;
            if(!q){if(ps){nat_pid[1][j]=nat_pid[0][j];nat_pk[1][j]=nat_pk[0][j];nat_pg[1][j]=g;}else{nat_vid[1][j]=nat_vid[0][j];nat_vk[1][j]=nat_vk[0][j];nat_vg[1][j]=g;}continue;}g=q;}
        (ps?nat_pg[w]:nat_vg[w])[j]=g;
#ifdef NR_RED
        if(ps)g=(const void*)gxp_red;
#endif
        rc=sceGxmProgramCheck(g);if(rc>=0)rc=sceGxmShaderPatcherRegisterProgram(nat_patcher,g,ps?&nat_pid[w][j]:&nat_vid[w][j]);
        const SceGxmProgramParameter *k=sceGxmProgramFindParameterByName(g,"k");
        (ps?nat_pk[w]:nat_vk[w])[j]=k?sceGxmProgramParameterGetResourceIndex(k):~0u;
    }
    if(rc<0){trace("native renderer: shader setup %08x, old path only",(U)rc);nat_on=0;return;}
    trace("native renderer ready: %u vertex, %u pixel programs",NAT_NVS,NAT_NPS);
}

static void *nat_take(U n){U at=(nat_at+15)&~15u;if(at+n>NAT_RING)return NULL;nat_at=at+n;if(nat_at>nat_peak)nat_peak=nat_at;return nat_ring+gx_half*NAT_RING+at;}
/* #3: what the draw before looked up (la_*) and what is set in the GPU context (b_*) */
static struct {
    int v,p,vv,tp;U mat,va,tex,ns,tserial;const void *fp,*vp;struct {U base,stride,ext;} st[4];const SceGxmTexture *t[4];
    const void *bvp,*bfp,*bs[4];SceGxmTexture bt[4];U btm,vu,fu,fixed,colour,points;
} nc;
static U nat_volatile;                                           /* a constant came from guest memory: no change is seen there */
static void nat_unbind(void){nc.bvp=nc.bfp=NULL;memset(nc.bs,0,sizeof nc.bs);nc.btm=nc.vu=nc.fu=nc.fixed=0;}
static void nat_leave(void){                                     /* hand the GPU state back to the old path */
    if(!nat_dirty)return;
    nat_dirty=0;nat_unbind();
    sceGxmSetCullMode(context,SCE_GXM_CULL_NONE);
    sceGxmSetFrontStencilRef(context,1);
    sceGxmSetFrontStencilFunc(context,SCE_GXM_STENCIL_FUNC_ALWAYS,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,SCE_GXM_STENCIL_OP_KEEP,0xff,0xff);
    sceGxmSetFrontFragmentProgramEnable(context,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);sceGxmSetBackFragmentProgramEnable(context,SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    sceGxmSetFrontPolygonMode(context,SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);sceGxmSetBackPolygonMode(context,SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    sceGxmSetRegionClip(context,SCE_GXM_REGION_CLIP_NONE,0,0,959,543);
    z_func=(SceGxmDepthFunc)-1;memset(nat_st,0xff,sizeof nat_st);
}
/* ---- textures: the Xbox data goes to the GPU compressed as it is, with its mip levels. Xbox and GXM both store blocks or texels in
 * Morton order, but with x and y swapped, so an upload only reorders them. ---- */
typedef struct {U key,fmt,ctl,hash,age;SceGxmTexture t;U solid,blk;} NatTex;     /* blk: block number + 1 */
#define NAT_MAPS 4096u
static NatTex nat_maps[NAT_MAPS];static HpBlk nat_tb[8192];static U nat_tclear;
static U nat_t_age(I i){return nat_maps[i].age;}
static void nat_t_drop(I i){nat_maps[i]=(NatTex){.key=~0u};}      /* ~0: never an address, and the search goes on behind it */
static Heap64 nat_th={.b=nat_tb,.n=8192,.cap=NAT_TEX,.age=nat_t_age,.drop=nat_t_drop};
#ifndef TEX_KEEP
#define TEX_KEEP 900u
#endif
static B *nat_troom(NatTex *c,U n){                              /* room for the texture of entry c, whose old one is given back */
    if(c->blk){hp_give(&nat_th,c->blk-1);c->blk=0;}c->key=~0u;c->age=serial;
    I b=hp_take(&nat_th,n,(I)(c-nat_maps),TEX_KEEP,8192);if(b<0)b=hp_take(&nat_th,n,(I)(c-nat_maps),60,8192);if(b<0)b=hp_take(&nat_th,n,(I)(c-nat_maps),4,16384);
    if(b<0){nat_tclear=1;c->age=0;return NULL;}
    c->blk=(U)b+1;nat_hat=nat_th.used;return nat_heap+nat_tb[b].at;
}
static U nat_map(U b,Map *m){                                    /* like set_texture for one stage */
    U addr=PHYS(REG(b)),fmt=REG(b+4),f=(fmt>>8)&255,w=1<<((fmt>>20)&15),h=1<<((fmt>>24)&15);
    int linear=(f>=0x10&&f<=0x18)||(f>=0x1b&&f<=0x20)||f==0x3f;
    U px=f<=1||f==0xb||f==0x13||f==0x19||f==0x1f?1:(f>=2&&f<=5)||f==16||f==17||f==0x1a||f==0x1c||f==0x1d?2:4;
    if(linear){w=REG(b+28)>>16;h=REG(b+28)&65535;}
    if(!addr||!w||!h||w>2048||h>2048||(fmt&4))return 0;
    U stride=linear?(REG(b+16)>>16)/px:w;if(stride<w)stride=w;
    U small=w<h?w:h,need=(f==12||f==14||f==15)?((w+3)/4)*((h+3)/4)*(f==12?8:16):stride*h*px;
    if(need>VRAM-addr)return 0;
    *m=(Map){addr,PHYS(REG(b+32)&~63u),f,w,h,px,stride,small-1,small,linear};return need;
}
#include "upload64.inc"
/* every texel of every mip level has alpha 255 */
static int nat_solid(const B *s,U f,U size){
    if(f==12){for(U i=0;i+8<=size;i+=8){const uint16_t *c=(const uint16_t*)(s+i);if(c[0]>c[1])continue;const U x=*(const U*)(s+i+4);if(x&(x>>1)&0x55555555)return 0;}return 1;}
    if(f==14){for(U i=0;i+16<=size;i+=16)if(*(const Q*)(s+i)!=~0ull)return 0;return 1;}
    if(f==15){for(U i=0;i+16<=size;i+=16){const B *b=s+i;Q x=0;memcpy(&x,b+2,6);if(!x&&b[0]==255)continue;
            for(U k=0;k<16;k++,x>>=3){const U c=x&7;if(c==0?b[0]!=255:c==1?b[1]!=255:b[0]>b[1]?b[0]!=255||b[1]!=255:c==6?1:c==7?0:b[0]!=255||b[1]!=255)return 0;}}
        return 1;}
    if(f==3||f==5||f==7)return 1;
    if(f==6){for(U i=3;i<size;i+=4)if(s[i]!=255)return 0;return 1;}
    return 0;
}
static U nat_tser,nat_tsum,nat_tlong;
#ifdef OT_STORE_CHECK                                            /* test aid: the copy in GPU memory is still what was written */
static Q nat_tsums[NAT_MAPS];static void nat_tcheck(NatTex *q){static U n,bad;if((++n&15)||!q->blk)return;const HpBlk *b=&nat_tb[q->blk-1];const Q h=nat_sum(nat_heap+b->at,b->len);if(b->own!=(I)(q-nat_maps)||h!=nat_tsums[q-nat_maps]){if(bad++<20)trace("TEXTURE CHECK differs entry=%u",(U)(q-nat_maps));}
    if(n%32000==0)trace("TEXTURE CHECK %u looked at, %u different",n/16,bad);}
#define TEX_CHECK(q) nat_tcheck(q)
#else
#define TEX_CHECK(q) ((void)0)
#endif
static const SceGxmTexture *nat_texture(U stage){
    U b=0x1b00+64*stage,ctl=(REG(b+20)&0x0f3f0000)|(REG(b+8)&0xf0f),fmt=REG(b+4);Map m;
    U need=nat_map(b,&m);if(!need)return NULL;
    if(m.linear&&(m.base==nat_surf[0]||m.base==nat_surf[1])){     /* reads the screen: the last finished picture */
        static SceGxmTexture s;const B *fb=vita2d_get_current_fb();
        if(!fb||sceGxmTextureInitLinearStrided(&s,fb+(wide_last?0:480),SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,wide_last?960:720,544,960*4)<0)return NULL;
        sceGxmTextureSetMagFilter(&s,SCE_GXM_TEXTURE_FILTER_LINEAR);sceGxmTextureSetMinFilter(&s,SCE_GXM_TEXTURE_FILTER_LINEAR);
        sceGxmTextureSetUAddrMode(&s,SCE_GXM_TEXTURE_ADDR_CLAMP);sceGxmTextureSetVAddrMode(&s,SCE_GXM_TEXTURE_ADDR_CLAMP);
        return &s;
    }
    U l=((m.base*2654435761u)^(fmt*40503u)^(ctl>>7))>>20,hash=0;NatTex *c=NULL;int have=0;
    for(U j=0;j<12;j++){
        NatTex *q=&nat_maps[(l+j)&(NAT_MAPS-1)];
        if(q->key==m.base&&q->fmt==fmt&&q->ctl==ctl){
            if(q->age==serial)return &q->t;                       /* content checked once per frame */
            if(!have){hash=quickhash(&m);have=1;}
            if(q->hash==hash){q->age=serial;TEX_CHECK(q);return &q->t;}
        }
        if(!c||c->age>q->age)c=q;
        if(!q->key)break;
    }
    if(!have)hash=quickhash(&m);
    Q started=microseconds();
    U f=m.fmt,levels=(fmt>>16)&15,size=0,n=0;SceGxmTextureFormat g;int rc;
    B *d;c->solid=0;
    switch(f){
    case 2:g=SCE_GXM_TEXTURE_FORMAT_U1U5U5U5_ARGB;break;case 3:g=SCE_GXM_TEXTURE_FORMAT_X1U5U5U5_1RGB;break;
    case 4:g=SCE_GXM_TEXTURE_FORMAT_U4U4U4U4_ARGB;break;case 5:g=SCE_GXM_TEXTURE_FORMAT_U5U6U5_RGB;break;
    case 6:g=SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB;break;case 7:g=SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1RGB;break;
    case 12:g=SCE_GXM_TEXTURE_FORMAT_UBC1_ABGR;break;case 14:g=SCE_GXM_TEXTURE_FORMAT_UBC2_ABGR;break;
    case 15:g=SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR;break;default:g=0;}
    int bc=f==12||f==14||f==15;U sz=bc?(f==12?8:16):m.px;
    if(g&&!m.linear&&m.w>=8&&m.h>=8){
        if(!levels)levels=1;
        for(U i=0;i<levels&&(i==0||((m.w>>i)>=8&&(m.h>>i)>=8));i++,n++)size+=bc?(m.w>>i)/4*((m.h>>i)/4)*sz:(m.w>>i)*(m.h>>i)*sz;
        if(size>VRAM-m.base||!(d=nat_troom(c,size)))return NULL;
        const B *s=ram+m.base;B *p=d;c->solid=nat_solid(s,f,size);
        for(U i=0;i<n;i++){
            U w=m.w>>i,h=m.h>>i;if(bc){w/=4;h/=4;nat_blocks(p,s,w,h,sz);}else nat_reorder(p,s,w,h,sz);
            p+=w*h*sz;s+=w*h*sz;
        }
        rc=sceGxmTextureInitSwizzled(&c->t,d,g,m.w,m.h,n);
    }else{                                                        /* small or unusual: plain RGBA */
        U width=(m.w+7)&~7u;size=width*m.h*4;n=1;
        if(!(d=nat_troom(c,size)))return NULL;
        Map old=tex;tex=m;for(U y=0;y<m.h;y++)for(U x=0;x<m.w;x++)((U*)d)[y*width+x]=texel(x,y);tex=old;
        rc=sceGxmTextureInitLinear(&c->t,d,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,m.w,m.h,1);
    }
    misses++;decode_bytes+=size;{const U e=(U)(microseconds()-started);upload_time+=e;if(nat_tser!=serial){nat_tser=serial;nat_tsum=0;}nat_tsum+=e;if(nat_tsum>nat_tlong)nat_tlong=nat_tsum;}
    if(rc<0){hp_give(&nat_th,c->blk-1);*c=(NatTex){.key=~0u};nat_note(1,"texture",fmt,(U)rc);return NULL;}
    U mag=ctl>>24&15,min=ctl>>16&63,au=ctl&15,av=ctl>>8&15;
    static const B addr[5]={SCE_GXM_TEXTURE_ADDR_CLAMP,SCE_GXM_TEXTURE_ADDR_REPEAT,SCE_GXM_TEXTURE_ADDR_MIRROR,SCE_GXM_TEXTURE_ADDR_CLAMP,SCE_GXM_TEXTURE_ADDR_CLAMP};
    sceGxmTextureSetMagFilter(&c->t,mag==1?SCE_GXM_TEXTURE_FILTER_POINT:SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetMinFilter(&c->t,min==1||min==3||min==5?SCE_GXM_TEXTURE_FILTER_POINT:SCE_GXM_TEXTURE_FILTER_LINEAR);
    if(n>1&&min>=3&&min<=6)sceGxmTextureSetMipFilter(&c->t,SCE_GXM_TEXTURE_MIP_FILTER_ENABLED);
    sceGxmTextureSetUAddrMode(&c->t,addr[au<5?au:3]);sceGxmTextureSetVAddrMode(&c->t,addr[av<5?av:3]);
    c->key=m.base;c->fmt=fmt;c->ctl=ctl;c->hash=hash;c->age=serial;
#ifdef OT_STORE_CHECK
    nat_tsums[c-nat_maps]=nat_sum(nat_heap+nat_tb[c->blk-1].at,nat_tb[c->blk-1].len);
#endif
    return &c->t;
}
/* ---- programs ---- */
static int nat_program(void){                                     /* vertex program at the current start slot, -1 unknown */
    static struct{U gen;int vs;} slot[VSHCPU_SLOTS];
    if((REG(0x1e94)&3)!=2)return -1;
    U s=REG(0x1ea0);if(s>=VSHCPU_SLOTS)return -1;
    if(slot[s].gen==nat_gen)return slot[s].vs;
    static struct {U n,v,code[VSHCPU_SLOTS][4];} memo[NAT_NVS+4];static U mn,ml;
    if(T65(8))for(U i=0;i<mn;i++){const U j=(ml+i)%mn,c=memo[j].n;
        if(s+c<=VSHCPU_SLOTS&&pcode[s][1]==memo[j].code[0][1]&&!memcmp(pcode[s],memo[j].code,16*c)){ml=j;
#ifdef OT_T65_CHECK
            {static vshcpu_insn e[VSHCPU_SLOTS];static U k,bad;int q=0,z=-1;const int y=vshcpu_decode(pcode,(int)s,e);if(y>0){const Q h=vshcpu_digest(e,y,NULL,&q);for(U x=0;x<NAT_NVS;x++)if(nat_vs[x].hash==h)z=(int)x;if(q)z=-1;}
             if(z!=(int)memo[j].v&&bad++<20)trace("PROGRAM CHECK differs %d %d",z,(int)memo[j].v);if(++k%2000==0)trace("PROGRAM CHECK %u compared, %u different",k,bad);}
#endif
            slot[s].gen=nat_gen;return slot[s].vs=(int)memo[j].v;}}
    static vshcpu_insn d[VSHCPU_SLOTS];int w=0,n=vshcpu_decode(pcode,(int)s,d),v=-1;
    if(n>0){Q h=vshcpu_digest(d,n,NULL,&w);
        for(U i=0;i<NAT_NVS;i++)if(nat_vs[i].hash==h)v=(int)i;
        if(v<0||w){v=-1;nat_note(2,"vertex program",h,(U)n);}}
    if(v>=0&&mn<NAT_NVS+4){memo[mn].n=(U)n;memo[mn].v=(U)v;memcpy(memo[mn++].code,pcode[s],16*(U)n);}
    slot[s].gen=nat_gen;slot[s].vs=v;return v;
}
static Q nat_ps_key(void){                                        /* canon() in ngen.py */
    Q h=1469598103934665603ull;
#define NK(x) h=(h^(U)(x))*1099511628211ull
    U cc=REG(0x1e60),n=cc&255;if(n>8)n=8;
    NK(cc);NK(REG(0x1e70));NK(REG(0x1e78));NK(REG(0x288));NK(REG(0x28c));
    for(U i=0;i<n;i++)NK(REG(0xac0+4*i));
    for(U i=0;i<n;i++)NK(REG(0x1e40+4*i));
    for(U i=0;i<n;i++)NK(REG(0x260+4*i));
    for(U i=0;i<n;i++)NK(REG(0xaa0+4*i));
    for(U i=0;i<4;i++){U b=0x1b00+64*i,f=REG(b+4),c=REG(b+12),col=f>>8&255;
        NK(!(c>>30&1)?0:1|(f>>4&15)<<4|(f>>2&1)<<8|(U)(!(col<16))<<9|(c>>2&1)<<10);}
    U fn=REG(0x33c);NK(REG(0x300)&&fn>=0x200&&fn<=0x207?1+(fn&7):0);
#undef NK
    return h;
}
static int nat_pixel(int vs){
    static Q key;static int v=-1,p;
    Q h=nat_ps_key();if(h==key&&v==vs)return p;
    key=h;v=vs;p=-1;
    for(U i=0;i<NAT_NPS;i++)if(nat_ps[i].vs==vs&&nat_ps[i].key==h)p=(int)i;
    if(p<0)nat_note(3,"pixel state",h,(U)vs);
#if defined OT_PICS||defined OT_T65_CHECK
    {static Q seen[32];static U k;if(p<0){U i=0;while(i<k&&seen[i]!=h)i++;if(i==k&&k<32){seen[k++]=h;U w[51],n=0;w[n++]=REG(0x1e60);w[n++]=REG(0x1e70);w[n++]=REG(0x1e78);w[n++]=REG(0x288);w[n++]=REG(0x28c);
        for(U j=0;j<8;j++)w[n++]=REG(0xac0+4*j);for(U j=0;j<8;j++)w[n++]=REG(0x1e40+4*j);for(U j=0;j<8;j++)w[n++]=REG(0x260+4*j);for(U j=0;j<8;j++)w[n++]=REG(0xaa0+4*j);
        for(U j=0;j<4;j++){U b=0x1b00+64*j;w[n++]=REG(b+4);w[n++]=REG(b+12);w[n++]=REG(b+28);}w[n++]=REG(0x300);w[n++]=REG(0x33c);
        for(U j=0;j<51;j+=6)trace("PSTATE %016llx vs=%d %02u: %08x %08x %08x %08x %08x %08x",(unsigned long long)h,vs,j,w[j],j+1<51?w[j+1]:0,j+2<51?w[j+2]:0,j+3<51?w[j+3]:0,j+4<51?w[j+4]:0,j+5<51?w[j+5]:0);}}}
#endif
    return p;
}
static int nat_factor(U x){
    static const B t[16]={SCE_GXM_BLEND_FACTOR_SRC_COLOR,SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR,SCE_GXM_BLEND_FACTOR_SRC_ALPHA,SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        SCE_GXM_BLEND_FACTOR_DST_ALPHA,SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA,SCE_GXM_BLEND_FACTOR_DST_COLOR,SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR,SCE_GXM_BLEND_FACTOR_SRC_ALPHA_SATURATE};
    return x<2?(int)x:x>=0x300&&x<=0x308?t[x-0x300]:-1;
}
static SceGxmFragmentProgram *nat_fragment(U p,int solid){       /* solid: the texture has no transparent texel, so test and blending change nothing */
    static struct{U key;SceGxmFragmentProgram *f;} t[256];
    U mask=REG(0x358),cm=(mask>>24&1)|(mask>>16&1)<<1|(mask>>8&1)<<2|(mask&1)<<3,on=REG(0x304)!=0;
    int s=on?nat_factor(REG(0x344)):1,d=on?nat_factor(REG(0x348)):0;if(solid){on=0;s=1;d=0;}
    if(s<0||d<0||(on&&REG(0x350)!=0x8006)){nat_note(4,"blend",REG(0x344)<<16|REG(0x348),REG(0x350));return NULL;}
    const U w=NAT_WP,wv=NAT_WV;U key=1u<<31|w<<30|wv<<29|p<<16|cm<<8|(U)s<<4|(U)d,i=(key*2654435761u)>>24;
    while(t[i].key){if(t[i].key==key)return t[i].f;i=(i+1)&255;}
    SceGxmBlendInfo b={.colorMask=(B)cm};
    if(on){b.colorFunc=b.alphaFunc=SCE_GXM_BLEND_FUNC_ADD;b.colorSrc=b.alphaSrc=(B)s;b.colorDst=b.alphaDst=(B)d;}
    int rc=sceGxmShaderPatcherCreateFragmentProgram(nat_patcher,nat_pid[w][p],SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,
        on||cm!=15?&b:NULL,nat_vg[wv][nat_ps[p].vs],&t[i].f);
    if(rc<0){nat_note(5,"fragment link",nat_ps[p].key,(U)rc);t[i].f=NULL;}
    t[i].key=key;return t[i].f;
}
static void opt_changed(void){nat_dirt=~0u;nc.mat=nc.va=nc.tex=0;}   /* test aid */
static int nat_full(void){return nat_tclear||nat_mclear||wide_now!=wide_last;}     /* the last: a loading screen is up */
#ifdef OT_OPT_RIDE
#include "optride.inc"
#endif
#ifdef OT_PICS
static void gd_frame(void);
#endif
static void nat_frame(void){nat_65=ot_t65;
#ifdef OT_PICS
    gd_frame();
#endif
                                        /* this half of the ring is free; a nearly full texture heap restarts (gx_begin waited for the GPU) */
#ifdef OT_OPT_RIDE
    or_step();
#endif
    nat_at=0;memset(nat_st,0xff,sizeof nat_st);nat_unbind();nc.tex=0;nat_mnew=0;if(wide_now!=wide_last)nat_mclear=nat_tclear=1;
    if(!nat_mh.fresh){hp_reset(&nat_mh);hp_reset(&nat_th);}
    if(nat_mclear){trace("model store emptied: %u entries, %u and %u KB",nat_mcount,nat_mh.used>>10,0);memset(nat_models,0,sizeof nat_models);hp_reset(&nat_mh);nat_mcount=nat_mclear=0;nat_mrest=serial;nat_m.full++;}
    if(nat_tclear){memset(nat_maps,0,sizeof nat_maps);hp_reset(&nat_th);nat_hat=0;nat_tclear=0;cache_resets++;}
    nat_sweep();
}
static void bp_report(void);
static void nat_report(void){                                    /* once per 120 scenes */
    static Q last;Q now=microseconds(),span=last?now-last:1;last=now;U wait=(U)(wait_time*100/span),busy=(U)(pump_time*100/span);
    trace("%s frame_us=%u draw_thread=%u%% gpu_wait=%u%% | native draws=%u old=%u no_room=%u copied=%u ring_peak=%u/%u textures=%u/%u loads=%u resets=%u",
       !nat_on?"[CPU-bound] native path off, old vertex path":wait>=15?"[GPU-bound] drawing thread waits for the GPU":busy-wait>=85?"[CPU-bound] command parsing and draw submission":"[CPU-bound] game code (tick and render), drawing is idle part of the time",
       (U)(span/120),busy,wait,nat_f.draws,nat_f.old,drops,nat_f.copy,nat_peak,NAT_RING,nat_hat,NAT_TEX,misses,cache_resets);
    if(lean_hi)trace("lean copies: other programs=%u STALE=%u odd=%u",nat_lean.other,nat_lean.stale,nat_lean.odd);nat_lean.other=nat_lean.stale=nat_lean.odd=0;
    trace("late shadows: lists made=%u drawn=%u from the game list=%u empty=%u LOST=%u heap_peak=%u",lt_m.made,lt_m.drawn,lt_m.game,lt_m.empty,lt_m.lost,lt_m.peak);lt_m.made=lt_m.drawn=lt_m.game=lt_m.empty=lt_m.lost=0;
    trace("renderer options %x: culled=%u opaque=%u constants v=%u p=%u textures set=%u | models kept=%u used=%u new=%u changed=%u full=%u bytes=%u | helper copies made=%u used=%u none=%u busy=%u odd=%u heap=%u | lists kept=%u used=%u wrong=%u bytes=%u",
        nat_opt,nat_f.cull,nat_f.opaque,nat_f.vu,nat_f.fu,nat_f.tx,nat_mcount,nat_m.hit,nat_m.made,nat_m.changed,nat_m.full,nat_mh.used,nat_mm.made,nat_mm.hit,nat_mm.none,nat_mm.busy,nat_mm.odd,mir_at,nat_m.lists,nat_m.listed,nat_m.ldiff,nat_lat);
    nat_m.hit=nat_m.made=nat_m.changed=nat_m.listed=0;nat_mm.made=nat_mm.hit=nat_mm.none=nat_mm.busy=nat_mm.odd=0;
    {static U a,b;trace("stores: models %u KB in use, %u new, %u let go, %u refused | textures %u KB in use, %u let go, %u refused, longest picture of loading %u us",nat_mh.used>>10,nat_mput,nat_mh.out-a,nat_mh.fail,nat_th.used>>10,nat_th.out-b,nat_th.fail,nat_tlong);a=nat_mh.out;b=nat_th.out;nat_mput=nat_tlong=0;}
    bp_report();memset(&nat_f,0,sizeof nat_f);nat_peak=0;
}
typedef struct {U base,stride,ext;} NatStream;
static SceGxmVertexProgram *nat_vertex(U v,NatStream *st,U *nst){ /* groups the arrays into streams and finds the linked program */
    const NatVs *V=&nat_vs[v];U n=0,off[16],at[16],base[16];
    for(U i=0;i<V->na;i++){
        U a=V->attr[i][0],f=REG(0x1760+4*a),s=f>>8;
        if((f&255)!=(U)(V->attr[i][2]<<4|V->attr[i][1])||!s){nat_note(6,"vertex format",V->hash,a<<16|(f&65535));return NULL;}
        base[i]=PHYS(REG(0x1720+4*a));
        U j=0;while(j<n&&!(st[j].stride==s&&base[i]+s>st[j].base&&base[i]<st[j].base+s))j++;
        if(j==n){if(n==4){nat_note(6,"vertex streams",V->hash,n);return NULL;}st[n++]=(NatStream){base[i],s,0};}
        else if(base[i]<st[j].base)st[j].base=base[i];
        at[i]=j;
    }
    const U w=NAT_WV;Q key=v+1+64*w;
    for(U i=0;i<V->na;i++){off[i]=base[i]-st[at[i]].base;U e=off[i]+bytes(V->attr[i][2]<<4|V->attr[i][1]);if(e>st[at[i]].ext)st[at[i]].ext=e;key=(key^(off[i]<<2|at[i]))*1099511628211ull;}
    for(U j=0;j<n;j++)key=(key^st[j].stride)*1099511628211ull;
    *nst=n;
    static struct{Q key;SceGxmVertexProgram *p;} t[128];U i=(U)(key>>40)&127;
    while(t[i].key){if(t[i].key==key)return t[i].p;i=(i+1)&127;}
    SceGxmVertexAttribute A[16];SceGxmVertexStream S[4];U na=0;
    for(U q=0;q<V->na;q++){
        char nm[8];snprintf(nm,sizeof nm,"vin_a%u",V->attr[q][0]);
        const SceGxmProgramParameter *p=sceGxmProgramFindParameterByName(nat_vg[w][v],nm);if(!p)continue;   /* optimised away */
        U ty=V->attr[q][1];
        A[na++]=(SceGxmVertexAttribute){(uint16_t)at[q],(uint16_t)off[q],ty==2?SCE_GXM_ATTRIBUTE_FORMAT_F32:ty==1?SCE_GXM_ATTRIBUTE_FORMAT_S16N:SCE_GXM_ATTRIBUTE_FORMAT_U8N,
            V->attr[q][2],(uint16_t)sceGxmProgramParameterGetResourceIndex(p)};
    }
    for(U j=0;j<n;j++)S[j]=(SceGxmVertexStream){(uint16_t)st[j].stride,SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    int rc=sceGxmShaderPatcherCreateVertexProgram(nat_patcher,nat_vid[w][v],A,na,S,n,&t[i].p);
    if(rc<0){nat_note(7,"vertex link",V->hash,(U)rc);t[i].p=NULL;}
    t[i].key=key;return t[i].p;
}
static void argb4(float *f,U v){f[0]=(v>>16&255)/255.f;f[1]=(v>>8&255)/255.f;f[2]=(v&255)/255.f;f[3]=(v>>24)/255.f;}
static void nat_uniforms(float *o,const NatK *k,U n){
    for(U i=0;i<n;i++,o+=4){
        U j=k[i].n;
        switch(k[i].kind){
        case NK_C:vst1q_f32(o,vld1q_f32(ctable[j]));break;
        case NK_V:{U f=REG(0x1760+4*j);float *v=generic[j];
            if(bytes(f)){nat_volatile=1;attrib(j,f,ram+PHYS(REG(0x1720+4*j)));v=attr[j];}
            vst1q_f32(o,vld1q_f32(v));break;}
        case NK_SCR:{float z=ieee(REG(0x398));o[0]=2.f/(z>0?z:1.f);o[1]=o[2]=o[3]=0;break;}
        case NK_FOG:{int on=REG(0x2a4)&&REG(0x29c)==0x2601;o[0]=on?ieee(REG(0x9c0)):2.f;o[1]=on?ieee(REG(0x9c4)):0.f;o[2]=o[3]=0;break;}
        case NK_PT:{U z=REG(0x43c);o[0]=REG(0x318)?1.f:0.f;o[1]=z?z/8.f:1.f;o[2]=o[3]=0;break;}
        case NK_F0:argb4(o,j<8?REG(0xa60+4*j):REG(0x1e20));break;
        case NK_F1:argb4(o,j<8?REG(0xa80+4*j):REG(0x1e24));break;
        case NK_FOGC:unpack(o,REG(0x2a8));break;
        case NK_AREF:o[0]=(float)(REG(0x340)&255);o[1]=o[2]=o[3]=0;break;
        case NK_TS:{U b=0x1b00+64*j,f=REG(b+4),r=REG(b+28),c=f>>8&255;float w=(float)(1u<<(f>>20&15)),h=(float)(1u<<(f>>24&15));
            if(c>=16&&r){w=(float)(r>>16);h=(float)(r&65535);}
            o[0]=1.f/w;o[1]=1.f/h;o[2]=o[3]=0;break;}
        }
    }
}
static U nat_stencil_op(U x){
    switch(x){case 0:return SCE_GXM_STENCIL_OP_ZERO;case 0x1e01:return SCE_GXM_STENCIL_OP_REPLACE;case 0x1e02:return SCE_GXM_STENCIL_OP_INCR;
    case 0x1e03:return SCE_GXM_STENCIL_OP_DECR;case 0x150a:return SCE_GXM_STENCIL_OP_INVERT;case 0x8507:return SCE_GXM_STENCIL_OP_INCR_WRAP;
    case 0x8508:return SCE_GXM_STENCIL_OP_DECR_WRAP;default:return SCE_GXM_STENCIL_OP_KEEP;}
}
#define NAT_SET(i,v) (nat_st[i]!=(U)(v)&&((nat_st[i]=(U)(v)),1))
#ifndef NR_SKIP
#define NR_SKIP 0
#endif
static void nat_state(int colour,int points){
    nat_dirty=1;
    U zt=REG(0x30c)!=0,fn=zt?(REG(0x354)&7)<<22:(U)SCE_GXM_DEPTH_FUNC_ALWAYS,w=zt&&REG(0x35c)?SCE_GXM_DEPTH_WRITE_ENABLED:SCE_GXM_DEPTH_WRITE_DISABLED;
    if(NAT_SET(0,fn)){sceGxmSetFrontDepthFunc(context,fn);sceGxmSetBackDepthFunc(context,fn);}
    if(NAT_SET(1,w)){sceGxmSetFrontDepthWriteEnable(context,w);sceGxmSetBackDepthWriteEnable(context,w);}
    U cull=SCE_GXM_CULL_NONE;
    if(REG(0x308)&&!points){int cw=REG(0x3a0)==0x900,front=REG(0x39c)==0x404;cull=cw==front?SCE_GXM_CULL_CW:SCE_GXM_CULL_CCW;}
    if(!(NR_SKIP&1)&&NAT_SET(2,cull))sceGxmSetCullMode(context,cull);
    U ref=1,sf=SCE_GXM_STENCIL_FUNC_ALWAYS|0xff00ff;
    U ops=0;
    if(REG(0x32c)){ref=REG(0x368)&255;sf=(REG(0x364)&7)<<25|(REG(0x36c)&255)<<16|(REG(0x360)&255);
        ops=nat_stencil_op(REG(0x370))|nat_stencil_op(REG(0x374))<<8|nat_stencil_op(REG(0x378))<<16;}
    if(!(NR_SKIP&2)&&NAT_SET(3,ref))sceGxmSetFrontStencilRef(context,ref);
    if(!(NR_SKIP&2)&&(NAT_SET(4,sf)|NAT_SET(5,ops)))sceGxmSetFrontStencilFunc(context,sf&0x0e000000,ops&255,ops>>8&255,ops>>16,(B)(sf>>16),(B)sf);
    if(!(NR_SKIP&4)&&NAT_SET(6,colour)){U e=colour?SCE_GXM_FRAGMENT_PROGRAM_ENABLED:SCE_GXM_FRAGMENT_PROGRAM_DISABLED;sceGxmSetFrontFragmentProgramEnable(context,e);sceGxmSetBackFragmentProgramEnable(context,e);}
    if(!(NR_SKIP&8)&&NAT_SET(7,points)){U e=points==2?SCE_GXM_POLYGON_MODE_LINE:points?SCE_GXM_POLYGON_MODE_POINT_01UV:SCE_GXM_POLYGON_MODE_TRIANGLE_FILL;sceGxmSetFrontPolygonMode(context,e);sceGxmSetBackPolygonMode(context,e);}
    {U lw=1;if(points==2){lw=((REG(0x380)&511)*544/480+4)/8;lw=lw<1?1:lw>16?16:lw;
#ifdef OT_MARK66
        lw=6;
#endif
        }if(NAT_SET(11,lw)){sceGxmSetFrontPointLineWidth(context,lw);sceGxmSetBackPointLineWidth(context,lw);}}        /* width on the Xbox: eighths of a point */
    U cx=REG(0x2c0),cy=REG(0x2e0),clip=!REG(0x2b4)&&(cx>>16)>(cx&0xfff)&&((cx&0xfff)||(cx>>16)<639||(cy&0xfff)||(cy>>16)<479);
    if(!(NR_SKIP&16)&&(NAT_SET(8,clip?cx:0)|NAT_SET(9,clip?cy:0))){
        if(gp_clip()){}
        else if(!clip)sceGxmSetRegionClip(context,SCE_GXM_REGION_CLIP_NONE,0,0,959,543);
        else{U x0=wide_now?(cx&0xfff)*3/2:118+(cx&0xfff)*724/640,x1=wide_now?((cx>>16&0xfff)+1)*3/2:118+((cx>>16&0xfff)+1)*724/640,y0=(cy&0xfff)*544/480,y1=((cy>>16&0xfff)+1)*544/480-1;
            nat_note(11,"window clip (info: rounded out to 32-pixel tiles)",cx,cy);
            x0&=~31u;y0&=~31u;x1|=31;y1|=31;
            sceGxmSetRegionClip(context,SCE_GXM_REGION_CLIP_OUTSIDE,x0,y0,x1>959?959:x1,y1>543?543:y1);}
    }
}
static void nat_range(const U *p,U n,U *lo,U *hi){
    U a=~0u,b=0,i=0;
    if(n>=8){uint32x4_t x=vdupq_n_u32(~0u),y=vdupq_n_u32(0);
        for(;i+4<=n;i+=4){uint32x4_t v=vld1q_u32(p+i);x=vminq_u32(x,v);y=vmaxq_u32(y,v);}
        U t[4];vst1q_u32(t,x);for(U j=0;j<4;j++)if(t[j]<a)a=t[j];vst1q_u32(t,y);for(U j=0;j<4;j++)if(t[j]>b)b=t[j];}
    for(;i<n;i++){if(p[i]<a)a=p[i];if(p[i]>b)b=p[i];}
    *lo=a;*hi=b;
}
#ifndef NR_SKIP
#define NR_SKIP 0
#endif
#if defined NR_FROM||defined NR_SWEEP
#ifndef NR_FROM
#define NR_FROM 0
#define NR_TO ~0u
#endif
static U nr_at,nr_from=NR_FROM,nr_to=NR_TO,nr_old,nr_info[6];
#endif
static SceGxmFragmentProgram *nr_red(int v,int mask){            /* red program linked to vertex program v */
    static SceGxmShaderPatcherId id;static SceGxmFragmentProgram *f_[2][NAT_NVS][2],*(*f)[2];const U w=NAT_WV;f=f_[w];
    if(!id&&sceGxmShaderPatcherRegisterProgram(nat_patcher,(const void*)gxp_red,&id)<0){id=0;return NULL;}
    if(!f[v][mask]){SceGxmBlendInfo b={.colorMask=mask?15:0};
        int rc=sceGxmShaderPatcherCreateFragmentProgram(nat_patcher,id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,mask?NULL:&b,nat_vg[w][v],&f[v][mask]);
        if(rc<0)trace("red link v=%d %08x",v,(U)rc);}
    return f[v][mask];
}
#ifdef NR_OPTS
static U nr_exp,nr_skipv;
#endif
#ifdef NR_LAB                                                    /* test aid: variants chosen at run time, and a split of the CPU time */
static U nr_exp,nr_skipv,nr_time;static Q nr_t[8],nr_last;
#define NR_T(n) do{if(nr_time){Q x_=microseconds();nr_t[n]+=x_-nr_last;nr_last=x_;}}while(0)
#else
#define NR_T(n) ((void)0)
#endif
static struct NatCopy{U scene,from,len;const void *at;} nat_copies[64];
static U nat_block;                                              /* where the indices of the current draw start in the push buffer */
#ifdef NR_OPTS
static U nr_dv[8192],nr_dn;                                      /* test aid: the vertex program of every draw of the frame */
#endif
#ifdef OT_BP_CHECK
static void bp_compare(int how,int v,int p,const void *fp,const void *vp,const void *src,const uint16_t *ix,U ni,const SceGxmTexture **t);
#define BP_CMP(...) bp_compare(__VA_ARGS__)
#else
#define BP_CMP(...) ((void)0)
#endif
static int nat_draw(void){
    const NatList *list=nat_cur;U n=list?list->count:nat_n,prim_=nat_prim;const U put=nat_put;nat_put=0;
    if(!n||n>=NAT_INDEX){nat_note(8,"size",n,prim_);return 0;}
    int v=nat_program();if(v<0)return 0;
#ifdef NR_OPTS
    if(nr_dn<8192)nr_dv[nr_dn]=v+1;
#endif
#if defined NR_LAB||defined NR_OPTS
    if(nr_skipv>>v&1)return 1;
#endif
    SceGxmPrimitiveType pt;U points=0;
    switch(prim_){
    case 1:if(!nat_vs[v].points){nat_note(8,"points",nat_vs[v].hash,0);return 0;}pt=SCE_GXM_PRIMITIVE_POINTS;points=1;break;
    case 5:case 8:pt=SCE_GXM_PRIMITIVE_TRIANGLES;break;case 6:case 9:pt=SCE_GXM_PRIMITIVE_TRIANGLE_STRIP;break;
    case 7:case 10:pt=SCE_GXM_PRIMITIVE_TRIANGLE_FAN;break;
    case 2:case 3:case 4:pt=SCE_GXM_PRIMITIVE_LINES;points=2;break;default:nat_note(8,"primitive",prim_,0);return 0;}
    if(prim_==8)n&=~3u;
    if(!n||(prim_!=1&&n<(points==2?2u:3u)))return 1;
    if(!REG(0x3b8)||!(REG(0x294)>>17&1)){nat_note(9,"specular mode",REG(0x3b8),REG(0x294));return 0;}
    U mask=REG(0x358)&0x1010101;int kills=REG(0x300)!=0,colour=mask&&!(REG(0x304)&&!REG(0x344)&&REG(0x348)==1);
    if(!colour&&!REG(0x32c)&&!(REG(0x30c)&&REG(0x35c)))return 1;  /* changes nothing */
    /* #3: a lookup is done again only if one of the registers behind it has changed */
    if(!(nat_opt&O_STATE)){nat_dirt=~0u;nc.mat=nc.va=nc.tex=0;nat_unbind();}
    int p=-1,forced=0;SceGxmFragmentProgram *fp=NULL;
    if(colour||kills){
        if(nc.mat&&nc.v==v&&!(nat_dirt&D_PS)){p=nc.p;fp=(SceGxmFragmentProgram*)nc.fp;}
        else{nc.mat=0;p=nat_pixel(v);if(p<0)return 0;fp=nat_fragment((U)p,0);if(!fp)return 0;nc.mat=1;nc.v=v;nc.p=p;nc.fp=fp;nat_dirt&=~D_PS;}
    }
    if(!nc.va||nc.vv!=v||(nat_dirt&D_VA)){
        nc.va=0;nc.vp=nat_vertex((U)v,nc.st,&nc.ns);if(!nc.vp)return 0;nc.va=1;nc.vv=v;nat_dirt&=~D_VA;
    }
    SceGxmVertexProgram *vp=(SceGxmVertexProgram*)nc.vp;const NatStream *st=nc.st;const U ns=nc.ns;
    U lo,hi;if(list){lo=list->lo;hi=list->hi;}else nat_range(nat_idx,n,&lo,&hi);
#ifdef OT_TRAP
    {   /* test aid: a draw whose indices cannot be right */
        static U told;if(hi-lo>20000&&told++<24){
            trace("TRAP scene=%u prim=%u n=%u lo=%u hi=%u v=%d list=%d parse_at=%x block=%x fence=%x put=%x next=%x base=%x wp=%x",serial,prim_,n,lo,hi,v,list?(int)(list-ot_lists):-1,parse_at,nat_block,R(R(0x174b30+0x3f0)),R(0x174b30+0x1c),R(0x174b30),R(0x174b30+16),PHYS(R(0x174b30)));
            for(U j=0;j<ns;j++)trace("  stream %u base=%x stride=%u ext=%u",j,st[j].base,st[j].stride,st[j].ext);
            extern void ot_shadow_tell(U base);ot_shadow_tell(st[0].base);}}
#endif
    if(hi-lo>65535){nat_note(8,"index range",hi,lo);return 0;}
    if(!in_scene)gx_begin();
    /* #1: where the vertices are: kept models, the helper's copies, a copy of this picture, or copied now */
    const void *src[4]={0};const U resident=STORE_VS()>>v&1;
    for(U j=0;j<ns;j++){
        const Q from=st[j].base+(Q)lo*st[j].stride;const U len=(hi-lo)*st[j].stride+st[j].ext;
        if(from+len>VRAM){nat_note(8,"vertex address",from,len);return 0;}
        if(resident){NatModel *m=nat_model((U)from,len,st[j].stride);if(m){src[j]=m->at;
                if(!j&&(nat_opt&O_CULL)&&(STATIC_VS>>v&1)&&PHYS(REG(0x1720))==st[0].base&&nat_outside(m)){
#ifdef OT_OPT_RIDE
                    if(!put){or_draws++;or_culled++;or_tris+=prim_==5||prim_==8?n/3:n-2;}
#endif
                    nat_f.cull++;if(!put){BP_CMP(0,v,p,fp,vp,m->at,NULL,0,NULL);return 1;}}}}
#ifndef NR_OPTS
        {const int known=HELPER_VS>>v&1;if((nat_opt&O_MIRROR)&&(known||((U)from<lean_hi&&(U)from+len>lean_lo)))src[j]=nat_mirror(st[j].base,(U)from,len,known);}
#endif
    }
    const SceGxmTexture *t[4];
    if(p>=0&&nc.tex&&nc.tp==p&&!(nat_dirt&D_TEX))memcpy(t,nc.t,sizeof t);
    else if(p>=0){
        nc.tex=0;
        for(U i=0;i<4;i++)if(nat_ps[p].texmask>>i&1){t[i]=nat_texture(i);if(!t[i]){nat_note(1,"texture unavailable",REG(0x1b04+64*i),i);return 0;}nc.t[i]=t[i];}
        nc.tex=1;nc.tp=p;nat_dirt&=~D_TEX;
    }
    /* objects drawn with alpha test and blending although their texture has no transparent texel: as opaque ones the GPU shades only what is seen */
    if((nat_opt&O_OPAQUE)&&p>=0&&nat_ps[p].gxp==gxp_p44c655728167&&((const NatTex*)((const B*)t[0]-offsetof(NatTex,t)))->solid&&(REG(0x340)&255)<255&&(!REG(0x304)||(REG(0x344)==0x302&&REG(0x348)==0x303))){
        static int q=-1;if(q<0)for(U i=0;i<NAT_NPS;i++)if(nat_ps[i].gxp==gxp_p380f733353f1)q=(int)i;
        SceGxmFragmentProgram *f=q>=0&&nat_ps[q].vs==nat_ps[p].vs?nat_fragment((U)q,1):NULL;if(f){p=q;fp=f;nat_f.opaque++;}
    }
#if defined NR_LAB||defined NR_OPTS
    if((nr_exp&32)&&fp&&!kills){fp=nr_red(v,1);forced=1;}          /* 32: cheapest possible pixels */
    if((nr_exp&64)&&fp){fp=nr_red(v,1);forced=1;}                  /* 64: the same, also for alpha-tested ones */
#endif
    for(U j=0;j<ns;j++)if(!src[j]){
        const U from=st[j].base+lo*st[j].stride,len=(hi-lo)*st[j].stride+st[j].ext;
        struct NatCopy *c=&nat_copies[((from>>4)*2654435761u^len*40503u)>>26];
        if(c->scene==serial&&c->from==from&&c->len>=len){src[j]=c->at;continue;}   /* same vertices again in this picture */
        void *d=nat_take(len);if(!d){drops++;return 1;}
        memcpy(d,ram+from,len);src[j]=d;nat_f.copy+=len;*c=(struct NatCopy){serial,from,len,d};
    }
    U ni;const uint16_t *ix;
    if(points==2){                                                /* a pair of numbers for every line */
        uint16_t *o=nat_take(n*4+16);if(!o){drops++;return 1;}ix=o;ni=0;
#define LI(i) (uint16_t)(list?list->ix[i]:nat_idx[i]-lo)
        for(U i=1;i<n;i+=prim_==2?2:1){o[ni++]=LI(i-1);o[ni++]=LI(i);}
        if(prim_==3){o[ni++]=LI(n-1);o[ni++]=LI(0);}
#ifdef OT_T65_CHECK
        {static U k;if(k++%2000==0)trace("LINES %u: kind %u, %u points, vertex program %d, pixel program %d, width %x smooth %x blend %x %x %x z %x %x, index %u to %u, at %x",k,prim_,n,v,p,REG(0x380),REG(0x320),REG(0x304),REG(0x344),REG(0x348),REG(0x30c),REG(0x35c),lo,hi,st[0].base);}
#endif
    }else if(list){ni=list->ni;ix=list->ix;nat_m.listed++;}
    else{
        ni=prim_==8?n/4*6:n;uint16_t *o=nat_take(ni*2+16);if(!o){drops++;return 1;}ix=o;
        if(prim_==8){for(U i=0,k=0;i<n;i+=4,k+=6){U a=nat_idx[i]-lo,b=nat_idx[i+1]-lo,c=nat_idx[i+2]-lo,d=nat_idx[i+3]-lo;
                o[k]=a;o[k+1]=b;o[k+2]=c;o[k+3]=a;o[k+4]=c;o[k+5]=d;}}
        else{U i=0;uint32x4_t b=vdupq_n_u32(lo);
            for(;i+8<=n;i+=8)vst1q_u16(o+i,vcombine_u16(vmovn_u32(vsubq_u32(vld1q_u32(nat_idx+i),b)),vmovn_u32(vsubq_u32(vld1q_u32(nat_idx+i+4),b))));
            for(;i<n;i++)o[i]=(uint16_t)(nat_idx[i]-lo);}
        if(put&&prim_!=8)nat_list_put(put-1,nat_putid,ix,ni,n,lo,hi);
    }
    BP_CMP(1,v,p,fp,vp,src[0],ix,ni,t);
    if(!nc.fixed||!nat_dirty||(nat_dirt&D_ST)||nc.colour!=(U)(fp!=NULL)||nc.points!=points){
        nat_state(fp!=NULL,points);nc.fixed=1;nc.colour=fp!=NULL;nc.points=points;nat_dirt&=~D_ST;}
    /* Seen on the Vita: with the fragment program disabled the GPU still treats the draw as the kind the last bound program was, and the
     * stencil-only shadow volumes were lost. A plain opaque program bound first brings them back (the emulator shows no difference). */
    if(!fp){SceGxmFragmentProgram *plain=nr_red(v,0);if(plain&&nc.bfp!=plain){sceGxmSetFragmentProgram(context,plain);nc.bfp=plain;nc.fu=0;}}
    if(nc.bvp!=vp){sceGxmSetVertexProgram(context,vp);nc.bvp=vp;nc.vu=0;}
    void *u;
    ot_draw_stage=11;
    if((!nc.vu||(nat_dirt&D_VU))&&nat_vs[v].nk&&nat_vk[NAT_WV][v]!=~0u){
        if(sceGxmReserveVertexDefaultUniformBuffer(context,&u)<0){nat_unbind();drops++;return 1;}
        nat_volatile=0;nat_uniforms((float*)u+nat_vk[NAT_WV][v],nat_vs[v].k,nat_vs[v].nk);nc.vu=!nat_volatile;nat_dirt&=~D_VU;nat_f.vu++;
    }
    if(fp){
        ot_draw_stage=12;if(nc.bfp!=fp){sceGxmSetFragmentProgram(context,fp);nc.bfp=fp;nc.fu=0;}
        ot_draw_stage=13;
        if(p>=0&&!forced&&(!nc.fu||(nat_dirt&D_FU))&&nat_ps[p].nk&&nat_pk[NAT_WP][p]!=~0u){
            if(sceGxmReserveFragmentDefaultUniformBuffer(context,&u)<0){nat_unbind();drops++;return 1;}
            nat_uniforms((float*)u+nat_pk[NAT_WP][p],nat_ps[p].k,nat_ps[p].nk);nc.fu=1;nat_dirt&=~D_FU;nat_f.fu++;
        }
        ot_draw_stage=14;
        if(p>=0&&!forced)for(U i=0;i<4;i++)if((nat_ps[p].texmask>>i&1)&&!((nc.btm>>i&1)&&!memcmp(&nc.bt[i],t[i],sizeof*t[i]))){
            sceGxmSetFragmentTexture(context,i,t[i]);nc.bt[i]=*t[i];nc.btm|=1u<<i;nat_f.tx++;}
    }
    for(U j=0;j<ns;j++)if(nc.bs[j]!=src[j]){sceGxmSetVertexStream(context,j,src[j]);nc.bs[j]=src[j];}
    ot_draw_stage=9;int rc=sceGxmDraw(context,pt,SCE_GXM_INDEX_FORMAT_U16,ix,ni);ot_draw_stage=10;
    if(rc<0){nat_unbind();nat_note(10,"draw",(U)rc,ni);drops++;return 1;}
    U tr=points==2?ni/2:points?0:prim_==5||prim_==8?ni/3:n-2;
#ifdef OT_OPT_RIDE
    or_draws++;or_tris+=prim_==5||prim_==8?n/3:n-2;
#endif
    drawcalls++;nat_f.draws++;nat_f.idx+=ni;nat_f.verts+=hi-lo+1;nat_f.tris+=tr;
    instances++;submitted+=n;triangles+=tr;drawn+=tr+points;
    return 1;
}
