// Scritte italiane disegnate con le lettere del gioco fuori dal menu Start
// (quelle del menu sono in hud_it.c). Nomi dei luoghi come nella nostra
// traduzione (Calbarico, Santuario, Castello di Sabbia, Prigione del castello...).
#include <assert.h>
#include <string.h>
#include "screens_it.h"
#include "hud_it.h"
#include "hud.h"
#include "hd_fx.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "snes/ppu.h"
#include "config.h"
#include "util.h"
#include "assets.h"
#include "select_file.h"
#include "hd_fsending.h"
#include "hd_stats.h"
#include "load_gfx.h"

// ---------------------------------------------------------------------------
// Selezione dei giochi. Le scritte sono strisce di lettere alte due caselle
// (sopra e sotto) nella mappa dello sfondo a 0x6000: A-P sono le caselle
// 0x00-0x0f, Q-Z 0x20-0x29, la parte di sotto e' 16 caselle dopo; la I e'
// 0xaf, lo spazio 0xa9. Simboli usati nelle frasi: '<' e '>' chiudono
// "WHICH?" nella copia.

// The big letters that the font of the US version lacks, drawn while the PPU
// draws (DrawnTilesBeforeRender) in tiles that are blank in that font: the
// German umlauts and sharp s, as the German version draws them
enum {
  kDrawnBigTop = 0xc2,     // A, O, U umlaut and sharp s: 0xc2-0xc5 top halves
  kDrawnBigBottom = 0xd2,  // 0xd2-0xd5 bottom halves
  kDrawnUmlaut = 0xc6,     // the umlaut over a small letter, in the row above
};

// The big digits 1-8 of the captions of the palace scenes (ScreensIt_FsEndingCaption),
// which the font lacks: drawn in tiles blank in it, in the style of its letters
static const uint16 kDrawnDigitTop[8] = { 0x1d6, 0x1d7, 0x1d8, 0x1d9, 0x1da, 0x1db, 0x1dc, 0x1dd };
static const uint16 kDrawnDigitBottom[8] = { 0x1de, 0x1df, 0x1a5, 0x1a6, 0x1a7, 0x1a8, 0x1a9, 0x1ba };

// Tiles past the font drawn the same way (kDrawnTiles) for the French and
// German file select words: the capital I with serifs of those versions, and
// E acute and U grave with their marks (in the row above the letter)
enum {
  kFsSerifITop = 0x1d0, kFsSerifIBottom, kFsEAcuteTop, kFsEAcuteMark,
  kFsUGraveTop, kFsUGraveMark,
};

// Index of a Latin-1 letter drawn in kDrawnBigTop/kDrawnBigBottom, -1 if none
static int DrawnBigLetter(char c) {
  switch ((uint8)c) {
  case 0xc4: return 0;  // A umlaut
  case 0xd6: return 1;  // O umlaut
  case 0xdc: return 2;  // U umlaut
  case 0xdf: return 3;  // sharp s
  }
  return -1;
}

static int FsTop(char c) {
  if (DrawnBigLetter(c) >= 0)
    return kDrawnBigTop + DrawnBigLetter(c);
  switch (c) {
  case ' ': return 0xa9;
  case 'I': return 0xaf;
  case '?': return 0x6f;
  case '<': return 0x85;
  case '>': return 0x86;
  case '-': return 0x80;
  case (char)0xc9: return kFsEAcuteTop;
  case (char)0xd9: return kFsUGraveTop;
  }
  if (c >= 'A' && c <= 'P')
    return c - 'A';
  if (c >= 'Q' && c <= 'Z')
    return 0x20 + c - 'Q';
  return 0xa9;
}

static int FsBottom(char c) {
  if (DrawnBigLetter(c) >= 0)
    return kDrawnBigBottom + DrawnBigLetter(c);
  switch (c) {
  case ' ': return 0xa9;
  case 'I': return 0xbf;
  case '?': return 0x7f;
  case '<': return 0x95;
  case '>': return 0x96;
  case (char)0xc9: return FsTop('E') + 0x10;
  case (char)0xd9: return FsTop('U') + 0x10;
  }
  return FsTop(c) + 0x10;
}

// Spanish (es): the game's letters have no accents nor inverted marks
// French (fr, fr-c) and German (de): the words of the official versions, in
// full, with their I with serifs; the German O umlaut and the French E acute
// and U grave (missing there) are drawn. The scrolls are made as long as
// the titles (FitTitleScroll)
static const struct {
  const char *en, *it, *es, *fr, *de;
  uint8 module;  // 0: in tutte le schermate della selezione
  uint8 row;     // 0: in ogni riga (3 e 5: cartiglio in alto)
} kFileSelectWords[] = {
  { "PLAYER  SELECT", "SCEGLI PARTITA", "ELIGE PARTIDA", "\xc9" "CRAN DE S\xc9LECTION", "SPIELER  AUSWAHL", 0, 3 },
  { "COPY  PLAYER", "COPIA PARTITA", "COPIA PARTIDA", "COPIER  JOUEUR", "SPIELER KOPIEREN", 0, 3 },
  { "COPY  PLAYER", "COPIA PARTITA", "COPIA PARTIDA", "COPIER  JOUEUR", "SPIELER KOPIEREN", 0 },
  { "ERASE PLAYER", "CANCELLAZIONE", "BORRA PARTIDA", "EFFACER  JOUEUR", "SPIELER  L\xd6SCHEN", 0, 3 },  // nel cartiglio ci stanno 13 lettere
  { "ERASE PLAYER", "CANCELLA PARTITA", "BORRA PARTIDA", "EFFACER  JOUEUR", "SPIELER L\xd6SCHEN", 0 },
  { "WHICH PLAYER DO YOU WANT", "QUALE PARTITA VUOI", "QUE PARTIDA QUIERES", "QUEL JOUEUR VEUX-TU", "WELCHER SPIELER SOLL", 0 },
  { "TO ERASE ?", "CANCELLARE?", "BORRAR?", "EFFACER ?", "GEL\xd6SCHT WERDEN ?", 0 },
  { "<TO WHICH?>", "  <DOVE?>", " <A CUAL?>", "O\xd9 ?", "ZU WELCHEM?", 0 },
  { "<WHICH?>", "<QUALE?>", "<CUAL?>", "LEQUEL ?", "WELCHEN?", 0 },
  { "COPY OK", "CONFERMA", "ACEPTAR", "VALIDATION", "KOPIE OK", 0 },
  // French: "ANNULATION" when copying, "QUITTER" when erasing
  { "QUIT", "ANNULLA", "SALIR", "ANNULATION", "BEENDEN", 2 },
  { "QUIT", "ANNULLA", "SALIR", "QUITTER", "BEENDEN", 0 },
  { "ERASE THIS PLAYER", "CANCELLA QUESTA PARTITA", "BORRAR ESTA PARTIDA", "VALIDATION", "SPIELER L\xd6SCHEN", 0 },
  { "REGISTER  YOUR  NAME", " SCRIVI IL TUO NOME", " ESCRIBE TU NOMBRE", " INSCRIS TON NOM", " NAME  EINGEBEN", 4, 5 },
  { " END", "FINE", " FIN", " FIN", "ENDE", 4 },
};

// Screens translated here: Italian, Spanish, French and German
static bool ScreensTr(void) {
  return HudIt_MenuActive() || HudFr_Active() || HudDe_Active();
}

// Vero se alla casella a (riga di sopra) c'e' la scritta s, sopra e sotto.
// Sotto gli spazi puo' esserci altro (nel cartiglio di legno di "PLAYER
// SELECT" c'e' la casella 0xb9)
static bool FsMatch(const uint16 *map, int a, const char *s) {
  for (int i = 0; s[i]; i++)
    if ((map[a + i] & 0x3ff) != FsTop(s[i]) ||
        (s[i] != ' ' && (map[a + 32 + i] & 0x3ff) != FsBottom(s[i])))
      return false;
  return true;
}

// The French and German versions lay out the file select screens like the
// US one, with the same tiles, except for: the wooden scroll of the title
// (FitTitleScroll, in every language); and on the copy screen
// the list of the players to copy, the list of the targets with its box and
// the fairy that points at them, one column to the left. The background map
// is at 0x1000, the letters at 0x6000; p are the stripes just written
// The keyboard of the naming screen as the French and German versions draw
// it (NameFile_KeysFrDe): four rows of keys, map rows 16, 18, 20 and 22 of
// the two screens side by side, key j at column 2 + 2 * ((j - 26) & 31); the
// left arrow is the right one mirrored, the end is "Fin" / "Ende" in small
// letters over its two keys
static void FsNameKeyboard(void) {
  static const uint8 kEndFr[] = { 0x05, 0x42, 0x47 }, kEndDe[] = { 0x04, 0x47, 0x2d, 0x2e };
  bool fr = HudFr_Active();
  const uint8 *keys = NameFile_KeysFrDe();
  uint16 *map = &g_zenv.vram[0x6000];
#define FS_KEY(r, x) (&map[((x) >> 5 & 1) * 0x400 + (16 + 2 * (r)) * 32 + ((x) & 31)])
  for (int r = 0; r < 4; r++) {
    for (int x = 2; x < 64; x++)
      FS_KEY(r, x)[0] = FS_KEY(r, x)[32] = 0x18a9;
    for (int j = 0; j < 32; j++) {
      int x = 2 + 2 * ((j - 26) & 31), t = keys[r * 32 + j];
      if (x >= 64 || t == 0x59)
        continue;
      uint16 *m = FS_KEY(r, x);
      if (t == 0x5a) {
        m[0] = 0x5884, m[32] = 0x5894;
      } else if (t == 0x44) {
        m[0] = 0x1884, m[32] = 0x1894;
      } else if (t == 0x6f) {
        if (keys[r * 32 + ((j - 1) & 31)] == 0x6f)
          continue;
        const uint8 *s = fr ? kEndFr : kEndDe;
        for (int i = 0, n = fr ? countof(kEndFr) : countof(kEndDe); i < n; i++) {
          FS_KEY(r, x + i)[0] = 0x1800 | s[i];
          FS_KEY(r, x + i)[32] = 0x1800 | (s[i] + 0x10);
        }
      } else {
        int chr = (t & 0xf0) * 2 + (t & 0xf);
        m[0] = 0x1800 | chr, m[32] = 0x1800 | (chr + 0x10);
      }
    }
  }
#undef FS_KEY
}

// Letters of the longest title of the file select screens in this language
static int LongestTitle(void) {
  int longest = 0;
  for (int k = 0; k < countof(kFileSelectWords); k++) {
    if (!kFileSelectWords[k].row)
      continue;
    const char *s = !ScreensTr() ? kFileSelectWords[k].en : HudEs_Active() ? kFileSelectWords[k].es :
                    HudFr_Active() ? kFileSelectWords[k].fr : HudDe_Active() ? kFileSelectWords[k].de :
                    kFileSelectWords[k].it;
    while (*s == ' ')
      s++;
    int n = (int)strlen(s);
    longest = n > longest ? n : longest;
  }
  return longest;
}

// The checkered background of the file select screens (SelectFile_Func1): two
// rows of two map entries, repeated
static const uint16 kBack[4] = { 0x3581, 0x3582, 0x3591, 0x3592 };

// The wooden scroll with the title at the top of the file select screens: the
// same width in all of them, for the longest title of the language with one
// blank column on each side; the titles begin after the left one. bg1 is the
// scroll and the checkered background (SelectFile_Func1), text the letters
static void FitTitleScroll(void) {
  static const uint16 kEnd[5][2] = {
    { 0x758a, 0x7589 }, { 0x759a, 0x7599 }, { 0x75aa, 0x75a9 }, { 0x75ad, 0x759d }, { 0x75ab, 0x75ac },
  };
  static const uint16 kNameEnd[4][2] = {
    { 0x558a, 0x5589 }, { 0x559a, 0x5599 }, { 0x559a, 0x5599 }, { 0x55ad, 0x559d },
  };
  enum { kLeft = 2, kInside = 4, kMaxEnd = 28 };  // the left end, two columns
  if (main_module_index < 1 || main_module_index > 4)
    return;
  bool name = main_module_index == 4;
  int top = name ? 4 : 2;
  uint16 *bg1 = &g_zenv.vram[0x1000], *text = &g_zenv.vram[0x6000 + (top + 1) * 32];
  if (bg1[top * 32 + kLeft] != (name ? 0x1589 : 0x3589))
    return;
  int start = kInside + 1;
  int first = kInside, last = kMaxEnd;
  while (first <= last && (text[first] & 0x3ff) == 0xa9)
    first++;
  while (last >= first && (text[last] & 0x3ff) == 0xa9)
    last--;
  if (first > last)
    return;  // the title is not there yet
  if (first != start) {
    int n = last - first + 1;
    for (int r = 0; r < 2; r++) {
      uint16 *row = &text[r * 32], word[32];
      memcpy(word, &row[first], n * sizeof(uint16));
      for (int c = first; c <= last; c++)
        row[c] = (row[c] & ~0x3ff) | 0xa9;
      memcpy(&row[start], word, n * sizeof(uint16));
    }
    last = start + n - 1;
  }
  // a quick save can hold a longer title, of another language
  int longest = LongestTitle(), n = last - start + 1;
  int end = start + (n > longest ? n : longest) + 2;
  if (end > kMaxEnd)
    end = kMaxEnd;
  for (int r = 0; r < 5; r++) {
    uint16 *row = &bg1[(top + r) * 32];
    for (int c = 6; c <= end; c++)
      row[c] = row[4 + (c & 1)];  // the inside repeats every two columns
    if (!name)
      row[end - 1] = kEnd[r][0], row[end] = kEnd[r][1];
    else if (r < 4)
      row[end - 1] = kNameEnd[r][0], row[end] = kNameEnd[r][1];
    for (int c = end + 1; c <= kMaxEnd; c++)
      row[c] = kBack[((top + r) & 1) * 2 + (c & 1)];
  }
}

// Quick saves made in these screens with the older scrolls
void ScreensIt_LoadedState(void) {
  FitTitleScroll();
}

static void FsOfficialLayout(const uint8 *p) {
  uint16 *bg1 = &g_zenv.vram[0x1000], *map = &g_zenv.vram[0x6000];
  if (main_module_index == 4 && nmi_load_bg_from_vram == 5)
    FsNameKeyboard();
  if (main_module_index != 2)
    return;
  // the box of the targets (CopyFile_SelectionAndBlinker), one column wider
  if (bg1[9 * 32 + 16] == 0x3583 && bg1[9 * 32 + 15] != 0x3583) {
    bg1[9 * 32 + 15] = 0x3583, bg1[9 * 32 + 16] = 0x3585;
    for (int r = 10; r <= 17; r++)
      bg1[r * 32 + 15] = 0x3586, bg1[r * 32 + 16] = 0x347f;
    bg1[18 * 32 + 15] = 0x3593, bg1[18 * 32 + 16] = 0x3595;
  }
  // the fairy (first sprite) at the lists: 8 pixels to the left
  if (submodule_index == 3 || submodule_index == 4) {
    uint16 *oam = &g_zenv.ppu->oam[0];
    if ((*oam & 0xff) == 36 || (*oam & 0xff) == 140)
      *oam -= 8;
  }
  if (!p)
    return;
  // the stripes of the lists: players at column 7 (rows 11-18), targets at
  // column 20 (rows 13-17), moved one column to the left
  while (!(p[0] & 0x80)) {
    int a = (p[0] << 8 | p[1]) - 0x6000;
    bool vert = p[2] & 0x80, fill = p[2] & 0x40;
    int len = ((p[2] << 8 | p[3]) & 0x3fff) + 1;
    int n = fill ? (len + 1) >> 1 : len >> 1;
    p += 4 + (fill ? 2 : len);
    if (vert || a < 0 || a >= 0x400)
      continue;
    int row = a >> 5, col = a & 31;
    if (((col == 7 && row >= 11 && row <= 18) || (col == 20 && row >= 13 && row <= 17)) &&
        col + n < 32) {
      memmove(&map[a - 1], &map[a], n * sizeof(uint16));
      map[a + n - 1] = map[a + n];
    }
  }
}

