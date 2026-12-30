/* win32.c - see include/windows.h. Files, time and events over POSIX; a small
 * software canvas for the menus, with the system's own fonts. */
#define PORT_IMPL 1
#include "port.h"
#include <dirent.h>
#include <fnmatch.h>
#include <locale.h>
#include <sys/time.h>
#include <windows.h>
#include <wctype.h>
#ifdef __APPLE__
#include <mach/mach_time.h>
#endif
#ifdef __ANDROID__
#include <android/log.h>
#endif

/* ----------------------------------------------------------------- paths */
static char data_dir[1024];
__attribute__((constructor)) static void data_init(void)
{
    setlocale(LC_CTYPE, "en_US.UTF-8");            /* wide printf needs it for accents */
}
const char *port_data_dir(void)
{
    if (!data_dir[0]) {
        const char *d = getenv("OR2_DATA"), *h = getenv("HOME");
        if (d && *d) snprintf(data_dir, sizeof data_dir, "%s", d);
        else snprintf(data_dir, sizeof data_dir, "%s/Library/Application Support/OutRun 2 SP SDX", h ? h : ".");
        size_t n = strlen(data_dir);
        while (n > 1 && data_dir[n - 1] == '/') data_dir[--n] = 0;
        for (char *s = data_dir + 1; ; s++) if (*s == '/' || !*s) {
            char c = *s; *s = 0; mkdir(data_dir, 0777); *s = c;
            if (!c) break;
        }
    }
    return data_dir;
}
const char *port_path(const char *p, char *out, size_t cap)
{
    if (!strchr(p, '\\')) return p;
    snprintf(out, cap, "%s", p);
    for (char *s = out; *s; s++) if (*s == '\\') *s = '/';
    char *up;
    while ((up = strstr(out, "/../"))) {           /* "win64/.." need not exist */
        char *b = up;
        while (b > out && b[-1] != '/') b--;
        if (b == up || !strncmp(b, "..", 2)) break;
        memmove(b, up + 4, strlen(up + 4) + 1);
    }
    return out;
}
#define P(x) port_path(x, (char[2048]){0}, 2048)
FILE *port_fopen(const char *p, const char *m) { return fopen(P(p), m); }
int port_remove(const char *p) { return remove(P(p)); }
int port_rename(const char *a, const char *b) { return rename(P(a), P(b)); }
static char *narrow(const WCHAR *w, char *o, size_t cap) { WideCharToMultiByte(CP_UTF8, 0, w, -1, o, (int)cap, NULL, NULL); return o; }
#define N(w) narrow(w, (char[4096]){0}, 4096)

