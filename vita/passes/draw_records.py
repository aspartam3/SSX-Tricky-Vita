"""Short records in place of Xbox commands: after the first draw of a run, the functions that draw objects (sub_000FFDC0) and terrain (sub_000F8F10) hand the rest of the run
to ot_bp_objects / ot_bp_terrain / ot_bp_far, which write one short record per draw into the command buffer. The drawing thread turns them into sceGxm draws (renderer/bypass.inc)."""
def _in(s,f,a,b):
    i=s.index('OT_FAST(sub_%s_b)\n{'%f); j=s.index('\n}\n',i); t=s[i:j]; assert t.count(a)==1,(f,t.count(a),a); return s[:i]+t.replace(a,b)+s[j:]
def objects(s):          # recomp_0006.c; the line numbers belong to the recorded profile, so no line is added
    n0=s.count("\n")
    D='extern volatile uint32_t ot_shadow_open;'; assert s.count(D)==1
    s=s.replace(D,'extern volatile uint32_t ot_bp_on; uint32_t ot_bp_objects(GuestRegisters *rl_bank, ptrdiff_t rl_mo, uint32_t rl_esp, uint32_t ctx, uint32_t node, uint32_t strip); uint32_t ot_bp_terrain(GuestRegisters *rl_bank, ptrdiff_t rl_mo, uint32_t rl_esp, uint32_t obj, uint32_t ctx, uint32_t node); uint32_t ot_bp_far(GuestRegisters *rl_bank, ptrdiff_t rl_mo, uint32_t rl_esp, uint32_t obj, uint32_t ctx, uint32_t lists, uint32_t group, uint32_t node); '+D)
    s=_in(s,'000FFDC0','loc_000FFEA6: ;','loc_000FFEA6: ; if (ot_bp_on && ot_bp_objects(rl_bank, rl_mo, esp, ebp, esi, MEM32_S(OT_SP(esp + 0x14)))) goto loc_000FFEC7;')
    s=_in(s,'000FFDC0','loc_000FFDFC: ;','loc_000FFDFC: ; if (ot_bp_on && ot_bp_objects(rl_bank, rl_mo, esp, ebp, esi, ~0u)) goto loc_000FFEC9;')
    s=_in(s,'000F8F10','loc_000F93B4: ;','loc_000F93B4: ; if (ot_bp_on && ot_bp_far(rl_bank, rl_mo, esp, MEM32_P(OT_AT(ebp, -8)), MEM32_P(OT_AT(ebp, 8)), MEM32_P(OT_AT(ebp, 0xC)), edi, esi)) goto loc_000F93D1;')
    s=_in(s,'000F8F10','loc_000F925D: ;','loc_000F925D: ; if (ot_bp_on && ot_bp_terrain(rl_bank, rl_mo, esp, MEM32_P(OT_AT(ebp, -8)), MEM32_P(OT_AT(ebp, 8)), esi)) goto loc_000F926E;')
    assert s.count("\n")==n0; return s
def library(s):          # recomp_0011.c, the Direct3D library
    return s.rstrip("\n")+WRITERS
