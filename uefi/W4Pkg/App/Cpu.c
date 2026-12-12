/** @file
  CPU and handle helpers from FwInfo (see Fw.h): the effective memory type of
  the framebuffer (MTRR type combined with the PAT type of the page-table
  entry that maps it), handle lookups. Copied unchanged except for the
  hypervisor check and the log output.

  SPDX-License-Identifier: ISC
**/
#include "Fw.h"
#include <Library/DxeServicesTableLib.h>

VOID
LogWrite (
  IN CONST CHAR8  *Text,
  IN UINTN        Length
  );                                  // Log.c (W4.h needs no PI headers)

VOID
EFIAPI
Out (
  IN CONST CHAR16  *Format,
  ...
  )
{
  VA_LIST  Va;
  CHAR16   Wide[320];
  CHAR8    Narrow[320];
  UINTN    I;

  VA_START (Va, Format);
  UnicodeVSPrint (Wide, sizeof (Wide), Format, Va);
  VA_END (Va);
  for (I = 0; Wide[I] != L'\0' && I < ARRAY_SIZE (Narrow) - 1; I++) {
    Narrow[I] = Wide[I] < 0x80 ? (CHAR8)Wide[I] : '?';
  }

  LogWrite (Narrow, I);
}

BOOLEAN
CpuIsHypervisor (
  VOID
  )
{
  UINT32  Ecx;

  AsmCpuid (1, NULL, NULL, &Ecx, NULL);
  return (Ecx & BIT31) != 0;
}

UINTN
FindHandles (
  IN  EFI_GUID    *Protocol,
  OUT EFI_HANDLE  **Handles
  )
{
  UINTN  Count = 0;

  *Handles = NULL;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, Protocol, NULL, &Count, Handles))) {
    return 0;
  }

  return Count;
}

VOID *
GetProtocol (
  IN EFI_HANDLE  Handle,
  IN EFI_GUID    *Protocol
  )
{
  VOID  *Interface;

  if (Handle == NULL || EFI_ERROR (gBS->HandleProtocol (Handle, Protocol, &Interface))) {
    return NULL;
  }

  return Interface;
}

CONST CHAR16 *
MemTypeName (
  IN UINT8  T
  )
{
  switch (T) {
    case MT_UC:      return L"UC (uncached)";
    case MT_WC:      return L"WC (write-combining)";
    case MT_WT:      return L"WT (write-through)";
    case MT_WP:      return L"WP (write-protect)";
    case MT_WB:      return L"WB (write-back)";
    case MT_UCMINUS: return L"UC- (uncached, MTRR WC may override)";
    default:         return L"?";
  }
}

BOOLEAN
CpuIsAmd (
  VOID
  )
{
  UINT32  Ebx, Ecx, Edx;

  AsmCpuid (0, NULL, &Ebx, &Ecx, &Edx);
  return Ebx == 0x68747541 && Edx == 0x69746E65 && Ecx == 0x444D4163;   // "AuthenticAMD"
}

STATIC BOOLEAN  mVerbose;

#define VOUT(...)  do { if (mVerbose) { Out (__VA_ARGS__); } } while (FALSE)

//
// MTRR type of a physical address (variable MTRRs; fixed ones cover < 1 MiB only)
//
STATIC
UINT8
MtrrType (
  IN UINT64  Addr
  )
{
  UINT32  Edx;
  UINT64  Cap, Def, Base, Mask, PhysMask, M, Syscfg;
  UINT8   Type, T;
  UINTN   I;

  AsmCpuid (1, NULL, NULL, NULL, &Edx);
  if ((Edx & BIT12) == 0) {
    VOUT (L"  MTRR: not supported by CPU\n");
    return MT_NONE;
  }

  Cap = AsmReadMsr64 (MSR_MTRRCAP);
  Def = AsmReadMsr64 (MSR_MTRR_DEF_TYPE);
  VOUT (
    L"  MTRR: %d variable ranges, WC %s, MTRRs %s, default type %s\n",
    (UINT32)(Cap & 0xFF),
    (Cap & BIT10) ? L"supported" : L"NOT supported",
    (Def & BIT11) ? L"enabled" : L"DISABLED",
    MemTypeName ((UINT8)(Def & 0xFF))
    );
  if ((Def & BIT11) == 0) {
    return MT_UC;
  }

  PhysMask = CpuPhysAddrMask ();
  Type     = MT_NONE;
  for (I = 0; I < (Cap & 0xFF); I++) {
    Base = AsmReadMsr64 ((UINT32)(MSR_MTRR_PHYSBASE + 2 * I));
    Mask = AsmReadMsr64 ((UINT32)(MSR_MTRR_PHYSBASE + 2 * I + 1));
    if ((Mask & BIT11) == 0) {
      continue;
    }

    M = Mask & PhysMask & ~0xFFFULL;
    if ((Addr & M) != (Base & M)) {
      continue;
    }

    T = (UINT8)(Base & 0xFF);
    VOUT (L"    matches MTRR %d: base 0x%lx mask 0x%lx -> %s\n", I, Base & PhysMask & ~0xFFFULL, M, MemTypeName (T));
    if (Type == MT_NONE || Type == T) {
      Type = T;
    } else if (Type == MT_UC || T == MT_UC) {
      Type = MT_UC;
    } else if ((Type == MT_WT && T == MT_WB) || (Type == MT_WB && T == MT_WT)) {
      Type = MT_WT;
    } else {
      Type = MT_UC;                   // overlapping incompatible types: undefined, treat as UC
    }
  }

  if (Type == MT_NONE && CpuIsAmd ()) {
    // AMD: with SYSCFG.MtrrTom2En, DRAM in [4 GiB, TOM2) defaults to WB.
    Syscfg = AsmReadMsr64 (MSR_AMD_SYSCFG);
    if ((Syscfg & BIT21) && Addr >= SIZE_4GB && Addr < AsmReadMsr64 (MSR_AMD_TOM2)) {
      VOUT (L"    below AMD TOM2 -> WB\n");
      Type = MT_WB;
    }
  }

  if (Type == MT_NONE) {
    Type = (UINT8)(Def & 0xFF);
    VOUT (L"    no variable MTRR covers it -> default type\n");
  }

  return Type;
}

