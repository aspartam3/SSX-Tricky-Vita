"""Keep one diagnostic address marker per translated function instead of one per block. Only log lines read guest_ip."""
import re
LOC = re.compile(r'\s*RECOMP_LOC\(0x[0-9A-F]{8}\);')

def transform(text):
    first = True; out = []
    for l in text.split('\n'):
        if l == '{': first = True
        if LOC.fullmatch(l):
            if not first: continue
            first = False
        out.append(l)
    return '\n'.join(out)
