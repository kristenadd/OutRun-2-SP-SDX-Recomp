/* pgl_draw.c - buffers, vertex arrays, immediate mode, draws, queries. */
#include <stddef.h>
#include <math.h>
#include <time.h>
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
static void stream_gone(GLuint b);
#define VSIZE (16u << 20)
#define ISIZE (4u << 20)
/* Where the driver can keep a buffer mapped (GL_EXT_buffer_storage), the
 * stream is four parts used in turn, each guarded by a fence. Mapping a range
 * for every draw instead is slow on Mali: its driver goes through all of a
 * buffer's earlier maps each time, 25 % of a race frame. */
#define PARTS 4
static struct { GLuint b; size_t at, size; uint8_t *map; int part; int left; GLsync fence[PARTS]; } st[2];      /* left: 1 + the part that gets its fence after the next draw */
static void stream_make(int e, size_t size)
{
    GLenum t = e ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER;
    const GLbitfield how = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT_EXT | GL_MAP_COHERENT_BIT_EXT;
    for (int i = 0; i < PARTS; i++) if (st[e].fence[i]) { G.DeleteSync(st[e].fence[i]); st[e].fence[i] = 0; }
    if (st[e].map) { if (e) buf_bind_element(st[e].b); else buf_bind_array(st[e].b); G.UnmapBuffer(t); }
    if (st[e].b) { G.DeleteBuffers(1, &st[e].b); if (e) h_elem = 0; else h_array = 0; stream_gone(st[e].b); }
    G.GenBuffers(1, &st[e].b);
    if (e) buf_bind_element(st[e].b); else buf_bind_array(st[e].b);
    st[e].map = NULL; st[e].at = 0; st[e].part = 0; st[e].left = 0; st[e].size = size;
    if (pgl_has_storage && G.BufferStorageEXT && G.FenceSync && G.ClientWaitSync && G.DeleteSync) {
        G.BufferStorageEXT(t, (GLsizeiptr)size, NULL, how);
        st[e].map = G.MapBufferRange(t, 0, (GLsizeiptr)size, how);
        if (st[e].map) return;
        while (G.GetError()) { }
        pgl_has_storage = 0;                    /* its size is fixed: start again with an ordinary one */
        stream_make(e, size);
        return;
    }
    G.BufferData(t, (GLsizeiptr)size, NULL, GL_STREAM_DRAW);
}
static void stream_fence(int e)
{
    int p = st[e].left - 1;
    if (p < 0) return;
    if (st[e].fence[p]) G.DeleteSync(st[e].fence[p]);
    st[e].fence[p] = G.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0); st[e].left = 0;
}
static size_t stream_mapped(int e, const void *d, size_t n, size_t align)
{
    size_t part = st[e].size / PARTS, at = (st[e].at + align - 1) / align * align;
    if (n + align > part) { size_t s = st[e].size; while (n + align > s / PARTS) s *= 2; stream_make(e, s); return stream_mapped(e, d, n, align); }
    if (at + n > (size_t)(st[e].part + 1) * part) {
        stream_fence(e); st[e].left = st[e].part + 1;      /* the coming draw may still read from this part */
        int next = st[e].part = (st[e].part + 1) % PARTS;
        if (st[e].fence[next]) {
            while (G.ClientWaitSync(st[e].fence[next], GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000) == GL_TIMEOUT_EXPIRED) { }
            G.DeleteSync(st[e].fence[next]); st[e].fence[next] = 0;
        }
        at = ((size_t)next * part + align - 1) / align * align;
    }
    memcpy(st[e].map + at, d, n);
    st[e].at = at + n;
    return at;
}
size_t stream_put(int e, const void *d, size_t n, size_t align)
{
    extern unsigned pgl_puts[2]; extern size_t pgl_put_bytes[2];
    pgl_puts[e]++; pgl_put_bytes[e] += n;
    GLenum t = e ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER;
    if (st[e].map) {
        size_t at = stream_mapped(e, d, n, align);
        if (e) buf_bind_element(st[e].b); else buf_bind_array(st[e].b);
        return at;
    }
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
/* GLES 3.1: the layout of the vertices apart from where they are. The game's
 * meshes share few layouts, so most draws change one binding, not four pointers. */
static struct { GLuint buf; uintptr_t at; int stride; } vb[16];
static struct { uint8_t ok, norm, from; int size; GLenum type; uint32_t rel; } vf[16];
static void vb_gone(GLuint b) { for (int i = 0; i < 16; i++) if (vb[i].buf == b) vb[i].buf = ~0u; }
static float hcur[16][4]; static uint32_t hcur_ok;
static void stream_gone(GLuint b) { for (int i = 0; i < 16; i++) if (hat[i].buf == b) hat[i].buf = ~0u; vb_gone(b); }     /* the name may come back for another buffer */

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
        vb_gone(b->real);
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
static int tsize(GLenum t);
static void attrs(const Hat *h, uint32_t on)
{
    static int have = -1;
    if (have < 0) have = pgl_es >= 310 && G.BindVertexBuffer && G.VertexAttribFormat && G.VertexAttribBinding && !getenv("OR2_NO_VB");
    if (!have) { for (uint32_t m = on; m; m &= m - 1) { int i = __builtin_ctz(m); h_attr(i, &h[i]); } return; }
    /* Streamed vertices that start at a high index have their vertex 0 before the
     * buffer. A pointer may say so, BindVertexBuffer takes no negative offset. */
    int before = 0;
    for (uint32_t m = on; m; m &= m - 1) if ((intptr_t)h[__builtin_ctz(m)].ptr < 0) before = 1;
    if (before) {
        for (uint32_t m = on; m; m &= m - 1) { int i = __builtin_ctz(m); hat[i].buf = ~0u; h_attr(i, &h[i]); hat[i].buf = ~0u; vf[i].ok = 0; vb[i].buf = ~0u; }
        return;
    }
    for (uint32_t left = on; left;) {
        int k = __builtin_ctz(left), sd = h[k].stride ? h[k].stride : (h[k].size == GL_BGRA ? 4 : h[k].size) * tsize(h[k].type);
        uintptr_t lo = h[k].ptr; uint32_t in = 1u << k;
        if (h[k].stride) for (uint32_t m = left & ~in; m; m &= m - 1) {           /* the others of the same vertices */
            int i = __builtin_ctz(m);
            if (h[i].buf != h[k].buf || h[i].stride != sd) continue;
            uintptr_t a = h[i].ptr < lo ? h[i].ptr : lo, far = 0;
            for (uint32_t q = in | 1u << i; q; q &= q - 1) if (h[__builtin_ctz(q)].ptr - a > far) far = h[__builtin_ctz(q)].ptr - a;
            if (far < (uintptr_t)sd && far < 2048) { lo = a; in |= 1u << i; }
        }
        left &= ~in;
        for (uint32_t m = in; m; m &= m - 1) {
            int i = __builtin_ctz(m); uint32_t rel = (uint32_t)(h[i].ptr - lo);
            if (!vf[i].ok || vf[i].size != h[i].size || vf[i].type != h[i].type || vf[i].norm != h[i].norm || vf[i].rel != rel) {
                G.VertexAttribFormat((GLuint)i, h[i].size, h[i].type, h[i].norm, rel);
                vf[i].size = h[i].size; vf[i].type = h[i].type; vf[i].norm = h[i].norm; vf[i].rel = rel;
            }
            if (!vf[i].ok || vf[i].from != k) { G.VertexAttribBinding((GLuint)i, (GLuint)k); vf[i].from = (uint8_t)k; }
            vf[i].ok = 1;
            if (!hat[i].on) { G.EnableVertexAttribArray((GLuint)i); hat[i].on = 1; }
        }
        if (vb[k].buf != h[k].buf || vb[k].at != lo || vb[k].stride != sd) { G.BindVertexBuffer((GLuint)k, h[k].buf, (GLintptr)lo, sd); vb[k].buf = h[k].buf; vb[k].at = lo; vb[k].stride = sd; }
    }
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
    Hat set[16]; uint32_t on = 0;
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
        set[i] = h; on |= 1u << i;
    }
    attrs(set, on);
}
extern GLuint pgl_sampler[NIU];
/* ---- frames left out ----
 * The game counts time in frames, so a machine that cannot draw 60 a second
 * would play in slow motion. When the game is behind its clock the next frame
 * is played but not drawn: no draws, clears or swap; the state is followed as
 * always. A target that was not also drawn on in the last frame that was
 * drawn may be one made once and kept, so that one is drawn all the same.
 * OR2_DROP=0 turns it off; port_behind is set by the game's pacing. */