//
// Walk the active page tables (identity mapped in UEFI) to the entry mapping Va.
//
STATIC
BOOLEAN
PageEntry (
  IN  UINT64  Va,
  OUT UINT8   *PatIndex,
  OUT UINT64  *PageSize
  )
{
  UINT64  AddrMask, Table, Entry;
  UINT32  MaxExt, Eax, Ebx;
  UINTN   Level, Levels, Shift;

  AddrMask = CpuPhysAddrMask () & ~0xFFFULL;
  if (CpuIsAmd ()) {
    AsmCpuid (0x80000000, &MaxExt, NULL, NULL, NULL);
    if (MaxExt >= 0x8000001F) {
      AsmCpuid (0x8000001F, &Eax, &Ebx, NULL, NULL);
      if (Eax & BIT0) {
        AddrMask &= ~LShiftU64 (1, Ebx & 0x3F);   // SME C-bit is not part of the address
      }
    }
  }

  Levels = (AsmReadCr4 () & BIT12) ? 5 : 4;       // CR4.LA57
  Table  = AsmReadCr3 () & AddrMask;
  for (Level = Levels; Level >= 1; Level--) {
    Shift = 12 + 9 * (Level - 1);
    Entry = ((UINT64 *)(UINTN)Table)[RShiftU64 (Va, Shift) & 0x1FF];
    if ((Entry & BIT0) == 0) {
      return FALSE;                               // not present
    }

    if (Level == 1 || ((Level == 2 || Level == 3) && (Entry & BIT7))) {
      *PatIndex = (UINT8)(((Level == 1 ? (Entry >> 7) : (Entry >> 12)) & 1) << 2 |
                          ((Entry >> 4) & 1) << 1 |
                          ((Entry >> 3) & 1));
      *PageSize = LShiftU64 (1, Shift);
      return TRUE;
    }

    Table = Entry & AddrMask;
  }

  return FALSE;
}

STATIC
UINT8
Effective (
  IN UINT8  Mtrr,
  IN UINT8  Pat
  )
{
  switch (Pat) {
    case MT_UC:      return MT_UC;
    case MT_WC:      return MT_WC;
    case MT_UCMINUS: return Mtrr == MT_WC ? MT_WC : MT_UC;
    case MT_WT:      return (Mtrr == MT_UC || Mtrr == MT_WC) ? MT_UC : (Mtrr == MT_WP ? MT_WP : MT_WT);
    case MT_WP:      return (Mtrr == MT_UC || Mtrr == MT_WC) ? MT_UC : MT_WP;
    case MT_WB:      return Mtrr;
    default:         return MT_NONE;
  }
}

UINT8
FbMemoryType (
  IN UINT64   Fb,
  IN BOOLEAN  Verbose
  )
{
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR  Desc;
  UINT32                           Edx;
  UINT8                            Mtrr, Pat, Idx, Eff;
  UINT64                           PatMsr, PageSize;
  STATIC CONST UINT8               LegacyPat[4] = { MT_WB, MT_WT, MT_UCMINUS, MT_UC };

  mVerbose = Verbose;
  VOUT (L"Framebuffer 0x%lx memory type:\n", Fb);
  if (Verbose && !EFI_ERROR (gDS->GetMemorySpaceDescriptor (Fb, &Desc))) {
    Out (
      L"  GCD: type %d, range 0x%lx+0x%lx, capabilities 0x%lx%s, attributes 0x%lx%s%s%s%s\n",
      Desc.GcdMemoryType,
      Desc.BaseAddress,
      Desc.Length,
      Desc.Capabilities,
      (Desc.Capabilities & EFI_MEMORY_WC) ? L"" : L" (no WC: SetMemorySpaceAttributes can't do it)",
      Desc.Attributes,
      (Desc.Attributes & EFI_MEMORY_UC) ? L" UC" : L"",
      (Desc.Attributes & EFI_MEMORY_WC) ? L" WC" : L"",
      (Desc.Attributes & EFI_MEMORY_WT) ? L" WT" : L"",
      (Desc.Attributes & EFI_MEMORY_WB) ? L" WB" : L""
      );
  }

  Mtrr = MtrrType (Fb);
  if (!PageEntry (Fb, &Idx, &PageSize)) {
    VOUT (L"  page tables: framebuffer not mapped?\n");
    mVerbose = FALSE;
    return MT_NONE;
  }

  AsmCpuid (1, NULL, NULL, NULL, &Edx);
  if (Edx & BIT16) {
    PatMsr = AsmReadMsr64 (MSR_PAT);
    Pat    = (UINT8)(RShiftU64 (PatMsr, 8 * Idx) & 7);
    VOUT (L"  page: %ld KiB page, PAT index %d, IA32_PAT 0x%016lx -> %s\n", PageSize >> 10, Idx, PatMsr, MemTypeName (Pat));
  } else {
    Pat = LegacyPat[Idx & 3];
    VOUT (L"  page: %ld KiB page, PCD/PWT %d (no PAT) -> %s\n", PageSize >> 10, Idx & 3, MemTypeName (Pat));
  }

  Eff = (Mtrr != MT_NONE) ? Effective (Mtrr, Pat) : Pat;
  VOUT (L"  EFFECTIVE: %s\n", MemTypeName (Eff));
  mVerbose = FALSE;
  return Eff;
}

