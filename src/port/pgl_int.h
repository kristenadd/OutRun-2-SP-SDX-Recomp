/* pgl_int.h - shared by the pgl_*.c files (see include/pgl.h). */
#ifndef OR2_PGL_INT_H
#define OR2_PGL_INT_H
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pgl.h"

#define PGL(n) p##n
#define PGL_ALIAS(a, b)             /* a table for make_pgl_header.py */

/* ---- the host driver ---- */
#define PGL_HOST(X) \
 X(ActiveTexture) X(AttachShader) X(BeginQuery) X(BindAttribLocation) X(BindBuffer) X(BindFramebuffer) \
 X(BindRenderbuffer) X(BindSampler) X(BindTexture) X(BindVertexArray) X(BlendColor) X(BlendEquationSeparate) \
 X(BlendFuncSeparate) X(BlitFramebuffer) X(BufferData) X(BufferSubData) X(CheckFramebufferStatus) X(Clear) \
 X(ClearColor) X(ClearStencil) X(ColorMask) X(CompileShader) X(CompressedTexImage2D) X(CompressedTexSubImage2D) \
 X(CopyTexSubImage2D) X(CreateProgram) X(CreateShader) X(CullFace) X(DeleteBuffers) X(DeleteFramebuffers) \
 X(DeleteProgram) X(DeleteQueries) X(DeleteRenderbuffers) X(DeleteSamplers) X(DeleteShader) X(DeleteTextures) \
 X(DepthFunc) X(DepthMask) X(DetachShader) X(Disable) X(DisableVertexAttribArray) X(DrawArrays) X(DrawBuffers) \
 X(DrawElements) X(Enable) X(EnableVertexAttribArray) X(EndQuery) X(Finish) X(Flush) X(FramebufferRenderbuffer) \
 X(FramebufferTexture2D) X(FrontFace) X(GenBuffers) X(GenFramebuffers) X(GenQueries) X(GenRenderbuffers) \
 X(GenSamplers) X(GenTextures) X(GenVertexArrays) X(GenerateMipmap) X(GetActiveUniform) X(GetError) \
 X(GetFloatv) X(GetIntegerv) X(GetProgramInfoLog) X(GetProgramiv) X(GetQueryObjectuiv) X(GetShaderInfoLog) \
 X(GetShaderiv) X(GetString) X(GetStringi) X(GetUniformLocation) X(GetAttribLocation) X(GetUniformfv) X(GetUniformiv) X(LineWidth) \
 X(LinkProgram) X(MapBufferRange) X(PixelStorei) X(PolygonOffset) X(ReadBuffer) X(ReadPixels) \
 X(RenderbufferStorage) X(SamplerParameteri) X(Scissor) X(ShaderSource) X(StencilFuncSeparate) \
 X(StencilMaskSeparate) X(StencilOpSeparate) X(TexImage2D) X(TexParameterf) X(TexParameterfv) X(TexParameteri) \
 X(TexSubImage2D) X(Uniform1f) X(Uniform1fv) X(Uniform1i) X(Uniform2f) X(Uniform2fv) X(Uniform2i) X(Uniform3f) \
 X(Uniform4f) X(Uniform4fv) X(UniformMatrix3fv) X(UniformMatrix4fv) X(UnmapBuffer) X(UseProgram) \
 X(ValidateProgram) X(VertexAttrib4fv) X(VertexAttribPointer) X(Viewport)
/* present on one of the two only, or optional */
#define PGL_HOST_OPT(X) \
 X(BindFragDataLocation) X(ClearDepth) X(ClearDepthf) X(DepthRange) X(DepthRangef) X(DrawBuffer) X(GetTexImage) \
 X(LogicOp) X(PolygonMode) X(PointSize) X(InvalidateFramebuffer) X(GetProgramBinary) X(ProgramBinary) \
 X(ProgramParameteri) X(MapBuffer) X(TexStorage2D) X(BufferStorageEXT) X(FenceSync) X(ClientWaitSync) X(DeleteSync) \
 X(BindVertexBuffer) X(VertexAttribFormat) X(VertexAttribBinding)

