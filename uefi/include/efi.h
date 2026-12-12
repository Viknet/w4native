// SPDX-License-Identifier: ISC
// UEFI types, tables and protocols for W4.efi and the launcher, written from
// the UEFI 2.10 and PI 1.8 specifications. Names follow the specifications
// and EDK2's spelling (EFI_*, gEfi*Guid, VOID, UINTN...), so code written
// against EDK2 builds unchanged; the library functions those names refer to
// are in uefi/rt (efilib.h). x86-64 only; build with clang
// --target=x86_64-unknown-windows (the Microsoft x64 calling convention UEFI
// uses, LLP64) and -fshort-wchar (L"" strings are CHAR16).
#pragma once

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

// --- base types --------------------------------------------------------------
typedef unsigned long long  UINT64;
typedef long long           INT64;
typedef unsigned int        UINT32;
typedef int                 INT32;
typedef unsigned short      UINT16;
typedef short               INT16;
typedef unsigned char       UINT8;
typedef signed char         INT8;
typedef char                CHAR8;
typedef unsigned short      CHAR16;
typedef unsigned char       BOOLEAN;
typedef UINT64              UINTN;
typedef INT64               INTN;
typedef void                VOID;
typedef UINTN               EFI_STATUS;
typedef VOID*               EFI_HANDLE;
typedef VOID*               EFI_EVENT;
typedef UINTN               EFI_TPL;
typedef UINT64              EFI_PHYSICAL_ADDRESS;
typedef UINT64              EFI_VIRTUAL_ADDRESS;
typedef UINT64              EFI_LBA;
typedef VOID*               VA_LIST_PTR;

typedef struct {
    UINT32 Data1;
    UINT16 Data2;
    UINT16 Data3;
    UINT8  Data4[8];
} EFI_GUID;
typedef EFI_GUID GUID;

#define EFIAPI
#define IN
#define OUT
#define OPTIONAL
#define CONST     const
#define STATIC    static
#define TRUE      ((BOOLEAN)1)
#define FALSE     ((BOOLEAN)0)
#define VA_LIST   va_list
#define VA_START  va_start
#define VA_ARG    va_arg
#define VA_END    va_end
#define VA_COPY   va_copy

#define MAX_UINT8   0xFF
#define MAX_UINT16  0xFFFF
#define MAX_UINT32  0xFFFFFFFFu
#define MAX_UINT64  0xFFFFFFFFFFFFFFFFull
#define MAX_INT32   0x7FFFFFFF
#define MAX_INT64   0x7FFFFFFFFFFFFFFFll
#define MAX_UINTN   MAX_UINT64
#define MAX_INTN    MAX_INT64

#define BIT0  0x0000000000000001ull
#define BIT1  0x0000000000000002ull
#define BIT2  0x0000000000000004ull
#define BIT3  0x0000000000000008ull
#define BIT4  0x0000000000000010ull
#define BIT5  0x0000000000000020ull
#define BIT6  0x0000000000000040ull
#define BIT7  0x0000000000000080ull
#define BIT8  0x0000000000000100ull
#define BIT9  0x0000000000000200ull
#define BIT10 0x0000000000000400ull
#define BIT11 0x0000000000000800ull
#define BIT12 0x0000000000001000ull
#define BIT13 0x0000000000002000ull
#define BIT14 0x0000000000004000ull
#define BIT15 0x0000000000008000ull
#define BIT16 0x0000000000010000ull
#define BIT17 0x0000000000020000ull
#define BIT18 0x0000000000040000ull
#define BIT19 0x0000000000080000ull
#define BIT20 0x0000000000100000ull
#define BIT21 0x0000000000200000ull
#define BIT22 0x0000000000400000ull
#define BIT23 0x0000000000800000ull
#define BIT24 0x0000000001000000ull
#define BIT25 0x0000000002000000ull
#define BIT26 0x0000000004000000ull
#define BIT27 0x0000000008000000ull
#define BIT28 0x0000000010000000ull
#define BIT29 0x0000000020000000ull
#define BIT30 0x0000000040000000ull
#define BIT31 0x0000000080000000ull
#define BIT32 0x0000000100000000ull
#define BIT33 0x0000000200000000ull
#define BIT34 0x0000000400000000ull
#define BIT35 0x0000000800000000ull
#define BIT36 0x0000001000000000ull
#define BIT37 0x0000002000000000ull
#define BIT38 0x0000004000000000ull
#define BIT39 0x0000008000000000ull
#define BIT40 0x0000010000000000ull
#define BIT41 0x0000020000000000ull
#define BIT42 0x0000040000000000ull
#define BIT43 0x0000080000000000ull
#define BIT44 0x0000100000000000ull
#define BIT45 0x0000200000000000ull
#define BIT46 0x0000400000000000ull
#define BIT47 0x0000800000000000ull
#define BIT48 0x0001000000000000ull
#define BIT49 0x0002000000000000ull
#define BIT50 0x0004000000000000ull
#define BIT51 0x0008000000000000ull
#define BIT52 0x0010000000000000ull
#define BIT53 0x0020000000000000ull
#define BIT54 0x0040000000000000ull
#define BIT55 0x0080000000000000ull
#define BIT56 0x0100000000000000ull
#define BIT57 0x0200000000000000ull
#define BIT58 0x0400000000000000ull
#define BIT59 0x0800000000000000ull
#define BIT60 0x1000000000000000ull
#define BIT61 0x2000000000000000ull
#define BIT62 0x4000000000000000ull
#define BIT63 0x8000000000000000ull

#define SIZE_1KB   0x400ull
#define SIZE_2KB   0x800ull
#define SIZE_4KB   0x1000ull
#define SIZE_8KB   0x2000ull
#define SIZE_16KB  0x4000ull
#define SIZE_32KB  0x8000ull
#define SIZE_64KB  0x10000ull
#define SIZE_128KB 0x20000ull
#define SIZE_256KB 0x40000ull
#define SIZE_512KB 0x80000ull
#define SIZE_1MB   0x100000ull
#define SIZE_2MB   0x200000ull
#define SIZE_4MB   0x400000ull
#define SIZE_8MB   0x800000ull
#define SIZE_16MB  0x1000000ull
#define SIZE_32MB  0x2000000ull
#define SIZE_64MB  0x4000000ull
#define SIZE_128MB 0x8000000ull
#define SIZE_256MB 0x10000000ull
#define SIZE_512MB 0x20000000ull
#define SIZE_1GB   0x40000000ull
#define SIZE_2GB   0x80000000ull
#define SIZE_4GB   0x100000000ull

#define ARRAY_SIZE(a)          (sizeof (a) / sizeof ((a)[0]))
#define OFFSET_OF(t, f)        offsetof (t, f)
#define ALIGN_VALUE(v, a)      ((v) + (((a) - (v)) & ((a) - 1)))
#define MIN(a, b)              ((a) < (b) ? (a) : (b))
#define MAX(a, b)              ((a) > (b) ? (a) : (b))
#define ABS(a)                 ((a) < 0 ? -(a) : (a))
#define SIGNATURE_32(a, b, c, d) ((UINT32)(a) | (UINT32)(b) << 8 | (UINT32)(c) << 16 | (UINT32)(d) << 24)

