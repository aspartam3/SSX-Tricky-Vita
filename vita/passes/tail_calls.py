"""Jumps between translated functions as guaranteed tail calls. Without this they depend on the optimizer, and a build with execution counters
(-fprofile-arcs) turns loops that run through several functions into recursion."""
import re


def unit(text):
    return re.subn(r'\b(sub_[0-9A-F]{8}\w*)\(\); return; \}', r'__attribute__((musttail)) return \1(); }', text)
