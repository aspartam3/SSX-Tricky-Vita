"""Opt-in guarded sort specialization for the known USA lifter shapes.

Build only from unmodified inputs; disable by emitting the two originals.
No extra objects, link flags, TLS slots, custom sort algorithm or new guest
data. The existing void(void) API and dispatch table are preserved.
"""
import hashlib,re
_SIGS={
 '000F9560':'af2ee332e001a0e0aa8933d4f1c2f9636edffc44b998f67692be7ffc937d96a6',
 '0015D2D0':'c4672cc7a9f4caeea2e8019997bc9ccb2851c5bc22446c42456a589634c4866c',
 '0015D340':'38bd8ec699f885316e9c01b0a5e4b9f97bba19a6b22402ed00e3dd5a0b3f3abc',
}
_HELPER={'000F9560':'ot_q_compare','0015D2D0':'ot_q_small','0015D340':'ot_q_large'}
_OPT='__attribute__((noinline,noclone,optimize("O2","optimize-sibling-calls"))) '
def _patch(body,va,trace):
    if hashlib.sha256(body.encode('utf-8')).hexdigest()!=_SIGS[va]:
        raise ValueError('Sort specialization rejected changed lifted body: '+va)
    comparator=va=='000F9560'
    signature='void sub_'+va+'(void)'
    helper=_HELPER[va]
    # Pass this thread's existing register bank by pointer, never by value.
    # The generated g_eax etc. macros are late-bound through ot_registers.
    header=('' if comparator else 'static ')+_OPT+'void '+helper+'(GuestRegisters *ot_bank'+('' if comparator else ', int ot_same')+')'
    new=body.replace(signature,header)
    expected={'000F9560':0,'0015D2D0':1,'0015D340':8}[va]
    if new.count('RECOMP_ICALL_SAFE(_icall_tgt, _icall_esp);')!=expected:raise ValueError('Unexpected call sites '+va)
    new=new.replace('RECOMP_ICALL_SAFE(_icall_tgt, _icall_esp);','OT_Q_CALL(_icall_tgt, _icall_esp);')
    new=new.replace('sub_0015D2D0();','ot_q_small(ot_bank, ot_same);')
    if not trace:
        # Keep outer entry/exit markers, call count, all miss/error handling.
        new=re.sub(r'RECOMP_LOC\(0x(?!0015D340|0015D5BC)[0-9A-F]{8}\);','((void)0);',new)
    args='&ot_registers'+('' if comparator else ', recomp_resolve_icall(0x000F9560u)==sub_000F9560')
    pub=_OPT+signature+' { '+helper+'('+args+'); }'
    return '#define ot_registers (*ot_bank)\n'+new+'\n#undef ot_registers\n'+pub+'\n'
def specialize(source,chunk,trace=False):
    if chunk not in (6,10):raise ValueError('Expect 6 or 10')
    if 'ot_q_compare' in source or '#define ot_registers' in source:raise ValueError('Use pristine generated source')
    for va in (('000F9560',) if chunk==6 else ('0015D2D0','0015D340')):
        match=re.search(r'(?ms)^void sub_'+va+r'\(void\)\n\{.*?^\}',source)
        if not match:raise ValueError('Missing expected function: '+va)
        new=_patch(match[0],va,trace)
        if va=='0015D2D0':
            # The target table is immutable post-boot. The per-call VA check
            # still handles all other comparators, both valid and invalid.
            ring=('g_icall_trace[g_icall_trace_idx & (ICALL_TRACE_SIZE-1)] = (target); g_icall_trace_idx++; ' if trace else '')
            new=('extern void ot_q_compare(GuestRegisters *);\n'
                 '#define OT_Q_CALL(target,saved) do { '
                 'if (ot_same && (target)==0x000F9560u) { '+ring+
                 'g_icall_count++; ot_q_compare(ot_bank); '
                 '} else { RECOMP_ICALL_SAFE((target),(saved)); } } while(0)\n')+new
        if va=='0015D340':new+='#undef OT_Q_CALL\n'
        source=source[:match.start()]+new+source[match.end():]
    return source

