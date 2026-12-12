/** @file
  W4.efi entry point.

    W4.efi [cart.wasm]                       play (picker when no cart is given)
    W4.efi -headless cart.wasm [options]     hash run, see Headless.c
    W4.efi -version

  The application runs on its own 1 MiB stack: firmware stacks are small
  (often 64-128 KiB) and wasm3's interpreter is stack-hungry when compiling.
  exit()/abort() from the core or wasm3 (a wasm trap, a bad cart) long-jump
  back to the point armed with gW4Recover instead of halting.

  SPDX-License-Identifier: ISC
**/
#include "W4.h"
#include <w4libc.h>

#include "window.h"

#define STACK_SIZE  SIZE_1MB

BASE_LIBRARY_JUMP_BUFFER  gW4Recover;
BOOLEAN                   gW4RecoverArmed;
W4_COMPOSITE_FN           gW4Composite;

STATIC BASE_LIBRARY_JUMP_BUFFER  mReturn;     // back to the firmware stack
STATIC EFI_STATUS                mResult;

//
// Upstream window.h contract. w4_windowBoot is never used: we drive frames.
//
void
w4_windowComposite (
  const uint32_t  *palette,
  const uint8_t   *framebuffer
  )
{
  if (gW4Composite != NULL) {
    gW4Composite (palette, framebuffer);
  }
}

void
w4_windowBoot (
  const char  *title
  )
{
}

STATIC
VOID
LibcExit (
  int  Status
  )
{
  if (gW4RecoverArmed) {
    gW4RecoverArmed = FALSE;
    LongJump (&gW4Recover, (UINTN)(UINT32)Status | BIT31);   // never 0
  }

  LogPrint ("fatal: exit(%d) outside a recovery point\n", Status);
  LongJump (&mReturn, 1);
}

STATIC
VOID
SaveLog (
  VOID
  )
{
  CONST CHAR8  *Text;
  UINTN        Length;

  Text = LogText (&Length);
  if ((Text != NULL) && (Length > 0)) {
    FileWrite ("\\w4native\\w4native.log", Text, Length, FALSE);
  }
}

STATIC
VOID
EFIAPI
MainOnOwnStack (
  IN VOID  *Context1,
  IN VOID  *Context2
  )
{
  CONST CHAR8  *Mode;

  Mode = ArgGet (1);
  if ((Mode != NULL) && (AsciiStrCmp (Mode, "-headless") == 0)) {
    if (SetJump (&gW4Recover) == 0) {
      gW4RecoverArmed = TRUE;
      mResult         = RunHeadless (2);
    } else {
      LogPrint ("error: %a\n", LogLastLine ());
      mResult = EFI_ABORTED;
    }

    gW4RecoverArmed = FALSE;
  } else if ((Mode != NULL) && (AsciiStrCmp (Mode, "-version") == 0)) {
    LogPrint ("w4native %a (UEFI x86-64)\n", W4_VERSION);
    mResult = EFI_SUCCESS;
  } else {
    LogPrint ("w4native %a: only -headless is implemented so far\n", W4_VERSION);
    mResult = EFI_UNSUPPORTED;
  }

  LongJump (&mReturn, 1);
}

EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  VOID        *Stack;
  EFI_STATUS  Status;

  LogInit ();
  w4libc_setExit (LibcExit);

  Status = FilesInit (ImageHandle);
  if (EFI_ERROR (Status)) {
    LogPrint ("w4native: cannot inspect the loaded image: %r\n", Status);
    return Status;
  }

  //
  // A boot option runs us with the 5-minute watchdog armed (TIMERS.md).
  //
  gBS->SetWatchdogTimer (0, 0, 0, NULL);

  Stack = AllocatePages (EFI_SIZE_TO_PAGES (STACK_SIZE));
  if (Stack == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  mResult = EFI_ABORTED;
  if (SetJump (&mReturn) == 0) {
    SwitchStack (MainOnOwnStack, NULL, NULL, (UINT8 *)Stack + STACK_SIZE);
  }

  FreePages (Stack, EFI_SIZE_TO_PAGES (STACK_SIZE));
  SaveLog ();
  return mResult;
}