/* GL_EXT_buffer_storage, which neither platform's header declares here */
#ifndef GL_MAP_PERSISTENT_BIT_EXT
#define GL_MAP_PERSISTENT_BIT_EXT 0x0040
#define GL_MAP_COHERENT_BIT_EXT 0x0080
#endif
void glBufferStorageEXT(GLenum, GLsizeiptr, const void *, GLbitfield);

struct PglHost {
#define X(n) __typeof__(gl##n) *n;
    PGL_HOST(X) PGL_HOST_OPT(X)
#undef X
};
extern struct PglHost G;
extern int pgl_es, pgl_check, pgl_has_border, pgl_has_astc, pgl_has_storage;    /* pgl_es: 0, or 300, 310, 320 */
void pgl_err(const char *where);
/* pgl_queue.c */
int pgl_queue_on(void);
void pgl_queue_swap(void *window);
/* with OR2_GLCHECK: a GL call from the game's thread while the queue has the GL */
int glq_wrong_thread(void);
#define THREADCHK(w) do { if (pgl_check && glq_wrong_thread()) pgl_thread_err(w, __builtin_return_address(0)); } while (0)
void pgl_thread_err(const char *what, void *from);
#define GLCHK(w) do { if (pgl_check) pgl_err(w); } while (0)

/* names of textures and buffers: one counter, also used by the game thread */
#include <stdatomic.h>
extern _Atomic uint32_t pgl_names;
static inline void pgl_name_used(uint32_t n) { uint32_t v = atomic_load(&pgl_names); while (n >= v && !atomic_compare_exchange_weak(&pgl_names, &v, n + 1)) { } }

/* ---- textures ---- */
enum { TT_2D, TT_CUBE, TT_3D, TT_N };
enum { FC_RGBA, FC_RGB, FC_A, FC_L, FC_LA, FC_I, FC_R, FC_RG, FC_DEPTH };
typedef struct Tex {
    GLuint name, real;
    int tt;                       /* -1 until first bound */
    int w[15], h[15];             /* level sizes (cube: face +X) */
    GLenum ifmt, hifmt;           /* as asked for, as stored */
    int cls, compressed, immutable, swizzled;
    const void *astc[6];          /* its entries in the texture pack, one for each side of a cube */
    int depth_bits, stencil_bits;
    GLint minf, magf, smooth, wrap[3], genmip, base, maxl, cmpmode, cmpfunc;
    float aniso, border[4], lodbias;
    struct Tex *next;             /* among the strays */
} Tex;
Tex *tex_get(GLuint name, int create);
Tex *tex_default(int tt);
void tex_bind_host(int unit, Tex *t);       /* host binding, cached */
void tex_forget(GLuint real);
void tex_smooth(Tex *t);                    /* a sprite sheet on unit 0: no longer pixel by pixel */
void pgl_tex_mem(size_t bytes[3], unsigned count[3]);  /* compressed, not, drawn to */
int tex_target(GLenum t);                   /* TT_* of a target or cube face, -1 */
extern const GLenum pgl_tt_enum[TT_N];

/* ---- buffers ---- */
typedef struct Buf { GLuint name, real; GLsizeiptr size; GLenum usage; uint8_t *shadow; void *map; } Buf;
Buf *buf_get(GLuint name, int create);
void buf_bind_array(GLuint real);
void buf_bind_element(GLuint real);
/* room in a streaming buffer: returns the byte offset */
size_t stream_put(int element, const void *data, size_t n, size_t align);

