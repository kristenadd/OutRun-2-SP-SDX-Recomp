/* pgl_state.c - the compatibility context's state, kept here rather than in GL. */
#include <SDL.h>
#include <dlfcn.h>
#include <stdarg.h>
#include "pgl_int.h"

struct PglHost G;
State S;
int pgl_es, pgl_check, pgl_has_aniso, pgl_has_border, pgl_has_astc, pgl_has_storage;
unsigned pgl_light_gen = 1, pgl_mat_gen = 1;
GLuint pgl_user_prog;
const float pgl_identity[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };

void pgl_thread_err(const char *what, void *from)
{
    static _Atomic int said;
    Dl_info d;
    if (said++ < 40) fprintf(stderr, "[pgl] WRONG THREAD: %s from %s\n", what, dladdr(from, &d) && d.dli_sname ? d.dli_sname : "?");
}
void pgl_err(const char *where)
{
    static int said;
    GLenum e;
    while ((e = G.GetError()) != GL_NO_ERROR)
        if (said++ < 200) fprintf(stderr, "[pgl] %#x at %s\n", e, where);
}

/* ------------------------------------------------------------------ caps */
static int cap_of(GLenum c)
{
    switch (c) {
    case GL_ALPHA_TEST: return C_ALPHA_TEST;       case GL_BLEND: return C_BLEND;
    case GL_CULL_FACE: return C_CULL;              case GL_DEPTH_TEST: return C_DEPTH;
    case GL_STENCIL_TEST: return C_STENCIL;        case GL_SCISSOR_TEST: return C_SCISSOR;
    case GL_FOG: return C_FOG;                     case GL_LIGHTING: return C_LIGHTING;
    case GL_COLOR_MATERIAL: return C_COLOR_MATERIAL; case GL_NORMALIZE: return C_NORMALIZE;
    case GL_RESCALE_NORMAL: return C_RESCALE;      case GL_VERTEX_PROGRAM_ARB: return C_VP;
    case GL_FRAGMENT_PROGRAM_ARB: return C_FP;     case 0x8870: return C_FP;   /* GL_FRAGMENT_PROGRAM_NV */
    case GL_COLOR_SUM: return C_COLOR_SUM;         case GL_POLYGON_OFFSET_FILL: return C_POLYOFF_FILL;
    case GL_POLYGON_OFFSET_LINE: return C_POLYOFF_LINE; case GL_LINE_SMOOTH: return C_LINE_SMOOTH;
    case GL_POLYGON_SMOOTH: return C_POLY_SMOOTH;  case GL_DITHER: return C_DITHER;
    case GL_FRAMEBUFFER_SRGB: return C_SRGB;       case GL_MULTISAMPLE: return C_MULTISAMPLE;
    case GL_COLOR_LOGIC_OP: return C_LOGICOP;      case GL_VERTEX_PROGRAM_TWO_SIDE: return C_VP_TWOSIDE;
    case GL_VERTEX_PROGRAM_POINT_SIZE: return C_VP_PSIZE; case GL_POINT_SPRITE: return C_POINT_SPRITE;
    case GL_SAMPLE_ALPHA_TO_COVERAGE: return C_A2C; case GL_DEPTH_CLAMP: return C_DEPTH_CLAMP;
    case GL_POINT_SMOOTH: return C_POINT_SMOOTH;
    }
    if (c >= GL_LIGHT0 && c < GL_LIGHT0 + 8) return C_LIGHT0 + (int)(c - GL_LIGHT0);
    if (c >= GL_CLIP_PLANE0 && c < GL_CLIP_PLANE0 + 6) return C_CLIP0 + (int)(c - GL_CLIP_PLANE0);
    return -1;
}
static int te_of(GLenum c)
{
    switch (c) {
    case GL_TEXTURE_2D: return TE_2D;       case GL_TEXTURE_CUBE_MAP: return TE_CUBE;
    case GL_TEXTURE_3D: return TE_3D;       case GL_TEXTURE_GEN_S: return TE_GENS;
    case GL_TEXTURE_GEN_T: return TE_GENT;  case GL_TEXTURE_GEN_R: return TE_GENR;
    case GL_TEXTURE_GEN_Q: return TE_GENQ;
    }
    return 0;
}
static void cap_set(GLenum c, int on)
{
    int t = te_of(c);
    if (t) { if (on) S.te_on[S.unit] |= t; else S.te_on[S.unit] &= ~t; return; }
    int k = cap_of(c);
    if (k < 0) return;
    if (on) S.caps |= 1ull << k; else S.caps &= ~(1ull << k);
    if (k == C_COLOR_MATERIAL || k == C_LIGHTING) pgl_light_gen++;
}
void PGL(glEnable)(GLenum c) { cap_set(c, 1); }
void PGL(glDisable)(GLenum c) { cap_set(c, 0); }
GLboolean PGL(glIsEnabled)(GLenum c)
{
    int t = te_of(c);
    if (t) return (S.te_on[S.unit] & t) != 0;
    int k = cap_of(c);
    return k >= 0 && CAP(k);
}

