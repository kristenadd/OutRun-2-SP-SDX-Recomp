#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* f: 0x83F0-0x83F3, DXT1 to DXT5 */
void pgl_bc_block(uint32_t f, const uint8_t *s, uint8_t (*rgba)[4]);
void bc_astc_init(void);
void bc_astc_block(uint32_t f, const uint8_t *s, uint8_t *astc16);
#define BC_CUBE 0x10000u         /* added to f in a cube's keys */
uint64_t bc_hash(const void *p, size_t n, uint32_t f, uint32_t w, uint32_t h);

/* The texture pack: a header, entries sorted by key (the hash of the largest
 * picture's DXT data), then every picture's ASTC blocks, largest first. */
typedef struct { char magic[8]; uint32_t count, reserved; } AstcPack;              /* "OR2ASTC1" */
typedef struct { uint64_t key, offset; uint16_t w, h; uint8_t block, levels, pad[2]; } AstcEntry;
#ifdef __cplusplus
}
#endif
