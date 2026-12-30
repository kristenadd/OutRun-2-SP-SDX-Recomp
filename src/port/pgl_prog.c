/* pgl_prog.c - every program a draw can use, as one GLSL program: the game's ARB
 * assembly (translated by arbprog.c), fixed-function vertices and fragments
 * (generated from the state), and the runtime's own GLSL 1.20/3.30 shaders. All
 * of them are written in GLSL 1.20's compatibility names and go through conv(),
 * which rewrites them for GL 4.1 core or GLES 3. */
#include <ctype.h>
#include <stdarg.h>
#include "pgl_int.h"
#include "arbinfo.h"

typedef struct { char *p; size_t n, cap; } Str;
static void put(Str *s, const char *f, ...)
{
    va_list a;
    for (;;) {
        size_t room = s->cap - s->n;
        va_start(a, f);
        int k = vsnprintf(s->p ? s->p + s->n : NULL, s->p ? room : 0, f, a);
        va_end(a);
        if (s->p && (size_t)k < room) { s->n += (size_t)k; return; }
        s->cap = (s->cap + (size_t)k + 64) * 2;
        s->p = realloc(s->p, s->cap);
    }
}
static void putn(Str *s, const char *t, size_t n)
{
    if (s->n + n + 1 > s->cap) { s->cap = (s->cap + n + 64) * 2; s->p = realloc(s->p, s->cap); }
    memcpy(s->p + s->n, t, n); s->n += n; s->p[s->n] = 0;
}

/* varyings */
enum { V_C0 = 1, V_C1 = 2, V_B0 = 4, V_B1 = 8, V_FOG = 16, V_T0 = 256 };
static const char *vname(int bit) { static const char *n[] = { "pv_c0", "pv_c1", "pv_b0", "pv_b1", "pv_fog", 0, 0, 0,
    "pv_t0", "pv_t1", "pv_t2", "pv_t3", "pv_t4", "pv_t5", "pv_t6", "pv_t7" }; return n[bit]; }

typedef struct { int n, rel; uint16_t idx[256]; int16_t map[1024]; } Regs;
typedef struct { char *body; uint32_t attribs, vary, outs; Regs env, loc; } Conv;

static int ident(int c) { return isalnum(c) || c == '_'; }
/* registers used: constant subscripts are packed, a relative one keeps the array whole */
static void regs_scan(const char *s, const char *name, int hi, Regs *r)
{
    size_t L = strlen(name);
    memset(r->map, -1, sizeof r->map);
    r->n = r->rel = 0;
    if (hi < 0) return;
    static uint8_t used[1024];
    memset(used, 0, sizeof used);
    for (const char *p = s; (p = strstr(p, name)); p += L) {
        if (p > s && ident((unsigned char)p[-1])) continue;
        const char *ls = p;
        while (ls > s && ls[-1] != '\n') ls--;
        if (!strncmp(ls, "uniform", 7)) continue;
        if (p[L] != '[') { r->rel = 1; continue; }
        char *e; long i = strtol(p + L + 1, &e, 10);
        if (e == p + L + 1 || *e != ']') r->rel = 1; else if (i >= 0 && i < 1024) used[i] = 1;
    }
    for (int i = 0; i <= hi && i < 1024 && r->n < 256; i++) if (r->rel || used[i]) { r->idx[r->n] = (uint16_t)i; r->map[i] = (int16_t)r->n++; }
}
static const char *skip_decl(const char *p) { const char *e = strchr(p, ';'); return e ? e + 1 : p + strlen(p); }
static int decl_has(const char *p, const char *a) { const char *e = strchr(p, ';'), *q = strstr(p, a); return q && e && q < e; }
static void conv(int fs, const char *s, int env_hi, int loc_hi, Conv *c)
{
    static const struct { const char *a, *b; } same[] = {
        { "texture2D", "texture" }, { "texture3D", "texture" }, { "textureCube", "texture" }, { "texture2DProj", "textureProj" },
        { "texture3DProj", "textureProj" }, { "texture2DLod", "textureLod" }, { "textureCubeLod", "textureLod" },
        { "shadow2D", "pm_shadow" }, { "shadow2DProj", "pm_shadowp" }, { "gl_ModelViewProjectionMatrix", "pu_mvp" },
        { "gl_ModelViewMatrix", "pu_mv" }, { "gl_ProjectionMatrix", "pu_pr" }, { "gl_NormalMatrix", "pu_nm" },
        { "gl_TextureMatrix", "pu_tm" }, { "ftransform", "pm_ftransform" },
    };
    static const struct { const char *a, *b; int at; } attr[] = {
        { "gl_Vertex", "pa_0", 0 }, { "gl_Normal", "pa_2.xyz", 2 }, { "gl_Color", "pa_3", 3 }, { "gl_SecondaryColor", "pa_4", 4 }, { "gl_FogCoord", "pa_5.x", 5 },
    };
    static const struct { const char *a, *b; int v; } vary[] = {
        { "gl_FrontColor", "pv_c0", V_C0 }, { "gl_FrontSecondaryColor", "pv_c1", V_C1 }, { "gl_BackColor", "pv_b0", V_B0 },
        { "gl_BackSecondaryColor", "pv_b1", V_B1 }, { "gl_FogFragCoord", "pv_fog", V_FOG },
    };
    Str o = {0};
    memset(c, 0, sizeof *c);
    regs_scan(s, fs ? "f_env" : "v_env", env_hi, &c->env);
    regs_scan(s, fs ? "f_loc" : "v_loc", loc_hi, &c->loc);
    int bol = 1;
    for (const char *p = s; *p; ) {
        if (*p == '#' && bol) {
            if (!strncmp(p, "#version", 8) || !strncmp(p, "#extension", 10)) { while (*p && *p != '\n') p++; continue; }
        }
        if (p[0] == '/' && p[1] == '/') { while (*p && *p != '\n') p++; continue; }
        if (p[0] == '/' && p[1] == '*') { const char *e = strstr(p + 2, "*/"); p = e ? e + 2 : p + strlen(p); putn(&o, " ", 1); continue; }
        if (*p == '\n') bol = 1; else if (!isspace((unsigned char)*p)) bol = 0;
        if (!isalpha((unsigned char)*p) && *p != '_') {
            if (isdigit((unsigned char)*p) || *p == '.') {      /* numbers whole: 1e5 is no name */
                const char *q = p;
                while (ident((unsigned char)*q) || *q == '.' || ((*q == '+' || *q == '-') && (q[-1] == 'e' || q[-1] == 'E') && q[1] && isdigit((unsigned char)q[1]))) q++;
                putn(&o, p, (size_t)(q - p)); p = q; continue;
            }
            putn(&o, p++, 1); continue;
        }
        const char *q = p;
        while (ident((unsigned char)*q)) q++;
        size_t L = (size_t)(q - p);
        char id[80];
        if (L >= sizeof id) { putn(&o, p, L); p = q; continue; }
        memcpy(id, p, L); id[L] = 0;
        int done = 0;
        for (size_t i = 0; i < sizeof same / sizeof *same && !done; i++) if (!strcmp(id, same[i].a)) { put(&o, "%s", same[i].b); done = 1; }
        if (!done && !fs) for (size_t i = 0; i < sizeof attr / sizeof *attr && !done; i++)
            if (!strcmp(id, attr[i].a)) { put(&o, "%s", attr[i].b); c->attribs |= 1u << attr[i].at; done = 1; }
        for (size_t i = 0; i < sizeof vary / sizeof *vary && !done; i++)
            if (!strcmp(id, vary[i].a)) { put(&o, "%s", vary[i].b); c->vary |= (uint32_t)vary[i].v; done = 1; }
        if (!strcmp(id, "ftransform")) c->attribs |= 1;
        if (done) { p = q; continue; }
        int k = -1, regs = 0;
        if (fs && !strcmp(id, "gl_Color")) { put(&o, "pi_c0"); c->vary |= V_C0; }
        else if (fs && !strcmp(id, "gl_SecondaryColor")) { put(&o, "pi_c1"); c->vary |= V_C1; }
        else if (!fs && sscanf(id, "gl_MultiTexCoord%d", &k) == 1 && k < 8) { put(&o, "pa_%d", 8 + k); c->attribs |= 1u << (8 + k); }
        else if (!fs && sscanf(id, "va_%d", &k) == 1 && k < 16) { put(&o, "pa_%d", k); c->attribs |= 1u << k; }
        else if (!strcmp(id, "gl_TexCoord") && *q == '[' && isdigit((unsigned char)q[1]) && q[2] == ']') { k = q[1] - '0'; put(&o, "pv_t%d", k); c->vary |= (uint32_t)V_T0 << k; q += 3; }
        else if (!strcmp(id, "gl_FragColor")) { put(&o, "po_c0"); c->outs |= 1; }
        else if (!strcmp(id, "gl_FragData") && *q == '[') { k = q[1] - '0'; put(&o, "po_c%d", k); c->outs |= 1u << k; q += 3; }
        else if (!strcmp(id, "gl_Fog") && *q == '.') {
            const char *f = q + 1, *e = f;
            while (ident((unsigned char)*e)) e++;
            put(&o, !strncmp(f, "color", 5) ? "pu_fogc" : !strncmp(f, "density", 7) ? "pu_fogp.x" : !strncmp(f, "start", 5) ? "pu_fogp.y" : !strncmp(f, "end", 3) ? "pu_fogp.z" : "pu_fogp.w");
            q = e;
        }
        else if (!strcmp(id, "attribute")) { if (decl_has(p, " va_")) q = skip_decl(p); else put(&o, "in"); }
        else if (!strcmp(id, "varying")) put(&o, fs ? "in" : "out");
        else if (!strcmp(id, "uniform") && (decl_has(p, " v_env[") || decl_has(p, " v_loc[") || decl_has(p, " f_env[") || decl_has(p, " f_loc["))) q = skip_decl(p);
        else if ((regs = !strcmp(id, fs ? "f_env" : "v_env") ? 1 : !strcmp(id, fs ? "f_loc" : "v_loc") ? 2 : 0)) {
            Regs *r = regs == 1 ? &c->env : &c->loc;
            char *e; long i = *q == '[' ? strtol(q + 1, &e, 10) : -1;
            putn(&o, id, L);
            if (!r->rel && i >= 0 && i < 1024 && r->map[i] >= 0) { put(&o, "[%d]", r->map[i]); q = e + 1; }
        }
        else putn(&o, id, L);
        p = q;
    }
    c->body = o.p ? o.p : strdup("");
}

