/* pgl_queue.c - the driver's calls on a thread of their own (Android).
 *
 * The queue in gl_thread.c takes the game's GL off the game's thread. What is
 * left there is two jobs of about the same size: making today's GL out of the
 * game's, and the driver's own work. On the cabinet's four slow cores each
 * gets one. The host's functions are all called through the table G: once this
 * starts, G holds stand-ins (host_queue.inc) that copy a call into a ring, and
 * the thread here, which has the context, makes it.
 *
 * A call that answers, or whose data is not copied, waits until it is made.
 * Those a frame needs are answered without waiting: names come from a stock,
 * and a query's state is what the driver's thread last found.
 * OR2_DRIVER_THREAD=0 turns it off. */
#ifdef __ANDROID__
#include <pthread.h>
#include <time.h>
#include <SDL.h>
#include <SDL_syswm.h>
#include "pgl_int.h"

struct PglHost R;                               /* the driver's own */
#define RING (2u << 20)                         /* a busy frame is 0.5 MB */
#define COPY_MOST (512u << 10)
#define PUBLISH 1024                            /* bytes gathered before the other thread is told */
enum {
#define HQ_ENUM
#include "host_queue.inc"
#undef HQ_ENUM
    H_COUNT, H_WRAP = H_COUNT, H_WAIT, H_CALL, H_STOP, H_STOCK, H_QBEGIN, H_QASK, H_FENCE, H_UNFENCE
};
static const char *const names[] = {
#define HQ_NAMES
#include "host_queue.inc"
#undef HQ_NAMES
};
typedef struct { uint32_t op, size; } Head;     /* size: with this header, a multiple of 8 */
static _Alignas(16) uint8_t ring[RING];
static _Alignas(64) _Atomic uint32_t head;      /* bytes written and read; they wrap at 4 GB, a multiple of RING */
static _Alignas(64) _Atomic uint32_t tail;
static _Alignas(64) uint32_t mine, told, room;  /* the writer's */
static _Alignas(64) _Atomic uint32_t done; static uint32_t asked;
static _Alignas(64) _Atomic int asleep, waiting;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static pthread_t thread; static int on;
static unsigned waits[H_COUNT + 16];
static inline void rest(void) { __asm__ volatile("yield"); }

static void tell(void)
{
    told = mine;
    atomic_store(&head, mine);
    if (atomic_load(&asleep)) { pthread_mutex_lock(&mu); pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu); }
}
/* the writer waits for the reader: a moment awake, then asleep */
#define WAIT_UNTIL(cond) do { \
    for (int i_ = 0; i_ < 300 && !(cond); i_++) rest(); \
    if (!(cond)) { pthread_mutex_lock(&mu); atomic_store(&waiting, 1); while (!(cond)) pthread_cond_wait(&cv, &mu); atomic_store(&waiting, 0); pthread_mutex_unlock(&mu); } \
} while (0)
static void need(uint32_t n)
{
    if (room >= n) return;
    room = RING - (mine - atomic_load_explicit(&tail, memory_order_acquire));
    if (room >= n) return;
    tell();
    WAIT_UNTIL(RING - (mine - atomic_load(&tail)) >= n);
    room = RING - (mine - atomic_load(&tail));
}
static void *put(uint32_t op, size_t bytes)
{
    uint32_t n = ((uint32_t)bytes + (uint32_t)sizeof(Head) + 7) & ~7u, at = mine % RING;
    if (at + n > RING) {
        need(RING - at);
        *(Head *)(ring + at) = (Head){ H_WRAP, RING - at };
        room -= RING - at; mine += RING - at; at = 0;
    }
    need(n);
    Head *h = (Head *)(ring + at);
    h->op = op; h->size = n;
    room -= n; mine += n;
    return h + 1;
}
static inline void put_done(uint32_t op) { (void)op; if (mine - told >= PUBLISH) tell(); }
static void wait_for(uint32_t op, void *args)
{
    waits[op < H_COUNT ? op : H_COUNT + (op - H_COUNT) % 16]++;
    struct { void *args; uint32_t op, seq; } *a = put(H_WAIT, sizeof *a);
    uint32_t seq = ++asked;
    a->args = args; a->op = op; a->seq = seq;
    tell();
    WAIT_UNTIL(atomic_load(&done) == seq);
}

