// Menu opzioni in gioco (tasto Esc o clic della levetta destra), rimappatura
// dei tasti e salvataggi rapidi.
#include <SDL.h>
#include "hd_menu.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "zelda_rtl.h"
#include "variables.h"
#include "overworld.h"
#include "config.h"
#include "features.h"
#include "load_gfx.h"
#include "util.h"
#include "snes/ppu.h"
#include "hd_light.h"
#include "hd_fx.h"
#include "hd_water.h"
#include "hd_pit.h"
#include "hd_hud.h"
#include "hd_triforce.h"
#include "hd_view.h"
#include "hud.h"
#include "hd_inv.h"
#include "hd_art.h"
#include "hud_it.h"
#include "hd_world.h"
#include "assets.h"
#include "audio.h"
#include "hd_achieve.h"
#include "hd_stats.h"
#include "hd_chime.h"
#include "nmi.h"
#include "hd_fspalace.h"
#include "hd_cave.h"
#include "hd_par.h"
#include "messaging.h"

void ZeldaApuLock();
void ZeldaApuUnlock();

enum {
  kPage_Main,
  kPage_Graphics,
  kPage_Game,
  kPage_Audio,
  kPage_Controls,
  kPage_Saves,
  kPage_Items,  // seconda meta' delle opzioni del gioco (pagina Items del launcher)
  // the launcher's General and Interface pages (their ids as on kPage_Game)
  kPage_General,
  kPage_Interface,
  kPage_Achievements,  // turning them on, then the achievements, only to read
  kPage_Cheats,
  kPage_Advanced,  // its ids as on kPage_Game
  kNumPages,
};

enum {
  kNumQuickSlots = 20,
  kMaxItems = 160,
  kAchIdBase = 1000,  // ids of the rows of kPage_Achievements: + index
  // voci di intestazione (sezioni come nel launcher): non si selezionano
  kHeaderId = -1,
  // voci della pagina Grafica mostrate nella pagina Gioco, e di Gioco in Audio
  kGfxInGame = 200,
  // options of the launcher's General, Graphics, Gameplay and Advanced pages (AddLauncherOption),
  // with these ids on every page
  kOpt_Scale = 120, kOpt_Render, kOpt_Ppu, kOpt_FrameDelay, kOpt_NoSpriteLimit,
  kOpt_UnchangedSprites, kOpt_NoVisualFixes, kOpt_Aspect, kOpt_ExtendY, kOpt_End,
  kGameInAudio = 300,
  kRowHeight = 16,
  kMenuGrey = 0x606060,  // options that cannot be changed now
};

typedef struct MenuItem {
  char label[64];
  char value[64];
  int id;
  bool disabled;  // shown dimmed, skipped by the cursor, not changed (as in the launcher)
  bool locked;    // an achievement not unlocked yet: grey, but it can be chosen
} MenuItem;

// Testi del menu: scritti in italiano, in inglese con le altre lingue
static const char *Tr(const char *it);
static bool ButtonHintsOn(void);
static void UpdateDungeonName(void);

static bool g_menu_open;
static int g_page;
static int g_cursor[kNumPages];
static int g_scroll;
static int g_capture = -1;        // indice del comando in attesa di un tasto
static bool g_slot_action_save;
static char g_message[96];
static int g_message_timer;
// the message was given by the options menu: the game ones stay under it
static bool g_message_menu;
// Achievement cards waiting (HdMenu_ShowAchievement): the first one is on
// screen for kAchFrames frames, fading in in kAchFadeIn and out in kAchFadeOut
// (timed on a PlayStation trophy card)
enum { kAchQueue = 8, kAchFrames = 332, kAchFadeIn = 8, kAchFadeOut = 16 };
static char g_ach_names[kAchQueue][64];
static int g_ach_count, g_ach_timer;
static bool g_menu_modern; // menu col font del testo moderno
static int g_open_anim;    // fotogrammi dall'apertura (discesa del riquadro)
static bool g_last_input_pad;  // ultimo tasto premuto sul pad (non sulla tastiera)
static bool g_controls_dirty, g_lang_dirty;
static uint8 g_last_stick;

static MenuItem g_items[kMaxItems];
static int g_num_items;

// ---------------------------------------------------------------------------
// Opzioni del gioco controllate da un bit di features0

typedef struct FeatureOption {
  const char *label;
  const char *ini_key;
  uint32 bit;
} FeatureOption;

static const FeatureOption kFeatureOptions[] = {
  { "Transizioni veloci", "FastTransitions", kFeatures0_FastTransitions },
  { "Mondo continuo", "ContinuousWorld", kFeatures0_ContinuousWorld },
  { "HUD moderno", "ModernHud", kFeatures0_ModernHud },
  { "Nomi dei labirinti", "DungeonNames", kFeatures0_DungeonNames },
  { "Mappa migliorata", "ImprovedWorldMap", kFeatures0_ImprovedWorldMap },
  { "Mappa dei labirinti migliorata", "ImprovedDungeonMap", kFeatures0_ImprovedDungeonMap },
  { "Mappa progressiva", "ProgressiveMap", kFeatures0_ProgressiveMap },
  { "Cambio strumenti con L e R", "ItemSwitchLR", kFeatures0_SwitchLR },
  { "L/R solo sui primi 4 strumenti", "ItemSwitchLRLimit", kFeatures0_SwitchLRLimit },
  { "Inventario esteso", "ExtendedInventory", kFeatures0_ExtendedInventory },
  { "Spada e strumenti come su GBA", "SwordAndItemsInteraction", kFeatures0_SwordAndItems },
  { "Strumenti riempiono le risorse", "ItemsRefillResources", kFeatures0_ItemsRefillResources },
  { "Pozione d'oro", "GoldPotion", kFeatures0_GoldPotion },
  { "Bruciare e congelare", "BurnAndFreezeInteraction", kFeatures0_BurnAndFreeze },
  { "Sterzata durante la corsa", "TurnWhileDashing", kFeatures0_TurnWhileDashing },
  { "Pi\xc3\xb9 bombe attive", "MoreActiveBombs", kFeatures0_MoreActiveBombs },
  { "Evidenzia risorse al massimo", "ShowMaxItemsInYellow", kFeatures0_ShowMaxItemsInYellow },
  { "Borsa pi\xc3\xb9 grande", "CarryMoreRupees", kFeatures0_CarryMoreRupees },
  { "Niente bip con pochi cuori", "DisableLowHealthBeep", kFeatures0_DisableLowHealthBeep },
  { "Salva stato cuori e magia", "SaveHeartsAndMagic", kFeatures0_SaveHeartsAndMagic },
  { "Punto di volo 9", "BirdTravelPoint9", kFeatures0_BirdTravel9 },
  { "Specchio verso il Mondo delle Tenebre", "MirrorToDarkworld", kFeatures0_MirrorToDarkworld },
  { "Correzioni minori varie", "MiscBugFixes", kFeatures0_MiscBugFixes },
  { "Correzioni maggiori", "GameChangingBugFixes", kFeatures0_GameChangingBugFixes },
  { "Correzioni varie GBA", "GbaMinorFixes", kFeatures0_GbaMinorFixes },
  { "Forte Ghiaccio come su GBA", "IcePalaceGba", kFeatures0_IcePalaceGba },
  { "Salta intro con un tasto", "SkipIntroOnKeypress", kFeatures0_SkipIntroOnKeypress },
};

// Display modes and MSU versions, in the launcher's order
static const char *const kDisplayModeNames[3] = { "Finestra", "Schermo intero senza bordi", "Schermo intero esclusivo" };
static const char *const kMsuVersionNames[4] = { "MSU", "MSU Deluxe", "OPUZ", "OPUZ Deluxe" };
static const uint8 kMsuVersions[4] = {
  kMsuEnabled_Msu, kMsuEnabled_MsuDeluxe, kMsuEnabled_Opuz, kMsuEnabled_MsuDeluxe | kMsuEnabled_Opuz,
};
static const char *const kMsuIniNames[4] = { "true", "deluxe", "opuz", "deluxe-opuz" };

// Dialogue languages as in the launcher: ini code and name in Italian, in
// English and in Spanish (then French and German). The menu lists those in
// the assets, in the alphabetical order of the names shown
typedef struct LanguageEntry {
  const char *code, *it, *en, *es, *fr, *de;
} LanguageEntry;
static const LanguageEntry kLanguageNames[] = {
  { "nl", "Olandese", "Dutch", "Neerland\xc3\xa9s", "N\xc3\xa9" "erlandais", "Niederl\xc3\xa4ndisch" },
  { "en", "Inglese (EU)", "English (EU)", "Ingl\xc3\xa9s (UE)", "Anglais (UE)", "Englisch (EU)" },
  { "redux", "Inglese (Redux)", "English (Redux)", "Ingl\xc3\xa9s (Redux)", "Anglais (Redux)", "Englisch (Redux)" },
  { "us", "Inglese (US)", "English (US)", "Ingl\xc3\xa9s (EE. UU.)", "Anglais (\xc3\x89.-U.)", "Englisch (US)" },
  { "fr-c", "Francese (CA)", "French (CA)", "Franc\xc3\xa9s (CA)", "Fran\xc3\xa7" "ais (CA)", "Franz\xc3\xb6sisch (CA)" },
  { "fr", "Francese (EU)", "French (EU)", "Franc\xc3\xa9s (UE)", "Fran\xc3\xa7" "ais (UE)", "Franz\xc3\xb6sisch (EU)" },
  { "de", "Tedesco", "German", "Alem\xc3\xa1n", "Allemand", "Deutsch" },
  { "it", "Italiano", "Italian", "Italiano", "Italien", "Italienisch" },
  { "pl", "Polacco", "Polish", "Polaco", "Polonais", "Polnisch" },
  { "pt", "Portoghese", "Portuguese", "Portugu\xc3\xa9s", "Portugais", "Portugiesisch" },
  { "es", "Spagnolo", "Spanish", "Espa\xc3\xb1ol", "Espagnol", "Spanisch" },
  { "sv", "Svedese", "Swedish", "Sueco", "Su\xc3\xa9" "dois", "Schwedisch" },
};

static const char *const kControlNames[12] = {
  "Su", "Gi\xc3\xb9", "Sinistra", "Destra", "Select", "Start", "A", "B", "X", "Y", "L", "R",
};

static const char *const kLevelNames[4] = { "Spenta", "Leggera", "Media", "Forte" };
static const char *const kTextSpeedNames[3] = { "Originale", "Veloce tenendo A o B", "Istantanea" };

// ---------------------------------------------------------------------------
// Testo: si usa il font dei dialoghi del gioco (con le lettere accentate
// italiane se e' caricata la lingua italiana).

static const uint8 *g_font_data, *g_font_width;
static int g_font_count;

static void Font_Load() {
  MemBlk data = FindIndexInMemblk(g_zenv.dialogue_font_blk, 0);
  MemBlk width = FindIndexInMemblk(g_zenv.dialogue_font_blk, 1);
  g_font_data = data.ptr;
  g_font_width = width.ptr;
  g_font_count = (int)width.size;
}

// The letter without its accent (accented capitals, which no font has, and
// accented letters the loaded dialogue font does not have)
static uint32 Font_BaseLetter(uint32 c) {
  switch (c) {
  case 0xc0: case 0xc1: return 'A';
  case 0xc8: case 0xc9: return 'E';
  case 0xcc: case 0xcd: return 'I';
  case 0xd2: case 0xd3: return 'O';
  case 0xd9: case 0xda: case 0xdc: return 'U';
  case 0xd1: return 'N';
  // French and German letters
  case 0xc2: case 0xc4: return 'A';
  case 0xc7: return 'C';
  case 0xca: case 0xcb: return 'E';
  case 0xce: case 0xcf: return 'I';
  case 0xd4: case 0xd6: return 'O';
  case 0xdb: return 'U';
  case 0xe2: case 0xe4: return 'a';
  case 0xe7: return 'c';
  case 0xea: case 0xeb: return 'e';
  case 0xee: case 0xef: return 'i';
  case 0xf4: case 0xf6: return 'o';
  case 0xfb: return 'u';
  case 0xe0: case 0xe1: return 'a';
  case 0xe8: case 0xe9: return 'e';
  case 0xec: case 0xed: return 'i';
  case 0xf2: case 0xf3: return 'o';
  case 0xf9: case 0xfa: case 0xfc: return 'u';
  case 0xf1: return 'n';
  case 0x152: return 'O';  // the ligatures: their first letter
  case 0x153: return 'o';
  case 0xbf: return '?';
  case 0xa1: return '!';
  }
  return c;
}

// Symbol of the modern font (hd_text_font.h: the codes of the US and Italian
// dialogue fonts, from 105 the Spanish letters, from 114 the French and
// German ones) for a unicode character, -1
// if none. The dialogue font of the game: HdText_GameCode of it
static int Font_GlyphFor(uint32 c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  switch (c) {
  case '!': return 62;
  case '?': return 63;
  case '-': return 64;
  case '.': return 65;
  case ',': return 66;
  case '>': return 68;
  case '(': return 69;
  case ')': return 70;
  case '"': return 76;
  case '\'': return 81;
  case ' ': return 89;
  case '<': return 90;
  case 0x2191: return 77;  // freccia su
  case 0x2193: return 78;  // freccia giu'
  case 0xe0: return 99;    // à
  case 0xe8: return 100;   // è
  case 0xe9: return 101;   // é
  case 0xec: return 102;   // ì
  case 0xf2: return 103;   // ò
  case 0xf9: return 104;   // ù
  case 0xe1: return 105;   // á
  case 0xed: return 106;   // í
  case 0xf3: return 107;   // ó
  case 0xfa: return 108;   // ú
  case 0xf1: return 109;   // ñ
  case 0xd1: return 110;   // Ñ
  case 0xbf: return 111;   // ¿
  case 0xa1: return 112;   // ¡
  case 0xfc: return 113;   // ü
  // French and German letters (114-141)
  case 0xe2: return 114;   // â
  case 0xea: return 115;   // ê
  case 0xee: return 116;   // î
  case 0xf4: return 117;   // ô
  case 0xfb: return 118;   // û
  case 0xeb: return 119;   // ë
  case 0xef: return 120;   // ï
  case 0xe7: return 121;   // ç
  case 0xe4: return 122;   // ä
  case 0xf6: return 123;   // ö
  case 0xdf: return 124;   // ß
  case 0x153: return 125;  // œ
  case 0xc0: return 126;   // À
  case 0xc2: return 127;   // Â
  case 0xc7: return 128;   // Ç
  case 0xc8: return 129;   // È
  case 0xc9: return 130;   // É
  case 0xca: return 131;   // Ê
  case 0xcb: return 132;   // Ë
  case 0xce: return 133;   // Î
  case 0xcf: return 134;   // Ï
  case 0xd4: return 135;   // Ô
  case 0xd9: return 136;   // Ù
  case 0xdb: return 137;   // Û
  case 0xdc: return 138;   // Ü
  case 0xc4: return 139;   // Ä
  case 0xd6: return 140;   // Ö
  case 0x152: return 141;  // Œ
  }
  uint32 b = Font_BaseLetter(c);
  return b != c ? Font_GlyphFor(b) : -1;
}

// Glyph of the dialogue font of the game for c (m: Font_GlyphFor), -1 if the
// font has neither it nor the letter without the accent
static int Font_GameGlyph(uint32 c, int m) {
  if (!g_font_data)
    return -1;
  int g = HdText_GameCode(m);
  if (g < 0 && Font_BaseLetter(c) != c)
    g = HdText_GameCode(Font_GlyphFor(Font_BaseLetter(c)));
  return g >= 0 && g < g_font_count ? g : -1;
}

// Glifi di riserva per i simboli che il font del gioco non ha (5x8, 1 bit)
static const uint8 *Font_Fallback(uint32 c) {
  static const uint8 kPlus[8] = { 0, 0x04, 0x04, 0x1f, 0x04, 0x04, 0, 0 };
  static const uint8 kColon[8] = { 0, 0x06, 0x06, 0, 0x06, 0x06, 0, 0 };
  static const uint8 kSlash[8] = { 0x01, 0x01, 0x02, 0x04, 0x04, 0x08, 0x10, 0x10 };
  static const uint8 kBackslash[8] = { 0x10, 0x10, 0x08, 0x04, 0x04, 0x02, 0x01, 0x01 };
  static const uint8 kPercent[8] = { 0x13, 0x13, 0x08, 0x04, 0x04, 0x02, 0x19, 0x19 };
  static const uint8 kUnderscore[8] = { 0, 0, 0, 0, 0, 0, 0, 0x1f };
  static const uint8 kEquals[8] = { 0, 0, 0x1f, 0, 0x1f, 0, 0, 0 };
  static const uint8 kBox[8] = { 0x1f, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1f };
  // not in the Spanish font
  static const uint8 kMinus[8] = { 0, 0, 0, 0, 0x0e, 0, 0, 0 };
  static const uint8 kApostrophe[8] = { 0x06, 0x06, 0x04, 0x08, 0, 0, 0, 0 };
  // sharp s, for the fonts without it (all but the German one)
  static const uint8 kSharpS[8] = { 0x0c, 0x12, 0x12, 0x14, 0x12, 0x12, 0x14, 0 };
  switch (c) {
  case 0xdf: return kSharpS;
  case '-': return kMinus;
  case '\'': return kApostrophe;
  case '+': return kPlus;
  case ':': return kColon;
  case '/': return kSlash;
  case '\\': return kBackslash;
  case '%': return kPercent;
  case '_': return kUnderscore;
  case '=': return kEquals;
  }
  return kBox;
}

static uint32 Utf8Next(const char **ps) {
  const uint8 *s = (const uint8 *)*ps;
  uint32 c = *s++;
  if (c >= 0xc0 && c < 0xe0 && (*s & 0xc0) == 0x80)
    c = (c & 0x1f) << 6 | (*s++ & 0x3f);
  else if (c >= 0xe0 && c < 0xf0 && (s[0] & 0xc0) == 0x80 && (s[1] & 0xc0) == 0x80)
    c = (c & 0xf) << 12 | (s[0] & 0x3f) << 6 | (s[1] & 0x3f), s += 2;
  *ps = (const char *)s;
  return c;
}

typedef struct Canvas {
  uint8 *pixels;
  int pitch, width, height, scale;
} Canvas;

// Brightness (0-15) of what is drawn over the game: the overlays that belong
// to a game screen (hints, dungeon names, letter outlines) fade with it, the
// options menu and the messages stay at 15 (see HdMenu_Draw)
static int g_draw_bri = 15;
// Opacity of what is drawn (1 = solid): the achievement card fades with it
static float g_draw_alpha = 1.0f;

// The w x h pixels at x, y of the picture are of what is drawn here
static void Canvas_Cover(int x, int y, int w, int h) {
  if (HdView_Active())
    HdView_Cover(x, y, w, h);
  else
    HdTri_MenuCover(x, y, w, h);  // the sharp Triforce stays under it
}

static void Canvas_Pixel(Canvas *cv, int x, int y, uint32 color) {
  if (!cv)
    return;  // only measuring (TextWidth)
  if ((unsigned)x >= (unsigned)cv->width || (unsigned)y >= (unsigned)cv->height)
    return;
  if (g_draw_bri < 15)
    color = HdFx_DimRgb(color, g_draw_bri) & 0xffffff;
  int s = cv->scale;
  float a = g_draw_alpha;
  for (int yy = 0; yy < s; yy++) {
    uint32 *row = (uint32 *)(cv->pixels + (y * s + yy) * cv->pitch);
    for (int xx = 0; xx < s; xx++) {
      uint32 c = color, o = row[x * s + xx];
      if (a < 1.0f)
        c = (uint32)((o >> 16 & 0xff) * (1 - a) + (c >> 16 & 0xff) * a) << 16 |
            (uint32)((o >> 8 & 0xff) * (1 - a) + (c >> 8 & 0xff) * a) << 8 |
            (uint32)((o & 0xff) * (1 - a) + (c & 0xff) * a);
      row[x * s + xx] = c | 0x02000000;  // alpha 2 = layer HUD: lo shader non lo dipinge
    }
  }
  Canvas_Cover(x * s, y * s, s, s);
}

static void Canvas_Rect(Canvas *cv, int x, int y, int w, int h, uint32 color) {
  if (g_draw_alpha < 1.0f) {
    for (int yy = y; yy < y + h; yy++)
      for (int xx = x; xx < x + w; xx++)
        Canvas_Pixel(cv, xx, yy, color);
    return;
  }
  // solid: whole rows at once
  int x1 = IntMin(x + w, cv->width), y1 = IntMin(y + h, cv->height), s = cv->scale;
  x = IntMax(x, 0), y = IntMax(y, 0);
  if (x >= x1 || y >= y1)
    return;
  if (g_draw_bri < 15)
    color = HdFx_DimRgb(color, g_draw_bri) & 0xffffff;
  color |= 0x02000000;  // layer HUD, as Canvas_Pixel
  for (int yy = y * s; yy < y1 * s; yy++) {
    uint32 *row = (uint32 *)(cv->pixels + yy * cv->pitch);
    for (int xx = x * s; xx < x1 * s; xx++)
      row[xx] = color;
  }
  Canvas_Cover(x * s, y * s, (x1 - x) * s, (y1 - y) * s);
}

// The Spanish dialogue font has no X and no w (e and o acute take their
// codes): X is the top half of its Y mirrored downwards, w two of its v side
// by side, < its > mirrored (the snake takes its code). The width, -1 if c
// is none of them
static int DrawMadeGlyph(Canvas *cv, int x, int y, uint32 c, uint32 color) {
  if (c != 'X' && c != 'w' && c != '<')
    return -1;
  bool is_x = c == 'X', is_lt = c == '<';
  int g = HdText_GameCode(is_x ? 24 : is_lt ? 68 : 47);
  if (g < 0 || g >= g_font_count || !g_font_data)
    return -1;
  int top = 16, bottom = -1, left = 8, right = 0;
  for (int r = 0; r < 16; r++)
    for (int col = 0; col < 8; col++)
      if (HdFx_GameGlyphPixel(g_font_data, g, r, col) >= 2)
        top = IntMin(top, r), bottom = IntMax(bottom, r), left = IntMin(left, col), right = IntMax(right, col);
  if (bottom < 0)
    return -1;
  // the second v starts on the last column of the first
  int copies = c == 'w' ? 2 : 1, mid = (top + bottom) / 2;
  for (int pass = 0; pass < 2; pass++)
    for (int k = 0; k < copies; k++)
      for (int r = top; r <= bottom; r++)
        for (int col = 0; col <= right; col++) {
          int sr = is_x && r > mid ? top + bottom - r : r;
          int sc = is_lt ? (col < left ? -1 : left + right - col) : col;
          if (sc >= 0 && HdFx_GameGlyphPixel(g_font_data, g, sr, sc) >= 2)
            Canvas_Pixel(cv, x + k * right + col + (pass == 0), y + r + (pass == 0), pass ? color : 0x101018);
        }
  return g_font_width[g] + (copies - 1) * right;
}

// A lowercase accented vowel made of the plain letter of the game font and a
// mark drawn here, two rows higher than the marks of the fonts: for the
// letters the font lacks (it would show the plain letter) and for the
// circumflex letters of the French font, whose mark touches the letter and
// makes "u" read like "0". -1: not such a letter, the font glyph is used
static int DrawAccented(Canvas *cv, int x, int y, uint32 c, uint32 color) {
  int kind;  // 0 circumflex, 1 diaeresis, 2 grave, 3 acute
  switch (c) {
  case 0xe2: case 0xea: case 0xee: case 0xf4: case 0xfb: kind = 0; break;
  case 0xe4: case 0xeb: case 0xef: case 0xf6: case 0xfc: kind = 1; break;
  case 0xe0: case 0xe8: case 0xec: case 0xf2: case 0xf9: kind = 2; break;
  case 0xe1: case 0xe9: case 0xed: case 0xf3: case 0xfa: kind = 3; break;
  default: return -1;
  }
  if (!g_font_data)
    return -1;
  int own = HdText_GameCode(Font_GlyphFor(c));
  if (own >= 0 && own < g_font_count && !(kind == 0 && HudFr_Active()))
    return -1;
  int g = HdText_GameCode(Font_GlyphFor(Font_BaseLetter(c)));
  if (g < 0 || g >= g_font_count)
    return -1;
  // the letter without what is above row 5 (the dot of the i)
  int top = 16, left = 8, right = -1;
  for (int r = 5; r < 16; r++)
    for (int col = 0; col < 8; col++)
      if (HdFx_GameGlyphPixel(g_font_data, g, r, col) >= 2)
        top = IntMin(top, r), left = IntMin(left, col), right = IntMax(right, col);
  if (right < 0 || top < 4)
    return -1;
  // the mark, on the rows top-4 and top-3 (bit = column)
  uint8 mark[2] = { 0, 0 };
  int mid = (left + right) / 2;
  if (kind == 0) {
    for (int col = left + 1; col < right; col++)
      mark[0] |= 1 << col;
    mark[1] = 1 << left | 1 << right;
  } else if (kind == 1) {
    mark[1] = 1 << left | 1 << right;
  } else if (kind == 2) {
    mark[0] = 1 << mid, mark[1] = 1 << (mid + 1);
  } else {
    mark[0] = 1 << (mid + 1), mark[1] = 1 << mid;
  }
  for (int row = 5; row < 16; row++)
    for (int col = 0; col < 8; col++) {
      int v = HdFx_GameGlyphPixel(g_font_data, g, row, col);
      if (v)
        Canvas_Pixel(cv, x + col, y + row, v == 1 ? 0x101018 : color);
    }
  // dark outline around the mark, as around the letters of the fonts
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < 2; i++)
      for (int col = 0; col < 8; col++) {
        if (!(mark[i] >> col & 1))
          continue;
        if (pass)
          Canvas_Pixel(cv, x + col, y + top - 4 + i, color);
        else
          for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++)
              Canvas_Pixel(cv, x + col + dx, y + top - 4 + i + dy, 0x101018);
      }
  return g_font_width[g];
}

// The fonts have one quotation mark, shaped as a closing one: an opening
// quotation mark (DrawText: at the start or after a space or a bracket) is
// drawn turned by half a turn
static bool g_quote_opens;

// Disegna un carattere e restituisce la sua larghezza (cv NULL: only the
// width)
static int DrawChar(Canvas *cv, int x, int y, uint32 c, uint32 color) {
  int m = Font_GlyphFor(c);
  bool turn = c == '"' && g_quote_opens;
  // con il testo moderno lo stesso font dei dialoghi (ombra in basso a destra)
  const uint16 *bits = NULL;
  int mw = g_menu_modern && m >= 0 ? HdText_ModernGlyph(m, &bits) : 0;
  if (mw) {
    // ink box of the glyph, for the half turn
    int top = 9, bottom = -1, left = mw, right = -1;
    for (int r = 0; r < 9; r++)
      for (int b = 0; b < mw; b++)
        if (bits[r] >> (mw - 1 - b) & 1)
          top = IntMin(top, r), bottom = IntMax(bottom, r), left = IntMin(left, b), right = IntMax(right, b);
    // the mark of an accented capital, in the two rows above the glyph
    const uint16 *above = turn ? NULL : HdText_ModernGlyphTop(m);
    for (int pass = 0; pass < 2; pass++)
      for (int r = above ? -2 : 0; r < 9; r++)
        for (int b = 0; b < mw; b++) {
          int sr = turn ? top + bottom - r : r, sb = turn ? left + right - b : b;
          uint16 row = r < 0 ? above[r + 2] : sr >= 0 && sr < 9 ? bits[sr] : 0;
          if (sb >= 0 && sb < mw && row >> (mw - 1 - sb) & 1)
            Canvas_Pixel(cv, x + b + (pass == 0), y + 4 + r + (pass == 0), pass ? color : 0x101018);
        }
    return mw + 1;
  }
  int aw = DrawAccented(cv, x, y, c, color);
  if (aw >= 0)
    return aw;
  int g = Font_GameGlyph(c, m);
  if (g < 0) {
    int w = DrawMadeGlyph(cv, x, y, c, color);
    if (w >= 0)
      return w;
  }
  if (g >= 0) {
    int w = g_font_width[g], first = 0, top = 0, bottom = 15, right = 7;
    // the quotation mark of the game fonts sits in the middle of a wide
    // cell: drawn without its empty columns, it touches the word it opens
    // or closes
    if (c == '"') {
      int left = 8, r = -1, t = 16, b = -1;
      for (int row = 0; row < 16; row++)
        for (int col = 0; col < 8; col++)
          if (HdFx_GameGlyphPixel(g_font_data, g, row, col) >= 1)
            left = IntMin(left, col), r = IntMax(r, col), t = IntMin(t, row), b = IntMax(b, row);
      if (r >= left)
        first = left, w = r - left + 2, right = r, top = t, bottom = b;
    }
    for (int row = 0; row < 16; row++) {
      for (int col = first; col < 8; col++) {
        int sr = turn ? top + bottom - row : row, sc = turn ? first + right - col : col;
        int v = sr >= 0 && sr < 16 && sc >= 0 && sc < 8 ? HdFx_GameGlyphPixel(g_font_data, g, sr, sc) : 0;
        if (v == 1)
          Canvas_Pixel(cv, x + col - first, y + row, 0x101018);
        else if (v >= 2)
          Canvas_Pixel(cv, x + col - first, y + row, color);
      }
    }
    // the arrows of the French and German fonts are two cells wide
    if ((c == 0x2191 || c == 0x2193) && g + 1 < g_font_count && HdText_ModernCode(g + 1) == 143) {
      for (int row = 0; row < 16; row++)
        for (int col = 0; col < 8; col++) {
          int v = HdFx_GameGlyphPixel(g_font_data, g + 1, row, col);
          if (v)
            Canvas_Pixel(cv, x + w + col, y + row, v == 1 ? 0x101018 : color);
        }
      w += g_font_width[g + 1];
    }
    return w;
  }
  const uint8 *f = Font_Fallback(c);
  for (int row = 0; row < 8; row++)
    for (int col = 0; col < 5; col++)
      if (f[row] >> (4 - col) & 1)
        Canvas_Pixel(cv, x + col, y + 5 + row, color);
  return 7;
}

static int TextWidth(const char *s) {
  int w = 0;
  while (*s)
    w += DrawChar(NULL, 0, 0, Utf8Next(&s), 0);
  return w;
}

