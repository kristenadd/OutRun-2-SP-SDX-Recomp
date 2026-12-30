#!/usr/bin/env python3
"""Local macOS build. The output contains code made from your own game file: never publish it.

    python3 src/port/build.py "<game>/disk0/Jennifer/Jennifer_VGA"

Needs Xcode's command line tools, ninja, Python with capstone 5, and SDL2 (static)
in Local/mac/sdl2/install (see README.md)."""
from pathlib import Path
import hashlib, json, os, re, shutil, subprocess, sys

PORT = Path(__file__).resolve().parent
SRC, ROOT = PORT.parent, PORT.parent.parent
RT = SRC / 'lindberghrecomp'
RUN = RT / 'src/runtime'
SHA = '08f8c25f1cfa76f5b413d57eff5a2cb38e875f459ef2d99a6d3ed9a1628f3725'

PLIST = '''<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleName</key><string>OutRun 2 SP</string>
<key>CFBundleDisplayName</key><string>OutRun 2 SP SDX</string>
<key>CFBundleIdentifier</key><string>local.outrun2sp.sdx</string>
<key>CFBundleExecutable</key><string>or2</string>
<key>CFBundleIconFile</key><string>OutRun</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>0.8.0</string>
<key>CFBundleVersion</key><string>1</string>
<key>LSMinimumSystemVersion</key><string>11.0</string>
<key>LSApplicationCategoryType</key><string>public.app-category.racing-games</string>
<key>NSHighResolutionCapable</key><true/>
</dict></plist>
'''

def write(path, text):
    """Only when it differs, so nothing is compiled twice."""
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists() or path.read_text(encoding='utf-8') != text:
        path.write_text(text, encoding='utf-8')

def generate(elf, work, sdl):
    """The game's code as C (lifted once), with adapt.json's changes, and the GL thunks."""
    raw, gen = work / 'generated', work / 'gen'
    if not (raw / 'recomp_funcs_list.h').exists():
        if hashlib.sha256(Path(elf).read_bytes()).hexdigest() != SHA:
            raise SystemExit('Expected SDX 1.003 Jennifer_VGA')
        raw.mkdir(parents=True, exist_ok=True)
        sys.path[:0] = [str(ROOT / 'Local/mac/pylib'), str(RT)]
        from tools.recomp.driver import recompile
        recompile(str(elf), str(raw))
    adapt = json.loads((SRC / 'adapt.json').read_text())
    for path in sorted(raw.iterdir()):
        text = path.read_text(encoding='utf-8')
        if path.name in adapt:
            expected, edits = adapt[path.name]
            if hashlib.sha256(text.encode()).hexdigest() != expected:
                raise SystemExit('Generator output mismatch: ' + path.name)
            rows = text.splitlines(keepends=True)
            for start, end, parts in reversed(edits):
                old = ''.join(rows[start:end])
                rows[start:end] = [''.join(p if isinstance(p, str) else old[slice(*p)] for p in parts)]
            text = ''.join(rows)
        write(gen / path.name, text)
    shutil.copyfile(SRC / 'or2_culling.h', gen / 'or2_culling.h')
    names = work / 'gl.names'
    subprocess.run([sys.executable, PORT / 'make_pgl_header.py', names], check=True)
    th = subprocess.run([sys.executable, RT / 'tools/gen_gl_thunks.py', '--exports', names, raw / 'recomp_imports.h',
                         sdl / 'SDL_opengl.h', sdl / 'SDL_opengl_glext.h'], check=True, capture_output=True, text=True).stdout
    write(gen / 'recomp_gl_thunks.c', thunks(th))
    return gen

def thunks(t):
    """What adapt.json does to the Windows thunks: the game's screen is the render
    target, soft particles see the depth so far, draws can be instanced, filtering
    follows the setting."""
    def at(name, old, new):
        nonlocal t
        i = t.index(f'static void th_{name}(CPU *c)')
        j = t.index(old, i)
        assert j < t.index('\n}\n', i), name
        t = t[:j] + new + t[j + len(old):]
    flush = 'or2_flush_depth();\n    '
    for n in ('glBindFramebuffer', 'glBindFramebufferEXT'):
        at(n, '(GLuint)A32(1)', '(GLuint)(A32(1)?A32(1):or2_target)')
    at('glBindFramebufferEXT', 'glBindFramebuffer(', flush + 'glBindFramebuffer(')
    at('glClear', 'glClear((', flush + 'glClear((')
    at('glDrawArrays', 'arb_before_draw', flush + 'arb_before_draw')
    at('glDrawElements', '    glDrawElements(', '    or2_indexed(')
    at('glTexParameterf', '    glTexParameterf(', '    or2_filter(A32(0), A32(1), (GLint)gl_arg_f(c, 2));\n    glTexParameterf(')
    at('glTexParameteri', '    glTexParameteri(', '    or2_filter(A32(0), A32(1), (GLint)A32(2));\n    glTexParameteri(')
    head = '''
extern int or2_af;
extern GLuint or2_target;
void or2_flush_depth(void);
void or2_indexed(GLenum, GLsizei, GLenum, const void *);
static void or2_filter(GLenum target, GLenum param, GLint value)
{
    if (target != GL_TEXTURE_2D || param != GL_TEXTURE_MIN_FILTER || !GLEW_EXT_texture_filter_anisotropic) return;
    static GLfloat af;
    if (!af) { glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &af); if (af > 16) af = 16; }
    int mip = value >= GL_NEAREST_MIPMAP_NEAREST && value <= GL_LINEAR_MIPMAP_LINEAR;
    glTexParameterf(target, GL_TEXTURE_MAX_ANISOTROPY_EXT, mip ? (af < or2_af ? af : or2_af) : 1.0f);
}
'''
    mark = '#include "arbprog.h"\n'
    return t.replace(mark, mark + head, 1)

