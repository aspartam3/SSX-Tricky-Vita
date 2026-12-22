#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <inttypes.h>
#include <ctype.h>
#include <strings.h>
#include "recomp_funcs.h"
#ifdef VITA
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/display.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#define DATA_DIR "ux0:/data/SSXTricky/"
#else
#define DATA_DIR "build/private/OpenTricky/"
#endif
typedef uint32_t U;
typedef int32_t I;
typedef uint64_t Q;
typedef uint8_t B;
extern B *ram;
extern volatile U guest_ip;
#define PTR(v) ((void*)XBOX_PTR(v))
#define R(v) MEM32(v)
#define W(v,val) do {U dest_=(v); if(dest_) R(dest_)=(val);}while(0)
#define M(v) MEM8(v)
#define NOTFOUND 0xc0000034u
#define BADARG 0xc000000du
#define NOFILE 0xc0000008u
#define NOMORE 0x80000006u
#define BADMEM 0xc0000017u
#define BADFUNC 0xc0000002u
#define XEOS 0xc0000011u
void trace(const char *fmt,...);
void stop_game(int reason);
Q microseconds(void);
void pause_us(U us);
void video_init(void);
void front_copy(U va,U pitch);
void gpu_tick(void);
void pad_init(void);
int prepare_files(void);
int disc_read(const char *name, void *buf,U size);
U file_service(U n,U *a);
void signal_guest(U handle);
void guest_init(void);
void launch(void);
void platform_init(void);
void halt_guest(void);
void notify_tick(void);
void start_kernel(void);
void boot_tick(void);

void audio_init(void);
U audio_address(U);
void audio_commit(void);
void strmwalk_init(void);

void install_stack_watch(void);

void present_rgb(const U *,U,U);
void gpu_submit(U,U);
