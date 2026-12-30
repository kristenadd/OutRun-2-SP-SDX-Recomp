#!/usr/bin/env python3
"""merge_shaders.py out.list in.list... - shader lists for Android's first start.
A program is kept as often as the list that has it most often: the game can make two of the
same text, and each needs its own. So let a list be of one run; both of the above append.
The lists come from OR2_ES_LIST=<file> on the Mac, or files/shaders/list on a device."""
import collections, struct, sys

def read(path):
    d = open(path, 'rb').read(); at = 0
    while at + 8 <= len(d):
        a, b = struct.unpack_from('<2I', d, at); at += 8
        if at + a + b > len(d): break                       # cut off while it was written
        yield d[at:at + a], d[at + a:at + a + b]; at += a + b

def key(p):                                                # the version line is rewritten for each device
    return tuple(t.split(b'\n', 1)[1] if t.startswith(b'#version') else t for t in p)

if __name__ == '__main__':
    out, have = [], collections.Counter()
    for path in sys.argv[2:]:
        n = new = 0; here = collections.Counter()
        for p in read(path):
            k = key(p); n += 1; here[k] += 1
            if here[k] > have[k]: have[k] += 1; out.append(p); new += 1
        print(f'{path}: {n} programs, {new} new')
    with open(sys.argv[1], 'wb') as f:
        for a, b in out: f.write(struct.pack('<2I', len(a), len(b)) + a + b)
    print(f'{sys.argv[1]}: {len(out)} programs')