#define EFI_PAGE_SIZE           0x1000
#define EFI_PAGE_MASK           0xFFF
#define EFI_SIZE_TO_PAGES(s)    (((UINTN)(s) >> 12) + (((UINTN)(s) & EFI_PAGE_MASK) ? 1 : 0))
#define EFI_PAGES_TO_SIZE(p)    ((UINTN)(p) << 12)

// No debug library: DEBUG() and ASSERT() compile to nothing.
#define DEBUG(x)                ((void)0)
#define ASSERT(x)               ((void)0)
#define ASSERT_EFI_ERROR(x)     ((void)0)

// --- status codes -------------------------------------------------------------
#define EFI_ERROR_BIT          0x8000000000000000ull
#define ENCODE_ERROR(n)        ((EFI_STATUS)(EFI_ERROR_BIT | (n)))
#define EFI_ERROR(s)           (((INTN)(EFI_STATUS)(s)) < 0)
#define RETURN_ERROR(s)        EFI_ERROR (s)
#define EFI_SUCCESS            0
#define EFI_LOAD_ERROR         ENCODE_ERROR (1)
#define EFI_INVALID_PARAMETER  ENCODE_ERROR (2)
#define EFI_UNSUPPORTED        ENCODE_ERROR (3)
#define EFI_BAD_BUFFER_SIZE    ENCODE_ERROR (4)
#define EFI_BUFFER_TOO_SMALL   ENCODE_ERROR (5)
#define EFI_NOT_READY          ENCODE_ERROR (6)
#define EFI_DEVICE_ERROR       ENCODE_ERROR (7)
#define EFI_WRITE_PROTECTED    ENCODE_ERROR (8)
#define EFI_OUT_OF_RESOURCES   ENCODE_ERROR (9)
#define EFI_VOLUME_CORRUPTED   ENCODE_ERROR (10)
#define EFI_VOLUME_FULL        ENCODE_ERROR (11)
#define EFI_NO_MEDIA           ENCODE_ERROR (12)
#define EFI_MEDIA_CHANGED      ENCODE_ERROR (13)
#define EFI_NOT_FOUND          ENCODE_ERROR (14)
#define EFI_ACCESS_DENIED      ENCODE_ERROR (15)
#define EFI_NO_RESPONSE        ENCODE_ERROR (16)
#define EFI_NO_MAPPING         ENCODE_ERROR (17)
#define EFI_TIMEOUT            ENCODE_ERROR (18)
#define EFI_NOT_STARTED        ENCODE_ERROR (19)
#define EFI_ALREADY_STARTED    ENCODE_ERROR (20)
#define EFI_ABORTED            ENCODE_ERROR (21)
#define EFI_SECURITY_VIOLATION ENCODE_ERROR (26)

// --- tables -------------------------------------------------------------------
typedef struct {
    UINT64 Signature;
    UINT32 Revision;
    UINT32 HeaderSize;
    UINT32 CRC32;
    UINT32 Reserved;
} EFI_TABLE_HEADER;

typedef enum {
    EfiReservedMemoryType, EfiLoaderCode, EfiLoaderData, EfiBootServicesCode, EfiBootServicesData,
    EfiRuntimeServicesCode, EfiRuntimeServicesData, EfiConventionalMemory, EfiUnusableMemory,
    EfiACPIReclaimMemory, EfiACPIMemoryNVS, EfiMemoryMappedIO, EfiMemoryMappedIOPortSpace,
    EfiPalCode, EfiPersistentMemory, EfiUnacceptedMemoryType, EfiMaxMemoryType
} EFI_MEMORY_TYPE;

typedef enum { AllocateAnyPages, AllocateMaxAddress, AllocateAddress, MaxAllocateType } EFI_ALLOCATE_TYPE;
typedef enum { TimerCancel, TimerPeriodic, TimerRelative } EFI_TIMER_DELAY;
typedef enum { AllHandles, ByRegisterNotify, ByProtocol } EFI_LOCATE_SEARCH_TYPE;
typedef enum { EfiResetCold, EfiResetWarm, EfiResetShutdown, EfiResetPlatformSpecific } EFI_RESET_TYPE;
typedef enum { EFI_NATIVE_INTERFACE } EFI_INTERFACE_TYPE;

#define EFI_MEMORY_UC   0x0000000000000001ull
#define EFI_MEMORY_WC   0x0000000000000002ull
#define EFI_MEMORY_WT   0x0000000000000004ull
#define EFI_MEMORY_WB   0x0000000000000008ull
#define EFI_MEMORY_UCE  0x0000000000000010ull
#define EFI_MEMORY_WP   0x0000000000001000ull
#define EFI_MEMORY_RP   0x0000000000002000ull
#define EFI_MEMORY_XP   0x0000000000004000ull

#define TPL_APPLICATION  4
#define TPL_CALLBACK     8
#define TPL_NOTIFY       16
#define TPL_HIGH_LEVEL   31

#define EVT_TIMER                          0x80000000
#define EVT_RUNTIME                        0x40000000
#define EVT_NOTIFY_WAIT                    0x00000100
#define EVT_NOTIFY_SIGNAL                  0x00000200

#define EFI_OPEN_PROTOCOL_BY_HANDLE_PROTOCOL   0x00000001
#define EFI_OPEN_PROTOCOL_GET_PROTOCOL         0x00000002
#define EFI_OPEN_PROTOCOL_TEST_PROTOCOL        0x00000004
#define EFI_OPEN_PROTOCOL_BY_CHILD_CONTROLLER  0x00000008
#define EFI_OPEN_PROTOCOL_BY_DRIVER            0x00000010
#define EFI_OPEN_PROTOCOL_EXCLUSIVE            0x00000020

typedef struct {
    UINT32 Type;
    EFI_PHYSICAL_ADDRESS PhysicalStart;
    EFI_VIRTUAL_ADDRESS  VirtualStart;
    UINT64 NumberOfPages;
    UINT64 Attribute;
} EFI_MEMORY_DESCRIPTOR;

typedef struct {
    EFI_HANDLE AgentHandle;
    EFI_HANDLE ControllerHandle;
    UINT32     Attributes;
    UINT32     OpenCount;
} EFI_OPEN_PROTOCOL_INFORMATION_ENTRY;

typedef struct {
    UINT16 Year;
    UINT8  Month, Day, Hour, Minute, Second, Pad1;
    UINT32 Nanosecond;
    INT16  TimeZone;
    UINT8  Daylight, Pad2;
} EFI_TIME;

typedef struct EFI_DEVICE_PATH_PROTOCOL {
    UINT8 Type;
    UINT8 SubType;
    UINT8 Length[2];
} EFI_DEVICE_PATH_PROTOCOL;
typedef EFI_DEVICE_PATH_PROTOCOL EFI_DEVICE_PATH;

typedef VOID (EFIAPI *EFI_EVENT_NOTIFY) (EFI_EVENT Event, VOID* Context);

