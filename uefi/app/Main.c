/** @file
  W4.efi entry point.

    W4.efi [options] [cart.wasm]             play (cart picker when no cart is given)
    W4.efi -headless cart.wasm [options]     hash run, see Headless.c
    W4.efi -batch FILE                       one W4.efi command line per line of FILE
    W4.efi -version
    ... -poweroff                            switch the machine off when done

  Without options (started from a boot entry or the launcher) the first
  line of \w4native\options.txt that is not empty or a # comment is used.

  Play options:
    -mode N|keep     GOP mode (default: the display's native mode, else the largest)
    -blt             present with GOP Blt only
    -nowc            don't make the framebuffer write-combining
    -wcbsp           apply write-combining on this CPU only (not via MP Services)
    -wcdebug         trace the write-combining steps on screen
    -palette NAME    start with a palette from \w4native\palettes
    -kbhold MS       keyboard: a key counts as held this long before it repeats (600)
    -info            more detail in the log (memory types, GOP modes)

  A cart appended to W4.efi (`w4 bundle`) plays directly.

  The application runs on its own 1 MiB stack: firmware stacks are small
  (often 64-128 KiB) and wasm3's interpreter is stack-hungry when compiling.
  exit()/abort() from the core or wasm3 (a wasm trap, a bad cart) long-jump
  back to the point armed with gW4Recover instead of halting.

  SPDX-License-Identifier: ISC
**/
#include "W4.h"
#include "Fw.h"
#include <w4libc.h>
#include "efi.h"

#include "window.h"

#define STACK_SIZE  SIZE_1MB

BASE_LIBRARY_JUMP_BUFFER  gW4Recover;
BOOLEAN                   gW4RecoverArmed;
W4_COMPOSITE_FN           gW4Composite;

STATIC BASE_LIBRARY_JUMP_BUFFER  mReturn;     // back to the firmware stack
STATIC EFI_STATUS                mResult;
STATIC BOOLEAN                   mPowerOff;

//
// Upstream window.h contract. w4_windowBoot is never used: we drive frames.
//
void
w4_windowComposite (
  const uint32_t  *palette,
  const uint8_t   *framebuffer
  )
{
  if (gW4Composite != NULL) {
    gW4Composite (palette, framebuffer);
  }
}

void
w4_windowBoot (
  const char  *title
  )
{
}

STATIC
VOID
LibcExit (
  int  Status
  )
{
  if (gW4RecoverArmed) {
    gW4RecoverArmed = FALSE;
    LongJump (&gW4Recover, (UINTN)(UINT32)Status | BIT31);   // never 0
  }

  LogPrint ("fatal: exit(%d) outside a recovery point\n", Status);
  LongJump (&mReturn, 1);
}

STATIC
VOID
SaveLog (
  VOID
  )
{
  CONST CHAR8  *Text;
  UINTN        Length;

  Text = LogText (&Length);
  if ((Text != NULL) && (Length > 0)) {
    FileWrite ("\\w4native\\w4native.log", Text, Length, FALSE);
  }
}

STATIC
VOID
ListModes (
  VOID
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL          *Gop;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *Info;
  UINTN                                 Size;
  UINT32                                M;

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop))) {
    return;
  }

  for (M = 0; M < Gop->Mode->MaxMode; M++) {
    if (!EFI_ERROR (Gop->QueryMode (Gop, M, &Size, &Info))) {
      LogPrint ("video: mode %d: %dx%d%a\n", M, Info->HorizontalResolution, Info->VerticalResolution, M == Gop->Mode->Mode ? " (current)" : "");
      FreePool (Info);
    }
  }
}

//
// Every *.wasm in \carts\ of every volume (boot volume first), then next to W4.efi.
//
STATIC
VOID
FindCarts (
  OUT FILE_ITEM  **Items,
  OUT UINTN      *Count
  )
{
  CHAR8  Dir[FILE_PATH_MAX];
  UINTN  V, N;

  *Items = NULL;
  *Count = 0;
  for (V = 0; V < FileVolumeCount (); V++) {
    AsciiSPrint (Dir, sizeof (Dir), "vol%d:\\carts", V);
    FileList (Dir, ".wasm", Items, Count);
  }

  AsciiStrCpyS (Dir, sizeof (Dir), FileImagePath ());
  for (N = AsciiStrLen (Dir); N > 0 && Dir[N - 1] != '\\'; N--) {
  }

  if (N >= 7 && AsciiStriCmp (Dir + N - 7, "\\carts\\") != 0) {
    Dir[N - 1] = 0;
    if (Dir[N - 2] == ':') {
      Dir[N - 1] = '\\';
      Dir[N]     = 0;
    }

    FileList (Dir, ".wasm", Items, Count);
  }

  LogPrint ("carts: %d found on %d volumes\n", *Count, FileVolumeCount ());
}

