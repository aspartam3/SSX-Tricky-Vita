"""Keep the simulated x87 stack in C locals inside each translated function.

Generated code keeps ST(0..7) in a per-thread array indexed by a per-thread top, and mirrors every push
into g_x87_st0. The depth relative to function entry is static, so each stack position becomes a local
double. The thread's bank stays the truth wherever other code can look at it:

  * function entry / after every call   read the top again, load the positions that will be read
  * before every call / at every return store the positions written since the last sync, the top if it
                                        moved, and g_x87_st0 if something was pushed

The top is re-read after calls, so nothing is assumed about how many values a callee leaves or removes.
Position p is ST(0) when the depth is p; entry depth is 0, so the caller's values are p <= 0. Values already
popped are not written back: only an x87 stack underflow or overflow could see them.
Where paths join at different depths (a callee's float result used on one path only), the join is a sync
point too: every way in stores its state first and the label starts again from the bank at depth 0.
A function with a construct this file does not know keeps its original code; transform() reports it.
"""
import re
import regs_local

FP = re.compile(r'\b(fp_top|fp_st1|fp_push|fp_popp|fp_pop|X87_RET)\(|_fp_stack\[\(_fp_top \+ (\d)\) & 7\]|'
                r'_fpc = g_fp_top\b')
ANY = re.compile(r'\b(fp_top|fp_st1|fp_push|fp_popp|fp_pop|X87_RET)\(|_fp_stack|_fp_top|g_fp_top|g_fp_stack|g_x87_st0')
IDENT_CALL = re.compile(r'\b([A-Za-z_]\w*)\s*\(')
SYNC = set(regs_local.ICALL_MACROS) | {'OT_Q_CALL'}


POISON = False  # differential test only: overwrite each popped slot so all eight slots are comparable


class Unsupported(Exception):
    pass


def name(p):
    return '_s%s%d' % ('p' if p > 0 else 'm', abs(p))


def is_call(text):
    """True when the statement can run translated code or C that sees the x87 bank."""
    hit = False
    for n in IDENT_CALL.findall(text):
        if n in SYNC or regs_local.CALL_NAME.match(n):
            hit = True
        elif n not in regs_local.PURE and n not in regs_local.KEYWORDS and not n.startswith(regs_local.PURE_PREFIX):
            raise Unsupported('unknown call ' + n)
    return hit


class Node:
    __slots__ = ('kind', 'text', 'line', 'target', 'succ', 'd', 'reads', 'writes', 'push', 'pop',
                 'dirty', 'ds', 'live', 'sync')

    def __init__(self, kind, text, line, target=None):
        self.kind, self.text, self.line, self.target = kind, text, line, target
        self.succ = []; self.d = None; self.reads = set(); self.writes = set(); self.push = self.pop = False
        self.dirty = None; self.ds = 'top'; self.live = set(); self.sync = False


def split(line):
    """Statements of a line; braces are separate pieces; parentheses are respected."""
    out, depth, cur = [], 0, ''
    for c in line:
        if c == '(':
            depth += 1
        elif c == ')':
            depth -= 1
        if depth == 0 and c in '{}':
            if cur.strip():
                out.append(cur)
            elif cur and out:
                out[-1] += cur
            out.append(c); cur = ''
        elif depth == 0 and c == ';':
            out.append(cur + c); cur = ''
        else:
            cur += c
    if re.sub(r'\x00\d+\x00', '', cur).strip():
        raise Unsupported('open statement ' + cur.strip()[:60])
    if cur and out:
        out[-1] += cur
    return out


