/* Clocked Xbox MCPX voices -> 48kHz stereo on Vita. Derived from the same voice core as the desktop runtime. */
#include "runtime.h"
#include "apu_state.h"
#include "pcm_layout.h"
#ifdef VITA
#include <psp2/audioout.h>
#endif
_Static_assert(sizeof(MCPXAPUState)<0x380000,"APU state arena too small");
MCPXAPUState *g_state;
struct McpxApuDebug g_dbg,g_dbg_cache;
int g_dbg_voice_monitor=-1;
uint64_t g_dbg_muted_voices[4];
B *g_apu_ram_ptr;
volatile long g_vp_idle_seen,g_vp_voice_frames,g_apu_fe_trap_pending;
extern void mcpx_apu_vp_write(void*,hwaddr,Q,unsigned int);
#ifdef OT_VOICE_CLOCK
extern void ot_get_audio_source_stats(unsigned out[4]);
#endif
void apu_phys_write_check(hwaddr addr,U val,int width){
    trace("APU unsafe store %x",(U)addr);stop_game(19);
}
static __thread U pending;
static __thread U *data;
void audio_commit(void){
    U reg=pending;if(!reg)return;
    pending=0;U value=*data;
    if(reg>=0x20000){mcpx_apu_vp_write(g_state,reg-0x20000,value,4);}
    else if(reg==NV_PAPU_FEMEMDATA){
        U addr=g_state->regs[NV_PAPU_FEMEMADDR]&0x3ffffff;
        if(addr>=0x214000&&addr<0x3fffffd)R(addr)=value;
    }
}
U audio_address(U offset){
    audio_commit();
    if(offset>=0x20000){
        U where=0x6400000+offset;
        if(offset==0x20010){*(U*)(ram+where)=128;return where;}
        data=(U*)(ram+where);pending=offset;return where;
    }
    U *p=g_state->regs+offset;
    if(offset==NV_PAPU_FEMEMDATA){data=p;pending=offset;}
    if(offset==NV_PAPU_XGSCNT)*p=microseconds()*48/1000;
    if(offset==NV_PAPU_ISTS&&*p==~0u)*p=0;
    return (B*)p-ram;
}
#ifdef OT_A3
#include "queued_audio.inc"
#else
static void *mixer(void *arg){
    install_stack_watch();MCPXAPUState *d=g_state;Q start=microseconds(),deadline=start,readout=start;
    int16_t pcm[256][2];float bins[NUM_MIXBINS][NUM_SAMPLES_PER_FRAME];U peak=0;
#ifdef VITA
    int out=sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN,256,48000,SCE_AUDIO_OUT_MODE_STEREO);
    trace("audio port=%d",out);
#endif
    for(;;){
        for(int i=0;i<8;i++){
            pthread_mutex_lock(&d->lock);
            if(d->regs[NV_PAPU_VPVADDR]&&((d->regs[NV_PAPU_FECTL]&0xe0)==0)){
                memset(bins,0,sizeof bins);mcpx_apu_vp_frame(d,bins);
                mcpx_apu_dsp_frame(d,bins);
            }
            d->ep_frame_div++;pthread_mutex_unlock(&d->lock);
        }
        pcm_extract_stereo(&pcm[0][0],&d->monitor.frame_buf[0][0],256,APU_OUT_MAX_CHANNELS);
        memset(d->monitor.frame_buf,0,sizeof d->monitor.frame_buf);
        for(int i=0;i<256;i++)for(int j=0;j<2;j++){U n=abs(pcm[i][j]);if(n>peak)peak=n;}
#ifdef VITA
        if(out>=0)sceAudioOutOutput(out,pcm);
#endif
        Q now=microseconds();
        if(now-readout>1000000){
            trace("audio peak=%u mixed=%ld idle=%ld ctl=%x irq=%x trap=%ld",peak,g_vp_voice_frames,g_vp_idle_seen,d->regs[NV_PAPU_FECTL],d->regs[NV_PAPU_ISTS],g_apu_fe_trap_pending);
            readout=now;peak=0;
        }
        deadline+=5333;if(deadline>now)pause_us(deadline-now);else if(now-deadline>10000)deadline=now;
    }
    return NULL;
}
#endif
void audio_init(void){
    g_apu_ram_ptr=ram;g_state=(MCPXAPUState*)(ram+0x5c00000);
    g_state->ram_ptr=ram;g_state->monitor.point=MCPX_APU_DEBUG_MON_EP;g_state->monitor.channels=2;
    pthread_mutexattr_t attr;pthread_mutexattr_init(&attr);pthread_mutexattr_settype(&attr,PTHREAD_MUTEX_RECURSIVE);pthread_mutex_init(&g_state->lock,&attr);pthread_mutexattr_destroy(&attr);
    pthread_cond_init(&g_state->cond,NULL);
    mcpx_apu_vp_init(g_state);mcpx_apu_vp_reset(g_state);
    g_state->regs[NV_PAPU_TVL2D]=g_state->regs[NV_PAPU_TVL3D]=g_state->regs[NV_PAPU_TVLMP]=0xffff;
    pthread_t th;pthread_attr_t a;pthread_attr_init(&a);pthread_attr_setstacksize(&a,0x80000);
    if(pthread_create(&th,&a,mixer,NULL))stop_game(21);
#ifdef OT_A3
    if(pthread_create(&th,&a,output_audio,NULL))stop_game(21);
    if(pthread_detach(th))stop_game(21);
#endif
    pthread_attr_destroy(&a);
}