static void FsTranslateWords(void) {
  if (!ScreensTr() || main_module_index < 1 || main_module_index > 4)
    return;
  bool es = HudEs_Active(), fr = HudFr_Active(), de = HudDe_Active();
  uint16 *map = &g_zenv.vram[0x6000];
  if (fr || de)
    FsOfficialLayout(nmi_load_bg_from_vram == 1 ? g_ram + 0x1002 : NULL);
  // due schermate da 32 x 32 (la scelta del nome usa anche la seconda)
  for (int a = 0; a < 0x800 - 32; a++) {
    int col = a & 31;
    for (int k = 0; k < countof(kFileSelectWords); k++) {
      const char *en = kFileSelectWords[k].en;
      const char *it = es ? kFileSelectWords[k].es : fr ? kFileSelectWords[k].fr :
                       de ? kFileSelectWords[k].de : kFileSelectWords[k].it;
      int module = kFileSelectWords[k].module;
      int len_en = (int)strlen(en), len_it = (int)strlen(it);
      int n = len_en > len_it ? len_en : len_it;
      int row = kFileSelectWords[k].row;
      if ((module && module != main_module_index) || (row && row != (a >> 5)) ||
          col + n > 32 || !FsMatch(map, a, en))
        continue;
      uint16 attr = map[a] & ~0x3ff;
      // parte di sotto degli spazi: quella dei primi spazi della scritta
      int space_bottom = FsBottom(' ');
      for (int i = 0; i < len_en; i++)
        if (en[i] == ' ') {
          space_bottom = map[a + 32 + i] & 0x3ff;
          break;
        }
      for (int i = 0; i < n; i++) {
        char c = i < len_it ? it[i] : ' ';
        uint16 at = i < len_en ? map[a + i] & ~0x3ff : attr;
        uint16 at_bottom = i < len_en ? map[a + 32 + i] & ~0x3ff : attr;
        map[a + i] = at | FsTop(c);
        map[a + 32 + i] = at_bottom | (c == ' ' ? space_bottom : FsBottom(c));
        if ((fr || de) && c == 'I')
          map[a + i] = at | kFsSerifITop, map[a + 32 + i] = at_bottom | kFsSerifIBottom;
        // the mark of E acute and U grave in the (blank) row above
        if ((c == (char)0xc9 || c == (char)0xd9) && a >= 32)
          map[a - 32 + i] = at | (c == (char)0xc9 ? kFsEAcuteMark : kFsUGraveMark);
      }
      break;
    }
  }
  // a mark whose letter has gone (blinking words) goes too
  for (int a = 0; a < 0x800 - 32; a++) {
    int t = map[a] & 0x3ff, below = map[a + 32] & 0x3ff;
    if ((t == kFsEAcuteMark && below != kFsEAcuteTop) || (t == kFsUGraveMark && below != kFsUGraveTop))
      map[a] = (map[a] & ~0x3ff) | 0xa9;
  }
}

void ScreensIt_FileSelectAfterStripes(void) {
  FsTranslateWords();
  FitTitleScroll();
}

// ---------------------------------------------------------------------------
// Finale. Le lettere sono indici di kEnding_MapData: gialle (titolo della
// scena) 26 + lettera, verdi 56 + lettera, rosse (intestazioni dei titoli di
// coda) 0 + lettera, grandi su due righe 93 + lettera sopra e 131 + lettera
// sotto; 159 e' lo spazio.
enum { kFontYellow, kFontGreen, kFontRed, kFontBigTop, kFontBigBottom };

// Codes past those of the Spanish marks (ScreensIt_EndingMapEntry): the
// German umlaut over a small letter (one for each small font), the hyphen and
// the full stop of the big letters (tiles of the font that kEnding_MapData
// does not list) and the drawn big letters (kDrawnBigTop, kDrawnBigBottom)
enum {
  kEndingUmlaut = 174, kEndingBigHyphenTop = 177, kEndingBigHyphenBottom = 178,
  kEndingBigDotBottom = 179, kEndingDrawnBig = 180,  // + letter * 2 + bottom
  kEndingDigit = 188,  // the drawn digits 1-8: + (digit - 1) * 2 + bottom
};

static uint8 EndingChar(char c, int font) {
  if (c == ' ')
    return 159;
  if (font >= kFontBigTop && c >= '1' && c <= '8')
    return kEndingDigit + (c - '1') * 2 + (font == kFontBigBottom);
  bool letter = c >= 'A' && c <= 'Z';
  if (font >= kFontBigTop && DrawnBigLetter(c) >= 0)
    return kEndingDrawnBig + DrawnBigLetter(c) * 2 + (font == kFontBigBottom);
  if (font >= kFontBigTop && c == '-')
    return font == kFontBigTop ? kEndingBigHyphenTop : kEndingBigHyphenBottom;
  if (font >= kFontBigTop && c == '.')
    return font == kFontBigTop ? 159 : kEndingBigDotBottom;
  switch (font) {
  case kFontYellow:
    // the font has no comma (55 is a full stop): kEndingComma (172)
    return letter ? 26 + c - 'A' : c == '\'' ? 53 : c == ',' ? 172 : c == '-' ? 54 : c == '.' ? 55 : 159;
  case kFontGreen:
    return letter ? 56 + c - 'A' : c == '.' ? 82 : 159;
  case kFontRed:
    return letter ? c - 'A' : 159;
  case kFontBigTop:
    return letter ? 93 + c - 'A' : c == '\'' ? 119 : c == '!' ? 120 : 159;
  default:
    return letter ? 131 + c - 'A' : c == '\'' ? 157 : c == '!' ? 158 : 159;
  }
}

// Didascalie: titolo (giallo), riga verde (solo l'ultima scena), luogo
// (grande). Come sulla GBA, con i nostri nomi.
static const char *const kEndingScenes[16][3] = {
  { "IL RITORNO DEL RE", NULL, "CASTELLO DI HYRULE" },
  { "IL PRETE FEDELE", NULL, "SANTUARIO" },
  { "SAHASRAHLA RITORNA", NULL, "VILLAGGIO CALBARICO" },
  { "LA TERRA DEGLI AVVOLTOI", NULL, "CASTELLO DI SABBIA" },
  { "UN BULLO PER AMICO", NULL, "TORRE SUL MONTE" },
  { "LA GUARIGIONE DELLO ZIO", NULL, "CASA" },
  { "PINNE IN VENDITA", NULL, "CASCATE DI ZORA" },
  { "LA STREGA E L'APPRENDISTA", NULL, "BOTTEGA MAGICA" },
  { "GEMELLI TAGLIALEGNA", NULL, "CAPANNA DEI BOSCAIOLI" },
  { "L'OCARINA SUONA ANCORA", NULL, "BOSCHETTO SPIRITATO" },
  { "VENUS REGINA DELLE FATE", NULL, "CASCATA DEI DESIDERI" },
  { "I FABBRI NANI", NULL, "FUCINA" },
  { "IL RAGAZZO DELLA RETINA", NULL, "VILLAGGIO CALBARICO" },
  { "IL VECCHIO PERDUTO", NULL, "MONTE MORTE" },
  { "UN LADRO FRA LE FRONDE", NULL, "BOSCO PERDUTO" },
  { "LA SPADA SUPREMA", "RIPOSA DI NUOVO...", "E PER SEMPRE!" },
};

// Spanish: the captions of the GBA (Latin-1 for the accented letters and
// the inverted exclamation mark)
static const char *const kEndingScenesEs[16][3] = {
  { "EL RETORNO DEL REY", NULL, "CASTILLO DE HYRULE" },
  { "EL SACERDOTE LEAL", NULL, "SANTUARIO" },
  { "EL REGRESO DE SAHASRAHLA", NULL, "PUEBLO KAKARIKO" },
  { "LOS DOMINIOS DE LOS BUITRES", NULL, "PALACIO DEL DESIERTO" },
  { "EL BRAVUC\xd3N HACE UN AMIGO", NULL, "TORRE DE LA MONTA\xd1" "A" },
  { "TU T\xcdO SE RECUPERA", NULL, "TU CASA" },
  { "SE VENDEN ALETAS", NULL, "CASCADA DE LOS ZORA" },
  { "LA BRUJA Y LA APRENDIZ", NULL, "TIENDA DE POCIONES" },
  { "LOS GEMELOS LE\xd1" "ADORES", NULL, "CABA\xd1" "A DEL BOSQUE" },
  { "LA OCARINA VUELVE A SONAR", NULL, "BOSQUECILLO ENCANTADO" },
  { "VENUS, LA REINA DE LAS HADAS", NULL, "POZO DE LOS DESEOS" },
  { "LOS ENANOS HERREROS", NULL, "FRAGUA" },
  { "EL NI\xd1O QUE CAZA INSECTOS", NULL, "PUEBLO KAKARIKO" },
  { "EL ANCIANO PERDIDO", NULL, "MONTA\xd1" "A DE LA MUERTE" },
  { "EL BANDIDO DEL BOSQUE", NULL, "BOSQUE PERDIDO" },
  { "Y LA ESPADA MAESTRA", "VUELVE A SU SUE\xd1O...", "\xa1" "ETERNO!" },
};

// French: the captions of the French version (no accents there; '\n' puts
// the rest of a title two rows lower, as there). Its "&" becomes "ET"
static const char *const kEndingScenesFr[16][3] = {
  { "LE RETOUR DU ROI", NULL, "CHATEAU D'HYRULE" },
  { "LE MAITRE DU SANCTUAIRE", NULL, "SANCTUAIRE" },
  { "SAHASRAHLA REGAGNE\nSES PENATES", NULL, "VILLAGE DE COCORICO" },
  { "LES VAUTOURS DU DESERT", NULL, "PALAIS DU DESERT" },
  { "PETITE PESTE A UN AMI", NULL, "TOUR DE LA MONTAGNE" },
  { "TON ONCLE CONVALESCENT", NULL, "TA MAISON" },
  { "PALMES A VENDRE", NULL, "CASCADE DE ZORA" },
  { "LA SORCIERE ET L'APPRENTI", NULL, "BOUTIQUE MAGIQUE" },
  { "LES BUCHERONS JUMEAUX", NULL, "CABANE DES BUCHERONS" },
  { "LE FLUTISTE REJOUE", NULL, "BOSQUET HANTE" },
  { "VENUS REINE DES FEES", NULL, "ETANG DU BONHEUR" },
  { "LES FORGERONS NAINS", NULL, "FORGE" },
  { "LE CHASSEUR DE...", NULL, "VILLAGE DE COCORICO" },
  { "LE VIEIL HOMME PERDU", NULL, "MONTAGNE DE LA MORT" },
  { "LE BANDIT DE LA FORET", NULL, "LES BOIS PERDUS" },
  { "EXCALIBUR", "REPOSE A NOUVEAU", "POUR TOUJOURS !" },
};

// German: the captions of the German version (Latin-1 umlauts and sharp s)
static const char *const kEndingScenesDe[16][3] = {
  { "DIE R\xdc" "CKKEHR DES K\xd6NIGS", NULL, "HYRULES SCHLO\xdf" },
  { "DER GUTE PRIESTER", NULL, "KATHEDRALE" },
  { "SAHASRAHLAS HEIMKEHR", NULL, "KAKARIKO" },
  { "DIE GEIER IN DER W\xdcSTE", NULL, "W\xdcSTENPALAST" },
  { "DER BALL UND SEIN FREUND", NULL, "BERGPALAST" },
  { "DEIN ONKEL IST GENESEN", NULL, "DEIN ZUHAUSE" },
  { "FLOSSEN ZU VERKAUFEN", NULL, "ZORAS WASSERFALL" },
  { "DIE HEXE UND IHR SCH\xdcLER", NULL, "MAGIESHOP" },
  { "DIE ZWEI HOLZF\xc4LLER", NULL, "HOLZF\xc4LLERH\xdcTTE" },
  { "DER JUNGE SPIELT FL\xd6TE", NULL, "WALDLICHTUNG" },
  { "DIE K\xd6NIGIN DER FEEN", NULL, "BRUNNEN DER WUNDER" },
  { "DIE WACKEREN SCHMIEDE", NULL, "SCHWERTSCHMIEDE" },
  { "DIE DORFBEWOHNER", NULL, "KAKARIKO" },
  { "DER VERIRRTE ALTE MANN", NULL, "TODESBERG" },
  { "DER DIEB IN DEN W\xc4LDERN", NULL, "VERLORENE W\xc4LDER" },
  { "UND DAS MASTER-SCHWERT", "ES RUHT WIEDER...", "F\xdcR IMMER!" },
};

// The inverted exclamation mark of the big letters: the halves of '!'
// turned upside down and swapped (codes past those of the marks)
// The comma of the yellow letters: their apostrophe upside down and mirrored
enum { kEndingInvBangTop = 170, kEndingInvBangBottom = 171, kEndingComma = 172,
       kEndingBigNTilde = 173 };

// Spanish letters with a mark (Latin-1): the letter without it, and the mark
// (0 none, 1 acute, 2 tilde)
static char MarkedLetter(char c, int *mark) {
  *mark = 1;
  switch ((uint8)c) {
  case 0xc1: return 'A';
  case 0xc9: return 'E';
  case 0xcd: return 'I';
  case 0xd3: return 'O';
  case 0xda: return 'U';
  case 0xd1: *mark = 2; return 'N';
  // German umlauts (3): a mark over the small letters, drawn letters in the
  // big ones (EndingChar)
  case 0xc4: *mark = 3; return 'A';
  case 0xd6: *mark = 3; return 'O';
  case 0xdc: *mark = 3; return 'U';
  }
  *mark = 0;
  return c;
}

// The code of letter s in the font
static uint8 EndingCode(char s, int font) {
  int mark;
  char c = MarkedLetter(s, &mark);
  if ((uint8)s == 0xa1 && font >= kFontBigTop)
    return font == kFontBigTop ? kEndingInvBangTop : kEndingInvBangBottom;
  if (font == kFontBigTop && mark == 2)
    return kEndingBigNTilde;
  return EndingChar(font >= kFontBigTop && mark == 3 ? s : c, font);
}

// Codes past the 160 of kEnding_MapData: the mark of a letter, as the GBA
// draws it, in the row above (kEndingMark + font * 2 + tilde). They become
// the blank tile with flips (ScreensIt_EndingMapEntry), a mark that
// EndingMarksBeforeRender draws while the PPU draws the frame
enum { kEndingMark = 160 };

// The code of the mark of letter s in the row above, 0 if none (the big
// umlaut letters are drawn whole)
static uint8 EndingMarkCode(char s, int font) {
  int mark;
  MarkedLetter(s, &mark);
  if (!mark || font == kFontBigBottom || (mark == 3 && font >= kFontBigTop))
    return 0;
  return mark == 3 ? kEndingUmlaut + font : kEndingMark + font * 2 + (mark == 2);
}

uint16 ScreensIt_EndingMapEntry(uint8 c) {
  if (c < kEndingMark)
    return kEnding_MapData[c];
  // the German umlaut: the palette of the small font
  if (c >= kEndingUmlaut && c < kEndingUmlaut + 3)
    return (kEnding_MapData[EndingChar('A', c - kEndingUmlaut)] & 0xfc00) | kDrawnUmlaut;
  if (c >= kEndingDigit && c < kEndingDigit + 16) {
    int d = (c - kEndingDigit) >> 1;
    int t = (c - kEndingDigit) & 1 ? kDrawnDigitBottom[d] : kDrawnDigitTop[d];
    return (kEnding_MapData[EndingChar('A', kFontBigTop)] & 0xfc00) | t;
  }
  if (c >= kEndingBigHyphenTop && c < kEndingDrawnBig + 8) {
    static const uint8 kTiles[3] = { 0x80, 0x90, 0x91 };  // hyphen, full stop
    int t = c < kEndingDrawnBig ? kTiles[c - kEndingBigHyphenTop] :
        ((c - kEndingDrawnBig) & 1 ? kDrawnBigBottom : kDrawnBigTop) + ((c - kEndingDrawnBig) >> 1);
    return (kEnding_MapData[EndingChar('A', kFontBigTop)] & 0xfc00) | t;
  }
  if (c == kEndingComma)
    return kEnding_MapData[53] ^ 0xc000;
  if (c == kEndingBigNTilde)  // the top half of the big N with a tilde
    return (kEnding_MapData[EndingChar('N', kFontBigTop)] & 0x3c00) | (kEnding_MapData[159] & 0x3ff) | 0x8000;
  if (c == kEndingInvBangTop || c == kEndingInvBangBottom)
    return kEnding_MapData[c == kEndingInvBangTop ? 158 : 120] ^ 0x8000;
  int font = (c - kEndingMark) >> 1;
  uint16 e = kEnding_MapData[EndingChar('A', font)] & 0x3c00;  // priority, palette
  return e | (kEnding_MapData[159] & 0x3ff) | ((c - kEndingMark) & 1 ? 0x4000 : 0xc000);
}

