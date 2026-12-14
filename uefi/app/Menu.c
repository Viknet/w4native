/** @file
  Screens: cart picker, pause menu, messages, the palette overlay and the
  mouse cursor. Everything is drawn with the core's own framebuffer code and
  8x8 font into a private 160x160 2bpp buffer (20 x 20 characters) and
  presented like a game frame, so it scales with the picture. Colours are
  the display palette's: 1 = background, 4 = text (light to dark in the
  WASM-4 default palette).

  SPDX-License-Identifier: ISC
**/
#include "W4.h"
#include "framebuffer.h"
#include "palette.h"

#define COLS        20
#define FB_BYTES    (160 * 160 / 4)
#define OVERLAY_MS  2000

PALETTE  *gPalettes;
UINTN    gPaletteCount;
INT32    gPaletteIndex = -1;
BOOLEAN  gPaletteReversed;

STATIC UINT8   mUiFb[FB_BYTES];
STATIC UINT8   mUiDc[2];
STATIC UINT8   *mCartMemory;            // WASM-4 memory map: drawColors at 0x14, framebuffer at 0xa0
STATIC UINT64  mOverlayUntil;

STATIC CONST UINT32  mDefaultPalette[4] = { 0xe0f8cf, 0x86c06c, 0x306850, 0x071821 };

//
// Palettes
//
STATIC
INTN
ComparePalettes (
  IN CONST PALETTE  *A,
  IN CONST PALETTE  *B
  )
{
  return AsciiStriCmp (A->Name, B->Name);
}

VOID
PalettesLoad (
  IN CONST CHAR8  *Dir,
  IN CONST CHAR8  *Initial
  )
{
  FILE_ITEM  *Items = NULL;
  UINTN      Count  = 0;
  UINTN      I, J, Skipped = 0;
  VOID       *Text;
  UINTN      Size;
  PALETTE    Tmp;

  if (EFI_ERROR (FileList (Dir, ".hex", &Items, &Count)) || Count == 0) {
    if (Items != NULL) {
      FreePool (Items);
    }

    return;
  }

  gPalettes = AllocateZeroPool (Count * sizeof (PALETTE));
  for (I = 0; I < Count && gPalettes != NULL; I++) {
    if (!EFI_ERROR (FileRead (Items[I].Path, &Text, &Size))) {
      if (w4n_paletteParse (Text, Size, gPalettes[gPaletteCount].Colors) == 0) {
        AsciiStrCpyS (gPalettes[gPaletteCount].Name, FILE_NAME_MAX, Items[I].Name);
        gPaletteCount++;
      } else {
        Skipped++;
      }

      FreePool (Text);
    }
  }

  FreePool (Items);

  // Insertion sort by name (a few hundred entries at most).
  for (I = 1; I < gPaletteCount; I++) {
    Tmp = gPalettes[I];
    for (J = I; J > 0 && ComparePalettes (&gPalettes[J - 1], &Tmp) > 0; J--) {
      gPalettes[J] = gPalettes[J - 1];
    }

    gPalettes[J] = Tmp;
  }

  LogPrint ("palettes: %d loaded from %a%a\n", gPaletteCount, Dir, Skipped ? " (some files skipped: need exactly 4 colours)" : "");
  if (Initial != NULL) {
    for (I = 0; I < gPaletteCount; I++) {
      if (AsciiStriCmp (gPalettes[I].Name, Initial) == 0) {
        gPaletteIndex = (INT32)I;
        mOverlayUntil = TimingNow () + TimingMsToTicks (OVERLAY_MS);
      }
    }

    if (gPaletteIndex < 0) {
      LogPrint ("palettes: no palette named %a\n", Initial);
    }
  }
}

VOID
PaletteApply (
  IN  CONST UINT32  *CartPalette,
  OUT UINT32        *Display
  )
{
  CONST UINT32  *Src = gPaletteIndex >= 0 ? gPalettes[gPaletteIndex].Colors : CartPalette;
  UINTN         I;

  for (I = 0; I < 4; I++) {
    Display[I] = Src[gPaletteReversed ? 3 - I : I];
  }
}