WRITERS=r'''

/* T52: records for the drawing thread (renderer/bypass.inc). A record sits in the command buffer behind a no-operation command, so the buffer's own bookkeeping keeps it until it is read. */
#define BP_MAX 480u
extern volatile uint32_t ot_bp_on; static uint32_t bp_skip, bp_end, bp_d0, bp_c0; uint32_t ot_bp_stat[16]; /* bp_skip: check build, draws still to come the old way; bp_end: where the last objects record ended */
#define BP_S16(p, o) ((int32_t)*(const int16_t *)((p) + (o)))
ND_IN void bp_close(uint8_t *dev, uint8_t *p, uint32_t pg, uint32_t k) { NO(p, 0) = 0x40000100 | (k - 1) << 18; NO(dev, 0) = pg + k * 4; }
/* the rest of a run of objects: the strips of `node` after number `strip`, then all nodes behind it. strip = ~0: before the first draw of a call, allowed when nothing has been put into the
 * command buffer and no state is waiting since the last record: then the registers are still those of the usual draw before it. 0: nothing was done. */
uint32_t ot_bp_objects(ND_CTX, uint32_t ctx, uint32_t node, uint32_t strip) {
    if (ND_SLOW(!node)) return 0;
    if (ND_SLOW(bp_skip)) {                                     /* check build: after the last of these draws the registers are those of that draw */
        if (strip != ~0u && !--bp_skip) { const uint8_t *const n = NP(node); bp_end = NO(NP(NW(ND_DEV)), 0); bp_d0 = NO(NP(ctx + (NO(n, 0x50) + 0x1CB2) * 12), 4); bp_c0 = NO(NP(NO(n, 0x5C) + 0xCC), 0); }
        return 0;
    }
    const uint8_t *const c = NP(ctx), *nd = NP(node); const uint32_t dg = NW(ND_DEV); uint8_t *const dev = NP(dg); const int32_t top = (int32_t)NO(c, 0x9B4C);
    if (strip == ~0u) {
        const uint32_t at = NO(dev, 0), one = bp_end && at == bp_end + 12 && NW(bp_end) == 0x81B00 && BP_S16(c, 0x20) >= 0;   /* one: only stage 0 got another texture of the same kind */
        if (!bp_end || (at != bp_end && !one) || (NO(dev, 8) & 0x6FF)) {
            ot_bp_stat[0]++; if (!bp_end) ot_bp_stat[8]++; else if (NO(dev, 0) != bp_end) ot_bp_stat[9]++; else { ot_bp_stat[10]++; ot_bp_stat[11] |= NO(dev, 8) & 0x6FF; }
            bp_end = 0; return 0;
        }
        ot_bp_stat[1]++;
    } else {
        bp_end = 0;
        if (BP_S16(c, 0x20) < 0) { ot_bp_stat[2]++; return 0; } /* no texture: the next one would switch the stage on again */
        bp_d0 = NO(NP(ctx + (NO(nd, 0x50) + 0x1CB2) * 12), 4); bp_c0 = NO(NP(NO(nd, 0x5C) + 0xCC), 0);
    }
    const uint32_t d0 = bp_d0, c0 = bp_c0, now = NO(dev, 0x1C);
    uint32_t pg = 0, k = 0, i = strip + 1, all = 0; uint8_t *p = NULL;
    for (;;) {
        const uint32_t next = NO(nd, 4), cb = NO(nd, 0x5C) + 0xC8; const uint8_t *const part = NP(NO(nd, 0x54)), *const mats = NP(NO(nd, 0x58)); const uint32_t n = NO(part, 0x20);
        if (next) __builtin_prefetch(NP(next) + 0x40);
        if ((int32_t)i < (int32_t)n) {
            const uint32_t db = NO(NP(ctx + (NO(nd, 0x50) + 0x1CB2) * 12), 4); uint8_t *const ch = NP(cb); const uint32_t cd = NO(ch, 4); const uint8_t *list = NP(NO(part, 0x28)) + i * 4;
            NO(ch, 8) = now;                                    /* in use up to here, as SetStreamSource notes it */
            while (i < n) {
                if (k == 0 || k > BP_MAX) {
                    if (k) bp_close(dev, p, pg, k);
                    pg = nd_room(rl_bank, rl_mo, rl_esp, dg, dev, 0x209); p = NP(pg); NO(p, 4) = 0x42500000; NO(p, 8) = d0; NO(p, 12) = c0; NO(p, 16) = ctx; k = 5;
                }
                uint8_t *const h = p + k * 4; NO(h, 4) = db; NO(h, 8) = cd; k += 3; uint32_t m = 0;
                for (; i < n && k <= BP_MAX; i++, m++, list += 4, k += 2) {
                    const uint8_t *const sp = NP(NO(list, 0)); const uint32_t mat = NO(sp, 4); int32_t tex = BP_S16(NP(NO(mats, mat * 4)), 0);
                    if (tex > top) tex = 0;
                    NO(p, k * 4) = NO(sp, 8) + 4; NO(p, k * 4 + 4) = (uint32_t)tex;
                }
                NO(h, 0) = m; all += m;
            }
        }
        if (!next) break;
        nd = NP(next); i = 0;
    }
    if (k) bp_close(dev, p, pg, k);
    bp_end = NO(dev, 0);
    if (ot_bp_on == 2) { bp_skip = all; return 0; }
    return 1;
}
/* the rest of the terrain: `node` was just drawn */
uint32_t ot_bp_terrain(ND_CTX, uint32_t obj, uint32_t ctx, uint32_t node) {
    if (ND_SLOW(bp_skip)) { bp_skip--; return 0; }
    const uint8_t *const c = NP(ctx), *nd = NP(node), *const o = NP(obj); const uint32_t dg = NW(ND_DEV), end = obj + 0x40, s0 = NO(nd, 0) * 48, ix = NO(o, 0x9CA8); uint8_t *const dev = NP(dg); const int32_t top = (int32_t)NO(c, 0x9B4C);
    bp_end = 0; if (BP_S16(c, 0x20) < 0 || BP_S16(c, 0x22) < 0 || BP_S16(c, 0x24) < 0) { ot_bp_stat[3]++; return 0; }
    ot_bp_stat[4]++; uint32_t pg = 0, k = 0, all = 0; uint8_t *p = NULL;
    for (uint32_t a = NO(nd, 0x1C); a != end; a = NO(nd, 0x1C)) {
        nd = NP(a); __builtin_prefetch(NP(NO(nd, 0x1C)));
        if (k == 0 || k > BP_MAX) {
            if (k) bp_close(dev, p, pg, k);
            pg = nd_room(rl_bank, rl_mo, rl_esp, dg, dev, 0x209); p = NP(pg); NO(p, 4) = 0x42500001; NO(p, 8) = s0; NO(p, 12) = 0; NO(p, 16) = ctx; k = 5;
        }
        const uint32_t lod = NO(nd, 0x14) * 4, n = NW(lod + 0x1A2728); int32_t t[3];
        for (uint32_t j = 0; j < 3; j++) { t[j] = (int32_t)NO(nd, 8 + j * 4); if (t[j] > top) t[j] = 0; }
        uint8_t *const h = p + k * 4; NO(h, 0) = NO(nd, 0) * 48; NO(h, 4) = ix + NW(lod + 0x1BD190) * 2; NO(h, 8) = ((n - 1) * n * 2) | (uint32_t)t[2] << 16; NO(h, 12) = ((uint32_t)t[0] & 0xFFFF) | (uint32_t)t[1] << 16;
        k += 4; all++;
    }
    if (k) bp_close(dev, p, pg, k);
    if (ot_bp_on == 2) { bp_skip = all; return 0; }
    return 1;
}
/* the rest of the far terrain: `node` of list number `group` was just drawn */
uint32_t ot_bp_far(ND_CTX, uint32_t obj, uint32_t ctx, uint32_t lists, uint32_t group, uint32_t node) {
    if (ND_SLOW(bp_skip)) { bp_skip--; return 0; }
    const uint8_t *const c = NP(ctx), *const o = NP(obj), *nd = NP(node); const uint32_t dg = NW(ND_DEV), base = NO(o, 0x9CC0), groups = NO(o, 0x9CA4), ix = NO(o, 0x9CA8) + NW(0x1BD190) * 2; uint8_t *const dev = NP(dg); const int32_t top = (int32_t)NO(c, 0x9B4C);
    bp_end = 0; if (BP_S16(c, 0x20) < 0 || BP_S16(c, 0x22) < 0 || BP_S16(c, 0x24) < 0) { ot_bp_stat[5]++; return 0; }
    ot_bp_stat[6]++; const uint32_t s0 = (uint32_t)((int32_t)(NO(nd, 8) - base) / 0x2D0) * 0x340;
    uint32_t pg = 0, k = 0, all = 0, a = NO(nd, 4); uint8_t *p = NULL;
    for (;;) {
        while (!a) { if ((int32_t)++group >= (int32_t)groups) goto end; a = NW(lists + group * 4 + 4); }
        nd = NP(a); const uint32_t patch = NO(nd, 8); const uint8_t *const q = NP(patch); a = NO(nd, 4); if (a) __builtin_prefetch(NP(a));
        if (k == 0 || k > BP_MAX) {
            if (k) bp_close(dev, p, pg, k);
            pg = nd_room(rl_bank, rl_mo, rl_esp, dg, dev, 0x209); p = NP(pg); NO(p, 4) = 0x42500002; NO(p, 8) = s0; NO(p, 12) = 0; NO(p, 16) = ctx; k = 5;
        }
        int32_t t[3] = { (int32_t)NW(NO(o, 0x30) + (uint32_t)(BP_S16(q, 0x1C0) * 4)), BP_S16(q, 0x1C4), BP_S16(q, 0x1C2) };
        for (uint32_t j = 0; j < 3; j++) if (t[j] > top) t[j] = 0;
        uint8_t *const h = p + k * 4; NO(h, 0) = (uint32_t)((int32_t)(patch - base) / 0x2D0) * 0x340; NO(h, 4) = ix; NO(h, 8) = 0x18 | (uint32_t)t[2] << 16; NO(h, 12) = ((uint32_t)t[0] & 0xFFFF) | (uint32_t)t[1] << 16;
        k += 4; all++;
    }
end:
    if (k) bp_close(dev, p, pg, k);
    if (ot_bp_on == 2) { bp_skip = all; return 0; }
    return 1;
}
'''
