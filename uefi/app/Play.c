/** @file
  Playing a cart: the 60 Hz loop around the upstream core.

  - Saves (the cart's 1 KiB disk): "<cart>.disk" next to the cart, else
    \w4native\saves\<title>.disk on the boot volume (read-only cart
    volumes, bundled carts). Written 1 s after the cart changes it and when
    leaving the cart.
  - Savestates live in RAM (pause menu, or 2 / 4 as on the desktop).
  - A wasm trap or other fatal error in the core exits through exit(),
    which long-jumps back here: an error screen with the log tail, then
    back to the cart list.
  - Hung carts: a 100 ms timer watches cart code. One call (start or a
    frame's update) running over HANG_MS, or over PRESS_MS with Esc / Start
    pressed meanwhile, sets wasm3's interrupt flag; the cart traps at its
    next loop iteration and lands on the error screen like any trap.
  - Audio: none yet. The APU still runs inside w4_runtimeUpdate, so the
    emulation is the same as on the desktop.

  SPDX-License-Identifier: ISC
**/
#include "W4.h"
#include "runtime.h"
#include "wasm.h"
#include "boot.h"
#include "bundle.h"

#define FB_BYTES  (160 * 160 / 4)
#define HANG_MS   10000                 // cart code running this long: stopped
#define PRESS_MS  1000                  // ... or this long with Esc / Start pressed

volatile UINT32  gW4MenuPresses;

STATIC volatile UINT64  mCodeStart;     // TSC when cart code was entered, 0 outside
STATIC UINT32           mPressesAtStart;
STATIC volatile UINT8   mStopWhy;       // 0, 1 timeout, 2 pressed
STATIC EFI_EVENT        mWatchdog;
STATIC UINT64           mGameSum, mGameMax, mGameN;        // since PlayGameTime
STATIC UINT64           mGameAll, mGameAllMax, mGameAllN;  // whole session (log)

STATIC
VOID
EFIAPI
WatchdogTick (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  UINT64  Start = mCodeStart, Ran;

  if (Start == 0 || w4n_interrupt) {
    return;
  }

  Ran = AsmReadTsc () - Start;
  if (Ran > TimingMsToTicks (HANG_MS)) {
    mStopWhy = 1;
  } else if (Ran > TimingMsToTicks (PRESS_MS) && gW4MenuPresses != mPressesAtStart) {
    mStopWhy = 2;
  } else {
    return;
  }

  w4n_interrupt = 1;
}

STATIC
VOID
CodeBegin (
  VOID
  )
{
  w4n_interrupt   = 0;
  mStopWhy        = 0;
  mPressesAtStart = gW4MenuPresses;
  mCodeStart      = AsmReadTsc ();
}

STATIC
UINT64
CodeEnd (
  VOID
  )
{
  UINT64  Ran = AsmReadTsc () - mCodeStart;

  mCodeStart = 0;
  return Ran;
}

VOID
PlayGameTime (
  OUT UINT64  *AvgUs,
  OUT UINT64  *MaxUs
  )
{
  STATIC UINT64  Avg, Max;

  if (mGameN >= 30) {                    // a new average every 30 frames: readable
    Avg      = TimingTicksToUs (mGameSum) / mGameN;
    Max      = TimingTicksToUs (mGameMax);
    mGameSum = mGameMax = mGameN = 0;
  }

  *AvgUs = Avg;
  *MaxUs = Max;
}

typedef struct {
  CART       *Cart;
  UINT8      *Memory;                   // wasm memory (WASM-4 memory map)
  w4_Disk    Disk;
  w4_Disk    Saved;                     // what the save file holds
  UINT64     DiskChangedAt;
  CHAR8      DiskPath[FILE_PATH_MAX];
  CHAR8      DiskFallback[FILE_PATH_MAX];
  BOOLEAN    UseFallback;
  VOID       *State;
  BOOLEAN    HaveState;
  BOOLEAN    Booted;
  UINT32     CartPalette[4];
  UINT8      Frame[FB_BYTES];           // last composited frame (for the pause menu)
  UINT8      Scratch[FB_BYTES];         // frame + overlays
  INPUT_STATE  In;
  UINT8      Ignore[4];
  BOOLEAN    SkipPresent;               // behind schedule: run the game, don't show this frame
  UINT8      Skipped;                   // frames not shown in a row                 // buttons held since the menu / picker: ignored until released
  BOOLEAN    RomLoader;                 // the cart takes a file (w4_wasmHasRomLoader)
  UINT8      *Rom;                      // the file it was given (Load ROM), handed over after start
  UINTN      RomSize;
  BOOLEAN    RomPending;
} SESSION;

