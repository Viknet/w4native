/** @file
  `-info` keyboard survey: groundwork for reading keyboards raw
  (docs/ROADMAP.md, "Keyboard: real key releases").

  Runs before InputInit, while the firmware owns every keyboard. For each
  SimpleTextIn / SimpleTextInputEx handle it logs the device path, the kind
  (USB HID with its class/subclass/protocol, PS/2 = ACPI PNP0303/PNP030B)
  and every driver that has the handle open. Then, for each physical
  keyboard: detach the driver that produces it (DisconnectController),
  record its raw input for a few seconds while the screen asks for key
  presses (i8042 bytes from ports 0x64/0x60, or USB boot-keyboard reports),
  and reattach (ConnectController, recursive), checking that the keyboard
  protocol and every console driver that used it are back.

  SPDX-License-Identifier: ISC
**/

#include "W4.h"
#include "Fw.h"
#include <Library/DevicePathLib.h>
#include <Library/IoLib.h>
#include <Protocol/ComponentName.h>
#include <Protocol/ComponentName2.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/SimpleTextInEx.h>
#include <Protocol/UsbIo.h>

#define MAX_KBD      16
#define MAX_AGENTS   8
#define SAMPLE_MS    4000

typedef struct {
  EFI_HANDLE    Agent;
  BOOLEAN       OnTextIn;   // opened SimpleTextIn/Ex: a console consumer (ConSplitter)
} AGENT;

STATIC CONST CHAR8  *mKindName[] = { "virtual", "USB", "PS/2 (i8042)", "other" };

STATIC
BOOLEAN
IsTextInGuid (
  IN EFI_GUID  *G
  )
{
  return CompareGuid (G, &gEfiSimpleTextInProtocolGuid) || CompareGuid (G, &gEfiSimpleTextInputExProtocolGuid);
}

// A driver's name: ComponentName2, ComponentName, else its image file path.
STATIC
VOID
DriverName (
  IN  EFI_HANDLE  Agent,
  OUT CHAR8       *Out,
  IN  UINTN       Size
  )
{
  EFI_COMPONENT_NAME2_PROTOCOL  *Cn2;
  EFI_COMPONENT_NAME_PROTOCOL   *Cn;
  EFI_LOADED_IMAGE_PROTOCOL     *Li;
  CHAR16                        *Name = NULL, *Path;

  Cn2 = GetProtocol (Agent, &gEfiComponentName2ProtocolGuid);
  if (Cn2 != NULL && EFI_ERROR (Cn2->GetDriverName (Cn2, "en", &Name)) && EFI_ERROR (Cn2->GetDriverName (Cn2, "en-US", &Name))) {
    Name = NULL;
  }

  if (Name == NULL) {
    Cn = GetProtocol (Agent, &gEfiComponentNameProtocolGuid);
    if (Cn != NULL && EFI_ERROR (Cn->GetDriverName (Cn, "eng", &Name))) {
      Name = NULL;
    }
  }

  if (Name != NULL) {
    AsciiSPrint (Out, Size, "%s", Name);
    return;
  }

  Li = GetProtocol (Agent, &gEfiLoadedImageProtocolGuid);
  if (Li != NULL && Li->FilePath != NULL) {
    Path = ConvertDevicePathToText (Li->FilePath, TRUE, TRUE);
    if (Path != NULL) {
      AsciiSPrint (Out, Size, "image %s", Path);
      FreePool (Path);
      return;
    }
  }

  AsciiSPrint (Out, Size, "handle %p", Agent);
}

// Drivers that have the handle open BY_DRIVER. Returns the count.
STATIC
UINTN
Agents (
  IN  EFI_HANDLE  H,
  OUT AGENT       *Out,
  IN  BOOLEAN     Log
  )
{
  EFI_GUID                             **Guids;
  UINTN                                Gn, G, In, I, N = 0, J;
  EFI_OPEN_PROTOCOL_INFORMATION_ENTRY  *Info;
  CHAR8                                Name[80];

  if (EFI_ERROR (gBS->ProtocolsPerHandle (H, &Guids, &Gn))) {
    return 0;
  }

  for (G = 0; G < Gn; G++) {
    if (EFI_ERROR (gBS->OpenProtocolInformation (H, Guids[G], &Info, &In))) {
      continue;
    }

    for (I = 0; I < In; I++) {
      if ((Info[I].Attributes & EFI_OPEN_PROTOCOL_BY_DRIVER) == 0) {
        continue;
      }

      if (Log) {
        DriverName (Info[I].AgentHandle, Name, sizeof (Name));
        LogPrint ("    opened by \"%a\" on %g\n", Name, Guids[G]);
      }

      for (J = 0; J < N && Out[J].Agent != Info[I].AgentHandle; J++) {
      }

      if (J == N && N < MAX_AGENTS) {
        Out[N].Agent    = Info[I].AgentHandle;
        Out[N].OnTextIn = IsTextInGuid (Guids[G]);
        N++;
      } else if (J < N && !IsTextInGuid (Guids[G])) {
        Out[J].OnTextIn = FALSE;          // also opens the device itself: a producer
      }
    }

    FreePool (Info);
  }

  FreePool (Guids);
  return N;
}

