// SPDX-License-Identifier: ISC
// Windows (x86-64, ARM64): the kernel32 functions the libc and the player use,
// declared here so nothing needs the Windows SDK or a C runtime. Import
// libraries come from src/windows/lib/*.def (llvm-dlltool).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define WINAPI
#define W4_IMPORT __declspec(dllimport)

typedef void*          HANDLE;
typedef int            BOOL;
typedef uint8_t        BYTE;
typedef uint16_t       WORD;
typedef uint32_t       DWORD;
typedef int32_t        LONG;
typedef uint32_t       UINT;
typedef uint32_t       UINT32;
typedef int64_t        LONGLONG;
typedef uint64_t       ULONGLONG;
typedef uint16_t       WCHAR;
typedef uintptr_t      ULONG_PTR, SIZE_T;
typedef intptr_t       LONG_PTR;
typedef struct { DWORD low, high; } FILETIME;

#define INVALID_HANDLE_VALUE   ((HANDLE)(intptr_t)-1)
#define STD_INPUT_HANDLE       ((DWORD)-10)
#define STD_OUTPUT_HANDLE      ((DWORD)-11)
#define STD_ERROR_HANDLE       ((DWORD)-12)
#define GENERIC_READ           0x80000000u
#define GENERIC_WRITE          0x40000000u
#define FILE_SHARE_READ        1
#define FILE_SHARE_WRITE       2
#define FILE_SHARE_DELETE      4
#define CREATE_ALWAYS          2
#define OPEN_EXISTING          3
#define OPEN_ALWAYS            4
#define FILE_ATTRIBUTE_HIDDEN  0x02
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_NORMAL  0x80
#define FILE_FLAG_BACKUP_SEMANTICS 0x02000000
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define FILE_BEGIN             0
#define FILE_CURRENT           1
#define FILE_END               2
#define FILE_APPEND_DATA       4
#define MOVEFILE_REPLACE_EXISTING 1
#define MEM_COMMIT             0x1000
#define MEM_RESERVE            0x2000
#define MEM_RELEASE            0x8000
#define PAGE_READWRITE         4
#define CP_UTF8                65001
#define ERROR_BROKEN_PIPE      109
#define ERROR_ALREADY_EXISTS   183
#define INFINITE               0xFFFFFFFFu
#define TRUE                   1
#define FALSE                  0
#define WAIT_OBJECT_0          0
#define WAIT_TIMEOUT           258
#define ATTACH_PARENT_PROCESS  ((DWORD)-1)
#define MAX_PATH               260

typedef struct {
    DWORD    attributes;
    FILETIME creationTime, lastAccessTime, lastWriteTime;
    DWORD    sizeHigh, sizeLow, reserved0, reserved1;
    WCHAR    fileName[260];
    WCHAR    alternateFileName[14];
    DWORD    fileType, creatorType;   // obsolete, present in the struct
    WORD     finderFlags;
} WIN32_FIND_DATAW;

W4_IMPORT WCHAR*  WINAPI GetCommandLineW (void);
W4_IMPORT __attribute__((noreturn)) void WINAPI ExitProcess (UINT code);
W4_IMPORT HANDLE  WINAPI GetStdHandle (DWORD which);
W4_IMPORT BOOL    WINAPI WriteFile (HANDLE h, const void* data, DWORD n, DWORD* written, void* overlapped);
W4_IMPORT BOOL    WINAPI ReadFile (HANDLE h, void* data, DWORD n, DWORD* got, void* overlapped);
W4_IMPORT BOOL    WINAPI WriteConsoleW (HANDLE h, const WCHAR* text, DWORD n, DWORD* written, void* reserved);
W4_IMPORT BOOL    WINAPI GetConsoleMode (HANDLE h, DWORD* mode);
W4_IMPORT BOOL    WINAPI AttachConsole (DWORD pid);
W4_IMPORT HANDLE  WINAPI CreateFileW (const WCHAR* path, DWORD access, DWORD share, void* security,
                                      DWORD disposition, DWORD flags, HANDLE templ);
