// SPDX-License-Identifier: ISC
// Device path helpers.
#include "efi.h"

EFI_DEVICE_PATH_PROTOCOL* DevicePathFromHandle (EFI_HANDLE Handle) {
    EFI_DEVICE_PATH_PROTOCOL* p;
    return gBS->HandleProtocol(Handle, &gEfiDevicePathProtocolGuid, (VOID**)&p) == EFI_SUCCESS ? p : NULL;
}

UINT8 DevicePathType (CONST VOID* n)    { return ((CONST EFI_DEVICE_PATH_PROTOCOL*)n)->Type; }
UINT8 DevicePathSubType (CONST VOID* n) { return ((CONST EFI_DEVICE_PATH_PROTOCOL*)n)->SubType; }

UINTN DevicePathNodeLength (CONST VOID* n) {
    CONST UINT8* l = ((CONST EFI_DEVICE_PATH_PROTOCOL*)n)->Length;
    return (UINTN)l[0] | (UINTN)l[1] << 8;
}

BOOLEAN IsDevicePathEnd (CONST VOID* n) {
    return DevicePathType(n) == END_DEVICE_PATH_TYPE && DevicePathSubType(n) == END_ENTIRE_DEVICE_PATH_SUBTYPE;
}

EFI_DEVICE_PATH_PROTOCOL* NextDevicePathNode (CONST VOID* n) {
    return (EFI_DEVICE_PATH_PROTOCOL*)((CONST UINT8*)n + DevicePathNodeLength(n));
}

UINTN GetDevicePathSize (CONST EFI_DEVICE_PATH_PROTOCOL* p) {
    if (!p) return 0;
    CONST EFI_DEVICE_PATH_PROTOCOL* n = p;
    while (!IsDevicePathEnd(n)) {
        if (DevicePathNodeLength(n) < 4) return 0;        // malformed
        n = NextDevicePathNode(n);
    }
    return (UINTN)((CONST UINT8*)n - (CONST UINT8*)p) + 4;
}

EFI_DEVICE_PATH_PROTOCOL* FileDevicePath (EFI_HANDLE Device, CONST CHAR16* FileName) {
    EFI_DEVICE_PATH_PROTOCOL* dev = Device ? DevicePathFromHandle(Device) : NULL;
    UINTN devSize = dev ? GetDevicePathSize(dev) - 4 : 0;    // without its end node
    UINTN nameBytes = (StrLen(FileName) + 1) * sizeof(CHAR16);
    UINTN nodeSize = sizeof(EFI_DEVICE_PATH_PROTOCOL) + nameBytes;
    UINT8* out = AllocatePool(devSize + nodeSize + 4);
    if (!out) return NULL;
    if (devSize) CopyMem(out, dev, devSize);
    FILEPATH_DEVICE_PATH* f = (FILEPATH_DEVICE_PATH*)(out + devSize);
    f->Header.Type = MEDIA_DEVICE_PATH;
    f->Header.SubType = MEDIA_FILEPATH_DP;
    f->Header.Length[0] = (UINT8)nodeSize;
    f->Header.Length[1] = (UINT8)(nodeSize >> 8);
    CopyMem(f->PathName, FileName, nameBytes);
    EFI_DEVICE_PATH_PROTOCOL* end = (EFI_DEVICE_PATH_PROTOCOL*)(out + devSize + nodeSize);
    end->Type = END_DEVICE_PATH_TYPE;
    end->SubType = END_ENTIRE_DEVICE_PATH_SUBTYPE;
    end->Length[0] = 4;
    end->Length[1] = 0;
    return (EFI_DEVICE_PATH_PROTOCOL*)out;
}

CHAR16* ConvertDevicePathToText (CONST EFI_DEVICE_PATH_PROTOCOL* p, BOOLEAN DisplayOnly, BOOLEAN AllowShortcuts) {
    EFI_DEVICE_PATH_TO_TEXT_PROTOCOL* t;
    if (!p || gBS->LocateProtocol(&gEfiDevicePathToTextProtocolGuid, NULL, (VOID**)&t) != EFI_SUCCESS) return NULL;
    return t->ConvertDevicePathToText(p, DisplayOnly, AllowShortcuts);
}
