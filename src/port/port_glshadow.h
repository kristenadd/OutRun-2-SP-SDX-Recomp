/* port_glshadow.h - included by gl_thread.c. The game reads some GL state back
 * around its draws: the framebuffer, the bound texture, two switches and the
 * projection. A copy of just those is kept on the game thread, so a read does
 * not wait for the worker to finish everything queued before it. */
enum { X_UNKNOWN, X_NONE, X_ENABLE, X_DISABLE, X_ISENABLED, X_BINDTEX, X_ACTIVE, X_DELTEX, X_BINDFB, X_GLX, X_GETI, X_GETF, X_PUSHA, X_POPA,
       X_MODE, X_IDENT, X_LOAD, X_MULT, X_PUSHM, X_POPM, X_ORTHO, X_FRUSTUM, X_PERSP, X_ORTHO2D, X_TRANS, X_SCALE, X_ROTATE, X_ERROR, X_QUERY };
static uint8_t x_op[HLE_ID_MAX];
static struct { uint32_t fog, tex2d[32], bind[32]; int unit; } xs, xs_stack[32];
static uint32_t xs_mask[32];
static int xs_sp, x_mode = 0x1700, x_mode_stack[32], x_psp, x_proj;
static uint32_t x_fb; static int x_fb_known;
static float x_p[32][16];

