// SPDX-License-Identifier: ISC
// Image entry: set the global table pointers, then run the application.
#include "efi.h"

EFI_HANDLE            gImageHandle;
EFI_SYSTEM_TABLE*     gST;
EFI_BOOT_SERVICES*    gBS;
EFI_RUNTIME_SERVICES* gRT;
EFI_DXE_SERVICES*     gDS;

// Microsoft targets reference this symbol from code that uses floating point.
int _fltused = 0;

EFI_STATUS EFIAPI _ModuleEntryPoint (EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE* SystemTable) {
    gImageHandle = ImageHandle;
    gST = SystemTable;
    gBS = SystemTable->BootServices;
    gRT = SystemTable->RuntimeServices;
    for (UINTN i = 0; i < SystemTable->NumberOfTableEntries; i++) {
        if (CompareGuid(&SystemTable->ConfigurationTable[i].VendorGuid, &gEfiDxeServicesTableGuid)) {
            gDS = SystemTable->ConfigurationTable[i].VendorTable;
        }
    }
    return UefiMain(ImageHandle, SystemTable);
}
