/* Private bounded playback path for the two local intro sidecars. No firmware
 * acquisition, asset packaging, resolution change, custom skip, or game edits. */
#include "runtime.h"
#include "mp4.h"
#include "direct_movie.h"
#include <arm_neon.h>
#include <malloc.h>
#include <stdatomic.h>
#include <psp2/videodec.h>
#include <psp2/audiodec.h>
#include <psp2/audioout.h>
#include <psp2/sysmodule.h>
#include <psp2/kernel/processmgr.h>
#define AVC SCE_VIDEODEC_TYPE_HW_AVCDEC
#define AAC SCE_AUDIODEC_TYPE_AAC
#define MB (1024u*1024u)
#define PCM_FRAMES 1024u
#define PCM_BYTES (PCM_FRAMES*2u*sizeof(int16_t))
#define PCM_STORAGE 16384u
#define ES_STORAGE 4096u
#define MAX_VIDEO_W 576u
#define MAX_VIDEO_H 432u
#define VIDEO_BYTES (MAX_VIDEO_W*MAX_VIDEO_H)
typedef struct { SceUID id; uint32_t size; void *ptr; } MediaBlock;
typedef struct {
    FILE *file;
    const OtMp4Track *track;
    MediaBlock work,es,frame;
    SceAvcdecCtrl dec;
    uint8_t *packet,*nv12;
    unsigned lib,init,index,frames_present,frames_decode,frames_dropped,drains;
    Q first_us,last_us,worst_api_us;
} OtDirectVideo;
typedef struct {
    FILE *file;
    const OtMp4Track *track;
    SceAudiodecCtrl dec;
    SceAudiodecInfo info;
    uint8_t *packet,*es,*pcm[3];
    unsigned lib,init,adts,index,port_count,errors,prepared,late,skipped;
    int port;
    Q epoch,worst_gap,worst_api_us;
    atomic_int running;
    pthread_t worker;
    unsigned started;
} OtDirectAudio;
typedef struct {
    OtMp4 mp4;
    OtDirectVideo video;
    OtDirectAudio audio;
    int module;
    Q epoch,until;
    const OtDirectCallbacks *cb;
} OtDirectSession;
static Q sample_time(const OtMp4Track *t,uint64_t pts){
    return (pts*1000000u+t->timescale/2)/t->timescale;
}
static int block_open(MediaBlock *m,const char *name,unsigned n){
    if(!n||n>12u*MB)return 0;
    m->size=(n+MB-1u)&~(MB-1u);
    m->id=sceKernelAllocMemBlock(name,SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW,m->size,NULL);
    int rc=m->id<0?m->id:sceKernelGetMemBlockBase(m->id,&m->ptr);
    if(rc<0)trace("direct intro allocation %s rc=%08x bytes=%u",name,(U)rc,m->size);
    return rc>=0&&m->ptr!=NULL;
}
static void block_close(MediaBlock *m){if(m->id>=0)sceKernelFreeMemBlock(m->id);m->id=-1;m->ptr=NULL;}
static SceVideodecTimeStamp pack_pts(Q q){
    return (SceVideodecTimeStamp){.upper=q>>32,.lower=(uint32_t)q};
}
static void video_close(OtDirectVideo *v){
    if(v->init)sceAvcdecDeleteDecoder(&v->dec);
    if(v->lib)sceVideodecTermLibrary(AVC);
    block_close(&v->frame);block_close(&v->es);block_close(&v->work);
    free(v->packet);free(v->nv12);if(v->file)fclose(v->file);
}
static int video_open(OtDirectVideo *v,const OtMp4Track *t){
    v->track=t;
    if(t->width!=MAX_VIDEO_W||t->height!=MAX_VIDEO_H)return 0;
    SceVideodecQueryInitInfoHwAvcdec init={.size=sizeof init,.horizontal=t->width,.vertical=t->height,.numOfRefFrames=4,.numOfStreams=1};
    SceAvcdecQueryDecoderInfo query={.horizontal=t->width,.vertical=t->height,.numOfRefFrames=4};
    SceAvcdecDecoderInfo mem={0};
    int rc=sceVideodecInitLibrary(AVC,&init);
    if(rc<0){trace("direct intro video init=%08x",(U)rc);return 0;}
    v->lib=1;
    rc=sceAvcdecQueryDecoderMemSize(AVC,&query,&mem);
    if(rc<0){trace("direct intro video query=%08x",(U)rc);return 0;}
    if(!block_open(&v->work,"OT intro AVC",mem.frameMemSize)||
       !block_open(&v->es,"OT intro bitstream",MB)||
       !block_open(&v->frame,"OT intro picture",VIDEO_BYTES*3/2))return 0;
    v->packet=malloc(t->max_sample);v->nv12=memalign(64,VIDEO_BYTES*3/2);
    if(!v->packet||!v->nv12)return 0;
    v->dec.frameBuf=(SceAvcdecBuf){.pBuf=v->work.ptr,.size=v->work.size};
    rc=sceAvcdecCreateDecoder(AVC,&v->dec,&query);
    if(rc<0){trace("direct intro video create=%08x",(U)rc);return 0;}
    v->init=1;return 1;
}
static void interleave_picture(uint8_t *out,const uint8_t *in){
    memcpy(out,in,VIDEO_BYTES);
    const uint8_t *u=in+VIDEO_BYTES,*v=u+VIDEO_BYTES/4;
    uint8_t *uv=out+VIDEO_BYTES;
    for(unsigned i=0;i<VIDEO_BYTES/4;i+=16){
        uint8x16x2_t color={.val={vld1q_u8(u+i),vld1q_u8(v+i)}};
        vst2q_u8(uv+2*i,color);
    }
}
/* 1 = picture in the slot, 0 = end, -1 = error. On these streams decode and
 * presentation order are equal (validated bounded MP4 reader rejects CTTS). */
