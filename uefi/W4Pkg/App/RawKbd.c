/** @file
  Keyboards read raw, with real key releases (docs/ROADMAP.md, "Keyboard").

  UEFI's keyboard protocols report presses and repeats, never releases. So
  for each keyboard W4.efi can read itself, the firmware's driver is
  detached (DisconnectController) and reattached on exit (ConnectController):

  - PS/2 (i8042, ACPI PNP0303/PNP030B): ports 0x64/0x60 drained by a 1 ms
    timer event, scancode set 1 (the controller's translation, as firmware
    leaves it): release = press | 0x80, E0 prefix for extended keys.
  - USB HID keyboard interfaces (protocol 1): boot protocol, 8-byte reports
    (modifier bits + up to 6 key codes) from an async interrupt transfer;
    the callback compares each report with the previous one.

  Both produce key down/up events in HID usage codes. Each poll turns them
  into game buttons (the desktop key map), menu keys (US layout, with
  W4.efi's own typematic repeat) and Ctrl+C. Interfaces that also carry a
  pointer (mice with macro keys) stay with the firmware.

  Verified on the GPD Win Max 2 (AMI 5.24) with -info (Survey.c): both kinds
  detach, report releases and reattach.

  SPDX-License-Identifier: ISC
**/

#include "W4.h"
#include "Fw.h"
#include "runtime.h"
#include <Library/IoLib.h>
#include <Protocol/AbsolutePointer.h>
#include <Protocol/SimplePointer.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/UsbIo.h>

#define MAX_RAW         8
#define RING            256              // events; power of two
#define REPEAT_DELAY_MS 400
#define REPEAT_MS       60

// HID usages used by name
#define U_C       0x06
#define U_ENTER   0x28
#define U_LCTRL   0xE0
#define U_RCTRL   0xE4
#define U_LSHIFT  0xE1
#define U_RSHIFT  0xE5

typedef struct {
  EFI_HANDLE             Handle;
  EFI_HANDLE             Producer;      // the firmware driver we detached
  BOOLEAN                Usb;
  // USB
  EFI_USB_IO_PROTOCOL    *UsbIo;
  UINT8                  EpIn;
  UINT8                  Interval;
  UINT16                 MaxPacket;
  BOOLEAN                Started;
  UINT8                  Report[8];     // previous report (callback)
  volatile UINT32        Errors;
  UINT32                 SeenErrors;
  UINT64                 LastRestart;
  // PS/2 (timer)
  BOOLEAN                E0;
  UINT8                  E1Skip;
  // main loop
  UINT8                  Down[32];      // bitmap of held HID usages
} RAW;

STATIC RAW        mRaw[MAX_RAW];
STATIC UINTN      mRawCount;
STATIC EFI_EVENT  mPs2Timer;
STATIC RAW        *mPs2;                // the PS/2 keyboard, if taken

// Event ring: written at TPL_NOTIFY (USB callback, PS/2 timer), read by RawKbdPoll.
STATIC volatile UINT16  mRing[RING];    // Kbd << 9 | Down << 8 | Usage
STATIC volatile UINT32  mHead, mTail, mDropped;

// Typematic repeat of the last key pressed (menus).
STATIC UINT8   mRepeatUsage;
STATIC UINT64  mRepeatAt;

STATIC
VOID
Push (
  IN RAW      *R,
  IN UINT8    Usage,
  IN BOOLEAN  Down
  )
{
  if (Usage == 0 || mHead - mTail >= RING) {
    mDropped += (Usage != 0);
    return;
  }

  mRing[mHead % RING] = (UINT16)(((R - mRaw) << 9) | (Down ? BIT8 : 0) | Usage);
  mHead++;
  if (Down && Usage == 0x29) {           // Esc: also seen while a cart hangs
    gW4MenuPresses++;
  }
}

