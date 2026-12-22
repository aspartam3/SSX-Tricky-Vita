/* Opt-in, local only. The two MP4s are derived from the owner's disc, not packaged. */
#if defined(OT_MEDIA_LAB)
#include "runtime.h"
#include "media_handle.h"
#include "movie_state.h"
#include <errno.h>
#include <stdatomic.h>
#include <malloc.h>
#include <utils.h>
#include <psp2/avplayer.h>
#include <psp2/audioout.h>
#include <psp2/sysmodule.h>
#include "movie_io.h"
#ifdef OT_DIRECT_MOVIE
#include "direct_movie.h"
#endif

extern int gx_native_video(const B *nv12, U width, U height);
extern void movie_audio_mute(int enabled);
extern void gx_movie_owns_screen(int enabled);
static struct {
    U object, video_count, errors, allow_skip, start_attempted, ready, bad_video, expected_ms, fallback;
    Q began, latest, pts, next_input;
    SceAvPlayerHandle player;
    pthread_t sound;
    atomic_int sound_run,picture_shown;
    U audio_count, audio_errors, preroll_audio;
    int audio_port;
} clip;
static pthread_mutex_t player_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t pictures = PTHREAD_MUTEX_INITIALIZER;
static struct {void *pointer; SceUID uid;} slots[12];
static struct {uintptr_t start; U size;} cpu_slots[96];
static pthread_mutex_t cpu_lock=PTHREAD_MUTEX_INITIALIZER;
static void *alloc_cpu(void *c,U align,U size){
    void *p=memalign(align<16?16:align,size);
    if(!p)return NULL;
    pthread_mutex_lock(&cpu_lock);
    for(U i=0;i<96;i++)if(!cpu_slots[i].start){
        cpu_slots[i].start=(uintptr_t)p;cpu_slots[i].size=size;break;
    }
    pthread_mutex_unlock(&cpu_lock);
    return p;
}
static void free_cpu(void *c,void *p){
    if(p){
        pthread_mutex_lock(&cpu_lock);
        for(U i=0;i<96;i++)if(cpu_slots[i].start==(uintptr_t)p){cpu_slots[i].start=0;break;}
        pthread_mutex_unlock(&cpu_lock);
        free(p);
    }
}
static int tracked_cpu_address(U bits){
    int found=0;
    pthread_mutex_lock(&cpu_lock);
    for(U i=0;i<96;i++)if(cpu_slots[i].start&&bits-cpu_slots[i].start<cpu_slots[i].size){found=1;break;}
    pthread_mutex_unlock(&cpu_lock);
    return found;
}
static void *alloc_pic(void *c,U align,U size){
    void *p=NULL;
    if(align<0x40000)align=0x40000;
    if(align>0x200000||(align&(align-1))||!size||size>4u*1024*1024)return NULL;
    size=(size+align-1)&~(align-1);
    SceKernelAllocMemBlockOpt opt={.size=sizeof opt,.attr=SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT,.alignment=align};
    pthread_mutex_lock(&pictures);
    for(U i=0;i<12;i++)if(!slots[i].pointer){
        SceUID uid=sceKernelAllocMemBlock("OpenTrickyVideo",SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,size,&opt);
        if(uid<0){trace("native movie frame alloc error=%08x size=%u alignment=%u",uid,size,align);break;}
        int rc=sceKernelGetMemBlockBase(uid,&p);
        if(!rc)rc=sceGxmMapMemory(p,size,SCE_GXM_MEMORY_ATTRIB_READ|SCE_GXM_MEMORY_ATTRIB_WRITE);
        if(rc<0){trace("native movie frame map error=%08x",rc);sceKernelFreeMemBlock(uid);p=NULL;break;}
        slots[i].pointer=p;slots[i].uid=uid;
        break;
    }
    pthread_mutex_unlock(&pictures);
    return p;
}
static void free_pic(void *c,void *p){
    pthread_mutex_lock(&pictures);
    for(U i=0;i<12;i++)if(slots[i].pointer==p&&p){
        sceGxmUnmapMemory(p);sceKernelFreeMemBlock(slots[i].uid);slots[i].pointer=NULL;break;
    }
    pthread_mutex_unlock(&pictures);
}
static void *sound_main(void *unused){
    int rc;int16_t slots[3][2048] __attribute__((aligned(64)));
    U next=0;
    Q due=microseconds();
    while(atomic_load_explicit(&clip.sound_run,memory_order_acquire)){
        Q now=microseconds();
        if(due>now){pause_us((U)(due-now));continue;}
        SceAvPlayerFrameInfo a={0};
        pthread_mutex_lock(&player_lock);
        int got=sceAvPlayerGetAudioData(clip.player,&a);
        int good=got&&a.pData&&a.details.audio.sampleRate==48000&&a.details.audio.channelCount==2&&a.details.audio.size==sizeof(slots[0]);
        if(good)memcpy(slots[next],a.pData,sizeof(slots[0]));
        pthread_mutex_unlock(&player_lock);
        if(!got){pause_us(1000);continue;}
        if(!good){clip.audio_errors++;pause_us(1000);continue;}
        if(atomic_load_explicit(&clip.picture_shown,memory_order_acquire)){
            rc=sceAudioOutOutput(clip.audio_port,slots[next]);
            next=(next+1)%3;
            clip.audio_errors+=rc<0;clip.audio_count++;
        }else clip.preroll_audio++;  // consume silently until first presented frame
        if(now-due>43000)due=now;
        due+=21333;
    }
    sceAudioOutOutput(clip.audio_port,NULL); // drain before stack buffers go away
    return NULL;
}
static int finished_object;
static void finish_clip(const char *why){
    U object=clip.object;
    if(!object)return;
    atomic_store_explicit(&clip.sound_run,0,memory_order_release);
    pthread_join(clip.sound,NULL);
    sceAudioOutReleasePort(clip.audio_port);
    sceAvPlayerStop(clip.player);
    sceAvPlayerClose(clip.player);
    mv_close(NULL);
    movie_audio_mute(0);
    gx_movie_owns_screen(0);
    if(!clip.fallback) {
        M(object+0x95)=!strcmp(why,"input");
        M(object+0x97)=1;
        finished_object=object;
    }
    clip.object=0;
    if(clip.preroll_audio)trace("native movie muted preroll blocks=%u",clip.preroll_audio);
    trace("native movie done %s ms=%u video=%u audio=%u gpu_errors=%u audio_errors=%u pts=%u",
        why,(U)((microseconds()-clip.began)/1000),clip.video_count,clip.audio_count,
        clip.errors,clip.audio_errors,(U)clip.pts);
}
#ifdef OT_MEDIA_INPUT_TEST
U movie_emulator_input(void){
    if(!clip.object||!clip.allow_skip)return 0;
    Q age=microseconds()-clip.began;
    if(age>850000&&age<1090000)return SCE_CTRL_START;
    if(age>1600000&&age<1800000)return SCE_CTRL_CROSS;
    return 0;
}
#endif
static int original_movie_controls(void){
    U object=clip.object;
    // Same controller processing and scheduler call as the original movie
    // loop. The native movie decoder never interprets physical buttons.
    U saved_sp=g_esp, saved_ecx=g_ecx, saved_seh=g_seh_ebp;
    g_ecx=object;PUSH32(g_esp,0);sub_00148A20();
    g_esp=saved_sp;
    PUSH32(g_esp,0);PUSH32(g_esp,0);sub_0014B570();
    g_esp=saved_sp;
    g_ecx=saved_ecx;g_seh_ebp=saved_seh;
    return !!M(object+0x95);
}
#ifdef OT_DIRECT_MOVIE
static int direct_control(void){
    Q now=microseconds();
    if(now<clip.next_input)return 0;
    clip.next_input=now+16000;
    return original_movie_controls();
}
static void direct_active(int on){
    if(on)clip.began=clip.next_input=microseconds();
    movie_audio_mute(on);
    gx_movie_owns_screen(on);
}
static int maybe_direct(const char *path,U object,U skip,U any_button){
    const OtDirectCallbacks hook={direct_control,direct_active,gx_native_video};
    clip.object=object;clip.allow_skip=skip;
    M(object+0x94)=skip;M(object+0x95)=0;M(object+0x96)=0;M(object+0x97)=0;M(object+0x98)=any_button;
    W(object+0xa0,0);W(object+0xa4,1);
    int result=ot_direct_movie(path,&hook);
    clip.object=0;
    if(result){
        M(object+0x95)=result==2;M(object+0x97)=1;finished_object=object;
    }
    return result;
}
#endif
/* DVD Content: made by the setup from the player's own disc when they want it. */
static int dvd_clip;
static const char *path_for(U p){
    dvd_clip=0;
    // Xbox cached/high-physical RAM aliases are normalized here.
    if((p>>26)==32||(p>>26)==60)p&=0x03ffffff;
    if(p<0x10000||p>0x04bfff00)return NULL;
    const char *s=PTR(p),*base=s;
    U length=strnlen(s,160);
    if(!length||length>=160)return NULL;
    for(U i=0;i<length;i++)if(s[i]=='/'||s[i]==92)base=s+i+1;
    if(!strcasecmp(base,"eabig.mpc"))return DATA_DIR "eabig-vita.mp4";
    if(!strcasecmp(base,"ssxintro.mpc"))return DATA_DIR "ssxintro-vita.mp4";
    /* Rider rank clips: the game writes the rider's name with a capital letter. */
    static const char riders[][5]={"brod","eddi","elis","jp","kaor","luth","mac","mari","moby","psym","seei","zoe"};
    static char clip_path[64];
    for(U i=0;i<sizeof riders/sizeof *riders;i++){
        char name[16];snprintf(name,sizeof name,"rr_%s.mpc",riders[i]);
        if(strcasecmp(base,name))continue;
        snprintf(clip_path,sizeof clip_path,DATA_DIR "rr_%s-vita.mp4",riders[i]);
        return clip_path;
    }
    static const char dvd[][9]={"evolve","tricks","tracks","charactr","audio","music","sled2pr","nbapromo","cv_brod","cv_eddi","cv_elis","cv_luth","cv_mac","cv_mari","cv_moby","cv_psym","cv_seei","cv_zoe"};
    for(U i=0;i<sizeof dvd/sizeof *dvd;i++){
        char name[16];snprintf(name,sizeof name,"%s.mpc",dvd[i]);
        if(strcasecmp(base,name))continue;
        snprintf(clip_path,sizeof clip_path,DATA_DIR "%s-vita.mp4",dvd[i]);dvd_clip=1;
        return clip_path;
    }
    return NULL;
}
/* 1: neither on the disc image's files here nor converted (the player left the DVD content out): the Xbox decoder would wait for it for ever. */
extern int ot_pack_has(const char *name);
static int not_there(U p){
    if((p>>26)==32||(p>>26)==60)p&=0x03ffffff;
    if(p<0x10000||p>0x04bfff00)return 0;
    const char *s=PTR(p);char key[160];U n=strnlen(s,160),k=0;if(!n||n>=160)return 0;
    if(n>2&&s[1]==':'){s+=2;n-=2;}
    while(n&&(*s=='/'||*s==92)){s++;n--;}
    for(;k<n;k++)key[k]=s[k]==92?'/':s[k]>='A'&&s[k]<='Z'?s[k]+32:s[k];
    key[k]=0;return !strncmp(key,"data/video/",11)&&!ot_pack_has(key);
}
static int open_clip(const char *path,U object,U allow_skip,U any_button){
    if(clip.object)return 0;
    if(access(path,R_OK)!=0){trace("native movie sidecar unavailable %s errno=%i",path,errno);return 0;}
    if(!mv_config(path))return 0;
    static int tried,loaded;
    if(!tried){
        tried=1;int rc=sceSysmoduleLoadModule(SCE_SYSMODULE_AVPLAYER);
        loaded=rc>=0;
        trace("native movie system module result %08x",rc);
        #ifdef OT_EMU_PROBE
        /* Vita3K diagnostic only: its separately verified HLE implementation
           exists if its on-disk module pack is absent. No device code uses this. */
        if(!loaded&&(U)rc==0x80010002)loaded=1;
        #endif
    }
    if(!loaded)return 0;
    SceAvPlayerInitData i={0};
    i.memoryReplacement.allocate=alloc_cpu;i.memoryReplacement.deallocate=free_cpu;
    i.memoryReplacement.allocateTexture=alloc_pic;i.memoryReplacement.deallocateTexture=free_pic;
    i.fileReplacement.open=mv_open;i.fileReplacement.close=mv_close;
    i.fileReplacement.readOffset=mv_read;i.fileReplacement.size=mv_size;
    i.eventReplacement.eventCallback=mv_event;
    i.basePriority=0xA0;i.numOutputVideoFrameBuffers=5;i.autoStart=SCE_TRUE;
    int port=sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM,1024,48000,SCE_AUDIO_OUT_MODE_STEREO);
    if(port<0){trace("native movie no PCM port %08x",port);return 0;}
    SceAvPlayerHandle p=sceAvPlayerInit(&i);
    U bits=(U)p;
    int owned=0,mapped=0;
    if(movie_handle_may_be_pointer(bits)){
        owned=tracked_cpu_address(bits);
        mapped=owned||sceKernelFindMemBlockByAddr((void*)(uintptr_t)bits,0)>=0;
    }
    int valid=movie_handle_ok(bits,mapped);
    trace("native movie init handle=%08x owned=%i mapped=%i accepted=%i",bits,owned,mapped,valid);
    if(!valid){sceAudioOutReleasePort(port);return 0;}
    const char *source=path;
