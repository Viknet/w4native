/** @file
  Make a physical range (the framebuffer) write-combining, two ways:

  MTRR: program free variable MTRR(s) with type WC over the range. Effective
        type with the default PAT (WB) entry is then WC. Fails if an existing
        MTRR overlaps (UC would win) or no MTRR is free.

  PAT:  repurpose an IA32_PAT entry that no page-table entry uses (4..7) as
        WC, and point the page-table entries that map the range at it. Large
        pages reaching beyond the range are split first so nothing else
        changes. PAT WC wins over any MTRR type.

  Both follow the SDM update sequence (interrupts off, CR0.CD=1, WBINVD,
  TLB flush) and are applied on the BSP and, via MP Services, on all APs so
  every CPU sees the same MTRR/PAT. Both are fully undoable; W4.efi undoes
  them before it exits.

  Page tables are shared with the firmware; writes are done with CR0.WP
  cleared because firmware may map its page tables read-only.

  From FwInfo (see Fw.h), unchanged apart from this header.

  SPDX-License-Identifier: ISC
**/
#include "Fw.h"
#include <Protocol/MpService.h>

#define MAX_MSR_WRITES  32

BOOLEAN  gWcDebug;                     // -wcdebug: print every step, pause after each
BOOLEAN  gWcBspOnly;                  // -wcbsp:   don't touch the APs

typedef struct MSR_JOB_ MSR_JOB;
typedef VOID (*JOB_TRACE)(IN CONST CHAR16 *Step);

struct MSR_JOB_ {
  BOOLEAN      Mtrr;                  // disable/re-enable MTRRs around the writes
  UINT64       DefType;               // MTRR_DEF_TYPE value to restore (computed once on the
                                      // BSP: re-reading it per CPU races between SMT siblings
                                      // that share MTRRs, and can leave MTRRs disabled)
  JOB_TRACE    Trace;                 // BSP only (APs can't call UEFI services)
  UINT32       Count;
  UINT32     Msr[MAX_MSR_WRITES];
  UINT64     Value[MAX_MSR_WRITES];
};

STATIC
VOID
EFIAPI
Trace (
  IN CONST CHAR16  *Fmt,
  ...
  )
{
  VA_LIST  Va;
  CHAR16   L[256];

  if (!gWcDebug) {
    return;
  }

  VA_START (Va, Fmt);
  UnicodeVSPrint (L, sizeof (L), Fmt, Va);
  VA_END (Va);
  gST->ConOut->OutputString (gST->ConOut, L"[wc] ");
  gST->ConOut->OutputString (gST->ConOut, L);
  gST->ConOut->OutputString (gST->ConOut, L"\r\n");
  gBS->Stall (400 * 1000);            // time to read it if the next step hangs
}

STATIC
VOID
TraceStep (
  IN CONST CHAR16  *Step
  )
{
  Trace (L"  BSP: %s", Step);
}

