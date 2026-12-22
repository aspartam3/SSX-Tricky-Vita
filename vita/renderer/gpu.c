/* Reference NV097 frontend for Vita and the host diagnostic.
 * A small software backend validates menu/mesh command handling independently of GXM.
 * Coordinates are guest screen pixels, target is 1/2 resolution per axis for now.
 */
#include "runtime.h"
#include "../xboxrecomp/src/nv2a/nv2a_vsh_cpu.h"
#include <math.h>
#define BCDEC_STATIC
#define BCDEC_IMPLEMENTATION
#include "../xboxrecomp/src/nv2a/bcdec/bcdec.h"
#define WIDTH 320
#define HEIGHT 240
#define SURFACE (WIDTH*HEIGHT)
#define VRAM 0x4000000
#define PHYS(v) ((v)&(VRAM-1))
typedef struct {float x,y,z,u,v;U c;float w;} Vert;
#ifndef VITA
/* Host-only profile of the shared frontend. Drop software raster work in
 * OT_FRONT_ONLY mode so this measures CPU transform load, not an emulated LCD. */
static int profile_only=-1;
static Q cpu_ticks;
static U histogram[VSHCPU_SLOTS+1], nr22, nr23, num_cached, num_xform;
#endif
static U color[SURFACE];
static float depth[SURFACE];
static U reg[2048],pcode[VSHCPU_SLOTS][4],loadp,loadc;
static float ctable[VSHCPU_CONSTANTS][4],attr[16][4],generic[16][4]={[0 ... 15]={[3]=1.f}};
static vshcpu_insn dec[VSHCPU_SLOTS];
static int insn,dirty=1;
#ifdef OT_FAST
/* Vertex programs are recorded only by the Linux profile at the user's
 * machine. No executable code is generated or loaded at run time. */
_Static_assert(sizeof(vshcpu_insn)==34,"unexpected program layout");
#ifndef VITA
static void map_shader(void){
    static unsigned count;
    static Q hashes[128];
    static int scan=-1;
    if(scan<0)scan=getenv("OT_SHADER_CAPTURE")!=NULL;
    if(!scan||insn<=0||insn>VSHCPU_SLOTS||count>=128)return;
    int writes=0;
    Q h=vshcpu_digest(dec,insn,NULL,&writes);
    if(writes)return;
    for(U j=0;j<count;j++)if(hashes[j]==h)return;
    char p[160];snprintf(p,sizeof p,"build/private/host-check-fast/vertex/%03d-%016llx.bin",insn,(unsigned long long)h);
    FILE *f=fopen(p,"wb");
    if(f){fwrite(dec,sizeof(dec[0]),insn,f);fclose(f);hashes[count++]=h;}
}
#endif
#endif
#ifdef OT_FAST
#include "specialized.inc"
#ifndef VITA
static U accelerated,verified;
#endif
#endif
static U prim,nv,frames,drawn,submitted,triangles,instances,cmd,errors;
static U offset,seen,words[96],stride,cursor;
static Vert last[4],first;
#define REG(x) reg[((x)&0x1ffc)>>2]
static float ieee(U u){float f;memcpy(&f,&u,4);return f;}
static float clamp(float x){return x>1.f?1.f:x>0?x:0;}
static U pack(const float *rgba){
    U p=0;for(int i=3;i>=0;i--)p=(p<<8)|(U)(clamp(rgba[i])*255+.5f);return p;
}
static U swaprb(U c){return (c&0xff00ff00)|((c&255)<<16)|((c>>16)&255);}
static void unpack(float *p,U c){for(int i=0;i<4;i++)p[i]=((c>>(8*i))&255)/255.f;}
static U mul(U a,U b){
    U lo=(((a&255)*((b&255)+1))>>8)|((((a>>16)&255)*(((b>>16)&255)+1)&0xff00)<<8);
    U hi=((((a>>8)&255)*(((b>>8)&255)+1)&0xff00))|((((a>>24)*((b>>24)+1))&0xff00)<<16);
    return lo|hi;
}
static U blend(U a,U b){
    U src=REG(0x344),dst=REG(0x348);
    if(src==1&&!dst)return a;
    if(src==0&&dst==0x302){U n=(a>>24)*0x010101;return 0xff000000|mul(b,n);}
    if(src==0&&dst==0x303){U n=(255-(a>>24))*0x010101;return 0xff000000|mul(b,n);}
    if(src==0&&dst==1)return b;
    if(src==0&&dst==0)return 0xff000000;
    if(dst==1&&(src==1||src==0x302)){
        U c=src==1?a:mul(a,(a>>24)*0x010101u);
        U sum=(c&0xfefefe)+(b&0xfefefe),carry=sum&0x1010100;
        return 0xff000000|sum|(carry-(carry>>8)); 
    }
    U x=a>>24,y=256-x;
    return 0xff000000u|((((a&0xff00ff)*x+(b&0xff00ff)*y)>>8)&0xff00ff)|((((a&0xff00)*x+(b&0xff00)*y)>>8)&0xff00);
}
typedef struct {U base,pal,fmt,w,h,px,stride,masku,maskv;int linear;} Map;
static Map tex;
static U layer;
static inline U spread(U v){
    v=(v|(v<<8))&0x00ff00ff;v=(v|(v<<4))&0x0f0f0f0f;
    v=(v|(v<<2))&0x33333333;return (v|(v<<1))&0x55555555;
}
static void set_texture(U preferred){
    tex.base=layer=0;
    for(U stage=0;stage<4;stage++){
        U b=0x1b00+64*((stage+preferred)&3);
        if(!(REG(b+12)&0x40000000))continue;
        U addr=PHYS(REG(b)),fmt=REG(b+4),f=(fmt>>8)&255;
        if(!addr)continue;
        U w=1<<((fmt>>20)&15),h=1<<((fmt>>24)&15);
        int linear=(f>=0x10&&f<=0x18)||(f>=0x1b&&f<=0x20)||f==0x3f;
        U px=f<=1||f==0xb||f==0x13||f==0x19||f==0x1f?1:(f>=2&&f<=5)||f==16||f==17||f==0x1a||f==0x1c||f==0x1d?2:4;
        if(linear){w=REG(b+28)>>16;h=REG(b+28)&65535;}
        if(!w||!h||w>2048||h>2048)continue;
        U stride=linear?(REG(b+16)>>16)/px:w;
        if(stride<w)stride=w;
        U small=w<h?w:h;
        U needed=(f==12||f==14||f==15)?((w+3)/4)*((h+3)/4)*(f==12?8:16):stride*h*px;
        if(needed>VRAM-addr)continue;
        layer=(b-0x1b00)>>6;
        tex=(Map){addr,PHYS(REG(b+32)&~63u),f,w,h,px,stride,small-1,small,linear};break;
    }
}
static U texel(U x,U y){
    U f=tex.fmt;
    if(f==12||f==14||f==15){
        static U cache[64][16],tags[64];U block=(y>>2)*((tex.w+3)/4)+(x>>2);
        U off=tex.base+block*(f==12?8:16),slot=(off>>3)&63,tag=off^(f<<26);
        if(tags[slot]!=tag){
            tags[slot]=tag;
            if(f==12)bcdec_bc1(ram+off,cache[slot],16);
            else if(f==14)bcdec_bc2(ram+off,cache[slot],16);
            else bcdec_bc3(ram+off,cache[slot],16);
        }
        return cache[slot][(y&3)*4+(x&3)];
    }
    U s=tex.masku;
    U index=tex.linear?y*tex.stride+x:(spread(x&s)|(spread(y&s)<<1)|(((x|y)&~s)*tex.maskv));
    B *p=ram+tex.base+index*tex.px;
    if(tex.px==4){
        U val;memcpy(&val,p,4);if(f==0x3a||f==0x3f)return val;
        return swaprb(val)|((f==7||f==0x1e)?0xff000000u:0);
    }
    if(tex.px==1){
        if(f==11&&tex.pal&&tex.pal+1024<=VRAM)return swaprb(R(tex.pal+4**p));
        if(f==0x19||f==0x1f)return 0xffffffu|((U)*p<<24);
        return 0xff000000u|(*p*0x010101u);
    }
    U px=p[0]|(p[1]<<8);if(f==4||f==0x1d)return ((px>>8&15)|((px>>4&15)<<8)|((px&15)<<16)|((px>>12)<<24))*17u;
    if(f==0x1a)return ((U)p[1]<<24)|(p[0]*0x010101u);
    int five=f!=5&&f!=0x11;
    return (((px>>(five?10:11))&31)*255/31)|(((px>>5)&(five?31:63))*255/(five?31:63)<<8)|
           (((px&31)*255/31)<<16)|(((f==2||f==16)&&px<32768)?0:0xff000000u);
}
static U sample(float u,float v){
    if(!tex.base||!isfinite(u)||!isfinite(v)||fabsf(u)>100000.f||fabsf(v)>100000.f)return ~0u;
    U x,y;
    if(tex.linear){
        x=u<0?0:u>=tex.w?tex.w-1:(U)u;y=v<0?0:v>=tex.h?tex.h-1:(U)v;
    }else{x=((int)floorf(u*tex.w))&(tex.w-1);y=((int)floorf(v*tex.h))&(tex.h-1);}
    return texel(x,y);
}
#ifdef OT_GXM