// Riga di testo centrata in 32 caselle nella riga di mappa row_adr, nel
// formato di kEnding0_Data (indirizzo alto e basso, 0, 2 * lunghezza - 1)
// (len letters of s)
// One line from column col of the row
static uint8 *PutEndingLineAt(uint8 *p, int row_adr, int col, const char *s, int len, int font) {
  int adr = row_adr + col;
  *p++ = adr >> 8;
  *p++ = adr & 0xff;
  *p++ = 0;
  *p++ = len * 2 - 1;
  for (int i = 0; i < len; i++)
    *p++ = EndingCode(s[i], font);
  // the marks, one entry each in the row above (the bottom half of the big
  // letters has none: its top half has them)
  for (int i = 0; i < len; i++) {
    uint8 m = EndingMarkCode(s[i], font);
    if (!m)
      continue;
    int a = adr - 32 + i;
    *p++ = a >> 8;
    *p++ = a & 0xff;
    *p++ = 0;
    *p++ = 1;
    *p++ = m;
  }
  return p;
}

static uint8 *PutEndingLine(uint8 *p, int row_adr, const char *s, int len, int font) {
  return PutEndingLineAt(p, row_adr, (32 - len) / 2, s, len, font);
}

bool ScreensIt_EndingScene(int scene, const uint8 *orig, const uint8 *orig_end,
                           const uint8 **cur, const uint8 **end) {
  static uint8 buf[256];
  bool tr = ScreensTr(), gba = (enhanced_features0 & kFeatures0_GbaMinorFixes) != 0;
  if (scene < 0 || scene >= 16)
    return false;
  const char *const (*scenes)[3] = HudEs_Active() ? kEndingScenesEs : HudFr_Active() ? kEndingScenesFr :
                                   HudDe_Active() ? kEndingScenesDe : kEndingScenes;
  uint8 *p = buf;
  bool green = false;
  for (const uint8 *q = orig; q < orig_end; q += 4 + (q[3] >> 1) + 1)
    green |= q[4] >= 56 && q[4] < 83;
  // a title on two rows (French) takes the place of the GBA spacing too
  if (tr && strchr(scenes[scene][0], '\n'))
    green = true;
  // The title on the same row in every scene (the SNES has the lost old man's
  // one row higher than the others): 19 as on the SNES with the miscellaneous
  // fixes, two rows lower, closer to the place, as on the GBA with the GBA ones
  bool align = gba || (enhanced_features0 & kFeatures0_MiscBugFixes) != 0;
  int title_row = gba ? 21 : 19, title_shift = 0;
  for (const uint8 *q = orig; q < orig_end; q += 4 + (q[3] >> 1) + 1)
    if (align && q[4] < 56 && q[3] > 1) {
      title_shift = (title_row - ((q[0] << 8 | q[1]) & 0x3ff) / 32) * 32;
      break;
    }
  // righe e caratteri dalle voci originali: si cambia solo il testo
  while (orig < orig_end) {
    int adr = orig[0] << 8 | orig[1], len = (orig[3] >> 1) + 1;
    int c = orig[4];
    // the last scene, with a green line, keeps the spacing of the SNES
    if (c < 56 && !green)
      adr += title_shift;
    if (!tr) {  // English: the same text
      *p++ = adr >> 8, *p++ = adr & 0xff, *p++ = orig[2], *p++ = orig[3];
      memcpy(p, orig + 4, len);
      p += len;
      orig += 4 + len;
      continue;
    }
    const char *s = NULL;
    int font = 0;
    if (c >= 26 && c < 56)
      s = scenes[scene][0], font = kFontYellow;
    else if (c >= 56 && c < 83)
      s = scenes[scene][1], font = kFontGreen;
    else if (c >= 93 && c < 121)
      s = scenes[scene][2], font = kFontBigTop;
    else if (c >= 131 && c < 159)
      s = scenes[scene][2], font = kFontBigBottom;
    // il segno sopra la S di SAHASRALAH'S (0x624f, un carattere solo) non serve
    if (s && len > 1) {
      const char *nl = strchr(s, '\n');
      p = PutEndingLine(p, adr & ~31, s, nl ? (int)(nl - s) : (int)strlen(s), font);
      if (nl)
        p = PutEndingLine(p, (adr & ~31) + 2 * 32, nl + 1, (int)strlen(nl + 1), font);
    }
    orig += 4 + len;
  }
  *cur = buf;
  *end = p;
  return true;
}

// The places and the bosses of the palace scenes (hd_fsending.c), with the
// names of our game: one line of big letters, as on the GBA, with the number
// of the dungeon before the name and the level in small red letters at the
// left of its bottom half. The names are the ones of the GBA's captions in
// each language (English: DARK PALACE, as its caption, not the SNES name)
static const char *const kFsEndingNames[5][kFsEnding_Scenes] = {
  { "PALAZZO CUPO", "DEDALO D'ACQUA", "BOSCO D'OSSA", "TANA DEI LADRONI", "FORTE GHIACCIO",
    "MALAPALUDE", "ROCCA TARTARUGA", "TORRE DI GANON", "PIRAMIDE", "RE ELMASAURO", "ARGHUS",
    "TARMANTULA", "CIECO IL LADRONE", "AUGENFROST", "VITREUS", "TRIREX", "AGAHNIM", "GANON" },
  { "DARK PALACE", "SWAMP PALACE", "SKULL WOODS", "THIEVES' TOWN", "ICE PALACE",
    "MISERY MIRE", "TURTLE ROCK", "GANON'S TOWER", "PYRAMID", "HELMASAUR KING", "ARRGHUS",
    "MOTHULA", "BLIND", "KHOLDSTARE", "VITREOUS", "TRINEXX", "AGAHNIM", "GANON" },
  { "PALACIO OSCURO", "RUINAS DEL PANTANO", "BOSQUE DE OSAMENTAS", "CUEVA DE LOS BANDIDOS",
    "PALACIO DEL HIELO", "GRUTA DE LAS MARISMAS", "ROCA DE LA TORTUGA", "TORRE DE GANON",
    "PIR\xc1MIDE", "REY YELMOSAURIO", "ARGHUS", "POLILL\xc1NTULA", "CEGATOX", "HELADONTE",
    "VITREUS", "TR\xcdNEX", "AGAHNIM", "GANON" },
  { "PALAIS DES TENEBRES", "PALAIS DU MARAIS", "FORET DE SQUELETTES", "VILLAGE DES BANDITS",
    "PALAIS DE GLACE", "BOURBIER SOUFFRANCE", "ROCHER DE LA TORTUE", "TOUR DE GANON", "PYRAMIDE",
    "ROI CUIRASSE", "MEDUSO", "MITE", "L'AVEUGLE", "OEIL DE GLACE", "VITREUX", "TRICEPHALE",
    "AGAHNIM", "GANON" },
  { "PALAST DER DUNKELHEIT", "SUMPFPALAST", "SKELETTWALD", "DRACHENSTATUE", "EISPALAST",
    "W\xdcSTENSEE", "SCHILDKR\xd6TENFELSEN", "GANONS TURM", "PYRAMIDE", "MASKENK\xd6NIG", "ARGUS",
    "MOTHULA", "BLIND", "FROSTSTARRER", "B\xd6SER BLICK", "TRINEXX", "AGAHNIM", "GANON" },
};

static const char *LevelWord(int lang);

// The BG3 row of the top half of the palace captions (ScreensIt_FsEndingCaption)
enum { kFsCaptionRow = 20 };

void ScreensIt_FsEndingCaption(int scene, const uint8 **cur, const uint8 **end) {
  static uint8 buf[160];
  int lang = HudEs_Active() ? 2 : HudFr_Active() ? 3 : HudDe_Active() ? 4 : HudIt_MenuActive() ? 0 : 1;
  int i = scene - kFsEnding_FirstScene;
  char line[40];
  int n = 0;
  if (i < 8) {  // the eight dungeons: their number first
    line[n++] = '1' + i;
    line[n++] = ' ';
  }
  for (const char *q = kFsEndingNames[lang][i]; *q && n < 32; q++)
    line[n++] = *q;
  uint8 *p = buf;
  // The red prefix and the name together in the middle of the screen, to the
  // pixel: the wide screen keeps the SNES 256 pixels (the only ones of BG3)
  // in its middle, whatever its format. Half a tile goes in the scroll of
  // BG3, which in these scenes holds only the caption (the credits reset it)
  const char *lv = LevelWord(lang);
  int len = i < 8 ? (int)strlen(lv) : 0;
  int left = 128 - (n + len) * 4;
  if (left < 0)
    left = 0;
  int col = (left >> 3) + len;
  BG3HOFS_copy2 = (uint16)-(left & 7);
  // The big letters as high over the scene as on the GBA: there their top is
  // at y 127 of its screen, which is 32 rows lower than ours (y 159 here).
  // Rows 20-21 (y 160, the letters one pixel lower) and BG3 scrolled
  // 2 pixels up
  BG3VOFS_copy2 = 2;
  p = PutEndingLineAt(p, kFsCaptionRow * 32 + 0x6000, col, line, n, kFontBigTop);
  p = PutEndingLineAt(p, (kFsCaptionRow + 1) * 32 + 0x6000, col, line, n, kFontBigBottom);
  if (i < 8) {
    int adr = (kFsCaptionRow + 1) * 32 + 0x6000 + col - len;
    *p++ = adr >> 8;
    *p++ = adr & 0xff;
    *p++ = 0;
    *p++ = len * 2 - 1;
    for (int j = 0; j < len; j++)
      *p++ = EndingChar(lv[j], kFontRed);
  }
  *cur = buf;
  *end = p;
}

// The marks of the Spanish letters (ScreensIt_EndingMapEntry: the blank tile
// flipped, hflip alone for the tilde) become tiles that no entry of the
// BG3 map shows, only while the PPU draws. Drawn in the style of the font
// below them, with a free row above the letter as on the GBA: the small
// letters (palettes 2, 3, 6) are 8 rows high, fill 2 and outline 3; the big
// ones (palette 7) start on row 1, fill 2 and outline 1
enum { kMarkMax = 5, kMarkBlank = 0xa9 };
// '#' fill (2), 'o' outline (3 small, 1 big), as the GBA draws them: the
// small marks sit right above the letter; the big tilde takes the top row of
// the N, whose first row goes (kBigNTilde, the top half of the N)
enum { kMarkAcute, kMarkTilde, kMarkBigAcute, kMarkBigTilde, kMarkBigNTop };
static const char *const kMarkRows[5][8] = {
  { "", "", "", "...oooo.", ".ooo##o.", ".o####o.", ".o##ooo.", ".ooo...." },
  { "", "", "", "ooooooo.", "oo##o##o", "o######o", "o##o##oo", "ooooooo." },
  { "", "", "", "", "...ooo..", "..oo#o..", ".o##oo..", ".ooo...." },
  { "", "", "", "", "", "", "", ".ooooo.." },
  { "oo#o#o..", "o#o#oo..", "oooooo..", "o#oo#o..", "o#oo#o..", "o##o#o..",
    "o##o#o..", "o#o##o.." },
};
static uint16 g_mark_tile[kMarkMax], g_mark_saved_chr[kMarkMax][8];
static uint16 g_mark_map_adr[64], g_mark_map_saved[64];
static int g_mark_tiles, g_mark_maps;

// Blank tile with a flip: hflip and vflip an acute, hflip a tilde, vflip
// the top half of the big N with a tilde
static bool MarkEntry(uint16 e) {
  return (e & 0x3ff) == kMarkBlank && (e & 0xc000);
}

static void MakeMarkTile(uint16 out[8], int kind) {
  const char *const *f = kMarkRows[kind];
  int outline = kind >= kMarkBigAcute ? 1 : 3;
  memset(out, 0, 8 * sizeof(uint16));
  for (int y = 0; y < 8; y++)
    for (int x = 0; f[y][x]; x++) {
      int p = f[y][x] == '#' ? 2 : f[y][x] == 'o' ? outline : 0, b = 7 - x;
      out[y] |= (p & 1) << b | (p >> 1 & 1) << (b + 8);
    }
}

static void EndingMarksBeforeRender(Ppu *ppu) {
  g_mark_tiles = g_mark_maps = 0;
  if (!HudEs_Active() || main_module_index != 0x1a)
    return;
  const BgLayer *bg = &ppu->bgLayer[2];
  int words = 1024 << (bg->tilemapWider + bg->tilemapHigher);
  static uint8 used[0x400];
  memset(used, 0, sizeof(used));
  bool any = false;
  for (int a = 0; a < words; a++) {
    uint16 e = ppu->vram[(bg->tilemapAdr + a) & 0x7fff];
    used[e & 0x3ff] = 1;
    any |= MarkEntry(e);
  }
  if (!any)
    return;
  // one tile for each kind of mark
  int kind_tile[kMarkMax] = { -1, -1, -1, -1, -1 };
  for (int a = 0; a < words && g_mark_maps < (int)countof(g_mark_map_adr); a++) {
    int adr = (bg->tilemapAdr + a) & 0x7fff;
    uint16 e = ppu->vram[adr];
    if (!MarkEntry(e))
      continue;
    bool big = (e >> 10 & 7) == 7;
    int k = !(e & 0x4000) ? kMarkBigNTop : (big ? kMarkBigAcute : kMarkAcute) + !(e & 0x8000);
    if (kind_tile[k] < 0) {
      int t = 1;
      // not in the sprite tables
      while (t < 0x200 && (used[t] || bg->tileAdr + t * 8 + 8 > 0x8000 ||
                           ((bg->tileAdr + t * 8 - ppu->objTileAdr1) & 0x7fff) < 0x1000 ||
                           ((bg->tileAdr + t * 8 - ppu->objTileAdr2) & 0x7fff) < 0x1000))
        t++;
      if (t >= 0x200 || g_mark_tiles >= kMarkMax)
        continue;
      used[t] = 1;
      uint16 *chr = &ppu->vram[bg->tileAdr + t * 8];
      g_mark_tile[g_mark_tiles] = t;
      memcpy(g_mark_saved_chr[g_mark_tiles++], chr, 8 * sizeof(uint16));
      MakeMarkTile(chr, k);
      kind_tile[k] = t;
    }
    g_mark_map_adr[g_mark_maps] = adr;
    g_mark_map_saved[g_mark_maps++] = e;
    ppu->vram[adr] = (e & 0x3c00) | kind_tile[k];
  }
}

static void EndingMarksAfterRender(Ppu *ppu) {
  while (g_mark_maps > 0) {
    g_mark_maps--;
    ppu->vram[g_mark_map_adr[g_mark_maps]] = g_mark_map_saved[g_mark_maps];
  }
  while (g_mark_tiles > 0) {
    g_mark_tiles--;
    memcpy(&ppu->vram[ppu->bgLayer[2].tileAdr + g_mark_tile[g_mark_tiles] * 8], g_mark_saved_chr[g_mark_tiles], 8 * sizeof(uint16));
  }
}

static bool IsMarkTile(uint16 e) {
  for (int i = 0; i < g_mark_tiles; i++)
    if ((e & 0x3ff) == g_mark_tile[i])
      return true;
  return MarkEntry(e) || (e & 0x3ff) == kDrawnUmlaut;
}

// The captions of the ending are put in the middle with whole tiles
// (PutEndingLine): one with an odd number of letters is half a tile left of
// the middle, and the lines of a scene were not centred on each other. Read
// from the map (also after a saved state): a row whose letters start where
// PutEndingLine puts an odd number of them is drawn 4 pixels further right
static const uint16 *Bg3Row(const Ppu *ppu, int row) {
  const BgLayer *bg = &ppu->bgLayer[2];
  return &ppu->vram[(bg->tilemapAdr + (row & 31) * 32 + (row & 32 ? (bg->tilemapWider ? 0x800 : 0x400) : 0)) & 0x7fff];
}

// The heading of the quest history in the credits (rows 322-323): half a
// tile right of the middle with an odd number of letters, as on the GBA
static const char *CreditsHeading(void) {
  return HudEs_Active() ? "LA AVENTURA" : "STORIA DELL'AVVENTURA";
}

static int Bg3LineShift(const Ppu *ppu, int line) {
  if (!ScreensTr() || !HdFx_EndingScene())
    return 0;
  const BgLayer *bg = &ppu->bgLayer[2];
  // screen line 0 is line 1 of the background (as HdWorld_Composite)
  int y = (line + bg->vScroll) & (bg->tilemapHigher ? 511 : 255);
  int row = y >> 3;
  const uint16 *map = Bg3Row(ppu, row);
  // a row of Spanish marks only goes as the letters below it
  bool marks = false, others = false;
  for (int c = 0; c < 32; c++) {
    bool m = IsMarkTile(map[c]);
    marks |= m;
    others |= !m && map[c] != map[0];
  }
  if (marks && !others)
    map = Bg3Row(ppu, row + 1);
  // the bottom half of a palace caption goes as its top half (the red level
  // at its left is not part of the centred line)
  if (FsEnding_InScenes() && row == kFsCaptionRow + 1)
    map = Bg3Row(ppu, kFsCaptionRow);
  // the blank of the row: its first entry (the captions never reach it)
  int c0 = 1, c1 = 31;
  while (c0 < 32 && map[c0] == map[0])
    c0++;
  while (c1 > c0 && map[c1] == map[0])
    c1--;
  if (c0 >= 32)
    return 0;
  int len = c1 - c0 + 1;
  return (len & 1) && c0 == (32 - len) / 2 ? 4 : 0;
}