int MultiByteToWideChar(UINT cp, DWORD f, const char *s, int n, WCHAR *o, int cap)
{
    (void)cp; (void)f;
    const unsigned char *p = (const unsigned char *)s, *e = n < 0 ? p + strlen(s) + 1 : p + n;
    int k = 0;
    while (p < e) {
        uint32_t c = *p++;
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (more) c &= 0x3F >> more;
        while (more-- && p < e && (*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 0x3F);
        if (cap) { if (k >= cap) return 0; o[k] = (WCHAR)c; }
        k++;
    }
    return k;
}
int WideCharToMultiByte(UINT cp, DWORD f, const WCHAR *s, int n, char *o, int cap, const char *d, BOOL *u)
{
    (void)cp; (void)f; (void)d; (void)u;
    int k = 0;
    if (n < 0) n = (int)wcslen(s) + 1;
    for (int i = 0; i < n; i++) {
        uint32_t c = (uint32_t)s[i];
        char b[4]; int m = 0;
        if (c < 0x80) b[m++] = (char)c;
        else if (c < 0x800) { b[m++] = (char)(0xC0 | c >> 6); b[m++] = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { b[m++] = (char)(0xE0 | c >> 12); b[m++] = (char)(0x80 | (c >> 6 & 63)); b[m++] = (char)(0x80 | (c & 63)); }
        else { b[m++] = (char)(0xF0 | c >> 18); b[m++] = (char)(0x80 | (c >> 12 & 63)); b[m++] = (char)(0x80 | (c >> 6 & 63)); b[m++] = (char)(0x80 | (c & 63)); }
        if (cap) { if (k + m > cap) { if (k < cap) o[k] = 0; return 0; } memcpy(o + k, b, (size_t)m); }
        k += m;
    }
    return k;
}
DWORD CharUpperBuffW(WCHAR *s, DWORD n) { for (DWORD i = 0; i < n; i++) s[i] = (WCHAR)towupper((wint_t)s[i]); return n; }

static __thread DWORD last_error;
DWORD GetLastError(void) { return last_error; }
void SetLastError(DWORD e) { last_error = e; }
static BOOL done(int ok) { if (!ok) last_error = errno == EEXIST ? ERROR_ALREADY_EXISTS : errno == ENOENT ? ERROR_FILE_NOT_FOUND : 1000u + (DWORD)errno; return ok; }
DWORD GetCurrentProcessId(void) { return (DWORD)getpid(); }
ULONGLONG GetTickCount64(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (ULONGLONG)t.tv_sec * 1000 + (ULONGLONG)t.tv_nsec / 1000000; }
DWORD GetModuleFileNameA(HMODULE m, char *o, DWORD n)
{
    (void)m;
    int k = snprintf(o, n, "%s/win64/or2.exe", port_data_dir());
    for (char *s = o; *s; s++) if (*s == '/') *s = '\\';
    return k < (int)n ? (DWORD)k : n;
}
DWORD GetModuleFileNameW(HMODULE m, WCHAR *o, DWORD n) { char b[1200]; GetModuleFileNameA(m, b, sizeof b); int k = MultiByteToWideChar(CP_UTF8, 0, b, -1, o, (int)n); return k ? (DWORD)k - 1 : n; }

BOOL CreateDirectoryA(const char *p, void *s) { (void)s; return done(!mkdir(P(p), 0777)); }
BOOL CreateDirectoryW(const WCHAR *p, void *s) { return CreateDirectoryA(N(p), s); }
BOOL DeleteFileA(const char *p) { return done(!unlink(P(p))); }
BOOL DeleteFileW(const WCHAR *p) { return DeleteFileA(N(p)); }
BOOL MoveFileExA(const char *a, const char *b, DWORD f)
{
    if (!(f & MOVEFILE_REPLACE_EXISTING) && !access(P(b), F_OK)) { last_error = ERROR_ALREADY_EXISTS; return 0; }
    return done(!port_rename(a, b));
}
BOOL MoveFileExW(const WCHAR *a, const WCHAR *b, DWORD f) { return MoveFileExA(N(a), N(b), f); }
BOOL MoveFileW(const WCHAR *a, const WCHAR *b) { return MoveFileExW(a, b, 0); }
DWORD GetFileAttributesA(const char *p)
{
    struct stat s;
    if (!done(!stat(P(p), &s))) return INVALID_FILE_ATTRIBUTES;
    return S_ISDIR(s.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
}
DWORD GetFileAttributesW(const WCHAR *p) { return GetFileAttributesA(N(p)); }
UINT GetTempFileNameW(const WCHAR *dir, const WCHAR *pre, UINT u, WCHAR *out)
{
    static int n;
    (void)u;
    char b[2048];
    snprintf(b, sizeof b, "%s\\%s%x%x.tmp", N(dir), N(pre), (unsigned)getpid(), ++n);
    FILE *f = port_fopen(b, "wb");
    if (!f) return 0;
    fclose(f);
    return MultiByteToWideChar(CP_UTF8, 0, b, -1, out, MAX_PATH) ? 1 : 0;
}
FILE *_wfopen(const WCHAR *p, const WCHAR *m) { return port_fopen(N(p), N(m)); }

static FILETIME ft_from(time_t s, long ns) { ULONGLONG t = ((ULONGLONG)s + 11644473600ull) * 10000000ull + (ULONGLONG)ns / 100; return (FILETIME){ (DWORD)t, (DWORD)(t >> 32) }; }
typedef struct { DIR *d; char dir[1024], mask[256]; } Find;
BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW *o)
{
    Find *f = h;
    for (struct dirent *e; (e = readdir(f->d)); ) {
        char p[2048]; struct stat s;
        if (strcmp(f->mask, "*") && strcmp(f->mask, "*.*") && fnmatch(f->mask, e->d_name, FNM_CASEFOLD)) continue;
        snprintf(p, sizeof p, "%s/%s", f->dir, e->d_name);
        if (stat(p, &s)) continue;
        memset(o, 0, sizeof *o);
        if (!MultiByteToWideChar(CP_UTF8, 0, e->d_name, -1, o->cFileName, 260)) continue;
        o->dwFileAttributes = S_ISDIR(s.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
        if (e->d_name[0] == '.') o->dwFileAttributes |= FILE_ATTRIBUTE_HIDDEN;
        o->nFileSizeLow = (DWORD)s.st_size; o->nFileSizeHigh = (DWORD)((uint64_t)s.st_size >> 32);
        o->ftLastWriteTime = o->ftCreationTime = ft_from(s.st_mtime, 0);
        return 1;
    }
    return 0;
}
BOOL FindClose(HANDLE h) { Find *f = h; closedir(f->d); free(f); return 1; }
HANDLE FindFirstFileW(const WCHAR *m, WIN32_FIND_DATAW *o)
{
    Find *f = calloc(1, sizeof *f);
    char b[2048];
    snprintf(b, sizeof b, "%s", P(N(m)));
    char *s = strrchr(b, '/');
    if (s) { *s = 0; snprintf(f->mask, sizeof f->mask, "%s", s + 1); snprintf(f->dir, sizeof f->dir, "%s", b); }
    else { strcpy(f->dir, "."); snprintf(f->mask, sizeof f->mask, "%s", b); }
    f->d = opendir(f->dir);
    if (!f->d) { free(f); return INVALID_HANDLE_VALUE; }
    if (!FindNextFileW(f, o)) { FindClose(f); return INVALID_HANDLE_VALUE; }
    return f;
}

/* ------------------------------------------------------------------ time */
void GetSystemTimeAsFileTime(FILETIME *t) { struct timeval v; gettimeofday(&v, NULL); *t = ft_from(v.tv_sec, v.tv_usec * 1000); }
static void sys_from(const struct tm *t, int ms, SYSTEMTIME *o)
{
    *o = (SYSTEMTIME){ (WORD)(t->tm_year + 1900), (WORD)(t->tm_mon + 1), (WORD)t->tm_wday, (WORD)t->tm_mday, (WORD)t->tm_hour, (WORD)t->tm_min, (WORD)t->tm_sec, (WORD)ms };
}
void GetLocalTime(SYSTEMTIME *o) { struct timeval v; struct tm t; gettimeofday(&v, NULL); localtime_r(&v.tv_sec, &t); sys_from(&t, (int)(v.tv_usec / 1000), o); }
static LONGLONG ft_secs(const FILETIME *f) { return (LONGLONG)(((ULONGLONG)f->dwHighDateTime << 32 | f->dwLowDateTime) / 10000000ull) - 11644473600ll; }
BOOL FileTimeToLocalFileTime(const FILETIME *a, FILETIME *b) { time_t s = (time_t)ft_secs(a); struct tm t; localtime_r(&s, &t); *b = ft_from(s + t.tm_gmtoff, 0); return 1; }
BOOL FileTimeToSystemTime(const FILETIME *a, SYSTEMTIME *o) { time_t s = (time_t)ft_secs(a); struct tm t; if (!gmtime_r(&s, &t)) return 0; sys_from(&t, 0, o); return 1; }

/* --------------------------------------------------------------- handles */
enum { K_EVENT = 0x45564e54, K_THREAD, K_TIMER, K_FILE };
typedef struct { int kind, set, manual, refs; pthread_mutex_t m; pthread_cond_t c; DWORD code; LPTHREAD_START_ROUTINE f; void *arg; uint64_t due; FILE *file; } Obj;
static Obj *obj(int kind) { Obj *o = calloc(1, sizeof *o); o->kind = kind; o->refs = 1; pthread_mutex_init(&o->m, NULL); pthread_cond_init(&o->c, NULL); return o; }
static void unref(Obj *o)
{
    pthread_mutex_lock(&o->m); int n = --o->refs; pthread_mutex_unlock(&o->m);
    if (n) return;
    if (o->file) fclose(o->file);
    pthread_mutex_destroy(&o->m); pthread_cond_destroy(&o->c); free(o);
}
HANDLE CreateEventA(void *s, BOOL manual, BOOL set, const char *name) { (void)s; if (name) return NULL; Obj *o = obj(K_EVENT); o->manual = manual; o->set = set; return o; }
static void signal_obj(Obj *o) { pthread_mutex_lock(&o->m); o->set = 1; pthread_cond_broadcast(&o->c); pthread_mutex_unlock(&o->m); }
BOOL SetEvent(HANDLE h) { if (!h) return 0; signal_obj(h); return 1; }
BOOL CloseHandle(HANDLE h) { if (!h || h == INVALID_HANDLE_VALUE) return 0; unref(h); return 1; }
static uint64_t mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static void sleep_until(uint64_t due)
{
#ifdef __APPLE__
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
    uint64_t now = mono();
    if (due > now) mach_wait_until(mach_absolute_time() + (due - now) * tb.denom / tb.numer);
#else
    struct timespec t = { (time_t)(due / 1000000000ull), (long)(due % 1000000000ull) };
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) == EINTR) { }
#endif
}
DWORD WaitForSingleObject(HANDLE h, DWORD ms)
{
    Obj *o = h;
    if (!o) return WAIT_FAILED;
    if (o->kind == K_TIMER) { sleep_until(o->due); return WAIT_OBJECT_0; }
    struct timeval v; struct timespec t;
    gettimeofday(&v, NULL);
    uint64_t end = (uint64_t)v.tv_sec * 1000000000ull + (uint64_t)v.tv_usec * 1000 + (uint64_t)ms * 1000000;
    t.tv_sec = (time_t)(end / 1000000000ull); t.tv_nsec = (long)(end % 1000000000ull);
    int e = 0;
    pthread_mutex_lock(&o->m);
    while (!o->set && !e) e = ms == INFINITE ? pthread_cond_wait(&o->c, &o->m) : pthread_cond_timedwait(&o->c, &o->m, &t);
    int got = o->set;
    if (got && o->kind == K_EVENT && !o->manual) o->set = 0;
    pthread_mutex_unlock(&o->m);
    return got ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
}
static void *tramp(void *p) { Obj *o = p; o->code = o->f(o->arg); signal_obj(o); unref(o); return NULL; }
HANDLE CreateThread(void *s, size_t stack, LPTHREAD_START_ROUTINE f, void *a, DWORD flags, DWORD *id)
{
    (void)s; (void)flags; (void)id;
    Obj *o = obj(K_THREAD);
    pthread_t t; pthread_attr_t at;
    o->f = f; o->arg = a; o->refs = 2; o->code = 259;
    pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, stack > 1u << 20 ? stack : 1u << 20);
    int e = pthread_create(&t, &at, tramp, o);
    pthread_attr_destroy(&at);
    if (e) { o->refs = 1; unref(o); return NULL; }
    return o;
}
BOOL GetExitCodeThread(HANDLE h, DWORD *c) { *c = ((Obj *)h)->code; return 1; }
BOOL SetThreadPriority(HANDLE h, int p) { (void)h; (void)p; return 1; }
HANDLE CreateWaitableTimerExW(void *s, const WCHAR *n, DWORD f, DWORD a) { (void)s; (void)n; (void)f; (void)a; return obj(K_TIMER); }
BOOL SetWaitableTimer(HANDLE h, const LARGE_INTEGER *due, LONG period, void *f, void *a, BOOL r) { (void)period; (void)f; (void)a; (void)r; ((Obj *)h)->due = mono() + (uint64_t)(-due->QuadPart) * 100; return 1; }
/* Two games sharing a screen is a desktop feature that needs a second process. */
HANDLE OpenProcess(DWORD a, BOOL i, DWORD pid) { (void)a; (void)i; (void)pid; return NULL; }
HANDLE CreateFileMappingA(HANDLE f, void *s, DWORD p, DWORD hi, DWORD lo, const char *n) { (void)f; (void)s; (void)p; (void)hi; (void)lo; (void)n; return NULL; }
HANDLE OpenFileMappingA(DWORD a, BOOL i, const char *n) { (void)a; (void)i; (void)n; return NULL; }
void *MapViewOfFile(HANDLE h, DWORD a, DWORD hi, DWORD lo, size_t n) { (void)h; (void)a; (void)hi; (void)lo; (void)n; return NULL; }
HANDLE CreateFileA(const char *p, DWORD access, DWORD share, void *s, DWORD how, DWORD attr, HANDLE t)
{
    (void)share; (void)s; (void)attr; (void)t;
    FILE *f = port_fopen(p, how == CREATE_ALWAYS ? "wb" : access & GENERIC_WRITE ? "rb+" : "rb");
    if (!done(f != NULL)) return INVALID_HANDLE_VALUE;
    Obj *o = obj(K_FILE); o->file = f;
    return o;
}
BOOL WriteFile(HANDLE h, const void *d, DWORD n, DWORD *k, void *v) { (void)v; FILE *f = ((Obj *)h)->file; *k = (DWORD)fwrite(d, 1, n, f); return !fflush(f) && *k == n; }