#if defined(OT_EMU_PROBE) && defined(OT_FORCE_MOVIE_FILE_CALLBACK)
    source="ux0:/data/SSXTricky/__av_callback_fixture__.mp4";
#endif
    int rc=sceAvPlayerAddSource(p,source);
    if(rc<0){
        trace("native movie add source error=%08x path=%s",rc,path);
        sceAvPlayerClose(p);mv_close(NULL);sceAudioOutReleasePort(port);return 0;
    }
    clip.object=object;clip.player=p;clip.audio_port=port;clip.began=clip.latest=microseconds();
    clip.video_count=clip.errors=clip.audio_count=clip.audio_errors=clip.preroll_audio=0;
    atomic_store_explicit(&clip.picture_shown,0,memory_order_release);
    clip.start_attempted=clip.ready=clip.bad_video=clip.fallback=0;
    clip.expected_ms=allow_skip?69536u:3604u;
    clip.pts=0;clip.allow_skip=allow_skip;clip.next_input=clip.began;
    M(object+0x94)=allow_skip;M(object+0x95)=0;M(object+0x96)=0;M(object+0x97)=0;M(object+0x98)=any_button;
    // As returned by this port's XGetDevices for keyboard and Xbox pads.
    W(object+0xa0,0);W(object+0xa4,1);
    movie_audio_mute(1);
    gx_movie_owns_screen(1);
    atomic_store_explicit(&clip.sound_run,1,memory_order_release);
    if(pthread_create(&clip.sound,NULL,sound_main,NULL)){
        atomic_store(&clip.sound_run,0);clip.object=0;
        sceAvPlayerClose(p);mv_close(NULL);sceAudioOutReleasePort(port);movie_audio_mute(0);gx_movie_owns_screen(0);return 0;
    }
    trace("native movie open %s original controller allow_skip=%u any_button=%u",path,allow_skip,any_button);
    return 1;
}
static void update_clip(void){
    SceAvPlayerFrameInfo f={0};
    Q now=microseconds();
    if(now>=clip.next_input){
        clip.next_input=now+16000;
        if(original_movie_controls()){mv_report("input",1,0,clip.ready,clip.bad_video);finish_clip("input");return;}
    }
    pthread_mutex_lock(&player_lock);
    int ready=sceAvPlayerGetVideoData(clip.player,&f);
    int active=sceAvPlayerIsActive(clip.player);
    if(!active&&!clip.video_count&&!clip.start_attempted&&now-clip.began>500000){
        clip.start_attempted=1;
        int rc=sceAvPlayerStart(clip.player);
        trace("native movie explicit start=%08x",rc);
        active=sceAvPlayerIsActive(clip.player);
    }
    pthread_mutex_unlock(&player_lock);
#if defined(OT_EMU_PROBE) && defined(OT_ASSERT_MOVIE_FALLBACK)
    ready=0;active=0;
#endif
    if(ready) {
        clip.ready++;
        if(!f.pData || f.details.video.width!=576 || f.details.video.height!=432){
            if(++clip.bad_video<=2)trace("native movie unsupported frame ptr=%p shape=%ux%u",
                f.pData,f.details.video.width,f.details.video.height);
        }
    }
    // Vita3K can return the previous frame repeatedly between timestamps.
    if(ready&&f.pData&&f.details.video.width==576&&f.details.video.height==432&&
       (!clip.video_count||f.timeStamp>clip.pts)){
        if(!gx_native_video(f.pData,576,432)){
            clip.pts=f.timeStamp;clip.latest=now;clip.video_count++;
            if(clip.video_count==1){
                atomic_store_explicit(&clip.picture_shown,1,memory_order_release);
                trace("native movie first frame ms=%u",(U)((now-clip.began)/1000));
            }
        }else clip.errors++;
    }
    uint64_t age=now-clip.began, idle=now<clip.latest?0:now-clip.latest;
    enum OtMovieStep step=ot_movie_step(age,idle,(age-idle)/1000u,
        clip.expected_ms,clip.video_count,active);
    if(step==OT_MOVIE_WAIT){pause_us(1500);return;}
    pthread_mutex_lock(&player_lock);
    uint64_t current=sceAvPlayerCurrentTime(clip.player);
    pthread_mutex_unlock(&player_lock);
    clip.fallback=step==OT_MOVIE_FALLBACK;
    const char *why=clip.fallback?"fallback":"completed";
    mv_report(why,active,current,clip.ready,clip.bad_video);
    finish_clip(why);
}
#ifdef OT_CLIP_TEST
volatile U ot_clip_started;
#endif
void movie_start_hook(void){
    U object=g_ecx;
    U arg=R(g_esp+4);const char *path=path_for(arg);
    trace("native movie start obj=%x path_arg=%x hit=%d len=%u",object,arg,!!path,path?(U)strlen(path):0);
    if(finished_object==object)finished_object=0;
    #define OT_NOT_THERE if(object&&not_there(arg)){trace("movie not there, left out: %.60s",(const char*)PTR(arg));\
        M(object+0x94)=!!M(g_esp+8);M(object+0x95)=0;M(object+0x96)=0;M(object+0x97)=1;M(object+0x98)=!!M(g_esp+12);W(object+0xa0,0);W(object+0xa4,1);\
        finished_object=object;g_eax=1;g_esp+=16;return;}
    ot_direct_awake=dvd_clip;
    if(!path||!object){OT_NOT_THERE sub_00148E00();return;}
    GuestRegisters old=ot_registers;
    B saved_fields[5];
    memcpy(saved_fields,PTR(object+0x94),sizeof saved_fields);
    U saved_input[2]={R(object+0xa0),R(object+0xa4)};
