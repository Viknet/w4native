// SPDX-License-Identifier: ISC
// w4native for macOS: AppKit window, Core Animation layer for the picture,
// AudioQueue for sound, GameController for pads. Only system frameworks.
// Everything runs on the main thread (the audio queue calls back on the main
// run loop), so the cart, the APU and input are never touched concurrently.
#import <Cocoa/Cocoa.h>
#import <AudioToolbox/AudioToolbox.h>
#import <GameController/GameController.h>
#import <QuartzCore/QuartzCore.h>

#include <dirent.h>
#include <math.h>
#include <stdatomic.h>
#include <mach-o/dyld.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../common/player.h"
#include "runtime.h"

#define AUDIO_BUFFERS 4
#define AUDIO_FRAMES  512                // per buffer: 11.6 ms

static NSWindow* window;
static AudioQueueRef audioQueue;

// ---------------------------------------------------------------------------
// Host functions for the player
// ---------------------------------------------------------------------------

static int listDir (const char* dir, void (*fn) (const char*, bool, void*), void* user) {
    DIR* d = opendir(dir);
    if (!d) return -1;
    struct dirent* e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        bool isDir = e->d_type == DT_DIR;
        if (e->d_type == DT_LNK || e->d_type == DT_UNKNOWN) {    // follow the link
            char path[4096];
            struct stat st;
            snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
            isDir = stat(path, &st) == 0 && S_ISDIR(st.st_mode);
        }
        if (isDir || e->d_type == DT_REG || e->d_type == DT_LNK || e->d_type == DT_UNKNOWN) fn(e->d_name, isDir, user);
    }
    closedir(d);
    return 0;
}

static bool currentDir (char* out, size_t size) {
    return getcwd(out, size) != NULL;
}

static void makeDirs (const char* path) {
    char p[4096];
    snprintf(p, sizeof(p), "%s", path);
    for (char* s = p + 1; *s; s++) {
        if (*s == '/') {
            *s = 0;
            mkdir(p, 0755);
            *s = '/';
        }
    }
    mkdir(p, 0755);
}

static long long unixTime (void) {
    return (long long)time(NULL);
}

static bool isFullscreen (void) {
    return (window.styleMask & NSWindowStyleMaskFullScreen) != 0;
}

static void setFullscreen (bool on) {
    if (on != isFullscreen()) [window toggleFullScreen:nil];
}

static void setTitle (const char* title) {
    window.title = [NSString stringWithUTF8String:title];   // nil before the window opens: nothing
}

static void quit (void) {
    [NSApp terminate:nil];
}

// ---------------------------------------------------------------------------
// Keys: hardware key codes (kVK_*), so the layout does not matter
// ---------------------------------------------------------------------------

static w4n_Key keyFromCode (unsigned short code) {
    switch (code) {
        case 0x00: return W4N_KEY_A;
        case 0x01: return W4N_KEY_S;
        case 0x02: return W4N_KEY_D;
        case 0x03: return W4N_KEY_F;
        case 0x06: return W4N_KEY_Z;
        case 0x07: return W4N_KEY_X;
        case 0x08: return W4N_KEY_C;
        case 0x09: return W4N_KEY_V;
        case 0x0C: return W4N_KEY_Q;
        case 0x0D: return W4N_KEY_W;
        case 0x0E: return W4N_KEY_E;
        case 0x0F: return W4N_KEY_R;
        case 0x10: return W4N_KEY_Y;
        case 0x13: return W4N_KEY_2;
        case 0x15: return W4N_KEY_4;
        case 0x1D: return W4N_KEY_0;
        case 0x1E: return W4N_KEY_RIGHTBRACKET;
        case 0x21: return W4N_KEY_LEFTBRACKET;
        case 0x24: return W4N_KEY_RETURN;
        case 0x26: return W4N_KEY_J;
        case 0x28: return W4N_KEY_K;
        case 0x2A: return W4N_KEY_BACKSLASH;
        case 0x30: return W4N_KEY_TAB;
        case 0x31: return W4N_KEY_SPACE;
        case 0x33: return W4N_KEY_BACKSPACE;          // kVK_Delete
        case 0x35: return W4N_KEY_ESCAPE;
        case 0x4C: return W4N_KEY_RETURN;            // keypad Enter
        case 0x65: return W4N_KEY_F9;
        case 0x67: return W4N_KEY_F11;
        case 0x73: return W4N_KEY_HOME;
        case 0x74: return W4N_KEY_PAGEUP;
        case 0x77: return W4N_KEY_END;
        case 0x79: return W4N_KEY_PAGEDOWN;
        case 0x7B: return W4N_KEY_LEFT;
        case 0x7C: return W4N_KEY_RIGHT;
        case 0x7D: return W4N_KEY_DOWN;
        case 0x7E: return W4N_KEY_UP;
        default:   return W4N_KEY_NONE;
    }
}

