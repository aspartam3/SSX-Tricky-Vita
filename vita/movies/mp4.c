/* Bounded MP4 sample reader for the owner's existing AVC + AAC intro sidecars.
 * No fragmented MP4, encrypted tracks, arbitrary paths, or B-frame reordering.
 * Container limits are intentionally narrower than the general MP4 specification. */
#include "mp4.h"
#include <stdlib.h>
#include <string.h>
#define FOUR(a,b,c,d) (((uint32_t)(a)<<24)|((uint32_t)(b)<<16)|((uint32_t)(c)<<8)|(d))
#define MAX_FILE (512u<<20)
#define MAX_MOOV (1u<<20)
#define MAX_SAMPLES 32768u   /* 280 s of sound: 13,100 */
#define MAX_AVC (1u<<20)
#define MAX_AAC 1529u /* Vita AAC hardware's 1536-byte ES buffer less seven-byte ADTS header. */
typedef struct {const uint8_t *p;size_t n;uint32_t tag;} Box;
static uint32_t b16(const uint8_t *p){return ((uint32_t)p[0]<<8)|p[1];}
static uint32_t b32(const uint8_t *p){return ((uint32_t)p[0]<<24)|(b16(p+1)<<8)|p[3];}
static uint64_t b64(const uint8_t *p){return ((uint64_t)b32(p)<<32)|b32(p+4);}
static int read_at(FILE *f,uint64_t pos,void *p,size_t n){
    return pos<=MAX_FILE&&n<=MAX_FILE-pos&&!fseek(f,(long)pos,SEEK_SET)&&fread(p,1,n,f)==n;
}
static int next(Box *remaining,Box *out){
    if(remaining->n<8)return 0;
    const uint8_t *p=remaining->p;
    uint64_t sz=b32(p);size_t header=8;
    if(sz==1){if(remaining->n<16)return 0;sz=b64(p+8);header=16;}
    if(sz==0)sz=remaining->n;
    if(sz<header || sz>remaining->n)return 0;
    *out=(Box){p+header,(size_t)sz-header,b32(p+4)};
    remaining->p+=sz;remaining->n-=sz;
    return 1;
}
static int find(Box b,uint32_t tag,Box *out){
    Box c;
    while(next(&b,&c))if(c.tag==tag){*out=c;return 1;}
    return 0;
}
static int lint(Box b){
    Box c;
    while(b.n)if(!next(&b,&c))return 0;
    return 1;
}
static int list(Box b,size_t start,size_t stride,uint32_t n){
    return n&&n<=MAX_SAMPLES&&b.n>=start&&n<=(b.n-start)/stride;
}
static int avcc(Box d,OtMp4Track *t){
    if(d.n<8||d.p[0]!=1)return 0;
    t->nal_len=(d.p[4]&3)+1;
    if(t->nal_len==3)return 0;
    size_t at=5;
    uint8_t out[1024];size_t k=0;
    unsigned n=d.p[at++]&31;
    for(unsigned group=0;group<2;group++){
        if(group){if(at>=d.n)return 0;n=d.p[at++];}
        if(!n)return 0;
        for(unsigned i=0;i<n;i++){
            if(d.n-at<2)return 0;
            size_t len=b16(d.p+at);at+=2;
            if(!len||len>d.n-at||len+4>sizeof out-k||((d.p[at]&31)!=(group?8u:7u)))return 0;
            memcpy(out+k,"\0\0\0\1",4);k+=4;
            memcpy(out+k,d.p+at,len);k+=len;at+=len;
        }
    }
    if(k){memcpy(t->config,out,k);t->config_len=k;}
    return k!=0;
}
static int descriptor(Box *d,uint8_t *tag,Box *child){
    if(d->n<2)return 0;
    const uint8_t *p=d->p;unsigned i=1,sz=0;
    *tag=p[0];
    while(i<5 && i<d->n){
        uint8_t b=p[i++];
        sz=(sz<<7)|(b&127u);
        if(!(b&128u)){
            if(sz>d->n-i)return 0;
            *child=(Box){p+i,sz,0};
            d->p+=i+sz;d->n-=i+sz;
            return 1;
        }
    }
    return 0;
}
static int asc(Box esds,OtMp4Track *t){
    if(esds.n<5||b32(esds.p)!=0)return 0;
    Box scan={esds.p+4,esds.n-4,0};uint8_t tag;
    Box es,conf,bytes;
    if(!descriptor(&scan,&tag,&es)||tag!=3||es.n<3)return 0;
    unsigned flags=es.p[2];size_t at=3;
    if(flags&128)at+=2;
    if(flags&64){if(at>=es.n)return 0;at+=1+es.p[at];}
    if(flags&32)at+=2;
    if(at>es.n)return 0;
    es.p+=at;es.n-=at;
    if(!descriptor(&es,&tag,&conf)||tag!=4||conf.n<13||conf.p[0]!=0x40)return 0;
    conf.p+=13;conf.n-=13;
    if(!descriptor(&conf,&tag,&bytes)||tag!=5||bytes.n<2||bytes.n>sizeof t->config)return 0;
    uint32_t q=b16(bytes.p);
    if((q>>11)!=2u||((q>>7)&15u)!=3u||((q>>3)&15u)!=2u)return 0; // LC 48 kHz stereo
    memcpy(t->config,bytes.p,bytes.n);t->config_len=bytes.n;
    return 1;
}
static int media_origin(Box trak,uint32_t movie_scale,uint32_t track_scale,int64_t *pts){
    Box edts,ed;
    *pts=0;
    if(!find(trak,FOUR('e','d','t','s'),&edts))return 1;
    if(!find(edts,FOUR('e','l','s','t'),&ed)||ed.n<20)return 0;
    const uint8_t *p=ed.p;
    unsigned ver=p[0], n=b32(p+4), stride=ver?20:12;
    if(ver>1 || (b32(p)&0xffffff) || !n || n>2 || ed.n!=8+stride*n)return 0;
    uint64_t lead=0;
    int64_t media=0;
    for(unsigned i=0;i<n;i++){
        const uint8_t *row=p+8+i*stride;
        uint64_t duration=ver?b64(row):b32(row);
        media=ver?(int64_t)b64(row+8):(int32_t)b32(row+4);
        if(b32(row+stride-4)!=0x00010000||!duration||duration>(uint64_t)600u*movie_scale)return 0;
        if(media==-1){if(i!=0||n!=2||duration>2u*movie_scale)return 0;lead=duration;}
        else if(i!=n-1||media<0||media>0x7fffffff)return 0;
    }
    if(media<0)return 0;
    *pts=media-(int64_t)((lead*track_scale+movie_scale/2)/movie_scale);
    return 1;
}
static int track(Box trak,uint32_t mdat_start,uint32_t mdat_end,uint32_t movie_scale,OtMp4 *out){
    Box mdia,hdlr,mdhd,minf,stbl,sd,sz,sc,co,ts,ct;
    if(!find(trak,FOUR('m','d','i','a'),&mdia)||!find(mdia,FOUR('h','d','l','r'),&hdlr)||hdlr.n<12)return 0;
    uint32_t type=b32(hdlr.p+8);
    int video=type==FOUR('v','i','d','e');
    if(!video&&type!=FOUR('s','o','u','n'))return 1;
    OtMp4Track *t=video?&out->video:&out->audio;
    if(t->sample)return 0;
    if(!find(mdia,FOUR('m','d','h','d'),&mdhd)||mdhd.n<24)return 0;
    if(mdhd.p[0]>1 || (mdhd.p[0]==1&&mdhd.n<36))return 0;
    t->timescale=b32(mdhd.p+(mdhd.p[0]?20:12));
    if(t->timescale<1000 || t->timescale>192000)return 0;
    if(!find(mdia,FOUR('m','i','n','f'),&minf)||!find(minf,FOUR('s','t','b','l'),&stbl)||
       !find(stbl,FOUR('s','t','s','d'),&sd)||!find(stbl,FOUR('s','t','s','z'),&sz)||
       !find(stbl,FOUR('s','t','s','c'),&sc)||!find(stbl,FOUR('s','t','t','s'),&ts))return 0;
    unsigned stride=4;
    if(!find(stbl,FOUR('s','t','c','o'),&co)){
        if(!find(stbl,FOUR('c','o','6','4'),&co))return 0;
        stride=8;
    }
    if(sd.n<16||b32(sd.p)||b32(sd.p+4)!=1||sz.n<12||sc.n<8||co.n<8||ts.n<8||
       b32(sz.p)||b32(sc.p)||b32(co.p)||b32(ts.p))return 0;
    if(find(stbl,FOUR('c','t','t','s'),&ct)){
        if(ct.n<8||b32(ct.p)||!list(ct,8,8,b32(ct.p+4)))return 0;
        for(uint32_t i=0;i<b32(ct.p+4);i++)if(b32(ct.p+12+8*i))return 0;
    }
    Box entries={sd.p+8,sd.n-8,0},e,children,cfg;
    if(!next(&entries,&e)||entries.n)return 0;
    if(video){
        if(e.tag!=FOUR('a','v','c','1')||e.n<78)return 0;
        t->width=b16(e.p+24);t->height=b16(e.p+26);
        if(t->width!=576||t->height!=432)return 0;
        children=(Box){e.p+78,e.n-78,0};
        if(!lint(children)||!find(children,FOUR('a','v','c','C'),&cfg)||!avcc(cfg,t))return 0;
    }else{
        if(e.tag!=FOUR('m','p','4','a')||e.n<28||b16(e.p+8)!=0)return 0;
        t->channels=b16(e.p+16);t->rate=b32(e.p+24)>>16;
        if(t->channels!=2||t->rate!=48000||t->timescale!=t->rate)return 0;
        children=(Box){e.p+28,e.n-28,0};
        if(!lint(children)||!find(children,FOUR('e','s','d','s'),&cfg)||!asc(cfg,t))return 0;
    }
    uint32_t fixed=b32(sz.p+4),cnt=b32(sz.p+8),runs=b32(sc.p+4),chunks=b32(co.p+4),timing=b32(ts.p+4);
    if(!cnt||cnt>MAX_SAMPLES||(!fixed&&!list(sz,12,4,cnt))||
       !list(sc,8,12,runs)||!list(co,8,stride,chunks)||!list(ts,8,8,timing))return 0;
    for(uint32_t i=0,last=0;i<runs;i++){
        const uint8_t *p=sc.p+8+12*i;
        uint32_t first=b32(p);
        if((!i&&first!=1)||first<=last||first>chunks||!b32(p+4)||b32(p+8)!=1)return 0;
        last=first;
    }
    t->sample=calloc(cnt,sizeof *t->sample);
    if(!t->sample)return 0;
    t->count=cnt;
    uint32_t si=0,ri=0;
    uint64_t prev=0;
    for(uint32_t ch=1;ch<=chunks;ch++){
        if(ri+1<runs&&ch==b32(sc.p+8+12*(ri+1)))ri++;
        uint32_t per=b32(sc.p+12+12*ri);
        const uint8_t *ptr=co.p+8+stride*(ch-1);
        uint64_t off=stride==8?b64(ptr):b32(ptr);
        if(per>cnt-si||off<mdat_start||off>mdat_end||off<prev)return 0;
        for(uint32_t j=0;j<per;j++,si++){
            uint32_t n=fixed?fixed:b32(sz.p+12+4*si);
            if(!n||n>(video?MAX_AVC:MAX_AAC)||n>mdat_end-off)return 0;
            t->sample[si].offset=(uint32_t)off;t->sample[si].n=n;
            if(n>t->max_sample)t->max_sample=n;
            off+=n;
        }
        prev=off;
    }
    if(si!=cnt)return 0;
    int64_t edit;
    if(!media_origin(trak,movie_scale,t->timescale,&edit))return 0;
    int64_t pts=-edit;
    si=0;
    for(uint32_t i=0;i<timing;i++){
        uint32_t n=b32(ts.p+8+8*i),step=b32(ts.p+12+8*i);
        if(!n||n>cnt-si||!step||step>t->timescale)return 0;
        for(uint32_t j=0;j<n;j++,si++){
            t->sample[si].pts=pts;t->sample[si].duration=step;pts+=step;
        }
    }
    return si==cnt;
}
void ot_mp4_close(OtMp4 *m){free(m->video.sample);free(m->audio.sample);*m=(OtMp4){0};}
int ot_mp4_open(FILE *f,OtMp4 *m){
    *m=(OtMp4){0};
    if(fseek(f,0,SEEK_END))return 0;
    long end=ftell(f);
    if(end<24||(uint64_t)end>MAX_FILE)return 0;
    uint64_t at=0,moff=0,msz=0;uint32_t md0=0,md1=0;
    while(at<(uint64_t)end){
        uint8_t b[16];
        if((uint64_t)end-at<8||!read_at(f,at,b,8))return 0;
        uint32_t tag=b32(b+4),header=8;
        uint64_t sz=b32(b);
        if(sz==1){if((uint64_t)end-at<16||!read_at(f,at+8,b+8,8))return 0;
            sz=b64(b+8);header=16;}
        if(!sz)sz=(uint64_t)end-at;
        if(sz<header || sz>(uint64_t)end-at)return 0;
        if(tag==FOUR('m','o','o','v')){
            if(msz||sz-header<8||sz-header>MAX_MOOV)return 0;
            moff=at+header;msz=sz-header;
        }else if(tag==FOUR('m','d','a','t')){
            if(md0||sz==header)return 0;
            md0=(uint32_t)(at+header);md1=(uint32_t)(at+sz);
        }
        at+=sz;
    }
    if(!msz||!md0)return 0;
    uint8_t *moov=malloc((size_t)msz);
    if(!moov)return 0;
    int ok=read_at(f,moff,moov,(size_t)msz);
    Box parent={moov,(size_t)msz,0},b,header;
    uint32_t movie_scale=0;
    if(ok&&find(parent,FOUR('m','v','h','d'),&header)&&header.n>=24&&header.p[0]<=1){
        if(header.p[0]==0||header.n>=36)movie_scale=b32(header.p+(header.p[0]?20:12));
    }
    if(movie_scale<1000||movie_scale>1000000)ok=0;
    while(ok&&parent.n){
        ok=next(&parent,&b);
        if(ok&&b.tag==FOUR('t','r','a','k'))ok=track(b,md0,md1,movie_scale,m);
    }
    free(moov);
    ok=ok&&m->audio.count&&m->video.count;
    if(!ok)ot_mp4_close(m);
    return ok;
}
int ot_mp4_read(FILE *f,const OtMp4Sample *s,uint8_t *b,size_t max){
    return s->n<=max&&read_at(f,s->offset,b,s->n);
}
size_t ot_mp4_annexb(const OtMp4Track *t,const uint8_t *in,size_t n,uint8_t *out,size_t max){
    unsigned w=t->nal_len,idr=0;size_t at=0,p=0,k=0;
    if(!w||w>4||w==3||!n)return 0;
    for(unsigned pass=0;pass<2;pass++){
        at=0;
        if(pass&&idr) {
            if(t->config_len>max)return 0;
            memcpy(out,t->config,t->config_len);p=t->config_len;
        }
        while(at<n){
            uint32_t len=0;
            if(n-at<w)return 0;
            for(unsigned i=0;i<w;i++)len=(len<<8)|in[at++];
            if(!len||len>n-at||in[at]&128u)return 0;
            if(!pass){idr|=(in[at]&31u)==5u;k+=4+len;}
            else {
                if(4u+len>max-p)return 0;
                memcpy(out+p,"\0\0\0\1",4);p+=4;
                memcpy(out+p,in+at,len);p+=len;
            }
            at+=len;
        }
        if(!pass&&(k>max||(idr&&t->config_len>max-k)))return 0;
    }
    return p;
}
size_t ot_mp4_adts(const OtMp4Track *t,const uint8_t *in,size_t n,uint8_t *out,size_t max){
    if(t->channels!=2||t->rate!=48000||!n||n>MAX_AAC||n+7>max)return 0;
    unsigned len=(unsigned)(n+7);
    out[0]=0xff;out[1]=0xf1;out[2]=0x4c;
    out[3]=(uint8_t)(0x80u|(len>>11));out[4]=(uint8_t)(len>>3);
    out[5]=(uint8_t)((len<<5)|31u);out[6]=0xfc;
    memcpy(out+7,in,n);
    return len;
}