CONST CHAR8 *
PaletteLabel (
  VOID
  )
{
  STATIC CHAR8  Label[96];

  if (gPaletteIndex < 0) {
    AsciiSPrint (Label, sizeof (Label), "cart palette%a", gPaletteReversed ? " (rev)" : "");
  } else {
    AsciiSPrint (Label, sizeof (Label), "%d/%d %a%a", gPaletteIndex + 1, gPaletteCount, gPalettes[gPaletteIndex].Name, gPaletteReversed ? " (rev)" : "");
  }

  return Label;
}

STATIC
VOID
PaletteStep (
  IN INTN  Delta
  )
{
  INTN  N = (INTN)gPaletteCount + 1;    // the cart palette is one stop in the cycle
  INTN  I = gPaletteIndex + 1;

  I             = ((I + Delta) % N + N) % N;
  gPaletteIndex = (INT32)(I - 1);
  mOverlayUntil = TimingNow () + TimingMsToTicks (OVERLAY_MS);
}

// In-game palette hotkeys (as on the desktop): ] [ \ 0. Returns TRUE if used.
BOOLEAN
PaletteHotkey (
  IN UINT32  Key
  )
{
  switch (Key & 0xFFFF) {
    case L']':
      PaletteStep (1);
      return TRUE;
    case L'[':
      PaletteStep (-1);
      return TRUE;
    case L'\\':
      gPaletteReversed = !gPaletteReversed;
      mOverlayUntil    = TimingNow () + TimingMsToTicks (OVERLAY_MS);
      return TRUE;
    case L'0':
      gPaletteIndex = -1;
      mOverlayUntil = TimingNow () + TimingMsToTicks (OVERLAY_MS);
      return TRUE;
    default:
      return FALSE;
  }
}

STATIC UINT64  mVideoOverlayUntil;

BOOLEAN
VideoHotkey (
  IN UINT32  Key
  )
{
  if (Key & INPUT_KEY_FLAGS) {
    return FALSE;
  }

  switch (Key >> 16) {
    case SCAN_F5: VideoChangeMode (-1); break;
    case SCAN_F6: VideoChangeMode (1);  break;
    case SCAN_F7: VideoCyclePath ();    break;
    default:      return FALSE;
  }

  FrameResync ();                        // a mode change takes a while
  mVideoOverlayUntil = TimingNow () + TimingMsToTicks (4000);
  return TRUE;
}

BOOLEAN
VideoOverlayActive (
  VOID
  )
{
  return mVideoOverlayUntil != 0 && (INT64)(mVideoOverlayUntil - TimingNow ()) > 0;
}

// Bottom of the picture: mode, resolution, present path and its time (live).
VOID
UiDrawVideoOverlay (
  IN UINT8  *Framebuffer
  )
{
  CHAR8   L1[COLS + 1], L2[COLS + 1], L3[COLS + 1], L4[COLS + 1];
  UINT64  Avg, Max;

  if (!VideoOverlayActive ()) {
    mVideoOverlayUntil = 0;
    return;
  }

  VideoStatusText (L1, L2, L3, sizeof (L1));
  PlayGameTime (&Avg, &Max);             // since the last overlay frame: live
  if (Avg < 1000) {
    AsciiSPrint (L4, sizeof (L4), "Game %ld us/frame", Avg);
  } else {
    AsciiSPrint (L4, sizeof (L4), "Game %ld.%ld ms/frame", Avg / 1000, (Avg / 100) % 10);
  }
  UiTarget (Framebuffer);
  UiRect (0, 124, 160, 36, 1, 4);
  UiText (L1, 1, 126, 4, 0);
  UiText (L2, 1, 134, 4, 0);
  UiText (L3, 1, 142, 4, 0);
  UiText (L4, 1, 150, 4, 0);
  UiTarget (NULL);
}

BOOLEAN
PaletteOverlayActive (
  VOID
  )
{
  return mOverlayUntil != 0 && (INT64)(mOverlayUntil - TimingNow ()) > 0;
}

//
// Drawing
//
VOID
UiSetCartMemory (
  IN UINT8  *Memory
  )
{
  mCartMemory = Memory;
}

VOID
UiTarget (
  IN UINT8  *Framebuffer
  )
{
  if (Framebuffer != NULL) {
    w4_framebufferInit (mUiDc, Framebuffer);
  } else if (mCartMemory != NULL) {
    w4_framebufferInit (mCartMemory + 0x14, mCartMemory + 0xa0);
  }
}