#ifdef OT_FRAME_PROBE
#include "frame_probe.h"
#endif
#define OT_TRAP 1
volatile U ot_draw_stage;                /* what the drawing thread is waiting for, for the log when a fence is late */
static U parse_at;                       /* address of the command being handled */
static U wide_next;   /* T37: 1 = the next picture is 16:9 */
#include "state.inc"
#include "gxm.inc" 
#endif
static float edge(Vert a,Vert b,float x,float y){return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x);}
static U regular;
#ifdef OT_GXM
/* Positions from the two terrain programs already include the divide by W.
 * For triangles crossing the eye, recover clip coordinates and clip before
 * re-dividing; dropping the whole triangle leaves holes under the camera.
 * Never run this path for HUD, rider or ordinary fully in-front geometry. */
static inline float gx_hdist(const Vert *p,int plane){
    switch(plane){
        case 0:return p->z; // Xbox clip depth starts at zero.
        case 1:return p->x;
        case 2:return WIDTH*p->w-p->x;
        case 3:return p->y;
        default:return HEIGHT*p->w-p->y;
    }
}
static void gx_clip_terrain(Vert a,Vert b,Vert c){
    if(!(a.w>0||b.w>0||c.w>0)||!(REG(0x358)&0x10101))return;
    // Each of five convex cuts adds at most one vertex.
    Vert poly[2][9]={{a,b,c}};
    Vert *in=poly[0],*out=poly[1];
    for(U i=0;i<3;i++){
        Vert *p=in+i;
        if(!p->w||!isfinite(p->w)||!isfinite(p->u)||!isfinite(p->v))return;
        p->x*=p->w;p->y*=p->w;p->z*=p->w;
        if(!isfinite(p->x)||!isfinite(p->y)||!isfinite(p->z))return;
    }
    U n=3;
    for(int plane=0;plane<5;plane++){
        U m=0;
        Vert prev=in[n-1];float da=gx_hdist(&prev,plane);
        for(U i=0;i<n;i++){
            Vert cur=in[i];float db=gx_hdist(&cur,plane);
            if((da>0&&db<0)||(da<0&&db>0)){
                float t=da/(da-db);
                Vert h={prev.x+t*(cur.x-prev.x),prev.y+t*(cur.y-prev.y),
                        prev.z+t*(cur.z-prev.z),prev.u+t*(cur.u-prev.u),
                        prev.v+t*(cur.v-prev.v),a.c,prev.w+t*(cur.w-prev.w)};
                out[m++]=h;
            }
            if(db>=0)out[m++]=cur;
            prev=cur;da=db;
        }
        if(m<3)return;
        Vert *tmp=in;in=out;out=tmp;n=m;
    }
    for(U i=0;i<n;i++){
        Vert *p=in+i;if(!(p->w>0))return;
        float inv=1.f/p->w;
        p->x*=inv;p->y*=inv;p->z*=inv;
        if(!isfinite(p->x)||!isfinite(p->y)||!isfinite(p->z))return;
    }
    for(U i=2;i<n;i++){
        float area=edge(in[0],in[i-1],in[i].x,in[i].y);
        if(isfinite(area)&&fabsf(area)>=.001f){
            gx_triangle(in[0],in[i-1],in[i]);drawn++;
        }
    }
}
#endif
static void tri(const Vert *pa,const Vert *pb,const Vert *pc){
    Vert a=*pa,b=*pb,c=*pc;
    triangles++;
    if(a.w<=0||b.w<=0||c.w<=0){
#ifdef OT_GXM
        if(regular==22||regular==23)gx_clip_terrain(a,b,c);
#endif
        return;
    }
    if(!(REG(0x358)&0x10101))return;
    float area=edge(a,b,c.x,c.y);
    if(!isfinite(area)||fabsf(area)<.001f||fabsf(a.x)>100000||fabsf(b.x)>100000||fabsf(c.x)>100000||
        fabsf(a.y)>100000||fabsf(b.y)>100000||fabsf(c.y)>100000)return;
#ifdef OT_GXM
    // Area excludes zero-width/height extents. GXM only needs to know if
    // the clamped integer raster box is empty, not the bounds themselves.
    if((a.x<=0 && b.x<=0 && c.x<=0) || (a.x>=WIDTH && b.x>=WIDTH && c.x>=WIDTH) ||
       (a.y<=0 && b.y<=0 && c.y<=0) || (a.y>=HEIGHT && b.y>=HEIGHT && c.y>=HEIGHT))return;
    gx_triangle(a,b,c);drawn++;return;
#else
    int l=(int)fminf(a.x,fminf(b.x,c.x)),t=(int)fminf(a.y,fminf(b.y,c.y));
    int r=(int)ceilf(fmaxf(a.x,fmaxf(b.x,c.x))),bot=(int)ceilf(fmaxf(a.y,fmaxf(b.y,c.y)));
    if(l<0)l=0;if(t<0)t=0;if(r>WIDTH)r=WIDTH;if(bot>HEIGHT)bot=HEIGHT;
    if(r<=l||bot<=t)return;
#ifndef VITA
    if(profile_only>0){drawn++;return;}
#endif
    float inv=1.f/area;int ztest=REG(0x30c)!=0,alpha=REG(0x304)!=0,write=REG(0x35c)!=0;
    for(int y=t;y<bot;y++){
        U j=y*WIDTH+l;
        float wa=edge(b,c,l+.5f,y+.5f)*inv,wb=edge(c,a,l+.5f,y+.5f)*inv;
        for(int x=l;x<r;x++,j++,wa+=(b.y-c.y)*inv,wb+=(c.y-a.y)*inv){
            float wc=1-wa-wb;if(wa<0||wb<0||wc<0)continue;
            float z=a.z*wa+b.z*wb+c.z*wc;if(ztest&&z>depth[j]&&REG(0x354)!=0x207)continue;
            U px=a.c;
            if(tex.base)px=mul(sample(a.u*wa+b.u*wb+c.u*wc,a.v*wa+b.v*wb+c.v*wc),px);
#ifndef VITA
            if(x==160&&y==100&&frames>=550&&frames<850&&frames%75==74){
                static int enabled=-1;
                if(enabled<0)enabled=getenv("OT_PIXEL_PROBE")!=NULL;
                if(enabled)trace("center %u fmt=%x size=%ux%u addr=%x out=%08x old=%08x z=%g oldz=%g texmode=%x alpha=%x:%x blend=%x:%x:%x depth=%x:%x:%x attr=%08x",
                    frames+1,tex.fmt,tex.w,tex.h,tex.base,px,color[j],z,depth[j],REG(0x1e70),REG(0x300),REG(0x340),
                    REG(0x304),REG(0x344),REG(0x348),REG(0x30c),REG(0x354),REG(0x35c),a.c);
            }
#endif
            if(REG(0x300)&&(px>>24)<(REG(0x340)&255))continue;
            if(write&&ztest)depth[j]=z;
            color[j]=alpha?blend(px,color[j]):px;
        }
    }
    drawn++;
#endif
}
static inline float dot3(const float *a,const float *b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
static inline float dot4(const float *a,const float *b){return dot3(a,b)+a[3]*b[3];}
static Vert transform(void){
#ifdef OT_FRAME_PROBE
    otfp.xforms++; if(!regular && insn>0 && !program) otfp.fallback++;
#endif

#ifndef VITA
    if(insn>=0&&insn<=VSHCPU_SLOTS)histogram[insn]++;
    nr22+=regular==22;nr23+=regular==23;num_xform++;
#endif
    // The two common terrain programs: identical transform, different texture coordinates.
    // The dot3 bump program outputs a tangent-space normal, not surface colour.
    if(regular){
        const float *v=attr[0];
        float w=dot4(v,attr[14]),iw=w?1.f/w:0;
        const float *s=ctable[58],*t=ctable[59];
        float x=(dot4(v,attr[11])*s[0]*iw+t[0])*.5f;
        float y=(dot4(v,attr[12])*s[1]*iw+t[1])*.5f;
        float z=dot4(v,attr[13])*s[2]*iw+t[2];
        if(regular==23)return (Vert){x,y,z,attr[1][0],attr[3][0],~0u,w};
        float accum[3],lit[4];
        for(unsigned j=0;j<3;j++){
            float d=dot3(attr[1],attr[3+j]);
            accum[j]=(d>0.f?d:0.f)*ctable[108][2];
        }
        for(unsigned j=0;j<3;j++)lit[j]=attr[6][j]*ctable[108][3]+dot3(accum,attr[7+j]);
        lit[3]=1.f;
        return (Vert){x,y,z,attr[2][0]+attr[15][0],attr[2][1]+attr[15][1],pack(lit),w};
    }
    // Both program() and the interpreter write all consumed fields:
    // position and tint xyzw, plus xy for all four UV layers.
    float out[16][4];float (*p)[4]=attr;
    if(insn>0){
#ifdef OT_FAST
        if(program){
            program(out);
#ifndef VITA
            static int verify=-1;
            if(verify<0)verify=getenv("OT_VERIFY_SHADER")!=NULL;
            if(verify&&((accelerated&63u)==0)){
                float expected[16][4];
                vshcpu_run(dec,insn,attr,ctable,expected);
                for(U row=0;row<13;row++){
                    if(row!=0&&row!=3&&row<9)continue;
                    for(U j=0;j<(row<9?4:2);j++){
                        float a=expected[row][j],b=out[row][j];
                        if(a!=b&&!(isnan(a)&&isnan(b))){
                            trace("shader mismatch len=%d row=%u col=%u expect=%g got=%g",insn,row,j,a,b);
                            stop_game(25);
                        }
                    }
                }
                verified++;
            }
            accelerated++;
#endif
        }else
#endif
        vshcpu_run(dec,insn,attr,ctable,out);
        p=out;
    }
    float *uv=p[VSHCPU_OUT_T0+layer];
    U tint=(layer==3&&(insn==44||insn==48))?~0u:pack(p[3]);
    return (Vert){p[0][0]*.5f,p[0][1]*.5f,p[0][2],uv[0],uv[1],tint,insn?p[0][3]:1.f};
}
static void emit(Vert v){
    if(!nv)first=v;last[nv&3]=v;
    if(nv>=2){
        // Pass pointers into the primitive ring instead of repeatedly
        // spilling three 28-byte vertex arguments to the ARM stack.
        const Vert *a=&last[(nv-2)&3],*b=&last[(nv-1)&3];
        if(prim==5&&nv%3==2)tri(a,b,&v);
        if(prim==6){if(nv&1)tri(b,a,&v);else tri(a,b,&v);}
        if(prim==7||prim==10)tri(&first,b,&v);
        if(prim==8&&nv%4==3){const Vert *t=&last[(nv-3)&3];tri(t,a,b);tri(t,b,&v);}
        if(prim==9&&(nv&1)){const Vert *t=&last[(nv-3)&3];tri(t,a,b);tri(b,a,&v);}
    }
    nv++;submitted++;
}
static U bytes(U fmt){U n=(fmt>>4)&15,type=fmt&15;return !n?0:type==2?n*4:type==6?4:type==0||type==4?n:n*2;}
static void attrib(U i,U fmt,B *p){
    float *v=attr[i];U sz=bytes(fmt),n=(fmt>>4)&15,t=fmt&15;
    if(!sz||n>4)return;
    v[0]=v[1]=v[2]=0;v[3]=1;
    if(t==2){memcpy(v,p,sz);return;}
    if(t==0||t==4){U c=~0u;memcpy(&c,p,sz);unpack(v,t==0?swaprb(c):c);return;}
    if(t==6){U c;memcpy(&c,p,4);v[0]=((I)(c<<21)>>21)/1023.f;v[1]=((I)(c<<10)>>21)/1023.f;v[2]=((I)c>>22)/511.f;return;}
    for(U j=0;j<n;j++){int16_t a;memcpy(&a,p+j*2,2);v[j]=t==1?a/32767.f:a;}
}
static void vertex(void){emit(transform());}
#ifdef OT_A3
typedef struct {U index,fmt,offset,base,step,limit;} VertexSource;
static VertexSource sources[16];
static U num_sources;
// Common interleaved streams. Recheck at each format/offset change;
// non-matching, inline and out-of-range fetches retain the generic path.
// Step-zero data is re-read each time, so writes within a draw are visible.
enum {GENERIC, TERRAIN, OBJECT, RIDER, BUMP, QUAD};
static U packed_kind, packed_limit;
static void packed_layout(void){
    static const U formats[][16]={
        [TERRAIN]={0x2032,0x2032,0x2022,[3 ... 14]=0x42,0x22},
        [OBJECT]={0x4032,0x4012,0x4042},
        [RIDER]={0x4042,0x4042,0x4042,0x4022},
        [BUMP]={0x3032,0x3012,0x3032,0x3012,0x3032,0x3021},
        [QUAD]={0x2042,0x2022}
    };
    packed_kind=GENERIC;
    U kind=num_sources==16?TERRAIN:num_sources==3?OBJECT:num_sources==4?RIDER:
           num_sources==6?BUMP:num_sources==2?QUAD:GENERIC;
    if(!kind)return;
    U next=sources[0].base,limit=~0u;
    for(U j=0;j<num_sources;j++){
        const VertexSource *q=&sources[j];
        if(kind==TERRAIN&&j==3)next=q->base;
        if(q->index!=j||q->fmt!=formats[kind][j]||q->base!=next)return;
        next+=bytes(q->fmt);
        if(next>VRAM)return;
        if(q->limit<limit)limit=q->limit;
    }
    packed_kind=kind;packed_limit=limit;
}
static inline void attr1(float v[4],const B *p){memcpy(v,p,4);v[1]=v[2]=0;v[3]=1;}
static inline void attr2(float v[4],const B *p){memcpy(v,p,8);v[2]=0;v[3]=1;}
static inline void attr3(float v[4],const B *p){memcpy(v,p,12);v[3]=1;}
static inline void packed_fetch(U idx){
    B *p=ram+sources[0].base+idx*sources[0].step;
    switch(packed_kind){
    case TERRAIN:
        attr3(attr[0],p);attr3(attr[1],p+12);attr2(attr[2],p+24);
        memcpy(&attr[3],ram+sources[3].base,12*16+8);
        attr[15][2]=0;attr[15][3]=1;
        break;
    case OBJECT:
        attr3(attr[0],p);attr1(attr[1],p+12);memcpy(attr[2],p+16,16);
        break;
    case RIDER:
        memcpy(&attr[0],p,3*16+8);attr[3][2]=0;attr[3][3]=1;
        break;
    case BUMP:
        attr3(attr[0],p);attr1(attr[1],p+12);attr3(attr[2],p+16);
        attr1(attr[3],p+28);attr3(attr[4],p+32);attrib(5,0x3021,p+44);
        break;
    case QUAD:
        memcpy(attr[0],p,16);attr2(attr[1],p+16);
        break;
    }
}

static void vertex_layout(void){
    stride=num_sources=0;
    for(U i=0;i<16;i++){
        U fmt=REG(0x1760+4*i),n=bytes(fmt);
        if(!n)continue;
        U base=PHYS(REG(0x1720+4*i)),step=fmt>>8,limit=0;
        if(base+n<=VRAM)limit=step?(VRAM-base-n)/step:~0u;
        sources[num_sources++]=(VertexSource){i,fmt,stride,base,step,limit};
        stride+=n;
    }
    packed_layout();
    layout_dirty=0;
}
#endif
static void indexed(U idx,B *in){
#ifdef OT_A3
    if(layout_dirty)vertex_layout();
#endif
    static struct Cache { U batch,idx;Vert v;} cache[1024];
    struct Cache *slot=cache+(idx&1023);
    if(!in&&slot->batch==instances&&slot->idx==idx){
#ifndef VITA
        num_cached++;
#endif
        emit(slot->v);return;
    }
#ifdef OT_A3
    if(!in&&packed_kind&&idx<=packed_limit)packed_fetch(idx);
    else for(U j=0;j<num_sources;j++){
        const VertexSource *q=sources+j;
        if(!in&&(idx>q->limit||q->base+bytes(q->fmt)>VRAM))return;
        attrib(q->index,q->fmt,in?in+q->offset:ram+q->base+idx*q->step);
    }
#else
    U pos=0;
    for(int i=0;i<16;i++){
        U fmt=REG(0x1760+4*i),n=bytes(fmt);
        if(!n)continue;
        Q base=PHYS(REG(0x1720+4*i))+(Q)idx*(fmt>>8);
        if(base+n>VRAM&&!in)return;
        attrib(i,fmt,in?in+pos:ram+base);pos+=n;
    }
    #endif
    Vert v=transform();
    if(!in){slot->batch=instances;slot->idx=idx;slot->v=v;}
    emit(v);
}
static void begin(U id){
#ifdef OT_GXM
    gx_flush();
#endif
    prim=id;nv=cursor=stride=0;
    if(!id)return;
    instances++;

    if((REG(0x1e94)&3)==2){
        if(dirty){
            U start=REG(0x1ea0);
            insn=start<VSHCPU_SLOTS?vshcpu_decode(pcode,start,dec):0;dirty=0;
#if defined(OT_FAST) && !defined(VITA)
            map_shader();
#endif
#ifdef OT_FAST
            program=identify_program();
#endif
        }
    }else{dirty=1;insn=0;}
    regular=0;
    if((insn==22||insn==23)&&dec[0].mac==1&&dec[0].vidx==0&&dec[insn-1].cidx==59&&dec[1].mac==7&&dec[1].vidx==11&&dec[2].vidx==12&&dec[3].vidx==13&&dec[4].vidx==14&&dec[4].out_addr==0){
        if((insn==22&&dec[6].vidx==2&&dec[20].cidx==108)||(insn==23&&dec[6].vidx==1&&dec[9].vidx==3&&dec[21].cidx==96))
            regular=(U)insn;
    }
    // These skinned rider programs sample the normal at T1 and base colour at T3.
    int skin=(insn==44||insn==48)&&((REG(0x1e70)&0xfc00)==0x8400);
    set_texture(skin?3:0);
    memcpy(attr,generic,sizeof(attr));
#ifdef OT_A3
    vertex_layout();
#else
    for(U i=0;i<16;i++)stride+=bytes(REG(0x1760+4*i));
#endif
    if(instances<=8)trace("draw primitive=%u stride=%u VS=%d tex %x %ux%u pos=%x uv=%x",id,stride,insn,tex.fmt,tex.w,tex.h,REG(0x1760),REG(0x1784));
}
/* Device-clock measurements, not flips from an unrelated timer or video decoder. */
static void frame_report(void){
    static Q last;
    static U gap[120],n;
    Q now=microseconds();
    if(!drawn){last=n=0;return;}
    if(last&&now>=last&&now-last<5000000)gap[n++]=(U)(now-last);
    last=now;
    if(n<120)return;
    Q sum=0;U late=0;
    for(U i=0;i<n;i++){
        U x=gap[i],k=i;
        while(k&&gap[k-1]>x){gap[k]=gap[k-1];k--;}
        gap[k]=x;sum+=x;late+=(x>17000);
    }
    if(sum)trace("present 120 frames fps_x100=%u median_us=%u p95_us=%u max_us=%u over17ms=%u",(U)(12000000000ULL/sum),gap[59],gap[113],gap[119],late);
#ifndef VITA
    U extra=0;
    for(U i=1;i<=VSHCPU_SLOTS;i++)extra+=i*histogram[i];
    extra-=nr22*22+nr23*23;
    trace("CPU120 only=%d elapsed_us=%llu xform=%u cached=%u fast22=%u fast23=%u other_isa=%u vsh21=%u vsh26=%u vsh44=%u vsh48=%u",
          profile_only,(unsigned long long)cpu_ticks,num_xform,num_cached,nr22,nr23,extra,histogram[21],histogram[26],histogram[44],histogram[48]);
#ifdef OT_FAST
    trace("compiled shaders %u vertices (%u checked)",accelerated,verified);
    accelerated=verified=0;
#endif
    memset(histogram,0,sizeof histogram);cpu_ticks=0;nr22=nr23=num_cached=num_xform=0;
#endif
    n=0;
}
#ifdef OT_NATIVE
/* A draw's indices are collected and the draw is decided at its end: native, or the old path replayed from the list. */
static void nat_old(void){                                       /* take the old path for the draw so far */
    nat_defer=0;nat_f.old++;begin(nat_prim);nat_put=0;
    if(nat_cur){const NatList *l=nat_cur;nat_cur=NULL;for(U i=0;i<l->ni;i++)indexed(l->ix[i]+l->lo,NULL);return;}
    for(U i=0;i<nat_n;i++)indexed(nat_idx[i],NULL);
}
static U lt_none;
#ifdef NR_BP
static U nr_bp,nr_drop,nr_dropped;
#endif
static void nat_begin(U id){
#ifdef NR_BP
    if(!id&&nr_drop&&nat_defer){nr_drop--;nr_dropped++;nat_defer=0;prim=0;nat_cur=NULL;return;}
#endif
#ifdef NR_OPTS
    if(id)nr_dn++;
#endif
    if(id){if(nat_defer)nat_old();prim=id;nat_prim=id;nat_n=0;nat_cur=NULL;nat_put=0;nat_defer=1;return;}
    if(lt_none){lt_none=0;if(nat_defer){nat_defer=0;prim=0;nat_cur=NULL;return;}}      /* a shadow without an outline */
    if(nat_defer){
        gx_flush();
        if(nat_draw()){nat_defer=0;prim=0;nat_cur=NULL;return;}
        nat_old();
    }
    begin(0);
}
static inline void nat_index(U i){if(nat_n<NAT_INDEX)nat_idx[nat_n++]=i;}
#include "late.inc"
#include "bypass.inc"
#endif
#ifdef OT_CAPTURE
#include "capture.inc"
#endif
static void method(U m,U x){
#ifdef OT_NATIVE
    if(nat_defer&&(m==0x1818||(m>=0x1500&&m<0x1720)||(m>=0x1880&&m<0x1b00)))nat_old();
#endif
    if(REG(m)!=x){REG(m)=x;nat_dirt|=nat_cls[(m>>2)&2047];}
    cmd++;
#ifdef OT_A3
    if(m>=0x1720&&m<0x17a0)layout_dirty=1;
#endif
    switch(m){
    case 0x210:{
        if(seen&&offset!=x){
#ifdef OT_GXM
#ifdef OT_FRAME_PROBE
            otfp.inside_game=drawn!=0;
#ifdef OT_MEDIA_LAB
            if(atomic_load(&movie_owns_screen)) otfp.inside_game=0;
#endif
#endif
            gx_present();
#ifdef OT_CAPTURE
            cap_flip(x);
#endif
#ifdef OT_FRAME_PROBE
            otfp_frame(frames+1,cmd,submitted,triangles,drawn);
#endif
#else
            if(drawn)present_rgb(color,WIDTH,HEIGHT);
#endif
#ifndef VITA
            extern void capture(U,const U*,U,U);
            if(profile_only==0&&drawn&&(frames==4||frames%75==0))capture(frames,color,WIDTH,HEIGHT);
#endif
            frame_report();
            if(++frames<10||frames%90==0){
                U nz=0,hash=0;
                for(U i=0;i<SURFACE;i+=16){hash=hash*33+color[i];nz+=!!(color[i]&0xffffff);}
                trace("surface flip=%u commands=%u batches=%u vertices=%u tris=%u visible=%u lit=%u hash=%08x malformed=%u",frames,cmd,instances,submitted,triangles,drawn,nz,hash,errors);
            }
            drawn=triangles=submitted=0;
        }
#ifdef OT_NATIVE
        if(x!=nat_surf[0]){nat_surf[1]=nat_surf[0];nat_surf[0]=x;nat_dirt|=D_TEX;}
#endif
        seen=1;offset=x;break;}
    case 0x1d94:
#ifdef OT_GXM
        if(x&0xf0){
            U h=REG(0x1d98),v=REG(0x1d9c);                  /* inclusive first | last<<16; never written means everything */
            if(!h||!v||(!(h&0xffff)&&(h>>16)>=639&&!(v&0xffff)&&(v>>16)>=479)){clear_px=swaprb(REG(0x1d90));clear_part=0;}
            else{if(!clear_part)clear_px=0;clear_part=1;clear_h=h;clear_v=v;clear_pc=swaprb(REG(0x1d90));}
        }
#else
        if(x&0xf0){U v=swaprb(REG(0x1d90));for(U i=0;i<SURFACE;i++)color[i]=v;}
        if(x&1)for(U i=0;i<SURFACE;i++)depth[i]=1e30f;
#endif
        break;
    case 0x1d70:{   /* a fence of the D3D library: everything before it has been taken over (vertices and textures are copied at the draw), so say so now, not after the batch */
        const U c=0x174b30;if(R(0x1776c0)!=c)break;
        U get=R(c+0x3f0),fifo=R(c+0x2304);__sync_synchronize();
        if(get&&(get&0x7fffffffu)<=0x3fffffc)R(get)=x;
        if(fifo==0xfd800000)R(fifo+0x44)=R(c+16)+(parse_at-PHYS(R(c+16)));
        break;}
    case 0x100:
        if(x>>16==0x5744)wide_next=x&1;                        /* marker of wide.inc */
#ifdef OT_NATIVE
        else if(x>>16==0x534A)ot_shadow_wait_job(x&0xffff);    /* shadow_job.inc: from here on the vertices of this job are read */
        else if(x>>16==0x534C)late_draw(x&0xffff);             /* d3d_native.py: the outline list of this job */
#endif
        break;
    case 0x1e9c:loadp=x;break;
    case 0x1ea0:dirty=1;break;
    case 0x1ea4:loadc=x;break;
    case 0x17fc:
#ifdef OT_NATIVE
        if(nat_on){nat_begin(x);break;}
#endif
        begin(x);break;
#ifdef OT_NATIVE
    case 0x1800:if(nat_defer){nat_index(x&65535);nat_index(x>>16);}else if(prim){indexed(x&65535,NULL);indexed(x>>16,NULL);}break;
    case 0x1808:if(nat_defer)nat_index(x);else if(prim)indexed(x,NULL);break;
    case 0x1810:if(nat_defer)for(U i=0;i<=(x>>24);i++)nat_index((x&0xffffff)+i);else if(prim)for(U i=0;i<=(x>>24);i++)indexed((x&0xffffff)+i,NULL);break;
#else
    case 0x1800:if(prim){indexed(x&65535,NULL);indexed(x>>16,NULL);}break;
    case 0x1808:if(prim)indexed(x,NULL);break;
    case 0x1810:if(prim)for(U i=0;i<=(x>>24);i++)indexed((x&0xffffff)+i,NULL);break;
#endif
    case 0x1804:if(nat_defer&&!nat_n){                        /* id << 12 | number */
        const NatList *l=&ot_lists[x&(LIST_N-1)];
        if(l->ready==x)nat_cur=l;else{static U told;if(told++<20)trace("index list %x is not there (%x), draw left out",x,l->ready);}}break;
    case 0x180c:nat_put=(x&(LIST_N-1))+1;nat_putid=x;break;
    case 0x1814:nat_list_reset();break;
    case 0x1818:
#ifdef OT_A3
    if(layout_dirty)vertex_layout();
#endif
    if(prim&&stride&&stride<=sizeof(words)){
        if(cursor<sizeof(words)/4)words[cursor++]=x;
        if(4*cursor>=stride){indexed(0,(B*)words);cursor=0;}
        }break;
    case 0x17d0:{
        U dest=x&0xffffff;
        if(dest>=0x214000&&dest<=0x3fffff0){R(dest+8)=0;R(dest+12)=0;}
        break;}
    default:
        if(m>=0xa20&&m<0xa30)SETF(ctable[59][(m>>2)&3],x);
        else if(m>=0xaf0&&m<0xb00)SETF(ctable[58][(m>>2)&3],x);
        else if(m>=0x440&&m<0x480)SETF(ctable[4+(m-0x440)/16][(m>>2)&3],x);
        else if(m>=0x680&&m<0x6c0)SETF(ctable[(m-0x680)/16][(m>>2)&3],x);
        else if(m>=0x480&&m<0x680){U i=(m-0x480)&255;SETF(ctable[(m<0x580?8:12)+(i/64)*8+((i&63)/16)][(m>>2)&3],x);}
        else if(m>=0xb00&&m<0xb80){U k=(m>>2)&3;if(loadp<VSHCPU_SLOTS){
#ifdef OT_NATIVE
            if(pcode[loadp][k]!=x)nat_gen++;
#endif
            pcode[loadp][k]=x;}if(k==3)loadp++;dirty=1;}
        else if(m>=0xb80&&m<0xc00){U k=(m>>2)&3;if(loadc<VSHCPU_CONSTANTS)SETF(ctable[loadc][k],x);if(k==3)loadc++;}
        else if(m>=0x1a00&&m<0x1b00){U i=(m-0x1a00)/16,k=(m>>2)&3;attr[i][k]=ieee(x);SETF(generic[i][k],x);if(!i&&k==3&&prim)vertex();}
        else if(m>=0x1880&&m<0x1900){U i=(m-0x1880)/8,k=(m>>2)&1;nat_dirt|=D_VU;generic[i][k]=ieee(x);generic[i][2]=0;generic[i][3]=1;memcpy(attr[i],generic[i],16);if(!i&&k&&prim)vertex();}
        else if(m>=0x1940&&m<0x1980){nat_dirt|=D_VU;unpack(generic[(m-0x1940)/4],x);}
        else if(m>=0x1900&&m<0x1940){nat_dirt|=D_VU;float *v=generic[(m-0x1900)/4];v[0]=(int16_t)x;v[1]=(int16_t)(x>>16);v[2]=0;v[3]=1;}
        else if(m>=0x1980&&m<0x1a00){nat_dirt|=D_VU;float *v=generic[(m-0x1980)/8]+((m>>1)&2);v[0]=((int16_t)x*2.f+1.f)/65535.f;v[1]=((int16_t)(x>>16)*2.f+1.f)/65535.f;}
        else if(m>=0x1500&&m<=0x1508){attr[0][(m-0x1500)/4]=ieee(x);if(m==0x1508&&prim)vertex();}
        else if(m>=0x1518&&m<=0x1524){attr[0][(m-0x1518)/4]=ieee(x);if(m==0x1524&&prim)vertex();}
    }
}
#include "bulk65.inc"
static U parse(U pos,U end){
    while(pos+4<=end){
        parse_at=pos;
        U h=R(pos),n=(h>>18)&2047,op=h&0xe0030003;
        if((h&3)==1||(h&0xe0000003)==0x20000000)return end;
        if(op!=0&&op!=0x40000000){errors++;pos+=4;continue;}
        if(pos+4+4*n>end)break;
#ifdef OT_CAPTURE
        if(cap_on==1)cap_on=2;                                       /* from the command after the flip on */
        cap_words(pos,1+n);
#endif
        pos+=4;
        U m=h&0x1ffc;
#ifdef OT_NATIVE
        if(T65(1)){__builtin_prefetch(ram+pos+96);__builtin_prefetch(ram+pos+160);if(op==0&&m>=0xb00&&!(h&0xe000)&&(m<0xb80||m>=0x1a10)&&bulk(m,(const U*)(ram+pos),n)){cmd+=n;pos+=4*n;continue;}}
        if(nat_defer&&op&&m==0x1800&&!(h&0xe000)&&nat_n+2*n<=NAT_INDEX){     /* a block of 16-bit index pairs */
            if(!nat_n)nat_block=pos;
            const uint16_t *s=(const uint16_t*)(ram+pos);U i=0,c=2*n;
            for(;i+8<=c;i+=8){uint16x8_t v=vld1q_u16(s+i);vst1q_u32(nat_idx+nat_n+i,vmovl_u16(vget_low_u16(v)));vst1q_u32(nat_idx+nat_n+i+4,vmovl_u16(vget_high_u16(v)));}
            for(;i<c;i++)nat_idx[nat_n+i]=s[i];
            nat_n+=c;cmd+=n;pos+=4*n;continue;
        }
        if((h&0xe003ffff)==0x40000100&&n>4&&R(pos)>>16==0x4250){cmd+=n;
#ifdef NR_BP                                                     /* replay: a stream with records and commands; 1: the records are drawn and the draws they stand for are left out */
            if(nr_bp){bp_run((const U*)(ram+pos),n);nr_drop+=bp_count((const U*)(ram+pos),n);}
#else
            bp_run((const U*)(ram+pos),n);
#endif
            pos+=4*n;continue;}
        if(op==0&&m>=0xb80&&m+4*n<=0xc00&&!(m&15)&&!(n&3)&&!(h&0xe000)&&loadc+n/4<=VSHCPU_CONSTANTS){   /* shader constants */
            if(nat_opt&O_STATE)nat_constants(ctable[loadc],(const U*)(ram+pos),n/4);
            else{memcpy(ctable[loadc],ram+pos,4*n);memcpy(&REG(m),ram+pos,4*n);nat_dirt|=D_VU;}
            loadc+=n/4;cmd+=n;pos+=4*n;continue;
        }
        if((nat_opt&O_STATE)&&!(h&0xe000)){          /* plain registers are only stored; what a changed one belongs to is marked */
            const U *w=(const U*)(ram+pos);const U step=op?0:4;
            for(U i=0;i<n;i++,m+=step){
                const U q=(m>>2)&2047,x=w[i],c=nat_cls[q];
                if(c&D_CALL){parse_at=pos+4*i;method(m,x);continue;}
                cmd++;if(reg[q]!=x){reg[q]=x;nat_dirt|=c;if(c&D_VA)layout_dirty=1;}
            }
            pos+=4*n;continue;
        }
#endif
        for(U i=0;i<n;i++,pos+=4){
            if((h&0xe000)==0)method(m,R(pos));
            if(!op)m+=4;
        }
    }
    return pos;
}
void gpu_submit(U c,U wp){
#ifdef OT_FRAME_PROBE
#ifdef OT_MEDIA_LAB
    if(atomic_load(&movie_owns_screen)) otfp_reset();
#endif
    otfp_tick();
#endif

#ifdef OT_MEDIA_LAB
    gx_pump_native();
#endif
#ifdef OT_GXM
    gx_pump_movie();
#endif
    static U previous,lastbase;
    U base=PHYS(R(c+16)),end=PHYS(R(c+20)),p=PHYS(wp);
    if(base<0x214000||end<=base||end>VRAM||p<base||p>end||((p|base|end)&3)||end-base>0x400000)return;
    if(base!=lastbase){previous=lastbase=base;trace("pushbuffer base=%x end=%x",base,end);}
    if(p==previous)return;
#ifndef VITA
    if(profile_only<0)profile_only=getenv("OT_FRONT_ONLY")!=NULL;
    Q cpu_before=microseconds();
#endif
#ifdef OT_GXM
    Q before=microseconds();
#ifdef OT_FRAME_PROBE
    otfp_start(before);
#endif

#endif
    if(p<previous){parse(previous,end);previous=base;}
    previous=parse(previous,p);
#ifndef VITA
    cpu_ticks+=microseconds()-cpu_before;
#endif
#ifdef OT_GXM
    Q after=microseconds();
    pump_time+=after-before;
#ifdef OT_FRAME_PROBE
    otfp_close(after);
#endif
#endif
}
#ifdef OT_STALL_LOG
void ot_draw_state(U *s){s[0]=serial;s[1]=in_scene;s[2]=parse_at;s[3]=R(0x174b30+0x1c);s[4]=R(0x174b30);s[5]=REG(0x17fc);s[6]=gx_half;s[7]=atomic_load(&movie_owns_screen);}
#endif