/* ------------------------------------------------------------ assembling */
#define ES_PREC "precision highp float;\nprecision highp int;\nprecision highp sampler2D;\nprecision highp sampler3D;\n" \
    "precision highp samplerCube;\nprecision highp sampler2DShadow;\n"
static const char *head(void)
{
    return pgl_es ? pgl_es >= 320 ? "#version 320 es\n" ES_PREC : pgl_es >= 310 ? "#version 310 es\n" ES_PREC : "#version 300 es\n" ES_PREC
                  : "#version 410 core\n";
}
static const char *const uni =
    "uniform highp mat4 pu_mvp, pu_mv, pu_pr;\nuniform highp mat3 pu_nm;\nuniform highp mat4 pu_tm[8];\nuniform highp vec4 pu_fogp, pu_fogc;\n";
/* user: a shader of the runtime's own, which has a main of its own and stays as it is */
static char *vs_text(const Conv *c, uint32_t need, int user, int points, int flat)
{
    Str o = {0};
    put(&o, "%s%s", head(), uni);
    for (int i = 0; i < 16; i++) if (c->attribs >> i & 1) put(&o, "in vec4 pa_%d;\n", i);
    if (!user || (c->attribs & 1 && strstr(c->body, "pm_ftransform"))) {
        if (!(c->attribs & 1)) put(&o, "in vec4 pa_0;\n");
        put(&o, "vec4 pm_ftransform() { return pu_mvp * pa_0; }\n");
    }
    for (int i = 0; i < 16; i++) {
        if (!((c->vary | need) >> i & 1) || !vname(i)) continue;
        put(&o, "%s%s%s %s;\n", flat && i < 4 && (need >> i & 1) ? "flat " : "", need >> i & 1 ? "out" : "", i == 4 ? " float" : " vec4", vname(i));
    }
    if (c->env.n) put(&o, "uniform vec4 v_env[%d];\n", c->env.n);
    if (c->loc.n) put(&o, "uniform vec4 v_loc[%d];\n", c->loc.n);
    if (user) { put(&o, "%s", c->body); return o.p; }
    put(&o, "invariant gl_Position;\nuniform vec2 pu_jit;\nuniform float pu_pt;\n#define main pm_main\n%s\n#undef main\nvoid main() {\n", c->body);
    for (int i = 0; i < 16; i++) if (vname(i) && (need >> i & 1) && !(c->vary >> i & 1)) put(&o, "  %s = %s;\n", vname(i), i == 4 ? "0.0" : "vec4(0.0, 0.0, 0.0, 1.0)");
    put(&o, "  pm_main();\n  gl_Position.xy += pu_jit * gl_Position.w;\n");
    for (int i = 0; i < 4; i++) if (need >> i & 1) put(&o, "  %s = clamp(%s, 0.0, 1.0);\n", vname(i), vname(i));
    if (points == 1) put(&o, "  gl_PointSize = pu_pt;\n");
    put(&o, "}\n");
    return o.p;
}
static char *fs_text(const Conv *c, int user, GLenum alpha, int twoside, int flat)
{
    Str o = {0};
    uint32_t in = c->vary;
    /* ES: colours are worked out in 16 bits, a tenth faster on the cabinet's Mali; coordinates
     * stay at 32. OR2_HALF=0 is all in 32, 1 leaves the samplers at 32. */
    static int want = -1; if (want < 0) want = getenv("OR2_HALF") ? atoi(getenv("OR2_HALF")) : 2;
    const int half = pgl_es ? want : 0;
    put(&o, "%s", head());
    if (half && !user) put(&o, "precision mediump float;\n%s", half > 1 ? "precision mediump sampler2D;\nprecision mediump samplerCube;\n" : "");
    put(&o, "%s", uni);
    if (twoside) in |= (in & 3) << 2;
    for (int i = 0; i < 16; i++) if ((in >> i & 1) && vname(i)) put(&o, "%sin %s%s %s;\n", flat && i < 4 ? "flat " : "", i < 4 ? "" : "highp ", i == 4 ? "float" : "vec4", vname(i));
    put(&o, twoside ? "#define pi_c0 (gl_FrontFacing ? pv_c0 : pv_b0)\n#define pi_c1 (gl_FrontFacing ? pv_c1 : pv_b1)\n" : "#define pi_c0 pv_c0\n#define pi_c1 pv_c1\n");
    for (int i = 0; i < 4; i++) if (c->outs >> i & 1) put(&o, "layout(location = %d) out vec4 po_c%d;\n", i, i);
    if (strstr(c->body, "pm_shadow"))
        put(&o, "vec4 pm_shadow(sampler2DShadow s, vec3 c) { return vec4(texture(s, c)); }\nvec4 pm_shadowp(sampler2DShadow s, vec4 c) { return vec4(textureProj(s, c)); }\n");
    if (c->env.n) put(&o, "uniform vec4 f_env[%d];\n", c->env.n);
    if (c->loc.n) put(&o, "uniform vec4 f_loc[%d];\n", c->loc.n);
    if (user) { put(&o, "%s", c->body); return o.p; }
    put(&o, "uniform float pu_aref;\nuniform vec4 pu_tc[8];\n#define main pm_main\n%s\n#undef main\nvoid main() {\n  pm_main();\n", c->body);
    const char *op = alpha == GL_LESS ? "<" : alpha == GL_EQUAL ? "==" : alpha == GL_LEQUAL ? "<=" : alpha == GL_GREATER ? ">" : alpha == GL_NOTEQUAL ? "!=" : alpha == GL_GEQUAL ? ">=" : NULL;
    if (alpha == GL_NEVER) put(&o, "  discard;\n");
    else if (op) put(&o, "  if (!(clamp(po_c0.a, 0.0, 1.0) %s pu_aref)) discard;\n", op);
    put(&o, "}\n");
    return o.p;
}
static GLuint build(GLenum type, const char *src, const char *what)
{
    GLuint s = G.CreateShader(type);
    GLint ok = 0;
    G.ShaderSource(s, 1, &src, NULL);
    G.CompileShader(s);
    G.GetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (getenv("OR2_GLSL_DUMP")) fprintf(stderr, "==== %s\n%s\n", what, src);
    if (!ok) {
        char log[4096] = "";
        G.GetShaderInfoLog(s, sizeof log, NULL, log);
        fprintf(stderr, "[pgl] %s does not compile:\n%s\n---- as\n%s\n----\n", what, log, src);
    }
    return s;
}

/* -------------------------------------------------------------- programs */
typedef struct Src { uint32_t uid; Conv c; ArbInfo info; } Src;       /* one stage */
typedef struct {
    GLuint name; int stage; char *text; Src *s;
    float (*loc)[4]; int nloc; unsigned loc_gen;
} Prog;
#define NPROG 16384
static Prog *progs[NPROG];
static GLuint next_prog = 1;
static uint32_t next_uid = 1;
static float env[2][256][4];
static unsigned env_gen[2] = { 1, 1 };
static int err_pos = -1; static char err_str[256];
const char *prog_error(void) { return err_str; }

