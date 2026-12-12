/** @file
  The parts of FwInfo (the author's UEFI firmware explorer, where the
  framebuffer, timer and input findings in docs/UEFI.md were measured) that
  W4.efi reuses: write-combining (Wc.c), memory-type probing and helpers
  (Cpu.c). Same names and signatures, so the code stays close to the
  original; Out() goes to the W4 log.

  SPDX-License-Identifier: ISC
**/
#ifndef W4_FW_H_
#define W4_FW_H_

#include <PiDxe.h>                     // = Uefi.h + PI types (arch protocols, MP services)
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/BaseLib.h>
#include <Library/PrintLib.h>
#include <Library/DevicePathLib.h>

VOID
EFIAPI
Out (
  IN CONST CHAR16  *Format,
  ...
  );                                  // to the W4 log (UnicodeSPrint format)

//
// CPU memory types (MTRR / PAT encodings) and MSRs
//
#define MT_UC       0
#define MT_WC       1
#define MT_WT       4
#define MT_WP       5
#define MT_WB       6
#define MT_UCMINUS  7
#define MT_NONE     0xFF

#define MSR_MTRRCAP        0x0FE
#define MSR_MTRR_PHYSBASE  0x200
#define MSR_MTRR_DEF_TYPE  0x2FF
#define MSR_PAT            0x277
#define MSR_AMD_SYSCFG     0xC0010010
#define MSR_AMD_TOM2       0xC001001D

BOOLEAN
CpuIsAmd (
  VOID
  );

UINT64
CpuPhysAddrMask (
  VOID
  );                                  // (1 << MAXPHYADDR) - 1

UINT8
FbMemoryType (
  IN UINT64   Addr,
  IN BOOLEAN  Verbose
  );                                  // effective MTRR+PAT type, optionally explained in the log

CONST CHAR16 *
MemTypeName (
  IN UINT8  Type
  );

//
// Wc.c - make a physical range write-combining on all CPUs, and undo it
//
extern BOOLEAN  gWcDebug;             // -wcdebug: trace each step on screen
extern BOOLEAN  gWcBspOnly;           // -wcbsp:   apply on the BSP only

EFI_STATUS
WcMtrrApply (
  IN  UINT64  Base,
  IN  UINT64  Size,
  OUT CHAR16  *Note,
  IN  UINTN   NoteSize
  );

VOID
WcMtrrUndo (
  VOID
  );

EFI_STATUS
WcPatApply (
  IN  UINT64  Base,
  IN  UINT64  Size,
  OUT CHAR16  *Note,
  IN  UINTN   NoteSize
  );

VOID
WcPatUndo (
  VOID
  );

//
// Cpu.c
//
UINTN
FindHandles (
  IN  EFI_GUID    *Protocol,
  OUT EFI_HANDLE  **Handles
  );                                  // caller FreePool()s *Handles when result > 0

VOID *
GetProtocol (
  IN EFI_HANDLE  Handle,
  IN EFI_GUID    *Protocol
  );                                  // NULL if not installed on Handle

BOOLEAN
CpuIsHypervisor (
  VOID
  );                                  // CPUID.1:ECX[31]

#endif