def main():
    elf = sys.argv[1] if len(sys.argv) > 1 else ''
    work = ROOT / 'Local/mac'
    sdl = work / 'sdl2/install'
    gen = generate(elf, work, sdl / 'include/SDL2')
    q = lambda p: str(p).replace('$', '$$').replace(' ', '$ ').replace(':', '$:')
    inc = [PORT / 'include', PORT, RUN, RT / 'pcrecomp/runtime/recomp32_cpu', gen, sdl / 'include/SDL2']
    out = ['builddir = ' + q(work / 'obj'),
           'cflags = -arch arm64 -mmacosx-version-min=11.0 -O2 -g -ffp-contract=off -DOR2_PORT=1 -DRECOMP_GUEST_BASE=1 -DSDL_MAIN_HANDLED '
           '-Wall -Wno-deprecated-declarations -Wno-unused -Wno-format -Wno-misleading-indentation -Wno-parentheses -Wno-unknown-pragmas '
           + ' '.join('-I"%s"' % i for i in inc),
           'rule cc', '  command = clang $cflags $extra -MMD -MF $out.d -c "$in_" -o $out', '  depfile = $out.d', '  deps = gcc', '  description = $what',
           'rule link', '  command = clang -arch arm64 -mmacosx-version-min=11.0 -Wl,-stack_size,0x10000000 $in -o $out $libs', '  description = Linking']
    objs = []
    def unit(path, extra=''):
        o = work / 'obj' / (path.name + '.o')
        objs.append(o)
        out.extend([f'build {q(o)}: cc {q(path)}', f'  in_ = {path}', f'  extra = {extra}', f'  what = {path.name}'])
    for line in (SRC / 'objects.txt').read_text().split():
        unit(SRC / line, '-include port.h' + (' -Dmain=or2_main' if line.endswith('host.c') else ''))
    for p in sorted(gen.glob('*.c')):
        unit(p, '-include port.h -w -fno-strict-aliasing -fwrapv -fno-stack-protector')
    for p in sorted([*PORT.glob('pgl_*.c'), PORT / 'bc_astc.c', PORT / 'win32.c', PORT / 'mac.m']):
        unit(p)
    libs = [q(sdl / 'lib/libSDL2.a'), '-lz -liconv'] + ['-framework ' + f for f in
        'Cocoa IOKit CoreVideo CoreAudio AudioToolbox ForceFeedback Carbon OpenAL GameController CoreHaptics Metal'.split()]
    exe = work / 'or2'
    out += [f'build {q(exe)}: link ' + ' '.join(q(o) for o in objs), '  libs = ' + ' '.join(libs), 'default ' + q(exe), '']
    write(work / 'build.ninja', '\n'.join(out))
    code = subprocess.run(['ninja', '-C', work, *sys.argv[2:]]).returncode
    if not code:
        bundle(exe, work / 'OutRun 2 SP SDX.app')
    raise SystemExit(code)

def bundle(exe, app):
    """The application. It holds code made from the game: for this Mac only."""
    con = app / 'Contents'
    (con / 'MacOS').mkdir(parents=True, exist_ok=True)
    (con / 'Resources').mkdir(exist_ok=True)
    shutil.copyfile(ROOT / 'game.lock', con / 'Resources/game.lock')
    icon = exe.parent / 'OutRun.icns'
    if icon.exists():
        shutil.copyfile(icon, con / 'Resources/OutRun.icns')
    (con / 'Info.plist').write_text(PLIST)
    shutil.copyfile(exe, con / 'MacOS/or2')
    (con / 'MacOS/or2').chmod(0o755)
    subprocess.run(['codesign', '--force', '-s', '-', app], check=True, capture_output=True)

if __name__ == '__main__':
    main()
