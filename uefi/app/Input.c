/** @file
  Input (docs/UEFI.md, "Input"):

  - Gamepads: Xbox 360 / XInput USB interfaces (class FF/5D/01), which no
    firmware driver claims, read raw with UsbAsyncInterruptTransfer: real
    press and release. Players 1-4 in discovery order. D-pad or left stick
    = directions, A/X = button X, B/Y = button Z (as on the desktop);
    Start, Back or Guide = menu (for a cart that loads a file, Back / Start
    are gamepad 2's X / Z and the menu is Guide or Start+Back together:
    Play.c); LB / RB = load / save state. In menus
    the pad also gives arrows (repeating), Enter (A/X) and Esc (B/Y).
  - Keyboards: every physical SimpleTextInputEx device. UEFI reports key
    presses and typematic repeats but no releases, so a release is
    inferred when the repeats of a key stop (INPUT.md: 2.5 repeat intervals,
    at least 60 ms) or, before the first repeat, after KeyHoldMs. Fine for
    menus, a fallback for playing: a tap counts as a short hold, and only
    the most recent key repeats, so holding two keys at once doesn't work.
    Key map as on the desktop (README).
  - Pointers: physical AbsolutePointer devices (tablets, touch screens),
    else SimplePointer (relative, mice).

  Parts from FwInfo Live.c (see Fw.h).

  SPDX-License-Identifier: ISC
**/
#include "W4.h"
#include "Fw.h"
#include "runtime.h"
#include "efi.h"

#define MAX_KBD       8
#define MAX_PAD       4
#define MAX_PTR       8
#define MAX_HELD      8
#define PAD_DATA      64
#define STICK_DEAD    12000
#define PAD_REPEAT_DELAY_MS  400  // menu auto-repeat of a held direction
#define PAD_REPEAT_MS        110

// XInput report buttons (INPUT.md)
#define XB_UP     BIT0
#define XB_DOWN   BIT1
#define XB_LEFT   BIT2
#define XB_RIGHT  BIT3
#define XB_START  BIT4
#define XB_BACK   BIT5
#define XB_LB     BIT8
#define XB_RB     BIT9
#define XB_GUIDE  BIT10
#define XB_A      BIT12
#define XB_B      BIT13
#define XB_X      BIT14
#define XB_Y      BIT15

typedef struct {
  UINT32    Key;                         // INPUT_KEY ()
  UINT64    First, Last, FirstRepeat;
  UINT32    Repeats;
} HELD;

typedef struct {
  EFI_HANDLE                           Handle;
  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL    *Ex;
  EFI_SIMPLE_TEXT_INPUT_PROTOCOL       *In;
  EFI_KEY_TOGGLE_STATE                 OrigToggle;
  BOOLEAN                              Exposed;
  HELD                                 Held[MAX_HELD];
  UINTN                                HeldCount;
} KBD;

typedef struct {
  EFI_USB_IO_PROTOCOL    *Usb;
  UINT8                  EpIn;
  UINT16                 MaxPacket;
  BOOLEAN                Started;
  // written by the USB completion callback
  volatile UINT32        Seq;
  volatile UINT32        Errors;
  volatile UINTN         Len;
  UINT8                  Data[PAD_DATA];
  // main loop
  UINT32                 SeenErrors;
  UINT8                  Cur[PAD_DATA];
  UINTN                  CurLen;
  UINT16                 Buttons;
  UINT8                  Dirs;          // W4_BUTTON_UP/DOWN/LEFT/RIGHT held (D-pad or stick)
  UINT64                 DirRepeatAt;   // menu auto-repeat of a held direction
  UINT64                 LastRestart;
} PAD;

typedef struct {
  EFI_SIMPLE_POINTER_PROTOCOL    *Rel;
  EFI_ABSOLUTE_POINTER_PROTOCOL  *Abs;
  INT64                          AccX, AccY;   // relative motion not yet turned into pixels
} PTR;