//
// Runs on every CPU (BSP directly, APs from MP Services): no UEFI calls here.
//
STATIC
VOID
EFIAPI
ApplyMsrJob (
  IN OUT VOID  *Arg
  )
{
  MSR_JOB  *Job = Arg;
  BOOLEAN  Ints;
  UINTN    Cr0, Cr4;
  UINT32   I;

  Ints = SaveAndDisableInterrupts ();
  Cr0  = AsmReadCr0 ();
  AsmWriteCr0 ((Cr0 | BIT30) & ~(UINTN)BIT29);    // CD=1, NW=0: no-fill cache mode
  AsmWbinvd ();
  Cr4 = AsmReadCr4 ();
  if (Cr4 & BIT7) {
    AsmWriteCr4 (Cr4 & ~(UINTN)BIT7);             // clearing PGE flushes global TLB entries too
  } else {
    AsmWriteCr3 (AsmReadCr3 ());
  }

  if (Job->Trace != NULL) {
    Job->Trace (L"caches off (CR0.CD=1), WBINVD done, TLB flushed");
  }

  if (Job->Mtrr) {
    AsmWriteMsr64 (MSR_MTRR_DEF_TYPE, Job->DefType & ~(UINT64)BIT11);
    if (Job->Trace != NULL) {
      Job->Trace (L"MTRRs disabled (DEF_TYPE.E=0)");
    }
  }

  for (I = 0; I < Job->Count; I++) {
    AsmWriteMsr64 (Job->Msr[I], Job->Value[I]);
    if (Job->Trace != NULL) {
      Job->Trace (L"MSR written");
    }
  }

  if (Job->Mtrr) {
    AsmWriteMsr64 (MSR_MTRR_DEF_TYPE, Job->DefType);
    if (Job->Trace != NULL) {
      Job->Trace (L"MTRRs re-enabled");
    }
  }

  AsmWbinvd ();
  AsmWriteCr3 (AsmReadCr3 ());
  AsmWriteCr0 (Cr0);
  AsmWriteCr4 (Cr4);
  SetInterruptState (Ints);
}

// BSP first, then each enabled AP in turn (2 s timeout each, so a stuck AP is
// reported instead of hanging the whole run).
STATIC
EFI_STATUS
RunOnAllCpus (
  IN  MSR_JOB  *Job,
  OUT UINTN    *Aps
  )
{
  EFI_MP_SERVICES_PROTOCOL   *Mp;
  EFI_PROCESSOR_INFORMATION  Info;
  UINTN                      N, Enabled, P, Failed;
  EFI_STATUS                 Status, Result;
  MSR_JOB                    ApJob;
  UINT32                     I;

  *Aps = 0;
  for (I = 0; I < Job->Count; I++) {
    Trace (L"job: MSR 0x%x <- 0x%016lx", Job->Msr[I], Job->Value[I]);
  }

  if (Job->Mtrr) {
    Trace (L"job: MTRR_DEF_TYPE 0x%lx (restored as is)", Job->DefType);
  }

  Job->Trace = gWcDebug ? TraceStep : NULL;
  Trace (L"BSP: start");
  ApplyMsrJob (Job);
  Job->Trace = NULL;
  Trace (L"BSP: done");

  if (gWcBspOnly) {
    Trace (L"APs skipped (-wcbsp)");
    return EFI_SUCCESS;
  }

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp)) ||
      EFI_ERROR (Mp->GetNumberOfProcessors (Mp, &N, &Enabled)) || Enabled < 2)
  {
    return EFI_SUCCESS;               // single CPU (or no MP services): BSP only
  }

  CopyMem (&ApJob, Job, sizeof (ApJob));
  ApJob.Trace = NULL;
  Result      = EFI_SUCCESS;
  Failed      = 0;
  for (P = 0; P < N; P++) {
    if (EFI_ERROR (Mp->GetProcessorInfo (Mp, P, &Info)) ||
        (Info.StatusFlag & PROCESSOR_AS_BSP_BIT) || !(Info.StatusFlag & PROCESSOR_ENABLED_BIT))
    {
      continue;
    }

    Trace (L"AP %d (package %d core %d thread %d): start", P, Info.Location.Package, Info.Location.Core, Info.Location.Thread);
    Status = Mp->StartupThisAP (Mp, ApplyMsrJob, P, NULL, 2000000, &ApJob, NULL);
    Trace (L"AP %d: %r", P, Status);
    if (EFI_ERROR (Status)) {
      Failed++;
      Result = Status;
    } else {
      (*Aps)++;
    }
  }

  return Failed ? Result : EFI_SUCCESS;
}

UINT64
CpuPhysAddrMask (
  VOID
  )
{
  UINT32  MaxExt, Eax;
  UINT32  Bits = 36;

  AsmCpuid (0x80000000, &MaxExt, NULL, NULL, NULL);
  if (MaxExt >= 0x80000008) {
    AsmCpuid (0x80000008, &Eax, NULL, NULL, NULL);
    Bits = Eax & 0xFF;
  }

  return LShiftU64 (1, Bits) - 1;
}

