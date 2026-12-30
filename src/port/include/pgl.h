/* pgl.h - the port's OpenGL. The game and the runtime speak desktop compatibility
 * GL (fixed function, ARB/NV assembly programs, a few GL 4.x calls). macOS stops at
 * GL 4.1 core and Android has GLES 3, neither of which has any of that, so every
 * gl* name here is pgl.c's own implementation on top of the host's real driver. */
#ifndef OR2_PGL_H
#define OR2_PGL_H
#ifndef GL_GLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES 1
#endif
#include <SDL_opengl.h>
#include <SDL_opengl_glext.h>
#include "pgl_names.h"
#ifndef GLAPIENTRY
#define GLAPIENTRY APIENTRY
#endif
int pgl_init(void);
void pgl_frame(void);            /* once per presented frame */
void pgl_attributes(void);       /* ask SDL for the context pgl needs */
/* GLEW's feature flags, as pgl.c answers them. */
#define GLEW_OK 0
#define glewInit pgl_init
#define GLEW_VERSION_4_2 0       /* immutable compressed storage, gather offsets */
#define GLEW_VERSION_4_3 0
#define GLEW_VERSION_4_5 1       /* the DSA queries are emulated */
#define GLEW_ARB_compatibility 1
#define GLEW_ARB_vertex_program 1
#define GLEW_ARB_fragment_program 1
#define GLEW_NV_vertex_program2 0
#define GLEW_NV_fragment_program2 0
#define GLEW_NV_shading_rate_image 0
#define GLEW_KHR_debug 0
extern int pgl_has_aniso;
#define GLEW_EXT_texture_filter_anisotropic pgl_has_aniso
#endif