typedef struct {
    EFI_TABLE_HEADER Hdr;
    EFI_TPL    (EFIAPI *RaiseTPL) (EFI_TPL NewTpl);
    VOID       (EFIAPI *RestoreTPL) (EFI_TPL OldTpl);
    EFI_STATUS (EFIAPI *AllocatePages) (EFI_ALLOCATE_TYPE Type, EFI_MEMORY_TYPE MemoryType, UINTN Pages, EFI_PHYSICAL_ADDRESS* Memory);
    EFI_STATUS (EFIAPI *FreePages) (EFI_PHYSICAL_ADDRESS Memory, UINTN Pages);
    EFI_STATUS (EFIAPI *GetMemoryMap) (UINTN* MapSize, EFI_MEMORY_DESCRIPTOR* Map, UINTN* MapKey, UINTN* DescriptorSize, UINT32* DescriptorVersion);
    EFI_STATUS (EFIAPI *AllocatePool) (EFI_MEMORY_TYPE PoolType, UINTN Size, VOID** Buffer);
    EFI_STATUS (EFIAPI *FreePool) (VOID* Buffer);
    EFI_STATUS (EFIAPI *CreateEvent) (UINT32 Type, EFI_TPL NotifyTpl, EFI_EVENT_NOTIFY NotifyFunction, VOID* NotifyContext, EFI_EVENT* Event);
    EFI_STATUS (EFIAPI *SetTimer) (EFI_EVENT Event, EFI_TIMER_DELAY Type, UINT64 TriggerTime);
    EFI_STATUS (EFIAPI *WaitForEvent) (UINTN NumberOfEvents, EFI_EVENT* Event, UINTN* Index);
    EFI_STATUS (EFIAPI *SignalEvent) (EFI_EVENT Event);
    EFI_STATUS (EFIAPI *CloseEvent) (EFI_EVENT Event);
    EFI_STATUS (EFIAPI *CheckEvent) (EFI_EVENT Event);
    EFI_STATUS (EFIAPI *InstallProtocolInterface) (EFI_HANDLE* Handle, EFI_GUID* Protocol, EFI_INTERFACE_TYPE Type, VOID* Interface);
    EFI_STATUS (EFIAPI *ReinstallProtocolInterface) (EFI_HANDLE Handle, EFI_GUID* Protocol, VOID* Old, VOID* New);
    EFI_STATUS (EFIAPI *UninstallProtocolInterface) (EFI_HANDLE Handle, EFI_GUID* Protocol, VOID* Interface);
    EFI_STATUS (EFIAPI *HandleProtocol) (EFI_HANDLE Handle, EFI_GUID* Protocol, VOID** Interface);
    VOID*      Reserved;
    EFI_STATUS (EFIAPI *RegisterProtocolNotify) (EFI_GUID* Protocol, EFI_EVENT Event, VOID** Registration);
    EFI_STATUS (EFIAPI *LocateHandle) (EFI_LOCATE_SEARCH_TYPE SearchType, EFI_GUID* Protocol, VOID* SearchKey, UINTN* BufferSize, EFI_HANDLE* Buffer);
    EFI_STATUS (EFIAPI *LocateDevicePath) (EFI_GUID* Protocol, EFI_DEVICE_PATH_PROTOCOL** DevicePath, EFI_HANDLE* Device);
    EFI_STATUS (EFIAPI *InstallConfigurationTable) (EFI_GUID* Guid, VOID* Table);
    EFI_STATUS (EFIAPI *LoadImage) (BOOLEAN BootPolicy, EFI_HANDLE ParentImageHandle, EFI_DEVICE_PATH_PROTOCOL* DevicePath, VOID* SourceBuffer, UINTN SourceSize, EFI_HANDLE* ImageHandle);
    EFI_STATUS (EFIAPI *StartImage) (EFI_HANDLE ImageHandle, UINTN* ExitDataSize, CHAR16** ExitData);
    EFI_STATUS (EFIAPI *Exit) (EFI_HANDLE ImageHandle, EFI_STATUS ExitStatus, UINTN ExitDataSize, CHAR16* ExitData);
    EFI_STATUS (EFIAPI *UnloadImage) (EFI_HANDLE ImageHandle);
    EFI_STATUS (EFIAPI *ExitBootServices) (EFI_HANDLE ImageHandle, UINTN MapKey);
    EFI_STATUS (EFIAPI *GetNextMonotonicCount) (UINT64* Count);
    EFI_STATUS (EFIAPI *Stall) (UINTN Microseconds);
    EFI_STATUS (EFIAPI *SetWatchdogTimer) (UINTN Timeout, UINT64 WatchdogCode, UINTN DataSize, CHAR16* WatchdogData);
    EFI_STATUS (EFIAPI *ConnectController) (EFI_HANDLE ControllerHandle, EFI_HANDLE* DriverImageHandle, EFI_DEVICE_PATH_PROTOCOL* RemainingDevicePath, BOOLEAN Recursive);
    EFI_STATUS (EFIAPI *DisconnectController) (EFI_HANDLE ControllerHandle, EFI_HANDLE DriverImageHandle, EFI_HANDLE ChildHandle);
    EFI_STATUS (EFIAPI *OpenProtocol) (EFI_HANDLE Handle, EFI_GUID* Protocol, VOID** Interface, EFI_HANDLE AgentHandle, EFI_HANDLE ControllerHandle, UINT32 Attributes);
    EFI_STATUS (EFIAPI *CloseProtocol) (EFI_HANDLE Handle, EFI_GUID* Protocol, EFI_HANDLE AgentHandle, EFI_HANDLE ControllerHandle);
    EFI_STATUS (EFIAPI *OpenProtocolInformation) (EFI_HANDLE Handle, EFI_GUID* Protocol, EFI_OPEN_PROTOCOL_INFORMATION_ENTRY** EntryBuffer, UINTN* EntryCount);
    EFI_STATUS (EFIAPI *ProtocolsPerHandle) (EFI_HANDLE Handle, EFI_GUID*** ProtocolBuffer, UINTN* ProtocolBufferCount);
    EFI_STATUS (EFIAPI *LocateHandleBuffer) (EFI_LOCATE_SEARCH_TYPE SearchType, EFI_GUID* Protocol, VOID* SearchKey, UINTN* NoHandles, EFI_HANDLE** Buffer);
    EFI_STATUS (EFIAPI *LocateProtocol) (EFI_GUID* Protocol, VOID* Registration, VOID** Interface);
    EFI_STATUS (EFIAPI *InstallMultipleProtocolInterfaces) (EFI_HANDLE* Handle, ...);
    EFI_STATUS (EFIAPI *UninstallMultipleProtocolInterfaces) (EFI_HANDLE Handle, ...);
    EFI_STATUS (EFIAPI *CalculateCrc32) (VOID* Data, UINTN DataSize, UINT32* Crc32);
    VOID       (EFIAPI *CopyMem) (VOID* Destination, VOID* Source, UINTN Length);
    VOID       (EFIAPI *SetMem) (VOID* Buffer, UINTN Size, UINT8 Value);
    EFI_STATUS (EFIAPI *CreateEventEx) (UINT32 Type, EFI_TPL NotifyTpl, EFI_EVENT_NOTIFY NotifyFunction, CONST VOID* NotifyContext, CONST EFI_GUID* EventGroup, EFI_EVENT* Event);
} EFI_BOOT_SERVICES;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    EFI_STATUS (EFIAPI *GetTime) (EFI_TIME* Time, VOID* Capabilities);
    EFI_STATUS (EFIAPI *SetTime) (EFI_TIME* Time);
    VOID* GetWakeupTime;
    VOID* SetWakeupTime;
    VOID* SetVirtualAddressMap;
    VOID* ConvertPointer;
    EFI_STATUS (EFIAPI *GetVariable) (CHAR16* Name, EFI_GUID* Vendor, UINT32* Attributes, UINTN* DataSize, VOID* Data);
    VOID* GetNextVariableName;
    EFI_STATUS (EFIAPI *SetVariable) (CHAR16* Name, EFI_GUID* Vendor, UINT32 Attributes, UINTN DataSize, VOID* Data);
    VOID* GetNextHighMonotonicCount;
    VOID  (EFIAPI *ResetSystem) (EFI_RESET_TYPE ResetType, EFI_STATUS ResetStatus, UINTN DataSize, VOID* ResetData);
    VOID* UpdateCapsule;
    VOID* QueryCapsuleCapabilities;
    VOID* QueryVariableInfo;
} EFI_RUNTIME_SERVICES;