static int next_video(OtDirectVideo *v){
    const OtMp4Track *t=v->track;
    if(v->frames_decode==t->count)return 0;
    unsigned retries=0,spins=0;
    while(++spins<16){
        SceAvcdecAu au={0};
        int flush=v->index==t->count;
        if(flush){if(++v->drains>16)return 0;}
        else {
            const OtMp4Sample *s=t->sample+v->index;
            if(s->pts<0||!ot_mp4_read(v->file,s,v->packet,t->max_sample))return -1;
            size_t n=ot_mp4_annexb(t,v->packet,s->n,v->es.ptr,v->es.size);
            if(!n)return -1;
            au.pts=au.dts=pack_pts(((Q)s->pts*90000u+t->timescale/2)/t->timescale);
            au.es=(SceAvcdecBuf){.pBuf=v->es.ptr,.size=n};
        }
        SceAvcdecPicture p={.size=sizeof p};
        p.frame.pixelType=SCE_AVCDEC_PIXELFORMAT_YUV420_RASTER;
        p.frame.framePitch=t->width;
        p.frame.frameWidth=t->width;p.frame.frameHeight=t->height;p.frame.pPicture[0]=v->frame.ptr;
        SceAvcdecPicture *view=&p;
        SceAvcdecArrayPicture dst={.numOfElm=1,.pPicture=&view};
        Q now=microseconds();
        int rc=flush?sceAvcdecDecodeStop(&v->dec,&dst):sceAvcdecDecode(&v->dec,&au,&dst);
        Q elapsed=microseconds()-now;if(elapsed>v->worst_api_us)v->worst_api_us=elapsed;
        if(rc<0){
            if((U)rc!=SCE_AVCDEC_ERROR_ES_BUFFER_FULL||dst.numOfOutput!=1||++retries>3){
                trace("direct intro video decode packet=%u rc=%08x out=%u",v->index,(U)rc,dst.numOfOutput);
                return -1;
            }
        }else if(!flush)v->index++;
        if(dst.numOfOutput>1)return -1;
        if(!dst.numOfOutput){if(flush)return 0;continue;}
        if(v->frames_decode>=t->count||
           (p.frame.horizontalSize && p.frame.horizontalSize!=t->width)||
           (p.frame.verticalSize && p.frame.verticalSize!=t->height))return -1;
        // Vita3K's exact raster output is planar Y/U/V. Convert to the existing
        // NV12 presenter explicitly; no assumption about PACKED_RASTER ABI.
        interleave_picture(v->nv12,v->frame.ptr);
        v->frames_decode++;
        return 1;
    }
    return -1;
}
static void audio_decoder_close(OtDirectAudio *a){
    if(a->init)sceAudiodecDeleteDecoder(&a->dec);
    if(a->lib)sceAudiodecTermLibrary(AAC);
    a->init=a->lib=0;
}
static int audio_decoder_open(OtDirectAudio *a,unsigned adts){
    SceAudiodecInitParam init={.aac={.size=sizeof(SceAudiodecInitStreamParam),.totalStreams=1}};
    a->info=(SceAudiodecInfo){.aac={.size=sizeof(SceAudiodecInfoAac),.isAdts=adts,.ch=2,.samplingRate=48000,.isSbr=0}};
    a->dec=(SceAudiodecCtrl){.size=sizeof a->dec,.pEs=a->es,.pPcm=a->pcm[0],.wordLength=16,.pInfo=&a->info};
    if(sceAudiodecInitLibrary(AAC,&init)<0)return 0;
    a->lib=1;
    if(sceAudiodecCreateDecoder(&a->dec,AAC)<0)return 0;
    a->init=1;a->adts=adts;
    return a->dec.maxEsSize&&a->dec.maxEsSize<=ES_STORAGE&&a->dec.maxPcmSize>=PCM_BYTES&&a->dec.maxPcmSize<=PCM_STORAGE;
}
static int audio_decode(OtDirectAudio *a,const OtMp4Sample *s,unsigned slot){
    memset(a->es,0,ES_STORAGE);memset(a->pcm[slot],0,PCM_STORAGE);
    if(!ot_mp4_read(a->file,s,a->packet,a->track->max_sample))return 0;
    unsigned n=s->n;
    if(a->adts)n=ot_mp4_adts(a->track,a->packet,s->n,a->es,a->dec.maxEsSize);
    if(!n||n>a->dec.maxEsSize)return 0;
    if(!a->adts)memcpy(a->es,a->packet,n);
    a->dec.pPcm=a->pcm[slot];a->dec.inputEsSize=n;a->dec.outputPcmSize=0;
    Q now=microseconds();
    int rc=sceAudiodecDecode(&a->dec);
    Q elapsed=microseconds()-now;if(elapsed>a->worst_api_us)a->worst_api_us=elapsed;
    if(rc<0||a->dec.outputPcmSize>PCM_BYTES||a->dec.outputPcmSize%4)return 0;
    // Only the known whole priming frame is left of zero. The two shipped
    // sidecars have no partial first audible frame. EOF partial is padded.
    if(s->pts>=0 && !a->dec.outputPcmSize)return 0;
    if(s->duration<PCM_FRAMES)
        memset(a->pcm[slot]+4*s->duration,0,PCM_BYTES-4*s->duration);
    return 1;
}
static int audio_open(OtDirectAudio *a,const char *path,const OtMp4Track *t){
    a->track=t;a->file=fopen(path,"rb");a->packet=malloc(t->max_sample);a->es=memalign(256,ES_STORAGE);
    for(unsigned i=0;i<3;i++)a->pcm[i]=memalign(256,PCM_STORAGE);
    if(!a->file||!a->packet||!a->es||!a->pcm[0]||!a->pcm[1]||!a->pcm[2])return 0;
    if(t->count<2||t->sample[0].pts!=-(int64_t)PCM_FRAMES || t->sample[1].pts!=0)return 0;
    for(int adts=1;adts>=0;adts--){
        if(audio_decoder_open(a,adts)&&
           audio_decode(a,t->sample,0)&&audio_decode(a,t->sample+1,0)){
            a->prepared=1;break;
        }
        audio_decoder_close(a);
    }
    if(!a->prepared)return 0;
    a->port=sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM,PCM_FRAMES,48000,SCE_AUDIO_OUT_MODE_STEREO);
    if(a->port<0){trace("direct intro audio port=%08x",(U)a->port);return 0;}
    a->index=1;return 1;
}
static int audio_wait(OtDirectAudio *a,Q until){
    while(atomic_load_explicit(&a->running,memory_order_relaxed)){
        Q now=microseconds();if(now>=until)return 1;
        Q d=until-now;pause_us(d>2000?2000:(U)d);
    }
    return 0;
}
static void *audio_main(void *p){
    OtDirectAudio *a=p;Q last=0;
    unsigned slot=0,behind=0;
    while(a->index<a->track->count&&atomic_load_explicit(&a->running,memory_order_relaxed)){
        const OtMp4Sample *s=a->track->sample+a->index;
        if(!a->prepared && !audio_decode(a,s,slot)){a->errors++;break;}
        a->prepared=0;
        Q due=a->epoch+sample_time(a->track,s->pts);
        /* After a stall of two blocks or more, leave out sound until it is on time again; otherwise it stays behind the picture to the end. */
        behind=microseconds()>due+(behind?0:2u*PCM_FRAMES*1000000u/48000u);
        if(behind){a->skipped++;a->index++;continue;}
        if(!audio_wait(a,due))break;
        Q now=microseconds(),gap=last?now-last:0;last=now;
        if(gap>a->worst_gap)a->worst_gap=gap;
        if(now-due>PCM_FRAMES*1000000u/48000u)a->late++;
        if(sceAudioOutOutput(a->port,a->pcm[slot])<0){a->errors++;break;}
        slot=(slot+1u)%3u;a->index++;a->port_count++;
    }
    sceAudioOutOutput(a->port,NULL);
    return NULL;
}
static void audio_close(OtDirectAudio *a){
    if(a->started){
        atomic_store_explicit(&a->running,0,memory_order_relaxed);
        pthread_join(a->worker,NULL);
    }
    if(a->port>=0)sceAudioOutReleasePort(a->port);
    audio_decoder_close(a);
    if(a->file)fclose(a->file);
    free(a->packet);free(a->es);
    for(unsigned i=0;i<3;i++)free(a->pcm[i]);
}
/* Returns zero only before an image was presented, so the caller can use
 * existing AvPlayer/original MPC fallback without restarting a visible clip. */