def parse(body):
    """body: masked lines -> nodes. Raises Unsupported."""
    nodes = []
    for i, line in enumerate(body):
        s = line.strip()
        if not s or s.startswith('#') or re.fullmatch(r'(?:\x00\d+\x00\s*)+', s):
            nodes.append(Node('raw', line, i)); continue
        bare = re.sub(r'\x00\d+\x00', '', line).strip()
        m = re.fullmatch(r'(loc_[0-9A-F]{8}): ;', bare)
        if m:
            nodes.append(Node('label', line, i, m.group(1))); continue
        if re.match(r'(if|else|for|while|do|switch)\b', bare) or re.search(r'\b(for|while|do|switch|else)\b', bare) or \
                re.search(r'\bif \(', bare):
            if ANY.search(bare):
                raise Unsupported('x87 under control flow: ' + bare[:70])
            m = re.fullmatch(r'if \((.*)\) goto (loc_[0-9A-F]{8});', bare)
            if m:
                if is_call(m.group(1)):
                    raise Unsupported('call in condition')
                nodes.append(Node('cgoto', line, i, m.group(2))); continue
            m = re.fullmatch(r'if \((.*?)\) \{ (.*return;) \}', bare)
            if m and is_call(m.group(2)) and bare.count('return;') == 1 and 'goto' not in bare:
                if is_call(m.group(1)):
                    raise Unsupported('call in condition')
                nodes.append(Node('cexit', line, i)); continue
            m = re.search(r'goto (loc_[0-9A-F]{8}); \}$', bare)
            if m and bare.startswith('if (') and bare.count('goto') == 1 and 'return' not in bare:
                if is_call(re.sub(r'\b(xbox_pfifo_get_wait|fork_riderlist_note)\(', '(', bare)):
                    raise Unsupported('call before conditional goto')
                nodes.append(Node('cgoto', line, i, m.group(1))); continue
            if 'return' in bare or 'goto' in bare or is_call(bare):
                raise Unsupported('control flow: ' + bare[:70])
            nodes.append(Node('raw', line, i)); continue
        if not ANY.search(bare) and not re.search(r'\b(return|goto)\b', bare) and not is_call(bare):
            nodes.append(Node('raw', line, i)); continue
        for t in split(line):
            b = re.sub(r'\x00\d+\x00', '', t).strip()
            if b == 'return;':
                nodes.append(Node('exit', t, i)); continue
            m = re.fullmatch(r'goto (loc_[0-9A-F]{8});', b)
            if m:
                nodes.append(Node('goto', t, i, m.group(1))); continue
            if re.search(r'\b(return|goto)\b', b):
                raise Unsupported('jump shape ' + b[:60])
            if b.startswith('X87_RET('):
                nodes.append(Node('x87ret', t, i)); continue
            if is_call(b):
                if ANY.search(b):
                    raise Unsupported('call mixed with x87 ' + b[:60])
                nodes.append(Node('call', t, i)); continue
            if not ANY.search(b):
                nodes.append(Node('raw', t, i)); continue
            n = Node('fp', t, i)
            left = FP.sub('', b)
            if ANY.search(left):
                raise Unsupported('x87 form ' + b[:70])
            pops = len(re.findall(r'\bfp_popp?\(\)', b)); push = len(re.findall(r'\bfp_push\(', b))
            if pops:
                if b not in ('fp_pop();', 'fp_popp();'):
                    raise Unsupported('pop shape ' + b[:60])
                n.pop = True
            if push:
                if push > 1 or not (b.startswith('fp_push(') and regs_local._match_paren(b, 7) == len(b) - 2):
                    raise Unsupported('push shape ' + b[:60])
                n.push = True
            nodes.append(n)
    nodes.append(Node('exit', '', len(body)))
    return nodes


REF = re.compile(r'\bfp_top\(\)|\bfp_st1\(\)|_fp_stack\[\(_fp_top \+ (\d)\) & 7\]')


def ref_pos(m, d):
    t = m.group(0)
    return d if t == 'fp_top()' else d - 1 if t == 'fp_st1()' else d - int(m.group(1))


class Join(Exception):
    pass


def analyse(nodes):
    """Analyse, turning labels whose ways in disagree about the depth into sync points."""
    joins = set()
    while True:
        try:
            return analyse_once(nodes, joins)
        except Join as e:
            joins.add(e.args[0])