// ===========================================================================
// MTRR method
// ===========================================================================
#define MAX_VAR_MTRR  16

STATIC UINT32  mMtrrUndoCount;
STATIC UINT32  mMtrrUndoIndex[MAX_VAR_MTRR];
STATIC UINT64  mMtrrUndoBase[MAX_VAR_MTRR];
STATIC UINT64  mMtrrUndoMask[MAX_VAR_MTRR];

EFI_STATUS
WcMtrrApply (
  IN  UINT64  Fb,
  IN  UINT64  Size,
  OUT CHAR16  *Note,
  IN  UINTN   NoteSize
  )
{
  UINT32      Edx;
  UINT64      Cap, Def, PhysMask, B, M, RBase, RSize, End, A, Sz;
  UINT64      ChunkBase[MAX_VAR_MTRR], ChunkSize[MAX_VAR_MTRR];
  UINT32      Free[MAX_VAR_MTRR];
  UINTN       Chunks, FreeCount, Vcnt, I, J, Aps;
  MSR_JOB     Job;
  EFI_STATUS  Status;

  mMtrrUndoCount = 0;
  AsmCpuid (1, NULL, NULL, NULL, &Edx);
  if ((Edx & BIT12) == 0) {
    UnicodeSPrint (Note, NoteSize, L"CPU has no MTRRs");
    return EFI_UNSUPPORTED;
  }

  Cap = AsmReadMsr64 (MSR_MTRRCAP);
  Def = AsmReadMsr64 (MSR_MTRR_DEF_TYPE);
  if ((Cap & BIT10) == 0 || (Def & BIT11) == 0) {
    UnicodeSPrint (Note, NoteSize, L"MTRR WC type not supported or MTRRs disabled");
    return EFI_UNSUPPORTED;
  }

  // A variable MTRR covers a power-of-two sized, size-aligned range. Use one
  // (rounded up) if the base allows it, else exact aligned chunks.
  PhysMask = CpuPhysAddrMask ();
  Size     = ALIGN_VALUE (Size, SIZE_4KB);
  End      = Fb + Size;
  Sz       = GetPowerOfTwo64 (Size);
  if (Sz < Size) {
    Sz <<= 1;
  }

  Chunks = 0;
  if ((Fb & (Sz - 1)) == 0) {
    ChunkBase[0] = Fb;
    ChunkSize[0] = Sz;
    Chunks       = 1;
  } else {
    for (A = Fb; A < End && Chunks < MAX_VAR_MTRR; A += Sz) {
      Sz = A & (~A + 1);              // largest alignment of A
      while (Sz > End - A) {
        Sz >>= 1;
      }

      ChunkBase[Chunks]   = A;
      ChunkSize[Chunks++] = Sz;
    }

    if (A < End) {
      UnicodeSPrint (Note, NoteSize, L"range needs more than %d MTRRs", MAX_VAR_MTRR);
      return EFI_OUT_OF_RESOURCES;
    }
  }

  // Existing MTRRs: collect free ones, refuse overlaps (UC would override WC).
  Vcnt      = MIN ((UINTN)(Cap & 0xFF), MAX_VAR_MTRR);
  FreeCount = 0;
  for (I = 0; I < Vcnt; I++) {
    B = AsmReadMsr64 ((UINT32)(MSR_MTRR_PHYSBASE + 2 * I));
    M = AsmReadMsr64 ((UINT32)(MSR_MTRR_PHYSBASE + 2 * I + 1));
    if ((M & BIT11) == 0) {
      Free[FreeCount++] = (UINT32)I;
      continue;
    }

    RBase = B & PhysMask & ~0xFFFULL;
    RSize = (~(M & PhysMask & ~0xFFFULL) & PhysMask) + 1;
    for (J = 0; J < Chunks; J++) {
      if (ChunkBase[J] < RBase + RSize && RBase < ChunkBase[J] + ChunkSize[J]) {
        UnicodeSPrint (
          Note,
          NoteSize,
          L"MTRR %d (0x%lx+0x%lx, %s) already covers the framebuffer",
          I,
          RBase,
          RSize,
          MemTypeName ((UINT8)(B & 0xFF))
          );
        return EFI_ACCESS_DENIED;
      }
    }
  }

  if (FreeCount < Chunks) {
    UnicodeSPrint (Note, NoteSize, L"only %d free variable MTRRs, %d needed", FreeCount, Chunks);
    return EFI_OUT_OF_RESOURCES;
  }

  ZeroMem (&Job, sizeof (Job));
  Job.Mtrr    = TRUE;
  Job.DefType = Def;
  Trace (L"MTRR: %d free of %d, %d chunk(s), first 0x%lx+0x%lx -> MTRR #%d", FreeCount, Vcnt, Chunks, ChunkBase[0], ChunkSize[0], Free[0]);
  for (J = 0; J < Chunks; J++) {
    I                               = Free[J];
    mMtrrUndoIndex[mMtrrUndoCount]  = (UINT32)I;
    mMtrrUndoBase[mMtrrUndoCount]   = AsmReadMsr64 ((UINT32)(MSR_MTRR_PHYSBASE + 2 * I));
    mMtrrUndoMask[mMtrrUndoCount++] = AsmReadMsr64 ((UINT32)(MSR_MTRR_PHYSBASE + 2 * I + 1));
    Job.Msr[Job.Count]              = (UINT32)(MSR_MTRR_PHYSBASE + 2 * I);
    Job.Value[Job.Count++]          = ChunkBase[J] | MT_WC;
    Job.Msr[Job.Count]              = (UINT32)(MSR_MTRR_PHYSBASE + 2 * I + 1);
    Job.Value[Job.Count++]          = (~(ChunkSize[J] - 1) & PhysMask) | BIT11;
  }

  Status = RunOnAllCpus (&Job, &Aps);
  UnicodeSPrint (
    Note,
    NoteSize,
    L"%d MTRR(s) set to WC, first #%d = 0x%lx+0x%lx; BSP + %d APs%s",
    Chunks,
    Free[0],
    ChunkBase[0],
    ChunkSize[0],
    Aps,
    EFI_ERROR (Status) ? L" (APs FAILED - MTRRs inconsistent)" : L""
    );
  return EFI_SUCCESS;
}

