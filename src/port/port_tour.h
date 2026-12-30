/* port_tour.h - OR2_TOUR=3 or 4: a drive through all 15 stages in one race (the
 * game's continuous mode, OutRun2 SP's stages or OutRun2's), with the timer held
 * and the car steered along the road. Each stage reports memory and programs.
 * For tests, with race.sh's keys to get through the menus. */
#ifdef __APPLE__
#include <mach/mach.h>
#endif
static int tour_on(void) { static int t = -1; if (t < 0) t = env_int("OR2_TOUR", 0); return t; }
static double tour_mb(void)
{
#ifdef __APPLE__
    task_vm_info_data_t i; mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    return task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&i, &n) ? 0 : (double)i.phys_footprint / 1048576.;
#else
    char l[256]; long kb = 0; FILE *f = fopen("/proc/self/smaps_rollup", "r");
    while (f && fgets(l, sizeof l, f)) if (sscanf(l, "Pss: %ld", &kb) == 1) break;
    if (f) fclose(f);
    return (double)kb / 1024.;
#endif
}
extern _Atomic int pgl_mem_ask;
/* The end of a stage's loading has to run at the game's own pace: its file queue
 * locks up if frames outrun the 60 Hz file service. */
static int tour_loading(void) { const uint32_t st = rd32(GVA(0x8264540)); return tour_on() && st >= 0xb && st < 0x12 && !getenv("OR2_TOUR_FAST"); }
#define TOUR_CAR GVA(0x8279da0)
static int tour_steer(void)
{
    if (!tour_on() || !inRace()) return 0;
    float mid = rdf32(TOUR_CAR + 0x424);       /* metres from the middle of the road */
    const float wide = rdf32(TOUR_CAR + 0x420) - rdf32(TOUR_CAR + 0x41c);
    /* the road may part around an island: keep to one side. SP's stage 14 parts left and right of a lake. */
    if (wide > 20) mid -= 8;
    else if (tour_on() == 3 && rd32(TOUR_CAR + 0x70) == 13 && (int16_t)rd16(TOUR_CAR + 0x6c) > 545 && wide > 14) mid -= 5.5f;
    static float was; float d = mid - was; was = mid;
    if (d > 1 || d < -1) d = 0;                      /* the road itself changed width */
    static float gain; if (!gain) gain = (float)env_int("OR2_TOUR_STEER", 100) * .01f;
    float v = -(mid * 2500.f + d * 60000.f) * gain;
    static int slow;                                 /* nose against a wall: turn on the spot, one way and then the other */
    slow = rdf32(TOUR_CAR + 0x3a0) < 0.35f ? slow + 1 : 0;
    if (slow > 300) return (slow / 300) & 1 ? 32000 : -32000;
    return v > 32000 ? 32000 : v < -32000 ? -32000 : (int)v;
}
/* Full gas everywhere, but for SP's stage 14: the fork at its end has to be taken slowly. */
static int tour_gas(int v)
{
    if (tour_on() != 3 || !inRace() || rd32(TOUR_CAR + 0x70) != 13) return v;
    const int cs = (int16_t)rd16(TOUR_CAR + 0x6c);
    return cs > 470 && cs < 620 && rdf32(TOUR_CAR + 0x3a0) > 0.7f ? 0 : v;
}
static void tour_frame(void)
{
    static int stage = -1, seen, ended;
    if (!tour_on()) return;
    if (!inRace()) {
        wr8(GVA(0x824d9c9), (uint8_t)tour_on());      /* the menus' record: they load the courses by it */
        wr32(GVA(0x8303d04), (uint32_t)tour_on());
        if (seen && ++ended == 300) { fprintf(stderr, "[tour] over after %d stages, mode %u\n", seen, rd32(GVA(0x8303cf4))); pgl_mem_ask = 1; }
        if (ended == 420) host_quit();
        return;
    }
    wr32(GVA(0x830b748), 99 * 60);
    int s = (int)rd32(TOUR_CAR + 0x70);
    if (s != stage || g_frame % 1800 == 0) {
        if (s != stage) seen++;
        stage = s;
        fprintf(stderr, "[tour] f%u version %u stage %d (%d seen): process %.0f MB\n", g_frame, rd32(GVA(0x8303d04)), s + 1, seen, tour_mb());
        pgl_mem_ask = 1;
    }
    if (getenv("OR2_TOUR_LOG") && g_frame % 60 == 0)
        fprintf(stderr, "[road] f%u stage %d at %d, %.1f m from the middle of %.1f, speed %.1f; next stage's loader %x\n", g_frame, s + 1, (int16_t)rd16(TOUR_CAR + 0x6c),
                rdf32(TOUR_CAR + 0x424), rdf32(TOUR_CAR + 0x420) - rdf32(TOUR_CAR + 0x41c), rdf32(TOUR_CAR + 0x3a0), rd32(GVA(0x8264540)));
}
