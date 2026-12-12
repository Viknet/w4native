/** @file
  Timing: TSC frequency, the firmware timer tick and 60 Hz frame pacing
  (docs/UEFI.md, "Timing").

  - Frequency: the TSC calibrated against gBS->Stall; replaced by
    EFI_TIMESTAMP_PROTOCOL's exact frequency when that agrees within 1 %
    (on the GPD both are the same 2.7 GHz clock).
  - Waiting: a periodic timer event (one firmware tick: 1 ms on the GPD,
    10 ms in OVMF) for the coarse part, while more than a tick + 1 ms is
    left, then a TSC spin.
  - Deadlines are absolute (no drift); after falling more than a frame
    behind, the schedule restarts from now instead of rushing to catch up.

  SPDX-License-Identifier: ISC
**/
#include "W4.h"
#include "Fw.h"
#include <Protocol/Timer.h>
#include <Protocol/Timestamp.h>

#define HIST_MS  40

STATIC UINT64     mFreq;
STATIC UINT64     mCalibrated, mTimestampFreq;
STATIC BOOLEAN    mByTimestamp;
STATIC UINT64     mTick100ns;
STATIC UINT64     mGuard;                // spin for the last mGuard ticks
STATIC EFI_EVENT  mTickEvent;
STATIC UINT64     mFrame, mNext, mLastFrameStart;
STATIC UINT64     mLate, mResyncs, mFrames, mSkipped;
STATIC UINT32     mHist[HIST_MS + 1];   // frame-to-frame time, 1 ms buckets (last: >= HIST_MS)

UINT64
TimingNow (
  VOID
  )
{
  return AsmReadTsc ();
}

UINT64
TimingFrequency (
  VOID
  )
{
  return mFreq;
}

UINT64
TimingTicksToUs (
  IN UINT64  Ticks
  )
{
  return mFreq != 0 ? DivU64x64Remainder (MultU64x32 (Ticks, 1000), mFreq / 1000, NULL) : 0;
}

UINT64
TimingMsToTicks (
  IN UINT64  Ms
  )
{
  return DivU64x32 (MultU64x64 (mFreq, Ms), 1000);
}

VOID
TimingInit (
  VOID
  )
{
  EFI_TIMESTAMP_PROTOCOL  *Ts;
  EFI_TIMESTAMP_PROPERTIES  Props;
  EFI_TIMER_ARCH_PROTOCOL   *Timer;
  UINT64                    T0;

  if (mFreq != 0) {
    return;
  }

  // Against gBS->Stall (its accuracy varies: 7 % fast on one GPD boot).
  T0 = AsmReadTsc ();
  gBS->Stall (50000);                    // 50 ms
  mCalibrated = (AsmReadTsc () - T0) * 20;
  mFreq       = mCalibrated;

  // Against the Timestamp protocol's counter when there is one (a TSC alias,
  // HPET or the ACPI PM timer): its frequency is exact.
  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiTimestampProtocolGuid, NULL, (VOID **)&Ts)) &&
      !EFI_ERROR (Ts->GetProperties (&Props)) && Props.Frequency >= 1000000)
  {
    UINT64  S0, S1, T1, Ds;

    mTimestampFreq = Props.Frequency;
    S0             = Ts->GetTimestamp ();
    T0             = AsmReadTsc ();
    gBS->Stall (50000);
    S1 = Ts->GetTimestamp ();
    T1 = AsmReadTsc ();
    Ds = (S1 >= S0) ? S1 - S0 : (Props.EndValue - S0) + S1 + 1;   // wrapped
    if (Ds > Props.Frequency / 100) {    // at least 10 ms elapsed by its count
      mFreq = DivU64x64Remainder (MultU64x64 (T1 - T0, Props.Frequency / 1000), Ds, NULL) * 1000;
      mByTimestamp = TRUE;
    }
  }

  mTick100ns = 0;
  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiTimerArchProtocolGuid, NULL, (VOID **)&Timer))) {
    Timer->GetTimerPeriod (Timer, &mTick100ns);
  }

  // Unknown tick: assume the 10 ms that OVMF and older firmware use.
  mGuard = TimingMsToTicks ((mTick100ns != 0 ? (mTick100ns + 9999) / 10000 : 10) + 1);
  FrameStart (60);                       // WASM-4's rate; menus are paced the same way
  if (EFI_ERROR (gBS->CreateEvent (EVT_TIMER, 0, NULL, NULL, &mTickEvent)) ||
      EFI_ERROR (gBS->SetTimer (mTickEvent, TimerPeriodic, 10000)))   // 1 ms: one tick or less
  {
    mTickEvent = NULL;
  }
}