def analyse_once(nodes, joins):
    # A store-everything node in front of each sync label serves the fall-through path.
    nodes[:] = [n for n in nodes if n.kind != 'flush']
    for i in range(len(nodes) - 1, -1, -1):
        n = nodes[i]
        n.d = n.dirty = None; n.ds = 'top'; n.reads = set(); n.writes = set(); n.live = set()
        n.sync = n.kind in ('label', 'goto', 'cgoto') and n.target in joins
        if n.kind == 'label' and n.sync:
            nodes.insert(i, Node('flush', '', n.line))
    labels = {}
    for i, n in enumerate(nodes):
        if n.kind == 'label':
            if n.target in labels:
                raise Unsupported('duplicate label')
            labels[n.target] = i
    for i, n in enumerate(nodes):
        if n.kind in ('goto', 'cgoto') and n.target not in labels:
            raise Unsupported('missing label ' + n.target)
        if n.kind == 'goto':
            n.succ = [labels[n.target]]
        elif n.kind == 'cgoto':
            n.succ = [i + 1, labels[n.target]]
        elif n.kind != 'exit':
            n.succ = [i + 1]
    # Depth: every path into a statement must agree.
    nodes[0].d = 0; work = [0]
    while work:
        i = work.pop(); n = nodes[i]
        out = n.d + (n.push or n.kind == 'x87ret') - n.pop
        for j in n.succ:
            if nodes[j].kind == 'label' and nodes[j].sync:
                if nodes[j].d is None:
                    nodes[j].d = 0; work.append(j)
            elif nodes[j].d is None:
                nodes[j].d = out; work.append(j)
            elif nodes[j].d != out:
                if nodes[j].kind != 'label':
                    raise Unsupported('depth differs away from a label')
                raise Join(nodes[j].target)
    pos = {0}
    for n in nodes:
        if n.d is None:
            continue
        if n.kind == 'fp':
            for m in REF.finditer(n.text):
                p = ref_pos(m, n.d); pos.add(p)
                wr = re.match(r'\s*=(?!=)', n.text[m.end():])
                (n.writes if wr else n.reads).add(p)
            if n.push:
                n.writes |= {n.d + 1, 'x'}
        pos |= {n.d, n.d + (n.push or n.kind == 'x87ret')}
    if max(pos) - min(pos) > 7:
        raise Unsupported('more than eight positions')
    # Forward: what the bank does not have yet (may), and the depth its top stands for (must).
    nodes[0].dirty = frozenset(); nodes[0].ds = 0; work = [0]
    while work:
        i = work.pop(); n = nodes[i]
        dirty, ds = set(n.dirty), n.ds
        if n.kind in ('call', 'x87ret'):
            dirty = set(); ds = n.d + (n.kind == 'x87ret')
        elif n.kind == 'label' and n.sync:
            dirty = set(); ds = 0
        elif n.kind == 'flush' or n.sync:
            dirty = set(); ds = n.d
        else:
            dirty |= n.writes
            if n.pop:
                dirty.discard(n.d)
        for j in n.succ:
            t = nodes[j]
            nd = frozenset(dirty) if t.dirty is None else t.dirty | dirty
            ns = ds if t.ds == 'top' else (t.ds if t.ds == ds else None)
            if nd != t.dirty or ns != t.ds:
                t.dirty, t.ds = nd, ns; work.append(j)
    # Backward: positions read later, including by the stores at the next sync.
    preds = {}
    for i, n in enumerate(nodes):
        for j in n.succ:
            preds.setdefault(j, []).append(i)
    work = [i for i, n in enumerate(nodes) if n.d is not None]
    live_in = [set() for _ in nodes]
    while work:
        i = work.pop(); n = nodes[i]
        if n.d is None:
            continue
        out = set()
        for j in n.succ:
            out |= live_in[j]
        n.live = out
        if n.kind in ('call', 'x87ret', 'exit', 'flush'):
            new = set(n.dirty)
        elif n.sync:
            new = set() if n.kind == 'label' else out | n.dirty
        elif n.kind == 'cexit':
            new = out | n.dirty
        else:
            new = (out - n.writes) | n.reads
        if new != live_in[i]:
            live_in[i] = new; work += preds.get(i, [])
    return pos, live_in[0]


def save(n):
    bad = [p for p in n.dirty if p != 'x' and p > n.d]
    if bad:
        raise Unsupported('dirty above the top')
    s = ''.join('g_fp_stack[(_b - (%d)) & 7] = %s; ' % (p, name(p)) for p in sorted(n.dirty - {'x'}))
    if n.ds != n.d:
        s += 'g_fp_top = _b - (%d); ' % n.d
    if 'x' in n.dirty:
        s += 'g_x87_st0 = _x0; '
    return s


def load(live):
    return ''.join('%s = g_fp_stack[(_b - (%d)) & 7]; ' % (name(p), p) for p in sorted(live - {'x'})) + \
        ('_x0 = g_x87_st0; ' if 'x' in live else '')


