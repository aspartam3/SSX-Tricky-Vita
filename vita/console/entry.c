#include "runtime.h"
#include <stdarg.h>
#include <signal.h>
#ifdef VITA
unsigned int _newlib_heap_size_user=150*1024*1024;
#endif
B *ram;
ptrdiff_t g_xbox_mem_offset;
#ifdef OT_FAST
__thread GuestRegisters ot_registers={.reg_x87_cw=0x027f};
#include "bank_ptr.inc"
extern int verify_dispatch(void);
#else
__thread U g_eax,g_ecx,g_edx,g_esp,g_ebx,g_esi,g_edi,g_seh_ebp,g_xbox_tib_va,g_cmp_a,g_cmp_b;
__thread int g_recomp_cf_in,g_ftol_fp_top,g_fpu_cmp,g_fp_top,g_cmp_test,g_str_ne;
__thread uint16_t g_x87_cw=0x027f;
__thread double g_ftol_arg,g_ftol_fp_stack[8],g_x87_st0,g_fp_stack[8];
__thread recomp_xmm_t g_xmm[8];
__thread Q g_mm[8];
#endif
volatile U g_icall_trace[16],g_icall_trace_idx,guest_ip;
volatile Q g_icall_count;
int g_x87_ret_mode=2,g_x87_compat=0,g_x87_status_lo=0x20;
U g_xbox_fake_hdr_va=0x04101000u;
int g_fix_deadflags=7,g_fix_fade=1,g_fix_speechhold=1,g_fix_occlwait=1,g_fix_kickwait=1,g_fix_getwait=1,g_fix_riderlist=1;
U g_riderlist_ai_n,g_riderlist_pl_n;
int x87_compat_init(void){return 0;}
int x87_ret_init(void){return 2;}
int x87_ret_diag(U addr,int left,int mode){return 0;}
void hud_anchor_gauge(int begin){}
int fps_cap_skip_emitters(void){return 0;}
int fps_cap_skip_fade(void){return 0;}
void xbox_occl_emit(U num,U rect){}
void xbox_occl_rect(U rect,U halo,U ctx){}
U xbox_occl_wait(volatile U *status,U rounds){*status=0;return 0;}
void xbox_pfifo_get_wait(volatile U *get,U seen,U spins){if(!(spins&63))pause_us(30);}
void fork_riderlist_note(U kind,U race,U tick,U riders,U ai,U pl,U at){}
void recomp_debugbreak_log_once(const char *s){trace("break %s",s);}
void recomp_icall_miss_log_at(U a,const char*f,int l){trace("missing %x at %s:%d",a,f,l);}
void recomp_icall_miss_log_once(U a){trace("missing %x",a);}
void recomp_icall_fail_log(U a){trace("icall failure %x",a);}
void sub_000A87E0_lifted(void);
void sub_000A87E0(void){sub_000A87E0_lifted();}
void hook_lockrect_0016B1C0(void){
    U lock=R(g_esp+8);sub_0016B1C0();
    if(lock)front_copy(R(lock+4),R(lock));
}
#include "hooks.h"
static FILE *logfile;
static pthread_mutex_t mux=PTHREAD_MUTEX_INITIALIZER;
Q microseconds(void){
#ifdef VITA
    return sceKernelGetProcessTimeWide();
#else
    struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000000ULL+t.tv_nsec/1000;
#endif
}
void pause_us(U us){
#ifdef VITA
    sceKernelDelayThread(us);
#else
    usleep(us);
#endif
}
void trace(const char *fmt,...){
    static U count;
    if(!logfile||count>20000)return;
    pthread_mutex_lock(&mux);count++;
    va_list args;va_start(args,fmt);
    fprintf(logfile,"%llu ip=%08x sp=%08x ",(unsigned long long)microseconds(),guest_ip,g_esp);
    vfprintf(logfile,fmt,args);va_end(args);
    fputc('\n',logfile);fflush(logfile);pthread_mutex_unlock(&mux);
}
void stop_game(int reason){
    trace("runtime stopped reason=%d",reason);
#ifdef VITA
    sceKernelDelayThread(1500000);sceKernelExitProcess(reason);
#else
    _exit(reason);
#endif
}
U guest_map_slow(U va){
    if(va<0x100u)return va;
    if((va>>12)==0x80010)return 0x4101000+(va&4095);
    if((va>>26)==32||(va>>26)==60)return (va&0x3ffffff)<0x100u?0x4102000+(va&0xff):va&0x3ffffff;
    if((va>>24)==0xfd){
        U p=0x4c00000+(va&0xffffff);
        /* Interrupt status is write-one-to-clear, not RAM. No device raises these until a queue is present. */
        switch(va){
        case 0xfd003214:case 0xfd002400:*(volatile U*)(ram+p)=0x10;break;
        case 0xfd003220:*(volatile U*)(ram+p)&=~0x10u;break;
        case 0xfd003244:*(volatile U*)(ram+p)=*(volatile U*)(ram+0x5400040);break;
        case 0xfd000100:case 0xfd002100:case 0xfd400100:case 0xfd400108:case 0xfd009100:
        case 0xfd600100:case 0xfd001180:case 0xfd680100:case 0xfd100100:case 0xfd008100:
            *(volatile U*)(ram+p)=0;break;
        }
        return p;
    }
    if(va>=0xfe800000&&va<0xfe830000)return audio_address(va-0xfe800000);
    if((va>>24)==0xfe){
        U p=0x5c00000+(va&0xffffff);
        if(va==0xfec00130)*(volatile U*)(ram+p)=(*(volatile U*)(ram+p-4)&2)?256:0;
        if((va&0xffffffcfu)==0xfec0010bu||va==0xfec0017b)ram[p]&=~2u;
        if((va&0xffffffcfu)==0xfec00106u||va==0xfec00176)ram[p]=(ram[p+5]&1)?0:1;
        if(va==0xfe820010)*(volatile U*)(ram+p)=128;
        if(va==0xfe801000)*(volatile U*)(ram+p)=0;
        return p;
    }
    if((va>>16)==0xff00)return 0x6c00000+(va&0xffff);
    if(va<0x80000000)return va&0x3ffffff;
    trace("unmapped %08x",va);stop_game(2);return 0;
}
static U at(B*buf,U p){U x;memcpy(&x,buf+p,4);return x;}
static int xbe_load(void){
    const U size=1847296;
    B *blob=malloc(size); if(!blob||!disc_read("default.xbe",blob,size))return -1;
    if(memcmp(blob,"XBEH",4)||at(blob,0x104)!=0x10000||at(blob,0x11c)!=11)return -1;
    U head=at(blob,0x108);if(head>4096)return -1;
    memcpy(ram+0x10000,blob,head);U table=at(blob,0x120)-0x10000;
    for(U i=0;i<11;i++){
        U p=table+i*56;
        if(p>size-56)return -1;
        U va=at(blob,p+4),mem=at(blob,p+8),src=at(blob,p+12),n=at(blob,p+16);
        if(va<0x10000||(Q)va+mem>0x214000||(Q)src+n>size||n>mem)return -1;
        memcpy(ram+va,blob+src,n);
    }
    free(blob);return 0;
}
void boot_tick(void){
    R(0x04100000+156*4)=(U)(microseconds()/1000);
}
void install_stack_watch(void){
#ifndef VITA
    stack_t ss={.ss_sp=malloc(65536),.ss_size=65536};if(ss.ss_sp)sigaltstack(&ss,NULL);
#endif
}
/* The lifted x86 guest depends on gradual underflow. With flush-to-zero
 * enabled in the producer, one of the object transform columns becomes NaN
 * before the CPU renderer ever sees the draw. FPSCR belongs to the thread;
 * don't change the GPU, mixer, video decoding or clock-rate settings here. */