// Around the drawing of each line. The shift lets the last half tile of the
// map on the left into the screen: there the row takes its own blank for the
// line (that map keeps old tiles: two marks in the clouds of the lost old
// man's scene)
static int g_line_shift, g_line_adr;
static uint16 g_line_saved;

void ScreensIt_Bg3LineBegin(Ppu *ppu, int line) {
  g_line_shift = Bg3LineShift(ppu, line);
  if (!g_line_shift)
    return;
  BgLayer *bg = &ppu->bgLayer[2];
  bg->hScroll -= g_line_shift;
  int row = ((line + bg->vScroll) & (bg->tilemapHigher ? 511 : 255)) >> 3;
  int col = (bg->hScroll & (bg->tilemapWider ? 511 : 255)) >> 3;
  const uint16 *map = Bg3Row(ppu, row);
  g_line_adr = (int)(map - ppu->vram) + (col & 31) + (col & 32 ? 0x400 : 0);
  g_line_adr &= 0x7fff;
  g_line_saved = ppu->vram[g_line_adr];
  ppu->vram[g_line_adr] = map[0];
}

void ScreensIt_Bg3LineEnd(Ppu *ppu) {
  if (!g_line_shift)
    return;
  ppu->vram[g_line_adr] = g_line_saved;
  ppu->bgLayer[2].hScroll += g_line_shift;
  g_line_shift = 0;
}

// The history at the end of the credits (rows of kEnding_Credits_Offs), in
// the translated languages: a block in the middle of the 32 columns, laid out
// by HistoryLeft from the lengths of its lines
static int HistoryLeft(int *digits);
// The Italian "Fine" ends where the last deaths digit of the old Italian
// layout ended (every language puts its logo there)
enum { kDigitsColumn = 0x1b };

int ScreensIt_CreditsDigitsColumn(void) {
  int digits;
  HistoryLeft(&digits);
  return digits;
}

// The level, in small red letters, in the palace captions and in the history
// of the credits (languages 0 Italian, 1 English, 2 Spanish, 3 French,
// 4 German): with the GBA fixes as the GBA writes it, without them the whole
// word (German: LEVEL, the word of its official version)
static const char *const kLevelShort[5] = { "L", "LEVEL", "N", "NIV", "L" };
static const char *const kLevelLong[5] = { "LIVELLO", "LEVEL", "NIVEL", "NIVEAU", "LEVEL" };

static const char *LevelWord(int lang) {
  return (enhanced_features0 & kFeatures0_GbaMinorFixes ? kLevelShort : kLevelLong)[lang];
}

// Spanish history as on the GBA ("N" for the level with the GBA fixes as
// on the GBA, "NIVEL" otherwise)
static const char *const kCastleLinesEs[5] = {
  "CASTILLO DE HYRULE", "MAZMORRA DEL CASTILLO", "PALACIO DEL ESTE",
  "PALACIO DEL DESIERTO", "TORRE DE LA MONTA\xd1" "A",
};
static const char *const kDungeonLinesEs[8] = {
  "PALACIO OSCURO", "RUINAS DEL PANTANO", "BOSQUE DE OSAMENTAS", "CUEVA DE LOS BANDIDOS",
  "PALACIO DEL HIELO", "GRUTA DE LAS MARISMAS", "ROCA DE LA TORTUGA", "TORRE DE GANON",
};
static const char kTotalEs[] = "VIDAS USADAS";

static uint8 *PutCreditsText(uint8 *p, const char *s, int font);

static uint8 *PutCreditsTextEs(uint8 *p, const char *s, int font) {
  int mark;
  for (; *s; s++)
    *p++ = EndingChar(MarkedLetter(*s, &mark), font);
  return p;
}

// A dungeon in the history, big letters: n = row from the first one (4 rows a
// dungeon, the first two drawn). The level word from the left of the block,
// the digit right after it; put writes the text of the language; in *col the
// column where the row starts
static uint8 *PutDungeonLine(uint8 *p, int n, int left, int lang, const char *const *names,
                             uint8 *(*put)(uint8 *p, const char *s, int font), int *col) {
  int i = n / 4;
  bool top = n % 4 == 0;
  const char *lv = LevelWord(lang);
  if (top) {
    *col = left + (int)strlen(lv);
    *p++ = 84 + i;
  } else {
    *col = left;
    p = put(p, lv, kFontRed);
    *p++ = 122 + i;
  }
  *p++ = 159;
  return put(p, names[i], top ? kFontBigTop : kFontBigBottom);
}

static const uint8 *CreditsRowEs(int row) {
  static uint8 buf[64];
  uint8 *p = buf + 2;
  int col, digits, left = HistoryLeft(&digits);
  if (row == 326) {
    // LUGAR on the left, VIDAS ending above the digits
    col = left;
    p = PutCreditsText(p, "LUGAR", kFontRed);
    while (p - (buf + 2) < digits + 3 - 5 - col)
      *p++ = 159;
    p = PutCreditsText(p, "VIDAS", kFontRed);
  } else if (row == 322 || row == 323 || row == 392 || row == 393) {
    const char *t = row < 392 ? CreditsHeading() : kTotalEs;
    col = row < 392 ? (33 - (int)strlen(t)) / 2 : left + 1;
    p = PutCreditsText(p, t, row & 1 ? kFontBigBottom : kFontBigTop);
  } else if (row >= 328 && row <= 345 && (row - 328) % 4 <= 1) {
    int i = (row - 328) / 4, font = i & 1 ? kFontGreen : kFontYellow;
    const char *s = kCastleLinesEs[i];
    col = left + 1;
    if ((row - 328) % 4 == 0) {
      // the row above: the mark of the first letter with one (the rows of
      // the credits hold one entry each)
      int k = 0, mark = 0;
      while (s[k] && (MarkedLetter(s[k], &mark), !mark))
        k++;
      if (!s[k])
        return NULL;
      col += k;
      *p++ = kEndingMark + font * 2 + (mark == 2);
    } else {
      p = PutCreditsTextEs(p, s, font);
    }
  } else if (row >= 349 && row <= 378 && ((row - 349) % 4 == 0 || (row - 349) % 4 == 1)) {
    p = PutDungeonLine(p, row - 349, left, 2, kDungeonLinesEs, PutCreditsTextEs, &col);
  } else {
    return NULL;
  }
  int len = (int)(p - (buf + 2));
  buf[0] = col;
  buf[1] = len * 2 - 1;
  return buf;
}

static const char *const kCastleLines[5] = {
  "CASTELLO DI HYRULE", "PRIGIONE DEL CASTELLO", "PALAZZO DELL'EST",
  "CASTELLO DI SABBIA", "TORRE SUL MONTE",
};
static const char *const kDungeonLines[8] = {
  "PALAZZO CUPO", "DEDALO D'ACQUA", "BOSCO D'OSSA", "TANA DEI LADRONI",
  "FORTE GHIACCIO", "MALAPALUDE", "ROCCA TARTARUGA", "TORRE DI GANON",
};

static const char kTotalIt[] = "TOTALE VITE USATE";

static uint8 *PutCreditsText(uint8 *p, const char *s, int font) {
  for (; *s; s++)
    *p++ = EndingChar(*s, font);
  return p;
}

// French and German history with the words of their versions, laid out as
// the Italian and Spanish one: the heading in the middle, the places and the
// levels from the same columns, the digits where the US version has them
typedef struct CreditsLang {
  const char *heading;
  const char *place, *lives;  // lives ends above the digits
  const char *castle[5];
  int lang;  // the level word (LevelWord): red, then the digit and the name
  const char *dungeon[8];
  const char *total;
} CreditsLang;

static const CreditsLang kCreditsFr = {
  "TA QUETE", "LIEUX", "JEUX",
  { "CH. D'HYRULE", "DONJON CH.", "PALAIS DE L'EST", "P. DU DESERT", "TOUR MONTAGNE" },
  3,
  { "P. TENEBRES", "P. DU MARAIS", "F. SQUELETTES", "V. BANDITS",
    "P. DE GLACE", "B. SOUFFRANCE", "R. TORTUE", "TOUR DE GANON" },
  "TOTAL JEUX",
};

static const CreditsLang kCreditsDe = {
  "SPIELVERLAUF", "ORT", "SPIELE",
  { "HYRULES BURG", "BURGVERLIES", "OST-PALAST", "W\xdcSTENPALAST", "BERGTURM" },
  4,
  { "SCHATTENWELT", "SUMPFPALAST", "SKELETTWALD", "DRACHENSTATUE",
    "EISPALAST", "W\xdcSTENSEE", "ZELDA-VERLIES", "GANONS TURM" },
  "VERSUCHE INSGESAMT",
};

static uint8 *PutCreditsCodes(uint8 *p, const char *s, int font) {
  for (; *s; s++)
    *p++ = EndingCode(*s, font);
  return p;
}

static const uint8 *CreditsRowLang(int row, const CreditsLang *l) {
  static uint8 buf[64];
  uint8 *p = buf + 2;
  int col, digits, left = HistoryLeft(&digits);
  if (row == 322 || row == 323) {
    col = (33 - (int)strlen(l->heading)) / 2;
    p = PutCreditsCodes(p, l->heading, row == 322 ? kFontBigTop : kFontBigBottom);
  } else if (row == 326) {
    col = left;
    p = PutCreditsCodes(p, l->place, kFontRed);
    while (p - (buf + 2) < digits + 3 - (int)strlen(l->lives) - col)
      *p++ = 159;
    p = PutCreditsCodes(p, l->lives, kFontRed);
  } else if (row >= 328 && row <= 345 && (row - 328) % 4 <= 1) {
    int i = (row - 328) / 4, font = i & 1 ? kFontGreen : kFontYellow;
    const char *s = l->castle[i];
    col = left + 1;
    if ((row - 328) % 4 == 0) {
      // the row above: the mark of the first letter with one (the rows of
      // the credits hold one entry each)
      int k = 0;
      while (s[k] && !EndingMarkCode(s[k], font))
        k++;
      if (!s[k])
        return NULL;
      col += k;
      *p++ = EndingMarkCode(s[k], font);
    } else {
      p = PutCreditsCodes(p, s, font);
    }
  } else if (row >= 349 && row <= 378 && (row - 349) % 4 <= 1) {
    p = PutDungeonLine(p, row - 349, left, l->lang, l->dungeon, PutCreditsCodes, &col);
  } else if (row == 392 || row == 393) {
    col = left + 1;
    p = PutCreditsCodes(p, l->total, row == 392 ? kFontBigTop : kFontBigBottom);
  } else {
    return NULL;
  }
  int len = (int)(p - (buf + 2));
  buf[0] = col;
  buf[1] = len * 2 - 1;
  return buf;
}

// The block of the history: PLACE and the level word from column left, the
// castle lines and the total one column further, the digit of the level right
// after its word, a space and the name; the deaths digits one column after the
// longest line, LIVES ending above them. The block goes in the middle of the
// 32 columns (English: the SNES layout, digits at column 0x19)
static int HistoryLeft(int *digits) {
  const char *const *castle, *const *dungeon, *total;
  int lang;
  if (HudFr_Active() || HudDe_Active()) {
    const CreditsLang *l = HudFr_Active() ? &kCreditsFr : &kCreditsDe;
    castle = l->castle, dungeon = l->dungeon, total = l->total, lang = l->lang;
  } else if (HudEs_Active()) {
    castle = kCastleLinesEs, dungeon = kDungeonLinesEs, total = kTotalEs, lang = 2;
  } else if (HudIt_Active()) {
    castle = kCastleLines, dungeon = kDungeonLines, total = kTotalIt, lang = 0;
  } else {
    *digits = 0x19;
    return 3;
  }
  int w = (int)strlen(LevelWord(lang)), end = 1 + (int)strlen(total);
  for (int i = 0; i < 5; i++)
    end = IntMax(end, 1 + (int)strlen(castle[i]));
  for (int i = 0; i < 8; i++)
    end = IntMax(end, w + 2 + (int)strlen(dungeon[i]));
  int width = end + 1 + 3, left = width < 32 ? (32 - width) / 2 : 0;
  *digits = left + end + 1;
  return left;
}

const uint8 *ScreensIt_CreditsRow(int row) {
  static uint8 buf[64];
  if (HudFr_Active() || HudDe_Active())
    return CreditsRowLang(row, HudFr_Active() ? &kCreditsFr : &kCreditsDe);
  if (HudEs_Active())
    return CreditsRowEs(row);
  if (!HudIt_Active())
    return NULL;
  uint8 *p = buf + 2;
  int col, digits, left = HistoryLeft(&digits);
  const char *kHistory = CreditsHeading();
  if (row == 322 || row == 323) {
    col = (33 - (int)strlen(kHistory)) / 2;
    p = PutCreditsText(p, kHistory, row == 322 ? kFontBigTop : kFontBigBottom);
  } else if (row == 326) {
    // LUOGO a sinistra, VITE sopra le cifre
    col = left;
    p = PutCreditsText(p, "LUOGO", kFontRed);
    while (p - (buf + 2) < digits - 1 - col)
      *p++ = 159;
    p = PutCreditsText(p, "VITE", kFontRed);
  } else if (row >= 329 && row <= 345 && (row - 329) % 4 == 0) {
    int i = (row - 329) / 4;
    col = left + 1;
    p = PutCreditsText(p, kCastleLines[i], i & 1 ? kFontGreen : kFontYellow);
  } else if (row >= 349 && row <= 378 && ((row - 349) % 4 == 0 || (row - 349) % 4 == 1)) {
    p = PutDungeonLine(p, row - 349, left, 0, kDungeonLines, PutCreditsText, &col);
  } else if (row == 392 || row == 393) {
    col = left + 1;
    p = PutCreditsText(p, kTotalIt, row == 392 ? kFontBigTop : kFontBigBottom);
  } else {
    return NULL;
  }
  int len = (int)(p - (buf + 2));
  buf[0] = col;
  buf[1] = len * 2 - 1;
  return buf;
}

// ---------------------------------------------------------------------------
// The credits after the Palace of the Four Swords: as on the GBA, not the
// staff but the quest log, the counters of the game file (hd_stats.c): each
// item in a box with its name and its number, then the saves, the fairies, the
// rupees, the enemies and the play time, which stays on the screen with "Fine".
// Names, rows and columns of the GBA version in each language. The icons are the
// ones of our item menu, with their colours: their tiles go where the font of
// the credits leaves room, the palettes of the menu in those of the staff.
// The Gold Medicine, which the GBA does not have, comes after the other ones,
// only if it was used: without it the log is the one of the GBA
typedef struct QuestLogLang {
  uint8 title_col, head_col, name_col;  // name_col: the lines without a box
  const char *title, *head;
  const char *name[34];
} QuestLogLang;

