/** @file
  -headless: the desktop runner's hash run inside UEFI.

    W4.efi -headless cart.wasm [-frames N] [-input script.txt] [-every K] [-out file]

  Prints the same "W4HASH ..." line as w4native-headless (and appends it,
  prefixed by the cart name and frame count like tests/golden/hashes.txt, to
  -out if given). The script format and hashing are shared code
  (src/common/hashrun.c), so any difference comes from the build itself:
  compiler, libc shim, or floating point.

  SPDX-License-Identifier: ISC
**/
#include "W4.h"

#include "runtime.h"
#include "wasm.h"
#include "hashrun.h"
#include "boot.h"

STATIC w4n_HashState  mState;

STATIC
VOID
HashComposite (
  IN CONST UINT32  *Palette,
  IN CONST UINT8   *Framebuffer
  )
{
  w4n_hashComposite (&mState, Palette, Framebuffer);
}

STATIC
VOID
PrintFrame (
  long      Frame,
  uint64_t  Hash,
  void      *User
  )
{
  CHAR8  Line[64];

  w4n_frameLine (Frame, Hash, Line, sizeof (Line));
  LogPrint ("%a\n", Line);
}

STATIC
CONST CHAR8 *
BaseName (
  IN CONST CHAR8  *Path
  )
{
  CONST CHAR8  *Base;

  for (Base = Path; *Path != 0; Path++) {
    if ((*Path == '\\') || (*Path == '/') || (*Path == ':')) {
      Base = Path + 1;
    }
  }

  return Base;
}

EFI_STATUS
RunHeadless (
  IN UINTN  FirstArg
  )
{
  CONST CHAR8  *Cart;
  CONST CHAR8  *Input;
  CONST CHAR8  *Out;
  CONST CHAR8  *Rom;
  CONST CHAR8  *A;
  VOID         *RomBytes = NULL;
  UINTN        RomSize = 0;
  UINTN        Frames;
  UINTN        Every;
  UINTN        I;
  VOID         *Bytes;
  UINTN        Size;
  VOID         *Text;
  UINTN        TextSize;
  w4n_Script   Script;
  STATIC w4_Disk  Disk;                 // deterministic: always starts empty
  CHAR8        Line[96];
  CHAR8        Record[256];
  CHAR8        Name[64];
  EFI_STATUS   Status;
  int          Rc;

  Cart   = NULL;
  Input  = NULL;
  Out    = NULL;
  Rom    = NULL;
  Frames = 600;
  Every  = 0;
  for (I = FirstArg; I < ArgCount (); I++) {
    A = ArgGet (I);
    if ((AsciiStrCmp (A, "-frames") == 0) && (I + 1 < ArgCount ())) {
      Frames = AsciiStrDecimalToUintn (ArgGet (++I));
    } else if ((AsciiStrCmp (A, "-input") == 0) && (I + 1 < ArgCount ())) {
      Input = ArgGet (++I);
    } else if ((AsciiStrCmp (A, "-every") == 0) && (I + 1 < ArgCount ())) {
      Every = AsciiStrDecimalToUintn (ArgGet (++I));
    } else if ((AsciiStrCmp (A, "-out") == 0) && (I + 1 < ArgCount ())) {
      Out = ArgGet (++I);
    } else if ((AsciiStrCmp (A, "-rom") == 0) && (I + 1 < ArgCount ())) {
      Rom = ArgGet (++I);                // a file for carts that load one
    } else if (A[0] == '-') {
      LogPrint ("unknown option %a\n", A);
      return EFI_INVALID_PARAMETER;
    } else {
      Cart = A;
    }
  }

  if (Cart == NULL) {
    LogPrint ("usage: W4.efi -headless cart.wasm [-frames N] [-input script] [-every K] [-out file] [-rom file]\n");
    return EFI_INVALID_PARAMETER;
  }

  Status = FileRead (Cart, &Bytes, &Size);
  if (EFI_ERROR (Status)) {
    LogPrint ("cannot read %a: %r\n", Cart, Status);
    return Status;
  }

  ZeroMem (&Script, sizeof (Script));
  if (Input != NULL) {
    Status = FileRead (Input, &Text, &TextSize);
    if (EFI_ERROR (Status)) {
      LogPrint ("cannot read %a: %r\n", Input, Status);
      return Status;
    }

    Rc = w4n_scriptParse (Text, TextSize, &Script);
    FreePool (Text);
    if (Rc != 0) {
      LogPrint ("%a:%d: bad input line\n", Input, Rc);
      return EFI_INVALID_PARAMETER;
    }
  }

  if (Rom != NULL) {
    Status = FileRead (Rom, &RomBytes, &RomSize);
    if (EFI_ERROR (Status)) {
      LogPrint ("cannot read %a: %r\n", Rom, Status);
      return Status;
    }
  }

  gW4Composite = HashComposite;
  w4n_bootCart (Bytes, Size, &Disk);    // memory sized for the cart
  mState.rom       = RomBytes;           // handed to the cart after its first frame (NULL: none)
  mState.romLength = (uint32_t)RomSize;
  mState.romResult = 0;

  w4n_hashRun (&mState, Input != NULL ? &Script : NULL, (long)Frames, (long)Every, PrintFrame, NULL);
  if (mState.romResult != 0) {
    LogPrint ("%a: %a\n", Rom, mState.romResult == -1 ? "the cart doesn't load files" : "too large for the cart's memory");
  }

  w4n_hashLine (&mState, Line, sizeof (Line));
  LogPrint ("%a\n", Line);

  if (Out != NULL) {
    //
    // Same layout as tests/golden/hashes.txt: <cart> <frames> W4HASH ...
    //
    AsciiStrCpyS (Name, sizeof (Name), BaseName (Cart));
    if ((AsciiStrLen (Name) > 5) && (AsciiStrCmp (Name + AsciiStrLen (Name) - 5, ".wasm") == 0)) {
      Name[AsciiStrLen (Name) - 5] = 0;
    }

    AsciiSPrint (Record, sizeof (Record), "%a %Lu %a\n", Name, (UINT64)Frames, Line);
    Status = FileWrite (Out, Record, AsciiStrLen (Record), TRUE);
    if (EFI_ERROR (Status)) {
      LogPrint ("cannot write %a: %r\n", Out, Status);
    }
  }

  w4_wasmDestroy ();
  w4n_scriptFree (&Script);
  FreePool (Bytes);
  if (RomBytes != NULL) {
    FreePool (RomBytes);
  }

  return EFI_SUCCESS;
}