def render(n):
    d = n.d
    if d is None:  # not reachable: keep it compilable, depth is irrelevant
        d = 0
    if n.kind == 'flush':
        return '' if n.d is None else save(n)
    if n.sync and n.d is not None:
        if n.kind == 'label':
            return n.text + ' _b = g_fp_top; ' + load(n.live)
        return ' ' + save(n) + n.text.lstrip()
    if n.kind in ('raw', 'label', 'goto', 'cgoto'):
        return n.text
    if n.kind == 'fp':
        t = REF.sub(lambda m: name(ref_pos(m, d)), n.text)
        t = re.sub(r'_fpc = g_fp_top\b', '_fpc = _b - (%d)' % d, t)
        if n.pop:
            return re.sub(r'\bfp_popp?\(\)', 'g_fp_stack[(_b - (%d)) & 7] = 0.25' % d if POISON else '(void)0', t)
        if n.push:
            return t.replace('fp_push(', name(d + 1) + ' = _x0 = (', 1)
        return t
    if n.d is None:
        return n.text
    if n.kind == 'exit':
        return ' ' + save(n) + n.text.lstrip() if n.text else '    ' + save(n)
    if n.kind == 'cexit':
        k = n.text.index(') { ') + 4
        return n.text[:k] + save(n) + n.text[k:]
    after = d + (n.kind == 'x87ret')
    return ' ' + save(n) + n.text.lstrip() + ' _b = g_fp_top + (%d); ' % after + load(n.live)


def function(body):
    """body: lines between the braces (original text). Returns new lines or raises Unsupported."""
    masks = []

    def keep(m):
        masks.append(m.group(0)); return '\x00%d\x00' % (len(masks) - 1)
    text = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"', keep, '\n'.join(body), flags=re.S)
    nodes = parse(text.split('\n'))
    pos, entry = analyse(nodes)
    count = text.count('\n') + 1
    rows = [''] * (count + 1)
    for i, n in enumerate(nodes):
        if n.kind == 'call' and nodes[i + 1].kind == 'exit' and n.d is not None:
            rows[n.line] += ' ' + save(n) + n.text.lstrip()
        else:
            rows[n.line] += render(n)
    top = '    int _b = g_fp_top; (void)_b; double _x0%s; (void)_x0; %s' % (
        ''.join(', ' + name(p) for p in sorted(pos)), load(entry))
    out = '\n'.join([top] + rows)
    return re.sub('\x00(\\d+)\x00', lambda m: masks[int(m.group(1))], out).split('\n')


HEADER = """/* Generated by vita/x87_local.py. Guest floats at any address: ARM's vldr/vstr fault unless the address is
 * word aligned, ldr/str do not, and the compiler may pick vldr for an under-aligned float. */
#pragma once
#if defined(__arm__)
static inline __attribute__((always_inline)) uint32_t ot_ldw(uintptr_t p) {
    uint32_t w; __asm__ volatile("ldr %0, %1" : "=r"(w) : "m"(*(volatile uint32_t *)p)); return w; }
static inline __attribute__((always_inline)) void ot_stw(uintptr_t p, uint32_t w) {
    __asm__ volatile("str %1, %0" : "=m"(*(volatile uint32_t *)p) : "r"(w)); }
static inline __attribute__((always_inline)) float ot_ldf(uintptr_t p) {
    uint32_t w; __asm__ volatile("ldr %0, %1" : "=r"(w) : "m"(*(volatile uint32_t *)p));
    float f; __builtin_memcpy(&f, &w, 4); return f; }
static inline __attribute__((always_inline)) void ot_stf(uintptr_t p, float f) {
    uint32_t w; __builtin_memcpy(&w, &f, 4);
    __asm__ volatile("str %1, %0" : "=m"(*(volatile uint32_t *)p) : "r"(w)); }
static inline __attribute__((always_inline)) double ot_ldd(uintptr_t p) {
    uint32_t w[2]; __asm__ volatile("ldr %0, %1" : "=r"(w[0]) : "m"(*(volatile uint32_t *)p));
    __asm__ volatile("ldr %0, %1" : "=r"(w[1]) : "m"(*(volatile uint32_t *)(p + 4)));
    double d; __builtin_memcpy(&d, w, 8); return d; }
static inline __attribute__((always_inline)) void ot_std(uintptr_t p, double d) {
    uint32_t w[2]; __builtin_memcpy(w, &d, 8);
    __asm__ volatile("str %1, %0" : "=m"(*(volatile uint32_t *)p) : "r"(w[0]));
    __asm__ volatile("str %1, %0" : "=m"(*(volatile uint32_t *)(p + 4)) : "r"(w[1])); }
#define LDF(a) ot_ldf(XBOX_PTR(a))
#define LDW(a) ot_ldw(XBOX_PTR(a))
#define LDS(a) ((int32_t)ot_ldw(XBOX_PTR(a)))
#define STW(a, v) ot_stw(XBOX_PTR(a), (v))
#define STF(a, v) ot_stf(XBOX_PTR(a), (v))
#define LDD(a) ot_ldd(XBOX_PTR(a))
#define STD(a, v) ot_std(XBOX_PTR(a), (v))
#else
#define LDF(a) MEMF(a)
#define LDW(a) MEM32(a)
#define LDS(a) SMEM32(a)
#define STW(a, v) ((void)(MEM32(a) = (v)))
#define STF(a, v) ((void)(MEMF(a) = (v)))
#define LDD(a) MEMD(a)
#define STD(a, v) ((void)(MEMD(a) = (v)))
#endif
"""