static const QuestLogLang kQuestLog[5] = {
  { 5, 26, 4, "INFORMAZIONI AVVENTURA", "DATI", {
    "ARCO E FRECCE", "BOOMERANG", "ARPIONE", "BOMBA", "POLVERE MAGICA", "BACCHETTA FUOCO",
    "BACCHETTA GHIACCIO", "FIAMMA", "ETERE", "SISMA", "LANTERNA", "MARTELLO MAGICO", "OCARINA",
    "RETINO FARFALLE", "LIBRO DI MUDORA", "PALA", "BASTONE DI SOMARIA", "BASTONE DI BYRNA",
    "MANTELLO MAGICO", "SPECCHIO MAGICO", "POZIONE VITA", "POZIONE MAGICA", "POZIONE CURATUTTO",
    "POZIONE D'ORO",
    "SUPER BOMBA", "GUANTI FORZA", "CALZARI DI PEGASO", "PINNE DI ZORA", "SPADA",
    "NUMERO SALVATAGGI", "AIUTO DELLE FATE", "RUPIE OTTENUTE", "NEMICI SCONFITTI", "TEMPO DI GIOCO",
  } },
  { 12, 25, 4, "QUEST LOG", "TIMES", {
    "BOW AND ARROWS", "BOOMERANG", "HOOKSHOT", "BOMB", "MAGIC POWDER", "FIRE ROD", "ICE ROD",
    "BOMBOS", "ETHER", "QUAKE", "LAMP", "MAGIC HAMMER", "FLUTE", "BUG-CATCHING NET",
    "BOOK OF MUDORA", "SHOVEL", "CANE OF SOMARIA", "CANE OF BYRNA", "MAGIC CAPE", "MAGIC MIRROR",
    "LIFE MEDICINE", "MAGIC MEDICINE", "CURE-ALL MEDICINE", "GOLD MEDICINE", "SUPER BOMB", "GLOVE", "PEGASUS SHOES",
    "ZORA'S FLIPPERS", "SWORD", "TIMES SAVED", "FAIRIES USED", "RUPEES FOUND", "ENEMIES SLAIN",
    "PLAY TIME",
  } },
  { 11, 19, 2, "LA AVENTURA", "TUS N\xdaMEROS", {
    "ARCO Y FLECHAS", "BUMER\xc1N", "GANCHO", "BOMBA", "POLVOS M\xc1GICOS", "CETRO DE FUEGO",
    "CETRO DE HIELO", "LLAMARADA", "HELADA", "TEMBLOR", "LINTERNA", "MARTILLO M\xc1GICO", "OCARINA",
    "RED", "LIBRO DE MUDORA", "PALA", "VARA DE SOMARIA", "VARA DE BYRNA", "CAPA M\xc1GICA",
    "ESPEJO M\xc1GICO", "POCI\xd3N ROJA", "POCI\xd3N VERDE", "POCI\xd3N AZUL", "POCI\xd3N DORADA", "SUPERBOMBA",
    "GUANTE DE FUERZA", "ZAPATOS PEGASO", "ALETAS DE ZORA", "ESPADA", "VECES QUE HAS GUARDADO",
    "HADAS QUE HAS USADO", "RUPIAS ENCONTRADAS", "ENEMIGOS ELIMINADOS", "TIEMPO DE JUEGO",
  } },
  { 12, 22, 2, "TA QUETE", "CHIFFRES", {
    "ARC ET FLECHES", "BOOMERANG", "GRAPPIN", "BOMBE", "POUDRE MAGIQUE", "BAGUETTE DE FEU",
    "BAGUETTE DE GLACE", "FLAMMES", "ETHER", "SECOUSSES", "LANTERNE", "MARTEAU MAGIQUE", "FLUTE",
    "FILET A PAPILLONS", "LIVRE DE MUDORA", "PELLE", "CANNE DE SOMARIA", "CANNE DE BYRNA",
    "CAPE MAGIQUE", "MIROIR MAGIQUE", "POTION ROUGE", "POTION VERTE", "POTION BLEUE", "POTION DOREE", "SUPER BOMBE",
    "GANT", "CHAUSSURES PEGASE", "PALMES DE ZORA", "EXCALIBUR", "SAUVEGARDES EFFECTUEES",
    "FEES UTILISEES", "RUBIS TROUVES", "PERTES ENNEMIES", "TEMPS JOUE",
  } },
  { 11, 22, 2, "SPIELSTATUS", "VERSUCHE", {
    "PFEILE UND BOGEN", "BUMERANG", "ENTERHAKEN", "BOMBEN", "MAGISCHER PUDER", "FEUERSTAB",
    "EISSTAB", "FEUER-MEDAILLON", "LUFT-MEDAILLON", "ERDE-MEDAILLON", "LAMPE", "HAMMER", "FL\xd6TE",
    "SCHMETTERLINGSNETZ", "BUCH MUDORA", "SCHAUFEL", "SOMARIA STAB", "BYRNA STAB",
    "MAGISCHER UMHANG", "ZAUBERSPIEGEL", "LEBENSELIXIER", "ZAUBERELIXIER", "SUPERELIXIER",
    "GOLD-ELIXIER",
    "SUPERBOMBE", "HANDSCHUH", "PEGASUS-STIEFEL", "ZORAS FLOSSEN", "SCHWERT", "GESPEICHERT",
    "HILFE VON FEEN", "GEFUNDENE RUBINE", "BESIEGTE GEGNER", "SPIELZEIT",
  } },
};

enum {
  kLogIcons = 29, kLogRows = 256, kLogDigitsCol = 26, kLogTimeCol = 21,
  kLogTimeRow = 253,  // the play time: its marks, then the two halves
  kLogFirstTile = 0x100, kLogMaxTiles = 0x80,
  // the colon of the play time, in the last two
  kLogColonTop = kLogFirstTile + kLogMaxTiles - 2, kLogColonBottom,
  // the green of the item menu, its palette 7, which here has the letters
  kLogGreen = 4 << 10, kLogWhite = 7 << 10, kLogPrio = 0x2000,
};

// The counter (hd_stats.h) of name k of the log: the gold potion after the blue
enum { kLogGold = kStat_BluePotion + 1 };
static int LogStat(int k) {
  return k <= kStat_BluePotion ? k : k == kLogGold ? kStat_GoldPotion : k - 1;
}

// Map entry e of the item menu as it is in the log: the tile and the palette
// where the log has them
static int LogTile(int t);
static uint16 LogIconEntry(uint16 e) {
  return (e & 0xc000) | kLogPrio | ((e & 0x1c00) == 7 << 10 ? kLogGreen : e & 0x1c00) | LogTile(e & 0x3ff);
}

// Corner, horizontal and vertical side of a box, and the empty tile in it
static const uint16 kLogBox[4] = { 0x0fb, 0x0f9, 0x0fc, 0x0f5 };

// Tile i of all those the log uses, -1 after the last one: the box, then the icons
enum { kLogTileRefs = 4 + kLogIcons * 4 * 4 };
static int LogTileRef(int i) {
  if (i < 4)
    return kLogBox[i];
  const uint16 *icon = Hud_GetStatIcon(LogStat((i - 4) >> 4), (i - 4) >> 2 & 3);
  return icon ? icon[i & 3] & 0x3ff : -1;
}

// Where tile t of the item menu is in VRAM for the log, always in the same
// order: the tiles of the box, then those of the icons as they come
static int LogTile(int t) {
  static uint8 slot[0x180];
  static int n;
  if (!n) {
    for (int i = 0; i < kLogTileRefs; i++) {
      int c = LogTileRef(i);
      if (c >= 0 && !slot[c])
        slot[c] = ++n;
    }
    assert(n + 2 <= kLogMaxTiles);
  }
  return kLogFirstTile + slot[t] - 1;
}

void ScreensIt_QuestLogLoad(void) {
  static const uint8 kPacks[3] = { 0x6a, 0x6b, 0x69 };
  static const uint8 kPals[6] = { 0, 1, 2, 3, 7, 5 };  // of the item menu
  // not where the game unpacks them: the background still waits there for the NMI
  static uint8 chr[0x1000];
  uint16 *vram = &g_zenv.vram[0x7000];
  for (int p = 0; p < 3; p++) {
    Decomp_spr(chr, kPacks[p]);
    for (int i = 0; i < kLogTileRefs; i++) {
      int t = LogTileRef(i);
      if (t >= 0 && t >> 7 == p)
        memcpy(&vram[LogTile(t) * 8], &chr[(t & 0x7f) * 16], 16);
    }
  }
  // the dots of the colon: outline, the inside is colour 2
  static const uint8 kDot[4] = { 0x78, 0x48, 0x48, 0x78 };
  memset(&vram[kLogColonTop * 8], 0, 32);
  for (int i = 0; i < 4; i++) {
    uint16 w = kDot[i] | (~kDot[i] & 0x78) << 8;
    vram[kLogColonTop * 8 + 4 + i] = w;
    vram[kLogColonBottom * 8 + 2 + i] = w;
  }
  for (int i = 0; i < 6; i++)
    for (int j = 1; j < 4; j++)
      main_palette_buffer[i * 4 + j] = aux_palette_buffer[i * 4 + j] = kHudPalData[kPals[i] * 4 + j];
  flag_update_cgram_in_nmi++;
}

static void LogPutText(uint16 *dst, const char *s, int font, bool marks) {
  for (; *s; s++, dst++) {
    uint8 c = marks ? EndingMarkCode(*s, font) : EndingCode(*s, font);
    if (c || !marks)  // 0: no mark, but also the red A
      *dst = ScreensIt_EndingMapEntry(c);
  }
}

static void LogPutDigit(uint16 *dst, int d, bool bottom) {
  *dst = (bottom ? 0x3cf6 : 0x3ce6) + d;
}

bool ScreensIt_QuestLogTimeHalfDrawn(int row) {
  return row == kLogTimeRow + 1;
}

void ScreensIt_QuestLogRow(int row, uint16 *dst) {
  const QuestLogLang *l = &kQuestLog[HudIt_Active() ? 0 : HudEs_Active() ? 2 : HudFr_Active() ? 3 : HudDe_Active() ? 4 : 1];
  for (int i = 0; i < 32; i++)
    dst[i] = kEnding_MapData[159];
  if (row < 2)
    LogPutText(dst + l->title_col, l->title, row ? kFontBigBottom : kFontBigTop, false);
  else if (row == 4 || row == 5)  // row 4: its accent
    LogPutText(dst + l->head_col, l->head, kFontRed, row == 4);
  if (row < 8 || row >= kLogRows)
    return;
  // the line the row belongs to, and which of its rows (0 that of the marks
  // over the letters, 1 and 2 the letters). With the gold potion the last ones
  // are a little closer: the log lasts the same, as long as its song
  static const uint8 kLastRows[2][5] = {
    { 209, 218, 227, 236, kLogTimeRow }, { 214, 222, 230, 238, kLogTimeRow },
  };
  bool gold = HdStats_Get(kStat_GoldPotion) != 0;
  const uint8 *last = kLastRows[gold];
  int k = (row - 8) / 7, y = (row - 8) % 7, col = l->name_col;
  if (!gold && k >= kLogGold)
    k++;  // its name is skipped
  if (k >= kLogIcons) {
    for (k = 0; k < 5 && !(row >= last[k] && row <= last[k] + 2); k++) {}
    if (k == 5)
      return;
    y = row - last[k];
    k += kLogIcons;
  } else if (y > 3) {
    return;
  } else {
    int w = 2;
    while (Hud_GetStatIcon(LogStat(k), w >> 1))
      w += 2;
    uint16 box = kLogGreen | kLogPrio;
    uint16 side = box | LogTile(y == 0 || y == 3 ? kLogBox[0] : kLogBox[2]) | (y == 3 ? 0x8000 : 0);
    dst[2] = side;
    dst[3 + w] = side | 0x4000;
    for (int x = 0; x < w; x++) {
      uint16 e = y == 0 || y == 3 ? box | LogTile(kLogBox[1]) | (y == 3 ? 0x8000 : 0) : 0;
      if (!e)
        e = LogIconEntry(Hud_GetStatIcon(LogStat(k), x >> 1)[(y - 1) * 2 + (x & 1)]);
      dst[3 + x] = e;
    }
    if (y == 3)
      return;
    col = 2 + w + 3;
  }
  bool bottom = y == 2;
  LogPutText(dst + col, l->name[k], bottom ? kFontBigBottom : kFontBigTop, y == 0);
  if (y == 0)
    return;
  if (k < kLogIcons + 4) {
    int v = HdStats_Get(LogStat(k));
    for (int i = 3; i >= 0; i--, v /= 10)
      LogPutDigit(dst + kLogDigitsCol + i, v % 10, bottom);
    return;
  }
  // the play time, hhh:mm:ss
  uint32 t = HdStats_PlaySeconds();
  int part[3] = { t / 3600, t / 60 % 60, t % 60 };
  uint16 *d = dst + kLogTimeCol;
  LogPutDigit(d++, part[0] / 100 % 10, bottom);
  for (int i = 0; i < 3; i++) {
    if (i)
      *d++ = kLogWhite | kLogPrio | (bottom ? kLogColonBottom : kLogColonTop);
    LogPutDigit(d++, part[i] / 10 % 10, bottom);
    LogPutDigit(d++, part[i] % 10, bottom);
  }
}

// ---------------------------------------------------------------------------
// "Fine" (Spanish "Fin") in place of "The End": four 16x16 sprites (tiles
// 0x00-0x07 and 0x10-0x17 of the second sprite table, 64 x 16 pixels). As
// the other captions, the VRAM changes only while the PPU draws.

enum { kEndW = 64, kEndH = 16, kEndSheet = 45 };
// The logo as the sheets have it: "The End", the official French "Fin" and
// German "Ende" (Fnv1a of the pixels)
static const uint32 kEndHashes[3] = { 0x60223b15, 0x06009385, 0x89116765 };

static uint16 g_end_saved[16][16];
static uint8 g_end_moved;  // logo sprites moved right (bit i: OAM entry i)
static uint16 g_end_oam_saved[4], g_end_oam_high;  // their x before the move
// as far as the deaths digits
static int EndShift(void) {
  // Spanish: where the Italian "Fine" is, a margin from the edge (its
  // digits go further right)
  return (HudIt_MenuActive() ? kDigitsColumn - 0x19 : 0) * 8;
}
static uint16 g_end_adr;
static bool g_end_changed;
static void MoveEndLogo(Ppu *ppu, int shift);
// Last column of "Fine" in the logo once moved (the last column of "The
// End", 63, and the move of the deaths digits): every language ends there
enum { kEndRightIt = 63 + (0x1b - 0x19) * 8 };

static int ObjTileAdr(Ppu *ppu, int tile) {
  return (ppu->objTileAdr2 + (tile >> 4) * 256 + (tile & 15) * 16) & 0x7fff;
}

// Pixel (x, y) of a 4bpp 8x8 tile
static int ObjTilePixel(const uint16 *t, int x, int y) {
  int b = 7 - x;
  return (t[y] >> b & 1) | (t[y] >> (b + 8) & 1) << 1 |
         (t[8 + y] >> b & 1) << 2 | (t[8 + y] >> (b + 8) & 1) << 3;
}

// FNV-1a hash of n bytes
static uint32 Fnv1a(const uint8 *p, int n) {
  uint32 h = 2166136261u;
  for (int i = 0; i < n; i++)
    h = (h ^ p[i]) * 16777619u;
  return h;
}

static void ReadEnd(Ppu *ppu, uint8 img[kEndH][kEndW]) {
  for (int y = 0; y < kEndH; y++)
    for (int x = 0; x < kEndW; x++)
      img[y][x] = ObjTilePixel(&ppu->vram[ObjTileAdr(ppu, (y >> 3) * 16 + (x >> 3))], x & 7, y & 7);
}

// The logo of the sheet of the current language (3bpp): the official one in
// French and German, else "The End"
static void ReadEndSheet(uint8 img[kEndH][kEndW]) {
  static uint8 sheet[0x1000];
  Decomp_spr(sheet, kEndSheet);
  for (int y = 0; y < kEndH; y++)
    for (int x = 0; x < kEndW; x++) {
      const uint8 *t = &sheet[((y >> 3) * 16 + (x >> 3)) * 24];
      int r = y & 7, b = 7 - (x & 7);
      img[y][x] = (t[r * 2] >> b & 1) | (t[r * 2 + 1] >> b & 1) << 1 | (t[16 + r] >> b & 1) << 2;
    }
}

static void WriteEnd(Ppu *ppu, uint8 img[kEndH][kEndW]) {
  for (int k = 0; k < 16; k++) {
    uint16 *t = &ppu->vram[ObjTileAdr(ppu, (k >> 3) * 16 + (k & 7))];
    memset(t, 0, 16 * sizeof(uint16));
    for (int r = 0; r < 8; r++)
      for (int c = 0; c < 8; c++) {
        int p = img[(k >> 3) * 8 + r][(k & 7) * 8 + c], b = 7 - c;
        t[r] |= (p & 1) << b | (p >> 1 & 1) << (b + 8);
        t[8 + r] |= (p >> 2 & 1) << b | (p >> 3 & 1) << (b + 8);
      }
  }
}

static void PutRows(uint8 img[kEndH][kEndW], const char *const *rows, int n, int x0, int y0) {
  for (int y = 0; y < n; y++)
    for (int x = 0; rows[y][x]; x++)
      if (rows[y][x] != '.' && x0 + x < kEndW && y0 + y < kEndH)
        img[y0 + y][x0 + x] = rows[y][x] - '0';
}

