#!/usr/bin/env python3
"""Local Android build: libmain.so for 32-bit and 64-bit ARM, then the APK.
The output contains code made from your own game file: never publish it.

    python3 src/port/build_android.py [arm64-v8a|armeabi-v7a ...] [--no-apk]

Needs build.py to have run once (Local/mac/gen), the Android SDK with an NDK,
and static SDL2 builds in Local/android/sdl2-<abi>/install (see README.md)."""
import os, subprocess, sys
from pathlib import Path
import build
from build import PORT, SRC, ROOT, RT, RUN, write

SDK = Path(os.environ.get('ANDROID_HOME', Path.home() / 'Library/Android/sdk'))
NDK = Path(os.environ.get('ANDROID_NDK_HOME', sorted((SDK / 'ndk').iterdir())[-1]))
BIN = next((NDK / 'toolchains/llvm/prebuilt').iterdir()) / 'bin'
API = 29
ABIS = {     # 32-bit: the cabinet's Cortex-A53; the game's addresses are the process's own
    'armeabi-v7a': ('armv7a-linux-androideabi', '-mthumb -march=armv8-a+crc -mfpu=neon-fp-armv8 -mtune=cortex-a53'),
    'arm64-v8a': ('aarch64-linux-android', '-DRECOMP_GUEST_BASE=1'),
}

def main():
    make = '--profile-make' in sys.argv
    abis = [a for a in sys.argv[1:] if a in ABIS] or list(ABIS)
    work = ROOT / 'Local/android'
    gen = ROOT / 'Local/mac/gen'
    made = work / 'gen'
    subprocess.run([sys.executable, PORT / 'make_host_queue.py', NDK / 'toolchains/llvm/prebuilt' / BIN.parent.name / 'sysroot/usr/include/GLES3/gl32.h', made / 'host_queue.inc'], check=True)
    q = lambda p: str(p).replace('$', '$$').replace(' ', '$ ').replace(':', '$:')
    out = ['builddir = ' + q(work / 'obj'),
           'rule cc', '  command = $cc $cflags $extra -MMD -MF $out.d -c "$in_" -o $out', '  depfile = $out.d', '  deps = gcc', '  description = $what',
           'rule link', '  command = $cc -shared -Wl,-soname,$soname -Wl,--no-undefined -Wl,--gc-sections -Wl,-Bsymbolic -Wl,-z,max-page-size=16384 -Wl,-u,Java_org_libsdl_app_SDLActivity_nativeRunMain $in -o $out $libs', '  description = Linking $out']
    libs = []
    # 32-bit comes twice: libmain_base.so adds a base to every address, a little
    # slower, for the starts where Android has put something at the game's own
    for abi, name in [(a, 'main') for a in abis] + [(a, 'main_base') for a in abis if a == 'armeabi-v7a']:
        triple, extra = ABIS[abi]
        if name == 'main_base': extra += ' -DRECOMP_GUEST_BASE=1'
        sdl = work / f'sdl2-{abi}/install'
        inc = [PORT / 'include', PORT, RUN, RT / 'pcrecomp/runtime/recomp32_cpu', gen, made, sdl / 'include/SDL2']
        cc = f'{BIN}/clang --target={triple}{API}'
        # --profile-make: a build that counts what runs (OR2_PROFILE); its result, put
        # together by llvm-profdata as Local/android/or2.profdata, is then used by itself
        prof = work / 'or2.profdata'
        how = '-fprofile-generate' if make else f'-fprofile-use={prof} -Wno-profile-instr-out-of-date -Wno-profile-instr-unprofiled -Wno-backend-plugin' if prof.exists() else ''
        extra += ' ' + how
        flags = (f'{extra} -fPIC -O2 -g -ffp-contract=off -ffunction-sections -fno-math-errno -D_GNU_SOURCE -DOR2_PORT=1 -DSDL_MAIN_HANDLED '
                 '-Wall -Wno-deprecated-declarations -Wno-unused -Wno-format -Wno-misleading-indentation -Wno-parentheses -Wno-unknown-pragmas '
                 + ' '.join('-I"%s"' % i for i in inc))
        objs = []
        def unit(path, extra=''):
            o = work / 'obj' / (abi if name == 'main' else abi + '-base') / (path.name + '.o')
            objs.append(o)
            out.extend([f'build {q(o)}: cc {q(path)}', f'  cc = {cc}', f'  cflags = {flags}', f'  in_ = {path}', f'  extra = {extra}', f'  what = {abi} {path.name}'])
        for line in (SRC / 'objects.txt').read_text().split():
            if line.endswith('hle_openal.c'): continue        # the game has no OpenAL import
            unit(SRC / line, '-include port.h' + (' -Dmain=or2_main' if line.endswith('host.c') else ''))
        for p in sorted(gen.glob('*.c')):
            unit(p, '-include port.h -w -fno-strict-aliasing -fwrapv -fno-stack-protector')
        for p in sorted([*PORT.glob('pgl_*.c'), PORT / 'bc_astc.c', PORT / 'win32.c', PORT / 'android_main.c']):
            unit(p)
        so = work / 'lib' / abi / f'lib{name}.so'
        libs.append(so)
        out += [f'build {q(so)}: link ' + ' '.join(q(o) for o in objs), f'  cc = {cc}', f'  soname = {so.name}',
                f'  libs = {"-fprofile-generate" if make else ""} -Wl,--whole-archive {sdl}/lib/libSDL2.a -Wl,--no-whole-archive -lz -lm -ldl -llog -landroid -lGLESv1_CM -lGLESv2 -lOpenSLES -laaudio -lc++_static -lc++abi']
    out += ['default ' + ' '.join(q(l) for l in libs), '']
    write(work / 'build.ninja', '\n'.join(out))
    r = subprocess.run(['ninja', '-C', work, '-k', '0']).returncode
    if r or '--no-apk' in sys.argv: raise SystemExit(r)
    java = Path(os.environ.get('SDL2_SOURCE', ROOT / 'Local/android/SDL2')) / 'android-project/app/src/main/java'
    env = dict(os.environ, ANDROID_HOME=str(SDK))
    if 'JAVA_HOME' not in env: env['JAVA_HOME'] = '/opt/homebrew/opt/openjdk/libexec/openjdk.jdk/Contents/Home'
    r = subprocess.run(['bash', 'gradlew', '-q', '--project-cache-dir', str(work / 'gradle-cache'), f'-Por2Work={work}', f'-Por2SdlJava={java}', 'assembleRelease'],
                       cwd=PORT / 'android', env=env).returncode
    if not r: print('Built', work / 'gradle/outputs/apk/release/app-release.apk')
    raise SystemExit(r)

if __name__ == '__main__':
    main()
