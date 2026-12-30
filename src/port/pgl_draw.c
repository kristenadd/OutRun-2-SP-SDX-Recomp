/* pgl_draw.c - buffers, vertex arrays, immediate mode, draws, queries. */
#include <stddef.h>
#include "pgl_int.h"

/* --------------------------------------------------------------- buffers */
static Buf **tab; static GLuint tab_n;
static GLuint b_array, b_elem, b_pack;
GLuint pgl_unpack_buffer;
static GLuint h_array, h_elem, vao;
void buf_bind_array(GLuint r) { if (h_array != r) { G.BindBuffer(GL_ARRAY_BUFFER, r); h_array = r; } }
void buf_bind_element(GLuint r) { if (h_elem != r) { G.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, r); h_elem = r; } }
Buf *buf_get(GLuint n, int create)
{
    if (!n) return NULL;
    if (n >= tab_n) {
        if (!create || n > 1u << 24) return NULL;
        GLuint m = tab_n ? tab_n * 2 : 4096;
        while (m <= n) m *= 2;
        tab = realloc(tab, m * sizeof *tab);
        memset(tab + tab_n, 0, (m - tab_n) * sizeof *tab);
        tab_n = m;
    }
    if (!tab[n] && create) {
        tab[n] = calloc(1, sizeof(Buf));
        tab[n]->name = n;
        G.GenBuffers(1, &tab[n]->real);
        pgl_name_used(n);
    }
    return tab[n];
}
static GLuint *slot(GLenum t)
{
    switch (t) {
    case GL_ARRAY_BUFFER: return &b_array;           case GL_ELEMENT_ARRAY_BUFFER: return &b_elem;
    case GL_PIXEL_PACK_BUFFER: return &b_pack;       case GL_PIXEL_UNPACK_BUFFER: return &pgl_unpack_buffer;
    }
    return NULL;
}
static Buf *on_host(GLenum t)
{
    GLuint *s = slot(t);
    Buf *b = s ? buf_get(*s, 0) : NULL;
    if (!b) return NULL;
    if (t == GL_ARRAY_BUFFER) buf_bind_array(b->real); else if (t == GL_ELEMENT_ARRAY_BUFFER) buf_bind_element(b->real);
    return b;
}
void PGL(glGenBuffers)(GLsizei n, GLuint *o) { while (n-- > 0) { *o = atomic_fetch_add(&pgl_names, 1); buf_get(*o, 1); o++; } }
void pgl_adopt_buffers(uint32_t n, const uint32_t *names) { while (n--) buf_get(*names++, 1); }
void PGL(glBindBuffer)(GLenum t, GLuint n)
{
    GLuint *s = slot(t);
    if (!s) return;
    Buf *b = n ? buf_get(n, 1) : NULL;
    if (*s != n && (t == GL_PIXEL_PACK_BUFFER || t == GL_PIXEL_UNPACK_BUFFER)) G.BindBuffer(t, b ? b->real : 0);
    *s = n;
}
GLboolean PGL(glIsBuffer)(GLuint n) { return buf_get(n, 0) != NULL; }
/* Index data is kept: quads are rebuilt from it, and client arrays need its range. */
void PGL(glBufferData)(GLenum t, GLsizeiptr n, const void *d, GLenum u)
{
    Buf *b = on_host(t);
    if (!b) return;
    b->size = n; b->usage = u;
    free(b->shadow); b->shadow = NULL;
    if (t == GL_ELEMENT_ARRAY_BUFFER && n > 0) { b->shadow = calloc(1, (size_t)n); if (d) memcpy(b->shadow, d, (size_t)n); }
    if (pgl_es && u == GL_STREAM_READ) u = GL_DYNAMIC_READ;
    G.BufferData(t, n, d, u);
    GLCHK("glBufferData");
}
void PGL(glBufferSubData)(GLenum t, GLintptr o, GLsizeiptr n, const void *d)
{
    Buf *b = on_host(t);
    if (!b) return;
    if (b->shadow && o + n <= b->size) memcpy(b->shadow + o, d, (size_t)n);
    G.BufferSubData(t, o, n, d);
    GLCHK("glBufferSubData");
}
void PGL(glGetBufferSubData)(GLenum t, GLintptr o, GLsizeiptr n, void *d)
{
    Buf *b = on_host(t);
    if (!b || n <= 0) return;
    void *p = G.MapBufferRange(t, o, n, GL_MAP_READ_BIT);
    if (p) { memcpy(d, p, (size_t)n); G.UnmapBuffer(t); }
    GLCHK("glGetBufferSubData");
}
void PGL(glGetBufferParameteriv)(GLenum t, GLenum p, GLint *o)
{
    GLuint *s = slot(t); Buf *b = s ? buf_get(*s, 0) : NULL;
    *o = !b ? 0 : p == GL_BUFFER_SIZE ? (GLint)b->size : p == GL_BUFFER_USAGE ? (GLint)b->usage : 0;
}
void *PGL(glMapBuffer)(GLenum t, GLenum a)
{
    Buf *b = on_host(t);
    if (!b || !b->size) return NULL;
    b->map = G.MapBufferRange(t, 0, b->size, a == GL_READ_ONLY ? GL_MAP_READ_BIT : GL_MAP_READ_BIT | GL_MAP_WRITE_BIT);
    return b->map;
}
GLboolean PGL(glUnmapBuffer)(GLenum t)
{
    Buf *b = on_host(t);
    if (!b) return 0;
    if (b->shadow && b->map) memcpy(b->shadow, b->map, (size_t)b->size);
    b->map = NULL;
    return G.UnmapBuffer(t);
}
PGL_ALIAS(glGenBuffersARB, glGenBuffers)
PGL_ALIAS(glBindBufferARB, glBindBuffer)
PGL_ALIAS(glBufferDataARB, glBufferData)
PGL_ALIAS(glBufferSubDataARB, glBufferSubData)
PGL_ALIAS(glDeleteBuffersARB, glDeleteBuffers)

