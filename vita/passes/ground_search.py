"""hot68.c: the two functions that search for the ground under a rider, taken from recomp_0008.c, with four tests at a time in their loops (console/hot68.h)."""
def make(s):
    F=('0013F480','0013FFA8'); pos=[s.index('\nOT_FAST(sub_%s_b)\n'%f)+1 for f in F]
    def head(end):   # the preprocessor lines outside functions, up to there
        o=[]; inside=False
        for l in s[:end].split('\n'):
            if l.startswith('OT_FAST('): inside=True
            elif l=='}': inside=False
            elif not inside and l.startswith('#'): o.append(l)
        return o
    h=head(pos[0]); assert head(pos[1])[:len(h)]==h; more=head(pos[1])[len(h):]
    def text(i): e=s.index('\n}',pos[i])+3; return s[pos[i]:e]
    def hook(t,label,code): a='\n%s: OT_LOOP();\n'%label; assert t.count(a)==1,label; return t.replace(a,a+code)
    a,b=text(0),text(1); Q='XBOX_PTR(MEM32_P(OT_AT(ebp, 8)))'
    a=hook(a,'loc_0013F5F7','''    if (ot_t68 & 4) { const uint32_t j_ = MEM32_S(OT_SP(esp + 0x44)), n_ = MEM32_P(OT_AT(MEM32(0x1FAF8C), 0x48)) - j_; const uint8_t *const c_ = (const uint8_t *)XBOX_PTR(ecx), *const q_ = (const uint8_t *)%s;
        const uint32_t k_ = h8_pieces(c_, n_, q_); H8_CHECK(for (uint32_t i_ = 0; i_ < k_; i_++) h8_one(c_ + i_ * 0x4C, c_ + i_ * 0x4C + 0xC, q_, 0);)
        if (k_ == n_) goto loc_0013FA15;
        if (k_) { ecx += k_ * 0x4C; MEM32_S(OT_SP(esp + 0x38)) = ecx; MEM32_S(OT_SP(esp + 0x44)) = j_ + k_; edx = MEM32_P(OT_AT(ebp, 8)); } }
'''%Q)
    a=hook(a,'loc_0013F670','''    if (ot_t68 & 4) { const uint32_t l_ = MEM32_S(OT_SP(esp + 0x24)); const int32_t n_ = (int32_t)SMEM16_P(OT_AT(ecx, 0x24)) - (int32_t)ebx; const uint32_t *const p_ = (const uint32_t *)XBOX_PTR(l_); const uint8_t *const q_ = (const uint8_t *)%s;
        if (n_ > 0) { const uint32_t k_ = h8_patches(R8, p_, n_, q_); H8_CHECK(for (uint32_t i_ = 0; i_ < k_; i_++) { const uint8_t *z_ = R8 + (p_[i_] & 0x7ffffff); h8_one(z_ + 0x150, z_ + 0x15C, q_, 0); })
            if (k_) { ebx += k_; MEM32_S(OT_SP(esp + 0x18)) = ebx; MEM32_S(OT_SP(esp + 0x24)) = l_ + k_ * 4; }
            if (k_ == (uint32_t)n_) { edx = MEM32_P(OT_AT(ebp, 8)); goto loc_0013F88F; } } }
'''%Q)
    a=hook(a,'loc_0013F8A4','''    if (ot_t68 & 4) { const uint32_t l_ = MEM32_S(OT_SP(esp + 0x18)) + esi * 4; const int32_t n_ = (int32_t)MEM32_S(OT_SP(esp + 0x40)) - (int32_t)esi; const uint32_t *const p_ = (const uint32_t *)XBOX_PTR(l_); const uint8_t *const q_ = (const uint8_t *)%s;
        if (n_ > 0) { const uint32_t k_ = h8_things(R8, p_, n_, q_); H8_CHECK(for (uint32_t i_ = 0; i_ < k_; i_++) { const uint8_t *z_ = R8 + (p_[i_] & 0x7ffffff); h8_one(z_ + 0x4C, z_ + 0x58, q_, 0); })
            esi += k_; if (k_ == (uint32_t)n_) goto loc_0013F9F4; } }
'''%Q)
    b=hook(b,'loc_00140390','''    if (ot_t68 & 4) { const uint32_t n_ = MEM32_S(OT_SP(esp + 0x3C)), r_ = MEM32_S(OT_SP(esp + 0x2C)), i_ = r_ * n_ + MEM32_S(OT_SP(esp + 0x30)), left_ = n_ * n_ - i_; const uint8_t *const c_ = (const uint8_t *)XBOX_PTR(esi), *const q_ = (const uint8_t *)XBOX_PTR(MEM32_S(OT_SP(esp + 0x18)));
        if (n_ <= 256 && left_ <= 65536) { const uint32_t k_ = h8_cells(c_, left_, q_); H8_CHECK(for (uint32_t x_ = 0; x_ < k_; x_++) h8_one(c_ + x_ * 64 + 0x20, c_ + x_ * 64 + 0x30, q_, *(const uint32_t *)(c_ + x_ * 64 + 0x20) == 0x501502F9);)
            if (k_ == left_) goto loc_00140658;
            if (k_) { const uint32_t to_ = i_ + k_, row_ = to_ / n_; eax = MEM32_S(OT_SP(esp + 0x20)) + k_ * ecx + (row_ - r_) * (MEM32_S(OT_SP(esp + 0x48)) << 4); ebx = MEM32_S(OT_SP(esp + 0x4C)) + eax; edi = ecx + eax; esi += k_ * 64;
                MEM32_S(OT_SP(esp + 0x20)) = eax; MEM32_S(OT_SP(esp + 0x44)) = ebx; MEM32_S(OT_SP(esp + 0x34)) = edi; MEM32_S(OT_SP(esp + 0x38)) = ecx + ebx; MEM32_S(OT_SP(esp + 0x1C)) = esi; MEM32_S(OT_SP(esp + 0x2C)) = row_; MEM32_S(OT_SP(esp + 0x30)) = to_ - row_ * n_; } } }
''')
    a=a.replace('OT_FAST(sub_0013F480_b)','#ifdef OT_T68_CHECK\nOT_FAST(sub_0013F480_n)   /* tr68.inc runs both and compares */\n#else\nOT_FAST(sub_0013F480_b)\n#endif',1)
    return '/* made from the translated game by ground_search.py: never commit */\n'+'\n'.join(h)+'\n#include "hot68.h"\n#define R8 ((const uint8_t *)XBOX_PTR(0))\n'+a+'\n'.join(more)+'\n'+b