/* --------------------------------------------------------------- raster */
void PGL(glAlphaFunc)(GLenum f, GLclampf r) { S.afunc = f; S.aref = r; }
void PGL(glBlendFunc)(GLenum s, GLenum d) { S.bsrc = S.bsrca = s; S.bdst = S.bdsta = d; }
void PGL(glBlendFuncSeparate)(GLenum s, GLenum d, GLenum sa, GLenum da) { S.bsrc = s; S.bdst = d; S.bsrca = sa; S.bdsta = da; }
void PGL(glBlendEquation)(GLenum e) { S.beq = S.beqa = e; }
void PGL(glBlendEquationSeparate)(GLenum e, GLenum a) { S.beq = e; S.beqa = a; }
void PGL(glBlendColor)(GLclampf r, GLclampf g, GLclampf b, GLclampf a) { S.bcol[0] = r; S.bcol[1] = g; S.bcol[2] = b; S.bcol[3] = a; }
PGL_ALIAS(glBlendFuncSeparateEXT, glBlendFuncSeparate)
PGL_ALIAS(glBlendEquationEXT, glBlendEquation)
PGL_ALIAS(glBlendColorEXT, glBlendColor)
void PGL(glColorMask)(GLboolean r, GLboolean g, GLboolean b, GLboolean a) { S.cmask[0] = !!r; S.cmask[1] = !!g; S.cmask[2] = !!b; S.cmask[3] = !!a; }
void PGL(glDepthMask)(GLboolean m) { S.zmask = !!m; }
void PGL(glDepthFunc)(GLenum f) { S.zfunc = f; }
void PGL(glDepthRange)(GLclampd n, GLclampd f) { S.znear = n; S.zfar = f; }
void PGL(glCullFace)(GLenum f) { S.cullface = f; }
void PGL(glFrontFace)(GLenum f) { S.front = f; }
void PGL(glPolygonMode)(GLenum f, GLenum m) { (void)f; S.polymode = m; }
void PGL(glPolygonOffset)(GLfloat f, GLfloat u) { S.pof = f; S.pou = u; }
void PGL(glLineWidth)(GLfloat w) { S.linew = w; }
void PGL(glLogicOp)(GLenum o) { S.logicop = o; }
void PGL(glViewport)(GLint x, GLint y, GLsizei w, GLsizei h) { S.vp[0] = x; S.vp[1] = y; S.vp[2] = w; S.vp[3] = h; }
void PGL(glViewportIndexedf)(GLuint i, GLfloat x, GLfloat y, GLfloat w, GLfloat h) { if (!i) { S.vp[0] = x; S.vp[1] = y; S.vp[2] = w; S.vp[3] = h; } }
void PGL(glScissor)(GLint x, GLint y, GLsizei w, GLsizei h) { S.sc[0] = x; S.sc[1] = y; S.sc[2] = w; S.sc[3] = h; }
static void stencil_faces(GLenum f, int *a, int *b) { *a = f != GL_BACK; *b = f != GL_FRONT; }
void PGL(glStencilFuncSeparate)(GLenum f, GLenum fn, GLint ref, GLuint m)
{
    int on[2]; stencil_faces(f, on, on + 1);
    for (int i = 0; i < 2; i++) if (on[i]) { S.st[i].func = fn; S.st[i].ref = ref; S.st[i].mask = m; }
}
void PGL(glStencilOpSeparate)(GLenum f, GLenum a, GLenum b, GLenum c)
{
    int on[2]; stencil_faces(f, on, on + 1);
    for (int i = 0; i < 2; i++) if (on[i]) { S.st[i].fail = a; S.st[i].zfail = b; S.st[i].zpass = c; }
}
void PGL(glStencilMaskSeparate)(GLenum f, GLuint m)
{
    int on[2]; stencil_faces(f, on, on + 1);
    for (int i = 0; i < 2; i++) if (on[i]) S.st[i].wmask = m;
}
void PGL(glStencilFunc)(GLenum fn, GLint r, GLuint m) { pglStencilFuncSeparate(GL_FRONT_AND_BACK, fn, r, m); }
void PGL(glStencilOp)(GLenum a, GLenum b, GLenum c) { pglStencilOpSeparate(GL_FRONT_AND_BACK, a, b, c); }
void PGL(glStencilMask)(GLuint m) { pglStencilMaskSeparate(GL_FRONT_AND_BACK, m); }
void PGL(glClearColor)(GLclampf r, GLclampf g, GLclampf b, GLclampf a) { S.ccol[0] = r; S.ccol[1] = g; S.ccol[2] = b; S.ccol[3] = a; }
void PGL(glClearDepth)(GLclampd d) { S.cdepth = d; }
void PGL(glClearStencil)(GLint s) { S.cstencil = s; }
void PGL(glShadeModel)(GLenum m) { S.shade = m; }
void PGL(glHint)(GLenum t, GLenum m) { (void)t; (void)m; }
void PGL(glPointSize)(GLfloat s) { S.psize = s; }
void PGL(glPointParameterfv)(GLenum p, const GLfloat *v)
{
    switch (p) {
    case GL_POINT_SIZE_MIN: S.pmin = *v; break;
    case GL_POINT_SIZE_MAX: S.pmax = *v; break;
    case GL_POINT_FADE_THRESHOLD_SIZE: S.pfade = *v; break;
    case GL_POINT_DISTANCE_ATTENUATION: memcpy(S.patt, v, 12); break;
    }
}
void PGL(glPointParameterf)(GLenum p, GLfloat v) { if (p != GL_POINT_DISTANCE_ATTENUATION) pglPointParameterfv(p, &v); }
PGL_ALIAS(glPointParameterfARB, glPointParameterf)
PGL_ALIAS(glPointParameterfvARB, glPointParameterfv)

