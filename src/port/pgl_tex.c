/* pgl_tex.c - texture and framebuffer objects. */
#include "pgl_int.h"

const GLenum pgl_tt_enum[TT_N] = { GL_TEXTURE_2D, GL_TEXTURE_CUBE_MAP, GL_TEXTURE_3D };
_Atomic uint32_t pgl_names = 1;
static Tex **tab; static GLuint tab_n;
static Tex def[TT_N];
static GLuint hbind[NIU][TT_N];
static int hunit = -1;
static struct { int align, row, skiprows, skippix; } up = { 4 }, pk = { 4 }, hup = { 4 }, hpk = { 4 };

int tex_target(GLenum t)
{
    if (t == GL_TEXTURE_2D) return TT_2D;
    if (t == GL_TEXTURE_CUBE_MAP || (t >= GL_TEXTURE_CUBE_MAP_POSITIVE_X && t <= GL_TEXTURE_CUBE_MAP_NEGATIVE_Z)) return TT_CUBE;
    if (t == GL_TEXTURE_3D) return TT_3D;
    return -1;
}
static void tex_defaults(Tex *t)
{
    t->tt = -1;
    t->minf = GL_NEAREST_MIPMAP_LINEAR; t->magf = GL_LINEAR;
    t->wrap[0] = t->wrap[1] = t->wrap[2] = GL_REPEAT;
    t->maxl = 1000; t->cmpmode = GL_NONE; t->cmpfunc = GL_LEQUAL; t->aniso = 1;
}
/* Names nobody was given, too far out for the table. GL accepts any name, and the
 * game relies on it: the confetti at a goal (080FCB38) passes 24 pointers as 24
 * records of 20 bytes, so it binds whatever lies behind them, 0x01010101 for one. */
static Tex *strays;
static Tex *stray_get(GLuint name, int create)
{
    Tex *t = strays;
    while (t && t->name != name) t = t->next;
    if (!t && create) {
        t = calloc(1, sizeof *t);
        t->name = name;
        tex_defaults(t);
        G.GenTextures(1, &t->real);
        t->next = strays; strays = t;
    }
    return t;
}
Tex *tex_get(GLuint name, int create)
{
    if (!name) return NULL;
    if (name >= tab_n) {
        if (name >= atomic_load(&pgl_names) + 65536u) return stray_get(name, create);
        if (!create) return NULL;
        GLuint n = tab_n ? tab_n * 2 : 4096;
        while (n <= name) n *= 2;
        tab = realloc(tab, n * sizeof *tab);
        memset(tab + tab_n, 0, (n - tab_n) * sizeof *tab);
        tab_n = n;
    }
    if (!tab[name] && create) {
        Tex *t = tab[name] = calloc(1, sizeof *t);
        t->name = name;
        tex_defaults(t);
        G.GenTextures(1, &t->real);
        pgl_name_used(name);
    }
    return tab[name];
}
Tex *tex_default(int tt)
{
    Tex *t = &def[tt];
    if (!t->real) { tex_defaults(t); t->tt = tt; G.GenTextures(1, &t->real); }
    return t;
}
static void unit_host(int u) { if (hunit != u) { G.ActiveTexture(GL_TEXTURE0 + (GLenum)u); hunit = u; } }
void tex_bind_host(int unit, Tex *t)
{
    if (hbind[unit][t->tt] == t->real) return;
    unit_host(unit);
    G.BindTexture(pgl_tt_enum[t->tt], t->real);
    hbind[unit][t->tt] = t->real;
}
/* the texture bound to a target of the active unit, bound on the host as well */
static Tex *work(GLenum target)
{
    int tt = tex_target(target);
    if (tt < 0) return NULL;
    GLuint n = S.tex[S.unit][tt];
    Tex *t = n ? tex_get(n, 1) : tex_default(tt);
    if (t->tt < 0) t->tt = tt;
    tex_bind_host(S.unit, t);
    unit_host(S.unit);
    return t;
}
static Tex *peek(GLenum target)
{
    int tt = tex_target(target);
    if (tt < 0) return NULL;
    GLuint n = S.tex[S.unit][tt];
    return n ? tex_get(n, 1) : tex_default(tt);
}
void PGL(glActiveTexture)(GLenum t) { if (t >= GL_TEXTURE0 && t < GL_TEXTURE0 + NIU) S.unit = (int)(t - GL_TEXTURE0); }
PGL_ALIAS(glActiveTextureARB, glActiveTexture)
void PGL(glGenTextures)(GLsizei n, GLuint *o) { while (n-- > 0) { *o = atomic_fetch_add(&pgl_names, 1); tex_get(*o, 1); o++; } }
/* for the GL queue: names given on the game thread, for textures and buffers alike */
uint32_t pgl_reserve_names(uint32_t n) { return atomic_fetch_add(&pgl_names, n); }
void PGL(glDeleteTextures)(GLsizei n, const GLuint *ids)
{
    for (; n-- > 0; ids++) {
        Tex *t = tex_get(*ids, 0);
        if (!t) continue;
        for (int u = 0; u < NIU; u++) for (int k = 0; k < TT_N; k++) {
            if (S.tex[u][k] == *ids) S.tex[u][k] = 0;
            if (hbind[u][k] == t->real) hbind[u][k] = 0;
        }
        G.DeleteTextures(1, &t->real);
        if (*ids < tab_n && tab[*ids] == t) tab[*ids] = NULL;
        else for (Tex **p = &strays; *p; p = &(*p)->next) if (*p == t) { *p = t->next; break; }
        free(t);
    }
}
GLboolean PGL(glIsTexture)(GLuint n) { Tex *t = tex_get(n, 0); return t && t->tt >= 0; }
void PGL(glBindTexture)(GLenum target, GLuint n)
{
    THREADCHK("glBindTexture");
    int tt = tex_target(target);
    if (tt < 0) return;
    S.tex[S.unit][tt] = n;
    if (n) { Tex *t = tex_get(n, 1); if (t->tt < 0) t->tt = tt; }
}

/* ------------------------------------------------------------- parameters */
static GLint host_wrap(GLint w) { return w == GL_CLAMP || (w == GL_CLAMP_TO_BORDER && !pgl_has_border) ? GL_CLAMP_TO_EDGE : w; }
static void param(Tex *t, GLenum target, GLenum p, const float *v)
{
    GLint i = (GLint)*v;
    switch (p) {
    case GL_TEXTURE_MIN_FILTER: if (t->minf == i) return; t->minf = i; t->smooth = 0; break;
    case GL_TEXTURE_MAG_FILTER: if (t->magf == i) return; t->magf = i; t->smooth = 0; break;
    case GL_TEXTURE_WRAP_S: if (t->wrap[0] == i) return; t->wrap[0] = i; i = host_wrap(i); break;
    case GL_TEXTURE_WRAP_T: if (t->wrap[1] == i) return; t->wrap[1] = i; i = host_wrap(i); break;
    case GL_TEXTURE_WRAP_R: if (t->wrap[2] == i) return; t->wrap[2] = i; i = host_wrap(i); break;
    case GL_TEXTURE_MAX_ANISOTROPY_EXT:
        if (t->aniso == *v) return;
        t->aniso = *v;
        if (pgl_has_aniso) G.TexParameterf(target, p, *v < 1 ? 1 : *v);
        return;
    case GL_TEXTURE_BASE_LEVEL: if (t->base == i) return; t->base = i; break;
    case GL_TEXTURE_MAX_LEVEL: if (t->maxl == i) return; t->maxl = i; break;
    case GL_TEXTURE_COMPARE_MODE: t->cmpmode = i; break;
    case GL_TEXTURE_COMPARE_FUNC: t->cmpfunc = i; break;
    case GL_TEXTURE_BORDER_COLOR: memcpy(t->border, v, 16); if (pgl_has_border) G.TexParameterfv(target, p, v); return;
    case GL_GENERATE_MIPMAP: t->genmip = i; return;
    case GL_TEXTURE_LOD_BIAS: t->lodbias = *v; if (!pgl_es) G.TexParameterf(target, p, *v); return;
    case GL_TEXTURE_MIN_LOD: case GL_TEXTURE_MAX_LOD: G.TexParameterf(target, p, *v); return;
    default: return;      /* GL_TEXTURE_PRIORITY, GL_DEPTH_TEXTURE_MODE, .. */
    }
    G.TexParameteri(target, p, i);
    GLCHK("glTexParameter");
}
void tex_smooth(Tex *t)
{
    t->smooth = 1; tex_bind_host(0, t); unit_host(0);
    G.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); G.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}
