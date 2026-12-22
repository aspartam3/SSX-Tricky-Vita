#ifndef OT_PCM_DEADLINE_H
#define OT_PCM_DEADLINE_H
#include <stdint.h>

typedef struct {
    uint64_t due;
    uint32_t rem;
    unsigned lead;
    unsigned resets;
} OtPcmDeadline;

static inline void ot_pcm_init(OtPcmDeadline *s, uint64_t now) {
    *s=(OtPcmDeadline){.due=now,.lead=1}; /* prime one pending slot */
}
static inline uint32_t ot_pcm_delay(const OtPcmDeadline *s,uint64_t now) {
    return now<s->due ? (uint32_t)(s->due-now) : 0;
}
static inline void ot_pcm_submitted(OtPcmDeadline *s, uint64_t done, uint32_t frames, int accepted) {
    if(accepted && s->lead){s->lead=0;return;}
    const uint32_t numer=frames*1000000u;
    const uint32_t period=(numer+47999u)/48000u;
    /* Never flood a driver just to catch up after a substantial deschedule/error. */
    if(!accepted || done>s->due+2u*period){
        s->due=done;s->rem=0;s->lead=0;s->resets++;
    }
    const uint32_t sum=numer+s->rem;
    s->due+=sum/48000u;
    s->rem=sum%48000u;
}
#endif