/* ---- state ---- */
enum {
    C_ALPHA_TEST, C_BLEND, C_CULL, C_DEPTH, C_STENCIL, C_SCISSOR, C_FOG, C_LIGHTING, C_COLOR_MATERIAL, C_NORMALIZE,
    C_RESCALE, C_VP, C_FP, C_COLOR_SUM, C_POLYOFF_FILL, C_POLYOFF_LINE, C_LINE_SMOOTH, C_POLY_SMOOTH, C_DITHER,
    C_SRGB, C_MULTISAMPLE, C_LOGICOP, C_VP_TWOSIDE, C_VP_PSIZE, C_POINT_SPRITE, C_A2C, C_DEPTH_CLAMP, C_POINT_SMOOTH,
    C_LIGHT0, C_CLIP0 = C_LIGHT0 + 8, C_N = C_CLIP0 + 6
};
#define NTU 8      /* fixed-function texture units, coordinate sets */
#define NIU 16     /* image units */
enum { TE_2D = 1, TE_CUBE = 2, TE_3D = 4, TE_GENS = 8, TE_GENT = 16, TE_GENR = 32, TE_GENQ = 64 };
typedef struct {
    int mode, comb_rgb, comb_a, src[6], op[6];
    float scale_rgb, scale_a, color[4];
} TexEnv;
typedef struct { float amb[4], dif[4], spec[4], pos[4], dir[3], exp, cutoff, att[3]; } Light;
typedef struct { float amb[4], dif[4], spec[4], emi[4], shin; } Material;
typedef struct { GLenum func; GLint ref; GLuint mask, wmask; GLenum fail, zfail, zpass; } Stencil;
typedef struct {
    uint64_t caps;
    float vp[4]; int sc[4];
    GLenum bsrc, bdst, bsrca, bdsta, beq, beqa; float bcol[4];
    uint8_t cmask[4], zmask; GLenum zfunc; double znear, zfar;
    GLenum cullface, front, polymode, logicop; float pof, pou, linew;
    Stencil st[2]; int st_face;
    float ccol[4]; double cdepth; int cstencil;
    GLenum afunc; float aref;
    int fogmode, fogsrc; float fogden, fogstart, fogend, fogcol[4];
    int shade, cm_face, cm_mode;
    float lm_amb[4]; int lm_local, lm_two, lm_sep;
    Light li[8]; Material mat[2];
    float psize, pmin, pmax, pfade, patt[3];
    int unit;                                     /* active */
    uint8_t te_on[NIU]; TexEnv te[NTU];
    int tg_mode[NTU][4]; float tg_obj[NTU][4][4], tg_eye[NTU][4][4];
    GLuint tex[NIU][TT_N];
    GLuint vprog, fprog;
    float cur[16][4];
    int mmode;
    GLenum hints[4];
} State;
extern State S;
#define CAP(c) ((S.caps >> (c)) & 1)
extern unsigned pgl_light_gen, pgl_mat_gen;

/* ---- matrices ---- */
enum { M_MV, M_PROJ, M_TEX0, M_N = M_TEX0 + NTU };
float *mat_top(int m);
extern const float pgl_identity[16];
void mat_mul4(const float *a, const float *b, float *o);
int mat_inv4(const float *m, float *o);
const float *mat_mvp(void);

/* ---- programs ---- */
extern GLuint pgl_user_prog;                       /* glUseProgram */
int prog_flush(int points);                        /* pick, link and load the program for a draw: 0 = cannot */
extern uint32_t pgl_prog_units;                    /* image units it samples */
extern uint8_t pgl_prog_tt[NIU];                   /* and with which target */
extern uint32_t pgl_prog_attribs;                  /* attributes it reads */
void prog_use_host(GLuint real);
void prog_init(void);
unsigned pgl_prog_count(void);
void pgl_prog_report(void);
int prog_get(GLenum p, double *v);

/* ---- framebuffers and draws ---- */
void heap_note(const char *when); void fb_flush(void); GLuint fb_drawn_on(void); int pgl_leave(int drawing); int pgl_leaving(void); void fb_cleared(int depth); void fb_frame(void);
void draw_init(void);
void raster_flush(void);
void pack_flush(void);
#endif