void PGL(glTexParameterfv)(GLenum target, GLenum p, const GLfloat *v) { Tex *t = work(target); if (t) param(t, target, p, v); }
void PGL(glTexParameterf)(GLenum target, GLenum p, GLfloat v) { if (p != GL_TEXTURE_BORDER_COLOR) pglTexParameterfv(target, p, &v); }
void PGL(glTexParameteri)(GLenum target, GLenum p, GLint v) { pglTexParameterf(target, p, (GLfloat)v); }
void PGL(glTexParameteriv)(GLenum target, GLenum p, const GLint *v) { if (p != GL_TEXTURE_BORDER_COLOR) pglTexParameterf(target, p, (GLfloat)*v); }
static void level_get(Tex *t, GLint l, GLenum p, GLint *o)
{
    *o = 0;
    if (!t || l < 0 || l > 14) return;
    switch (p) {
    case GL_TEXTURE_WIDTH: *o = t->w[l]; break;
    case GL_TEXTURE_HEIGHT: *o = t->h[l]; break;
    case GL_TEXTURE_DEPTH: *o = t->w[l] ? 1 : 0; break;
    case GL_TEXTURE_INTERNAL_FORMAT: *o = (GLint)t->ifmt; break;
    case GL_TEXTURE_COMPRESSED: *o = t->compressed; break;
    case GL_TEXTURE_DEPTH_SIZE: *o = t->depth_bits; break;
    case GL_TEXTURE_STENCIL_SIZE: *o = t->stencil_bits; break;
    case GL_TEXTURE_RED_SIZE: case GL_TEXTURE_GREEN_SIZE: case GL_TEXTURE_BLUE_SIZE: *o = t->cls <= FC_RGB ? 8 : 0; break;
    case GL_TEXTURE_ALPHA_SIZE: *o = t->cls == FC_RGBA || t->cls == FC_A || t->cls == FC_LA ? 8 : 0; break;
    case GL_TEXTURE_COMPRESSED_IMAGE_SIZE:
        *o = t->compressed ? ((t->w[l] + 3) / 4) * ((t->h[l] + 3) / 4) * (t->ifmt == 0x83F0 || t->ifmt == 0x83F1 ? 8 : 16) : 0; break;
    }
}
static void param_get(Tex *t, GLenum p, GLint *o)
{
    *o = 0;
    if (!t) return;
    switch (p) {
    case GL_TEXTURE_MIN_FILTER: *o = t->minf; break;
    case GL_TEXTURE_MAG_FILTER: *o = t->magf; break;
    case GL_TEXTURE_WRAP_S: *o = t->wrap[0]; break;
    case GL_TEXTURE_WRAP_T: *o = t->wrap[1]; break;
    case GL_TEXTURE_WRAP_R: *o = t->wrap[2]; break;
    case GL_TEXTURE_BASE_LEVEL: *o = t->base; break;
    case GL_TEXTURE_MAX_LEVEL: *o = t->maxl; break;
    case GL_TEXTURE_COMPARE_MODE: *o = t->cmpmode; break;
    case GL_TEXTURE_COMPARE_FUNC: *o = t->cmpfunc; break;
    case GL_GENERATE_MIPMAP: *o = t->genmip; break;
    case GL_TEXTURE_IMMUTABLE_FORMAT: *o = t->immutable; break;
    case GL_TEXTURE_MAX_ANISOTROPY_EXT: *o = (GLint)t->aniso; break;
    case GL_TEXTURE_TARGET: *o = t->tt >= 0 ? (GLint)pgl_tt_enum[t->tt] : 0; break;
    }
}
void PGL(glGetTexLevelParameteriv)(GLenum target, GLint l, GLenum p, GLint *o) { level_get(peek(target), l, p, o); }
void PGL(glGetTextureLevelParameteriv)(GLuint n, GLint l, GLenum p, GLint *o) { level_get(tex_get(n, 0), l, p, o); }
void PGL(glGetTexParameteriv)(GLenum target, GLenum p, GLint *o) { param_get(peek(target), p, o); }
void PGL(glGetTexParameterfv)(GLenum target, GLenum p, GLfloat *o)
{
    Tex *t = peek(target); GLint i;
    if (t && p == GL_TEXTURE_BORDER_COLOR) { memcpy(o, t->border, 16); return; }
    if (t && p == GL_TEXTURE_MAX_ANISOTROPY_EXT) { *o = t->aniso; return; }
    param_get(t, p, &i); *o = (GLfloat)i;
}
void PGL(glGetTextureParameteriv)(GLuint n, GLenum p, GLint *o) { param_get(tex_get(n, 0), p, o); }

/* ----------------------------------------------------------- pixel store */
static int *store(GLenum p)
{
    switch (p) {
    case GL_UNPACK_ALIGNMENT: return &up.align;     case GL_UNPACK_ROW_LENGTH: return &up.row;
    case GL_UNPACK_SKIP_ROWS: return &up.skiprows;  case GL_UNPACK_SKIP_PIXELS: return &up.skippix;
    case GL_PACK_ALIGNMENT: return &pk.align;       case GL_PACK_ROW_LENGTH: return &pk.row;
    case GL_PACK_SKIP_ROWS: return &pk.skiprows;    case GL_PACK_SKIP_PIXELS: return &pk.skippix;
    }
    return NULL;
}
void PGL(glPixelStorei)(GLenum p, GLint v) { int *s = store(p); if (s) *s = v; }
void PGL(glPixelStoref)(GLenum p, GLfloat v) { pglPixelStorei(p, (GLint)v); }
int pix_get(GLenum p, double *v) { int *s = store(p); if (!s) return 0; *v = *s; return 1; }
void pix_save(int *o) { memcpy(o, &up, 16); memcpy(o + 4, &pk, 16); }
void pix_load(const int *o) { memcpy(&up, o, 16); memcpy(&pk, o + 4, 16); }
static void unpack_host(int align, int row, int sr, int sp)
{
    if (hup.align != align) G.PixelStorei(GL_UNPACK_ALIGNMENT, hup.align = align);
    if (hup.row != row) G.PixelStorei(GL_UNPACK_ROW_LENGTH, hup.row = row);
    if (hup.skiprows != sr) G.PixelStorei(GL_UNPACK_SKIP_ROWS, hup.skiprows = sr);
    if (hup.skippix != sp) G.PixelStorei(GL_UNPACK_SKIP_PIXELS, hup.skippix = sp);
}
void pack_flush(void)
{
    if (hpk.align != pk.align) G.PixelStorei(GL_PACK_ALIGNMENT, hpk.align = pk.align);
    if (hpk.row != pk.row) G.PixelStorei(GL_PACK_ROW_LENGTH, hpk.row = pk.row);
    if (hpk.skiprows != pk.skiprows) G.PixelStorei(GL_PACK_SKIP_ROWS, hpk.skiprows = pk.skiprows);
    if (hpk.skippix != pk.skippix) G.PixelStorei(GL_PACK_SKIP_PIXELS, hpk.skippix = pk.skippix);
}