STATIC KBD     mKbd[MAX_KBD];
STATIC UINTN   mKbdCount;
STATIC PAD     mPad[MAX_PAD];
STATIC UINTN   mPadCount;
STATIC PTR     mPtr[MAX_PTR];
STATIC UINTN   mPtrCount;
STATIC UINT64  mKeyHold;                 // ticks a key counts as held before its first repeat
STATIC INT32   mMouseX = 80, mMouseY = 80;
STATIC UINT8   mMouseButtons;
STATIC BOOLEAN mMouseSeen;

//
// Keyboards
//
STATIC
VOID
FindKeyboards (
  VOID
  )
{
  EFI_HANDLE  *H;
  UINTN       N, I, K;
  BOOLEAN     Known;

  // SimpleTextInputEx devices first, then legacy-only SimpleTextIn ones.
  // Handles without a device path are virtual (the console splitter).
  N = FindHandles (&gEfiSimpleTextInputExProtocolGuid, &H);
  for (I = 0; I < N && mKbdCount < MAX_KBD; I++) {
    if (DevicePathFromHandle (H[I]) != NULL) {
      mKbd[mKbdCount].Handle = H[I];
      mKbd[mKbdCount].Ex     = GetProtocol (H[I], &gEfiSimpleTextInputExProtocolGuid);
      mKbd[mKbdCount].In     = GetProtocol (H[I], &gEfiSimpleTextInProtocolGuid);
      mKbdCount++;
    }
  }

  if (N > 0) {
    FreePool (H);
  }

  N = FindHandles (&gEfiSimpleTextInProtocolGuid, &H);
  for (I = 0; I < N && mKbdCount < MAX_KBD; I++) {
    for (K = 0, Known = FALSE; K < mKbdCount; K++) {
      Known |= (mKbd[K].Handle == H[I]);
    }

    if (!Known && DevicePathFromHandle (H[I]) != NULL) {
      mKbd[mKbdCount].Handle = H[I];
      mKbd[mKbdCount].In     = GetProtocol (H[I], &gEfiSimpleTextInProtocolGuid);
      mKbdCount++;
    }
  }

  if (N > 0) {
    FreePool (H);
  }

  if (mKbdCount == 0 && RawKbdCount () == 0) {
    // No physical keyboard found: fall back to the console input.
    mKbd[0].Ex = NULL;
    mKbd[0].In = gST->ConIn;
    mKbdCount  = 1;
  }
}

STATIC
UINT8
KeyButtons (
  IN UINT32  Key,
  IN UINTN   Player
  )
{
  UINT16  Scan = (UINT16)(Key >> 16);
  CHAR16  C    = (CHAR16)(Key & 0xFFFF);

  if (C >= L'A' && C <= L'Z') {
    C = C - L'A' + L'a';
  }

  if (Player == 0) {
    switch (Scan) {
      case SCAN_UP:    return W4_BUTTON_UP;
      case SCAN_DOWN:  return W4_BUTTON_DOWN;
      case SCAN_LEFT:  return W4_BUTTON_LEFT;
      case SCAN_RIGHT: return W4_BUTTON_RIGHT;
      default:         break;
    }

    switch (C) {
      case L'x': case L'v': case L'k': case L' ':
        return W4_BUTTON_X;
      case L'z': case L'c': case L'y': case L'w': case L'j':
        return W4_BUTTON_Z;
      default:
        return 0;
    }
  }

  switch (C) {
    case L'\t':           return W4_BUTTON_X;
    case L'a': case L'q': return W4_BUTTON_Z;
    case L's':            return W4_BUTTON_LEFT;
    case L'f':            return W4_BUTTON_RIGHT;
    case L'e':            return W4_BUTTON_UP;
    case L'd':            return W4_BUTTON_DOWN;
    default:              return 0;
  }
}

