#!/usr/bin/env python3
"""Make the folder that goes to the Android device from your own game files.

    python3 src/port/prepare_android.py "<game folder>" [--out DIR] [--astcenc DIR]

The game folder is the one that contains disk0 (or Jennifer). The result holds
the game's files and textures.astc: every texture converted from DXT to ASTC
here, so that the device neither converts nor expands them. Nothing is sent
anywhere. ARM's ASTC encoder is needed as source (Apache 2.0, github.com/
ARM-software/astc-encoder), by default in Local/android/astc-encoder."""
import argparse, hashlib, os, pathlib, shutil, struct, subprocess, sys, zlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
PORT = ROOT / 'src/port'


def unpack(d):
    """The files in a file: 'or2 <size> ' and gzip, sometimes one in another."""
    if d[:4] == b'or2 ':
        d = d[d.index(b' ', 4) + 1:]
    if d[:2] == b'\x1f\x8b':
        try:
            return unpack(zlib.decompressobj(31).decompress(d))
        except zlib.error:
            return []
    found, p = [d], 0
    while (p := d.find(b'or2 ', p)) >= 0:
        q = d.find(b' ', p + 4, p + 16)
        if q > 0 and d[q + 1:q + 3] == b'\x1f\x8b':
            found += unpack(d[p:])
        p += 4
    return found


def textures(d):
    """The DXT pictures of the XPR0 bundles in d: (dxt, w, h, levels, cube, data)."""
    x = -1
    while (x := d.find(b'XPR0', x + 1)) >= 0:
        total, header = struct.unpack_from('<II', d, x + 4)
        p = x + 12
        if header > total or x + header > len(d):
            continue
        while p + 20 <= x + header:
            common, offset, _, fmt, _ = struct.unpack_from('<5I', d, p)
            if common >> 16 != 4:
                break
            p += 20
            dxt = {0x0C: 0x83F1, 0x0E: 0x83F2, 0x0F: 0x83F3}.get(fmt >> 8 & 255)
            if not dxt:
                continue
            levels, w, h, cube = fmt >> 16 & 15, 1 << (fmt >> 20 & 15), 1 << (fmt >> 24 & 15), fmt >> 2 & 1
            n, a, b = 0, w, h
            for _ in range(levels):
                n += ((a + 3) // 4) * ((b + 3) // 4) * (8 if dxt == 0x83F1 else 16)
                a, b = max(1, a // 2), max(1, b // 2)
            q = x + header + offset
            for _ in range(6 if cube else 1):
                if q + n <= len(d) and levels:
                    yield dxt, w, h, levels, cube, d[q:q + n]
                q += (n + 127) & ~127


def tool(astcenc, work):
    src = next((s for s in (astcenc / 'source', astcenc / 'Source') if s.is_dir()), None)
    if not src:
        sys.exit(f'ARM\'s ASTC encoder was not found in {astcenc}. Pass its folder with --astcenc.')
    inc = [f'-I{src}', f'-I{astcenc / "include"}']
    simd = ['-DASTCENC_NEON=1', '-DASTCENC_SSE=0'] if os.uname().machine == 'arm64' else ['-DASTCENC_NEON=0', '-DASTCENC_SSE=20']
    flags = ['-O2', '-DASTCENC_AVX=0', '-DASTCENC_POPCNT=0', '-DASTCENC_F16C=0', '-DASTCENC_SVE=0', *simd]
    exe = work / 'astcpack'
    files = [f for f in src.glob('astcenc_*.cpp') if 'cli' not in f.name] + [PORT / 'tools/astcpack.cpp']
    if exe.exists() and all(f.stat().st_mtime < exe.stat().st_mtime for f in [*files, PORT / 'bc_astc.c', PORT / 'bc_astc.h']):
        return exe
    jobs = [(['clang++', '-std=c++17', *flags, *inc, '-c', str(f), '-o', str(work / (f.stem + '.o'))]) for f in files]
    jobs.append(['clang', '-O2', '-c', str(PORT / 'bc_astc.c'), '-o', str(work / 'bc_astc.o')])
    run = [subprocess.Popen(j) for j in jobs]
    if any([p.wait() for p in run]):
        sys.exit('The texture tool did not compile.')
    subprocess.check_call(['clang++', '-o', str(exe), *[j[-1] for j in jobs]])
    return exe


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('game', type=pathlib.Path)
    a.add_argument('--out', type=pathlib.Path, default=ROOT / 'Local/android/device')
    a.add_argument('--astcenc', type=pathlib.Path, default=ROOT / 'Local/android/astc-encoder')
    a.add_argument('--quality', default='60', help='ASTC effort, 0 to 100')
    a.add_argument('--textures-only', action='store_true')
    o = a.parse_args()
    exe = next((p for p in (o.game / 'Jennifer', o.game / 'disk0/Jennifer', o.game / 'test/disk0/Jennifer') if (p / 'Jennifer_VGA').is_file()), None)
    if not exe:
        sys.exit(f'No Jennifer/Jennifer_VGA in {o.game}')
    work = ROOT / 'Local/android/astcpack'
    work.mkdir(parents=True, exist_ok=True)
    o.out.mkdir(parents=True, exist_ok=True)
    pack = tool(o.astcenc, work)
    seen, raw = set(), work / 'textures.dxt'
    with open(raw, 'wb') as f:
        for name in sorted((exe / 'data').iterdir()):
            if name.suffix in ('.adx', '.csb', '.afs') or not name.is_file():
                continue
            for d in unpack(name.read_bytes()):
                for t in textures(d):
                    key = hashlib.md5(repr(t[:5]).encode() + t[5]).digest()
                    if key not in seen:
                        seen.add(key)
                        f.write(struct.pack('<5I', *t[:5]) + t[5])
    print(len(seen), 'different textures')
    subprocess.check_call([str(pack), str(raw), str(o.out / 'textures.astc'), o.quality])
    raw.unlink()
    shaders = ROOT / 'Local/android/shaders.list'          # collected from <app folder>/shaders/list
    if shaders.is_file():
        shutil.copy(shaders, o.out / 'shaders.list')
    if not o.textures_only:
        shutil.copytree(exe, o.out / 'test/disk0/Jennifer', dirs_exist_ok=True)
        print('Copy everything in', o.out, 'to Android/data/org.or2sdx/files/ on the device.')


if __name__ == '__main__':
    main()