// "Fine" and the Spanish "Fin" drawn as on the GBA (5 outline, 4 fill,
// 3 shadow: the colours of "The End"). "Fin" is "Fine" without the e, 6
// pixels further right, as there
static const char *const kFineRows[kEndH] = {
    ".....5555",
    "...5544445....55",
    "..544333345..5445..55",
    ".5433555534555435.5445",
    "54355....5344435..5345",
    "535.......54455....55",
    ".5........5435...........55..555........555",
    ".......5555435....55....545.54445......54445",
    "......544444335..5445..54445433445....5445445",
    ".......5554355...5445.543344553445....5455545",
    ".........5435...5445..5355445.5445...5345545",
    "....5...5435....545....5.545..545...5534545",
    "...545..5435...5345.5....545.5345..5333445..5",
    "...534554335..53334545..5445.53345545533455545",
    "....5344435....553345...5335..533445.55334445",
    ".....55555.......555.....55....5555....55555",
};
static const char *const kFinRows[kEndH] = {
    "...........5555",
    ".........5544445....55",
    "........544333345..5445..55",
    ".......5433555534555435.5445",
    "......54355....5344435..5345",
    "......535.......54455....55",
    ".......5........5435...........55..555",
    ".............5555435....55....545.54445",
    "............544444335..5445..54445433445",
    ".............5554355...5445.543344553445",
    "...............5435...5445..5355445.5445",
    "..........5...5435....545....5.545..545",
    ".........545..5435...5345.5....545.5345..5",
    ".........534554335..53334545..5445.53345545",
    "..........5344435....553345...5335..533445",
    "...........55555.......555.....55....5555",
};
enum { kFineRight = 45 };  // last column of "Fine"

static void MakeFine(uint8 src[kEndH][kEndW], uint8 out[kEndH][kEndW]) {
  (void)src;
  memset(out, 0, kEndH * kEndW);
  PutRows(out, HudEs_Active() ? kFinRows : kFineRows, kEndH, 0, 0);
}

// Rightmost column with a pixel, -1 if none
static int EndRight(uint8 img[kEndH][kEndW]) {
  for (int x = kEndW - 1; x >= 0; x--)
    for (int y = 0; y < kEndH; y++)
      if (img[y][x])
        return x;
  return -1;
}

// "Fine" ends where "The End" ends: the game puts the logo so that its last
// letter lines up with the last digit of the deaths counter above. The digits
// are moved right here (kDigitsColumn), the logo with them in ScreensIt_BeforeRender
static void FineAlignRight(uint8 src[kEndH][kEndW], uint8 out[kEndH][kEndW]) {
  int d = EndRight(src) - kFineRight;
  if (d <= 0)
    return;
  for (int y = 0; y < kEndH; y++) {
    memmove(&out[y][d], &out[y][0], kEndW - d);
    memset(&out[y][0], 0, d);
  }
}

// ---------------------------------------------------------------------------
// "Nintendo presenta" al posto di "Nintendo presents" all'inizio del gioco
// (Intro_DisplayLogo: quattro sprite 16x16 della prima tavola, caselle 0x69,
// 0x6b, 0x6d e 0x6e, 56 x 16 pixel). La s finale sta nella casella 0x7e
// (colonne 3-6, righe 3-7): diventa una a nello stesso stile, con il colore
// della s. Si riconosce il logo dall'hash dei pixel, come "The End".

enum { kLogoW = 56, kLogoH = 16, kLogoHash = 0x55f9e398, kLogoLastTile = 0x7e };
static const uint32 kLogoHashDe = 0x69f68279;

static uint16 g_logo_saved[16];
static uint16 g_logo_adr;
static bool g_logo_changed;

static int Obj1TileAdr(Ppu *ppu, int tile) {
  return (ppu->objTileAdr1 + (tile & 0xff) * 16) & 0x7fff;
}

static void LogoToPraesentiert(Ppu *ppu);

static void LogoToPresenta(Ppu *ppu) {
  static const uint8 kLogoX[4] = { 0, 16, 32, 40 };
  static const uint8 kLogoTile[4] = { 0x69, 0x6b, 0x6d, 0x6e };
  static uint8 img[kLogoH][kLogoW];
  memset(img, 0, sizeof(img));
  for (int i = 0; i < 4; i++)
    for (int y = 0; y < 16; y++)
      for (int x = 0; x < 16; x++) {
        int t = kLogoTile[i] + (y >> 3) * 16 + (x >> 3);
        int p = ObjTilePixel(&ppu->vram[Obj1TileAdr(ppu, t)], x & 7, y & 7);
        if (p)
          img[y][kLogoX[i] + x] = p;
      }
  uint32 hash = Fnv1a(&img[0][0], kLogoH * kLogoW);
  // the logo of the German version (its sheet differs from the US one)
  if (hash == kLogoHashDe && HudDe_Active()) {
    LogoToPraesentiert(ppu);
    return;
  }
  if (hash != kLogoHash)
    return;
  int adr = Obj1TileAdr(ppu, kLogoLastTile);
  uint16 *t = &ppu->vram[adr];
  memcpy(g_logo_saved, t, sizeof(g_logo_saved));
  g_logo_adr = adr;
  g_logo_changed = true;
  int color = 0;  // quello della s
  for (int y = 3; y < 8; y++)
    for (int x = 3; x < 7; x++)
      if (ObjTilePixel(t, x, y))
        color = ObjTilePixel(t, x, y);
  static const char *const kA[5] = { "###.", "...#", ".###", "#..#", ".###" };
  for (int y = 0; y < 5; y++)
    for (int x = 0; x < 4; x++) {
      int r = 3 + y, b = 7 - (3 + x), c = kA[y][x] == '#' ? color : 0;
      uint16 m = (uint16)~(1 << b | 1 << (b + 8));
      t[r] = (t[r] & m) | (c & 1) << b | (c >> 1 & 1) << (b + 8);
      t[8 + r] = (t[8 + r] & m) | (c >> 2 & 1) << b | (c >> 3 & 1) << (b + 8);
    }
}

// German: the German version keeps "presents"; "praesentiert" (a umlaut) in its place, in
// the style of its letters (6 rows high, strokes 2 pixels wide), as wide as
// the logo. The bottom half of the logo is tiles 0x79-0x7f (the sprites at
// x 0, 16, 32 and 40 show 7 tiles side by side); the word goes on rows 9-15,
// the dots of the a umlaut and of the i on row 9.
typedef struct LogoGlyph {
  char c;
  const char *rows[7];
} LogoGlyph;

static const LogoGlyph kLogoGlyphs[] = {
  { 'p', { ".....", "####.", "##.##", "##.##", "####.", "##...", "##..." } },
  { 'r', { "...", "##.", "###", "##.", "##.", "##.", "##." } },
  { 'a', { "##.##", ".....", ".###.", "...##", ".####", "##.##", ".####" } },  // a umlaut
  { 's', { "....", ".###", "##..", "###.", "..##", "..##", "###." } },
  { 'e', { ".....", ".###.", "##.##", "##.##", "####.", "##...", ".###." } },
  { 'n', { ".....", "#.##.", "#####", "##.##", "##.##", "##.##", "##.##" } },
  { 't', { "....", ".##.", "####", ".##.", ".##.", ".##.", ".##." } },
  { 'i', { "##", "..", "##", "##", "##", "##", "##" } },
};

static uint16 g_logo_de_saved[7][16];
static bool g_logo_de_changed;

static void LogoPutPixel(Ppu *ppu, int x, int y, int c) {
  uint16 *t = &ppu->vram[Obj1TileAdr(ppu, 0x69 + (y >> 3) * 16 + (x >> 3))];
  int r = y & 7, b = 7 - (x & 7);
  uint16 m = (uint16)~(1 << b | 1 << (b + 8));
  t[r] = (t[r] & m) | (c & 1) << b | (c >> 1 & 1) << (b + 8);
  t[8 + r] = (t[8 + r] & m) | (c >> 2 & 1) << b | (c >> 3 & 1) << (b + 8);
}

static void LogoToPraesentiert(Ppu *ppu) {
  int color = 0;  // that of "presents"
  for (int y = 8; y < kLogoH && !color; y++)
    for (int x = 0; x < kLogoW && !color; x++)
      color = ObjTilePixel(&ppu->vram[Obj1TileAdr(ppu, 0x69 + 16 + (x >> 3))], x & 7, y & 7);
  if (!color)
    return;
  for (int i = 0; i < 7; i++)
    memcpy(g_logo_de_saved[i], &ppu->vram[Obj1TileAdr(ppu, 0x79 + i)], sizeof(g_logo_de_saved[i]));
  g_logo_de_changed = true;
  for (int y = 8; y < kLogoH; y++)
    for (int x = 0; x < kLogoW; x++)
      LogoPutPixel(ppu, x, y, 0);
  int x = 0;
  for (const char *s = "prasentiert"; *s; s++) {
    for (size_t i = 0; i < countof(kLogoGlyphs); i++) {
      if (kLogoGlyphs[i].c != *s)
        continue;
      int w = (int)strlen(kLogoGlyphs[i].rows[0]);
      for (int y = 0; y < 7; y++)
        for (int k = 0; k < w; k++)
          if (kLogoGlyphs[i].rows[y][k] == '#' && x + k < kLogoW)
            LogoPutPixel(ppu, x + k, 9 + y, color);
      x += w + 1;
      break;
    }
  }
}

static void LogoAfterRender(Ppu *ppu) {
  if (g_logo_de_changed)
    for (int i = 0; i < 7; i++)
      memcpy(&ppu->vram[Obj1TileAdr(ppu, 0x79 + i)], g_logo_de_saved[i], sizeof(g_logo_de_saved[i]));
  g_logo_de_changed = false;
}

// ---------------------------------------------------------------------------
// Sottotitolo del titolo (opzione TriforceTitle): "LA TRIFORZA DELLE DEE" in
// italiano e "TRIFORCE OF THE GODS" nelle altre lingue al posto di "A LINK TO
// THE PAST". La scritta
// e' sullo strato BG1: caselle 0x160-0x17f (righe 17 e 18 della mappa a
// 0x1000, colonne 12-27), 128 x 16 pixel. Le lettere che ci sono gia' si
// prendono dalla scritta originale (ogni regione collegata di riempimento
// col suo contorno); R, C e Z sono disegnate qui nello stesso stile
// ('d' contorno, 'x' riempimento, colorato riga per riga come le altre).
// G, D and F come from "THE LEGEND OF" (rows 8 and 9 of the same map,
// columns 11-23, 104 x 16 pixels), drawn in the same font; the C is the top
// half of that G with its serif mirrored at the bottom.
// Le lettere vicine hanno il contorno in comune, fra le parole resta una
// colonna vuota. La scritta nuova e' piu' larga: usa fino a 4 colonne in piu'
// a destra (vuote nella mappa), tutta in caselle libere. Come le altre scritte si
// cambia la VRAM solo mentre la PPU disegna.

enum {
  kSubW = 128, kSubH = 16, kSubHash = 0xc5663a6f, kSubOut = 13,
  kSubMap = 0x1000, kSubRow = 17, kSubCol = 12, kSubTiles = 0x160,
  kSubCols = 26, kSubMaxW = kSubCols * 8, kSubTileCount = kSubCols * 2,
  kLegW = 104, kLegHash = 0x1e260eb1, kLegRow = 8, kLegCol = 11,
};

typedef struct SubGlyph {
  char c;
  const char *rows[kSubH];
} SubGlyph;

static const SubGlyph kSubNewGlyphs[] = {
  { 'R', { "..........", "..........", ".dddddd...", "dxxxxxxd..", ".dxxddxxd.", ".dxxd.dxxd",
           ".dxxd.dxxd", ".dxxd.dxxd", ".dxxddxxd.", ".dxxxxxd..", ".dxxddxxd.", ".dxxd.dxxd",
           ".dxxd.dxxd", "dxxxxddxxd", ".dddd..dd.", ".........." } },
  { 'C', { "..........", ".......d..", "...ddddxd.", "..dxxxxxd.", ".dxxddxxd.", ".dxd..dxd.",
           "dxxd..dxd.", "dxxd...d..", "dxxd......", "dxxd...d..", "dxxd..dxd.", ".dxd..dxd.",
           ".dxxddxxd.", "..dxxxxxd.", "...ddddxd.", ".......d.." } },
  // U for the Spanish TRIFUERZA: the stems of the R, closed at the bottom
  // as the C
  { 'U', { "..........", "..........", ".dddd.ddd.", "dxxxd.dxxd", ".dxxd.dxxd", ".dxxd.dxxd",
           ".dxxd.dxxd", ".dxxd.dxxd", ".dxxd.dxxd", ".dxxd.dxxd", ".dxxd.dxxd", ".dxxd.dxxd",
           ".dxxddxxd.", "..dxxxxd..", "...dddd...", ".........." } },
  { 'Z', { ".........", ".d.......", "dxdddddd.", "dxxxxxxxd", "dxdddxxd.", ".d.dxxd..",
           "..dxxd...", "..dxxd...", ".dxxd....", ".dxxd....", "dxxd...d.", "dxxd..dxd",
           "dxxdddxxd", "dxxxxxxxd", ".ddddddd.", "........." } },
  // X for the French DIEUX: two strokes as those of the U, crossing
  { 'X', { "..........", "..........", ".dddd.ddd.", "dxxxd.dxxd", ".dxxd.dxxd", ".dxxddxxd.",
           "..dxxxxd..", "..dxxxxd..", "...dxxd...", "..dxxxxd..", "..dxxxxd..", ".dxxddxxd.",
           ".dxxd.dxxd", "dxxxd.dxxd", ".ddd..ddd.", ".........." } },
};

// Lettere della scritta originale: indice della regione (in ordine da
// sinistra) in "A LINK TO THE PAST"
static const char kSubOldLetters[] = "ALINKTOTHEPAST";
// The same for "THE LEGEND OF": the fills of E and N touch, one region ('-')
static const char kLegLetters[] = "THELEG-DOF";

typedef struct SubSource {
  int w;
  const char *letters;
  uint8 src[kSubH][kSubW];
  int8 lab[kSubH][kSubW];
} SubSource;

static SubSource g_sub_old = { kSubW, kSubOldLetters }, g_sub_leg = { kLegW, kLegLetters };
static uint8 g_sub_out[kSubH][kSubMaxW];
static uint8 g_sub_rowc[kSubH];
static uint16 g_sub_saved_tiles[kSubTileCount][16];
static uint16 g_sub_saved_map[2][kSubCols];
static uint16 g_sub_tiles[kSubTileCount];
// Columns used and the first one: 20 from column 12 (4 more on the right,
// empty in the map); a longer text (the Spanish one) also starts further
// left, into the empty columns there (not under the sword, columns 7-10;
// so the Spanish one has no article, as the English one)
static int g_sub_ncols, g_sub_col0;
static bool g_sub_changed;

static uint16 *SubTile(Ppu *ppu, int t) {
  return &ppu->vram[(ppu->bgLayer[0].tileAdr + t * 16) & 0x7fff];
}

static uint16 *SubMapEntry(Ppu *ppu, int row, int col) {
  return &ppu->vram[kSubMap + row * 32 + col];
}

// Regioni di riempimento collegate (anche in diagonale), numerate da sinistra
static int SubLabel(SubSource *s) {
  static int16 stack[kSubW * kSubH][2];
  memset(s->lab, -1, sizeof(s->lab));
  int n = 0;
  for (int x = 0; x < s->w; x++)
    for (int y = 0; y < kSubH; y++) {
      int p = s->src[y][x];
      if (!p || p == kSubOut || s->lab[y][x] >= 0)
        continue;
      if (n >= 127)
        return n;
      int sp = 0;
      stack[sp][0] = x, stack[sp][1] = y, sp++;
      s->lab[y][x] = n;
      while (sp) {
        sp--;
        int a = stack[sp][0], b = stack[sp][1];
        for (int dy = -1; dy <= 1; dy++)
          for (int dx = -1; dx <= 1; dx++) {
            int c = a + dx, d = b + dy;
            if (c < 0 || d < 0 || c >= s->w || d >= kSubH)
              continue;
            int q = s->src[d][c];
            if (!q || q == kSubOut || s->lab[d][c] >= 0)
              continue;
            s->lab[d][c] = n;
            stack[sp][0] = c, stack[sp][1] = d, sp++;
          }
      }
      n++;
    }
  return n;
}

