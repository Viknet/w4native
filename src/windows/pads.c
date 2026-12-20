// SPDX-License-Identifier: ISC
// Gamepads: XInput (Xbox and compatible pads), loaded at run time. The
// connected pads are gamepads 1-4 in XInput's slot order. Asking an empty
// slot is slow, so those are looked at only once a second (hot-plug).
// South / West = X, East / North = Z, D-pad or left stick; Start, Back and
// Guide go to w4n_playerSetPadSystem.
#include <string.h>

#include "w4win.h"
#include "runtime.h"

typedef DWORD (*GetStateFn) (DWORD index, XINPUT_STATE* state);

static GetStateFn getState;
static bool connected[4];
static uint64_t nextScan;

void wn_padsOpen (void) {
    static const WCHAR* const libs[] = { L"xinput1_4.dll", L"xinput9_1_0.dll", L"xinput1_3.dll" };
    for (int i = 0; i < 3 && !getState; i++) {
        HANDLE lib = LoadLibraryW(libs[i]);
        if (!lib) continue;
        // XInputGetStateEx (ordinal 100) also reports the Guide button.
        getState = (GetStateFn)GetProcAddress(lib, (const char*)(uintptr_t)100);
        if (!getState) getState = (GetStateFn)GetProcAddress(lib, "XInputGetState");
    }
}

void wn_padsPoll (void) {
    if (!getState) return;
    uint64_t now = w4sys_nanotime();
    bool scan = now >= nextScan;
    if (scan) nextScan = now + 1000000000u;
    int pad = 0;
    for (DWORD slot = 0; slot < 4; slot++) {
        if (!connected[slot] && !scan) continue;
        XINPUT_STATE s;
        memset(&s, 0, sizeof(s));
        connected[slot] = getState(slot, &s) == ERROR_SUCCESS;
        if (!connected[slot]) continue;
        WORD b = s.Gamepad.wButtons;
        uint8_t buttons = 0;
        if (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_X)) buttons |= W4_BUTTON_X;
        if (b & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_Y)) buttons |= W4_BUTTON_Z;
        if ((b & XINPUT_GAMEPAD_DPAD_LEFT) || s.Gamepad.sThumbLX < -16384) buttons |= W4_BUTTON_LEFT;
        if ((b & XINPUT_GAMEPAD_DPAD_RIGHT) || s.Gamepad.sThumbLX > 16384) buttons |= W4_BUTTON_RIGHT;
        if ((b & XINPUT_GAMEPAD_DPAD_UP) || s.Gamepad.sThumbLY > 16384) buttons |= W4_BUTTON_UP;
        if ((b & XINPUT_GAMEPAD_DPAD_DOWN) || s.Gamepad.sThumbLY < -16384) buttons |= W4_BUTTON_DOWN;
        w4n_playerSetPadSystem(pad, (b & XINPUT_GAMEPAD_START) != 0, (b & XINPUT_GAMEPAD_BACK) != 0,
                               (b & XINPUT_GAMEPAD_GUIDE) != 0);
        w4n_playerSetPad(pad, buttons);
        pad++;
    }
    static int active;                   // pads in use after the last poll
    for (int k = pad; k < active; k++) {  // nothing stays held on a pad that went away
        w4n_playerSetPadSystem(k, false, false, false);
        w4n_playerSetPad(k, 0);
    }
    active = pad;
}
