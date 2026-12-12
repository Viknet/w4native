/** @file
  Files and command-line arguments.

  Everything is opened through EFI_SIMPLE_FILE_SYSTEM_PROTOCOL. When the
  UEFI Shell started us, relative paths follow its current directory and
  "fsN:" prefixes its mappings; otherwise paths are relative to the root of
  the volume W4.efi was loaded from.

  SPDX-License-Identifier: ISC
**/
#include "W4.h"

#include <Guid/FileInfo.h>
#include <Library/DevicePathLib.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/Shell.h>
#include <Protocol/ShellParameters.h>
#include <Protocol/SimpleFileSystem.h>

#define MAX_ARGS   32
#define PATH_MAX   512

STATIC EFI_HANDLE          mBootVolume;
STATIC EFI_SHELL_PROTOCOL  *mShell;
STATIC CHAR8               *mArgv[MAX_ARGS];
STATIC UINTN               mArgc;

//
// Arguments
//

STATIC
CHAR8 *
ToAscii (
  IN CONST CHAR16  *Src,
  IN UINTN         Length
  )
{
  CHAR8  *Dst;
  UINTN  I;

  Dst = AllocatePool (Length + 1);
  if (Dst != NULL) {
    for (I = 0; I < Length; I++) {
      Dst[I] = Src[I] < 0x80 ? (CHAR8)Src[I] : '?';
    }

    Dst[Length] = 0;
  }

  return Dst;
}

STATIC
VOID
ParseLoadOptions (
  IN CONST CHAR16  *Options,
  IN UINTN         Chars
  )
{
  UINTN  I;
  UINTN  Start;

  //
  // Boot-option LoadOptions: a space-separated command line. The first word
  // is usually the program name, as with the Shell.
  //
  I = 0;
  while (I < Chars && Options[I] != 0 && mArgc < MAX_ARGS) {
    while (I < Chars && Options[I] == L' ') {
      I++;
    }

    Start = I;
    while (I < Chars && Options[I] != 0 && Options[I] != L' ') {
      I++;
    }

    if (I > Start) {
      mArgv[mArgc++] = ToAscii (Options + Start, I - Start);
    }
  }
}

UINTN
ArgCount (
  VOID
  )
{
  return mArgc;
}

CONST CHAR8 *
ArgGet (
  IN UINTN  Index
  )
{
  return Index < mArgc ? mArgv[Index] : NULL;
}

//
// Paths
//

