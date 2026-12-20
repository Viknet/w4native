// SPDX-License-Identifier: ISC
// Sound: WASAPI in shared mode, 44.1 kHz s16 stereo (Windows converts to the
// mix format). Event driven, but the event is waited on by the main loop,
// which writes the samples itself: the APU is only ever touched from the main
// thread. When the device goes away (unplugged, disabled), the default one is
// opened again, at most once a second.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "w4win.h"

#define RATE        44100
#define TARGET_MS   35                   // sound queued ahead (more on devices with long periods)
#define BUFFER_MS   80                   // the device buffer

static const GUID CLSID_MMDeviceEnumerator = { 0xBCDE0395, 0xE52F, 0x467C, { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E } };
static const GUID IID_IMMDeviceEnumerator = { 0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } };
static const GUID IID_IAudioClient = { 0x1CB9AD4C, 0xDBFA, 0x4C32, { 0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2 } };
static const GUID IID_IAudioRenderClient = { 0xF294ACFC, 0x3146, 0x4483, { 0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2 } };

static IAudioClient* client;
static IAudioRenderClient* render;
static HANDLE event;
static UINT32 bufferFrames, targetFrames;
static bool wanted;                      // opened once: reopen after a loss
static uint64_t retryAt;

static void release (void) {
    if (render) render->v->Release(render);
    if (client) {
        client->v->Stop(client);
        client->v->Release(client);
    }
    render = NULL;
    client = NULL;
}

static bool openDevice (void) {
    IMMDeviceEnumerator* devices = NULL;
    IMMDevice* device = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void**)&devices);
    if (hr >= 0) hr = devices->v->GetDefaultAudioEndpoint(devices, 0 /* eRender */, 0 /* eConsole */, &device);
    if (hr >= 0) hr = device->v->Activate(device, &IID_IAudioClient, CLSCTX_ALL, NULL, (void**)&client);
    if (device) device->v->Release(device);
    if (devices) devices->v->Release(devices);
    if (hr < 0) {
        client = NULL;
        return false;
    }
    WAVEFORMATEX f = { 1 /* PCM */, 2, RATE, RATE * 4, 4, 16, 0 };
    hr = client->v->Initialize(client, 0 /* shared */, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                               AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, BUFFER_MS * 10000LL, 0, &f, NULL);
    if (hr >= 0) hr = client->v->SetEventHandle(client, event);
    if (hr >= 0) hr = client->v->GetBufferSize(client, &bufferFrames);
    if (hr >= 0) hr = client->v->GetService(client, &IID_IAudioRenderClient, (void**)&render);
    if (hr < 0) {
        release();
        return false;
    }
    // Keep TARGET_MS queued, but at least two device periods.
    LONGLONG period = 0, minPeriod = 0;
    client->v->GetDevicePeriod(client, &period, &minPeriod);
    UINT32 periodFrames = (UINT32)(period * RATE / 10000000);
    targetFrames = RATE * TARGET_MS / 1000;
    if (targetFrames < 2 * periodFrames) targetFrames = 2 * periodFrames;
    if (targetFrames > bufferFrames) targetFrames = bufferFrames;
    wn_audioService();                   // fill before starting
    if (client->v->Start(client) < 0) {
        release();
        return false;
    }
    return true;
}

bool wn_audioOpen (void) {
    if (!event) event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!event) return false;
    wanted = true;
    return openDevice();
}

HANDLE wn_audioEvent (void) {
    return wanted ? event : NULL;
}

void wn_audioService (void) {
    if (!client) {
        uint64_t now = w4sys_nanotime();
        if (!wanted || now < retryAt) return;
        retryAt = now + 1000000000u;
        if (!openDevice()) return;
        if (getenv("W4N_DEBUG")) fprintf(stderr, "w4native: sound device opened again\n");
    }
    UINT32 padding;
    HRESULT hr = client->v->GetCurrentPadding(client, &padding);
    if (hr >= 0 && padding < targetFrames) {
        UINT32 n = targetFrames - padding;
        BYTE* data;
        hr = render->v->GetBuffer(render, n, &data);
        if (hr >= 0) {
            w4n_playerAudio((int16_t*)data, n);
            hr = render->v->ReleaseBuffer(render, n, 0);
        }
    }
    if (hr < 0) {                        // e.g. AUDCLNT_E_DEVICE_INVALIDATED: try the default device again later
        release();
        retryAt = w4sys_nanotime() + 1000000000u;
    }
}

void wn_audioClose (void) {
    wanted = false;
    release();
}