/* The host's copy of the above, brought up to date before each draw or clear. */
static struct { State s; int valid; uint64_t caps; float jx, jy; } H;
float pgl_jitter[2];
static void host_cap(int k, GLenum c, uint64_t ch)
{
    if (ch >> k & 1) { if (CAP(k)) G.Enable(c); else G.Disable(c); }
}
void raster_flush(void)
{
    State *h = &H.s;
    const uint64_t mask = 1ull << C_BLEND | 1ull << C_CULL | 1ull << C_DEPTH | 1ull << C_STENCIL | 1ull << C_SCISSOR |
        1ull << C_POLYOFF_FILL | 1ull << C_SRGB | 1ull << C_MULTISAMPLE | 1ull << C_LOGICOP | 1ull << C_A2C |
        1ull << C_DITHER | 1ull << C_POLYOFF_LINE | 1ull << C_DEPTH_CLAMP;
    int all = !H.valid;
    H.valid = 1;
    uint64_t ch = all ? mask : (S.caps ^ H.caps) & mask;
    if (ch) {
        host_cap(C_BLEND, GL_BLEND, ch); host_cap(C_CULL, GL_CULL_FACE, ch); host_cap(C_DEPTH, GL_DEPTH_TEST, ch);
        host_cap(C_STENCIL, GL_STENCIL_TEST, ch); host_cap(C_SCISSOR, GL_SCISSOR_TEST, ch);
        host_cap(C_POLYOFF_FILL, GL_POLYGON_OFFSET_FILL, ch); host_cap(C_DITHER, GL_DITHER, ch);
        host_cap(C_A2C, GL_SAMPLE_ALPHA_TO_COVERAGE, ch);
        if (!pgl_es) {
            host_cap(C_SRGB, GL_FRAMEBUFFER_SRGB, ch); host_cap(C_MULTISAMPLE, GL_MULTISAMPLE, ch);
            host_cap(C_LOGICOP, GL_COLOR_LOGIC_OP, ch); host_cap(C_DEPTH_CLAMP, GL_DEPTH_CLAMP, ch);
            host_cap(C_POLYOFF_LINE, GL_POLYGON_OFFSET_LINE, ch);
        }
        H.caps = S.caps;
    }
#define DIFF(f) (all || memcmp(&h->f, &S.f, sizeof S.f))
    if (DIFF(vp)) {
        /* the whole pixels go to the viewport, the fraction (temporal
         * anti-aliasing's jitter) into the clip position */
        float fx = floorf(S.vp[0]), fy = floorf(S.vp[1]);
        pgl_jitter[0] = S.vp[2] > 0 ? 2.f * (S.vp[0] - fx) / S.vp[2] : 0;
        pgl_jitter[1] = S.vp[3] > 0 ? 2.f * (S.vp[1] - fy) / S.vp[3] : 0;
        G.Viewport((int)fx, (int)fy, (int)S.vp[2], (int)S.vp[3]);
    }
    if (DIFF(sc)) G.Scissor(S.sc[0], S.sc[1], S.sc[2], S.sc[3]);
    if (all || h->bsrc != S.bsrc || h->bdst != S.bdst || h->bsrca != S.bsrca || h->bdsta != S.bdsta)
        G.BlendFuncSeparate(S.bsrc, S.bdst, S.bsrca, S.bdsta);
    if (all || h->beq != S.beq || h->beqa != S.beqa) G.BlendEquationSeparate(S.beq, S.beqa);
    if (DIFF(bcol)) G.BlendColor(S.bcol[0], S.bcol[1], S.bcol[2], S.bcol[3]);
    if (DIFF(cmask)) G.ColorMask(S.cmask[0], S.cmask[1], S.cmask[2], S.cmask[3]);
    if (DIFF(zmask)) G.DepthMask(S.zmask);
    if (DIFF(zfunc)) G.DepthFunc(S.zfunc);
    if (DIFF(znear) || DIFF(zfar)) {
        if (G.DepthRange && !pgl_es) G.DepthRange(S.znear, S.zfar); else if (G.DepthRangef) G.DepthRangef((float)S.znear, (float)S.zfar);
    }
    if (DIFF(cullface)) G.CullFace(S.cullface);
    if (DIFF(front)) G.FrontFace(S.front);
    if (DIFF(pof) || DIFF(pou)) G.PolygonOffset(S.pof, S.pou);
    if (!pgl_es) {
        if (DIFF(polymode) && G.PolygonMode) G.PolygonMode(GL_FRONT_AND_BACK, S.polymode);
        if (DIFF(logicop) && G.LogicOp) G.LogicOp(S.logicop);
    }
    if (DIFF(st)) for (int i = 0; i < 2; i++) {
        GLenum f = i ? GL_BACK : GL_FRONT;
        Stencil *a = &h->st[i], *b = &S.st[i];
        if (!all && !memcmp(a, b, sizeof *a)) continue;
        G.StencilFuncSeparate(f, b->func, b->ref, b->mask);
        G.StencilOpSeparate(f, b->fail, b->zfail, b->zpass);
        G.StencilMaskSeparate(f, b->wmask);
    }
#define KEEP(f) memcpy(&h->f, &S.f, sizeof S.f)
    KEEP(vp); KEEP(sc); KEEP(bsrc); KEEP(bdst); KEEP(bsrca); KEEP(bdsta); KEEP(beq); KEEP(beqa); KEEP(bcol);
    KEEP(cmask); KEEP(zmask); KEEP(zfunc); KEEP(znear); KEEP(zfar); KEEP(cullface); KEEP(front); KEEP(pof); KEEP(pou);
    KEEP(polymode); KEEP(logicop); KEEP(st);
}
void PGL(glClear)(GLbitfield m)
{
    m &= GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT;
    if (!m || pgl_leave(0)) return;
    fb_flush();
    raster_flush();
    if (m & GL_COLOR_BUFFER_BIT) G.ClearColor(S.ccol[0], S.ccol[1], S.ccol[2], S.ccol[3]);
    if (m & GL_DEPTH_BUFFER_BIT) { if (G.ClearDepth && !pgl_es) G.ClearDepth(S.cdepth); else G.ClearDepthf((float)S.cdepth); }
    if (m & GL_STENCIL_BUFFER_BIT) G.ClearStencil(S.cstencil);
    G.Clear(m);
    fb_cleared((m & GL_DEPTH_BUFFER_BIT) && S.zmask && !CAP(C_SCISSOR));
    GLCHK("glClear");
}
void PGL(glFlush)(void) { G.Flush(); }
void PGL(glFinish)(void) { G.Finish(); }
GLenum PGL(glGetError)(void) { return G.GetError(); }

/* -------------------------------------------------------------- matrices */
#define DEPTH 64
static struct { float m[DEPTH][16]; int sp; } mst[M_N];
static float pmat[8][16];             /* GL_MATRIX0_ARB.. */
static unsigned mvp_gen;
static float mvp[16];
float *mat_top(int m) { return mst[m].m[mst[m].sp]; }
static int mat_cur(void)
{
    if (S.mmode == GL_MODELVIEW) return M_MV;
    if (S.mmode == GL_PROJECTION) return M_PROJ;
    if (S.mmode == GL_TEXTURE && S.unit < NTU) return M_TEX0 + S.unit;
    return -1;
}
static float *mat_now(void)
{
    static float none[16];
    int m = mat_cur();
    if (m >= 0) return mat_top(m);
    if (S.mmode >= 0x88C0 && S.mmode < 0x88C8) return pmat[S.mmode - 0x88C0];
    return none;
}
void mat_mul4(const float *a, const float *b, float *o)
{
    float r[16];
    for (int c = 0; c < 4; c++) for (int i = 0; i < 4; i++)
        r[c*4+i] = a[i]*b[c*4] + a[4+i]*b[c*4+1] + a[8+i]*b[c*4+2] + a[12+i]*b[c*4+3];
    memcpy(o, r, 64);
}
int mat_inv4(const float *m, float *o)
{
    double a[4][8];
    for (int r = 0; r < 4; r++) for (int c = 0; c < 8; c++) a[r][c] = c < 4 ? m[c*4+r] : c - 4 == r;
    for (int i = 0; i < 4; i++) {
        int p = i;
        for (int r = i + 1; r < 4; r++) if (fabs(a[r][i]) > fabs(a[p][i])) p = r;
        if (a[p][i] == 0) { memcpy(o, pgl_identity, 64); return 0; }
        if (p != i) for (int c = 0; c < 8; c++) { double t = a[i][c]; a[i][c] = a[p][c]; a[p][c] = t; }
        double k = 1 / a[i][i];
        for (int c = 0; c < 8; c++) a[i][c] *= k;
        for (int r = 0; r < 4; r++) if (r != i) { double f = a[r][i]; if (f != 0) for (int c = 0; c < 8; c++) a[r][c] -= f * a[i][c]; }
    }
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) o[c*4+r] = (float)a[r][c+4];
    return 1;
}
const float *mat_mvp(void)
{
    if (mvp_gen != pgl_mat_gen) { mat_mul4(mat_top(M_PROJ), mat_top(M_MV), mvp); mvp_gen = pgl_mat_gen; }
    return mvp;
}
void PGL(glMatrixMode)(GLenum m) { S.mmode = (int)m; }
void PGL(glLoadMatrixf)(const GLfloat *m) { float *t = mat_now(); if (memcmp(t, m, 64)) { memcpy(t, m, 64); pgl_mat_gen++; } }
void PGL(glLoadIdentity)(void) { pglLoadMatrixf(pgl_identity); }
void PGL(glMultMatrixf)(const GLfloat *m) { float *t = mat_now(); mat_mul4(t, m, t); pgl_mat_gen++; }
void PGL(glPushMatrix)(void)
{
    int m = mat_cur();
    if (m < 0 || mst[m].sp + 1 >= DEPTH) return;
    memcpy(mst[m].m[mst[m].sp + 1], mst[m].m[mst[m].sp], 64);
    mst[m].sp++;
}
void PGL(glPopMatrix)(void)
{
    int m = mat_cur();
    if (m < 0 || !mst[m].sp) return;
    mst[m].sp--;
    pgl_mat_gen++;
}
void PGL(glTranslatef)(GLfloat x, GLfloat y, GLfloat z) { float m[16]; memcpy(m, pgl_identity, 64); m[12] = x; m[13] = y; m[14] = z; pglMultMatrixf(m); }
void PGL(glScalef)(GLfloat x, GLfloat y, GLfloat z) { float m[16]; memcpy(m, pgl_identity, 64); m[0] = x; m[5] = y; m[10] = z; pglMultMatrixf(m); }
void PGL(glRotatef)(GLfloat a, GLfloat x, GLfloat y, GLfloat z)
{
    double n = sqrt((double)x*x + (double)y*y + (double)z*z), r = a * M_PI / 180, c = cos(r), s = sin(r), k = 1 - c;
    if (n == 0) return;
    double X = x / n, Y = y / n, Z = z / n;
    float m[16] = {
        (float)(X*X*k+c),   (float)(Y*X*k+Z*s), (float)(X*Z*k-Y*s), 0,
        (float)(X*Y*k-Z*s), (float)(Y*Y*k+c),   (float)(Y*Z*k+X*s), 0,
        (float)(X*Z*k+Y*s), (float)(Y*Z*k-X*s), (float)(Z*Z*k+c),   0, 0, 0, 0, 1 };
    pglMultMatrixf(m);
}
void PGL(glOrtho)(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
    float m[16] = { (float)(2/(r-l)),0,0,0, 0,(float)(2/(t-b)),0,0, 0,0,(float)(-2/(f-n)),0,
                    (float)(-(r+l)/(r-l)), (float)(-(t+b)/(t-b)), (float)(-(f+n)/(f-n)), 1 };
    pglMultMatrixf(m);
}
void PGL(glFrustum)(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
    float m[16] = { (float)(2*n/(r-l)),0,0,0, 0,(float)(2*n/(t-b)),0,0,
                    (float)((r+l)/(r-l)), (float)((t+b)/(t-b)), (float)(-(f+n)/(f-n)), -1, 0,0,(float)(-2*f*n/(f-n)),0 };
    pglMultMatrixf(m);
}

