"""Resolve guest RAM addresses with one 27-bit mask in ordinary game code.

guest_map_slow folds the 0x80000000 and 0xF0000000 RAM mirrors onto 0..64 MiB; all other memory in use
(heap spill, TIBs, imports) lies below 0x04C00000. So va & 0x07FFFFFF equals the full resolver for every
address except page 0 (first 256 bytes), the kernel header page 0x80010xxx and the device windows.

Functions that can touch those keep the full resolver:
  * everything from the D3D section up (D3D, D3DX, XGRPH, DSOUND, XPP), which owns the devices
  * any function with a literal 0xFDxxxxxx / 0xFExxxxxx / 0xFF00xxxx / 0x80010xxx address
  * any function with a literal null-page operand, MEM32(0x04) and the like
  * functions listed in ram_mask_checked.txt, found by running a --ram-mask-check build
Hand-written code always uses the full resolver.
"""
import re
from pathlib import Path
LIB_START = 0x166F80
SPECIAL = re.compile(r'0x(?:F[DE][0-9A-F]{6}|FF00[0-9A-F]{4}|80010[0-9A-F]{3})u?\b', re.I)
NULL_PAGE = re.compile(r'\b(?:S?MEM\w+|XMMM|XBOX_PTR)\(\s*(?:0x0*[0-9A-F]{1,2}|\d{1,2})u?\s*\)', re.I)
NOT_ADDRESS = {'0xfeeefeee'}
DEF = re.compile(r'^(?:[A-Za-z_][\w \*]*?)\b(\w+)\([^;{}]*\)\s*\n?\{', re.M)

def listed():
    p = Path(__file__).with_name('ram_mask_checked.txt')
    return {int(l.split('#')[0], 16) for l in p.read_text().splitlines() if l.split('#')[0].strip()} if p.exists() else set()

def header(s, check):
    a = s.index('#define XBOX_PTR(addr)')
    b = s.index('\n', s.index('g_xbox_mem_offset)', a))
    fast = ('''extern void ram_mask_report(const char *, uint32_t);
static inline __attribute__((always_inline)) uint32_t guest_map_ram(uint32_t va, const char *fn) {
    uint32_t p = xbox_resolve_uncached_alias(va);
    if (__builtin_expect(p != (va & 0x07ffffffu), 0)) ram_mask_report(fn, va);
    return p;
}
#define OT_MAP_RAM(va) guest_map_ram((va), __func__)
''' if check else '#define OT_MAP_RAM(va) ((uint32_t)(va) & 0x07ffffffu)\n')
    if check:  # a plain vldr/vstr faults on ARM unless the address is word aligned: report any that is not
        for n, t in (('MEMF', 'vf32'), ('MEMD', 'vdbl')):
            s, k = re.subn(r'#define %s\(addr\)\s+\(\*\(volatile %s \*\)XBOX_PTR\(addr\)\)' % (n, t),
                           '#define %s(addr) (*(volatile %s *)XBOX_PTR(guest_float((uint32_t)(addr), __func__)))' % (n, t), s)
            if k != 1: raise ValueError(n + ' definition not found')
        fast = '''extern void ram_float_report(const char *, uint32_t);
static inline __attribute__((always_inline)) uint32_t guest_float(uint32_t va, const char *fn) {
    if (__builtin_expect(va & 3, 0)) ram_float_report(fn, va);
    return va;
}
''' + fast
        s += '''
#include <string.h>
extern void ram_overlap_report(const char *, uint32_t);
/* Bulk copies whose ranges overlap: an inlined copy, the library and x86 rep movs all differ there. */
static inline void *guest_copy(void *d, const void *p, size_t n, const char *fn) {
    uintptr_t x = (uintptr_t)d, y = (uintptr_t)p;
    if (n && x != y && (x > y ? x - y : y - x) < n) ram_overlap_report(fn, (uint32_t)n);
    return __builtin_memcpy(d, p, n);
}
#define memcpy(d, p, n) guest_copy((void *)(d), (const void *)(p), (n), __func__)
'''
    return s[:a] + fast + '''#define OT_MAP(va) xbox_resolve_uncached_alias(va)
#define XBOX_PTR(addr) ((uintptr_t)OT_MAP((uint32_t)(addr)) + g_xbox_mem_offset)''' + s[b:]

def transform(text):
    keep = listed(); out = []; pos = 0; masked = False; n = [0, 0]
    defs = list(DEF.finditer(text))
    for i, m in enumerate(defs):
        name = m.group(1); want = False
        if re.fullmatch(r'sub_[0-9A-F]{8}', name):
            va = int(name[4:], 16)
            body = text[m.start():defs[i + 1].start() if i + 1 < len(defs) else len(text)]
            code = re.sub(r'/\*.*?\*/|//[^\n]*|RECOMP_LOC\([^)]*\)', '', body, flags=re.S)
            special = any(x.lower().rstrip('u') not in NOT_ADDRESS for x in SPECIAL.findall(code)) or bool(NULL_PAGE.search(code))
            want = va < LIB_START and va not in keep and not special
            n[want] += 1
        if want != masked:
            out += [text[pos:m.start()], '#undef OT_MAP\n#define OT_MAP(va) %s(va)\n' % ('OT_MAP_RAM' if want else 'xbox_resolve_uncached_alias')]
            pos = m.start(); masked = want
    return ''.join(out) + text[pos:], n
