/* What a translated ARB program needs fed (arbprog.c -> pgl_prog.c). */
#ifndef OR2_ARBINFO_H
#define OR2_ARBINFO_H
typedef struct {
    int nmat;
    struct { int which, index, mod; } mat[16];  /* 0 mvp 1 modelview 2 projection 3 texture; mod 1 inverse 2 transpose 3 both */
    int env_hi, local_hi;
    int tex_target[16];                         /* 1 1D 2 2D 3 3D 4 cube 5 rect 6 shadow2D */
    int nlit, lit_idx[16];
    float lit[16][4];
    char err[200];
} ArbInfo;
char *arb_translate_info(int stage, const char *src, ArbInfo *out);
#endif