// ---------------------------------------------------------------------------
// The view: shows the picture in a sublayer that Core Animation scales on the
// GPU (whole scale, nearest neighbour), on the view's black background.
// ---------------------------------------------------------------------------

@interface W4View : NSView
@end

@implementation W4View {
    uint32_t  source[160 * 160];
    CALayer*  picture;
    int       width, height;          // in device pixels
    uint8_t   mouseButtons;
}

- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)isFlipped { return YES; }
- (BOOL)wantsUpdateLayer { return YES; }

- (void)present:(BOOL)force {
    CGFloat s = window.backingScaleFactor;
    int w = (int)(self.bounds.size.width * s), h = (int)(self.bounds.size.height * s);
    if (w < 1 || h < 1) return;
    if (!picture) {
        picture = [CALayer layer];
        picture.magnificationFilter = kCAFilterNearest;
        picture.minificationFilter = kCAFilterNearest;
        picture.contentsGravity = kCAGravityResize;
        picture.edgeAntialiasingMask = 0;
        [self.layer addSublayer:picture];
        force = YES;
    }
    if (w != width || h != height) {
        width = w;
        height = h;
        force = YES;
    }
    w4n_View v;
    if (!w4n_playerRenderSource(source, w, h, force, &v)) return;

    // An image of its own for every frame: Core Animation may read it after
    // this returns, so it must not share memory that the next frame rewrites.
    CFDataRef data = CFDataCreate(NULL, (const UInt8*)source, sizeof(source));
    CGDataProviderRef provider = data ? CGDataProviderCreateWithCFData(data) : NULL;
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGImageRef image = provider ? CGImageCreate(160, 160, 8, 32, 160 * 4, cs,
        kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little, provider, NULL, false, kCGRenderingIntentDefault) : NULL;

    // The picture's place in points, at whole device pixels.
    CGFloat side = 160.0 * v.scale / s, left = v.x / s, top = v.y / s;
    CGFloat y = self.layer.geometryFlipped ? top : self.bounds.size.height - top - side;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    picture.frame = CGRectMake(left, y, side, side);
    picture.contents = (__bridge id)image;
    [CATransaction commit];
    if (image) CGImageRelease(image);
    CGColorSpaceRelease(cs);
    if (provider) CGDataProviderRelease(provider);
    if (data) CFRelease(data);
}

- (void)keyDown:(NSEvent*)e {
    if (!e.isARepeat) w4n_playerKey(keyFromCode(e.keyCode), true);
}

- (void)keyUp:(NSEvent*)e {
    w4n_playerKey(keyFromCode(e.keyCode), false);
}

- (void)flagsChanged:(NSEvent*)e {
    NSUInteger f = e.modifierFlags;
    w4n_playerKey(W4N_KEY_LSHIFT, (f & 0x02) != 0);    // NX_DEVICELSHIFTKEYMASK
    w4n_playerKey(W4N_KEY_LALT, (f & 0x20) != 0);      // NX_DEVICELALTKEYMASK
    w4n_playerKey(W4N_KEY_RALT, (f & 0x40) != 0);      // NX_DEVICERALTKEYMASK
}