// Forma breve delle voci piu' lunghe, per quando il pannello e' stretto (4:3)
// (of the values too; %s = LT and RT, named as on the pad used last)
static const char *ShortLabel(const char *s) {
  static const char *const kShort[][2] = {
    { "Specchio verso il Mondo delle Tenebre", "Specchio verso M. delle Tenebre" },
    { "Negozi del Mondo delle Tenebre come su GBA", "Negozi Tenebre come su GBA" },
    { "Tiendas del Mundo de las Tinieblas como en GBA", "Tiendas M. de las Tinieblas GBA" },
    { "Bagliore degli strumenti ricevuti", "Bagliore strumenti ricevuti" },
    { "Musiche come A Link Between Worlds", "Musiche come ALBW" },
    { "Music as in A Link Between Worlds", "Music as in ALBW" },
    { "M\xc3\xbasica como en A Link Between Worlds", "M\xc3\xbasica como en ALBW" },
    { "Espejo al Mundo de las Tinieblas", "Espejo al M. de las Tinieblas" },
    { "Brillo de los objetos recibidos", "Brillo objetos recibidos" },
    { "Aspecto de las ilustraciones oficiales", "Aspecto ilustraciones oficiales" },
    { "Miroir vers le Monde des T\xc3\xa9n\xc3\xa8" "bres", "Miroir vers M. des T\xc3\xa9n\xc3\xa8" "bres" },
    { "Boutiques du Monde des T\xc3\xa9n\xc3\xa8" "bres comme GBA", "Boutiques M. des T\xc3\xa9n\xc3\xa8" "bres GBA" },
    { "Aspect des illustrations officielles", "Illustrations officielles" },
    { "Les objets rechargent les r\xc3\xa9serves", "Objets rechargent r\xc3\xa9serves" },
    { "Musiques comme A Link Between Worlds", "Musiques comme ALBW" },
    { "Shops der Schattenwelt wie auf GBA", "Schattenwelt-Shops wie GBA" },
    { "Leuchten erhaltener Gegenst\xc3\xa4nde", "Leuchten neuer Gegenst\xc3\xa4nde" },
    { "Unsch\xc3\xa4rfe hinter Men\xc3\xbcs und Dialogen", "Unsch\xc3\xa4rfe hinter Men\xc3\xbcs" },
    { "Musik wie in A Link Between Worlds", "Musik wie in ALBW" },
    { "Verbesserter Mode 7", "Mode 7" },
    { "Mode 7 am\xc3\xa9lior\xc3\xa9", "Mode 7" },
    { "Rembobiner", "Rembob." },
    { "Rebobinar", "Rebob." },
    { "Strudel von Zoras unterscheiden", "Strudel anders als Zoras" },
    { "Aktion f\xc3\xbcr Speicherplatz", "Aktion" },
    { "Gegenstand wechseln mit %s und %s", "Gegenstand wechseln: %s/%s" },
    { "%s/%s nur f\xc3\xbcr erste 4 Gegenst\xc3\xa4nde", "%s/%s nur f\xc3\xbcr die ersten 4" },
    { "%s/%s solo en los 4 primeros objetos", "%s/%s solo los 4 primeros" },
    { "%s/%s sur les 4 premiers objets", "%s/%s sur les 4 premiers" },
    { "Mapa como A Link Between Worlds", "Mapa como ALBW" },
    { "Map like A Link Between Worlds", "Map like ALBW" },
    { "Karte wie A Link Between Worlds", "Karte wie ALBW" },
    { "Shader Four Swords Adventures", "Shader FSA" },
    { "Blur behind menus and dialogues", "Blur behind menus" },
    { "Limit L/R switch to first 4 items", "L/R switch: first 4 only" },
    { "Limit %s/%s switch to first 4 items", "%s/%s switch: first 4 only" },
    { "Mappa come A Link Between Worlds", "Mappa come ALBW" },
    { "Schermo intero senza bordi", "Senza bordi" },
    { "Schermo intero esclusivo", "Esclusivo" },
    { "Menu opzioni", "Menu" },
    { "Cambio strumenti con %s e %s", "Cambio strumenti: %s e %s" },
    { "%s/%s solo sui primi 4 strumenti", "%s/%s solo sui primi 4" },
    { "Shadows of characters and enemies", "Character and enemy shadows" },
    { "Borderless fullscreen", "Borderless" },
    { "Options menu", "Menu" },
    { "Desenfoque tras men\xc3\xbas y di\xc3\xa1logos", "Desenfoque tras men\xc3\xbas" },
    { "Sombras de personajes y enemigos", "Sombras personajes y enemigos" },
    { "L/R solo en los 4 primeros objetos", "L/R solo los 4 primeros" },
    { "R\xc3\xa1pida manteniendo A o B", "R\xc3\xa1pida con A o B" },
    { "Pantalla completa sin bordes", "Sin bordes" },
    { "Pantalla completa exclusiva", "Exclusiva" },
    { "Men\xc3\xba de opciones", "Men\xc3\xba" },
    { "Flou derri\xc3\xa8re menus et dialogues", "Flou derri\xc3\xa8re les menus" },
    { "Ombres des personnages et ennemis", "Ombres personnages, ennemis" },
    { "Carte comme A Link Between Worlds", "Carte comme ALBW" },
    { "Page blanche (CRT)", "Page blanche" },
    { "Vibrations de la manette", "Vibrations" },
    { "Action sur l'emplacement", "Action emplacement" },
    { "Plein \xc3\xa9" "cran sans bordure", "Sans bordure" },
    { "Plein \xc3\xa9" "cran exclusif", "Exclusif" },
    { "Menu des options", "Menu" },
    { "Wasser und Wasserf\xc3\xa4lle realistisch", "Realistisches Wasser" },
    { "Schatten von Figuren und Gegnern", "Figuren- und Gegnerschatten" },
    { "Gegenstand wechseln mit L und R", "Gegenstand wechseln: L/R" },
    { "L/R nur f\xc3\xbcr erste 4 Gegenst\xc3\xa4nde", "L/R nur f\xc3\xbcr die ersten 4" },
    { "L- und R-Knopf f\xc3\xbcr Gegenst\xc3\xa4nde", "L und R f\xc3\xbcr Gegenst\xc3\xa4nde" },
    { "Schwert, Gegenst\xc3\xa4nde wie auf GBA", "Schwert usw. wie auf GBA" },
    { "Gegenst\xc3\xa4nde f\xc3\xbcllen Vorr\xc3\xa4te auf", "Gegenst\xc3\xa4nde f\xc3\xbcllen Vorr\xc3\xa4te" },
    { "Geschwindigkeit", "Tempo" },
    { "Schnell mit gehaltenem A oder B", "Schnell mit A oder B" },
    { "Optionsmen\xc3\xbc", "Men\xc3\xbc" },
    { "Zur\xc3\xbc" "ckspulen", "R\xc3\xbc" "cklauf" },
    { "Zoom: ingrandisci", "Zoom +" }, { "Zoom: riduci", "Zoom -" },
    { "Zoom: acercar", "Zoom +" }, { "Zoom: alejar", "Zoom -" },
    { "Zoom avant", "Zoom +" }, { "Zoom arri\xc3\xa8re", "Zoom -" },
    { "Zoom: vergr\xc3\xb6\xc3\x9f" "ern", "Zoom +" }, { "Zoom: verkleinern", "Zoom -" },
  };
  for (int i = 0; i < countof(kShort); i++)
    if (strcmp(s, kShort[i][0]) == 0)
      return kShort[i][1];
  static char buf[64];
  for (int i = 0; i < countof(kShort); i++) {
    if (!strstr(kShort[i][0], "%s"))
      continue;
    const char *lt = Host_PadButtonLabel(kGamepadBtn_LT), *rt = Host_PadButtonLabel(kGamepadBtn_RT);
    snprintf(buf, sizeof(buf), kShort[i][0], lt, rt);
    if (strcmp(s, buf) == 0) {
      snprintf(buf, sizeof(buf), kShort[i][1], lt, rt);
      return buf;
    }
  }
  return s;
}

// The space a value takes beside its label: 8 pixels between them, the left
// arrow too when it has the arrows. The ">" of a page has its own column
static int ValueRoom(const char *value, bool choice) {
  return !value[0] || !strcmp(value, ">") ? 0 : TextWidth(value) + 8 + (choice ? TextWidth("<") : 0);
}

// Every row of the menu: label and value in room pixels without touching. The
// short form of the label first, then that of the value, then a smaller gap
// between key and button; what is still too long is cut with "..."
static void FitRow(MenuItem *it, int room, bool choice) {
  for (int step = 0; TextWidth(it->label) + ValueRoom(it->value, choice) > room; step++) {
    if (step < 2) {
      char *s = step ? it->value : it->label, buf[64];
      snprintf(buf, sizeof(buf), "%s", ShortLabel(s));
      memcpy(s, buf, sizeof(buf));
    } else if (step == 2) {
      char *gap = strstr(it->value, "   -   ");
      if (gap)
        memmove(gap, gap + 2, strlen(gap + 2) + 1), memmove(gap + 3, gap + 5, strlen(gap + 5) + 1);
    } else {
      // one letter less (all the bytes of an accented one) before the dots
      int n = (int)strlen(it->label);
      if (step > 3)
        n -= 3;
      n = IntMin(n, (int)sizeof(it->label) - 4);
      do n--; while (n > 0 && (it->label[n] & 0xc0) == 0x80);
      if (n <= 0)
        break;
      memcpy(it->label + n, "...", 4);
    }
  }
}

// Where to break a text wider than maxw: before the part in brackets, or at the
// last space that fits; 0 if it stays on one line
static int BreakAt(const char *s, int maxw) {
  if (TextWidth(s) <= maxw)
    return 0;
  const char *p = strstr(s, "  (");
  if (p)
    return (int)(p - s);
  char line[160];
  int at = 0;
  for (int i = 0; s[i] && i < (int)sizeof(line) - 1; i++) {
    line[i] = s[i], line[i + 1] = 0;
    if (s[i + 1] == ' ' && TextWidth(line) <= maxw)
      at = i + 1;
  }
  return at;
}

// The first line of a text at most maxw pixels wide goes to line; returns the
// second, empty if one is enough
static const char *TwoLines(const char *s, int maxw, char *line, size_t size) {
  int at = BreakAt(s, maxw);
  snprintf(line, size, "%s", s);
  if (!at)
    return "";
  if (at < (int)size)
    line[at] = 0;
  for (s += at; *s == ' '; s++) {}
  return s;
}

static int DrawText(Canvas *cv, int x, int y, const char *s, uint32 color) {
  uint32 prev = ' ';
  while (*s) {
    uint32 c = Utf8Next(&s);
    g_quote_opens = prev == ' ' || prev == '(';
    x += DrawChar(cv, x, y, c, color);
    prev = c;
  }
  g_quote_opens = false;
  return x;
}

// ---------------------------------------------------------------------------
// Salvataggi

static void QuickSlotName(int i, char *buf, size_t size) {
  snprintf(buf, size, "saves/save%d.sav", i);
}

static bool FileTime(const char *name, time_t *t) {
  struct stat st;
  if (stat(name, &st) != 0)
    return false;
  *t = st.st_mtime;
  return true;
}

static void FormatFileTime(const char *name, char *buf, size_t size) {
  time_t t;
  if (!FileTime(name, &t)) {
    snprintf(buf, size, "%s", Tr("vuoto"));
    return;
  }
  struct tm *tm = localtime(&t);
  if (HudIt_Active())
    snprintf(buf, size, "%02d.%02d  ore %02d.%02d", tm->tm_mday, tm->tm_mon + 1, tm->tm_hour, tm->tm_min);
  else if (HudDe_Active())
    snprintf(buf, size, "%02d.%02d.  %02d:%02d", tm->tm_mday, tm->tm_mon + 1, tm->tm_hour, tm->tm_min);
  else
    snprintf(buf, size, "%02d/%02d  %02d:%02d", tm->tm_mday, tm->tm_mon + 1, tm->tm_hour, tm->tm_min);
}

// Rewind held (main.c): its card stays on screen while the game goes back
static bool g_rewinding;
void HdMenu_SetRewinding(bool on) {
  g_rewinding = on;
}

void HdMenu_ShowMessage(const char *msg) {
  snprintf(g_message, sizeof(g_message), "%s", Tr(msg));
  g_message_timer = 150;
  g_message_menu = g_menu_open;
}

void HdMenu_ShowAchievement(const char *name) {
  if (g_ach_count == kAchQueue)
    return;
  snprintf(g_ach_names[g_ach_count++], sizeof(g_ach_names[0]), "%s", name);
  if (g_ach_count == 1) {
    g_ach_timer = kAchFrames;
    HdChime_Play(kChime_Achievement);  // our own chime (hd_chime.c)
  }
}

// drawn: false for the game frames the turbo does not show: the messages and
// the achievement cards stay on the screen their time also with it
void HdMenu_AfterFrame(bool drawn) {
  UpdateDungeonName();
  if (drawn && g_message_timer)
    g_message_timer--;
  HdAch_Frame();
  HdStats_Frame();
  if (drawn && g_ach_count && --g_ach_timer <= 0) {
    g_ach_count--;
    memmove(g_ach_names, g_ach_names + 1, sizeof(g_ach_names[0]) * g_ach_count);
    if (g_ach_count) {
      g_ach_timer = kAchFrames;
      HdChime_Play(kChime_Achievement);
    }
  }
}

static void QuickSlotAction(int slot) {
  char name[64];
  time_t t;
  QuickSlotName(slot, name, sizeof(name));
  if (!g_slot_action_save && !FileTime(name, &t)) {
    HdMenu_ShowMessage("Lo slot \xc3\xa8 vuoto");
    return;
  }
  ZeldaApuLock();
  SaveLoadSlot(g_slot_action_save ? kSaveLoad_Save : kSaveLoad_Load, slot);
  ZeldaApuUnlock();
  char msg[64];
  snprintf(msg, sizeof(msg), Tr(g_slot_action_save ? "Salvato nello slot %d" : "Slot %d caricato"), slot + 1);
  HdMenu_ShowMessage(msg);
  if (!g_slot_action_save) {
    HdMenu_Close();
  }
}

// ---------------------------------------------------------------------------
// Impostazioni

// The MSU version kept while the MSU is off (written again on turning it on)
static uint8 g_msu_version = kMsuEnabled_Msu;

// Options the game reads only when it starts: the menu changes g_next, for the ini, and
// g_started keeps what the game started with
typedef struct StartOptions {
  uint8 aspect, render;  // index in kAspects, kRenders
  bool extend_y, unchanged_sprites, no_visual_fixes, ppu;
} StartOptions;
static StartOptions g_started, g_next;
static bool g_scale_dirty;
static const char *const kAspects[5][2] = {
  { "4:3", "Normale (4:3)" }, { "3:2", "Portatile / tablet (3:2)" }, { "16:9", "Panoramico (16:9)" }, { "16:10", "Steam Deck (16:10)" }, { "18:9", "Ultrapanoramico (18:9)" },
};
static const char *const kRenders[3][2] = { { "SDL", "SDL (predefinito)" }, { "SDL-Software", "SDL-Software" }, { "OpenGL", "OpenGL" } };

// The cheats, in the order of the launcher: the first four work with their key
static const struct { const char *ini, *label; bool *on; } kCheats[] = {
  { "NoClip", "Attraversi i muri", &g_config.cheats.no_clip },
  { "KillLink", "Morte istantanea", &g_config.cheats.kill_link },
  { "Refill", "Riempi al massimo cuori e magia", &g_config.cheats.refill },
  { "GiveKey", "Dai una chiave", &g_config.cheats.give_key },
  { "OneHitKill", "Uccisione istantanea", &g_config.cheats.one_hit_kill },
  { "InfiniteLife", "Vita infinita", &g_config.cheats.infinite_life },
  { "InfiniteMagic", "Magia infinita", &g_config.cheats.infinite_magic },
  { "InfiniteRupees", "Rupie infinite", &g_config.cheats.infinite_rupees },
  { "InfiniteBombs", "Bombe infinite", &g_config.cheats.infinite_bombs },
  { "InfiniteArrows", "Frecce infinite", &g_config.cheats.infinite_arrows },
};
enum { kCheatsWithKey = 4 };

// At start-up: text speed from the ini. The effects read g_config directly,
// so the menu changes them without copies
void HdMenu_ApplyConfig() {
  g_text_speed = g_config.text_speed;
  if (g_config.enable_msu)
    g_msu_version = g_config.enable_msu;
  StartOptions *o = &g_started;
  for (int i = 0; i < countof(kAspects); i++)
    if (!strcmp(kAspects[i][0], g_config.aspect_name))
      o->aspect = i;
  o->render = g_config.output_method == kOutputMethod_SDL ? 0 : g_config.output_method == kOutputMethod_SDLSoftware ? 1 : 2;
  o->extend_y = g_config.extend_y;
  o->unchanged_sprites = g_config.unchanged_sprites;
  o->no_visual_fixes = g_config.no_visual_fixes;
  o->ppu = g_config.new_renderer;
  g_next = g_started;
}

