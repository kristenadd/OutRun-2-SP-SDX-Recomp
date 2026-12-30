/* port_hdr.h - stands in for or2_hdr.h: one SDR window, presented by the GL
 * swap. The names the rest of the runtime reads stay, saying "not in use". */
enum { PRESENT_HDR = 1, PRESENT_SPLIT_SDR = 2 };
static struct { HWND child; int state, w, h, backDirect; void *swap, *spareObj; } hdr;
static struct { HANDLE done; int pending, paired; HRESULT result; Uint64 midStamp, stamp, midDue, midSubmit; UINT midCount; unsigned timer, score; LONG packet; } flip;
static struct { Uint64 ready, due, submit; } frameClock;
static int allowOverlap;
static GLuint directSource, deferredMid;
static void or2_fxaa(GLuint interpolated, int direct);
static int ensureWorker(void) { return 0; }
static const wchar_t *hdrStatus(void) { return L"SDR   /   HDR unavailable"; }
static void hdrFree(void) { memset(&hdr, 0, sizeof hdr); }
static int hdrPresent(int w, int h, int *limit) { (void)w; (void)h; (void)limit; return 0; }
int or2_stream_race(void) { return 0; }