VOID
UiText (
  IN CONST CHAR8  *Text,
  IN INT32        X,
  IN INT32        Y,
  IN UINT8        Fg,
  IN UINT8        Bg
  )
{
  mUiDc[0] = (UINT8)(Fg | (Bg << 4));   // the font's glyph pixels take the first colour
  mUiDc[1] = 0;
  w4_framebufferText ((CONST UINT8 *)Text, X, Y);
}

VOID
UiRect (
  IN INT32  X,
  IN INT32  Y,
  IN INT32  W,
  IN INT32  H,
  IN UINT8  Fill,
  IN UINT8  Border
  )
{
  mUiDc[0] = (UINT8)(Fill | (Border << 4));
  mUiDc[1] = 0;
  w4_framebufferRect (X, Y, W, H);
}

// Palette label and four swatches in a band across the top.
VOID
UiDrawPaletteOverlay (
  IN UINT8  *Framebuffer
  )
{
  CHAR8  Text[COLS + 1];
  UINTN  I;

  if (!PaletteOverlayActive ()) {
    mOverlayUntil = 0;
    return;
  }

  AsciiStrnCpyS (Text, sizeof (Text), PaletteLabel (), COLS);
  UiTarget (Framebuffer);
  UiRect (0, 0, 160, 20, 1, 4);
  UiText (Text, 1, 2, 4, 0);
  for (I = 0; I < 4; I++) {
    UiRect (1 + (INT32)I * 10, 11, 9, 7, (UINT8)(I + 1), 4);
  }

  UiTarget (NULL);
}

// A small arrow: dark with a light outline, visible on any picture.
VOID
UiDrawCursor (
  IN UINT8  *Framebuffer,
  IN INT32  X,
  IN INT32  Y
  )
{
  STATIC CONST CHAR8  *Shape[] = {
    "1",
    "11",
    "141",
    "1441",
    "14441",
    "144441",
    "14411",
    "1101",
  };
  UINTN  R, C;
  INT32  Px, Py;
  UINT8  Color;

  for (R = 0; R < ARRAY_SIZE (Shape); R++) {
    for (C = 0; Shape[R][C] != 0; C++) {
      Px = X + (INT32)C;
      Py = Y + (INT32)R;
      if (Shape[R][C] == '0' || Px < 0 || Py < 0 || Px >= 160 || Py >= 160) {
        continue;
      }

      Color = (UINT8)(Shape[R][C] - '1');      // colour index 0 or 3
      Framebuffer[(Py * 160 + Px) >> 2] = (UINT8)((Framebuffer[(Py * 160 + Px) >> 2] & ~(3 << ((Px & 3) * 2))) | (Color << ((Px & 3) * 2)));
    }
  }
}

STATIC
VOID
PresentUi (
  IN CONST UINT32  *CartPalette
  )
{
  UINT32  Display[4];

  PaletteApply (CartPalette != NULL ? CartPalette : mDefaultPalette, Display);
  VideoPresent (Display, mUiFb);
}

// One frame of a screen: pace, poll. Returns the input of this frame.
STATIC
VOID
UiFrame (
  IN  CONST UINT32  *CartPalette,
  OUT INPUT_STATE   *In
  )
{
  PresentUi (CartPalette);
  FrameWait ();
  InputPoll (In);
}

STATIC
BOOLEAN
IsKey (
  IN UINT32  Key,
  IN UINT16  Scan,
  IN CHAR16  Char
  )
{
  return (Key & ~INPUT_KEY_FLAGS) == INPUT_KEY (Scan, Char);
}

STATIC
BOOLEAN
IsActivate (
  IN UINT32  Key
  )
{
  return !(Key & INPUT_KEY_REPEAT) &&
         (IsKey (Key, SCAN_NULL, CHAR_CARRIAGE_RETURN) || IsKey (Key, SCAN_NULL, L' ') ||
          IsKey (Key, SCAN_NULL, L'x') || IsKey (Key, SCAN_NULL, L'X'));
}

//
// Pause menu
//
typedef struct {
  CONST CHAR8  *Label;
  MENU_ACTION  Action;
  BOOLEAN      Palette;                 // the palette line: left/right change it
  BOOLEAN      Reverse;
} MENU_ITEM;

