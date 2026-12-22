#pragma once
#include <psp2/gxm.h>
extern void ot_gxm_record_error(unsigned op,int rc);
static inline __attribute__((always_inline)) int ot_gxm_status(unsigned op,int rc){
    if(__builtin_expect(rc<0,0))ot_gxm_record_error(op,rc);
    return rc;
}
#define sceGxmDraw(...) ot_gxm_status(0,sceGxmDraw(__VA_ARGS__))
#define sceGxmSetFragmentTexture(...) ot_gxm_status(1,sceGxmSetFragmentTexture(__VA_ARGS__))
#define sceGxmReserveVertexDefaultUniformBuffer(...) ot_gxm_status(2,sceGxmReserveVertexDefaultUniformBuffer(__VA_ARGS__))
#define sceGxmReserveFragmentDefaultUniformBuffer(...) ot_gxm_status(3,sceGxmReserveFragmentDefaultUniformBuffer(__VA_ARGS__))