/* also names from glXGetProcAddress, which get their numbers later */
static int x_classify(HleId id)
{
    static const struct { const char *n; uint8_t op; } t[] = {
        { "glEnable", X_ENABLE }, { "glDisable", X_DISABLE }, { "glIsEnabled", X_ISENABLED }, { "glBindTexture", X_BINDTEX },
        { "glActiveTexture", X_ACTIVE }, { "glActiveTextureARB", X_ACTIVE }, { "glDeleteTextures", X_DELTEX },
        { "glBindFramebufferEXT", X_BINDFB }, { "glBindFramebuffer", X_BINDFB }, { "glGetIntegerv", X_GETI }, { "glGetFloatv", X_GETF },
        { "glPushAttrib", X_PUSHA }, { "glPopAttrib", X_POPA }, { "glMatrixMode", X_MODE }, { "glLoadIdentity", X_IDENT },
        { "glLoadMatrixf", X_LOAD }, { "glMultMatrixf", X_MULT }, { "glPushMatrix", X_PUSHM }, { "glPopMatrix", X_POPM },
        { "glOrtho", X_ORTHO }, { "glFrustum", X_FRUSTUM }, { "gluPerspective", X_PERSP }, { "gluOrtho2D", X_ORTHO2D },
        { "glTranslatef", X_TRANS }, { "glScalef", X_SCALE }, { "glRotatef", X_ROTATE }, { "glGetError", X_ERROR },
        { "glGetOcclusionQueryuivNV", X_QUERY }, { "glXMakeCurrent", X_GLX }, { "glXSwapBuffers", X_GLX } };
    const char *n = hle_name(id);
    x_op[id] = X_NONE;
    for (unsigned k = 0; k < sizeof t / sizeof *t; k++) if (!strcmp(n, t[k].n)) x_op[id] = t[k].op;
    return x_op[id];
}
static void xshadow_init(void)
{
    /* what is set already; this runs before the worker takes the context */
    GLint u, v;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &u);
    for (int i = 0; i < 8; i++) {
        glActiveTexture(GL_TEXTURE0 + (GLenum)i);
        xs.tex2d[i] = glIsEnabled(GL_TEXTURE_2D); glGetIntegerv(GL_TEXTURE_BINDING_2D, &v); xs.bind[i] = (uint32_t)v;
    }
    glActiveTexture((GLenum)u); xs.unit = u - GL_TEXTURE0;
    xs.fog = glIsEnabled(GL_FOG);
    glGetIntegerv(GL_MATRIX_MODE, &x_mode); glGetFloatv(GL_PROJECTION_MATRIX, x_p[0]);
    /* the wide picture changes the projection on its way; the original shape does not */
    const char *w = getenv("LINDBERGH_WIDE");
    x_proj = w && *w == '0';
}
static double x_d(CPU *c, unsigned i) { double d; memcpy(&d, GP(c->esp + 4 * i), 8); return d; }
static float x_f(CPU *c, unsigned i) { uint32_t v = A32(i); float f; memcpy(&f, &v, 4); return f; }
static void x_mul(const float *m)
{
    float *p = x_p[x_psp], r[16];
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++)
        r[i * 4 + j] = p[j] * m[i * 4] + p[4 + j] * m[i * 4 + 1] + p[8 + j] * m[i * 4 + 2] + p[12 + j] * m[i * 4 + 3];
    memcpy(p, r, 64);
}
static void x_frustum(double l, double r, double b, double t, double n, double f)
{
    float m[16] = { (float)(2 * n / (r - l)), 0, 0, 0,  0, (float)(2 * n / (t - b)), 0, 0,
                    (float)((r + l) / (r - l)), (float)((t + b) / (t - b)), (float)(-(f + n) / (f - n)), -1,  0, 0, (float)(-2 * f * n / (f - n)), 0 };
    x_mul(m);
}
static void x_ortho(double l, double r, double b, double t, double n, double f)
{
    float m[16] = { (float)(2 / (r - l)), 0, 0, 0,  0, (float)(2 / (t - b)), 0, 0,  0, 0, (float)(-2 / (f - n)), 0,
                    (float)(-(r + l) / (r - l)), (float)(-(t + b) / (t - b)), (float)(-(f + n) / (f - n)), 1 };
    x_mul(m);
}
/* 1: answered, nothing to queue */
static uint32_t *x_count; static uint32_t x_count_va;      /* the last count of each query, written by the worker */
static int xshadow(CPU *c, HleId id, HleHandler fn)
{
    int op = x_op[id], on = 0;
    if (__builtin_expect(op == X_NONE, 1)) return 0;
    if (op == X_UNKNOWN && (op = x_classify(id)) == X_NONE) return 0;
    uint32_t a = A32(0);
    switch (op) {
    case X_ENABLE: on = 1;      /* fall through */
    case X_DISABLE: if (a == GL_TEXTURE_2D) xs.tex2d[xs.unit] = (uint32_t)on; else if (a == GL_FOG) xs.fog = (uint32_t)on; return 0;
    case X_ISENABLED:
        if (a == GL_TEXTURE_2D) c->eax = xs.tex2d[xs.unit]; else if (a == GL_FOG) c->eax = xs.fog; else return 0;
        break;
    case X_BINDTEX: if (a == GL_TEXTURE_2D) xs.bind[xs.unit] = A32(1); return 0;
    case X_ACTIVE: xs.unit = (int)(a - GL_TEXTURE0) & 31; return 0;
    case X_DELTEX:
        for (uint32_t i = 0; i < a && i < 4096; i++) { uint32_t n = rd32(A32(1) + 4 * i); for (int u = 0; u < 32; u++) if (n && xs.bind[u] == n) xs.bind[u] = 0; }
        return 0;
    case X_BINDFB: if (a == GL_FRAMEBUFFER || a == GL_DRAW_FRAMEBUFFER) { x_fb = A32(1); x_fb_known = 1; } return 0;
    case X_GLX: x_fb_known = 0; return 0;
    case X_GETI:
        if (a == GL_TEXTURE_BINDING_2D) wr32(A32(1), xs.bind[xs.unit]);
        else if (a == GL_DRAW_FRAMEBUFFER_BINDING && x_fb_known) wr32(A32(1), x_fb);
        else return 0;
        break;
    case X_GETF:
        if (a != GL_PROJECTION_MATRIX || !x_proj) return 0;
        memcpy(GP(A32(1)), x_p[x_psp], 64);
        break;
    case X_PUSHA:
        if (xs_sp < 32) { xs_stack[xs_sp] = xs; xs_mask[xs_sp] = a; x_mode_stack[xs_sp] = x_mode; }
        xs_sp++;
        return 0;
    case X_POPA:
        if (!xs_sp || --xs_sp >= 32) return 0;
        a = xs_mask[xs_sp];
        if (a & (GL_ENABLE_BIT | GL_FOG_BIT)) xs.fog = xs_stack[xs_sp].fog;
        if (a & (GL_ENABLE_BIT | GL_TEXTURE_BIT)) memcpy(xs.tex2d, xs_stack[xs_sp].tex2d, sizeof xs.tex2d);
        if (a & GL_TEXTURE_BIT) { memcpy(xs.bind, xs_stack[xs_sp].bind, sizeof xs.bind); xs.unit = xs_stack[xs_sp].unit; }
        if (a & GL_TRANSFORM_BIT) x_mode = x_mode_stack[xs_sp];
        return 0;
    case X_MODE: x_mode = (int)a; return 0;
    case X_ERROR: c->eax = 0; break;      /* the renderer reports its own; the game only prints them */
    case X_QUERY: {
        if (a >= 64) return 0;
        if (!x_count) { x_count = guest_alloc(256, 16); memset(x_count, 0, 256); x_count_va = H2G(x_count); }
        if (A32(1) == 0x8867) { wr32(A32(2), 1); return 1; }              /* GL_PIXEL_COUNT_AVAILABLE_NV */
        wr32(A32(2), __atomic_load_n(&x_count[a], __ATOMIC_RELAXED));
        Rec *r = ring_take(HDR_A + 16);
        r->kind = R_ASYNC; r->id = (uint32_t)id; r->fn = fn;
        uint32_t *args = (uint32_t *)((uint8_t *)r + HDR_A);
        args[0] = a; args[1] = 0x8866; args[2] = x_count_va + 4 * a;
        ring_put(); g_n_async++;
        return 1; }
    default: {
        if (x_mode != GL_PROJECTION || !x_proj) return 0;
        float m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        switch (op) {
        case X_IDENT: memcpy(x_p[x_psp], m, 64); break;
        case X_LOAD: memcpy(x_p[x_psp], GP(a), 64); break;
        case X_MULT: memcpy(m, GP(a), 64); x_mul(m); break;
        case X_PUSHM: if (x_psp < 31) { memcpy(x_p[x_psp + 1], x_p[x_psp], 64); x_psp++; } break;
        case X_POPM: if (x_psp) x_psp--; break;
        case X_ORTHO: x_ortho(x_d(c, 0), x_d(c, 2), x_d(c, 4), x_d(c, 6), x_d(c, 8), x_d(c, 10)); break;
        case X_ORTHO2D: x_ortho(x_d(c, 0), x_d(c, 2), x_d(c, 4), x_d(c, 6), -1, 1); break;
        case X_FRUSTUM: x_frustum(x_d(c, 0), x_d(c, 2), x_d(c, 4), x_d(c, 6), x_d(c, 8), x_d(c, 10)); break;
        case X_PERSP: { double t = x_d(c, 4) * tan(x_d(c, 0) * 3.14159265358979323846 / 360.0), r = t * x_d(c, 2); x_frustum(-r, r, -t, t, x_d(c, 4), x_d(c, 6)); break; }
        case X_TRANS: m[12] = x_f(c, 0); m[13] = x_f(c, 1); m[14] = x_f(c, 2); x_mul(m); break;
        case X_SCALE: m[0] = x_f(c, 0); m[5] = x_f(c, 1); m[10] = x_f(c, 2); x_mul(m); break;
        case X_ROTATE: x_proj = 0; break;      /* the game never turns it: if it does, ask the worker from now on */
        }
        return 0; }
    }
    g_n_answered++;
    if (shadow_check()) {        /* LINDBERGH_GLQ_SHADOW_CHECK=1: compare with the worker's answer */
        uint32_t eax = c->eax; float mine[16], got[16]; int n = op == X_GETF ? 16 : 1;
        if (op == X_GETI || op == X_GETF) memcpy(mine, GP(A32(1)), (size_t)n * 4);
        call_sync(c, id, fn);
        static int said;
        if (op == X_GETI || op == X_GETF) {
            memcpy(got, GP(A32(1)), (size_t)n * 4);
            int bad = op == X_GETI && memcmp(mine, got, 4) != 0;
            for (int i = 0; op == X_GETF && i < 16; i++) if (fabsf(mine[i] - got[i]) > 1e-4f * (1 + fabsf(got[i]))) bad = 1;
            if (bad && said++ < 40) fprintf(stderr, "[xshadow] WRONG %s(%#x): %#x not %#x\n", hle_name(id), a, *(uint32_t *)mine, *(uint32_t *)got);
        } else if (op == X_ISENABLED && !eax != !(c->eax & 255) && said++ < 40) fprintf(stderr, "[xshadow] WRONG glIsEnabled(%#x): %u not %u\n", a, eax, c->eax);
    }
    return 1;
}
