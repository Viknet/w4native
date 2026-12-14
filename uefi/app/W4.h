/** @file
  W4.efi - WASM-4 player for UEFI boot services (w4native).

  SPDX-License-Identifier: ISC
**/
#ifndef W4_H_
#define W4_H_

#include "efi.h"

#ifdef W4N_VERSION
#define W4_VERSION  W4N_VERSION         // from the Makefile
#else
#define W4_VERSION  "dev"
#endif

//
// Log.c - one log for everything: libc stdout/stderr (core and wasm3
// messages), our own messages. Mirrored to the console while it is in text
// mode, kept in RAM and saved as \w4native\w4native.log.
//
VOID
LogInit (
  VOID
  );

VOID
EFIAPI
LogPrint (
  IN CONST CHAR8  *Format,
  ...
  );

VOID
LogWrite (
  IN CONST CHAR8  *Text,
  IN UINTN        Length
  );

VOID
LogConsole (
  IN BOOLEAN  Enabled
  );

CONST CHAR8 *
LogLastLine (
  VOID
  );

CONST CHAR8 *
LogText (
  OUT UINTN  *Length
  );

//
// Files.c - paths are CHAR8, relative to the Shell's current directory when
// started from the Shell, otherwise to the root of the volume W4.efi was
// loaded from. '/' and '\' both work.
//
EFI_STATUS
FilesInit (
  IN EFI_HANDLE  ImageHandle
  );

EFI_STATUS
FileRead (
  IN  CONST CHAR8  *Path,
  OUT VOID         **Data,
  OUT UINTN        *Size
  );

EFI_STATUS
FileWrite (
  IN CONST CHAR8  *Path,
  IN CONST VOID   *Data,
  IN UINTN        Size,
  IN BOOLEAN      Append
  );

EFI_STATUS
FileDelete (
  IN CONST CHAR8  *Path
  );

#define FILE_PATH_MAX  320
#define FILE_NAME_MAX  64

typedef struct {
  CHAR8    Path[FILE_PATH_MAX];         // openable with FileRead
  CHAR8    Name[FILE_NAME_MAX];         // file name without the extension
} FILE_ITEM;

EFI_STATUS
FileList (
  IN     CONST CHAR8  *Dir,
  IN     CONST CHAR8  *Ext,             // ".wasm"
  IN OUT FILE_ITEM    **Items,          // grown with ReallocatePool; FreePool when done
  IN OUT UINTN        *Count
  );

UINTN
FileVolumeCount (
  VOID
  );

CONST CHAR8 *
FileImagePath (
  VOID
  );                                    // W4.efi itself, "vol0:\..." ("" if unknown)

UINTN
ArgCount (
  VOID
  );

CONST CHAR8 *
ArgGet (
  IN UINTN  Index
  );

BOOLEAN
ArgsLineIsOptions (
  IN CONST CHAR8  *Line
  );                                    // not empty, not a # comment

VOID
ArgsSetLine (
  IN CONST CHAR8  *Line
  );                                    // replace the arguments with "W4.efi <Line>"

BOOLEAN
ArgsTakeFlag (
  IN CONST CHAR8  *Flag
  );                                    // remove Flag from the arguments; TRUE if it was there

//
// Main.c - recovery from exit()/abort() inside the core or wasm3.
//
extern BASE_LIBRARY_JUMP_BUFFER  gW4Recover;

// Hung-cart guard (Play.c). Input callbacks count presses of Esc and the
// pad's Start / Back / Guide here; they keep running while cart code hangs.
extern volatile UINT32  gW4MenuPresses;
// wasm3 (src/wasm3, see its README.md): set to stop cart code at its next loop iteration.
extern volatile int     w4n_interrupt;

// Average and worst time of the cart's update() over the last 30 frames (us).
VOID
PlayGameTime (
  OUT UINT64  *AvgUs,
  OUT UINT64  *MaxUs
  );
extern BOOLEAN                   gW4RecoverArmed;

//
// Headless.c
//
EFI_STATUS
RunHeadless (
  IN UINTN  FirstArg
  );

//
// Timing.c - TSC clock and 60 Hz frame pacing.
//
VOID
TimingInit (
  VOID
  );

VOID
TimingShutdown (
  VOID
  );

VOID
TimingDescribe (
  VOID
  );

UINT64
TimingNow (
  VOID
  );

UINT64
TimingFrequency (
  VOID
  );

UINT64
TimingTicksToUs (
  IN UINT64  Ticks
  );

UINT64
TimingMsToTicks (
  IN UINT64  Ms
  );

VOID
WaitUntil (
  IN UINT64  Deadline
  );

VOID
FrameStart (
  IN UINT32  Hz
  );

BOOLEAN                                 // TRUE: late, the caller may skip showing this frame
FrameWait (
  VOID
  );

VOID
FrameNoteSkip (
  VOID
  );

UINT64
FrameSkipCount (
  VOID
  );

