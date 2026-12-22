/* Real program-counter samples of the main game thread, taken from core 3 (needs CapUnlocker; does nothing without it), and CPU time per
 * thread. The method (suspend for VM, find the context layout with a spinning thread) is the one described in NFSUG2_VITA (MIT). */
int sceKernelSuspendThreadForVM(SceUID id);int sceKernelResumeThreadForVM(SceUID id);int sceKernelGetThreadContextForVM(SceUID id,void *cpu,void *vfp);
SceUID __real_sceKernelCreateThread(const char *n,SceKernelThreadEntry e,int p,SceSize s,SceUInt a,int c,const SceKernelThreadOptParam *o);
static struct {SceUID id;void *entry;Q last;} pc_thr[48];static _Atomic U pc_nthr;
SceUID __wrap_sceKernelCreateThread(const char *n,SceKernelThreadEntry e,int p,SceSize s,SceUInt a,int c,const SceKernelThreadOptParam *o){
 SceUID id=__real_sceKernelCreateThread(n,e,p,s,a,c,o);
 if(id>=0){U i=atomic_fetch_add(&pc_nthr,1);if(i<48){pc_thr[i].entry=(void*)e;pc_thr[i].id=id;}}
 return id;
}
enum {PC_MAX=32768};
volatile SceUID ot_gpu_timer=-1; /* set by gputime.inc: stays on core 3 */
volatile SceUID ot_draw_thread; /* set by gpu.c: the drawing thread, sampled as zone 4 */
static U pc_buf[PC_MAX][3],pc_ctx[128],pc_vfp[512],pc_size,pc_vsize,pc_word,pc_fail;static _Atomic U pc_n;static volatile U pc_spin=1;
__attribute__((noinline)) static void pc_loop(void){while(pc_spin);}
static volatile U pc_spun;
static int pc_spinner(SceSize n,void *a){pc_spun=1;pc_loop();return 0;}
static int pc_get(SceUID id){pc_ctx[0]=pc_size;if(pc_vsize)pc_vfp[0]=pc_vsize;return sceKernelGetThreadContextForVM(id,pc_ctx,pc_vsize?pc_vfp:NULL);}
static int pc_calibrate(void){
 SceUID t=__real_sceKernelCreateThread("ot_pc_cal",pc_spinner,160,0x1000,0,0x40000,NULL);if(t<0||sceKernelStartThread(t,0,NULL)<0)return -1;
 int rc=-1;U waited=0;
 while(!pc_spun&&waited<10000){sceKernelDelayThread(5000);waited+=5;}
 for(U tries=0;tries<20&&!pc_word;tries++){ /* the thread may not have reached its loop yet */
 sceKernelDelayThread(5000);
 rc=sceKernelSuspendThreadForVM(t);
 if(rc>=0){
  rc=-1;
  for(U v=0;v<2&&rc<0;v++)for(U c=4;c<=sizeof pc_ctx;c+=4){pc_size=c;pc_vsize=v?0:268;rc=pc_get(t);if(rc>=0)break;}
  sceKernelResumeThreadForVM(t);
  const U at=(U)(uintptr_t)pc_loop&~1u;
  if(rc>=0)for(U i=2;i<pc_size/4&&!pc_word;i++)if((pc_ctx[i]&~1u)-at<16)pc_word=i; /* 16: the loop alone. Its caller is next in memory, and lr points there */
 }
 }
 trace("PCS calibration rc=%08x size=%u/%u pc_word=%u loop=%p",(U)rc,pc_size,pc_vsize,pc_word,(void*)pc_loop);
 if(pc_word)trace("PCS pc=%08x lr=%08x sp=%08x",pc_ctx[pc_word],pc_ctx[pc_word-1],pc_ctx[pc_word-2]);
 trace("PCS spinner runs=%u after about %u ms%s",pc_spun,waited,pc_word?"":", NO RECORDING");
 pc_spin=0;return pc_word?0:-1;
}
static int pc_one(SceUID t,U z,U k){
 SceKernelThreadInfo i={.size=sizeof i};
 if(sceKernelGetThreadInfo(t,&i)<0)return 0;
 if(i.status&(SCE_THREAD_WAITING|SCE_THREAD_STANDBY)){pc_buf[k][0]=pc_buf[k][1]=0;pc_buf[k][2]=z;return 1;}
 if(sceKernelSuspendThreadForVM(t)<0){pc_fail++;return 0;}
 int rc=pc_get(t);sceKernelResumeThreadForVM(t);
 if(rc<0){pc_fail++;return 0;}
 pc_buf[k][0]=pc_ctx[pc_word]&~1u;pc_buf[k][1]=pc_ctx[pc_word-1]&~1u;pc_buf[k][2]=z;return 1;
}
#ifdef OT_STACKS
/* The main thread's chain of calls. It is stopped only while its registers and stack are copied; what on the stack is a return address is found out afterwards.
 * Record: pc, lr, zone | waiting<<7 | kind<<8 | calls<<16, then the return addresses, innermost first. */
