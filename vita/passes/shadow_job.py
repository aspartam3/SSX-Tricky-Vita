"""Shadow volumes of the riders on another core.

sub_001033D0 moves a rider's shadow vertices into view space and sub_000FB8C0 finds the outline edges. The results (vertices, index list, edge count)
are read when the volume is drawn, in sub_000FF3D0, and the vertices also when the rider's body is drawn (sub_001005D1). So the work is handed to a helper (shadow_job.inc) with copies of everything that
is reused for the next rider, and waited for before the first reader (sub_000FF3D0, and sub_0016A3D0 = SetStreamSource for the buffer it binds),
at the end of a frame (sub_000FF680) and before the source vertices change (sub_001033D0, 00103AE0, 00104781).
"""
import re

DECL = '''extern volatile uint32_t ot_shadow_open; extern uint32_t ot_shadow_mats, ot_shadow_nmat; int ot_shadow_begin(uint32_t bytes); uint32_t ot_shadow_list(uint32_t now); void ot_shadow_join(void); void ot_shadow_join_src(uint32_t src); void ot_shadow_join_vb(uint32_t vb);
void ot_shadow_post(uint32_t obj, uint32_t src, uint32_t bytes, uint32_t dst); void ot_shadow_check(uint32_t obj, uint32_t src, uint32_t bytes, uint32_t dst);
'''
JOIN = '    if (__builtin_expect(ot_shadow_open != 0, 0)) ot_shadow_join();\n'


def once(body, old, new):
    if body.count(old) != 1:
        raise ValueError('text not recognised: ' + old[:80])
    return body.replace(old, new)


def unit(text):
    """(new text, number of functions changed)."""
    n = 0
    for f in ('sub_000FB8C0', 'sub_000FDF30', 'sub_000FF3D0', 'sub_000FF680', 'sub_00103AE0', 'sub_00104781', 'sub_0016A3D0', 'sub_001033D0'):
        i = text.find('void %s(void)\n{' % f)
        if i < 0:
            continue
        j = text.index('\n}\n', i); body = text[i:j]; n += 1
        if f == 'sub_000FB8C0':   # the game switches between an object's two edge lists and back during a frame: the helper uses the one of the hand-over
            body, k = re.subn(r'(eax = )(MEM32\w*\([^;]*0x196008\)*)(;)', r'\1ot_shadow_list(\2)\3', body)
            if k != 2:
                raise ValueError('edge list selection not recognised')
        elif f == 'sub_000FDF30':   # blends the rider's matrices; the vertices point into this list, which is written again for the next rider
            at = '\nloc_000FDF49: ;\n    eax = MEM32_P(OT_AT(ebp, 0x14));\n'; body = once(body, at, at + '    ot_shadow_mats = esi; ot_shadow_nmat = eax;\n')
        elif f == 'sub_0016A3D0':
            at = '    ebx = MEM32_S(OT_SP(esp + 0xC));\n'; body = once(body, at, at + '    if (__builtin_expect(ot_shadow_open != 0, 0)) ot_shadow_join_vb(ebx);\n')
        elif f in ('sub_00103AE0', 'sub_00104781'):
            at = '    ebp = g_seh_ebp; \n'; body = once(body, at, at + JOIN)
        elif f != 'sub_001033D0':
            at = 'loc_%s: ;\n' % f[4:]; body = once(body, at, at + JOIN)
        else:
            body = once(body, '    int _flags = 0; \n', '    int _flags = 0; \n    int sj_ = 0; \n')
            body = once(body, 'loc_00103462: ;\n', 'loc_00103462: ;\n    if (ot_shadow_open) ot_shadow_join_src(MEM32_P(OT_AT(edx, 0x54)));\n')
            body = once(body, '    if ((int32_t)(edi - eax) > 64 && ', '    if ((sj_ = ot_shadow_begin(edi - eax)) == 1) goto loc_0010364E;\n    if ((int32_t)(edi - eax) > 64 && ')
            m = re.search(r'PUSH32\(esp, 0x1C0AA0\);\n    g_seh_ebp = ebp; PUSH32\(esp, 0\); (\{ RL_SAVE_M\(127\);[^\n]*? sub_000FB8C0\(\); RL_LOAD_M\(127\);[^\n}]*\})', body)
            if not m:
                raise ValueError('call of sub_000FB8C0 not recognised')
            a = 'MEM32(0x1EABFC), MEM32(0x1EABF8), MEM32(0x1EAB20)'
            body = (body[:m.start(1)] + '{ const uint32_t so_ = ecx; if (sj_ == 1) { ot_shadow_post(so_, %s); esp += 12; } else { ' % a + m[1] + ' if (sj_ == 2) ot_shadow_check(so_, %s); } }' % a + body[m.end(1):])
        text = text[:i] + body + text[j:]
    if n:
        inc = '#include "hot_loops.h"\n'; at = text.index(inc) + len(inc); text = text[:at] + DECL + text[at:]
    return text, n
