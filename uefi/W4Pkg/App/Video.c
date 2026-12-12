/** @file
  Video: the 160x160 WASM-4 picture on the physical GOP, scaled by the
  largest whole factor that fits and centred.

  - Mode: the display's native mode (EDID preferred timing), else the
    largest; -mode N picks one, -mode keep stays in the current mode. The
    original mode is restored on exit.
  - Present: direct framebuffer writes once the framebuffer is
    write-combining (MTRR, else PAT; see Wc.c and docs/UEFI.md). Without WC
    the framebuffer is uncached (~175 MB/s on the GPD, 60 ms for a 1600x1600
    picture), so GOP Blt is used instead (~1.1-1.6 GB/s).
  - Only the source rows that changed since the last frame (2bpp bytes or
    palette) are written: fewer bytes, less tearing. The framebuffer is
    never read (reads are slow even with WC).

  SPDX-License-Identifier: ISC
**/
#include "W4.h"
#include "Fw.h"
#include <Protocol/GraphicsOutput.h>
#include <Protocol/EdidActive.h>
#include <Protocol/EdidDiscovered.h>
#include <Library/IoLib.h>

#define SRC   160
#define ROWB  (SRC / 4)                  // bytes per 2bpp source row

typedef enum {
  PathBlt,
  PathDirect
} PRESENT_PATH;

// What F7 cycles through; Auto = MTRR, else PAT, else Blt (the default).
typedef enum {
  PrefMtrr,
  PrefPat,
  PrefUncached,                          // direct writes without WC (slow; for comparison)
  PrefBlt,
  PrefCount,
  PrefAuto = PrefCount
} PATH_PREF;

STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL  *mGop;
STATIC UINT32                        mOrigMode;
STATIC UINT32                        mW, mH, mStride, mScale, mX0, mY0;
STATIC EFI_GRAPHICS_PIXEL_FORMAT     mFormat;
STATIC EFI_PIXEL_BITMASK             mMask;
STATIC UINT32                        *mFb;
STATIC UINT64                        mFbSize;
STATIC PRESENT_PATH                  mPath;
STATIC UINT8                         mWc;           // 0 none, 1 MTRR, 2 PAT
STATIC UINT8                         mTypeBefore, mTypeAfter;
STATIC CHAR8                         mWcNote[160];
STATIC CHAR8                         mModeHow[64];
STATIC UINT32                        mRefreshMilliHz;   // EDID preferred timing, 0 if unknown

STATIC UINT32   *mLine;                              // one scaled row (direct path)
STATIC UINT32   *mBltBuf;                            // the whole scaled picture (Blt path)
STATIC UINT8    mPrevFb[SRC * ROWB];
STATIC UINT32   mPrevPal[4];
STATIC BOOLEAN  mValid;                              // mPrev* describe what is on screen

STATIC UINT64  mPresentTsc, mPresentCount, mRowsWritten;
STATIC UINT64  mRecentTsc, mRecentCount;             // since the last change (status line)
STATIC PATH_PREF  mPref = PrefAuto;
STATIC CHAR8      mPrefNote[24];                     // short result of the last F7, for the status line
STATIC UINT64     mSlowTicks;                        // -slowpresent: extra time per present (testing)

//
// From FwInfo Bench.c
//
STATIC
VOID
RepMovsq (
  OUT VOID       *Dst,
  IN  CONST VOID *Src,
  IN  UINTN      Qwords
  )
{
  __asm__ __volatile__ ("rep movsq" : "+D" (Dst), "+S" (Src), "+c" (Qwords) : : "memory");
}