static Prog *prog_obj(GLuint n, int create)
{
    if (!n || n >= NPROG) return NULL;
    if (!progs[n] && create) { progs[n] = calloc(1, sizeof(Prog)); progs[n]->name = n; progs[n]->stage = -1; }
    if (create && n >= next_prog) next_prog = n + 1;
    return progs[n];
}
static int is_fp(GLenum t) { return t == GL_FRAGMENT_PROGRAM_ARB || t == 0x8870; }
static GLuint bound(GLenum t) { return is_fp(t) ? S.fprog : S.vprog; }
void PGL(glGenProgramsARB)(GLsizei n, GLuint *o) { while (n-- > 0) { *o = next_prog; prog_obj(next_prog, 1); o++; } }
void PGL(glBindProgramARB)(GLenum t, GLuint n) { if (n) prog_obj(n, 1); if (is_fp(t)) S.fprog = n; else S.vprog = n; }
GLboolean PGL(glIsProgramARB)(GLuint n) { return prog_obj(n, 0) != NULL; }
void PGL(glDeleteProgramsARB)(GLsizei n, const GLuint *ids)
{
    for (; n-- > 0; ids++) {
        Prog *p = prog_obj(*ids, 0);
        if (!p) continue;
        if (S.vprog == *ids) S.vprog = 0;
        if (S.fprog == *ids) S.fprog = 0;
        free(p->text); free(p->loc); free(p);         /* the Src stays with the programs linked from it */
        progs[*ids] = NULL;
    }
}
static Src *src_make(int fs, char *glsl, const ArbInfo *i)
{
    Src *s = calloc(1, sizeof *s);
    s->uid = next_uid++;
    if (i) s->info = *i; else s->info.env_hi = s->info.local_hi = -1;
    conv(fs, glsl, s->info.env_hi, s->info.local_hi, &s->c);
    return s;
}
static void arb_string(GLenum t, GLenum fmt, GLsizei n, const void *str)
{
    (void)fmt;
    Prog *p = prog_obj(bound(t), 0);
    err_pos = -1; err_str[0] = 0;
    if (!p) { err_pos = 0; snprintf(err_str, sizeof err_str, "no program bound"); return; }
    p->stage = is_fp(t);
    free(p->text);
    p->text = malloc((size_t)n + 1);
    memcpy(p->text, str, (size_t)n); p->text[n] = 0;
    ArbInfo info;
    char *g = arb_translate_info(p->stage, p->text, &info);
    p->s = NULL;
    if (!g) { err_pos = 0; snprintf(err_str, sizeof err_str, "%s", info.err); fprintf(stderr, "[pgl] program %u: %s\n%s\n", p->name, info.err, p->text); return; }
    p->s = src_make(p->stage, g, &info);
    free(g);
}
__typeof__(glProgramStringARB) ppglProgramStringARB = arb_string;
void PGL(glGetProgramStringARB)(GLenum t, GLenum q, void *o) { (void)q; Prog *p = prog_obj(bound(t), 0); if (p && p->text) memcpy(o, p->text, strlen(p->text)); }
void PGL(glGetProgramivARB)(GLenum t, GLenum q, GLint *o)
{
    Prog *p = prog_obj(bound(t), 0);
    switch (q) {
    case GL_PROGRAM_BINDING_ARB: *o = (GLint)bound(t); break;
    case GL_PROGRAM_LENGTH_ARB: *o = p && p->text ? (GLint)strlen(p->text) : 0; break;
    case GL_PROGRAM_FORMAT_ARB: *o = GL_PROGRAM_FORMAT_ASCII_ARB; break;
    case GL_PROGRAM_UNDER_NATIVE_LIMITS_ARB: *o = 1; break;
    case GL_MAX_PROGRAM_ENV_PARAMETERS_ARB: *o = 256; break;
    case GL_MAX_PROGRAM_LOCAL_PARAMETERS_ARB: *o = 1024; break;
    default: *o = 4096;
    }
}
void PGL(glProgramEnvParameter4fvARB)(GLenum t, GLuint i, const GLfloat *v)
{
    int s = is_fp(t);
    if (i >= 256 || !memcmp(env[s][i], v, 16)) return;
    memcpy(env[s][i], v, 16); env_gen[s]++;
}
void PGL(glProgramEnvParameter4fARB)(GLenum t, GLuint i, GLfloat x, GLfloat y, GLfloat z, GLfloat w) { float v[4] = { x, y, z, w }; pglProgramEnvParameter4fvARB(t, i, v); }
void PGL(glGetProgramEnvParameterfvARB)(GLenum t, GLuint i, GLfloat *v) { if (i < 256) memcpy(v, env[is_fp(t)][i], 16); }
void PGL(glProgramLocalParameter4fvARB)(GLenum t, GLuint i, const GLfloat *v)
{
    Prog *p = prog_obj(bound(t), 0);
    if (!p || i >= 1024) return;
    if ((int)i >= p->nloc) {
        int n = ((int)i + 16) & ~15;
        p->loc = realloc(p->loc, (size_t)n * 16);
        memset(p->loc + p->nloc, 0, (size_t)(n - p->nloc) * 16);
        p->nloc = n;
    } else if (!memcmp(p->loc[i], v, 16)) return;
    memcpy(p->loc[i], v, 16);
    p->loc_gen++;
}
void PGL(glProgramLocalParameter4fARB)(GLenum t, GLuint i, GLfloat x, GLfloat y, GLfloat z, GLfloat w) { float v[4] = { x, y, z, w }; pglProgramLocalParameter4fvARB(t, i, v); }
void PGL(glGetProgramLocalParameterfvARB)(GLenum t, GLuint i, GLfloat *v) { Prog *p = prog_obj(bound(t), 0); memset(v, 0, 16); if (p && (int)i < p->nloc) memcpy(v, p->loc[i], 16); }

/* NV entry points: or2_gpu.h puts its own over these */
#define NVPTR(n) __typeof__(n) pp##n
NVPTR(glGenProgramsNV); NVPTR(glLoadProgramNV); NVPTR(glBindProgramNV); NVPTR(glIsProgramNV); NVPTR(glDeleteProgramsNV);
NVPTR(glGetProgramivNV); NVPTR(glGetProgramStringNV); NVPTR(glProgramParameter4fNV); NVPTR(glProgramParameter4fvNV);
NVPTR(glProgramParameters4fvNV); NVPTR(glGetProgramParameterfvNV); NVPTR(glTrackMatrixNV); NVPTR(glGenOcclusionQueriesNV);
NVPTR(glBeginOcclusionQueryNV); NVPTR(glEndOcclusionQueryNV); NVPTR(glGetOcclusionQueryuivNV);

