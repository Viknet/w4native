/** @file
  The application log.

  SPDX-License-Identifier: ISC
**/
#include "W4.h"
#include <w4libc.h>

#define LOG_MAX  (256 * 1024)

STATIC CHAR8    *mLog;
STATIC UINTN    mLen;
STATIC BOOLEAN  mConsole = TRUE;
STATIC CHAR8    mLast[160];

STATIC
VOID
ConsoleOut (
  IN CONST CHAR8  *Text,
  IN UINTN        Length
  )
{
  CHAR16  Buf[129];
  UINTN   N;

  N = 0;
  while (Length-- > 0) {
    if (*Text == '\n') {
      Buf[N++] = L'\r';
    }
    Buf[N++] = (CHAR16)(UINT8)*Text++;
    if (N >= 127) {
      Buf[N] = 0;
      gST->ConOut->OutputString (gST->ConOut, Buf);
      N = 0;
    }
  }
  Buf[N] = 0;
  gST->ConOut->OutputString (gST->ConOut, Buf);
}

VOID
LogWrite (
  IN CONST CHAR8  *Text,
  IN UINTN        Length
  )
{
  UINTN  I;
  UINTN  Start;
  UINTN  N;

  if (mConsole) {
    ConsoleOut (Text, Length);
  }

  if ((mLog != NULL) && (mLen + Length < LOG_MAX)) {
    CopyMem (mLog + mLen, Text, Length);
    mLen += Length;
  }

  //
  // Remember the last complete non-empty line (shown on the error screen).
  //
  for (I = Length; I > 0; I--) {
    if ((Text[I - 1] != '\n') && (Text[I - 1] != '\r')) {
      break;
    }
  }

  if (I == 0) {
    return;
  }

  for (Start = I; Start > 0 && Text[Start - 1] != '\n'; Start--) {
  }

  N = I - Start < sizeof (mLast) - 1 ? I - Start : sizeof (mLast) - 1;
  CopyMem (mLast, Text + Start, N);
  mLast[N] = 0;
}

STATIC
VOID
LibcOutput (
  int         Stream,
  const char  *Text,
  size_t      Length
  )
{
  LogWrite (Text, Length);
}

VOID
LogInit (
  VOID
  )
{
  mLog = AllocatePool (LOG_MAX);
  mLen = 0;
  w4libc_setOutput (LibcOutput);
}

VOID
EFIAPI
LogPrint (
  IN CONST CHAR8  *Format,
  ...
  )
{
  VA_LIST  Args;
  CHAR8    Buf[512];
  UINTN    N;

  VA_START (Args, Format);
  N = AsciiVSPrint (Buf, sizeof (Buf), Format, Args);
  VA_END (Args);
  LogWrite (Buf, N);
}

VOID
LogConsole (
  IN BOOLEAN  Enabled
  )
{
  mConsole = Enabled;
}

CONST CHAR8 *
LogLastLine (
  VOID
  )
{
  return mLast;
}

CONST CHAR8 *
LogText (
  OUT UINTN  *Length
  )
{
  *Length = mLen;
  return mLog;
}
