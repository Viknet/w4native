// SPDX-License-Identifier: ISC
// Windows player: the Win32, COM (WASAPI) and XInput declarations it uses,
// written out here so no Windows SDK is needed (kernel32's are in w4sys.h).
// Import libraries come from lib/*.def.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "w4sys.h"

typedef void*      HWND;
typedef void*      HDC;
typedef void*      HINSTANCE;
typedef void*      HICON;
typedef void*      HCURSOR;
typedef void*      HBRUSH;
typedef void*      HMENU;
typedef void*      HMONITOR;
typedef void*      HDROP;
typedef void*      HGDIOBJ;
typedef uintptr_t  WPARAM;
typedef intptr_t   LPARAM;
typedef intptr_t   LRESULT;
typedef int32_t    HRESULT;
typedef int16_t    SHORT;
typedef uint16_t   ATOM;
typedef LRESULT (*WNDPROC) (HWND, UINT, WPARAM, LPARAM);

typedef struct { LONG x, y; } POINT;
typedef struct { LONG left, top, right, bottom; } RECT;

typedef struct {
    UINT      cbSize, style;
    WNDPROC   lpfnWndProc;
    int       cbClsExtra, cbWndExtra;
    HINSTANCE hInstance;
    HICON     hIcon;
    HCURSOR   hCursor;
    HBRUSH    hbrBackground;
    const WCHAR* lpszMenuName;
    const WCHAR* lpszClassName;
    HICON     hIconSm;
} WNDCLASSEXW;

typedef struct {
    HWND   hwnd;
    UINT   message;
    WPARAM wParam;
    LPARAM lParam;
    DWORD  time;
    POINT  pt;
    DWORD  lPrivate;
} MSG;

typedef struct {
    HDC  hdc;
    BOOL fErase;
    RECT rcPaint;
    BOOL fRestore, fIncUpdate;
    BYTE rgbReserved[32];
} PAINTSTRUCT;

typedef struct {
    UINT  length, flags, showCmd;
    POINT ptMinPosition, ptMaxPosition;
    RECT  rcNormalPosition;
    RECT  rcDevice;
} WINDOWPLACEMENT;

typedef struct {
    DWORD cbSize;
    RECT  rcMonitor, rcWork;
    DWORD dwFlags;
} MONITORINFO;

typedef struct {
    POINT ptReserved, ptMaxSize, ptMaxPosition, ptMinTrackSize, ptMaxTrackSize;
} MINMAXINFO;

