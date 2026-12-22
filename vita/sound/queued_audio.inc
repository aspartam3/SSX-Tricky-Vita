#ifdef OT_PICS
#include <stdatomic.h>
#include "pics.inc"
#endif
#ifdef OT_MEDIA_LAB
#include <stdatomic.h>
static atomic_int media_mute;
void movie_audio_mute(int enabled){atomic_store(&media_mute,enabled);}
#endif
/* Bounded lead over hardware output. Mixing never holds the queue lock:
 * a delayed guest voice or storage read can't block the output thread.
 * Maximum queue latency: four 256-frame blocks (21.33 ms at 48 kHz). */
#define PCM_FRAMES 256
#define PCM_QUEUE 4
typedef int16_t AudioBlock[PCM_FRAMES][2];
#ifdef OT_AUDIO_PORT_TEST
#define PORT_BLOCKS 2
#else
#define PORT_BLOCKS 1
#endif
#define PORT_FRAMES (PCM_FRAMES*PORT_BLOCKS)
#include "pcm_deadline.h"
#define PORT_PERIOD_US ((uint32_t)((PORT_FRAMES*1000000u+24000u)/48000u))

static struct {
    pthread_mutex_t lock;
    pthread_cond_t space,filled;
    AudioBlock q[PCM_QUEUE];
    U w,r,n,peak,clips,short_blocks;
    U made,played,starved,errors,lag;
    Q mix_total,mix_peak,play_total,play_peak;
    int active;
} pcmq={.lock=PTHREAD_MUTEX_INITIALIZER,.space=PTHREAD_COND_INITIALIZER,.filled=PTHREAD_COND_INITIALIZER};

#ifdef VITA
#include <psp2/kernel/threadmgr.h>
#include "aud_prio.inc"
#endif
/* The numbers of one second, written to the log by the timing thread: a log write takes as long as the sound device's reserve lasts. */
static struct AudRep {U made,played,starve,lag,short_blocks,clips,peak,errors,mean_mix,max_mix,mean_io,max_io,low,empty,checks,gap,post_sum,post_max,post_count,resets;volatile U ready;} aud_rep;
void ot_aud_report(void){
    if(!aud_rep.ready)return;
    __sync_synchronize();const struct AudRep r=aud_rep;aud_rep.ready=0;
    trace("audio blocks made=%u played=%u starved=%u slow_mix=%u skipped=%u clipped=%u peak=%u errors=%u mix_avg_us=%u mix_max_us=%u port_avg_us=%u port_max_us=%u port_low_frames=%u port_empty=%u/%u submit_gap_max_us=%u",
          r.made,r.played,r.starve,r.lag,r.short_blocks,r.clips,r.peak,r.errors,r.mean_mix,r.max_mix,r.mean_io,r.max_io,r.low,r.empty,r.checks,r.gap);
#ifdef OT_VOICE_CLOCK
    unsigned source[4];pthread_mutex_lock(&g_state->lock);ot_get_audio_source_stats(source);pthread_mutex_unlock(&g_state->lock);
    trace("voice source empty_ssl=%u partial=%u missing_samples=%u pitched_frames=%u",source[0],source[1],source[2],source[3]);
#endif
    trace("audio deadline rest_after_total=%u rest_after_max=%u rest_after_count=%u rebases=%u",r.post_sum,r.post_max,r.post_count,r.resets);
}
#include "ring_sync.inc"
static void *output_audio(void *ignored){
    // The device accepts asynchronous PCM; do not overwrite the previous
    // buffer while the output driver may still be consuming it.
    AudioBlock device_slots[3][PORT_BLOCKS] __attribute__((aligned(64)));
    U submit_slot=0,queued_low=~0u,port_empty=0,port_checks=0,io_calls=0;
    Q report=microseconds(),previous_call=0,call_gap_max=0;
    OtPcmDeadline pace; U post_sum=0,post_max=0,post_count=0;
#ifdef VITA
    int out=sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN,PORT_FRAMES,48000,SCE_AUDIO_OUT_MODE_STEREO);
#ifdef OT_AUDIO_PORT_TEST
    SceUID thread=sceKernelGetThreadId();
    SceKernelThreadInfo info={.size=sizeof info};
    if(sceKernelGetThreadInfo(thread,&info)==0)
        sceKernelChangeThreadPriority(thread,info.currentPriority-1);