/* ------------------------------------------------------ fixed function */
typedef struct {
    uint8_t lights, spot, posl, lit, cm, cmtwo, norm, local, two, sep, fog, tcs, tmat, psz;
    uint8_t gen[8][4];
} KeyV;
typedef struct {
    uint8_t fog, sum;
    struct { uint8_t on, cls; uint16_t mode, crgb, ca; uint16_t src[6], op[6]; uint8_t srgb, sa; } u[8];
} KeyF;
typedef struct Ff { struct Ff *next; int fs; union { KeyV v; KeyF f; } k; Src *s; } Ff;
static Ff *fftab[256];
static Src *ff_get(int fs, const void *key, size_t n, Src *(*make)(const void *))
{
    static Ff *last[2];
    if (last[fs] && !memcmp(&last[fs]->k, key, n)) return last[fs]->s;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)key)[i]) * 16777619u;
    for (Ff *f = fftab[h & 255]; f; f = f->next) if (f->fs == fs && !memcmp(&f->k, key, n)) return (last[fs] = f)->s;
    Ff *f = calloc(1, sizeof *f);
    f->fs = fs; memcpy(&f->k, key, n); f->s = make(key);
    f->next = fftab[h & 255]; fftab[h & 255] = f;
    return (last[fs] = f)->s;
}
static Src *ffv_make(const void *kp)
{
    const KeyV *k = kp;
    Str o = {0};
    put(&o, "uniform vec4 pu_la[8], pu_ld[8], pu_ls[8], pu_lp[8], pu_lv[8], pu_lt[8], pu_ma[2], pu_md[2], pu_ms[2], pu_me[2], pu_lma, pu_go[32], pu_ge[32];\n"
            "uniform float pu_sh[2];\n");
    if (k->lit) {
        put(&o, "void light(int s, vec3 N, vec3 P, out vec4 c0, out vec4 c1) {\n  vec4 ma = pu_ma[s], md = pu_md[s], ms = pu_ms[s], me = pu_me[s];\n");
        if (k->cm) {
            put(&o, "  if (%s) {\n", k->cmtwo == 0 ? "true" : k->cmtwo == 1 ? "s == 0" : "s == 1");
            if (k->cm & 1) put(&o, "    ma = gl_Color;\n");
            if (k->cm & 2) put(&o, "    md = gl_Color;\n");
            if (k->cm & 4) put(&o, "    ms = gl_Color;\n");
            if (k->cm & 8) put(&o, "    me = gl_Color;\n");
            put(&o, "  }\n");
        }
        put(&o, "  vec3 V = %s, a = me.rgb + ma.rgb * pu_lma.rgb, sp = vec3(0.0);\n", k->local ? "normalize(-P)" : "vec3(0.0, 0.0, 1.0)");
        for (int i = 0; i < 8; i++) if (k->lights >> i & 1) {
            put(&o, "  {\n");
            if (k->posl >> i & 1) put(&o, "    vec3 L = pu_lp[%d].xyz / pu_lp[%d].w - P; float d = length(L); L /= max(d, 1e-9);\n"
                                          "    float f = 1.0 / (pu_lt[%d].x + d * (pu_lt[%d].y + d * pu_lt[%d].z));\n", i, i, i, i, i);
            else put(&o, "    vec3 L = normalize(pu_lp[%d].xyz); float f = 1.0;\n", i);
            if (k->spot >> i & 1) put(&o, "    { float c = dot(-L, normalize(pu_lv[%d].xyz)); f *= c >= pu_lv[%d].w ? pow(max(c, 1e-9), pu_lt[%d].w) : 0.0; }\n", i, i, i);
            put(&o, "    float nl = max(dot(N, L), 0.0), nh = max(dot(N, normalize(L + V)), 0.0);\n"
                    "    a += f * (ma.rgb * pu_la[%d].rgb + nl * md.rgb * pu_ld[%d].rgb);\n"
                    "    if (nl > 0.0) sp += f * (pu_sh[s] > 0.0 ? pow(max(nh, 1e-9), pu_sh[s]) : 1.0) * ms.rgb * pu_ls[%d].rgb;\n  }\n", i, i, i);
        }
        put(&o, k->sep ? "  c0 = vec4(a, md.a); c1 = vec4(sp, 0.0);\n}\n" : "  c0 = vec4(a + sp, md.a); c1 = vec4(0.0);\n}\n");
    }
    int gen = 0;
    for (int i = 0; i < 32; i++) gen |= ((const uint8_t *)k->gen)[i];
    put(&o, "void main() {\n  gl_Position = ftransform();\n  gl_FrontColor = gl_Color; gl_FrontSecondaryColor = gl_SecondaryColor;\n");
    if (k->lit || gen || k->fog == 1 || k->psz) put(&o, "  vec4 eye = gl_ModelViewMatrix * gl_Vertex;\n");
    if (k->lit || gen > 1) put(&o, "  vec3 N = gl_NormalMatrix * gl_Normal;%s\n", k->norm ? " N = normalize(N);" : "");
    if (k->lit) {
        put(&o, "  { vec4 a, b; light(0, N, eye.xyz, a, b); gl_FrontColor = a; gl_FrontSecondaryColor = b; }\n");
        if (k->two) put(&o, "  { vec4 a, b; light(1, -N, eye.xyz, a, b); gl_BackColor = a; gl_BackSecondaryColor = b; }\n");
    }
    if (gen > 2) put(&o, "  vec3 U = normalize(eye.xyz), R = reflect(U, N); float sm = 2.0 * sqrt(R.x * R.x + R.y * R.y + (R.z + 1.0) * (R.z + 1.0));\n");
    for (int u = 0; u < 8; u++) if (k->tcs >> u & 1) {
        put(&o, "  { vec4 t = gl_MultiTexCoord%d;\n", u);
        for (int c = 0; c < 4; c++) switch (k->gen[u][c]) {
            case 1: put(&o, "    t.%c = dot(pu_go[%d], gl_Vertex);\n", "xyzw"[c], u * 4 + c); break;
            case 2: put(&o, "    t.%c = dot(pu_ge[%d], eye);\n", "xyzw"[c], u * 4 + c); break;
            case 4: put(&o, "    t.%c = R.%c / sm + 0.5;\n", "xyzw"[c], "xyzw"[c]); break;
            case 5: put(&o, "    t.%c = N.%c;\n", "xyzw"[c], "xyzz"[c]); break;
            case 6: put(&o, "    t.%c = R.%c;\n", "xyzw"[c], "xyzz"[c]); break;
        }
        if (k->tmat >> u & 1) put(&o, "    gl_TexCoord[%d] = gl_TextureMatrix[%d] * t; }\n", u, u);
        else put(&o, "    gl_TexCoord[%d] = t; }\n", u);
    }
    if (k->fog) put(&o, k->fog == 1 ? "  gl_FogFragCoord = abs(eye.z);\n" : "  gl_FogFragCoord = gl_FogCoord;\n");
    put(&o, "}\n");
    Src *s = src_make(0, o.p, NULL);
    free(o.p);
    return s;
}
static void arg_text(Str *o, int src, int op, int unit, int alpha)
{
    char s[32];
    if (src == GL_TEXTURE) snprintf(s, sizeof s, "t%d", unit);
    else if (src >= GL_TEXTURE0 && src < GL_TEXTURE0 + 8) snprintf(s, sizeof s, "t%d", src - GL_TEXTURE0);
    else if (src == GL_CONSTANT) snprintf(s, sizeof s, "pu_tc[%d]", unit);
    else snprintf(s, sizeof s, src == GL_PRIMARY_COLOR ? "p" : "c");
    int one = op == GL_ONE_MINUS_SRC_COLOR || op == GL_ONE_MINUS_SRC_ALPHA, a = alpha || op == GL_SRC_ALPHA || op == GL_ONE_MINUS_SRC_ALPHA;
    put(o, "%s%s%s%s", one ? (alpha ? "(1.0 - " : "(vec3(1.0) - ") : "(", a && !alpha ? "vec3(" : "", s, a ? ".a" : ".rgb");
    put(o, a && !alpha ? "))" : ")");
}
static void comb_text(Str *o, int unit, int mode, const uint16_t *src, const uint16_t *op, int alpha)
{
    Str a[3] = {{0}};
    for (int i = 0; i < 3; i++) arg_text(&a[i], src[i], op[i], unit, alpha);
    const char *A = a[0].p, *B = a[1].p, *C = a[2].p;
    switch (mode) {
    case GL_REPLACE: put(o, "%s", A); break;
    case GL_ADD: put(o, "%s + %s", A, B); break;
    case GL_ADD_SIGNED: put(o, "%s + %s - 0.5", A, B); break;
    case GL_INTERPOLATE: put(o, "mix(%s, %s, %s)", B, A, C); break;
    case GL_SUBTRACT: put(o, "%s - %s", A, B); break;
    case GL_DOT3_RGB: case GL_DOT3_RGBA: put(o, alpha ? "4.0 * dot(vec3(%s) - 0.5, vec3(%s) - 0.5)" : "vec3(4.0 * dot(%s - 0.5, %s - 0.5))", A, B); break;
    default: put(o, "%s * %s", A, B);
    }
    for (int i = 0; i < 3; i++) free(a[i].p);
}
static Src *fff_make(const void *kp)
{
    const KeyF *k = kp;
    Str o = {0};
    ArbInfo info = { .env_hi = -1, .local_hi = -1 };
    for (int u = 0; u < 8; u++) if (k->u[u].on) {
        put(&o, "uniform %s%d;\n", k->u[u].on == 2 ? "samplerCube sc_" : k->u[u].on == 3 ? "sampler3D s3_" : "sampler2D s2_", u);
        info.tex_target[u] = k->u[u].on == 2 ? 4 : k->u[u].on == 3 ? 3 : 2;
    }
    put(&o, "void main() {\n  vec4 p = gl_Color, c = p;\n");
    for (int u = 0; u < 8; u++) if (k->u[u].on)
        put(&o, k->u[u].on == 2 ? "  vec4 t%d = textureCube(sc_%d, gl_TexCoord[%d].xyz);\n" : k->u[u].on == 3 ? "  vec4 t%d = texture3DProj(s3_%d, gl_TexCoord[%d]);\n" :
                "  vec4 t%d = texture2DProj(s2_%d, gl_TexCoord[%d]);\n", u, u, u);
    for (int u = 0; u < 8; u++) if (k->u[u].on) {
        int A = k->u[u].cls == FC_A, I = k->u[u].cls == FC_I, noalpha = k->u[u].cls == FC_L || k->u[u].cls == FC_RGB || k->u[u].cls == FC_DEPTH;
        switch (k->u[u].mode) {
        case GL_REPLACE: put(&o, "  c = vec4(%s, %s);\n", A ? "c.rgb" : "T.rgb", noalpha ? "c.a" : "T.a"); break;
        case GL_DECAL: put(&o, "  c.rgb = mix(c.rgb, T.rgb, T.a);\n"); break;
        case GL_BLEND: put(&o, "  c = vec4(mix(c.rgb, pu_tc[%d].rgb, %s), %s);\n", u, A ? "vec3(0.0)" : "T.rgb", I ? "mix(c.a, K.a, T.a)" : "c.a * T.a"); break;
        case GL_ADD: put(&o, "  c = vec4(min(c.rgb + T.rgb, 1.0), %s);\n", I ? "min(c.a + T.a, 1.0)" : "c.a * T.a"); break;
        case GL_COMBINE: {
            put(&o, "  { vec3 r = clamp(%d.0 * (", k->u[u].srgb);
            comb_text(&o, u, k->u[u].crgb, k->u[u].src, k->u[u].op, 0);
            put(&o, "), 0.0, 1.0);\n    float a = clamp(%d.0 * (", k->u[u].sa);
            comb_text(&o, u, k->u[u].ca, k->u[u].src + 3, k->u[u].op + 3, 1);
            put(&o, "), 0.0, 1.0);\n    c = vec4(r, %s); }\n", k->u[u].crgb == GL_DOT3_RGBA ? "r.r" : "a");
            break;
        }
        default: put(&o, A ? "  c.a *= T.a;\n" : "  c *= T;\n");
        }
        /* T and K above stand for this unit's texel and constant */
        for (char *q = o.p; *q; q++) if ((*q == 'T' || *q == 'K') && q[1] != 'e' && !ident((unsigned char)q[-1]) && !ident((unsigned char)q[1])) {
            char w[16]; int kk = *q == 'K';
            snprintf(w, sizeof w, kk ? "pu_tc[%d]" : "t%d", u);
            size_t at = (size_t)(q - o.p), L = strlen(w), rest = o.n - at - 1;
            for (size_t z = 0; z < L; z++) putn(&o, " ", 1);
            memmove(o.p + at + L, o.p + at + 1, rest);
            memcpy(o.p + at, w, L);
            o.n = at + L + rest; o.p[o.n] = 0;
            q = o.p + at + L - 1;
        }
    }
    if (k->sum) put(&o, "  c.rgb = min(c.rgb + gl_SecondaryColor.rgb, 1.0);\n");
    if (k->fog) put(&o, "  c.rgb = mix(gl_Fog.color.rgb, c.rgb, clamp(%s, 0.0, 1.0));\n",
        k->fog == 1 ? "(gl_Fog.end - gl_FogFragCoord) * gl_Fog.scale" : k->fog == 2 ? "exp(-gl_Fog.density * gl_FogFragCoord)" :
        "exp(-(gl_Fog.density * gl_FogFragCoord) * (gl_Fog.density * gl_FogFragCoord))");
    put(&o, "  gl_FragColor = c;\n}\n");
    Src *s = src_make(1, o.p, &info);
    free(o.p);
    return s;
}
static int fog_kind(void) { return !CAP(C_FOG) ? 0 : S.fogmode == GL_LINEAR ? 1 : S.fogmode == GL_EXP2 ? 3 : 2; }
static Src *ff_fragment(void)
{
    KeyF k;
    memset(&k, 0, sizeof k);
    k.fog = (uint8_t)fog_kind();
    k.sum = CAP(C_COLOR_SUM) || (CAP(C_LIGHTING) && !CAP(C_VP) && S.lm_sep);
    for (int u = 0; u < 8; u++) {
        int on = S.te_on[u] & (TE_2D | TE_CUBE | TE_3D);
        if (!on) continue;
        int tt = on & TE_CUBE ? TT_CUBE : on & TE_3D ? TT_3D : TT_2D;
        Tex *t = S.tex[u][tt] ? tex_get(S.tex[u][tt], 0) : NULL;
        if (!t || !t->w[t->base < 15 ? t->base : 0]) continue;                 /* incomplete: as if off */
        k.u[u].on = (uint8_t)(tt == TT_CUBE ? 2 : tt == TT_3D ? 3 : 1);
        k.u[u].cls = (uint8_t)t->cls;
        TexEnv *e = &S.te[u];
        k.u[u].mode = (uint16_t)e->mode;
        if (e->mode != GL_COMBINE) continue;
        k.u[u].crgb = (uint16_t)e->comb_rgb; k.u[u].ca = (uint16_t)e->comb_a;
        k.u[u].srgb = (uint8_t)e->scale_rgb; k.u[u].sa = (uint8_t)e->scale_a;
        for (int i = 0; i < 6; i++) { k.u[u].src[i] = (uint16_t)e->src[i]; k.u[u].op[i] = (uint16_t)e->op[i]; }
    }
    return ff_get(1, &k, sizeof k, fff_make);
}
static Src *ff_vertex(uint32_t need, int points)
{
    KeyV k;
    memset(&k, 0, sizeof k);
    k.tcs = (uint8_t)(need >> 8);
    if (need & V_FOG) k.fog = S.fogsrc == GL_FOG_COORDINATE ? 2 : 1;
    if (CAP(C_LIGHTING)) {
        k.lit = 1;
        for (int i = 0; i < 8; i++) if (CAP(C_LIGHT0 + i)) {
            k.lights |= (uint8_t)(1 << i);
            if (S.li[i].pos[3] != 0) { k.posl |= (uint8_t)(1 << i); if (S.li[i].cutoff != 180) k.spot |= (uint8_t)(1 << i); }
        }
        if (CAP(C_COLOR_MATERIAL)) {
            k.cm = S.cm_mode == GL_AMBIENT ? 1 : S.cm_mode == GL_DIFFUSE ? 2 : S.cm_mode == GL_SPECULAR ? 4 : S.cm_mode == GL_EMISSION ? 8 : 3;
            k.cmtwo = S.cm_face == GL_FRONT ? 1 : S.cm_face == GL_BACK ? 2 : 0;
        }
        k.local = (uint8_t)S.lm_local; k.two = (uint8_t)S.lm_two; k.sep = (uint8_t)S.lm_sep;
    }
    k.norm = CAP(C_NORMALIZE) || CAP(C_RESCALE);
    for (int u = 0; u < 8; u++) if (k.tcs >> u & 1) {
        if (memcmp(mat_top(M_TEX0 + u), pgl_identity, 64)) k.tmat |= (uint8_t)(1 << u);
        for (int c = 0; c < 4; c++) if (S.te_on[u] & (TE_GENS << c)) {
            int m = S.tg_mode[u][c];
            k.gen[u][c] = m == GL_OBJECT_LINEAR ? 1 : m == GL_EYE_LINEAR ? 2 : m == GL_SPHERE_MAP ? 4 : m == GL_NORMAL_MAP ? 5 : 6;
        }
    }
    (void)points;
    return ff_get(0, &k, sizeof k, ffv_make);
}