STATIC
EFI_STATUS
OpenVolume (
  IN  EFI_HANDLE         Handle,
  OUT EFI_FILE_PROTOCOL  **Root
  )
{
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_STATUS                       Status;

  Status = gBS->HandleProtocol (Handle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return Fs->OpenVolume (Fs, Root);
}

//
// Turn Path into a volume root plus a '\'-separated path from that root.
//
STATIC
EFI_STATUS
Resolve (
  IN  CONST CHAR8        *Path,
  OUT EFI_FILE_PROTOCOL  **Root,
  OUT CHAR16             *Rest
  )
{
  CHAR16                    Full[PATH_MAX];
  CONST CHAR16              *Cwd;
  CHAR16                    *Colon;
  EFI_DEVICE_PATH_PROTOCOL  *Dp;
  EFI_HANDLE                Handle;
  EFI_STATUS                Status;
  UINTN                     I;
  UINTN                     N;

  //
  // Shell-relative paths become absolute "map:\..." paths first.
  //
  Full[0] = 0;
  if ((mShell != NULL) && (AsciiStrStr (Path, ":") == NULL)) {
    Cwd = mShell->GetCurDir (NULL);
    if (Cwd != NULL) {
      if ((Path[0] == '\\') || (Path[0] == '/')) {
        for (I = 0; Cwd[I] != 0 && Cwd[I] != L':'; I++) {
        }

        StrnCpyS (Full, PATH_MAX, Cwd, I + 1);       // "fs0:"
      } else {
        StrCpyS (Full, PATH_MAX, Cwd);
        if ((StrLen (Full) > 0) && (Full[StrLen (Full) - 1] != L'\\')) {
          StrCatS (Full, PATH_MAX, L"\\");
        }
      }
    }
  }

  N = StrLen (Full);
  for (I = 0; Path[I] != 0 && N + 1 < PATH_MAX; I++) {
    Full[N++] = Path[I] == '/' ? L'\\' : (CHAR16)(UINT8)Path[I];
  }

  Full[N] = 0;

  Colon = StrStr (Full, L":");
  if ((Colon != NULL) && (mShell != NULL)) {
    CHAR16  Map[64];

    N = (UINTN)(Colon - Full) + 1;
    if (N >= ARRAY_SIZE (Map)) {
      return EFI_INVALID_PARAMETER;
    }

    StrnCpyS (Map, ARRAY_SIZE (Map), Full, N);
    Dp = (EFI_DEVICE_PATH_PROTOCOL *)mShell->GetDevicePathFromMap (Map);
    if (Dp == NULL) {
      return EFI_NOT_FOUND;
    }

    Status = gBS->LocateDevicePath (&gEfiSimpleFileSystemProtocolGuid, &Dp, &Handle);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    Status = OpenVolume (Handle, Root);
    StrCpyS (Rest, PATH_MAX, Colon + 1);
  } else if (Colon != NULL) {
    return EFI_UNSUPPORTED;                         // a map name without the Shell
  } else {
    Status = OpenVolume (mBootVolume, Root);
    StrCpyS (Rest, PATH_MAX, Full);
  }

  return Status;
}

//
// Create the directories leading to Rest (for writes).
//
STATIC
VOID
MakeParents (
  IN EFI_FILE_PROTOCOL  *Root,
  IN CONST CHAR16       *Rest
  )
{
  CHAR16             Dir[PATH_MAX];
  EFI_FILE_PROTOCOL  *H;
  UINTN              I;

  for (I = 1; Rest[I] != 0; I++) {
    if (Rest[I] == L'\\') {
      StrnCpyS (Dir, PATH_MAX, Rest, I);
      if (!EFI_ERROR (Root->Open (Root, &H, Dir, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, EFI_FILE_DIRECTORY))) {
        H->Close (H);
      }
    }
  }
}

EFI_STATUS
FileRead (
  IN  CONST CHAR8  *Path,
  OUT VOID         **Data,
  OUT UINTN        *Size
  )
{
  EFI_FILE_PROTOCOL  *Root;
  EFI_FILE_PROTOCOL  *F;
  CHAR16             Rest[PATH_MAX];
  EFI_FILE_INFO      *Info;
  UINTN              InfoSize;
  EFI_STATUS         Status;
  UINT8              Buf[SIZE_OF_EFI_FILE_INFO + 512];

  *Data  = NULL;
  *Size  = 0;
  Status = Resolve (Path, &Root, Rest);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = Root->Open (Root, &F, Rest, EFI_FILE_MODE_READ, 0);
  Root->Close (Root);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  InfoSize = sizeof (Buf);
  Info     = (EFI_FILE_INFO *)Buf;
  Status   = F->GetInfo (F, &gEfiFileInfoGuid, &InfoSize, Info);
  if (!EFI_ERROR (Status) && ((Info->Attribute & EFI_FILE_DIRECTORY) != 0)) {
    Status = EFI_INVALID_PARAMETER;
  }

  if (!EFI_ERROR (Status)) {
    *Size = (UINTN)Info->FileSize;
    *Data = AllocatePool (*Size + 1);               // +1: callers may NUL-terminate text
    if (*Data == NULL) {
      Status = EFI_OUT_OF_RESOURCES;
    } else {
      Status = F->Read (F, Size, *Data);
    }
  }

  F->Close (F);
  if (EFI_ERROR (Status) && (*Data != NULL)) {
    FreePool (*Data);
    *Data = NULL;
  }

  return Status;
}

EFI_STATUS
FileWrite (
  IN CONST CHAR8  *Path,
  IN CONST VOID   *Data,
  IN UINTN        Size,
  IN BOOLEAN      Append
  )
{
  EFI_FILE_PROTOCOL  *Root;
  EFI_FILE_PROTOCOL  *F;
  CHAR16             Rest[PATH_MAX];
  EFI_STATUS         Status;
  UINTN              N;

  Status = Resolve (Path, &Root, Rest);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  MakeParents (Root, Rest);
  if (!Append) {
    //
    // Truncate by deleting first (FAT drivers keep the old length otherwise).
    //
    if (!EFI_ERROR (Root->Open (Root, &F, Rest, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) {
      F->Delete (F);
    }
  }

  Status = Root->Open (Root, &F, Rest, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0);
  Root->Close (Root);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (Append) {
    F->SetPosition (F, MAX_UINT64);                 // end of file
  }

  N      = Size;
  Status = F->Write (F, &N, (VOID *)Data);
  if (!EFI_ERROR (Status) && (N != Size)) {
    Status = EFI_VOLUME_FULL;
  }

  F->Flush (F);
  F->Close (F);
  return Status;
}

EFI_STATUS
FilesInit (
  IN EFI_HANDLE  ImageHandle
  )
{
  EFI_LOADED_IMAGE_PROTOCOL           *Image;
  EFI_SHELL_PARAMETERS_PROTOCOL       *Params;
  EFI_STATUS                          Status;
  UINTN                               I;

  Status = gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Image);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  mBootVolume = Image->DeviceHandle;
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiShellProtocolGuid, NULL, (VOID **)&mShell))) {
    mShell = NULL;
  }

  mArgc = 0;
  if (!EFI_ERROR (gBS->HandleProtocol (ImageHandle, &gEfiShellParametersProtocolGuid, (VOID **)&Params))) {
    for (I = 0; I < Params->Argc && mArgc < MAX_ARGS; I++) {
      mArgv[mArgc++] = ToAscii (Params->Argv[I], StrLen (Params->Argv[I]));
    }
  } else if ((Image->LoadOptions != NULL) && (Image->LoadOptionsSize >= sizeof (CHAR16))) {
    ParseLoadOptions (Image->LoadOptions, Image->LoadOptionsSize / sizeof (CHAR16));
  }

  if (mArgc == 0) {
    mArgv[mArgc++] = "W4.efi";
  }

  return EFI_SUCCESS;
}