#endif
    aud_thread(0);
    trace("audio port=%d; %u frames x 3 device slots; %u source blocks",out,PORT_FRAMES,PCM_QUEUE);
#endif
    pthread_mutex_lock(&pcmq.lock);
    while(pcmq.n<PORT_BLOCKS*2)pthread_cond_wait(&pcmq.filled,&pcmq.lock);
    pthread_mutex_unlock(&pcmq.lock);
    ot_pcm_init(&pace,microseconds());
    for(;;){
        U nap;
        while((nap=ot_pcm_delay(&pace,microseconds()))!=0) pause_us(nap);
        AudioBlock *pcm=device_slots[submit_slot];
        pthread_mutex_lock(&pcmq.lock);
        for(U i=0;i<PORT_BLOCKS;i++){
            if(pcmq.n){
                memcpy(pcm[i],pcmq.q[pcmq.r],sizeof(AudioBlock));
                pcmq.r=(pcmq.r+1)%PCM_QUEUE;pcmq.n--;
            }else{
                memset(pcm[i],0,sizeof(AudioBlock));
#ifdef OT_AUD_STAT
                ast.empty++;
#endif
                pcmq.starved+=pcmq.active;ring_empty++;
            }
        }
#ifdef OT_AUD_STAT
        if(!aud_sig)aud_sig=(U)microseconds()|1;
#endif
        pthread_cond_signal(&pcmq.space);
        pthread_mutex_unlock(&pcmq.lock);
#ifdef OT_MEDIA_LAB
        if(atomic_load(&media_mute))memset(pcm,0,PORT_BLOCKS*sizeof(AudioBlock));
#endif
        Q now=microseconds();
        if(previous_call&&now-previous_call>call_gap_max)call_gap_max=now-previous_call;
        previous_call=now;
        int rc=0;
#ifdef VITA
        if(out>=0){
            int queued=sceAudioOutGetRestSample(out);
            if(queued>=0){
                if((U)queued<queued_low)queued_low=queued;
                port_empty+=queued==0;
                port_checks++;
            }
            rc=sceAudioOutOutput(out,pcm);
#ifdef OT_SYNC_TEST
            st_device((U)now,(U)microseconds(),queued,ring_empty);
#endif
#ifdef OT_AUD_STAT
            aud_returned(now,microseconds());
#endif
            if(rc>=0 && (io_calls&15u)==0){
                int q=sceAudioOutGetRestSample(out);
                if(q>=0){post_count++;post_sum+=(U)q;if((U)q>post_max)post_max=(U)q;}
            }
        }else rc=out;
#endif
        Q done=microseconds(),dt=done-now;
        submit_slot=(submit_slot+1)%3;
        ot_pcm_submitted(&pace,done,PORT_FRAMES,rc>=0);
        pthread_mutex_lock(&pcmq.lock);
        pcmq.played+=PORT_BLOCKS;pcmq.errors+=(rc<0);pcmq.play_total+=dt;io_calls++;
        if(dt>pcmq.play_peak)pcmq.play_peak=dt;
        if(now-report>=1000000){
            U made=pcmq.made,played=pcmq.played,peak=pcmq.peak,clips=pcmq.clips,
              short_blocks=pcmq.short_blocks,starve=pcmq.starved,errors=pcmq.errors,lag=pcmq.lag;
            Q max_mix=pcmq.mix_peak,max_io=pcmq.play_peak,
              mean_mix=made?pcmq.mix_total/made:0,mean_io=io_calls?pcmq.play_total/io_calls:0;
            pcmq.made=pcmq.played=pcmq.peak=pcmq.clips=pcmq.short_blocks=pcmq.starved=pcmq.errors=pcmq.lag=0;
            pcmq.mix_peak=pcmq.play_peak=pcmq.mix_total=pcmq.play_total=0;
            pthread_mutex_unlock(&pcmq.lock);
            if(!aud_rep.ready){
                aud_rep=(struct AudRep){made,played,starve,lag,short_blocks,clips,peak,errors,(U)mean_mix,(U)max_mix,(U)mean_io,(U)max_io,
                    queued_low==~0u?0:queued_low,port_empty,port_checks,(U)call_gap_max,post_sum,post_max,post_count,pace.resets,0};
                __sync_synchronize();aud_rep.ready=1;
            }
            post_sum=post_max=post_count=pace.resets=0;
            queued_low=~0u;report=now;port_empty=port_checks=io_calls=0;call_gap_max=0;
        }else pthread_mutex_unlock(&pcmq.lock);
    }
    return NULL;
}

