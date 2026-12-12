// SPDX-License-Identifier: ISC
// The small runtime in uefi/rt: the library functions W4.efi and the
// launcher use, under EDK2's names and with its behaviour (print formats,
// safe string copies, pool allocation), written from scratch.
#pragma once

// --- globals and entry (rt/entry.c) --------------------------------------------
extern EFI_HANDLE            gImageHandle;
extern EFI_SYSTEM_TABLE*     gST;
extern EFI_BOOT_SERVICES*    gBS;
extern EFI_RUNTIME_SERVICES* gRT;
extern EFI_DXE_SERVICES*     gDS;    // NULL when the firmware has no DXE services table

// The application's entry point; rt/entry.c sets the globals, then calls it.
EFI_STATUS EFIAPI UefiMain (EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE* SystemTable);

// --- memory (rt/memory.c) ---------------------------------------------------------
VOID*   AllocatePool (UINTN Size);
VOID*   AllocateZeroPool (UINTN Size);
VOID*   AllocateCopyPool (UINTN Size, CONST VOID* Buffer);
VOID*   ReallocatePool (UINTN OldSize, UINTN NewSize, VOID* OldBuffer);
VOID    FreePool (VOID* Buffer);
VOID*   AllocatePages (UINTN Pages);
VOID    FreePages (VOID* Buffer, UINTN Pages);
VOID*   CopyMem (VOID* Destination, CONST VOID* Source, UINTN Length);
VOID*   SetMem (VOID* Buffer, UINTN Length, UINT8 Value);
VOID*   ZeroMem (VOID* Buffer, UINTN Length);
INTN    CompareMem (CONST VOID* A, CONST VOID* B, UINTN Length);
BOOLEAN CompareGuid (CONST EFI_GUID* A, CONST EFI_GUID* B);

// --- strings (rt/string.c) ----------------------------------------------------------
UINTN      StrLen (CONST CHAR16* String);
UINTN      StrSize (CONST CHAR16* String);   // bytes, with the terminating NUL
INTN       StrCmp (CONST CHAR16* A, CONST CHAR16* B);
INTN       StrnCmp (CONST CHAR16* A, CONST CHAR16* B, UINTN Length);
EFI_STATUS StrCpyS (CHAR16* Destination, UINTN DestMax, CONST CHAR16* Source);
EFI_STATUS StrnCpyS (CHAR16* Destination, UINTN DestMax, CONST CHAR16* Source, UINTN Length);
EFI_STATUS StrCatS (CHAR16* Destination, UINTN DestMax, CONST CHAR16* Source);
CHAR16*    StrStr (CONST CHAR16* String, CONST CHAR16* SearchString);
UINTN      StrDecimalToUintn (CONST CHAR16* String);
UINTN      AsciiStrLen (CONST CHAR8* String);
INTN       AsciiStrCmp (CONST CHAR8* A, CONST CHAR8* B);
INTN       AsciiStrnCmp (CONST CHAR8* A, CONST CHAR8* B, UINTN Length);
INTN       AsciiStriCmp (CONST CHAR8* A, CONST CHAR8* B);
EFI_STATUS AsciiStrCpyS (CHAR8* Destination, UINTN DestMax, CONST CHAR8* Source);
EFI_STATUS AsciiStrnCpyS (CHAR8* Destination, UINTN DestMax, CONST CHAR8* Source, UINTN Length);
EFI_STATUS AsciiStrCatS (CHAR8* Destination, UINTN DestMax, CONST CHAR8* Source);
CHAR8*     AsciiStrStr (CONST CHAR8* String, CONST CHAR8* SearchString);
UINTN      AsciiStrDecimalToUintn (CONST CHAR8* String);

// --- formatted output (rt/print.c), EDK2 PrintLib formats ------------------------------
// %d %i %u %x %X (32-bit; l/L for 64-bit), %a CHAR8*, %s CHAR16*, %c CHAR16,
// %p, %g EFI_GUID*, %r EFI_STATUS, %%; flags - 0 , width and * .
// Sizes are in bytes; the output is always terminated.
UINTN UnicodeSPrint (CHAR16* Buffer, UINTN BufferSize, CONST CHAR16* Format, ...);
UINTN UnicodeVSPrint (CHAR16* Buffer, UINTN BufferSize, CONST CHAR16* Format, VA_LIST Marker);
UINTN AsciiSPrint (CHAR8* Buffer, UINTN BufferSize, CONST CHAR8* Format, ...);
UINTN AsciiVSPrint (CHAR8* Buffer, UINTN BufferSize, CONST CHAR8* Format, VA_LIST Marker);
UINTN Print (CONST CHAR16* Format, ...);   // to ConOut

