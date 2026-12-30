/* astcpack - makes the texture pack. prepare_android.py unpacks the game's
 * bundles into <in> and calls: astcpack <in> <out> [quality]
 * in: records of u32 dxt, w, h, levels, cube and the DXT data of all levels.
 * With "test" as <out> it measures the port's own block converter instead. */
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <thread>
#include <vector>
#include "astcenc.h"
#include "../bc_astc.h"
typedef std::vector<uint8_t> Bytes;
struct Rec { uint32_t f, w, h, n, cube; const uint8_t *d; };
struct Out { uint64_t key; int block, w, h, levels; Bytes data; double db; };
static const int SIZE[3] = { 6, 5, 4 };
static const astcenc_swizzle SW = { ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A };
static size_t dxt_size(uint32_t f, int w, int h) { return (size_t)((w + 3) / 4) * (size_t)((h + 3) / 4) * (f <= 0x83F1 ? 8 : 16); }
static Bytes decode(uint32_t f, int w, int h, const uint8_t *s)
{
    Bytes o((size_t)w * h * 4); uint8_t px[16][4];
    for (int y = 0; y < h; y += 4) for (int x = 0; x < w; x += 4, s += f <= 0x83F1 ? 8 : 16) {
        pgl_bc_block(f, s, px);
        for (int j = 0; j < 4 && y + j < h; j++) for (int i = 0; i < 4 && x + i < w; i++) memcpy(&o[((size_t)(y + j) * w + x + i) * 4], px[j * 4 + i], 4);
    }
    return o;
}
static double psnr(const Bytes &a, const Bytes &b)
{
    double e = 0; size_t n = a.size() / 4;
    for (size_t i = 0; i < n; i++) {
        double al = a[i * 4 + 3] / 255.0;
        for (int k = 0; k < 4; k++) { double d = (double)a[i * 4 + k] - b[i * 4 + k]; e += d * d * (k < 3 ? al : 1); }      /* unseen colour does not count */
    }
    return e == 0 ? 99 : 10 * std::log10(255.0 * 255.0 * 4 * n / e);
}
struct Coder {
    astcenc_context *c[3];
    Coder(float q) { for (int i = 0; i < 3; i++) { astcenc_config k; astcenc_config_init(ASTCENC_PRF_LDR, SIZE[i], SIZE[i], 1, q, 0, &k); if (astcenc_context_alloc(&k, 1, &c[i])) abort(); } }
    ~Coder() { for (auto x : c) astcenc_context_free(x); }
    Bytes enc(int k, Bytes &px, int w, int h)
    {
        int b = SIZE[k]; Bytes o((size_t)((w + b - 1) / b) * ((h + b - 1) / b) * 16);
        void *p = px.data(); astcenc_image im = { (unsigned)w, (unsigned)h, 1, ASTCENC_TYPE_U8, &p };
        if (astcenc_compress_image(c[k], &im, &SW, o.data(), o.size(), 0)) abort();
        astcenc_compress_reset(c[k]); return o;
    }
    Bytes dec(int k, const Bytes &d, int w, int h)
    {
        Bytes o((size_t)w * h * 4); void *p = o.data(); astcenc_image im = { (unsigned)w, (unsigned)h, 1, ASTCENC_TYPE_U8, &p };
        if (astcenc_decompress_image(c[k], d.data(), d.size(), &im, &SW, 0)) abort();
        astcenc_decompress_reset(c[k]); return o;
    }
};
int main(int argc, char **argv)
{
    if (argc < 3) return fprintf(stderr, "astcpack <in> <out>|test [quality]\n"), 2;
    FILE *f = fopen(argv[1], "rb"); if (!f) return perror(argv[1]), 1;
    fseek(f, 0, SEEK_END); Bytes in((size_t)ftell(f)); rewind(f); if (fread(in.data(), 1, in.size(), f) != in.size()) return 1; fclose(f);
    const bool test = !strcmp(argv[2], "test"); const float quality = argc > 3 ? (float)atof(argv[3]) : 60;
    bc_astc_init();
    std::vector<Rec> r;
    for (size_t o = 0; o + 20 <= in.size();) {
        uint32_t h[5]; memcpy(h, &in[o], 20); o += 20;
        r.push_back({ h[0], h[1], h[2], h[3], h[4], &in[o] });
        int w = (int)h[1], y = (int)h[2]; for (uint32_t l = 0; l < h[3]; l++) { o += dxt_size(h[0], w, y); w = std::max(1, w / 2); y = std::max(1, y / 2); }
    }
    std::vector<Out> out(r.size()); std::atomic<size_t> next{0}; std::vector<std::thread> th;
    for (unsigned t = 0; t < std::max(1u, std::thread::hardware_concurrency() * 3 / 4); t++) th.emplace_back([&] {
        Coder c(quality);
        for (size_t i; (i = next++) < r.size();) {
            const Rec &x = r[i]; Out &o = out[i]; int w = (int)x.w, h = (int)x.h;
            o.key = bc_hash(x.d, dxt_size(x.f, w, h), x.f | (x.cube ? BC_CUBE : 0), x.w, x.h); o.w = w; o.h = h; o.levels = (int)x.n;
            Bytes px = decode(x.f, w, h, x.d);
            if (test) {
                Bytes a((size_t)((w + 3) / 4) * ((h + 3) / 4) * 16); int bs = x.f <= 0x83F1 ? 8 : 16;
                for (size_t b = 0; b < a.size() / 16; b++) bc_astc_block(x.f, x.d + b * bs, &a[b * 16]);
                o.db = psnr(px, c.dec(2, a, w, h)); o.block = 4; continue;
            }
            /* the largest block that keeps the picture; both sides of a cube must agree, so those take 4 */
            int k = x.cube ? 2 : 0; Bytes e;
            for (;; k++) { e = c.enc(k, px, w, h); o.db = psnr(px, c.dec(k, e, w, h)); if (k == 2 || o.db >= 40) break; }
            o.block = SIZE[k]; o.data = std::move(e);
            const uint8_t *s = x.d;
            for (uint32_t l = 1; l < x.n; l++) {
                s += dxt_size(x.f, w, h); w = std::max(1, w / 2); h = std::max(1, h / 2);
                px = decode(x.f, w, h, s); e = c.enc(k, px, w, h); o.data.insert(o.data.end(), e.begin(), e.end());
            }
        }
    });
    for (auto &t : th) t.join();
    std::map<int, int> n; std::vector<double> db; for (auto &o : out) { n[o.block]++; db.push_back(o.db); }
    std::sort(db.begin(), db.end());
    if (!db.empty()) printf("%zu textures, quality dB: worst %.1f, 1%% %.1f, 10%% %.1f, median %.1f\n", db.size(), db[0], db[db.size() / 100], db[db.size() / 10], db[db.size() / 2]);
    if (test) { for (size_t i = 0; i < out.size(); i++) if (out[i].db < 30) printf("  low %.1f: %#x %dx%d record %zu\n", out[i].db, r[i].f, out[i].w, out[i].h, i); return 0; }
    /* the same first picture twice: keep the one with more levels */
    std::sort(out.begin(), out.end(), [](const Out &a, const Out &b) { return a.key != b.key ? a.key < b.key : a.levels > b.levels; });
    out.erase(std::unique(out.begin(), out.end(), [](const Out &a, const Out &b) { return a.key == b.key; }), out.end());
    if (!(f = fopen(argv[2], "wb"))) return perror(argv[2]), 1;
    AstcPack hd = { { 'O','R','2','A','S','T','C','1' }, (uint32_t)out.size(), 0 }; fwrite(&hd, sizeof hd, 1, f);
    uint64_t at = sizeof hd + out.size() * sizeof(AstcEntry);
    for (auto &o : out) { AstcEntry e = { o.key, at, (uint16_t)o.w, (uint16_t)o.h, (uint8_t)o.block, (uint8_t)o.levels, { 0, 0 } }; fwrite(&e, sizeof e, 1, f); at += o.data.size(); }
    for (auto &o : out) fwrite(o.data.data(), 1, o.data.size(), f);
    if (fclose(f)) return perror(argv[2]), 1;
    printf("blocks: 6x6 %d, 5x5 %d, 4x4 %d; pack %.1f MB from %.1f MB of DXT\n", n[6], n[5], n[4], at / 1048576.0, in.size() / 1048576.0);
}