//
// PS/2: scancode set 1 -> HID usage
//
STATIC CONST UINT8  mSet1[0x59] = {
  /* 00 */ 0,    0x29, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2D, 0x2E, 0x2A, 0x2B,
  /* 10 */ 0x14, 0x1A, 0x08, 0x15, 0x17, 0x1C, 0x18, 0x0C, 0x12, 0x13, 0x2F, 0x30, 0x28, 0xE0, 0x04, 0x16,
  /* 20 */ 0x07, 0x09, 0x0A, 0x0B, 0x0D, 0x0E, 0x0F, 0x33, 0x34, 0x35, 0xE1, 0x31, 0x1D, 0x1B, 0x06, 0x19,
  /* 30 */ 0x05, 0x11, 0x10, 0x36, 0x37, 0x38, 0xE5, 0x55, 0xE2, 0x2C, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E,
  /* 40 */ 0x3F, 0x40, 0x41, 0x42, 0x43, 0x53, 0x47, 0x5F, 0x60, 0x61, 0x56, 0x5C, 0x5D, 0x5E, 0x57, 0x59,
  /* 50 */ 0x5A, 0x5B, 0x62, 0x63, 0,    0,    0x64, 0x44, 0x45
};

STATIC
UINT8
Set1E0 (
  IN UINT8  Code
  )
{
  switch (Code) {
    case 0x1C: return 0x58;              // keypad Enter
    case 0x1D: return U_RCTRL;
    case 0x35: return 0x54;              // keypad /
    case 0x38: return 0xE6;              // right Alt
    case 0x47: return 0x4A;              // Home
    case 0x48: return 0x52;              // Up
    case 0x49: return 0x4B;              // Page Up
    case 0x4B: return 0x50;              // Left
    case 0x4D: return 0x4F;              // Right
    case 0x4F: return 0x4D;              // End
    case 0x50: return 0x51;              // Down
    case 0x51: return 0x4E;              // Page Down
    case 0x52: return 0x49;              // Insert
    case 0x53: return 0x4C;              // Delete
    case 0x5B: return 0xE3;              // left GUI
    case 0x5C: return 0xE7;              // right GUI
    case 0x5D: return 0x65;              // Menu
    default:   return 0;                 // incl. E0 2A / E0 36 (fake shifts)
  }
}

STATIC
VOID
Ps2Byte (
  IN RAW    *R,
  IN UINT8  B
  )
{
  UINT8  Code = B & 0x7F;

  if (R->E1Skip > 0) {                   // Pause: E1 1D 45 E1 9D C5
    R->E1Skip--;
    return;
  }

  switch (B) {
    case 0xE0: R->E0 = TRUE; return;
    case 0xE1: R->E1Skip = 5; return;
    case 0x00: case 0xFA: case 0xFE: case 0xFF: case 0xEE:
      return;                            // controller / keyboard responses
    default:
      break;
  }

  Push (R, R->E0 ? Set1E0 (Code) : (Code < sizeof (mSet1) ? mSet1[Code] : 0), (B & 0x80) == 0);
  R->E0 = FALSE;
}

STATIC
VOID
Ps2Drain (
  VOID
  )
{
  UINT8  St;
  UINTN  Guard;

  for (Guard = 0; Guard < 64; Guard++) {
    St = IoRead8 (0x64);
    if (St == 0xFF || !(St & BIT0) || (St & BIT5)) {
      return;                            // nothing, or mouse data (left to its driver)
    }

    Ps2Byte (mPs2, IoRead8 (0x60));
  }
}

STATIC
VOID
EFIAPI
Ps2Tick (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  Ps2Drain ();
}