static const char *Tr(const char *it) {
  static const char *const kTr[][2] = {
    // the launcher's words for the options of its General, Graphics, Cheats and Advanced pages
    { "Scala della finestra", "Window scaling" },
    { "Metodo di rendering", "Render method" },
    { "SDL (predefinito)", "SDL (Default)" },
    { "PPU SNES ottimizzata", "Optimized SNES PPU" },
    { "Niente ritardo dei frame", "Disable frame delay" },
    { "Proporzioni", "Aspect ratio" },
    { "Normale (4:3)", "Normal (4:3)" },
    { "Portatile / tablet (3:2)", "Laptop / tablet (3:2)" },
    { "Panoramico (16:9)", "Widescreen (16:9)" },
    { "Steam Deck (16:10)", "Steam Deck (16:10)" },
    { "Ultrapanoramico (18:9)", "Ultrawide (18:9)" },
    { "Estendi Y", "Extend Y" },
    { "Compatibilit\xc3\xa0", "Compatibility" },
    { "Niente limite degli sprite", "No sprite limit" },
    { "Sprite invariati", "Unchanged sprites" },
    { "Niente correzioni grafiche", "No visual fixes" },
    { "Avanzate", "Advanced" },
    { "Trucchi", "Cheats" },
    { "Trucchi con un tasto", "Cheats with a key" },
    { "Sempre attivi", "Always active" },
    { "Attraversi i muri", "Walk through walls" },
    { "Morte istantanea", "Instant death" },
    { "Riempi al massimo cuori e magia", "Fill hearts and magic" },
    { "Dai una chiave", "Give one key" },
    { "Uccisione istantanea", "Instant kill" },
    { "Vita infinita", "Infinite life" },
    { "Magia infinita", "Infinite magic" },
    { "Rupie infinite", "Infinite rupees" },
    { "Bombe infinite", "Infinite bombs" },
    { "Frecce infinite", "Infinite arrows" },
    { "Obiettivo ottenuto!", "Achievement unlocked!" },
    { "Obiettivi", "Achievements" },
    { "Storia", "Story" },
    { "Strumenti ed equipaggiamento", "Items and equipment" },
    { "Segreti e sfide", "Secrets and challenges" },
    { "Transizioni veloci", "Fast transitions" },
    { "Mondo continuo", "Continuous world" },
    { "HUD moderno", "Modern HUD" },
    { "Menu strumenti moderno", "Modern item menu" },
    { "Nomi dei labirinti", "Dungeon names" },
    { "Tasto X per gli strumenti", "X button for items" },
    { "Cambio strumenti con L e R", "Switch items with L and R" },
    { "Tasti L e R per gli strumenti", "L and R buttons for items" },
    { "Spada e strumenti come su GBA", "Sword and items as on GBA" },
    { "Strumenti riempiono le risorse", "Items refill resources" },
    { "Pozione d'oro", "Gold Medicine" },
    { "Bruciare e congelare", "Burn and freeze interaction" },
    { "Inventario esteso", "Extended inventory" },
    { "Mappa migliorata", "Improved map" },
    { "Mappa dei labirinti migliorata", "Improved dungeon map" },
    { "Mappa dei labirinti moderna", "Modern dungeon map" },
    { "Mappa progressiva", "Progressive map" },
    { "Sterzata durante la corsa", "Allow turning while dashing" },
    { "Pi\xc3\xb9 bombe attive", "More active bombs" },
    { "Evidenzia risorse al massimo", "Indicate max resources" },
    { "Niente bip con pochi cuori", "Disable low heart beep" },
    { "Salva stato cuori e magia", "Save hearts and magic state" },
    { "Punto di volo 9", "Bird travel point 9" },
    { "Specchio verso il Mondo delle Tenebre", "Mirror teleports to Dark World" },
    { "Correzioni minori varie", "Miscellaneous minor fixes" },
    { "Correzioni maggiori", "Game changing bug fixes" },
    { "Correzioni varie GBA", "Various GBA fixes" },
    { "L/R solo sui primi 4 strumenti", "Limit L/R switch to first 4 items" },
    { "Cambio strumenti con %s e %s", "Switch items with %s and %s" },
    { "%s/%s solo sui primi 4 strumenti", "Limit %s/%s switch to first 4 items" },
    { "Borsa pi\xc3\xb9 grande", "Larger wallet" },
    { "Su", "Up" },
    { "Gi\xc3\xb9", "Down" },
    { "Sinistra", "Left" },
    { "Destra", "Right" },
    { "Spenta", "Off" },
    { "Leggera", "Light" },
    { "Media", "Medium" },
    { "Forte", "Strong" },
    { "Originale", "Original" },
    { "Veloce tenendo A o B", "Fast holding A or B" },
    { "Istantanea", "Instant" },
    { "Grafica", "Graphics" },
    { "Gioco", "Game" },
    { "Strumenti", "Items" },
    { "Controlli", "Controls" },
    { "Salvataggi", "Saves" },
    { "Opzioni", "Options" },
    { "Riprendi", "Resume" },
    { "Esci dal gioco", "Quit game" },
    { "Schermo intero", "Fullscreen" },
    { "Mode7 migliorato", "Enhanced Mode7" },
    { "Triforza e cristalli in 3D", "3D Triforce and crystals" },
    { "Musiche come A Link Between Worlds", "Music as in A Link Between Worlds" },
    { "Mostra FPS", "Show FPS" },
    { "Testo nitido nei dialoghi", "Sharp dialogue text" },
    { "Testo moderno", "Modern text" },
    { "Fluidit\xc3\xa0 oltre i 60 Hz", "Smoothness above 60 Hz" },
    { "Illuminazione dinamica", "Dynamic lighting" },
    { "Calore e fiamme", "Heat and flames effect" },
    { "Raggi del sole dalle finestre", "Sun rays from windows" },
    { "Bagliore degli strumenti ricevuti", "Glow on received items" },
    { "Pioggia e lampi migliorati", "Improved rain and lightning" },
    { "Meno flash VC", "Fewer flashes (VC)" },
    { "Meno flash GBA", "Fewer flashes (GBA)" },
    { "Nebbia migliorata", "Improved fog" },
    { "Acqua e cascate realistiche", "Realistic water and waterfalls" },
    { "Sfocatura dietro menu e dialoghi", "Blur behind menus and dialogues" },
    { "Ombre di personaggi e nemici", "Shadows of characters and enemies" },
    { "Cerchio di transizione morbido", "Soft transition circle" },
    { "Suggerimenti dei tasti", "Button hints" },
    { "Vortici distinti dagli Zora", "Tell whirlpools from Zoras" },
    { "Stanza sotto le buche", "Room below in pits" },
    { "Link biondo", "Blond Link" },
    { "Frecce piantate nei muri", "Arrows stuck in walls" },
    { "Giravolta Tornado", "Hurricane Spin" },
    { "Strumenti come FSA", "Items as in FSA" },
    { "Rocce incantate", "Enchanted rocks" },
    { "Danni dei nemici come su GBA", "Enemy damage as on GBA" },
    { "Velocit\xc3\xa0", "Speed" },
    { "Generale", "General" },
    { "Schermo", "Screen" },
    { "Stile e colori", "Style and colors" },
    { "Finestra", "Window" },
    { "Prestazioni", "Performance" },
    { "HUD", "HUD" },
    { "Labirinti", "Dungeons" },
    { "Uscita", "Output" },
    { "Musica e suoni", "Music and sounds" },
    { "Aspetto HD", "HD look" },
    { "Effetti", "Effects" },
    { "Mondo e transizioni", "World and transitions" },
    { "Difficolt\xc3\xa0", "Difficulty" },
    { "Modalit\xc3\xa0 eroica", "Hero Mode" },
    { "Dialoghi", "Dialogue" },
    { "Mappe", "Maps" },
    { "Interfaccia", "Interface" },
    { "Salvataggi e avvio", "Saves and start" },
    { "Selezione degli strumenti", "Item selection" },
    { "Movimento e viaggi", "Movement and travel" },
    { "Interazione con l'ambiente", "World interaction" },
    { "Strumenti e combattimento", "Items and combat" },
    { "Correzioni", "Bug fixes" },
    { "Lingua", "Language" },
    { "(al riavvio)", "(on restart)" },
    { "Menu opzioni", "Options menu" },
    { "Ripristina tasti predefiniti", "Restore default keys" },
    { "Riavvolgi", "Rewind" },
    { "Zoom: ingrandisci", "Zoom in" },
    { "Zoom: riduci", "Zoom out" },
    { "Riavvolgimento", "Rewinding" },
    { "Vibrazione del controller", "Controller rumble" },
    { "Azione sugli slot", "Slot action" },
    { "Salva", "Save" },
    { "Carica", "Load" },
    { "vuoto", "empty" },
    { "S\xc3\xac", "Yes" },
    { "Lo slot \xc3\xa8 vuoto", "The slot is empty" },
    { "Salvato nello slot %d", "Saved to slot %d" },
    { "Slot %d caricato", "Slot %d loaded" },
    { "Tasti predefiniti ripristinati", "Default keys restored" },
    { "Scegli", "Select" },
    { "Conferma", "Confirm" },
    { "Indietro", "Back" },
    { "Scegli e cambia", "Select and change" },
    { "Chiudi", "Close" },
    { "Segnalino", "Marker" },
    { "Centra su Link", "Center on Link" },
    { "Veloce", "Fast" },
    { "Riduci", "Zoom out" },
    { "Ingrandisci", "Zoom in" },
    { "Cambia piano", "Change floor" },
    { "Croce", "D-pad" },
    { "Frecce", "Arrows" },
    { "Prigione del castello", "Sewers" },
    { "Castello di Hyrule", "Hyrule Castle" },
    { "Palazzo dell'Est", "Eastern Palace" },
    { "Castello di Sabbia", "Desert Palace" },
    { "Sala superiore del castello", "Agahnim's Tower" },
    { "Dedalo d'Acqua", "Swamp Palace" },
    { "Palazzo Cupo", "Dark Palace" },
    { "Malapalude", "Misery Mire" },
    { "Bosco d'Ossa", "Skull Woods" },
    { "Forte Ghiaccio", "Ice Palace" },
    { "Torre sul Monte", "Tower of Hera" },
    { "Tana dei Ladroni", "Thieves' Town" },
    { "Rocca Tartaruga", "Turtle Rock" },
    { "Torre di Ganon", "Ganon's Tower" },
    { "Premi il nuovo tasto o pulsante  (Esc o Back annulla)", "Press the new key or button  (Esc or Back cancels)" },
    { "Premi il nuovo tasto  (Canc toglie il tasto, Esc annulla)", "Press the new key  (Delete removes the key, Esc cancels)" },
    { "Premi il nuovo tasto o pulsante  (Canc toglie il tasto, Esc annulla)", "Press the new key or button  (Delete removes the key, Esc cancels)" },
    { "Tasto %s gi\xc3\xa0 usato da %s", "Key %s already used by %s" },
    { "Segnalino tolto", "Marker removed" },
    { "Troppi segnalini, togline qualcuno", "Too many markers, remove some" },
    { "Segnalino aggiunto", "Marker added" },
    { "Mondo continuo acceso dal salvataggio", "Continuous world turned on by the save" },
    { "Mondo continuo spento dal salvataggio", "Continuous world turned off by the save" },
    { "Modalit\xc3\xa0 schermo", "Display mode" },
    { "Schermo intero senza bordi", "Borderless fullscreen" },
    { "Schermo intero esclusivo", "Fullscreen" },
    { "Prestazioni nel titolo", "Performance in title" },
    { "Aspetto dei disegni ufficiali", "Official artwork look" },
    { "Titolo \"La Triforza delle Dee\"", "Title \"Triforce of the Gods\"" },
    { "Mappa come A Link Between Worlds", "Map like A Link Between Worlds" },
    { "Negozi del Mondo delle Tenebre come su GBA", "Dark World shops as on GBA" },
    { "Forte Ghiaccio come su GBA", "Ice Palace as on GBA" },
    { "Palazzo Quadrispada", "Palace of the Four Sword" },
    { "Salta intro con un tasto", "Skip intro with a key" },
    { "Riprendi da dove avevi lasciato", "Resume where you left off" },
    { "Musica MSU", "MSU music" },
    { "Attiva MSU", "Enable MSU" },
    { "Versione MSU", "MSU version" },
    { "Volume MSU", "MSU volume" },
    { "Attiva audio", "Enable audio" },
    { "Frequenza", "Frequency" },
    { "Canali", "Channels" },
    { "Riprendi MSU", "Resume MSU" },
    { "Muto", "Mute" },
    { "Allarga", "Stretch" },
    { "Filtro lineare", "Linear filtering" },
    { "Nitido", "Sharp" },
    { "Sfocato", "Soft" },
    { "Pagina nera", "Black page" },
    { "Pagina bianca (CRT)", "White page (CRT)" },
    { "Attiva obiettivi", "Turn on achievements" },
  };
  // Spanish: the names of the GBA version (its dialogues and its ending), the
  // others as in the Spanish translation of pull request #2
  static const char *const kTrEs[][2] = {
    // the launcher's words for the options of its General, Graphics, Cheats and Advanced pages
    { "Scala della finestra", "Escala de la ventana" },
    { "Metodo di rendering", "M\xc3\xa9todo de renderizado" },
    { "SDL (predefinito)", "SDL (predeterminado)" },
    { "PPU SNES ottimizzata", "PPU SNES optimizada" },
    { "Niente ritardo dei frame", "Sin retardo de fotogramas" },
    { "Proporzioni", "Proporciones" },
    { "Normale (4:3)", "Normal (4:3)" },
    { "Portatile / tablet (3:2)", "Port\xc3\xa1til / tablet (3:2)" },
    { "Panoramico (16:9)", "Panor\xc3\xa1mico (16:9)" },
    { "Steam Deck (16:10)", "Steam Deck (16:10)" },
    { "Ultrapanoramico (18:9)", "Ultrapanor\xc3\xa1mico (18:9)" },
    { "Estendi Y", "Ampliar Y" },
    { "Compatibilit\xc3\xa0", "Compatibilidad" },
    { "Niente limite degli sprite", "Sin l\xc3\xadmite de sprites" },
    { "Sprite invariati", "Sprites sin cambios" },
    { "Niente correzioni grafiche", "Sin correcciones gr\xc3\xa1" "ficas" },
    { "Avanzate", "Avanzado" },
    { "Trucchi", "Trucos" },
    { "Trucchi con un tasto", "Trucos con una tecla" },
    { "Sempre attivi", "Siempre activos" },
    { "Attraversi i muri", "Atravesar muros" },
    { "Morte istantanea", "Muerte instant\xc3\xa1nea" },
    { "Riempi al massimo cuori e magia", "Llenar corazones y magia" },
    { "Dai una chiave", "Dar una llave" },
    { "Uccisione istantanea", "Muerte instant\xc3\xa1nea" },
    { "Vita infinita", "Vida infinita" },
    { "Magia infinita", "Magia infinita" },
    { "Rupie infinite", "Rupias infinitas" },
    { "Bombe infinite", "Bombas infinitas" },
    { "Frecce infinite", "Flechas infinitas" },
    { "Obiettivo ottenuto!", "Logro obtenido" },
    { "Obiettivi", "Logros" },
    { "Storia", "Historia" },
    { "Strumenti ed equipaggiamento", "Objetos y equipo" },
    { "Segreti e sfide", "Secretos y desaf\xc3\xados" },
    { "Transizioni veloci", "Transiciones r\xc3\xa1pidas" },
    { "Mondo continuo", "Mundo continuo" },
    { "HUD moderno", "HUD moderno" },
    { "Menu strumenti moderno", "Men\xc3\xba de objetos moderno" },
    { "Nomi dei labirinti", "Nombres de las mazmorras" },
    { "Tasto X per gli strumenti", "Bot\xc3\xb3n X para objetos" },
    { "Cambio strumenti con L e R", "Cambiar objetos con L y R" },
    { "Tasti L e R per gli strumenti", "Botones L y R para objetos" },
    { "Spada e strumenti come su GBA", "Espada y objetos como en GBA" },
    { "Strumenti riempiono le risorse", "Los objetos recargan recursos" },
    { "Pozione d'oro", "Poci\xc3\xb3n dorada" },
    { "Bruciare e congelare", "Interacci\xc3\xb3n de fuego y hielo" },
    { "Inventario esteso", "Inventario ampliado" },
    { "Mappa migliorata", "Mapa mejorado" },
    { "Mappa dei labirinti migliorata", "Mapa de mazmorras mejorado" },
    { "Mappa dei labirinti moderna", "Mapa de mazmorras moderno" },
    { "Mappa progressiva", "Mapa progresivo" },
    { "Sterzata durante la corsa", "Girar mientras se corre" },
    { "Pi\xc3\xb9 bombe attive", "M\xc3\xa1s bombas activas" },
    { "Evidenzia risorse al massimo", "Indicar recursos al m\xc3\xa1ximo" },
    { "Niente bip con pochi cuori", "Sin pitido de vida baja" },
    { "Salva stato cuori e magia", "Guardar corazones y magia" },
    { "Punto di volo 9", "Punto de viaje 9" },
    { "Specchio verso il Mondo delle Tenebre", "Espejo al Mundo de las Tinieblas" },
    { "Correzioni minori varie", "Correcciones menores varias" },
    { "Correzioni maggiori", "Correcciones importantes" },
    { "Correzioni varie GBA", "Correcciones varias de GBA" },
    { "L/R solo sui primi 4 strumenti", "L/R solo en los 4 primeros objetos" },
    { "Cambio strumenti con %s e %s", "Cambiar objetos con %s y %s" },
    { "%s/%s solo sui primi 4 strumenti", "%s/%s solo en los 4 primeros objetos" },
    { "Borsa pi\xc3\xb9 grande", "Cartera m\xc3\xa1s grande" },
    { "Su", "Arriba" },
    { "Gi\xc3\xb9", "Abajo" },
    { "Sinistra", "Izquierda" },
    { "Destra", "Derecha" },
    { "Spenta", "Apagado" },
    { "Leggera", "Suave" },
    { "Media", "Media" },
    { "Forte", "Fuerte" },
    { "Originale", "Original" },
    { "Veloce tenendo A o B", "R\xc3\xa1pida manteniendo A o B" },
    { "Istantanea", "Instant\xc3\xa1neo" },
    { "Grafica", "Gr\xc3\xa1" "ficos" },
    { "Gioco", "Juego" },
    { "Strumenti", "Objetos" },
    { "Controlli", "Controles" },
    { "Salvataggi", "Partidas" },
    { "Opzioni", "Opciones" },
    { "Riprendi", "Continuar" },
    { "Esci dal gioco", "Salir del juego" },
    { "Schermo intero", "Pantalla completa" },
    { "Mode7 migliorato", "Modo 7 mejorado" },
    { "Triforza e cristalli in 3D", "Trifuerza y cristales en 3D" },
    { "Musiche come A Link Between Worlds", "M\xc3\xbasica como en A Link Between Worlds" },
    { "Mostra FPS", "Mostrar FPS" },
    { "Testo nitido nei dialoghi", "Texto de di\xc3\xa1logo n\xc3\xadtido" },
    { "Testo moderno", "Texto moderno" },
    { "Fluidit\xc3\xa0 oltre i 60 Hz", "Fluidez por encima de 60 Hz" },
    { "Illuminazione dinamica", "Iluminaci\xc3\xb3n din\xc3\xa1mica" },
    { "Calore e fiamme", "Efecto de calor y llamas" },
    { "Raggi del sole dalle finestre", "Rayos de sol por las ventanas" },
    { "Bagliore degli strumenti ricevuti", "Brillo de los objetos recibidos" },
    { "Pioggia e lampi migliorati", "Lluvia y rel\xc3\xa1mpagos mejorados" },
    { "Meno flash VC", "Menos destellos (VC)" },
    { "Meno flash GBA", "Menos destellos (GBA)" },
    { "Nebbia migliorata", "Niebla mejorada" },
    { "Acqua e cascate realistiche", "Agua y cascadas realistas" },
    { "Sfocatura dietro menu e dialoghi", "Desenfoque tras men\xc3\xbas y di\xc3\xa1logos" },
    { "Ombre di personaggi e nemici", "Sombras de personajes y enemigos" },
    { "Cerchio di transizione morbido", "C\xc3\xadrculo de transici\xc3\xb3n suave" },
    { "Suggerimenti dei tasti", "Ayudas de botones" },
    { "Vortici distinti dagli Zora", "Distinguir remolinos de Zoras" },
    { "Stanza sotto le buche", "Habitaci\xc3\xb3n bajo los pozos" },
    { "Link biondo", "Link rubio" },
    { "Frecce piantate nei muri", "Flechas clavadas en las paredes" },
    { "Giravolta Tornado", "Giro hurac\xc3\xa1n" },
    { "Strumenti come FSA", "Objetos como en FSA" },
    { "Rocce incantate", "Rocas encantadas" },
    { "Danni dei nemici come su GBA", "Da\xc3\xb1o de enemigos como en GBA" },
    { "Velocit\xc3\xa0", "Velocidad" },
    { "Generale", "General" },
    { "Schermo", "Pantalla" },
    { "Stile e colori", "Estilo y colores" },
    { "Finestra", "Ventana" },
    { "Prestazioni", "Rendimiento" },
    { "HUD", "HUD" },
    { "Labirinti", "Mazmorras" },
    { "Uscita", "Salida" },
    { "Musica e suoni", "M\xc3\xbasica y sonidos" },
    { "Aspetto HD", "Aspecto HD" },
    { "Effetti", "Efectos" },
    { "Mondo e transizioni", "Mundo y transiciones" },
    { "Difficolt\xc3\xa0", "Dificultad" },
    { "Modalit\xc3\xa0 eroica", "Modo H\xc3\xa9roe" },
    { "Dialoghi", "Di\xc3\xa1logos" },
    { "Mappe", "Mapas" },
    { "Interfaccia", "Interfaz" },
    { "Salvataggi e avvio", "Partidas e inicio" },
    { "Selezione degli strumenti", "Selecci\xc3\xb3n de objetos" },
    { "Movimento e viaggi", "Movimiento y viaje" },
    { "Interazione con l'ambiente", "Interacci\xc3\xb3n con el entorno" },
    { "Strumenti e combattimento", "Objetos y combate" },
    { "Correzioni", "Correcciones" },
    { "Lingua", "Idioma" },
    { "(al riavvio)", "(al reiniciar)" },
    { "Menu opzioni", "Men\xc3\xba de opciones" },
    { "Ripristina tasti predefiniti", "Restaurar teclas predeterminadas" },
    { "Riavvolgi", "Rebobinar" },
    { "Zoom: ingrandisci", "Zoom: acercar" },
    { "Zoom: riduci", "Zoom: alejar" },
    { "Riavvolgimento", "Rebobinando" },
    { "Vibrazione del controller", "Vibraci\xc3\xb3n del mando" },
    { "Azione sugli slot", "Acci\xc3\xb3n en la ranura" },
    { "Salva", "Guardar" },
    { "Carica", "Cargar" },
    { "vuoto", "vac\xc3\xado" },
    { "S\xc3\xac", "S\xc3\xad" },
    { "Lo slot \xc3\xa8 vuoto", "La ranura est\xc3\xa1 vac\xc3\xad" "a" },
    { "Salvato nello slot %d", "Guardado en la ranura %d" },
    { "Slot %d caricato", "Ranura %d cargada" },
    { "Tasti predefiniti ripristinati", "Teclas predeterminadas restauradas" },
    { "Scegli", "Elegir" },
    { "Conferma", "Confirmar" },
    { "Indietro", "Atr\xc3\xa1s" },
    { "Scegli e cambia", "Elegir y cambiar" },
    { "Chiudi", "Cerrar" },
    { "Segnalino", "Marcador" },
    { "Centra su Link", "Centrar en Link" },
    { "Veloce", "R\xc3\xa1pido" },
    { "Riduci", "Alejar" },
    { "Ingrandisci", "Acercar" },
    { "Cambia piano", "Cambiar planta" },
    { "Croce", "Cruceta" },
    { "Frecce", "Flechas" },
    { "Prigione del castello", "Mazmorras del Castillo" },
    { "Castello di Hyrule", "Castillo de Hyrule" },
    { "Palazzo dell'Est", "Palacio del Este" },
    { "Castello di Sabbia", "Palacio del Desierto" },
    { "Sala superiore del castello", "Torre de Agahnim" },
    { "Dedalo d'Acqua", "Ruinas del Pantano" },
    { "Palazzo Cupo", "Palacio Oscuro" },
    { "Malapalude", "Gruta de las Marismas" },
    { "Bosco d'Ossa", "Bosque de Osamentas" },
    { "Forte Ghiaccio", "Palacio del Hielo" },
    { "Torre sul Monte", "Torre de la Monta\xc3\xb1" "a" },
    { "Tana dei Ladroni", "Cueva de los Bandidos" },
    { "Rocca Tartaruga", "Roca de la Tortuga" },
    { "Torre di Ganon", "Torre de Ganon" },
    { "Premi il nuovo tasto o pulsante  (Esc o Back annulla)", "Pulsa la nueva tecla o bot\xc3\xb3n  (Esc o Atr\xc3\xa1s cancela)" },
    { "Premi il nuovo tasto  (Canc toglie il tasto, Esc annulla)", "Pulsa la nueva tecla  (Supr la quita, Esc cancela)" },
    { "Premi il nuovo tasto o pulsante  (Canc toglie il tasto, Esc annulla)", "Pulsa la nueva tecla o bot\xc3\xb3n  (Supr la quita, Esc cancela)" },
    { "Tasto %s gi\xc3\xa0 usato da %s", "La tecla %s ya la usa %s" },
    { "Segnalino tolto", "Marcador eliminado" },
    { "Troppi segnalini, togline qualcuno", "Demasiados marcadores, elimina alguno" },
    { "Segnalino aggiunto", "Marcador a\xc3\xb1" "adido" },
    { "Mondo continuo acceso dal salvataggio", "El guardado activ\xc3\xb3 el mundo continuo" },
    { "Mondo continuo spento dal salvataggio", "El guardado desactiv\xc3\xb3 el mundo continuo" },
    { "Modalit\xc3\xa0 schermo", "Modo de pantalla" },
    { "Schermo intero senza bordi", "Pantalla completa sin bordes" },
    { "Schermo intero esclusivo", "Pantalla completa exclusiva" },
    { "Prestazioni nel titolo", "Rendimiento en el t\xc3\xadtulo" },
    { "Aspetto dei disegni ufficiali", "Aspecto de las ilustraciones oficiales" },
    { "Titolo \"La Triforza delle Dee\"", "T\xc3\xadtulo \"Trifuerza de los Dioses\"" },
    { "Mappa come A Link Between Worlds", "Mapa como A Link Between Worlds" },
    { "Negozi del Mondo delle Tenebre come su GBA", "Tiendas del Mundo de las Tinieblas como en GBA" },
    { "Forte Ghiaccio come su GBA", "Palacio del Hielo como en GBA" },
    { "Palazzo Quadrispada", "Palacio de la Espada Cu\xc3\xa1" "druple" },
    { "Salta intro con un tasto", "Saltar la intro con un bot\xc3\xb3n" },
    { "Riprendi da dove avevi lasciato", "Continuar donde lo dejaste" },
    { "Musica MSU", "M\xc3\xbasica MSU" },
    { "Attiva MSU", "Activar MSU" },
    { "Versione MSU", "Versi\xc3\xb3n MSU" },
    { "Volume MSU", "Volumen MSU" },
    { "Attiva audio", "Activar audio" },
    { "Frequenza", "Frecuencia" },
    { "Canali", "Canales" },
    { "Riprendi MSU", "Reanudar MSU" },
    { "Muto", "Silencio" },
    { "Allarga", "Estirar" },
    { "Filtro lineare", "Filtro lineal" },
    { "Nitido", "N\xc3\xadtido" },
    { "Sfocato", "Suave" },
    { "Pagina nera", "P\xc3\xa1gina negra" },
    { "Pagina bianca (CRT)", "P\xc3\xa1gina blanca (CRT)" },
    { "Attiva obiettivi", "Activar logros" },
    { "Volume", "Volumen" },
    { "Stereo", "Estéreo" },
    { "Buffer", "Bú" "fer" },
    { "Slot %d", "Ranura %d" },
  };
  // French: names from the dialogues of the official SNES PAL version (the
  // others coined in the same style); same order as kTrEs, then the words
  // that are the same in English
  static const char *const kTrFr[][2] = {
    // the launcher's words for the options of its General, Graphics, Cheats and Advanced pages
    { "Scala della finestra", "\xc3\x89" "chelle de la fen\xc3\xaatre" },
    { "Metodo di rendering", "M\xc3\xa9thode de rendu" },
    { "SDL (predefinito)", "SDL (par d\xc3\xa9" "faut)" },
    { "PPU SNES ottimizzata", "PPU SNES optimis\xc3\xa9" "e" },
    { "Niente ritardo dei frame", "Pas de d\xc3\xa9lai par image" },
    { "Proporzioni", "Proportions" },
    { "Normale (4:3)", "Normal (4:3)" },
    { "Portatile / tablet (3:2)", "Portable / tablette (3:2)" },
    { "Panoramico (16:9)", "Panoramique (16:9)" },
    { "Steam Deck (16:10)", "Steam Deck (16:10)" },
    { "Ultrapanoramico (18:9)", "Ultra-large (18:9)" },
    { "Estendi Y", "\xc3\x89tendre Y" },
    { "Compatibilit\xc3\xa0", "Compatibilit\xc3\xa9" },
    { "Niente limite degli sprite", "Pas de limite de sprites" },
    { "Sprite invariati", "Sprites inchang\xc3\xa9s" },
    { "Niente correzioni grafiche", "Pas de corrections visuelles" },
    { "Avanzate", "Avanc\xc3\xa9" },
    { "Trucchi", "Triches" },
    { "Trucchi con un tasto", "Triches avec une touche" },
    { "Sempre attivi", "Toujours actives" },
    { "Attraversi i muri", "Traverser les murs" },
    { "Morte istantanea", "Mort instantan\xc3\xa9" "e" },
    { "Riempi al massimo cuori e magia", "Remplir coeurs et magie" },
    { "Dai una chiave", "Donner une cl\xc3\xa9" },
    { "Uccisione istantanea", "\xc3\x89limination instantan\xc3\xa9" "e" },
    { "Vita infinita", "Vie infinie" },
    { "Magia infinita", "Magie infinie" },
    { "Rupie infinite", "Rubis infinis" },
    { "Bombe infinite", "Bombes infinies" },
    { "Frecce infinite", "Fl\xc3\xa8" "ches infinies" },
    { "Obiettivo ottenuto!", "Succ\xc3\xa8s d\xc3\xa9" "bloqu\xc3\xa9 !" },
    { "Obiettivi", "Succ\xc3\xa8s" },
    { "Storia", "Histoire" },
    { "Strumenti ed equipaggiamento", "Objets et \xc3\xa9quipement" },
    { "Segreti e sfide", "Secrets et d\xc3\xa9" "fis" },
    { "Transizioni veloci", "Transitions rapides" },
    { "Mondo continuo", "Monde continu" },
    { "HUD moderno", "HUD moderne" },
    { "Menu strumenti moderno", "Menu des objets moderne" },
    { "Nomi dei labirinti", "Noms des donjons" },
    { "Tasto X per gli strumenti", "Bouton X pour les objets" },
    { "Cambio strumenti con L e R", "Changer d'objet avec L et R" },
    { "Tasti L e R per gli strumenti", "Boutons L et R pour les objets" },
    { "Spada e strumenti come su GBA", "\xc3\x89p\xc3\xa9" "e et objets comme sur GBA" },
    { "Strumenti riempiono le risorse", "Les objets rechargent les r\xc3\xa9serves" },
    { "Pozione d'oro", "Potion dor\xc3\xa9" "e" },
    { "Bruciare e congelare", "Interaction feu et glace" },
    { "Inventario esteso", "Inventaire \xc3\xa9tendu" },
    { "Mappa migliorata", "Carte am\xc3\xa9lior\xc3\xa9" "e" },
    { "Mappa dei labirinti migliorata", "Plan des donjons am\xc3\xa9lior\xc3\xa9" },
    { "Mappa dei labirinti moderna", "Plan des donjons moderne" },
    { "Mappa progressiva", "Carte progressive" },
    { "Sterzata durante la corsa", "Tourner pendant la course" },
    { "Pi\xc3\xb9 bombe attive", "Plus de bombes actives" },
    { "Evidenzia risorse al massimo", "Signaler les r\xc3\xa9serves pleines" },
    { "Niente bip con pochi cuori", "Pas de bip si peu de coeurs" },
    { "Salva stato cuori e magia", "Sauver coeurs et magie" },
    { "Punto di volo 9", "Point d'envol 9" },
    { "Specchio verso il Mondo delle Tenebre", "Miroir vers le Monde des T\xc3\xa9n\xc3\xa8" "bres" },
    { "Correzioni minori varie", "Corrections mineures diverses" },
    { "Correzioni maggiori", "Corrections majeures" },
    { "Correzioni varie GBA", "Corrections diverses GBA" },
    { "L/R solo sui primi 4 strumenti", "L/R sur les 4 premiers objets" },
    { "Cambio strumenti con %s e %s", "Changer d'objet avec %s et %s" },
    { "%s/%s solo sui primi 4 strumenti", "%s/%s sur les 4 premiers objets" },
    { "Borsa pi\xc3\xb9 grande", "Bourse plus grande" },
    { "Su", "Haut" },
    { "Gi\xc3\xb9", "Bas" },
    { "Sinistra", "Gauche" },
    { "Destra", "Droite" },
    { "Spenta", "D\xc3\xa9sactiv\xc3\xa9" "e" },
    { "Leggera", "L\xc3\xa9g\xc3\xa8re" },
    { "Media", "Moyenne" },
    { "Forte", "Forte" },
    { "Originale", "Originale" },
    { "Veloce tenendo A o B", "Rapide en tenant A ou B" },
    { "Istantanea", "Instantan\xc3\xa9" "e" },
    { "Grafica", "Graphismes" },
    { "Gioco", "Jeu" },
    { "Strumenti", "Objets" },
    { "Controlli", "Commandes" },
    { "Salvataggi", "Sauvegardes" },
    { "Opzioni", "Options" },
    { "Riprendi", "Reprendre" },
    { "Esci dal gioco", "Quitter le jeu" },
    { "Schermo intero", "Plein \xc3\xa9" "cran" },
    { "Mode7 migliorato", "Mode 7 am\xc3\xa9lior\xc3\xa9" },
    { "Triforza e cristalli in 3D", "Triforce et cristaux en 3D" },
    { "Musiche come A Link Between Worlds", "Musiques comme A Link Between Worlds" },
    { "Mostra FPS", "Afficher les FPS" },
    { "Testo nitido nei dialoghi", "Texte net dans les dialogues" },
    { "Testo moderno", "Texte moderne" },
    { "Fluidit\xc3\xa0 oltre i 60 Hz", "Fluidit\xc3\xa9 au-del\xc3\xa0 de 60 Hz" },
    { "Illuminazione dinamica", "\xc3\x89" "clairage dynamique" },
    { "Calore e fiamme", "Chaleur et flammes" },
    { "Raggi del sole dalle finestre", "Rayons du soleil aux fen\xc3\xaatres" },
    { "Bagliore degli strumenti ricevuti", "\xc3\x89" "clat des objets re\xc3\xa7us" },
    { "Pioggia e lampi migliorati", "Pluie et \xc3\xa9" "clairs am\xc3\xa9lior\xc3\xa9s" },
    { "Meno flash VC", "Moins de flashs (VC)" },
    { "Meno flash GBA", "Moins de flashs (GBA)" },
    { "Nebbia migliorata", "Brouillard am\xc3\xa9lior\xc3\xa9" },
    { "Acqua e cascate realistiche", "Eau et cascades r\xc3\xa9" "alistes" },
    { "Sfocatura dietro menu e dialoghi", "Flou derri\xc3\xa8re menus et dialogues" },
    { "Ombre di personaggi e nemici", "Ombres des personnages et ennemis" },
    { "Cerchio di transizione morbido", "Cercle de transition doux" },
    { "Suggerimenti dei tasti", "Aide des boutons" },
    { "Vortici distinti dagli Zora", "Tourbillons distincts des Zora" },
    { "Stanza sotto le buche", "Salle sous les trous" },
    { "Link biondo", "Link blond" },
    { "Frecce piantate nei muri", "Fl\xc3\xa8" "ches plant\xc3\xa9" "es dans les murs" },
    { "Giravolta Tornado", "Attaque cyclone" },
    { "Strumenti come FSA", "Objets comme FSA" },
    { "Rocce incantate", "Pierres enchant\xc3\xa9" "es" },
    { "Danni dei nemici come su GBA", "D\xc3\xa9g\xc3\xa2ts ennemis comme sur GBA" },
    { "Velocit\xc3\xa0", "Vitesse" },
    { "Generale", "G\xc3\xa9n\xc3\xa9ral" },
    { "Schermo", "\xc3\x89" "cran" },
    { "Stile e colori", "Style et couleurs" },
    { "Finestra", "Fen\xc3\xaatre" },
    { "Prestazioni", "Performances" },
    { "HUD", "HUD" },
    { "Labirinti", "Donjons" },
    { "Uscita", "Sortie" },
    { "Musica e suoni", "Musique et sons" },
    { "Aspetto HD", "Aspect HD" },
    { "Effetti", "Effets" },
    { "Mondo e transizioni", "Monde et transitions" },
    { "Difficolt\xc3\xa0", "Difficult\xc3\xa9" },
    { "Modalit\xc3\xa0 eroica", "Mode difficile" },
    { "Dialoghi", "Dialogues" },
    { "Mappe", "Cartes" },
    { "Interfaccia", "Interface" },
    { "Salvataggi e avvio", "Sauvegardes et d\xc3\xa9marrage" },
    { "Selezione degli strumenti", "Choix des objets" },
    { "Movimento e viaggi", "D\xc3\xa9placements et voyages" },
    { "Interazione con l'ambiente", "Interaction avec le d\xc3\xa9" "cor" },
    { "Strumenti e combattimento", "Objets et combat" },
    { "Correzioni", "Corrections" },
    { "Lingua", "Langue" },
    { "(al riavvio)", "(au red\xc3\xa9marrage)" },
    { "Menu opzioni", "Menu des options" },
    { "Ripristina tasti predefiniti", "R\xc3\xa9tablir les touches par d\xc3\xa9" "faut" },
    { "Riavvolgi", "Rembobiner" },
    { "Zoom: ingrandisci", "Zoom avant" },
    { "Zoom: riduci", "Zoom arri\xc3\xa8re" },
    { "Riavvolgimento", "Rembobinage" },
    { "Vibrazione del controller", "Vibrations de la manette" },
    { "Azione sugli slot", "Action sur l'emplacement" },
    { "Salva", "Sauvegarder" },
    { "Carica", "Charger" },
    { "vuoto", "vide" },
    { "S\xc3\xac", "Oui" },
    { "Lo slot \xc3\xa8 vuoto", "L'emplacement est vide" },
    { "Salvato nello slot %d", "Sauvegard\xc3\xa9 dans l'emplacement %d" },
    { "Slot %d caricato", "Emplacement %d charg\xc3\xa9" },
    { "Tasti predefiniti ripristinati", "Touches par d\xc3\xa9" "faut r\xc3\xa9tablies" },
    { "Scegli", "Choisir" },
    { "Conferma", "Confirmer" },
    { "Indietro", "Retour" },
    { "Scegli e cambia", "Choisir et changer" },
    { "Chiudi", "Fermer" },
    { "Segnalino", "Marqueur" },
    { "Centra su Link", "Centrer sur Link" },
    { "Veloce", "Rapide" },
    { "Riduci", "R\xc3\xa9" "duire" },
    { "Ingrandisci", "Agrandir" },
    { "Cambia piano", "Changer d'\xc3\xa9tage" },
    { "Croce", "Croix" },
    { "Frecce", "Fl\xc3\xa8" "ches" },
    { "Prigione del castello", "Donjon du ch\xc3\xa2teau" },
    { "Castello di Hyrule", "Ch\xc3\xa2teau d'Hyrule" },
    { "Palazzo dell'Est", "Palais de l'Est" },
    { "Castello di Sabbia", "Palais du D\xc3\xa9sert" },
    { "Sala superiore del castello", "Tour du ch\xc3\xa2teau" },
    { "Dedalo d'Acqua", "Palais du Marais" },
    { "Palazzo Cupo", "Palais des T\xc3\xa9n\xc3\xa8" "bres" },
    { "Malapalude", "Bourbier Souffrance" },
    { "Bosco d'Ossa", "For\xc3\xaat de Squelettes" },
    { "Forte Ghiaccio", "Palais de Glace" },
    { "Torre sul Monte", "Tour de la Montagne" },
    { "Tana dei Ladroni", "Village des Bandits" },
    { "Rocca Tartaruga", "Rocher de la Tortue" },
    { "Torre di Ganon", "Tour de Ganon" },
    { "Premi il nuovo tasto o pulsante  (Esc o Back annulla)", "Nouvelle touche ou bouton  (\xc3\x89" "chap ou Retour annule)" },
    { "Premi il nuovo tasto  (Canc toglie il tasto, Esc annulla)", "Nouvelle touche  (Suppr l'efface, \xc3\x89" "chap annule)" },
    { "Premi il nuovo tasto o pulsante  (Canc toglie il tasto, Esc annulla)", "Nouvelle touche ou bouton  (Suppr l'efface, \xc3\x89" "chap annule)" },
    { "Tasto %s gi\xc3\xa0 usato da %s", "Touche %s d\xc3\xa9j\xc3\xa0 utilis\xc3\xa9" "e par %s" },
    { "Segnalino tolto", "Marqueur retir\xc3\xa9" },
    { "Troppi segnalini, togline qualcuno", "Trop de marqueurs, retires-en" },
    { "Segnalino aggiunto", "Marqueur ajout\xc3\xa9" },
    { "Mondo continuo acceso dal salvataggio", "La sauvegarde a activ\xc3\xa9 le monde continu" },
    { "Mondo continuo spento dal salvataggio", "La sauvegarde a d\xc3\xa9sactiv\xc3\xa9 le monde continu" },
    { "Modalit\xc3\xa0 schermo", "Mode d'affichage" },
    { "Schermo intero senza bordi", "Plein \xc3\xa9" "cran sans bordure" },
    { "Schermo intero esclusivo", "Plein \xc3\xa9" "cran exclusif" },
    { "Prestazioni nel titolo", "Performances dans le titre" },
    { "Aspetto dei disegni ufficiali", "Aspect des illustrations officielles" },
    { "Titolo \"La Triforza delle Dee\"", "Titre \"La Triforce des Dieux\"" },
    { "Mappa come A Link Between Worlds", "Carte comme A Link Between Worlds" },
    { "Negozi del Mondo delle Tenebre come su GBA", "Boutiques du Monde des T\xc3\xa9n\xc3\xa8" "bres comme GBA" },
    { "Forte Ghiaccio come su GBA", "Palais de Glace comme sur GBA" },
    { "Palazzo Quadrispada", "Palais de l'\xc3\x89p\xc3\xa9" "e de Quatre" },
    { "Salta intro con un tasto", "Passer l'intro avec une touche" },
    { "Riprendi da dove avevi lasciato", "Reprendre o\xc3\xb9 tu t'es arr\xc3\xaat\xc3\xa9" },
    { "Musica MSU", "Musique MSU" },
    { "Attiva MSU", "Activer MSU" },
    { "Versione MSU", "Version MSU" },
    { "Volume MSU", "Volume MSU" },
    { "Attiva audio", "Activer le son" },
    { "Frequenza", "Fr\xc3\xa9quence" },
    { "Canali", "Canaux" },
    { "Riprendi MSU", "Reprendre MSU" },
    { "Muto", "Muet" },
    { "Allarga", "\xc3\x89tirer" },
    { "Filtro lineare", "Filtrage lin\xc3\xa9" "aire" },
    { "Nitido", "Net" },
    { "Sfocato", "Doux" },
    { "Pagina nera", "Page noire" },
    { "Pagina bianca (CRT)", "Page blanche (CRT)" },
    { "Attiva obiettivi", "Activer les succ\xc3\xa8s" },
    { "No", "Non" },
    { "Stereo", "St\xc3\xa9r\xc3\xa9o" },
    { "Buffer", "Tampon" },
    { "Volume", "Volume" },
    { "Slot %d", "Emplacement %d" },
  };
  // German: names from the dialogues of the official SNES PAL version (the
  // others coined in the same style); same order as kTrFr
  static const char *const kTrDe[][2] = {
    // the launcher's words for the options of its General, Graphics, Cheats and Advanced pages
    { "Scala della finestra", "Fensterskalierung" },
    { "Metodo di rendering", "Rendering-Methode" },
    { "SDL (predefinito)", "SDL (Standard)" },
    { "PPU SNES ottimizzata", "Optimierte SNES-PPU" },
    { "Niente ritardo dei frame", "Keine Frame-Verz\xc3\xb6gerung" },
    { "Proporzioni", "Seitenverh\xc3\xa4ltnis" },
    { "Normale (4:3)", "Normal (4:3)" },
    { "Portatile / tablet (3:2)", "Laptop / Tablet (3:2)" },
    { "Panoramico (16:9)", "Breitbild (16:9)" },
    { "Steam Deck (16:10)", "Steam Deck (16:10)" },
    { "Ultrapanoramico (18:9)", "Ultrabreit (18:9)" },
    { "Estendi Y", "Y erweitern" },
    { "Compatibilit\xc3\xa0", "Kompatibilit\xc3\xa4t" },
    { "Niente limite degli sprite", "Kein Sprite-Limit" },
    { "Sprite invariati", "Unver\xc3\xa4nderte Sprites" },
    { "Niente correzioni grafiche", "Keine Grafikkorrekturen" },
    { "Avanzate", "Erweitert" },
    { "Trucchi", "Cheats" },
    { "Trucchi con un tasto", "Cheats per Taste" },
    { "Sempre attivi", "Immer aktiv" },
    { "Attraversi i muri", "Durch W\xc3\xa4nde gehen" },
    { "Morte istantanea", "Sofortiger Tod" },
    { "Riempi al massimo cuori e magia", "Herzen und Magie auff\xc3\xbcllen" },
    { "Dai una chiave", "Schl\xc3\xbcssel geben" },
    { "Uccisione istantanea", "Sofort besiegen" },
    { "Vita infinita", "Unendliches Leben" },
    { "Magia infinita", "Unendliche Magie" },
    { "Rupie infinite", "Unendlich Rubine" },
    { "Bombe infinite", "Unendlich Bomben" },
    { "Frecce infinite", "Unendlich Pfeile" },
    { "Obiettivo ottenuto!", "Erfolg freigeschaltet!" },
    { "Obiettivi", "Erfolge" },
    { "Storia", "Geschichte" },
    { "Strumenti ed equipaggiamento", "Gegenst\xc3\xa4nde und Ausr\xc3\xbcstung" },
    { "Segreti e sfide", "Geheimnisse und Pr\xc3\xbc" "fungen" },
    { "Transizioni veloci", "Schnelle \xc3\x9c" "berg\xc3\xa4nge" },
    { "Mondo continuo", "Durchgehende Welt" },
    { "HUD moderno", "Modernes HUD" },
    { "Menu strumenti moderno", "Modernes Gegenstandsmen\xc3\xbc" },
    { "Nomi dei labirinti", "Namen der Verliese" },
    { "Tasto X per gli strumenti", "X-Knopf f\xc3\xbcr Gegenst\xc3\xa4nde" },
    { "Cambio strumenti con L e R", "Gegenstand wechseln mit L und R" },
    { "Tasti L e R per gli strumenti", "L- und R-Knopf f\xc3\xbcr Gegenst\xc3\xa4nde" },
    { "Spada e strumenti come su GBA", "Schwert, Gegenst\xc3\xa4nde wie auf GBA" },
    { "Strumenti riempiono le risorse", "Gegenst\xc3\xa4nde f\xc3\xbcllen Vorr\xc3\xa4te auf" },
    { "Pozione d'oro", "Gold-Elixier" },
    { "Bruciare e congelare", "Brennen und Einfrieren" },
    { "Inventario esteso", "Erweitertes Inventar" },
    { "Mappa migliorata", "Verbesserte Karte" },
    { "Mappa dei labirinti migliorata", "Verbesserte Verlieskarte" },
    { "Mappa dei labirinti moderna", "Moderne Verlieskarte" },
    { "Mappa progressiva", "Fortschreitende Karte" },
    { "Sterzata durante la corsa", "Lenken beim Rennen" },
    { "Pi\xc3\xb9 bombe attive", "Mehr aktive Bomben" },
    { "Evidenzia risorse al massimo", "Volle Vorr\xc3\xa4te hervorheben" },
    { "Niente bip con pochi cuori", "Kein Piepen bei wenig Herzen" },
    { "Salva stato cuori e magia", "Herzen und Magie speichern" },
    { "Punto di volo 9", "Flugziel 9" },
    { "Specchio verso il Mondo delle Tenebre", "Spiegel in die Schattenwelt" },
    { "Correzioni minori varie", "Diverse kleine Korrekturen" },
    { "Correzioni maggiori", "Wichtige Korrekturen" },
    { "Correzioni varie GBA", "Diverse GBA-Korrekturen" },
    { "L/R solo sui primi 4 strumenti", "L/R nur f\xc3\xbcr erste 4 Gegenst\xc3\xa4nde" },
    { "Cambio strumenti con %s e %s", "Gegenstand wechseln mit %s und %s" },
    { "%s/%s solo sui primi 4 strumenti", "%s/%s nur f\xc3\xbcr erste 4 Gegenst\xc3\xa4nde" },
    { "Borsa pi\xc3\xb9 grande", "Gr\xc3\xb6\xc3\x9f" "ere Geldb\xc3\xb6rse" },
    { "Su", "Oben" },
    { "Gi\xc3\xb9", "Unten" },
    { "Sinistra", "Links" },
    { "Destra", "Rechts" },
    { "Spenta", "Aus" },
    { "Leggera", "Leicht" },
    { "Media", "Mittel" },
    { "Forte", "Stark" },
    { "Originale", "Original" },
    { "Veloce tenendo A o B", "Schnell mit gehaltenem A oder B" },
    { "Istantanea", "Sofort" },
    { "Grafica", "Grafik" },
    { "Gioco", "Spiel" },
    { "Strumenti", "Gegenst\xc3\xa4nde" },
    { "Controlli", "Steuerung" },
    { "Salvataggi", "Spielst\xc3\xa4nde" },
    { "Opzioni", "Optionen" },
    { "Riprendi", "Fortsetzen" },
    { "Esci dal gioco", "Spiel beenden" },
    { "Schermo intero", "Vollbild" },
    { "Mode7 migliorato", "Verbesserter Mode 7" },
    { "Triforza e cristalli in 3D", "Triforce und Kristalle in 3D" },
    { "Musiche come A Link Between Worlds", "Musik wie in A Link Between Worlds" },
    { "Mostra FPS", "FPS anzeigen" },
    { "Testo nitido nei dialoghi", "Scharfer Text in Dialogen" },
    { "Testo moderno", "Moderner Text" },
    { "Fluidit\xc3\xa0 oltre i 60 Hz", "Fl\xc3\xbcssig \xc3\xbc" "ber 60 Hz" },
    { "Illuminazione dinamica", "Dynamische Beleuchtung" },
    { "Calore e fiamme", "Hitze und Flammen" },
    { "Raggi del sole dalle finestre", "Sonnenstrahlen durch Fenster" },
    { "Bagliore degli strumenti ricevuti", "Leuchten erhaltener Gegenst\xc3\xa4nde" },
    { "Pioggia e lampi migliorati", "Verbesserter Regen und Blitz" },
    { "Meno flash VC", "Weniger Lichtblitze (VC)" },
    { "Meno flash GBA", "Weniger Lichtblitze (GBA)" },
    { "Nebbia migliorata", "Verbesserter Nebel" },
    { "Acqua e cascate realistiche", "Wasser und Wasserf\xc3\xa4lle realistisch" },
    { "Sfocatura dietro menu e dialoghi", "Unsch\xc3\xa4rfe hinter Men\xc3\xbcs und Dialogen" },
    { "Ombre di personaggi e nemici", "Schatten von Figuren und Gegnern" },
    { "Cerchio di transizione morbido", "Weicher \xc3\x9c" "bergangskreis" },
    { "Suggerimenti dei tasti", "Tastenhinweise" },
    { "Vortici distinti dagli Zora", "Strudel von Zoras unterscheiden" },
    { "Stanza sotto le buche", "Raum unter den L\xc3\xb6" "chern" },
    { "Link biondo", "Blonder Link" },
    { "Frecce piantate nei muri", "Pfeile stecken in W\xc3\xa4nden" },
    { "Giravolta Tornado", "Hurrikan-Wirbel" },
    { "Strumenti come FSA", "Gegenst\xc3\xa4nde wie FSA" },
    { "Rocce incantate", "Verzauberte Steine" },
    { "Danni dei nemici come su GBA", "Gegnerschaden wie auf GBA" },
    { "Velocit\xc3\xa0", "Geschwindigkeit" },
    { "Generale", "Allgemein" },
    { "Schermo", "Bildschirm" },
    { "Stile e colori", "Stil und Farben" },
    { "Finestra", "Fenster" },
    { "Prestazioni", "Leistung" },
    { "HUD", "HUD" },
    { "Labirinti", "Verliese" },
    { "Uscita", "Ausgabe" },
    { "Musica e suoni", "Musik und T\xc3\xb6ne" },
    { "Aspetto HD", "HD-Optik" },
    { "Effetti", "Effekte" },
    { "Mondo e transizioni", "Welt und \xc3\x9c" "berg\xc3\xa4nge" },
    { "Difficolt\xc3\xa0", "Schwierigkeit" },
    { "Modalit\xc3\xa0 eroica", "Helden-Modus" },
    { "Dialoghi", "Dialoge" },
    { "Mappe", "Karten" },
    { "Interfaccia", "Oberfl\xc3\xa4" "che" },
    { "Salvataggi e avvio", "Spielst\xc3\xa4nde und Start" },
    { "Selezione degli strumenti", "Gegenstandswahl" },
    { "Movimento e viaggi", "Bewegung und Reisen" },
    { "Interazione con l'ambiente", "Interaktion mit der Umgebung" },
    { "Strumenti e combattimento", "Gegenst\xc3\xa4nde und Kampf" },
    { "Correzioni", "Korrekturen" },
    { "Lingua", "Sprache" },
    { "(al riavvio)", "(nach Neustart)" },
    { "Menu opzioni", "Optionsmen\xc3\xbc" },
    { "Ripristina tasti predefiniti", "Standardtasten wiederherstellen" },
    { "Riavvolgi", "Zur\xc3\xbc" "ckspulen" },
    { "Zoom: ingrandisci", "Zoom: vergr\xc3\xb6\xc3\x9f" "ern" },
    { "Zoom: riduci", "Zoom: verkleinern" },
    { "Riavvolgimento", "Spule zur\xc3\xbc" "ck" },
    { "Vibrazione del controller", "Controller-Vibration" },
    { "Azione sugli slot", "Aktion f\xc3\xbcr Speicherplatz" },
    { "Salva", "Speichern" },
    { "Carica", "Laden" },
    { "vuoto", "leer" },
    { "S\xc3\xac", "Ja" },
    { "Lo slot \xc3\xa8 vuoto", "Der Speicherplatz ist leer" },
    { "Salvato nello slot %d", "In Speicherplatz %d gespeichert" },
    { "Slot %d caricato", "Speicherplatz %d geladen" },
    { "Tasti predefiniti ripristinati", "Standardtasten wiederhergestellt" },
    { "Scegli", "W\xc3\xa4hlen" },
    { "Conferma", "Best\xc3\xa4tigen" },
    { "Indietro", "Zur\xc3\xbc" "ck" },
    { "Scegli e cambia", "W\xc3\xa4hlen und \xc3\xa4ndern" },
    { "Chiudi", "Schlie\xc3\x9f" "en" },
    { "Segnalino", "Markierung" },
    { "Centra su Link", "Auf Link zentrieren" },
    { "Veloce", "Schnell" },
    { "Riduci", "Verkleinern" },
    { "Ingrandisci", "Vergr\xc3\xb6\xc3\x9f" "ern" },
    { "Cambia piano", "Etage wechseln" },
    { "Croce", "Steuerkreuz" },
    { "Frecce", "Pfeiltasten" },
    { "Prigione del castello", "Verlies der Burg" },
    { "Castello di Hyrule", "Palast von Hyrule" },
    { "Palazzo dell'Est", "Ost-Palast" },
    { "Castello di Sabbia", "W\xc3\xbcstenpalast" },
    { "Sala superiore del castello", "Burgturm" },
    { "Dedalo d'Acqua", "Sumpfpalast" },
    { "Palazzo Cupo", "Palast der Dunkelheit" },
    { "Malapalude", "W\xc3\xbcstensee" },
    { "Bosco d'Ossa", "Skelettwald" },
    { "Forte Ghiaccio", "Eispalast" },
    { "Torre sul Monte", "Bergturm" },
    { "Tana dei Ladroni", "Drachenstatue" },  // GBA dungeon title: Dorf der Verbannten is the village
    { "Rocca Tartaruga", "Schildkr\xc3\xb6tenfelsen" },
    { "Torre di Ganon", "Ganons Turm" },
    { "Premi il nuovo tasto o pulsante  (Esc o Back annulla)", "Neue Taste oder Knopf dr\xc3\xbc" "cken  (Esc oder Zur\xc3\xbc" "ck bricht ab)" },
    { "Premi il nuovo tasto  (Canc toglie il tasto, Esc annulla)", "Neue Taste dr\xc3\xbc" "cken  (Entf l\xc3\xb6scht sie, Esc bricht ab)" },
    { "Premi il nuovo tasto o pulsante  (Canc toglie il tasto, Esc annulla)", "Neue Taste oder Knopf dr\xc3\xbc" "cken  (Entf l\xc3\xb6scht, Esc bricht ab)" },
    { "Tasto %s gi\xc3\xa0 usato da %s", "Taste %s schon belegt von %s" },
    { "Segnalino tolto", "Markierung entfernt" },
    { "Troppi segnalini, togline qualcuno", "Zu viele Markierungen, entferne einige" },
    { "Segnalino aggiunto", "Markierung hinzugef\xc3\xbcgt" },
    { "Mondo continuo acceso dal salvataggio", "Spielstand schaltet durchgehende Welt ein" },
    { "Mondo continuo spento dal salvataggio", "Spielstand schaltet durchgehende Welt aus" },
    { "Modalit\xc3\xa0 schermo", "Anzeigemodus" },
    { "Schermo intero senza bordi", "Randloses Vollbild" },
    { "Schermo intero esclusivo", "Exklusives Vollbild" },
    { "Prestazioni nel titolo", "Leistung im Fenstertitel" },
    { "Aspetto dei disegni ufficiali", "Aussehen offizieller Artworks" },
    { "Titolo \"La Triforza delle Dee\"", "Titel \"Triforce der G\xc3\xb6tter\"" },
    { "Mappa come A Link Between Worlds", "Karte wie A Link Between Worlds" },
    { "Negozi del Mondo delle Tenebre come su GBA", "Shops der Schattenwelt wie auf GBA" },
    { "Forte Ghiaccio come su GBA", "Eispalast wie auf GBA" },
    { "Palazzo Quadrispada", "Palast des Schwertes der Vier" },
    { "Salta intro con un tasto", "Intro mit Taste \xc3\xbc" "berspringen" },
    { "Riprendi da dove avevi lasciato", "Am letzten Punkt fortsetzen" },
    { "Musica MSU", "MSU-Musik" },
    { "Attiva MSU", "MSU aktivieren" },
    { "Versione MSU", "MSU-Version" },
    { "Volume MSU", "MSU-Lautst\xc3\xa4rke" },
    { "Attiva audio", "Audio aktivieren" },
    { "Frequenza", "Frequenz" },
    { "Canali", "Kan\xc3\xa4le" },
    { "Riprendi MSU", "MSU fortsetzen" },
    { "Muto", "Stumm" },
    { "Allarga", "Strecken" },
    { "Filtro lineare", "Lineare Filterung" },
    { "Nitido", "Scharf" },
    { "Sfocato", "Weich" },
    { "Pagina nera", "Schwarzbild" },
    { "Pagina bianca (CRT)", "Wei\xc3\x9f" "bild (CRT)" },
    { "Attiva obiettivi", "Erfolge aktivieren" },
    { "No", "Nein" },
    { "Volume", "Lautst\xc3\xa4rke" },
    { "Buffer", "Puffer" },
    { "Stereo", "Stereo" },
    { "Slot %d", "Speicherplatz %d" },
  };
  if (HudIt_Active())
    return it;
  if (HudEs_Active()) {
    for (int i = 0; i < countof(kTrEs); i++)
      if (!strcmp(it, kTrEs[i][0]))
        return kTrEs[i][1];
  }
  if (HudFr_Active()) {
    for (int i = 0; i < countof(kTrFr); i++)
      if (!strcmp(it, kTrFr[i][0]))
        return kTrFr[i][1];
  }
  if (HudDe_Active()) {
    for (int i = 0; i < countof(kTrDe); i++)
      if (!strcmp(it, kTrDe[i][0]))
        return kTrDe[i][1];
  }
  for (int i = 0; i < countof(kTr); i++)
    if (!strcmp(it, kTr[i][0]))
      return kTr[i][1];
  return it;
}

