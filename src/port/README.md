# macOS and Android ports

The game's code is recompiled from your own SDX 1.003 `Jennifer_VGA`, as on
Windows. This folder replaces what was Windows-only:

| File | What |
| --- | --- |
| `pgl_*.c`, `include/pgl.h` | the renderer: the game's fixed-function / ARB-program OpenGL on GL 4.1 core (Mac) or OpenGL ES 3.0 and up (Android) |
| `win32.c`, `include/windows.h` | the Windows calls the runtime uses: files, time, threads, a software text canvas |
| `mac.m` | the application: first-run setup, start window, the game as a child process |
| `port_*.h` | custom radio (FLAC, WAV, MP3), PNG photos, input, display stubs |
| `port_glshadow.h` | GL state the game reads back, kept on its own thread so the GL thread is not waited for |
| `bc_astc.*`, `tools/astcpack.cpp`, `prepare_android.py` | DXT textures to ASTC, on the device and ahead of time |
| `android_main.c`, `android/` | the Android application and the Arcade1Up cabinet's controls |
| `build_android.py` | the APK, into `Local/android` |
| `build.py` | generates, patches and compiles everything into `Local/mac` |

## Building

Needs an Apple silicon Mac, Xcode's command line tools, `ninja`, Python 3 with
capstone 5 (in `Local/mac/pylib`), and a static SDL2 in `Local/mac/sdl2/install`.

```sh
python3 src/port/build.py "<game>/disk0/Jennifer/Jennifer_VGA"
```

The result is `Local/mac/OutRun 2 SP SDX.app`. It contains code made from the
game: it is for your own use, never publish it.

## Where things are

`~/Library/Application Support/OutRun 2 SP SDX`: the checked copy of the game,
`OutRun.ini`, records, `Custom Radio`, `Photos`, and `runtime.log`.

## Different from Windows

- Split screen is not available (it relies on Windows shared memory).
- The race runs at 60 Hz; the 120 Hz interpolation needs compute shaders,
  which macOS OpenGL lacks. HDR output is not available either.
- No impulse triggers or force-feedback wheels beyond what SDL offers.

## Checking a build

`OR2_GLCHECK=1` reports GL errors after each call, `OR2_GLSTAT=1` counts draws,
`OR2_GLDUMP=<frame>` lists a frame's draws, `OR2_GLSL_DUMP=1` prints shaders.
`OR2_APP_TEST=<game folder>` sets the app up and starts it without a click.

`OR2_SIZE=640x480 LINDBERGH_WIDE=0` renders at a size that is not in the menu, here
the arcade's 4:3 one. On Android, also test a size other than the screen's: that
path scales the picture and is not used otherwise.

## Frame times

`OR2_PERF=1` prints a race's frame times at exit: `cpu`/`work` up to the present,
without the pacing wait, and `swap`, the present. `OR2_PERF=2` also waits for the
GPU each frame. `OR2_PERF_FREE=1` lets races run unpaced. `OR2_PASS=<frame>` gives
the GPU's time for each framebuffer pass, averaged over 60 frames from there on;
use it in a run of its own, as reading the timers back slows those frames.

At 60 Hz the Mac lowers its clocks, so the same work takes longer than unpaced,
and CPU times differ by up to 0.5 ms from one start to the next. To compare two
ways of doing something, switch between them on `pgl_ab` in the code and run with
`OR2_PERF_AB=1`: it flips every 8 frames and each side gets its own report.

## Driving every stage by itself

`OR2_TOUR=3` drives OutRun2 SP's 15 stages in one race, `OR2_TOUR=4` OutRun2's, with
the timer held; it needs key presses to get through the menus and `OR2_TEST=1
OR2_DRIVE=1` for the gas. Each stage logs `[tour]` with the process's memory and
`[mem]` with the textures, buffers and programs. With it:

- `OR2_TOUR_DRAW=16` draws one frame in 16. The others still choose their programs
  and load their textures, so a tour takes 3 minutes and not 20.
- `OR2_TOUR_LOG=1` logs where the car is, `OR2_TOUR_TABLE=<file>` takes the stages
  from another `csc_data_*.bin`, `OR2_MEMLIST=1` lists the big textures.
- `OR2_ES_LIST=<file>` (Mac) collects the shader programs as Android has them.

Memory over all 15 stages of either set stays level: on the Mac 770 MB at the first
stage and 935 MB at the last (0.4 MB for each new shader, inside Apple's driver); on
Android 234 to 275 MB, without the graphics memory, which an emulator does not count.

A finished tour saves a ghost, and the next one draws it: run a tour twice to cover both.
On Android the GL has a thread of its own (`gl_thread.c`). Code of ours that the game
calls between its draws must go through `glq_call()`; `OR2_GLCHECK=1` reports GL calls
from the wrong thread, along with GL's own errors.

`port_files.h` frees a lock in the game's own file queue. At the end of SP's stage 14
it could keep the last stage from loading, if frames outran the file service.

# Android

One APK with 32-bit (armeabi-v7a) and 64-bit (arm64-v8a) code, Android 10 or
later, OpenGL ES 3.0 or later. ASTC is used where the GPU has it.

```sh
python3 src/port/build.py "<game>/disk0/Jennifer/Jennifer_VGA"   # once: generates the C code
python3 src/port/build_android.py
python3 src/port/prepare_android.py "<game>"
```

Needs the Android SDK and an NDK, a JDK, `ninja`, the SDL2 2.32 source in
`Local/android/SDL2`, static builds of it in `Local/android/sdl2-<abi>/install`,
and ARM's ASTC encoder source in `Local/android/astc-encoder`.

Install `Local/android/gradle/outputs/apk/release/app-release.apk`, start it
once, and copy what is in `Local/android/device` to
`Android/data/org.or2sdx/files/` on the internal storage or the SD card. The APK
holds code made from the game: like the Mac app, never publish it.

- `textures.astc`: every texture, with 6x6, 5x5 or 4x4 blocks by measured
  quality. It is mapped, not loaded, and let go of again after each upload. Atlases the game puts together while it
  runs are rewritten from DXT to ASTC 4x4 on the spot.
- `shaders.list`: programs to build on the first start, behind a progress bar.
  Later starts load them all from `files/shaders` before the game begins, so a race
  finds them ready. To renew it, collect lists with `OR2_ES_LIST` on the Mac, or copy
  `files/shaders/list` (what a device had to build itself) and join them:
  `merge_shaders.py Local/android/shaders.list <lists...>`. Name the present list
  among them to keep it. Use lists of one run each: a program that a run needs twice
  is kept twice. Then run `prepare_android.py`.
- A 4:3 screen gets the arcade's own picture (up to 1280x960), others 16:9.
- `libmain_base.so` is the 32-bit fallback for starts where Android occupies
  the game's addresses (`GameActivity.library`).

Cabinet controls: START inserts a coin and starts, LIVE opens the pit stop (and
goes back in it), VIEW changes the view and selects, the lever shifts and moves
through menus.

For tests, `files/env.txt` with `NAME=value` lines is read once at the next
start; the logs are `files/runtime.log` and `files/play.log`.