//
// USB
//
STATIC
EFI_STATUS
EFIAPI
UsbCallback (
  IN VOID    *Data,
  IN UINTN   DataLength,
  IN VOID    *Context,
  IN UINT32  Status
  )
{
  RAW     *R = Context;
  UINT8   *N = Data;
  UINTN   I, J;
  BOOLEAN Found;

  if (Status != EFI_USB_NOERROR) {
    R->Errors++;
    return EFI_SUCCESS;
  }

  if (N == NULL || DataLength < 8 || N[2] == 0x01) {
    return EFI_SUCCESS;                  // short, or ErrorRollOver (too many keys)
  }

  for (I = 0; I < 8; I++) {              // modifiers: bit i = usage E0 + i
    if ((N[0] ^ R->Report[0]) & (1 << I)) {
      Push (R, (UINT8)(0xE0 + I), (N[0] & (1 << I)) != 0);
    }
  }

  for (I = 2; I < 8; I++) {
    for (J = 2, Found = FALSE; J < 8; J++) {
      Found |= (R->Report[I] == N[J]);
    }

    if (R->Report[I] > 0x03 && !Found) {
      Push (R, R->Report[I], FALSE);
    }
  }

  for (I = 2; I < 8; I++) {
    for (J = 2, Found = FALSE; J < 8; J++) {
      Found |= (N[I] == R->Report[J]);
    }

    if (N[I] > 0x03 && !Found) {
      Push (R, N[I], TRUE);
    }
  }

  CopyMem (R->Report, N, 8);
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
UsbStart (
  IN RAW  *R
  )
{
  EFI_USB_DEVICE_REQUEST        Req;
  EFI_USB_INTERFACE_DESCRIPTOR  If;
  UINT32                        Res;

  if (EFI_ERROR (R->UsbIo->UsbGetInterfaceDescriptor (R->UsbIo, &If))) {
    return EFI_DEVICE_ERROR;
  }

  ZeroMem (&Req, sizeof (Req));
  Req.RequestType = 0x21;                // class, interface
  Req.Request     = 0x0B;                // SET_PROTOCOL: boot
  Req.Index       = If.InterfaceNumber;
  R->UsbIo->UsbControlTransfer (R->UsbIo, &Req, EfiUsbNoData, 100, NULL, 0, &Res);
  Req.Request = 0x0A;                    // SET_IDLE 0: report on change only
  R->UsbIo->UsbControlTransfer (R->UsbIo, &Req, EfiUsbNoData, 100, NULL, 0, &Res);
  ZeroMem (R->Report, sizeof (R->Report));
  return R->UsbIo->UsbAsyncInterruptTransfer (R->UsbIo, R->EpIn, TRUE, MAX (R->Interval, 1), MAX (R->MaxPacket, 8), UsbCallback, R);
}

STATIC
VOID
UsbStop (
  IN RAW  *R
  )
{
  R->UsbIo->UsbAsyncInterruptTransfer (R->UsbIo, R->EpIn, FALSE, 0, 0, NULL, NULL);
}

//
// Taking keyboards over
//
STATIC
BOOLEAN
Detach (
  IN RAW  *R
  )
{
  EFI_STATUS  Status;

  R->Producer = KeyboardProducer (R->Handle);
  if (R->Producer == NULL) {
    return FALSE;
  }

  Status = gBS->DisconnectController (R->Handle, R->Producer, NULL);
  if (EFI_ERROR (Status)) {
    LogPrint ("input: keyboard driver detach refused (%r), using the firmware keyboard\n", Status);
    return FALSE;
  }

  return TRUE;
}

STATIC
VOID
Reattach (
  IN RAW  *R
  )
{
  gBS->ConnectController (R->Handle, NULL, NULL, TRUE);
  if (GetProtocol (R->Handle, &gEfiSimpleTextInProtocolGuid) == NULL) {
    gBS->ConnectController (R->Handle, NULL, NULL, TRUE);
  }
}

STATIC
VOID
TryUsb (
  IN EFI_HANDLE  H
  )
{
  RAW                           *R = &mRaw[mRawCount];
  EFI_USB_IO_PROTOCOL           *Usb;
  EFI_USB_DEVICE_DESCRIPTOR     Dev;
  EFI_USB_INTERFACE_DESCRIPTOR  If;
  EFI_USB_ENDPOINT_DESCRIPTOR   Ep;
  UINTN                         I;

  Usb = GetProtocol (H, &gEfiUsbIoProtocolGuid);
  if (Usb == NULL || EFI_ERROR (Usb->UsbGetInterfaceDescriptor (Usb, &If)) ||
      If.InterfaceClass != 3 || If.InterfaceProtocol != 1 ||
      GetProtocol (H, &gEfiSimplePointerProtocolGuid) != NULL ||
      GetProtocol (H, &gEfiAbsolutePointerProtocolGuid) != NULL)
  {
    return;                              // not a keyboard interface, or also a mouse
  }

  ZeroMem (R, sizeof (*R));
  for (I = 0; I < If.NumEndpoints; I++) {
    if (!EFI_ERROR (Usb->UsbGetEndpointDescriptor (Usb, (UINT8)I, &Ep)) &&
        (Ep.EndpointAddress & 0x80) && (Ep.Attributes & 3) == 3)
    {
      R->EpIn      = Ep.EndpointAddress;
      R->Interval  = Ep.Interval;
      R->MaxPacket = Ep.MaxPacketSize;
      break;
    }
  }

  if (R->EpIn == 0) {
    return;
  }

  R->Handle = H;
  R->Usb    = TRUE;
  R->UsbIo  = Usb;
  if (!Detach (R)) {
    return;
  }

  R->Started = !EFI_ERROR (UsbStart (R));
  ZeroMem (&Dev, sizeof (Dev));
  Usb->UsbGetDeviceDescriptor (Usb, &Dev);
  LogPrint ("input: USB keyboard %04x:%04x interface %d read raw%a\n", Dev.IdVendor, Dev.IdProduct, If.InterfaceNumber, R->Started ? "" : " (could not start)");
  mRawCount++;
}

STATIC
VOID
TryPs2 (
  IN EFI_HANDLE  H
  )
{
  RAW  *R = &mRaw[mRawCount];

  if (mPs2 != NULL || IoRead8 (0x64) == 0xFF) {
    return;                              // one controller; none present
  }

  ZeroMem (R, sizeof (*R));
  R->Handle = H;
  if (!Detach (R)) {
    return;
  }

  mPs2 = R;
  mRawCount++;
  if (EFI_ERROR (gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_NOTIFY, Ps2Tick, NULL, &mPs2Timer)) ||
      EFI_ERROR (gBS->SetTimer (mPs2Timer, TimerPeriodic, 10000)))     // 1 ms (or the firmware tick)
  {
    mPs2Timer = NULL;                    // still drained once per poll
  }

  LogPrint ("input: PS/2 keyboard read raw%a\n", mPs2Timer != NULL ? "" : " (no timer: polled per frame)");
}