FLOAT_LINE = re.compile(r'\b_s[pm]\d|\bfp_|\bfloat\b|\bdouble\b|\bLD[FD]\(|\bMEM[FD]\(|xmm\d\.[fdl]')


def floats(line):
    """MEMF/MEMD reads and stores in one line -> LDF/STF/LDD/STD. On such lines the integer operands too:
    an int load feeding a conversion (or a converted int being stored) can also become vldr/vstr."""
    i = 0
    pat = re.compile(r'\b(MEMF|MEMD|S?MEM32)\(') if FLOAT_LINE.search(line) else re.compile(r'\b(MEMF|MEMD)\(')
    while True:
        m = pat.search(line, i)
        if not m:
            return line
        k = {'MEMF': 'F', 'MEMD': 'D', 'MEM32': 'W', 'SMEM32': 'S'}[m.group(1)]; j = regs_local._match_paren(line, m.end() - 1)
        arg = line[m.end():j]
        st = re.match(r'\s*=(?!=)\s*', line[j + 1:])
        if line[:m.start()].endswith('&') or re.match(r'\s*(?:[-+*/]=|\+\+|--)', line[j + 1:]):
            raise ValueError('float operand form: ' + line.strip()[:120])
        if st and k == 'S':
            raise ValueError('signed store: ' + line.strip()[:120])
        if st:
            a = j + 1 + st.end(); e = line.index(';', a)
            line = '%sST%s(%s, %s)%s' % (line[:m.start()], k, arg, line[a:e], line[e:])
        else:
            line = '%sLD%s(%s)%s' % (line[:m.start()], k, arg, line[j + 1:])
        i = m.start() + 3


def transform(unit, report=None):
    lines = unit.split('\n'); res = []; i = 0; done = kept = 0
    while i < len(lines):
        res.append(lines[i])
        m = re.match(r'(?:__attribute__\(\(.*\)\) )?void (\w+)\((?:void|GuestRegisters \*ot_bank)\)$', lines[i])
        if not m or lines[i + 1] != '{':
            i += 1; continue
        end = lines.index('}', i)
        body = lines[i + 2:end]
        code = [l for l in body if not l.lstrip().startswith('#')]
        new = body
        if any(ANY.search(l) for l in code):
            try:
                new = function(body); done += 1
            except Unsupported as e:
                kept += 1
                if report is not None:
                    report.append((m.group(1), str(e)))
        new = [l if l.lstrip().startswith('#') else re.sub(r'^((?:(?!/\*).)*)', lambda q: floats(q.group(1)), l, count=1) for l in new]
        res += ['{'] + new + ['}']
        i = end + 1
    out = '\n'.join(res)
    k = out.index('\n', out.rindex('\n#include') + 1) + 1
    return out[:k] + '#include "x87_local.h"\n' + out[k:], (done, kept)


if __name__ == '__main__':
    import sys
    from pathlib import Path
    tot = [0, 0]; rep = []
    for p in sys.argv[1:]:
        _, n = transform(Path(p).read_text(), rep)
        tot = [tot[0] + n[0], tot[1] + n[1]]
    print('functions converted', tot[0], 'kept', tot[1])
    from collections import Counter
    for r, c in Counter(re.sub(r'loc_\w+|sub_\w+|0x\w+', '#', e) for _, e in rep).most_common(40):
        print(c, r, [f for f, e in rep if re.sub(r'loc_\w+|sub_\w+|0x\w+', '#', e) == r][:3])