STATIC
MENU_ACTION
PlayPath (
  IN CONST CHAR8  *Path,
  IN BOOLEAN      CanGoBack
  )
{
  CART         Cart;
  EFI_STATUS   Status;
  MENU_ACTION  Action;
  CHAR8        Text[FILE_PATH_MAX + 40];

  Status = CartLoad (Path, &Cart);
  if (EFI_ERROR (Status)) {
    AsciiSPrint (Text, sizeof (Text), "%a\n\n%r", Path, Status);
    LogPrint ("play: cannot load %a: %r\n", Path, Status);
    UiMessage ("Cannot load cart", Text);
    return MenuBack;
  }

  Action = PlayCart (&Cart, CanGoBack);
  CartFree (&Cart);
  return Action;
}

STATIC
EFI_STATUS
RunPlayer (
  IN UINTN  FirstArg
  )
{
  VIDEO_OPTIONS  Vo;
  CONST CHAR8    *A, *CartPath = NULL, *Palette = NULL;
  UINT32         KeyHold = 600;
  BOOLEAN        Info    = FALSE;
  BOOLEAN        RawKbd  = TRUE;
  UINTN          I, Count;
  FILE_ITEM      *Items;
  INTN           Choice;
  MENU_ACTION    Action;
  CART           Bundled;
  EFI_STATUS     Status;

  Vo.Mode     = VIDEO_MODE_AUTO;
  Vo.NoWc     = FALSE;
  Vo.ForceBlt = FALSE;
  Vo.SlowPresentMs = 0;
  for (I = FirstArg; I < ArgCount (); I++) {
    A = ArgGet (I);
    if ((AsciiStriCmp (A, "-mode") == 0) && (I + 1 < ArgCount ())) {
      A       = ArgGet (++I);
      Vo.Mode = AsciiStriCmp (A, "keep") == 0 ? VIDEO_MODE_KEEP : (INT32)AsciiStrDecimalToUintn (A);
    } else if (AsciiStriCmp (A, "-blt") == 0) {
      Vo.ForceBlt = TRUE;
    } else if ((AsciiStriCmp (A, "-slowpresent") == 0) && (I + 1 < ArgCount ())) {
      Vo.SlowPresentMs = (UINT32)AsciiStrDecimalToUintn (ArgGet (++I));
    } else if (AsciiStriCmp (A, "-nowc") == 0) {
      Vo.NoWc = TRUE;
    } else if (AsciiStriCmp (A, "-wcbsp") == 0) {
      gWcBspOnly = TRUE;
    } else if (AsciiStriCmp (A, "-wcdebug") == 0) {
      gWcDebug = TRUE;
    } else if ((AsciiStriCmp (A, "-palette") == 0) && (I + 1 < ArgCount ())) {
      Palette = ArgGet (++I);
    } else if ((AsciiStriCmp (A, "-kbhold") == 0) && (I + 1 < ArgCount ())) {
      KeyHold = (UINT32)AsciiStrDecimalToUintn (ArgGet (++I));
    } else if (AsciiStriCmp (A, "-kbfirmware") == 0) {
      RawKbd = FALSE;
    } else if (AsciiStriCmp (A, "-info") == 0) {
      Info = TRUE;
    } else if (A[0] == '-') {
      LogPrint ("unknown option %a (see docs/UEFI.md)\n", A);
      return EFI_INVALID_PARAMETER;
    } else {
      CartPath = A;
    }
  }

  LogPrint ("w4native %a (UEFI x86-64), firmware %s %d.%d, UEFI %d.%d\n", W4_VERSION, gST->FirmwareVendor, gST->FirmwareRevision >> 16, gST->FirmwareRevision & 0xFFFF, gST->Hdr.Revision >> 16, (gST->Hdr.Revision & 0xFFFF) / 10);
  TimingInit ();
  TimingDescribe ();
  if (Info) {
    ListModes ();
  }

  LogConsole (FALSE);                    // the console is under the picture from here on
  gST->ConOut->EnableCursor (gST->ConOut, FALSE);   // its blinking cursor too
  Status = VideoInit (&Vo);
  if (EFI_ERROR (Status)) {
    LogConsole (TRUE);
    gST->ConOut->EnableCursor (gST->ConOut, TRUE);
    LogPrint ("w4native: no usable display (%r), see the log\n", Status);
    TimingShutdown ();
    return Status;
  }

  if (Info) {
    VideoExplainMemoryType ();
  }

  if (Info) {
    KeyboardSurvey ();                   // while the firmware still owns the keyboards
  }

  InputInit (KeyHold, RawKbd);
  PalettesLoad ("vol0:\\w4native\\palettes", Palette);

  if (!EFI_ERROR (CartLoad (NULL, &Bundled))) {
    LogPrint ("play: cart bundled into W4.efi\n");
    Action = PlayCart (&Bundled, FALSE);
    CartFree (&Bundled);
  } else if (CartPath != NULL) {
    Action = PlayPath (CartPath, FALSE);
  } else {
    FindCarts (&Items, &Count);
    do {
      Choice = UiPicker (Items, Count);
      Action = Choice >= 0 ? PlayPath (Items[Choice].Path, TRUE) : (MENU_ACTION)(-Choice - 1);
    } while (Action == MenuBack);

    if (Items != NULL) {
      FreePool (Items);
    }
  }

  InputShutdown ();
  VideoShutdown ();
  FrameDescribe ();
  TimingShutdown ();
  gST->ConOut->ClearScreen (gST->ConOut);
  gST->ConOut->EnableCursor (gST->ConOut, TRUE);
  LogConsole (TRUE);
  if (Action == MenuPowerOff) {
    SaveLog ();
    gRT->ResetSystem (EfiResetShutdown, EFI_SUCCESS, 0, NULL);
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
RunHeadlessRecovering (
  VOID
  )
{
  EFI_STATUS  Status;

  if (SetJump (&gW4Recover) == 0) {
    gW4RecoverArmed = TRUE;
    Status          = RunHeadless (2);
  } else {
    LogPrint ("error: %a\n", LogLastLine ());
    Status = EFI_ABORTED;
  }

  gW4RecoverArmed = FALSE;
  return Status;
}

//
// -batch FILE: every line that isn't empty or a # comment is a W4.efi
// command line; only -headless and -version runs are allowed there.
//
STATIC
EFI_STATUS
RunBatch (
  IN CONST CHAR8  *Path
  )
{
  VOID         *Data;
  CHAR8        *Text, *Line;
  UINTN        Size, I, Runs = 0;
  EFI_STATUS   Status, Worst = EFI_SUCCESS;
  CONST CHAR8  *Mode;

  if ((Path == NULL) || EFI_ERROR (FileRead (Path, &Data, &Size))) {
    LogPrint ("batch: cannot read %a\n", Path != NULL ? Path : "(no file given)");
    return EFI_NOT_FOUND;
  }

  Text = AllocateZeroPool (Size + 1);
  if (Text == NULL) {
    FreePool (Data);
    return EFI_OUT_OF_RESOURCES;
  }

  CopyMem (Text, Data, Size);
  FreePool (Data);
  for (Line = Text, I = 0; I <= Size; I++) {
    if ((Text[I] != '\n') && (Text[I] != 0)) {
      continue;
    }

    Text[I] = 0;
    if (ArgsLineIsOptions (Line)) {
      ArgsSetLine (Line);
      Mode = ArgGet (1);
      if (AsciiStrCmp (Mode, "-headless") == 0) {
        Status = RunHeadlessRecovering ();
      } else if (AsciiStrCmp (Mode, "-version") == 0) {
        LogPrint ("w4native %a (UEFI x86-64)\n", W4_VERSION);
        Status = EFI_SUCCESS;
      } else {
        LogPrint ("batch: only -headless and -version lines run: %a\n", Line);
        Status = EFI_INVALID_PARAMETER;
      }

      if (EFI_ERROR (Status)) {
        Worst = Status;
      }

      Runs++;
    }

    Line = Text + I + 1;
  }

  FreePool (Text);
  LogPrint ("batch: %d runs\n", Runs);
  return Worst;
}

STATIC
VOID
EFIAPI
MainOnOwnStack (
  IN VOID  *Context1,
  IN VOID  *Context2
  )
{
  CONST CHAR8  *Mode;

  mPowerOff = ArgsTakeFlag ("-poweroff");
  Mode      = ArgGet (1);
  if ((Mode != NULL) && (AsciiStrCmp (Mode, "-headless") == 0)) {
    mResult = RunHeadlessRecovering ();
  } else if ((Mode != NULL) && (AsciiStrCmp (Mode, "-batch") == 0)) {
    mResult = RunBatch (ArgGet (2));
  } else if ((Mode != NULL) && (AsciiStrCmp (Mode, "-version") == 0)) {
    LogPrint ("w4native %a (UEFI x86-64)\n", W4_VERSION);
    mResult = EFI_SUCCESS;
  } else {
    mResult = RunPlayer (1);
  }

  LongJump (&mReturn, 1);
}

EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  VOID        *Stack;
  EFI_STATUS  Status;

  LogInit ();
  w4libc_setExit (LibcExit);

  Status = FilesInit (ImageHandle);
  if (EFI_ERROR (Status)) {
    LogPrint ("w4native: cannot inspect the loaded image: %r\n", Status);
    return Status;
  }

  //
  // A boot option runs us with the 5-minute watchdog armed (TIMERS.md).
  //
  gBS->SetWatchdogTimer (0, 0, 0, NULL);

  Stack = AllocatePages (EFI_SIZE_TO_PAGES (STACK_SIZE));
  if (Stack == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  mResult = EFI_ABORTED;
  if (SetJump (&mReturn) == 0) {
    SwitchStack (MainOnOwnStack, NULL, NULL, (UINT8 *)Stack + STACK_SIZE);
  }

  InputShutdown ();                      // after a fatal error: reattach keyboards (no-op otherwise)
  FreePages (Stack, EFI_SIZE_TO_PAGES (STACK_SIZE));
  SaveLog ();
  if (mPowerOff) {
    gRT->ResetSystem (EfiResetShutdown, EFI_SUCCESS, 0, NULL);
  }

  return mResult;
}