int MessageBoxA(HWND w, const char *text, const char *title, UINT f)
{
    (void)w; (void)f;
    fprintf(stderr, "[%s] %s\n", title, text);
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_ERROR, "or2", "%s: %s", title, text);
#endif
    extern int SDL_ShowSimpleMessageBox(uint32_t, const char *, const char *, void *);
    if (!getenv("LINDBERGH_HIDDEN")) SDL_ShowSimpleMessageBox(0x10, title, text, NULL);
    return 1;
}

/* ---------------------------------------------------------------- canvas */
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "third_party/stb_truetype.h"
#pragma clang diagnostic pop

typedef struct { unsigned char *data; stbtt_fontinfo f; int state; } Face;
static Face *face_load(Face *c, const char *const *paths)
{
    if (c->state) return c->state > 0 ? c : NULL;
    c->state = -1;
    for (; *paths; paths++) {
        FILE *f = fopen(*paths, "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
        c->data = malloc((size_t)n);
        int ok = fread(c->data, 1, (size_t)n, f) == (size_t)n && stbtt_InitFont(&c->f, c->data, stbtt_GetFontOffsetForIndex(c->data, 0));
        fclose(f);
        if (ok) { c->state = 1; return c; }
        free(c->data);
    }
    return NULL;
}
#define SUP "/System/Library/Fonts/Supplemental/"
static const char *const f_reg[] = { SUP "Arial.ttf", "/system/fonts/Roboto-Regular.ttf", "/system/fonts/DroidSans.ttf", NULL },
    *const f_bold[] = { SUP "Arial Bold.ttf", "/system/fonts/Roboto-Bold.ttf", "/system/fonts/DroidSans-Bold.ttf", "/system/fonts/Roboto-Regular.ttf", NULL },
    *const f_mono[] = { "/System/Library/Fonts/Menlo.ttc", "/system/fonts/DroidSansMono.ttf", "/system/fonts/RobotoMono-Regular.ttf", NULL },
    *const f_wide[] = { SUP "Arial Unicode.ttf", "/Library/Fonts/Arial Unicode.ttf", "/system/fonts/NotoSansCJK-Regular.ttc", "/system/fonts/DroidSansFallback.ttf", NULL };
static Face faces[4];
enum { G_FONT = 1, G_BRUSH, G_PEN, G_BMP, G_STOCK };
typedef struct { int kind; COLORREF color; int width; LOGFONTW lf; uint8_t *px; int w, h, flip; } Gdi;
typedef struct { double a, d, e, f; } Xf;                 /* scale and offset is all that is used */
typedef struct { Gdi *font, *brush, *pen, *bmp; COLORREF ink; int align; Xf world; double sx, sy; int ext[4]; int cx0, cy0, cx1, cy1; } Dc;
typedef struct { Dc s, saved[4]; int nsaved; } Canvas;
static Gdi stock_font = { .kind = G_FONT, .lf = { .lfHeight = -13, .lfWeight = 400 } }, stock_brush = { .kind = G_BRUSH, .color = 0xFFFFFF },
    stock_pen = { .kind = G_PEN, .width = 1 }, null_pen = { .kind = G_PEN, .width = 0 };

HDC CreateCompatibleDC(HDC x)
{
    (void)x;
    Canvas *c = calloc(1, sizeof *c);
    c->s.font = &stock_font; c->s.brush = &stock_brush; c->s.pen = &stock_pen;
    c->s.world = (Xf){ 1, 1, 0, 0 }; c->s.sx = c->s.sy = 1;
    for (int i = 0; i < 4; i++) c->s.ext[i] = 1;
    return c;
}
BOOL DeleteDC(HDC d) { free(d); return 1; }
BOOL DeleteObject(HGDIOBJ o)
{
    Gdi *g = o;
    if (!g || g == &stock_font || g == &stock_brush || g == &stock_pen || g == &null_pen) return 0;
    free(g->px); free(g);
    return 1;
}
HBITMAP CreateDIBSection(HDC d, const BITMAPINFO *i, UINT u, void **bits, HANDLE s, DWORD o)
{
    (void)d; (void)u; (void)s; (void)o;
    int w = i->bmiHeader.biWidth, h = i->bmiHeader.biHeight;
    if (i->bmiHeader.biBitCount != 32 || w <= 0 || !h) return NULL;
    Gdi *g = calloc(1, sizeof *g);
    g->kind = G_BMP; g->w = w; g->h = h < 0 ? -h : h; g->flip = h > 0;
    g->px = calloc((size_t)g->w * (size_t)g->h, 4);
    if (!g->px) { free(g); return NULL; }
    *bits = g->px;
    return g;
}
HFONT CreateFontIndirectW(const LOGFONTW *f) { Gdi *g = calloc(1, sizeof *g); g->kind = G_FONT; g->lf = *f; return g; }
HFONT CreateFontW(int h, int w, int e, int o, int weight, DWORD it, DWORD ul, DWORD so, DWORD cs, DWORD op, DWORD cp, DWORD q, DWORD pf, const WCHAR *face)
{
    LOGFONTW f = { h, w, e, o, weight, (BYTE)it, (BYTE)ul, (BYTE)so, (BYTE)cs, (BYTE)op, (BYTE)cp, (BYTE)q, (BYTE)pf, {0} };
    wcsncpy(f.lfFaceName, face, 31);
    return CreateFontIndirectW(&f);
}
HBRUSH CreateSolidBrush(COLORREF c) { Gdi *g = calloc(1, sizeof *g); g->kind = G_BRUSH; g->color = c; return g; }
HPEN CreatePen(int s, int w, COLORREF c) { (void)s; Gdi *g = calloc(1, sizeof *g); g->kind = G_PEN; g->width = w; g->color = c; return g; }
HGDIOBJ GetStockObject(int i) { return i == NULL_PEN ? &null_pen : NULL; }
HGDIOBJ SelectObject(HDC d, HGDIOBJ o)
{
    Dc *c = &((Canvas *)d)->s; Gdi *g = o, *was = NULL;
    if (!g) return NULL;
    switch (g->kind) {
    case G_FONT: was = c->font; c->font = g; break;
    case G_BRUSH: was = c->brush; c->brush = g; break;
    case G_PEN: was = c->pen; c->pen = g; break;
    case G_BMP: { static Gdi none = { .kind = G_BMP }; was = c->bmp ? c->bmp : &none; c->bmp = g; c->cx0 = c->cy0 = 0; c->cx1 = g->w; c->cy1 = g->h; break; }
    }
    return was;
}
HGDIOBJ GetCurrentObject(HDC d, UINT t) { return t == OBJ_FONT ? ((Canvas *)d)->s.font : NULL; }
int GetObjectW(HGDIOBJ o, int n, void *out) { Gdi *g = o; if (!g || g->kind != G_FONT || n < (int)sizeof(LOGFONTW)) return 0; memcpy(out, &g->lf, sizeof(LOGFONTW)); return (int)sizeof(LOGFONTW); }
int SetBkMode(HDC d, int m) { (void)d; (void)m; return 1; }
COLORREF SetTextColor(HDC d, COLORREF c) { Dc *s = &((Canvas *)d)->s; COLORREF o = s->ink; s->ink = c; return o; }
UINT SetTextAlign(HDC d, UINT a) { ((Canvas *)d)->s.align = (int)a; return 0; }
int SetGraphicsMode(HDC d, int m) { (void)d; (void)m; return 1; }
BOOL SetWorldTransform(HDC d, const XFORM *x) { ((Canvas *)d)->s.world = (Xf){ x->eM11, x->eM22, x->eDx, x->eDy }; return 1; }
BOOL ModifyWorldTransform(HDC d, const XFORM *x, DWORD m) { (void)x; if (m == MWT_IDENTITY) ((Canvas *)d)->s.world = (Xf){ 1, 1, 0, 0 }; return 1; }
int SetMapMode(HDC d, int m) { (void)d; (void)m; return 1; }
static void ext(Dc *s) { s->sx = (double)s->ext[2] / s->ext[0]; s->sy = (double)s->ext[3] / s->ext[1]; }
BOOL SetWindowExtEx(HDC d, int x, int y, SIZE *o) { (void)o; Dc *s = &((Canvas *)d)->s; s->ext[0] = x; s->ext[1] = y; ext(s); return 1; }
BOOL SetViewportExtEx(HDC d, int x, int y, SIZE *o) { (void)o; Dc *s = &((Canvas *)d)->s; s->ext[2] = x; s->ext[3] = y; ext(s); return 1; }
int SaveDC(HDC d) { Canvas *c = d; if (c->nsaved >= 4) return 0; c->saved[c->nsaved++] = c->s; return c->nsaved; }
BOOL RestoreDC(HDC d, int n) { Canvas *c = d; if (n < 0) n += c->nsaved + 1; if (n < 1 || n > c->nsaved) return 0; c->s = c->saved[n - 1]; c->nsaved = n - 1; return 1; }
static Xf total(const Dc *s) { return (Xf){ s->world.a * s->sx, s->world.d * s->sy, s->world.e * s->sx, s->world.f * s->sy }; }
int IntersectClipRect(HDC d, int a, int b, int c, int e)
{
    Dc *s = &((Canvas *)d)->s; Xf x = total(s);
    s->cx0 = max(s->cx0, (int)lround(a * x.a + x.e)); s->cx1 = min(s->cx1, (int)lround(c * x.a + x.e));
    s->cy0 = max(s->cy0, (int)lround(b * x.d + x.f)); s->cy1 = min(s->cy1, (int)lround(e * x.d + x.f));
    return 2;
}
static void blend(Dc *s, int x, int y, COLORREF c, int a)
{
    if (x < s->cx0 || x >= s->cx1 || y < s->cy0 || y >= s->cy1 || !a) return;
    Gdi *b = s->bmp;
    uint8_t *p = b->px + ((size_t)(b->flip ? b->h - 1 - y : y) * (size_t)b->w + (size_t)x) * 4;
    int bgr[3] = { GetBValue(c), GetGValue(c), GetRValue(c) };
    for (int i = 0; i < 3; i++) p[i] = (uint8_t)(p[i] + ((bgr[i] - p[i]) * a + (bgr[i] >= p[i] ? 127 : -127)) / 255);
    p[3] = 0;
}
int FillRect(HDC d, const RECT *r, HBRUSH b)
{
    Dc *s = &((Canvas *)d)->s; Xf x = total(s);
    if (!s->bmp || !b) return 0;
    int x0 = max(s->cx0, (int)lround(r->left * x.a + x.e)), x1 = min(s->cx1, (int)lround(r->right * x.a + x.e));
    int y0 = max(s->cy0, (int)lround(r->top * x.d + x.f)), y1 = min(s->cy1, (int)lround(r->bottom * x.d + x.f));
    for (int y = y0; y < y1; y++) for (int k = x0; k < x1; k++) blend(s, k, y, ((Gdi *)b)->color, 255);
    return 1;
}
/* even-odd fill, four lines a pixel, exact coverage across */
static void fill(Dc *s, const double (*p)[2], int n, COLORREF c)
{
    if (!s->bmp) return;
    double lo = 1e9, hi = -1e9;
    for (int i = 0; i < n; i++) { lo = fmin(lo, p[i][1]); hi = fmax(hi, p[i][1]); }
    int y0 = max(s->cy0, (int)floor(lo)), y1 = min(s->cy1, (int)ceil(hi));
    float *cov = malloc((size_t)(s->bmp->w + 2) * sizeof *cov);
    for (int y = y0; y < y1; y++) {
        memset(cov, 0, (size_t)(s->bmp->w + 2) * sizeof *cov);
        for (int k = 0; k < 4; k++) {
            double yy = y + (k + .5) / 4, xs[512]; int m = 0;
            for (int i = 0, j = n - 1; i < n && m < 510; j = i++) {
                double ya = p[j][1], yb = p[i][1];
                if ((ya <= yy) == (yb <= yy)) continue;
                xs[m++] = p[j][0] + (yy - ya) * (p[i][0] - p[j][0]) / (yb - ya);
            }
            for (int i = 1; i < m; i++) { double v = xs[i]; int j = i; for (; j && xs[j - 1] > v; j--) xs[j] = xs[j - 1]; xs[j] = v; }
            for (int i = 0; i + 1 < m; i += 2) {
                double a = fmax(xs[i], s->cx0), b = fmin(xs[i + 1], s->cx1);
                for (int x = (int)a; x < b; x++) cov[x] += (float)(fmin(b, x + 1) - fmax(a, x)) / 4;
            }
        }
        for (int x = s->cx0; x < s->cx1; x++) if (cov[x] > 0) blend(s, x, y, c, (int)(fminf(cov[x], 1) * 255 + .5f));
    }
    free(cov);
}
BOOL Polygon(HDC d, const POINT *p, int n)
{
    Dc *s = &((Canvas *)d)->s; Xf x = total(s); double q[256][2];
    if (n > 256) return 0;
    for (int i = 0; i < n; i++) { q[i][0] = p[i].x * x.a + x.e; q[i][1] = p[i].y * x.d + x.f; }
    fill(s, q, n, s->brush->color);
    return 1;
}
static void rounded(Dc *s, double a, double b, double c, double e, double rx, double ry, COLORREF col)
{
    double q[64][2]; int n = 0;
    for (int k = 0; k < 4; k++) for (int i = 0; i <= 12; i++) {
        double t = (k + i / 12.) * M_PI / 2;
        q[n][0] = (k == 0 || k == 3 ? c - rx : a + rx) + rx * cos(t);
        q[n++][1] = (k < 2 ? e - ry : b + ry) + ry * sin(t);
    }
    fill(s, q, n, col);
}
BOOL RoundRect(HDC d, int a, int b, int c, int e, int w, int h)
{
    Dc *s = &((Canvas *)d)->s; Xf x = total(s);
    double X0 = a * x.a + x.e, Y0 = b * x.d + x.f, X1 = c * x.a + x.e, Y1 = e * x.d + x.f, rx = w * x.a / 2, ry = h * x.d / 2, t = s->pen->width * x.a;
    if (s->pen->width) rounded(s, X0, Y0, X1, Y1, rx, ry, s->pen->color);
    rounded(s, X0 + t, Y0 + t, X1 - t, Y1 - t, fmax(0, rx - t), fmax(0, ry - t), s->brush->color);
    return 1;
}

/* Text keeps Segoe UI's line metrics, which the layouts were drawn around. */
typedef struct { Face *f, *wide; double px, asc, height, squeeze; int italic; } Type;
static Type type_of(const Gdi *g)
{
    Type t = {0};
    int mono = !wcscmp(g->lf.lfFaceName, L"Consolas"), bold = g->lf.lfWeight >= 600;
    t.f = mono ? face_load(&faces[2], f_mono) : bold ? face_load(&faces[1], f_bold) : face_load(&faces[0], f_reg);
    if (!t.f) t.f = face_load(&faces[0], f_reg);
    t.wide = face_load(&faces[3], f_wide);
    double la = mono ? .92 : 1.079, ld = mono ? .25 : .251;
    t.px = g->lf.lfHeight < 0 ? -g->lf.lfHeight : g->lf.lfHeight / (la + ld);
    t.asc = la * t.px; t.height = (la + ld) * t.px;
    t.squeeze = mono ? .913 : .97;
    t.italic = g->lf.lfItalic;
    return t;
}
static Face *glyph(const Type *t, int cp, int *g)
{
    if (!t->f) return NULL;
    *g = stbtt_FindGlyphIndex(&t->f->f, cp);
    if (*g || !t->wide || cp <= 32) return t->f;
    int w = stbtt_FindGlyphIndex(&t->wide->f, cp);
    if (w) { *g = w; return t->wide; }
    return t->f;
}
static double advance(const Type *t, int cp)
{
    int g, a, l; Face *f = glyph(t, cp, &g);
    if (!f) return t->px * .5;
    stbtt_GetGlyphHMetrics(&f->f, g, &a, &l);
    return a * (double)stbtt_ScaleForMappingEmToPixels(&f->f, (float)t->px) * t->squeeze;
}
static double width(const Type *t, const WCHAR *s, int n) { double w = 0; for (int i = 0; i < n; i++) w += advance(t, (int)s[i]); return w; }
static void text(Dc *s, const Type *t, double x, double base, const WCHAR *str, int n)
{
    Xf m = total(s);
    if (!s->bmp) return;
    for (int i = 0; i < n; i++) {
        int g, x0, y0, x1, y1;
        Face *f = glyph(t, (int)str[i], &g);
        if (f && str[i] > 32) {
            float k = stbtt_ScaleForMappingEmToPixels(&f->f, (float)t->px), kx = (float)(k * m.a * t->squeeze), ky = (float)(k * m.d);
            double X = x * m.a + m.e, Y = base * m.d + m.f, fx = X - floor(X), fy = Y - floor(Y);
            stbtt_GetGlyphBitmapBoxSubpixel(&f->f, g, kx, ky, (float)fx, (float)fy, &x0, &y0, &x1, &y1);
            int w = x1 - x0, h = y1 - y0;
            if (w > 0 && h > 0 && w < 4096 && h < 4096) {
                unsigned char *b = calloc((size_t)w * (size_t)h, 1);
                stbtt_MakeGlyphBitmapSubpixel(&f->f, b, w, h, w, kx, ky, (float)fx, (float)fy, g);
                for (int r = 0; r < h; r++) {
                    double lean = t->italic ? -(y0 + r + .5) * .21 * m.a / m.d : 0; int whole = (int)floor(lean); float part = (float)(lean - whole);
                    for (int c = 0; c <= w; c++) {
                        float a = (c < w ? b[r * w + c] : 0) * (1 - part) + (c ? b[r * w + c - 1] : 0) * part;
                        blend(s, (int)floor(X) + x0 + c + whole, (int)floor(Y) + y0 + r, s->ink, (int)(a + .5f));
                    }
                }
                free(b);
            }
        }
        x += advance(t, (int)str[i]);
    }
}
BOOL TextOutW(HDC d, int x, int y, const WCHAR *str, int n)
{
    Dc *s = &((Canvas *)d)->s; Type t = type_of(s->font);
    text(s, &t, x, (s->align & TA_BASELINE) == TA_BASELINE ? y : y + t.asc, str, n);
    return 1;
}
BOOL GetTextExtentPoint32W(HDC d, const WCHAR *str, int n, SIZE *o) { Type t = type_of(((Canvas *)d)->s.font); o->cx = (LONG)ceil(width(&t, str, n)); o->cy = (LONG)lround(t.height); return 1; }
BOOL GetTextMetricsW(HDC d, TEXTMETRICW *o)
{
    Gdi *g = ((Canvas *)d)->s.font; Type t = type_of(g);
    memset(o, 0, sizeof *o);
    o->tmHeight = (LONG)lround(t.height); o->tmAscent = (LONG)lround(t.asc); o->tmDescent = o->tmHeight - o->tmAscent;
    o->tmInternalLeading = o->tmHeight - (LONG)lround(t.px); o->tmAveCharWidth = (LONG)lround(t.px * .53); o->tmWeight = g->lf.lfWeight;
    return 1;
}
int DrawTextW(HDC d, const WCHAR *str, int n, RECT *r, UINT f)
{
    Dc *s = &((Canvas *)d)->s; Type t = type_of(s->font);
    if (n < 0) n = (int)wcslen(str);
    double y = r->top, room = r->right - r->left;
    if (f & DT_SINGLELINE && f & DT_VCENTER) y += (r->bottom - r->top - t.height) / 2;
    int keep[4] = { s->cx0, s->cy0, s->cx1, s->cy1 };
    IntersectClipRect(d, r->left, r->top, r->right, r->bottom);
    for (int i = 0; i < n; ) {
        int e = i, sp = -1;
        if (f & DT_SINGLELINE) e = n;
        else {
            double w = 0;
            for (; e < n && str[e] != '\n'; e++) {
                if (str[e] == ' ') sp = e;
                w += advance(&t, (int)str[e]);
                if ((f & DT_WORDBREAK) && w > room && str[e] != ' ' && e > i) { if (sp > i) e = sp; break; }
            }
        }
        double w = width(&t, str + i, e - i), x = f & DT_CENTER ? r->left + (room - w) / 2 : f & DT_RIGHT ? r->right - w : r->left;
        text(s, &t, x, y + t.asc, str + i, e - i);
        y += t.height;
        i = e;
        if (i < n && (str[i] == '\n' || str[i] == ' ')) i++;
    }
    s->cx0 = keep[0]; s->cy0 = keep[1]; s->cx1 = keep[2]; s->cy1 = keep[3];
    return (int)lround(y - r->top);
}