// --- console ------------------------------------------------------------------
typedef struct {
    UINT16 ScanCode;
    CHAR16 UnicodeChar;
} EFI_INPUT_KEY;

#define SCAN_NULL       0x00
#define SCAN_UP         0x01
#define SCAN_DOWN       0x02
#define SCAN_RIGHT      0x03
#define SCAN_LEFT       0x04
#define SCAN_HOME       0x05
#define SCAN_END        0x06
#define SCAN_INSERT     0x07
#define SCAN_DELETE     0x08
#define SCAN_PAGE_UP    0x09
#define SCAN_PAGE_DOWN  0x0A
#define SCAN_F1         0x0B
#define SCAN_F2         0x0C
#define SCAN_F3         0x0D
#define SCAN_F4         0x0E
#define SCAN_F5         0x0F
#define SCAN_F6         0x10
#define SCAN_F7         0x11
#define SCAN_F8         0x12
#define SCAN_F9         0x13
#define SCAN_F10        0x14
#define SCAN_F11        0x15
#define SCAN_F12        0x16
#define SCAN_ESC        0x17
#define CHAR_NULL             0x0000
#define CHAR_BACKSPACE        0x0008
#define CHAR_TAB              0x0009
#define CHAR_LINEFEED         0x000A
#define CHAR_CARRIAGE_RETURN  0x000D

typedef struct EFI_SIMPLE_TEXT_INPUT_PROTOCOL EFI_SIMPLE_TEXT_INPUT_PROTOCOL;
struct EFI_SIMPLE_TEXT_INPUT_PROTOCOL {
    EFI_STATUS (EFIAPI *Reset) (EFI_SIMPLE_TEXT_INPUT_PROTOCOL* This, BOOLEAN ExtendedVerification);
    EFI_STATUS (EFIAPI *ReadKeyStroke) (EFI_SIMPLE_TEXT_INPUT_PROTOCOL* This, EFI_INPUT_KEY* Key);
    EFI_EVENT  WaitForKey;
};

typedef struct {
    UINT32 KeyShiftState;
    UINT8  KeyToggleState;
} EFI_KEY_STATE;

typedef struct {
    EFI_INPUT_KEY Key;
    EFI_KEY_STATE KeyState;
} EFI_KEY_DATA;

typedef UINT8 EFI_KEY_TOGGLE_STATE;
#define EFI_SHIFT_STATE_VALID      0x80000000
#define EFI_RIGHT_SHIFT_PRESSED    0x00000001
#define EFI_LEFT_SHIFT_PRESSED     0x00000002
#define EFI_RIGHT_CONTROL_PRESSED  0x00000004
#define EFI_LEFT_CONTROL_PRESSED   0x00000008
#define EFI_RIGHT_ALT_PRESSED      0x00000010
#define EFI_LEFT_ALT_PRESSED       0x00000020
#define EFI_RIGHT_LOGO_PRESSED     0x00000040
#define EFI_LEFT_LOGO_PRESSED      0x00000080
#define EFI_MENU_KEY_PRESSED       0x00000100
#define EFI_SYS_REQ_PRESSED        0x00000200
#define EFI_TOGGLE_STATE_VALID     0x80
#define EFI_KEY_STATE_EXPOSED      0x40
#define EFI_SCROLL_LOCK_ACTIVE     0x01
#define EFI_NUM_LOCK_ACTIVE        0x02
#define EFI_CAPS_LOCK_ACTIVE       0x04

typedef struct EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL;
typedef EFI_STATUS (EFIAPI *EFI_KEY_NOTIFY_FUNCTION) (EFI_KEY_DATA* KeyData);
struct EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL {
    EFI_STATUS (EFIAPI *Reset) (EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL* This, BOOLEAN ExtendedVerification);
    EFI_STATUS (EFIAPI *ReadKeyStrokeEx) (EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL* This, EFI_KEY_DATA* KeyData);
    EFI_EVENT  WaitForKeyEx;
    EFI_STATUS (EFIAPI *SetState) (EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL* This, EFI_KEY_TOGGLE_STATE* KeyToggleState);
    EFI_STATUS (EFIAPI *RegisterKeyNotify) (EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL* This, EFI_KEY_DATA* KeyData, EFI_KEY_NOTIFY_FUNCTION Fn, VOID** NotifyHandle);
    EFI_STATUS (EFIAPI *UnregisterKeyNotify) (EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL* This, VOID* NotificationHandle);
};

typedef struct {
    INT32   MaxMode;
    INT32   Mode;
    INT32   Attribute;
    INT32   CursorColumn;
    INT32   CursorRow;
    BOOLEAN CursorVisible;
} EFI_SIMPLE_TEXT_OUTPUT_MODE;

typedef struct EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL;
struct EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL {
    EFI_STATUS (EFIAPI *Reset) (EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* This, BOOLEAN ExtendedVerification);
    EFI_STATUS (EFIAPI *OutputString) (EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* This, CONST CHAR16* String);
    EFI_STATUS (EFIAPI *TestString) (EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* This, CONST CHAR16* String);
    EFI_STATUS (EFIAPI *QueryMode) (EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* This, UINTN ModeNumber, UINTN* Columns, UINTN* Rows);
    EFI_STATUS (EFIAPI *SetMode) (EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* This, UINTN ModeNumber);
    EFI_STATUS (EFIAPI *SetAttribute) (EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* This, UINTN Attribute);
    EFI_STATUS (EFIAPI *ClearScreen) (EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* This);
    EFI_STATUS (EFIAPI *SetCursorPosition) (EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* This, UINTN Column, UINTN Row);
    EFI_STATUS (EFIAPI *EnableCursor) (EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* This, BOOLEAN Visible);
    EFI_SIMPLE_TEXT_OUTPUT_MODE* Mode;
};