STATIC
EFI_GRAPHICS_OUTPUT_PROTOCOL *
PhysicalGop (
  OUT EFI_HANDLE  *Handle
  )
{
  EFI_HANDLE                    *Handles;
  UINTN                         Count, I;
  EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop = NULL;

  *Handle = NULL;
  Count   = FindHandles (&gEfiGraphicsOutputProtocolGuid, &Handles);
  for (I = 0; I < Count && Gop == NULL; I++) {
    if (DevicePathFromHandle (Handles[I]) != NULL) {
      Gop     = GetProtocol (Handles[I], &gEfiGraphicsOutputProtocolGuid);
      *Handle = Handles[I];
    }
  }

  if (Count > 0) {
    FreePool (Handles);
  }

  if (Gop == NULL) {
    // No GOP with a device path (some firmware puts it on the console
    // splitter only): take whatever there is.
    gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop);
  }

  return Gop;
}

STATIC
BOOLEAN
EdidPreferred (
  IN  EFI_HANDLE  Handle,
  OUT UINT32      *W,
  OUT UINT32      *H
  )
{
  EFI_EDID_ACTIVE_PROTOCOL      *Act;
  EFI_EDID_DISCOVERED_PROTOCOL  *Disc;
  UINT8                         *E = NULL;
  UINT32                        Size = 0;

  Act  = GetProtocol (Handle, &gEfiEdidActiveProtocolGuid);
  Disc = GetProtocol (Handle, &gEfiEdidDiscoveredProtocolGuid);
  if (Act != NULL && Act->SizeOfEdid >= 128) {
    E    = Act->Edid;
    Size = Act->SizeOfEdid;
  } else if (Disc != NULL && Disc->SizeOfEdid >= 128) {
    E    = Disc->Edid;
    Size = Disc->SizeOfEdid;
  }

  if (E == NULL || Size < 128 || (E[54] == 0 && E[55] == 0)) {
    return FALSE;
  }

  *W = E[56] | ((E[58] & 0xF0) << 4);
  *H = E[59] | ((E[61] & 0xF0) << 4);

  // Refresh rate of that timing: pixel clock / (total width x total height).
  {
    UINT64  Clock  = (UINT64)(E[54] | (E[55] << 8)) * 10000;
    UINT64  Htotal = *W + (E[57] | ((E[58] & 0x0F) << 8));
    UINT64  Vtotal = *H + (E[60] | ((E[61] & 0x0F) << 8));
    mRefreshMilliHz = (Htotal * Vtotal) != 0 ? (UINT32)DivU64x64Remainder (Clock * 1000, Htotal * Vtotal, NULL) : 0;
  }

  return TRUE;
}

// Native (EDID) mode, else the largest one.
STATIC
INT32
PickMode (
  IN EFI_HANDLE  Handle
  )
{
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *Info;
  UINTN                                 SizeOfInfo;
  UINT32                                M, Ew, Eh;
  UINT64                                Best;
  INT32                                 BestMode, Native;
  BOOLEAN                               HaveEdid;

  HaveEdid = EdidPreferred (Handle, &Ew, &Eh);
  Best     = 0;
  BestMode = -1;
  Native   = -1;
  for (M = 0; M < mGop->Mode->MaxMode; M++) {
    if (EFI_ERROR (mGop->QueryMode (mGop, M, &SizeOfInfo, &Info))) {
      continue;
    }

    if ((UINT64)Info->HorizontalResolution * Info->VerticalResolution > Best) {
      Best     = (UINT64)Info->HorizontalResolution * Info->VerticalResolution;
      BestMode = (INT32)M;
    }

    if (HaveEdid && Info->HorizontalResolution == Ew && Info->VerticalResolution == Eh) {
      Native = (INT32)M;
    }

    FreePool (Info);
  }

  if (Native >= 0) {
    AsciiSPrint (mModeHow, sizeof (mModeHow), "native (EDID %dx%d @ %d.%03d Hz)", Ew, Eh, mRefreshMilliHz / 1000, mRefreshMilliHz % 1000);
    return Native;
  }

  AsciiSPrint (mModeHow, sizeof (mModeHow), HaveEdid ? "largest (no mode matches EDID)" : "largest (no EDID)");
  return BestMode;
}