VOID
TimingDescribe (
  VOID
  )
{
  LogPrint (
    "timing: TSC %ld kHz (%a; by Stall %ld kHz), timer tick %ld us, spin guard %ld us%a\n",
    mFreq / 1000,
    mByTimestamp ? "measured against the Timestamp counter" : "measured against Stall, no Timestamp protocol",
    mCalibrated / 1000,
    mTick100ns / 10,
    TimingTicksToUs (mGuard),
    CpuIsHypervisor () ? ", running in a hypervisor" : ""
    );
}

VOID
TimingShutdown (
  VOID
  )
{
  if (mTickEvent != NULL) {
    gBS->SetTimer (mTickEvent, TimerCancel, 0);
    gBS->CloseEvent (mTickEvent);
    mTickEvent = NULL;
  }
}

//
// Frame pacing
//
VOID
FrameStart (
  IN UINT32  Hz
  )
{
  mFrame          = DivU64x32 (mFreq, Hz);
  mNext           = AsmReadTsc () + mFrame;
  mLastFrameStart = 0;
}

VOID
WaitUntil (
  IN UINT64  Deadline
  )
{
  UINTN  Index;

  while ((INT64)(Deadline - AsmReadTsc ()) > (INT64)mGuard && mTickEvent != NULL) {
    gBS->WaitForEvent (1, &mTickEvent, &Index);
  }

  while ((INT64)(Deadline - AsmReadTsc ()) > 0) {
    CpuPause ();
  }
}

// Call at the start of every frame: waits for its slot and records stats.
// Waits for the next 1/60 s deadline. Returns TRUE when this frame starts
// more than half a frame late: the caller may skip showing it (the game
// still runs every frame, so its speed stays right on slow displays). Only
// more than MAX_BEHIND frames behind resyncs, slowing the game down.
#define MAX_BEHIND  4

BOOLEAN
FrameWait (
  VOID
  )
{
  UINT64  Now, Ms;
  INT64   Behind;

  if ((INT64)(AsmReadTsc () - mNext) > 0) {
    mLate++;
  }

  WaitUntil (mNext);
  Now    = AsmReadTsc ();
  Behind = (INT64)(Now - mNext);
  mNext += mFrame;
  if (Behind > (INT64)(mFrame * MAX_BEHIND)) {
    mNext  = Now + mFrame;               // too far behind to catch up: resync
    Behind = 0;
    mResyncs++;
  }

  if (mLastFrameStart != 0) {
    Ms = TimingTicksToUs (Now - mLastFrameStart) / 1000;
    mHist[MIN (Ms, HIST_MS)]++;
    mFrames++;
  }

  mLastFrameStart = Now;
  return Behind > (INT64)(mFrame / 2);
}

VOID
FrameNoteSkip (
  VOID
  )
{
  mSkipped++;
}

UINT64
FrameSkipCount (
  VOID
  )
{
  return mSkipped;
}

// After a pause (menu, file I/O): don't count the gap, don't rush.
VOID
FrameResync (
  VOID
  )
{
  mNext           = AsmReadTsc () + mFrame;
  mLastFrameStart = 0;
}

VOID
FrameDescribe (
  VOID
  )
{
  CHAR8  Line[400];
  UINTN  I, N;

  if (mFrames == 0) {
    return;
  }

  N = AsciiSPrint (Line, sizeof (Line), "timing: %ld frames, %ld late, %ld not shown (skipped to keep up), %ld resyncs; frame time histogram (ms:count)", mFrames, mLate, mSkipped, mResyncs);
  for (I = 0; I <= HIST_MS; I++) {
    if (mHist[I] != 0) {
      N += AsciiSPrint (Line + N, sizeof (Line) - N, " %d%a:%d", I, I == HIST_MS ? "+" : "", mHist[I]);
    }
  }

  LogPrint ("%a\n", Line);
}