/* ---------------------------------------------------------------- linking */
enum { U_MVP, U_MV, U_PR, U_NM, U_TM, U_FOGP, U_FOGC, U_JIT, U_PT, U_AREF, U_TC, U_LA, U_LD, U_LS, U_LP, U_LV, U_LT, U_MA, U_MD, U_MS, U_ME,
       U_LMA, U_SH, U_GO, U_GE, U_N };
static const char *const uname[U_N] = { "pu_mvp", "pu_mv", "pu_pr", "pu_nm", "pu_tm", "pu_fogp", "pu_fogc", "pu_jit", "pu_pt", "pu_aref", "pu_tc",
    "pu_la", "pu_ld", "pu_ls", "pu_lp", "pu_lv", "pu_lt", "pu_ma", "pu_md", "pu_ms", "pu_me", "pu_lma", "pu_sh", "pu_go", "pu_ge" };
typedef struct Link {
    uint32_t vuid, fuid, flags;
    GLuint real;
    Src *s[2];
    int u[U_N], uenv[2], uloc[2], umat[2][16];
    unsigned up_mat, up_env[2], up_light; uint32_t up_loc[2]; const void *loc_of[2]; int fresh;
    float jit[2], aref, pt, fog[8], tc[8][4], tm[8][16];
    float (*cenv[2])[4], (*cloc[2])[4], cmat[2][16][16];
    uint32_t units, attribs; uint8_t tt[NIU];
} Link;
static Link **ltab; static unsigned ltab_n, nlinks;
static GLuint h_prog;
uint32_t pgl_prog_units, pgl_prog_attribs;
uint8_t pgl_prog_tt[NIU];
void prog_use_host(GLuint r) { if (h_prog != r) { G.UseProgram(r); h_prog = r; } }

static void link_uniforms(Link *l)
{
    prog_use_host(l->real);
    for (int i = 0; i < U_N; i++) l->u[i] = G.GetUniformLocation(l->real, uname[i]);
    for (int s = 0; s < 2; s++) {
        l->uenv[s] = G.GetUniformLocation(l->real, s ? "f_env" : "v_env");
        l->uloc[s] = G.GetUniformLocation(l->real, s ? "f_loc" : "v_loc");
        char n[16];
        if (l->s[s]) for (int i = 0; i < l->s[s]->info.nmat; i++) { snprintf(n, sizeof n, "%s_m%d", s ? "f" : "v", i); l->umat[s][i] = G.GetUniformLocation(l->real, n); }
    }
    static const char *const sm[] = { "", "s1_", "s2_", "s3_", "sc_", "sr_", "ss_" };
    if (l->s[1]) for (int u = 0; u < 16; u++) {
        int t = l->s[1]->info.tex_target[u];
        if (!t || t > 6) continue;
        char n[16];
        snprintf(n, sizeof n, "%s%d", sm[t], u);
        int loc = G.GetUniformLocation(l->real, n);
        if (loc < 0) continue;
        G.Uniform1i(loc, u);
        l->units |= 1u << u; l->tt[u] = t == 4 ? TT_CUBE : t == 3 ? TT_3D : TT_2D;
    }
    l->fresh = 1;
}
static int link_real(GLuint p, const char *what)
{
    GLint ok = 0;
    char n[8];
    for (int i = 0; i < 16; i++) { snprintf(n, sizeof n, "pa_%d", i); G.BindAttribLocation(p, (GLuint)i, n); }
    G.LinkProgram(p);
    G.GetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { char log[2048] = ""; G.GetProgramInfoLog(p, sizeof log, NULL, log); fprintf(stderr, "[pgl] %s does not link: %s\n", what, log); }
    return ok;
}
/* Linked programs are kept in OR2_SHADERS: a phone's driver takes long enough
 * over one that a race would stop for it. The key covers the driver's version. */
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
static unsigned st_built, st_loaded; static double st_ms;
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6; }
static uint64_t cache_hash(uint64_t h, const char *s) { while (*s) h = (h ^ (uint8_t)*s++) * 0x100000001B3ull; return (h ^ 255) * 0x100000001B3ull; }
static const char *cache_dir(void) { static const char *d; static int k; if (!k) { k = 1; d = getenv("OR2_SHADERS"); if (d) mkdir(d, 0775); } return d; }
static uint64_t cache_key(const char *v, const char *f)
{
    static uint64_t base;
    if (!cache_dir()) return 0;
    if (!base) { base = 0xCBF29CE484222325ull; base = cache_hash(base, (const char *)G.GetString(GL_VERSION)); base = cache_hash(base, (const char *)G.GetString(GL_RENDERER)); }
    uint64_t h = cache_hash(cache_hash(base, v), f);
    return h ? h : 1;
}
static int cache_load(GLuint p, uint64_t key)
{
    char n[1200]; snprintf(n, sizeof n, "%s/%016llx", cache_dir(), (unsigned long long)key);
    FILE *f = fopen(n, "rb");
    if (!f) return 0;
    uint32_t h[2]; GLint ok = 0;
    if (fread(h, 4, 2, f) == 2 && h[1] && h[1] < 8u << 20) {
        void *b = malloc(h[1]);
        if (fread(b, 1, h[1], f) == h[1]) { G.ProgramBinary(p, h[0], b, (GLsizei)h[1]); G.GetProgramiv(p, GL_LINK_STATUS, &ok); }
        free(b);
    }
    fclose(f);
    if (!ok) { while (G.GetError()) { } unlink(n); return 0; }
    st_loaded++;
    return 1;
}
static void cache_save(GLuint p, uint64_t key)
{
    GLint len = 0; GLenum fmt = 0;
    G.GetProgramiv(p, GL_PROGRAM_BINARY_LENGTH, &len);
    if (len <= 0 || len > 8 << 20) return;
    void *b = malloc((size_t)len); GLsizei got = 0;
    G.GetProgramBinary(p, len, &got, &fmt, b);
    char n[1200], t[1216]; snprintf(n, sizeof n, "%s/%016llx", cache_dir(), (unsigned long long)key); snprintf(t, sizeof t, "%s.tmp", n);
    FILE *f = got > 0 ? fopen(t, "wb") : NULL;
    if (f) {
        uint32_t h[2] = { fmt, (uint32_t)got };
        int ok = fwrite(h, 4, 2, f) == 2 && fwrite(b, 1, (size_t)got, f) == (size_t)got;
        if (fclose(f) || !ok || rename(t, n)) unlink(t);
    }
    free(b);
}
static int warming;
/* Programs loaded at the start and not used yet, by key: the first use of one
 * in a race then costs nothing. */