- (void)pointer:(NSEvent*)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    CGFloat s = window.backingScaleFactor;
    w4n_playerSetPointer((int)(p.x * s), (int)(p.y * s), mouseButtons);
}

- (void)button:(NSEvent*)e bit:(uint8_t)bit down:(BOOL)down {
    if (down) mouseButtons |= bit;
    else mouseButtons &= (uint8_t)~bit;
    [self pointer:e];
}

- (void)mouseMoved:(NSEvent*)e { [self pointer:e]; }
- (void)mouseDragged:(NSEvent*)e { [self pointer:e]; }
- (void)rightMouseDragged:(NSEvent*)e { [self pointer:e]; }
- (void)otherMouseDragged:(NSEvent*)e { [self pointer:e]; }
- (void)mouseDown:(NSEvent*)e { [self button:e bit:W4_MOUSE_LEFT down:YES]; }
- (void)mouseUp:(NSEvent*)e { [self button:e bit:W4_MOUSE_LEFT down:NO]; }
- (void)rightMouseDown:(NSEvent*)e { [self button:e bit:W4_MOUSE_RIGHT down:YES]; }
- (void)rightMouseUp:(NSEvent*)e { [self button:e bit:W4_MOUSE_RIGHT down:NO]; }
- (void)otherMouseDown:(NSEvent*)e { [self button:e bit:W4_MOUSE_MIDDLE down:YES]; }
- (void)otherMouseUp:(NSEvent*)e { [self button:e bit:W4_MOUSE_MIDDLE down:NO]; }

- (void)releaseButtons {
    mouseButtons = 0;
}

@end

// ---------------------------------------------------------------------------
// Gamepads
// ---------------------------------------------------------------------------

static void pollPads (void) {
    NSArray<GCController*>* list = GCController.controllers;
    for (int i = 0; i < 4; i++) {
        uint8_t b = 0;
        GCExtendedGamepad* g = i < (int)list.count ? list[(NSUInteger)i].extendedGamepad : nil;
        // Start (Menu), Select (Options), Guide (Home): see w4n_playerSetPadSystem
        w4n_playerSetPadSystem(i, g && g.buttonMenu.pressed, g && g.buttonOptions.pressed, g && g.buttonHome.pressed);
        if (g) {
            if (g.buttonA.pressed || g.buttonX.pressed) b |= W4_BUTTON_X;
            if (g.buttonB.pressed || g.buttonY.pressed) b |= W4_BUTTON_Z;
            float x = g.leftThumbstick.xAxis.value, y = g.leftThumbstick.yAxis.value;
            if (g.dpad.left.pressed || x < -0.5f) b |= W4_BUTTON_LEFT;
            if (g.dpad.right.pressed || x > 0.5f) b |= W4_BUTTON_RIGHT;
            if (g.dpad.up.pressed || y > 0.5f) b |= W4_BUTTON_UP;
            if (g.dpad.down.pressed || y < -0.5f) b |= W4_BUTTON_DOWN;
        }
        w4n_playerSetPad(i, b);
    }
}

// ---------------------------------------------------------------------------
// Sound
// ---------------------------------------------------------------------------

static void audioCallback (void* user, AudioQueueRef q, AudioQueueBufferRef buf) {
    (void)user;
    w4n_playerAudio((int16_t*)buf->mAudioData, AUDIO_FRAMES);
    buf->mAudioDataByteSize = AUDIO_FRAMES * 4;
    AudioQueueEnqueueBuffer(q, buf, 0, NULL);
}

