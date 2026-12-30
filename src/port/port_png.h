/* port_png.h - photo_mode.h's PNG writer: 24-bit BGR rows, zlib. */
#include <zlib.h>
static void png_chunk(FILE *f, const char *type, const uint8_t *d, uint32_t n)
{
    uint8_t h[8] = { (uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n };
    memcpy(h + 4, type, 4);
    uint32_t c = (uint32_t)crc32(crc32(0, h + 4, 4), d, n);
    uint8_t e[4] = { (uint8_t)(c >> 24), (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c };
    fwrite(h, 1, 8, f); if (n) fwrite(d, 1, n, f); fwrite(e, 1, 4, f);
}
static HRESULT photo_write_png(const wchar_t *path, unsigned width, unsigned height, BYTE *px)
{
    size_t row = (size_t)width * 3 + 1;
    uLongf size = compressBound(row * height);
    uint8_t *raw = malloc(row * height), *z = malloc(size);
    int ok = 0;
    if (raw && z) {
        for (unsigned y = 0; y < height; y++) {
            uint8_t *o = raw + y * row; const uint8_t *s = px + (size_t)y * width * 3;
            *o++ = 1;                                       /* Sub filter */
            for (unsigned x = 0; x < width; x++, s += 3, o += 3) for (int c = 0; c < 3; c++) o[c] = (uint8_t)(s[2 - c] - (x ? s[2 - c - 3] : 0));
        }
        FILE *f = compress2(z, &size, raw, row * height, 6) == Z_OK ? _wfopen(path, L"wb") : NULL;
        if (f) {
            uint8_t h[13] = { (uint8_t)(width >> 24), (uint8_t)(width >> 16), (uint8_t)(width >> 8), (uint8_t)width,
                (uint8_t)(height >> 24), (uint8_t)(height >> 16), (uint8_t)(height >> 8), (uint8_t)height, 8, 2, 0, 0, 0 };
            fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
            png_chunk(f, "IHDR", h, 13); png_chunk(f, "IDAT", z, (uint32_t)size); png_chunk(f, "IEND", NULL, 0);
            ok = !ferror(f);
            if (fclose(f)) ok = 0;
        }
    }
    free(raw); free(z);
    return ok ? S_OK : E_FAIL;
}
