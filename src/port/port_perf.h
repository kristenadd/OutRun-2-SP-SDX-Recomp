/* port_perf.h - OR2_PERF=1: where the time of a race frame goes, printed at exit.
 * work: from the last present to this one, without the pacing wait; swap: the
 * present itself. OR2_PERF=2 also waits for the GPU before each present and
 * counts that as gpu: what was still to be drawn when the CPU had finished. */
#include <time.h>
void pass_end(void);
enum { PF_WORK, PF_CPU, PF_GPU, PF_SWAP, PF_ALL, PF_N };
static struct { int on; unsigned n; Uint64 t0, t1; double c0; float (*v)[PF_N]; } pf = { -1 };
/* OR2_PERF_AB=1 flips pgl_ab every 8 frames, for comparing two ways of doing
 * a thing within one run; the report is then given for each. */
extern int pgl_ab; static uint8_t *pf_side;
static double pf_cpu(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static int pf_cmp(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }
static void pf_table(int side)
{
    static const char *name[PF_N] = { "work", "cpu", "gpu", "swap", "all" };
    unsigned n = 0;
    float *s = malloc((pf.n + 1) * sizeof *s);
    for (unsigned i = 0; i < pf.n; i++) n += side < 0 || pf_side[i] == side;
    if (n < 20) { free(s); return; }
    fprintf(stderr, side < 0 ? "[frame] %u race frames, ms:\n" : "[frame] %u race frames with pgl_ab %d, ms:\n", n, side);
    for (int k = 0; k < PF_N; k++) {
        double sum = 0; unsigned over = 0, j = 0;
        for (unsigned i = 0; i < pf.n; i++) if (side < 0 || pf_side[i] == side) { s[j] = pf.v[i][k]; sum += s[j]; over += s[j++] > 4; }
        qsort(s, n, sizeof *s, pf_cmp);
        fprintf(stderr, "[frame] %-4s mean %.2f  50%% %.2f  95%% %.2f  99%% %.2f  worst %.2f  over 4 ms: %u\n", name[k], sum / n,
                s[n / 2], s[n * 95 / 100], s[n * 99 / 100], s[n - 1], over);
    }
    free(s);
}
static void pf_report(void) { if (env_int("OR2_PERF_AB", 0)) { pf_table(0); pf_table(1); } else pf_table(-1); }
static double pf_ms(Uint64 a, Uint64 b) { return (double)(b - a) * 1000. / (double)SDL_GetPerformanceFrequency(); }
static void perf_drawn(void)            /* everything is submitted; before the wait */
{
    if (pf.on < 0) { pf.on = env_int("OR2_PERF", 0); if (pf.on) { pf.v = calloc(100000, sizeof *pf.v); pf_side = calloc(100000, 1); atexit(pf_report); } }
    pass_end();
    if (!pf.on) return;
    Uint64 now = SDL_GetPerformanceCounter(); double c = pf_cpu();
    float *v = pf.v[pf.n];
    v[PF_WORK] = (float)pf_ms(pf.t0, now); v[PF_CPU] = (float)(c - pf.c0); v[PF_GPU] = 0;
    if (pf.on > 1) { glFinish(); v[PF_GPU] = (float)pf_ms(now, SDL_GetPerformanceCounter()); }
}
static void perf_before_swap(void) { if (pf.on > 0) pf.t1 = SDL_GetPerformanceCounter(); }
static void perf_after_swap(int count)
{
    if (pf.on <= 0) return;
    Uint64 now = SDL_GetPerformanceCounter(); float *v = pf.v[pf.n];
    v[PF_SWAP] = (float)pf_ms(pf.t1, now); v[PF_ALL] = v[PF_WORK] + v[PF_GPU] + v[PF_SWAP];
    static int run; run = count ? run + 1 : 0;
    static unsigned tick; static int ab = -1;
    if (ab < 0) ab = env_int("OR2_PERF_AB", 0);
    /* the first frames after a change are left out: they mix the two */
    if (run > 60 && pf.t0 && pf.n < 99999 && (!ab || tick % 8 > 1)) { pf_side[pf.n] = (uint8_t)pgl_ab; pf.n++; }
    if (ab && ++tick % 8 == 0) pgl_ab ^= 1;
    pf.t0 = now; pf.c0 = pf_cpu();
}