//
// 0x00RRGGBB -> framebuffer pixel
//
STATIC
UINT32
MaskChannel (
  IN UINT32  Value8,
  IN UINT32  Mask
  )
{
  UINT32  Shift, Bits;

  if (Mask == 0) {
    return 0;
  }

  for (Shift = 0; (Mask & (1u << Shift)) == 0; Shift++) {
  }

  for (Bits = 0; Shift + Bits < 32 && (Mask & (1u << (Shift + Bits))); Bits++) {
  }

  return (Bits >= 8 ? Value8 << (Bits - 8) : Value8 >> (8 - Bits)) << Shift & Mask;
}

STATIC
UINT32
NativeColor (
  IN UINT32  Rgb
  )
{
  UINT32  R = (Rgb >> 16) & 0xFF, G = (Rgb >> 8) & 0xFF, B = Rgb & 0xFF;

  if (mPath == PathBlt) {
    return Rgb & 0xFFFFFF;               // EFI_GRAPHICS_OUTPUT_BLT_PIXEL: B, G, R, reserved
  }

  switch (mFormat) {
    case PixelRedGreenBlueReserved8BitPerColor:
      return R | (G << 8) | (B << 16);
    case PixelBitMask:
      return MaskChannel (R, mMask.RedMask) | MaskChannel (G, mMask.GreenMask) | MaskChannel (B, mMask.BlueMask);
    default:
      return Rgb & 0xFFFFFF;             // PixelBlueGreenRedReserved8BitPerColor
  }
}

STATIC
VOID
ClearScreen (
  VOID
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Black;

  ZeroMem (&Black, sizeof (Black));
  mGop->Blt (mGop, &Black, EfiBltVideoFill, 0, 0, 0, 0, mW, mH, 0);
}

STATIC
VOID
ApplyWc (
  IN BOOLEAN  NoWc
  )
{
  CHAR16  Note[160];

  mWc         = 0;
  mWcNote[0]  = '\0';
  mTypeBefore = FbMemoryType ((UINTN)mFb, FALSE);
  mTypeAfter  = mTypeBefore;
  if (NoWc || mTypeBefore == MT_WC) {
    AsciiSPrint (mWcNote, sizeof (mWcNote), NoWc ? "skipped (-nowc)" : "already write-combining");
    return;
  }

  Note[0] = L'\0';
  if (!EFI_ERROR (WcMtrrApply ((UINTN)mFb, mFbSize, Note, sizeof (Note)))) {
    mWc = 1;
  } else {
    AsciiSPrint (mWcNote, sizeof (mWcNote), "MTRR: %s", Note);
    Note[0] = L'\0';
    if (!EFI_ERROR (WcPatApply ((UINTN)mFb, mFbSize, Note, sizeof (Note)))) {
      mWc = 2;
    } else {
      AsciiSPrint (mWcNote + AsciiStrLen (mWcNote), sizeof (mWcNote) - AsciiStrLen (mWcNote), "; PAT: %s", Note);
    }
  }

  mTypeAfter = FbMemoryType ((UINTN)mFb, FALSE);
}

STATIC
VOID
UndoWc (
  VOID
  )
{
  if (mWc == 1) {
    WcMtrrUndo ();
  } else if (mWc == 2) {
    WcPatUndo ();
  }

  mWc = 0;
}