static void SetFeature(uint32 bit, bool on) {
  g_config.features0 = on ? (g_config.features0 | bit) : (g_config.features0 & ~bit);
  g_wanted_zelda_features = g_config.features0;
}

static void AddIni(IniValue *v, int *n, const char *section, const char *key, const char *fmt, int value) {
  v[*n].section = section;
  v[*n].key = key;
  snprintf(v[*n].value, sizeof(v[*n].value), fmt, value);
  (*n)++;
}

static void AddIniStr(IniValue *v, int *n, const char *section, const char *key, const char *value) {
  v[*n].section = section;
  v[*n].key = key;
  snprintf(v[*n].value, sizeof(v[*n].value), "%s", value);
  (*n)++;
}

// A command with its keys and pad buttons
static void AddIniCommand(IniValue *v, int *n, const char *key, int cmd) {
  char names[160];
  Config_KeyNamesForCmd(cmd, names, sizeof(names));
  AddIniStr(v, n, "[KeyMap]", key, names);
  Config_PadNamesForCmd(cmd, names, sizeof(names));
  AddIniStr(v, n, "[GamepadMap]", key, names);
}

// Comma separated names of the 12 game controls (keys or pad buttons)
static void ControlsList(char *buf, size_t size, bool pad) {
  char name[48];
  buf[0] = 0;
  for (int i = 0; i < 12; i++) {
    const char *s;
    if (pad) {
      int b = Config_GetPadButtonForCmd(kKeys_Controls + i);
      s = b >= 0 ? Config_PadButtonName(b) : "";
    } else {
      Config_KeyName(Config_GetKeyForCmd(kKeys_Controls + i), name, sizeof(name));
      s = strcmp(name, "-") ? name : "";
    }
    snprintf(buf + strlen(buf), size - strlen(buf), "%s%s", i ? ", " : "", s);
  }
}

// The launcher's linear filtering list: 0 sharp, 1 soft, 2 black page, 3
// white page (LinearFiltering in the ini, config.c)
static const char *const kFilterNames[4] = { "Nitido", "Sfocato", "Pagina nera", "Pagina bianca (CRT)" };
static int FilterMode(void) {
  return !g_config.linear_filtering ? 0 : g_config.motion_clarity ? g_config.motion_clarity + 1 : 1;
}

// The launcher's Four Swords shader (Shader in the ini, relative to the game)
static const char kFsShader[] = "shaders/foursword/foursword.glslp";
static bool g_shader_dirty;
static bool FsShaderOn(void) {
  const char *s = g_config.shader;
  size_t n = s ? strlen(s) : 0, m = sizeof(kFsShader) - 1;
  if (n < m)
    return false;
  for (size_t i = 0; i < m; i++) {
    char c = s[n - m + i];
    c = c == '\\' ? '/' : (c >= 'A' && c <= 'Z') ? c + 32 : c;
    if (c != kFsShader[i])
      return false;
  }
  return true;
}

// Options changed only with Link away from what they rebuild: the Ice Palace
// as on GBA changes its rooms, the map as in ALBW the two lake areas (0x1b
// and 0x22, Light and Dark World, Overworld_LakeClearing)
static bool LinkInIcePalace(void) {
  return HdFx_GameLoaded() && player_is_indoors && BYTE(cur_palace_index_x2) == 0x12;
}
static bool LinkInLakeArea(void) {
  if (!HdFx_GameLoaded())
    return false;
  if (HdCave_LinkAt())  // the cave and its two doors
    return true;
  if (player_is_indoors || overworld_screen_index >= 0x80)
    return false;
  uint8 area = overworld_screen_index & ~0x40;
  return area == 0x1b || area == 0x22;
}
// Link outdoors in the area
static bool LinkOutdoorsIn(int area) {
  return HdFx_GameLoaded() && !player_is_indoors && overworld_screen_index == area;
}
// The two Dark World shops as on GBA: the new one of the Village of Outcasts
// (area 0x58, whose building is drawn with the area, and inside room 0x10F by
// its door) and the shield shop of room 0x110, only inside: outdoors its door
// does not change, the room is built when Link goes in
static bool LinkAtGbaShops(void) {
  if (!HdFx_GameLoaded())
    return false;
  if (player_is_indoors)
    return dungeon_room_index == 0x110 || (dungeon_room_index == 0x10f && g_gba_shop);
  return overworld_screen_index == 0x58;
}
// What the scenes of the ending show (captions, credits) is built with each one
static bool InEnding(void) {
  return main_module_index == 26;
}
// GBA minor fixes that act only when a place or a text is loaded: the bridge
// of area 0x5D and the ledges of the graveyard (0x14, Overworld_GbaAddTiles),
// the music of the areas beside Kakariko (Overworld_GbaLightWorldMusic), the
// enemies of room 0xB0 (HdIce_Sprites), the platform of room 0x4D
// (HdIce_RoomLayout), the GBA chest pedestal (Overworld_GbaDungeonCharsInRoom), the telepathic tile of
// room 0x03 (Dungeon_GbaNoTelepathicTile), the Lantern cone and the light of a dark room with one
// or two torches lit (Dungeon_LightTorch), the messages shown by pages
static bool LinkAtGbaFixes(void) {
  if (!HdFx_GameLoaded())
    return false;
  if (InEnding() || Text_PagedMessageOpen())
    return true;
  if (!player_is_indoors)
    return LinkOutdoorsIn(0x5d) || LinkOutdoorsIn(0x14) || LinkOutdoorsIn(0x22) ||
           LinkOutdoorsIn(0x28) || LinkOutdoorsIn(0x29);
  return dungeon_room_index == 0xb0 || dungeon_room_index == 0x4d || dungeon_room_index == 3 || Overworld_GbaDungeonCharsInRoom() ||
         (dung_want_lights_out && dung_num_lit_torches >= 1 && dung_num_lit_torches <= 2);
}
// Game changing fixes: the Eyegores or Goriyas of the cave 0x10C, chosen when
// it is loaded (SpritePrep_Eyegore), and the sky of Death Mountain with Link on
// it: turned into a pit under him he would fall and come back on it again and
// again, turned back into floor during the fall he would end in another room
static bool LinkAtGameFixes(void) {
  if (!HdFx_GameLoaded() || InEnding())
    return false;
  return player_is_indoors ? dungeon_room_index == 0x10c : Overworld_LinkOnSky();
}
// The house of the lumberjacks: the third brother comes with the room
static bool LinkAtLumberjacks(void) {
  return HdFx_GameLoaded() && player_is_indoors && dungeon_room_index == 0x11f;
}
// Palace of the Four Swords: inside it stays on (FsPalace_On), on the Pyramid
// (its doorway) it does not change either way
static bool LinkAtFsPalace(void) {
  return FsPalace_LinkInside() || LinkOutdoorsIn(kFsPalace_DoorArea);
}

// The options of features0 that cannot change now: what they do has been built
// with the place where Link is. The game keeps them as they are (WantedFeatures)
// whatever the menu or the launcher says (a quick save loaded with another
// ini), and takes the choice once Link is out, after the passage too: the place
// he leaves is still in sight during it
uint32 HdMenu_HeldFeatures(void) {
  static uint32 held;
  bool passing = (main_module_index == 7 || main_module_index == 9) && submodule_index != 0;
  if (!passing)
    held = 0;
  if (LinkInIcePalace())
    held |= kFeatures0_IcePalaceGba;
  if (LinkAtGbaFixes())
    held |= kFeatures0_GbaMinorFixes;
  if (LinkAtGameFixes())
    held |= kFeatures0_GameChangingBugFixes;
  if (InEnding())
    held |= kFeatures0_MiscBugFixes;
  return held;
}

// The same for "Map like A Link Between Worlds", which is not in features0: the
// game takes the choice only in play and with Link away from the lake and from
// the cave and its two doors. The state is in its memory, so a quick save made
// there keeps the one it was made with. From ZeldaRunFrame
void HdMenu_HoldLakeClearing(void) {
  bool play = (main_module_index == 7 || main_module_index == 9) && submodule_index == 0;
  if (!g_lake_clearing || !HdFx_GameLoaded() || (play && !LinkInLakeArea()))
    g_lake_clearing = g_config.lake_clearing ? 2 : 1;
}

// written once: written again if the first choice comes back
static bool g_aspect_written, g_render_written;

static void SaveSettings() {
  IniValue v[192];
  int n = 0;
  // Senza la PPU ottimizzata ApplyConfigRules spegne solo in memoria le
  // opzioni che la richiedono (e il menu non le lascia accendere): nell'ini
  // restano le scelte dell'utente, che altrimenti si cancellavano chiudendo il menu
  bool ppu = g_config.new_renderer;
  AddIni(v, &n, "[General]", "VSync", "%d", g_config.vsync);
  AddIni(v, &n, "[General]", "DisableFrameDelay", "%d", g_config.disable_frame_delay);
  // of the options read at the start only the changed ones
  if (g_next.aspect != g_started.aspect || g_next.extend_y != g_started.extend_y ||
      g_next.unchanged_sprites != g_started.unchanged_sprites || g_next.no_visual_fixes != g_started.no_visual_fixes || g_aspect_written) {
    char buf[80];
    snprintf(buf, sizeof(buf), "%s%s%s%s", kAspects[g_next.aspect][0], g_next.unchanged_sprites ? ", unchanged_sprites" : "",
             g_next.no_visual_fixes ? ", no_visual_fixes" : "", g_next.extend_y ? ", extend_y" : "");
    AddIniStr(v, &n, "[General]", "ExtendedAspectRatio", buf);
    g_aspect_written = true;
  }
  if (g_next.render != g_started.render || g_render_written) {
    AddIniStr(v, &n, "[Graphics]", "OutputMethod", kRenders[g_next.render][0]);
    g_render_written = true;
  }
  AddIni(v, &n, "[Graphics]", "NewRenderer", "%d", g_next.ppu);
  if (g_scale_dirty) {
    AddIni(v, &n, "[Graphics]", "WindowScale", "%d", Host_GetWindowScale());
    AddIniStr(v, &n, "[Graphics]", "WindowSize", "Auto");
  }
  for (int i = 0; i < countof(kCheats); i++)
    AddIni(v, &n, "[Cheats]", kCheats[i].ini, "%d", *kCheats[i].on);
  if (ppu) {
    AddIni(v, &n, "[Graphics]", "EnhancedMode7", "%d", g_config.enhanced_mode7);
    AddIni(v, &n, "[Graphics]", "SharpTriforce", "%d", g_config.sharp_triforce);
    AddIni(v, &n, "[Graphics]", "HighRefreshInterpolation", "%d", g_config.high_refresh);
    AddIni(v, &n, "[Graphics]", "DynamicLighting", "%d", g_config.dynamic_light);
    AddIni(v, &n, "[Graphics]", "FxHeatAndFlames", "%d", g_config.fx_heat);
    AddIni(v, &n, "[Graphics]", "FxWindowRays", "%d", g_config.fx_window_rays);
    AddIni(v, &n, "[Graphics]", "FxItemGlow", "%d", g_config.fx_item_glow);
    AddIni(v, &n, "[Graphics]", "FxRain", "%d", g_config.fx_rain);
    AddIni(v, &n, "[Graphics]", "FxForestFog", "%d", g_config.fx_fog);
    AddIni(v, &n, "[Graphics]", "FxWater", "%d", g_config.fx_water);
    AddIni(v, &n, "[Graphics]", "FxMenuBlur", "%d", g_config.fx_menu_blur);
    AddIni(v, &n, "[Graphics]", "FxSpriteShadows", "%d", g_config.fx_sprite_shadows);
    AddIni(v, &n, "[Graphics]", "FxSoftIris", "%d", g_config.fx_soft_iris);
    AddIni(v, &n, "[Graphics]", "FxButtonHints", "%d", g_config.fx_button_hints);
    AddIni(v, &n, "[Graphics]", "FxWhirlpoolGlow", "%d", g_config.fx_whirlpool);
    AddIni(v, &n, "[Graphics]", "FxPitDepth", "%d", g_config.fx_pit);
  }
  AddIni(v, &n, "[Graphics]", "HdText", "%d", g_config.hd_text);
  AddIni(v, &n, "[Graphics]", "ModernText", "%d", g_config.modern_text);
  AddIni(v, &n, "[Graphics]", "OfficialArtwork", "%d", g_config.official_artwork);
  AddIni(v, &n, "[Graphics]", "TriforceTitle", "%d", g_config.triforce_title);
  AddIni(v, &n, "[Graphics]", "Fullscreen", "%d", Host_GetDisplayMode());
  AddIni(v, &n, "[General]", "DisplayPerfInTitle", "%d", g_config.display_perf_title);
  AddIni(v, &n, "[General]", "Autosave", "%d", g_config.autosave);
  AddIni(v, &n, "[Features]", "LakeClearing", "%d", g_config.lake_clearing);
  AddIni(v, &n, "[Features]", "Achievements", "%d", g_config.achievements);
  AddIni(v, &n, "[Graphics]", "IgnoreAspectRatio", "%d", g_config.ignore_aspect_ratio);
  AddIni(v, &n, "[Graphics]", "LinearFiltering", "%d", FilterMode());
  AddIni(v, &n, "[Graphics]", "NoSpriteLimits", "%d", g_config.no_sprite_limits);
  // written only if changed here: a custom shader keeps its path as written
  if (g_shader_dirty)
    AddIniStr(v, &n, "[Graphics]", "Shader", g_config.shader ? g_config.shader : "");
  AddIni(v, &n, "[Features]", "DarkWorldShopsGba", "%d", g_config.dark_world_shops_gba);
  AddIni(v, &n, "[Features]", "FourSwordsPalace", "%d", g_config.four_swords_palace);
  AddIni(v, &n, "[Features]", "HeroMode", "%d", g_config.hero_mode);
  {
    int ver = 0;
    for (int i = 0; i < 4; i++)
      if (kMsuVersions[i] == g_msu_version)
        ver = i;
    AddIniStr(v, &n, "[Sound]", "EnableMSU", g_config.enable_msu ? kMsuIniNames[ver] : "false");
    AddIni(v, &n, "[Sound]", "ResumeMSU", "%d", g_config.resume_msu);
    AddIni(v, &n, "[Sound]", "EnableAudio", "%d", g_config.enable_audio);
    AddIni(v, &n, "[Sound]", "Volume", "%d", g_config.volume);
    AddIni(v, &n, "[Sound]", "MSUVolume", "%d", g_config.msuvolume);
    AddIni(v, &n, "[Sound]", "AudioFreq", "%d", g_config.audio_freq);
    AddIni(v, &n, "[Sound]", "AudioSamples", "%d", g_config.audio_samples);
    AddIni(v, &n, "[Sound]", "AudioChannels", "%d", g_config.audio_channels);
  }
  AddIni(v, &n, "[Graphics]", "BlondLink", "%d", g_config.blond_link);
  AddIni(v, &n, "[Graphics]", "DimFlashes", "%d", (g_config.features0 & kFeatures0_DimFlashes) != 0);
  AddIni(v, &n, "[Graphics]", "DimFlashesGba", "%d", (g_config.features0 & kFeatures0_DimFlashesGba) != 0);
  AddIni(v, &n, "[Features]", "GbaEnemyDamage", "%d", g_config.gba_damage);
  AddIni(v, &n, "[Features]", "StuckArrows", "%d", g_config.stuck_arrows);
  AddIni(v, &n, "[Features]", "HurricaneSpin", "%d", g_config.hurricane_spin);
  AddIni(v, &n, "[Features]", "FsaItems", "%d", g_config.fsa_items);
  AddIni(v, &n, "[Features]", "EnchantedRocks", "%d", g_config.enchanted_rocks);
  AddIni(v, &n, "[Features]", "ItemOnX", "%d", g_config.item_on_x);
  AddIni(v, &n, "[Features]", "ItemOnLR", "%d", g_config.item_on_lr);
  AddIni(v, &n, "[Features]", "GbaHud", "%d", g_config.gba_hud);
  AddIni(v, &n, "[Features]", "ModernItemMenu", "%d", g_config.modern_items);
  AddIni(v, &n, "[Features]", "ModernDungeonMap", "%d", g_config.modern_map);
  // La lingua si scrive solo se cambiata dal menu (altrimenti resta quella
  // dell'ini, anche de, fr...)
  if (g_lang_dirty)
    AddIniStr(v, &n, "[General]", "Language", g_config.language ? g_config.language : "us");
  for (int i = 0; i < countof(kFeatureOptions); i++) {
    if (!ppu && (kFeatureOptions[i].bit & (kFeatures0_ContinuousWorld | kFeatures0_FastTransitions)))
      continue;
    AddIni(v, &n, "[Features]", kFeatureOptions[i].ini_key, "%d", (g_config.features0 & kFeatureOptions[i].bit) != 0);
  }
  AddIni(v, &n, "[Features]", "TextSpeed", "%d", g_config.text_speed);
  AddIni(v, &n, "[Sound]", "AlbwMusic", "%d", g_config.albw_music);
  AddIni(v, &n, "[Sound]", "Mute", "%d", g_config.mute);
  AddIni(v, &n, "[Features]", "Rumble", "%d", g_config.rumble);
  if (g_controls_dirty) {
    char buf[160], name[48];
    ControlsList(buf, sizeof(buf), false);
    AddIniStr(v, &n, "[KeyMap]", "Controls", buf);
    Config_KeyName(Config_GetKeyForCmd(kKeys_HdMenu), name, sizeof(name));
    AddIniStr(v, &n, "[KeyMap]", "HdMenu", name);
    ControlsList(buf, sizeof(buf), true);
    AddIniStr(v, &n, "[GamepadMap]", "Controls", buf);
    int b = Config_GetPadButtonForCmd(kKeys_HdMenu);
    AddIniStr(v, &n, "[GamepadMap]", "HdMenu", b >= 0 ? Config_PadButtonName(b) : "");
    AddIniCommand(v, &n, "Rewind", kKeys_Rewind);
    AddIniCommand(v, &n, "ZoomIn", kKeys_ZoomIn);
    AddIniCommand(v, &n, "ZoomOut", kKeys_ZoomOut);
    // The commands only the launcher shows (Reset, Pause...) whose controller
    // button went to another one here: their line of the ini changes too, or
    // the button would be theirs again at the next start
    for (int cmd = kKeys_CheatLife; cmd < kKeys_Rewind; cmd++) {
      if (cmd == kKeys_HdMenu || !Config_PadButtonLost(cmd))
        continue;
      Config_PadNamesForCmd(cmd, buf, sizeof(buf));
      AddIniStr(v, &n, "[GamepadMap]", Config_CmdName(cmd), buf);
    }
    for (int t = 0; t < 2; t++) {
      int k = Config_GetKeyForCmd(kKeys_LT + t);
      Config_KeyName(k, name, sizeof(name));
      AddIniStr(v, &n, "[KeyMap]", t ? "RT" : "LT", k ? name : "");
      // on the pad empty = the trigger
      b = Config_GetPadButtonForCmd(kKeys_LT + t);
      AddIniStr(v, &n, "[GamepadMap]", t ? "RT" : "LT", b >= 0 && b != kGamepadBtn_LT + t ? Config_PadButtonName(b) : "");
    }
  }
  if (!Config_WriteIniValues(v, n))
    fprintf(stderr, "Impossibile salvare le impostazioni in %s\n", Config_GetFilename());
}