#define EFI_BLACK       0x00
#define EFI_BLUE        0x01
#define EFI_GREEN       0x02
#define EFI_CYAN        0x03
#define EFI_RED         0x04
#define EFI_MAGENTA     0x05
#define EFI_BROWN       0x06
#define EFI_LIGHTGRAY   0x07
#define EFI_DARKGRAY    0x08
#define EFI_YELLOW      0x0E
#define EFI_WHITE       0x0F
#define EFI_TEXT_ATTR(fg, bg)  ((fg) | ((bg) << 4))

typedef struct {
    EFI_GUID VendorGuid;
    VOID*    VendorTable;
} EFI_CONFIGURATION_TABLE;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    CHAR16*                          FirmwareVendor;
    UINT32                           FirmwareRevision;
    EFI_HANDLE                       ConsoleInHandle;
    EFI_SIMPLE_TEXT_INPUT_PROTOCOL*  ConIn;
    EFI_HANDLE                       ConsoleOutHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* ConOut;
    EFI_HANDLE                       StandardErrorHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* StdErr;
    EFI_RUNTIME_SERVICES*            RuntimeServices;
    EFI_BOOT_SERVICES*               BootServices;
    UINTN                            NumberOfTableEntries;
    EFI_CONFIGURATION_TABLE*         ConfigurationTable;
} EFI_SYSTEM_TABLE;

// --- DXE services (PI volume 2) ------------------------------------------------
typedef enum {
    EfiGcdMemoryTypeNonExistent, EfiGcdMemoryTypeReserved, EfiGcdMemoryTypeSystemMemory,
    EfiGcdMemoryTypeMemoryMappedIo, EfiGcdMemoryTypePersistent, EfiGcdMemoryTypeMoreReliable,
    EfiGcdMemoryTypeUnaccepted, EfiGcdMemoryTypeMaximum
} EFI_GCD_MEMORY_TYPE;

typedef struct {
    EFI_PHYSICAL_ADDRESS BaseAddress;
    UINT64               Length;
    UINT64               Capabilities;
    UINT64               Attributes;
    EFI_GCD_MEMORY_TYPE  GcdMemoryType;
    EFI_HANDLE           ImageHandle;
    EFI_HANDLE           DeviceHandle;
} EFI_GCD_MEMORY_SPACE_DESCRIPTOR;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    VOID* AddMemorySpace;
    VOID* AllocateMemorySpace;
    VOID* FreeMemorySpace;
    VOID* RemoveMemorySpace;
    EFI_STATUS (EFIAPI *GetMemorySpaceDescriptor) (EFI_PHYSICAL_ADDRESS BaseAddress, EFI_GCD_MEMORY_SPACE_DESCRIPTOR* Descriptor);
    EFI_STATUS (EFIAPI *SetMemorySpaceAttributes) (EFI_PHYSICAL_ADDRESS BaseAddress, UINT64 Length, UINT64 Attributes);
    EFI_STATUS (EFIAPI *GetMemorySpaceMap) (UINTN* NumberOfDescriptors, EFI_GCD_MEMORY_SPACE_DESCRIPTOR** MemorySpaceMap);
    VOID* AddIoSpace;
    VOID* AllocateIoSpace;
    VOID* FreeIoSpace;
    VOID* RemoveIoSpace;
    VOID* GetIoSpaceDescriptor;
    VOID* GetIoSpaceMap;
    VOID* Dispatch;
    VOID* Schedule;
    VOID* Trust;
    VOID* ProcessFirmwareVolume;
    VOID* SetMemorySpaceCapabilities;
} EFI_DXE_SERVICES;
typedef EFI_DXE_SERVICES DXE_SERVICES;

// --- graphics -------------------------------------------------------------------
typedef struct {
    UINT32 RedMask, GreenMask, BlueMask, ReservedMask;
} EFI_PIXEL_BITMASK;

typedef enum {
    PixelRedGreenBlueReserved8BitPerColor, PixelBlueGreenRedReserved8BitPerColor,
    PixelBitMask, PixelBltOnly, PixelFormatMax
} EFI_GRAPHICS_PIXEL_FORMAT;

typedef struct {
    UINT32                    Version;
    UINT32                    HorizontalResolution;
    UINT32                    VerticalResolution;
    EFI_GRAPHICS_PIXEL_FORMAT PixelFormat;
    EFI_PIXEL_BITMASK         PixelInformation;
    UINT32                    PixelsPerScanLine;
} EFI_GRAPHICS_OUTPUT_MODE_INFORMATION;

typedef struct {
    UINT32                                MaxMode;
    UINT32                                Mode;
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION* Info;
    UINTN                                 SizeOfInfo;
    EFI_PHYSICAL_ADDRESS                  FrameBufferBase;
    UINTN                                 FrameBufferSize;
} EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE;

typedef struct {
    UINT8 Blue, Green, Red, Reserved;
} EFI_GRAPHICS_OUTPUT_BLT_PIXEL;

typedef enum {
    EfiBltVideoFill, EfiBltVideoToBltBuffer, EfiBltBufferToVideo, EfiBltVideoToVideo, EfiGraphicsOutputBltOperationMax
} EFI_GRAPHICS_OUTPUT_BLT_OPERATION;

typedef struct EFI_GRAPHICS_OUTPUT_PROTOCOL EFI_GRAPHICS_OUTPUT_PROTOCOL;
struct EFI_GRAPHICS_OUTPUT_PROTOCOL {
    EFI_STATUS (EFIAPI *QueryMode) (EFI_GRAPHICS_OUTPUT_PROTOCOL* This, UINT32 ModeNumber, UINTN* SizeOfInfo, EFI_GRAPHICS_OUTPUT_MODE_INFORMATION** Info);
    EFI_STATUS (EFIAPI *SetMode) (EFI_GRAPHICS_OUTPUT_PROTOCOL* This, UINT32 ModeNumber);
    EFI_STATUS (EFIAPI *Blt) (EFI_GRAPHICS_OUTPUT_PROTOCOL* This, EFI_GRAPHICS_OUTPUT_BLT_PIXEL* BltBuffer, EFI_GRAPHICS_OUTPUT_BLT_OPERATION BltOperation,
                              UINTN SourceX, UINTN SourceY, UINTN DestinationX, UINTN DestinationY, UINTN Width, UINTN Height, UINTN Delta);
    EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE* Mode;
};

typedef struct {
    UINT32 SizeOfEdid;
    UINT8* Edid;
} EFI_EDID_DISCOVERED_PROTOCOL, EFI_EDID_ACTIVE_PROTOCOL;

// --- pointers -------------------------------------------------------------------
typedef struct {
    INT32   RelativeMovementX, RelativeMovementY, RelativeMovementZ;
    BOOLEAN LeftButton, RightButton;
} EFI_SIMPLE_POINTER_STATE;

typedef struct {
    UINT64  ResolutionX, ResolutionY, ResolutionZ;
    BOOLEAN LeftButton, RightButton;
} EFI_SIMPLE_POINTER_MODE;