W4_IMPORT BOOL    WINAPI CloseHandle (HANDLE h);
W4_IMPORT BOOL    WINAPI SetFilePointerEx (HANDLE h, LONGLONG distance, LONGLONG* newPos, DWORD method);
W4_IMPORT BOOL    WINAPI DeleteFileW (const WCHAR* path);
W4_IMPORT BOOL    WINAPI RemoveDirectoryW (const WCHAR* path);
W4_IMPORT BOOL    WINAPI CreateDirectoryW (const WCHAR* path, void* security);
W4_IMPORT BOOL    WINAPI MoveFileExW (const WCHAR* from, const WCHAR* to, DWORD flags);
W4_IMPORT DWORD   WINAPI GetFileAttributesW (const WCHAR* path);
W4_IMPORT HANDLE  WINAPI FindFirstFileW (const WCHAR* pattern, WIN32_FIND_DATAW* data);
W4_IMPORT BOOL    WINAPI FindNextFileW (HANDLE h, WIN32_FIND_DATAW* data);
W4_IMPORT BOOL    WINAPI FindClose (HANDLE h);
W4_IMPORT DWORD   WINAPI GetCurrentDirectoryW (DWORD size, WCHAR* out);
W4_IMPORT DWORD   WINAPI GetModuleFileNameW (HANDLE module, WCHAR* out, DWORD size);
W4_IMPORT DWORD   WINAPI GetLogicalDrives (void);
W4_IMPORT DWORD   WINAPI GetEnvironmentVariableW (const WCHAR* name, WCHAR* out, DWORD size);
W4_IMPORT int     WINAPI MultiByteToWideChar (UINT cp, DWORD flags, const char* s, int n, WCHAR* out, int outN);
W4_IMPORT int     WINAPI WideCharToMultiByte (UINT cp, DWORD flags, const WCHAR* s, int n, char* out, int outN,
                                              const char* defChar, BOOL* usedDef);
W4_IMPORT void*   WINAPI VirtualAlloc (void* addr, SIZE_T size, DWORD type, DWORD protect);
W4_IMPORT BOOL    WINAPI VirtualFree (void* addr, SIZE_T size, DWORD type);
W4_IMPORT DWORD   WINAPI GetLastError (void);
W4_IMPORT void    WINAPI GetSystemTimeAsFileTime (FILETIME* t);
W4_IMPORT BOOL    WINAPI QueryPerformanceCounter (LONGLONG* count);
W4_IMPORT BOOL    WINAPI QueryPerformanceFrequency (LONGLONG* freq);
W4_IMPORT void    WINAPI Sleep (DWORD ms);
W4_IMPORT HANDLE  WINAPI CreateWaitableTimerExW (void* security, const WCHAR* name, DWORD flags, DWORD access);
W4_IMPORT BOOL    WINAPI SetWaitableTimer (HANDLE h, const LONGLONG* due, LONG period, void* fn, void* arg, BOOL resume);
W4_IMPORT HANDLE  WINAPI CreateEventW (void* security, BOOL manualReset, BOOL initial, const WCHAR* name);
W4_IMPORT DWORD   WINAPI WaitForSingleObject (HANDLE h, DWORD ms);
W4_IMPORT HANDLE  WINAPI LoadLibraryW (const WCHAR* name);
W4_IMPORT void*   WINAPI GetProcAddress (HANDLE module, const char* name);
W4_IMPORT HANDLE  WINAPI GetModuleHandleW (const WCHAR* name);

// --- helpers (src/libc/win32/sys.c) -------------------------------------------
// UTF-8 to a new UTF-16 string (malloc), with '/' kept: Win32 accepts both
// separators. NULL on failure.
WCHAR* w4sys_wide (const char* s);
// UTF-16 to UTF-8 into out (size bytes, always terminated); returns the length or -1.
int    w4sys_utf8 (const WCHAR* s, char* out, size_t size);
// Monotonic nanoseconds.
uint64_t w4sys_nanotime (void);
