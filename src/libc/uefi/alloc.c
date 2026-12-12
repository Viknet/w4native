// SPDX-License-Identifier: ISC
// malloc family on top of the UEFI pool (boot services), with a header for
// realloc. Payloads are 16-byte aligned: GCC assumes that of malloc on x86-64
// and may use aligned SSE moves on them, while the pool only aligns to 8.
#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>

typedef __SIZE_TYPE__ size_t;

typedef struct {
  size_t    Size;           // payload size
  VOID      *Raw;           // what AllocatePool returned
} HEADER;                   // 16 bytes, placed right before the payload

STATIC size_t  mAllocated;

void *
malloc (
  size_t  Size
  )
{
  HEADER  *H;
  UINT8   *Raw;

  if (Size > MAX_UINTN - sizeof (HEADER) - 15) {
    return NULL;
  }
  Raw = AllocatePool (sizeof (HEADER) + 15 + Size);
  if (Raw == NULL) {
    return NULL;
  }
  H           = (HEADER *)(((UINTN)Raw + sizeof (HEADER) + 15) & ~(UINTN)15) - 1;
  H->Size     = Size;
  H->Raw      = Raw;
  mAllocated += Size;
  return H + 1;
}

void
free (
  void  *Ptr
  )
{
  HEADER  *H;

  if (Ptr != NULL) {
    H           = (HEADER *)Ptr - 1;
    mAllocated -= H->Size;
    FreePool (H->Raw);
  }
}

void *
calloc (
  size_t  Count,
  size_t  Size
  )
{
  void  *P;

  if ((Size != 0) && (Count > MAX_UINTN / Size)) {
    return NULL;
  }
  P = malloc (Count * Size);
  if (P != NULL) {
    ZeroMem (P, Count * Size);
  }
  return P;
}

void *
realloc (
  void    *Ptr,
  size_t  Size
  )
{
  void    *New;
  size_t  Old;

  if (Ptr == NULL) {
    return malloc (Size);
  }
  if (Size == 0) {
    free (Ptr);
    return NULL;
  }
  Old = ((HEADER *)Ptr - 1)->Size;
  New = malloc (Size);
  if (New != NULL) {
    CopyMem (New, Ptr, Old < Size ? Old : Size);
    free (Ptr);
  }
  return New;
}

size_t
w4libc_allocated (
  void
  )
{
  return mAllocated;
}
