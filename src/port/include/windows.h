/* windows.h - the part of Win32 the desktop features (menus, photo mode, records,
 * settings) are written against, answered by win32.c on macOS and Android. */
#ifndef OR2_PORT_WINDOWS_H
#define OR2_PORT_WINDOWS_H
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <wchar.h>
#include "posix_compat.h"

typedef int BOOL; typedef uint8_t BYTE; typedef uint16_t WORD; typedef int32_t LONG; typedef uint32_t UINT, ULONG;
typedef int64_t LONGLONG; typedef uint64_t ULONGLONG; typedef float FLOAT; typedef wchar_t WCHAR; typedef int32_t HRESULT;
typedef uintptr_t WPARAM, ULONG_PTR; typedef intptr_t LPARAM, LRESULT; typedef void *HANDLE; typedef DWORD COLORREF;
typedef HANDLE HWND, HDC, HGDIOBJ, HBITMAP, HFONT, HBRUSH, HPEN, HMODULE, HINSTANCE, HMONITOR;
typedef wchar_t *LPWSTR; typedef const wchar_t *LPCWSTR; typedef const char *LPCSTR; typedef DWORD *LPDWORD; typedef void *LPVOID;
typedef union { struct { DWORD LowPart; LONG HighPart; }; LONGLONG QuadPart; } LARGE_INTEGER;
typedef union { struct { DWORD LowPart, HighPart; }; ULONGLONG QuadPart; } ULARGE_INTEGER;
typedef struct { DWORD dwLowDateTime, dwHighDateTime; } FILETIME;
typedef struct { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; } SYSTEMTIME;
typedef struct { LONG left, top, right, bottom; } RECT;
typedef struct { LONG x, y; } POINT;
typedef struct { LONG cx, cy; } SIZE;
typedef struct { FLOAT eM11, eM12, eM21, eM22, eDx, eDy; } XFORM;
typedef struct { DWORD biSize; LONG biWidth, biHeight; WORD biPlanes, biBitCount; DWORD biCompression, biSizeImage; LONG biXPelsPerMeter, biYPelsPerMeter; DWORD biClrUsed, biClrImportant; } BITMAPINFOHEADER;
typedef struct { BITMAPINFOHEADER bmiHeader; DWORD bmiColors[1]; } BITMAPINFO;
typedef struct { LONG lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight; BYTE lfItalic, lfUnderline, lfStrikeOut, lfCharSet, lfOutPrecision, lfClipPrecision, lfQuality, lfPitchAndFamily; WCHAR lfFaceName[32]; } LOGFONTW;
typedef struct { LONG tmHeight, tmAscent, tmDescent, tmInternalLeading, tmExternalLeading, tmAveCharWidth, tmMaxCharWidth, tmWeight; } TEXTMETRICW;
typedef struct { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime; DWORD nFileSizeHigh, nFileSizeLow; WCHAR cFileName[260]; } WIN32_FIND_DATAW;
typedef struct { HWND hwnd; UINT message; } MSG;
typedef struct { void *p; } SECURITY_ATTRIBUTES;
typedef DWORD (*LPTHREAD_START_ROUTINE)(void *);

#define WINAPI
#define CALLBACK
#define TRUE 1
#define FALSE 0
#define MAX_PATH 1024
#define INFINITE 0xFFFFFFFFu
#define WAIT_OBJECT_0 0u
#define WAIT_TIMEOUT 258u
#define WAIT_FAILED 0xFFFFFFFFu
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define INVALID_FILE_ATTRIBUTES 0xFFFFFFFFu
#define FILE_ATTRIBUTE_NORMAL 0x80u
#define FILE_ATTRIBUTE_DIRECTORY 0x10u
#define FILE_ATTRIBUTE_REPARSE_POINT 0x400u
#define FILE_ATTRIBUTE_HIDDEN 2u
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define PAGE_READWRITE 4
#define FILE_MAP_ALL_ACCESS 0xF001Fu
#define SYNCHRONIZE 0x100000u
#define TIMER_ALL_ACCESS 0x1F0003u
#define MOVEFILE_REPLACE_EXISTING 1
#define MOVEFILE_WRITE_THROUGH 8
#define ERROR_FILE_NOT_FOUND 2u
#define ERROR_ALREADY_EXISTS 183u
#define MB_OK 0
#define MB_ICONERROR 0x10
#define MB_ICONWARNING 0x30
#define SW_HIDE 0
#define SW_SHOWNOACTIVATE 4
#define GWL_STYLE (-16)
#define WS_VISIBLE 0x10000000
#define CP_UTF8 65001
#define CP_ACP 0
#define THREAD_PRIORITY_HIGHEST 2
#define QS_SENDMESSAGE 0x40
#define PM_NOREMOVE 0
#define S_OK 0
#define E_FAIL ((HRESULT)0x80004005)
#define SUCCEEDED(h) ((HRESULT)(h) >= 0)
#define FAILED(h) ((HRESULT)(h) < 0)
#define RGB(r, g, b) ((COLORREF)((BYTE)(r) | (WORD)(BYTE)(g) << 8 | (DWORD)(BYTE)(b) << 16))
#define GetRValue(c) ((BYTE)(c))
#define GetGValue(c) ((BYTE)((c) >> 8))
#define GetBValue(c) ((BYTE)((c) >> 16))
#ifndef max
#define max(a, b) ((a) > (b) ? (a) : (b))
#define min(a, b) ((a) < (b) ? (a) : (b))
#endif
#define IS_HIGH_SURROGATE(c) 0            /* wchar_t holds a whole character here */
#define IS_LOW_SURROGATE(c) 0
#define ZeroMemory(p, n) memset(p, 0, n)
#define YieldProcessor() __asm__ volatile("yield")
#define _wcsicmp wcscasecmp
#define _wcsnicmp wcsncasecmp
#define _putenv_s(n, v) setenv(n, v, 1)
#define _getpid getpid