static void startAudio (void) {
    AudioStreamBasicDescription f = {
        .mSampleRate = 44100, .mFormatID = kAudioFormatLinearPCM,
        .mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
        .mBytesPerPacket = 4, .mFramesPerPacket = 1, .mBytesPerFrame = 4, .mChannelsPerFrame = 2,
        .mBitsPerChannel = 16,
    };
    if (AudioQueueNewOutput(&f, audioCallback, NULL, CFRunLoopGetMain(), kCFRunLoopCommonModes, 0, &audioQueue) != noErr) {
        fprintf(stderr, "w4native: no sound\n");
        audioQueue = NULL;
        return;
    }
    for (int i = 0; i < AUDIO_BUFFERS; i++) {
        AudioQueueBufferRef b;
        if (AudioQueueAllocateBuffer(audioQueue, AUDIO_FRAMES * 4, &b) == noErr) audioCallback(NULL, audioQueue, b);
    }
    AudioQueueStart(audioQueue, NULL);
}

// ---------------------------------------------------------------------------
// Application
// ---------------------------------------------------------------------------

static uint64_t nowNs (void) {
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
}

@interface W4App : NSObject <NSApplicationDelegate, NSWindowDelegate>
- (void)queueRefresh:(double)period;
@end

// Frames follow the display's refresh: the view's CADisplayLink on macOS 14+
// (it follows the window between screens), else a CVDisplayLink, whose
// callbacks come on its own thread and are passed to the main thread.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static CVReturn displayLinkCallback (CVDisplayLinkRef link, const CVTimeStamp* now, const CVTimeStamp* out,
                                     CVOptionFlags flagsIn, CVOptionFlags* flagsOut, void* user) {
    (void)link; (void)now; (void)flagsIn; (void)flagsOut;
    double period = out->videoTimeScale > 0 ? (double)out->videoRefreshPeriod / out->videoTimeScale : 0;
    [(__bridge W4App*)user queueRefresh:period];
    return kCVReturnSuccess;
}
#pragma clang diagnostic pop

@implementation W4App {
    W4View* view;
    uint64_t next;                       // when the next frame is due (frames by time)
    uint64_t lastRefresh;                // when the display link last fired
    id displayLink;                      // CADisplayLink (macOS 14+)
    CVDisplayLinkRef cvLink;             // older macOS
    atomic_bool refreshQueued;
}

- (void)start:(const w4n_PlayerOptions*)o {
    NSRect r = NSMakeRect(0, 0, 160 * o->scale, 160 * o->scale);
    window = [[NSWindow alloc] initWithContentRect:r
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
        backing:NSBackingStoreBuffered defer:NO];
    window.title = [NSString stringWithUTF8String:o->title];
    window.contentMinSize = NSMakeSize(160, 160);
    window.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
    window.acceptsMouseMovedEvents = YES;
    window.delegate = self;
    view = [[W4View alloc] initWithFrame:r];
    view.wantsLayer = YES;
    view.layer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
    window.contentView = view;
    [window makeFirstResponder:view];
    [window center];
    [window makeKeyAndOrderFront:nil];
    if (o->fullscreen) [window toggleFullScreen:nil];
    if (!o->mute) startAudio();

    next = lastRefresh = nowNs();
    if (@available(macOS 14.0, *)) {
        CADisplayLink* link = [view displayLinkWithTarget:self selector:@selector(displayLinkFired:)];
        link.preferredFrameRateRange = CAFrameRateRangeMake(60, 120, 60);
        [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
        displayLink = link;
    } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        if (CVDisplayLinkCreateWithActiveCGDisplays(&cvLink) == kCVReturnSuccess) {
            CVDisplayLinkSetOutputCallback(cvLink, displayLinkCallback, (__bridge void*)self);
            [self followScreen];
            CVDisplayLinkStart(cvLink);
        }
#pragma clang diagnostic pop
    }
    // The display link pauses while the window is hidden; the cart (and its
    // sound, which would otherwise hold its last note) then runs on this timer.
    NSTimer* t = [NSTimer timerWithTimeInterval:1.0 / 60 target:self selector:@selector(watchdog) userInfo:nil repeats:YES];
    t.tolerance = 0.002;
    [[NSRunLoop mainRunLoop] addTimer:t forMode:NSRunLoopCommonModes];
}