KBD_KIND
KeyboardKind (
  IN EFI_HANDLE  H
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Dp = DevicePathFromHandle (H);
  KBD_KIND                  K   = KbdKindOther;

  if (Dp == NULL) {
    return KbdKindVirtual;
  }

  for ( ; !IsDevicePathEnd (Dp); Dp = NextDevicePathNode (Dp)) {
    if (DevicePathType (Dp) == MESSAGING_DEVICE_PATH &&
        (DevicePathSubType (Dp) == MSG_USB_DP || DevicePathSubType (Dp) == MSG_USB_CLASS_DP))
    {
      K = KbdKindUsb;
    } else if (DevicePathType (Dp) == ACPI_DEVICE_PATH && DevicePathSubType (Dp) == ACPI_DP) {
      UINT32  Hid = ((ACPI_HID_DEVICE_PATH *)Dp)->HID;
      if (Hid == EISA_PNP_ID (0x0303) || Hid == EISA_PNP_ID (0x030B)) {
        K = KbdKindPs2;
      }
    }
  }

  return K;
}

EFI_HANDLE
KeyboardProducer (
  IN EFI_HANDLE  H
  )
{
  AGENT       Ag[MAX_AGENTS];
  UINTN       N, I;
  EFI_HANDLE  Producer = NULL;

  N = Agents (H, Ag, FALSE);
  for (I = 0; I < N; I++) {
    if (!Ag[I].OnTextIn) {
      Producer = Ag[I].Agent;
    }
  }

  return Producer;
}

//
// Raw input while detached
//
STATIC
VOID
SampleI8042 (
  VOID
  )
{
  UINT64  End;
  UINT8   St, B, Bytes[96];
  UINTN   N = 0, Aux = 0, I;
  CHAR8   Hex[3 * 96 + 1];

  St = IoRead8 (0x64);
  LogPrint ("    i8042 status 0x%02x at start%a\n", St, St == 0xFF ? " (no controller at port 0x64?)" : "");
  End = TimingNow () + TimingMsToTicks (SAMPLE_MS);
  while ((INT64)(End - TimingNow ()) > 0) {
    St = IoRead8 (0x64);
    if (St == 0xFF || !(St & BIT0)) {
      continue;
    }

    B = IoRead8 (0x60);
    if (St & BIT5) {
      Aux++;                             // from the mouse port
      continue;
    }

    if (N < ARRAY_SIZE (Bytes)) {
      Bytes[N] = B;
    }

    N++;
  }

  for (I = 0; I < MIN (N, ARRAY_SIZE (Bytes)); I++) {
    AsciiSPrint (Hex + I * 3, 4, " %02x", Bytes[I]);
  }

  Hex[MIN (N, ARRAY_SIZE (Bytes)) * 3] = 0;
  LogPrint ("    raw: %d keyboard bytes, %d mouse bytes:%a\n", N, Aux, Hex);
  LogPrint ("    (set 1: a key's press code + 0x80 is its release; e0 = extended prefix)\n");
}