VOID
FrameResync (
  VOID
  );

VOID
FrameDescribe (
  VOID
  );

//
// Video.c - the 160x160 picture, scaled and centred on the GOP.
//
#define VIDEO_MODE_AUTO  (-1)           // native (EDID), else the largest mode
#define VIDEO_MODE_KEEP  (-2)           // the mode W4.efi was started in

typedef struct {
  INT32      Mode;                      // VIDEO_MODE_* or a GOP mode number
  BOOLEAN    NoWc;                      // -nowc: don't make the framebuffer write-combining
  BOOLEAN    ForceBlt;                  // -blt:  present with GOP Blt only
  UINT32     SlowPresentMs;             // -slowpresent: add this much to every present (testing)
} VIDEO_OPTIONS;

EFI_STATUS
VideoInit (
  IN CONST VIDEO_OPTIONS  *Opt
  );

VOID
VideoShutdown (
  VOID
  );

VOID
VideoDescribe (
  VOID
  );

VOID
VideoExplainMemoryType (
  VOID
  );                                    // MTRR / PAT details into the log (-info)

VOID
VideoChangeMode (
  IN INT32  Step                        // F5 -1 / F6 +1
  );

VOID
VideoCyclePath (                        // F7
  VOID
  );

VOID
VideoStatusText (
  OUT CHAR8  *Line1,
  OUT CHAR8  *Line2,
  OUT CHAR8  *Line3,
  IN  UINTN  Size
  );

VOID
VideoInvalidate (
  VOID
  );                                    // repaint everything at the next present

VOID
VideoPresent (
  IN CONST UINT32  *Palette,            // 4 x 0x00RRGGBB
  IN CONST UINT8   *Framebuffer         // 160x160 2bpp, WASM-4 layout
  );

BOOLEAN
VideoScreenToGame (
  IN  UINT32  ScreenX,
  IN  UINT32  ScreenY,
  OUT INT32   *X,
  OUT INT32   *Y
  );

VOID
VideoScreenSize (
  OUT UINT32  *W,
  OUT UINT32  *H
  );

//
// Input.c - pads, keyboards, pointers, polled once per frame.
//
#define INPUT_KEY(Scan, Char)  (((UINT32)(Scan) << 16) | (UINT16)(Char))
#define INPUT_KEY_REPEAT       BIT31    // typematic repeat (not a new press)
#define INPUT_KEY_PAD          BIT30    // made by a gamepad for menus (not a keyboard key)
#define INPUT_KEY_FLAGS        (INPUT_KEY_REPEAT | INPUT_KEY_PAD)

typedef struct {
  UINT8      Pads[4];                   // W4_BUTTON_* per player
  INT16      MouseX, MouseY;            // 160x160 space
  UINT8      MouseButtons;
  BOOLEAN    MouseSeen;                 // a pointer device has reported
  BOOLEAN    Menu;                      // Esc, or Start/Back/Guide on a pad
  BOOLEAN    KeyMenu;                   // Esc on a keyboard
  BOOLEAN    PadChordMenu;              // Guide, or Start+Back together, on a pad
  UINT8      PadSystem;                 // held on any pad: Start 1, Back 2 (Play.c: for carts that load a file)
  BOOLEAN    Quit;                      // Ctrl+C
  BOOLEAN    SaveState;                 // right bumper on a pad
  BOOLEAN    LoadState;                 // left bumper on a pad
  UINT32     Keys[16];                  // key presses this poll (INPUT_KEY), pads add menu keys
  UINTN      KeyCount;
} INPUT_STATE;

VOID
InputInit (
  IN UINT32   KeyHoldMs,
  IN BOOLEAN  RawKeyboards              // read keyboards raw where possible (RawKbd.c)
  );

VOID
InputShutdown (
  VOID
  );

VOID
InputPoll (
  OUT INPUT_STATE  *State
  );

VOID
InputFlush (
  VOID
  );

UINTN
InputPadCount (
  VOID
  );

//
// Menu.c - screens drawn with the core's own 8x8 font into a private
// 160x160 framebuffer (20 columns x 20 rows), scaled like a game.
//
typedef struct {
  CHAR8      Name[FILE_NAME_MAX];
  UINT32     Colors[4];                 // file order: Colors[0] = WASM-4 colour 1
} PALETTE;

extern PALETTE  *gPalettes;             // display overrides, sorted by name
extern UINTN    gPaletteCount;
extern INT32    gPaletteIndex;          // -1: the cart's own palette
extern BOOLEAN  gPaletteReversed;

VOID
PalettesLoad (
  IN CONST CHAR8  *Dir,
  IN CONST CHAR8  *Initial              // -palette NAME, or NULL
  );

VOID
PaletteApply (
  IN  CONST UINT32  *CartPalette,
  OUT UINT32        *Display
  );

CONST CHAR8 *
PaletteLabel (
  VOID
  );                                    // "12/140 Name (reversed)" or "cart palette"

