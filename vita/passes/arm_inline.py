"""Cheaper spellings of three helpers in recomp_types.h, same results.

* x87_ret: the Vita build fixes g_x87_ret_mode at 2 (entry.c), so only that branch is left, always inline.
* x87_rint: rounding to nearest without newlib's nearbyint call. Exact for every double.
* address resolver: the two RAM mirrors (0x80000000, 0xF0000000) inline; same result as guest_map_slow (map_check.c).
"""
RET_A = 'static inline void x87_ret(int before, uint32_t site)\n{\n    int mode = g_x87_ret_mode >= 0 ? g_x87_ret_mode : x87_ret_init();\n'
RET_B = 'static inline __attribute__((always_inline)) void x87_ret(int before, uint32_t site)\n{\n    const int mode = 2; /* fixed in entry.c */\n'
RET_D = '    if (mode & 0x300)\n        mode = x87_ret_diag(site, left, mode);\n'
RINT_A = '    default: return nearbyint(v);\n'
RINT_B = '''    default: { /* |v| >= 2^52 has no fraction; below that the sum rounds in the current (nearest) mode */
        double a = fabs(v);
        if (!(a < 4503599627370496.0)) return v;
        __asm__("" : "+w"(a)); a += 4503599627370496.0; __asm__("" : "+w"(a)); a -= 4503599627370496.0;
        return copysign(a, v); }
'''
PAR_A = '(!__builtin_parity(FPU_AH() & (unsigned)(mask)))'
PAR_B = '(!ot_parity(FPU_AH() & (unsigned)(mask)))'  # the builtin is a library call on ARM
PAR_D = '#define FPU_PARITY(mask)'
PAR_E = 'static inline __attribute__((always_inline)) unsigned ot_parity(unsigned v) { v ^= v >> 4; return 0x6996u >> (v & 15u) & 1u; }\n'
MAP_A = '    return guest_map_slow(va);\n}\ntypedef double vdbl'
MAP_B = '''    if (((va >> 26) == 32u || (va >> 26) == 60u) && (va >> 12) != 0x80010u && (va & 0x3ffffffu) >= 0x100u) return va & 0x3ffffffu;
'''


def types(s, mirror=True):
    for a, b in ((RET_A, RET_B), (RET_D, ''), (RINT_A, RINT_B), (PAR_A, PAR_B), (PAR_D, PAR_E + PAR_D)) + (((MAP_A, MAP_B + MAP_A),) if mirror else ()):
        if s.count(a) != 1:
            raise ValueError('helper not found: ' + a[:60])
        s = s.replace(a, b)
    return s