/* --------------------------------------------------------------- formats */
typedef struct { GLenum hifmt, fmt, type; int cls, zbits, sbits; } Fmt;
static int is_dxt(GLenum f) { return f >= 0x83F0 && f <= 0x83F3; }
static Fmt format_of(GLenum f, GLenum cfmt, GLenum ctype)
{
#define F(h, a, b, c) return (Fmt){ h, a, b, c, 0, 0 }
    switch (f) {
    case 4: case GL_RGBA: case GL_RGBA8: case GL_COMPRESSED_RGBA: case 0x83F1: case 0x83F2: case 0x83F3: case GL_BGRA:
    case GL_RGBA4: case GL_RGBA2: case GL_RGB5_A1: case GL_RGBA12:
        F(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, FC_RGBA);
    case 3: case GL_RGB: case GL_RGB8: case GL_COMPRESSED_RGB: case 0x83F0: case GL_BGR: case GL_RGB5: case GL_RGB4:
    case GL_R3_G3_B2: case GL_RGB10: case GL_RGB12: case GL_RGB16: case 0x8D62:
        F(GL_RGB8, GL_RGB, GL_UNSIGNED_BYTE, FC_RGB);
    case GL_RGBA16: F(pgl_es ? GL_RGBA16F : GL_RGBA16, GL_RGBA, pgl_es ? GL_FLOAT : GL_UNSIGNED_SHORT, FC_RGBA);
    case GL_RGB10_A2: F(GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, FC_RGBA);
    case GL_ALPHA: case GL_ALPHA8: case GL_ALPHA4: case GL_ALPHA12: case GL_ALPHA16: case GL_COMPRESSED_ALPHA:
        F(GL_R8, GL_RED, GL_UNSIGNED_BYTE, FC_A);
    case 1: case GL_LUMINANCE: case GL_LUMINANCE8: case GL_LUMINANCE4: case GL_LUMINANCE12: case GL_LUMINANCE16:
    case GL_COMPRESSED_LUMINANCE:
        F(GL_R8, GL_RED, GL_UNSIGNED_BYTE, FC_L);
    case 2: case GL_LUMINANCE_ALPHA: case GL_LUMINANCE8_ALPHA8: case GL_LUMINANCE4_ALPHA4: case GL_LUMINANCE6_ALPHA2:
    case GL_LUMINANCE12_ALPHA4: case GL_LUMINANCE12_ALPHA12: case GL_LUMINANCE16_ALPHA16: case GL_COMPRESSED_LUMINANCE_ALPHA:
        F(GL_RG8, GL_RG, GL_UNSIGNED_BYTE, FC_LA);
    case GL_INTENSITY: case GL_INTENSITY8: case GL_INTENSITY4: case GL_INTENSITY12: case GL_INTENSITY16: case GL_COMPRESSED_INTENSITY:
        F(GL_R8, GL_RED, GL_UNSIGNED_BYTE, FC_I);
    case GL_RED: case GL_R8: F(GL_R8, GL_RED, GL_UNSIGNED_BYTE, FC_R);
    case GL_RG: case GL_RG8: F(GL_RG8, GL_RG, GL_UNSIGNED_BYTE, FC_RG);
    case GL_R16F: F(GL_R16F, GL_RED, GL_FLOAT, FC_R);
    case GL_R32F: case 0x8885: F(GL_R32F, GL_RED, GL_FLOAT, FC_R);          /* GL_FLOAT_R32_NV */
    case 0x8884: F(GL_R16F, GL_RED, GL_FLOAT, FC_R);
    case GL_RG16F: case 0x8886: F(GL_RG16F, GL_RG, GL_FLOAT, FC_RG);
    case GL_RG32F: case 0x8887: F(GL_RG32F, GL_RG, GL_FLOAT, FC_RG);
    case GL_RGBA16F: case 0x888A: F(GL_RGBA16F, GL_RGBA, GL_FLOAT, FC_RGBA);
    case GL_RGBA32F: case 0x888B: F(GL_RGBA32F, GL_RGBA, GL_FLOAT, FC_RGBA);
    case GL_RGB16F: case 0x8888: F(GL_RGB16F, GL_RGB, GL_FLOAT, FC_RGB);
    case GL_RGB32F: case 0x8889: F(GL_RGB32F, GL_RGB, GL_FLOAT, FC_RGB);
    case 0x8816: F(GL_R32F, GL_RED, GL_FLOAT, FC_A);  case 0x881C: F(GL_R16F, GL_RED, GL_FLOAT, FC_A);
    case 0x8817: F(GL_R32F, GL_RED, GL_FLOAT, FC_I);  case 0x881D: F(GL_R16F, GL_RED, GL_FLOAT, FC_I);
    case 0x8818: F(GL_R32F, GL_RED, GL_FLOAT, FC_L);  case 0x881E: F(GL_R16F, GL_RED, GL_FLOAT, FC_L);
    case 0x8819: F(GL_RG32F, GL_RG, GL_FLOAT, FC_LA); case 0x881F: F(GL_RG16F, GL_RG, GL_FLOAT, FC_LA);
    case GL_SRGB: case GL_SRGB8: F(GL_SRGB8, GL_RGB, GL_UNSIGNED_BYTE, FC_RGB);
    case GL_SRGB_ALPHA: case GL_SRGB8_ALPHA8: F(GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, FC_RGBA);
    case GL_DEPTH_COMPONENT16: return (Fmt){ GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, FC_DEPTH, 16, 0 };
    case GL_DEPTH_COMPONENT: case GL_DEPTH_COMPONENT24: case GL_DEPTH_COMPONENT32:
        return (Fmt){ GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, FC_DEPTH, 24, 0 };
    case GL_DEPTH_STENCIL: case GL_DEPTH24_STENCIL8:
        return (Fmt){ GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, FC_DEPTH, 24, 8 };
    }
    static int said;
    if (said++ < 20) fprintf(stderr, "[pgl] texture format %#x (from %#x/%#x) kept as RGBA8\n", f, cfmt, ctype);
    F(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, FC_RGBA);
#undef F
}

