"""Reach the guest register bank without Vita GCC's emulated TLS lookup.

vitasdk GCC has no native thread-local storage: every function that names a __thread variable calls
__emutls_get_address (about 80 instructions in nine nested calls, with a barrier). Nearly every translated
function does that once. This pass keeps the storage (ot_registers) where it is, so hand-written code is
unchanged, and caches its address in one of the system's per-thread slots, which translated code reads with two
instructions. An empty slot (a thread's first translated function) takes the old lookup once.

  slot(key) = TPIDRURO - 0x800 + 4 * key      same as sceKernelGetTLSAddr(key); entry.c checks this at start-up

Modes: 'slot'  = the new access path. On PC ARM builds the same instruction shape through native TLS.
       'mimic' = PC ARM builds only: the old code with a stand-in for Vita's lookup chain, because native TLS there
                 costs almost nothing and hides this difference.
"""
import re
KEY = 0xD3  # newlib uses 0x89; system libraries use keys below 0x50 (Vita3K's table). Checked to be empty at start-up.
DECL = 'extern __thread GuestRegisters ot_registers;\n'

SLOT = '''#define OT_BANK_PTR 1
#define OT_BANK_KEY 0x%x
extern GuestRegisters *ot_bank_first(void);
#ifdef __vita__
static inline __attribute__((always_inline)) GuestRegisters **ot_bank_slot(void) {
    char *tp; __asm__("mrc p15, 0, %%0, c13, c0, 3" : "=r"(tp));
    return (GuestRegisters **)(tp - 0x800 + 4 * OT_BANK_KEY);
}
#else
extern __thread GuestRegisters *ot_bank_tls;
static inline __attribute__((always_inline)) GuestRegisters **ot_bank_slot(void) { return &ot_bank_tls; }
#endif
#ifdef RECOMP_GENERATED_CODE
static inline __attribute__((always_inline)) GuestRegisters *ot_bank_get(void) {
    GuestRegisters *p = *ot_bank_slot();
    return __builtin_expect(p != 0, 1) ? p : ot_bank_first();
}
#define ot_registers (*ot_bank_get())
#endif
''' % KEY
MIMIC = '''#define OT_BANK_MIMIC 1
#ifdef __vita__
#error PC measurement only
#endif
#ifdef RECOMP_GENERATED_CODE
extern __attribute__((const)) GuestRegisters *ot_emutls_mimic(void);
#define ot_registers (*ot_emutls_mimic())
#endif
'''


def types(src, mode='slot'):
    if src.count(DECL) != 1:
        raise ValueError('needs the fast register bank')
    return src.replace(DECL, DECL + (SLOT if mode == 'slot' else MIMIC))


def header(text):
    """regs_local.h: one pointer per function, used by every register load and store."""
    out, n = [], 0
    for l in text.split('\n'):
        if re.match(r'static inline .* uint32_t \*rl_\w+_p\(void\)', l):
            n += 1; continue
        l, k = re.subn(r'\*rl_(\w{3})_p\(\)', r'rl_bank->reg_\1', l); n += k
        if l.startswith('#define RL_ENTER() uint32_t '):
            l = l.replace('RL_ENTER() ', 'RL_ENTER() GuestRegisters *const rl_bank = ot_bank_get(); ', 1); n += 100
        out.append(l)
    if n != 7 + 21 + 100:
        raise ValueError('unexpected regs_local.h shape %d' % n)
    # Inside translated functions every other thread field (xmm, x87, flags) goes through the same pointer.
    return '\n'.join(out) + '#undef ot_registers\n#define ot_registers (*rl_bank)\n'


def unit(text):
    """A6's sort blocks redefine ot_registers for themselves; put the macro back after each."""
    a, b = '#define ot_registers (*ot_bank)\n', '#undef ot_registers\n'
    if text.count(a) != text.count(b):
        raise ValueError('register-bank blocks')
    return text.replace(b, b + '#define ot_registers (*ot_bank_get())\n').replace(a, '#undef ot_registers\n' + a)