typedef struct {
    DWORD biSize;
    LONG  biWidth, biHeight;
    WORD  biPlanes, biBitCount;
    DWORD biCompression, biSizeImage;
    LONG  biXPelsPerMeter, biYPelsPerMeter;
    DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER;

typedef struct {
    BITMAPINFOHEADER bmiHeader;
    DWORD            bmiColors[1];
} BITMAPINFO;

typedef struct {
    DWORD        lStructSize;
    HWND         hwndOwner;
    HINSTANCE    hInstance;
    const WCHAR* lpstrFilter;
    WCHAR*       lpstrCustomFilter;
    DWORD        nMaxCustFilter, nFilterIndex;
    WCHAR*       lpstrFile;
    DWORD        nMaxFile;
    WCHAR*       lpstrFileTitle;
    DWORD        nMaxFileTitle;
    const WCHAR* lpstrInitialDir;
    const WCHAR* lpstrTitle;
    DWORD        Flags;
    WORD         nFileOffset, nFileExtension;
    const WCHAR* lpstrDefExt;
    LPARAM       lCustData;
    void*        lpfnHook;
    const WCHAR* lpTemplateName;
    void*        pvReserved;
    DWORD        dwReserved, FlagsEx;
} OPENFILENAMEW;

// dwmapi.h declares this with 1-byte packing.
typedef struct __attribute__((packed)) {
    UINT32    cbSize;
    struct { UINT32 num, den; } rateRefresh;
    ULONGLONG qpcRefreshPeriod;
    struct { UINT32 num, den; } rateCompose;
    ULONGLONG qpcVBlank, cRefresh;
    UINT      cDXRefresh;
    ULONGLONG qpcCompose, cFrame;
    UINT      cDXPresent;
    ULONGLONG cRefreshFrame, cFrameSubmitted;
    UINT      cDXPresentSubmitted;
    ULONGLONG cFrameConfirmed;
    UINT      cDXPresentConfirmed;
    ULONGLONG cRefreshConfirmed;
    UINT      cDXRefreshConfirmed;
    ULONGLONG cFramesLate;
    UINT      cFramesOutstanding;
    ULONGLONG cFrameDisplayed, qpcFrameDisplayed, cRefreshFrameDisplayed, cFrameComplete, qpcFrameComplete,
              cFramePending, qpcFramePending, cFramesDisplayed, cFramesComplete, cFramesPending,
              cFramesAvailable, cFramesDropped, cFramesMissed, cRefreshNextDisplayed, cRefreshNextPresented,
              cRefreshesDisplayed, cRefreshesPresented, cRefreshStarted, cPixelsReceived, cPixelsDrawn,
              cBuffersEmpty;
} DWM_TIMING_INFO;
_Static_assert(sizeof(DWM_TIMING_INFO) == 292, "DWM_TIMING_INFO layout");

// --- constants ---------------------------------------------------------------
#define CS_VREDRAW            0x0001
#define CS_HREDRAW            0x0002
#define CS_OWNDC              0x0020
#define WS_OVERLAPPEDWINDOW   0x00CF0000u
#define WS_POPUP              0x80000000u
#define WS_VISIBLE            0x10000000u
#define WS_EX_ACCEPTFILES     0x00000010u
#define GWL_STYLE             (-16)
#define CW_USEDEFAULT         ((int)0x80000000)
#define SW_SHOW               5
#define SWP_NOSIZE            0x0001
#define SWP_NOMOVE            0x0002
#define SWP_NOZORDER          0x0004
#define SWP_NOACTIVATE        0x0010
#define SWP_FRAMECHANGED      0x0020
#define SWP_NOOWNERZORDER     0x0200
#define HWND_TOP              ((HWND)0)
#define MONITOR_DEFAULTTONEAREST 2
#define PM_REMOVE             1
#define QS_ALLINPUT           0x04FF
#define MWMO_INPUTAVAILABLE   0x0004
#define IDC_ARROW             ((const WCHAR*)(uintptr_t)32512)
#define IDI_APPLICATION       ((const WCHAR*)(uintptr_t)32512)
#define BLACKNESS             0x00000042u
#define COLORONCOLOR          3
#define DIB_RGB_COLORS        0
#define SRCCOPY               0x00CC0020u
#define BI_RGB                0
#define VK_CONTROL            0x11
#define VK_F4                 0x73

#define WM_DESTROY            0x0002
#define WM_SIZE               0x0005
#define WM_SETFOCUS           0x0007
#define WM_KILLFOCUS          0x0008
#define WM_PAINT              0x000F
#define WM_CLOSE              0x0010
#define WM_QUIT               0x0012
#define WM_ERASEBKGND         0x0014
#define WM_ACTIVATEAPP        0x001C
#define WM_GETMINMAXINFO      0x0024
#define WM_KEYDOWN            0x0100
#define WM_KEYUP              0x0101
#define WM_CHAR               0x0102
#define WM_SYSKEYDOWN         0x0104
#define WM_SYSKEYUP           0x0105
#define WM_SYSCHAR            0x0106
#define WM_SYSCOMMAND         0x0112
#define WM_TIMER              0x0113
#define WM_MOUSEMOVE          0x0200
#define WM_LBUTTONDOWN        0x0201
#define WM_LBUTTONUP          0x0202
#define WM_RBUTTONDOWN        0x0204
#define WM_RBUTTONUP          0x0205
#define WM_MBUTTONDOWN        0x0207
#define WM_MBUTTONUP          0x0208
#define WM_CAPTURECHANGED     0x0215
#define WM_ENTERSIZEMOVE      0x0231
#define WM_EXITSIZEMOVE       0x0232
#define WM_DROPFILES          0x0233
#define WM_DPICHANGED         0x02E0
#define SC_KEYMENU            0xF100

#define OFN_NOCHANGEDIR       0x00000008
#define OFN_PATHMUSTEXIST     0x00000800
#define OFN_FILEMUSTEXIST     0x00001000
#define OFN_EXPLORER          0x00080000

#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 ((HANDLE)(intptr_t)-4)
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#define TIMER_ALL_ACCESS      0x001F0003

// --- user32 ------------------------------------------------------------------
W4_IMPORT ATOM    WINAPI RegisterClassExW (const WNDCLASSEXW* wc);
W4_IMPORT HWND    WINAPI CreateWindowExW (DWORD exStyle, const WCHAR* cls, const WCHAR* title, DWORD style, int x, int y,
                                          int w, int h, HWND parent, HMENU menu, HINSTANCE inst, void* param);
W4_IMPORT LRESULT WINAPI DefWindowProcW (HWND h, UINT msg, WPARAM w, LPARAM l);
W4_IMPORT BOOL    WINAPI DestroyWindow (HWND h);
W4_IMPORT BOOL    WINAPI ShowWindow (HWND h, int cmd);
W4_IMPORT BOOL    WINAPI PeekMessageW (MSG* m, HWND h, UINT min, UINT max, UINT remove);
W4_IMPORT LRESULT WINAPI DispatchMessageW (const MSG* m);
W4_IMPORT DWORD   WINAPI MsgWaitForMultipleObjectsEx (DWORD n, const HANDLE* handles, DWORD ms, DWORD wake, DWORD flags);
W4_IMPORT HDC     WINAPI GetDC (HWND h);
W4_IMPORT int     WINAPI ReleaseDC (HWND h, HDC dc);
W4_IMPORT HDC     WINAPI BeginPaint (HWND h, PAINTSTRUCT* ps);
W4_IMPORT BOOL    WINAPI EndPaint (HWND h, const PAINTSTRUCT* ps);
W4_IMPORT BOOL    WINAPI GetClientRect (HWND h, RECT* r);
W4_IMPORT BOOL    WINAPI SetWindowTextW (HWND h, const WCHAR* text);
W4_IMPORT HCURSOR WINAPI LoadCursorW (HINSTANCE inst, const WCHAR* name);
W4_IMPORT HICON   WINAPI LoadIconW (HINSTANCE inst, const WCHAR* name);
W4_IMPORT LONG_PTR WINAPI GetWindowLongPtrW (HWND h, int index);
W4_IMPORT LONG_PTR WINAPI SetWindowLongPtrW (HWND h, int index, LONG_PTR value);
W4_IMPORT BOOL    WINAPI SetWindowPos (HWND h, HWND after, int x, int y, int w, int hgt, UINT flags);
W4_IMPORT BOOL    WINAPI GetWindowPlacement (HWND h, WINDOWPLACEMENT* wp);
W4_IMPORT BOOL    WINAPI SetWindowPlacement (HWND h, const WINDOWPLACEMENT* wp);
W4_IMPORT HMONITOR WINAPI MonitorFromWindow (HWND h, DWORD flags);
W4_IMPORT BOOL    WINAPI GetMonitorInfoW (HMONITOR m, MONITORINFO* mi);
W4_IMPORT BOOL    WINAPI AdjustWindowRectEx (RECT* r, DWORD style, BOOL menu, DWORD exStyle);
W4_IMPORT HWND    WINAPI SetCapture (HWND h);
W4_IMPORT BOOL    WINAPI ReleaseCapture (void);
W4_IMPORT uintptr_t WINAPI SetTimer (HWND h, uintptr_t id, UINT ms, void* fn);
W4_IMPORT BOOL    WINAPI KillTimer (HWND h, uintptr_t id);
W4_IMPORT SHORT   WINAPI GetKeyState (int vk);
W4_IMPORT BOOL    WINAPI SetForegroundWindow (HWND h);
W4_IMPORT BOOL    WINAPI SetProcessDPIAware (void);

// --- gdi32 -------------------------------------------------------------------
W4_IMPORT int     WINAPI StretchDIBits (HDC dc, int x, int y, int w, int h, int sx, int sy, int sw, int sh,
                                        const void* bits, const BITMAPINFO* bmi, UINT usage, DWORD rop);
W4_IMPORT int     WINAPI SetStretchBltMode (HDC dc, int mode);
W4_IMPORT BOOL    WINAPI PatBlt (HDC dc, int x, int y, int w, int h, DWORD rop);
W4_IMPORT BOOL    WINAPI GdiFlush (void);

// --- shell32, comdlg32, dwmapi, ole32 ----------------------------------------
W4_IMPORT void    WINAPI DragAcceptFiles (HWND h, BOOL accept);
W4_IMPORT UINT    WINAPI DragQueryFileW (HDROP drop, UINT index, WCHAR* out, UINT size);
W4_IMPORT void    WINAPI DragFinish (HDROP drop);
W4_IMPORT BOOL    WINAPI GetOpenFileNameW (OPENFILENAMEW* ofn);
W4_IMPORT HRESULT WINAPI DwmGetCompositionTimingInfo (HWND h, DWM_TIMING_INFO* info);
W4_IMPORT HRESULT WINAPI CoInitializeEx (void* reserved, DWORD flags);
W4_IMPORT void    WINAPI CoUninitialize (void);
W4_IMPORT HRESULT WINAPI CoCreateInstance (const void* clsid, void* outer, DWORD ctx, const void* iid, void** out);
#define COINIT_APARTMENTTHREADED 2
#define CLSCTX_ALL               0x17

// --- WASAPI (COM, called through the vtables) ---------------------------------
typedef struct { uint32_t d1; uint16_t d2, d3; uint8_t d4[8]; } GUID;

typedef struct __attribute__((packed)) {
    WORD  wFormatTag, nChannels;
    DWORD nSamplesPerSec, nAvgBytesPerSec;
    WORD  nBlockAlign, wBitsPerSample, cbSize;
} WAVEFORMATEX;

#define AUDCLNT_STREAMFLAGS_EVENTCALLBACK     0x00040000
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM    0x80000000

typedef struct IMMDeviceEnumerator IMMDeviceEnumerator;
typedef struct IMMDevice IMMDevice;
typedef struct IAudioClient IAudioClient;
typedef struct IAudioRenderClient IAudioRenderClient;

struct IMMDeviceEnumerator { const struct {
    HRESULT (*QueryInterface) (IMMDeviceEnumerator*, const GUID*, void**);
    ULONG_PTR (*AddRef) (IMMDeviceEnumerator*);
    ULONG_PTR (*Release) (IMMDeviceEnumerator*);
    HRESULT (*EnumAudioEndpoints) (IMMDeviceEnumerator*, int, DWORD, void**);
    HRESULT (*GetDefaultAudioEndpoint) (IMMDeviceEnumerator*, int flow, int role, IMMDevice** out);
}* v; };

struct IMMDevice { const struct {
    HRESULT (*QueryInterface) (IMMDevice*, const GUID*, void**);
    ULONG_PTR (*AddRef) (IMMDevice*);
    ULONG_PTR (*Release) (IMMDevice*);
    HRESULT (*Activate) (IMMDevice*, const GUID* iid, DWORD ctx, void* params, void** out);
}* v; };

struct IAudioClient { const struct {
    HRESULT (*QueryInterface) (IAudioClient*, const GUID*, void**);
    ULONG_PTR (*AddRef) (IAudioClient*);
    ULONG_PTR (*Release) (IAudioClient*);
    HRESULT (*Initialize) (IAudioClient*, int mode, DWORD flags, LONGLONG duration, LONGLONG period,
                           const WAVEFORMATEX* format, const GUID* session);
    HRESULT (*GetBufferSize) (IAudioClient*, UINT32* frames);
    HRESULT (*GetStreamLatency) (IAudioClient*, LONGLONG* latency);
    HRESULT (*GetCurrentPadding) (IAudioClient*, UINT32* frames);
    HRESULT (*IsFormatSupported) (IAudioClient*, int mode, const WAVEFORMATEX* format, WAVEFORMATEX** closest);
    HRESULT (*GetMixFormat) (IAudioClient*, WAVEFORMATEX** format);
    HRESULT (*GetDevicePeriod) (IAudioClient*, LONGLONG* defaultPeriod, LONGLONG* minPeriod);
    HRESULT (*Start) (IAudioClient*);
    HRESULT (*Stop) (IAudioClient*);
    HRESULT (*Reset) (IAudioClient*);
    HRESULT (*SetEventHandle) (IAudioClient*, HANDLE event);
    HRESULT (*GetService) (IAudioClient*, const GUID* iid, void** out);
}* v; };

struct IAudioRenderClient { const struct {
    HRESULT (*QueryInterface) (IAudioRenderClient*, const GUID*, void**);
    ULONG_PTR (*AddRef) (IAudioRenderClient*);
    ULONG_PTR (*Release) (IAudioRenderClient*);
    HRESULT (*GetBuffer) (IAudioRenderClient*, UINT32 frames, BYTE** data);
    HRESULT (*ReleaseBuffer) (IAudioRenderClient*, UINT32 frames, DWORD flags);
}* v; };

// --- XInput (loaded at run time) ----------------------------------------------
typedef struct {
    WORD  wButtons;
    BYTE  bLeftTrigger, bRightTrigger;
    SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY;
} XINPUT_GAMEPAD;

typedef struct {
    DWORD          dwPacketNumber;
    XINPUT_GAMEPAD Gamepad;
} XINPUT_STATE;

#define XINPUT_GAMEPAD_DPAD_UP    0x0001
#define XINPUT_GAMEPAD_DPAD_DOWN  0x0002
#define XINPUT_GAMEPAD_DPAD_LEFT  0x0004
#define XINPUT_GAMEPAD_DPAD_RIGHT 0x0008
#define XINPUT_GAMEPAD_START      0x0010
#define XINPUT_GAMEPAD_BACK       0x0020
#define XINPUT_GAMEPAD_GUIDE      0x0400   // XInputGetStateEx (ordinal 100) only
#define XINPUT_GAMEPAD_A          0x1000
#define XINPUT_GAMEPAD_B          0x2000
#define XINPUT_GAMEPAD_X          0x4000
#define XINPUT_GAMEPAD_Y          0x8000
#define ERROR_SUCCESS             0