/* -------------------------------------------------- lights, fog, texenv */
static void v4(float *d, const float *s) { memcpy(d, s, 16); }
static void xform(const float *m, const float *v, float *o)
{
    float r[4];
    for (int i = 0; i < 4; i++) r[i] = m[i]*v[0] + m[4+i]*v[1] + m[8+i]*v[2] + m[12+i]*v[3];
    memcpy(o, r, 16);
}
void PGL(glLightfv)(GLenum l, GLenum p, const GLfloat *v)
{
    if (l < GL_LIGHT0 || l > GL_LIGHT7) return;
    Light *L = &S.li[l - GL_LIGHT0];
    pgl_light_gen++;
    switch (p) {
    case GL_AMBIENT: v4(L->amb, v); break;
    case GL_DIFFUSE: v4(L->dif, v); break;
    case GL_SPECULAR: v4(L->spec, v); break;
    case GL_POSITION: xform(mat_top(M_MV), v, L->pos); break;
    case GL_SPOT_DIRECTION: {
        float d[4] = { v[0], v[1], v[2], 0 }, o[4];
        xform(mat_top(M_MV), d, o); memcpy(L->dir, o, 12); break;
    }
    case GL_SPOT_EXPONENT: L->exp = *v; break;
    case GL_SPOT_CUTOFF: L->cutoff = *v; break;
    case GL_CONSTANT_ATTENUATION: L->att[0] = *v; break;
    case GL_LINEAR_ATTENUATION: L->att[1] = *v; break;
    case GL_QUADRATIC_ATTENUATION: L->att[2] = *v; break;
    }
}
void PGL(glLightf)(GLenum l, GLenum p, GLfloat v) { if (p >= GL_SPOT_EXPONENT && p <= GL_QUADRATIC_ATTENUATION) pglLightfv(l, p, &v); }
void PGL(glLightModelfv)(GLenum p, const GLfloat *v)
{
    pgl_light_gen++;
    switch (p) {
    case GL_LIGHT_MODEL_AMBIENT: v4(S.lm_amb, v); break;
    case GL_LIGHT_MODEL_LOCAL_VIEWER: S.lm_local = *v != 0; break;
    case GL_LIGHT_MODEL_TWO_SIDE: S.lm_two = *v != 0; break;
    case GL_LIGHT_MODEL_COLOR_CONTROL: S.lm_sep = *v == GL_SEPARATE_SPECULAR_COLOR; break;
    }
}
void PGL(glLightModelf)(GLenum p, GLfloat v) { if (p != GL_LIGHT_MODEL_AMBIENT) pglLightModelfv(p, &v); }
void PGL(glLightModeli)(GLenum p, GLint v) { pglLightModelf(p, (GLfloat)v); }
static void material(GLenum f, GLenum p, const float *v)
{
    pgl_light_gen++;
    for (int i = 0; i < 2; i++) {
        if (f == (i ? GL_FRONT : GL_BACK)) continue;
        Material *m = &S.mat[i];
        switch (p) {
        case GL_AMBIENT: v4(m->amb, v); break;
        case GL_DIFFUSE: v4(m->dif, v); break;
        case GL_AMBIENT_AND_DIFFUSE: v4(m->amb, v); v4(m->dif, v); break;
        case GL_SPECULAR: v4(m->spec, v); break;
        case GL_EMISSION: v4(m->emi, v); break;
        case GL_SHININESS: m->shin = *v; break;
        }
    }
}
void PGL(glMaterialfv)(GLenum f, GLenum p, const GLfloat *v) { material(f, p, v); }
void PGL(glMaterialf)(GLenum f, GLenum p, GLfloat v) { if (p == GL_SHININESS) material(f, p, &v); }
void PGL(glColorMaterial)(GLenum f, GLenum m) { S.cm_face = (int)f; S.cm_mode = (int)m; pgl_light_gen++; }
void PGL(glFogfv)(GLenum p, const GLfloat *v)
{
    switch (p) {
    case GL_FOG_MODE: S.fogmode = (int)*v; break;
    case GL_FOG_DENSITY: S.fogden = *v; break;
    case GL_FOG_START: S.fogstart = *v; break;
    case GL_FOG_END: S.fogend = *v; break;
    case GL_FOG_COLOR: v4(S.fogcol, v); break;
    case GL_FOG_COORD_SRC: S.fogsrc = (int)*v; break;
    }
}
void PGL(glFogf)(GLenum p, GLfloat v) { if (p != GL_FOG_COLOR) pglFogfv(p, &v); }
void PGL(glFogi)(GLenum p, GLint v) { pglFogf(p, (GLfloat)v); }
void PGL(glTexEnvfv)(GLenum t, GLenum p, const GLfloat *v)
{
    if (S.unit >= NTU) return;
    TexEnv *e = &S.te[S.unit];
    if (t == GL_TEXTURE_FILTER_CONTROL) return;
    if (t != GL_TEXTURE_ENV) return;
    int i = (int)*v;
    switch (p) {
    case GL_TEXTURE_ENV_MODE: e->mode = i; break;
    case GL_TEXTURE_ENV_COLOR: v4(e->color, v); break;
    case GL_COMBINE_RGB: e->comb_rgb = i; break;
    case GL_COMBINE_ALPHA: e->comb_a = i; break;
    case GL_RGB_SCALE: e->scale_rgb = *v; break;
    case GL_ALPHA_SCALE: e->scale_a = *v; break;
    default:
        if (p >= GL_SOURCE0_RGB && p <= GL_SOURCE2_RGB) e->src[p - GL_SOURCE0_RGB] = i;
        else if (p >= GL_SOURCE0_ALPHA && p <= GL_SOURCE2_ALPHA) e->src[3 + p - GL_SOURCE0_ALPHA] = i;
        else if (p >= GL_OPERAND0_RGB && p <= GL_OPERAND2_RGB) e->op[p - GL_OPERAND0_RGB] = i;
        else if (p >= GL_OPERAND0_ALPHA && p <= GL_OPERAND2_ALPHA) e->op[3 + p - GL_OPERAND0_ALPHA] = i;
    }
}
void PGL(glTexEnvf)(GLenum t, GLenum p, GLfloat v) { if (p != GL_TEXTURE_ENV_COLOR) pglTexEnvfv(t, p, &v); }
void PGL(glTexEnvi)(GLenum t, GLenum p, GLint v) { pglTexEnvf(t, p, (GLfloat)v); }
void PGL(glTexEnviv)(GLenum t, GLenum p, const GLint *v)
{
    float f[4];
    int n = p == GL_TEXTURE_ENV_COLOR ? 4 : 1;
    for (int i = 0; i < n; i++) f[i] = n == 4 ? (float)v[i] / 2147483647.f : (float)v[i];
    pglTexEnvfv(t, p, f);
}
void PGL(glGetTexEnviv)(GLenum t, GLenum p, GLint *v)
{
    *v = 0;
    if (t != GL_TEXTURE_ENV || S.unit >= NTU) return;
    TexEnv *e = &S.te[S.unit];
    switch (p) {
    case GL_TEXTURE_ENV_MODE: *v = e->mode; break;
    case GL_COMBINE_RGB: *v = e->comb_rgb; break;
    case GL_COMBINE_ALPHA: *v = e->comb_a; break;
    case GL_RGB_SCALE: *v = (int)e->scale_rgb; break;
    case GL_ALPHA_SCALE: *v = (int)e->scale_a; break;
    default:
        if (p >= GL_SOURCE0_RGB && p <= GL_SOURCE2_RGB) *v = e->src[p - GL_SOURCE0_RGB];
        else if (p >= GL_SOURCE0_ALPHA && p <= GL_SOURCE2_ALPHA) *v = e->src[3 + p - GL_SOURCE0_ALPHA];
        else if (p >= GL_OPERAND0_RGB && p <= GL_OPERAND2_RGB) *v = e->op[p - GL_OPERAND0_RGB];
        else if (p >= GL_OPERAND0_ALPHA && p <= GL_OPERAND2_ALPHA) *v = e->op[3 + p - GL_OPERAND0_ALPHA];
    }
}
void PGL(glTexGenfv)(GLenum c, GLenum p, const GLfloat *v)
{
    int k = (int)c - GL_S;
    if (S.unit >= NTU || k < 0 || k > 3) return;
    if (p == GL_TEXTURE_GEN_MODE) S.tg_mode[S.unit][k] = (int)*v;
    else if (p == GL_OBJECT_PLANE) v4(S.tg_obj[S.unit][k], v);
    else if (p == GL_EYE_PLANE) {
        float inv[16];
        mat_inv4(mat_top(M_MV), inv);
        for (int i = 0; i < 4; i++) S.tg_eye[S.unit][k][i] = v[0]*inv[i*4] + v[1]*inv[i*4+1] + v[2]*inv[i*4+2] + v[3]*inv[i*4+3];
    }
}
void PGL(glTexGeni)(GLenum c, GLenum p, GLint v) { float f = (float)v; if (p == GL_TEXTURE_GEN_MODE) pglTexGenfv(c, p, &f); }