VOID
RawKbdInit (
  VOID
  )
{
  EFI_HANDLE  *H;
  UINTN       N, I;

  N = FindHandles (&gEfiSimpleTextInProtocolGuid, &H);
  for (I = 0; I < N && mRawCount < MAX_RAW; I++) {
    switch (KeyboardKind (H[I])) {
      case KbdKindUsb: TryUsb (H[I]); break;
      case KbdKindPs2: TryPs2 (H[I]); break;
      default:         break;
    }
  }

  if (N > 0) {
    FreePool (H);
  }
}

UINTN
RawKbdCount (
  VOID
  )
{
  return mRawCount;
}

VOID
RawKbdShutdown (
  VOID
  )
{
  UINTN  I;

  if (mPs2Timer != NULL) {
    gBS->SetTimer (mPs2Timer, TimerCancel, 0);
    gBS->CloseEvent (mPs2Timer);
    mPs2Timer = NULL;
  }

  for (I = 0; I < mRawCount; I++) {
    if (mRaw[I].Usb && mRaw[I].Started) {
      UsbStop (&mRaw[I]);
    }

    Reattach (&mRaw[I]);
  }

  if (mDropped > 0) {
    LogPrint ("input: %d raw key events dropped (queue full)\n", mDropped);
  }

  mRawCount = 0;
  mPs2      = NULL;
  ZeroMem (mRaw, sizeof (mRaw));
}