int ot_direct_awake;
int ot_direct_movie(const char *path,const OtDirectCallbacks *cb){
    OtDirectSession d={.video={.work.id=-1,.es.id=-1,.frame.id=-1},.audio.port=-1,.module=-1,.cb=cb};
    int result=0,started=0,rc=0;Q setup=microseconds();
    d.video.file=fopen(path,"rb");if(!d.video.file)goto finish;
    if(!ot_mp4_open(d.video.file,&d.mp4)){trace("direct intro container unsupported");goto finish;}
    d.module=sceSysmoduleLoadModule(SCE_SYSMODULE_AVCDEC);
    trace("direct intro module rc=%08x",(U)d.module);
    // HLE can implement official entrypoints even without a module file.
    // Physical runtime still performs the full documented init/create checks.
    if(!video_open(&d.video,&d.mp4.video)||!audio_open(&d.audio,path,&d.mp4.audio))goto finish;
    rc=next_video(&d.video);if(rc!=1)goto finish;
    cb->active(1);started=1;
    d.epoch=d.audio.epoch=microseconds()+30000;
    atomic_store_explicit(&d.audio.running,1,memory_order_relaxed);
    if(pthread_create(&d.audio.worker,NULL,audio_main,&d.audio))goto finish;
    d.audio.started=1;
    const OtMp4Track *t=d.video.track;
    const OtMp4Sample *last=t->sample+t->count-1;
    d.until=d.epoch+sample_time(t,last->pts+last->duration);
    while(rc==1){
        const OtMp4Sample *s=t->sample+d.video.frames_decode-1;
        Q due=d.epoch+sample_time(t,s->pts);
        if(ot_direct_awake&&d.video.frames_decode%120u==1u)sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
        for(;;){
            if(cb->want_skip()){result=2;goto finish;}
            Q now=microseconds();if(now>=due)break;
            pause_us((U)(due-now>1500?1500:due-now));
        }
        Q now=microseconds();
        if(d.video.frames_present&&now-due>55000&&d.video.frames_decode<t->count){
            d.video.frames_dropped++;
        }else{
            int rc_present=cb->present(d.video.nv12,t->width,t->height);
            if(rc_present<0){trace("direct intro display rc=%08x",(U)rc_present);goto finish;}
            d.video.last_us=microseconds()-d.epoch;
            if(!d.video.frames_present)d.video.first_us=d.video.last_us;
            d.video.frames_present++;
        }
        rc=next_video(&d.video);
    }
    if(rc==0){
        while(microseconds()<d.until){
            if(cb->want_skip()){result=2;goto finish;}
            pause_us(1000);
        }
        result=1;
    }
    finish:
    audio_close(&d.audio);
    if(started)cb->active(0);
    if(!result&&d.video.frames_present)result=3;
    if(d.video.file)trace("direct intro result=%d ms=%u decode=%u display=%u drop=%u first_ms=%u last_ms=%u audio=%u late=%u skipped=%u audio_errors=%u audio_gap_max_us=%u vdec_max_us=%u adec_max_us=%u",
        result,(U)((microseconds()-setup)/1000),d.video.frames_decode,d.video.frames_present,d.video.frames_dropped,
        (U)(d.video.first_us/1000),(U)(d.video.last_us/1000),d.audio.port_count,d.audio.late,d.audio.skipped,d.audio.errors,
        (U)d.audio.worst_gap,(U)d.video.worst_api_us,(U)d.audio.worst_api_us);
    video_close(&d.video);ot_mp4_close(&d.mp4);
    if(d.module>=0)sceSysmoduleUnloadModule(SCE_SYSMODULE_AVCDEC);
    return result;
}