static int comps(GLenum f)
{
    switch (f) {
    case GL_RED: case GL_ALPHA: case GL_LUMINANCE: case GL_GREEN: case GL_BLUE: case GL_DEPTH_COMPONENT: case GL_INTENSITY: return 1;
    case GL_LUMINANCE_ALPHA: case GL_RG: return 2;
    case GL_RGB: case GL_BGR: return 3;
    }
    return 4;
}
static int pixel_size(GLenum f, GLenum t)
{
    switch (t) {
    case GL_UNSIGNED_BYTE: case GL_BYTE: return comps(f);
    case GL_UNSIGNED_SHORT: case GL_SHORT: case GL_HALF_FLOAT: return 2 * comps(f);
    case GL_UNSIGNED_INT: case GL_INT: case GL_FLOAT: return 4 * comps(f);
    case GL_UNSIGNED_SHORT_5_6_5: case GL_UNSIGNED_SHORT_5_6_5_REV: case GL_UNSIGNED_SHORT_4_4_4_4: case GL_UNSIGNED_SHORT_4_4_4_4_REV:
    case GL_UNSIGNED_SHORT_5_5_5_1: case GL_UNSIGNED_SHORT_1_5_5_5_REV: return 2;
    }
    return 4;
}
static size_t row_bytes(int w, GLenum f, GLenum t)
{
    int px = pixel_size(f, t), n = (up.row ? up.row : w) * px;
    return ((size_t)n + (size_t)up.align - 1) / (size_t)up.align * (size_t)up.align;
}
/* one row of client pixels as RGBA8 */
static void row_rgba8(const uint8_t *s, int w, GLenum f, GLenum t, uint8_t *d)
{
    int n = comps(f);
    for (int x = 0; x < w; x++, d += 4) {
        float c[4] = { 0, 0, 0, 1 };
        unsigned v;
#define U(sh, bits) ((float)((v >> (sh)) & ((1u << (bits)) - 1)) / (float)((1u << (bits)) - 1))
        switch (t) {
        case GL_UNSIGNED_BYTE: for (int i = 0; i < n; i++) c[i] = s[i] / 255.f; s += n; break;
        case GL_BYTE: for (int i = 0; i < n; i++) c[i] = (int8_t)s[i] / 127.f; s += n; break;
        case GL_UNSIGNED_SHORT: for (int i = 0; i < n; i++) c[i] = ((const uint16_t *)s)[i] / 65535.f; s += 2 * n; break;
        case GL_UNSIGNED_INT: for (int i = 0; i < n; i++) c[i] = (float)(((const uint32_t *)s)[i] / 4294967295.0); s += 4 * n; break;
        case GL_FLOAT: for (int i = 0; i < n; i++) c[i] = ((const float *)s)[i]; s += 4 * n; break;
        case GL_UNSIGNED_SHORT_5_6_5: v = *(const uint16_t *)s; c[0] = U(11,5); c[1] = U(5,6); c[2] = U(0,5); s += 2; break;
        case GL_UNSIGNED_SHORT_5_6_5_REV: v = *(const uint16_t *)s; c[0] = U(0,5); c[1] = U(5,6); c[2] = U(11,5); s += 2; break;
        case GL_UNSIGNED_SHORT_4_4_4_4: v = *(const uint16_t *)s; c[0] = U(12,4); c[1] = U(8,4); c[2] = U(4,4); c[3] = U(0,4); s += 2; break;
        case GL_UNSIGNED_SHORT_4_4_4_4_REV: v = *(const uint16_t *)s; c[0] = U(0,4); c[1] = U(4,4); c[2] = U(8,4); c[3] = U(12,4); s += 2; break;
        case GL_UNSIGNED_SHORT_5_5_5_1: v = *(const uint16_t *)s; c[0] = U(11,5); c[1] = U(6,5); c[2] = U(1,5); c[3] = U(0,1); s += 2; break;
        case GL_UNSIGNED_SHORT_1_5_5_5_REV: v = *(const uint16_t *)s; c[0] = U(0,5); c[1] = U(5,5); c[2] = U(10,5); c[3] = U(15,1); s += 2; break;
        case GL_UNSIGNED_INT_8_8_8_8: v = *(const uint32_t *)s; c[0] = U(24,8); c[1] = U(16,8); c[2] = U(8,8); c[3] = U(0,8); s += 4; break;
        case GL_UNSIGNED_INT_8_8_8_8_REV: v = *(const uint32_t *)s; c[0] = U(0,8); c[1] = U(8,8); c[2] = U(16,8); c[3] = U(24,8); s += 4; break;
        default: s += 4;
        }
#undef U
        float r = c[0], g = c[1], b = c[2], a = c[3];
        switch (f) {
        case GL_BGRA: case GL_BGR: r = c[2]; b = c[0]; break;
        case GL_ALPHA: a = c[0]; r = g = b = 0; break;
        case GL_LUMINANCE: case GL_INTENSITY: g = b = r; a = f == GL_INTENSITY ? r : 1; break;
        case GL_LUMINANCE_ALPHA: g = b = r; a = c[1]; break;
        }
        const float o[4] = { r, g, b, a };
        for (int i = 0; i < 4; i++) d[i] = (uint8_t)(o[i] <= 0 ? 0 : o[i] >= 1 ? 255 : o[i] * 255.f + .5f);
    }
}
/* Client pixels in the form the texture's class is stored in, or NULL when
 * the driver takes them as they are (then *fmt and *type are what to pass). */