// Mette la lettera c a partire dalla colonna x (il riempimento vince sul
// contorno, il contorno sul vuoto). Ritorna la larghezza o 0
static int SubPutGlyph(char c, int x) {
  if ((uint8)c == 0xd6) {
    // German O umlaut: the O with two dots in the rows above it (fill with
    // the outline around, the top outline of the O under them)
    int w = SubPutGlyph('O', x), top = kSubH;
    for (int y = kSubH - 1; y >= 0; y--)
      for (int k = 0; k < w && x + k < kSubMaxW; k++)
        if (g_sub_out[y][x + k])
          top = y;
    if (!w || top < 2)
      return w;
    for (int d = 0; d < 2; d++) {
      int x0 = x + w / 2 + (d ? 1 : -3);  // a dot two pixels wide
      for (int k = -1; k <= 2; k++) {
        int cx = x0 + k;
        if (cx < 0 || cx >= kSubMaxW)
          continue;
        if (k >= 0 && k <= 1) {
          g_sub_out[top - 2][cx] = kSubOut;
          g_sub_out[top - 1][cx] = g_sub_rowc[top - 1];
        } else if (!g_sub_out[top - 1][cx]) {
          g_sub_out[top - 1][cx] = kSubOut;
        }
      }
    }
    return w;
  }
  for (size_t i = 0; i < countof(kSubNewGlyphs); i++) {
    if (kSubNewGlyphs[i].c != c)
      continue;
    int w = (int)strlen(kSubNewGlyphs[i].rows[0]);
    for (int y = 0; y < kSubH; y++)
      for (int k = 0; k < w && x + k < kSubMaxW; k++) {
        char m = kSubNewGlyphs[i].rows[y][k];
        uint8 *o = &g_sub_out[y][x + k];
        if (m == 'x')
          *o = g_sub_rowc[y];
        else if (m == 'd' && !*o)
          *o = kSubOut;
      }
    return w;
  }
  SubSource *s = &g_sub_old;
  const char *f = strchr(s->letters, c);
  if (!f) {
    s = &g_sub_leg;
    f = strchr(s->letters, c);
  }
  if (!f)
    return 0;
  int lab = (int)(f - s->letters), x0 = kSubW, x1 = -1;
  // pixel della lettera: il suo riempimento e il contorno che lo tocca
  static uint8 mask[kSubH][kSubW];
  memset(mask, 0, sizeof(mask));
  for (int y = 0; y < kSubH; y++)
    for (int k = 0; k < s->w; k++) {
      uint8 m = 0;
      if (s->lab[y][k] == lab) {
        m = 2;
      } else if (s->src[y][k] == kSubOut) {
        for (int dy = -1; dy <= 1 && !m; dy++)
          for (int dx = -1; dx <= 1; dx++) {
            int a = k + dx, b = y + dy;
            if (a >= 0 && b >= 0 && a < s->w && b < kSubH && s->lab[b][a] == lab) {
              m = 1;
              break;
            }
          }
      }
      mask[y][k] = m;
      if (m) {
        if (k < x0) x0 = k;
        if (k > x1) x1 = k;
      }
    }
  if (x1 < 0)
    return 0;
  for (int y = 0; y < kSubH; y++)
    for (int k = x0; k <= x1 && x + k - x0 < kSubMaxW; k++) {
      uint8 *o = &g_sub_out[y][x + k - x0];
      if (mask[y][k] == 2)
        *o = g_sub_rowc[y];
      else if (mask[y][k] == 1 && !*o)
        *o = kSubOut;
    }
  return x1 - x0 + 1;
}

static void SubWriteTile(uint16 *t, int col, int half) {
  memset(t, 0, 16 * sizeof(uint16));
  for (int r = 0; r < 8; r++)
    for (int c = 0; c < 8; c++) {
      int p = g_sub_out[half * 8 + r][col * 8 + c], b = 7 - c;
      t[r] |= (p & 1) << b | (p >> 1 & 1) << (b + 8);
      t[8 + r] |= (p >> 2 & 1) << b | (p >> 3 & 1) << (b + 8);
    }
}

static void SubtitleBeforeRender(Ppu *ppu) {
  // niente controllo del modulo: la dissolvenza del titolo verso il racconto
  // e' gia' nel modulo 0x14 (Attract_Fade) e li' tornava "A LINK TO THE PAST";
  // la mappa e le caselle controllate qui sotto bastano a riconoscere la scritta
  if (!g_config.triforce_title || ppu->bgLayer[0].tilemapAdr != kSubMap)
    return;
  for (int i = 0; i < 16; i++)
    if (*SubMapEntry(ppu, kSubRow, kSubCol + i) != (0x1c00 | (kSubTiles + i)) ||
        *SubMapEntry(ppu, kSubRow + 1, kSubCol + i) != (0x1c00 | (kSubTiles + 16 + i)))
      return;
  for (int y = 0; y < kSubH; y++)
    for (int x = 0; x < kSubW; x++)
      g_sub_old.src[y][x] = (uint8)ObjTilePixel(SubTile(ppu, kSubTiles + (y >> 3) * 16 + (x >> 3)), x & 7, y & 7);
  if (Fnv1a(&g_sub_old.src[0][0], kSubH * kSubW) != kSubHash || SubLabel(&g_sub_old) != (int)strlen(kSubOldLetters))
    return;
  // "THE LEGEND OF", read through its map entries (no flips)
  uint8 leg[kSubH][kLegW];
  for (int y = 0; y < kSubH; y++)
    for (int x = 0; x < kLegW; x++) {
      uint16 e = *SubMapEntry(ppu, kLegRow + (y >> 3), kLegCol + (x >> 3));
      leg[y][x] = (e & 0xc000) ? 0 : (uint8)ObjTilePixel(SubTile(ppu, e & 0x3ff), x & 7, y & 7);
    }
  if (Fnv1a(&leg[0][0], kSubH * kLegW) != kLegHash)
    return;
  for (int y = 0; y < kSubH; y++)
    memcpy(g_sub_leg.src[y], leg[y], kLegW);
  if (SubLabel(&g_sub_leg) != (int)strlen(kLegLetters))
    return;
  // colore del riempimento di ogni riga (il piu' usato)
  for (int y = 0; y < kSubH; y++) {
    int cnt[16] = { 0 }, best = 9;
    for (int x = 0; x < kSubW; x++)
      if (g_sub_old.src[y][x] && g_sub_old.src[y][x] != kSubOut)
        cnt[g_sub_old.src[y][x]]++;
    for (int c = 1; c < 16; c++)
      if (cnt[c] > cnt[best])
        best = c;
    g_sub_rowc[y] = (uint8)best;
  }
  const char *text = HudIt_Active() ? "LA TRIFORZA DELLE DEE" :
                     HudEs_Active() ? "TRIFUERZA DE LOS DIOSES" :
                     HudFr_Active() ? "LA TRIFORCE DES DIEUX" :
                     // German: no article, as the Spanish one (with it the
                     // text would go under the sword)
                     HudDe_Active() ? "TRIFORCE DER G\xd6TTER" : "TRIFORCE OF THE GODS";
  memset(g_sub_out, 0, sizeof(g_sub_out));
  int x = 0, width = 0;
  for (const char *s = text; *s; s++) {
    if (*s == ' ') {
      x += 2;
      continue;
    }
    int w = SubPutGlyph(*s, x);
    if (!w)
      return;
    width = x + w;
    x += w - 1;
  }
  if (width > kSubMaxW)
    return;
  g_sub_ncols = IntMax(20, (width + 7) / 8);
  g_sub_col0 = kSubCol - (g_sub_ncols - 20);
  // Le caselle originali non si toccano ("THE LEGEND OF" usa le stesse del
  // "THE" della scritta): la scritta nuova va tutta in caselle libere, non
  // usate dalle mappe di BG1 e BG2 e fuori dalle tavole degli sprite e dalle
  // mappe e caselle degli altri strati; nella mappa cambiano solo le righe
  // 17 e 18
  static uint8 used[0x400 / 8];
  memset(used, 0, sizeof(used));
  for (int a = 0; a < 0x2000; a++) {
    int t = ppu->vram[a] & 0x3ff;
    used[t >> 3] |= 1 << (t & 7);
  }
  int ne = 0;
  for (int t = 0x3ff; t >= 0 && ne < g_sub_ncols * 2; t--) {
    int adr = (ppu->bgLayer[0].tileAdr + t * 16) & 0x7fff;
    bool bad = (used[t >> 3] >> (t & 7) & 1) ||
        ((adr - ppu->objTileAdr1) & 0x7fff) < 0x1000 || ((adr - ppu->objTileAdr2) & 0x7fff) < 0x1000 ||
        ((adr - ppu->bgLayer[2].tileAdr) & 0x7fff) < 0x2000;
    for (int i = 0; i < 4 && !bad; i++)
      bad = ((adr - ppu->bgLayer[i].tilemapAdr) & 0x7fff) < 0x1000;
    if (!bad)
      g_sub_tiles[ne++] = (uint16)t;
  }
  if (ne < g_sub_ncols * 2)
    return;
  for (int i = 0; i < g_sub_ncols * 2; i++)
    memcpy(g_sub_saved_tiles[i], SubTile(ppu, g_sub_tiles[i]), 16 * sizeof(uint16));
  for (int r = 0; r < 2; r++)
    for (int c = 0; c < g_sub_ncols; c++)
      g_sub_saved_map[r][c] = *SubMapEntry(ppu, kSubRow + r, g_sub_col0 + c);
  for (int col = 0; col < g_sub_ncols; col++)
    for (int half = 0; half < 2; half++) {
      uint16 t = g_sub_tiles[col * 2 + half];
      SubWriteTile(SubTile(ppu, t), col, half);
      *SubMapEntry(ppu, kSubRow + half, g_sub_col0 + col) = 0x1c00 | t;
    }
  g_sub_changed = true;
}

static void SubtitleAfterRender(Ppu *ppu) {
  if (!g_sub_changed)
    return;
  g_sub_changed = false;
  for (int i = 0; i < g_sub_ncols * 2; i++)
    memcpy(SubTile(ppu, g_sub_tiles[i]), g_sub_saved_tiles[i], 16 * sizeof(uint16));
  for (int r = 0; r < 2; r++)
    for (int c = 0; c < g_sub_ncols; c++)
      *SubMapEntry(ppu, kSubRow + r, g_sub_col0 + c) = g_sub_saved_map[r][c];
}

// ---------------------------------------------------------------------------
// "TM" instead of "(R)" next to the A of ZELDA on the title, as on the title
// of the versions sold outside the United States: the European ones (TCRF:
// "The European title screen replaced the (R) with a TM") and the French
// Canadian one (graphics sheet 23 tile 48, the one tile of the
// sheet that differs from the US version). For the languages of those
// versions (English EU, French EU, German, French CA) and Italian; the
// others, with no version of their own, keep the (R) of the US version.
// The (R) is tile 0xf0 of
// BG1, used once in the map at 0x1000 (row 10, column 24); its pixels are
// changed only while the PPU draws, as the subtitle's

enum { kTmMap = 0x1000, kTmRow = 10, kTmCol = 24, kTmTile = 0xf0, kTmEntry = 0x1c00 | kTmTile };

// '#' colour 9 (the 3bpp colour 1 of the sheet, as the game puts it in VRAM)
static const char *const kTmReg[8] = {
  "..####..", ".#....#.", "#.###..#", "#.#..#.#", "#.###..#", "#.#..#.#", ".#....#.", "..####..",
};
static const char *const kTmMark[8] = {
  "#####...", "..#.....", "..#.....", "..#.....", "...#...#", "...##.##", "...#.#.#", "...#...#",
};

static uint16 g_tm_saved[16];
static int g_tm_adr = -1;

static bool TitleUsesTm(void) {
  // Spanish too: Spain had the European version
  static const char *const kTmLanguages[] = { "it", "en", "fr", "de", "fr-c", "es" };
  const char *l = g_config.language;
  for (size_t i = 0; l && i < countof(kTmLanguages); i++)
    if (StringEqualsNoCase(l, kTmLanguages[i]))
      return true;
  return false;
}

// The 4bpp tile with colour 9 where rows has '#'
static void TmMakeTile(uint16 t[16], const char *const rows[8]) {
  memset(t, 0, 16 * sizeof(uint16));
  for (int r = 0; r < 8; r++)
    for (int c = 0; c < 8; c++)
      if (rows[r][c] == '#') {
        int b = 7 - c;
        t[r] |= 1 << b;           // colour bit 0
        t[8 + r] |= 1 << (b + 8);  // colour bit 3
      }
}

static void TrademarkBeforeRender(Ppu *ppu) {
  g_tm_adr = -1;
  if (!TitleUsesTm() || ppu->bgLayer[0].tilemapAdr != kTmMap ||
      ppu->vram[kTmMap + kTmRow * 32 + kTmCol] != kTmEntry)
    return;
  int adr = (ppu->bgLayer[0].tileAdr + kTmTile * 16) & 0x7fff;
  uint16 reg[16], mark[16];
  TmMakeTile(reg, kTmReg);
  if (adr + 16 > 0x8000 || memcmp(&ppu->vram[adr], reg, sizeof(reg)))
    return;
  TmMakeTile(mark, kTmMark);
  memcpy(g_tm_saved, &ppu->vram[adr], sizeof(g_tm_saved));
  memcpy(&ppu->vram[adr], mark, sizeof(mark));
  g_tm_adr = adr;
}

static void TrademarkAfterRender(Ppu *ppu) {
  if (g_tm_adr >= 0)
    memcpy(&ppu->vram[g_tm_adr], g_tm_saved, sizeof(g_tm_saved));
  g_tm_adr = -1;
}

// ---------------------------------------------------------------------------
// Wide title screen: the landscape behind the title is made for 256 pixels
// (BG2, 64x64 map at 0: only the first 32 columns are used, the other screen
// is black). On a wide screen it is laid out again with the game's own map
// entries: the mountains and the left part of the lake (columns 0-17) go to
// the left edge, the castle and the right part (columns 18-31) to the right
// edge, and the middle gets more of the plain sky, trees and lake of
// columns 18-19 (the lake rows repeat every 2 columns, an even number of
// columns keeps them in step). The logo, the sword and the copyright line
// stay in the middle. Up to 18:9 (96 pixels a side, 56 of the 64 columns);
// 4:3 is untouched. As the subtitle, the map changes only while the PPU
// draws, and only when the whole first screen is the title's landscape

enum { kWideHash = 0x3864e7f4, kWideSplit = 18 };

static uint16 g_wide_saved[2048];  // the two top screens of the map
static bool g_wide_changed;

static void TitleWideBeforeRender(Ppu *ppu) {
  const BgLayer *bg = &ppu->bgLayer[1];
  int e = (IntMax(ppu->extraLeftCur, ppu->extraRightCur) + 7) >> 3;
  if (e == 0 || 32 + 2 * e > 64 || ppu->mode != 1 || bg->tilemapAdr != 0 ||
      !bg->tilemapWider || bg->hScroll != 0 ||
      Fnv1a((const uint8 *)ppu->vram, 1024 * sizeof(uint16)) != kWideHash)
    return;
  memcpy(g_wide_saved, ppu->vram, sizeof(g_wide_saved));
  for (int d = -e; d < 32 + e; d++) {
    int s = d < kWideSplit - e ? d + e :
            d >= kWideSplit + e ? d - e : kWideSplit + ((d - kWideSplit + e) & 1);
    int c = d & 63;
    for (int r = 0; r < 32; r++)
      ppu->vram[(c >> 5) * 1024 + r * 32 + (c & 31)] = g_wide_saved[r * 32 + s];
  }
  g_wide_changed = true;
}

static void TitleWideAfterRender(Ppu *ppu) {
  if (g_wide_changed)
    memcpy(ppu->vram, g_wide_saved, sizeof(g_wide_saved));
  g_wide_changed = false;
}

// ---------------------------------------------------------------------------
// Wide file select, copy, erase and name screens: their checkered background
// fills only the first screen of BG1 (64x64 map at 0x1000), the one to its
// right is empty and is what the bands show on both sides. While the PPU draws
// it gets the same background, which repeats every two columns, so there are no
// seams; the boxes and the texts stay in the middle. The background has high
// priority: the letters of the name keyboard, which scroll on BG3, stay hidden
// under it in the bands too

enum { kFsWideMap = 0x1000, kFsWideSide = kFsWideMap + 1024 };

static uint16 g_fs_wide_saved[1024];
static bool g_fs_wide_changed;

bool ScreensIt_FileSelectShown(const Ppu *ppu) {
  const BgLayer *bg = &ppu->bgLayer[0];
  const uint16 *map = &ppu->vram[kFsWideMap];
  // 5: a game was chosen, the screen is still there for one frame
  return main_module_index >= 1 && main_module_index <= 5 && ppu->mode == 1 &&
         bg->tilemapAdr == kFsWideMap && bg->tilemapWider &&
         map[0] == kBack[0] && map[1023] == kBack[3];
}

static void FileSelectWideBeforeRender(Ppu *ppu) {
  if ((ppu->extraLeftCur | ppu->extraRightCur) == 0 || !ScreensIt_FileSelectShown(ppu))
    return;
  memcpy(g_fs_wide_saved, &ppu->vram[kFsWideSide], sizeof(g_fs_wide_saved));
  for (int i = 0; i < 1024; i++)
    ppu->vram[kFsWideSide + i] = kBack[(i >> 5 & 1) * 2 + (i & 1)];
  g_fs_wide_changed = true;
}

static void FileSelectWideAfterRender(Ppu *ppu) {
  if (g_fs_wide_changed)
    memcpy(&ppu->vram[kFsWideSide], g_fs_wide_saved, sizeof(g_fs_wide_saved));
  g_fs_wide_changed = false;
}

