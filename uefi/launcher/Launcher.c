// SPDX-License-Identifier: ISC
// Launcher.efi: a small file browser for the volume it was started from.
// Installed as \EFI\BOOT\BOOTX64.EFI, it lists folders and .efi programs and
// runs the chosen one, optionally with a command line; when the program
// exits, the browser comes back.
//
//   Up/Down, PgUp/PgDn, Home/End   move
//   Enter                          open a folder, run a program
//   A                              run with arguments (prefilled from NAME.args next to NAME.efi)
//   Backspace, Esc                 parent folder
//
// The program gets "NAME.efi ARGUMENTS" as its LoadOptions, the way the UEFI
// Shell and boot entries pass a command line.
#include "efi.h"

#define PATH_CHARS  512
#define ARGS_CHARS  512

typedef enum { ItemParent, ItemDir, ItemEfi, ItemExit, ItemReboot, ItemPowerOff } ITEM_KIND;

typedef struct {
    ITEM_KIND kind;
    CHAR16*   name;
} ITEM;

static EFI_HANDLE         mVolume;
static EFI_FILE_PROTOCOL* mRoot;
static CHAR16             mCwd[PATH_CHARS] = L"\\";
static ITEM*              mItems;
static UINTN              mCount;
static UINTN              mCols = 80, mRows = 25;

#define ATTR_NORMAL  EFI_TEXT_ATTR(EFI_LIGHTGRAY, EFI_BLACK)
#define ATTR_BAR     EFI_TEXT_ATTR(EFI_BLACK, EFI_LIGHTGRAY)
#define ATTR_DIR     EFI_TEXT_ATTR(EFI_WHITE, EFI_BLACK)
#define ATTR_ERROR   EFI_TEXT_ATTR(EFI_YELLOW, EFI_BLACK)

// --- console ----------------------------------------------------------------

static VOID ConsoleSetup (VOID) {
    UINTN c, r;

    gST->ConOut->SetAttribute(gST->ConOut, ATTR_NORMAL);
    gST->ConOut->EnableCursor(gST->ConOut, FALSE);
    if (!EFI_ERROR(gST->ConOut->QueryMode(gST->ConOut, (UINTN)gST->ConOut->Mode->Mode, &c, &r)) && c >= 40 && r >= 10) {
        mCols = c;
        mRows = r;
    }
    gST->ConOut->ClearScreen(gST->ConOut);
}

// One screen row: Text, cut or padded to the width (but not into the last
// column, which would scroll the screen on some consoles).
static VOID Row (UINTN y, UINTN attr, CONST CHAR16* text) {
    CHAR16 line[256];
    UINTN  w = MIN(mCols - 1, ARRAY_SIZE(line) - 1), i;

    for (i = 0; i < w && text[i] != 0; i++) {
        line[i] = text[i] < L' ' ? L'?' : text[i];
    }
    for (; i < w; i++) {
        line[i] = L' ';
    }
    line[w] = 0;
    gST->ConOut->SetAttribute(gST->ConOut, attr);
    gST->ConOut->SetCursorPosition(gST->ConOut, 0, y);
    gST->ConOut->OutputString(gST->ConOut, line);
}

static EFI_INPUT_KEY WaitKey (VOID) {
    EFI_INPUT_KEY key;
    UINTN         index;

    for (;;) {
        gBS->WaitForEvent(1, &gST->ConIn->WaitForKey, &index);
        if (!EFI_ERROR(gST->ConIn->ReadKeyStroke(gST->ConIn, &key))) {
            return key;
        }
    }
}

static VOID Message (CONST CHAR16* title, CONST CHAR16* text) {
    Row(mRows - 3, ATTR_ERROR, title);
    Row(mRows - 2, ATTR_ERROR, text);
    Row(mRows - 1, ATTR_BAR, L" Press any key");
    WaitKey();
}

// --- folder listing ---------------------------------------------------------

static CHAR16 Lower (CHAR16 c) {
    return c >= L'A' && c <= L'Z' ? c + 32 : c;
}

static INTN CompareNames (CONST CHAR16* a, CONST CHAR16* b) {
    while (*a != 0 && Lower(*a) == Lower(*b)) {
        a++;
        b++;
    }
    return (INTN)Lower(*a) - (INTN)Lower(*b);
}