VOID
WcMtrrUndo (
  VOID
  )
{
  MSR_JOB  Job;
  UINT32   I;
  UINTN    Aps;

  if (mMtrrUndoCount == 0) {
    return;
  }

  ZeroMem (&Job, sizeof (Job));
  Job.Mtrr    = TRUE;
  Job.DefType = AsmReadMsr64 (MSR_MTRR_DEF_TYPE);
  Trace (L"MTRR undo");
  for (I = 0; I < mMtrrUndoCount; I++) {
    Job.Msr[Job.Count]     = MSR_MTRR_PHYSBASE + 2 * mMtrrUndoIndex[I];
    Job.Value[Job.Count++] = mMtrrUndoBase[I];
    Job.Msr[Job.Count]     = MSR_MTRR_PHYSBASE + 2 * mMtrrUndoIndex[I] + 1;
    Job.Value[Job.Count++] = mMtrrUndoMask[I];
  }

  RunOnAllCpus (&Job, &Aps);
  mMtrrUndoCount = 0;
}

// ===========================================================================
// PAT method
// ===========================================================================
#define MAX_PT_UNDO   4096
#define MAX_PT_PAGES  8               // split tables: 1G->2M and 2M->4K at both ends

typedef struct {
  UINT64    *Ptr;
  UINT64    Old;
} PT_UNDO;

