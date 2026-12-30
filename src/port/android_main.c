/* android_main.c - the Android entry point, called on SDL's thread with the
 * folder GameActivity found, and the Arcade1Up cabinet's own controls.
 *
 * The wheel, pedals, lever and buttons are read from the cabinet's devices and
 * become an SDL controller, so the game's settings, menus and feedback treat
 * them like any other. Its rumble goes to the wheel's motor. */
#include "port.h"
#include <SDL.h>
#include <android/log.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <sys/system_properties.h>
#include <unistd.h>
#undef exit
#undef _exit
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "or2", __VA_ARGS__)

int or2_main(int argc, char **argv);
extern int port_in_menu;                       /* host_sdl.c: the pit stop is open */
int port_in_race(void);
static char root[1024];

/* ---- the activity ---- */
static JNIEnv *env_of(jobject *act, jclass *cls)
{
    JNIEnv *e = SDL_AndroidGetJNIEnv();
    *act = (jobject)SDL_AndroidGetActivity();
    *cls = (*e)->GetObjectClass(e, *act);
    return e;
}
static void call_void(const char *name)
{
    jobject a; jclass c; JNIEnv *e = env_of(&a, &c);
    (*e)->CallVoidMethod(e, a, (*e)->GetMethodID(e, c, name, "()V"));
    if ((*e)->ExceptionCheck(e)) { (*e)->ExceptionDescribe(e); (*e)->ExceptionClear(e); }
    (*e)->DeleteLocalRef(e, a); (*e)->DeleteLocalRef(e, c);
}

/* Every exit() of the runtime comes here. 75 asks for a restart. */
void port_exit(int code)
{
    LOG("exit %d", code);
    fflush(NULL);
    call_void(code == 75 ? "restartGame" : "finish");
    usleep(code == 75 ? 3000000 : 400000);
    _exit(0);
}

/* ---- the cabinet's controls ---- */
static int cab_feedback;
static float cab_shake, cab_steady;
static int SDLCALL cab_rumble(void *u, Uint16 low, Uint16 high)
{
    /* The motor has five strengths and only buzzes: send the jolts, by how far
     * the rumble rises above its own running average. */
    static const float gain[4] = { 0, 1.f, 1.5f, 2.5f };
    (void)u;
    float v = (low > high ? low : high) / 65535.f;
    float jolt = (v - cab_steady) * gain[cab_feedback & 3];
    cab_shake = fmaxf(cab_shake * .8f, fmaxf(0, jolt));
    cab_steady += (v - cab_steady) / 4.f;
    jobject a; jclass c; JNIEnv *e = env_of(&a, &c);
    static jmethodID m;
    if (!m) m = (*e)->GetMethodID(e, c, "shakeWheel", "(F)V");
    (*e)->CallVoidMethod(e, a, m, (jfloat)fminf(cab_shake, 1));
    (*e)->DeleteLocalRef(e, a); (*e)->DeleteLocalRef(e, c);
    return 0;
}