_Atomic int port_behind;                    /* hundredths of a frame */
unsigned pgl_left_out;
static int leave, leave_run; static unsigned drawn_last, drawn_now = 1;
static unsigned *drawn_on; static GLuint drawn_n;
int pgl_leave(int drawing)                  /* does this draw or clear go? */
{
    GLuint t = fb_drawn_on();
    if (t >= drawn_n) { GLuint m = t + 1024; drawn_on = realloc(drawn_on, m * sizeof *drawn_on); memset(drawn_on + drawn_n, 0, (m - drawn_n) * sizeof *drawn_on); drawn_n = m; }
    if (leave && drawn_on[t] && drawn_on[t] >= drawn_last) return 1;
    if (drawing) drawn_on[t] = drawn_now;
    return 0;
}
int pgl_leaving(void) { return leave; }
static void leave_frame(void)
{
    static int most = -1;
    if (most < 0) { const char *e = getenv("OR2_DROP"); most = e ? atoi(e) : pgl_es ? 1 : 0; }
    if (leave) pgl_left_out++; else drawn_last = drawn_now++;
    leave = most > 0 && leave_run < most && atomic_load(&port_behind) > 75;
    leave_run = leave ? leave_run + 1 : 0;
}
static int common_flush(int points)
{
    if (pgl_leave(1)) return 0;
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
unsigned pgl_draws, pgl_puts[2]; size_t pgl_put_bytes[2]; extern GLuint fb_draw;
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
/* OR2_GPUTEST=0,1,2,...: the race is drawn in each of these ways in turn, 30 frames at a
 * time, and the time of a frame printed for each: what does the GPU spend its time on?
 * 1 no pixels, 2 nothing blended, 4 nothing solid, 8 the simplest texture filter,
 * 16 no small targets */
static int gt_mode, gt_n, gt_list[16]; static unsigned gt_from;
static int gt_skip(void)
{
    static GLuint plain;
    if (gt_mode & 2 && CAP(C_BLEND)) return 1;
    if (gt_mode & 4 && !CAP(C_BLEND) && S.vp[2] > 1000) return 1;
    if (gt_mode & 16 && S.vp[2] < 1000) return 1;
    if (gt_mode & 1) { G.Enable(GL_SCISSOR_TEST); G.Scissor(0, 0, 1, 1); }
    if (gt_mode & 8) {
        if (!plain) { G.GenSamplers(1, &plain); G.SamplerParameteri(plain, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST); G.SamplerParameteri(plain, GL_TEXTURE_MAG_FILTER, GL_NEAREST); }
        for (GLuint u = 0; u < 8; u++) G.BindSampler(u, plain);
    }
    return 0;
}
static void gt_after(void)
{
    if (gt_mode & 1) { if (!CAP(C_SCISSOR)) G.Disable(GL_SCISSOR_TEST); G.Scissor((GLint)S.sc[0], (GLint)S.sc[1], (GLsizei)S.sc[2], (GLsizei)S.sc[3]); }
    if (gt_mode & 8) for (GLuint u = 0; u < 8; u++) G.BindSampler(u, 0);
}
static void gt_frame(void)
{
    static double sum[16]; static unsigned cnt[16], k; static double last; static int init;
    if (!init) { init = 1; const char *e = getenv("OR2_GPUTEST"); while (e && *e && gt_n < 16) { gt_list[gt_n++] = atoi(e); e = strchr(e, ','); if (e) e++; } gt_from = getenv("OR2_GPUTEST_FROM") ? (unsigned)atoi(getenv("OR2_GPUTEST_FROM")) : 2500; }
    if (!gt_n || frame_no < gt_from) return;
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); double now = t.tv_sec * 1e3 + t.tv_nsec * 1e-6;
    int i = (int)(k / 30 % (unsigned)gt_n);
    if (k % 30 >= 10) { sum[i] += now - last; cnt[i]++; }
    last = now; k++;
    gt_mode = gt_list[k / 30 % (unsigned)gt_n];
    if (k % (30u * (unsigned)gt_n) == 0) { fprintf(stderr, "[gputest]"); for (int j = 0; j < gt_n; j++) fprintf(stderr, " %d: %.1f ms", gt_list[j], sum[j] / cnt[j]); fputc('\n', stderr); }
}
static void raw(GLenum mode, int elements, int first, int count, GLenum type, size_t off)
{
    pgl_draws++;
    if (dbg_dump != -1 || dbg_skip || dbg_tex) if (dbg(count)) return;
    if (gt_mode && gt_skip()) return;
    static GLuint pq; int px = !pgl_es && dbg_dump >= 0 && (int)frame_no >= dbg_dump && (int)frame_no < dbg_dump + dbg_n;      /* the dump says how many pixels */
    if (px) { if (!pq) G.GenQueries(1, &pq); G.BeginQuery(GL_SAMPLES_PASSED, pq); }
    if (elements) G.DrawElements(mode, count, type, (const void *)off); else G.DrawArrays(mode, first, count);
    if (px) { GLuint v = 0; G.EndQuery(GL_SAMPLES_PASSED); G.GetQueryObjectuiv(pq, GL_QUERY_RESULT, &v); fprintf(stderr, "[px] %u %u\n", pgl_draws, v); }
    if (gt_mode) gt_after();
    if (st[0].left) stream_fence(0);
    if (st[1].left) stream_fence(1);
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
/* the same for corners in order, from one buffer that never changes */
static GLuint q_buf;
static int quad_fixed(int first, int count)
{
    if (first & 3 || first + count > 65536) return 0;
    if (!q_buf) {
        uint16_t *q = malloc(65536 / 4 * 12), *o = q;
        for (int i = 0; i < 65536; i += 4) { static const uint8_t k[6] = { 0, 1, 3, 1, 2, 3 }; for (int j = 0; j < 6; j++) *o++ = (uint16_t)(i + k[j]); }
        G.GenBuffers(1, &q_buf); buf_bind_element(q_buf);
        G.BufferData(GL_ELEMENT_ARRAY_BUFFER, 65536 / 4 * 12, q, GL_STATIC_DRAW);
        free(q);
    }
    buf_bind_element(q_buf);
    if (count >= 4) raw(GL_TRIANGLES, 1, 0, count / 4 * 6, GL_UNSIGNED_SHORT, (size_t)first / 4 * 12);
    return 1;
}
static GLenum host_mode(GLenum m) { return m == GL_QUAD_STRIP ? GL_TRIANGLE_STRIP : m == GL_POLYGON ? GL_TRIANGLE_FAN : m; }
/* ---- the 2D on a screen narrower than the game's ----
 * The game lays its HUD and menus out for 1280x768 and stretches that over
 * whatever it has: on a 4:3 screen everything is a quarter too tall. Each
 * piece is a strip of four corners in the game's own memory. It is drawn at
 * its true shape instead, as wide as before, and kept to the edge it is at:
 * the top, the bottom, or the middle. What lies on a panel goes with the
 * panel. A picture that covers the screen loses its sides. OR2_HUD_STRETCH=1
 * draws them the old way. */
static struct { float x0, x1, y0, y1; int8_t at; } hud[256]; static int hud_n; static unsigned hud_frame;
static int hud_fit(GLenum mode, int first, int count, Arr *kept)
{
    extern int or2_w, or2_h; static int off = -1;
    if (off < 0) off = getenv("OR2_HUD_STRETCH") != NULL;
    if (off || mode != GL_TRIANGLE_STRIP || count != 4 || !fb_draw || pgl_user_prog || CAP(C_DEPTH) || CAP(C_VP) || gen[0].on || !leg[0].on || leg[0].buf || !leg[0].ptr ||
        leg[0].type != GL_FLOAT || leg[0].size < 2 || (int)S.vp[2] != or2_w || (int)S.vp[3] != or2_h) return 0;
    float k = (float)or2_w / (float)or2_h / (1280.f / 768.f);
    if (k > .99f) return 0;
    const float *m = mat_mvp();
    if (m[3] || m[7] || m[11] || m[15] != 1 || m[1] || m[4] || !m[0] || !m[5]) return 0;      /* only flat, upright layouts */
    static float v[4][4]; float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < 4; i++) {
        const float *q = (const float *)(leg[0].ptr + (size_t)(first + i) * (size_t)(leg[0].stride ? leg[0].stride : esize(&leg[0])));
        v[i][0] = q[0]; v[i][1] = q[1]; v[i][2] = leg[0].size > 2 ? q[2] : 0; v[i][3] = leg[0].size > 3 ? q[3] : 1;
        if (v[i][3] != 1) return 0;
        float x = m[0] * q[0] + m[12], y = m[5] * q[1] + m[13];
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
    }
    if (hud_frame != frame_no) { hud_frame = frame_no; hud_n = 0; }
    if (x0 < -.98f && x1 > .98f && y0 < -.98f && y1 > .98f) {
        for (int i = 0; i < 4; i++) v[i][0] = ((m[0] * v[i][0] + m[12]) / k - m[12]) / m[0];
    } else {
        float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2; int at = cy > .4f ? 1 : cy < -.4f ? -1 : 0, found = 0;
        if (y0 < -.98f && y1 > .98f) return 0;                  /* from top to bottom: as it is */
        if (y1 > .98f || y0 < -.98f) at = y1 > .98f ? 1 : -1, found = 1;       /* it comes in from an edge */
        else for (int i = hud_n - 1; i >= 0 && !found; i--)     /* the panel it lies on: the last one drawn there */
            if (cx > hud[i].x0 && cx < hud[i].x1 && cy > hud[i].y0 && cy < hud[i].y1 && (hud[i].x1 - hud[i].x0) * (hud[i].y1 - hud[i].y0) > 1.5f * (x1 - x0) * (y1 - y0)) at = hud[i].at, found = 1;
        if (!found) for (int i = hud_n - 1; i >= 0; i--) {      /* the next of a column: a list, a frame's border */
            float gap = y0 > hud[i].y1 ? y0 - hud[i].y1 : hud[i].y0 > y1 ? hud[i].y0 - y1 : 0;
            if (fabsf(x0 - hud[i].x0) < .012f && fabsf(x1 - hud[i].x1) < .012f && gap < .06f) { at = hud[i].at; break; }
        }
        if (hud_n < 256) { hud[hud_n].x0 = x0; hud[hud_n].x1 = x1; hud[hud_n].y0 = y0; hud[hud_n].y1 = y1; hud[hud_n++].at = (int8_t)at; }
        for (int i = 0; i < 4; i++) v[i][1] = ((m[5] * v[i][1] + m[13]) * k + (float)at * (1 - k) - m[13]) / m[5];
    }
    *kept = leg[0];
    leg[0].size = 4; leg[0].stride = 16; leg[0].ptr = (const uint8_t *)v - (size_t)first * 16;
    return 1;
}
/* The 2D art is made for 800x480 and drawn pixel by pixel (GL_NEAREST). Below twice
 * that size some of its pixels come out twice as wide as others and thin lines get
 * lost, so blend them there. OR2_HUD_NEAREST=1 leaves the art as the game has it. */