- (void)displayLinkFired:(CADisplayLink*)link API_AVAILABLE(macos(14.0)) {
    [self refresh:link.targetTimestamp - link.timestamp];
}

// From the CVDisplayLink thread: at most one refresh waits for the main thread.
- (void)queueRefresh:(double)period {
    if (atomic_exchange(&refreshQueued, true)) return;
    dispatch_async(dispatch_get_main_queue(), ^{
        atomic_store(&refreshQueued, false);
        [self refresh:period];
    });
}

// Frames by time: catch up at most 2, then resync.
- (void)stepUntil:(uint64_t)now {
    for (int steps = 0; now >= next && steps < 2; steps++) {
        w4n_playerFrame();
        next += W4N_FRAME_NS;
    }
    if (now >= next) next = now + W4N_FRAME_NS;
}

// One display refresh (period: seconds between refreshes, 0 if unknown).
- (void)refresh:(double)period {
    uint64_t now = nowNs();
    lastRefresh = now;
    pollPads();
    const double frame = 1.0 / 60;
    if (period > 0 && fabs(period - frame) <= frame * 0.005) {
        // A 60 Hz display: one frame per refresh, so motion is even; the
        // game's speed follows the display (within 0.5%).
        w4n_playerFrame();
        next = now + W4N_FRAME_NS;
    } else {
        // Other rates (120 Hz, 144 Hz...): frames that are due by the middle of
        // this refresh, so timing jitter doesn't move a frame to the next one.
        [self stepUntil:now + (uint64_t)(period > 0 ? period * 0.5e9 : 0)];
    }
    if (!window.miniaturized && window.occlusionState & NSWindowOcclusionStateVisible) [view present:NO];
}

- (void)watchdog {
    uint64_t now = nowNs();
    if (now - lastRefresh < 4 * W4N_FRAME_NS) return;     // the display link is running
    pollPads();
    [self stepUntil:now];
}

- (void)windowDidChangeScreen:(NSNotification*)n {
    (void)n;
    [self followScreen];
}

// The CVDisplayLink follows the screen the window is on.
- (void)followScreen {
    if (!cvLink) return;
    NSNumber* display = window.screen.deviceDescription[@"NSScreenNumber"];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    if (display) CVDisplayLinkSetCurrentCGDisplay(cvLink, display.unsignedIntValue);
#pragma clang diagnostic pop
}

- (void)windowDidResize:(NSNotification*)n { [view present:YES]; }
- (void)windowDidChangeBackingProperties:(NSNotification*)n { [view present:YES]; }
- (void)windowDidResignKey:(NSNotification*)n {
    w4n_playerReleaseAll();
    [view releaseButtons];
}

// File > Open... (Cmd+O): a cart from the system's open dialog.
- (void)openCart:(id)sender {
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.message = @"Choose a WASM-4 cart";
    panel.allowedFileTypes = @[ @"wasm" ];
    if ([panel runModal] == NSModalResponseOK) w4n_playerOpen(panel.URL.fileSystemRepresentation);
    next = nowNs();                      // don't catch up the time the dialog was open
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)app { return YES; }

- (void)applicationWillTerminate:(NSNotification*)n {
    if (@available(macOS 14.0, *)) [(CADisplayLink*)displayLink invalidate];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    if (cvLink) {
        CVDisplayLinkStop(cvLink);
        CVDisplayLinkRelease(cvLink);
        cvLink = NULL;
    }
#pragma clang diagnostic pop
    if (audioQueue) AudioQueueDispose(audioQueue, true);
    w4n_playerStop();
}

@end