typedef struct EFI_SIMPLE_POINTER_PROTOCOL EFI_SIMPLE_POINTER_PROTOCOL;
struct EFI_SIMPLE_POINTER_PROTOCOL {
    EFI_STATUS (EFIAPI *Reset) (EFI_SIMPLE_POINTER_PROTOCOL* This, BOOLEAN ExtendedVerification);
    EFI_STATUS (EFIAPI *GetState) (EFI_SIMPLE_POINTER_PROTOCOL* This, EFI_SIMPLE_POINTER_STATE* State);
    EFI_EVENT  WaitForInput;
    EFI_SIMPLE_POINTER_MODE* Mode;
};

typedef struct {
    UINT64 AbsoluteMinX, AbsoluteMinY, AbsoluteMinZ;
    UINT64 AbsoluteMaxX, AbsoluteMaxY, AbsoluteMaxZ;
    UINT32 Attributes;
} EFI_ABSOLUTE_POINTER_MODE;

typedef struct {
    UINT64 CurrentX, CurrentY, CurrentZ;
    UINT32 ActiveButtons;
} EFI_ABSOLUTE_POINTER_STATE;

#define EFI_ABSP_TouchActive  0x00000001
#define EFI_ABS_AltActive     0x00000002

typedef struct EFI_ABSOLUTE_POINTER_PROTOCOL EFI_ABSOLUTE_POINTER_PROTOCOL;
struct EFI_ABSOLUTE_POINTER_PROTOCOL {
    EFI_STATUS (EFIAPI *Reset) (EFI_ABSOLUTE_POINTER_PROTOCOL* This, BOOLEAN ExtendedVerification);
    EFI_STATUS (EFIAPI *GetState) (EFI_ABSOLUTE_POINTER_PROTOCOL* This, EFI_ABSOLUTE_POINTER_STATE* State);
    EFI_EVENT  WaitForInput;
    EFI_ABSOLUTE_POINTER_MODE* Mode;
};

// --- images and files -----------------------------------------------------------
typedef struct {
    UINT32                    Revision;
    EFI_HANDLE                ParentHandle;
    EFI_SYSTEM_TABLE*         SystemTable;
    EFI_HANDLE                DeviceHandle;
    EFI_DEVICE_PATH_PROTOCOL* FilePath;
    VOID*                     Reserved;
    UINT32                    LoadOptionsSize;
    VOID*                     LoadOptions;
    VOID*                     ImageBase;
    UINT64                    ImageSize;
    EFI_MEMORY_TYPE           ImageCodeType;
    EFI_MEMORY_TYPE           ImageDataType;
    EFI_STATUS (EFIAPI *Unload) (EFI_HANDLE ImageHandle);
} EFI_LOADED_IMAGE_PROTOCOL;

#define EFI_FILE_MODE_READ    0x0000000000000001ull
#define EFI_FILE_MODE_WRITE   0x0000000000000002ull
#define EFI_FILE_MODE_CREATE  0x8000000000000000ull
#define EFI_FILE_READ_ONLY    0x01ull
#define EFI_FILE_HIDDEN       0x02ull
#define EFI_FILE_SYSTEM       0x04ull
#define EFI_FILE_RESERVED     0x08ull
#define EFI_FILE_DIRECTORY    0x10ull
#define EFI_FILE_ARCHIVE      0x20ull

typedef struct EFI_FILE_PROTOCOL EFI_FILE_PROTOCOL;
typedef EFI_FILE_PROTOCOL* EFI_FILE_HANDLE;
struct EFI_FILE_PROTOCOL {
    UINT64 Revision;
    EFI_STATUS (EFIAPI *Open) (EFI_FILE_PROTOCOL* This, EFI_FILE_PROTOCOL** NewHandle, CHAR16* FileName, UINT64 OpenMode, UINT64 Attributes);
    EFI_STATUS (EFIAPI *Close) (EFI_FILE_PROTOCOL* This);
    EFI_STATUS (EFIAPI *Delete) (EFI_FILE_PROTOCOL* This);
    EFI_STATUS (EFIAPI *Read) (EFI_FILE_PROTOCOL* This, UINTN* BufferSize, VOID* Buffer);
    EFI_STATUS (EFIAPI *Write) (EFI_FILE_PROTOCOL* This, UINTN* BufferSize, VOID* Buffer);
    EFI_STATUS (EFIAPI *GetPosition) (EFI_FILE_PROTOCOL* This, UINT64* Position);
    EFI_STATUS (EFIAPI *SetPosition) (EFI_FILE_PROTOCOL* This, UINT64 Position);
    EFI_STATUS (EFIAPI *GetInfo) (EFI_FILE_PROTOCOL* This, EFI_GUID* InformationType, UINTN* BufferSize, VOID* Buffer);
    EFI_STATUS (EFIAPI *SetInfo) (EFI_FILE_PROTOCOL* This, EFI_GUID* InformationType, UINTN BufferSize, VOID* Buffer);
    EFI_STATUS (EFIAPI *Flush) (EFI_FILE_PROTOCOL* This);
    VOID* OpenEx;
    VOID* ReadEx;
    VOID* WriteEx;
    VOID* FlushEx;
};

typedef struct {
    UINT64   Size;
    UINT64   FileSize;
    UINT64   PhysicalSize;
    EFI_TIME CreateTime;
    EFI_TIME LastAccessTime;
    EFI_TIME ModificationTime;
    UINT64   Attribute;
    CHAR16   FileName[];
} EFI_FILE_INFO;
#define SIZE_OF_EFI_FILE_INFO  OFFSET_OF (EFI_FILE_INFO, FileName)

typedef struct EFI_SIMPLE_FILE_SYSTEM_PROTOCOL EFI_SIMPLE_FILE_SYSTEM_PROTOCOL;
struct EFI_SIMPLE_FILE_SYSTEM_PROTOCOL {
    UINT64 Revision;
    EFI_STATUS (EFIAPI *OpenVolume) (EFI_SIMPLE_FILE_SYSTEM_PROTOCOL* This, EFI_FILE_PROTOCOL** Root);
};

// Device path types used to build and walk paths.
#define HARDWARE_DEVICE_PATH       0x01
#define ACPI_DEVICE_PATH           0x02
#define MESSAGING_DEVICE_PATH      0x03
#define MEDIA_DEVICE_PATH          0x04
#define BBS_DEVICE_PATH            0x05
#define END_DEVICE_PATH_TYPE       0x7F
#define END_ENTIRE_DEVICE_PATH_SUBTYPE    0xFF
#define END_INSTANCE_DEVICE_PATH_SUBTYPE  0x01
#define MEDIA_FILEPATH_DP          0x04
#define MSG_USB_DP                 0x05
#define MSG_USB_CLASS_DP           0x0F
#define ACPI_DP                    0x01

typedef struct {
    EFI_DEVICE_PATH_PROTOCOL Header;
    CHAR16                   PathName[];
} FILEPATH_DEVICE_PATH;

typedef struct {
    EFI_DEVICE_PATH_PROTOCOL Header;
    UINT32                   HID;
    UINT32                   UID;
} ACPI_HID_DEVICE_PATH;

