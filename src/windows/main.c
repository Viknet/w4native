// SPDX-License-Identifier: ISC
// w4native for Windows: a Win32 window drawn with GDI (the 160x160 picture
// stretched by a whole scale, nearest neighbour), WASAPI sound, XInput pads.
// No C runtime: the repository's libc over kernel32. Everything runs on the
// main thread, so the cart, the APU and input are never touched concurrently.
// See player.c for the command line and keys.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "w4libc.h"
#include "w4win.h"
#include "runtime.h"
#include "../common/hashrun.h"

#define MB_ICONERROR 0x10
W4_IMPORT int WINAPI MessageBoxW (HWND h, const WCHAR* text, const WCHAR* caption, UINT type);

static HWND window;
static HDC dc;                           // the window's own DC (CS_OWNDC)
static bool quitting, fullscreen, debug;
static WINDOWPLACEMENT placement;        // the window before fullscreen
static int clientW, clientH;
static uint8_t mouseButtons;
static uint32_t source[160 * 160];
static w4n_View shown;                   // where the last picture went (borders drawn around it)
static uint64_t next;                    // when the next game frame is due (ns)
static char title[512] = "w4native";

// Windows 10 1607+ (per-monitor DPI), looked up at run time.
static UINT (*getDpiForWindow) (HWND);
static BOOL (*adjustWindowRectExForDpi) (RECT*, DWORD, BOOL, DWORD, UINT);

static WCHAR* wide (const char* s) {
    return w4sys_wide(s);
}

// ---------------------------------------------------------------------------
// Host functions for the player
// ---------------------------------------------------------------------------

static DWORD windowStyle (void) {
    return (DWORD)GetWindowLongPtrW(window, GWL_STYLE);
}