/* ------------------------------------------------------- streaming buffers */
#define VSIZE (16u << 20)
#define ISIZE (4u << 20)
static struct { GLuint b; size_t at, size; } st[2];
size_t stream_put(int e, const void *d, size_t n, size_t align)
{
    GLenum t = e ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER;
    if (e) buf_bind_element(st[1].b); else buf_bind_array(st[0].b);
    size_t at = (st[e].at + align - 1) / align * align;
    if (at + n > st[e].size) {
        while (n > st[e].size) st[e].size *= 2;
        G.BufferData(t, (GLsizeiptr)st[e].size, NULL, GL_STREAM_DRAW);
        at = 0;
    }
    void *p = G.MapBufferRange(t, (GLintptr)at, (GLsizeiptr)n, GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_RANGE_BIT | GL_MAP_UNSYNCHRONIZED_BIT);
    if (p) { memcpy(p, d, n); G.UnmapBuffer(t); }
    else G.BufferSubData(t, (GLintptr)at, (GLsizeiptr)n, d);
    st[e].at = at + n;
    return at;
}

/* ---------------------------------------------------------------- arrays */
typedef struct { uint8_t on, norm; int size; GLenum type; int stride; const uint8_t *ptr; GLuint buf; } Arr;
static Arr gen[16], leg[16];
static int cl_unit;
typedef struct { uint8_t on, norm; int size; GLenum type; int stride; uintptr_t ptr; GLuint buf; } Hat;
static Hat hat[16];
static float hcur[16][4]; static uint32_t hcur_ok;

static int tsize(GLenum t)
{
    switch (t) { case GL_BYTE: case GL_UNSIGNED_BYTE: return 1; case GL_SHORT: case GL_UNSIGNED_SHORT: case GL_HALF_FLOAT: return 2; case GL_DOUBLE: return 8; }
    return 4;
}
static int esize(const Arr *a) { return (a->size == GL_BGRA ? 4 : a->size) * tsize(a->type); }
static void arr(Arr *a, int size, GLenum type, int norm, int stride, const void *p)
{
    a->size = size; a->type = type; a->norm = (uint8_t)!!norm; a->stride = stride; a->ptr = p; a->buf = b_array;
}
void PGL(glVertexPointer)(GLint s, GLenum t, GLsizei d, const void *p) { arr(&leg[0], s, t, 0, d, p); }
void PGL(glNormalPointer)(GLenum t, GLsizei d, const void *p) { arr(&leg[2], 3, t, 1, d, p); }
void PGL(glColorPointer)(GLint s, GLenum t, GLsizei d, const void *p) { arr(&leg[3], s, t, 1, d, p); }
void PGL(glSecondaryColorPointer)(GLint s, GLenum t, GLsizei d, const void *p) { arr(&leg[4], s, t, 1, d, p); }
void PGL(glFogCoordPointer)(GLenum t, GLsizei d, const void *p) { arr(&leg[5], 1, t, 0, d, p); }
void PGL(glTexCoordPointer)(GLint s, GLenum t, GLsizei d, const void *p) { arr(&leg[8 + cl_unit], s, t, 0, d, p); }
void PGL(glVertexAttribPointer)(GLuint i, GLint s, GLenum t, GLboolean n, GLsizei d, const void *p) { if (i < 16) arr(&gen[i], s, t, n, d, p); }
PGL_ALIAS(glVertexAttribPointerARB, glVertexAttribPointer)
void PGL(glClientActiveTexture)(GLenum t) { if (t >= GL_TEXTURE0 && t < GL_TEXTURE0 + 8) cl_unit = (int)(t - GL_TEXTURE0); }
PGL_ALIAS(glClientActiveTextureARB, glClientActiveTexture)
static int cs_index(GLenum a)
{
    switch (a) {
    case GL_VERTEX_ARRAY: return 0; case GL_NORMAL_ARRAY: return 2; case GL_COLOR_ARRAY: return 3;
    case GL_SECONDARY_COLOR_ARRAY: return 4; case GL_FOG_COORD_ARRAY: return 5; case GL_TEXTURE_COORD_ARRAY: return 8 + cl_unit;
    }
    return -1;
}
void PGL(glEnableClientState)(GLenum a) { int i = cs_index(a); if (i >= 0) leg[i].on = 1; }
void PGL(glDisableClientState)(GLenum a) { int i = cs_index(a); if (i >= 0) leg[i].on = 0; }
void PGL(glEnableVertexAttribArray)(GLuint i) { if (i < 16) gen[i].on = 1; }
void PGL(glDisableVertexAttribArray)(GLuint i) { if (i < 16) gen[i].on = 0; }
PGL_ALIAS(glEnableVertexAttribArrayARB, glEnableVertexAttribArray)
PGL_ALIAS(glDisableVertexAttribArrayARB, glDisableVertexAttribArray)
void PGL(glGetVertexAttribiv)(GLuint i, GLenum p, GLint *o)
{
    *o = 0;
    if (i >= 16) return;
    Arr *a = &gen[i];
    switch (p) {
    case GL_VERTEX_ATTRIB_ARRAY_ENABLED: *o = a->on; break;
    case GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING: *o = (GLint)a->buf; break;
    case GL_VERTEX_ATTRIB_ARRAY_SIZE: *o = a->size ? a->size : 4; break;
    case GL_VERTEX_ATTRIB_ARRAY_TYPE: *o = a->type ? (GLint)a->type : GL_FLOAT; break;
    case GL_VERTEX_ATTRIB_ARRAY_NORMALIZED: *o = a->norm; break;
    case GL_VERTEX_ATTRIB_ARRAY_STRIDE: *o = a->stride; break;
    }
}
void PGL(glGetVertexAttribPointerv)(GLuint i, GLenum p, void **o) { (void)p; *o = i < 16 ? (void *)gen[i].ptr : NULL; }
void PGL(glGetPointerv)(GLenum p, void **o)
{
    int i = p == GL_VERTEX_ARRAY_POINTER ? 0 : p == GL_NORMAL_ARRAY_POINTER ? 2 : p == GL_COLOR_ARRAY_POINTER ? 3 : p == GL_TEXTURE_COORD_ARRAY_POINTER ? 8 + cl_unit : -1;
    *o = i >= 0 ? (void *)leg[i].ptr : NULL;
}
void PGL(glLockArraysEXT)(GLint a, GLsizei b) { (void)a; (void)b; }
void PGL(glUnlockArraysEXT)(void) {}