STATIC PT_UNDO  *mPtUndo;
STATIC UINTN    mPtUndoCount;
STATIC VOID     *mPtPage[MAX_PT_PAGES];
STATIC UINTN    mPtPagesUsed;
STATIC UINT64   mOldPat;
STATIC BOOLEAN  mPatActive;
STATIC UINT64   mTableMask;           // address bits of a page-table entry
STATIC UINTN    mLevels;

STATIC
VOID
WriteEntry (
  IN UINT64  *Ptr,
  IN UINT64  Value,
  IN BOOLEAN Record
  )
{
  BOOLEAN  Ints;
  UINTN    Cr0;

  if (Record && mPtUndoCount < MAX_PT_UNDO) {
    mPtUndo[mPtUndoCount].Ptr   = Ptr;
    mPtUndo[mPtUndoCount++].Old = *Ptr;
  }

  Ints = SaveAndDisableInterrupts ();
  Cr0  = AsmReadCr0 ();
  AsmWriteCr0 (Cr0 & ~(UINTN)BIT16);             // CR0.WP=0: page tables may be read-only
  *(volatile UINT64 *)Ptr = Value;
  AsmWriteCr0 (Cr0);
  SetInterruptState (Ints);
}

STATIC
BOOLEAN
IsLeaf (
  IN UINT64  Entry,
  IN UINTN   Level
  )
{
  return Level == 1 || ((Level == 2 || Level == 3) && (Entry & BIT7));
}

STATIC
UINT8
LeafPatIndex (
  IN UINT64  E,
  IN UINTN   Level
  )
{
  UINT64  PatBit = (Level == 1) ? (E >> 7) & 1 : (E >> 12) & 1;

  return (UINT8)((PatBit << 2) | (((E >> 4) & 1) << 1) | ((E >> 3) & 1));
}

// Which PAT indices are used by any present leaf entry.
STATIC
VOID
ScanTable (
  IN     UINT64  Table,
  IN     UINTN   Level,
  IN OUT UINT8   *Used
  )
{
  UINT64  *T = (UINT64 *)(UINTN)Table;
  UINTN   I;

  for (I = 0; I < 512; I++) {
    if ((T[I] & BIT0) == 0) {
      continue;
    }

    if (IsLeaf (T[I], Level)) {
      *Used |= (UINT8)(1u << LeafPatIndex (T[I], Level));
    } else {
      ScanTable (T[I] & mTableMask, Level - 1, Used);
    }
  }
}

STATIC
UINT64 *
FindLeaf (
  IN  UINT64  Va,
  OUT UINTN   *LevelOut
  )
{
  UINT64  *T;
  UINT64  E;
  UINTN   Level;

  T = (UINT64 *)(UINTN)(AsmReadCr3 () & mTableMask);
  for (Level = mLevels; Level >= 1; Level--) {
    E = T[RShiftU64 (Va, 12 + 9 * (Level - 1)) & 0x1FF];
    if ((E & BIT0) == 0) {
      return NULL;
    }

    if (IsLeaf (E, Level)) {
      *LevelOut = Level;
      return &T[RShiftU64 (Va, 12 + 9 * (Level - 1)) & 0x1FF];
    }

    T = (UINT64 *)(UINTN)(E & mTableMask);
  }

  return NULL;
}