// ---------------------------------------------------------------------------
// Costruzione delle pagine

static MenuItem *AddItem(int id, const char *label, const char *value) {
  MenuItem *it = &g_items[g_num_items++];
  it->id = id;
  it->disabled = false;
  it->locked = false;
  snprintf(it->label, sizeof(it->label), "%s", Tr(label));
  snprintf(it->value, sizeof(it->value), "%s", value ? Tr(value) : "");
  return it;
}

static const char *YesNo(bool b) {
  return b ? "S\xc3\xac" : "No";
}

static const char *LanguageName(int i) {
  return HudIt_Active() ? kLanguageNames[i].it : HudEs_Active() ? kLanguageNames[i].es :
         HudFr_Active() ? kLanguageNames[i].fr : HudDe_Active() ? kLanguageNames[i].de : kLanguageNames[i].en;
}

// Index in kLanguageNames of the dialogue language (US English if unknown)
static int CurrentLanguage(void) {
  const char *code = g_config.language ? g_config.language : "us";
  for (int i = 0; i < (int)countof(kLanguageNames); i++)
    if (StringEqualsNoCase(code, kLanguageNames[i].code))
      return i;
  return 3;
}

// The languages in the assets, in the alphabetical order of their English
// names; returns how many. The order does not follow
// the menu language: that changes with each step, and the list in the new
// order sent the next step back to a language already passed (Italian ->
// Spanish -> Italian, German never reached)
static int AvailableLanguages(int *list) {
  int n = 0;
  for (int i = 0; i < (int)countof(kLanguageNames); i++) {
    if (strcmp(kLanguageNames[i].code, "us") && !ZeldaHasLanguage(kLanguageNames[i].code))
      continue;
    int j = n++;
    for (; j > 0 && strcmp(kLanguageNames[list[j - 1]].en, kLanguageNames[i].en) > 0; j--)
      list[j] = list[j - 1];
    list[j] = i;
  }
  return n;
}

static const char *PageTitle() {
  switch (g_page) {
  case kPage_Graphics: return "Grafica";
  case kPage_Game: return "Gioco";
  case kPage_Audio: return "Audio";
  case kPage_Controls: return "Controlli";
  case kPage_Saves: return "Salvataggi";
  case kPage_Items: return "Strumenti";
  case kPage_General: return "Generale";
  case kPage_Interface: return "Interfaccia";
  case kPage_Achievements: return "Obiettivi";
  case kPage_Cheats: return "Trucchi";
  case kPage_Advanced: return "Avanzate";
  }
  return "Opzioni";
}

// Options that cannot be changed right now are dimmed, as the launcher dims
// them (its Apply...Rule functions): the cursor skips them, so Activate never
// receives them (DoAction rebuilds the list just before it)
static bool GfxAvailable(int id) {
  if (!g_config.new_renderer && (id == 2 || id == 5 || id == 6 || (id >= 7 && id <= 17) || id == 23 || id == 24))
    return false;  // servono gli strati e lo spostamento della vista
  if ((id == 24 || id == 30) && !Host_IsOpenGL())
    return false;  // the sharp Triforce and the shaders are drawn by OpenGL only
  if (id == 19 && g_config.link_graphics)
    return false;  // blond Link: not with a custom Link (chosen in the launcher)
  if (id == 15 && g_zenv.ppu->extraLeftRight == 0)
    return false;  // suggerimenti dei tasti: solo schermo largo
  return true;
}

static bool FeatureAvailable(uint32 bit) {
  if ((bit == kFeatures0_ContinuousWorld || bit == kFeatures0_FastTransitions) && !g_config.new_renderer)
    return false;
  // the modern item menu always has the extended inventory
  if (bit == kFeatures0_ExtendedInventory && g_config.modern_items)
    return false;
  // always on inside the Palace of the Four Swords (WantedFeatures)
  if ((bit == kFeatures0_GameChangingBugFixes || bit == kFeatures0_SwordAndItems) && FsPalace_LinkInside())
    return false;
  // not where Link sees what they rebuild
  if (bit & HdMenu_HeldFeatures())
    return false;
  // with items on L and R the switching is on LT and RT: on, it waits for a
  // pad or keyboard keys for them (as ApplyItemSwitchRule in the launcher)
  bool lr_waits = (g_config.features0 & kFeatures0_SwitchLR) && g_config.item_on_lr && !Host_TriggersAvailable();
  if (bit == kFeatures0_SwitchLR && lr_waits)
    return false;
  if (bit == kFeatures0_SwitchLRLimit && (!(g_config.features0 & kFeatures0_SwitchLR) || lr_waits))
    return false;
  return true;
}

// What a feature shows in the menu: the choice, or for a locked one what the
// game does with it now (WantedFeatures)
static bool FeatureShownOn(uint32 bit) {
  bool on = (g_config.features0 & bit) != 0;
  // locked on inside the Palace of the Four Swords
  if ((bit == kFeatures0_GameChangingBugFixes || bit == kFeatures0_SwordAndItems) && FsPalace_LinkInside())
    return true;
  // kept as it is until Link is out of here
  if (bit & HdMenu_HeldFeatures())
    return (enhanced_features0 & bit) != 0;
  // the modern item menu always has the extended inventory
  if (bit == kFeatures0_ExtendedInventory && g_config.modern_items)
    return true;
  // switching with L and R waiting for a pad or keys for LT and RT: off for now
  bool lr_waits = (g_config.features0 & kFeatures0_SwitchLR) && g_config.item_on_lr && !Host_TriggersAvailable();
  if ((bit == kFeatures0_SwitchLR || bit == kFeatures0_SwitchLRLimit) && lr_waits)
    return false;
  if (bit == kFeatures0_SwitchLRLimit && !(g_config.features0 & kFeatures0_SwitchLR))
    return false;
  return on;
}

// Toglie le intestazioni rimaste senza voci
static void PruneHeaders(void) {
  int n = 0;
  for (int i = 0; i < g_num_items; i++) {
    if (g_items[i].id == kHeaderId && (i + 1 == g_num_items || g_items[i + 1].id == kHeaderId))
      continue;
    g_items[n++] = g_items[i];
  }
  g_num_items = n;
}

static void AddHeader(const char *label) {
  AddItem(kHeaderId, label, NULL);
}

// Opzione di features0 (kFeatureOptions) con id = indice + off
static void AddFeatureAt(uint32 bit, int off) {
  for (int i = 0; i < (int)countof(kFeatureOptions); i++)
    if (kFeatureOptions[i].bit == bit) {
      MenuItem *it = AddItem(i + off, kFeatureOptions[i].label, YesNo(FeatureShownOn(bit)));
      it->disabled = !FeatureAvailable(bit);
      // with items on L and R the switching is on the triggers, named as on
      // the pad used last
      if (g_config.item_on_lr && (bit == kFeatures0_SwitchLR || bit == kFeatures0_SwitchLRLimit))
        snprintf(it->label, sizeof(it->label),
                 Tr(bit == kFeatures0_SwitchLR ? "Cambio strumenti con %s e %s" : "%s/%s solo sui primi 4 strumenti"),
                 Host_PadButtonLabel(kGamepadBtn_LT), Host_PadButtonLabel(kGamepadBtn_RT));
      return;
    }
}

static void AddFeature(uint32 bit) {
  AddFeatureAt(bit, 0);
}

// Voce della pagina Grafica (id come in Activate), con id + off
static void AddGfx(int id, int off) {
  char buf[64];
  const char *label = NULL, *value = NULL;
  switch (id) {
  case 1: label = "Modalit\xc3\xa0 schermo", value = kDisplayModeNames[Host_GetDisplayMode()]; break;
  case 28: label = "Allarga", value = YesNo(g_config.ignore_aspect_ratio); break;
  case 29: label = "Filtro lineare", value = kFilterNames[FilterMode()]; break;
  // a locked option shows what the game does: the shaders and the sharp
  // Triforce only with OpenGL, blond Link not with a custom Link, the button
  // hints only on the wide screen
  case 30: label = "Shader Four Swords Adventures", value = YesNo(FsShaderOn() && Host_IsOpenGL()); break;
  case 2:
    snprintf(buf, sizeof(buf), "%s%s%s", Tr(YesNo(g_config.enhanced_mode7)), Host_IsOpenGL() ? "" : " ", Host_IsOpenGL() ? "" : Tr("(al riavvio)"));
    label = "Mode7 migliorato", value = buf;
    break;
  case 24: label = "Triforza e cristalli in 3D", value = YesNo(g_config.sharp_triforce && Host_IsOpenGL()); break;
  case 3: label = "Prestazioni nel titolo", value = YesNo(g_config.display_perf_title); break;
  case 25: label = "VSync", value = YesNo(g_config.vsync); break;
  case 4: label = "Testo nitido nei dialoghi", value = YesNo(g_config.hd_text); break;
  case 22: label = "Testo moderno", value = YesNo(g_config.modern_text); break;
  case 5: label = "Fluidit\xc3\xa0 oltre i 60 Hz", value = YesNo(g_config.high_refresh); break;
  case 6: label = "Illuminazione dinamica", value = YesNo(g_config.dynamic_light); break;
  case 7: label = "Calore e fiamme", value = YesNo(g_config.fx_heat); break;
  case 8: label = "Raggi del sole dalle finestre", value = YesNo(g_config.fx_window_rays); break;
  case 9: label = "Bagliore degli strumenti ricevuti", value = YesNo(g_config.fx_item_glow); break;
  case 11: label = "Pioggia e lampi migliorati", value = YesNo(g_config.fx_rain); break;
  case 10: label = "Nebbia migliorata", value = YesNo(g_config.fx_fog); break;
  case 12: label = "Sfocatura dietro menu e dialoghi", value = YesNo(g_config.fx_menu_blur); break;
  case 13: label = "Ombre di personaggi e nemici", value = YesNo(g_config.fx_sprite_shadows); break;
  case 14: label = "Cerchio di transizione morbido", value = YesNo(g_config.fx_soft_iris); break;
  case 15: label = "Suggerimenti dei tasti", value = YesNo(ButtonHintsOn()); break;
  case 16: label = "Acqua e cascate realistiche", value = YesNo(g_config.fx_water); break;
  case 17: label = "Vortici distinti dagli Zora", value = YesNo(g_config.fx_whirlpool); break;
  case 23: label = "Stanza sotto le buche", value = YesNo(g_config.fx_pit); break;
  case 19: label = "Link biondo", value = YesNo(g_config.blond_link && !g_config.link_graphics); break;
  case 26: label = "Aspetto dei disegni ufficiali", value = YesNo(g_config.official_artwork); break;
  case 27: label = "Titolo \"La Triforza delle Dee\"", value = YesNo(g_config.triforce_title); break;
  case 20: label = "Meno flash VC", value = YesNo((g_config.features0 & kFeatures0_DimFlashes) != 0); break;
  case 21: label = "Meno flash GBA", value = YesNo((g_config.features0 & kFeatures0_DimFlashesGba) != 0); break;
  default: return;
  }
  AddItem(id + off, label, value)->disabled = !GfxAvailable(id);
}

// An option of the launcher that is not of the other tables; the ones read at the start say
// "(on restart)" when changed
static void AddLauncherOption(int id) {
  const StartOptions *s = &g_started, *o = &g_next;
  char buf[64];
  const char *label = NULL, *value = NULL;
  bool changed = false, disabled = false;
  switch (id) {
  case kOpt_Scale:
    snprintf(buf, sizeof(buf), "%d%%", Host_GetWindowScale() * 100);
    label = "Scala della finestra", value = buf, disabled = !Host_CanScaleWindow();
    break;
  case kOpt_Render: label = "Metodo di rendering", value = kRenders[o->render][1], changed = o->render != s->render; break;
  case kOpt_Ppu: label = "PPU SNES ottimizzata", value = YesNo(o->ppu), changed = o->ppu != s->ppu; break;
  case kOpt_FrameDelay: label = "Niente ritardo dei frame", value = YesNo(g_config.disable_frame_delay); break;
  case kOpt_NoSpriteLimit: label = "Niente limite degli sprite", value = YesNo(g_config.no_sprite_limits); break;
  case kOpt_UnchangedSprites: label = "Sprite invariati", value = YesNo(o->unchanged_sprites), changed = o->unchanged_sprites != s->unchanged_sprites; break;
  case kOpt_NoVisualFixes: label = "Niente correzioni grafiche", value = YesNo(o->no_visual_fixes), changed = o->no_visual_fixes != s->no_visual_fixes; break;
  // the wide screen needs the optimized PPU, as in the launcher
  case kOpt_Aspect: label = "Proporzioni", value = kAspects[o->aspect][1], changed = o->aspect != s->aspect, disabled = !o->ppu; break;
  case kOpt_ExtendY: label = "Estendi Y", value = YesNo(o->extend_y), changed = o->extend_y != s->extend_y; break;
  default: return;
  }
  MenuItem *it = AddItem(id, label, value);
  if (changed) {
    snprintf(buf, sizeof(buf), "%s", it->value);
    if (snprintf(it->value, sizeof(it->value), "%s %s", buf, Tr("(al riavvio)")) < 0)
      it->value[0] = 0;
  }
  it->disabled = disabled;
}

static void ChangeLauncherOption(int id, int dir) {
  StartOptions *o = &g_next;
  switch (id) {
  case kOpt_Scale: ChangeWindowScale(dir < 0 ? -1 : 1), g_scale_dirty = true; break;
  case kOpt_Render: o->render = (o->render + (dir < 0 ? 2 : 1)) % 3; break;
  case kOpt_Ppu: o->ppu = !o->ppu; break;
  case kOpt_FrameDelay: g_config.disable_frame_delay = !g_config.disable_frame_delay; break;
  case kOpt_NoSpriteLimit:
    g_config.no_sprite_limits = !g_config.no_sprite_limits;
    Host_SetPpuRenderFlags(Host_GetPpuRenderFlags() ^ kPpuRenderFlags_NoSpriteLimits);
    break;
  case kOpt_UnchangedSprites: o->unchanged_sprites = !o->unchanged_sprites; break;
  case kOpt_NoVisualFixes: o->no_visual_fixes = !o->no_visual_fixes; break;
  case kOpt_Aspect: o->aspect = (o->aspect + (dir < 0 ? 4 : 1)) % 5; break;
  case kOpt_ExtendY: o->extend_y = !o->extend_y; break;
  }
}

static void BuildItemsRaw(void);
static int CaptureCmd(int id);

static void BuildItems() {
  BuildItemsRaw();
  PruneHeaders();
}

// The achievements by group, as in the launcher: the name (not translated by
// Tr: it is already in the language of the game) and the date it was unlocked
static void BuildAchievements(void) {
  static const char *const kGroups[4] = { "Storia", "Labirinti", "Strumenti ed equipaggiamento", "Segreti e sfide" };
  for (int g = 0; g < 4; g++) {
    AddHeader(kGroups[g]);
    for (int i = 0; i < HdAch_Count() && g_num_items < kMaxItems; i++) {
      int group;
      const char *name, *text, *date;
      if (!HdAch_Get(i, &group, &name, &text, &date) || group != g)
        continue;
      MenuItem *it = AddItem(kAchIdBase + i, "", NULL);
      snprintf(it->label, sizeof(it->label), "%s", name);
      it->locked = !date[0];
      // "YYYY-MM-DD HH:MM": day/month/year (day.month.year in German),
      // year-month-day in English
      bool dmy = HudIt_Active() || HudEs_Active() || HudFr_Active() || HudDe_Active();
      if (date[0] && strlen(date) >= 10)
        snprintf(it->value, sizeof(it->value), HudDe_Active() ? "%.2s.%.2s.%.4s" : dmy ? "%.2s/%.2s/%.4s" : "%.4s-%.2s-%.2s",
                 dmy ? date + 8 : date, date + 5, dmy ? date : date + 8);
    }
  }
}

static void BuildItemsRaw(void) {
  char buf[64], buf2[64];
  g_num_items = 0;
  switch (g_page) {
  case kPage_Main:
    // the pages of the launcher, in its order
    AddItem(0, "Riprendi", NULL);
    AddItem(kPage_General, "Generale", ">");
    AddItem(kPage_Graphics, "Grafica", ">");
    AddItem(kPage_Interface, "Interfaccia", ">");
    AddItem(kPage_Game, "Gioco", ">");
    AddItem(kPage_Items, "Strumenti", ">");
    AddItem(kPage_Audio, "Audio", ">");
    AddItem(kPage_Controls, "Controlli", ">");
    AddItem(kPage_Cheats, "Trucchi", ">");
    AddItem(kPage_Saves, "Salvataggi", ">");
    AddItem(kPage_Achievements, "Obiettivi", ">");
    AddItem(kPage_Advanced, "Avanzate", ">");
    AddItem(99, "Esci dal gioco", NULL);
    break;
  case kPage_General:
    // as the launcher's General page (its ids as on kPage_Game)
    AddHeader("Finestra");
    AddGfx(1, kGfxInGame);
    AddLauncherOption(kOpt_Scale);
    AddHeader("Prestazioni");
    AddLauncherOption(kOpt_Render);
    AddLauncherOption(kOpt_Ppu);
    AddLauncherOption(kOpt_FrameDelay);
    AddGfx(25, kGfxInGame);
    AddGfx(3, kGfxInGame);
    AddHeader("Lingua");
    AddItem(101, "Lingua", LanguageName(CurrentLanguage()));
    break;
  case kPage_Graphics:
    // stesso ordine e sezioni della pagina Grafica del launcher
    AddHeader("Schermo");
    AddLauncherOption(kOpt_Aspect);
    AddLauncherOption(kOpt_ExtendY);
    AddGfx(28, 0);
    AddGfx(29, 0);
    AddHeader("Aspetto HD");
    AddGfx(5, 0);
    AddGfx(6, 0);
    AddGfx(2, 0);
    AddGfx(24, 0);
    AddHeader("Stile e colori");
    AddGfx(30, 0);
    AddGfx(26, 0);
    AddGfx(19, 0);
    AddGfx(27, 0);
    AddHeader("Effetti");
    {
      static const uint8 kEffects[] = { 7, 8, 9, 11, 10, 16, 17, 12, 13, 23, 20, 21 };
      for (int i = 0; i < (int)countof(kEffects); i++)
        AddGfx(kEffects[i], 0);
    }
    break;
  case kPage_Interface:
    // as the launcher's Interface page (its ids as on kPage_Game)
    AddHeader("HUD");
    AddFeature(kFeatures0_ModernHud);
    AddItem(110, "HUD GBA", YesNo(g_config.gba_hud));
    AddFeature(kFeatures0_DungeonNames);
    AddGfx(15, kGfxInGame);
    AddFeature(kFeatures0_ShowMaxItemsInYellow);
    AddHeader("Mappe");
    AddFeature(kFeatures0_ImprovedWorldMap);
    AddFeature(kFeatures0_ImprovedDungeonMap);
    AddItem(112, "Mappa dei labirinti moderna", YesNo(g_config.modern_map));
    AddFeature(kFeatures0_ProgressiveMap);
    AddItem(113, "Mappa come A Link Between Worlds", YesNo(LinkInLakeArea() ? Overworld_LakeClearingOn() : g_config.lake_clearing))->disabled = LinkInLakeArea();
    AddItem(115, "Negozi del Mondo delle Tenebre come su GBA", YesNo(g_config.dark_world_shops_gba))->disabled = LinkAtGbaShops();
    AddItem(117, "Palazzo Quadrispada", YesNo(FsPalace_On()))->disabled = LinkAtFsPalace();
    AddHeader("Dialoghi");
    AddItem(100, "Velocit\xc3\xa0", kTextSpeedNames[g_config.text_speed % 3]);
    AddGfx(4, kGfxInGame);
    AddGfx(22, kGfxInGame);
    break;
  case kPage_Game:
    // stesso ordine e sezioni della pagina Gameplay del launcher
    AddHeader("Difficolt\xc3\xa0");
    AddItem(116, "Modalit\xc3\xa0 eroica", YesNo(g_config.hero_mode));
    AddHeader("Mondo e transizioni");
    AddFeature(kFeatures0_FastTransitions);
    AddFeature(kFeatures0_ContinuousWorld);
    AddGfx(14, kGfxInGame);
    AddHeader("Movimento e viaggi");
    AddFeature(kFeatures0_TurnWhileDashing);
    AddFeature(kFeatures0_MirrorToDarkworld);
    AddFeature(kFeatures0_BirdTravel9);
    AddHeader("Labirinti");
    AddFeature(kFeatures0_IcePalaceGba);
    AddHeader("Salvataggi e avvio");
    AddItem(114, "Riprendi da dove avevi lasciato", YesNo(g_config.autosave));
    AddFeature(kFeatures0_SkipIntroOnKeypress);
    AddFeature(kFeatures0_SaveHeartsAndMagic);
    AddHeader("Correzioni");
    AddFeature(kFeatures0_MiscBugFixes);
    AddFeature(kFeatures0_GameChangingBugFixes);
    AddFeature(kFeatures0_GbaMinorFixes);
    break;
  case kPage_Items:
    // come la pagina Items del launcher (stessi id: li gestisce kPage_Game)
    AddHeader("Selezione degli strumenti");
    AddItem(105, "Tasto X per gli strumenti", YesNo(g_config.item_on_x));
    AddFeature(kFeatures0_SwitchLR);
    AddItem(106, "Tasti L e R per gli strumenti", YesNo(g_config.item_on_lr));
    AddFeature(kFeatures0_SwitchLRLimit);
    AddItem(111, "Menu strumenti moderno", YesNo(g_config.modern_items));
    // the modern item menu always has the extended inventory: dimmed (FeatureAvailable)
    AddFeature(kFeatures0_ExtendedInventory);
    AddHeader("Interazione con l'ambiente");
    AddFeature(kFeatures0_SwordAndItems);
    AddItem(109, "Strumenti come FSA", YesNo(g_config.fsa_items));
    AddFeature(kFeatures0_BurnAndFreeze);
    AddItem(103, "Frecce piantate nei muri", YesNo(g_config.stuck_arrows));
    AddItem(107, "Rocce incantate", YesNo(g_config.enchanted_rocks));
    AddHeader("Strumenti e combattimento");
    AddFeature(kFeatures0_ItemsRefillResources);
    AddFeature(kFeatures0_GoldPotion);
    AddItem(108, "Danni dei nemici come su GBA", YesNo(g_config.gba_damage));
    AddItem(104, "Giravolta Tornado", YesNo(g_config.hurricane_spin))->disabled = LinkAtLumberjacks();
    AddFeature(kFeatures0_MoreActiveBombs);
    AddFeature(kFeatures0_CarryMoreRupees);
    break;
  case kPage_Audio:
    // come nel launcher (Audio: Output, Music and sounds, MSU music); the MSU
    // folder is chosen in the launcher
    AddHeader("Uscita");
    {
      // as the launcher: what cannot be changed now is disabled (with Mute
      // all the rest; without audio its options and the MSU; without the
      // MSU its options; with the MSU the frequency, that of its files)
      bool live = !g_config.mute, audio = live && Host_AudioOn(), msu = audio && g_config.enable_msu;
      AddItem(7, "Muto", YesNo(g_config.mute));
      AddItem(8, "Attiva audio", YesNo(Host_AudioOn()))->disabled = !live;
      snprintf(buf, sizeof(buf), "%d%%", Host_GetVolume());
      AddItem(0, "Volume", buf)->disabled = !audio;
      snprintf(buf, sizeof(buf), "%d", g_config.audio_freq);
      AddItem(9, "Frequenza", buf)->disabled = !audio || g_config.enable_msu;
      snprintf(buf, sizeof(buf), "%d", g_config.audio_samples);
      AddItem(10, "Buffer", buf)->disabled = !audio;
      AddItem(11, "Canali", g_config.audio_channels == 1 ? "Mono" : "Stereo")->disabled = !audio;
      AddHeader("Musica e suoni");
      // the ALBW songs (13 and 25) change the game's music only: with both
      // played by the MSU the option has no effect, its value counts again
      // when the game's song plays (MSU off, file missing or unreadable)
      bool albw_msu = msu && ZeldaMsuHasTrackFile(13) && ZeldaMsuHasTrackFile(25);
      AddItem(2, "Musiche come A Link Between Worlds", YesNo(g_config.albw_music))->disabled = !live || albw_msu;
      int first = g_num_items;
      AddFeatureAt(kFeatures0_DisableLowHealthBeep, kGameInAudio);
      for (int i = first; i < g_num_items; i++)
        g_items[i].disabled = !live;
      AddHeader("Musica MSU");
      AddItem(3, "Attiva MSU", YesNo(g_config.enable_msu != 0))->disabled = !audio;
      int ver = 0;
      for (int i = 0; i < 4; i++)
        if (kMsuVersions[i] == g_msu_version)
          ver = i;
      AddItem(4, "Versione MSU", kMsuVersionNames[ver])->disabled = !msu;
      snprintf(buf, sizeof(buf), "%d%%", g_config.msuvolume);
      AddItem(12, "Volume MSU", buf)->disabled = !msu;
      AddItem(6, "Riprendi MSU", YesNo(g_config.resume_msu))->disabled = !msu;
    }
    break;
  case kPage_Controls:
    for (int i = 0; i < 12; i++) {
      Config_KeyName(Config_GetKeyForCmd(kKeys_Controls + i), buf2, sizeof(buf2));
      // testo tagliato se troppo lungo: va bene (gcc -Werror su Linux vuole il risultato usato)
      if (snprintf(buf, sizeof(buf), "%s   -   %s", buf2, Host_PadButtonLabel(Config_GetPadButtonForCmd(kKeys_Controls + i))) < 0)
        buf[0] = 0;
      AddItem(i, kControlNames[i], buf);
    }
    // the buttons and LT/RT as in the launcher's controller, then Playing
    // LT and RT: a keyboard key (Y and U by default) and a pad button (the
    // trigger by default, none when another command took the trigger),
    // named as on the pad used last; an SNES-style pad has none
    for (int t = 0; t < 2; t++) {
      int k = Config_GetKeyForCmd(kKeys_LT + t);
      int trigger = kGamepadBtn_LT + t, b = Config_GetPadButtonForCmd(kKeys_LT + t);
      if (b < 0 && FindCmdForGamepadButton(trigger, 0) == 0)
        b = trigger;
      Config_KeyName(k, buf2, sizeof(buf2));
      if (Host_PadConnected() && !Host_PadHasTriggers())
        snprintf(buf, sizeof(buf), "%s", k ? buf2 : "-");
      else if (snprintf(buf, sizeof(buf), "%s   -   %s", k ? buf2 : "-", Host_PadButtonLabel(b)) < 0)
        buf[0] = 0;
      AddItem(16 + t, Host_PadButtonLabel(trigger), buf);
    }
    Config_KeyName(Config_GetKeyForCmd(kKeys_HdMenu), buf2, sizeof(buf2));
    if (snprintf(buf, sizeof(buf), "%s   -   %s", buf2, Host_PadButtonLabel(Config_GetPadButtonForCmd(kKeys_HdMenu))) < 0)
      buf[0] = 0;
    AddItem(12, "Menu opzioni", buf);
    // held: rewind as in the emulators (up to a minute), and the zoom of the
    // continuous world. The key alone when there is no pad button: the zoom's
    // is the same - that stands for none
    for (int i = 0; i < 3; i++) {
      static const uint8 kIds[3] = { 15, 18, 19 };
      static const char *const kNames[3] = { "Riavvolgi", "Zoom: ingrandisci", "Zoom: riduci" };
      int cmd = CaptureCmd(kIds[i]), b = Config_GetPadButtonForCmd(cmd);
      Config_KeyName(Config_GetKeyForCmd(cmd), buf2, sizeof(buf2));
      if (b < 0)
        snprintf(buf, sizeof(buf), "%s", buf2);
      else if (snprintf(buf, sizeof(buf), "%s   -   %s", buf2, Host_PadButtonLabel(b)) < 0)
        buf[0] = 0;
      AddItem(kIds[i], kNames[i], buf);
    }
    AddItem(14, "Vibrazione del controller", kLevelNames[g_config.rumble & 3]);
    AddItem(13, "Ripristina tasti predefiniti", NULL);
    break;
  case kPage_Cheats:
    // as the launcher's Cheats page: the keys are chosen there
    for (int i = 0; i < countof(kCheats); i++) {
      if (i == 0 || i == kCheatsWithKey)
        AddHeader(i ? "Sempre attivi" : "Trucchi con un tasto");
      AddItem(i, kCheats[i].label, YesNo(*kCheats[i].on));
    }
    break;
  case kPage_Advanced:
    AddHeader("Compatibilit\xc3\xa0");
    AddLauncherOption(kOpt_NoSpriteLimit);
    AddLauncherOption(kOpt_UnchangedSprites);
    AddLauncherOption(kOpt_NoVisualFixes);
    break;
  case kPage_Achievements:
    // as the launcher's Achievements page: the switch, then the list
    AddHeader("Obiettivi");
    AddItem(1, "Attiva obiettivi", YesNo(g_config.achievements));
    if (g_config.achievements)
      BuildAchievements();
    break;
  case kPage_Saves:
    AddItem(103, "Azione sugli slot", g_slot_action_save ? "Salva" : "Carica");
    for (int i = 0; i < kNumQuickSlots; i++) {
      char name[64];
      QuickSlotName(i, name, sizeof(name));
      FormatFileTime(name, buf2, sizeof(buf2));
      snprintf(buf, sizeof(buf), Tr("Slot %d"), i + 1);
      AddItem(i, buf, buf2);
    }
    break;
  }
}

