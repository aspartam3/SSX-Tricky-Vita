"""The game's SSE cache hints, which the translation dropped. Operands decoded from the USA disc's program, in order."""
import re
HINTS = {'sub_0003ADB0': ['ecx', 'ecx + 16', 'ecx + 32', 'ecx + 48'],
         'sub_0004AF10': ['ecx', 'ecx + 16', 'ecx + 32', 'ecx + 48'],
         'sub_000FB8C0': ['eax + 8', 'eax + 20'],
         'sub_001033D0': ['eax + 32', 'eax + 64', 'esi', 'esi + 32', 'eax'],
         'sub_00169AA0': ['esi + 60', 'esi + 92', 'esi + 64', 'esi + 96']}

def unit(text):
    n = 0
    for f, ops in HINTS.items():
        i = text.find('void %s(void)\n{' % f)
        if i < 0:
            continue
        j = text.index('\n}', i); it = iter(ops)
        body, k = re.subn(r'^    \(void\)0; (/\* prefetch)', lambda m: '    OT_HINT(%s); %s' % (next(it), m[1]), text[i:j], flags=re.M)
        if k != len(ops):
            raise ValueError(f)
        text = text[:i] + body + text[j:]; n += k
    if n:  # pld never faults
        at = text.index('#include "regs_local.h"\n') + len('#include "regs_local.h"\n')
        text = text[:at] + '#define OT_HINT(a) __builtin_prefetch((const void *)XBOX_PTR(a))\n' + text[at:]
    return text, n
