/* port_files.h - a way out of a lock in the game's own file queue.
 *
 * FileLoad_Ctrl (08122658) serves the first unfinished of 8 requests only, and
 * one file is open at a time (086EC380). If the request that has the file open
 * sits behind a newer one in an earlier slot, the newer waits for the file, the
 * older is never served again, and no more loads finish: the road ends where the
 * next stage should be. It takes a file that is still opening when a slot before
 * it gets reused, as at the end of SP's stage 14 (course 28 asks for sprites of
 * its own) when storage is slow or frames are fast. Then serve the older one.
 */
#include <SDL.h>
/* The game unpacks a loading file 16 KB at a time (081230B8), and only in what is left of
 * a frame's time. On a machine that never has any left, the file is never done and
 * the road ends as above. So when a file got nowhere in a frame, 2.5 ms go to it here.
 */
static void port_file_unpack(CPU *c)
{
    enum { FILE_ = 0x86ec380, REGARDLESS = 0x86ec43c, STEP = 0x81230b8, PHASE = 0x870b4c4, LEFT = 0x870b484, PIECES = 0x870b4b8 };
    static uint32_t was[3]; static int finishing; static uint32_t kept; static int told;
    if (finishing) { wr32(GVA(REGARDLESS), kept); finishing = 0; }
    if (!rd32(GVA(FILE_)) || rd32(GVA(FILE_ + 8)) != 7) { was[0] = ~0u; return; }
    const int starved = was[0] == rd32(GVA(PHASE)) && was[1] == rd32(GVA(LEFT)) && was[2] == rd32(GVA(PIECES));
    if (starved) {
        if (!told++) fprintf(stderr, "[files] frames have no time left to unpack: helping\n");
        const Uint64 end = SDL_GetPerformanceCounter() + SDL_GetPerformanceFrequency() / 400;
        while (rd32(GVA(PHASE)) != 4 && SDL_GetPerformanceCounter() < end) {
            const uint32_t left = rd32(GVA(LEFT)), phase = rd32(GVA(PHASE)), pieces = rd32(GVA(PIECES));
            uint32_t file = FILE_; CPU nested = *c;
            guest_call(&nested, STEP, &file, 1);
            if (left == rd32(GVA(LEFT)) && phase == rd32(GVA(PHASE)) && pieces == rd32(GVA(PIECES)) && phase != 2) break;   /* it waits for the disk */
        }
        /* unpacked: the game may close it, whatever the time */
        if (rd32(GVA(PHASE)) == 4) { kept = rd32(GVA(REGARDLESS)); wr32(GVA(REGARDLESS), 1); finishing = 1; }
    }
    was[0] = rd32(GVA(PHASE)); was[1] = rd32(GVA(LEFT)); was[2] = rd32(GVA(PIECES));
}
static void port_file_queue(CPU *c)
{
    port_file_unpack(c);
    enum { SLOTS = 0x86ec180, END = 0x86ec360, SIZE = 0x3c, OPEN = 0x86ec380, SERVE = 0x8122c72 };
    static int stuck;
    static int log = -1; static unsigned n;        /* OR2_FILES_LOG=1: the queue, every 2 seconds while it holds anything */
    if (log < 0) log = getenv("OR2_FILES_LOG") != NULL;
    if (log && n % 120 == 119 && rd32(GVA(OPEN))) { fprintf(stderr, "[files] file:"); for (int i = 0; i < 40; i++) fprintf(stderr, " %x", rd32(GVA(OPEN + 4u * (uint32_t)i))); fputc('\n', stderr); }
    if (log && ++n % 120 == 0) for (uint32_t a = SLOTS; a < END; a += SIZE) if (rd32(GVA(a)) && rd32(GVA(a + 8)) <= 2) {
        fprintf(stderr, "[files] open %x slot %x:", rd32(GVA(OPEN)), a);
        for (int i = 0; i < SIZE / 4; i++) fprintf(stderr, " %x", rd32(GVA(a + 4u * (uint32_t)i)));
        const uint32_t name = rd32(GVA(a + 0x18)); fprintf(stderr, " %.80s\n", name > 0x8000000 ? (const char *)GP(name) : "?");
    }
    uint32_t first = 0, holder = 0;
    if (rd32(GVA(OPEN))) for (uint32_t a = SLOTS; a < END; a += SIZE) {
        const uint32_t state = rd32(GVA(a + 8));
        if (!rd32(GVA(a)) || state > 2) continue;       /* free, or done */
        if (!first) first = a;
        if (state && rd32(GVA(a + 12)) == OPEN) holder = a;
    }
    if (!holder || holder == first || rd32(GVA(first + 8))) { stuck = 0; return; }
    if (++stuck < 3) return;
    if (stuck == 3) fprintf(stderr, "[files] queue locked: serving %.60s first\n", (const char *)GP(rd32(GVA(holder + 0x18))));
    CPU nested = *c;
    guest_call(&nested, SERVE, &holder, 1);
}