STATIC
VOID
PollKeyboard (
  IN     KBD          *Kb,
  IN     UINT64       Now,
  IN OUT INPUT_STATE  *St
  )
{
  EFI_KEY_DATA  Kd;
  EFI_STATUS    Status;
  UINT32        Key;
  UINTN         Guard, I;
  BOOLEAN       Ctrl;
  HELD          *H;

  for (Guard = 0; Guard < 32; Guard++) {
    ZeroMem (&Kd, sizeof (Kd));
    if (Kb->Ex != NULL) {
      Status = Kb->Ex->ReadKeyStrokeEx (Kb->Ex, &Kd);
    } else if (Kb->In != NULL) {
      Status = Kb->In->ReadKeyStroke (Kb->In, &Kd.Key);
    } else {
      break;
    }

    if (EFI_ERROR (Status)) {
      break;
    }

    if (Kd.Key.ScanCode == SCAN_NULL && Kd.Key.UnicodeChar == CHAR_NULL) {
      continue;                          // a lone modifier (partial keystroke)
    }

    Key  = INPUT_KEY (Kd.Key.ScanCode, Kd.Key.UnicodeChar);
    Ctrl = (Kd.KeyState.KeyShiftState & EFI_SHIFT_STATE_VALID) &&
           (Kd.KeyState.KeyShiftState & (EFI_LEFT_CONTROL_PRESSED | EFI_RIGHT_CONTROL_PRESSED));
    if (Kd.Key.UnicodeChar == 0x03 || (Ctrl && (Kd.Key.UnicodeChar | 0x20) == L'c')) {
      St->Quit = TRUE;
      continue;
    }

    for (I = 0, H = NULL; I < Kb->HeldCount; I++) {
      if (Kb->Held[I].Key == Key) {
        H = &Kb->Held[I];
      }
    }

    if (H != NULL && (Now - H->Last) < TimingMsToTicks (700)) {
      // typematic repeat of a held key
      if (H->Repeats++ == 0) {
        H->FirstRepeat = Now;
      }

      H->Last = Now;
      if (St->KeyCount < ARRAY_SIZE (St->Keys)) {
        St->Keys[St->KeyCount++] = Key | INPUT_KEY_REPEAT;
      }

      continue;
    }

    if (H == NULL && Kb->HeldCount < MAX_HELD) {
      H = &Kb->Held[Kb->HeldCount++];
    }

    if (H != NULL) {
      H->Key     = Key;
      H->First   = Now;
      H->Last    = Now;
      H->Repeats = 0;
    }

    if (St->KeyCount < ARRAY_SIZE (St->Keys)) {
      St->Keys[St->KeyCount++] = Key;
    }
  }

  // Expire holds whose repeats stopped; what's left is "down".
  for (I = 0; I < Kb->HeldCount; ) {
    UINT64  Limit;

    H = &Kb->Held[I];
    if (H->Repeats == 0) {
      Limit = mKeyHold;
    } else if (H->Repeats == 1) {
      Limit = TimingMsToTicks (150);
    } else {
      Limit = MAX (TimingMsToTicks (60), DivU64x32 ((H->Last - H->FirstRepeat) * 5 / 2, H->Repeats - 1));
    }

    if (Now - H->Last > Limit) {
      Kb->Held[I] = Kb->Held[--Kb->HeldCount];
      continue;
    }

    St->Pads[0] |= KeyButtons (H->Key, 0);
    St->Pads[1] |= KeyButtons (H->Key, 1);
    I++;
  }
}