#define HQ_STUBS
#include "host_queue.inc"
#undef HQ_STUBS

/* ---- names from a stock ---- */
#define STOCK 128
typedef struct { GLuint name[STOCK]; int left, buffers; } Stock;
static Stock stock[2] = { { .buffers = 0 }, { .buffers = 1 } };
static void names_from(Stock *s, GLsizei n, GLuint *o)
{
    while (n-- > 0) { if (!s->left) { wait_for(H_STOCK, s); s->left = STOCK; } *o++ = s->name[--s->left]; }
}
static void q_GenTextures(GLsizei n, GLuint *o) { names_from(&stock[0], n, o); }
static void q_GenBuffers(GLsizei n, GLuint *o) { names_from(&stock[1], n, o); }

/* ---- queries ---- */
#define QUERIES 1024
static struct { uint32_t asked, turn; _Atomic uint64_t found; } qu[QUERIES];     /* found: turn, and 1 + the result */
typedef struct { GLenum target; GLuint id; uint32_t turn; } Q;
static void q_BeginQuery(GLenum target, GLuint id)
{
    Q *a = put(H_QBEGIN, sizeof *a); a->target = target; a->id = id; put_done(H_QBEGIN);
    if (id < QUERIES) { qu[id].turn++; qu[id].asked = 0; }
}
static void q_GetQueryObjectuiv(GLuint id, GLenum p, GLuint *o)
{
    if (id >= QUERIES) { *o = p == GL_QUERY_RESULT_AVAILABLE; return; }
    uint64_t f = atomic_load(&qu[id].found);
    if (f >> 32 == qu[id].turn && (uint32_t)f) { *o = p == GL_QUERY_RESULT_AVAILABLE ? 1 : (GLuint)f - 1; return; }
    if (p == GL_QUERY_RESULT_AVAILABLE) { *o = 0; Q *a = put(H_QASK, sizeof *a); a->id = id; a->turn = qu[id].turn; put_done(H_QASK); return; }
    A_GetIntegerv b = { id, (GLint *)o }; wait_for(H_QASK, &b);
}

/* ---- fences ---- */
#define FENCES 64
static struct { GLsync real; _Atomic int used; } fence[FENCES];
static GLsync q_FenceSync(GLenum c, GLbitfield f)
{
    (void)c; (void)f;
    static unsigned next;
    for (int i = 0; i < FENCES; i++, next++) if (!atomic_load(&fence[next % FENCES].used)) {
        unsigned k = next++ % FENCES;
        atomic_store(&fence[k].used, 1);
        uint32_t *a = put(H_FENCE, 8); *a = k; put_done(H_FENCE);
        return (GLsync)&fence[k];
    }
    return NULL;
}
typedef struct { GLsync s; GLuint64 t; GLenum back; } W;
static GLenum q_ClientWaitSync(GLsync s, GLbitfield f, GLuint64 t) { (void)f; W a = { s, t, 0 }; wait_for(H_FENCE, &a); return a.back; }
static void q_DeleteSync(GLsync s) { if (!s) return; uint32_t *a = put(H_UNFENCE, 8); *a = (uint32_t)(((uintptr_t)s - (uintptr_t)fence) / sizeof fence[0]); put_done(H_UNFENCE); }

