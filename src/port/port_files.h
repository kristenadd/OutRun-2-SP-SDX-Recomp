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
static void port_file_queue(CPU *c)
{
    enum { SLOTS = 0x86ec180, END = 0x86ec360, SIZE = 0x3c, OPEN = 0x86ec380, SERVE = 0x8122c72 };
    static int stuck;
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