static void *convert(int cls, int w, int h, GLenum *fmt, GLenum *type, const void *data)
{
    GLenum f = *fmt, t = *type;
    if (cls == FC_DEPTH) return NULL;
    if (cls == FC_A && f == GL_ALPHA) { *fmt = GL_RED; return NULL; }
    if ((cls == FC_L || cls == FC_I) && (f == GL_LUMINANCE || f == GL_RED || f == GL_INTENSITY)) { *fmt = GL_RED; return NULL; }
    if (cls == FC_LA && f == GL_LUMINANCE_ALPHA) { *fmt = GL_RG; return NULL; }
    int legacy = f == GL_ALPHA || f == GL_LUMINANCE || f == GL_LUMINANCE_ALPHA || f == GL_INTENSITY;
    if (!legacy && cls != FC_A && cls != FC_L && cls != FC_LA && cls != FC_I) {
        if (!pgl_es) return NULL;
        if (f == GL_RGBA && t == GL_UNSIGNED_BYTE && cls == FC_RGBA) return NULL;
        if (f == GL_RGB && t == GL_UNSIGNED_BYTE && cls == FC_RGB) return NULL;
        if (f == GL_RED || f == GL_RG || t == GL_FLOAT || t == GL_HALF_FLOAT) return NULL;
    }
    size_t rb = row_bytes(w, f, t);
    const uint8_t *s = (const uint8_t *)data + rb * (size_t)up.skiprows + (size_t)(up.skippix * pixel_size(f, t));
    int n = cls == FC_RGBA || cls == FC_RGB ? (cls == FC_RGB && pgl_es ? 3 : 4) : cls == FC_LA || cls == FC_RG ? 2 : 1;
    uint8_t *out = malloc((size_t)w * (size_t)h * 4 + 4), *line = malloc((size_t)w * 4 + 4);
    for (int y = 0; y < h; y++, s += rb) {
        uint8_t *d = out + (size_t)y * (size_t)w * (size_t)n;
        if (t == GL_UNSIGNED_BYTE && (f == GL_BGRA || f == GL_BGR) && n >= 3) {
            int k = f == GL_BGRA ? 4 : 3;
            const uint8_t *q = s;
            for (int x = 0; x < w; x++, q += k, d += n) { d[0] = q[2]; d[1] = q[1]; d[2] = q[0]; if (n == 4) d[3] = k == 4 ? q[3] : 255; }
            continue;
        }
        if (n == 4) { row_rgba8(s, w, f, t, d); continue; }
        row_rgba8(s, w, f, t, line);
        for (int x = 0; x < w; x++, d += n) {
            const uint8_t *q = line + x * 4;
            if (n == 3) { d[0] = q[0]; d[1] = q[1]; d[2] = q[2]; }
            else if (n == 2) { d[0] = q[0]; d[1] = cls == FC_LA ? q[3] : q[1]; }
            else d[0] = cls == FC_A ? q[3] : q[0];
        }
    }
    free(line);
    *fmt = n == 4 ? GL_RGBA : n == 3 ? GL_RGB : n == 2 ? GL_RG : GL_RED;
    *type = GL_UNSIGNED_BYTE;
    return out;
}
static void swizzle(Tex *t, GLenum target)
{
    static const GLint sw[][4] = {
        [FC_RGBA] = { GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA }, [FC_A] = { GL_ZERO, GL_ZERO, GL_ZERO, GL_RED },
        [FC_L] = { GL_RED, GL_RED, GL_RED, GL_ONE }, [FC_LA] = { GL_RED, GL_RED, GL_RED, GL_GREEN },
        [FC_I] = { GL_RED, GL_RED, GL_RED, GL_RED }, [FC_DEPTH] = { GL_RED, GL_RED, GL_RED, GL_ONE },
    };
    int k = t->cls == FC_A || t->cls == FC_L || t->cls == FC_LA || t->cls == FC_I || t->cls == FC_DEPTH ? t->cls : FC_RGBA;
    if (t->swizzled == k) return;
    for (int i = 0; i < 4; i++) G.TexParameteri(target, GL_TEXTURE_SWIZZLE_R + (GLenum)i, sw[k][i]);
    t->swizzled = k;
}
static GLenum bind_target(GLenum t) { return pgl_tt_enum[tex_target(t)]; }
static void level_set(Tex *t, int l, int w, int h) { if (l >= 0 && l < 15) { t->w[l] = w; t->h[l] = h; } }
static void auto_mips(Tex *t, GLenum target, int level)
{
    if (!t->genmip || level != t->base) return;
    G.GenerateMipmap(bind_target(target));
    int w = t->w[level], h = t->h[level];
    for (int l = level + 1; l < 15 && (w > 1 || h > 1); l++) { w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1; level_set(t, l, w, h); }
}
extern GLuint pgl_unpack_buffer;
void PGL(glTexImage2D)(GLenum target, GLint level, GLint ifmt, GLsizei w, GLsizei h, GLint border, GLenum fmt, GLenum type, const void *data)
{
    Tex *t = work(target);
    (void)border;
    if (!t) return;
    Fmt f = format_of((GLenum)ifmt, fmt, type);
    if (level == t->base || !t->w[t->base < 15 ? t->base : 0]) {
        t->ifmt = (GLenum)ifmt; t->hifmt = f.hifmt; t->cls = f.cls; t->compressed = 0;
        t->depth_bits = f.zbits; t->stencil_bits = f.sbits;
        if (ifmt == GL_RGBA) t->ifmt = GL_RGBA8; else if (ifmt == GL_RGB) t->ifmt = GL_RGB8;
        swizzle(t, bind_target(target));
    }
    level_set(t, level, w, h);
    void *tmp = NULL;
    if (data || pgl_unpack_buffer) {
        if (!pgl_unpack_buffer) tmp = convert(f.cls, w, h, &fmt, &type, data);
    } else { fmt = f.fmt; type = f.type; }
    if (tmp) unpack_host(1, 0, 0, 0); else unpack_host(up.align, up.row, up.skiprows, up.skippix);
    G.TexImage2D(target, level, (GLint)f.hifmt, w, h, 0, fmt, type, tmp ? tmp : data);
    free(tmp);
    auto_mips(t, target, level);
    GLCHK("glTexImage2D");
}
void PGL(glTexSubImage2D)(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum fmt, GLenum type, const void *data)
{
    Tex *t = work(target);
    if (!t || w <= 0 || h <= 0) return;
    void *tmp = pgl_unpack_buffer || !data ? NULL : convert(t->cls, w, h, &fmt, &type, data);
    if (tmp) unpack_host(1, 0, 0, 0); else unpack_host(up.align, up.row, up.skiprows, up.skippix);
    G.TexSubImage2D(target, level, x, y, w, h, fmt, type, tmp ? tmp : data);
    free(tmp);
    auto_mips(t, target, level);
    GLCHK("glTexSubImage2D");
}
void PGL(glTexStorage2D)(GLenum target, GLsizei levels, GLenum ifmt, GLsizei w, GLsizei h)
{
    for (int l = 0; l < levels; l++) {
        pglTexImage2D(target, l, (GLint)ifmt, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1;
    }
    pglTexParameteri(target, GL_TEXTURE_MAX_LEVEL, levels - 1);
}

#include "bc_astc.h"
#ifndef _WIN32
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
/* The texture pack (prepare_android.py): mapped, so its pages are the system's
 * to keep or drop, and a picture goes from the file to the GPU. */
static const uint8_t *pack; static const AstcEntry *pack_e; static uint32_t pack_n;
static size_t pack_size;
static unsigned st_pack, st_direct, st_rgba;
static void pack_open(void)
{
    static int tried;
    if (tried) return;
    tried = 1; bc_astc_init();
    const char *p = getenv("OR2_ASTC");
    int fd = p && pgl_has_astc ? open(p, O_RDONLY) : -1;
    struct stat sb;
    if (fd >= 0 && !fstat(fd, &sb) && (size_t)sb.st_size > sizeof(AstcPack)) {
        void *m = mmap(NULL, (size_t)sb.st_size, PROT_READ, MAP_SHARED, fd, 0);
        const AstcPack *h = m;
        if (m != MAP_FAILED && !memcmp(h->magic, "OR2ASTC1", 8) && h->count < 1u << 20 && sizeof *h + (size_t)h->count * sizeof(AstcEntry) <= (size_t)sb.st_size) {
            pack = m; pack_e = (const AstcEntry *)(h + 1); pack_n = h->count; pack_size = (size_t)sb.st_size;
        } else if (m != MAP_FAILED) munmap(m, (size_t)sb.st_size);
    }
    if (fd >= 0) close(fd);
    fprintf(stderr, "[pgl] texture pack: %u pictures%s\n", pack_n, pgl_has_astc ? "" : " (this GPU has no ASTC)");
}
static const AstcEntry *pack_find(uint64_t k)
{
    uint32_t lo = 0, hi = pack_n;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (pack_e[m].key < k) lo = m + 1; else hi = m; }
    return lo < pack_n && pack_e[lo].key == k ? &pack_e[lo] : NULL;
}
static size_t astc_size(int w, int h, int b) { return (size_t)((w + b - 1) / b) * (size_t)((h + b - 1) / b) * 16; }
static GLenum astc_format(int b) { return b == 6 ? 0x93B4 : b == 5 ? 0x93B2 : 0x93B0; }       /* KHR_texture_compression_astc_ldr */
static uint8_t *bc_to_astc(GLenum f, int w, int h, const uint8_t *s)
{
    size_t n = (size_t)((w + 3) / 4) * (size_t)((h + 3) / 4), bs = f <= 0x83F1 ? 8 : 16;
    uint8_t *o = malloc(n * 16);
    for (size_t i = 0; i < n; i++) bc_astc_block(f, s + i * bs, o + i * 16);
    return o;
}
static uint8_t *bc_decode(GLenum f, int w, int h, const uint8_t *s)
{
    uint8_t *out = malloc((size_t)w * (size_t)h * 4 + 4), px[16][4];
    int bs = f == 0x83F0 || f == 0x83F1 ? 8 : 16;
    for (int y = 0; y < h; y += 4) for (int x = 0; x < w; x += 4, s += bs) {
        pgl_bc_block(f, s, px);
        for (int j = 0; j < 4 && y + j < h; j++) for (int i = 0; i < 4 && x + i < w; i++)
            memcpy(out + ((size_t)(y + j) * (size_t)w + (size_t)(x + i)) * 4, px[j * 4 + i], 4);
    }
    return out;
}
void PGL(glCompressedTexImage2D)(GLenum target, GLint level, GLenum ifmt, GLsizei w, GLsizei h, GLint border, GLsizei n, const void *data)
{
    Tex *t = work(target);
    (void)border;
    if (!t || !is_dxt(ifmt)) return;
    if (level == t->base || !t->w[0]) {
        t->ifmt = ifmt; t->hifmt = pgl_es ? GL_RGBA8 : ifmt; t->cls = ifmt == 0x83F0 ? FC_RGB : FC_RGBA; t->compressed = 1;
        t->depth_bits = t->stencil_bits = 0;
        swizzle(t, bind_target(target));
    }
    level_set(t, level, w, h);
    unpack_host(1, 0, 0, 0);
    static FILE *lg; static int lg_on = -1;       /* OR2_TEXDUMP=<file>: every compressed picture as it comes */
    if (lg_on < 0) { const char *p = getenv("OR2_TEXDUMP"); lg_on = p && (lg = fopen(p, "wb")); }
    if (lg_on && data) { uint32_t hd[5] = { ifmt, (uint32_t)level, (uint32_t)w, (uint32_t)h, (uint32_t)n }; fwrite(hd, 4, 5, lg); fwrite(data, 1, (size_t)n, lg); fflush(lg); }
    if (pgl_es && pgl_has_astc && data && n >= (GLsizei)(((w + 3) / 4) * ((h + 3) / 4) * (ifmt <= 0x83F1 ? 8 : 16))) {
        pack_open();
        const int face = bind_target(target) == GL_TEXTURE_CUBE_MAP ? (int)(target - GL_TEXTURE_CUBE_MAP_POSITIVE_X) : 0;
        if (level == 0) {
            const AstcEntry *e = pack_find(bc_hash(data, (size_t)n, ifmt | (bind_target(target) == GL_TEXTURE_CUBE_MAP ? BC_CUBE : 0), (uint32_t)w, (uint32_t)h));
            if (e && (e->w != w || e->h != h)) e = NULL;
            t->astc[face] = e; t->hifmt = astc_format(e ? e->block : 4);
        }
        const AstcEntry *e = t->astc[face];
        const uint8_t *from = NULL; size_t size = 0;
        if (e && level < e->levels) {             /* the picture's smaller copies follow it */
            int a = e->w, b = e->h; uint64_t at = e->offset;
            for (int l = 0; l < level; l++) { at += astc_size(a, b, e->block); a = a > 1 ? a / 2 : 1; b = b > 1 ? b / 2 : 1; }
            size = astc_size(a, b, e->block);
            if (a == w && b == h && at + size <= pack_size) from = pack + at;
        }
        if (from) {
            G.CompressedTexImage2D(target, level, astc_format(e->block), w, h, 0, (GLsizei)size, from); st_pack++;
#ifndef _WIN32
            /* the GPU has it: out of this process's memory again, with the
             * neighbours the kernel mapped along (64 kB blocks) */
            const uintptr_t k = 65535, a = (uintptr_t)from & ~k, z = ((uintptr_t)from + size + k) & ~k, end = (uintptr_t)pack + pack_size;
            const uintptr_t lo = a > (uintptr_t)pack ? a : (uintptr_t)pack;
            madvise((void *)lo, (z < end ? z : end) - lo, MADV_DONTNEED);
#endif
        }
        else if (t->hifmt == 0x93B0) {
            uint8_t *o = bc_to_astc(ifmt, w, h, data);
            G.CompressedTexImage2D(target, level, 0x93B0, w, h, 0, (GLsizei)astc_size(w, h, 4), o);
            free(o); st_direct++;
        } else { static int said; if (said++ < 5) fprintf(stderr, "[pgl] texture %u: level %d (%dx%d) is not in the pack\n", t->real, level, w, h); pglTexParameteri(bind_target(target), GL_TEXTURE_MAX_LEVEL, level - 1); }
        if ((st_pack + st_direct) % 1000 == 0) fprintf(stderr, "[pgl] textures: %u from the pack, %u converted here, %u expanded\n", st_pack, st_direct, st_rgba);
    } else if (pgl_es) {
        st_rgba++;
        uint8_t *px = data ? bc_decode(ifmt, w, h, data) : NULL;
        G.TexImage2D(target, level, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        free(px);
    } else G.CompressedTexImage2D(target, level, ifmt, w, h, 0, n, data);
    GLCHK("glCompressedTexImage2D");
}
PGL_ALIAS(glCompressedTexImage2DARB, glCompressedTexImage2D)
void PGL(glCompressedTexSubImage2D)(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLsizei n, const void *data)
{
    if (!work(target) || !data) return;
    unpack_host(1, 0, 0, 0);
    Tex *t = work(target);
    if (pgl_es && t->hifmt == 0x93B0) {
        uint8_t *o = bc_to_astc(f, w, h, data);
        G.CompressedTexSubImage2D(target, level, x, y, w, h, 0x93B0, (GLsizei)astc_size(w, h, 4), o);
        free(o);
    } else if (pgl_es) {
        uint8_t *px = bc_decode(f, w, h, data);
        G.TexSubImage2D(target, level, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
        free(px);
    } else G.CompressedTexSubImage2D(target, level, x, y, w, h, f, n, data);
}
void PGL(glGenerateMipmap)(GLenum target)
{
    Tex *t = work(target);
    if (!t) return;
    int keep = t->genmip;
    t->genmip = 1; auto_mips(t, target, t->base); t->genmip = keep;
}
PGL_ALIAS(glGenerateMipmapEXT, glGenerateMipmap)

/* ---------------------------------------------------------- framebuffers */
typedef struct { GLenum type; GLuint name; GLint level, face; GLuint real; } Att;
typedef struct { Att a[10]; GLenum draw[4]; int ndraw; GLenum read; } Fb;     /* 0-7 colour, 8 depth, 9 stencil */
static Fb **fbs; static GLuint fbs_n;
GLuint fb_draw;
static GLuint fb_read, h_draw, h_read, rb_bound;
static Fb *fb_obj(GLuint n)
{
    if (n >= fbs_n) {
        GLuint m = fbs_n ? fbs_n * 2 : 256;
        while (m <= n) m *= 2;
        fbs = realloc(fbs, m * sizeof *fbs);
        memset(fbs + fbs_n, 0, (m - fbs_n) * sizeof *fbs);
        fbs_n = m;
    }
    if (!fbs[n]) { fbs[n] = calloc(1, sizeof(Fb)); fbs[n]->ndraw = 1; fbs[n]->draw[0] = fbs[n]->read = n ? GL_COLOR_ATTACHMENT0 : GL_BACK; }
    return fbs[n];
}
GLuint fb_drawn_on(void) { if (!fb_draw) return 0; const Fb *f = fb_obj(fb_draw); return f->a[0].type == GL_TEXTURE ? f->a[0].name : f->a[0].type ? 0x10000 + (f->a[0].name & 0xFFFF) : 0x20000 + (fb_draw & 0xFFFF); }
void pass_mark(GLuint fb);
/* When the frame goes on from its target to the screen, that target's depth has
 * done its work: a tile-based GPU need not write it to memory. Only if it was
 * cleared in this frame, so that the next will clear it too, and never again
 * if a frame does come back to it. */
static GLuint z_fresh, z_gone; static int z_keep;
void fb_cleared(int depth) { if (depth) { z_fresh = h_draw; if (z_gone == h_draw) z_gone = 0; } }
void fb_frame(void) { z_fresh = z_gone = 0; }
static void h_bind_draw(void)
{
    if (h_draw == fb_draw) return;
    if (pgl_es && !fb_draw && h_draw && h_draw != ~0u && z_fresh == h_draw && !z_keep && G.InvalidateFramebuffer) {
        static const GLenum z[2] = { GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT };
        G.InvalidateFramebuffer(GL_DRAW_FRAMEBUFFER, 2, z); z_gone = h_draw;
    } else if (fb_draw && fb_draw == z_gone) { z_keep = 1; fprintf(stderr, "[pgl] framebuffer %u is drawn on after the screen: depth is kept from now on\n", fb_draw); }
    pass_mark(fb_draw); G.BindFramebuffer(GL_DRAW_FRAMEBUFFER, fb_draw); h_draw = fb_draw;
}
static void h_bind_read(void) { if (h_read != fb_read) { G.BindFramebuffer(GL_READ_FRAMEBUFFER, fb_read); h_read = fb_read; } }
void fb_flush(void) { h_bind_draw(); }
void PGL(glGenFramebuffers)(GLsizei n, GLuint *o) { G.GenFramebuffers(n, o); }
void PGL(glDeleteFramebuffers)(GLsizei n, const GLuint *ids)
{
    for (int i = 0; i < n; i++) {
        if (!ids[i]) continue;
        if (fb_draw == ids[i]) fb_draw = 0;
        if (fb_read == ids[i]) fb_read = 0;
        if (h_draw == ids[i]) h_draw = 0;
        if (h_read == ids[i]) h_read = 0;
        if (ids[i] < fbs_n) { free(fbs[ids[i]]); fbs[ids[i]] = NULL; }
    }
    G.DeleteFramebuffers(n, ids);
}
void PGL(glBindFramebuffer)(GLenum t, GLuint n)
{
    if (t != GL_READ_FRAMEBUFFER) fb_draw = n;
    if (t != GL_DRAW_FRAMEBUFFER) fb_read = n;
}
GLboolean PGL(glIsFramebuffer)(GLuint n) { return n && n < fbs_n && fbs[n]; }
PGL_ALIAS(glGenFramebuffersEXT, glGenFramebuffers)
PGL_ALIAS(glDeleteFramebuffersEXT, glDeleteFramebuffers)
PGL_ALIAS(glBindFramebufferEXT, glBindFramebuffer)
static Fb *fb_target(GLenum t, GLenum *ht)
{
    if (t == GL_READ_FRAMEBUFFER) { h_bind_read(); *ht = GL_READ_FRAMEBUFFER; return fb_obj(fb_read); }
    h_bind_draw(); *ht = GL_DRAW_FRAMEBUFFER; return fb_obj(fb_draw);
}
static int att_slot(GLenum a) { return a >= GL_COLOR_ATTACHMENT0 && a < GL_COLOR_ATTACHMENT0 + 8 ? (int)(a - GL_COLOR_ATTACHMENT0) : a == GL_DEPTH_ATTACHMENT ? 8 : a == GL_STENCIL_ATTACHMENT ? 9 : -1; }
static void attach(Fb *f, GLenum a, Att v)
{
    if (a == GL_DEPTH_STENCIL_ATTACHMENT) { f->a[8] = f->a[9] = v; return; }
    int s = att_slot(a);
    if (s >= 0) f->a[s] = v;
}
void PGL(glFramebufferTexture2D)(GLenum ft, GLenum a, GLenum tt, GLuint n, GLint level)
{
    GLenum ht; Fb *f = fb_target(ft, &ht);
    Tex *t = tex_get(n, 0);
    if (t && t->tt < 0) t->tt = tex_target(tt);
    if (ht == GL_DRAW_FRAMEBUFFER && t && a == GL_COLOR_ATTACHMENT0) pass_mark(fb_draw * 100000 + (GLuint)t->w[level]);
    {   /* already so? */
        int k = att_slot(a); const Att *w = k >= 0 ? &f->a[k] : NULL;
        if (w && t && w->type == GL_TEXTURE && w->name == n && w->real == t->real && w->level == level && w->face == (tt == GL_TEXTURE_2D ? 0 : (GLint)tt)) return;
        if (w && !t && !w->type) return;
    }
    G.FramebufferTexture2D(ht, a, tt, t ? t->real : 0, level);
    attach(f, a, t ? (Att){ GL_TEXTURE, n, level, tt == GL_TEXTURE_2D ? 0 : (GLint)tt, t->real } : (Att){0});
    GLCHK("glFramebufferTexture2D");
}
PGL_ALIAS(glFramebufferTexture2DEXT, glFramebufferTexture2D)
void PGL(glNamedFramebufferTexture)(GLuint fb, GLenum a, GLuint n, GLint level)
{
    GLuint keep = fb_draw;
    fb_draw = fb;
    pglFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, a, GL_TEXTURE_2D, n, level);
    fb_draw = keep;
}
void PGL(glGenRenderbuffers)(GLsizei n, GLuint *o) { G.GenRenderbuffers(n, o); }
void PGL(glDeleteRenderbuffers)(GLsizei n, const GLuint *o) { G.DeleteRenderbuffers(n, o); for (int i = 0; i < n; i++) if (rb_bound == o[i]) rb_bound = 0; }
void PGL(glBindRenderbuffer)(GLenum t, GLuint n) { G.BindRenderbuffer(t, n); rb_bound = n; }
void PGL(glRenderbufferStorage)(GLenum t, GLenum f, GLsizei w, GLsizei h) { G.RenderbufferStorage(t, format_of(f, 0, 0).hifmt, w, h); GLCHK("glRenderbufferStorage"); }
void PGL(glRenderbufferStorageMultisample)(GLenum t, GLsizei s, GLenum f, GLsizei w, GLsizei h) { (void)s; pglRenderbufferStorage(t, f, w, h); }
void PGL(glFramebufferRenderbuffer)(GLenum ft, GLenum a, GLenum rt, GLuint n)
{
    GLenum ht; Fb *f = fb_target(ft, &ht);
    G.FramebufferRenderbuffer(ht, a, rt, n);
    attach(f, a, n ? (Att){ GL_RENDERBUFFER, n, 0, 0 } : (Att){0});
}
GLenum PGL(glCheckFramebufferStatus)(GLenum t)
{
    GLenum ht; fb_target(t, &ht);
    GLenum r = G.CheckFramebufferStatus(ht);
    if (pgl_check && r != GL_FRAMEBUFFER_COMPLETE) fprintf(stderr, "[pgl] framebuffer %u: %#x\n", ht == GL_READ_FRAMEBUFFER ? fb_read : fb_draw, r);
    return r;
}
PGL_ALIAS(glCheckFramebufferStatusEXT, glCheckFramebufferStatus)
static void att_get(Fb *f, GLenum a, GLenum p, GLint *o)
{
    int s = att_slot(a);
    Att v = s >= 0 ? f->a[s] : (Att){0};
    *o = 0;
    switch (p) {
    case GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE: *o = v.type ? (GLint)v.type : GL_NONE; break;
    case GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME: *o = (GLint)v.name; break;
    case GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL: *o = v.level; break;
    case GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_CUBE_MAP_FACE: *o = v.face; break;
    }
}
void PGL(glGetFramebufferAttachmentParameteriv)(GLenum t, GLenum a, GLenum p, GLint *o) { att_get(fb_obj(t == GL_READ_FRAMEBUFFER ? fb_read : fb_draw), a, p, o); }
void PGL(glGetNamedFramebufferAttachmentParameteriv)(GLuint fb, GLenum a, GLenum p, GLint *o) { att_get(fb_obj(fb), a, p, o); }
void PGL(glDrawBuffers)(GLsizei n, const GLenum *b)
{
    Fb *f = fb_obj(fb_draw);
    if (n > 4) n = 4;
    h_bind_draw();
    f->ndraw = n; memcpy(f->draw, b, (size_t)n * sizeof *b);
    GLenum h[4];
    for (int i = 0; i < n; i++) h[i] = fb_draw ? (b[i] == GL_BACK ? GL_COLOR_ATTACHMENT0 : b[i]) : b[i] == GL_NONE ? GL_NONE : pgl_es ? GL_BACK : GL_BACK_LEFT;
    G.DrawBuffers(n, h);
    GLCHK("glDrawBuffers");
}
void PGL(glDrawBuffer)(GLenum b) { Fb *f = fb_obj(fb_draw); if (f->ndraw == 1 && f->draw[0] == b) return; pglDrawBuffers(1, &b); }
void PGL(glReadBuffer)(GLenum b)
{
    Fb *f = fb_obj(fb_read);
    if (f->read == b) return;
    h_bind_read();
    f->read = b;
    G.ReadBuffer(fb_read && b == GL_BACK ? GL_COLOR_ATTACHMENT0 : b);
    GLCHK("glReadBuffer");
}
int fb_get(GLenum p, double *v)
{
    switch (p) {
    case GL_DRAW_FRAMEBUFFER_BINDING: v[0] = fb_draw; return 1;
    case GL_READ_FRAMEBUFFER_BINDING: v[0] = fb_read; return 1;
    case GL_RENDERBUFFER_BINDING: v[0] = rb_bound; return 1;
    case GL_DRAW_BUFFER: case GL_DRAW_BUFFER0: v[0] = fb_obj(fb_draw)->draw[0]; return 1;
    case GL_READ_BUFFER: v[0] = fb_obj(fb_read)->read; return 1;
    }
    return 0;
}
void PGL(glBlitFramebuffer)(GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield m, GLenum fl)
{
    fb_flush(); h_bind_read(); raster_flush();
    G.BlitFramebuffer(a, b, c, d, e, f, g, h, m, fl);
    GLCHK("glBlitFramebuffer");
}
static GLuint tmp_fb, copy_fb;
void PGL(glCopyTexSubImage2D)(GLenum target, GLint level, GLint x, GLint y, GLint sx, GLint sy, GLsizei w, GLsizei h)
{
    Tex *t = work(target);
    if (!t) return;
    h_bind_read();
    if (pgl_es && t->cls == FC_RGBA && !fb_read) {
        /* the window may have no alpha, and ES copies only what is there: a blit fills it in */
        if (!copy_fb) G.GenFramebuffers(1, &copy_fb);
        G.BindFramebuffer(GL_DRAW_FRAMEBUFFER, copy_fb); h_draw = ~0u;
        G.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, target, t->real, level);
        G.Disable(GL_SCISSOR_TEST);
        G.BlitFramebuffer(sx, sy, sx + w, sy + h, x, y, x + w, y + h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        if (CAP(C_SCISSOR)) G.Enable(GL_SCISSOR_TEST);
        G.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, target, 0, 0);
    } else if (pgl_es && t->cls == FC_DEPTH) {
        if (!tmp_fb) G.GenFramebuffers(1, &tmp_fb);
        G.BindFramebuffer(GL_DRAW_FRAMEBUFFER, tmp_fb); h_draw = ~0u;
        G.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
        G.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, t->stencil_bits ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT, target, t->real, level);
        G.Disable(GL_SCISSOR_TEST);
        G.BlitFramebuffer(sx, sy, sx + w, sy + h, x, y, x + w, y + h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        if (CAP(C_SCISSOR)) G.Enable(GL_SCISSOR_TEST);
    } else G.CopyTexSubImage2D(target, level, x, y, sx, sy, w, h);
    auto_mips(t, target, level);
    GLCHK("glCopyTexSubImage2D");
}
void PGL(glCopyTexImage2D)(GLenum target, GLint level, GLenum ifmt, GLint x, GLint y, GLsizei w, GLsizei h, GLint border)
{
    Tex *t = peek(target);
    if (!t) return;
    if (level < 0 || level > 14 || t->w[level] != w || t->h[level] != h || t->ifmt != ifmt)
        pglTexImage2D(target, level, (GLint)ifmt, w, h, border, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    pglCopyTexSubImage2D(target, level, 0, 0, x, y, w, h);
}
void PGL(glReadPixels)(GLint x, GLint y, GLsizei w, GLsizei h, GLenum fmt, GLenum type, void *out)
{
    h_bind_read();
    if (pgl_es && type == GL_UNSIGNED_BYTE && (fmt == GL_RGB || fmt == GL_BGRA || fmt == GL_BGR) && w > 0 && h > 0) {
        uint8_t *px = malloc((size_t)w * (size_t)h * 4), *s = px;
        if (hpk.align != 4) G.PixelStorei(GL_PACK_ALIGNMENT, hpk.align = 4);
        if (hpk.row) G.PixelStorei(GL_PACK_ROW_LENGTH, hpk.row = 0);
        if (hpk.skiprows) G.PixelStorei(GL_PACK_SKIP_ROWS, hpk.skiprows = 0);
        if (hpk.skippix) G.PixelStorei(GL_PACK_SKIP_PIXELS, hpk.skippix = 0);
        G.ReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
        int n = fmt == GL_BGRA ? 4 : 3, r = fmt == GL_RGB ? 0 : 2;
        size_t rb = ((size_t)((pk.row ? pk.row : w) * n) + (size_t)pk.align - 1) / (size_t)pk.align * (size_t)pk.align;
        for (int j = 0; j < h; j++) {
            uint8_t *d = (uint8_t *)out + rb * (size_t)(j + pk.skiprows) + pk.skippix * n;
            for (int i = 0; i < w; i++, s += 4, d += n) { d[0] = s[r]; d[1] = s[1]; d[2] = s[2 - r]; if (n == 4) d[3] = s[3]; }
        }
        free(px);
    } else { pack_flush(); G.ReadPixels(x, y, w, h, fmt, type, out); }
    GLCHK("glReadPixels");
}
/* RGBA8 only on ES (through a framebuffer); the legacy one- and two-channel
 * formats come back as GL_RGBA the way GL defines it: (L,0,0,1), (0,0,0,A) */
void PGL(glGetTexImage)(GLenum target, GLint level, GLenum fmt, GLenum type, void *out)
{
    Tex *t = work(target);
    if (!t || !out || level > 14) return;
    int w = t->w[level], h = t->h[level];
    if (!pgl_es && G.GetTexImage) { pack_flush(); G.GetTexImage(target, level, fmt, type, out); }
    else {
        if (!tmp_fb) G.GenFramebuffers(1, &tmp_fb);
        GLuint keep = fb_read;
        G.BindFramebuffer(GL_READ_FRAMEBUFFER, tmp_fb); h_read = fb_read = tmp_fb;
        G.FramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, target, t->real, level);
        G.ReadBuffer(GL_COLOR_ATTACHMENT0);
        pglReadPixels(0, 0, w, h, fmt, type, out);
        G.FramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, target, 0, 0);
        fb_read = keep;
    }
    if (fmt == GL_RGBA && type == GL_UNSIGNED_BYTE && (t->cls == FC_A || t->cls == FC_L || t->cls == FC_LA || t->cls == FC_I)) {
        uint8_t *p = out;
        for (int i = 0; i < w * h; i++, p += 4) {
            uint8_t r = p[0], g = p[1];
            p[0] = t->cls == FC_A ? 0 : r; p[1] = p[2] = 0; p[3] = t->cls == FC_A ? r : t->cls == FC_LA ? g : 255;
        }
    }
    GLCHK("glGetTexImage");
}