static BOOLEAN EndsWithEfi (CONST CHAR16* name) {
    UINTN n = StrLen(name);
    return n > 4 && name[n - 4] == L'.' && Lower(name[n - 3]) == L'e' && Lower(name[n - 2]) == L'f' && Lower(name[n - 1]) == L'i';
}

static VOID FreeItems (VOID) {
    for (UINTN i = 0; i < mCount; i++) {
        if (mItems[i].kind == ItemDir || mItems[i].kind == ItemEfi) {
            FreePool(mItems[i].name);
        }
    }
    if (mItems != NULL) {
        FreePool(mItems);
    }
    mItems = NULL;
    mCount = 0;
}

static VOID AddItem (UINTN* capacity, ITEM_KIND kind, CHAR16* name) {
    if (mCount == *capacity) {
        UINTN more = *capacity * 2 + 16;
        mItems = ReallocatePool(*capacity * sizeof(ITEM), more * sizeof(ITEM), mItems);
        *capacity = mItems != NULL ? more : 0;
        if (mItems == NULL) {
            mCount = 0;
            return;
        }
    }
    mItems[mCount].kind = kind;
    mItems[mCount].name = name;
    mCount++;
}

// Folders first, then programs, each by name; then the fixed entries.
static EFI_STATUS LoadFolder (VOID) {
    EFI_FILE_PROTOCOL* dir;
    EFI_STATUS         status;
    UINTN              capacity = 0, size, first, i, j;
    UINTN              infoSize = SIZE_OF_EFI_FILE_INFO + PATH_CHARS * sizeof(CHAR16);
    EFI_FILE_INFO*     info;

    FreeItems();
    if (StrCmp(mCwd, L"\\") != 0) {
        AddItem(&capacity, ItemParent, L"..");
    }
    first = mCount;

    status = mRoot->Open(mRoot, &dir, mCwd, EFI_FILE_MODE_READ, 0);
    info = AllocatePool(infoSize);
    if (!EFI_ERROR(status) && info != NULL) {
        for (;;) {
            size = infoSize;
            if (EFI_ERROR(dir->Read(dir, &size, info)) || size == 0) {
                break;
            }
            if (StrCmp(info->FileName, L".") == 0 || StrCmp(info->FileName, L"..") == 0) {
                continue;
            }
            if (info->Attribute & EFI_FILE_DIRECTORY) {
                AddItem(&capacity, ItemDir, AllocateCopyPool(StrSize(info->FileName), info->FileName));
            } else if (EndsWithEfi(info->FileName)) {
                AddItem(&capacity, ItemEfi, AllocateCopyPool(StrSize(info->FileName), info->FileName));
            }
        }
        dir->Close(dir);
    }
    if (info != NULL) {
        FreePool(info);
    }

    for (i = first + 1; i < mCount; i++) {          // insertion sort
        ITEM item = mItems[i];
        for (j = i; j > first && (mItems[j - 1].kind > item.kind ||
                                  (mItems[j - 1].kind == item.kind && CompareNames(mItems[j - 1].name, item.name) > 0)); j--) {
            mItems[j] = mItems[j - 1];
        }
        mItems[j] = item;
    }

    AddItem(&capacity, ItemExit, L"[Exit to firmware]");
    AddItem(&capacity, ItemReboot, L"[Reboot]");
    AddItem(&capacity, ItemPowerOff, L"[Power off]");
    return status;
}

// --- running a program ------------------------------------------------------

static VOID JoinPath (CHAR16* out, CONST CHAR16* name) {
    StrCpyS(out, PATH_CHARS, mCwd);
    if (out[StrLen(out) - 1] != L'\\') {
        StrCatS(out, PATH_CHARS, L"\\");
    }
    StrCatS(out, PATH_CHARS, name);
}

