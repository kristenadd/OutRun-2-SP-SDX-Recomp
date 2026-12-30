/* port.h - forced into every runtime file (-include): file names written for
 * Windows, with backslashes and "..", work in the ordinary C file calls. */
#ifndef OR2_PORT_H
#define OR2_PORT_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
const char *port_path(const char *p, char *out, size_t cap);
FILE *port_fopen(const char *p, const char *mode);
int port_remove(const char *p);
int port_rename(const char *a, const char *b);
#ifndef PORT_IMPL
#define SDL_GL_SwapWindow port_swap_window     /* declared under this name by SDL.h */
#define fopen(p, m) port_fopen(p, m)
#define remove(p) port_remove(p)
#define rename(a, b) port_rename(a, b)
#ifdef __ANDROID__
#include <unistd.h>
#define exit(c) port_exit(c)
#define _exit(c) port_exit(c)
#endif
#endif
/* Where settings, records, photos and music live (no trailing slash). */
const char *port_data_dir(void);
#ifdef __ANDROID__
void port_exit(int code) __attribute__((noreturn));
void port_cabinet_start(void);
#endif
#endif