static int cab_analog = -1, cab_buttons = -1;
static SDL_Joystick *cab_pad;
int port_cabinet;                /* the controls below are there */
static int pedal_low[2] = { 200, 200 };         /* fully pressed: learnt as it is used */
static Sint16 pedal(int i, int v)
{
    if (v < pedal_low[i]) pedal_low[i] = v;
    int span = 250 - pedal_low[i], p = 250 - v;
    if (p < 0) p = 0;
    if (p > span) p = span;
    return (Sint16)(p * 65534 / span - 32767);
}
static void button(int b, int on) { SDL_JoystickSetVirtualButton(cab_pad, b, (Uint8)(on != 0)); }
static void *cab_thread(void *u)
{
    (void)u;
    int prev = 0, coin = 0, start = 0;
    pthread_setname_np(pthread_self(), "cabinet input");
    for (;; usleep(4000)) {
        unsigned char b[4] = { 255, 255, 128, 0 }, k[4] = { 0 };
        if (read(cab_analog, b, 4) >= 3) {
            int x = b[2] < 128 ? (b[2] - 128) * 256 : (b[2] - 128) * 258;
            SDL_JoystickSetVirtualAxis(cab_pad, SDL_CONTROLLER_AXIS_LEFTX, (Sint16)x);
            SDL_JoystickSetVirtualAxis(cab_pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT, pedal(0, b[0]));
            SDL_JoystickSetVirtualAxis(cab_pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, pedal(1, b[1]));
        }
        if (cab_buttons < 0 || read(cab_buttons, k, 4) < 2) continue;
        int now = k[0] | k[1] << 8, race = port_in_race() && !port_in_menu;
        int up = now & 0x40, down = now & 0x4000;
        button(SDL_CONTROLLER_BUTTON_DPAD_UP, race ? down : up);     /* the lever pulled down shifts up */
        button(SDL_CONTROLLER_BUTTON_DPAD_DOWN, race ? up : down);
        button(SDL_CONTROLLER_BUTTON_A, (now & 0x80) || (port_in_menu && (now & 0x20)));
        button(SDL_CONTROLLER_BUTTON_B, port_in_menu && (now & 0x200));
        button(SDL_CONTROLLER_BUTTON_Y, !port_in_menu && (now & 0x200));     /* LIVE: the pit stop */
        /* START puts a coin in first, outside a race */
        if ((now & 0x20) && !(prev & 0x20) && !race && !port_in_menu) coin = 30, start = 70;
        button(SDL_CONTROLLER_BUTTON_BACK, coin > 0);
        button(SDL_CONTROLLER_BUTTON_START, race ? now & 0x20 : start > 0 && start < 40);
        if (coin) coin--;
        if (start) start--;
        prev = now;
    }
    return NULL;
}
void port_cabinet_start(void)
{
    cab_analog = open("/dev/umidokey3", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (cab_analog < 0) { if (errno != ENOENT) LOG("umidokey3: %s", strerror(errno)); return; }
    cab_buttons = open("/dev/umidokey", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    jobject a; jclass c; JNIEnv *e = env_of(&a, &c);
    cab_feedback = (*e)->CallIntMethod(e, a, (*e)->GetMethodID(e, c, "wheelFeedback", "()I"));
    (*e)->DeleteLocalRef(e, a); (*e)->DeleteLocalRef(e, c);
    SDL_VirtualJoystickDesc d; SDL_zero(d);
    d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION; d.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    d.naxes = 6; d.nbuttons = 15; d.name = "Arcade1Up cabinet"; d.vendor_id = 0x1209; d.product_id = 0x0a1c;
    if (cab_feedback) d.Rumble = cab_rumble;
    int i = SDL_JoystickAttachVirtualEx(&d);
    if (i < 0 || !(cab_pad = SDL_JoystickOpen(i))) { LOG("cabinet controls: %s", SDL_GetError()); return; }
    port_cabinet = 1;
    pthread_t t;
    if (!pthread_create(&t, NULL, cab_thread, NULL)) pthread_detach(t);
    LOG("cabinet controls on, buttons %d, feedback %d", cab_buttons, cab_feedback);
}

/* the game's sound output is SDL's (hle_segaapi.c); it has no OpenAL import */
void host_audio_pause_devices(int pause) { (void)pause; }
void host_audio_toggle_mute(void) { }
void hle_register_openal(void) { }

/* ---- start ---- */
/* The first start's settings: the arcade's own look, which a small GPU can
 * draw at 60. Everything can be changed in the pit stop. */
static const char first_ini[] =
    "[OutRun]\n"
    "resolution=0\n"
    "bloom=10\n"
    "sun=10\n"
    "fxaa=0\n"
    "af=1\n"
    "stick=0\n"
    "deadzone=14\n"
    "keyboard=80 79 82 81 6 40 29 27 25 \n"
    "controller=32 33 4 6 3 0 11 12 9 10 \n"
    "force=6\n"
    "vibration=7\n"
    "shared=0\n"
    "crt=0\n"
    "intensity=10\n"
    "reflections=0\n"
    "\n"
    "[Arcade]\n"
    "freeplay=1\n"
    "level=2\n"
    "bonus=0\n"
    "region=1\n"
    "autoskip=1\n"
    "sensitivity=100\n"
    "ramp=10\n"
    "display=0\n"
    "music=100\n"
    "motor=100\n"
    "effects=100\n"
    "\n"
    "[Deluxe]\n"
    "coast=0 0 0 0 0 0 0 0 0 0 0 0 0\n"
    "advanced=0 0 0 0\n"
    "chrono=1 6 1\n"
    "camera=0 0 0\n"
    "scene_detail=0 0 0 0 0\n"
    "drive_audio=100 7 6 9 5 5\n"
    "frame_rate=60\n";

static void *game(void *p)
{
    (void)p;
    static char *argv[] = { "or2", "Jennifer_VGA", NULL };
    port_exit(or2_main(2, argv));
    return NULL;
}
JNIEXPORT int SDL_main(int argc, char **argv)
{
    if (argc < 2 || !argv[1][0]) for (;;) pause();       /* the activity says what is missing */
    snprintf(root, sizeof root, "%s", argv[1]);
    char p[1200];
    snprintf(p, sizeof p, "%s/runtime.log", root); freopen(p, "w", stderr); setvbuf(stderr, NULL, _IOLBF, 4096);
    snprintf(p, sizeof p, "%s/play.log", root); freopen(p, "w", stdout);
    static const char *dirs[] = { "test/disk1", "test/disk1/rankingdata", "test/disk1/recordedata", "win64", "Custom Radio", "Photos" };
    for (unsigned i = 0; i < sizeof dirs / sizeof *dirs; i++) { snprintf(p, sizeof p, "%s/%s", root, dirs[i]); mkdir(p, 0775); }
    for (int i = 2; i < argc; i++) {                     /* the launcher's options */
        char *q = strchr(argv[i], '=');
        if (q && q[1] && !strncmp(argv[i], "OR2_", 4)) { *q = 0; setenv(argv[i], q + 1, 1); LOG("option %s %s", argv[i], q + 1); }
    }
    setenv("OR2_DATA", root, 1); setenv("HOME", root, 1);
    setenv("OR2_LAUNCHED", "1", 0); setenv("LINDBERGH_ARB_GLSL", "0", 1); setenv("LINDBERGH_RAW_MOUSE", "0", 1);
    setenv("LINDBERGH_REGION", "1", 0); setenv("LINDBERGH_COUNTRY", "1", 0);
    setenv("LINDBERGH_GL_THREAD", "1", 0);
    snprintf(p, sizeof p, "%s/textures.astc", root); setenv("OR2_ASTC", p, 0);
    snprintf(p, sizeof p, "%s/shaders", root); setenv("OR2_SHADERS", p, 0);
    snprintf(p, sizeof p, "%s/shaders.list", root); setenv("OR2_SHADER_LIST", p, 0);
    snprintf(p, sizeof p, "%s/OutRun.ini", root);
    if (access(p, F_OK)) { FILE *o = fopen(p, "w"); if (o) { fputs(first_ini, o); fclose(o); } }
    /* a 4:3 screen gets the arcade's own shape, up to 1280x960; the cabinet, the 32-bit
     * machine among them, 960x720: as sharp as its processor can keep up with */
    SDL_DisplayMode dm;
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO) && !SDL_GetDesktopDisplayMode(0, &dm)) {
        int w = dm.w > dm.h ? dm.w : dm.h, h = dm.w > dm.h ? dm.h : dm.w;
        LOG("screen %dx%d at %d Hz", w, h, dm.refresh_rate);
        if (w * 10 < h * 15) {
            setenv("LINDBERGH_WIDE", "0", 0);
            if (h > 960) h = 960;
            if (sizeof(void *) == 4 && h > 720) h = 720;
            snprintf(p, sizeof p, "%dx%d", h * 4 / 3, h); setenv("OR2_SIZE", p, 0);
        }
    }
    /* tests: NAME=value lines pushed with adb, used once */
    snprintf(p, sizeof p, "%s/env.txt", root);
    FILE *f = fopen(p, "r");
    if (f) {
        char l[4096];
        while (fgets(l, sizeof l, f)) { l[strcspn(l, "\n")] = 0; char *q = strchr(l, '='); if (q) { *q = 0; setenv(l, q + 1, 1); } }
        fclose(f); unlink(p);
    }
    snprintf(p, sizeof p, "%s/test/disk0/Jennifer", root);
    if (chdir(p)) { LOG("%s: %s", p, strerror(errno)); return 0; }
    LOG("game folder %s", p);
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");
    /* lifted code nests deeply: more stack than a Java thread's */
    pthread_attr_t a; pthread_t t;
    pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8u << 20);
    if (!pthread_create(&t, &a, game, NULL)) pthread_join(t, NULL);
    return 0;
}