#define PNP_EISA_ID_CONST      0x41d0
#define EISA_ID(name, num)     ((UINT32)((name) | (num) << 16))
#define EISA_PNP_ID(id)        EISA_ID (PNP_EISA_ID_CONST, (id))
#define EISA_ID_TO_NUM(id)     ((id) >> 16)

typedef struct EFI_DEVICE_PATH_TO_TEXT_PROTOCOL {
    CHAR16* (EFIAPI *ConvertDeviceNodeToText) (CONST EFI_DEVICE_PATH_PROTOCOL* DeviceNode, BOOLEAN DisplayOnly, BOOLEAN AllowShortcuts);
    CHAR16* (EFIAPI *ConvertDevicePathToText) (CONST EFI_DEVICE_PATH_PROTOCOL* DevicePath, BOOLEAN DisplayOnly, BOOLEAN AllowShortcuts);
} EFI_DEVICE_PATH_TO_TEXT_PROTOCOL;

// --- shell -----------------------------------------------------------------------
typedef struct {
    CHAR16**   Argv;
    UINTN      Argc;
    EFI_HANDLE StdIn;
    EFI_HANDLE StdOut;
    EFI_HANDLE StdErr;
} EFI_SHELL_PARAMETERS_PROTOCOL;

// Only the members W4.efi calls are typed; the order is the UEFI Shell 2.2 one.
typedef struct {
    VOID* Execute;
    VOID* GetEnv;
    VOID* SetEnv;
    VOID* GetAlias;
    VOID* SetAlias;
    VOID* GetHelpText;
    CONST EFI_DEVICE_PATH_PROTOCOL* (EFIAPI *GetDevicePathFromMap) (CONST CHAR16* Mapping);
    VOID* GetMapFromDevicePath;
    VOID* GetDevicePathFromFilePath;
    VOID* GetFilePathFromDevicePath;
    VOID* SetMap;
    CONST CHAR16* (EFIAPI *GetCurDir) (CONST CHAR16* FileSystemMapping);
} EFI_SHELL_PROTOCOL;

// --- USB ---------------------------------------------------------------------------
#pragma pack(push, 1)
typedef struct {
    UINT8  RequestType;
    UINT8  Request;
    UINT16 Value;
    UINT16 Index;
    UINT16 Length;
} EFI_USB_DEVICE_REQUEST;

typedef struct {
    UINT8  Length;
    UINT8  DescriptorType;
    UINT16 BcdUSB;
    UINT8  DeviceClass;
    UINT8  DeviceSubClass;
    UINT8  DeviceProtocol;
    UINT8  MaxPacketSize0;
    UINT16 IdVendor;
    UINT16 IdProduct;
    UINT16 BcdDevice;
    UINT8  StrManufacturer;
    UINT8  StrProduct;
    UINT8  StrSerialNumber;
    UINT8  NumConfigurations;
} EFI_USB_DEVICE_DESCRIPTOR;

typedef struct {
    UINT8  Length;
    UINT8  DescriptorType;
    UINT16 TotalLength;
    UINT8  NumInterfaces;
    UINT8  ConfigurationValue;
    UINT8  Configuration;
    UINT8  Attributes;
    UINT8  MaxPower;
} EFI_USB_CONFIG_DESCRIPTOR;

typedef struct {
    UINT8 Length;
    UINT8 DescriptorType;
    UINT8 InterfaceNumber;
    UINT8 AlternateSetting;
    UINT8 NumEndpoints;
    UINT8 InterfaceClass;
    UINT8 InterfaceSubClass;
    UINT8 InterfaceProtocol;
    UINT8 Interface;
} EFI_USB_INTERFACE_DESCRIPTOR;

typedef struct {
    UINT8  Length;
    UINT8  DescriptorType;
    UINT8  EndpointAddress;
    UINT8  Attributes;
    UINT16 MaxPacketSize;
    UINT8  Interval;
} EFI_USB_ENDPOINT_DESCRIPTOR;
#pragma pack(pop)

typedef enum { EfiUsbDataIn, EfiUsbDataOut, EfiUsbNoData } EFI_USB_DATA_DIRECTION;

#define EFI_USB_NOERROR        0x0000
#define EFI_USB_ERR_NOTEXECUTE 0x0001
#define EFI_USB_ERR_STALL      0x0002
#define EFI_USB_ERR_BUFFER     0x0004
#define EFI_USB_ERR_BABBLE     0x0008
#define EFI_USB_ERR_NAK        0x0010
#define EFI_USB_ERR_CRC        0x0020
#define EFI_USB_ERR_TIMEOUT    0x0040
#define EFI_USB_ERR_BITSTUFF   0x0080
#define EFI_USB_ERR_SYSTEM     0x0100

typedef EFI_STATUS (EFIAPI *EFI_ASYNC_USB_TRANSFER_CALLBACK) (VOID* Data, UINTN DataLength, VOID* Context, UINT32 Status);

typedef struct EFI_USB_IO_PROTOCOL EFI_USB_IO_PROTOCOL;
struct EFI_USB_IO_PROTOCOL {
    EFI_STATUS (EFIAPI *UsbControlTransfer) (EFI_USB_IO_PROTOCOL* This, EFI_USB_DEVICE_REQUEST* Request, EFI_USB_DATA_DIRECTION Direction,
                                             UINT32 Timeout, VOID* Data, UINTN DataLength, UINT32* Status);
    EFI_STATUS (EFIAPI *UsbBulkTransfer) (EFI_USB_IO_PROTOCOL* This, UINT8 DeviceEndpoint, VOID* Data, UINTN* DataLength, UINTN Timeout, UINT32* Status);
    EFI_STATUS (EFIAPI *UsbAsyncInterruptTransfer) (EFI_USB_IO_PROTOCOL* This, UINT8 DeviceEndpoint, BOOLEAN IsNewTransfer, UINTN PollingInterval,
                                                    UINTN DataLength, EFI_ASYNC_USB_TRANSFER_CALLBACK InterruptCallBack, VOID* Context);
    EFI_STATUS (EFIAPI *UsbSyncInterruptTransfer) (EFI_USB_IO_PROTOCOL* This, UINT8 DeviceEndpoint, VOID* Data, UINTN* DataLength, UINTN Timeout, UINT32* Status);
    VOID* UsbIsochronousTransfer;
    VOID* UsbAsyncIsochronousTransfer;
    EFI_STATUS (EFIAPI *UsbGetDeviceDescriptor) (EFI_USB_IO_PROTOCOL* This, EFI_USB_DEVICE_DESCRIPTOR* Descriptor);
    EFI_STATUS (EFIAPI *UsbGetConfigDescriptor) (EFI_USB_IO_PROTOCOL* This, EFI_USB_CONFIG_DESCRIPTOR* Descriptor);
    EFI_STATUS (EFIAPI *UsbGetInterfaceDescriptor) (EFI_USB_IO_PROTOCOL* This, EFI_USB_INTERFACE_DESCRIPTOR* Descriptor);
    EFI_STATUS (EFIAPI *UsbGetEndpointDescriptor) (EFI_USB_IO_PROTOCOL* This, UINT8 EndpointIndex, EFI_USB_ENDPOINT_DESCRIPTOR* Descriptor);
    EFI_STATUS (EFIAPI *UsbGetStringDescriptor) (EFI_USB_IO_PROTOCOL* This, UINT16 LangID, UINT8 StringID, CHAR16** String);
    EFI_STATUS (EFIAPI *UsbGetSupportedLanguages) (EFI_USB_IO_PROTOCOL* This, UINT16** LangIDTable, UINT16* TableSize);
    EFI_STATUS (EFIAPI *UsbPortReset) (EFI_USB_IO_PROTOCOL* This);
};