STATIC
VOID
SampleUsb (
  IN EFI_USB_IO_PROTOCOL  *Usb,
  IN UINT8                Iface,
  IN UINT8                EpIn,
  IN UINT16               MaxPacket
  )
{
  EFI_USB_DEVICE_REQUEST  Req;
  UINT32                  Res;
  UINT8                   Buf[64], Last[64];
  UINTN                   Len, LastLen = 0, Reports = 0, Shown = 0, I;
  UINT64                  End;
  CHAR8                   Hex[3 * 16 + 1];
  EFI_STATUS              Status;

  ZeroMem (&Req, sizeof (Req));
  Req.RequestType = 0x21;                // class, interface
  Req.Request     = 0x0B;                // SET_PROTOCOL
  Req.Value       = 0;                   // boot protocol
  Req.Index       = Iface;
  Status          = Usb->UsbControlTransfer (Usb, &Req, EfiUsbNoData, 100, NULL, 0, &Res);
  LogPrint ("    SET_PROTOCOL(boot): %r\n", Status);
  Req.Request = 0x0A;                    // SET_IDLE: report only on change
  Status      = Usb->UsbControlTransfer (Usb, &Req, EfiUsbNoData, 100, NULL, 0, &Res);
  LogPrint ("    SET_IDLE(0): %r\n", Status);

  End = TimingNow () + TimingMsToTicks (SAMPLE_MS);
  while ((INT64)(End - TimingNow ()) > 0) {
    Len    = MIN (MaxPacket, sizeof (Buf));
    Status = Usb->UsbSyncInterruptTransfer (Usb, EpIn, Buf, &Len, 20, &Res);
    if (EFI_ERROR (Status) || Len == 0) {
      continue;
    }

    Reports++;
    if (Len == LastLen && CompareMem (Buf, Last, Len) == 0) {
      continue;
    }

    CopyMem (Last, Buf, Len);
    LastLen = Len;
    if (Shown++ < 24) {
      for (I = 0; I < MIN (Len, 16); I++) {
        AsciiSPrint (Hex + I * 3, 4, " %02x", Buf[I]);
      }

      Hex[MIN (Len, 16) * 3] = 0;
      LogPrint ("    report:%a\n", Hex);
    }
  }

  LogPrint ("    %d reports, %d distinct (boot report: modifiers, 0, up to 6 HID key codes; all zero = all released)\n", Reports, Shown);
}

//
// The survey
//
STATIC
VOID
TestKeyboard (
  IN EFI_HANDLE  H,
  IN UINTN       Index,
  IN KBD_KIND    K,
  IN AGENT       *Ag,
  IN UINTN       AgCount
  )
{
  EFI_HANDLE                    Producer = NULL;
  EFI_USB_IO_PROTOCOL           *Usb;
  EFI_USB_DEVICE_DESCRIPTOR     Dev;
  EFI_USB_INTERFACE_DESCRIPTOR  If;
  EFI_USB_ENDPOINT_DESCRIPTOR   Ep;
  UINT8                         EpIn  = 0;
  UINT16                        MaxPk = 8;
  AGENT                         After[MAX_AGENTS];
  UINTN                         I, J, AfterCount, Missing, Try;
  EFI_STATUS                    Status;
  CHAR8                         Name[80], Text[200];

  for (I = 0; I < AgCount; I++) {
    if (!Ag[I].OnTextIn) {
      Producer = Ag[I].Agent;
    }
  }

  if (Producer == NULL) {
    LogPrint ("    no producing driver found: not detached\n");
    return;
  }

  ZeroMem (&Dev, sizeof (Dev));
  ZeroMem (&If, sizeof (If));
  DriverName (Producer, Name, sizeof (Name));
  Usb = (K == KbdKindUsb) ? GetProtocol (H, &gEfiUsbIoProtocolGuid) : NULL;
  if (Usb != NULL) {
    for (I = 0; !EFI_ERROR (Usb->UsbGetInterfaceDescriptor (Usb, &If)) && I < If.NumEndpoints; I++) {
      if (!EFI_ERROR (Usb->UsbGetEndpointDescriptor (Usb, (UINT8)I, &Ep)) &&
          (Ep.EndpointAddress & 0x80) && (Ep.Attributes & 3) == 3)
      {
        EpIn  = Ep.EndpointAddress;
        MaxPk = Ep.MaxPacketSize;
        break;
      }
    }
  }

  Status = gBS->DisconnectController (H, Producer, NULL);
  LogPrint ("    detach \"%a\": %r; keyboard protocol now %a\n", Name, Status,
    GetProtocol (H, &gEfiSimpleTextInProtocolGuid) != NULL ? "still there" : "gone");
  if (!EFI_ERROR (Status)) {
    if (K == KbdKindPs2 || (Usb != NULL && EpIn != 0)) {
      if (K == KbdKindPs2) {
        AsciiSPrint (Text, sizeof (Text), "Keyboard %d: built-in\n(PS/2, i8042)\n\nPress and release a few\nkeys on it now, slowly.\nTry holding two keys.", Index);
      } else {
        Usb->UsbGetDeviceDescriptor (Usb, &Dev);
        AsciiSPrint (Text, sizeof (Text), "Keyboard %d: USB %04x:%04x\n\nPress and release a few\nkeys on it now, slowly.\nTry holding two keys.", Index, Dev.IdVendor, Dev.IdProduct);
      }

      UiShow ("Keyboard test (-info)", Text, "4 seconds");
      if (K == KbdKindPs2) {
        SampleI8042 ();
      } else {
        SampleUsb (Usb, If.InterfaceNumber, EpIn, MaxPk);
      }

      UiShow ("Keyboard test (-info)", "Reattaching...", NULL);
    }
  }

  // Reattach; a second pass if a console driver didn't come back.
  for (Try = 1; Try <= 2; Try++) {
    Status     = gBS->ConnectController (H, NULL, NULL, TRUE);
    AfterCount = Agents (H, After, FALSE);
    Missing    = 0;
    for (I = 0; I < AgCount; I++) {
      for (J = 0; J < AfterCount && After[J].Agent != Ag[I].Agent; J++) {
      }

      Missing += (J == AfterCount);
    }

    LogPrint ("    reattach (pass %d): %r; keyboard protocol %a, %d of %d drivers missing\n", Try, Status,
      GetProtocol (H, &gEfiSimpleTextInProtocolGuid) != NULL ? "back" : "MISSING", Missing, AgCount);
    if (Missing == 0 && GetProtocol (H, &gEfiSimpleTextInProtocolGuid) != NULL) {
      break;
    }
  }
}

