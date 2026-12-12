/** @file
  W4.efi - WASM-4 player for UEFI boot services (w4native).

  SPDX-License-Identifier: ISC
**/
#ifndef W4_H_
#define W4_H_

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

#define W4_VERSION  "0.1.0"

//
// Log.c - one log for everything: libc stdout/stderr (core and wasm3
// messages), our own messages. Mirrored to the console while it is in text
// mode, kept in RAM and saved as \w4native\w4native.log.
//
VOID
LogInit (
  VOID
  );

VOID
EFIAPI
LogPrint (
  IN CONST CHAR8  *Format,
  ...
  );

VOID
LogWrite (
  IN CONST CHAR8  *Text,
  IN UINTN        Length
  );

VOID
LogConsole (
  IN BOOLEAN  Enabled
  );

CONST CHAR8 *
LogLastLine (
  VOID
  );

CONST CHAR8 *
LogText (
  OUT UINTN  *Length
  );

//
// Files.c - paths are CHAR8, relative to the Shell's current directory when
// started from the Shell, otherwise to the root of the volume W4.efi was
// loaded from. '/' and '\' both work.
//
EFI_STATUS
FilesInit (
  IN EFI_HANDLE  ImageHandle
  );

EFI_STATUS
FileRead (
  IN  CONST CHAR8  *Path,
  OUT VOID         **Data,
  OUT UINTN        *Size
  );

EFI_STATUS
FileWrite (
  IN CONST CHAR8  *Path,
  IN CONST VOID   *Data,
  IN UINTN        Size,
  IN BOOLEAN      Append
  );

UINTN
ArgCount (
  VOID
  );

CONST CHAR8 *
ArgGet (
  IN UINTN  Index
  );

//
// Main.c - recovery from exit()/abort() inside the core or wasm3.
//
extern BASE_LIBRARY_JUMP_BUFFER  gW4Recover;
extern BOOLEAN                   gW4RecoverArmed;

//
// Headless.c
//
EFI_STATUS
RunHeadless (
  IN UINTN  FirstArg
  );

//
// The frontend's half of the upstream window.h contract.
//
typedef VOID (*W4_COMPOSITE_FN)(
  IN CONST UINT32  *Palette,
  IN CONST UINT8   *Framebuffer
  );

extern W4_COMPOSITE_FN  gW4Composite;

#endif