// --- timers, processors, driver names ---------------------------------------------
typedef struct {
    UINT64 Frequency;
    UINT64 EndValue;
} EFI_TIMESTAMP_PROPERTIES;

typedef struct {
    UINT64     (EFIAPI *GetTimestamp) (VOID);
    EFI_STATUS (EFIAPI *GetProperties) (EFI_TIMESTAMP_PROPERTIES* Properties);
} EFI_TIMESTAMP_PROTOCOL;

typedef struct EFI_TIMER_ARCH_PROTOCOL EFI_TIMER_ARCH_PROTOCOL;
struct EFI_TIMER_ARCH_PROTOCOL {
    VOID* RegisterHandler;
    EFI_STATUS (EFIAPI *SetTimerPeriod) (EFI_TIMER_ARCH_PROTOCOL* This, UINT64 TimerPeriod);
    EFI_STATUS (EFIAPI *GetTimerPeriod) (EFI_TIMER_ARCH_PROTOCOL* This, UINT64* TimerPeriod);
    VOID* GenerateSoftInterrupt;
};

typedef struct {
    UINT32 Package;
    UINT32 Core;
    UINT32 Thread;
} EFI_CPU_PHYSICAL_LOCATION;

typedef struct {
    UINT64                    ProcessorId;
    UINT32                    StatusFlag;
    EFI_CPU_PHYSICAL_LOCATION Location;
    UINT32                    ExtendedInformation[6];   // PI 1.7: package/module/tile/die/core/thread
    UINT32                    Spare[16];                 // room for later additions written by firmware
} EFI_PROCESSOR_INFORMATION;

#define PROCESSOR_AS_BSP_BIT         0x00000001
#define PROCESSOR_ENABLED_BIT        0x00000002
#define PROCESSOR_HEALTH_STATUS_BIT  0x00000004

typedef VOID (EFIAPI *EFI_AP_PROCEDURE) (VOID* ProcedureArgument);

typedef struct EFI_MP_SERVICES_PROTOCOL EFI_MP_SERVICES_PROTOCOL;
struct EFI_MP_SERVICES_PROTOCOL {
    EFI_STATUS (EFIAPI *GetNumberOfProcessors) (EFI_MP_SERVICES_PROTOCOL* This, UINTN* NumberOfProcessors, UINTN* NumberOfEnabledProcessors);
    EFI_STATUS (EFIAPI *GetProcessorInfo) (EFI_MP_SERVICES_PROTOCOL* This, UINTN ProcessorNumber, EFI_PROCESSOR_INFORMATION* ProcessorInfoBuffer);
    EFI_STATUS (EFIAPI *StartupAllAPs) (EFI_MP_SERVICES_PROTOCOL* This, EFI_AP_PROCEDURE Procedure, BOOLEAN SingleThread, EFI_EVENT WaitEvent,
                                        UINTN TimeoutInMicroSeconds, VOID* ProcedureArgument, UINTN** FailedCpuList);
    EFI_STATUS (EFIAPI *StartupThisAP) (EFI_MP_SERVICES_PROTOCOL* This, EFI_AP_PROCEDURE Procedure, UINTN ProcessorNumber, EFI_EVENT WaitEvent,
                                        UINTN TimeoutInMicroseconds, VOID* ProcedureArgument, BOOLEAN* Finished);
    VOID* SwitchBSP;
    VOID* EnableDisableAP;
    EFI_STATUS (EFIAPI *WhoAmI) (EFI_MP_SERVICES_PROTOCOL* This, UINTN* ProcessorNumber);
};

typedef struct EFI_COMPONENT_NAME2_PROTOCOL EFI_COMPONENT_NAME2_PROTOCOL;
struct EFI_COMPONENT_NAME2_PROTOCOL {
    EFI_STATUS (EFIAPI *GetDriverName) (EFI_COMPONENT_NAME2_PROTOCOL* This, CHAR8* Language, CHAR16** DriverName);
    EFI_STATUS (EFIAPI *GetControllerName) (EFI_COMPONENT_NAME2_PROTOCOL* This, EFI_HANDLE ControllerHandle, EFI_HANDLE ChildHandle,
                                            CHAR8* Language, CHAR16** ControllerName);
    CHAR8* SupportedLanguages;
};
typedef struct EFI_COMPONENT_NAME_PROTOCOL EFI_COMPONENT_NAME_PROTOCOL;
struct EFI_COMPONENT_NAME_PROTOCOL {
    EFI_STATUS (EFIAPI *GetDriverName) (EFI_COMPONENT_NAME_PROTOCOL* This, CHAR8* Language, CHAR16** DriverName);
    EFI_STATUS (EFIAPI *GetControllerName) (EFI_COMPONENT_NAME_PROTOCOL* This, EFI_HANDLE ControllerHandle, EFI_HANDLE ChildHandle,
                                            CHAR8* Language, CHAR16** ControllerName);
    CHAR8* SupportedLanguages;
};

// --- GUIDs (uefi/rt/guids.c) ---------------------------------------------------------
extern EFI_GUID gEfiAbsolutePointerProtocolGuid;
extern EFI_GUID gEfiComponentNameProtocolGuid;
extern EFI_GUID gEfiComponentName2ProtocolGuid;
extern EFI_GUID gEfiDevicePathProtocolGuid;
extern EFI_GUID gEfiDevicePathToTextProtocolGuid;
extern EFI_GUID gEfiDxeServicesTableGuid;
extern EFI_GUID gEfiEdidActiveProtocolGuid;
extern EFI_GUID gEfiEdidDiscoveredProtocolGuid;
extern EFI_GUID gEfiFileInfoGuid;
extern EFI_GUID gEfiGraphicsOutputProtocolGuid;
extern EFI_GUID gEfiLoadedImageProtocolGuid;
extern EFI_GUID gEfiMpServiceProtocolGuid;
extern EFI_GUID gEfiShellParametersProtocolGuid;
extern EFI_GUID gEfiShellProtocolGuid;
extern EFI_GUID gEfiSimpleFileSystemProtocolGuid;
extern EFI_GUID gEfiSimplePointerProtocolGuid;
extern EFI_GUID gEfiSimpleTextInProtocolGuid;
extern EFI_GUID gEfiSimpleTextInputExProtocolGuid;
extern EFI_GUID gEfiSimpleTextOutProtocolGuid;
extern EFI_GUID gEfiTimerArchProtocolGuid;
extern EFI_GUID gEfiTimestampProtocolGuid;
extern EFI_GUID gEfiUsbIoProtocolGuid;

#include "efilib.h"