// ---------------------------------------------------------------------------
// German letters drawn in the tiles that are blank in the font of the US
// version (kDrawnBigTop, kDrawnBigBottom, kDrawnUmlaut), on the file select
// screens and in the ending, while the PPU draws: as the German version draws
// them ('1' outline and '2' fill of the big letters, '3' outline and '2' fill
// of the small ones)
typedef struct DrawnTile {
  uint16 tile;
  const char *rows[8];
} DrawnTile;

static const DrawnTile kDrawnTiles[] = {
  { kDrawnBigTop + 0, { "111111..", "121121..", "111111..", "112211..", "121121..", "121121..", "121121..", "122221.." } },
  { kDrawnBigBottom + 0, { "121121..", "121121..", "121121..", "121121..", "121121..", "111111..", "........", "........" } },
  { kDrawnBigTop + 1, { "111111..", "121121..", "111111..", "112211..", "121121..", "121121..", "121121..", "121121.." } },
  { kDrawnBigBottom + 1, { "121121..", "121121..", "121121..", "112211..", ".1111...", "........", "........", "........" } },
  { kDrawnBigTop + 2, { "111111..", "121121..", "111111..", "121121..", "121121..", "121121..", "121121..", "121121.." } },
  { kDrawnBigBottom + 2, { "121121..", "121121..", "121121..", "121121..", "112211..", ".1111...", "........", "........" } },
  { kDrawnBigTop + 3, { "........", "........", "..1111..", ".112211.", ".121121.", ".121121.", ".121121.", ".121211." } },
  { kDrawnBigBottom + 3, { ".121121.", ".121121.", "1121121.", "1212121.", "1211211.", "111111..", "........", "........" } },
  // the digits 1-8 of the palace captions (kDrawnDigitTop, kDrawnDigitBottom)
  { 0x1d6, { "........", "..111...", ".1121...", "11221...", "11121...", "..121...", "..121...", "..121..." } },
  { 0x1de, { "..121...", "..121...", "..121...", "111211..", "122221..", "111111..", "........", "........" } },
  { 0x1d7, { "........", ".1111...", "112211..", "121121..", "111121..", "..1121..", ".11211..", ".1211..." } },
  { 0x1df, { "1121....", "1211....", "121.....", "121111..", "122221..", "111111..", "........", "........" } },
  { 0x1d8, { "........", ".1111...", "112211..", "121121..", "111121..", "...121..", ".11121..", ".12221.." } },
  { 0x1a5, { ".11121..", "...121..", "111121..", "121121..", "112211..", ".1111...", "........", "........" } },
  { 0x1d9, { "........", "111111..", "121121..", "121121..", "121121..", "121121..", "121121..", "122221.." } },
  { 0x1a6, { "111121..", "...121..", "...121..", "...121..", "...121..", "...111..", "........", "........" } },
  { 0x1da, { "........", "111111..", "122221..", "121111..", "121.....", "121.....", "121111..", "122211.." } },
  { 0x1a7, { "111121..", "...121..", "111121..", "121121..", "112211..", ".1111...", "........", "........" } },
  { 0x1db, { "........", ".1111...", "112211..", "121121..", "121111..", "121.....", "121111..", "122211.." } },
  { 0x1a8, { "121121..", "121121..", "121121..", "121121..", "112211..", ".1111...", "........", "........" } },
  { 0x1dc, { "........", "111111..", "122221..", "111121..", "...121..", "..1121..", "..1211..", "..121..." } },
  { 0x1a9, { ".1121...", ".121....", ".121....", ".121....", ".121....", ".111....", "........", "........" } },
  { 0x1dd, { "........", ".1111...", "112211..", "121121..", "121121..", "121121..", "112211..", "122221.." } },
  { 0x1ba, { "121121..", "121121..", "121121..", "121121..", "112211..", ".1111...", "........", "........" } },
  { kDrawnUmlaut, { "........", "........", "........", "........", "........", ".333333.", ".323323.", ".333333." } },
  // the accented letters of the French and German naming screens (tiles past
  // the font, kNameAccentTop / kNameAccentBottom), as those versions draw them
  { kNameAccentTop + 0, { "........", ".1111...", "112211..", "121121..", "111111..", "122211..", "111121..", ".11221.." } },  // a circumflex
  { kNameAccentBottom + 0, { "112121..", "121121..", "121121..", "121221..", "112121..", ".11111..", "........", "........" } },
  { kNameAccentTop + 1, { "........", ".1111...", "112211..", "121121..", "111111..", "121121..", "121121..", "121121.." } },  // u circumflex
  { kNameAccentBottom + 1, { "121121..", "121121..", "121121..", "121221..", "112121..", ".11111..", "........", "........" } },
  { kNameAccentTop + 2, { "........", ".1111...", "112211..", "121121..", "111111..", ".1221...", ".1121...", "..121..." } },  // i circumflex
  { kNameAccentBottom + 2, { "..121...", "..121...", "..121...", ".11211..", ".12221..", ".11111..", "........", "........" } },
  { kNameAccentTop + 3, { "........", "..111...", ".1121...", ".1211...", ".1111...", "112211..", "121121..", "121121.." } },  // e acute
  { kNameAccentBottom + 3, { "122221..", "121111..", "121111..", "121121..", "112211..", ".1111...", "........", "........" } },
  { kNameAccentTop + 4, { "........", ".111....", ".1211...", ".1121...", ".1111...", "112211..", "121121..", "121121.." } },  // e grave
  { kNameAccentBottom + 4, { "122221..", "121111..", "121111..", "121121..", "112211..", ".1111...", "........", "........" } },
  { kNameAccentTop + 5, { "........", ".1111...", "112211..", "121121..", "111111..", "112211..", "121121..", "121121.." } },  // e circumflex
  { kNameAccentBottom + 5, { "122221..", "121111..", "121111..", "121121..", "112211..", ".1111...", "........", "........" } },
  { kNameAccentTop + 6, { "........", "........", "111111..", "121121..", "111111..", "122211..", "111121..", ".11221.." } },  // a diaeresis
  { kNameAccentBottom + 6, { "112121..", "121121..", "121121..", "121221..", "112121..", ".11111..", "........", "........" } },
  { kNameAccentTop + 7, { "........", "........", "111111..", "121121..", "111111..", "112211..", "121121..", "121121.." } },  // o diaeresis
  { kNameAccentBottom + 7, { "121121..", "121121..", "121121..", "121121..", "112211..", ".1111...", "........", "........" } },
  { kNameAccentTop + 8, { "........", "........", "111111..", "121121..", "111111..", "121121..", "121121..", "121121.." } },  // u diaeresis
  { kNameAccentBottom + 8, { "121121..", "121121..", "121121..", "121221..", "112121..", ".11111..", "........", "........" } },
  { kNameAccentTop + 9, { "........", ".111....", ".1211...", ".1121...", "11111...", "122211..", "111121..", ".11221.." } },  // a grave
  { kNameAccentBottom + 9, { "112121..", "121121..", "121121..", "121221..", "112121..", ".11111..", "........", "........" } },
  { kNameAccentTop + 10, { "........", ".111....", ".1211...", ".1121...", "111111..", "121121..", "121121..", "121121.." } },  // u grave
  { kNameAccentBottom + 10, { "121121..", "121121..", "121121..", "121221..", "112121..", ".11111..", "........", "........" } },
  { kNameAccentTop + 11, { "........", "........", "........", "........", ".1111...", "112211..", "121121..", "121111.." } },  // c cedilla
  { kNameAccentBottom + 11, { "121.....", "121.....", "121111..", "121121..", "112211..", ".1111...", ".1221...", ".1111..." } },
  { kNameAccentTop + 12, { "........", ".1111...", "112211..", "121121..", "111111..", "112211..", "121121..", "121121.." } },  // o circumflex
  { kNameAccentBottom + 12, { "121121..", "121121..", "121121..", "121121..", "112211..", ".1111...", "........", "........" } },
  // the capital I with serifs of the French and German versions, one row
  // higher than there to stand on the line of the letters of this font
  { kNameAccentTop + 13, { "........", "11111...", "12221...", "11211...", ".121....", ".121....", ".121....", ".121...." } },
  { kNameAccentBottom + 13, { ".121....", ".121....", "11211...", "12221...", "11111...", "........", "........", "........" } },
  { kFsSerifITop, { "........", ".11111..", ".12221..", ".11211..", "..121...", "..121...", "..121...", "..121..." } },
  { kFsSerifIBottom, { "..121...", "..121...", ".11211..", ".12221..", ".11111..", "........", "........", "........" } },
  // E acute and U grave of the French words: the mark in the last row of the
  // tile above and the first one of the letter, which loses a row of its stems
  { kFsEAcuteMark, { "........", "........", "........", "........", "........", "........", "........", "....121." } },
  { kFsEAcuteTop, { "...121..", "........", "111111..", "122221..", "121111..", "121.....", "12111...", "12221..." } },
  { kFsUGraveMark, { "........", "........", "........", "........", "........", "........", "........", ".121...." } },
  { kFsUGraveTop, { "..121...", "........", "111111..", "121121..", "121121..", "121121..", "121121..", "121121.." } },
};
enum { kDrawnTileCount = sizeof(kDrawnTiles) / sizeof(kDrawnTiles[0]) };

// The first BG3 tile of the text of the dialogues, past the font
enum { kTextTiles = 0x180 };

static uint16 g_drawn_saved[kDrawnTileCount][8];
static int g_drawn_adr[kDrawnTileCount], g_drawn_n;

static void DrawnTilesBeforeRender(Ppu *ppu) {
  g_drawn_n = 0;
  // the accented letters of the names on the file select screens in every
  // language (a name typed in French or German stays accented there)
  bool de = HudDe_Active(), file_select = main_module_index >= 1 && main_module_index <= 4;
  bool palace = FsEnding_InScenes();
  if (ppu->mode != 1 || !(file_select || palace || (de && main_module_index == 0x1a)))
    return;
  const BgLayer *bg = &ppu->bgLayer[2];
  int words = 1024 << (bg->tilemapWider + bg->tilemapHigher);
  bool used[kDrawnTileCount] = { 0 }, any = false;
  for (int a = 0; a < words; a++) {
    int t = ppu->vram[(bg->tilemapAdr + a) & 0x7fff] & 0x3ff;
    bool name = (t >= kNameAccentTop && t < kNameAccentBottom + kNameAccentCount) ||
                (t >= kFsSerifITop && t <= kFsUGraveMark);
    bool digit = false;
    for (int d = 0; d < 8; d++)
      digit |= t == kDrawnDigitTop[d] || t == kDrawnDigitBottom[d];
    if (digit ? !palace : name ? !file_select : (!de || t < kDrawnBigTop || t > kDrawnBigBottom + 3))
      continue;
    for (int k = 0; k < kDrawnTileCount; k++)
      if (kDrawnTiles[k].tile == t)
        used[k] = any = true;
  }
  if (!any)
    return;
  for (int k = 0; k < kDrawnTileCount; k++) {
    int adr = (bg->tileAdr + kDrawnTiles[k].tile * 8) & 0x7fff;
    if (!used[k] || adr + 8 > 0x8000)
      continue;
    uint16 *v = &ppu->vram[adr];
    int y = 0;
    // Only over a blank tile of the font. The tiles past it hold what the
    // dialogues and the item menu (HudLang_Put) left there: always replaced
    while (y < 8 && !v[y])
      y++;
    if (y < 8 && kDrawnTiles[k].tile < kTextTiles)
      continue;
    memcpy(g_drawn_saved[g_drawn_n], v, sizeof(g_drawn_saved[0]));
    g_drawn_adr[g_drawn_n++] = adr;
    for (y = 0; y < 8; y++) {
      v[y] = 0;
      for (int x = 0; x < 8; x++) {
        int p = kDrawnTiles[k].rows[y][x] == '.' ? 0 : kDrawnTiles[k].rows[y][x] - '0', b = 7 - x;
        v[y] |= (p & 1) << b | (p >> 1 & 1) << (b + 8);
      }
    }
  }
}

static void DrawnTilesAfterRender(Ppu *ppu) {
  while (g_drawn_n > 0) {
    g_drawn_n--;
    memcpy(&ppu->vram[g_drawn_adr[g_drawn_n]], g_drawn_saved[g_drawn_n], sizeof(g_drawn_saved[0]));
  }
}

void ScreensIt_BeforeRender(Ppu *ppu) {
  g_end_changed = false;
  g_logo_changed = false;
  TitleWideBeforeRender(ppu);
  FileSelectWideBeforeRender(ppu);
  EndingMarksBeforeRender(ppu);
  DrawnTilesBeforeRender(ppu);
  SubtitleBeforeRender(ppu);
  TrademarkBeforeRender(ppu);
  // "presenta" in Spanish too, "praesentiert" in German (the French version
  // has its own "presente")
  if ((HudIt_MenuActive() || HudDe_Active()) && main_module_index == 0)
    LogoToPresenta(ppu);
  if (main_module_index != 0x1a)
    return;
  // The logo in VRAM is the one of the language the credits were loaded with:
  // another one after a change of language or with a saved state of then
  static uint8 vram_img[kEndH][kEndW], src[kEndH][kEndW], out[kEndH][kEndW];
  ReadEnd(ppu, vram_img);
  uint32 hash = Fnv1a(&vram_img[0][0], kEndH * kEndW);
  if (hash != kEndHashes[0] && hash != kEndHashes[1] && hash != kEndHashes[2])
    return;
  ReadEndSheet(src);
  for (int k = 0; k < 16; k++)
    memcpy(g_end_saved[k], &ppu->vram[ObjTileAdr(ppu, (k >> 3) * 16 + (k & 7))], 16 * sizeof(uint16));
  g_end_adr = ppu->objTileAdr2;
  g_end_changed = true;
  if (!HudIt_MenuActive()) {
    // English "The End" and the official French "Fin" and German "Ende":
    // their last letter where the last letter of "Fine" is, in every format
    WriteEnd(ppu, src);
    MoveEndLogo(ppu, kEndRightIt - EndRight(src) + ppu->extraRightCur);
    return;
  }
  MakeFine(src, out);
  FineAlignRight(src, out);
  WriteEnd(ppu, out);
  // the four sprites of the logo move right as much as the deaths digits.
  // On a wide screen also as much as the band on the right: the same distance
  // from the right edge as in 4:3 (the texts stay in the middle)
  MoveEndLogo(ppu, EndShift() + ppu->extraRightCur);
}

// The four sprites of the logo (Credits_HangForever: tiles 0x00-0x06 of the
// second table) move right by shift pixels, for this frame
static void MoveEndLogo(Ppu *ppu, int shift) {
  g_end_moved = 0;
  g_end_oam_high = ppu->oam[0x100];
  for (int i = 0; i < 4; i++)
    if ((ppu->oam[i * 2 + 1] & 0x1ff) == 0x100 + i * 2) {
      if (ppu->objXValid) {
        ppu->objX[i] += shift;
      } else {
        g_end_oam_saved[i] = ppu->oam[i * 2];
        int x = ((ppu->oam[i * 2] & 0xff) | (ppu->oam[0x100] >> (i * 2) & 1) << 8) + shift;
        ppu->oam[i * 2] = (ppu->oam[i * 2] & 0xff00) | (uint8)x;
        ppu->oam[0x100] = (ppu->oam[0x100] & ~(1 << (i * 2))) | (x >> 8 & 1) << (i * 2);
      }
      g_end_moved |= 1 << i;
    }
}

void ScreensIt_AfterRender(Ppu *ppu) {
  LogoAfterRender(ppu);
  DrawnTilesAfterRender(ppu);
  EndingMarksAfterRender(ppu);
  TrademarkAfterRender(ppu);
  SubtitleAfterRender(ppu);
  FileSelectWideAfterRender(ppu);
  TitleWideAfterRender(ppu);
  if (g_logo_changed) {
    memcpy(&ppu->vram[g_logo_adr], g_logo_saved, sizeof(g_logo_saved));
    g_logo_changed = false;
  }
  if (g_end_moved && !ppu->objXValid) {
    for (int i = 0; i < 4; i++)
      if (g_end_moved >> i & 1)
        ppu->oam[i * 2] = g_end_oam_saved[i];
    ppu->oam[0x100] = g_end_oam_high;
  }
  g_end_moved = 0;
  if (!g_end_changed || ppu->objTileAdr2 != g_end_adr)
    return;
  for (int k = 0; k < 16; k++)
    memcpy(&ppu->vram[ObjTileAdr(ppu, (k >> 3) * 16 + (k & 7))], g_end_saved[k], 16 * sizeof(uint16));
  g_end_changed = false;
}