#ifdef OT_DIRECT_MOVIE
#ifdef OT_CLIP_TEST  /* test build only: all rider clips before the intro */
    if(strstr(path,"rr_"))ot_clip_started=1;
    static int tested=OT_CLIP_TEST-1; /* 2: skip the clip series */
    if(!tested&&strstr(path,"ssxintro")){
        static const char *all[]={"Brod","Eddi","Elis","Jp","Kaor","Luth","Mac","Mari","Moby","Psym","Seei","Zoe"};
        tested=1;
        for(U i=0;i<12;i++){
            char guest[40];snprintf(guest,sizeof guest,"data/video/rr_%s.mpc",all[i]);
            char keep[40];memcpy(keep,PTR(arg),sizeof keep);memcpy(PTR(arg),guest,sizeof guest);
            const char *q=path_for(arg);memcpy(PTR(arg),keep,sizeof keep);
            trace("clip test %s -> %s",guest,q?q:"none");
            int rc=q?maybe_direct(q,object,0,0):-1;
            trace("clip test %s rc=%d",guest,rc);
        }
        path=path_for(arg);memcpy(PTR(object+0x94),saved_fields,sizeof saved_fields);
        W(object+0xa0,saved_input[0]);W(object+0xa4,saved_input[1]);ot_registers=old;
    }