STATIC SESSION  mS;

//
// Load ROM: a file from \roms\ on any drive for a cart that loads one
// (e.g. a Game Boy ROM for the wasm4-metaboy emulator cart).
//
STATIC
BOOLEAN
ChooseRom (
  VOID
  )
{
  FILE_ITEM   *Items = NULL;
  UINTN       Count  = 0, V;
  CHAR8       Dir[32];
  INTN        Choice;
  VOID        *Data;
  UINTN       Size;
  EFI_STATUS  Status;
  CHAR8       Text[FILE_PATH_MAX + 64];

  for (V = 0; V < FileVolumeCount (); V++) {
    AsciiSPrint (Dir, sizeof (Dir), "vol%d:\\roms", V);
    FileList (Dir, "", &Items, &Count);
  }

  if (Count == 0) {
    UiMessage ("No ROMs", "Put the files for this cart (e.g. Game Boy .gb ROMs) in \\roms\\ on a FAT drive (USB stick).");
    return FALSE;
  }

  for (V = 1; V < Count; V++) {          // by name
    FILE_ITEM  Item = Items[V];
    UINTN      J    = V;

    while (J > 0 && AsciiStriCmp (Items[J - 1].Name, Item.Name) > 0) {
      Items[J] = Items[J - 1];
      J--;
    }

    Items[J] = Item;
  }

  Choice = UiFilePicker ("Load ROM", Items, Count);
  if (Choice < 0) {
    FreePool (Items);
    return FALSE;
  }

  Status = FileRead (Items[Choice].Path, &Data, &Size);
  if (EFI_ERROR (Status)) {
    AsciiSPrint (Text, sizeof (Text), "%a\n\n%r", Items[Choice].Path, Status);
    UiMessage ("Cannot read the ROM", Text);
    FreePool (Items);
    return FALSE;
  }

  LogPrint ("play: ROM %a (%d bytes)\n", Items[Choice].Path, Size);
  if (mS.Rom != NULL) {
    FreePool (mS.Rom);
  }

  mS.Rom     = Data;
  mS.RomSize = Size;
  FreePool (Items);
  return TRUE;
}