void pix_save(int *o); void pix_load(const int *o);
static struct { GLbitfield m; Arr g[16], l[16]; int unit, pix[8]; GLuint a, e, p, u; } cst[16];
static int csp;
void PGL(glPushClientAttrib)(GLbitfield m)
{
    if (csp >= 16) { csp++; return; }
    cst[csp].m = m; memcpy(cst[csp].g, gen, sizeof gen); memcpy(cst[csp].l, leg, sizeof leg);
    cst[csp].unit = cl_unit; cst[csp].a = b_array; cst[csp].e = b_elem; cst[csp].p = b_pack; cst[csp].u = pgl_unpack_buffer;
    pix_save(cst[csp].pix);
    csp++;
}
void PGL(glPopClientAttrib)(void)
{
    if (!csp || --csp >= 16) return;
    if (cst[csp].m & GL_CLIENT_VERTEX_ARRAY_BIT) {
        memcpy(gen, cst[csp].g, sizeof gen); memcpy(leg, cst[csp].l, sizeof leg);
        cl_unit = cst[csp].unit;
        b_array = buf_get(cst[csp].a, 0) ? cst[csp].a : 0; b_elem = buf_get(cst[csp].e, 0) ? cst[csp].e : 0;
    }
    if (cst[csp].m & GL_CLIENT_PIXEL_STORE_BIT) {
        pix_load(cst[csp].pix);
        pglBindBuffer(GL_PIXEL_PACK_BUFFER, buf_get(cst[csp].p, 0) ? cst[csp].p : 0);
        pglBindBuffer(GL_PIXEL_UNPACK_BUFFER, buf_get(cst[csp].u, 0) ? cst[csp].u : 0);
    }
}
void PGL(glDeleteBuffers)(GLsizei n, const GLuint *ids)
{
    for (; n-- > 0; ids++) {
        Buf *b = buf_get(*ids, 0);
        if (!b) continue;
        if (b_array == *ids) b_array = 0;
        if (b_elem == *ids) b_elem = 0;
        if (b_pack == *ids) b_pack = 0;
        if (pgl_unpack_buffer == *ids) pgl_unpack_buffer = 0;
        if (h_array == b->real) h_array = 0;
        if (h_elem == b->real) h_elem = 0;
        for (int i = 0; i < 16; i++) {
            if (gen[i].buf == *ids) { gen[i].buf = 0; gen[i].ptr = NULL; }
            if (leg[i].buf == *ids) { leg[i].buf = 0; leg[i].ptr = NULL; }
            if (hat[i].buf == b->real) hat[i].buf = ~0u;
        }
        G.DeleteBuffers(1, &b->real);
        free(b->shadow); free(b);
        tab[*ids] = NULL;
    }
}
int draw_get(GLenum p, double *v)
{
    switch (p) {
    case GL_ARRAY_BUFFER_BINDING: v[0] = b_array; return 1;
    case GL_ELEMENT_ARRAY_BUFFER_BINDING: v[0] = b_elem; return 1;
    case GL_PIXEL_PACK_BUFFER_BINDING: v[0] = b_pack; return 1;
    case GL_PIXEL_UNPACK_BUFFER_BINDING: v[0] = pgl_unpack_buffer; return 1;
    case GL_CLIENT_ACTIVE_TEXTURE: v[0] = GL_TEXTURE0 + cl_unit; return 1;
    case GL_VERTEX_ARRAY_BUFFER_BINDING: v[0] = leg[0].buf; return 1;
    case GL_VERTEX_ARRAY: v[0] = leg[0].on; return 1;
    case GL_NORMAL_ARRAY: v[0] = leg[2].on; return 1;
    case GL_COLOR_ARRAY: v[0] = leg[3].on; return 1;
    case GL_TEXTURE_COORD_ARRAY: v[0] = leg[8 + cl_unit].on; return 1;
    }
    return 0;
}

