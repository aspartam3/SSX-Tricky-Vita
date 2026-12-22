#ifndef OT_DIRECT_MP4_H
#define OT_DIRECT_MP4_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct { uint32_t offset,n,duration; int64_t pts; } OtMp4Sample;
typedef struct {
    OtMp4Sample *sample;
    uint32_t count,timescale,max_sample;
    uint32_t width,height,channels,rate,nal_len;
    uint8_t config[1024];
    size_t config_len;
} OtMp4Track;
typedef struct { OtMp4Track video,audio; } OtMp4;
void ot_mp4_close(OtMp4 *);
int ot_mp4_open(FILE *,OtMp4 *);
int ot_mp4_read(FILE *,const OtMp4Sample *,uint8_t *,size_t);
size_t ot_mp4_annexb(const OtMp4Track *,const uint8_t *,size_t,uint8_t *,size_t);
size_t ot_mp4_adts(const OtMp4Track *,const uint8_t *,size_t,uint8_t *,size_t);
#endif