MENU_ACTION
UiPauseMenu (
  IN CONST UINT8   *GameFramebuffer,
  IN CONST UINT32  *CartPalette,
  IN CONST CHAR8   *Title,
  IN BOOLEAN       HaveState,
  IN BOOLEAN       CanGoBack,
  IN BOOLEAN       CanLoadRom
  )
{
  MENU_ITEM    Items[11];
  UINTN        Count = 0, Sel = 0, I, K;
  INPUT_STATE  In;
  CHAR8        Line[COLS + 1];
  INT32        Top, Y;
  UINT32       Key;

  Items[Count++] = (MENU_ITEM){ "Resume", MenuResume, FALSE, FALSE };
  Items[Count++] = (MENU_ITEM){ "Save state", MenuSaveState, FALSE, FALSE };
  if (HaveState) {
    Items[Count++] = (MENU_ITEM){ "Load state", MenuLoadState, FALSE, FALSE };
  }

  Items[Count++] = (MENU_ITEM){ "Reset cart", MenuReset, FALSE, FALSE };
  if (CanLoadRom) {
    Items[Count++] = (MENU_ITEM){ "Load ROM...", MenuLoadRom, FALSE, FALSE };
  }
  Items[Count++] = (MENU_ITEM){ NULL, MenuResume, TRUE, FALSE };
  Items[Count++] = (MENU_ITEM){ "Reverse colours", MenuResume, FALSE, TRUE };
  if (CanGoBack) {
    Items[Count++] = (MENU_ITEM){ "Cart list", MenuBack, FALSE, FALSE };
  }

  Items[Count++] = (MENU_ITEM){ "Exit W4", MenuExit, FALSE, FALSE };
  Items[Count++] = (MENU_ITEM){ "Power off", MenuPowerOff, FALSE, FALSE };

  FrameResync ();
  for ( ; ;) {
    // The paused game behind a box with the items.
    CopyMem (mUiFb, GameFramebuffer, FB_BYTES);
    UiTarget (mUiFb);
    Top = 80 - (INT32)(Count * 10 + 16) / 2;
    UiRect (4, Top, 152, (INT32)Count * 10 + 16, 1, 4);
    AsciiStrnCpyS (Line, sizeof (Line), Title, 18);
    UiText (Line, 80 - (INT32)AsciiStrLen (Line) * 4, Top + 3, 4, 0);
    for (I = 0; I < Count; I++) {
      Y = Top + 13 + (INT32)I * 10;
      if (Items[I].Palette) {
        AsciiSPrint (Line, sizeof (Line), "< %a", PaletteLabel ());
        Line[COLS - 4] = 0;                // "< " + 14 + " >" fits the box
        AsciiStrCatS (Line, sizeof (Line), " >");
      } else if (Items[I].Reverse) {
        AsciiSPrint (Line, sizeof (Line), "Reverse: %a", gPaletteReversed ? "on" : "off");
      } else {
        AsciiStrCpyS (Line, sizeof (Line), Items[I].Label);
      }

      if (I == Sel) {
        UiRect (6, Y - 1, 148, 10, 4, 0);
        UiText (Line, 8, Y, 1, 0);
      } else {
        UiText (Line, 8, Y, 4, 0);
      }
    }

    UiTarget (NULL);
    UiFrame (CartPalette, &In);
    if (In.Quit) {
      return MenuExit;
    }

    for (K = 0; K < In.KeyCount; K++) {
      Key = In.Keys[K];
      if (IsKey (Key, SCAN_UP, 0)) {
        Sel = (Sel + Count - 1) % Count;
      } else if (IsKey (Key, SCAN_DOWN, 0)) {
        Sel = (Sel + 1) % Count;
      } else if (Items[Sel].Palette && (IsKey (Key, SCAN_LEFT, 0) || IsKey (Key, SCAN_RIGHT, 0))) {
        PaletteStep (IsKey (Key, SCAN_LEFT, 0) ? -1 : 1);
      } else if (Items[Sel].Reverse && (IsKey (Key, SCAN_LEFT, 0) || IsKey (Key, SCAN_RIGHT, 0))) {
        gPaletteReversed = !gPaletteReversed;
      } else if (IsKey (Key, SCAN_ESC, 0) && !(Key & INPUT_KEY_REPEAT)) {
        return MenuResume;
      } else if (IsActivate (Key)) {
        if (Items[Sel].Palette) {
          PaletteStep (1);
        } else if (Items[Sel].Reverse) {
          gPaletteReversed = !gPaletteReversed;
        } else {
          return Items[Sel].Action;
        }
      }
    }

    // Start/Guide on a pad: back to the game. (Esc is handled above.)
    for (K = 0, I = 0; K < In.KeyCount; K++) {
      I |= IsKey (In.Keys[K], SCAN_ESC, 0);
    }

    if (In.Menu && !I) {
      return MenuResume;
    }
  }
}

