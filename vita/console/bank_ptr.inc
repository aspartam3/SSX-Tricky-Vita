/* Support for bank_ptr.py. Included by entry.c right after the register bank's definition. */
#ifdef OT_BANK_PTR
#ifndef VITA
__thread GuestRegisters *ot_bank_tls;
#endif
/* First translated function on a thread: find the bank the slow way once and remember it for this thread. */
__attribute__((noinline,cold)) GuestRegisters *ot_bank_first(void){
    return *ot_bank_slot()=&ot_registers;
}
/* The computed slot must be the system's own slot for this key, free, and separate for each thread. */
static void *bank_slot_thread(void *parent){
#ifdef VITA
    if((void *)ot_bank_slot()!=sceKernelGetTLSAddr(OT_BANK_KEY))return (void *)1;
#endif
    if((void *)ot_bank_slot()==parent||*ot_bank_slot())return (void *)1;
    if(ot_bank_first()!=&ot_registers||*ot_bank_slot()!=&ot_registers)return (void *)1;
    return NULL;
}
static int check_bank_slot(void){
    pthread_t test;void *error=NULL;
    if(bank_slot_thread(NULL))return -1;
    if(pthread_create(&test,NULL,bank_slot_thread,(void *)ot_bank_slot())||pthread_join(test,&error))return -1;
    return error||*ot_bank_slot()!=&ot_registers?-1:0;
}
#endif
#ifdef OT_BANK_MIMIC
/* PC ARM measurement only: the same calls, loads and barrier as Vita's __emutls_get_address down to the system's
 * slot function (A6-T6 disassembly). Built as separate functions, like the library. */
typedef struct MimicKey {struct MimicKey *next;void *key;void *value;} MimicKey;
static __thread MimicKey mk_last,mk_first;static __thread void *mk_array[4];static __thread void *mk_reent[4];
static __thread void *mk_slot[4];static unsigned mk_index;static void *mk_key=&mk_index;static void *mk_key2=&mk_key;
__thread unsigned ot_mimic_calls;
#define MK __attribute__((noinline,noclone,noipa))
MK static void *mk_tlsaddr(int k){char *tp;__asm__ volatile("mrc p15, 0, %0, c13, c0, 3":"=r"(tp));__asm__ volatile("":"+r"(tp),"+r"(k));return &mk_slot[k&3];}
MK static void *mk_stub(int k){return mk_tlsaddr(k);}
MK static void *mk_reent_for(int t){void *volatile pad[34];__asm__ volatile("":::"r4","r5","r6","r8","r9","r10","memory");(void)pad;if(t)return 0;void **p=mk_stub(1);return *p;}
MK static char *mk_tls_data(int t){return (char *)mk_reent_for(t);}
MK static void *mk_os_get(void *key){MimicKey *p=*(MimicKey **)mk_tls_data(0);while(p){if(p->key==key)return p->value;p=p->next;}return NULL;}
MK static void *mk_getspecific(void **key){return key?mk_os_get(*key):NULL;}
MK static void *mk_gthread_get(void **key){__asm__ volatile("");void *r=mk_getspecific(key);__asm__ volatile("");return r;}
MK static int mk_active(void){return mk_key!=0;}
MK static GuestRegisters *mk_fill(void){
    mk_index=1;mk_last=(MimicKey){0,mk_key,mk_array};mk_first=(MimicKey){&mk_last,mk_key2,0};mk_reent[0]=&mk_first;mk_slot[1]=mk_reent;
    mk_array[0]=(void *)3;mk_array[1]=&ot_registers;return &ot_registers;
}
__attribute__((noinline,noclone)) GuestRegisters *ot_emutls_mimic(void){
    static __thread int ready;if(__builtin_expect(!ready,0)){ready=1;return mk_fill();}
    if(!mk_active())return &ot_registers;
    unsigned i=*(volatile unsigned *)&mk_index;__asm__ volatile("dmb ish":::"memory");
    void **a=mk_gthread_get(&mk_key);
    if(!a||(uintptr_t)a[0]<i)return mk_fill();
    if(OT_BANK_COUNT)ot_mimic_calls++;
    return a[i]?(GuestRegisters *)a[i]:&ot_registers;
}
#endif