// NAME.args next to NAME.efi: its first line, if any.
static VOID ReadArgsFile (CONST CHAR16* efiName, CHAR16* args) {
    CHAR16             path[PATH_CHARS];
    EFI_FILE_PROTOCOL* f;
    CHAR8              text[ARGS_CHARS];
    UINTN              size = sizeof(text) - 1, i;

    args[0] = 0;
    JoinPath(path, efiName);
    path[StrLen(path) - 4] = 0;                     // drop ".efi"
    StrCatS(path, PATH_CHARS, L".args");
    if (EFI_ERROR(mRoot->Open(mRoot, &f, path, EFI_FILE_MODE_READ, 0))) {
        return;
    }
    if (EFI_ERROR(f->Read(f, &size, text))) {
        size = 0;
    }
    f->Close(f);
    for (i = 0; i < size && text[i] != '\r' && text[i] != '\n' && text[i] != 0; i++) {
        args[i] = (CHAR16)(UINT8)text[i];
    }
    args[i] = 0;
}

// A one-line editor at the bottom of the screen. FALSE when cancelled with Esc.
static BOOLEAN EditArgs (CONST CHAR16* name, CHAR16* args) {
    CHAR16 prompt[96];
    UINTN  len = StrLen(args), cur = len, x0, width, scroll = 0;

    UnicodeSPrint(prompt, sizeof(prompt), L"%s ", name);
    x0 = MIN(StrLen(prompt), mCols / 2);
    width = mCols - 1 - x0;
    Row(mRows - 1, ATTR_BAR, L" Enter: run   Esc: cancel   Left/Right/Home/End: move   Backspace/Del: erase");
    gST->ConOut->EnableCursor(gST->ConOut, TRUE);
    for (;;) {
        CHAR16        shown[256];
        UINTN         i;
        EFI_INPUT_KEY key;

        if (cur < scroll) {
            scroll = cur;
        } else if (cur >= scroll + width) {
            scroll = cur - width + 1;
        }
        for (i = 0; i < width && i < ARRAY_SIZE(shown) - 1 && scroll + i < len; i++) {
            shown[i] = args[scroll + i];
        }
        shown[i] = 0;
        Row(mRows - 2, ATTR_NORMAL, L"");
        gST->ConOut->SetAttribute(gST->ConOut, ATTR_DIR);
        gST->ConOut->SetCursorPosition(gST->ConOut, 0, mRows - 2);
        prompt[x0] = 0;
        gST->ConOut->OutputString(gST->ConOut, prompt);
        gST->ConOut->SetAttribute(gST->ConOut, ATTR_NORMAL);
        gST->ConOut->OutputString(gST->ConOut, shown);
        gST->ConOut->SetCursorPosition(gST->ConOut, x0 + cur - scroll, mRows - 2);

        key = WaitKey();
        if (key.UnicodeChar == CHAR_CARRIAGE_RETURN) {
            break;
        } else if (key.ScanCode == SCAN_ESC) {
            gST->ConOut->EnableCursor(gST->ConOut, FALSE);
            return FALSE;
        } else if (key.ScanCode == SCAN_LEFT && cur > 0) {
            cur--;
        } else if (key.ScanCode == SCAN_RIGHT && cur < len) {
            cur++;
        } else if (key.ScanCode == SCAN_HOME) {
            cur = 0;
        } else if (key.ScanCode == SCAN_END) {
            cur = len;
        } else if (key.UnicodeChar == CHAR_BACKSPACE && cur > 0) {
            CopyMem(args + cur - 1, args + cur, (len - cur + 1) * sizeof(CHAR16));
            cur--;
            len--;
        } else if (key.ScanCode == SCAN_DELETE && cur < len) {
            CopyMem(args + cur, args + cur + 1, (len - cur) * sizeof(CHAR16));
            len--;
        } else if (key.UnicodeChar >= L' ' && len + 1 < ARGS_CHARS) {
            CopyMem(args + cur + 1, args + cur, (len - cur + 1) * sizeof(CHAR16));
            args[cur++] = key.UnicodeChar;
            len++;
        }
    }
    gST->ConOut->EnableCursor(gST->ConOut, FALSE);
    return TRUE;
}