#define FW_NORMAL 400
#define FW_MEDIUM 500
#define FW_SEMIBOLD 600
#define FW_BOLD 700
#define FW_HEAVY 900
#define DEFAULT_CHARSET 1
#define OUT_DEFAULT_PRECIS 0
#define CLIP_DEFAULT_PRECIS 0
#define ANTIALIASED_QUALITY 4
#define DEFAULT_PITCH 0
#define DIB_RGB_COLORS 0
#define TRANSPARENT 1
#define OBJ_FONT 6
#define NULL_PEN 8
#define PS_SOLID 0
#define GM_ADVANCED 2
#define MM_ANISOTROPIC 8
#define MWT_IDENTITY 1
#define TA_LEFT 0
#define TA_BASELINE 24
#define DT_LEFT 0
#define DT_CENTER 1
#define DT_RIGHT 2
#define DT_VCENTER 4
#define DT_WORDBREAK 0x10
#define DT_SINGLELINE 0x20
#define DT_NOPREFIX 0x800

typedef struct { pthread_mutex_t m; } SRWLOCK;
#define SRWLOCK_INIT { PTHREAD_MUTEX_INITIALIZER }
#define AcquireSRWLockExclusive(l) pthread_mutex_lock(&(l)->m)
#define ReleaseSRWLockExclusive(l) pthread_mutex_unlock(&(l)->m)
#define InterlockedExchange(p, v) __atomic_exchange_n((p), (LONG)(v), __ATOMIC_SEQ_CST)
#define InterlockedOr(p, v) __atomic_fetch_or((p), (LONG)(v), __ATOMIC_SEQ_CST)
#define InterlockedAnd(p, v) __atomic_fetch_and((p), (LONG)(v), __ATOMIC_SEQ_CST)
#define InterlockedIncrement(p) __atomic_add_fetch((p), 1, __ATOMIC_SEQ_CST)
static inline LONG InterlockedCompareExchange(volatile LONG *p, LONG v, LONG old)
{
    __atomic_compare_exchange_n(p, &old, v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return old;
}

DWORD GetLastError(void); void SetLastError(DWORD e);
DWORD GetCurrentProcessId(void); ULONGLONG GetTickCount64(void);
DWORD GetModuleFileNameA(HMODULE m, char *o, DWORD n); DWORD GetModuleFileNameW(HMODULE m, WCHAR *o, DWORD n);
HANDLE CreateEventA(void *s, BOOL manual, BOOL set, const char *name);
#define CreateEventW(a, b, c, d) CreateEventA(a, b, c, NULL)
BOOL SetEvent(HANDLE h); BOOL CloseHandle(HANDLE h); DWORD WaitForSingleObject(HANDLE h, DWORD ms);
HANDLE CreateThread(void *s, size_t stack, LPTHREAD_START_ROUTINE f, void *a, DWORD flags, DWORD *id);
BOOL GetExitCodeThread(HANDLE h, DWORD *o); BOOL SetThreadPriority(HANDLE h, int p);
HANDLE CreateWaitableTimerExW(void *s, const WCHAR *n, DWORD f, DWORD a);
BOOL SetWaitableTimer(HANDLE h, const LARGE_INTEGER *due, LONG period, void *f, void *a, BOOL resume);
HANDLE OpenProcess(DWORD a, BOOL i, DWORD pid);
HANDLE CreateFileMappingA(HANDLE f, void *s, DWORD p, DWORD hi, DWORD lo, const char *n);
HANDLE OpenFileMappingA(DWORD a, BOOL i, const char *n);
void *MapViewOfFile(HANDLE h, DWORD a, DWORD hi, DWORD lo, size_t n);
HANDLE CreateFileA(const char *p, DWORD access, DWORD share, void *s, DWORD how, DWORD attr, HANDLE t);
BOOL WriteFile(HANDLE h, const void *d, DWORD n, DWORD *done, void *o);
#define FlushFileBuffers(h) 1
BOOL CreateDirectoryW(const WCHAR *p, void *s); BOOL CreateDirectoryA(const char *p, void *s);
BOOL DeleteFileA(const char *p); BOOL DeleteFileW(const WCHAR *p);
BOOL MoveFileExA(const char *a, const char *b, DWORD f); BOOL MoveFileExW(const WCHAR *a, const WCHAR *b, DWORD f); BOOL MoveFileW(const WCHAR *a, const WCHAR *b);
DWORD GetFileAttributesA(const char *p); DWORD GetFileAttributesW(const WCHAR *p);
UINT GetTempFileNameW(const WCHAR *dir, const WCHAR *pre, UINT u, WCHAR *out);
HANDLE FindFirstFileW(const WCHAR *mask, WIN32_FIND_DATAW *d); BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW *d); BOOL FindClose(HANDLE h);
FILE *_wfopen(const WCHAR *p, const WCHAR *mode);
void GetLocalTime(SYSTEMTIME *t); void GetSystemTimeAsFileTime(FILETIME *t);
BOOL FileTimeToLocalFileTime(const FILETIME *a, FILETIME *b); BOOL FileTimeToSystemTime(const FILETIME *a, SYSTEMTIME *b);
int MultiByteToWideChar(UINT cp, DWORD f, const char *s, int n, WCHAR *o, int cap);
int WideCharToMultiByte(UINT cp, DWORD f, const WCHAR *s, int n, char *o, int cap, const char *d, BOOL *u);
DWORD CharUpperBuffW(WCHAR *s, DWORD n);
int MessageBoxA(HWND w, const char *text, const char *title, UINT f);
/* no windows of its own: there is one, SDL's */
#define ShowWindow(w, c) ((void)(w))
#define IsWindowVisible(w) 0
#define GetWindowLongW(w, i) 0
#define GetForegroundWindow() ((HWND)NULL)
static inline DWORD GetWindowThreadProcessId(HWND w, DWORD *pid) { (void)w; if (pid) *pid = 0; return 0; }

