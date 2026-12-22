#pragma once
#include <math.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <signal.h>
#include <stdlib.h>
#include <stdio.h>
#include <assert.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>
#include <limits.h>
#include <stddef.h>
typedef uint64_t hwaddr;
typedef pthread_t QemuThread;
typedef pthread_mutex_t QemuMutex;
typedef pthread_cond_t QemuCond;
typedef int PCIDevice, MemoryRegion, Error;
#define GET_MASK(v,m) (((v)&(m))>>__builtin_ctz(m))
#define SET_MASK(v,m,f) ((v)=((v)&~(m))|(((uint32_t)(f)<<__builtin_ctz(m))&(m)))
#define qatomic_and(p,v) __sync_fetch_and_and((p),(v))
#define qatomic_or(p,v) __sync_fetch_and_or((p),(v))
#define qatomic_read(p) __atomic_load_n((p),__ATOMIC_RELAXED)
#define qatomic_set(p,v) __atomic_store_n((p),(v),__ATOMIC_RELAXED)
#define qemu_mutex_lock pthread_mutex_lock
#define qemu_mutex_unlock pthread_mutex_unlock
#define qemu_cond_signal pthread_cond_signal
#define MAX(a,b) ((a)>(b)?(a):(b))
#define MIN(a,b) ((a)<(b)?(a):(b))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define QEMU_CLOCK_REALTIME 0
extern uint64_t microseconds(void);
#define qemu_clock_get_us(a) microseconds()
extern void pause_us(uint32_t);
static inline void qemu_cond_timedwait(QemuCond *cond,QemuMutex *lock,int ms){
    pthread_mutex_unlock(lock);pause_us(ms*1000);pthread_mutex_lock(lock);
}
#define g_assert assert
#define g_assert_not_reached() abort()
/* No host/environment-controlled APU dumps or diagnostics in local builds. */
#define getenv(a) ((const char*)0)
typedef struct {int64_t QuadPart;} LARGE_INTEGER;
#define QueryPerformanceCounter(p) ((p)->QuadPart=microseconds())
#define QueryPerformanceFrequency(p) ((p)->QuadPart=1000000)
#define ctz32(x) __builtin_ctz(x)
static const struct {struct {int hrtf;} audio;} g_config={{0}};
