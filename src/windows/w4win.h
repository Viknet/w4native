// SPDX-License-Identifier: ISC
// Windows player: interfaces between main.c and the files, sound and gamepad
// parts. Paths inside w4native use '/' (Win32 accepts it); the drives' list
// is the folder "/" (see player.c).
#pragma once

#include "win32.h"
#include "../common/player.h"

// --- files (files.c): the player's w4n_Host functions -------------------------
int  wn_listDir (const char* dir, void (*fn) (const char* name, bool isDir, void* user), void* user);
bool wn_currentDir (char* out, size_t size);
void wn_makeDirs (const char* path);
long long wn_unixTime (void);
// A path from Windows (UTF-16, '\' separators) as w4native's UTF-8 with '/'.
void wn_pathFromWide (const WCHAR* w, char* out, size_t size);
void wn_slashes (char* path);            // '\' to '/' in place

// --- sound (audio.c): WASAPI, shared mode, serviced from the main loop -------
bool   wn_audioOpen (void);
HANDLE wn_audioEvent (void);             // signalled when the device wants samples (NULL: closed)
void   wn_audioService (void);           // write what the device wants now; reopens after a device loss
void   wn_audioClose (void);

// --- gamepads (pads.c): XInput ------------------------------------------------
void wn_padsOpen (void);
void wn_padsPoll (void);                 // every frame