//
// Polling
//
STATIC
BOOLEAN
IsDown (
  IN UINT8  Usage
  )
{
  UINTN  I;

  for (I = 0; I < mRawCount; I++) {
    if (mRaw[I].Down[Usage >> 3] & (1 << (Usage & 7))) {
      return TRUE;
    }
  }

  return FALSE;
}

// HID usage -> W4 buttons (the desktop key map, README).
STATIC
UINT8
UsageButtons (
  IN UINT8  U,
  IN UINTN  Player
  )
{
  if (Player == 0) {
    switch (U) {
      case 0x52: return W4_BUTTON_UP;
      case 0x51: return W4_BUTTON_DOWN;
      case 0x50: return W4_BUTTON_LEFT;
      case 0x4F: return W4_BUTTON_RIGHT;
      case 0x1B: case 0x19: case 0x0E: case 0x2C:            // x v k space
        return W4_BUTTON_X;
      case 0x1D: case 0x06: case 0x1C: case 0x1A: case 0x0D: // z c y w j
        return W4_BUTTON_Z;
      default:
        return 0;
    }
  }

  switch (U) {
    case 0x2B: return W4_BUTTON_X;       // Tab
    case 0x04: case 0x14: return W4_BUTTON_Z;   // a q
    case 0x16: return W4_BUTTON_LEFT;    // s
    case 0x09: return W4_BUTTON_RIGHT;   // f
    case 0x08: return W4_BUTTON_UP;      // e
    case 0x07: return W4_BUTTON_DOWN;    // d
    default:   return 0;
  }
}

// HID usage -> INPUT_KEY for menus and hotkeys (US layout). 0 = none.
STATIC
UINT32
UsageKey (
  IN UINT8    U,
  IN BOOLEAN  Shift
  )
{
  STATIC CONST CHAR8  Digits[]  = "1234567890";
  STATIC CONST CHAR8  DigitsS[] = "!@#$%^&*()";
  STATIC CONST CHAR8  Punct[]   = "-=[]\\#;'`,./";   // usages 2D..38
  STATIC CONST CHAR8  PunctS[]  = "_+{}|~:\"~<>?";

  if (U >= 0x04 && U <= 0x1D) {
    return INPUT_KEY (SCAN_NULL, (Shift ? L'A' : L'a') + (U - 0x04));
  }

  if (U >= 0x1E && U <= 0x27) {
    return INPUT_KEY (SCAN_NULL, (Shift ? DigitsS : Digits)[U - 0x1E]);
  }

  if (U >= 0x2D && U <= 0x38) {
    return INPUT_KEY (SCAN_NULL, (Shift ? PunctS : Punct)[U - 0x2D]);
  }

  if (U >= 0x3A && U <= 0x43) {
    return INPUT_KEY (SCAN_F1 + (U - 0x3A), 0);
  }

  switch (U) {
    case 0x28: case 0x58: return INPUT_KEY (SCAN_NULL, CHAR_CARRIAGE_RETURN);
    case 0x29: return INPUT_KEY (SCAN_ESC, 0);
    case 0x2A: return INPUT_KEY (SCAN_NULL, CHAR_BACKSPACE);
    case 0x2B: return INPUT_KEY (SCAN_NULL, CHAR_TAB);
    case 0x2C: return INPUT_KEY (SCAN_NULL, L' ');
    case 0x44: return INPUT_KEY (SCAN_F11, 0);
    case 0x45: return INPUT_KEY (SCAN_F12, 0);
    case 0x49: return INPUT_KEY (SCAN_INSERT, 0);
    case 0x4A: return INPUT_KEY (SCAN_HOME, 0);
    case 0x4B: return INPUT_KEY (SCAN_PAGE_UP, 0);
    case 0x4C: return INPUT_KEY (SCAN_DELETE, 0);
    case 0x4D: return INPUT_KEY (SCAN_END, 0);
    case 0x4E: return INPUT_KEY (SCAN_PAGE_DOWN, 0);
    case 0x4F: return INPUT_KEY (SCAN_RIGHT, 0);
    case 0x50: return INPUT_KEY (SCAN_LEFT, 0);
    case 0x51: return INPUT_KEY (SCAN_DOWN, 0);
    case 0x52: return INPUT_KEY (SCAN_UP, 0);
    default:   return 0;
  }
}