// dir: -1/+1 per sinistra/destra, 0 per conferma
static void Activate(int id, int dir) {
  if (id == kHeaderId)
    return;
  // nelle pagine delle opzioni A non cambia niente (solo Sinistra e Destra,
  // come dice la riga di aiuto): A serve a entrare nelle pagine e per le azioni
  int page = g_page;
  if (page == kPage_Items || page == kPage_General || page == kPage_Interface || page == kPage_Advanced)
    page = kPage_Game;  // their ids are those of kPage_Game
  if (page == kPage_Achievements) {
    // only the switch changes, with Left and Right as the other options
    if (id == 1 && dir != 0)
      HdAch_SetOn(!g_config.achievements);
    return;
  }
  if (page == kPage_Cheats) {
    if (dir != 0)
      *kCheats[id].on = !*kCheats[id].on;
    return;
  }
  if (id >= kOpt_Scale && id < kOpt_End && (page == kPage_Graphics || page == kPage_Game)) {
    if (dir != 0)
      ChangeLauncherOption(id, dir);
    return;
  }
  if (dir == 0 && (page == kPage_Graphics || page == kPage_Game || page == kPage_Audio))
    return;
  if (page == kPage_Game && id >= kGfxInGame && id < kGameInAudio)
    page = kPage_Graphics, id -= kGfxInGame;
  else if (page == kPage_Audio && id >= kGameInAudio)
    page = kPage_Game, id -= kGameInAudio;
  switch (page) {
  case kPage_Main:
    if (dir != 0)
      return;
    if (id == 0) HdMenu_Close();
    else if (id == 99) { HdMenu_Close(); Host_Quit(); }
    else { g_page = id; g_scroll = 0; }
    break;
  case kPage_Graphics:
    if (id == 1) {
      Host_SetDisplayMode((Host_GetDisplayMode() + (dir < 0 ? 2 : 1)) % 3);
    } else if (id == 28) {
      g_config.ignore_aspect_ratio = !g_config.ignore_aspect_ratio;
      Host_ApplyScreenOptions();
    } else if (id == 29) {
      // the black and white pages work with OpenGL at 100 Hz or more (main.c)
      int mode = (FilterMode() + (dir < 0 ? 3 : 1)) % 4;
      g_config.linear_filtering = mode != 0;
      g_config.motion_clarity = mode >= 2 ? mode - 1 : 0;
      Host_ApplyScreenOptions();
    } else if (id == 30) {
      // on: in place of another shader, as in the launcher
      Host_SetShader(FsShaderOn() ? NULL : kFsShader);
      g_shader_dirty = true;
    } else if (id == 26) {
      // the palaces' medallion changes when its graphics are loaded again
      g_config.official_artwork = !g_config.official_artwork;
    } else if (id == 27) {
      g_config.triforce_title = !g_config.triforce_title;
    } else if (id == 2) {
      g_config.enhanced_mode7 = !g_config.enhanced_mode7;
      if (Host_IsOpenGL())
        Host_SetPpuRenderFlags(Host_GetPpuRenderFlags() ^ kPpuRenderFlags_4x4Mode7);
    } else if (id == 24) {
      g_config.sharp_triforce = !g_config.sharp_triforce;
    } else if (id == 3) {
      Host_SetPerfInTitle(!g_config.display_perf_title);
    } else if (id == 25) {
      Host_SetVSync(!g_config.vsync);
    } else if (id == 4 || id == 22) {
      // testo nitido e testo moderno: accenderne uno spegne l'altro
      bool *opt = id == 4 ? &g_config.hd_text : &g_config.modern_text;
      *opt = !*opt;
      if (*opt)
        *(id == 4 ? &g_config.modern_text : &g_config.hd_text) = false;
    } else if (id == 5) {
      g_config.high_refresh = !g_config.high_refresh;
    } else if (id == 6) {
      g_config.dynamic_light = !g_config.dynamic_light;
    } else if (id == 23) {
      g_config.fx_pit = !g_config.fx_pit;
    } else if (id == 19) {
      // Link e la sua palette subito
      g_config.blond_link = !g_config.blond_link;
      HdArt_Apply();
    } else if (id == 20 || id == 21) {
      // meno flash VC o GBA: accenderne uno spegne l'altro
      uint32 bit = id == 20 ? kFeatures0_DimFlashes : kFeatures0_DimFlashesGba;
      bool on = !(g_config.features0 & bit);
      SetFeature(kFeatures0_DimFlashes | kFeatures0_DimFlashesGba, false);
      SetFeature(bit, on);
      Palette_ApplyDimFlashFloor((g_config.features0 & kFeatures0_DimFlashes) != 0);
    } else if (id >= 7 && id <= 17) {
      bool *opt[11] = { &g_config.fx_heat, &g_config.fx_window_rays, &g_config.fx_item_glow,
                       &g_config.fx_fog, &g_config.fx_rain, &g_config.fx_menu_blur,
                       &g_config.fx_sprite_shadows, &g_config.fx_soft_iris, &g_config.fx_button_hints,
                       &g_config.fx_water, &g_config.fx_whirlpool };
      *opt[id - 7] = !*opt[id - 7];
    }
    break;
  case kPage_Game:
    if (id == 100) {
      g_config.text_speed = (g_config.text_speed + (dir < 0 ? 2 : 1)) % 3;
      g_text_speed = g_config.text_speed;
    } else if (id == 101) {
      // the next or previous language of the list, as in the launcher
      int list[countof(kLanguageNames)];
      int n = AvailableLanguages(list), cur = CurrentLanguage(), at = 0;
      for (int i = 0; i < n; i++)
        if (list[i] == cur)
          at = i;
      if (n < 2)
        return;
      g_config.language = kLanguageNames[list[(at + (dir < 0 ? n - 1 : 1)) % n]].code;
      g_lang_dirty = true;
      ZeldaSetLanguage(g_config.language);
      Font_Load();
      HdWorld_RedrawImages();  // the letters of the weathervane (hud_it.c)
    } else if (id == 113) {
      // (HdMenu_HoldLakeClearing)
      g_config.lake_clearing = !g_config.lake_clearing;
    } else if (id == 115) {
      // turned off, the shop goes when its area is loaded again
      g_config.dark_world_shops_gba = !g_config.dark_world_shops_gba;
    } else if (id == 116) {
      g_config.hero_mode = !g_config.hero_mode;
    } else if (id == 117) {
      // dimmed inside the palace and on the Pyramid (LinkAtFsPalace): the
      // doorway comes and goes when the Pyramid is loaded again
      // ("Sword and items as on GBA" is on only while Link is inside the
      // palace: WantedFeatures)
      g_config.four_swords_palace = !g_config.four_swords_palace;
    } else if (id == 114) {
      g_config.autosave = !g_config.autosave;
    } else if (id == 103) {
      g_config.stuck_arrows = !g_config.stuck_arrows;
    } else if (id == 104) {
      g_config.hurricane_spin = !g_config.hurricane_spin;
    } else if (id == 111) {
      g_config.modern_items = !g_config.modern_items;
    } else if (id == 112) {
      // modern or improved dungeon map, not both
      g_config.modern_map = !g_config.modern_map;
      if (g_config.modern_map)
        SetFeature(kFeatures0_ImprovedDungeonMap, false);
    } else if (id == 110) {
      // GBA HUD or modern HUD, not both
      g_config.gba_hud = !g_config.gba_hud;
      if (g_config.gba_hud)
        SetFeature(kFeatures0_ModernHud, false);
    } else if (id == 109) {
      g_config.fsa_items = !g_config.fsa_items;
    } else if (id == 107) {
      // spenta: la roccia accesa si spegne subito (GbaRock_Frame); accesa:
      // la prossima roccia nasce entrando in un'area
      g_config.enchanted_rocks = !g_config.enchanted_rocks;
    } else if (id == 108) {
      // subito: solo le voci GBA della tabella dei danni (overworld.c)
      g_config.gba_damage = !g_config.gba_damage;
      Overworld_ApplyGbaDamage(g_config.gba_damage);
    } else if (id == 105 || id == 106) {
      bool *opt = id == 105 ? &g_config.item_on_x : &g_config.item_on_lr;
      *opt = !*opt;
      // tasti L e R per gli oggetti oppure cambio oggetti con L e R
      // (both only with a pad: the switching goes on LT and RT)
      if (id == 106 && g_config.item_on_lr && !Host_TriggersAvailable())
        SetFeature(kFeatures0_SwitchLR | kFeatures0_SwitchLRLimit, false);
    } else {
      uint32 bit = kFeatureOptions[id].bit;
      SetFeature(bit, !(g_config.features0 & bit));
      if (bit == kFeatures0_SwitchLR && !(g_config.features0 & bit))
        SetFeature(kFeatures0_SwitchLRLimit, false);
      if (bit == kFeatures0_SwitchLR && (g_config.features0 & bit) && !Host_TriggersAvailable())
        g_config.item_on_lr = false;
      if (bit == kFeatures0_ModernHud && (g_config.features0 & bit))
        g_config.gba_hud = false;
      if (bit == kFeatures0_ImprovedDungeonMap && (g_config.features0 & bit))
        g_config.modern_map = false;
      if (bit == kFeatures0_SwordAndItems)
        Config_ApplySwordAndItems();
    }
    break;
  case kPage_Audio:
    if (id == 0)
      Host_AdjustVolume(dir < 0 ? -1 : 1);
    else if (id == 2) {
      g_config.albw_music = !g_config.albw_music;
      Audio_ApplyAlbwMusic();
    } else if (id == 3 || id == 4) {
      // MSU on/off or another version, at once: the sound at the frequency
      // of its files (48000 for OPUZ, 44100 for PCM)
      if (id == 4) {
        int ver = 0;
        for (int i = 0; i < 4; i++)
          if (kMsuVersions[i] == g_msu_version)
            ver = i;
        g_msu_version = kMsuVersions[(ver + (dir < 0 ? 3 : 1)) % 4];
      }
      uint8 msu = (id == 3 && g_config.enable_msu) ? 0 : g_msu_version;
      if (msu)
        Host_SetAudioFreq(msu & kMsuEnabled_Opuz ? 48000 : 44100);
      g_config.enable_msu = msu;
      ZeldaMsuSwitch(msu);
    } else if (id == 12) {
      // the MSU music only, in steps of 5 as the general volume
      g_config.msuvolume = (uint8)IntMin(IntMax(0, g_config.msuvolume + (dir < 0 ? -5 : 5)), 100);
    } else if (id == 6) {
      g_config.resume_msu = !g_config.resume_msu;
    } else if (id == 7) {
      g_config.mute = !g_config.mute;
    } else if (id == 8) {
      // audio on (at the frequency of the MSU files, if the MSU is on) or off
      int freq = g_config.enable_msu ? (g_config.enable_msu & kMsuEnabled_Opuz ? 48000 : 44100) : g_config.audio_freq;
      Host_SetAudioOutput(!Host_AudioOn(), freq, g_config.audio_samples, g_config.audio_channels);
    } else if (id == 9 || id == 10) {
      // the values of the launcher's lists
      static const int kFreqs[5] = { 48000, 44100, 32000, 22050, 11025 };
      static const int kBuffers[4] = { 512, 1024, 2048, 4096 };
      const int *list = id == 9 ? kFreqs : kBuffers;
      int n = id == 9 ? 5 : 4, cur = id == 9 ? g_config.audio_freq : g_config.audio_samples, at = 0;
      for (int i = 0; i < n; i++)
        if (list[i] == cur)
          at = i;
      int v = list[(at + (dir < 0 ? n - 1 : 1)) % n];
      Host_SetAudioOutput(true, id == 9 ? v : g_config.audio_freq, id == 10 ? v : g_config.audio_samples, g_config.audio_channels);
    } else if (id == 11) {
      Host_SetAudioOutput(true, g_config.audio_freq, g_config.audio_samples, g_config.audio_channels == 1 ? 2 : 1);
    }
    break;
  case kPage_Controls:
    if (id == 14) {
      if (dir == 0)  // scelta: solo Sinistra e Destra
        return;
      // spenta, leggera, media, forte; una vibrazione di prova con la nuova forza
      g_config.rumble = (g_config.rumble + (dir < 0 ? 3 : 1)) & 3;
      Host_Rumble(1.0f, 0.0f, 500);  // as a game rumble (hd_rumble.c)
      return;
    }
    if (dir != 0)
      return;
    if (id == 13) {
      Config_ResetControlsToDefault();
      g_controls_dirty = true;
      HdMenu_ShowMessage("Tasti predefiniti ripristinati");
    } else {
      g_capture = id;
    }
    break;
  case kPage_Saves:
    if (id == 103) {
      if (dir != 0)  // scelta: solo Sinistra e Destra
        g_slot_action_save = !g_slot_action_save;
    } else if (dir == 0) {
      QuickSlotAction(id);
    }
    break;
  }
}

// ---------------------------------------------------------------------------
// Input

// Cursore dentro l'elenco e non su un'intestazione (si va avanti nel verso dir)
static void FixCursor(int *cur, int dir) {
  if (*cur >= g_num_items) *cur = g_num_items - 1;
  if (*cur < 0) *cur = 0;
  for (int n = 0; n < g_num_items && (g_items[*cur].id == kHeaderId || g_items[*cur].disabled); n++)
    *cur = (*cur + dir + g_num_items) % g_num_items;
}

enum { kAct_None, kAct_Up, kAct_Down, kAct_Left, kAct_Right, kAct_Ok, kAct_Back, kAct_Close };

static void DoAction(int act) {
  // any action but going up and down can change what is under the menu
  if (act > kAct_Down)
    HdMenu_UnderChanged();
  BuildItems();
  int *cur = &g_cursor[g_page];
  FixCursor(cur, 1);
  switch (act) {
  case kAct_Up:
    *cur = (*cur + g_num_items - 1) % g_num_items;
    FixCursor(cur, -1);
    break;
  case kAct_Down:
    *cur = (*cur + 1) % g_num_items;
    FixCursor(cur, 1);
    break;
  case kAct_Left: if (!g_items[*cur].disabled) Activate(g_items[*cur].id, -1); break;
  case kAct_Right: if (!g_items[*cur].disabled) Activate(g_items[*cur].id, 1); break;
  case kAct_Ok: if (!g_items[*cur].disabled) Activate(g_items[*cur].id, 0); break;
  case kAct_Back:
    if (g_page == kPage_Main) HdMenu_Close();
    else g_page = kPage_Main, g_scroll = 0;
    break;
  case kAct_Close: HdMenu_Close(); break;
  }
  // an option changed: the game behind the menu shows it at once (Link's
  // tiles and palette, as the next game frame would upload them)
  if ((act == kAct_Left || act == kAct_Right || act == kAct_Ok) && g_menu_open)
    NMI_UploadWhileStopped();
}

bool HdMenu_IsOpen() {
  return g_menu_open;
}

// Draws of the game since something under the menu could change. Its darkening
// and blur take kUnderFade draws to come and go
enum { kUnderFade = 8 };
static int g_under_draws;

bool HdMenu_UnderStill(void) {
  return g_menu_open && g_under_draws >= kUnderFade;
}

void HdMenu_UnderChanged(void) {
  g_under_draws = 0;
}

uint32 HdMenu_Features0() {
  return g_menu_open ? g_wanted_zelda_features : enhanced_features0;
}

void HdMenu_Open() {
  if (g_menu_open)
    return;
  g_menu_open = true;
  g_page = kPage_Main;
  g_scroll = 0;
  g_capture = -1;
  g_open_anim = 0;
  HdMenu_UnderChanged();
  HdChime_Play(kChime_MenuOpen);
  Font_Load();
  Host_ClearInputs();
}

void HdMenu_Close() {
  if (!g_menu_open)
    return;
  g_menu_open = false;
  HdChime_Play(kChime_MenuClose);
  g_capture = -1;
  SaveSettings();
  g_controls_dirty = false;
  Host_ClearInputs();
}

// A quick save just loaded (SaveLoadSlot) brings its continuous world setting:
// set in the game and in the ini, so the launcher shows it too
void HdMenu_SetContinuousWorld(bool on) {
  if (on == ((g_config.features0 & kFeatures0_ContinuousWorld) != 0) || (on && !g_config.new_renderer))
    return;
  SetFeature(kFeatures0_ContinuousWorld, on);
  SaveSettings();
  HdMenu_ShowMessage(on ? "Mondo continuo acceso dal salvataggio" : "Mondo continuo spento dal salvataggio");
}

// Command of the Controls row waiting for a key or button
static int CaptureCmd(int id) {
  return id == 12 ? kKeys_HdMenu : id == 15 ? kKeys_Rewind : id == 16 ? kKeys_LT : id == 17 ? kKeys_RT :
         id == 18 ? kKeys_ZoomIn : id == 19 ? kKeys_ZoomOut : kKeys_Controls + id;
}

// LT and RT rows: the keyboard key can be removed (Delete)
static bool CaptureKeyboardOnly(void) {
  return g_capture == 16 || g_capture == 17;
}

// Name on screen of the command that has a key, for "already used by"
static const char *OwnerName(int cmd) {
  if (cmd >= kKeys_Controls && cmd < kKeys_Controls + 12)
    return Tr(kControlNames[cmd - kKeys_Controls]);
  if (cmd == kKeys_HdMenu)
    return Tr("Menu opzioni");
  if (cmd == kKeys_Rewind)
    return Tr("Riavvolgi");
  if (cmd >= kKeys_ZoomIn && cmd <= kKeys_ZoomOut_Last)
    return Tr(cmd < kKeys_ZoomOut ? "Zoom: ingrandisci" : "Zoom: riduci");
  if (cmd == kKeys_LT || cmd == kKeys_RT)
    return Host_PadButtonLabel(cmd == kKeys_LT ? kGamepadBtn_LT : kGamepadBtn_RT);
  return Config_CmdName(cmd);
}

bool HdMenu_LastInputPad(void) {
  return g_last_input_pad;
}

// The buttons written on the item menu are those of the keyboard or of the pad
static void SetLastInputPad(bool pad) {
  if (pad != g_last_input_pad)
    HdMenu_UnderChanged();
  g_last_input_pad = pad;
}

bool HdMenu_HandleKey(int code, int mod, bool pressed) {
  int cmd = FindCmdForSdlKey(code, mod);
  if (pressed)
    SetLastInputPad(false);
  if (!g_menu_open) {
    if (cmd == kKeys_HdMenu && pressed) {
      HdMenu_Open();
      return true;
    }
    return false;
  }
  if (!pressed)
    return true;
  if (g_capture >= 0) {
    HdMenu_UnderChanged();
    if (code == SDLK_ESCAPE) {
      g_capture = -1;
    } else if (code == SDLK_DELETE && CaptureKeyboardOnly()) {
      Config_ClearKeyForCmd(CaptureCmd(g_capture));
      g_controls_dirty = true;
      g_capture = -1;
    } else if (code != SDLK_LSHIFT && code != SDLK_RSHIFT && code != SDLK_LCTRL &&
               code != SDLK_RCTRL && code != SDLK_LALT && code != SDLK_RALT &&
               code != SDLK_COMMA) {  // la virgola separa i tasti nella riga Controls dell'ini
      // keyboard: a key already used is refused; pad: the button moves
      // to the command chosen last (Config_SetPadButtonForCmd), as in the launcher
      int key = 0, owner = Config_SetKeyForCmd(CaptureCmd(g_capture), code, mod, &key);
      if (owner) {
        char name[48], msg[160];
        Config_KeyName(key, name, sizeof(name));
        snprintf(msg, sizeof(msg), Tr("Tasto %s gi\xc3\xa0 usato da %s"), name, OwnerName(owner));
        HdMenu_ShowMessage(msg);
      } else {
        g_controls_dirty = true;
      }
      g_capture = -1;
    }
    return true;
  }
  int act = kAct_None;
  switch (code) {
  case SDLK_UP: act = kAct_Up; break;
  case SDLK_DOWN: act = kAct_Down; break;
  case SDLK_LEFT: act = kAct_Left; break;
  case SDLK_RIGHT: act = kAct_Right; break;
  case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: act = kAct_Ok; break;
  case SDLK_ESCAPE: case SDLK_BACKSPACE: act = kAct_Back; break;
  default:
    if (cmd >= kKeys_Controls && cmd <= kKeys_Controls_Last) {
      static const uint8 kMap[12] = { kAct_Up, kAct_Down, kAct_Left, kAct_Right, kAct_None, kAct_Ok,
                                      kAct_Ok, kAct_Back, kAct_None, kAct_None, kAct_None, kAct_None };
      act = kMap[cmd - kKeys_Controls];
    } else if (cmd == kKeys_HdMenu) {
      act = kAct_Close;
    }
  }
  DoAction(act);
  return true;
}

bool HdMenu_HandlePadButton(int button, bool pressed) {
  if (pressed)
    SetLastInputPad(true);
  if (!g_menu_open)
    return false;
  if (!pressed)
    return true;
  if (g_capture >= 0) {
    HdMenu_UnderChanged();
    // an SNES-style pad has no LT and RT: their rows take only keyboard keys
    if (button == kGamepadBtn_Back || (CaptureKeyboardOnly() && !Host_PadHasTriggers())) {
      g_capture = -1;
    } else {
      Config_SetPadButtonForCmd(CaptureCmd(g_capture), button);
      g_controls_dirty = true;
      g_capture = -1;
    }
    return true;
  }
  int act = kAct_None;
  switch (button) {
  case kGamepadBtn_DpadUp: act = kAct_Up; break;
  case kGamepadBtn_DpadDown: act = kAct_Down; break;
  case kGamepadBtn_DpadLeft: act = kAct_Left; break;
  case kGamepadBtn_DpadRight: act = kAct_Right; break;
  case kGamepadBtn_A: case kGamepadBtn_Start: act = kAct_Ok; break;
  case kGamepadBtn_B: case kGamepadBtn_Back: act = kAct_Back; break;
  default:
    if (Config_GetPadButtonForCmd(kKeys_HdMenu) == button)
      act = kAct_Close;
  }
  DoAction(act);
  return true;
}

void HdMenu_HandleStick(uint8 dir_bits) {
  if (dir_bits)
    SetLastInputPad(true);
  if (!g_menu_open || g_capture >= 0) {
    g_last_stick = dir_bits;
    return;
  }
  uint8 newly = dir_bits & ~g_last_stick;
  g_last_stick = dir_bits;
  if (newly & 0x10) DoAction(kAct_Up);
  else if (newly & 0x20) DoAction(kAct_Down);
  else if (newly & 0x40) DoAction(kAct_Left);
  else if (newly & 0x80) DoAction(kAct_Right);
}

// ---------------------------------------------------------------------------
// Disegno

// Top row of the hint card row drawn in this frame (DrawHints), -1 = none
static int g_hints_top = -1;
static void DrawPanel(Canvas *cv, int x, int y, int w, int h, uint32 color, float a);

// Short message: the same card as the hints, on their row or just above them
// when they are shown (it does not cover them)
static void DrawMessage(Canvas *cv) {
  const char *msg = g_rewinding ? Tr("Riavvolgimento") : g_message;
  if (!g_rewinding && (!g_message_timer || !g_message[0]))
    return;
  // the options menu is over everything: a message of the game (a quick
  // save loaded) waits for it to close
  if (!g_rewinding && g_menu_open && !g_message_menu)
    return;
  int y = g_hints_top >= 0 ? g_hints_top - 3 - 20 : cv->height - 24;
  // too long for the screen: on two lines
  char line[160];
  const char *rest = TwoLines(msg, cv->width - 24, line, sizeof(line));
  int w = IntMax(TextWidth(line), TextWidth(rest)) + 16, h = rest[0] ? 33 : 20;
  int x = (cv->width - w) / 2;
  y -= h - 20;
  DrawPanel(cv, x, y, w, h, 0x101020, 0.70f);
  DrawText(cv, (cv->width - TextWidth(line)) / 2, y + 1, line, 0xf8e070);
  DrawText(cv, (cv->width - TextWidth(rest)) / 2, y + 14, rest, 0xf8e070);
}

// Trophy of the achievement cards, drawn here: 1 outline, 2 gold, 3 light
static const char *const kTrophy[16] = {
  "..11111111111..",
  "111322222222111",
  "1.13222222221.1",
  "1.13222222221.1",
  "1..132222221..1",
  ".1.132222221.1.",
  "..11322222211..",
  "....1322221....",
  ".....13221.....",
  "......121......",
  "......121......",
  ".....12221.....",
  "....1322221....",
  "...111111111...",
  "...132222221...",
  "...111111111...",
};

// The trophy at x, y: gold, or grey for an achievement still locked
static void DrawTrophy(Canvas *cv, int x, int y, bool gold) {
  static const uint32 kColors[2][4] = { { 0, 0x303038, 0x585868, 0x787888 }, { 0, 0x583010, 0xd8a020, 0xf8e8a0 } };
  for (int r = 0; r < 16; r++)
    for (int c = 0; c < 15; c++)
      if (kTrophy[r][c] != '.')
        Canvas_Pixel(cv, x + c, y + r, kColors[gold][kTrophy[r][c] - '0']);
}

// Capitals of the game's style without shadow: the narrow font of the item
// names (6 rows) or the small one of the headers (5 rows, small); the
// letters without accent. Returns the right end; cv NULL: only measuring
static int DrawCapsText(Canvas *cv, int x, int y, const char *s, uint32 color, bool small) {
  while (*s) {
    uint32 u = Font_BaseLetter(Utf8Next(&s));
    char c = u >= 'a' && u <= 'z' ? (char)(u - 32) : u < 0x80 ? (char)u : '?';
    const char *const *g = small ? HudIt_SmallGlyph(c) : HudIt_NarrowGlyph(c);
    if (!g) {
      x += 3;
      continue;
    }
    int w = (int)strlen(g[0]);
    for (int r = 0; r < (small ? 5 : 6) && cv; r++)
      for (int b = 0; b < w; b++)
        if (g[r][b] == '#')
          Canvas_Pixel(cv, x + b, y + r, color);
    x += w + 1;
  }
  return x;
}

// First row under the HUD drawn on the columns x0 and right of them, 0 if
// none: the rows of HUD pixels (alpha 2: the modern HUD and BG3, so the
// classic and GBA HUD too) from the top down to a gap; a HUD reaching past
// the top 40% of the screen (BG3 used for something else) does not count
static int HudBottomFrom(Canvas *cv, int x0) {
  int bottom = 0, gap = 0, s = cv->scale, limit = cv->height * 40 / 100;
  for (int y = 0; y < limit; y++) {
    const uint32 *row = (const uint32 *)(cv->pixels + y * s * cv->pitch);
    bool hud = false;
    for (int x = IntMax(x0, 0); x < cv->width && !hud; x++)
      hud = (row[x * s] >> 24) == 2;
    if (hud)
      bottom = y + 1, gap = 0;
    else if (bottom && ++gap >= 6)
      return bottom;
  }
  return bottom < limit - 6 ? bottom : 0;
}

// The achievement on screen: as the trophy cards of the PlayStation, a card
// on the right taking the same part of the screen (a third of the width, a
// tenth of the height, wider only for a longer title), with the trophy, the
// title and "Achievement unlocked!" smaller, in capitals of the game's style
// about 7/10 as tall as the title's: the narrow ones of the item names (6
// rows) under the game font (capitals of 10), the small ones of the headers
// (5) under the modern one (7); it goes under
// the HUD drawn on that side (never lower while it is shown, so a HUD that
// blinks does not move it). It fades in sliding a little to the left and
// fades out sliding back to the right
enum { kAchMargin = 4, kGameTitleTop = 2, kGameTitleH = 12 };
static void DrawAchievement(Canvas *cv) {
  static int prev_in, card_y;
  if (!g_ach_count || g_menu_open)
    return;
  const char *name = g_ach_names[0], *head = Tr("Obiettivo ottenuto!");
  // the title in the modern font (g_menu_modern) or the game's (DrawChar):
  // first row of its ink in the glyph and rows from the capitals to the
  // bottom of the descenders (shadow included)
  int title_top = g_menu_modern ? 4 : kGameTitleTop, title_h = g_menu_modern ? 10 : kGameTitleH;
  bool head_small = g_menu_modern;
  int head_h = head_small ? 5 : 6, text_h = title_h + 2 + head_h;
  // the same margin above, below and left of the trophy and the text
  int inner = IntMax(16, text_h), h = inner + 2 * kAchMargin, text_x = kAchMargin + 15 + 6;
  int w = IntMax(cv->width * 34 / 100, IntMax(TextWidth(name), DrawCapsText(NULL, 0, 0, head, 0, head_small)) + text_x + 10);
  int x = cv->width - cv->width * 17 / 1000 - w;
  int in = kAchFrames - g_ach_timer;
  if (in < prev_in)
    card_y = 0;  // a new card
  prev_in = in;
  card_y = IntMax(card_y, IntMax(cv->height * 3 / 100, HudBottomFrom(cv, x) + 3));
  int y = card_y, shift = cv->width / 100;
  float a = 1.0f;
  if (in < kAchFadeIn) {
    float t = (float)in / kAchFadeIn;
    a = t;
    x += (int)((1 - t) * (1 - t) * shift + 0.5f);
  } else if (g_ach_timer < kAchFadeOut) {
    float t = 1.0f - (float)g_ach_timer / kAchFadeOut;
    a = 1 - t;
    x += (int)(t * t * shift + 0.5f);
  }
  DrawPanel(cv, x, y, w, h, 0x1c1c22, 0.85f * a);
  g_draw_alpha = a;
  DrawTrophy(cv, x + kAchMargin, y + kAchMargin + (inner - 16) / 2, true);
  int top = kAchMargin + (inner - text_h) / 2;
  DrawText(cv, x + text_x, y + top - title_top, name, 0xf0f0f0);
  DrawCapsText(cv, x + text_x, y + top + title_h + 2, head, 0x8c8c96, head_small);
  g_draw_alpha = 1.0f;
}

// Pixel mescolato con quello sotto (a = opacita')
static void BlendPixel(Canvas *cv, int x, int y, uint32 c, float a) {
  if ((unsigned)x >= (unsigned)cv->width || (unsigned)y >= (unsigned)cv->height)
    return;
  if (g_draw_bri < 15)
    c = HdFx_DimRgb(c, g_draw_bri);
  for (int yy = 0; yy < cv->scale; yy++) {
    uint32 *row = (uint32 *)(cv->pixels + (y * cv->scale + yy) * cv->pitch) + x * cv->scale;
    for (int xx = 0; xx < cv->scale; xx++) {
      uint32 o = row[xx];
      int r = (int)((o >> 16 & 0xff) * (1 - a) + (c >> 16 & 0xff) * a);
      int g = (int)((o >> 8 & 0xff) * (1 - a) + (c >> 8 & 0xff) * a);
      int b = (int)((o & 0xff) * (1 - a) + (c & 0xff) * a);
      row[xx] = 0x02000000 | r << 16 | g << 8 | b;
    }
  }
}

// ---------------------------------------------------------------------------
// Suggerimenti dei tasti in inventario e mappe: mostrano il tasto davvero
// assegnato, della tastiera o del pad secondo l'ultimo dispositivo usato.

enum { kBtn_Dpad = -1, kBtn_Select = 4, kBtn_Start = 5, kBtn_A = 6, kBtn_B = 7, kBtn_X = 8, kBtn_Y = 9, kBtn_L = 10 };

