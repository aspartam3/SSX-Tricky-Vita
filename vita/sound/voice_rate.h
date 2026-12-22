#pragma once
#include <stddef.h>
#include <string.h>
#define VOICE_FRACTION_BITS 16
#define VOICE_UNIT (1u<<VOICE_FRACTION_BITS)

typedef struct {
    unsigned phase,n;
    float tail[2][2];
} OTVRate;
typedef int (*OTVRead)(void *,float (*)[2],unsigned);

/* At unity use the same single batched read as the original mixer. Otherwise
 * carry a sub-sample cursor and up to two source samples across blocks.
 * The callback owns stream boundaries, loops, and source availability. */
static inline unsigned ot_voice_rate(OTVRate *s,float (*out)[2],unsigned n,
                                      float speed,OTVRead fetch,void *ctx){
    if(!(speed>=1.f/512.f))speed=1.f/512.f;
    if(speed>512.f)speed=512.f;
    unsigned step=(unsigned)(speed*VOICE_UNIT+.5f);
    if(step==VOICE_UNIT&&!s->n&&!s->phase){
        int count=fetch(ctx,out,n);
        return count>0?(unsigned)count:0u;
    }
    float input[516][2];
    unsigned wrote=0;
    while(wrote<n){
        unsigned room=(514u*VOICE_UNIT-s->phase)/step;
        unsigned take=n-wrote;
        if(take>room)take=room;
        if(!take)take=1;
        unsigned end=s->phase+step*take,last=end-step;
        unsigned need=(last>>VOICE_FRACTION_BITS)+((last&(VOICE_UNIT-1))?2u:1u);
        unsigned carry=(end>>VOICE_FRACTION_BITS)+1;
        if(need<carry)need=carry;
        if(need>516)return wrote;
        memcpy(input,s->tail,s->n*sizeof(input[0]));
        unsigned got=s->n;
        if(got<need){
            int rd=fetch(ctx,input+got,need-got);
            if(rd>0)got+=(unsigned)rd;
        }
        unsigned phase=s->phase;
        unsigned i=0;
        for(;i<take;i++,phase+=step){
            unsigned k=phase>>VOICE_FRACTION_BITS;
            if(k>=got)break;
            unsigned frac=phase&(VOICE_UNIT-1);
            float mix=(float)frac*(1.f/VOICE_UNIT);
            for(unsigned ch=0;ch<2;ch++){
                float start=input[k][ch],dest=k+1<got?input[k+1][ch]:start;
                out[wrote+i][ch]=start+(dest-start)*mix;
            }
        }
        wrote+=i;
        unsigned consume=phase>>VOICE_FRACTION_BITS;
        if(i!=take||consume>=got){s->n=0;s->phase=0;break;}
        s->n=got-consume;
        if(s->n>2)s->n=2;
        memcpy(s->tail,input+consume,s->n*sizeof(input[0]));
        s->phase=phase&(VOICE_UNIT-1);
    }
    return wrote;
}