static void h_attr(int i, const Hat *n)
{
    Hat *h = &hat[i];
    if (h->on != n->on) { if (n->on) G.EnableVertexAttribArray((GLuint)i); else G.DisableVertexAttribArray((GLuint)i); }
    if (n->on && (h->buf != n->buf || h->ptr != n->ptr || h->size != n->size || h->type != n->type || h->norm != n->norm || h->stride != n->stride)) {
        buf_bind_array(n->buf);
        G.VertexAttribPointer((GLuint)i, n->size, n->type, n->norm, n->stride, (const void *)n->ptr);
        *h = *n;
    }
    h->on = n->on;
}
static void h_current(int i)
{
    Hat off = {0};
    h_attr(i, &off);
    if (!(hcur_ok >> i & 1) || memcmp(hcur[i], S.cur[i], 16)) { memcpy(hcur[i], S.cur[i], 16); G.VertexAttrib4fv((GLuint)i, hcur[i]); hcur_ok |= 1u << i; }
}
/* Feed the attributes the program reads. Client arrays are copied into the
 * stream for vertices [lo, hi]; their pointers are then set back so the same
 * indices still work. */
static void arrays_flush(int lo, int hi)
{
    struct { const uint8_t *p; size_t n; int stride; size_t at; } run[16];
    int nrun = 0, which[16];
    const Arr *use[16];
    for (int i = 0; i < 16; i++) {
        use[i] = NULL; which[i] = -1;
        if (!(pgl_prog_attribs >> i & 1)) continue;
        const Arr *a = gen[i].on ? &gen[i] : leg[i].on ? &leg[i] : NULL;
        if (!a || (!a->buf && !a->ptr)) continue;
        use[i] = a;
        if (a->buf) continue;
        int es = esize(a), sd = a->stride ? a->stride : es, k;
        for (k = 0; k < nrun; k++) {
            /* interleaved with one already listed */
            const uint8_t *b = run[k].p < a->ptr ? run[k].p : a->ptr, *e = run[k].p + run[k].n > a->ptr + es ? run[k].p + run[k].n : a->ptr + es;
            if (run[k].stride == sd && e - b <= sd) { run[k].p = b; run[k].n = (size_t)(e - b); break; }
        }
        if (k == nrun) { run[k].p = a->ptr; run[k].n = (size_t)es; run[k].stride = sd; nrun++; }
        which[i] = k;
    }
    for (int k = 0; k < nrun; k++) {
        size_t n = (size_t)(hi - lo) * (size_t)run[k].stride + run[k].n;
        run[k].at = stream_put(0, run[k].p + (ptrdiff_t)lo * run[k].stride, n, 64);
    }
    for (int i = 0; i < 16; i++) {
        const Arr *a = use[i];
        if (!a) { if (pgl_prog_attribs >> i & 1) h_current(i); else { Hat off = {0}; h_attr(i, &off); } continue; }
        Hat h = { 1, a->norm, a->size, a->type, a->stride, (uintptr_t)a->ptr, 0 };
        if (a->buf) { Buf *b = buf_get(a->buf, 0); h.buf = b ? b->real : 0; }
        else {
            int k = which[i];
            h.buf = st[0].b; h.stride = run[k].stride;
            h.ptr = run[k].at + (uintptr_t)(a->ptr - run[k].p) - (uintptr_t)((intptr_t)lo * run[k].stride);
        }
        if (!h.buf) { h_current(i); continue; }
        h_attr(i, &h);
    }
}
extern GLuint pgl_sampler[NIU];
static int common_flush(int points)
{
    raster_flush();                 /* first: it works out the jitter the program loads */
    if (!prog_flush(points)) return 0;
    fb_flush();
    for (uint32_t m = pgl_prog_units; m; m &= m - 1) {
        int u = __builtin_ctz(m), tt = pgl_prog_tt[u];
        GLuint n = S.tex[u][tt];
        Tex *t = n ? tex_get(n, 0) : NULL;
        tex_bind_host(u, t && t->tt == tt ? t : tex_default(tt));
    }
    return 1;
}
int pgl_ab;
unsigned pgl_draws; extern GLuint fb_draw;
static unsigned frame_no; static int dbg_dump = -2, dbg_skip, dbg_tex, dbg_n;
/* OR2_GLDUMP=frame lists that frame's draws; OR2_GLSKIP=fp or OR2_GLSKIPTEX=tex leaves some out */
static int dbg(int count)
{
    if (dbg_dump == -2) {
        const char *a = getenv("OR2_GLDUMP"), *b = getenv("OR2_GLSKIP"), *c = getenv("OR2_GLSKIPTEX");
        dbg_dump = a ? atoi(a) : -1; dbg_n = getenv("OR2_GLDUMPN") ? atoi(getenv("OR2_GLDUMPN")) : 1; dbg_skip = b ? atoi(b) : 0; dbg_tex = c ? atoi(c) : 0;
    }
    if (dbg_dump >= 0 && (int)frame_no >= dbg_dump && (int)frame_no < dbg_dump + dbg_n) {
        fprintf(stderr, "[draw] %u n%d fb%u:%.0fx%.0f vp%u fp%u%s user%u a%d:%x:%.2f b%d:%x:%x z%d:%d a2c%d mask%d", pgl_draws, count, fb_draw, S.vp[2], S.vp[3], CAP(C_VP) ? S.vprog : 0,
                CAP(C_FP) ? S.fprog : 0, "", pgl_user_prog, !!CAP(C_ALPHA_TEST), S.afunc, S.aref, !!CAP(C_BLEND), S.bsrc, S.bdst, !!CAP(C_DEPTH), S.zmask, !!CAP(C_A2C), S.cmask[3]);
        for (uint32_t m = pgl_prog_units; m; m &= m - 1) {
            int u = __builtin_ctz(m); Tex *x = tex_get(S.tex[u][pgl_prog_tt[u]], 0);
            if (x) fprintf(stderr, " t%d=%u:%s%x:%dx%d:%x:%x", u, x->name, x->tt == TT_CUBE ? "cube" : "", x->ifmt, x->w[0], x->h[0], x->minf, x->magf);
        }
        fputc('\n', stderr);
    }
    if (dbg_skip && CAP(C_FP) && (int)S.fprog == dbg_skip) return 1;
    if (dbg_tex) for (uint32_t m = pgl_prog_units; m; m &= m - 1) { int u = __builtin_ctz(m); if ((int)S.tex[u][pgl_prog_tt[u]] == dbg_tex) return 1; }
    return 0;
}
static void raw(GLenum mode, int elements, int first, int count, GLenum type, size_t off)
{
    pgl_draws++;
    if (dbg_dump != -1 || dbg_skip || dbg_tex) if (dbg(count)) return;
    if (elements) G.DrawElements(mode, count, type, (const void *)off); else G.DrawArrays(mode, first, count);
    GLCHK(elements ? "glDrawElements" : "glDrawArrays");
}
/* quads to triangles, the fourth corner staying the provoking one */
static size_t quad_indices(const uint32_t *src, int first, int count, int *n, GLenum *type)
{
    static uint32_t *q; static int cap;
    count &= ~3;
    if (cap < count / 4 * 6) q = realloc(q, (size_t)(cap = count / 4 * 6 + 1536) * 4);
    int k = 0;
    for (int i = 0; i < count; i += 4) {
        static const uint8_t o[6] = { 0, 1, 3, 1, 2, 3 };
        for (int j = 0; j < 6; j++) q[k++] = src ? src[i + o[j]] : (uint32_t)(first + i + o[j]);
    }
    *n = k; *type = GL_UNSIGNED_INT;
    return k ? stream_put(1, q, (size_t)k * 4, 4) : 0;
}
static GLenum host_mode(GLenum m) { return m == GL_QUAD_STRIP ? GL_TRIANGLE_STRIP : m == GL_POLYGON ? GL_TRIANGLE_FAN : m; }
void PGL(glDrawArrays)(GLenum mode, GLint first, GLsizei count)
{
    if (count <= 0 || !common_flush(mode == GL_POINTS)) return;
    arrays_flush(first, first + count - 1);
    if (mode == GL_QUADS) {
        int n; GLenum t; size_t at = quad_indices(NULL, first, count, &n, &t);
        if (n) raw(GL_TRIANGLES, 1, 0, n, t, at);
    } else raw(host_mode(mode), 0, first, count, 0, 0);
}
void PGL(glDrawElements)(GLenum mode, GLsizei count, GLenum type, const void *idx)
{
    if (count <= 0 || !common_flush(mode == GL_POINTS)) return;
    Buf *eb = b_elem ? buf_get(b_elem, 0) : NULL;
    const uint8_t *data = eb ? (eb->shadow ? eb->shadow + (uintptr_t)idx : NULL) : idx;
    int client = 0;
    for (int i = 0; i < 16; i++) if (pgl_prog_attribs >> i & 1) {
        const Arr *a = gen[i].on ? &gen[i] : leg[i].on ? &leg[i] : NULL;
        if (a && !a->buf && a->ptr) client = 1;
    }
    int lo = 0, hi = 0;
    if (client && data) {
        unsigned a = ~0u, b = 0;
#define SPAN(T) for (int i = 0; i < count; i++) { unsigned v = ((const T *)data)[i]; if (v < a) a = v; if (v > b) b = v; }
        if (type == GL_UNSIGNED_SHORT) SPAN(uint16_t) else if (type == GL_UNSIGNED_BYTE) SPAN(uint8_t) else SPAN(uint32_t)
        lo = (int)a; hi = (int)b;
    }
    arrays_flush(lo, hi);
    if (mode == GL_QUADS) {
        if (!data) return;
        static uint32_t *w; static int cap;
        if (cap < count) w = realloc(w, (size_t)(cap = count + 1024) * 4);
        for (int i = 0; i < count; i++) w[i] = type == GL_UNSIGNED_SHORT ? ((const uint16_t *)data)[i] : type == GL_UNSIGNED_BYTE ? data[i] : ((const uint32_t *)data)[i];
        int n; GLenum t; size_t at = quad_indices(w, 0, count, &n, &t);
        if (n) raw(GL_TRIANGLES, 1, 0, n, t, at);
        return;
    }
    size_t at;
    if (eb) { buf_bind_element(eb->real); at = (size_t)idx; }
    else at = stream_put(1, idx, (size_t)count * (size_t)tsize(type), 4);
    raw(host_mode(mode), 1, 0, count, type, at);
}
void PGL(glDrawRangeElements)(GLenum m, GLuint a, GLuint b, GLsizei n, GLenum t, const void *i) { (void)a; (void)b; pglDrawElements(m, n, t, i); }
void PGL(glMultiDrawElements)(GLenum m, const GLsizei *n, GLenum t, const void *const *i, GLsizei k) { for (int j = 0; j < k; j++) pglDrawElements(m, n[j], t, i[j]); }
void PGL(glMultiDrawArrays)(GLenum m, const GLint *f, const GLsizei *n, GLsizei k) { for (int j = 0; j < k; j++) pglDrawArrays(m, f[j], n[j]); }