// Name of a key (SDL's, in English) in the language of the menus
static const char *KeyNameTr(const char *k) {
  // English name, then Italian, Spanish, French and German
  static const char *const kNames[][5] = {
    { "Return", "Invio", "Intro", "Entr\xc3\xa9" "e", "Eingabe" },
    { "Right Shift", "Maiusc dx", "May\xc3\xba" "s dcha", "Maj dr.", "Umschalt re." },
    { "Left Shift", "Maiusc sx", "May\xc3\xba" "s izda", "Maj g.", "Umschalt li." },
    { "Space", "Spazio", "Espacio", "Espace", "Leertaste" },
    { "Backspace", "Canc", "Retroceso", "Retour arr.", "R\xc3\xbc" "cktaste" },
    { "Right Ctrl", "Ctrl dx", "Ctrl dcha", "Ctrl dr.", "Strg re." },
    { "Left Ctrl", "Ctrl sx", "Ctrl izda", "Ctrl g.", "Strg li." },
  };
  int lang = HudIt_Active() ? 1 : HudEs_Active() ? 2 : HudFr_Active() ? 3 : HudDe_Active() ? 4 : 0;
  for (int i = 0; i < countof(kNames); i++)
    if (!strcmp(k, kNames[i][0]))
      return kNames[i][lang];
  return k;
}

static void ButtonName(int btn, char *buf, size_t size) {
  if (btn == kBtn_Dpad) {
    if (g_last_input_pad) {
      snprintf(buf, size, "%s", Tr("Croce"));
      return;
    }
    char k[4][48];
    for (int i = 0; i < 4; i++)
      Config_KeyName(Config_GetKeyForCmd(kKeys_Controls + i), k[i], sizeof(k[i]));
    if (!strcmp(k[0], "Up") && !strcmp(k[1], "Down") && !strcmp(k[2], "Left") && !strcmp(k[3], "Right"))
      snprintf(buf, size, "%s", Tr("Frecce"));
    else if (snprintf(buf, size, "%s %s %s %s", k[0], k[2], k[1], k[3]) < 0)
      buf[0] = 0;
    return;
  }
  if (g_last_input_pad) {
    snprintf(buf, size, "%s", Host_PadButtonLabel(Config_GetPadButtonForCmd(kKeys_Controls + btn)));
    return;
  }
  char k[48];
  Config_KeyName(Config_GetKeyForCmd(kKeys_Controls + btn), k, sizeof(k));
  if (k[0] && !k[1] && k[0] >= 'a' && k[0] <= 'z')
    k[0] -= 32;  // lettere in maiuscolo, come sui tasti
  snprintf(buf, size, "%s", KeyNameTr(k));
}

typedef struct Hint {
  int btn;
  const char *label;
} Hint;

// Riquadro scuro semitrasparente con gli angoli smussati
static void DrawPanel(Canvas *cv, int x, int y, int w, int h, uint32 color, float a) {
  for (int yy = 0; yy < h; yy++)
    for (int xx = 0; xx < w; xx++) {
      bool corner = (yy == 0 || yy == h - 1) && (xx == 0 || xx == w - 1);
      if (!corner)
        BlendPixel(cv, x + xx, y + yy, color, a);
    }
}

// Key cap kw pixels wide with its top edge at y, with the key name inside
static void DrawKeyCap(Canvas *cv, int x, int y, int kw, const char *name) {
  DrawPanel(cv, x, y, kw, 14, 0xe0e0e8, 1.0f);
  DrawPanel(cv, x + 1, y + 1, kw - 2, 12, 0x383848, 1.0f);
  DrawText(cv, x + 4, y - 2, name, 0xf8f8f8);
}

// Width of the hints a to b - 1 on one row, gap pixels between them
static int HintsWidth(const Hint *h, char names[][48], int a, int b, int gap) {
  int w = (b - a - 1) * gap;
  for (int i = a; i < b; i++)
    w += TextWidth(names[i]) + 8 + 4 + TextWidth(Tr(h[i].label));
  return w;
}

// The hints on one row; on two when the names of the keys are too long for the
// screen, split where the wider row is the shortest
static void DrawHints(Canvas *cv, const Hint *h, int n, int bottom) {
  enum { kGap = 14, kMinGap = 4, kRowH = 15 };
  char names[8][48];
  int split = n, room = cv->width - 2;
  for (int i = 0; i < n; i++)
    ButtonName(h[i].btn, names[i], sizeof(names[i]));
  if (HintsWidth(h, names, 0, n, kMinGap) > room) {
    for (int pass = 0; pass < 2; pass++) {
      int best = 1 << 30;
      for (int k = 1; k < n; k++) {
        int w = IntMax(HintsWidth(h, names, 0, k, kMinGap), HintsWidth(h, names, k, n, kMinGap));
        if (w < best)
          best = w, split = k;
      }
      if (best <= room || !g_menu_open || g_last_input_pad)
        break;
      // still too long: the keys that always work in the options menu
      // (HdMenu_HandleKey), whatever the controls are
      for (int i = 0; i < n; i++)
        snprintf(names[i], sizeof(names[i]), "%s", h[i].btn == kBtn_Dpad ? Tr("Frecce") :
                 h[i].btn == kBtn_A ? KeyNameTr("Return") : "Esc");
    }
  }
  int rows = split < n ? 2 : 1, widest = 0;
  // two rows end on the last line of the screen, clear of the options panel
  int y = rows == 2 ? cv->height - 2 * kRowH : cv->height - bottom;
  int gap[2], x0[2];
  for (int r = 0; r < rows; r++) {
    int a = r ? split : 0, b = r || rows == 1 ? n : split;
    // a narrower space between the hints when the row would not fit
    int w = HintsWidth(h, names, a, b, 0);
    gap[r] = b - a > 1 ? IntMax(kMinGap, IntMin(kGap, (cv->width - 16 - w) / (b - a - 1))) : 0;
    w += (b - a - 1) * gap[r];
    x0[r] = (cv->width - w) / 2;
    widest = IntMax(widest, w);
  }
  int top = rows == 2 ? y - 1 : y - 2;
  DrawPanel(cv, (cv->width - widest) / 2 - 8, top, widest + 16, rows == 2 ? 2 * kRowH + 1 : 20, 0x101020, 0.70f);
  g_hints_top = top;
  for (int i = 0; i < n; i++) {
    int r = i >= split, x = x0[r], ky = rows == 2 ? y + r * kRowH : y + 1;
    int kw = TextWidth(names[i]) + 8;
    DrawKeyCap(cv, x, ky, kw, names[i]);
    x0[r] = DrawText(cv, x + kw + 4, ky - 2, Tr(h[i].label), 0xf8e070) + gap[r];
  }
}

// Larghezza del riquadro piu' largo di una colonna di suggerimenti, con il
// margine interno pad
static int HintColumnWidth(const Hint *h, int n, int pad) {
  int w = 0;
  for (int i = 0; i < n; i++) {
    char name[48];
    ButtonName(h[i].btn, name, sizeof(name));
    int kw = TextWidth(name) + 8, lw = TextWidth(Tr(h[i].label));
    w = IntMax(w, IntMax(kw, lw) + pad);
  }
  return w;
}

// Suggerimenti in colonna ai lati dello schermo: per ognuno il tasto e sotto
// la sua azione, centrati nella fascia laterale
// Two cards: the second ends on the bottom red line of the Action box of the
// START menu (row 213 with the menu fully down, the same with and without
// extend_y); a column with one card starts at the same height
enum { kHintColumnBottom = 213, kHintCardGap = 3, kHintCardH = 37,
       kHintColumnTop = kHintColumnBottom + 1 - 2 * kHintCardH - kHintCardGap };
static void DrawHintColumn(Canvas *cv, const Hint *h, int n, int cx, int pad) {
  int y = kHintColumnTop + 3;  // the card starts 3 px above the key cap
  for (int i = 0; i < n; i++, y += kHintCardH + kHintCardGap) {
    char name[48];
    ButtonName(h[i].btn, name, sizeof(name));
    int kw = TextWidth(name) + 8, lw = TextWidth(Tr(h[i].label));
    int pw = (kw > lw ? kw : lw) + pad;
    DrawPanel(cv, cx - pw / 2, y - 3, pw, kHintCardH, 0x101020, 0.70f);
    DrawKeyCap(cv, cx - kw / 2, y, kw, name);
    DrawText(cv, cx - lw / 2, y + 15, Tr(h[i].label), 0xf8e070);
  }
}

// Contorno nero di 2 pixel attorno alle lettere dei tasti sul bordo sinistro
// dei riquadri dell'inventario (Y/X/L/R e la A rossa). Le lettere sono caselle
// dello strato 3: si cercano nella sua mappa (colonna 0) e se ne ricava la
// posizione sullo schermo dallo scorrimento, cosi' il contorno segue il menu
// anche mentre scende e risale.
static void DrawInventoryLetterOutlines(Canvas *cv) {
  if (main_module_index != 14 || submodule_index != 1 || HdInv_Enabled())
    return;
  Ppu *ppu = g_zenv.ppu;
  BgLayer *bg = &ppu->bgLayer[2];
  int ext = (cv->width - 256) / 2;
  int rows = bg->tilemapHigher ? 64 : 32;
  for (int ty = 0; ty + 1 < rows; ty++) {
    int base = bg->tilemapAdr + (ty & 31) * 32 + ((ty & 32) ? (bg->tilemapWider ? 0x800 : 0x400) : 0);
    int base2 = bg->tilemapAdr + ((ty + 1) & 31) * 32 + (((ty + 1) & 32) ? (bg->tilemapWider ? 0x800 : 0x400) : 0);
    uint16 top = ppu->vram[base & 0x7fff], bot = ppu->vram[base2 & 0x7fff];
    int t = top & 0x3ff, b = bot & 0x3ff;
    bool letter = (t == 0xf0 && (b == 0xf1 || b == 0xf0 || b == 0xf2)) ||
                  (t == 0x0e && b == 0x0f) || (t == 0x0c && b == 0x0d);
    if (!letter)
      continue;
    // forma della lettera (8x16), dalle due caselle a 2 bit per pixel
    uint8 glyph[16][8];
    for (int half = 0; half < 2; half++) {
      uint16 e = half ? bot : top;
      bool hf = (e & 0x4000) != 0, vf = (e & 0x8000) != 0;
      for (int r = 0; r < 8; r++) {
        uint16 w = ppu->vram[(bg->tileAdr + (e & 0x3ff) * 8 + (vf ? 7 - r : r)) & 0x7fff];
        for (int c = 0; c < 8; c++) {
          int bit = hf ? c : 7 - c;
          glyph[half * 8 + r][c] = ((w >> bit) & 1) | ((w >> (8 + bit)) & 1);
        }
      }
    }
    int wrap = rows * 8;
    int sy = ((ty * 8 - bg->vScroll) % wrap + wrap) % wrap;
    if (sy >= 256)
      sy -= wrap;
    int sx = ext - (bg->hScroll & 0xff);
    for (int y = -2; y < 18; y++)
      for (int x = -2; x < 10; x++) {
        if (y >= 0 && y < 16 && x >= 0 && x < 8 && glyph[y][x])
          continue;
        bool near = false;
        for (int dy = -2; dy <= 2 && !near; dy++)
          for (int dx = -2; dx <= 2 && !near; dx++) {
            if (abs(dx) + abs(dy) > 3)
              continue;  // angoli arrotondati
            int gy = y + dy, gx = x + dx;
            near = gy >= 0 && gy < 16 && gx >= 0 && gx < 8 && glyph[gy][gx];
          }
        // only over the game: the frame of the box under and over the letter
        // (interface, layer 2) stays whole
        int px = sx + x, py = sy + y;
        if (near && (unsigned)px < (unsigned)cv->width && (unsigned)py < (unsigned)cv->height &&
            ((const uint32 *)(cv->pixels + py * cv->scale * cv->pitch))[px * cv->scale] >> 24 != 2)
          Canvas_Pixel(cv, px, py, 0x000000);
      }
  }
}

// I suggerimenti stanno nelle fasce del widescreen (16:9, 16:10, 3:2, 18:9): in 4:3 non
// c'e' posto e coprirebbero il menu o uscirebbero dallo schermo
static bool ButtonHintsOn(void) {
  return g_config.fx_button_hints && g_zenv.ppu->extraLeftRight > 0;
}

static void DrawButtonHints(Canvas *cv) {
  if (!ButtonHintsOn() || main_module_index != 14)
    return;
  // il tasto della mappa e' X, oppure Select se a X e' assegnato un oggetto
  int map_btn = hud_cur_item_x != 0 ? kBtn_Select : kBtn_X;
  int sub = submodule_index;
  // inventario: ai lati, due e due, per non coprire i riquadri. Solo col menu
  // fermo in basso (Hud_BringMenuDown finito, 0xff18): mentre scende o risale
  // gli passerebbe sopra; spariscono appena si preme START per chiuderlo (5)
  // and stay hidden while it closes (6: its first frame is still at 0xff18)
  if (sub == 1 && !HdInv_Enabled() && (uint16)BG3VOFS_copy2 == 0xff18 && overworld_map_state != 5 && overworld_map_state != 6) {
    Hint left[2] = { { kBtn_Dpad, "Scegli" }, { kBtn_Start, "Chiudi" } };
    Hint right[2];
    int nr = 0;
    // SELECT salva solo con un oggetto su X (Hud_NormalMenu)
    if (sram_progress_indicator && hud_cur_item_x != 0)
      right[nr++] = (Hint){ kBtn_Select, "Salva" };
    // Le colonne stanno nelle fasce laterali: in 16:9 (71 px) con il margine
    // interno pieno, in 16:10 (51 px) con un margine piu' stretto. In 4:3 non
    // c'e' spazio: niente suggerimenti (sotto coprirebbero i riquadri)
    int side = (cv->width - 256) / 2, pad = 12;
    int need = IntMax(HintColumnWidth(left, 2, pad), HintColumnWidth(right, nr, pad));
    if (need > side - 2)
      pad = 4, need = IntMax(HintColumnWidth(left, 2, pad), HintColumnWidth(right, nr, pad));
    if (need <= side - 2) {
      DrawHintColumn(cv, left, 2, side / 2, pad);
      if (nr)
        DrawHintColumn(cv, right, nr, cv->width - side / 2, pad);
    }
  } else if (sub == 7 && overworld_map_state == 5) {  // mappa del mondo (non mentre si schiarisce)
    if ((overworld_map_flags & 1) && (enhanced_features0 & kFeatures0_ImprovedWorldMap)) {
      Hint h[4] = { { kBtn_A, "Segnalino" }, { kBtn_Y, "Centra su Link" }, { kBtn_B, "Veloce" }, { kBtn_L, "Riduci" } };
      DrawHints(cv, h, 4, 22);
    } else if (overworld_map_flags & 1) {
      Hint h[1] = { { kBtn_L, "Riduci" } };
      DrawHints(cv, h, 1, 22);
    } else {
      Hint h[2] = { { kBtn_L, "Ingrandisci" }, { map_btn, "Chiudi" } };
      DrawHints(cv, h, 2, 22);
    }
  } else if (sub == 3 && overworld_map_state >= 2 && overworld_map_state <= 5 && !HdInv_MapScreen()) {  // mappa del labirinto (fades with it)
    Hint h[2] = { { kBtn_Dpad, "Cambia piano" }, { map_btn, "Chiudi" } };
    DrawHints(cv, h, 2, 22);  // in basso al centro (il nome del labirinto sta in alto)
  }
}

// Labirinti per indice (cur_palace_index_x2 / 2): nome (sulla mappa del
// labirinto e, se banner, all'ingresso) e livello dei labirinti del Mondo
// delle Tenebre (0 = senza livello). Come su GBA (tabella dei messaggi
// 0x814e498) prigione del castello, Castello di Hyrule e torre di Agahnim
// non hanno la scritta all'ingresso.
typedef struct DungeonEntry {
  const char *name;
  uint8 level;
  bool banner;
} DungeonEntry;

static const DungeonEntry kDungeons[14] = {
  { "Prigione del castello", 0, false },
  { "Castello di Hyrule", 0, false },
  { "Palazzo dell'Est", 0, true },
  { "Castello di Sabbia", 0, true },
  { "Sala superiore del castello", 0, false },  // torre di Agahnim
  { "Dedalo d'Acqua", 2, true },
  { "Palazzo Cupo", 1, true },
  { "Malapalude", 6, true },
  { "Bosco d'Ossa", 3, true },
  { "Forte Ghiaccio", 5, true },
  { "Torre sul Monte", 0, true },
  { "Tana dei Ladroni", 4, true },
  { "Rocca Tartaruga", 7, true },
  { "Torre di Ganon", 8, true },
};

// The Palace of the Four Swords (hd_fspalace.c) has no dungeon index
static const DungeonEntry kFsPalaceName = { "Palazzo Quadrispada", 0, true };

// Name of dungeon d (cur_palace_index_x2 / 2) in the language of the menus
// (14: the Palace of the Four Sword, as DungeonMap_Index gives it)
const char *HdMenu_DungeonName(int d) {
  return d >= 0 && d < 14 ? Tr(kDungeons[d].name) : d == 14 ? Tr(kFsPalaceName.name) : NULL;
}

// Nome del labirinto mostrato sulla mappa del dungeon, in alto al centro
// (parte della mappa dei labirinti migliorata, ImprovedDungeonMap)
static void DrawDungeonMapStatus(Canvas *cv) {
  if (!(HdMenu_Features0() & kFeatures0_ImprovedDungeonMap))
    return;
  if (main_module_index != 14 || submodule_index != 3 || overworld_map_state < 2 || overworld_map_state > 5 ||
      HdInv_MapScreen())
    return;
  const char *name = HdMenu_DungeonName(DungeonMap_Index());
  if (!name)
    return;
  int w = TextWidth(name);
  int x = (cv->width - w) / 2;
  // same card as the button hints (DrawHints), in the 16 rows above the
  // wooden frame of the map (rows 16-21): panel rows 0-14, 1 px from the frame
  DrawPanel(cv, x - 8, 0, w + 16, 15, 0x101020, 0.70f);
  DrawText(cv, x, 0, name, 0xf8e070);
}

// Nome del dungeon al centro dello schermo appena Link ci entra dal mondo
// esterno, come su GBA; sparisce appena Link si muove. Carattere ricavato
// dalla versione GBA: maiuscole alte 10, minuscole 8, contorno nero.
static const char *const kGbaFont[] = {
  "A.##.|#..#|#..#|#..#|####|#..#|#..#|#..#|#..#|#..#",
  "B###.|#..#|#..#|#..#|###.|#..#|#..#|#..#|#..#|###.",
  "C.##.|#..#|#...|#...|#...|#...|#...|#...|#..#|.##.",
  "D###.|#..#|#..#|#..#|#..#|#..#|#..#|#..#|#..#|###.",
  "E####|#...|#...|#...|###.|#...|#...|#...|#...|####",
  "F####|#...|#...|#...|###.|#...|#...|#...|#...|#...",
  "G.##.|#..#|#...|#...|#...|#.##|#..#|#..#|#..#|.###",
  "H#..#|#..#|#..#|#..#|####|#..#|#..#|#..#|#..#|#..#",
  "I###|.#.|.#.|.#.|.#.|.#.|.#.|.#.|.#.|###",
  "J..##|...#|...#|...#|...#|...#|...#|#..#|#..#|.##.",
  "K#..#|#..#|#.#.|#.#.|##..|##..|#.#.|#.#.|#..#|#..#",
  "L#...|#...|#...|#...|#...|#...|#...|#...|#...|####",
  "M#...#|##.##|#.#.#|#.#.#|#...#|#...#|#...#|#...#|#...#|#...#",
  "N#..#|##.#|##.#|##.#|#.##|#.##|#.##|#..#|#..#|#..#",
  "O.##.|#..#|#..#|#..#|#..#|#..#|#..#|#..#|#..#|.##.",
  "P###.|#..#|#..#|#..#|#..#|###.|#...|#...|#...|#...",
  "Q.##.|#..#|#..#|#..#|#..#|#..#|#..#|#.##|#..#|.##.",
  "R###.|#..#|#..#|#..#|###.|#.#.|#..#|#..#|#..#|#..#",
  "S.##.|#..#|#...|#...|.##.|...#|...#|...#|#..#|.##.",
  "T#####|..#..|..#..|..#..|..#..|..#..|..#..|..#..|..#..|..#..",
  "U#..#|#..#|#..#|#..#|#..#|#..#|#..#|#..#|#..#|.##.",
  "V#...#|#...#|#...#|#...#|.#.#.|.#.#.|.#.#.|.#.#.|..#..|..#..",
  "W#...#|#...#|#...#|#...#|#.#.#|#.#.#|#.#.#|#.#.#|##.##|#...#",
  "X#..#|#..#|#..#|.##.|.##.|.##.|.##.|#..#|#..#|#..#",
  "Y#...#|#...#|.#.#.|.#.#.|..#..|..#..|..#..|..#..|..#..|..#..",
  "Z####|...#|...#|..#.|..#.|.#..|.#..|#...|#...|####",
  "a....|....|###.|...#|..##|.#.#|#..#|#..#|#.##|.#.#",
  "b#...|#...|#.#.|##.#|#..#|#..#|#..#|#..#|##.#|#.#.",
  "c....|....|.##.|#..#|#...|#...|#...|#...|#..#|.##.",
  "d...#|...#|.#.#|#.##|#..#|#..#|#..#|#..#|#.##|.#.#",
  "e....|....|.##.|#..#|#..#|####|#...|#...|#..#|.##.",
  "f.##|.#.|###|.#.|.#.|.#.|.#.|.#.|.#.|.#.",
  "g....|....|.###|#..#|#..#|#..#|#..#|#..#|.###|...#|...#|###.",
  "h#...|#...|#.#.|##.#|#..#|#..#|#..#|#..#|#..#|#..#",
  "i#|.|#|#|#|#|#|#|#|#",
  "j.#|..|.#|.#|.#|.#|.#|.#|.#|.#|.#|#.",
  "k#...|#...|#..#|#..#|#.#.|##..|##..|#.#.|#..#|#..#",
  "l#|#|#|#|#|#|#|#|#|#",
  "m.....|.....|##.#.|#.#.#|#.#.#|#.#.#|#.#.#|#.#.#|#.#.#|#.#.#",
  "n....|....|#.#.|##.#|#..#|#..#|#..#|#..#|#..#|#..#",
  "o....|....|.##.|#..#|#..#|#..#|#..#|#..#|#..#|.##.",
  "p....|....|#.#.|##.#|#..#|#..#|#..#|#..#|##.#|#.#.|#...|#...",
  "q....|....|.#.#|#.##|#..#|#..#|#..#|#..#|#.##|.#.#|...#|...#",
  "r....|....|#.##|##..|#...|#...|#...|#...|#...|#...",
  "s....|....|.##.|#..#|##..|.##.|..##|...#|#..#|.##.",
  "t.#..|.#..|####|.#..|.#..|.#..|.#..|.#..|.#..|..##",
  "u....|....|#..#|#..#|#..#|#..#|#..#|#..#|#.##|.#.#",
  "v.....|.....|#...#|#...#|#...#|.#.#.|.#.#.|.#.#.|..#..|..#..",
  "w.....|.....|#...#|#...#|#.#.#|#.#.#|#.#.#|#.#.#|#.#.#|.#.#.",
  "x....|....|#..#|#..#|.##.|.##.|.##.|.##.|#..#|#..#",
  "y....|....|#..#|#..#|#..#|#..#|#..#|#..#|.###|...#|...#|###.",
  "z....|....|####|...#|...#|..#.|.#..|#...|#...|####",
  "0.##.|#..#|#..#|#..#|#..#|#..#|#..#|#..#|#..#|.##.",
  "1.#.|##.|.#.|.#.|.#.|.#.|.#.|.#.|.#.|###",
  "2.##.|#..#|#..#|...#|..#.|.#..|#...|#...|#...|####",
  "3.##.|#..#|#..#|...#|.##.|...#|...#|#..#|#..#|.##.",
  "4..#.|.##.|.##.|#.#.|#.#.|#.#.|####|..#.|..#.|..#.",
  "5####|#...|#...|###.|...#|...#|...#|#..#|#..#|.##.",
  "6.##.|#..#|#...|#...|###.|#..#|#..#|#..#|#..#|.##.",
  "7####|...#|...#|..#.|..#.|..#.|.#..|.#..|.#..|.#..",
  "8.##.|#..#|#..#|#..#|.##.|#..#|#..#|#..#|#..#|.##.",
  "9.##.|#..#|#..#|#..#|#..#|.###|...#|...#|#..#|.##.",
  "'##|##|.#|#.",
  " ....",
  "~.#.#|#.#.|#.#.|##.#|#..#|#..#|#..#|#..#|#..#|#..#",  // n tilde (Spanish)
};

// Accented letters (as on GBA): the glyph of the plain letter with the accent
// drawn above it by GbaText. Returns the plain letter, kind 1 acute, 2 grave,
// 3 circumflex, 4 diaeresis (0 = no accent)
static uint32 GbaAccent(uint32 c, int *kind) {
  static const char kBase[] = "aaaaeeeeiiiioooouuuu";
  *kind = 0;
  bool upper = c >= 0xc0 && c < 0xe0;
  uint32 l = upper ? c + 0x20 : c;
  // U+00E0-U+00FC: a grave, acute, circumflex, (tilde), diaeresis, ...
  static const uint8 kKind[0x1d] = {
    2, 1, 3, 0, 4, 0, 0, 0, 2, 1, 3, 4, 2, 1, 3, 4,
    0, 0, 2, 1, 3, 0, 4, 0, 0, 2, 1, 3, 4,
  };
  static const uint8 kIdx[0x1d] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    0, 0, 3, 3, 3, 0, 3, 0, 0, 4, 4, 4, 4,
  };
  if (l < 0xe0 || l > 0xfc || !kKind[l - 0xe0])
    return c;
  *kind = kKind[l - 0xe0];
  char b = kBase[kIdx[l - 0xe0] * 4];
  return upper ? (uint32)(b - 0x20) : (uint32)b;
}

// Glyph of a unicode character (the n tilde is '~' in kGbaFont)
static const char *GbaGlyph(uint32 c) {
  int kind;
  c = GbaAccent(c, &kind);
  if (c == 0xf1)
    c = '~';
  else if (c == '~' || c >= 0x80)
    return NULL;
  for (int i = 0; i < (int)(sizeof(kGbaFont) / sizeof(kGbaFont[0])); i++)
    if (kGbaFont[i][0] == (char)c)
      return kGbaFont[i] + 1;
  return NULL;
}

static int GbaGlyphWidth(const char *g) {
  int w = 0;
  while (g[w] && g[w] != '|')
    w++;
  return w;
}

static void GbaPixel(Canvas *cv, int x, int y, int pass) {
  if (pass == 0) {
    for (int dy = -1; dy <= 1; dy++)
      for (int dx = -1; dx <= 1; dx++)
        Canvas_Pixel(cv, x + dx, y + dy, 0x000000);
  } else {
    Canvas_Pixel(cv, x, y, 0xf8f8f8);
  }
}

// The accent over a letter w wide: two rows with a free row under them, above
// the small letters (rows 2-9) or the capitals (rows 0-9)
static void GbaAccentMark(Canvas *cv, int x, int y, int w, int kind, bool upper, int pass) {
  static const int8 kMark[5][4][2] = {
    { {0} },
    { {0, 1}, {1, 0}, {-9, 0}, {-9, 0} },   // acute
    { {0, 0}, {1, 1}, {-9, 0}, {-9, 0} },   // grave
    { {0, 0}, {1, 0}, {-1, 1}, {2, 1} },    // circumflex
    { {-1, 1}, {2, 1}, {-9, 0}, {-9, 0} },  // diaeresis
  };
  int cx = x + (w - 2) / 2, top = y + (upper ? -3 : -1);
  for (int i = 0; i < 4; i++)
    if (kMark[kind][i][0] != -9)
      GbaPixel(cv, cx + kMark[kind][i][0], top + kMark[kind][i][1], pass);
}

// pass 0 = contorno nero, pass 1 = lettere bianche
static void GbaText(Canvas *cv, int x, int y, const char *s, int pass) {
  while (*s) {
    uint32 uc = Utf8Next(&s);
    int kind;
    uint32 base = GbaAccent(uc, &kind);
    const char *g = GbaGlyph(uc);
    if (!g)
      continue;
    int w = GbaGlyphWidth(g);
    if (kind)
      GbaAccentMark(cv, x, y, w, kind, base >= 'A' && base <= 'Z', pass);
    for (int r = 0, c = 0; *g; g++) {
      if (*g == '|') {
        r++, c = 0;
        continue;
      }
      if (*g == '#') {
        if (pass == 0) {
          for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++)
              Canvas_Pixel(cv, x + c + dx, y + r + dy, 0x000000);
        } else {
          Canvas_Pixel(cv, x + c, y + r, 0xf8f8f8);
        }
      }
      c++;
    }
    x += w + 2;
  }
}

static const DungeonEntry *g_dungeon_name;
static bool g_dungeon_name_armed;
// Suono di un cartello quando compare il nome: le lettere (12) per tre
// fotogrammi di fila e, 26 fotogrammi dopo, il colpo di fine testo (0x24)
static int g_dungeon_name_tick;
// As on GBA (0x812aca0) the place of the name is chosen once, on the first
// frame it shows: in the lower part of the screen when Link is in the upper
// part, else near the centre
static bool g_dungeon_name_low;
// Frames the game stays paused from the button that removed the name: in
// mGBA a direction pressed to remove it moves Link two frames later
static int g_dungeon_name_closing;

// Da Module_PreDungeon: come su GBA (0x806f2c4) il nome dipende solo dal
// dungeon caricato, quindi compare da ogni porta, ripartendo dopo la morte e
// caricando la partita; non dalle cadute, che non passano di li'
void HdMenu_ShowDungeonName(void) {
  g_dungeon_name = NULL;
  g_dungeon_name_armed = false;
  g_dungeon_name_tick = 0;
  g_dungeon_name_low = false;
  g_dungeon_name_closing = 0;
  uint16 i = cur_palace_index_x2 >> 1;
  if (cur_palace_index_x2 != 0xff && i < countof(kDungeons) && kDungeons[i].banner)
    g_dungeon_name = &kDungeons[i];
  else if (FsPalace_IsRoom(dungeon_room_index))
    g_dungeon_name = &kFsPalaceName;
}

static int GbaTextWidth(const char *s) {
  int w = -2;
  while (*s) {
    const char *g = GbaGlyph(Utf8Next(&s));
    if (g)
      w += GbaGlyphWidth(g) + 2;
  }
  return w;
}

// Riga di testo centrata, con il contorno (dx: pixels right of the centre)
static void GbaTextCentered(Canvas *cv, int dx, int y, const char *s) {
  int x = (cv->width - GbaTextWidth(s)) / 2 + dx;
  GbaText(cv, x, y, s, 0);
  GbaText(cv, x, y, s, 1);
}

// Dopo ogni frame: la scritta resta finche' non si preme un tasto
// (HdMenu_FilterInput); intanto il gioco e' fermo (HdMenu_DungeonNamePause)
static void UpdateDungeonName(void) {
  if (g_dungeon_name_closing)
    g_dungeon_name_closing--;
  if (!(HdMenu_Features0() & kFeatures0_DungeonNames))
    g_dungeon_name = NULL;
  if (!g_dungeon_name)
    return;
  int mod = main_module_index;
  // Entrata e caricamento: si aspetta il dungeon
  if (mod == 15 || mod == 6)
    return;
  if (mod != 7)
    g_dungeon_name = NULL;
  else
    g_dungeon_name_armed = true;
  if (g_dungeon_name && g_dungeon_name_armed && submodule_index == 0 && (INIDISP_copy & 0x8f) == 0x0f) {
    if (g_dungeon_name_tick == 0) {
      // 0x812aca0: low when (Link y - camera y) <= 0x5b on the 160 GBA rows.
      // The GBA camera (measured in mGBA) keeps Link 76 rows from the top and
      // stops at the edges of the room, the lower one 64 rows below the SNES
      // one (same bottom of the room on a screen 64 rows shorter): entering
      // from the bottom door Link is 136 rows down and the name is central
      int q = quadrant_fullsize_y >> 1;
      int top = room_bounds_y.v[q], bottom = room_bounds_y.v[q + 2] + 64;
      int cam = link_y_coord - 76;
      cam = cam > bottom ? bottom : cam < top ? top : cam;
      g_dungeon_name_low = (uint16)(link_y_coord - cam) <= 0x5b;
    }
    if (g_dungeon_name_tick < 3)
      sound_effect_2 = 12;
    else if (g_dungeon_name_tick == 28)
      sound_effect_2 = 0x24;
    g_dungeon_name_tick++;
  }
}

