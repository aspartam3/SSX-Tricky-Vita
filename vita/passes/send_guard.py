"""Guards for sending a picture on its own core: while a second thread sends the lists of a picture, the main thread goes on with the next game step.
Where it enters the Direct3D library, free or a large memset, it waits for the end of the sending first (console/late.inc)."""
import re
HEADER='''#ifndef OT_LGUARD /* T50: the main thread enters this function while its lists are still being sent: it waits for the end first. Has an output, so it is no volatile asm: that would count as an exit and the profile would not fit. */
extern GuestRegisters *volatile ot_late_bank;
#define OT_LGUARD(f) __asm__("ldr ip, [%2]\\n\\tcmp ip, %1\\n\\titt eq\\n\\tmoveq ip, %0\\n\\tbleq " f : "+r"(rl_esp) : "r"(rl_bank), "r"(&ot_late_bank) : "ip", "lr", "cc", "memory")
#endif
'''
def unit(s):
    n=0
    def f(m):
        nonlocal n
        v=int(m[1],16); g='ot_late_guard' if 0x166F80<=v<0x1776D8 or v==0x150950 else 'ot_late_guard_set' if v==0x150DB0 else None
        if not g: return m[0]
        n+=1
        if v==0x16B070:   # lock a vertex buffer: the game step does it in most pictures (crowd, snow). A buffer the sending has nothing to do with needs no wait.
            return m[0]+' if (__builtin_expect(ot_late_bank == rl_bank, 0)) { extern uint32_t ot_late_lock(uint32_t vb, uint32_t flags); const uint8_t *const ls = NP(rl_esp); const uint32_t lv = NO(ls, 4); if (ot_late_lock(lv, ls[20])) { const uint32_t la = (NO(NP(lv), 4) | 0x80000000u) + NO(ls, 8), lo = NO(ls, 16); NW(lo) = la; rl_bank->reg_ecx = lo; ND_RET(la, 24); } }'
        return m[0]+' OT_LGUARD("%s");'%g
    s=re.sub(r'^OT_FAST\(sub_([0-9A-F]{8})_b\)\n\{',f,s,flags=re.M)
    return s,n
