"""Shadow volumes without a wait on the main thread (T46). Runs on finished text (after shadow_job.py and call_regs.py).

The main thread needed two results of the helper: how many outline edges an object has (the length of the draw) and that the vertices are there. Both are really
needed by the drawing thread. ot_shadow_edges returns the edges, or 0x20000000 | job; the draw passes 4 times that as the number of indices, and
DrawIndexedVertices (d3d_native.py) writes a mark with the job's number in place of the indices. ot_shadow_join_vb writes a mark for the vertices itself.
sub_000FF680 only notes how full the game's lists are; it runs after the hand-over and before the volumes are drawn, so a wait there would undo all of it."""
FN = ('sub_000FF3D0_b', 'sub_000FF4B0_b', 'sub_000FF56C_b', 'sub_000FF680_b')
DECL = 'void ot_shadow_join_draw(void); void ot_shadow_join_note(void); uint32_t ot_shadow_edges(uint32_t obj);\n'


def unit(text):
    n = 0
    for f in FN:
        i = text.find('OT_FAST(%s)\n{' % f)
        if i < 0:
            continue
        j = text.index('\n}\n', i); body = text[i:j]; n += 1
        if f in (FN[0], FN[3]):
            a = 'if (__builtin_expect(ot_shadow_open != 0, 0)) ot_shadow_join();'
            if body.count(a) != 1: raise ValueError('join not recognised')
            body = body.replace(a, 'if (__builtin_expect(ot_shadow_open != 0, 0)) ot_shadow_join_%s();' % ('draw' if f == FN[0] else 'note'))
        else:
            a = 'MEM32_P(OT_AT(esi, 0x24))'; want = 1 if f == FN[1] else 4
            if body.count(a) != want: raise ValueError('edge count not recognised in ' + f)
            body = body.replace(a, 'ot_shadow_edges(esi)')
        text = text[:i] + body + text[j:]
    if n:
        at = text.index('extern volatile uint32_t ot_shadow_open;'); text = text[:at] + DECL + text[at:]
    return text, n