//
// Cart picker
//
INTN
UiPicker (
  IN FILE_ITEM  *Items,
  IN UINTN      Count
  )
{
  UINTN        Total = Count + 2;       // + Exit, Power off
  UINTN        Rows  = 15;
  STATIC UINTN Sel;
  UINTN        First, I, K;
  INPUT_STATE  In;
  CHAR8        Line[COLS + 1];
  UINT32       Key;

  if (Sel >= Total) {
    Sel = 0;
  }

  FrameResync ();
  for ( ; ;) {
    First = Sel >= Rows ? Sel - Rows + 1 : 0;
    UiTarget (mUiFb);
    UiRect (0, 0, 160, 160, 1, 0);
    UiRect (0, 0, 160, 12, 4, 0);
    UiText ("w4native " W4_VERSION, 4, 2, 1, 0);
    if (Count == 0) {
      UiText ("No carts found.", 4, 20, 4, 0);
      UiText ("Put .wasm files in", 4, 36, 4, 0);
      UiText ("\\carts\\ on a FAT", 4, 46, 4, 0);
      UiText ("drive (USB stick).", 4, 56, 4, 0);
    }

    for (I = First; I < Total && I < First + Rows; I++) {
      INT32  Y = (Count == 0 ? 76 : 16) + (INT32)(I - First) * 9;
      if (Count == 0 && I < Count) {
        continue;
      }

      if (I < Count) {
        AsciiStrnCpyS (Line, sizeof (Line), Items[I].Name, COLS - 1);
      } else {
        AsciiStrCpyS (Line, sizeof (Line), I == Count ? "[Exit W4]" : "[Power off]");
      }

      if (I == Sel) {
        UiRect (0, Y - 1, 160, 9, 4, 0);
        UiText (Line, 4, Y, 1, 0);
      } else {
        UiText (Line, 4, Y, 4, 0);
      }
    }

    UiTarget (NULL);
    UiFrame (NULL, &In);
    if (In.Quit) {
      return -(INTN)MenuExit - 1;
    }

    for (K = 0; K < In.KeyCount; K++) {
      Key = In.Keys[K];
      if (IsKey (Key, SCAN_UP, 0)) {
        Sel = (Sel + Total - 1) % Total;
      } else if (IsKey (Key, SCAN_DOWN, 0)) {
        Sel = (Sel + 1) % Total;
      } else if (IsKey (Key, SCAN_PAGE_UP, 0) || IsKey (Key, SCAN_LEFT, 0)) {
        Sel = Sel > Rows ? Sel - Rows : 0;
      } else if (IsKey (Key, SCAN_PAGE_DOWN, 0) || IsKey (Key, SCAN_RIGHT, 0)) {
        Sel = MIN (Sel + Rows, Total - 1);
      } else if (IsActivate (Key)) {
        if (Sel < Count) {
          return (INTN)Sel;
        }

        return -(INTN)(Sel == Count ? MenuExit : MenuPowerOff) - 1;
      } else if (PaletteHotkey (Key)) {
        // palettes can be tried out here too
      }
    }
  }
}