static VOID Run (CONST CHAR16* name, CONST CHAR16* args) {
    CHAR16                     path[PATH_CHARS], text[PATH_CHARS + 64];
    CHAR16*                    options;
    UINTN                      optionsSize;
    EFI_DEVICE_PATH_PROTOCOL*  dp;
    EFI_HANDLE                 child = NULL;
    EFI_LOADED_IMAGE_PROTOCOL* image;
    EFI_STATUS                 status;

    JoinPath(path, name);
    dp = FileDevicePath(mVolume, path);
    if (dp == NULL) {
        Message(L"Out of memory", path);
        return;
    }
    status = gBS->LoadImage(FALSE, gImageHandle, dp, NULL, 0, &child);
    FreePool(dp);
    if (EFI_ERROR(status)) {
        UnicodeSPrint(text, sizeof(text), L"%s: %r", path, status);
        Message(L"Cannot load the program", text);
        return;
    }

    optionsSize = (StrLen(name) + 1 + StrLen(args) + 1) * sizeof(CHAR16);
    options = AllocatePool(optionsSize);
    if (options != NULL && !EFI_ERROR(gBS->HandleProtocol(child, &gEfiLoadedImageProtocolGuid, (VOID**)&image))) {
        UnicodeSPrint(options, optionsSize, args[0] != 0 ? L"%s %s" : L"%s", name, args);
        image->LoadOptions = options;
        image->LoadOptionsSize = (UINT32)(StrLen(options) + 1) * sizeof(CHAR16);
    }

    gST->ConOut->SetAttribute(gST->ConOut, ATTR_NORMAL);
    gST->ConOut->ClearScreen(gST->ConOut);
    gST->ConOut->EnableCursor(gST->ConOut, TRUE);
    status = gBS->StartImage(child, NULL, NULL);    // unloads the image when it returns
    if (options != NULL) {
        FreePool(options);
    }

    gST->ConIn->Reset(gST->ConIn, FALSE);
    gBS->SetWatchdogTimer(0, 0, 0, NULL);
    ConsoleSetup();
    if (EFI_ERROR(status)) {
        UnicodeSPrint(text, sizeof(text), L"%s ended with %r", name, status);
        Message(L"The program reported an error", text);
    }
}

// --- the browser ------------------------------------------------------------

static VOID Draw (UINTN sel, UINTN top, UINTN listRows) {
    CHAR16 line[PATH_CHARS + 32];

    UnicodeSPrint(line, sizeof(line), L" w4native launcher   %s", mCwd);
    Row(0, ATTR_BAR, line);
    for (UINTN r = 0; r < listRows; r++) {
        UINTN i = top + r;
        if (i >= mCount) {
            Row(2 + r, ATTR_NORMAL, L"");
            continue;
        }
        UnicodeSPrint(line, sizeof(line), mItems[i].kind == ItemDir || mItems[i].kind == ItemParent ? L"  %s\\" : L"  %s",
                      mItems[i].name);
        Row(2 + r, i == sel ? ATTR_BAR : mItems[i].kind == ItemDir || mItems[i].kind == ItemParent ? ATTR_DIR : ATTR_NORMAL, line);
    }
    Row(mRows - 2, ATTR_NORMAL, L"");
    Row(mRows - 1, ATTR_BAR, L" Enter: open/run   A: run with arguments   Backspace: parent folder");
}

static VOID ParentFolder (CHAR16* leftName) {
    UINTN n = StrLen(mCwd);

    while (n > 0 && mCwd[n - 1] != L'\\') {
        n--;
    }
    StrCpyS(leftName, PATH_CHARS, mCwd + n);
    mCwd[n > 1 ? n - 1 : 1] = 0;
}

static UINTN FindItem (CONST CHAR16* name) {
    for (UINTN i = 0; i < mCount; i++) {
        if ((mItems[i].kind == ItemDir || mItems[i].kind == ItemEfi) && CompareNames(mItems[i].name, name) == 0) {
            return i;
        }
    }
    return 0;
}