// (Re)builds everything that depends on the current GOP mode and mPref:
// geometry, write-combining, present path, buffers. Clears the screen.
STATIC
EFI_STATUS
Configure (
  VOID
  )
{
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *Info;
  BOOLEAN                               Direct;
  CHAR16                                Note[160];

  UndoWc ();
  if (mLine != NULL) {
    FreePool (mLine);
    mLine = NULL;
  }

  if (mBltBuf != NULL) {
    FreePool (mBltBuf);
    mBltBuf = NULL;
  }

  Info    = mGop->Mode->Info;
  mW      = Info->HorizontalResolution;
  mH      = Info->VerticalResolution;
  mStride = Info->PixelsPerScanLine;
  mFormat = Info->PixelFormat;
  mMask   = Info->PixelInformation;
  mFb     = (UINT32 *)(UINTN)mGop->Mode->FrameBufferBase;
  mFbSize = mGop->Mode->FrameBufferSize;
  mScale  = MIN (mW, mH) / SRC;
  if (mScale == 0) {
    LogPrint ("video: %dx%d is smaller than 160x160\n", mW, mH);
    return EFI_UNSUPPORTED;
  }

  mX0 = (mW - SRC * mScale) / 2;
  mY0 = (mH - SRC * mScale) / 2;

  // Direct writes need a linear framebuffer with 32-bit pixels: not
  // BltOnly, and for BitMask formats a mask bit in the top byte (16- and
  // 24-bit BitMask modes go through Blt).
  Direct = mFb != NULL && mFormat != PixelBltOnly && mFbSize >= (UINT64)mStride * mH * 4 &&
           (mFormat != PixelBitMask ||
            ((mMask.RedMask | mMask.GreenMask | mMask.BlueMask | mMask.ReservedMask) & 0xFF000000u) != 0);
  mPath        = PathBlt;
  mWc          = 0;
  mWcNote[0]   = '\0';
  mPrefNote[0] = '\0';
  mTypeBefore  = mTypeAfter = (mFb != NULL && mFormat != PixelBltOnly) ? FbMemoryType ((UINTN)mFb, FALSE) : MT_NONE;
  if (!Direct) {
    AsciiSPrint (mWcNote, sizeof (mWcNote), "not used (no linear 32-bit framebuffer)");
    AsciiSPrint (mPrefNote, sizeof (mPrefNote), mPref == PrefBlt || mPref == PrefAuto ? "" : "no direct access");
  } else {
    switch (mPref) {
      case PrefAuto:
        ApplyWc (FALSE);
        mPath = (mTypeAfter == MT_WC) ? PathDirect : PathBlt;
        break;
      case PrefMtrr:
      case PrefPat:
        Note[0] = L'\0';
        if (mTypeBefore == MT_WC) {
          AsciiSPrint (mWcNote, sizeof (mWcNote), "already write-combining");
          mPath = PathDirect;
        } else if (!EFI_ERROR (mPref == PrefMtrr ? WcMtrrApply ((UINTN)mFb, mFbSize, Note, sizeof (Note))
                                                 : WcPatApply ((UINTN)mFb, mFbSize, Note, sizeof (Note))))
        {
          mWc        = (mPref == PrefMtrr) ? 1 : 2;
          mTypeAfter = FbMemoryType ((UINTN)mFb, FALSE);
          mPath      = (mTypeAfter == MT_WC) ? PathDirect : PathBlt;
        } else {
          AsciiSPrint (mWcNote, sizeof (mWcNote), "%a: %s", mPref == PrefMtrr ? "MTRR" : "PAT", Note);
        }

        if (mPath != PathDirect) {
          AsciiSPrint (mPrefNote, sizeof (mPrefNote), "%a failed", mPref == PrefMtrr ? "MTRR" : "PAT");
        }

        break;
      case PrefUncached:
        AsciiSPrint (mWcNote, sizeof (mWcNote), "not applied (uncached on purpose)");
        mPath = PathDirect;
        break;
      default:
        AsciiSPrint (mWcNote, sizeof (mWcNote), "not used (Blt chosen)");
        break;
    }
  }

  if (mPath == PathDirect) {
    mLine = AllocatePool (SRC * mScale * sizeof (UINT32));
  } else {
    UndoWc ();                           // Blt doesn't benefit; leave the firmware's mapping alone
    mBltBuf = AllocatePool ((UINTN)SRC * mScale * SRC * mScale * sizeof (UINT32));
  }

  if (mLine == NULL && mBltBuf == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  ClearScreen ();
  mValid       = FALSE;
  mRecentTsc   = 0;
  mRecentCount = 0;
  VideoDescribe ();
  return EFI_SUCCESS;
}

EFI_STATUS
VideoInit (
  IN CONST VIDEO_OPTIONS  *Opt
  )
{
  EFI_HANDLE  Handle;
  INT32       Mode;
  EFI_STATUS  Status;

  mGop = PhysicalGop (&Handle);
  if (mGop == NULL) {
    LogPrint ("video: no graphics output (GOP)\n");
    return EFI_UNSUPPORTED;
  }

  mOrigMode  = mGop->Mode->Mode;
  mSlowTicks = TimingMsToTicks (Opt->SlowPresentMs);
  mPref      = Opt->ForceBlt || Opt->NoWc ? PrefBlt : PrefAuto;
  if (Opt->Mode == VIDEO_MODE_KEEP) {
    Mode = (INT32)mOrigMode;
    AsciiSPrint (mModeHow, sizeof (mModeHow), "kept (-mode keep)");
  } else if (Opt->Mode >= 0) {
    Mode = Opt->Mode < (INT32)mGop->Mode->MaxMode ? Opt->Mode : -1;
    AsciiSPrint (mModeHow, sizeof (mModeHow), "requested (-mode %d)", Opt->Mode);
    if (Mode < 0) {
      LogPrint ("video: no mode %d (the GOP has %d modes)\n", Opt->Mode, mGop->Mode->MaxMode);
      return EFI_INVALID_PARAMETER;
    }
  } else {
    Mode = PickMode (Handle);
  }

  if (Mode >= 0 && (UINT32)Mode != mOrigMode) {
    Status = mGop->SetMode (mGop, (UINT32)Mode);
    if (EFI_ERROR (Status)) {
      LogPrint ("video: SetMode %d: %r, staying in mode %d\n", Mode, Status, mOrigMode);
      mGop->SetMode (mGop, mOrigMode);
    }
  }

  Status = Configure ();
  if (EFI_ERROR (Status)) {
    VideoShutdown ();
    return Status;
  }

  if (Opt->NoWc && !Opt->ForceBlt) {
    AsciiSPrint (mWcNote, sizeof (mWcNote), "skipped (-nowc)");
  }

  return EFI_SUCCESS;
}

// F5 / F6: the previous / next GOP mode that fits 160x160.
VOID
VideoChangeMode (
  IN INT32  Step
  )
{
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *Info;
  UINTN                                 Size;
  UINT32                                Max, Old, M, I;
  BOOLEAN                               Fits;

  if (mGop == NULL) {
    return;
  }

  Max = mGop->Mode->MaxMode;
  Old = mGop->Mode->Mode;
  for (I = 1, M = Old; I < Max; I++) {
    M = (UINT32)((M + Max + (UINT32)Step) % Max);
    if (EFI_ERROR (mGop->QueryMode (mGop, M, &Size, &Info))) {
      continue;
    }

    Fits = Info->HorizontalResolution >= SRC && Info->VerticalResolution >= SRC;
    FreePool (Info);
    if (!Fits) {
      continue;
    }

    UndoWc ();                           // its range belongs to the old framebuffer
    if (EFI_ERROR (mGop->SetMode (mGop, M))) {
      LogPrint ("video: SetMode %d failed\n", M);
      continue;
    }

    AsciiSPrint (mModeHow, sizeof (mModeHow), "chosen with F5/F6");
    if (!EFI_ERROR (Configure ())) {
      return;
    }
  }

  // Nothing else worked: back to where we were.
  mGop->SetMode (mGop, Old);
  Configure ();
}

// F7: write-combining via MTRR -> via PAT -> uncached direct -> GOP Blt -> ...
VOID
VideoCyclePath (
  VOID
  )
{
  if (mGop == NULL) {
    return;
  }

  if (mPref == PrefAuto) {               // continue from what Auto picked
    mPref = (mPath == PathBlt) ? PrefBlt : (mWc == 2) ? PrefPat : (mWc == 1) ? PrefMtrr : PrefUncached;
  }

  mPref = (PATH_PREF)((mPref + 1) % PrefCount);
  Configure ();
}

// Three short lines (19 characters each) for the status overlay.
VOID
VideoStatusText (
  OUT CHAR8  *Line1,
  OUT CHAR8  *Line2,
  OUT CHAR8  *Line3,
  IN  UINTN  Size
  )
{
  UINT64  Us = mRecentCount > 0 ? TimingTicksToUs (mRecentTsc) / mRecentCount : 0;

  if (mGop == NULL) {
    Line1[0] = Line2[0] = Line3[0] = '\0';
    return;
  }

  AsciiSPrint (Line1, Size, "Mode %d/%d x%d", mGop->Mode->Mode, mGop->Mode->MaxMode, mScale);
  AsciiSPrint (Line2, Size, "%dx%d", mW, mH);
  if (mPrefNote[0] != '\0') {
    AsciiSPrint (Line3, Size, "%a->%a", mPrefNote, mPath == PathBlt ? "Blt" : "direct");
  } else {
    CONST CHAR8  *Path = mPath == PathBlt ? "Blt" : mWc == 1 ? "WC MTRR" : mWc == 2 ? "WC PAT" : mTypeAfter == MT_WC ? "WC fw" : "uncached";

    if (Us < 1000) {
      AsciiSPrint (Line3, Size, "%a %ld us", Path, Us);
    } else {
      AsciiSPrint (Line3, Size, "%a %ld.%ld ms", Path, Us / 1000, (Us / 100) % 10);
    }
  }
}

VOID
VideoDescribe (
  VOID
  )
{
  STATIC CONST CHAR8  *Formats[] = { "RGBX", "BGRX", "BitMask", "BltOnly" };

  LogPrint (
    "video: mode %d %a: %dx%d stride %d %a, picture %dx%d (x%d) at %d,%d\n",
    mGop->Mode->Mode,
    mModeHow,
    mW,
    mH,
    mStride,
    mFormat < 4 ? Formats[mFormat] : "?",
    SRC * mScale,
    SRC * mScale,
    mScale,
    mX0,
    mY0
    );
  LogPrint (
    "video: framebuffer 0x%lx (%ld KiB), memory type %s -> %s, WC %a%a%a\n",
    (UINT64)(UINTN)mFb,
    mFbSize >> 10,
    mTypeBefore == MT_NONE ? L"-" : MemTypeName (mTypeBefore),
    mTypeAfter == MT_NONE ? L"-" : MemTypeName (mTypeAfter),
    mWc == 1 ? "via MTRR" : mWc == 2 ? "via PAT" : "not applied",
    mWcNote[0] != '\0' ? ": " : "",
    mWcNote
    );
  LogPrint ("video: present path %a\n", mPath == PathDirect ? "direct (rep movsq to the framebuffer)" : "GOP Blt");
}

VOID
VideoShutdown (
  VOID
  )
{
  if (mGop == NULL) {
    return;
  }

  if (mPresentCount > 0) {
    LogPrint (
      "video: %ld presents, %ld rows written, average present %ld us\n",
      mPresentCount,
      mRowsWritten,
      TimingTicksToUs (mPresentTsc) / mPresentCount
      );
  }

  UndoWc ();
  if (mGop->Mode->Mode != mOrigMode) {
    mGop->SetMode (mGop, mOrigMode);
  } else {
    ClearScreen ();
  }

  if (mLine != NULL) {
    FreePool (mLine);
    mLine = NULL;
  }

  if (mBltBuf != NULL) {
    FreePool (mBltBuf);
    mBltBuf = NULL;
  }

  mGop = NULL;
}

VOID
VideoInvalidate (
  VOID
  )
{
  mValid = FALSE;
}

VOID
VideoPresent (
  IN CONST UINT32  *Palette,
  IN CONST UINT8   *Framebuffer
  )
{
  UINT32       Native[4];
  UINT32       *P;
  CONST UINT8  *Row;
  UINT64       T0;
  UINTN        X, Y, R, Band, Width;
  BOOLEAN      All;

  if (mGop == NULL) {
    return;
  }

  T0    = AsmReadTsc ();
  Width = SRC * mScale;
  All   = !mValid || CompareMem (Palette, mPrevPal, sizeof (mPrevPal)) != 0;
  for (X = 0; X < 4; X++) {
    Native[X] = NativeColor (Palette[X]);
  }

  Band = MAX_UINTN;                      // first row of the pending Blt band
  for (Y = 0; Y <= SRC; Y++) {
    BOOLEAN  Dirty = FALSE;

    if (Y < SRC) {
      Row   = Framebuffer + Y * ROWB;
      Dirty = All || CompareMem (Row, mPrevFb + Y * ROWB, ROWB) != 0;
    }

    if (Dirty) {
      P = (mPath == PathDirect) ? mLine : mBltBuf + Y * mScale * Width;
      for (X = 0; X < SRC; X++) {
        UINT32  C = Native[(Row[X >> 2] >> ((X & 3) * 2)) & 3];
        for (R = 0; R < mScale; R++) {
          *P++ = C;
        }
      }

      mRowsWritten++;
      if (mPath == PathDirect) {
        UINT32  *Dst = mFb + (UINTN)(mY0 + Y * mScale) * mStride + mX0;
        for (R = 0; R < mScale; R++, Dst += mStride) {
          RepMovsq (Dst, mLine, Width / 2);
        }
      } else {
        P = mBltBuf + Y * mScale * Width;
        for (R = 1; R < mScale; R++) {
          CopyMem (P + R * Width, P, Width * sizeof (UINT32));
        }

        if (Band == MAX_UINTN) {
          Band = Y;
        }
      }
    } else if (Band != MAX_UINTN) {
      // A run of dirty rows ended: one Blt for the whole band.
      mGop->Blt (
              mGop,
              (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)(mBltBuf + Band * mScale * Width),
              EfiBltBufferToVideo,
              0,
              0,
              mX0,
              mY0 + Band * mScale,
              Width,
              (Y - Band) * mScale,
              Width * sizeof (UINT32)
              );
      Band = MAX_UINTN;
    }
  }

  CopyMem (mPrevFb, Framebuffer, sizeof (mPrevFb));
  CopyMem (mPrevPal, Palette, sizeof (mPrevPal));
  mValid = TRUE;
  if (mSlowTicks != 0) {
    WaitUntil (AsmReadTsc () + mSlowTicks);   // -slowpresent (testing)
  }

  T0            = AsmReadTsc () - T0;
  mPresentTsc  += T0;
  mRecentTsc   += T0;
  mPresentCount++;
  mRecentCount++;
}

BOOLEAN
VideoScreenToGame (
  IN  UINT32  ScreenX,
  IN  UINT32  ScreenY,
  OUT INT32   *X,
  OUT INT32   *Y
  )
{
  if (mGop == NULL) {
    return FALSE;
  }

  *X = ((INT32)ScreenX - (INT32)mX0) / (INT32)mScale;
  *Y = ((INT32)ScreenY - (INT32)mY0) / (INT32)mScale;
  return TRUE;
}

VOID
VideoScreenSize (
  OUT UINT32  *W,
  OUT UINT32  *H
  )
{
  *W = mW;
  *H = mH;
}

VOID
VideoExplainMemoryType (
  VOID
  )
{
  UINT64  End;
  UINT32  Edges = 0, Reads = 0;
  UINT8   V, Prev;

  if (mFb != NULL && mFormat != PixelBltOnly) {
    FbMemoryType ((UINTN)mFb, TRUE);
  }

  // UEFI has no vblank signal. The legacy VGA input status register (port
  // 0x3DA, bit 3 = vertical retrace) is the only generic candidate: count
  // its rising edges for 200 ms. ~12 means it follows the display.
  Prev = IoRead8 (0x3DA);
  End  = TimingNow () + TimingMsToTicks (200);
  while ((INT64)(End - TimingNow ()) > 0) {
    V = IoRead8 (0x3DA);
    Reads++;
    if ((V & BIT3) && !(Prev & BIT3)) {
      Edges++;
    }

    Prev = V;
  }

  LogPrint ("video: VGA retrace bit (port 0x3DA): %d rising edges in 200 ms (%d reads, last 0x%02x)\n", Edges, Reads, Prev);
}