static void hud_smooth(GLenum mode, int count)
{
    extern int or2_w, or2_h; static int off = -1;
    if (off < 0) off = getenv("OR2_HUD_NEAREST") != NULL;
    if (off || mode != GL_TRIANGLE_STRIP || count != 4 || or2_h >= 960 || or2_h == 480 || pgl_user_prog || CAP(C_DEPTH) || gen[0].on || !leg[0].on || leg[0].buf || !S.tex[0][TT_2D]) return;
    Tex *t = tex_get(S.tex[0][TT_2D], 0);
    if (t && !t->smooth && t->magf == GL_NEAREST && t->minf == GL_NEAREST && !t->depth_bits && t->w[0] != or2_w) tex_smooth(t);
}
static void draw_arrays(GLenum mode, GLint first, GLsizei count);
void PGL(glDrawArrays)(GLenum mode, GLint first, GLsizei count)
{
    hud_smooth(mode, count);
    Arr kept; int fit = hud_fit(mode, first, count, &kept);
    draw_arrays(mode, first, count);
    if (fit) leg[0] = kept;
}
static void draw_arrays(GLenum mode, GLint first, GLsizei count)
{
    if (count <= 0 || !common_flush(mode == GL_POINTS)) return;
    arrays_flush(first, first + count - 1);
    if (mode == GL_QUADS && quad_fixed(first, count)) return;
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
    Hat give[16];
    for (int i = 0; i < 16; i++) {
        if (set >> i & 1) { give[i] = (Hat){ 1, 0, 4, GL_FLOAT, (int)stride, at + o, st[0].b }; o += 16; }
        else if (pgl_prog_attribs >> i & 1) h_current(i);
        else { Hat off = {0}; h_attr(i, &off); }
    }
    attrs(give, set);
    if (im_mode == GL_QUADS && quad_fixed(0, im_n)) return;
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
static GLuint q_next = 1; static int q_left;
void PGL(glGenQueries)(GLsizei n, GLuint *o) { while (n-- > 0) { GLuint i = q_next < QN ? q_next++ : QN - 1; if (!qs[i].q[0]) G.GenQueries(4, qs[i].q); *o++ = i; } }
void PGL(glDeleteQueries)(GLsizei n, const GLuint *o) { (void)n; (void)o; }
void PGL(glBeginQuery)(GLenum t, GLuint i)
{
    if (i >= QN) return;
    if ((q_left = pgl_leaving())) return;           /* the last answer stands */
    if (!qs[i].q[0]) G.GenQueries(4, qs[i].q);
    G.BeginQuery(pgl_es ? GL_ANY_SAMPLES_PASSED : t, qs[i].q[qs[i].n++ & 3]); GLCHK("glBeginQuery");
}
void PGL(glEndQuery)(GLenum t) { if (!q_left) G.EndQuery(pgl_es ? GL_ANY_SAMPLES_PASSED : t); }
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
    const int small = pgl_has_storage ? 4 : 1;      /* guarded by fences, a few frames' worth is enough */
    stream_make(0, VSIZE / small); stream_make(1, ISIZE / small);
    if (!pgl_es) G.Enable(GL_PROGRAM_POINT_SIZE);
}
/* OR2_PASS=frame: the GPU's time for each stretch between framebuffer changes, averaged over 60 frames */
static struct { GLuint q[64], fb[64]; unsigned draws[64]; int n, open; double ms[64]; int frames, on, from; } pt = { .on = -1 };
void pass_end(void) { if (pt.open) { G.EndQuery(GL_TIME_ELAPSED); pt.open = 0; } }
void pass_mark(GLuint fb)
{
    if (pt.on < 0) { const char *e = getenv("OR2_PASS"); pt.from = e ? atoi(e) : 0; pt.on = pt.from != 0; if (pt.on) G.GenQueries(64, pt.q); }
    if (!pt.on || (int)frame_no < pt.from || pt.frames >= 60 || pt.n >= 64) return;
    pass_end(); pt.open = 1;
    pt.fb[pt.n] = fb; pt.draws[pt.n] = pgl_draws;
    G.BeginQuery(GL_TIME_ELAPSED, pt.q[pt.n++]);
}
static void pass_frame(void)
{
    if (pt.on <= 0 || !pt.n) return;
    pass_end();
    for (int i = 0; i < pt.n; i++) { GLuint ns = 0; G.GetQueryObjectuiv(pt.q[i], GL_QUERY_RESULT, &ns); if (ns < 60000000) pt.ms[i] += ns * 1e-6; }      /* Mali now and then says seconds */
    if (++pt.frames == 60) {
        double all = 0;
        for (int i = 0; i < pt.n; i++) { all += pt.ms[i] / 60; fprintf(stderr, "[pass] %2d fb%-5u %4u draws %.3f ms\n", i, pt.fb[i], (i + 1 < pt.n ? pt.draws[i + 1] : pgl_draws) - pt.draws[i], pt.ms[i] / 60); }
        fprintf(stderr, "[pass] all %.3f ms\n", all);
    }
    pt.n = 0;
}
/* a build made with --profile-make writes its counts once: OR2_PROFILE=frame:file */
extern int __llvm_profile_write_file(void) __attribute__((weak));
extern void __llvm_profile_set_filename(const char *) __attribute__((weak));
static void profile_frame(void)
{
    static const char *e; static int k; if (!k) { k = 1; e = getenv("OR2_PROFILE"); }
    if (!e || (int)frame_no != atoi(e)) return;
#ifdef __ANDROID__
    if (!__llvm_profile_write_file || !strchr(e, ':')) return;
    __llvm_profile_set_filename(strchr(e, ':') + 1);
    fprintf(stderr, "[profile] written: %d\n", __llvm_profile_write_file());
#endif
}
/* what the GPU holds, for port_tour.h; asked for from the game's thread */
_Atomic int pgl_mem_ask;
#ifdef __ANDROID__
#include <malloc.h>
/* OR2_HEAPMAP=1: what the heap's blocks are, by size, with the start of one of each */
#include <dlfcn.h>
static struct { size_t size; unsigned n; uintptr_t at; } hm[4096];
static void hm_block(uintptr_t at, size_t size, void *arg)
{
    (void)arg;
    for (unsigned i = (unsigned)(size / 16 * 2654435761u) >> 20, k = 0; k < 4096; i = (i + 1) & 4095, k++) {
        if (hm[i].n && hm[i].size != size) continue;
        hm[i].size = size; hm[i].n++; hm[i].at = at; return;
    }
}
static void heap_map(void)
{
    int (*each)(uintptr_t, size_t, void (*)(uintptr_t, size_t, void *), void *) = (int (*)(uintptr_t, size_t, void (*)(uintptr_t, size_t, void *), void *))dlsym(RTLD_DEFAULT, "malloc_iterate");
    void (*stop)(void) = (void (*)(void))dlsym(RTLD_DEFAULT, "malloc_disable"), (*go)(void) = (void (*)(void))dlsym(RTLD_DEFAULT, "malloc_enable");
    if (!each || !stop || !go) { fprintf(stderr, "[heap] no malloc_iterate here\n"); return; }
    static uintptr_t from[4096], to[4096]; int n = 0; char l[512]; unsigned long a, b;
    FILE *f = fopen("/proc/self/maps", "r"); if (!f) return;
    while (n < 4096 && fgets(l, sizeof l, f)) if (strstr(l, "[anon:libc_malloc]") && sscanf(l, "%lx-%lx", &a, &b) == 2) { from[n] = a; to[n++] = b; }
    fclose(f); memset(hm, 0, sizeof hm);
    stop(); for (int i = 0; i < n; i++) each(from[i], to[i] - from[i], hm_block, NULL); go();
    size_t all = 0; for (int i = 0; i < 4096; i++) all += hm[i].size * hm[i].n;
    fprintf(stderr, "[heap] %d areas, %.1f MB in blocks\n", n, (double)all / 1048576.);
    for (int k = 0; k < 24; k++) {
        int m = 0; for (int i = 1; i < 4096; i++) if (hm[i].size * hm[i].n > hm[m].size * hm[m].n) m = i;
        if (!hm[m].n) break;
        fprintf(stderr, "[heap] %7.2f MB: %6u of %8zu at %lx:", (double)(hm[m].size * hm[m].n) / 1048576., hm[m].n, hm[m].size, (unsigned long)hm[m].at);
        for (int i = 0; i < 8 && hm[m].size >= 32; i++) fprintf(stderr, " %08x", ((const uint32_t *)hm[m].at)[i]);
        fputc('\n', stderr); hm[m].n = 0;
    }
}
void heap_note(const char *when)
{
    struct mallinfo m = mallinfo(); fprintf(stderr, "[mem] heap %s: %.1f MB in use, %.1f MB held\n", when, (double)(size_t)m.uordblks / 1048576., (double)(size_t)m.hblkhd / 1048576.);
    if (getenv("OR2_HEAPMAP")) heap_map();
}
#else
void heap_note(const char *when) { (void)when; }
#endif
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
    /* Mali notes something for every place that indices are drawn from, and lets go of
     * the notes only with the buffer, not while it stays mapped: 80 MB in ten minutes. */
    if (pgl_es && frame_no % 64 == 63 && st[1].map) stream_make(1, st[1].size);
    static int at = -1; if (at < 0) at = getenv("OR2_MEMAT") ? atoi(getenv("OR2_MEMAT")) : 0;     /* a report at that frame */
    if (atomic_exchange(&pgl_mem_ask, 0) || (at && (int)frame_no == at)) { mem_report(); heap_note("now"); }
    pass_frame(); gt_frame(); fb_frame(); leave_frame();
    profile_frame();
    static int on = -1; static unsigned n;
    frame_no++;
    static int some = -1;           /* OR2_TOUR_DRAW=N: draw one frame in N, the others only choose their programs */
    if (some < 0) some = getenv("OR2_TOUR_DRAW") ? atoi(getenv("OR2_TOUR_DRAW")) : 0;
    static unsigned until; if (!until) until = getenv("OR2_TOUR_UNTIL") ? (unsigned)atoi(getenv("OR2_TOUR_UNTIL")) : ~0u;
    { extern int pgl_skip; pgl_skip = some > 1 && frame_no % (unsigned)some && frame_no < until; }
    if (dbg_dump >= 0 && dbg_dump == (int)frame_no) fprintf(stderr, "[draw] frame %u\n", frame_no);
    if (on < 0) on = getenv("OR2_GLSTAT") != NULL;
    if (on && ++n % 60 == 0) fprintf(stderr, "[pgl] a frame: %u draws, %u vertex pieces (%zu KB), %u index pieces (%zu KB)\n", pgl_draws / 60, pgl_puts[0] / 60, pgl_put_bytes[0] / 61440, pgl_puts[1] / 60, pgl_put_bytes[1] / 61440);
    if (n % 60 == 0) pgl_draws = pgl_puts[0] = pgl_puts[1] = 0, pgl_put_bytes[0] = pgl_put_bytes[1] = 0;
}