static struct Ready { uint64_t key; GLuint p; } *ready; static unsigned ready_n;
static GLuint ready_take(uint64_t key)
{
    for (unsigned i = 0; i < ready_n; i++) if (ready[i].key == key && ready[i].p) { GLuint p = ready[i].p; ready[i].p = 0; return p; }
    return 0;
}
static double st_first, st_first_max; static unsigned st_late;
void pgl_prog_report(void) { fprintf(stderr, "[pgl] programs: %u loaded and %u built after the start, %.1f ms in all, the longest %.1f ms\n", st_late, st_built, st_first, st_first_max); }
static GLuint program_from(const char *vt, const char *ft, unsigned vu, unsigned fu)
{
    char what[96];
    double t0 = now_ms();
    uint64_t key = pgl_es ? cache_key(vt, ft) : 0;
    GLuint p = key && !warming ? ready_take(key) : 0;
    if (p) return p;
    p = G.CreateProgram();
    if (key && cache_load(p, key)) {
        if (!warming) { double ms = now_ms() - t0; st_late++; st_first += ms; if (ms > st_first_max) st_first_max = ms; }
        return p;
    }
    snprintf(what, sizeof what, "vertex program %u", vu);
    GLuint a = build(GL_VERTEX_SHADER, vt, what);
    snprintf(what, sizeof what, "fragment program %u", fu);
    GLuint b = build(GL_FRAGMENT_SHADER, ft, what);
    G.AttachShader(p, a); G.AttachShader(p, b);
    snprintf(what, sizeof what, "program %u+%u", vu, fu);
    int ok = link_real(p, what);
    G.DeleteShader(a); G.DeleteShader(b);
    if (ok && key) cache_save(p, key);
    if (ok && key && !warming) {
        /* and as text, for prepare_android.py to give to the next device */
        char n[1200]; snprintf(n, sizeof n, "%s/list", cache_dir());
        FILE *o = fopen(n, "ab");
        if (o) { uint32_t h[2] = { (uint32_t)strlen(vt), (uint32_t)strlen(ft) }; fwrite(h, 4, 2, o); fwrite(vt, 1, h[0], o); fwrite(ft, 1, h[1], o); fclose(o); }
    }
    double ms = now_ms() - t0;
    st_ms += ms;
    if (!warming) { st_built++; st_first += ms; if (ms > st_first_max) st_first_max = ms; }
    if (key) fprintf(stderr, "[pgl] built %s in %.0f ms (%u built, %.1f s; %u from the cache)\n", what, ms, st_built, st_ms * 1e-3, st_loaded);
    return p;
}
/* The programs of earlier runs (OR2_SHADER_LIST), built before the game starts
 * and not in the middle of a race. Only the first start has any to build; later
 * ones load them from OR2_SHADERS. */
/* Kept ready, 690 programs take over 30 MB. A 32-bit machine is short of that: there they are
 * built all the same, and loaded from the cache at their first use, 2 ms each.
 * OR2_SHADERS_LATE=0 or 1 chooses. */
static int keep_ready(void) { const char *e = getenv("OR2_SHADERS_LATE"); return !(e ? *e != '0' : sizeof(void *) == 4); }
void pgl_prewarm(int w, int h, void *window, void (*show)(void *))
{
    const char *path = getenv("OR2_SHADER_LIST");
    FILE *f = path && pgl_es && cache_dir() ? fopen(path, "rb") : NULL;
    if (!f) return;
    fseek(f, 0, SEEK_END); long size = ftell(f); rewind(f);
    double t0 = now_ms(), shown = 0; unsigned n = 0, made = 0; uint32_t l[2];
    warming = 1; heap_note("before the shader list");
    while (fread(l, 4, 2, f) == 2 && l[0] < 1u << 20 && l[1] < 1u << 20) {
        char *t[2]; int ok = 1;
        for (int i = 0; i < 2; i++) {
            t[i] = calloc(l[i] + 1, 1); ok &= fread(t[i], 1, l[i], f) == l[i];
            if (!strncmp(t[i], "#version 3", 10)) t[i][10] = (char)('0' + (pgl_es - 300) / 10);
        }
        char file[1200]; snprintf(file, sizeof file, "%s/%016llx", cache_dir(), (unsigned long long)cache_key(t[0], t[1]));
        const int fresh = ok && access(file, F_OK), keep = keep_ready();
        if (ok && (fresh || keep)) {
            GLuint p = program_from(t[0], t[1], n, n);
            if (keep) {
                if (!(ready_n & 255)) ready = realloc(ready, (ready_n + 256) * sizeof *ready);
                ready[ready_n].key = cache_key(t[0], t[1]); ready[ready_n++].p = p;
            } else G.DeleteProgram(p);
            made += (unsigned)fresh;
        }
        n++; free(t[0]); free(t[1]);
        if (now_ms() - (shown ? shown : t0) > 100) {
            shown = now_ms();
            int x = w / 4, y = h / 2 - h / 80, bw = w / 2, bh = h / 40;
            G.BindFramebuffer(GL_FRAMEBUFFER, 0); G.Viewport(0, 0, w, h);
            G.Disable(GL_SCISSOR_TEST); G.ClearColor(0, 0, 0, 1); G.Clear(GL_COLOR_BUFFER_BIT);
            G.Enable(GL_SCISSOR_TEST);
            G.Scissor(x, y, bw, bh); G.ClearColor(.15f, .15f, .2f, 1); G.Clear(GL_COLOR_BUFFER_BIT);
            G.Scissor(x, y, (int)((double)bw * (double)ftell(f) / (double)size), bh); G.ClearColor(.9f, .1f, .1f, 1); G.Clear(GL_COLOR_BUFFER_BIT);
            G.Disable(GL_SCISSOR_TEST); G.ClearColor(0, 0, 0, 0);
            show(window);
        }
    }
    warming = 0; fclose(f); heap_note("after the shader list");
    fprintf(stderr, "[pgl] shader list: %u programs, %u built now, %.1f s\n", n, made, (now_ms() - t0) * 1e-3);
}
enum { LF_ALPHA = 15, LF_TWO = 16, LF_FLAT = 32, LF_PT = 64 };
static Link *link_make(Src *v, Src *f, uint32_t flags)
{
    Link *l = calloc(1, sizeof *l);
    uint32_t need = f->c.vary | (flags & LF_TWO ? (f->c.vary & 3) << 2 : 0);
    char *vt = vs_text(&v->c, need, 0, !!(flags & LF_PT), !!(flags & LF_FLAT));
    char *ft = fs_text(&f->c, 0, flags & LF_ALPHA ? GL_NEVER + (flags & LF_ALPHA) - 1 : GL_ALWAYS, !!(flags & LF_TWO), !!(flags & LF_FLAT));
    l->vuid = v->uid; l->fuid = f->uid; l->flags = flags; l->s[0] = v; l->s[1] = f;
    l->real = program_from(vt, ft, v->uid, f->uid);
    free(vt); free(ft);
    static FILE *es; static int es_on = -1;    /* OR2_ES_LIST=<file>: the programs as ES has them, for Android's shaders.list */
    if (es_on < 0) { const char *n = getenv("OR2_ES_LIST"); es_on = n && !pgl_es && (es = fopen(n, "ab")); }
    if (es_on) {
        pgl_es = 310;
        vt = vs_text(&v->c, need, 0, !!(flags & LF_PT), !!(flags & LF_FLAT));
        ft = fs_text(&f->c, 0, flags & LF_ALPHA ? GL_NEVER + (flags & LF_ALPHA) - 1 : GL_ALWAYS, !!(flags & LF_TWO), !!(flags & LF_FLAT));
        pgl_es = 0;
        uint32_t h[2] = { (uint32_t)strlen(vt), (uint32_t)strlen(ft) };
        fwrite(h, 4, 2, es); fwrite(vt, 1, h[0], es); fwrite(ft, 1, h[1], es); fflush(es);
        free(vt); free(ft);
    }
    l->attribs = v->c.attribs | 1;
    for (int s = 0; s < 2; s++) {
        l->cenv[s] = calloc((size_t)l->s[s]->c.env.n + 1, 16);
        l->cloc[s] = calloc((size_t)l->s[s]->c.loc.n + 1, 16);
    }
    link_uniforms(l);
    GLCHK("link");
    return l;
}
unsigned pgl_prog_count(void) { return nlinks; }
static uint32_t lhash(uint32_t v, uint32_t f, uint32_t g) { return (v * 0x9E3779B1u ^ f * 0x85EBCA77u ^ g * 0xC2B2AE3Du) >> 7; }
static Link *link_get(Src *v, Src *f, uint32_t flags)
{
    static Link *last;
    if (last && last->vuid == v->uid && last->fuid == f->uid && last->flags == flags) return last;
    if (nlinks * 2 >= ltab_n) {
        unsigned n = ltab_n ? ltab_n * 2 : 1024;
        Link **t = calloc(n, sizeof *t);
        for (unsigned i = 0; i < ltab_n; i++) if (ltab[i]) {
            uint32_t h = lhash(ltab[i]->vuid, ltab[i]->fuid, ltab[i]->flags) & (n - 1);
            while (t[h]) h = (h + 1) & (n - 1);
            t[h] = ltab[i];
        }
        free(ltab); ltab = t; ltab_n = n;
    }
    uint32_t h = lhash(v->uid, f->uid, flags) & (ltab_n - 1);
    for (; ltab[h]; h = (h + 1) & (ltab_n - 1))
        if (ltab[h]->vuid == v->uid && ltab[h]->fuid == f->uid && ltab[h]->flags == flags) return last = ltab[h];
    nlinks++;
    return last = ltab[h] = link_make(v, f, flags);
}

