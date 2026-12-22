#pragma once
#include <stdint.h>
#include <stddef.h>

/* The MCPX monitor always stores six columns per sample, even when
 * configured for front-left and front-right only. The Vita port expects
 * contiguous stereo pairs with no padding. */
static inline void pcm_extract_stereo(int16_t *dst,
    const int16_t *monitor,size_t frames,size_t monitor_channels){
    for(size_t i=0;i<frames;i++){
        dst[i*2]=monitor[i*monitor_channels];
        dst[i*2+1]=monitor[i*monitor_channels+1];
    }
}