/* ---- the driver's thread ---- */
typedef struct { void (*fn)(void *); void *arg; } Call;
static _Atomic double cpu_ms;
static void make_(uint32_t op, void *p);
/* OR2_DRIVER_TIMES=1: where the driver's thread is held up, by the clock */
static int timing; static double held[H_COUNT + 16]; static unsigned long calls[H_COUNT + 16];
static double clock_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec * 1e-6; }
static void make(uint32_t op, void *p)
{
    if (!timing) { make_(op, p); return; }
    double a = clock_ms(); make_(op, p); held[op] += clock_ms() - a; calls[op]++;
}
static void make_(uint32_t op, void *p)
{
    switch (op) {
#define HQ_CASES
#include "host_queue.inc"
#undef HQ_CASES
    case H_CALL: { Call *a = p; a->fn(a->arg); struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); atomic_store(&cpu_ms, t.tv_sec * 1e3 + t.tv_nsec * 1e-6); break; }
    case H_STOCK: { Stock *s = p; if (s->buffers) R.GenBuffers(STOCK, s->name); else R.GenTextures(STOCK, s->name); break; }
    case H_QBEGIN: { Q *a = p; R.BeginQuery(a->target, a->id); break; }
    case H_QASK: {
        Q *a = p; GLuint ok = 0, v = 0;
        R.GetQueryObjectuiv(a->id, GL_QUERY_RESULT_AVAILABLE, &ok);
        if (ok) { R.GetQueryObjectuiv(a->id, GL_QUERY_RESULT, &v); if (v == ~0u) v--; atomic_store(&qu[a->id].found, (uint64_t)a->turn << 32 | (v + 1)); }
        break;
    }
    case H_FENCE: fence[*(uint32_t *)p].real = R.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0); break;
    case H_UNFENCE: { uint32_t k = *(uint32_t *)p; R.DeleteSync(fence[k].real); fence[k].real = NULL; atomic_store(&fence[k].used, 0); break; }
    }
}
static int (*take)(void); static _Atomic int took;
static void *driver(void *arg)
{
    (void)arg;
    int ok = take();
    pthread_mutex_lock(&mu); atomic_store(&took, ok ? 1 : -1); pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu);
    if (!ok) return NULL;
    uint32_t t = 0, h = 0;
    for (;;) {
        if (t == h) {
            for (int i = 0; i < 300 && (h = atomic_load_explicit(&head, memory_order_acquire)) == t; i++) rest();
            if (h == t) {
                pthread_mutex_lock(&mu);
                atomic_store(&asleep, 1);
                while ((h = atomic_load(&head)) == t) pthread_cond_wait(&cv, &mu);
                atomic_store(&asleep, 0);
                pthread_mutex_unlock(&mu);
            }
        }
        Head *r = (Head *)(ring + t % RING);
        uint32_t n = r->size, op = r->op; void *p = r + 1; int stop = 0, answer = 0;
        if (op == H_WAIT) {
            struct { void *args; uint32_t op, seq; } *a = p;
            uint32_t seq = a->seq;
            if (a->op == H_FENCE) { W *w = a->args; double b = clock_ms(); w->back = R.ClientWaitSync(((__typeof__(&fence[0]))w->s)->real, GL_SYNC_FLUSH_COMMANDS_BIT, w->t); held[H_UNFENCE] += clock_ms() - b; }
            else if (a->op == H_QASK) { A_GetIntegerv *q = a->args; R.GetQueryObjectuiv(q->pname, GL_QUERY_RESULT, (GLuint *)q->data); }
            else if (a->op == H_STOP) { SDL_GL_MakeCurrent(SDL_GL_GetCurrentWindow(), NULL); stop = 1; }
            else make(a->op, a->args);
            atomic_store(&done, seq); answer = 1;
        } else if (op != H_WRAP) { make(op, p); answer = op == H_CALL; }
        t += n;
        /* the writer is told of the room now and then: each time costs it a cache line */
        if (answer || t == h || (t & 0x7FFF) < n) {
            atomic_store(&tail, t);
            if (atomic_load(&waiting)) { pthread_mutex_lock(&mu); pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu); }
        }
        if (stop) return NULL;
    }
}