STATIC
VOID
AddKey (
  IN OUT INPUT_STATE  *St,
  IN     UINT8        Usage,
  IN     UINT32       Flags
  )
{
  UINT32  Key = UsageKey (Usage, IsDown (U_LSHIFT) || IsDown (U_RSHIFT));

  if (Key != 0 && St->KeyCount < ARRAY_SIZE (St->Keys)) {
    St->Keys[St->KeyCount++] = Key | Flags;
  }
}

VOID
RawKbdPoll (
  IN     UINT64       Now,
  IN OUT INPUT_STATE  *St
  )
{
  EFI_TPL  Old;
  UINT16   E;
  RAW      *R;
  UINT8    U, Bit;
  UINTN    I, Kb;
  BOOLEAN  Down;

  if (mRawCount == 0) {
    return;
  }

  for (I = 0; I < mRawCount; I++) {
    R = &mRaw[I];
    if (R->Usb && R->Errors != R->SeenErrors) {
      R->SeenErrors = R->Errors;
      if (Now - R->LastRestart > TimingMsToTicks (250)) {
        // A failed async transfer may be retired by the host driver: resubmit.
        R->LastRestart = Now;
        UsbStop (R);
        R->Started = !EFI_ERROR (UsbStart (R));
      }
    }
  }

  Old = gBS->RaiseTPL (TPL_NOTIFY);
  if (mPs2 != NULL) {
    Ps2Drain ();
  }

  while (mTail != mHead) {
    E = mRing[mTail % RING];
    mTail++;
    gBS->RestoreTPL (Old);

    Kb   = E >> 9;
    Down = (E & BIT8) != 0;
    U    = (UINT8)E;
    Bit  = (UINT8)(1 << (U & 7));
    R    = &mRaw[Kb];
    if (Down && !(R->Down[U >> 3] & Bit)) {          // a new press (not the keyboard's own repeat)
      R->Down[U >> 3] |= Bit;
      if (U == U_C && (IsDown (U_LCTRL) || IsDown (U_RCTRL))) {
        St->Quit = TRUE;
      } else if (U < U_LCTRL) {
        AddKey (St, U, 0);
        mRepeatUsage = U;
        mRepeatAt    = Now + TimingMsToTicks (REPEAT_DELAY_MS);
      }
    } else if (!Down) {
      R->Down[U >> 3] &= (UINT8)~Bit;
      if (U == mRepeatUsage) {
        mRepeatUsage = 0;
      }
    }

    Old = gBS->RaiseTPL (TPL_NOTIFY);
  }

  gBS->RestoreTPL (Old);

  // Our own typematic repeat for menus.
  if (mRepeatUsage != 0 && IsDown (mRepeatUsage) && (INT64)(Now - mRepeatAt) >= 0) {
    AddKey (St, mRepeatUsage, INPUT_KEY_REPEAT);
    mRepeatAt = Now + TimingMsToTicks (REPEAT_MS);
  }

  // Held keys -> buttons.
  for (U = 4; U < U_LCTRL; U++) {
    if (IsDown (U)) {
      St->Pads[0] |= UsageButtons (U, 0);
      St->Pads[1] |= UsageButtons (U, 1);
    }
  }
}