BOOLEAN
PaletteHotkey (
  IN UINT32  Key                        // ] [ \\ 0 as on the desktop; TRUE if used
  );

// F5 / F6 / F7: video mode and present path, with a status overlay. TRUE if used.
BOOLEAN
VideoHotkey (
  IN UINT32  Key
  );

BOOLEAN
VideoOverlayActive (
  VOID
  );

VOID
UiDrawVideoOverlay (
  IN UINT8  *Framebuffer
  );

BOOLEAN
PaletteOverlayActive (
  VOID
  );

VOID
UiTarget (
  IN UINT8  *Framebuffer                // NULL: back to the cart's memory
  );

VOID
UiSetCartMemory (
  IN UINT8  *Memory                     // wasm memory (WASM-4 layout), NULL when none
  );

VOID
UiText (
  IN CONST CHAR8  *Text,
  IN INT32        X,
  IN INT32        Y,
  IN UINT8        Fg,                   // colour 1-4, 0 = transparent
  IN UINT8        Bg
  );

VOID
UiRect (
  IN INT32  X,
  IN INT32  Y,
  IN INT32  W,
  IN INT32  H,
  IN UINT8  Fill,
  IN UINT8  Border
  );

VOID
UiDrawPaletteOverlay (
  IN UINT8  *Framebuffer
  );

VOID
UiDrawCursor (
  IN UINT8  *Framebuffer,
  IN INT32  X,
  IN INT32  Y
  );

typedef enum {
  MenuResume,
  MenuSaveState,
  MenuLoadState,
  MenuReset,
  MenuLoadRom,                          // pick a file for a cart that loads one
  MenuBack,                             // to the cart list
  MenuExit,                             // to the Shell / firmware
  MenuPowerOff
} MENU_ACTION;

MENU_ACTION
UiPauseMenu (
  IN CONST UINT8   *GameFramebuffer,
  IN CONST UINT32  *CartPalette,
  IN CONST CHAR8   *Title,
  IN BOOLEAN       HaveState,
  IN BOOLEAN       CanGoBack,
  IN BOOLEAN       CanLoadRom
  );

// Returns the chosen index into Items, or MenuExit / MenuPowerOff negated - 1.
INTN
UiPicker (
  IN FILE_ITEM  *Items,
  IN UINTN      Count
  );

// A list of files under a title, with [Back]: the chosen index, or -1.
INTN
UiFilePicker (
  IN CONST CHAR8  *Title,
  IN FILE_ITEM    *Items,
  IN UINTN        Count
  );

VOID
UiMessage (
  IN CONST CHAR8  *Title,
  IN CONST CHAR8  *Text                 // wrapped to the screen; waits for a key
  );

VOID
UiShow (
  IN CONST CHAR8  *Title,
  IN CONST CHAR8  *Text,                // wrapped to the screen; shown once, no wait
  IN CONST CHAR8  *Footer   OPTIONAL
  );

//
// Survey.c - `-info` keyboard survey (before InputInit), keyboard helpers
//
typedef enum {
  KbdKindVirtual,                       // no device path (console splitter)
  KbdKindUsb,
  KbdKindPs2,                           // ACPI PNP0303 / PNP030B (i8042)
  KbdKindOther
} KBD_KIND;

VOID
KeyboardSurvey (
  VOID
  );

KBD_KIND
KeyboardKind (
  IN EFI_HANDLE  Handle
  );

// The driver that produces the keyboard on Handle (to detach), or NULL.
EFI_HANDLE
KeyboardProducer (
  IN EFI_HANDLE  Handle
  );

//
// RawKbd.c - keyboards read raw, with real releases (InputInit/Poll/Shutdown call these)
//
VOID
RawKbdInit (
  VOID
  );

UINTN
RawKbdCount (
  VOID
  );

VOID
RawKbdPoll (
  IN     UINT64       Now,
  IN OUT INPUT_STATE  *St
  );

VOID
RawKbdShutdown (
  VOID
  );

//
// Play.c
//
typedef struct {
  CHAR8      Path[FILE_PATH_MAX];       // the cart file, or W4.efi for a bundled cart
  CHAR8      Title[FILE_NAME_MAX];
  UINT8      *Bytes;
  UINTN      Size;
} CART;

EFI_STATUS
CartLoad (
  IN  CONST CHAR8  *Path,               // NULL: the cart bundled into W4.efi
  OUT CART         *Cart
  );

VOID
CartFree (
  IN CART  *Cart
  );

MENU_ACTION
PlayCart (
  IN CART     *Cart,
  IN BOOLEAN  CanGoBack
  );

//
// The frontend's half of the upstream window.h contract.
//
typedef VOID (*W4_COMPOSITE_FN)(
  IN CONST UINT32  *Palette,
  IN CONST UINT8   *Framebuffer
  );

extern W4_COMPOSITE_FN  gW4Composite;

#endif