static void buildMenu (void) {
    NSMenu* bar = [NSMenu new];
    NSMenuItem* appItem = [NSMenuItem new];
    [bar addItem:appItem];
    NSMenu* appMenu = [NSMenu new];
    [appMenu addItemWithTitle:@"Hide w4native" action:@selector(hide:) keyEquivalent:@"h"];
    [appMenu addItem:[NSMenuItem separatorItem]];
    [appMenu addItemWithTitle:@"Quit w4native" action:@selector(terminate:) keyEquivalent:@"q"];
    appItem.submenu = appMenu;
    NSMenuItem* fileItem = [NSMenuItem new];
    [bar addItem:fileItem];
    NSMenu* fileMenu = [[NSMenu alloc] initWithTitle:@"File"];
    [fileMenu addItemWithTitle:@"Open..." action:@selector(openCart:) keyEquivalent:@"o"];
    fileItem.submenu = fileMenu;
    NSMenuItem* viewItem = [NSMenuItem new];
    [bar addItem:viewItem];
    NSMenu* viewMenu = [[NSMenu alloc] initWithTitle:@"View"];
    NSMenuItem* fs = [viewMenu addItemWithTitle:@"Enter Full Screen" action:@selector(toggleFullScreen:) keyEquivalent:@"f"];
    fs.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagControl;
    viewItem.submenu = viewMenu;
    NSApp.mainMenu = bar;
}

int main (int argc, char** argv) {
    @autoreleasepool {
        static char self[4096], dataDir[4096], exeDir[4096], p1[4096], p2[4096], p3[4096];
        uint32_t size = sizeof(self);
        if (_NSGetExecutablePath(self, &size) != 0) snprintf(self, sizeof(self), "%s", argv[0]);
        snprintf(exeDir, sizeof(exeDir), "%s", self);
        char* slash = strrchr(exeDir, '/');
        if (slash) *slash = 0;
        NSString* res = NSBundle.mainBundle.resourcePath;
        snprintf(p1, sizeof(p1), "%s/palettes", res ? res.UTF8String : exeDir);
        snprintf(p2, sizeof(p2), "%s/palettes", exeDir);
        snprintf(p3, sizeof(p3), "%s/../share/w4native/palettes", exeDir);
        const char* const paletteDirs[] = { p1, p2, p3, NULL };
        const char* home = getenv("HOME");
        if (home) snprintf(dataDir, sizeof(dataDir), "%s/Library/Application Support/w4native", home);
        // Started from Finder the working directory is "/": F9 screenshots go to the Desktop then.
        char cwd[8];
        if (home && getcwd(cwd, sizeof(cwd)) && !strcmp(cwd, "/")) {
            char desktop[4096];
            snprintf(desktop, sizeof(desktop), "%s/Desktop", home);
            chdir(desktop);
        }

        // Drop Finder's -psn_ argument. Without a cart (and none bundled) the
        // cart browser opens.
        char** args = calloc((size_t)argc + 1, sizeof(char*));
        int n = 0;
        for (int i = 0; i < argc; i++) {
            if (i > 0 && !strncmp(argv[i], "-psn_", 5)) continue;
            args[n++] = argv[i];
        }

        [NSApplication sharedApplication];
        NSApp.activationPolicy = NSApplicationActivationPolicyRegular;
        buildMenu();

        w4n_Host host = {
            .selfPath = self, .dataDir = home ? dataDir : NULL, .paletteDirs = paletteDirs,
            .listDir = listDir, .makeDirs = makeDirs, .unixTime = unixTime,
            .setFullscreen = setFullscreen, .isFullscreen = isFullscreen,
            .currentDir = currentDir, .setTitle = setTitle, .quit = quit,
        };
        w4n_PlayerOptions opt;
        int rc = w4n_playerStart(n, args, &host, &opt);
        if (rc == 1) {
            for (int i = 1; i < n; i++) {
                if (!strcmp(args[i], "--version") || !strcmp(args[i], "-h") || !strcmp(args[i], "--help")) return 0;
            }
        }
        if (rc != 0) return rc;

        W4App* app = [W4App new];
        NSApp.delegate = app;
        [app start:&opt];
        [NSApp activateIgnoringOtherApps:YES];
        [NSApp run];
    }
    return 0;
}