#endif
    if(maybe_direct(path,object,!!M(g_esp+8),!!M(g_esp+12))){g_eax=1;g_esp+=16;return;}
    memcpy(PTR(object+0x94),saved_fields,sizeof saved_fields);
    W(object+0xa0,saved_input[0]);W(object+0xa4,saved_input[1]);ot_registers=old;
#endif
    /* Without its MP4 a rider clip goes straight to the Xbox decoder: SceAvPlayer never delivered a picture on the Vita. */
    OT_NOT_THERE
    if(dvd_clip||strstr(path,"rr_")||!open_clip(path,object,!!M(g_esp+8),!!M(g_esp+12))){sub_00148E00();return;}
    // Original blocking start waits for the done bit; reproduce it on the
    // guest thread while the GPU and PCM consumers continue independently.
    while(clip.object)update_clip();
    if(clip.fallback){
        memcpy(PTR(object+0x94),saved_fields,sizeof saved_fields);
        W(object+0xa0,saved_input[0]);W(object+0xa4,saved_input[1]);
        ot_registers=old;
        trace("native movie restored original decoder entry");
        sub_00148E00();return;
    }
    g_eax=1;g_esp+=16;
}
void movie_control_hook(void){
    U object=g_ecx;
    if(!object||object!=finished_object){sub_00148A20();return;}
    g_esp+=4;
}
void movie_update_hook(void){
    U object=g_ecx;
    if(!object||object!=finished_object){sub_001490F0();return;}
    g_esp+=8;
}
void movie_destroy_hook(void){
    if(g_ecx&&clip.object==g_ecx)finish_clip("cleanup");
    if(g_ecx==(U)finished_object)finished_object=0;
    sub_00148DB0();
}
#endif