void ot_guest_gradual_underflow(const char *site){
#if defined(VITA) && defined(__arm__)
    U before,after;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(before) : : "memory");
    if(before & (1u<<24)){
        U ieee=before & ~(1u<<24);
        __asm__ volatile("vmsr fpscr, %0" : : "r"(ieee) : "memory");
    }
    __asm__ volatile("vmrs %0, fpscr" : "=r"(after) : : "memory");
    /* Read back the control bit once. Keep rounding, status, DN and exception
       masks untouched. No per-draw or per-vertex overhead. */
    if(site)trace("guest fp %s fpscr=%08x->%08x fz=%u",site,before,after,(after>>24)&1u);
#else
    (void)site;
#endif
}

static void *clock_main(void *arg){
    ot_guest_gradual_underflow("scheduler");
    install_stack_watch();
    Q now=microseconds(),prev=now;
    for(;;){
        boot_tick();
        if(microseconds()-prev>=1000000){
            prev=microseconds();trace("alive kernel %.1fs calls=%llu put=%x get=%x",(prev-now)/1000000.0,(unsigned long long)g_icall_count,R(0xfd800040),R(0xfd800044));
        }
        notify_tick();pause_us(1000);
    }
    return NULL;
}
#ifndef VITA
static void fault(int sig,siginfo_t *info,void *context){
    fprintf(stderr,"fault %d addr=%p ip=%08x sp=%08x eax=%x ebx=%x ecx=%x edx=%x esi=%x edi=%x\n",sig,info->si_addr,guest_ip,g_esp,g_eax,g_ebx,g_ecx,g_edx,g_esi,g_edi);
    _exit(128+sig);
}
#endif
static void *thread_check(void *parent){
    if((void *)&g_eax==parent||g_eax||g_x87_cw!=0x027f)return (void*)1;
    g_eax=0x87654321;return NULL;
}
static int check_registers(void){
    pthread_t test;void *error=NULL;
    g_eax=0x12345678;
    if(pthread_create(&test,NULL,thread_check,(void *)&g_eax)||pthread_join(test,&error))return -1;
    if(error||g_eax!=0x12345678)return -1;
    g_eax=0;return 0;
}
int main(void){
#ifdef VITA
    int pthread_result=pthread_init();
    logfile=fopen(DATA_DIR "boot.log","w");
#ifdef OT_A3
#ifdef OT_EMU_PROBE
    #ifdef OT_MEDIA_LAB
    if(logfile){fputs("Local ARM native media lab\n",logfile);fflush(logfile);}
#else
    if(logfile){fputs("PC emulator capture probe\n",logfile);fflush(logfile);}
#endif
#else
#ifdef OT_MEDIA_LAB
    if(logfile){fputs("Native media candidate entered main\n",logfile);fflush(logfile);}
#else
    if(logfile){fputs("A3 entered main\n",logfile);fflush(logfile);}
#endif
#endif
#else
    if(logfile){fputs("A2 entered main\n",logfile);fflush(logfile);}
#endif
    if(!pthread_result){if(logfile)fputs("pthread init failed\n",logfile);return 22;}
#else
    logfile=stderr;
    static B altbuf[65536];stack_t alt={.ss_sp=altbuf,.ss_size=sizeof(altbuf)};sigaltstack(&alt,NULL);
    struct sigaction sa={.sa_flags=SA_SIGINFO|SA_ONSTACK,.sa_sigaction=fault};
    sigaction(SIGSEGV,&sa,NULL);sigaction(SIGFPE,&sa,NULL);sigaction(SIGBUS,&sa,NULL);sigaction(SIGILL,&sa,NULL);
#endif
#ifdef OT_FAST
#ifdef OT_A3
    trace("OpenTricky/Vita A3: optimized guest, batched GPU, audio queue; stock settings");
#else
    trace("OpenTricky/Vita private fast diagnostic");
#endif
    if(!verify_dispatch()){trace("dispatch integrity failed");stop_game(24);}
    trace("All indirect call targets verified");
#else
    trace("OpenTricky/Vita private development probe A2");
#endif
    if(check_registers()){trace("Guest register isolation failed");stop_game(23);}
    if(check_bank_slot()){trace("Register slot check failed");stop_game(25);}
    trace("Register slot OK");
    trace("Separate guest thread registers OK");
    ram=calloc(1,0x06d00000u);
    if(!ram||prepare_files()||xbe_load()){
        trace("Failed to prepare guest image");return 3;
    }
    g_xbox_mem_offset=(ptrdiff_t)(uintptr_t)ram;
    trace("Guest image loaded; starting audio");
    strmwalk_init();audio_init();
    trace("Audio launched; starting display");
    video_init();pad_init();guest_init();boot_tick();
    pthread_t timer;pthread_attr_t attr;pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr,0x80000);
    if(pthread_create(&timer,&attr,clock_main,NULL))stop_game(6);
    pthread_attr_destroy(&attr);
    ot_guest_gradual_underflow("main");
    trace("CRT clock boot");sub_00160DEE();g_esp=0x4240000-16;
    trace("translated entry");xbe_entry_point();trace("returned");return 0;
}
