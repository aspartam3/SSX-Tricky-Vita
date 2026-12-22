"""Locked 30 pictures a second: the main loop sub_000AA1A0 asks ot_tick_gate (pace30.inc) how many 60 Hz steps to run before the next picture."""

DECL = 'uint32_t ot_tick_gate(uint32_t made, uint32_t run, uint32_t size);\n'


def once(body, old, new):
    if body.count(old) != 1:
        raise ValueError('text not recognised: ' + old[:80])
    return body.replace(old, new)


def unit(text):
    """(new text, number of functions changed)."""
    i = text.find('void sub_000AA1A0(void)\n{')
    if i < 0:
        return text, 0
    j = text.index('\n}\n', i); body = text[i:j]
    body = once(body, '    int _flags = 0; \n', '    int _flags = 0; \n    uint32_t ot_due = 0, ot_ran = 0; \n')
    at = 'loc_000AA238: ;\n    ecx = MEM32_P(OT_AT(esi, 0x28));\n'
    body = once(body, at, at + '    ot_due = ot_tick_gate(MEM32_P(OT_AT(ecx, 0x10)), MEM32_P(OT_AT(ecx, 0xC)), MEM32_P(OT_AT(ecx, 8))); ot_ran = 0;\n    if (!ot_due) goto loc_000AA276;\n')
    at = 'loc_000AA266: ;\n'
    body = once(body, at, at + '    if (++ot_ran >= ot_due) goto loc_000AA276;\n')
    text = text[:i] + body + text[j:]
    at = text.index('void sub_')   # first function of the file
    return text[:at] + DECL + text[at:], 1
