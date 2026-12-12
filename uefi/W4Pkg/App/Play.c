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
  - Audio: none yet. The APU still runs inside w4_runtimeUpdate, so the
    emulation is the same as on the desktop.

  SPDX-License-Identifier: ISC
**/
#include "W4.h"
#include "runtime.h"
#include "wasm.h"
#include "bundle.h"

#define FB_BYTES  (160 * 160 / 4)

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
} SESSION;

STATIC SESSION  mS;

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
  mS.Memory = w4_wasmInit ();
  mS.Booted = TRUE;
  w4_runtimeInit (mS.Memory, &mS.Disk);
  UiSetCartMemory (mS.Memory);
  w4_wasmLoadModule (mS.Cart->Bytes, (int)mS.Cart->Size);
}

STATIC
VOID
SetInput (
  VOID
  )
{
  UINTN  P;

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
  mS.State = AllocatePool ((UINTN)w4_runtimeSerializeSize ());
  DiskPaths ();
  DiskLoad ();
  LogPrint ("play: %a (%d bytes)\n", Cart->Path, Cart->Size);

  gW4Composite = PlayComposite;
  Result       = MenuBack;
  if (SetJump (&gW4Recover) != 0) {
    // exit() inside the core: the cart is dead. Show why.
    AsciiSPrint (Error, sizeof (Error), "%a", LogLastLine ());
    LogPrint ("play: %a stopped\n", Cart->Title);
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

    if (mS.In.Menu) {
      gW4RecoverArmed = FALSE;           // the menu doesn't run cart code
      DiskFlush (TRUE);
      Result = UiPauseMenu (mS.Frame, mS.CartPalette, Cart->Title, mS.HaveState, CanGoBack);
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
      } else if (Result == MenuBack || Result == MenuExit || Result == MenuPowerOff) {
        break;
      }

      continue;                          // show the next frame before running more
    }

    SetInput ();
    w4_runtimeUpdate ();
    DiskFlush (FALSE);
  }

Done:
  gW4RecoverArmed = FALSE;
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

  ZeroMem (&mS, sizeof (mS));
  return Result;
}