VOID
KeyboardSurvey (
  VOID
  )
{
  EFI_HANDLE                *H1, *H2, All[MAX_KBD];
  UINTN                     N1, N2, N = 0, I, J, AgCount;
  EFI_DEVICE_PATH_PROTOCOL  *Dp;
  EFI_USB_IO_PROTOCOL       *Usb;
  EFI_USB_DEVICE_DESCRIPTOR     Dev;
  EFI_USB_INTERFACE_DESCRIPTOR  If;
  CHAR16                    *Text;
  AGENT                     Ag[MAX_AGENTS];
  KBD_KIND                  K;

  N1 = FindHandles (&gEfiSimpleTextInProtocolGuid, &H1);
  N2 = FindHandles (&gEfiSimpleTextInputExProtocolGuid, &H2);
  for (I = 0; I < N1 + N2; I++) {
    EFI_HANDLE  H = I < N1 ? H1[I] : H2[I - N1];
    for (J = 0; J < N && All[J] != H; J++) {
    }

    if (J == N && N < MAX_KBD) {
      All[N++] = H;
    }
  }

  if (N1 > 0) {
    FreePool (H1);
  }

  if (N2 > 0) {
    FreePool (H2);
  }

  LogPrint ("keyboards: %d handles with SimpleTextIn / SimpleTextInputEx\n", N);
  for (I = 0; I < N; I++) {
    K    = KeyboardKind (All[I]);
    Dp   = DevicePathFromHandle (All[I]);
    Text = Dp != NULL ? ConvertDevicePathToText (Dp, FALSE, FALSE) : NULL;
    LogPrint ("  keyboard %d: %a, %a%a, %s\n", I + 1, mKindName[K],
      GetProtocol (All[I], &gEfiSimpleTextInputExProtocolGuid) != NULL ? "TextInEx" : "TextIn only",
      All[I] == gST->ConsoleInHandle ? " (ConIn)" : "", Text != NULL ? Text : L"no device path");
    if (Text != NULL) {
      FreePool (Text);
    }

    Usb = GetProtocol (All[I], &gEfiUsbIoProtocolGuid);
    if (Usb != NULL && !EFI_ERROR (Usb->UsbGetDeviceDescriptor (Usb, &Dev)) &&
        !EFI_ERROR (Usb->UsbGetInterfaceDescriptor (Usb, &If)))
    {
      LogPrint ("    USB %04x:%04x interface %d class %02x/%02x/%02x%a\n", Dev.IdVendor, Dev.IdProduct,
        If.InterfaceNumber, If.InterfaceClass, If.InterfaceSubClass, If.InterfaceProtocol,
        (If.InterfaceClass == 3 && If.InterfaceSubClass == 1 && If.InterfaceProtocol == 1) ? " (HID boot keyboard)" : "");
    }

    AgCount = Agents (All[I], Ag, TRUE);
    if (K == KbdKindUsb || K == KbdKindPs2) {
      TestKeyboard (All[I], I + 1, K, Ag, AgCount);
    }
  }
}
