#pragma once
#include <stdint.h>

/* A real firmware handle can be an opaque pointer above INT32_MAX.
 * Do not reinterpret an arbitrary error/status as a pointer. */
static inline int movie_handle_may_be_pointer(uint32_t bits){
    return bits>=UINT32_C(0x81000000)&&bits<UINT32_C(0xa0000000)&&!(bits&3u);
}
static inline int movie_handle_ok(uint32_t bits,int mapped){
    if(bits==0||bits==UINT32_MAX||(bits&UINT32_C(0xffff0000))==UINT32_C(0x806a0000))return 0;
    return !(bits&UINT32_C(0x80000000))||(movie_handle_may_be_pointer(bits)&&mapped);
}