static void *mixer(void *arg){
    install_stack_watch();MCPXAPUState *d=g_state;
#ifdef VITA
    aud_thread(1);
#endif
    float bins[NUM_MIXBINS][NUM_SAMPLES_PER_FRAME];
    for(;;){
        pthread_mutex_lock(&pcmq.lock);
#ifdef OT_AUD_STAT
        aud_sig=0;U slept=0;
        while(pcmq.n>=PCM_QUEUE){slept=1;aud_sig=0;pthread_cond_wait(&pcmq.space,&pcmq.lock);}
        if(slept&&aud_sig){const U w=((U)microseconds()|1)-aud_sig;if((int)w>=0){ast.wakes++;ast.wake_sum+=w;MAXI(ast.wake_max,w);aud_bin(ast.wake_h,w);}}
        const U cpu0=aud_cpu();
#else
        while(pcmq.n>=PCM_QUEUE)pthread_cond_wait(&pcmq.space,&pcmq.lock);
#endif
        U cell=pcmq.w;pthread_mutex_unlock(&pcmq.lock);
        ring_before();
        Q began=microseconds();U steps=0,peak=0,clipped=0;
        for(U i=0;i<PCM_FRAMES/NUM_SAMPLES_PER_FRAME;i++){
#ifdef OT_AUD_STAT
            const Q l0=microseconds();pthread_mutex_lock(&d->lock);{const U w=(U)(microseconds()-l0);ast.lock_sum+=w;MAXI(ast.lock_max,w);}
#else
            pthread_mutex_lock(&d->lock);
#endif
            if(d->regs[NV_PAPU_VPVADDR]&&((d->regs[NV_PAPU_FECTL]&0xe0)==0)){
                ring_step();
                memset(bins,0,sizeof bins);mcpx_apu_vp_frame(d,bins);
                mcpx_apu_dsp_frame(d,bins);steps++;
            }
            d->ep_frame_div++;pthread_mutex_unlock(&d->lock);
        }
        pcm_extract_stereo(&pcmq.q[cell][0][0], &d->monitor.frame_buf[0][0],
            PCM_FRAMES,APU_OUT_MAX_CHANNELS);
        memset(d->monitor.frame_buf,0,sizeof d->monitor.frame_buf);
        for(U i=0;i<PCM_FRAMES;i++)for(U j=0;j<2;j++){
            int n=abs((int)pcmq.q[cell][i][j]);if((U)n>peak)peak=n;clipped+=(n>=32767);
        }
        Q dt=microseconds()-began;
#ifdef OT_PICS
        tl_put(TLK_MIX,(U)began,(U)dt,0);
#endif
        ring_after(pcmq.q[cell],(U)began,(U)dt);
#ifdef OT_AUD_STAT
        {const U c=aud_cpu()-cpu0;ast.blocks++;ast.wall_sum+=(U)dt;MAXI(ast.wall_max,(U)dt);ast.cpu_sum+=c;MAXI(ast.cpu_max,c);if((U)dt>c)MAXI(ast.held_max,(U)dt-c);}
#endif
        pthread_mutex_lock(&pcmq.lock);
        pcmq.n++;pcmq.w=(cell+1)%PCM_QUEUE;pcmq.made++;pcmq.active|=!!peak;
        if(peak>pcmq.peak)pcmq.peak=peak;
        if(dt>pcmq.mix_peak)pcmq.mix_peak=dt;
        pcmq.mix_total+=dt;pcmq.clips+=clipped;pcmq.lag+=(dt>5333);
        pcmq.short_blocks+=steps<PCM_FRAMES/NUM_SAMPLES_PER_FRAME;
        pthread_cond_signal(&pcmq.filled);
        pthread_mutex_unlock(&pcmq.lock);
    }
    return NULL;
}