//
// File picker (Load ROM): the files under a title, then [Back].
//
INTN
UiFilePicker (
  IN CONST CHAR8  *Title,
  IN FILE_ITEM    *Items,
  IN UINTN        Count
  )
{
  UINTN        Total = Count + 1;       // + [Back]
  UINTN        Rows  = 15;
  STATIC UINTN Sel;
  UINTN        First, I, K;
  INPUT_STATE  In;
  CHAR8        Line[COLS + 1];
  UINT32       Key;

  if (Sel >= Total) {
    Sel = 0;
  }

  FrameResync ();
  for ( ; ;) {
    First = Sel >= Rows ? Sel - Rows + 1 : 0;
    UiTarget (mUiFb);
    UiRect (0, 0, 160, 160, 1, 0);
    UiRect (0, 0, 160, 12, 4, 0);
    AsciiStrnCpyS (Line, sizeof (Line), Title, COLS - 1);
    UiText (Line, 4, 2, 1, 0);
    for (I = First; I < Total && I < First + Rows; I++) {
      INT32  Y = 16 + (INT32)(I - First) * 9;

      if (I < Count) {
        AsciiStrnCpyS (Line, sizeof (Line), Items[I].Name, COLS - 1);
      } else {
        AsciiStrCpyS (Line, sizeof (Line), "[Back]");
      }

      if (I == Sel) {
        UiRect (0, Y - 1, 160, 9, 4, 0);
        UiText (Line, 4, Y, 1, 0);
      } else {
        UiText (Line, 4, Y, 4, 0);
      }
    }

    UiTarget (NULL);
    UiFrame (NULL, &In);
    if (In.Quit) {
      return -1;
    }

    for (K = 0; K < In.KeyCount; K++) {
      Key = In.Keys[K];
      if (IsKey (Key, SCAN_UP, 0)) {
        Sel = (Sel + Total - 1) % Total;
      } else if (IsKey (Key, SCAN_DOWN, 0)) {
        Sel = (Sel + 1) % Total;
      } else if (IsKey (Key, SCAN_PAGE_UP, 0) || IsKey (Key, SCAN_LEFT, 0)) {
        Sel = Sel > Rows ? Sel - Rows : 0;
      } else if (IsKey (Key, SCAN_PAGE_DOWN, 0) || IsKey (Key, SCAN_RIGHT, 0)) {
        Sel = MIN (Sel + Rows, Total - 1);
      } else if (IsKey (Key, SCAN_ESC, 0) && !(Key & INPUT_KEY_REPEAT)) {
        return -1;
      } else if (IsActivate (Key)) {
        return Sel < Count ? (INTN)Sel : -1;
      }
    }
  }
}

//
// Message screen: title bar, wrapped text, "press a key".
//
// Draws a message screen (title bar, wrapped text, optional footer) and shows it once.
VOID
UiShow (
  IN CONST CHAR8  *Title,
  IN CONST CHAR8  *Text,
  IN CONST CHAR8  *Footer   OPTIONAL
  )
{
  CHAR8        Line[COLS + 1];
  CONST CHAR8  *P;
  UINTN        N, Row;

  UiTarget (mUiFb);
  UiRect (0, 0, 160, 160, 1, 0);
  UiRect (0, 0, 160, 12, 4, 0);
  AsciiStrnCpyS (Line, sizeof (Line), Title, COLS - 1);
  UiText (Line, 4, 2, 1, 0);
  for (P = Text, Row = 0; *P != 0 && Row < 15; Row++) {
    UINTN  Cut = 0;

    for (N = 0; N < COLS && P[N] != 0 && P[N] != '\n'; N++) {
      Line[N] = (P[N] >= 32 && P[N] < 127) ? P[N] : '?';
      if (P[N] == ' ') {
        Cut = N;                         // last space: wrap there
      }
    }

    if (N == COLS && P[N] != 0 && P[N] != ' ' && P[N] != '\n' && Cut > 0) {
      N = Cut;                           // don't split a word
    }

    Line[N] = 0;
    UiText (Line, 0, 16 + (INT32)Row * 8, 4, 0);
    P += N;
    while (*P == ' ') {
      P++;
    }

    if (*P == '\n') {
      P++;
    }
  }

  if (Footer != NULL) {
    UiText (Footer, (160 - (INT32)AsciiStrLen (Footer) * 8) / 2, 148, 3, 0);
  }

  UiTarget (NULL);
  PresentUi (NULL);
}

VOID
UiMessage (
  IN CONST CHAR8  *Title,
  IN CONST CHAR8  *Text
  )
{
  UINTN        Frames;
  INPUT_STATE  In;

  UiShow (Title, Text, "Press a key");
  FrameResync ();
  InputFlush ();
  for (Frames = 0; ; Frames++) {
    UiFrame (NULL, &In);
    // Ignore the first half second: keys still held from the game.
    if (Frames > 30 && (In.KeyCount > 0 || In.Menu || In.Quit)) {
      break;
    }
  }

  InputFlush ();
}