//
// Gamepads (XInput)
//
STATIC
EFI_STATUS
EFIAPI
PadCallback (
  IN VOID    *Data,
  IN UINTN   DataLength,
  IN VOID    *Context,
  IN UINT32  Status
  )
{
  PAD    *P = Context;
  UINTN  N;

  if (Status != EFI_USB_NOERROR) {
    P->Errors++;
    return EFI_SUCCESS;
  }

  if (Data != NULL && DataLength > 0) {
    N = MIN (DataLength, PAD_DATA);
    CopyMem (P->Data, Data, N);
    P->Len = N;
    P->Seq++;
    if (N >= 4 && P->Data[0] == 0x00 && ((P->Data[2] | (P->Data[3] << 8)) & (XB_START | XB_BACK | XB_GUIDE))) {
      gW4MenuPresses++;                  // seen while a cart hangs (Play.c)
    }
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
StartPad (
  IN PAD  *P
  )
{
  return P->Usb->UsbAsyncInterruptTransfer (P->Usb, P->EpIn, TRUE, 1, MIN (P->MaxPacket, PAD_DATA), PadCallback, P);
}

STATIC
VOID
StopPad (
  IN PAD  *P
  )
{
  P->Usb->UsbAsyncInterruptTransfer (P->Usb, P->EpIn, FALSE, 0, 0, NULL, NULL);
}

STATIC
VOID
FindPads (
  VOID
  )
{
  EFI_HANDLE                    *H;
  UINTN                         N, I;
  UINT8                         E, EpOut;
  EFI_USB_IO_PROTOCOL           *Usb;
  EFI_USB_INTERFACE_DESCRIPTOR  If;
  EFI_USB_DEVICE_DESCRIPTOR     Dev;
  EFI_USB_ENDPOINT_DESCRIPTOR   Ep;
  PAD                           *P;

  N = FindHandles (&gEfiUsbIoProtocolGuid, &H);
  for (I = 0; I < N && mPadCount < MAX_PAD; I++) {
    Usb = GetProtocol (H[I], &gEfiUsbIoProtocolGuid);
    if (Usb == NULL || EFI_ERROR (Usb->UsbGetInterfaceDescriptor (Usb, &If)) || EFI_ERROR (Usb->UsbGetDeviceDescriptor (Usb, &Dev))) {
      continue;
    }

    if (If.InterfaceClass != 0xFF || If.InterfaceSubClass != 0x5D || If.InterfaceProtocol != 0x01) {
      continue;
    }

    P = &mPad[mPadCount];
    ZeroMem (P, sizeof (*P));
    P->Usb = Usb;
    EpOut  = 0;
    for (E = 0; E < If.NumEndpoints; E++) {
      if (!EFI_ERROR (Usb->UsbGetEndpointDescriptor (Usb, E, &Ep)) && (Ep.Attributes & 3) == 3) {
        if ((Ep.EndpointAddress & 0x80) && P->EpIn == 0) {
          P->EpIn      = Ep.EndpointAddress;
          P->MaxPacket = Ep.MaxPacketSize;
        } else if (!(Ep.EndpointAddress & 0x80) && EpOut == 0) {
          EpOut = Ep.EndpointAddress;
        }
      }
    }

    if (P->EpIn == 0) {
      continue;
    }

    if (EpOut != 0) {
      // XInput LED: "player N on" (0x06 + N). Harmless for pads without LEDs.
      UINT8   Led[3] = { 0x01, 0x03, (UINT8)(0x06 + mPadCount) };
      UINTN   Len    = sizeof (Led);
      UINT32  Res;
      Usb->UsbSyncInterruptTransfer (Usb, EpOut, Led, &Len, 100, &Res);
    }

    P->Started = !EFI_ERROR (StartPad (P));
    LogPrint ("input: XInput pad %04x:%04x -> player %d%a\n", Dev.IdVendor, Dev.IdProduct, mPadCount + 1, P->Started ? "" : " (could not start)");
    mPadCount++;
  }

  if (N > 0) {
    FreePool (H);
  }
}

STATIC
VOID
PollPad (
  IN     UINTN        Index,
  IN     UINT64       Now,
  IN OUT INPUT_STATE  *St
  )
{
  PAD      *P = &mPad[Index];
  EFI_TPL  Old;
  UINT32   Err;
  UINT16   B, Pressed;
  INT16    Lx, Ly;
  UINT8    W;

  Old = gBS->RaiseTPL (TPL_NOTIFY);      // snapshot with the callback blocked
  Err = P->Errors;
  if (P->Len > 0) {
    P->CurLen = P->Len;
    CopyMem (P->Cur, P->Data, P->CurLen);
  }

  gBS->RestoreTPL (Old);

  if (Err != P->SeenErrors) {
    P->SeenErrors = Err;
    if (Now - P->LastRestart > TimingMsToTicks (250)) {
      // A failed async transfer may be retired by the host driver: resubmit.
      P->LastRestart = Now;
      StopPad (P);
      P->Started = !EFI_ERROR (StartPad (P));
    }
  }

  if (P->CurLen < 14 || P->Cur[0] != 0x00) {
    return;                              // no input report yet
  }

  B  = (UINT16)(P->Cur[2] | (P->Cur[3] << 8));
  Lx = (INT16)(P->Cur[6] | (P->Cur[7] << 8));
  Ly = (INT16)(P->Cur[8] | (P->Cur[9] << 8));   // up is positive
  W  = 0;
  if (B & (XB_A | XB_X)) {
    W |= W4_BUTTON_X;
  }

  if (B & (XB_B | XB_Y)) {
    W |= W4_BUTTON_Z;
  }

  if ((B & XB_LEFT) || Lx < -STICK_DEAD) {
    W |= W4_BUTTON_LEFT;
  }

  if ((B & XB_RIGHT) || Lx > STICK_DEAD) {
    W |= W4_BUTTON_RIGHT;
  }

  if ((B & XB_UP) || Ly > STICK_DEAD) {
    W |= W4_BUTTON_UP;
  }

  if ((B & XB_DOWN) || Ly < -STICK_DEAD) {
    W |= W4_BUTTON_DOWN;
  }

  St->Pads[Index] |= W;
  Pressed    = B & ~P->Buttons;
  P->Buttons = B;
  if (Pressed & (XB_START | XB_BACK | XB_GUIDE)) {
    St->Menu = TRUE;
  }

  // For carts that load a file (Play.c): Start/Back held, and the menu chord.
  if (B & XB_START) {
    St->PadSystem |= 1;
  }

  if (B & XB_BACK) {
    St->PadSystem |= 2;
  }

  if ((Pressed & XB_GUIDE) || (((B & (XB_START | XB_BACK)) == (XB_START | XB_BACK)) && (Pressed & (XB_START | XB_BACK)))) {
    St->PadChordMenu = TRUE;
  }

  if (Pressed & XB_LB) {
    St->LoadState = TRUE;
  }

  if (Pressed & XB_RB) {
    St->SaveState = TRUE;
  }

  // Keys for menus, tagged INPUT_KEY_PAD: directions from the D-pad or the
  // stick (auto-repeated while held, like a keyboard), A/X = Enter, B/Y = Esc.
  {
    UINT8   Dirs     = W & (W4_BUTTON_UP | W4_BUTTON_DOWN | W4_BUTTON_LEFT | W4_BUTTON_RIGHT);
    UINT8   New      = Dirs & ~P->Dirs;
    UINT8   Emit     = New;
    UINT32  Flags    = INPUT_KEY_PAD;

    if (New != 0) {
      P->DirRepeatAt = Now + TimingMsToTicks (PAD_REPEAT_DELAY_MS);
    } else if (Dirs != 0 && (INT64)(Now - P->DirRepeatAt) >= 0) {
      Emit           = Dirs;
      Flags         |= INPUT_KEY_REPEAT;
      P->DirRepeatAt = Now + TimingMsToTicks (PAD_REPEAT_MS);
    }

    P->Dirs = Dirs;
    if (St->KeyCount + 6 <= ARRAY_SIZE (St->Keys)) {
      if (Emit & W4_BUTTON_UP)    { St->Keys[St->KeyCount++] = INPUT_KEY (SCAN_UP, 0) | Flags; }
      if (Emit & W4_BUTTON_DOWN)  { St->Keys[St->KeyCount++] = INPUT_KEY (SCAN_DOWN, 0) | Flags; }
      if (Emit & W4_BUTTON_LEFT)  { St->Keys[St->KeyCount++] = INPUT_KEY (SCAN_LEFT, 0) | Flags; }
      if (Emit & W4_BUTTON_RIGHT) { St->Keys[St->KeyCount++] = INPUT_KEY (SCAN_RIGHT, 0) | Flags; }
      if (Pressed & (XB_A | XB_X)) { St->Keys[St->KeyCount++] = INPUT_KEY (SCAN_NULL, CHAR_CARRIAGE_RETURN) | INPUT_KEY_PAD; }
      if (Pressed & (XB_B | XB_Y)) { St->Keys[St->KeyCount++] = INPUT_KEY (SCAN_ESC, 0) | INPUT_KEY_PAD; }
    }
  }
}

//
// Pointers
//
STATIC
VOID
FindPointers (
  VOID
  )
{
  EFI_HANDLE  *H;
  UINTN       N, I;

  N = FindHandles (&gEfiAbsolutePointerProtocolGuid, &H);
  for (I = 0; I < N && mPtrCount < MAX_PTR; I++) {
    if (DevicePathFromHandle (H[I]) != NULL) {
      mPtr[mPtrCount++].Abs = GetProtocol (H[I], &gEfiAbsolutePointerProtocolGuid);
    }
  }

  if (N > 0) {
    FreePool (H);
  }

  N = FindHandles (&gEfiSimplePointerProtocolGuid, &H);
  for (I = 0; I < N && mPtrCount < MAX_PTR; I++) {
    if (DevicePathFromHandle (H[I]) != NULL) {
      mPtr[mPtrCount++].Rel = GetProtocol (H[I], &gEfiSimplePointerProtocolGuid);
    }
  }

  if (N > 0) {
    FreePool (H);
  }
}

STATIC
VOID
PollPointers (
  VOID
  )
{
  EFI_SIMPLE_POINTER_STATE    Rs;
  EFI_ABSOLUTE_POINTER_STATE  As;
  UINTN                       I;
  UINT32                      W, H;
  INT32                       X, Y;
  PTR                         *P;

  for (I = 0; I < mPtrCount; I++) {
    P = &mPtr[I];
    if (P->Abs != NULL && !EFI_ERROR (P->Abs->GetState (P->Abs, &As))) {
      EFI_ABSOLUTE_POINTER_MODE  *M = P->Abs->Mode;
      if (M->AbsoluteMaxX > M->AbsoluteMinX && M->AbsoluteMaxY > M->AbsoluteMinY) {
        VideoScreenSize (&W, &H);
        if (VideoScreenToGame (
              (UINT32)DivU64x64Remainder ((As.CurrentX - M->AbsoluteMinX) * W, M->AbsoluteMaxX - M->AbsoluteMinX + 1, NULL),
              (UINT32)DivU64x64Remainder ((As.CurrentY - M->AbsoluteMinY) * H, M->AbsoluteMaxY - M->AbsoluteMinY + 1, NULL),
              &X,
              &Y
              ))
        {
          mMouseX = X;
          mMouseY = Y;
        }
      }

      mMouseButtons = 0;
      if (As.ActiveButtons & EFI_ABSP_TouchActive) {
        mMouseButtons |= W4_MOUSE_LEFT;
      }

      if (As.ActiveButtons & EFI_ABS_AltActive) {
        mMouseButtons |= W4_MOUSE_RIGHT;
      }

      mMouseSeen = TRUE;
    } else if (P->Rel != NULL && !EFI_ERROR (P->Rel->GetState (P->Rel, &Rs))) {
      // 4 game pixels per millimetre: the whole screen in 4 cm.
      UINT64  Rx = P->Rel->Mode->ResolutionX != 0 ? P->Rel->Mode->ResolutionX : 8;
      UINT64  Ry = P->Rel->Mode->ResolutionY != 0 ? P->Rel->Mode->ResolutionY : 8;
      P->AccX += (INT64)Rs.RelativeMovementX * 4;
      P->AccY += (INT64)Rs.RelativeMovementY * 4;
      mMouseX += (INT32)(P->AccX / (INT64)Rx);
      mMouseY += (INT32)(P->AccY / (INT64)Ry);
      P->AccX %= (INT64)Rx;
      P->AccY %= (INT64)Ry;
      mMouseX = MAX (0, MIN (159, mMouseX));
      mMouseY = MAX (0, MIN (159, mMouseY));
      mMouseButtons = (Rs.LeftButton ? W4_MOUSE_LEFT : 0) | (Rs.RightButton ? W4_MOUSE_RIGHT : 0);
      mMouseSeen    = TRUE;
    }
  }
}

//
// Public
//
VOID
InputInit (
  IN UINT32   KeyHoldMs,
  IN BOOLEAN  RawKeyboards
  )
{
  UINTN                 K;
  EFI_KEY_TOGGLE_STATE  Toggle;

  mKeyHold = TimingMsToTicks (KeyHoldMs);
  if (RawKeyboards) {
    RawKbdInit ();                       // takes these away from the firmware
  }

  FindKeyboards ();                      // the rest: SimpleTextInputEx with guessed releases
  FindPads ();
  FindPointers ();

  // Partial keystrokes: lone modifiers arrive as empty keys (skipped) instead
  // of being merged into the next key, so Ctrl+C etc. stay reliable.
  for (K = 0; K < mKbdCount; K++) {
    if (mKbd[K].Ex != NULL) {
      Toggle = EFI_TOGGLE_STATE_VALID | EFI_KEY_STATE_EXPOSED;
      mKbd[K].Exposed = !EFI_ERROR (mKbd[K].Ex->SetState (mKbd[K].Ex, &Toggle));
    }
  }

  LogPrint ("input: %d keyboards read raw, %d through the firmware (keys count as held %d ms before repeating), %d XInput pads, %d pointers\n", RawKbdCount (), mKbdCount, KeyHoldMs, mPadCount, mPtrCount);
}

VOID
InputShutdown (
  VOID
  )
{
  UINTN                 I;
  EFI_KEY_TOGGLE_STATE  Toggle;

  for (I = 0; I < mPadCount; I++) {
    if (mPad[I].Started) {
      StopPad (&mPad[I]);
    }
  }

  for (I = 0; I < mKbdCount; I++) {
    if (mKbd[I].Exposed) {
      Toggle = EFI_TOGGLE_STATE_VALID;   // partial keystrokes off again
      mKbd[I].Ex->SetState (mKbd[I].Ex, &Toggle);
    }
  }

  RawKbdShutdown ();                     // the firmware gets its keyboards back
  mPadCount = mKbdCount = mPtrCount = 0;
  ZeroMem (mKbd, sizeof (mKbd));
  ZeroMem (mPad, sizeof (mPad));
  ZeroMem (mPtr, sizeof (mPtr));
}

VOID
InputPoll (
  OUT INPUT_STATE  *St
  )
{
  UINT64  Now = AsmReadTsc ();
  UINTN   I;

  ZeroMem (St, sizeof (*St));
  for (I = 0; I < mKbdCount; I++) {
    PollKeyboard (&mKbd[I], Now, St);
  }

  RawKbdPoll (Now, St);
  for (I = 0; I < mPadCount; I++) {
    PollPad (I, Now, St);
  }

  PollPointers ();
  St->MouseX       = (INT16)mMouseX;
  St->MouseY       = (INT16)mMouseY;
  St->MouseButtons = mMouseButtons;
  St->MouseSeen    = mMouseSeen;
  for (I = 0; I < St->KeyCount; I++) {
    if (St->Keys[I] == INPUT_KEY (SCAN_ESC, 0)) {   // keyboard Esc (pad B/Y only means Esc inside menus)
      St->Menu    = TRUE;
      St->KeyMenu = TRUE;
    }
  }
}

// Forget held keys (after the menu, so a key held there doesn't leak into the game).
VOID
InputFlush (
  VOID
  )
{
  INPUT_STATE  St;
  UINTN        I;

  InputPoll (&St);
  for (I = 0; I < mKbdCount; I++) {
    mKbd[I].HeldCount = 0;
  }
}

UINTN
InputPadCount (
  VOID
  )
{
  return mPadCount;
}