static void regs_upload(int loc, const Regs *r, const float (*src)[4], int nsrc, const Src *lit, float (*cache)[4], int fresh)
{
    int lo = -1, hi = -1;
    static const float zero[4];
    for (int i = 0; i < r->n; i++) {
        int x = r->idx[i];
        const float *v = x < nsrc ? src[x] : zero;
        if (lit) for (int k = 0; k < lit->info.nlit; k++) if (lit->info.lit_idx[k] == x) v = lit->info.lit[k];
        if (!fresh && !memcmp(cache[i], v, 16)) continue;
        memcpy(cache[i], v, 16);
        if (lo < 0) lo = i;
        hi = i;
    }
    if (lo >= 0 && loc >= 0) G.Uniform4fv(loc + lo, hi - lo + 1, cache[lo]);
}
static void mat_uniform(int loc, const float *m) { if (loc >= 0) G.UniformMatrix4fv(loc, 1, GL_FALSE, m); }
extern float pgl_jitter[2];
static void link_load(Link *l, int user)
{
    int fresh = l->fresh;
    l->fresh = 0;
    if (fresh || l->up_mat != pgl_mat_gen) {
        l->up_mat = pgl_mat_gen;
        if (l->u[U_MVP] >= 0) mat_uniform(l->u[U_MVP], mat_mvp());
        mat_uniform(l->u[U_MV], mat_top(M_MV));
        mat_uniform(l->u[U_PR], mat_top(M_PROJ));
        if (l->u[U_NM] >= 0) {
            float inv[16], n[9];
            mat_inv4(mat_top(M_MV), inv);
            float k = 1;
            if (CAP(C_RESCALE) && !CAP(C_NORMALIZE)) k = 1;       /* the generated shader normalises */
            for (int c = 0; c < 3; c++) for (int i = 0; i < 3; i++) n[c * 3 + i] = k * inv[i * 4 + c];
            G.UniformMatrix3fv(l->u[U_NM], 1, GL_FALSE, n);
        }
        if (l->u[U_TM] >= 0) for (int i = 0; i < NTU; i++) if (fresh || memcmp(l->tm[i], mat_top(M_TEX0 + i), 64)) {
            memcpy(l->tm[i], mat_top(M_TEX0 + i), 64); G.UniformMatrix4fv(l->u[U_TM] + i, 1, GL_FALSE, l->tm[i]);
        }
        for (int s = 0; s < 2; s++) if (l->s[s]) for (int i = 0; i < l->s[s]->info.nmat; i++) {
            if (l->umat[s][i] < 0) continue;
            int which = l->s[s]->info.mat[i].which, mod = l->s[s]->info.mat[i].mod, idx = l->s[s]->info.mat[i].index;
            const float *m = which == 0 ? mat_mvp() : which == 1 ? mat_top(M_MV) : which == 2 ? mat_top(M_PROJ) : which == 3 && idx < NTU ? mat_top(M_TEX0 + idx) : pgl_identity;
            float inv[16], rows[16];
            if (mod == 1 || mod == 3) { mat_inv4(m, inv); m = inv; }
            for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) rows[r * 4 + c] = mod >= 2 ? m[r * 4 + c] : m[c * 4 + r];
            if (fresh || memcmp(rows, l->cmat[s][i], 64)) { memcpy(l->cmat[s][i], rows, 64); G.Uniform4fv(l->umat[s][i], 4, rows); }
        }
    }
    if (l->u[U_FOGP] >= 0 || l->u[U_FOGC] >= 0) {
        float d = S.fogend - S.fogstart, f[8] = { S.fogden, S.fogstart, S.fogend, d != 0 ? 1 / d : 0, S.fogcol[0], S.fogcol[1], S.fogcol[2], S.fogcol[3] };
        if (fresh || memcmp(f, l->fog, sizeof f)) {
            memcpy(l->fog, f, sizeof f);
            if (l->u[U_FOGP] >= 0) G.Uniform4fv(l->u[U_FOGP], 1, f);
            if (l->u[U_FOGC] >= 0) G.Uniform4fv(l->u[U_FOGC], 1, f + 4);
        }
    }
    if (user) return;
    if (fresh || memcmp(l->jit, pgl_jitter, 8)) { memcpy(l->jit, pgl_jitter, 8); G.Uniform2f(l->u[U_JIT], l->jit[0], l->jit[1]); }
    if (l->u[U_AREF] >= 0 && (fresh || l->aref != S.aref)) G.Uniform1f(l->u[U_AREF], l->aref = S.aref);
    if (l->u[U_PT] >= 0 && (fresh || l->pt != S.psize)) G.Uniform1f(l->u[U_PT], l->pt = S.psize);
    if (l->u[U_TC] >= 0) for (int i = 0; i < NTU; i++) if (fresh || memcmp(l->tc[i], S.te[i].color, 16)) { memcpy(l->tc[i], S.te[i].color, 16); G.Uniform4fv(l->u[U_TC] + i, 1, l->tc[i]); }
    for (int s = 0; s < 2; s++) {
        Src *q = l->s[s];
        if (q->c.env.n && (fresh || l->up_env[s] != env_gen[s])) {
            regs_upload(l->uenv[s], &q->c.env, (const float (*)[4])env[s], 256, q->info.nlit ? q : NULL, l->cenv[s], fresh);
            l->up_env[s] = env_gen[s];
        }
        if (q->c.loc.n) {
            Prog *p = prog_obj(s ? S.fprog : S.vprog, 0);
            if (p && (fresh || l->loc_of[s] != p || l->up_loc[s] != p->loc_gen)) {
                regs_upload(l->uloc[s], &q->c.loc, (const float (*)[4])p->loc, p->nloc, NULL, l->cloc[s], fresh);
                l->loc_of[s] = p; l->up_loc[s] = p->loc_gen;
            }
        }
    }
    if ((l->u[U_LMA] >= 0 || l->u[U_MA] >= 0 || l->u[U_LP] >= 0) && (fresh || l->up_light != pgl_light_gen)) {
        l->up_light = pgl_light_gen;
#define LU(id, expr) if (l->u[id] >= 0) { float v[8][4]; for (int i = 0; i < 8; i++) { Light *L = &S.li[i]; (void)L; expr; } G.Uniform4fv(l->u[id], 8, v[0]); }
        LU(U_LA, memcpy(v[i], L->amb, 16)) LU(U_LD, memcpy(v[i], L->dif, 16)) LU(U_LS, memcpy(v[i], L->spec, 16)) LU(U_LP, memcpy(v[i], L->pos, 16))
        LU(U_LV, (memcpy(v[i], L->dir, 12), v[i][3] = cosf(L->cutoff * (float)M_PI / 180))) LU(U_LT, (memcpy(v[i], L->att, 12), v[i][3] = L->exp))
#define MU(id, f) if (l->u[id] >= 0) { float v[2][4]; memcpy(v[0], S.mat[0].f, 16); memcpy(v[1], S.mat[1].f, 16); G.Uniform4fv(l->u[id], 2, v[0]); }
        MU(U_MA, amb) MU(U_MD, dif) MU(U_MS, spec) MU(U_ME, emi)
        if (l->u[U_LMA] >= 0) G.Uniform4fv(l->u[U_LMA], 1, S.lm_amb);
        if (l->u[U_SH] >= 0) { float v[2] = { S.mat[0].shin, S.mat[1].shin }; G.Uniform1fv(l->u[U_SH], 2, v); }
    }
    if (l->u[U_GO] >= 0) G.Uniform4fv(l->u[U_GO], 32, S.tg_obj[0][0]);
    if (l->u[U_GE] >= 0) G.Uniform4fv(l->u[U_GE], 32, S.tg_eye[0][0]);
}