extern void _init(void);extern const B __exidx_start[];
#define ST_WORDS (1u<<19)
#define ST_COPY 1536u
static U st_buf[ST_WORDS],st_copy[ST_COPY],st_lo,st_hi,st_base[5],st_top[5],st_deep,st_lost,st_odd;static _Atomic U st_n;
static int st_is_call(U v){
 if(!(v&1)||v-1<st_lo+4||v>=st_hi)return 0;
 const uint16_t *p=(const uint16_t*)(uintptr_t)(v-1);const U a=p[-2],b=p[-1];
 return ((a&0xf800)==0xf000&&((b&0xd000)==0xd000||(b&0xd001)==0xc000))||(b&0xff87)==0x4780;
}
static int st_one(SceUID t,U z,int idle){    /* idle: also when the thread waits. 0 = it waits and nothing was put down */
 const U q=z>3?z-3:0,when=(U)microseconds();const U at=atomic_load_explicit(&st_n,memory_order_acquire);if(at+400>ST_WORDS){st_lost++;return 1;}
 SceKernelThreadInfo i={.size=sizeof i};if(sceKernelGetThreadInfo(t,&i)<0)return 1;
 if(!st_top[q]){st_base[q]=(U)(uintptr_t)i.stack;st_top[q]=st_base[q]+i.stackSize;st_lo=(U)(uintptr_t)_init&~1u;st_hi=(U)(uintptr_t)__exidx_start;trace("STK zone %u thread %s stack %x-%x code %x-%x",z,i.name,st_base[q],st_top[q],st_lo,st_hi);}
 U pc=0,lr=0,sp,kind=0,w=0;
 if(i.status&(SCE_THREAD_WAITING|SCE_THREAD_STANDBY)){if(!idle)return 0;w=1;kind=q?0:mw_kind;sp=kind?mw_sp:0;}
 else{
  if(sceKernelSuspendThreadForVM(t)<0){pc_fail++;return 1;}
  const int rc=pc_get(t);if(rc<0){sceKernelResumeThreadForVM(t);pc_fail++;return 1;}
  pc=pc_ctx[pc_word];lr=pc_ctx[pc_word-1];sp=pc_ctx[pc_word-2];kind=q?0:mw_kind;
 }
 U n=0;if(sp>=st_base[q]&&sp<st_top[q]&&!(sp&3)){n=(st_top[q]-sp)/4;if(n>st_deep)st_deep=n;if(n>ST_COPY)n=ST_COPY;memcpy(st_copy,(const void*)(uintptr_t)sp,n*4);}else if(sp)st_odd++;
 if(!w)sceKernelResumeThreadForVM(t);
 U *o=st_buf+at,k=0;for(U j=0;j<n&&k<390;j++)if(st_is_call(st_copy[j]))o[4+k++]=st_copy[j];
 o[0]=pc;o[1]=lr;o[2]=z|w<<7|(kind|sj_cls(ot_sj_mode)<<4)<<8|k<<16;o[3]=when;atomic_store_explicit(&st_n,at+4+k,memory_order_release);return 1;
}
static void st_flush(U phase){                    /* pc_go is off again when this runs, or a phase began: one sample may still be on its way */
 static U opened;if(!opened||atomic_load(&st_n)){
  sceKernelDelayThread(5000);const U n=atomic_load_explicit(&st_n,memory_order_acquire);
  SceUID f=sceIoOpen("ux0:/data/SSXTricky/stk.bin",SCE_O_WRONLY|SCE_O_CREAT|(opened?SCE_O_APPEND:SCE_O_TRUNC),0666);opened=1;
  if(f>=0){const U h[4]={0x324b5453,phase,n,(U)(uintptr_t)pc_loop&~1u};if(n){sceIoWrite(f,h,sizeof h);sceIoWrite(f,st_buf,n*4);}sceIoClose(f);}
  trace("STK phase=%u words=%u deepest=%u lost=%u odd=%u fail=%u",phase,n,st_deep,st_lost,st_odd,pc_fail);st_lost=0;atomic_store_explicit(&st_n,0,memory_order_release);
 }
}
#endif
extern volatile SceUID ot_refill_thread;
static volatile U pc_go; /* set 70 s into a race: sampling stops the game thread a thousand times a second and would spoil the timing before */
static int pc_sampler(SceSize n,void *arg){
 trace("PCS on core %d",sceKernelGetCpuId());
 if(pc_calibrate()<0)return 0;
 for(;;){
  sceKernelDelayThread(pc_go?970:200000);if(!pc_go)continue;
#ifdef OT_STACKS
  {static U turn;const U zs=atomic_load_explicit(&tz_now,memory_order_relaxed);turn++;   /* main, main, main, drawing, main, main, main, core 3 */
   {const U turn_=turn&3?1:turn>>1&2;
#define turn turn_
   if(turn&1)st_one(otfp_main,zs&3,1);
   else if(turn&2){if(ot_draw_thread>0)st_one(ot_draw_thread,4,1);}
   else if(late_tid>0&&(sj_tid<0||!st_one(sj_tid,5,0)))st_one(late_tid,6,1);
#undef turn
   }continue;}
#endif
  U z=atomic_load_explicit(&tz_now,memory_order_relaxed),k=atomic_load_explicit(&pc_n,memory_order_acquire);
  if(!z||k>=PC_MAX)continue;
  if(pc_one(otfp_main,z,k)){k++;}
  if(ot_draw_thread>0&&k<PC_MAX&&pc_one(ot_draw_thread,4,k)){k++;}
  atomic_store_explicit(&pc_n,k,memory_order_release);
 }
}
static void pc_flush(U phase,U span){
 static U opened;U n=atomic_load_explicit(&pc_n,memory_order_acquire);
 if(n){
  SceUID f=sceIoOpen("ux0:/data/SSXTricky/pcs.bin",SCE_O_WRONLY|SCE_O_CREAT|(opened?SCE_O_APPEND:SCE_O_TRUNC),0666);opened=1;
  if(f>=0){U h[4]={0x32534350,phase,n,(U)(uintptr_t)pc_loop&~1u};sceIoWrite(f,h,sizeof h);sceIoWrite(f,pc_buf,n*12);sceIoClose(f);}
  atomic_store_explicit(&pc_n,0,memory_order_release);
 }
 char l[700];U at=0,k=atomic_load(&pc_nthr);if(k>48)k=48;
 for(U j=0;j<k;j++){
  SceKernelThreadInfo i={.size=sizeof i};if(sceKernelGetThreadInfo(pc_thr[j].id,&i)<0)continue;
  U p=(U)((i.runClocks-pc_thr[j].last)*1000/(span?span:1));pc_thr[j].last=i.runClocks;
  if(p>=5&&at<sizeof l-60)at+=snprintf(l+at,sizeof l-at," %s@%08x=%u.%u%%/c%d",i.name,(U)(uintptr_t)pc_thr[j].entry,p/10,p%10,(int)i.lastExecutedCpuId);
 }
 l[at]=0;SceKernelThreadInfo m={.size=sizeof m};static Q last;sceKernelGetThreadInfo(otfp_main,&m);U p=(U)((m.runClocks-last)*1000/(span?span:1));last=m.runClocks;
 trace("THREADS phase=%u samples=%u fail=%u main=%u.%u%%/c%d%s",phase,n,pc_fail,p/10,p%10,(int)m.lastExecutedCpuId,l);
}
static void pc_start(void){
 SceUID t=__real_sceKernelCreateThread("ot_pcs",pc_sampler,64,0x4000,0,0x80000,NULL);
 if(t<0||sceKernelStartThread(t,0,NULL)<0)trace("PCS unavailable %08x",(U)t);
}
