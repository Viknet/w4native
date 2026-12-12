// SPDX-License-Identifier: ISC
// Pool and page allocation on boot services; memory helpers.
#include "efi.h"

VOID* AllocatePool (UINTN Size) {
    VOID* p;
    return gBS->AllocatePool(EfiBootServicesData, Size, &p) == EFI_SUCCESS ? p : NULL;
}

VOID* AllocateZeroPool (UINTN Size) {
    VOID* p = AllocatePool(Size);
    if (p) ZeroMem(p, Size);
    return p;
}

VOID* AllocateCopyPool (UINTN Size, CONST VOID* Buffer) {
    VOID* p = AllocatePool(Size);
    if (p) CopyMem(p, Buffer, Size);
    return p;
}

VOID* ReallocatePool (UINTN OldSize, UINTN NewSize, VOID* OldBuffer) {
    VOID* p = AllocateZeroPool(NewSize);
    if (p && OldBuffer) {
        CopyMem(p, OldBuffer, MIN(OldSize, NewSize));
        FreePool(OldBuffer);
    }
    return p;
}

VOID FreePool (VOID* Buffer) {
    gBS->FreePool(Buffer);
}

VOID* AllocatePages (UINTN Pages) {
    EFI_PHYSICAL_ADDRESS a;
    if (Pages == 0 || gBS->AllocatePages(AllocateAnyPages, EfiBootServicesData, Pages, &a) != EFI_SUCCESS) return NULL;
    return (VOID*)(UINTN)a;
}

VOID FreePages (VOID* Buffer, UINTN Pages) {
    gBS->FreePages((EFI_PHYSICAL_ADDRESS)(UINTN)Buffer, Pages);
}

// The C library's memcpy/memset/memcmp (src/libc/string.c) do the work.
void* memcpy (void* d, const void* s, size_t n);
void* memmove (void* d, const void* s, size_t n);
void* memset (void* d, int c, size_t n);
int   memcmp (const void* a, const void* b, size_t n);

VOID* CopyMem (VOID* Destination, CONST VOID* Source, UINTN Length) {
    return memmove(Destination, Source, Length);   // EDK2's CopyMem allows overlap
}

VOID* SetMem (VOID* Buffer, UINTN Length, UINT8 Value) {
    return memset(Buffer, Value, Length);
}

VOID* ZeroMem (VOID* Buffer, UINTN Length) {
    return memset(Buffer, 0, Length);
}

INTN CompareMem (CONST VOID* A, CONST VOID* B, UINTN Length) {
    return memcmp(A, B, Length);
}

BOOLEAN CompareGuid (CONST EFI_GUID* A, CONST EFI_GUID* B) {
    return memcmp(A, B, sizeof(EFI_GUID)) == 0;
}
