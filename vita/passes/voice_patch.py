"""Vita audio correctness experiment; changes only the local generated voice core."""
def patch(src):
    src=src.replace('#include "fpconv.h"', '''#include "fpconv.h"
#include "voice_rate.h"

static OTVRate ot_rates[MCPX_HW_MAX_VOICES];
static unsigned ot_audio_source[4];
void ot_get_audio_source_stats(unsigned out[4]){
    memcpy(out,ot_audio_source,sizeof(ot_audio_source));
    memset(ot_audio_source,0,sizeof(ot_audio_source));
}
''',1)
    before='    if (apu_bad_voice(v, "voice_reset_filters")) return;'
    assert src.count(before)==1
    src=src.replace(before,before+'\n    memset(ot_rates+v,0,sizeof(ot_rates[v]));')
    # EBO is inclusive: if CBO == EBO just after a batched read, its final
    # sample is still unread. Premature wrap skips it.
    before='    if (cbo >= ebo) {\n        if (stream) {'
    assert src.count(before)==1
    src=src.replace(before,before.replace('>=','>'))
    before='            if (!persist) {\n                d->vp.ssl[v].ssl_index = 0;'
    assert src.count(before)==1
    src=src.replace(before,'            if(persist)ot_audio_source[0]++;\n'+before)
    a=src.index('/* ============================================================\n * Voice resampling')
    b=src.index('/* ============================================================\n * Voice processing',a)
    src=src[:a]+'''typedef struct { MCPXAPUState *dev; uint16_t voice; } OTVoiceSource;
static int ot_voice_read(void *opaque,float (*dst)[2],unsigned requested){
    OTVoiceSource *s=opaque;
    unsigned sample_count=0;
    while(sample_count<requested){
        if(!voice_get_mask(s->dev,s->voice,NV_PAVS_VOICE_PAR_STATE,
                           NV_PAVS_VOICE_PAR_STATE_ACTIVE_VOICE))break;
        int count=voice_get_samples(s->dev,s->voice,dst+sample_count,requested-sample_count);
        if(count<=0)break;
        sample_count+=(unsigned)count;
    }
    return sample_count;
}
static int voice_resample(MCPXAPUState *d,uint16_t v,float samples[][2],int requested,float rate){
    OTVoiceSource source={d,v};
    if(rate!=1.f)ot_audio_source[3]++;
    unsigned got=ot_voice_rate(ot_rates+v,samples,(unsigned)requested,1.f/rate,ot_voice_read,&source);
    return got? (int)got : -1;
}
''' +src[b:]
    before='    if (multipass) {\n        /* Read from multipass bin */'
    assert src.count(before)==1
    src=src.replace(before,'    int fetched=0;\n'+before)
    before='            if (!active) return;\n            int count = voice_resample'
    assert src.count(before)==1
    src=src.replace(before,before.replace('return','break'))
    before='        /* A voice still playing that could not fill its 32-sample'
    assert src.count(before)==1
    src=src.replace(before,'''        fetched=sample_count;
        if(sample_count<NUM_SAMPLES_PER_FRAME&&
           voice_get_mask(d,v,NV_PAVS_VOICE_PAR_STATE,NV_PAVS_VOICE_PAR_STATE_ACTIVE_VOICE)){
            ot_audio_source[1]++;
            ot_audio_source[2]+=(unsigned)(NUM_SAMPLES_PER_FRAME-sample_count);
        }
'''+before)
    before='    if (!active) return;\n\n    /* Get volume bins */'
    assert src.count(before)==1
    src=src.replace(before,'    if (!active && !fetched) return;\n\n    /* Get volume bins */')
    return src