/* ---------------------------------------------------------- push and pop */
static struct { GLbitfield m; State s; } *ast;
static int asp;
#define ADEPTH 32
void PGL(glPushAttrib)(GLbitfield m)
{
    THREADCHK("glPushAttrib");
    if (!ast) ast = calloc(ADEPTH, sizeof *ast);
    if (asp >= ADEPTH) { asp++; return; }
    ast[asp].m = m;
    ast[asp].s = S;
    asp++;
}
void PGL(glPopAttrib)(void)
{
    if (!asp) return;
    if (--asp >= ADEPTH) return;
    GLbitfield m = ast[asp].m;
    const State *o = &ast[asp].s;
#define BK(f) memcpy(&S.f, &o->f, sizeof S.f)
#define CB(c) (1ull << (c))
    uint64_t caps = 0;
    if (m & GL_ENABLE_BIT) caps = ~0ull;
    if (m & GL_COLOR_BUFFER_BIT) {
        BK(afunc); BK(aref); BK(bsrc); BK(bdst); BK(bsrca); BK(bdsta); BK(beq); BK(beqa); BK(bcol); BK(cmask); BK(ccol); BK(logicop);
        caps |= CB(C_ALPHA_TEST) | CB(C_BLEND) | CB(C_DITHER) | CB(C_LOGICOP) | CB(C_SRGB);
    }
    if (m & GL_CURRENT_BIT) BK(cur);
    if (m & GL_DEPTH_BUFFER_BIT) { BK(zfunc); BK(zmask); BK(cdepth); caps |= CB(C_DEPTH); }
    if (m & GL_FOG_BIT) { BK(fogmode); BK(fogsrc); BK(fogden); BK(fogstart); BK(fogend); BK(fogcol); caps |= CB(C_FOG); }
    if (m & GL_LIGHTING_BIT) {
        BK(shade); BK(cm_face); BK(cm_mode); BK(lm_amb); BK(lm_local); BK(lm_two); BK(lm_sep); BK(li); BK(mat);
        caps |= CB(C_LIGHTING) | CB(C_COLOR_MATERIAL) | 0xffull << C_LIGHT0;
        pgl_light_gen++;
    }
    if (m & GL_LINE_BIT) { BK(linew); caps |= CB(C_LINE_SMOOTH); }
    if (m & GL_POINT_BIT) { BK(psize); BK(pmin); BK(pmax); BK(pfade); BK(patt); caps |= CB(C_POINT_SMOOTH) | CB(C_POINT_SPRITE); }
    if (m & GL_POLYGON_BIT) {
        BK(cullface); BK(front); BK(polymode); BK(pof); BK(pou);
        caps |= CB(C_CULL) | CB(C_POLYOFF_FILL) | CB(C_POLYOFF_LINE) | CB(C_POLY_SMOOTH);
    }
    if (m & GL_SCISSOR_BIT) { BK(sc); caps |= CB(C_SCISSOR); }
    if (m & GL_STENCIL_BUFFER_BIT) { BK(st); BK(cstencil); caps |= CB(C_STENCIL); }
    if (m & GL_TEXTURE_BIT) { BK(te); BK(tg_mode); BK(tg_obj); BK(tg_eye); BK(tex); BK(unit); }
    if (m & (GL_TEXTURE_BIT | GL_ENABLE_BIT)) BK(te_on);
    if (m & GL_TRANSFORM_BIT) { BK(mmode); caps |= CB(C_NORMALIZE) | CB(C_RESCALE) | 0x3full << C_CLIP0 | CB(C_DEPTH_CLAMP); }
    if (m & GL_VIEWPORT_BIT) { BK(vp); BK(znear); BK(zfar); }
    if (m & GL_MULTISAMPLE_BIT) caps |= CB(C_MULTISAMPLE) | CB(C_A2C);
    S.caps = (S.caps & ~caps) | (o->caps & caps);
}