/* --------------------------------------------- the runtime's own shaders */
typedef struct { GLuint real; GLenum type; char *src; Conv c; int done; } Sh;
typedef struct { GLuint real; GLuint sh[4]; int nsh; Link l; int linked; struct { char *name; GLint at; } *loc; int nloc; } Up;
#define NOBJ 65536
static Sh *shs[NOBJ]; static Up *ups[NOBJ];
GLuint PGL(glCreateShader)(GLenum t) { GLuint n = G.CreateShader(t); if (n < NOBJ) { shs[n] = calloc(1, sizeof(Sh)); shs[n]->real = n; shs[n]->type = t; } return n; }
void PGL(glDeleteShader)(GLuint n) { G.DeleteShader(n); }                  /* the source stays: a program may relink */
void PGL(glShaderSource)(GLuint n, GLsizei k, const GLchar *const *s, const GLint *len)
{
    Sh *h = n < NOBJ ? shs[n] : NULL;
    if (!h) return;
    Str o = {0};
    putn(&o, "", 0);
    for (int i = 0; i < k; i++) putn(&o, s[i], len && len[i] >= 0 ? (size_t)len[i] : strlen(s[i]));
    free(h->src);
    h->src = o.p;
}
void PGL(glGetShaderSource)(GLuint n, GLsizei cap, GLsizei *len, GLchar *o)
{
    Sh *h = n < NOBJ ? shs[n] : NULL;
    int k = snprintf(o, (size_t)cap, "%s", h && h->src ? h->src : "");
    if (len) *len = k < cap ? k : cap - 1;
}
static void sh_text(Sh *h, uint32_t need)
{
    char *t = h->type == GL_FRAGMENT_SHADER ? fs_text(&h->c, 1, GL_ALWAYS, 0, 0) : vs_text(&h->c, need, 1, 0, 0);
    G.ShaderSource(h->real, 1, (const GLchar *const *)&t, NULL);
    G.CompileShader(h->real);
    if (getenv("OR2_GLSL_DUMP")) fprintf(stderr, "==== shader %u\n%s\n", h->real, t);
    GLint ok = 0;
    G.GetShaderiv(h->real, GL_COMPILE_STATUS, &ok);
    if (!ok && pgl_check) fprintf(stderr, "[pgl] shader %u:\n%s\n", h->real, t);
    free(t);
}
void PGL(glCompileShader)(GLuint n)
{
    Sh *h = n < NOBJ ? shs[n] : NULL;
    if (!h || !h->src) return;
    free(h->c.body);
    conv(h->type == GL_FRAGMENT_SHADER, h->src, -1, -1, &h->c);
    sh_text(h, h->c.vary);
}
void PGL(glGetShaderiv)(GLuint n, GLenum p, GLint *o) { G.GetShaderiv(n, p, o); }
void PGL(glGetShaderInfoLog)(GLuint n, GLsizei c, GLsizei *l, GLchar *o) { G.GetShaderInfoLog(n, c, l, o); }
GLuint PGL(glCreateProgram)(void) { GLuint n = G.CreateProgram(); if (n < NOBJ) { ups[n] = calloc(1, sizeof(Up)); ups[n]->real = n; } return n; }
static void loc_forget(Up *u);
void PGL(glDeleteProgram)(GLuint n)
{
    if (!n) return;
    if (pgl_user_prog == n) pgl_user_prog = 0;
    if (h_prog == n) prog_use_host(0);
    G.DeleteProgram(n);
    if (n < NOBJ && ups[n]) { loc_forget(ups[n]); free(ups[n]); ups[n] = NULL; }
}
void PGL(glAttachShader)(GLuint p, GLuint s) { G.AttachShader(p, s); Up *u = p < NOBJ ? ups[p] : NULL; if (u && u->nsh < 4) u->sh[u->nsh++] = s; }
void PGL(glDetachShader)(GLuint p, GLuint s) { G.DetachShader(p, s); Up *u = p < NOBJ ? ups[p] : NULL; if (u) for (int i = 0; i < u->nsh; i++) if (u->sh[i] == s) u->sh[i--] = u->sh[--u->nsh]; }
void PGL(glBindAttribLocation)(GLuint p, GLuint i, const GLchar *n) { G.BindAttribLocation(p, i, n); }
void PGL(glBindFragDataLocation)(GLuint p, GLuint i, const GLchar *n) { if (G.BindFragDataLocation) G.BindFragDataLocation(p, i, n); }
void PGL(glLinkProgram)(GLuint p)
{
    Up *u = p < NOBJ ? ups[p] : NULL;
    if (!u) return;
    Sh *v = NULL, *f = NULL;
    for (int i = 0; i < u->nsh; i++) { Sh *h = shs[u->sh[i]]; if (h && h->type == GL_VERTEX_SHADER) v = h; else if (h) f = h; }
    if (v && f && (f->c.vary & ~v->c.vary)) sh_text(v, v->c.vary | f->c.vary);
    link_real(p, "a shader"); loc_forget(u);
    memset(&u->l, 0, sizeof u->l);
    u->l.real = p;
    u->l.attribs = v ? v->c.attribs : 1;
    link_uniforms(&u->l);
    /* the samplers' units are asked for at each draw: they are plain uniforms */
    u->linked = 1;
}
void PGL(glValidateProgram)(GLuint p) { G.ValidateProgram(p); }
void PGL(glGetProgramiv)(GLuint p, GLenum q, GLint *o) { G.GetProgramiv(p, q, o); }
void PGL(glGetProgramInfoLog)(GLuint p, GLsizei c, GLsizei *l, GLchar *o) { G.GetProgramInfoLog(p, c, l, o); }
GLboolean PGL(glIsProgram)(GLuint p) { return p < NOBJ && ups[p]; }
/* asked by name in every frame: the driver is on another thread, so its answer is kept */
static void loc_forget(Up *u) { for (int i = 0; i < u->nloc; i++) free(u->loc[i].name); free(u->loc); u->loc = NULL; u->nloc = 0; }
GLint PGL(glGetUniformLocation)(GLuint p, const GLchar *n)
{
    Up *u = p < NOBJ ? ups[p] : NULL;
    if (!u || !u->linked) return G.GetUniformLocation(p, n);
    for (int i = 0; i < u->nloc; i++) if (!strcmp(u->loc[i].name, n)) return u->loc[i].at;
    if (!(u->nloc & 15)) u->loc = realloc(u->loc, (size_t)(u->nloc + 16) * sizeof *u->loc);
    u->loc[u->nloc].name = strdup(n);
    return u->loc[u->nloc++].at = G.GetUniformLocation(p, n);
}
void PGL(glGetActiveUniform)(GLuint p, GLuint i, GLsizei c, GLsizei *l, GLint *s, GLenum *t, GLchar *n) { G.GetActiveUniform(p, i, c, l, s, t, n); }
void PGL(glGetUniformiv)(GLuint p, GLint l, GLint *o) { G.GetUniformiv(p, l, o); }
void PGL(glGetUniformfv)(GLuint p, GLint l, GLfloat *o) { G.GetUniformfv(p, l, o); }
void PGL(glUseProgram)(GLuint p) { pgl_user_prog = p; }
#define UP prog_use_host(pgl_user_prog)
static struct { GLuint p; GLint l, v; } *smp; static int nsmp, csmp;     /* sampler uniforms set */
static void note_sampler(GLint l, GLint v)
{
    for (int i = 0; i < nsmp; i++) if (smp[i].p == pgl_user_prog && smp[i].l == l) { smp[i].v = v; return; }
    if (nsmp == csmp) smp = realloc(smp, (size_t)(csmp = csmp ? csmp * 2 : 256) * sizeof *smp);
    smp[nsmp].p = pgl_user_prog; smp[nsmp].l = l; smp[nsmp++].v = v;
}
void PGL(glUniform1f)(GLint l, GLfloat a) { UP; G.Uniform1f(l, a); }
void PGL(glUniform2f)(GLint l, GLfloat a, GLfloat b) { UP; G.Uniform2f(l, a, b); }
void PGL(glUniform3f)(GLint l, GLfloat a, GLfloat b, GLfloat c) { UP; G.Uniform3f(l, a, b, c); }
void PGL(glUniform4f)(GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d) { UP; G.Uniform4f(l, a, b, c, d); }
void PGL(glUniform1i)(GLint l, GLint a) { if (l < 0) return; UP; G.Uniform1i(l, a); if (a >= 0 && a < NIU) note_sampler(l, a); }
void PGL(glUniform2i)(GLint l, GLint a, GLint b) { UP; G.Uniform2i(l, a, b); }
void PGL(glUniform1fv)(GLint l, GLsizei n, const GLfloat *v) { UP; G.Uniform1fv(l, n, v); }
void PGL(glUniform2fv)(GLint l, GLsizei n, const GLfloat *v) { UP; G.Uniform2fv(l, n, v); }
void PGL(glUniform4fv)(GLint l, GLsizei n, const GLfloat *v) { UP; G.Uniform4fv(l, n, v); }
void PGL(glUniformMatrix4fv)(GLint l, GLsizei n, GLboolean t, const GLfloat *v) { UP; G.UniformMatrix4fv(l, n, t, v); }

int pgl_skip;           /* OR2_TOUR_DRAW, pgl_draw.c */
int prog_flush(int points)
{
    THREADCHK("a draw");
    if (pgl_user_prog) {
        Up *u = pgl_user_prog < NOBJ ? ups[pgl_user_prog] : NULL;
        if (!u || !u->linked || pgl_skip) return 0;
        prog_use_host(u->real);
        link_load(&u->l, 1);
        pgl_prog_attribs = u->l.attribs;
        pgl_prog_units = 1;                   /* unit 0 even if its sampler was never set */
        for (int i = 0; i < nsmp; i++) if (smp[i].p == u->real) pgl_prog_units |= 1u << smp[i].v;
        memset(pgl_prog_tt, TT_2D, sizeof pgl_prog_tt);
        return 1;
    }
    Prog *vp = CAP(C_VP) ? prog_obj(S.vprog, 0) : NULL, *fp = CAP(C_FP) ? prog_obj(S.fprog, 0) : NULL;
    if ((CAP(C_VP) && (!vp || !vp->s)) || (CAP(C_FP) && (!fp || !fp->s))) return 0;       /* an invalid program draws nothing */
    Src *f = fp ? fp->s : ff_fragment();
    uint32_t flags = 0;
    /* the game leaves the test on with "at least 0" for what is solid: no test,
     * for a discard in the shader takes a tile-based GPU's hidden-surface removal away */
    if (CAP(C_ALPHA_TEST) && S.afunc != GL_ALWAYS && !(S.afunc == GL_GEQUAL && S.aref <= 0)) flags |= S.afunc - GL_NEVER + 1;
    if ((f->c.vary & 3) && (vp ? CAP(C_VP_TWOSIDE) : CAP(C_LIGHTING) && S.lm_two)) flags |= LF_TWO;
    if (S.shade == GL_FLAT && (f->c.vary & 3)) flags |= LF_FLAT;
    if (points && !(vp && CAP(C_VP_PSIZE))) flags |= LF_PT;
    Src *v = vp ? vp->s : ff_vertex(f->c.vary, points);
    Link *l = link_get(v, f, flags);
    if (pgl_skip) return 0;
    prog_use_host(l->real);
    link_load(l, 0);
    pgl_prog_attribs = l->attribs; pgl_prog_units = l->units;
    memcpy(pgl_prog_tt, l->tt, sizeof pgl_prog_tt);
    return 1;
}
int prog_get(GLenum p, double *v)
{
    switch (p) {
    case GL_PROGRAM_ERROR_POSITION_ARB: v[0] = err_pos; return 1;
    case 0x864A: v[0] = S.vprog; return 1;         /* GL_VERTEX_PROGRAM_BINDING_NV */
    case 0x8873: v[0] = S.fprog; return 1;         /* GL_FRAGMENT_PROGRAM_BINDING_NV */
    }
    return 0;
}
void prog_init(void) {}

GLint PGL(glGetAttribLocation)(GLuint p, const GLchar *n) { return G.GetAttribLocation(p, n); }
void PGL(glGetAttachedShaders)(GLuint p, GLsizei cap, GLsizei *n, GLuint *o)
{
    Up *u = p < NOBJ ? ups[p] : NULL;
    int k = u ? u->nsh : 0;
    if (k > cap) k = cap;
    for (int i = 0; i < k; i++) o[i] = u->sh[i];
    if (n) *n = k;
}