// --- 64-bit arithmetic (rt/cpu.c) -----------------------------------------------------
UINT64 DivU64x32 (UINT64 Dividend, UINT32 Divisor);
UINT64 DivU64x64Remainder (UINT64 Dividend, UINT64 Divisor, UINT64* Remainder);
UINT64 MultU64x32 (UINT64 Multiplicand, UINT32 Multiplier);
UINT64 MultU64x64 (UINT64 Multiplicand, UINT64 Multiplier);
UINT64 LShiftU64 (UINT64 Operand, UINTN Count);
UINT64 RShiftU64 (UINT64 Operand, UINTN Count);
UINT64 GetPowerOfTwo64 (UINT64 Operand);

// --- CPU (rt/cpu.c) -----------------------------------------------------------------
UINT32  AsmCpuid (UINT32 Index, UINT32* Eax, UINT32* Ebx, UINT32* Ecx, UINT32* Edx);
UINT32  AsmCpuidEx (UINT32 Index, UINT32 SubIndex, UINT32* Eax, UINT32* Ebx, UINT32* Ecx, UINT32* Edx);
UINTN   AsmReadCr0 (VOID);
UINTN   AsmReadCr3 (VOID);
UINTN   AsmReadCr4 (VOID);
UINTN   AsmWriteCr0 (UINTN Value);
UINTN   AsmWriteCr3 (UINTN Value);
UINTN   AsmWriteCr4 (UINTN Value);
UINT64  AsmReadMsr64 (UINT32 Index);
UINT64  AsmWriteMsr64 (UINT32 Index, UINT64 Value);
UINT64  AsmReadTsc (VOID);
VOID    AsmWbinvd (VOID);
VOID    CpuPause (VOID);
UINT8   IoRead8 (UINTN Port);
UINT8   IoWrite8 (UINTN Port, UINT8 Value);
BOOLEAN SaveAndDisableInterrupts (VOID);
BOOLEAN SetInterruptState (BOOLEAN InterruptState);

// --- non-local jumps and stacks (rt/jump.c) ----------------------------------------------
// Callee-saved state of the Microsoft x64 convention: rbx rsp rbp rdi rsi r12-r15 rip, xmm6-xmm15, mxcsr.
typedef struct {
    UINT64 Rbx, Rsp, Rbp, Rdi, Rsi, R12, R13, R14, R15, Rip, MxCsr;
    UINT8  XmmBuffer[160];
} BASE_LIBRARY_JUMP_BUFFER;

UINTN SetJump (BASE_LIBRARY_JUMP_BUFFER* JumpBuffer) __attribute__((returns_twice));
VOID  LongJump (BASE_LIBRARY_JUMP_BUFFER* JumpBuffer, UINTN Value) __attribute__((noreturn));
typedef VOID (EFIAPI *SWITCH_STACK_ENTRY_POINT) (VOID* Context1, VOID* Context2);
VOID  SwitchStack (SWITCH_STACK_ENTRY_POINT EntryPoint, VOID* Context1, VOID* Context2, VOID* NewStack) __attribute__((noreturn));

// --- device paths (rt/devpath.c) ----------------------------------------------------------
EFI_DEVICE_PATH_PROTOCOL* DevicePathFromHandle (EFI_HANDLE Handle);
UINT8   DevicePathType (CONST VOID* Node);
UINT8   DevicePathSubType (CONST VOID* Node);
UINTN   DevicePathNodeLength (CONST VOID* Node);
BOOLEAN IsDevicePathEnd (CONST VOID* Node);
EFI_DEVICE_PATH_PROTOCOL* NextDevicePathNode (CONST VOID* Node);
UINTN   GetDevicePathSize (CONST EFI_DEVICE_PATH_PROTOCOL* DevicePath);
// DevicePath of Device followed by a file node for FileName (pool; FreePool it).
EFI_DEVICE_PATH_PROTOCOL* FileDevicePath (EFI_HANDLE Device, CONST CHAR16* FileName);
// Text form via the firmware's EFI_DEVICE_PATH_TO_TEXT_PROTOCOL (pool), NULL without it.
CHAR16* ConvertDevicePathToText (CONST EFI_DEVICE_PATH_PROTOCOL* DevicePath, BOOLEAN DisplayOnly, BOOLEAN AllowShortcuts);