/* ------------------------------------------------------------------ gets */
int draw_get(GLenum p, double *v);
int fb_get(GLenum p, double *v);
int pix_get(GLenum p, double *v);
static int put(double *v, const float *f, int n) { for (int i = 0; i < n; i++) v[i] = f[i]; return n; }
static int state_get(GLenum p, double *v)
{
#define ONE(x) (v[0] = (double)(x), 1)
    if (cap_of(p) >= 0 || te_of(p)) return ONE(pglIsEnabled(p));
    switch (p) {
    case GL_VIEWPORT: for (int i = 0; i < 4; i++) v[i] = floorf(S.vp[i]); return 4;
    case GL_SCISSOR_BOX: for (int i = 0; i < 4; i++) v[i] = S.sc[i]; return 4;
    case GL_MODELVIEW_MATRIX: return put(v, mat_top(M_MV), 16);
    case GL_PROJECTION_MATRIX: return put(v, mat_top(M_PROJ), 16);
    case GL_TEXTURE_MATRIX: return put(v, S.unit < NTU ? mat_top(M_TEX0 + S.unit) : pgl_identity, 16);
    case 0x8641: return put(v, mat_now(), 16);     /* GL_CURRENT_MATRIX_ARB */
    case GL_MATRIX_MODE: return ONE(S.mmode);
    case GL_MODELVIEW_STACK_DEPTH: return ONE(mst[M_MV].sp + 1);
    case GL_PROJECTION_STACK_DEPTH: return ONE(mst[M_PROJ].sp + 1);
    case GL_MAX_MODELVIEW_STACK_DEPTH: case GL_MAX_PROJECTION_STACK_DEPTH: case GL_MAX_TEXTURE_STACK_DEPTH: return ONE(32);
    case GL_ALPHA_TEST_FUNC: return ONE(S.afunc);
    case GL_ALPHA_TEST_REF: return ONE(S.aref);
    case GL_BLEND_SRC: case GL_BLEND_SRC_RGB: return ONE(S.bsrc);
    case GL_BLEND_DST: case GL_BLEND_DST_RGB: return ONE(S.bdst);
    case GL_BLEND_SRC_ALPHA: return ONE(S.bsrca);
    case GL_BLEND_DST_ALPHA: return ONE(S.bdsta);
    case GL_BLEND_EQUATION: return ONE(S.beq);
    case GL_BLEND_EQUATION_ALPHA: return ONE(S.beqa);
    case GL_BLEND_COLOR: return put(v, S.bcol, 4);
    case GL_COLOR_WRITEMASK: for (int i = 0; i < 4; i++) v[i] = S.cmask[i]; return 4;
    case GL_DEPTH_WRITEMASK: return ONE(S.zmask);
    case GL_DEPTH_FUNC: return ONE(S.zfunc);
    case GL_DEPTH_RANGE: v[0] = S.znear; v[1] = S.zfar; return 2;
    case GL_DEPTH_CLEAR_VALUE: return ONE(S.cdepth);
    case GL_COLOR_CLEAR_VALUE: return put(v, S.ccol, 4);
    case GL_STENCIL_CLEAR_VALUE: return ONE(S.cstencil);
    case GL_CULL_FACE_MODE: return ONE(S.cullface);
    case GL_FRONT_FACE: return ONE(S.front);
    case GL_POLYGON_MODE: v[0] = v[1] = S.polymode; return 2;
    case GL_POLYGON_OFFSET_FACTOR: return ONE(S.pof);
    case GL_POLYGON_OFFSET_UNITS: return ONE(S.pou);
    case GL_LINE_WIDTH: return ONE(S.linew);
    case GL_POINT_SIZE: return ONE(S.psize);
    case GL_LOGIC_OP_MODE: return ONE(S.logicop);
    case GL_SHADE_MODEL: return ONE(S.shade);
    case GL_STENCIL_FUNC: return ONE(S.st[0].func);
    case GL_STENCIL_REF: return ONE(S.st[0].ref);
    case GL_STENCIL_VALUE_MASK: return ONE(S.st[0].mask);
    case GL_STENCIL_WRITEMASK: return ONE(S.st[0].wmask);
    case GL_STENCIL_FAIL: return ONE(S.st[0].fail);
    case GL_STENCIL_PASS_DEPTH_FAIL: return ONE(S.st[0].zfail);
    case GL_STENCIL_PASS_DEPTH_PASS: return ONE(S.st[0].zpass);
    case GL_ACTIVE_TEXTURE: return ONE(GL_TEXTURE0 + S.unit);
    case GL_TEXTURE_BINDING_2D: return ONE(S.tex[S.unit][TT_2D]);
    case GL_TEXTURE_BINDING_CUBE_MAP: return ONE(S.tex[S.unit][TT_CUBE]);
    case GL_TEXTURE_BINDING_3D: return ONE(S.tex[S.unit][TT_3D]);
    case GL_TEXTURE_BINDING_1D: case GL_TEXTURE_BINDING_RECTANGLE: return ONE(0);
    case GL_CURRENT_COLOR: return put(v, S.cur[3], 4);
    case GL_CURRENT_NORMAL: return put(v, S.cur[2], 3);
    case GL_CURRENT_TEXTURE_COORDS: return put(v, S.cur[8 + (S.unit < NTU ? S.unit : 0)], 4);
    case GL_FOG_MODE: return ONE(S.fogmode);
    case GL_FOG_DENSITY: return ONE(S.fogden);
    case GL_FOG_START: return ONE(S.fogstart);
    case GL_FOG_END: return ONE(S.fogend);
    case GL_FOG_COLOR: return put(v, S.fogcol, 4);
    case GL_LIGHT_MODEL_AMBIENT: return put(v, S.lm_amb, 4);
    case GL_LIGHT_MODEL_TWO_SIDE: return ONE(S.lm_two);
    case GL_ATTRIB_STACK_DEPTH: return ONE(asp);
    case GL_CURRENT_PROGRAM: return ONE(pgl_user_prog);
    case GL_MAJOR_VERSION: return ONE(4);
    case GL_MINOR_VERSION: return ONE(5);
    case GL_CONTEXT_PROFILE_MASK: return ONE(GL_CONTEXT_COMPATIBILITY_PROFILE_BIT);
    case GL_MAX_TEXTURE_UNITS: case GL_MAX_TEXTURE_COORDS: return ONE(8);
    case GL_MAX_TEXTURE_IMAGE_UNITS: case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS: return ONE(NIU);
    case GL_MAX_VERTEX_ATTRIBS: return ONE(16);
    case GL_MAX_LIGHTS: return ONE(8);
    case GL_MAX_CLIP_PLANES: return ONE(6);
    case GL_IMAGE_BINDING_NAME: case 0x955B: case GL_SHADING_RATE_IMAGE_NV: return ONE(0);
    case GL_RED_BITS: case GL_GREEN_BITS: case GL_BLUE_BITS: case GL_ALPHA_BITS: case GL_STENCIL_BITS: return ONE(8);
    case GL_DEPTH_BITS: return ONE(24);
    case GL_DOUBLEBUFFER: return ONE(1);
    case GL_AUX_BUFFERS: case GL_STEREO: case GL_INDEX_BITS: case GL_ACCUM_RED_BITS: return ONE(0);
    case GL_COMPRESSED_TEXTURE_FORMATS: v[0] = 0x83F0; v[1] = 0x83F1; v[2] = 0x83F2; v[3] = 0x83F3; return 4;
    case GL_NUM_COMPRESSED_TEXTURE_FORMATS: return ONE(4);
    }
    int n;
    if ((n = prog_get(p, v)) || (n = draw_get(p, v)) || (n = fb_get(p, v)) || (n = pix_get(p, v))) return n;
    return 0;
}
void PGL(glGetIntegerv)(GLenum p, GLint *o)
{
    THREADCHK("glGetIntegerv");
    double v[16];
    int n = state_get(p, v);
    if (!n) { G.GetIntegerv(p, o); GLCHK("glGetIntegerv"); return; }
    int norm = p == GL_COLOR_CLEAR_VALUE || p == GL_CURRENT_COLOR || p == GL_BLEND_COLOR || p == GL_FOG_COLOR;
    for (int i = 0; i < n; i++) o[i] = norm ? (GLint)(v[i] * 2147483647.0) : v[i] > 2147483647.0 ? (GLint)(GLuint)v[i] : (GLint)lround(v[i]);
}
void PGL(glGetFloatv)(GLenum p, GLfloat *o)
{
    double v[16];
    int n = state_get(p, v);
    if (!n) { G.GetFloatv(p, o); GLCHK("glGetFloatv"); return; }
    for (int i = 0; i < n; i++) o[i] = (GLfloat)v[i];
}
void PGL(glGetBooleanv)(GLenum p, GLboolean *o)
{
    double v[16];
    int n = state_get(p, v);
    if (!n) { GLint i = 0; G.GetIntegerv(p, &i); *o = i != 0; return; }
    for (int i = 0; i < n; i++) o[i] = v[i] != 0;
}
void PGL(glGetDoublev)(GLenum p, GLdouble *o)
{
    double v[16];
    int n = state_get(p, v);
    if (!n) { GLfloat f = 0; G.GetFloatv(p, &f); *o = f; return; }
    memcpy(o, v, sizeof(double) * (size_t)n);
}
GLuint pgl_sampler[NIU];
void PGL(glGetIntegeri_v)(GLenum p, GLuint i, GLint *o)
{
    *o = 0;
    if (i >= NIU) return;
    if (p == GL_TEXTURE_BINDING_2D) *o = (GLint)S.tex[i][TT_2D];
    else if (p == GL_TEXTURE_BINDING_CUBE_MAP) *o = (GLint)S.tex[i][TT_CUBE];
    else if (p == GL_SAMPLER_BINDING) *o = (GLint)pgl_sampler[i];
}
const GLubyte *PGL(glGetString)(GLenum n)
{
    /* what a GeForce of the cabinet's day would say, as far as it is true here */
    if (n == GL_EXTENSIONS) return (const GLubyte *)
        "GL_ARB_depth_texture GL_ARB_fragment_program GL_ARB_multisample GL_ARB_multitexture GL_ARB_occlusion_query "
        "GL_ARB_pixel_buffer_object GL_ARB_point_parameters GL_ARB_shadow GL_ARB_texture_border_clamp "
        "GL_ARB_texture_compression GL_ARB_texture_cube_map GL_ARB_texture_env_add GL_ARB_texture_env_combine "
        "GL_ARB_texture_env_dot3 GL_ARB_texture_mirrored_repeat GL_ARB_texture_non_power_of_two GL_ARB_vertex_buffer_object "
        "GL_ARB_vertex_program GL_ARB_window_pos GL_EXT_bgra GL_EXT_blend_color GL_EXT_blend_func_separate GL_EXT_blend_minmax "
        "GL_EXT_blend_subtract GL_EXT_draw_range_elements GL_EXT_fog_coord GL_EXT_framebuffer_object GL_EXT_packed_depth_stencil "
        "GL_EXT_secondary_color GL_EXT_separate_specular_color GL_EXT_stencil_wrap GL_EXT_texture_compression_s3tc "
        "GL_EXT_texture_cube_map GL_EXT_texture_edge_clamp GL_EXT_texture_env_add GL_EXT_texture_env_combine "
        "GL_EXT_texture_filter_anisotropic GL_EXT_texture_lod_bias GL_NV_fragment_program GL_NV_fragment_program2 "
        "GL_NV_occlusion_query GL_NV_vertex_program GL_NV_vertex_program2 GL_NV_vertex_program3 GL_SGIS_generate_mipmap ";
    if (n == GL_VERSION) return (const GLubyte *)(pgl_es ? "4.5.0 (OpenGL ES 3 port renderer)" : "4.5.0 (OpenGL 4.1 port renderer)");
    if (n == GL_PROGRAM_ERROR_STRING_ARB) { extern const char *prog_error(void); return (const GLubyte *)prog_error(); }
    const GLubyte *s = G.GetString(n);
    return s ? s : (const GLubyte *)"";
}