static VOID Browse (VOID) {
    UINTN  sel = 0, top = 0, listRows;
    CHAR16 args[ARGS_CHARS], left[PATH_CHARS];

    ConsoleSetup();
    LoadFolder();
    for (;;) {
        EFI_INPUT_KEY key;
        BOOLEAN       withArgs;

        listRows = mRows - 4;
        if (sel >= mCount) {
            sel = mCount - 1;
        }
        if (sel < top) {
            top = sel;
        } else if (sel >= top + listRows) {
            top = sel - listRows + 1;
        }
        Draw(sel, top, listRows);

        key = WaitKey();
        withArgs = key.UnicodeChar == L'a' || key.UnicodeChar == L'A';
        if (key.ScanCode == SCAN_UP) {
            sel = sel > 0 ? sel - 1 : mCount - 1;
        } else if (key.ScanCode == SCAN_DOWN) {
            sel = sel + 1 < mCount ? sel + 1 : 0;
        } else if (key.ScanCode == SCAN_PAGE_UP) {
            sel = sel > listRows ? sel - listRows : 0;
        } else if (key.ScanCode == SCAN_PAGE_DOWN) {
            sel = MIN(sel + listRows, mCount - 1);
        } else if (key.ScanCode == SCAN_HOME) {
            sel = 0;
        } else if (key.ScanCode == SCAN_END) {
            sel = mCount - 1;
        } else if ((key.UnicodeChar == CHAR_BACKSPACE || key.ScanCode == SCAN_ESC) && StrCmp(mCwd, L"\\") != 0) {
            ParentFolder(left);
            LoadFolder();
            sel = FindItem(left);
            top = 0;
        } else if (key.UnicodeChar == CHAR_CARRIAGE_RETURN || withArgs) {
            ITEM* item = &mItems[sel];

            switch (item->kind) {
            case ItemParent:
                if (!withArgs) {
                    ParentFolder(left);
                    LoadFolder();
                    sel = FindItem(left);
                    top = 0;
                }
                break;
            case ItemDir:
                if (!withArgs && StrLen(mCwd) + StrLen(item->name) + 2 < PATH_CHARS) {
                    if (StrCmp(mCwd, L"\\") != 0) {
                        StrCatS(mCwd, PATH_CHARS, L"\\");
                    }
                    StrCatS(mCwd, PATH_CHARS, item->name);
                    LoadFolder();
                    sel = top = 0;
                }
                break;
            case ItemEfi:
                StrCpyS(left, PATH_CHARS, item->name);
                args[0] = 0;
                if (withArgs) {
                    ReadArgsFile(left, args);
                    if (!EditArgs(left, args)) {
                        break;
                    }
                }
                Run(left, args);
                LoadFolder();                       // the program may have written files
                sel = FindItem(left);
                break;
            case ItemExit:
                if (!withArgs) {
                    FreeItems();
                    gST->ConOut->ClearScreen(gST->ConOut);
                    gST->ConOut->EnableCursor(gST->ConOut, TRUE);
                    return;
                }
                break;
            case ItemReboot:
                if (!withArgs) {
                    gRT->ResetSystem(EfiResetCold, EFI_SUCCESS, 0, NULL);
                }
                break;
            case ItemPowerOff:
                if (!withArgs) {
                    gRT->ResetSystem(EfiResetShutdown, EFI_SUCCESS, 0, NULL);
                }
                break;
            }
        }
    }
}

EFI_STATUS EFIAPI UefiMain (EFI_HANDLE imageHandle, EFI_SYSTEM_TABLE* systemTable) {
    EFI_LOADED_IMAGE_PROTOCOL*       image;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL* fs;
    EFI_STATUS                       status;

    gBS->SetWatchdogTimer(0, 0, 0, NULL);          // a boot entry runs us with a 5-minute watchdog
    status = gBS->HandleProtocol(imageHandle, &gEfiLoadedImageProtocolGuid, (VOID**)&image);
    if (!EFI_ERROR(status)) {
        mVolume = image->DeviceHandle;
        status = gBS->HandleProtocol(mVolume, &gEfiSimpleFileSystemProtocolGuid, (VOID**)&fs);
    }
    if (!EFI_ERROR(status)) {
        status = fs->OpenVolume(fs, &mRoot);
    }
    if (EFI_ERROR(status)) {
        Print(L"w4native launcher: cannot open the boot volume: %r\r\n", status);
        gBS->Stall(5000000);
        return status;
    }

    Browse();
    mRoot->Close(mRoot);
    return EFI_SUCCESS;
}
