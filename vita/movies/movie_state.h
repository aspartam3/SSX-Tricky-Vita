#ifndef OT_MOVIE_STATE_H
#define OT_MOVIE_STATE_H
#include <stdint.h>

enum OtMovieStep { OT_MOVIE_WAIT, OT_MOVIE_FINISHED, OT_MOVIE_FALLBACK };
/* First-stream failure must not be reported as a finished intro. */
static inline enum OtMovieStep ot_movie_step(uint64_t age_us,uint64_t idle_us,
        uint64_t pts_ms,uint32_t expected_ms,unsigned video_shown,int active) {
    if(!video_shown)return age_us>=2500000 ? OT_MOVIE_FALLBACK : OT_MOVIE_WAIT;
    if(!active) {
        /* Some devices report inactive while buffering; wait for the final frame. */
        if(pts_ms+250u>=expected_ms)return OT_MOVIE_FINISHED;
        if(idle_us>=1800000)return OT_MOVIE_FALLBACK;
    }
    if(idle_us>=1800000)return OT_MOVIE_FALLBACK;
    return OT_MOVIE_WAIT;
}
#endif