HDC CreateCompatibleDC(HDC d); BOOL DeleteDC(HDC d); BOOL DeleteObject(HGDIOBJ o);
HBITMAP CreateDIBSection(HDC d, const BITMAPINFO *i, UINT u, void **bits, HANDLE s, DWORD o);
HFONT CreateFontW(int h, int w, int e, int o, int weight, DWORD it, DWORD ul, DWORD so, DWORD cs, DWORD op, DWORD cp, DWORD q, DWORD pf, const WCHAR *face);
HFONT CreateFontIndirectW(const LOGFONTW *f);
HBRUSH CreateSolidBrush(COLORREF c); HPEN CreatePen(int style, int w, COLORREF c); HGDIOBJ GetStockObject(int i);
HGDIOBJ SelectObject(HDC d, HGDIOBJ o); HGDIOBJ GetCurrentObject(HDC d, UINT t); int GetObjectW(HGDIOBJ o, int n, void *out);
int SetBkMode(HDC d, int m); COLORREF SetTextColor(HDC d, COLORREF c); UINT SetTextAlign(HDC d, UINT a);
int SetGraphicsMode(HDC d, int m); BOOL SetWorldTransform(HDC d, const XFORM *x); BOOL ModifyWorldTransform(HDC d, const XFORM *x, DWORD m);
int SetMapMode(HDC d, int m); BOOL SetWindowExtEx(HDC d, int x, int y, SIZE *o); BOOL SetViewportExtEx(HDC d, int x, int y, SIZE *o);
int SaveDC(HDC d); BOOL RestoreDC(HDC d, int n); int IntersectClipRect(HDC d, int a, int b, int c, int e);
BOOL TextOutW(HDC d, int x, int y, const WCHAR *s, int n); int DrawTextW(HDC d, const WCHAR *s, int n, RECT *r, UINT f);
BOOL GetTextExtentPoint32W(HDC d, const WCHAR *s, int n, SIZE *o); BOOL GetTextMetricsW(HDC d, TEXTMETRICW *t);
int FillRect(HDC d, const RECT *r, HBRUSH b); BOOL Polygon(HDC d, const POINT *p, int n); BOOL RoundRect(HDC d, int a, int b, int c, int e, int w, int h);
#define GdiFlush() 1
#endif