// Replace a 1 GiB / 2 MiB leaf by a table of 512 smaller pages, same attributes.
STATIC
EFI_STATUS
SplitLarge (
  IN UINT64  *Ptr,
  IN UINTN   Level
  )
{
  UINT64  *T, E, AddrMask, Base, Attr, Pat;
  UINTN   I;

  if (mPtPagesUsed >= MAX_PT_PAGES) {
    return EFI_OUT_OF_RESOURCES;
  }

  T = mPtPage[mPtPagesUsed++];
  E = *Ptr;
  if (Level == 3) {
    AddrMask = mTableMask & ~(UINT64)(SIZE_1GB - 1);
    Base     = E & AddrMask;
    Attr     = E & ~AddrMask;                    // keeps PS (bit 7) and PAT (bit 12)
    for (I = 0; I < 512; I++) {
      T[I] = Attr | (Base + I * SIZE_2MB);
    }
  } else {
    AddrMask = mTableMask & ~(UINT64)(SIZE_2MB - 1);
    Base     = E & AddrMask;
    Pat      = (E >> 12) & 1;                    // large-page PAT bit 12 -> 4K PTE bit 7
    Attr     = E & ~AddrMask & ~(UINT64)(BIT7 | BIT12);
    for (I = 0; I < 512; I++) {
      T[I] = Attr | (Base + I * SIZE_4KB) | (Pat << 7);
    }
  }

  // New non-leaf entry: present, writable, user bit as before.
  WriteEntry (Ptr, (UINT64)(UINTN)T | (E & (BIT0 | BIT1 | BIT2)), TRUE);
  return EFI_SUCCESS;
}

STATIC
VOID
UndoTables (
  VOID
  )
{
  MSR_JOB  Flush;
  UINTN    I, Aps;

  while (mPtUndoCount > 0) {
    mPtUndoCount--;
    WriteEntry (mPtUndo[mPtUndoCount].Ptr, mPtUndo[mPtUndoCount].Old, FALSE);
  }

  ZeroMem (&Flush, sizeof (Flush));             // empty job = cache + TLB flush everywhere
  RunOnAllCpus (&Flush, &Aps);

  for (I = 0; I < MAX_PT_PAGES; I++) {
    if (mPtPage[I] != NULL) {
      FreePages (mPtPage[I], 1);
      mPtPage[I] = NULL;
    }
  }

  mPtPagesUsed = 0;
  if (mPtUndo != NULL) {
    FreePool (mPtUndo);
    mPtUndo = NULL;
  }
}