void pgl_tex_mem(size_t bytes[3], unsigned count[3])
{
    memset(bytes, 0, 3 * sizeof *bytes); memset(count, 0, 3 * sizeof *count);
    for (GLuint i = 0; i < tab_n; i++) {
        Tex *t = tab[i];
        if (!t || t->tt < 0) continue;
        int f = (int)t->hifmt, k = t->compressed && !(pgl_es && f == GL_RGBA8) ? 0 : 1;
        for (GLuint j = 0; j < fbs_n && k; j++) if (fbs[j]) for (int a = 0; a < 10; a++) if (fbs[j]->a[a].type == GL_TEXTURE && fbs[j]->a[a].name == t->name) k = 2;
        size_t n = 0;
        for (int l = 0; l < 15; l++) {
            int w = t->w[l], h = t->h[l];
            if (w <= 0 || h <= 0) continue;
            n += k ? (size_t)w * (size_t)h * (size_t)(f == GL_R8 ? 1 : f == GL_RG8 ? 2 : f == GL_RGBA16F ? 8 : 4)
                   : f >= 0x83F0 && f <= 0x83F3 ? (size_t)((w + 3) / 4) * (size_t)((h + 3) / 4) * (f <= 0x83F1 ? 8 : 16) : astc_size(w, h, f == 0x93B4 ? 6 : f == 0x93B2 ? 5 : 4);
        }
        if (t->tt == TT_CUBE) n *= 6;
        if (n) { bytes[k] += n; count[k]++; }
        static int list = -1;                      /* OR2_MEMLIST=1: the big ones */
        if (list < 0) list = getenv("OR2_MEMLIST") != NULL;
        if (list && n > 500000) fprintf(stderr, "[mem] %s %u: %dx%d format %x as %x%s, %.1f MB\n", k == 2 ? "drawn to" : k ? "uncompressed" : "compressed", i, t->w[0], t->h[0], t->ifmt, t->hifmt, t->tt == TT_CUBE ? " cube" : "", (double)n / 1048576.);
    }
}