int pgl_queue_on(void) { return on && !pthread_equal(pthread_self(), thread); }
/* the end of a frame: the driver may be one behind, not more */
static _Atomic unsigned shown; static unsigned sent;
/* Leaving the app takes the window's surface away, and coming back brings another.
 * SDL gives that to the thread that reads its events only, so the one that draws
 * looks for itself. */
void pgl_android_swap(SDL_Window *w)
{
    static void *had; SDL_SysWMinfo i; SDL_VERSION(&i.version);
    if (SDL_GetWindowWMInfo(w, &i)) {
        void *now = (void *)i.info.android.surface;
        if (!now) { had = &had; SDL_Delay(10); return; }
        if (had && now != had) {
            SDL_GLContext c = SDL_GL_GetCurrentContext();
            SDL_GL_MakeCurrent(w, NULL);
            if (SDL_GL_MakeCurrent(w, c)) { fprintf(stderr, "[pgl] the new surface: %s\n", SDL_GetError()); SDL_GL_MakeCurrent(w, c); }
            else fprintf(stderr, "[pgl] drawing to a new surface\n");
        }
        had = now;
    }
    SDL_GL_SwapWindow(w);
}
static void swap(void *w) { pgl_android_swap(w); atomic_fetch_add(&shown, 1); }
void pgl_queue_swap(void *w)
{
    Call *a = put(H_CALL, sizeof *a); a->fn = swap; a->arg = w; put_done(H_CALL);
    tell(); sent++;
    WAIT_UNTIL(sent - atomic_load(&shown) <= 1);
}
int pgl_queue_start(int (*take_context)(void))
{
    const char *e = getenv("OR2_DRIVER_THREAD");
    if (on || !pgl_es || (e && *e == '0')) return on;
    take = take_context;
    R = G; timing = getenv("OR2_DRIVER_TIMES") != NULL;
    if (pthread_create(&thread, NULL, driver, NULL)) return 0;
    WAIT_UNTIL(atomic_load(&took));
    if (atomic_load(&took) < 0) { pthread_join(thread, NULL); return 0; }
    room = RING; on = 1;
#define HQ_TABLE
#include "host_queue.inc"
#undef HQ_TABLE
    fprintf(stderr, "[pgl] the driver has its own thread\n");
    return 1;
}
void pgl_queue_stop(void)
{
    if (!on) return;
    wait_for(H_STOP, NULL);
    pthread_join(thread, NULL);
    G = R; on = 0;
}
void pgl_queue_report(unsigned frames)
{
    if (!on || !frames) return;
    static double was; double now = atomic_load(&cpu_ms);
    fprintf(stderr, "[pgl] driver thread %.1f ms per frame; waited for in %u frames:", was ? (now - was) / frames : 0, frames);
    was = now;
    for (unsigned i = 0; i < H_COUNT + 16; i++) if (waits[i]) { fprintf(stderr, " %s %u", i < H_COUNT ? names[i] : i == H_STOCK ? "names" : i == H_FENCE ? "fence" : i == H_QASK ? "query" : "other", waits[i]); waits[i] = 0; }
    extern unsigned pgl_left_out; static unsigned lo; fprintf(stderr, "; %u of the frames not drawn\n", pgl_left_out - lo); lo = pgl_left_out;
    if (timing) {
        fprintf(stderr, "[pgl] driver, ms by the clock (calls) per frame:");
        for (int k = 0; k < 24; k++) {
            unsigned b = 0;
            for (unsigned i = 1; i < H_COUNT + 16; i++) if (held[i] > held[b]) b = i;
            if (held[b] / frames < .02) break;
            fprintf(stderr, " %s %.2f (%lu)", b < H_COUNT ? names[b] : b == H_CALL ? "swap" : b == H_UNFENCE ? "fence wait" : b == H_QASK ? "query" : "other", held[b] / frames, calls[b] / frames);
            held[b] = 0;
        }
        memset(held, 0, sizeof held); memset(calls, 0, sizeof calls);
        fputc('\n', stderr);
    }
}
#endif