static bool DungeonNameArmed(void) {
  return g_dungeon_name && g_dungeon_name_armed && main_module_index == 7;
}

static bool DungeonNameVisible(void) {
  return DungeonNameArmed() && submodule_index == 0 && (INIDISP_copy & 0x8f) == 0x0f;
}

// As on GBA the name is a message (module 0x0E, submodule 2): while it shows,
// and on the frame of the button that removes it, the whole game is paused
bool HdMenu_DungeonNamePause(void) {
  return main_module_index == 7 && submodule_index == 0 &&
         (DungeonNameVisible() || g_dungeon_name_closing);
}

// As on GBA every button removes the name when it is pressed (one held from
// before does not). That frame the game reads the buttons but is still paused,
// so a press is used up as on GBA (A does not swing the sword, Start does not
// open the menu), while a direction held on moves Link from the next frame.
// While the screen lights up entering (submodule 15) and while the name waits
// the game gets no buttons (a held direction moved Link on the last frame)
static int g_dungeon_name_prev_inputs;

int HdMenu_FilterInput(int inputs) {
  int pressed = inputs & ~g_dungeon_name_prev_inputs;
  g_dungeon_name_prev_inputs = inputs;
  if (!g_dungeon_name || main_module_index != 7 || (submodule_index != 0 && submodule_index != 15))
    return inputs;
  if (!DungeonNameVisible() || !pressed)
    return 0;
  g_dungeon_name = NULL;
  g_dungeon_name_closing = 2;
  return inputs;
}

static void DrawDungeonEntryName(Canvas *cv) {
  if (!DungeonNameVisible())
    return;  // ancora in dissolvenza o in un passaggio
  // As on GBA: the name just above the centre, or 40 rows lower and 8 pixels
  // to the left (its spaces put it about 4 pixels right of the centre, and the
  // low window 4 pixels left), the level one line above
  // (on the 224 game rows: with extend_y the 16 extra rows are below them)
  int y = 224 / 2 - 1 + (g_dungeon_name_low ? 40 : 0);
  int dx = g_dungeon_name_low ? -4 : 4;
  GbaTextCentered(cv, dx, y, Tr(g_dungeon_name->name));
  if (g_dungeon_name->level) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%s %d", HudIt_Active() ? "Livello" : HudEs_Active() ? "Nivel" : HudFr_Active() ? "Niveau" : "Level", g_dungeon_name->level);
    GbaTextCentered(cv, dx, y - 16, buf);
  }
}

// ---------------------------------------------------------------------------
// Riquadro del menu con le caselle dei riquadri dell'inventario (Hud_DrawBox:
// angolo 0xFB, lati 0xFC e 0xF9, fondo 0xF5) e la palette dell'HUD, prese
// dalla ROM (la VRAM puo' avere altro: mappa, titolo)

enum { kOpenFrames = 10, kFramePal = 2, kFillPal = 1 };
static uint8 g_hud_gfx[3 * 2048];  // caselle 2bpp 0-383 (pacchetti 0x6a, 0x6b, 0x69)
static bool g_hud_gfx_ok;

static void HudGfx_Load(void) {
  if (g_hud_gfx_ok)
    return;
  static uint8 tmp[0x4000];
  static const uint8 kPacks[3] = { 0x6a, 0x6b, 0x69 };
  for (int i = 0; i < 3; i++) {
    Decomp_spr(tmp, kPacks[i]);
    memcpy(g_hud_gfx + i * 2048, tmp, 2048);
  }
  g_hud_gfx_ok = true;
}

static uint32 HudColor(int pal, int v) {
  return HdFx_Bgr15ToRgb(kHudPalData[pal * 4 + v]);
}

// Casella t (con i bit di ribaltamento 0x4000/0x8000) in x, y
static void DrawHudTile(Canvas *cv, int x, int y, int t, int pal) {
  const uint8 *d = g_hud_gfx + (t & 0x1ff) * 16;
  for (int r = 0; r < 8; r++) {
    int rr = (t & 0x8000) ? 7 - r : r;
    for (int c = 0; c < 8; c++) {
      int b = (t & 0x4000) ? c : 7 - c;
      int v = (d[rr * 2] >> b & 1) | (d[rr * 2 + 1] >> b & 1) << 1;
      if (v)
        Canvas_Pixel(cv, x + c, y + r, HudColor(pal, v));
    }
  }
}

// The colour (0-3) of tile t when all its pixels have the same, else -1
static int HudTileSolid(int t) {
  const uint8 *d = g_hud_gfx + t * 16;
  for (int i = 0; i < 16; i++)
    if (d[i] != d[i & 1] || (d[i] != 0 && d[i] != 0xff))
      return -1;
  return (d[0] & 1) | (d[1] & 1) << 1;
}

// Colore del fondo del riquadro (per coprire il bordo dietro il titolo)
static uint32 HudFrameFill(void) {
  HudGfx_Load();
  const uint8 *d = g_hud_gfx + 0xf5 * 16;
  int v = (d[0] >> 7 & 1) | (d[1] >> 7 & 1) << 1;
  return v ? HudColor(kFillPal, v) : 0x000000;
}

static void DrawHudFrame(Canvas *cv, int x, int y, int cols, int rows) {
  HudGfx_Load();
  int solid = HudTileSolid(0xf5);
  if (solid > 0)
    Canvas_Rect(cv, x, y, cols * 8, rows * 8, HudColor(kFillPal, solid));
  for (int r = 0; r < rows; r++)
    for (int c = 0; c < cols; c++) {
      int px = x + c * 8, py = y + r * 8;
      bool l = c == 0, rt = c == cols - 1, tp = r == 0, bt = r == rows - 1;
      // sotto il bordo il fondo, come nel gioco (BG3 con caselle trasparenti)
      if (solid < 0)
        DrawHudTile(cv, px, py, 0xf5, kFillPal);
      if ((l || rt) && (tp || bt))
        DrawHudTile(cv, px, py, 0xfb | (rt ? 0x4000 : 0) | (bt ? 0x8000 : 0), kFramePal);
      else if (l || rt)
        DrawHudTile(cv, px, py, 0xfc | (rt ? 0x4000 : 0), kFramePal);
      else if (tp || bt)
        DrawHudTile(cv, px, py, 0xf9 | (bt ? 0x8000 : 0), kFramePal);
    }
}

// Voci con piu' di due valori: si scorrono con Sinistra e Destra
static bool IsChoiceItem(int id) {
  switch (g_page) {
  case kPage_Interface: return id == 100;        // velocita' dei dialoghi
  case kPage_General: return id == kGfxInGame + 1 || id == 101;  // display mode, language
  case kPage_Graphics: return id == 29;          // linear filtering
  // volume, MSU version, frequency, buffer, MSU volume
  case kPage_Audio: return id == 0 || id == 4 || id == 9 || id == 10 || id == 12;
  case kPage_Controls: return id == 14;          // vibrazione
  }
  return false;
}

// Intestazioni col carattere piccolo dei riquadri dell'inventario
// ("STRUMENTO"), in maiuscolo, con l'ombra: righe basse kHeaderH
enum { kHeaderH = 10 };

// The mark of an accented letter over a small capital w pixels wide: the
// columns lit in the row above it (bit 0 = leftmost column), 0 if none.
// Only in French and German (the umlauts are not optional there); the
// other languages keep their capitals without accents
static int SmallCapsMark(uint32 u, int w) {
  if (!HudFr_Active() && !HudDe_Active())
    return 0;
  switch (u) {
  case 0xc4: case 0xcb: case 0xcf: case 0xd6: case 0xdc:  // diaeresis
  case 0xe4: case 0xeb: case 0xef: case 0xf6: case 0xfc:
    return 1 | 1 << (w - 1);
  case 0xc1: case 0xc9: case 0xcd: case 0xd3: case 0xda:  // acute
  case 0xe1: case 0xe9: case 0xed: case 0xf3: case 0xfa:
    return 1 << (w - 1);
  case 0xc0: case 0xc8: case 0xcc: case 0xd2: case 0xd9:  // grave
  case 0xe0: case 0xe8: case 0xec: case 0xf2: case 0xf9:
    return 1;
  case 0xc2: case 0xca: case 0xce: case 0xd4: case 0xdb:  // circumflex
  case 0xe2: case 0xea: case 0xee: case 0xf4: case 0xfb:
    return 1 << (w / 2);
  }
  return 0;
}

static int DrawSmallText(Canvas *cv, int x, int y, const char *s, uint32 color) {
  while (*s) {
    // the small capitals have no accents: the letter without it, the mark
    // drawn in the second row above it (SmallCapsMark)
    uint32 full = Utf8Next(&s), u = Font_BaseLetter(full);
    char c = u >= 'a' && u <= 'z' ? (char)(u - 32) : u < 0x80 ? (char)u : '?';
    const char *const *g = HudIt_SmallGlyph(c);
    if (!g) {
      x += 4;
      continue;
    }
    int w = (int)strlen(g[0]), mark = SmallCapsMark(full, w);
    for (int pass = 0; pass < 2; pass++)
      for (int r = mark ? -2 : 0; r < 5; r++)
        for (int b = 0; b < w; b++)
          if (r < 0 ? r == -2 && (mark >> b & 1) : g[r][b] == '#')
            Canvas_Pixel(cv, x + b + (pass == 0), y + r + (pass == 0), pass ? color : 0x101018);
    x += w + 1;
  }
  return x;
}

// The space of the achievement description under the list
// (narrow screen: on three lines, with the date of the chosen one above them;
// beside the names there is no room)
enum { kAchDescH = 30, kAchDescNarrowH = 50 };
static bool AchNarrow(const Canvas *cv) {
  return cv->width < 300;
}

// Text in lines of at most maxw pixels, broken between words
static void DrawWrapped(Canvas *cv, int x, int y, int maxw, const char *s, uint32 color) {
  char line[160];
  while (*s) {
    int n = 0, cut = 0;
    for (;;) {
      int e = n;
      while (s[e] && s[e] != ' ')
        e++;
      if (e >= (int)sizeof(line))
        break;
      memcpy(line, s, e), line[e] = 0;
      if (cut && TextWidth(line) > maxw)
        break;
      cut = e;
      if (!s[e])
        break;
      n = e + 1;
    }
    if (!cut)
      cut = (int)strlen(s) < (int)sizeof(line) ? (int)strlen(s) : (int)sizeof(line) - 1;
    memcpy(line, s, cut), line[cut] = 0;
    DrawText(cv, x, y - 2, line, color);
    y += 13;
    s += cut;
    while (*s == ' ')
      s++;
  }
}

// Rows a to b - 1: only headers and options that cannot be changed now
static bool NothingToChoose(int a, int b) {
  for (int i = a; i < b; i++)
    if (g_items[i].id != kHeaderId && !g_items[i].disabled)
      return false;
  return true;
}

static int RowH(int i) {
  return g_items[i].id == kHeaderId ? kHeaderH : kRowHeight;
}

static int g_menu_dim;  // 0-kUnderFade: fade of darkening and blur under the options menu

typedef struct DimJob {
  uint8 *pixels;
  int pitch, width, keep_hud, keep_game;
} DimJob;

static void DimRowsPause(void *ctx, int part, int y0, int y1) {
  const DimJob *j = (const DimJob *)ctx;
  for (int y = y0; y < y1; y++) {
    uint32 *row = (uint32 *)(j->pixels + y * j->pitch);
    for (int x = 0; x < j->width; x++)
      row[x] = ((row[x] >> 1 & 0x7f7f7f) - (row[x] >> 3 & 0x1f1f1f)) | (row[x] & 0xff000000);
  }
}

static void DimRowsMenu(void *ctx, int part, int y0, int y1) {
  const DimJob *j = (const DimJob *)ctx;
  for (int y = y0; y < y1; y++) {
    uint32 *row = (uint32 *)(j->pixels + y * j->pitch);
    for (int x = 0; x < j->width; x++) {
      uint32 c = row[x];
      int keep = (c >> 24) == 2 ? j->keep_hud : j->keep_game;
      row[x] = (c & 0xff000000) | ((c >> 16 & 0xff) * keep >> 8) << 16 |
               ((c >> 8 & 0xff) * keep >> 8) << 8 | ((c & 0xff) * keep >> 8);
    }
  }
}

// Darkening and blur of the game and the interface under the options menu and
// in the dimmed pause
static void DimUnderMenu(uint8 *pixels, int pitch, int width, int height, int menu_dim, bool pause_dim) {
  DimJob j = { pixels, pitch, width, 0, 0 };
  // the blur under the options menu takes the interface too: HUD, item
  // menu and dialogues go out of focus with the game
  if (menu_dim && g_config.fx_menu_blur)
    HdFx_BlurAll(pixels, pitch, width, height, menu_dim / 8.0f);
  // Dimmed pause (P): game, HUD and texts keep 3/8 of their colour, and the
  // options menu opened during the pause adds no darkening of its own: the
  // game behind it stays as dark as the pause, the menu is drawn on top
  if (pause_dim)
    HdPar_For(DimRowsPause, &j, height);
  if (menu_dim && !pause_dim) {
    // keep 1/2 of the colour with the blur, 1/4 without, at full darkening
    j.keep_hud = 256 - menu_dim * (g_config.fx_menu_blur ? 128 : 192) / 8;
    // the game already darkened under the inventory (HdFx_MenuBlur) only
    // goes down to the same level, not twice
    j.keep_game = IntMin((int)(j.keep_hud / HdFx_GameDark()), 256);
    HdPar_For(DimRowsMenu, &j, height);
  }
}

void HdMenu_DrawUnder(uint8 *pixels, int pitch, int width, int height, int scale) {
  g_under_draws = IntMin(g_under_draws + 1, kUnderFade);
  HdText_Draw(pixels, pitch, width, height, scale);
  // under the options menu too, darkened with the game like the classic HUD
  // (with the GBA view already drawn in the game's frame, HdView_BeginUi)
  if (!HdView_Active())
    HdHud_Draw(pixels, pitch, width, height, scale);
  // modern item menu (START), over the game and the HUD
  HdInv_Draw(pixels, pitch, width, height, scale);
  // Darkening of the game under the options menu (less with the blur): it
  // fades in and out in 8 draws like the blur, not at once
  int menu_dim = g_menu_dim = g_menu_open ? IntMin(g_menu_dim + 1, kUnderFade) : IntMax(g_menu_dim - 1, 0);
  // the sharp Triforce, drawn later over the frame, goes with the game
  {
    int p = pitch;
    const uint8 *f = HdView_Active() ? HdView_Scene(&p) : pixels;
    HdTri_MenuDimBegin(f, p);
  }
  bool pause_dim = Host_PauseDimmed();
  DimUnderMenu(pixels, pitch, width, height, menu_dim, pause_dim);
  // GBA view: the same to the game without the interface (hd_view.c)
  int tri_pitch = pitch;
  const uint8 *tri_frame = pixels;
  if (HdView_Active()) {
    int p;
    uint8 *base = HdView_Base(&p);
    DimUnderMenu(base, p, width, height, menu_dim, pause_dim);
    uint8 *scene = HdView_Scene(&tri_pitch);
    int scene_w, scene_h;
    HdView_SceneSize(&scene_w, &scene_h);
    DimUnderMenu(scene, tri_pitch, scene_w, scene_h, menu_dim, pause_dim);
    HdView_DimHud(pause_dim ? 96 : 256 - menu_dim * (g_config.fx_menu_blur ? 128 : 192) / 8);
    tri_frame = scene;
  }
  {
    // what the game got here and in HdFx_MenuBlur: the sharp Triforce gets it too
    float keep = HdFx_GameDark(), blur = HdFx_GameBlur();
    if (pause_dim)
      keep *= 0.375f;  // 1/2 - 1/8
    else if (menu_dim)
      keep *= IntMin((int)((256 - menu_dim * (g_config.fx_menu_blur ? 128 : 192) / 8) / HdFx_GameDark()), 256) / 256.0f;
    if (menu_dim && g_config.fx_menu_blur && menu_dim / 8.0f > blur)
      blur = menu_dim / 8.0f;
    HdTri_MenuDimEnd(tri_frame, tri_pitch, keep, blur);
    HdFx_VeilDark(keep);
  }
}

void HdMenu_Draw(uint8 *pixels, int pitch, int width, int height, int scale) {
  Canvas cv = { pixels, pitch, width / scale, height / scale, scale };
  if (!g_font_data)
    Font_Load();
  // the same font everywhere, also before the options menu is first opened
  g_menu_modern = g_config.modern_text;
  g_hints_top = -1;
  if (!g_menu_open) {
    // what belongs to the game screen fades in and out with it
    Ppu *ppu = g_zenv.ppu;
    g_draw_bri = ppu->forcedBlank ? 0 : ppu->brightness;
    if (g_draw_bri > 0) {
      DrawDungeonMapStatus(&cv);
      DrawDungeonEntryName(&cv);
      DrawInventoryLetterOutlines(&cv);
      DrawButtonHints(&cv);
    }
    g_draw_bri = 15;
    DrawAchievement(&cv);
    DrawMessage(&cv);
    return;
  }
  BuildItems();
  int *cur = &g_cursor[g_page];
  FixCursor(cur, 1);

  // riquadro di caselle da 8 pixel come i riquadri dell'inventario
  int cols = IntMin(cv.width - 16, 360) / 8, rows = (cv.height - 8 - 30) / 8;
  int panel_w = cols * 8, panel_h = rows * 8;
  int panel_x = (cv.width - panel_w) / 2;
  // all'apertura scende dall'alto come il menu degli oggetti
  float t = g_open_anim >= kOpenFrames ? 1.0f : (float)g_open_anim / kOpenFrames;
  g_open_anim++;
  int top = 8 - (int)((1 - t) * (1 - t) * (panel_h + 8));
  DrawHudFrame(&cv, panel_x, top, cols, rows);
  // spazio per le righe (alte kRowHeight, le intestazioni kHeaderH)
  int ach_desc_h = AchNarrow(&cv) ? kAchDescNarrowH : kAchDescH;
  int avail = panel_h - 16 - 6;
  if (g_page == kPage_Achievements)
    avail -= ach_desc_h;
  // l'intestazione sopra la voce scelta resta visibile
  int first = *cur > 0 && g_items[*cur - 1].id == kHeaderId ? *cur - 1 : *cur;
  // The cursor skips the options that cannot be changed now: with only those
  // left above or below it the list goes on to its end, or they would never be
  // seen (the last one of the Game page)
  int top_row = NothingToChoose(0, *cur) ? 0 : first;
  int last = NothingToChoose(*cur + 1, g_num_items) ? g_num_items - 1 : *cur;
  if (top_row < g_scroll) g_scroll = top_row;
  for (;;) {
    int h = 0, h_cur = 0;
    for (int i = g_scroll; i <= last; i++) {
      h += RowH(i);
      if (i == *cur)
        h_cur = h;
    }
    // the chosen one and its header stay in view
    if (h <= avail || g_scroll >= *cur || (g_scroll >= first && h_cur <= avail))
      break;
    g_scroll++;
  }

  // Titolo nel bordo in alto, su un pezzo di fondo del riquadro
  const char *title = Tr(PageTitle());
  char title_buf[64];
  if (g_page == kPage_Achievements) {
    int got = 0, all = 0;
    for (int i = 0; i < g_num_items; i++)
      if (g_items[i].id >= kAchIdBase)
        all++, got += !g_items[i].locked;
    snprintf(title_buf, sizeof(title_buf), "%s  %d/%d", title, got, all);
    title = title_buf;
  }
  int tw = TextWidth(title);
  Canvas_Rect(&cv, panel_x + (panel_w - tw) / 2 - 6, top, tw + 12, 8, HudFrameFill());
  DrawText(&cv, panel_x + (panel_w - tw) / 2, top - 6, title, 0xf8d878);

  int y = top + 14, used = 0;
  bool more = false;
  for (int i = g_scroll; i < g_num_items; i++) {
    MenuItem *it = &g_items[i];
    int rh = RowH(i);
    // un'intestazione in fondo senza la sua prima voce sotto non si disegna
    if (used + rh > avail || (it->id == kHeaderId && i + 1 < g_num_items && used + rh + RowH(i + 1) > avail)) {
      more = true;
      break;
    }
    used += rh;
    if (it->id == kHeaderId) {
      // intestazione di sezione: carattere piccolo dell'inventario, colore
      // del titolo, e una riga
      int ex = DrawSmallText(&cv, panel_x + 10, y + 1, it->label, 0xf8d878);
      int lx = ex + 5;
      if (lx < panel_x + panel_w - 12)
        Canvas_Rect(&cv, lx, y + 3, panel_x + panel_w - 12 - lx, 1, 0x605890);
      y += rh;
      continue;
    }
    bool sel = (i == *cur);
    // what cannot be changed now is grey, far from the light of the others
    uint32 color = it->disabled ? kMenuGrey : it->locked ? (sel ? 0xb8b8c8 : 0x686878) : sel ? 0xf8f8f8 : 0xd0d0e0;
    // cursore: la freccia delle scelte nei dialoghi, che ondeggia
    if (sel)
      DrawText(&cv, panel_x + 10 + ((g_open_anim >> 4) & 1), y - 2, ">", 0xf8f8f8);
    // Colonna dei valori sempre nello stesso punto: a destra resta lo spazio
    // delle frecce < > dei valori a scelta (piu' di due), che si disegnano
    // ai lati senza spostare il testo. Le pagine (>) stanno nella colonna
    // della freccia
    int arrow_x = panel_x + panel_w - 14 - TextWidth(">");
    int value_r = arrow_x - 4;
    int label_x = panel_x + 22;
    MenuItem row = *it;
    if (it->id >= kAchIdBase && AchNarrow(&cv))
      row.value[0] = 0;  // the date is above the description
    // without a value the label has the column of the arrow too
    FitRow(&row, (row.value[0] ? value_r : panel_x + panel_w - 12) - label_x - (it->id >= kAchIdBase ? 20 : 0), IsChoiceItem(it->id));
    const char *label = row.label, *value = row.value;
    bool page_link = strcmp(value, ">") == 0;
    int vw = value[0] && !page_link ? TextWidth(value) : 0;
    if (it->id >= kAchIdBase) {
      DrawTrophy(&cv, label_x, y, !it->locked);
      label_x += 20;
    }
    DrawText(&cv, label_x, y - 2, label, color);
    uint32 vcolor = it->disabled ? kMenuGrey : sel ? 0xf8e070 : 0x98c0f0;
    if (page_link) {
      DrawText(&cv, arrow_x, y - 2, ">", vcolor);
    } else if (vw) {
      DrawText(&cv, value_r - vw, y - 2, value, vcolor);
      if (sel && IsChoiceItem(it->id)) {
        DrawText(&cv, value_r - vw - 4 - TextWidth("<"), y - 2, "<", vcolor);
        DrawText(&cv, arrow_x, y - 2, ">", vcolor);
      }
    }
    y += rh;
  }
  // Frecce di scorrimento nel bordo in alto e in basso a destra, come il
  // titolo (non coprono la colonna dei valori)
  int sw = TextWidth("\xe2\x86\x93"), sx = panel_x + panel_w - 24 - sw;
  if (g_scroll > 0) {
    Canvas_Rect(&cv, sx - 2, top, sw + 4, 8, HudFrameFill());
    DrawText(&cv, sx, top - 6, "\xe2\x86\x91", 0xf8f8f8);
  }
  if (more) {
    Canvas_Rect(&cv, sx - 2, top + panel_h - 8, sw + 4, 8, HudFrameFill());
    DrawText(&cv, sx, top + panel_h - 14, "\xe2\x86\x93", 0xf8f8f8);
  }

  // The description of the chosen achievement, on two lines at the bottom
  if (g_page == kPage_Achievements && *cur >= 0 && *cur < g_num_items && g_items[*cur].id >= kAchIdBase) {
    int group;
    const char *name, *text, *date;
    if (HdAch_Get(g_items[*cur].id - kAchIdBase, &group, &name, &text, &date)) {
      int dy = top + panel_h - 8 - ach_desc_h, maxw = panel_w - 32;
      if (AchNarrow(&cv))
        dy += 8;
      Canvas_Rect(&cv, panel_x + 12, dy - 2, panel_w - 24, 1, 0x605890);
      const char *when = g_items[*cur].value;
      if (AchNarrow(&cv) && when[0]) {
        int ww = TextWidth(when), wx = panel_x + panel_w - 22 - ww;
        Canvas_Rect(&cv, wx - 4, dy - 8, ww + 8, 12, HudFrameFill());
        DrawText(&cv, wx, dy - 10, when, 0x98c0f0);
        dy += 3;
      } else if (AchNarrow(&cv)) {
        dy += 3;
      }
      DrawWrapped(&cv, panel_x + 16, dy + 1, maxw, text, 0xd0d0e0);
    }
  }

  // Riga di aiuto: i tasti assegnati, disegnati come i suggerimenti dei tasti
  if (g_capture >= 0) {
    // LT/RT rows without pad triggers (SNES-style pad or none) take only keyboard keys
    const char *help = Tr(CaptureKeyboardOnly() && !Host_PadHasTriggers() ? "Premi il nuovo tasto  (Canc toglie il tasto, Esc annulla)"
                        : CaptureKeyboardOnly() ? "Premi il nuovo tasto o pulsante  (Canc toglie il tasto, Esc annulla)"
                                                : "Premi il nuovo tasto o pulsante  (Esc o Back annulla)");
    char line[160];
    const char *rest = TwoLines(help, cv.width - 24, line, sizeof(line));
    int hw = IntMax(TextWidth(line), TextWidth(rest)), hh = rest[0] ? 31 : 20;
    int hy = rest[0] ? cv.height - hh : cv.height - 22;
    Canvas_Rect(&cv, (cv.width - hw) / 2 - 8, hy, hw + 16, hh, 0x803020);
    DrawText(&cv, (cv.width - TextWidth(line)) / 2, hy + 1 - (rest[0] != 0), line, 0xf8f8f8);
    DrawText(&cv, (cv.width - TextWidth(rest)) / 2, hy + 13, rest, 0xf8f8f8);
  } else if (g_page == kPage_Achievements && *cur >= 0 && *cur < g_num_items && g_items[*cur].id >= kAchIdBase) {
    // the list only: on the switch the hints of the option pages (last branch)
    Hint h[2] = { { kBtn_Dpad, "Scegli" }, { kBtn_B, "Indietro" } };
    DrawHints(&cv, h, 2, 21);
  } else if (g_page == kPage_Main) {
    Hint h[3] = { { kBtn_Dpad, "Scegli" }, { kBtn_A, "Conferma" }, { kBtn_B, "Indietro" } };
    DrawHints(&cv, h, 3, 21);
  } else {
    // in 4:3 la forma breve: altrimenti la riga esce dallo schermo
    Hint h[3] = { { kBtn_Dpad, cv.width > 300 ? "Scegli e cambia" : "Scegli" }, { kBtn_A, "Conferma" }, { kBtn_B, "Indietro" } };
    DrawHints(&cv, h, 3, 21);
  }
  DrawMessage(&cv);
}

// ---------------------------------------------------------------------------
// Testo nitido

bool HdText_GetRect(int frame_w, int frame_h, int *x, int *y, int *w, int *h) {
  // con il testo moderno il riquadro originale non c'e'
  if (!g_config.hd_text || !HdText_DialogueShown() || HdText_ModernActive())
    return false;
  int off = (text_msgbox_topleft - 0x6000) & 0x3ff;
  int col = off & 31, row = off >> 5;
  Ppu *ppu = g_zenv.ppu;
  int ext = (frame_w - 256) / 2;
  int x0 = ext + col * 8 - (ppu->bgLayer[2].hScroll & 0xff);
  int y0 = row * 8 - (ppu->bgLayer[2].vScroll & 0xff);
  int x1 = x0 + 24 * 8, y1 = y0 + 8 * 8;
  x0 = IntMax(x0, 0), y0 = IntMax(y0, 0);
  x1 = IntMin(x1, frame_w), y1 = IntMin(y1, frame_h);
  if (x1 - x0 < 16 || y1 - y0 < 16)
    return false;
  *x = x0, *y = y0, *w = x1 - x0, *h = y1 - y0;
  return true;
}

// Scale2x (EPX) su un buffer w*h
static void Scale2x(const uint32 *src, int w, int h, uint32 *dst) {
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      uint32 E = src[y * w + x];
      uint32 B = y > 0 ? src[(y - 1) * w + x] : E;
      uint32 H = y < h - 1 ? src[(y + 1) * w + x] : E;
      uint32 D = x > 0 ? src[y * w + x - 1] : E;
      uint32 F = x < w - 1 ? src[y * w + x + 1] : E;
      uint32 *d0 = dst + (y * 2) * (w * 2) + x * 2, *d1 = d0 + w * 2;
      if (B != H && D != F) {
        d0[0] = D == B ? D : E;
        d0[1] = B == F ? F : E;
        d1[0] = D == H ? D : E;
        d1[1] = H == F ? F : E;
      } else {
        d0[0] = d0[1] = d1[0] = d1[1] = E;
      }
    }
  }
}

// Returns the (w*4) x (h*4) result in a buffer kept here, or NULL if out of memory
const uint32 *HdText_Scale4x(const uint8 *src, int src_pitch, int x, int y, int w, int h) {
  static uint32 *tmp0, *tmp1, *dst;
  static int cap;
  if (w * h > cap || !tmp0 || !tmp1 || !dst) {
    cap = w * h;
    free(tmp0), free(tmp1), free(dst);
    tmp0 = malloc(cap * 4);
    tmp1 = malloc(cap * 4 * 4);
    dst = malloc(cap * 4 * 16);
    if (!tmp0 || !tmp1 || !dst)
      return NULL;
  }
  // solo i pixel dell'interfaccia (strato 2: riquadro e testo) sono opachi:
  // i messaggi senza riquadro (la telepatia di Zelda) lasciano vedere il
  // fondale passato dallo shader, prima nel rettangolo restava quello originale
  for (int yy = 0; yy < h; yy++) {
    for (int xx = 0; xx < w; xx++) {
      uint32 c = ((const uint32 *)(src + (y + yy) * src_pitch))[x + xx];
      tmp0[yy * w + xx] = (c >> 24) == 2 ? c | 0xff000000 : 0;
    }
  }
  Scale2x(tmp0, w, h, tmp1);
  Scale2x(tmp1, w * 2, h * 2, dst);
  return dst;
}

// Rewind (zelda_rtl.c Rewind_Step): what HdMenu_AfterFrame did in the game
// after the frame loaded, before the next one is played again
void HdMenu_RewindFrame(void) {
  UpdateDungeonName();
  HdStats_Frame();
}

// Rewind only (zelda_rtl.c Rewind_FrameIO): the name of the dungeon, which pauses the game
void HdMenu_RewindIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_dungeon_name) F(g_dungeon_name_armed) F(g_dungeon_name_tick) F(g_dungeon_name_low)
  F(g_dungeon_name_closing) F(g_dungeon_name_prev_inputs)
#undef F
}