/* ---------------------------------------------------------- immediate mode */
static float (*im)[16][4]; static int im_n, im_cap; static GLenum im_mode; static int in_begin;
static uint32_t im_set;
static void cur(int i, float x, float y, float z, float w) { float *c = S.cur[i]; c[0] = x; c[1] = y; c[2] = z; c[3] = w; im_set |= 1u << i; }
void PGL(glBegin)(GLenum m) { im_mode = m; im_n = 0; im_set = 1; in_begin = 1; }
static void vertex(float x, float y, float z, float w)
{
    if (!in_begin) return;
    if (im_n == im_cap) im = realloc(im, (size_t)(im_cap = im_cap ? im_cap * 2 : 1024) * sizeof *im);
    memcpy(im[im_n], S.cur, sizeof S.cur);
    float *p = im[im_n++][0];
    p[0] = x; p[1] = y; p[2] = z; p[3] = w;
}
void PGL(glEnd)(void)
{
    in_begin = 0;
    if (!im_n || !common_flush(im_mode == GL_POINTS)) return;
    uint32_t set = im_set & pgl_prog_attribs;
    int k = __builtin_popcount(set);
    size_t stride = (size_t)k * 16;
    static uint8_t *tmp; static size_t cap;
    if (cap < stride * (size_t)im_n) tmp = realloc(tmp, cap = stride * (size_t)im_n * 2);
    uint8_t *d = tmp;
    for (int v = 0; v < im_n; v++) for (uint32_t m = set; m; m &= m - 1, d += 16) memcpy(d, im[v][__builtin_ctz(m)], 16);
    size_t at = stream_put(0, tmp, stride * (size_t)im_n, 64), o = 0;
    for (int i = 0; i < 16; i++) {
        if (set >> i & 1) { Hat h = { 1, 0, 4, GL_FLOAT, (int)stride, at + o, st[0].b }; h_attr(i, &h); o += 16; }
        else if (pgl_prog_attribs >> i & 1) h_current(i);
        else { Hat off = {0}; h_attr(i, &off); }
    }
    if (im_mode == GL_QUADS) {
        int n; GLenum t; size_t q = quad_indices(NULL, 0, im_n, &n, &t);
        if (n) raw(GL_TRIANGLES, 1, 0, n, t, q);
    } else raw(host_mode(im_mode), 0, 0, im_n, 0, 0);
}
void PGL(glVertex2f)(GLfloat x, GLfloat y) { vertex(x, y, 0, 1); }
void PGL(glVertex2i)(GLint x, GLint y) { vertex((float)x, (float)y, 0, 1); }
void PGL(glVertex2fv)(const GLfloat *v) { vertex(v[0], v[1], 0, 1); }
void PGL(glVertex3f)(GLfloat x, GLfloat y, GLfloat z) { vertex(x, y, z, 1); }
void PGL(glVertex3fv)(const GLfloat *v) { vertex(v[0], v[1], v[2], 1); }
void PGL(glVertex4f)(GLfloat x, GLfloat y, GLfloat z, GLfloat w) { vertex(x, y, z, w); }
void PGL(glVertex4fv)(const GLfloat *v) { vertex(v[0], v[1], v[2], v[3]); }
void PGL(glNormal3f)(GLfloat x, GLfloat y, GLfloat z) { cur(2, x, y, z, 1); }
void PGL(glNormal3fv)(const GLfloat *v) { cur(2, v[0], v[1], v[2], 1); }
void PGL(glColor4f)(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { cur(3, r, g, b, a); }
void PGL(glColor3f)(GLfloat r, GLfloat g, GLfloat b) { cur(3, r, g, b, 1); }
void PGL(glColor4fv)(const GLfloat *v) { cur(3, v[0], v[1], v[2], v[3]); }
void PGL(glColor3fv)(const GLfloat *v) { cur(3, v[0], v[1], v[2], 1); }
void PGL(glColor4ub)(GLubyte r, GLubyte g, GLubyte b, GLubyte a) { cur(3, r / 255.f, g / 255.f, b / 255.f, a / 255.f); }
void PGL(glColor3ub)(GLubyte r, GLubyte g, GLubyte b) { cur(3, r / 255.f, g / 255.f, b / 255.f, 1); }
void PGL(glColor4ubv)(const GLubyte *v) { pglColor4ub(v[0], v[1], v[2], v[3]); }
void PGL(glColor3ubv)(const GLubyte *v) { pglColor3ub(v[0], v[1], v[2]); }
void PGL(glSecondaryColor3ub)(GLubyte r, GLubyte g, GLubyte b) { cur(4, r / 255.f, g / 255.f, b / 255.f, 1); }
void PGL(glSecondaryColor3f)(GLfloat r, GLfloat g, GLfloat b) { cur(4, r, g, b, 1); }
void PGL(glSecondaryColor3fv)(const GLfloat *v) { cur(4, v[0], v[1], v[2], 1); }
void PGL(glFogCoordf)(GLfloat f) { cur(5, f, 0, 0, 1); }
static int tcu(void) { return 8; }
void PGL(glTexCoord2f)(GLfloat s, GLfloat t) { cur(tcu(), s, t, 0, 1); }
void PGL(glTexCoord2fv)(const GLfloat *v) { cur(tcu(), v[0], v[1], 0, 1); }
void PGL(glTexCoord3f)(GLfloat s, GLfloat t, GLfloat r) { cur(tcu(), s, t, r, 1); }
void PGL(glTexCoord4f)(GLfloat s, GLfloat t, GLfloat r, GLfloat q) { cur(tcu(), s, t, r, q); }
void PGL(glMultiTexCoord2f)(GLenum u, GLfloat s, GLfloat t) { cur(8 + (int)(u - GL_TEXTURE0 & 7), s, t, 0, 1); }
void PGL(glMultiTexCoord2fv)(GLenum u, const GLfloat *v) { pglMultiTexCoord2f(u, v[0], v[1]); }
void PGL(glMultiTexCoord4f)(GLenum u, GLfloat s, GLfloat t, GLfloat r, GLfloat q) { cur(8 + (int)(u - GL_TEXTURE0 & 7), s, t, r, q); }
PGL_ALIAS(glMultiTexCoord2fARB, glMultiTexCoord2f)
PGL_ALIAS(glMultiTexCoord2fvARB, glMultiTexCoord2fv)
PGL_ALIAS(glMultiTexCoord4fARB, glMultiTexCoord4f)
void PGL(glVertexAttrib4f)(GLuint i, GLfloat x, GLfloat y, GLfloat z, GLfloat w) { if (!i) vertex(x, y, z, w); else if (i < 16) cur((int)i, x, y, z, w); }
void PGL(glVertexAttrib4fv)(GLuint i, const GLfloat *v) { pglVertexAttrib4f(i, v[0], v[1], v[2], v[3]); }
PGL_ALIAS(glVertexAttrib4fARB, glVertexAttrib4f)
PGL_ALIAS(glVertexAttrib4fvARB, glVertexAttrib4fv)
void PGL(glRectf)(GLfloat a, GLfloat b, GLfloat c, GLfloat d) { pglBegin(GL_QUADS); pglVertex2f(a, b); pglVertex2f(c, b); pglVertex2f(c, d); pglVertex2f(a, d); pglEnd(); }
void PGL(glRecti)(GLint a, GLint b, GLint c, GLint d) { pglRectf((float)a, (float)b, (float)c, (float)d); }
void PGL(glRasterPos3f)(GLfloat x, GLfloat y, GLfloat z) { (void)x; (void)y; (void)z; }

/* --------------------------------------------------------------- queries */
/* ES counts nothing, it only says whether anything passed: that is answered
 * as a full count, which the game divides by what it expected. */
/* A result is never waited for: that would hold a tile-based GPU until the
 * whole frame is drawn. Each query has four of the host's, used in turn, and
 * the newest finished one answers. */
#define QN 64
static struct { GLuint q[4]; unsigned n; GLuint last; } qs[QN];
static GLuint q_next = 1;
void PGL(glGenQueries)(GLsizei n, GLuint *o) { while (n-- > 0) { GLuint i = q_next < QN ? q_next++ : QN - 1; if (!qs[i].q[0]) G.GenQueries(4, qs[i].q); *o++ = i; } }
void PGL(glDeleteQueries)(GLsizei n, const GLuint *o) { (void)n; (void)o; }
void PGL(glBeginQuery)(GLenum t, GLuint i)
{
    if (i >= QN) return;
    if (!qs[i].q[0]) G.GenQueries(4, qs[i].q);
    G.BeginQuery(pgl_es ? GL_ANY_SAMPLES_PASSED : t, qs[i].q[qs[i].n++ & 3]); GLCHK("glBeginQuery");
}
void PGL(glEndQuery)(GLenum t) { G.EndQuery(pgl_es ? GL_ANY_SAMPLES_PASSED : t); }
void PGL(glGetQueryObjectuiv)(GLuint i, GLenum p, GLuint *o)
{
    *o = 1;
    if (p != GL_QUERY_RESULT) return;
    if (i >= QN) { *o = 0; return; }
    for (unsigned k = 1; k <= 3 && k <= qs[i].n; k++) {
        GLuint q = qs[i].q[(qs[i].n - k) & 3], ok = 0;
        G.GetQueryObjectuiv(q, GL_QUERY_RESULT_AVAILABLE, &ok);
        if (!ok) continue;
        G.GetQueryObjectuiv(q, GL_QUERY_RESULT, &qs[i].last);
        if (pgl_es && qs[i].last) qs[i].last = 4096;
        break;
    }
    *o = qs[i].last;
}

/* -------------------------------------------------------------- samplers */
void PGL(glGenSamplers)(GLsizei n, GLuint *o) { G.GenSamplers(n, o); }
void PGL(glDeleteSamplers)(GLsizei n, const GLuint *o) { G.DeleteSamplers(n, o); }
void PGL(glSamplerParameteri)(GLuint s, GLenum p, GLint v) { G.SamplerParameteri(s, p, v); }
void PGL(glBindSampler)(GLuint u, GLuint s) { if (u < NIU && pgl_sampler[u] != s) { pgl_sampler[u] = s; G.BindSampler(u, s); } }

/* ------------------------------------------------- not on this renderer */
/* Behind GLEW_VERSION_4_x and GLEW_NV_shading_rate_image checks that say no. */
void PGL(glDispatchCompute)(GLuint a, GLuint b, GLuint c) { (void)a; (void)b; (void)c; }
void PGL(glMemoryBarrier)(GLbitfield m) { (void)m; }
void PGL(glBindImageTexture)(GLuint a, GLuint b, GLint c, GLboolean d, GLint e, GLenum f, GLenum g) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; }
void PGL(glClearTexImage)(GLuint a, GLint b, GLenum c, GLenum d, const void *e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
void PGL(glCreateTextures)(GLenum t, GLsizei n, GLuint *o) { (void)t; pglGenTextures(n, o); }
void PGL(glTextureStorage2D)(GLuint a, GLsizei b, GLenum c, GLsizei d, GLsizei e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
void PGL(glTextureParameteri)(GLuint a, GLenum b, GLint c) { (void)a; (void)b; (void)c; }
void PGL(glGetTextureImage)(GLuint a, GLint b, GLenum c, GLenum d, GLsizei e, void *f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; }
void PGL(glBindShadingRateImageNV)(GLuint a) { (void)a; }
void PGL(glShadingRateImageBarrierNV)(GLboolean a) { (void)a; }
void PGL(glShadingRateImagePaletteNV)(GLuint a, GLuint b, GLsizei c, const GLenum *d) { (void)a; (void)b; (void)c; (void)d; }
void PGL(glGetShadingRateImagePaletteNV)(GLuint a, GLuint b, GLenum *c) { (void)a; (void)b; *c = 0; }
void PGL(glDebugMessageCallback)(GLDEBUGPROC f, const void *u) { (void)f; (void)u; }
void PGL(glDebugMessageControl)(GLenum a, GLenum b, GLenum c, GLsizei d, const GLuint *e, GLboolean f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; }

void draw_init(void)
{
    G.GenVertexArrays(1, &vao);
    G.BindVertexArray(vao);
    for (int i = 0; i < 2; i++) {
        G.GenBuffers(1, &st[i].b);
        st[i].size = i ? ISIZE : VSIZE;
        if (i) buf_bind_element(st[i].b); else buf_bind_array(st[i].b);
        G.BufferData(i ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER, (GLsizeiptr)st[i].size, NULL, GL_STREAM_DRAW);
    }
    if (!pgl_es) G.Enable(GL_PROGRAM_POINT_SIZE);
}
/* OR2_PASS=frame: the GPU's time for each stretch between framebuffer changes, averaged over 60 frames */
static struct { GLuint q[64], fb[64]; unsigned draws[64]; int n, open; double ms[64]; int frames, on, from; } pt = { .on = -1 };
void pass_end(void) { if (pt.open) { G.EndQuery(GL_TIME_ELAPSED); pt.open = 0; } }
void pass_mark(GLuint fb)
{
    if (pt.on < 0) { const char *e = getenv("OR2_PASS"); pt.from = e ? atoi(e) : 0; pt.on = pt.from != 0 && !pgl_es; if (pt.on) G.GenQueries(64, pt.q); }
    if (!pt.on || (int)frame_no < pt.from || pt.frames >= 60 || pt.n >= 64) return;
    pass_end(); pt.open = 1;
    pt.fb[pt.n] = fb; pt.draws[pt.n] = pgl_draws;
    G.BeginQuery(GL_TIME_ELAPSED, pt.q[pt.n++]);
}
static void pass_frame(void)
{
    if (pt.on <= 0 || !pt.n) return;
    pass_end();
    for (int i = 0; i < pt.n; i++) { GLuint ns = 0; G.GetQueryObjectuiv(pt.q[i], GL_QUERY_RESULT, &ns); pt.ms[i] += ns * 1e-6; }
    if (++pt.frames == 60) {
        double all = 0;
        for (int i = 0; i < pt.n; i++) { all += pt.ms[i] / 60; fprintf(stderr, "[pass] %2d fb%-5u %4u draws %.3f ms\n", i, pt.fb[i], (i + 1 < pt.n ? pt.draws[i + 1] : pgl_draws) - pt.draws[i], pt.ms[i] / 60); }
        fprintf(stderr, "[pass] all %.3f ms\n", all);
    }
    pt.n = 0;
}
/* what the GPU holds, for port_tour.h; asked for from the game's thread */
_Atomic int pgl_mem_ask;
static void mem_report(void)
{
    size_t t[3], b = 0, sh = 0; unsigned n[3];
    pgl_tex_mem(t, n);
    for (GLuint i = 0; i < tab_n; i++) if (tab[i]) { b += (size_t)tab[i]->size; if (tab[i]->shadow) sh += (size_t)tab[i]->size; }
    fprintf(stderr, "[mem] textures %.1f MB (%u), uncompressed %.1f MB (%u), drawn to %.1f MB (%u), buffers %.1f MB (kept copies %.1f MB), %u programs\n",
            (double)t[0] / 1048576., n[0], (double)t[1] / 1048576., n[1], (double)t[2] / 1048576., n[2], (double)b / 1048576., (double)sh / 1048576., pgl_prog_count());
    if (pgl_es) pgl_prog_report();
}
void pgl_frame(void)
{
    if (atomic_exchange(&pgl_mem_ask, 0)) mem_report();
    pass_frame();
    static int on = -1; static unsigned n;
    frame_no++;
    static int some = -1;           /* OR2_TOUR_DRAW=N: draw one frame in N, the others only choose their programs */
    if (some < 0) some = getenv("OR2_TOUR_DRAW") ? atoi(getenv("OR2_TOUR_DRAW")) : 0;
    static unsigned until; if (!until) until = getenv("OR2_TOUR_UNTIL") ? (unsigned)atoi(getenv("OR2_TOUR_UNTIL")) : ~0u;
    { extern int pgl_skip; pgl_skip = some > 1 && frame_no % (unsigned)some && frame_no < until; }
    if (dbg_dump >= 0 && dbg_dump == (int)frame_no) fprintf(stderr, "[draw] frame %u\n", frame_no);
    if (on < 0) on = getenv("OR2_GLSTAT") != NULL;
    if (on && ++n % 60 == 0) fprintf(stderr, "[pgl] %u draws a frame\n", pgl_draws / 60);
    if (n % 60 == 0) pgl_draws = 0;
}