static void setFullscreen (bool on) {
    if (!window || on == fullscreen) return;
    if (on) {
        // Borderless, over the whole monitor the window is on.
        placement.length = sizeof(placement);
        GetWindowPlacement(window, &placement);
        MONITORINFO mi = { .cbSize = sizeof(mi) };
        GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &mi);
        SetWindowLongPtrW(window, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(window, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    } else {
        SetWindowLongPtrW(window, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPlacement(window, &placement);
        SetWindowPos(window, NULL, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    fullscreen = on;
}

static bool isFullscreen (void) {
    return fullscreen;
}

static void setTitle (const char* t) {
    snprintf(title, sizeof(title), "%s", t);
    if (!window) return;                 // also called before the window opens
    WCHAR* w = wide(t);
    if (w) SetWindowTextW(window, w);
    free(w);
}

static void quit (void) {
    quitting = true;
}

// ---------------------------------------------------------------------------
// Keys: scan codes (set 1, as Windows reports them), so the layout does not matter
// ---------------------------------------------------------------------------

static w4n_Key keyFromScan (unsigned scan, bool extended) {
    if (extended) {
        switch (scan) {
            case 0x48: return W4N_KEY_UP;
            case 0x50: return W4N_KEY_DOWN;
            case 0x4B: return W4N_KEY_LEFT;
            case 0x4D: return W4N_KEY_RIGHT;
            case 0x47: return W4N_KEY_HOME;
            case 0x4F: return W4N_KEY_END;
            case 0x49: return W4N_KEY_PAGEUP;
            case 0x51: return W4N_KEY_PAGEDOWN;
            case 0x1C: return W4N_KEY_RETURN;     // keypad Enter
            case 0x38: return W4N_KEY_RALT;
            default:   return W4N_KEY_NONE;
        }
    }
    switch (scan) {
        case 0x01: return W4N_KEY_ESCAPE;
        case 0x03: return W4N_KEY_2;
        case 0x05: return W4N_KEY_4;
        case 0x0B: return W4N_KEY_0;
        case 0x0E: return W4N_KEY_BACKSPACE;
        case 0x0F: return W4N_KEY_TAB;
        case 0x10: return W4N_KEY_Q;
        case 0x11: return W4N_KEY_W;
        case 0x12: return W4N_KEY_E;
        case 0x13: return W4N_KEY_R;
        case 0x15: return W4N_KEY_Y;
        case 0x1A: return W4N_KEY_LEFTBRACKET;
        case 0x1B: return W4N_KEY_RIGHTBRACKET;
        case 0x1C: return W4N_KEY_RETURN;
        case 0x1E: return W4N_KEY_A;
        case 0x1F: return W4N_KEY_S;
        case 0x20: return W4N_KEY_D;
        case 0x21: return W4N_KEY_F;
        case 0x24: return W4N_KEY_J;
        case 0x25: return W4N_KEY_K;
        case 0x2A: return W4N_KEY_LSHIFT;
        case 0x2B: return W4N_KEY_BACKSLASH;
        case 0x2C: return W4N_KEY_Z;
        case 0x2D: return W4N_KEY_X;
        case 0x2E: return W4N_KEY_C;
        case 0x2F: return W4N_KEY_V;
        case 0x38: return W4N_KEY_LALT;
        case 0x39: return W4N_KEY_SPACE;
        case 0x43: return W4N_KEY_F9;
        case 0x57: return W4N_KEY_F11;
        default:   return W4N_KEY_NONE;
    }
}

// ---------------------------------------------------------------------------
// The picture: 160x160, stretched by GDI to the largest whole scale (nearest
// neighbour), with black borders drawn when its place changes.
// ---------------------------------------------------------------------------

static void present (bool force) {
    if (!dc || clientW < 1 || clientH < 1) return;
    w4n_View v;
    if (!w4n_playerRenderSource(source, clientW, clientH, force, &v)) return;
    int side = 160 * v.scale;
    if (force || v.x != shown.x || v.y != shown.y || v.scale != shown.scale) {
        PatBlt(dc, 0, 0, clientW, v.y, BLACKNESS);
        PatBlt(dc, 0, v.y + side, clientW, clientH - v.y - side, BLACKNESS);
        PatBlt(dc, 0, v.y, v.x, side, BLACKNESS);
        PatBlt(dc, v.x + side, v.y, clientW - v.x - side, side, BLACKNESS);
        shown = v;
    }
    BITMAPINFO bmi = { { sizeof(BITMAPINFOHEADER), 160, -160, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { 0 } };
    StretchDIBits(dc, v.x, v.y, side, side, 0, 0, 160, 160, source, &bmi, DIB_RGB_COLORS, SRCCOPY);
}

// ---------------------------------------------------------------------------
// Frames
// ---------------------------------------------------------------------------

// W4N_INPUT=FILE: an input script (the golden tests' format) drives the
// gamepads and mouse, frame by frame from the start (for testing).
static w4n_Script script;
static size_t scriptNext;
static long scriptFrame;

static void scriptOpen (const char* path) {
    if (!path) return;
    static char text[1 << 16];
    FILE* f = fopen(path, "rb");
    size_t n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
    if (f) fclose(f);
    if (!f || w4n_scriptParse(text, n, &script) != 0) {
        fprintf(stderr, "w4native: can't use input script %s\n", path);
        memset(&script, 0, sizeof(script));
    }
}

static void scriptStep (void) {
    for (; scriptNext < script.count && script.events[scriptNext].frame <= scriptFrame; scriptNext++) {
        const w4n_InputEvent* e = &script.events[scriptNext];
        if (e->kind < 4) w4n_playerSetPad(e->kind, (uint8_t)e->a);
        else w4n_playerSetPointer(e->a, e->b, (uint8_t)e->c);
    }
    scriptFrame++;
}

static void step (void) {
    wn_padsPoll();
    scriptStep();
    w4n_playerFrame();
}

static uint64_t qpcNs (uint64_t qpc) {
    static LONGLONG freq;
    if (!freq) QueryPerformanceFrequency(&freq);
    return qpc / (uint64_t)freq * 1000000000u + qpc % (uint64_t)freq * 1000000000u / (uint64_t)freq;
}

// On a 60 Hz display, the time just after the next vertical blank (from the
// compositor's timing), so each refresh shows exactly one new frame; 0 on
// other displays or without the timing.
static uint64_t nextVblank (uint64_t now) {
    DWM_TIMING_INFO t;
    memset(&t, 0, sizeof(t));
    t.cbSize = sizeof(t);
    if (DwmGetCompositionTimingInfo(NULL, &t) < 0 || !t.qpcRefreshPeriod || !t.qpcVBlank) return 0;
    uint64_t period = qpcNs(t.qpcRefreshPeriod), vblank = qpcNs(t.qpcVBlank);
    if (period < W4N_FRAME_NS * 995 / 1000 || period > W4N_FRAME_NS * 1005 / 1000) return 0;
    if (vblank <= now) vblank += ((now - vblank) / period + 1) * period;
    return vblank + 1000000;             // 1 ms in: the frame is drawn well before the next one
}

// Run the frames that are due, show the picture, write sound.
static void tick (void) {
    uint64_t now = w4sys_nanotime();
    if (now >= next) {
        uint64_t vblank = nextVblank(now);
        if (vblank) {
            step();
            next = vblank;
        } else {
            // Fixed 60 Hz timestep: catch up at most 2 frames, then resync.
            for (int steps = 0; now >= next && steps < 2; steps++) {
                step();
                next += W4N_FRAME_NS;
            }
            if (now >= next) next = now + W4N_FRAME_NS;
        }
        present(false);
    }
    wn_audioService();
}

// ---------------------------------------------------------------------------
// The window
// ---------------------------------------------------------------------------

static void openDialog (void) {
    static WCHAR file[4096];
    file[0] = 0;
    OPENFILENAMEW o;
    memset(&o, 0, sizeof(o));
    o.lStructSize = sizeof(o);
    o.hwndOwner = window;
    o.lpstrFilter = L"WASM-4 carts (*.wasm)\0*.wasm\0All files\0*.*\0";
    o.lpstrFile = file;
    o.nMaxFile = 4096;
    o.lpstrTitle = L"Choose a WASM-4 cart";
    o.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    w4n_playerReleaseAll();
    if (GetOpenFileNameW(&o)) {
        static char path[4096 * 3];
        wn_pathFromWide(file, path, sizeof(path));
        w4n_playerOpen(path);
    }
    next = w4sys_nanotime();             // don't catch up the time the dialog was open
}

static void pointer (LPARAM l) {
    w4n_playerSetPointer((int16_t)(l & 0xFFFF), (int16_t)((l >> 16) & 0xFFFF), mouseButtons);
}

static void button (uint8_t bit, bool down, LPARAM l) {
    uint8_t before = mouseButtons;
    if (down) mouseButtons |= bit;
    else mouseButtons &= (uint8_t)~bit;
    if (!before && mouseButtons) SetCapture(window);      // drags keep reporting outside the window
    if (before && !mouseButtons) ReleaseCapture();
    pointer(l);
}

static UINT dpiOf (HWND h) {
    UINT dpi = getDpiForWindow && h ? getDpiForWindow(h) : 96;
    return dpi ? dpi : 96;
}

// The outer size for a client area of w x h.
static void outerSize (DWORD style, int* w, int* h) {
    RECT r = { 0, 0, *w, *h };
    if (adjustWindowRectExForDpi) adjustWindowRectExForDpi(&r, style, FALSE, WS_EX_ACCEPTFILES, dpiOf(window));
    else AdjustWindowRectEx(&r, style, FALSE, WS_EX_ACCEPTFILES);
    *w = r.right - r.left;
    *h = r.bottom - r.top;
}

static LRESULT windowProc (HWND h, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
        case WM_CLOSE:
            quitting = true;
            return 0;
        case WM_SIZE:
            clientW = (int)(l & 0xFFFF);
            clientH = (int)((l >> 16) & 0xFFFF);
            present(true);
            return 0;
        case WM_ERASEBKGND:
            return 1;                    // present draws every pixel
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(h, &ps);
            present(true);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_GETMINMAXINFO: {         // the client area at least 160 x 160
            MINMAXINFO* mm = (MINMAXINFO*)l;
            int ow = 160, oh = 160;
            if (window) outerSize(windowStyle(), &ow, &oh);
            mm->ptMinTrackSize.x = ow;
            mm->ptMinTrackSize.y = oh;
            return 0;
        }
        case WM_DPICHANGED: {            // moved to a monitor with another scale: the size Windows suggests
            const RECT* r = (const RECT*)l;
            SetWindowPos(h, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP: {
            bool down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
            if (msg == WM_SYSKEYDOWN && w == VK_F4) break;           // Alt+F4 closes the window
            if (down && (l & (1 << 30))) return 0;                   // auto-repeat
            if (down && w == 'O' && GetKeyState(VK_CONTROL) < 0) {   // Ctrl+O: a cart from the open dialog
                openDialog();
                return 0;
            }
            w4n_Key k = keyFromScan((unsigned)((l >> 16) & 0xFF), (l >> 24) & 1);
            if (k != W4N_KEY_NONE) w4n_playerKey(k, down);
            return 0;                    // also keeps Alt and F10 from opening the window menu
        }
        case WM_SYSCHAR:
            return 0;                    // no beep for Alt+Enter
        case WM_KILLFOCUS:
            w4n_playerReleaseAll();
            if (mouseButtons) ReleaseCapture();
            mouseButtons = 0;
            return 0;
        case WM_MOUSEMOVE:   pointer(l); return 0;
        case WM_LBUTTONDOWN: button(W4_MOUSE_LEFT, true, l); return 0;
        case WM_LBUTTONUP:   button(W4_MOUSE_LEFT, false, l); return 0;
        case WM_RBUTTONDOWN: button(W4_MOUSE_RIGHT, true, l); return 0;
        case WM_RBUTTONUP:   button(W4_MOUSE_RIGHT, false, l); return 0;
        case WM_MBUTTONDOWN: button(W4_MOUSE_MIDDLE, true, l); return 0;
        case WM_MBUTTONUP:   button(W4_MOUSE_MIDDLE, false, l); return 0;
        case WM_DROPFILES: {             // a cart dropped on the window
            HDROP drop = (HDROP)w;
            static WCHAR file[4096];
            if (DragQueryFileW(drop, 0, file, 4096)) {
                static char path[4096 * 3];
                wn_pathFromWide(file, path, sizeof(path));
                w4n_playerOpen(path);
            }
            DragFinish(drop);
            SetForegroundWindow(h);
            next = w4sys_nanotime();
            return 0;
        }
        // Moving or resizing the window runs a loop of its own: frames go on from a timer.
        case WM_ENTERSIZEMOVE:
            SetTimer(h, 1, 10, NULL);
            return 0;
        case WM_EXITSIZEMOVE:
            KillTimer(h, 1);
            return 0;
        case WM_TIMER:
            tick();
            return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

static bool openWindow (const w4n_PlayerOptions* o) {
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, (const WCHAR*)(uintptr_t)1);      // the icon resource, if any
    if (!wc.hIcon) wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"w4native";
    if (!RegisterClassExW(&wc)) return false;
    snprintf(title, sizeof(title), "%s", o->title);
    WCHAR* t = wide(title);
    window = CreateWindowExW(WS_EX_ACCEPTFILES, L"w4native", t ? t : L"w4native", WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, 160, 160, NULL, NULL, inst, NULL);
    free(t);
    if (!window) return false;
    dc = GetDC(window);
    SetStretchBltMode(dc, COLORONCOLOR);

    // 160 x scale, in the monitor's scale (like points on a Mac), smaller if
    // it doesn't fit; centred in the monitor's work area.
    MONITORINFO mi = { .cbSize = sizeof(mi) };
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &mi);
    int workW = mi.rcWork.right - mi.rcWork.left, workH = mi.rcWork.bottom - mi.rcWork.top;
    UINT dpi = dpiOf(window);
    int w, h;
    for (int scale = o->scale;; scale--) {
        w = h = (int)(160u * (UINT)scale * dpi / 96);
        outerSize(WS_OVERLAPPEDWINDOW, &w, &h);
        if (scale <= 1 || (w <= workW && h <= workH)) break;
    }
    SetWindowPos(window, NULL, mi.rcWork.left + (workW - w) / 2, mi.rcWork.top + (workH - h) / 2, w, h,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    if (o->fullscreen) setFullscreen(true);
    return true;
}

// ---------------------------------------------------------------------------

// Text for stdout/stderr when there's no console (started from Explorer):
// kept, and shown in a message box if w4native can't start.
static char errorText[2048];

static void keepOutput (int stream, const char* text, size_t length) {
    size_t n = strlen(errorText);
    if (n + length >= sizeof(errorText)) length = sizeof(errorText) - 1 - n;
    memcpy(errorText + n, text, length);
    errorText[n + length] = 0;
}

static void showErrors (void) {
    if (!errorText[0]) return;
    WCHAR* w = wide(errorText);
    if (w) MessageBoxW(NULL, w, L"w4native", MB_ICONERROR);
    free(w);
}

int main (int argc, char** argv) {
    // A GUI program: write to the console of the command line it was started from, if any.
    AttachConsole(ATTACH_PARENT_PROCESS);
    w4libc_setOutput(keepOutput);
    for (int i = 1; i < argc; i++) wn_slashes(argv[i]);

    static char self[4096 * 3], exeDir[4096 * 3], dataDir[4096], palettes[4096 * 3];
    static WCHAR wself[4096];
    DWORD n = GetModuleFileNameW(NULL, wself, 4096);
    if (n > 0 && n < 4096) wn_pathFromWide(wself, self, sizeof(self));
    else snprintf(self, sizeof(self), "%s", argv[0]);
    snprintf(exeDir, sizeof(exeDir), "%s", self);
    char* slash = strrchr(exeDir, '/');
    if (slash) *slash = 0;
    else strcpy(exeDir, ".");
    snprintf(palettes, sizeof(palettes), "%s/palettes", exeDir);
    const char* const paletteDirs[] = { palettes, NULL };
    const char* appData = getenv("APPDATA");
    if (appData && *appData) {
        snprintf(dataDir, sizeof(dataDir), "%s/w4native", appData);
        wn_slashes(dataDir);
    }

    w4n_Host host = {
        .selfPath = self, .dataDir = dataDir[0] ? dataDir : NULL, .paletteDirs = paletteDirs,
        .listDir = wn_listDir, .makeDirs = wn_makeDirs, .unixTime = wn_unixTime,
        .setFullscreen = setFullscreen, .isFullscreen = isFullscreen,
        .currentDir = wn_currentDir, .setTitle = setTitle, .quit = quit,
    };
    w4n_PlayerOptions opt;
    int rc = w4n_playerStart(argc, argv, &host, &opt);
    if (rc != 0) {
        if (rc == 1 && argc > 1 && (!strcmp(argv[1], "--version") || !strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
            showErrors();
            return 0;
        }
        showErrors();
        return rc;
    }
    w4libc_setOutput(NULL);

    // Pixels, not scaled bitmaps, on every monitor (Windows 10 1703+; else the system scale).
    HANDLE user32 = GetModuleHandleW(L"user32.dll");
    BOOL (*setDpiContext) (HANDLE) = user32 ? (BOOL (*) (HANDLE))GetProcAddress(user32, "SetProcessDpiAwarenessContext") : NULL;
    if (!setDpiContext || !setDpiContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) SetProcessDPIAware();
    if (user32) {
        getDpiForWindow = (UINT (*) (HWND))GetProcAddress(user32, "GetDpiForWindow");
        adjustWindowRectExForDpi = (BOOL (*) (RECT*, DWORD, BOOL, DWORD, UINT))GetProcAddress(user32, "AdjustWindowRectExForDpi");
    }
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    if (!openWindow(&opt)) {
        MessageBoxW(NULL, L"Cannot open a window.", L"w4native", MB_ICONERROR);
        w4n_playerStop();
        return 1;
    }

    // Sound: WASAPI. W4N_AUDIO=none: none.
    const char* wantAudio = getenv("W4N_AUDIO");
    bool sound = false;
    if (!opt.mute && !(wantAudio && !strcmp(wantAudio, "none"))) {
        sound = wn_audioOpen();
        if (!sound) fprintf(stderr, "w4native: no sound device\n");
    }
    wn_padsOpen();

    // A timer for the frames: high resolution where there is one (Windows 10 1803+).
    HANDLE timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer) timer = CreateWaitableTimerExW(NULL, NULL, 0, TIMER_ALL_ACCESS);
    debug = getenv("W4N_DEBUG") != NULL;
    if (debug) {
        fprintf(stderr, "w4native: sound %s, %s timer, %s\n", sound ? "WASAPI" : "none", timer ? "waitable" : "no",
                nextVblank(w4sys_nanotime()) ? "frames at the vertical blank (60 Hz display)" : "frames by time");
    }
    scriptOpen(getenv("W4N_INPUT"));

    next = w4sys_nanotime();
    while (!quitting) {
        HANDLE handles[2];
        DWORD count = 0;
        uint64_t now = w4sys_nanotime();
        if (timer) {
            LONGLONG due = next > now ? -(LONGLONG)((next - now) / 100) : -1;    // relative, 100 ns units
            if (due == 0) due = -1;
            SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE);
            handles[count++] = timer;
        }
        HANDLE audio = wn_audioEvent();
        if (audio) handles[count++] = audio;
        DWORD ms = timer ? INFINITE : (next > now ? (DWORD)((next - now) / 1000000) : 0);
        MsgWaitForMultipleObjectsEx(count, handles, ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) quitting = true;
            DispatchMessageW(&m);
        }
        if (!quitting) tick();
    }

    wn_audioClose();
    w4n_playerStop();
    DestroyWindow(window);
    CoUninitialize();
    return 0;
}