EFI_STATUS
WcPatApply (
  IN  UINT64  Fb,
  IN  UINT64  Size,
  OUT CHAR16  *Note,
  IN  UINTN   NoteSize
  )
{
  UINT32      Edx, MaxExt, Eax, Ebx;
  UINT8       Used, Idx;
  UINT64      *Ptr, E, New, PageSize, PageBase, A, End;
  UINTN       Level, I, Changed, Aps;
  MSR_JOB     Job;
  EFI_STATUS  Status;

  mPatActive = FALSE;
  AsmCpuid (1, NULL, NULL, NULL, &Edx);
  if ((Edx & BIT16) == 0) {
    UnicodeSPrint (Note, NoteSize, L"CPU has no PAT");
    return EFI_UNSUPPORTED;
  }

  mTableMask = CpuPhysAddrMask () & ~0xFFFULL;
  if (CpuIsAmd ()) {
    AsmCpuid (0x80000000, &MaxExt, NULL, NULL, NULL);
    if (MaxExt >= 0x8000001F) {
      AsmCpuid (0x8000001F, &Eax, &Ebx, NULL, NULL);
      if ((Eax & BIT0) && (AsmReadMsr64 (MSR_AMD_SYSCFG) & BIT23)) {
        UnicodeSPrint (Note, NoteSize, L"AMD memory encryption (SME) is active - not supported");
        return EFI_UNSUPPORTED;
      }

      if (Eax & BIT0) {
        mTableMask &= ~LShiftU64 (1, Ebx & 0x3F);
      }
    }
  }

  mLevels = (AsmReadCr4 () & BIT12) ? 5 : 4;

  // Pick a PAT entry (4..7) that no page currently uses.
  Used = 0;
  ScanTable (AsmReadCr3 () & mTableMask, mLevels, &Used);
  for (Idx = 4; Idx < 8 && (Used & (1u << Idx)); Idx++) {
  }

  if (Idx == 8) {
    UnicodeSPrint (Note, NoteSize, L"PAT entries 4-7 are all in use (used mask 0x%02x)", Used);
    return EFI_UNSUPPORTED;
  }

  // Allocate everything up front: allocating may itself edit page tables.
  mPtUndo      = AllocatePool (MAX_PT_UNDO * sizeof (PT_UNDO));
  mPtUndoCount = 0;
  mPtPagesUsed = 0;
  for (I = 0; I < MAX_PT_PAGES; I++) {
    mPtPage[I] = AllocatePages (1);
  }

  for (I = 0; I < MAX_PT_PAGES && mPtPage[I] != NULL; I++) {
  }

  if (mPtUndo == NULL || I < MAX_PT_PAGES) {
    UndoTables ();
    UnicodeSPrint (Note, NoteSize, L"out of memory");
    return EFI_OUT_OF_RESOURCES;
  }

  // Point every page of [Fb, End) at PAT entry Idx, splitting as needed.
  End     = Fb + ALIGN_VALUE (Size, SIZE_4KB);
  Changed = 0;
  for (A = Fb & ~(UINT64)(SIZE_4KB - 1); A < End; ) {
    Ptr = FindLeaf (A, &Level);
    if (Ptr == NULL) {
      UndoTables ();
      UnicodeSPrint (Note, NoteSize, L"address 0x%lx is not mapped", A);
      return EFI_NOT_FOUND;
    }

    PageSize = LShiftU64 (1, 12 + 9 * (Level - 1));
    PageBase = A & ~(PageSize - 1);
    if (PageBase < (Fb & ~(UINT64)(SIZE_4KB - 1)) || PageBase + PageSize > End) {
      Status = SplitLarge (Ptr, Level);        // page reaches outside the framebuffer
      if (EFI_ERROR (Status)) {
        UndoTables ();
        UnicodeSPrint (Note, NoteSize, L"too many page splits needed");
        return Status;
      }

      continue;
    }

    E = *Ptr;
    if (Level == 1) {
      New = (E & ~(UINT64)(BIT7 | BIT4 | BIT3)) | ((UINT64)((Idx >> 2) & 1) << 7);
    } else {
      New = (E & ~(UINT64)(BIT12 | BIT4 | BIT3)) | ((UINT64)((Idx >> 2) & 1) << 12);
    }

    New |= ((UINT64)((Idx >> 1) & 1) << 4) | ((UINT64)(Idx & 1) << 3);
    WriteEntry (Ptr, New, TRUE);
    Changed++;
    A = PageBase + PageSize;
  }

  // Now flip that PAT entry to WC on every CPU (also flushes all TLBs).
  mOldPat = AsmReadMsr64 (MSR_PAT);
  ZeroMem (&Job, sizeof (Job));
  Job.Msr[0]   = MSR_PAT;
  Job.Value[0] = (mOldPat & ~LShiftU64 (0xFF, Idx * 8)) | LShiftU64 (MT_WC, Idx * 8);
  Job.Count    = 1;
  Status       = RunOnAllCpus (&Job, &Aps);
  mPatActive   = TRUE;

  UnicodeSPrint (
    Note,
    NoteSize,
    L"PAT entry %d -> WC (IA32_PAT 0x%016lx), %d page entries changed, %d large pages split; BSP + %d APs%s",
    Idx,
    Job.Value[0],
    Changed,
    mPtPagesUsed,
    Aps,
    EFI_ERROR (Status) ? L" (APs FAILED)" : L""
    );
  return EFI_SUCCESS;
}

VOID
WcPatUndo (
  VOID
  )
{
  MSR_JOB  Job;
  UINTN    Aps;

  if (mPatActive) {
    ZeroMem (&Job, sizeof (Job));
    Job.Msr[0]   = MSR_PAT;
    Job.Value[0] = mOldPat;
    Job.Count    = 1;
    RunOnAllCpus (&Job, &Aps);
    mPatActive = FALSE;
  }

  UndoTables ();
}