//
// Cart files
//
EFI_STATUS
CartLoad (
  IN  CONST CHAR8  *Path,
  OUT CART         *Cart
  )
{
  VOID         *Data;
  UINTN        Size, I, Start;
  uint64_t     Offset;
  uint32_t     Length;
  CHAR8        Title[W4N_BUNDLE_TITLE_MAX];
  EFI_STATUS   Status;
  CONST CHAR8  *Name;

  ZeroMem (Cart, sizeof (*Cart));
  Name = Path != NULL ? Path : FileImagePath ();
  if (Name[0] == 0) {
    return EFI_NOT_FOUND;
  }

  Status = FileRead (Name, &Data, &Size);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  AsciiStrCpyS (Cart->Path, sizeof (Cart->Path), Name);
  if (Path == NULL) {
    // W4.efi itself: a cart appended by `w4 bundle`?
    if (Size < W4N_BUNDLE_FOOTER_SIZE ||
        w4n_bundleParse ((UINT8 *)Data + Size - W4N_BUNDLE_FOOTER_SIZE, Size, &Offset, &Length, Title) != 0)
    {
      FreePool (Data);
      return EFI_NOT_FOUND;
    }

    Cart->Bytes = AllocateCopyPool (Length, (UINT8 *)Data + Offset);
    Cart->Size  = Length;
    FreePool (Data);
    if (Cart->Bytes == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    AsciiStrnCpyS (Cart->Title, sizeof (Cart->Title), Title, sizeof (Cart->Title) - 1);
    if (Cart->Title[0] == 0) {
      AsciiStrCpyS (Cart->Title, sizeof (Cart->Title), "cart");
    }

    return EFI_SUCCESS;
  }

  if (Size > W4N_CART_MAX) {
    LogPrint ("%a: %d bytes, more than a WASM-4 cart can be (64 KiB)\n", Path, Size);
    FreePool (Data);
    return EFI_BAD_BUFFER_SIZE;
  }

  Cart->Bytes = Data;
  Cart->Size  = Size;

  // Title: the file name without directories and extension.
  for (I = 0, Start = 0; Path[I] != 0; I++) {
    if (Path[I] == '\\' || Path[I] == '/' || Path[I] == ':') {
      Start = I + 1;
    }
  }

  AsciiStrnCpyS (Cart->Title, sizeof (Cart->Title), Path + Start, sizeof (Cart->Title) - 1);
  for (I = AsciiStrLen (Cart->Title); I > 0; I--) {
    if (Cart->Title[I - 1] == '.') {
      Cart->Title[I - 1] = 0;
      break;
    }
  }

  return EFI_SUCCESS;
}

VOID
CartFree (
  IN CART  *Cart
  )
{
  if (Cart->Bytes != NULL) {
    FreePool (Cart->Bytes);
  }

  ZeroMem (Cart, sizeof (*Cart));
}

//
// Disk
//
STATIC
VOID
DiskPaths (
  VOID
  )
{
  UINTN  N;

  AsciiSPrint (mS.DiskFallback, sizeof (mS.DiskFallback), "vol0:\\w4native\\saves\\%a.disk", mS.Cart->Title);
  N = AsciiStrLen (mS.Cart->Path);
  if (N > 5 && AsciiStriCmp (mS.Cart->Path + N - 5, ".wasm") == 0) {
    AsciiStrCpyS (mS.DiskPath, sizeof (mS.DiskPath), mS.Cart->Path);
    AsciiStrCpyS (mS.DiskPath + N - 5, sizeof (mS.DiskPath) - (N - 5), ".disk");
    mS.UseFallback = FALSE;
  } else {
    mS.DiskPath[0] = 0;                  // bundled cart: never write next to W4.efi
    mS.UseFallback = TRUE;
  }
}

STATIC
VOID
DiskLoad (
  VOID
  )
{
  VOID   *Data;
  UINTN  Size;

  ZeroMem (&mS.Disk, sizeof (mS.Disk));
  if ((!mS.UseFallback && !EFI_ERROR (FileRead (mS.DiskPath, &Data, &Size))) ||
      !EFI_ERROR (FileRead (mS.DiskFallback, &Data, &Size)))
  {
    mS.Disk.size = (UINT16)MIN (Size, sizeof (mS.Disk.data));
    CopyMem (mS.Disk.data, Data, mS.Disk.size);
    FreePool (Data);
    LogPrint ("disk: %d bytes loaded\n", mS.Disk.size);
  }

  CopyMem (&mS.Saved, &mS.Disk, sizeof (mS.Disk));
  mS.DiskChangedAt = 0;
}

STATIC
VOID
DiskFlush (
  IN BOOLEAN  Now
  )
{
  EFI_STATUS   Status;
  CONST CHAR8  *Path;

  if (CompareMem (&mS.Disk, &mS.Saved, sizeof (mS.Disk)) == 0) {
    mS.DiskChangedAt = 0;
    return;
  }

  if (mS.DiskChangedAt == 0) {
    mS.DiskChangedAt = TimingNow ();
  }

  if (!Now && TimingNow () - mS.DiskChangedAt < TimingMsToTicks (1000)) {
    return;
  }

  for ( ; ;) {
    Path   = mS.UseFallback ? mS.DiskFallback : mS.DiskPath;
    Status = mS.Disk.size == 0 ? FileDelete (Path) : FileWrite (Path, mS.Disk.data, mS.Disk.size, FALSE);
    if (!EFI_ERROR (Status) || mS.UseFallback) {
      break;
    }

    LogPrint ("disk: cannot write %a (%r), using %a\n", Path, Status, mS.DiskFallback);
    mS.UseFallback = TRUE;
  }

  if (EFI_ERROR (Status)) {
    LogPrint ("disk: cannot write %a: %r\n", Path, Status);
  }

  CopyMem (&mS.Saved, &mS.Disk, sizeof (mS.Disk));   // don't retry every frame
  mS.DiskChangedAt = 0;
  FrameResync ();                        // file I/O can take a while
}

//
// Core
//
STATIC
VOID
PlayComposite (
  IN CONST UINT32  *Palette,
  IN CONST UINT8   *Framebuffer
  )
{
  UINT32       Display[4];
  CONST UINT8  *Shown = Framebuffer;

  CopyMem (mS.CartPalette, Palette, sizeof (mS.CartPalette));
  CopyMem (mS.Frame, Framebuffer, FB_BYTES);
  if (mS.SkipPresent) {
    FrameNoteSkip ();
    return;
  }

  PaletteApply (Palette, Display);
  if (PaletteOverlayActive () || VideoOverlayActive () || mS.In.MouseSeen) {
    CopyMem (mS.Scratch, Framebuffer, FB_BYTES);
    UiDrawPaletteOverlay (mS.Scratch);
    UiDrawVideoOverlay (mS.Scratch);
    if (mS.In.MouseSeen) {
      UiDrawCursor (mS.Scratch, mS.In.MouseX, mS.In.MouseY);
    }

    Shown = mS.Scratch;
  }

  VideoPresent (Display, Shown);
}

STATIC
VOID
Boot (
  VOID
  )
{
  if (mS.Booted) {
    w4_wasmDestroy ();
    mS.Booted = FALSE;
  }

  UiSetCartMemory (NULL);
  mS.Booted = TRUE;
  CodeBegin ();                          // runs the cart's start()
  mS.Memory = w4n_bootCart (mS.Cart->Bytes, mS.Cart->Size, &mS.Disk);   // memory sized for the cart
  CodeEnd ();
  UiSetCartMemory (mS.Memory);
  if (mS.State == NULL) {                // sized for the cart's memory (freed when it ends)
    mS.State = AllocatePool ((UINTN)w4_runtimeSerializeSize ());
  }

  mS.RomLoader  = w4_wasmHasRomLoader () != 0;
  mS.RomPending = mS.Rom != NULL;        // handed over after start (the first frame)
}

STATIC
VOID
SetInput (
  VOID
  )
{
  UINTN  P;

  // A cart that loads a file (wasm4-metaboy): a pad's Back / Start are
  // gamepad 2's X / Z (its Game Boy Select / Start).
  if (mS.RomLoader) {
    mS.In.Pads[1] |= (UINT8)(((mS.In.PadSystem & 2) ? W4_BUTTON_X : 0) | ((mS.In.PadSystem & 1) ? W4_BUTTON_Z : 0));
  }

  for (P = 0; P < 4; P++) {
    mS.Ignore[P] &= mS.In.Pads[P];      // released: counts again
    w4_runtimeSetGamepad ((int)P, mS.In.Pads[P] & ~mS.Ignore[P]);
  }

  if (mS.In.MouseSeen) {
    w4_runtimeSetMouse (mS.In.MouseX, mS.In.MouseY, mS.In.MouseButtons);
  }
}

MENU_ACTION
PlayCart (
  IN CART     *Cart,
  IN BOOLEAN  CanGoBack
  )
{
  STATIC MENU_ACTION  Result;
  STATIC CHAR8        Error[400];
  UINTN               K;
  UINT32              Key;

  ZeroMem (&mS, sizeof (mS));
  mS.Cart  = Cart;
  DiskPaths ();
  DiskLoad ();
  LogPrint ("play: %a (%d bytes)\n", Cart->Path, Cart->Size);

  gW4Composite = PlayComposite;
  Result       = MenuBack;
  gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, WatchdogTick, NULL, &mWatchdog);
  if (mWatchdog != NULL) {
    gBS->SetTimer (mWatchdog, TimerPeriodic, 100 * 10000);   // 100 ms
  }

  if (SetJump (&gW4Recover) != 0) {
    // exit() inside the core: the cart is dead. Show why.
    UINT64  Ran = mCodeStart != 0 ? TimingTicksToUs (CodeEnd ()) / 1000 : 0;

    if (mStopWhy == 1) {
      AsciiSPrint (Error, sizeof (Error), "Not responding: the cart ran for %ld s without finishing a frame.", Ran / 1000);
    } else if (mStopWhy == 2) {
      AsciiSPrint (Error, sizeof (Error), "Stopped with Esc / Start after %ld.%ld s without finishing a frame.", Ran / 1000, (Ran / 100) % 10);
    } else {
      AsciiSPrint (Error, sizeof (Error), "%a", LogLastLine ());
    }

    w4n_interrupt = 0;
    mStopWhy      = 0;
    LogPrint ("play: %a stopped: %a\n", Cart->Title, Error);
    UiMessage ("Cart stopped", Error);
    goto Done;
  }

  gW4RecoverArmed = TRUE;
  Boot ();
  VideoInvalidate ();
  InputFlush ();
  SetMem (mS.Ignore, sizeof (mS.Ignore), 0xFF);   // the button that chose the cart
  FrameStart (60);
  for ( ; ;) {
    // Late (slow display): still run the game, skip showing up to 3 frames in a row.
    mS.SkipPresent = FrameWait () && mS.Skipped < 3;
    mS.Skipped     = mS.SkipPresent ? mS.Skipped + 1 : 0;
    InputPoll (&mS.In);
    if (mS.In.Quit) {
      Result = MenuExit;
      break;
    }

    for (K = 0; K < mS.In.KeyCount; K++) {
      Key = mS.In.Keys[K];
      if (Key & INPUT_KEY_FLAGS) {       // repeats and pad menu keys
        continue;
      }

      if (PaletteHotkey (Key) || VideoHotkey (Key)) {
        continue;
      }

      switch (Key & 0xFFFF) {
        case L'2':
          w4_runtimeSerialize (mS.State);
          mS.HaveState = mS.State != NULL;
          break;
        case L'4':
          if (mS.HaveState) {
            w4_runtimeUnserialize (mS.State);
          }

          break;
        case L'r':
        case L'R':
          Boot ();
          break;
        default:
          break;
      }
    }

    // Bumpers: LB = load state, RB = save state (like keys 4 and 2).
    if (mS.In.SaveState && mS.State != NULL) {
      w4_runtimeSerialize (mS.State);
      mS.HaveState = TRUE;
    }

    if (mS.In.LoadState && mS.HaveState) {
      w4_runtimeUnserialize (mS.State);
    }

    // For a cart that loads a file, Start / Back go to the cart: the menu is
    // Esc, Guide, or Start+Back together.
    if (mS.RomLoader ? (mS.In.KeyMenu || mS.In.PadChordMenu) : mS.In.Menu) {
      gW4RecoverArmed = FALSE;           // the menu doesn't run cart code
      DiskFlush (TRUE);
      Result = UiPauseMenu (mS.Frame, mS.CartPalette, Cart->Title, mS.HaveState, CanGoBack, mS.RomLoader);
      VideoInvalidate ();
      InputFlush ();
      SetMem (mS.Ignore, sizeof (mS.Ignore), 0xFF);   // the button that chose the item
      FrameResync ();
      gW4RecoverArmed = TRUE;
      if (Result == MenuSaveState && mS.State != NULL) {
        w4_runtimeSerialize (mS.State);
        mS.HaveState = TRUE;
      } else if (Result == MenuLoadState && mS.HaveState) {
        w4_runtimeUnserialize (mS.State);
      } else if (Result == MenuReset) {
        Boot ();
      } else if (Result == MenuLoadRom) {
        gW4RecoverArmed = FALSE;
        BOOLEAN  Chosen = ChooseRom ();  // a menu: no cart code runs
        VideoInvalidate ();
        InputFlush ();
        SetMem (mS.Ignore, sizeof (mS.Ignore), 0xFF);
        FrameResync ();
        gW4RecoverArmed = TRUE;
        if (Chosen) {
          Boot ();                       // the cart starts again with the file
        }
      } else if (Result == MenuBack || Result == MenuExit || Result == MenuPowerOff) {
        break;
      }

      continue;                          // show the next frame before running more
    }

    SetInput ();
    CodeBegin ();
    w4_runtimeUpdate ();
    if (mS.RomPending) {                 // after start, as the web player does
      INT32  Rc;

      mS.RomPending = FALSE;
      Rc = w4_wasmLoadRom (mS.Rom, (UINT32)mS.RomSize);
      if (Rc != 0) {
        LogPrint ("play: %a\n", Rc == -1 ? "the cart doesn't load files" : "the ROM is too large for the cart's memory");
      }
    }

    {
      UINT64  T = CodeEnd ();

      mGameSum += T;
      mGameAll += T;
      mGameN++;
      mGameAllN++;
      mGameMax    = MAX (mGameMax, T);
      mGameAllMax = MAX (mGameAllMax, T);
    }

    DiskFlush (FALSE);
  }

Done:
  gW4RecoverArmed = FALSE;
  if (mWatchdog != NULL) {
    gBS->CloseEvent (mWatchdog);
    mWatchdog = NULL;
  }

  if (mGameAllN > 0) {
    LogPrint (
      "play: game code %ld us/frame average, %ld us worst, over %ld frames\n",
      TimingTicksToUs (mGameAll) / mGameAllN,
      TimingTicksToUs (mGameAllMax),
      mGameAllN
      );
  }

  mGameAll = mGameAllMax = mGameAllN = 0;
  mGameSum = mGameMax = mGameN = 0;
  gW4Composite    = NULL;
  UiSetCartMemory (NULL);
  DiskFlush (TRUE);
  if (mS.Booted) {
    w4_wasmDestroy ();
    mS.Booted = FALSE;
  }

  if (mS.State != NULL) {
    FreePool (mS.State);
  }

  if (mS.Rom != NULL) {
    FreePool (mS.Rom);
  }

  ZeroMem (&mS, sizeof (mS));
  return Result;
}