/* ------------------------------------------------------------------ init */
void pgl_attributes(void)
{
#ifdef __ANDROID__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);      /* the driver gives its newest 3.x */
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#endif
}

int pgl_init(void)
{
    static int done;
    if (done) return 0;
    const char *ver;
#define X(n) *(void **)&G.n = SDL_GL_GetProcAddress("gl" #n); if (!G.n) { fprintf(stderr, "[pgl] the driver has no gl" #n "\n"); return 1; }
    PGL_HOST(X)
#undef X
#define X(n) *(void **)&G.n = SDL_GL_GetProcAddress("gl" #n);
    PGL_HOST_OPT(X)
#undef X
    ver = (const char *)G.GetString(GL_VERSION);
    { GLint a = 3, b = 0; G.GetIntegerv(GL_MAJOR_VERSION, &a); G.GetIntegerv(GL_MINOR_VERSION, &b);
      if (ver && strstr(ver, "OpenGL ES")) pgl_es = a * 100 + b * 10; }
    pgl_has_border = !pgl_es || pgl_es >= 320; pgl_has_astc = pgl_es >= 320;
    pgl_check = getenv("OR2_GLCHECK") != NULL;
    GLint n = 0;
    G.GetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; i++) {
        const char *e = (const char *)G.GetStringi(GL_EXTENSIONS, (GLuint)i);
        if (!e) continue;
        if (!strcmp(e, "GL_EXT_texture_filter_anisotropic")) pgl_has_aniso = 1;
        if (!strcmp(e, "GL_EXT_texture_border_clamp") || !strcmp(e, "GL_OES_texture_border_clamp")) pgl_has_border = 1;
        if (!strcmp(e, "GL_KHR_texture_compression_astc_ldr")) pgl_has_astc = 1;
        if (!strcmp(e, "GL_EXT_buffer_storage")) pgl_has_storage = getenv("OR2_NO_STORAGE") == NULL;
    }
    fprintf(stderr, "[pgl] %s / %s / %s\n", (const char *)G.GetString(GL_VENDOR), (const char *)G.GetString(GL_RENDERER), ver ? ver : "?");

    memset(&S, 0, sizeof S);
    S.caps = 1ull << C_DITHER | 1ull << C_MULTISAMPLE;
    GLint vp[4] = {0};
    G.GetIntegerv(GL_VIEWPORT, vp);
    for (int i = 0; i < 4; i++) { S.vp[i] = (float)vp[i]; S.sc[i] = vp[i]; }
    S.bsrc = S.bsrca = GL_ONE; S.bdst = S.bdsta = GL_ZERO; S.beq = S.beqa = GL_FUNC_ADD;
    memset(S.cmask, 1, 4); S.zmask = 1; S.zfunc = GL_LESS; S.zfar = 1; S.cdepth = 1;
    S.cullface = GL_BACK; S.front = GL_CCW; S.polymode = GL_FILL; S.logicop = GL_COPY; S.linew = 1;
    for (int i = 0; i < 2; i++) {
        S.st[i].func = GL_ALWAYS; S.st[i].mask = S.st[i].wmask = ~0u;
        S.st[i].fail = S.st[i].zfail = S.st[i].zpass = GL_KEEP;
        Material *m = &S.mat[i];
        m->amb[0] = m->amb[1] = m->amb[2] = .2f; m->dif[0] = m->dif[1] = m->dif[2] = .8f;
        m->amb[3] = m->dif[3] = m->spec[3] = m->emi[3] = 1;
    }
    S.afunc = GL_ALWAYS; S.fogmode = GL_EXP; S.fogden = 1; S.fogend = 1; S.fogsrc = GL_FRAGMENT_DEPTH;
    S.shade = GL_SMOOTH; S.cm_face = GL_FRONT_AND_BACK; S.cm_mode = GL_AMBIENT_AND_DIFFUSE;
    S.lm_amb[0] = S.lm_amb[1] = S.lm_amb[2] = .2f; S.lm_amb[3] = 1;
    for (int i = 0; i < 8; i++) {
        Light *l = &S.li[i];
        l->amb[3] = l->dif[3] = l->spec[3] = 1; l->pos[2] = 1; l->dir[2] = -1; l->cutoff = 180; l->att[0] = 1;
        if (!i) for (int k = 0; k < 3; k++) l->dif[k] = l->spec[k] = 1;
    }
    S.psize = 1; S.pmax = 64; S.pfade = 1; S.patt[0] = 1;
    for (int i = 0; i < NTU; i++) {
        TexEnv *e = &S.te[i];
        e->mode = GL_MODULATE; e->comb_rgb = e->comb_a = GL_MODULATE; e->scale_rgb = e->scale_a = 1;
        e->src[0] = e->src[3] = GL_TEXTURE; e->src[1] = e->src[4] = GL_PREVIOUS; e->src[2] = e->src[5] = GL_CONSTANT;
        e->op[0] = e->op[1] = GL_SRC_COLOR; e->op[2] = e->op[3] = e->op[4] = e->op[5] = GL_SRC_ALPHA;
        for (int k = 0; k < 4; k++) S.tg_mode[i][k] = GL_EYE_LINEAR;
        S.tg_obj[i][0][0] = S.tg_obj[i][1][1] = S.tg_eye[i][0][0] = S.tg_eye[i][1][1] = 1;
    }
    for (int i = 0; i < 16; i++) S.cur[i][3] = 1;
    S.cur[2][2] = 1; S.cur[3][0] = S.cur[3][1] = S.cur[3][2] = 1;
    S.mmode = GL_MODELVIEW;
    for (int i = 0; i < M_N; i++) memcpy(mst[i].m[0], pgl_identity, 64);
    for (int i = 0; i < 8; i++) memcpy(pmat[i], pgl_identity, 64);
    prog_init();
    draw_init();
    done = 1;
    while (G.GetError()) {}
    return 0;
}
void PGL(glGetMaterialfv)(GLenum face, GLenum p, GLfloat *v)
{
    const Material *m = &S.mat[face == GL_BACK];
    if (p == GL_SHININESS) { *v = m->shin; return; }
    memcpy(v, p == GL_AMBIENT ? m->amb : p == GL_DIFFUSE ? m->dif : p == GL_SPECULAR ? m->spec : m->emi, 16);
}
void PGL(glClampColorARB)(GLenum t, GLenum c) { (void)t; (void)c; }

/* every swap of the runtime comes through here (port.h) */
void port_swap_window(SDL_Window *w)
{
    int left = pgl_leaving();
    pgl_frame();
    if (left) return;
#ifdef __ANDROID__
    if (pgl_queue_on()) { pgl_queue_swap(w); return; }
    extern void pgl_android_swap(SDL_Window *); pgl_android_swap(w);
#else
    SDL_GL_SwapWindow(w);
#endif
}
