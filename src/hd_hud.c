// HUD moderno (opzione ModernHud).
//
// L'HUD originale e' una piccola mappa di caselle dello strato 3 che il gioco
// carica in memoria video: durante il gioco le caselle che coincidono ancora
// con l'HUD vengono svuotate (quelle che un dialogo ci ha scritto sopra
// restano), e i pezzi vengono ridisegnati qui con la loro grafica originale
// (cuori, rupie, chiavi, cifre, icone degli oggetti) in una nuova disposizione.
// I pixel sono marcati come HUD (alpha 2): lo shader non li tocca.
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "hd_hud.h"
#include "hd_world.h"
#include "hd_fx.h"
#include "hd_view.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "features.h"
#include "config.h"
#include "hud.h"
#include "assets.h"
#include "snes/ppu.h"
#include "player.h"
#include "messaging.h"
#include "util.h"
#include "hud_it.h"
#include "hd_inv.h"
#include "hd_lumber.h"
#include "hd_menu.h"

const uint16 *Hud_GetItemIconTiles(int item);
const uint16 *Hud_GetSwordIconTiles(void);
bool Hud_HaveItem(int item);


enum {
  kAction_None, kAction_Talk, kAction_Read, kAction_Open, kAction_Lift,
  kAction_Grab, kAction_Pull, kAction_Throw, kAction_Dash, kAction_Swim,
};

static bool g_hud_was_active;
static uint8 g_talk_frame = 0xff;  // ultimo frame in cui si poteva parlare

// Distances of the HUD from the edges of the picture (empty pixels before
// its first visible pixel). The classic HUD keeps those of the original in
// 4:3 also when split on a wide screen (magic meter at x 20, last heart 16 px
// from the right edge, top at row 15): the original experience. The modern
// HUD uses 5 px on every side, like the GBA HUD (kGbaHud* in ppu.c).
enum { kClassicEdgeLeft = 20, kClassicEdgeRight = 16 };
enum { kModernEdge = 5 };

static bool ModernHudOn(void) {
  return (HdMenu_Features0() & kFeatures0_ModernHud) != 0;
}

// Moduli di gioco: labirinti (7), esterno (9) e aree speciali (11: Dominio
// di Zora, sotto il ponte, Piedistallo...)
// Durante il gioco e nei dialoghi (non nei menu, sulla mappa o nei titoli)
static bool HudContext(bool *in_dialog) {
  int mod = main_module_index;
  *in_dialog = false;
  // il gioco in vista (HdFx_SceneModule: cerchio, cadute, pozioni, mappe che
  // si scuriscono, vittorie, Salva ed esci...)
  if (HdFx_IsPlayModule(HdFx_SceneModule())) {
    // dialogo (2) e menu di salvataggio aperto con SELECT (11)
    *in_dialog = mod == 14 && (submodule_index == 2 || submodule_index == 11);
    return true;
  }
  // Morte di Link (18) e fata che lo fa rialzare: l'HUD sparisce solo con la
  // scritta GAME OVER e il menu per continuare (7-9)
  if (mod == 18 && (submodule_index < 7 || submodule_index > 9))
    return true;
  return false;
}

// Inventario e menu di salvataggio aperti durante il gioco: l'HUD originale
// scorrerebbe insieme ai riquadri, quindi resta nascosto anche li' (quello
// moderno si vede nel menu di salvataggio e scende con l'inventario)
static bool InGameMenu(void) {
  return main_module_index == 14 && (submodule_index == 1 || submodule_index == 11) &&
         HdFx_IsPlayModule(saved_module_for_menu);
}

// Menu START (inventario, 14/1) aperto durante il gioco
static bool InItemMenu(void) {
  return main_module_index == 14 && submodule_index == 1 && HdFx_IsPlayModule(saved_module_for_menu);
}

// Pixel di cui il menu START e' sceso (0-232, Hud_BringMenuDown e
// Hud_CloseMenu). Nel gioco l'HUD sta nello stesso strato del menu (BG3) e
// scende con lui fino a uscire dallo schermo: l'HUD moderno fa lo stesso, con
// tasti X e L/R o senza (sta tutto sotto la riga 8, a 232 pixel e' fuori)
static int ItemMenuPush(void) {
  int d = -(int16)BG3VOFS_copy2;
  return d > 0 ? d : 0;
}

// Rows a HUD whose top is `top` px from the edge goes down with the START menu
// on a screen `height` rows high: the push of the menu (232 at most), a
// little more when the HUD would still show at the bottom with the menu fully
// down (5 px from the top with extend_y: 5 + 232 < 240). On GBA the menu is a
// screen of its own; here the HUD slides out with it as in the original
enum { kMenuPushMax = 232 };
static int ItemMenuPushHud(int top, int height) {
  int push = ItemMenuPush(), extra = height - kMenuPushMax - top;
  return push + (extra > 0 ? IntMin(push, kMenuPushMax) * extra / kMenuPushMax : 0);
}

// L'HUD originale e' nella mappa di BG3 (caselle uguali a
// hud_tile_indices_buffer, alla riga 2): vale ogni volta che il gioco lo
// mostra (pozioni, cadute, vittorie, menu...), non nelle mappe e nei titoli
static void TileFirstPixel(uint16 entry, int *row, int *col);

static bool ClassicHudInVram(Ppu *ppu) {
  int a = word_7E0219 & 0x7fff, same = 0;
  if (ppu->mode != 1 || a != ((ppu->bgLayer[2].tilemapAdr + 0x40) & 0x7fff) || a + 165 > 0x8000)
    return false;
  for (int i = 0; i < 165; i++)
    same += ppu->vram[a + i] == hud_tile_indices_buffer[i];
  return same >= 150;
}

// The same on a picture `height` rows high: the part of the frame shown in 3:2
// and 16:10 (hd_view.c) is drawn larger than the menu, the HUD in it goes down
// as fast as the menu
static int HudPush(int height) {
  int frame = g_config.extend_y ? 240 : 224;
  return InItemMenu() ? ItemMenuPushHud(kModernEdge, frame) * height / frame : 0;
}

void HdHud_BeforeRender(Ppu *ppu) {
  bool dlg;
  bool active = ModernHudOn() && (HudContext(&dlg) || InGameMenu());
  uint16 *v = &ppu->vram[word_7E0219 & 0x7fff];
  if (active) {
    for (int i = 0; i < 165 && (word_7E0219 & 0x7fff) + i < 0x8000; i++)
      if (hud_tile_indices_buffer[i] != 0x207f && v[i] == hud_tile_indices_buffer[i])
        v[i] = 0x207f;
  } else if (g_hud_was_active && !ModernHudOn()) {
    flag_update_hud_in_nmi = 1;  // opzione appena spenta: il gioco ricarica l'HUD originale
    // the tiles hidden above come back at once: with the game stopped under
    // the Esc menu the reload above would wait until it is closed
    for (int i = 0; i < 165 && (word_7E0219 & 0x7fff) + i < 0x8000; i++)
      if (v[i] == 0x207f)
        v[i] = hud_tile_indices_buffer[i];
  }
  g_hud_was_active = active;
  // HUD classico con lo schermo largo: magia e oggetto a sinistra, il resto a
  // destra (PpuHudSplitSrc); anche quando scende con il menu START
  bool classic = !ModernHudOn() && ClassicHudInVram(ppu);
  ppu->hudSplitExt = classic && ppu->extraLeftRight >= 32 ? ppu->extraLeftRight : 0;
  // same distances from the edges as the original HUD in 4:3
  ppu->hudSplitMargin = kClassicEdgeLeft;
  ppu->hudSplitMarginR = kClassicEdgeRight;
  ppu->hudSplitButtons = (Hud_ItemOnX() ? 1 : 0) | (Hud_ItemOnLR() ? 2 : 0);
  // GBA HUD (PpuHudGbaSrc): on the edges of the whole picture, in any format
  ppu->hudGba = classic && g_config.gba_hud;
  if (ppu->hudGba) {
    ppu->hudSplitExt = ppu->extraLeftRight;
    // counters up to their last tile (with 4 rupee digits they move right)
    int w = 0;
    for (int c = 8; c < 20; c++)
      if ((hud_tile_indices_buffer[c] & 0x3ff) != 0x7f || (hud_tile_indices_buffer[c + 32] & 0x3ff) != 0x7f)
        w = (c - 7) * 8;
    ppu->hudGbaCountersW = w;
  }
  // 4 rupee digits: the original row has the rupee icon one tile right
  // (Hud_Update_Inventory), the PPU centres it on the digits. Read in VRAM,
  // what is drawn (the HUD buffer reaches it one frame later)
  ppu->hudRupeesWide = classic && (v[10] & 0x3ff) == 0xa8;
  ppu->hudGbaDrop = 0;
  // 4:3: riquadri di X/L/R in fila sotto i contatori (PpuHudBoxRowSrc)
  // GBA HUD: the same row in 4:3 and 3:2 (picture narrower than 16:10)
  int height = g_config.extend_y ? 240 : 224;
  bool narrow = (256 + 2 * ppu->extraLeftRight) * 100 < 155 * height;
  if (ppu->hudGba && InItemMenu())
    ppu->hudGbaDrop = ItemMenuPushHud(kModernEdge, height) - ItemMenuPush();
  // 3:2 and 16:10 (hd_view.c): the same on the part of the frame shown
  ppu->bg3OutHud = classic;
  int view_ext = (g_config.view_w - 256) / 2;
  ppu->bg3OutHudExt = ppu->hudGba || view_ext >= 32 ? view_ext : 0;
  ppu->bg3OutHudBoxRow = ppu->hudSplitButtons && view_ext < 32;
  ppu->hudBoxRow = classic && ppu->hudSplitButtons && (ppu->hudGba ? narrow : !ppu->hudSplitExt);
  // zoomed out with the whole frame shown (hd_zoom.c): at its edges, as always
  if (!g_config.view_w)
    ppu->bg3OutHudExt = ppu->hudSplitExt, ppu->bg3OutHudBoxRow = ppu->hudBoxRow;
}

void HdHud_CanTalk(void) {
  if (g_hd_neighbor_tick)
    return;  // un abitante di un'area vicina (hd_world.c)
  g_talk_frame = frame_counter;
}

// ---------------------------------------------------------------------------
// Azione del tasto A, calcolata senza cambiare lo stato del gioco

static int ComputeAction(void) {
  if (!HdFx_IsPlayModule(main_module_index))
    return kAction_None;
  if (link_player_handler_state == kPlayerState_Swimming)
    return link_item_flippers ? kAction_Swim : kAction_None;
  if (link_state_bits & 0x80)
    return kAction_Throw;  // tiene qualcosa sopra la testa
  if (link_grabbing_wall)
    return kAction_Pull;
  if (link_item_in_hand || (link_position_mode & 0x1f) || link_incapacitated_timer)
    return kAction_None;
  if (g_talk_frame == frame_counter || (uint8)(frame_counter - g_talk_frame) == 1)
    return kAction_Talk;
  if (link_need_for_pullforrupees_sprite && !link_direction_facing)
    return kAction_Pull;
  if (link_is_near_moveable_statue)
    return kAction_Grab;
  if (flag_is_sprite_to_pick_up || flag_is_ancilla_to_pick_up)
    return (link_ability_flags & 0x40) ? kAction_Lift : kAction_None;

  // Stessa scelta che fa il gioco alla pressione di A, su una copia della RAM
  static uint8 saved[0x20000];
  memcpy(saved, g_ram, sizeof(saved));
  uint8 action = Link_HandleLiftables();
  memcpy(g_ram, saved, sizeof(saved));
  static const uint8 kAbility[] = { 0xE0, 0x40, 4, 0xE0, 0xE0, 0xE0, 0xE0, 0xE0 };
  if (action > 7 || !(kAbility[action] & link_ability_flags))
    return kAction_None;
  switch (action) {
  case 0: return kAction_Read;   // preghiera davanti alla tavoletta
  case 1: return kAction_Lift;
  case 2: return link_item_boots ? kAction_Dash : kAction_None;
  case 3: return kAction_Grab;
  case 4: return kAction_Read;
  case 5: return kAction_Open;
  }
  return kAction_None;
}

// Azione mostrata: calcolata una volta per frame di gioco, cambia solo dopo
// che la nuova azione e' rimasta uguale per alcuni frame (niente lampeggi
// quando il controllo alterna per un attimo fra due risultati)
static struct {
  uint8 frame;
  int shown, candidate, count;
} g_action = { 0xff, kAction_None, kAction_None, 0 };

static int StableAction(void) {
  int steps = HdFx_GameSteps(&g_action.frame);  // (turbo: several game frames)
  if (!steps)
    return g_action.shown;
  // Solo con Link nel normale controllo: durante transizioni fra schermate,
  // caricamenti e scene la scritta resta quella di prima
  if (submodule_index != 0) {
    g_action.candidate = g_action.shown, g_action.count = 0;
    return g_action.shown;
  }
  int a = ComputeAction();
  if (a == g_action.shown) {
    g_action.candidate = a, g_action.count = 0;
  } else if (a == g_action.candidate) {
    if ((g_action.count += steps) >= 6)
      g_action.shown = a, g_action.count = 0;
  } else {
    g_action.candidate = a, g_action.count = 1;
  }
  return g_action.shown;
}

static const char *ActionLabel(int a) {
  static const char *const kIt[] = { "", "PARLA", "LEGGI", "APRI", "SOLLEVA", "AFFERRA", "TIRA", "LANCIA", "CORRI", "NUOTA" };
  static const char *const kEn[] = { "", "TALK", "READ", "OPEN", "LIFT", "GRAB", "PULL", "THROW", "DASH", "SWIM" };
  static const char *const kEs[] = { "", "HABLAR", "LEER", "ABRIR", "LEVANTAR", "AGARRAR", "TIRAR", "LANZAR", "CORRER", "NADAR" };
  // French and German: the words of the abilities box of the official
  // versions (lift, read, talk, pull, dash, swim), the others in their style
  static const char *const kFr[] = { "", "PARLE", "LIS", "OUVRE", "PORTE", "SAISIS", "TIRE", "LANCE", "COURS", "NAGE" };
  static const char *const kDe[] = { "", "SPRECHEN", "LESEN", "\xd6" "FFNEN", "HEBEN", "GREIFEN", "ZIEHEN", "WERFEN", "LAUFEN", "SCHWIMMEN" };
  return (HudIt_Active() ? kIt : HudEs_Active() ? kEs : HudFr_Active() ? kFr : HudDe_Active() ? kDe : kEn)[a];
}

// ---------------------------------------------------------------------------
// Disegno

typedef struct Canvas {
  uint8 *pixels;
  int pitch, width, height, scale;
  int oy;  // spostamento verticale (HUD che scivola fuori dallo schermo)
} Canvas;

// Luminosita' dello schermo (0-15): l'HUD si scurisce con le dissolvenze del
// gioco (scale, mappa) invece di restare acceso sullo schermo nero
static int g_hud_bri = 15;

static void Px(Canvas *cv, int x, int y, uint32 color) {
  y += cv->oy;
  if ((unsigned)x >= (unsigned)cv->width || (unsigned)y >= (unsigned)cv->height)
    return;
  if (g_hud_bri < 15)
    color = HdFx_DimRgb(color, g_hud_bri);
  int s = cv->scale;
  for (int yy = 0; yy < s; yy++) {
    uint32 *row = (uint32 *)(cv->pixels + (y * s + yy) * cv->pitch);
    for (int xx = 0; xx < s; xx++)
      row[x * s + xx] = (color & 0xffffff) | 0x02000000;  // alpha 2 = HUD
  }
}

// Il giallo delle cifre al massimo come nella versione GBA (anche per i
// numeri piccoli di bombe e frecce nei tasti)
#define kYellowDigitColor HdFx_MaxDigitRgb()

// Una casella 8x8 decodificata nei colori (0 = trasparente). With max_yellow
// the digits at their maximum (0x3490 + digit) get the GBA yellow
static void DecodeTileEx(uint16 entry, uint32 *out, int stride, bool max_yellow) {
  Ppu *ppu = g_zenv.ppu;
  int tile = entry & 0x3ff, pal = entry >> 10 & 7;
  bool hf = entry & 0x4000, vf = entry & 0x8000;
  bool max_digit = max_yellow && pal == 5 && (uint16)(tile - 0x90) < 10;
  uint16 base = ppu->bgLayer[2].tileAdr + tile * 8;
  for (int r = 0; r < 8; r++) {
    uint16 w = ppu->vram[(base + (vf ? 7 - r : r)) & 0x7fff];
    for (int c = 0; c < 8; c++) {
      int bit = hf ? c : 7 - c;
      int v = (w >> bit & 1) | (w >> (8 + bit) & 1) << 1;
      uint32 col = (max_digit && v == 2) ? kYellowDigitColor : HdFx_Bgr15ToRgb(ppu->cgram[pal * 4 + v]);
      out[r * stride + c] = v ? (col | 0xff000000) : 0;
    }
  }
}

static void DecodeTile(uint16 entry, uint32 *out, int stride) {
  DecodeTileEx(entry, out, stride, false);
}

// Una casella 8x8 dello strato 3 (2 bit per pixel) come la disegnerebbe la PPU
static void DrawTile(Canvas *cv, int x, int y, uint16 entry) {
  uint32 img[64];
  DecodeTileEx(entry, img, 8, true);
  for (int i = 0; i < 64; i++)
    if (img[i])
      Px(cv, x + (i & 7), y + (i >> 3), img[i] & 0xffffff);
}

// Icona 16x16 di un oggetto (caselle: su-sx, su-dx, giu'-sx, giu'-dx). Il nero
// e' lo sfondo del riquadro dell'HUD: diventa tutto trasparente, anche quello
// chiuso dentro l'icona (per esempio fra l'arco e la corda o nel vetro della
// lanterna). Attorno a ogni pixel dell'icona, fuori e dentro, si aggiunge un
// contorno nero di 1 pixel che la tiene leggibile: senza, nei buchi piccoli
// (il collo del sacchetto delle bombe) il colore del tasto sembrava una
// macchia dentro l'oggetto. Nei buchi grandi resta il colore del tasto al centro.
static void DrawIcon(Canvas *cv, int x, int y, const uint16 *t) {
  uint32 img[16 * 16];
  DecodeTile(t[0], img, 16);
  DecodeTile(t[1], img + 8, 16);
  DecodeTile(t[2], img + 8 * 16, 16);
  DecodeTile(t[3], img + 8 * 16 + 8, 16);
  for (int i = 0; i < 256; i++) {
    uint32 c = img[i];
    if (((c >> 16 & 0xff) + (c >> 8 & 0xff) + (c & 0xff)) < 40)
      img[i] = 0;
  }
  for (int r = -1; r <= 16; r++)
    for (int c = -1; c <= 16; c++) {
      if (r >= 0 && r < 16 && c >= 0 && c < 16 && img[r * 16 + c])
        continue;
      bool near = false;
      for (int k = 0; k < 4 && !near; k++) {
        int rr = r + (k == 0) - (k == 1), cc = c + (k == 2) - (k == 3);
        near = rr >= 0 && rr < 16 && cc >= 0 && cc < 16 && img[rr * 16 + cc];
      }
      if (near)
        Px(cv, x + c, y + r, 0x101010);
    }
  for (int i = 0; i < 256; i++)
    if (img[i])
      Px(cv, x + i % 16, y + i / 16, img[i]);
}

// Font 3x5 per le scritte e i numeri piccoli (righe dall'alto, 3 bit)
static const uint8 *Glyph(char c) {
  static const uint8 kLetters[26][5] = {
    {2,5,7,5,5}, {6,5,6,5,6}, {3,4,4,4,3}, {6,5,5,5,6}, {7,4,6,4,7}, {7,4,6,4,4},
    {3,4,5,5,3}, {5,5,7,5,5}, {7,2,2,2,7}, {1,1,1,5,2}, {5,5,6,5,5}, {4,4,4,4,7},
    {5,7,7,5,5}, {6,5,5,5,5}, {2,5,5,5,2}, {6,5,6,4,4}, {2,5,5,6,3}, {6,5,6,5,5},
    {3,4,2,1,6}, {7,2,2,2,2}, {5,5,5,5,7}, {5,5,5,5,2}, {5,5,7,7,5}, {5,5,2,5,5},
    {5,5,2,2,2}, {7,1,2,4,7},
  };
  static const uint8 kDigits[10][5] = {
    {7,5,5,5,7}, {2,6,2,2,7}, {6,1,2,4,7}, {6,1,2,1,6}, {5,5,7,1,1},
    {7,4,6,1,6}, {3,4,7,5,7}, {7,1,2,2,2}, {7,5,7,5,7}, {7,5,7,1,6},
  };
  static const uint8 kSlash[5] = { 1, 1, 2, 4, 4 };
  if (c >= 'A' && c <= 'Z') return kLetters[c - 'A'];
  if (c >= '0' && c <= '9') return kDigits[c - '0'];
  if (c == '/') return kSlash;
  return NULL;
}

static int SmallTextWidth(const char *s) {
  int n = (int)strlen(s);
  return n ? n * 4 - 1 : 0;
}

// Testo chiaro con contorno scuro (alto 5 pixel piu' il contorno)
// German capitals with a diaeresis (Latin-1): the capital without it, the
// two dots are drawn one row above it
static char DiaeresisBase(char c, bool *dots) {
  *dots = c == '\xc4' || c == '\xd6' || c == '\xdc';
  return c == '\xc4' ? 'A' : c == '\xd6' ? 'O' : c == '\xdc' ? 'U' : c;
}

static void DrawSmallText(Canvas *cv, int x, int y, const char *s, uint32 color) {
  for (int pass = 0; pass < 2; pass++) {
    int cx = x;
    for (const char *p = s; *p; p++, cx += 4) {
      bool dots;
      const uint8 *g = Glyph(DiaeresisBase(*p, &dots));
      if (!g)
        continue;
      for (int r = dots ? -2 : 0; r < 5; r++)
        for (int c = 0; c < 3; c++) {
          if (r < 0 ? r == -1 || c == 1 : !(g[r] >> (2 - c) & 1))
            continue;
          if (pass == 0) {
            for (int dy = -1; dy <= 1; dy++)
              for (int dx = -1; dx <= 1; dx++)
                Px(cv, cx + c + dx, y + r + dy, 0x101010);
          } else {
            Px(cv, cx + c, y + r, color);
          }
        }
    }
  }
}

// The game's own small digits (refills of arrows, bombs and rupees, sprite
// sheets 1, 92 and 93): a lone digit is 4 pixels wide (1, 4, 5, 8 from the
// ROM, the others drawn alike), the digits of longer numbers 3 wide (0, 1,
// 2, 3, 5 from the ROM, the others the large ones in miniature, the 1 a bar),
// one blank column between them; outline on the 4 sides as in the ROM.
// Every digit in a box of the same width, so the counts do not move.
// Rows from the top, the bit of the leftmost column = 1 << (width - 1).
typedef struct CountGlyph { uint8 w, rows[5]; } CountGlyph;
static const CountGlyph kCountLarge[10] = {
  {4, {15, 9, 9, 9, 15}}, {3, {2, 6, 2, 2, 7}}, {4, {15, 1, 15, 8, 15}},
  {4, {15, 1, 15, 1, 15}}, {4, {10, 10, 15, 2, 2}}, {4, {15, 8, 15, 1, 15}},
  {4, {15, 8, 15, 9, 15}}, {4, {15, 1, 1, 1, 1}}, {4, {15, 9, 15, 9, 15}},
  {4, {15, 9, 15, 1, 15}},
};
static const CountGlyph kCountSmall[10] = {
  {3, {7, 5, 5, 5, 7}}, {1, {1, 1, 1, 1, 1}}, {3, {7, 1, 7, 4, 7}},
  {3, {7, 1, 7, 1, 7}}, {3, {5, 5, 7, 1, 1}}, {3, {7, 4, 7, 1, 7}},
  {3, {7, 4, 7, 5, 7}}, {3, {7, 1, 1, 1, 1}}, {3, {7, 5, 7, 5, 7}},
  {3, {7, 5, 7, 1, 7}},
};
static const CountGlyph kCountSlash = {3, {1, 1, 2, 4, 4}};

int HdHud_CountMask(const char *s, uint8 *mask, int max_w) {
  memset(mask, 0, max_w * kHdCountMaskH);
  int x = 1, n = 0;
  uint8 fill[kHdCountMaskH][64] = {0};
  for (const char *p = s; *p; p++) {
    const CountGlyph *g;
    int cell = 3;
    if (*p >= '0' && *p <= '9') {
      bool lone = !(p > s && p[-1] >= '0' && p[-1] <= '9') && !(p[1] >= '0' && p[1] <= '9');
      g = lone ? &kCountLarge[*p - '0'] : &kCountSmall[*p - '0'];
      cell = lone ? 4 : 3;
    } else if (*p == '/') {
      g = &kCountSlash;
    } else {
      continue;
    }
    if (n++)
      x++;
    x += cell - g->w;  // same box for every digit (the 1 to its right, as in the ROM)
    for (int r = 0; r < 5; r++)
      for (int c = 0; c < g->w; c++)
        if (g->rows[r] >> (g->w - 1 - c) & 1 && x + c < 63)
          fill[r + 1][x + c] = 1;
    x += g->w;
  }
  int w = x + 1 < max_w ? x + 1 : max_w;
  for (int y = 0; y < kHdCountMaskH; y++)
    for (int xx = 0; xx < w; xx++) {
      if (fill[y][xx])
        mask[y * max_w + xx] = 2;
      else if ((xx > 0 && fill[y][xx - 1]) || (xx < 63 && fill[y][xx + 1]) ||
               (y > 0 && fill[y - 1][xx]) || (y < kHdCountMaskH - 1 && fill[y + 1][xx]))
        mask[y * max_w + xx] = 1;
    }
  return w;
}

// A count with its bottom right digit pixel at (right, bottom)
static void DrawCount(Canvas *cv, int right, int bottom, const char *s, uint32 color) {
  uint8 mask[kHdCountMaskH * 32];
  int w = HdHud_CountMask(s, mask, 32);
  int ox = right - (w - 2), oy = bottom - 5;
  for (int y = 0; y < kHdCountMaskH; y++)
    for (int x = 0; x < w; x++)
      if (mask[y * 32 + x])
        Px(cv, ox + x, oy + y, mask[y * 32 + x] == 2 ? color : 0x101010);
}

#include "hd_hud_buttons.h"

// The controller sold where the language of the game was sold: the purple
// one of North America for English (US, also when no language is set: the
// game's own English), French (CA) and Redux (made from the US version); the
// coloured one of the Super Famicom, Europe and Brazil for the others
static bool UsController(void) {
  const char *l = g_config.language;
  return !l || !*l || StringEqualsNoCase(l, "us") || StringEqualsNoCase(l, "fr-c") ||
         StringEqualsNoCase(l, "redux");
}

// (the same values as COLORS and COLORS_US in tasti.js)
uint32 HdHud_ButtonColor(char ch) {
  if (UsController())
    return ch == 'X' || ch == 'Y' ? 0xc4c2f0 : 0x5a44c0;
  return ch == 'A' ? 0xeb1a1d : ch == 'B' ? 0xfece15 : ch == 'X' ? 0x0749b4 : 0x008d45;
}

// Un'immagine ARGB di hd_hud_buttons.h (tasti o dorsali)
static void DrawImage(Canvas *cv, int x, int y, const uint32 *img, int w, int h) {
  for (int r = 0; r < h; r++)
    for (int c = 0; c < w; c++) {
      uint32 v = img[r * w + c];
      if (v >> 24)
        Px(cv, x + c, y + r, v);
    }
}

// Nome del tasto (A, B, X, Y) al centro del tasto, 4x5 come la L e la R dei
// dorsali, in un tono piu' scuro del tasto; gli oggetti lo coprono.
// (bx, by) = angolo del tasto dentro l'immagine disegnata in (x, y)
static void DrawButtonLetter(Canvas *cv, int x, int y, const uint32 *img, int w, int bx, int by, char ch) {
  static const uint8 kGlyph[4][5] = {
    { 0x6, 0x9, 0xf, 0x9, 0x9 },  // A
    { 0xe, 0x9, 0xe, 0x9, 0xe },  // B
    { 0x9, 0x9, 0x6, 0x9, 0x9 },  // X
    { 0x9, 0x9, 0x6, 0x6, 0x6 },  // Y
  };
  const uint8 *g = kGlyph[ch == 'A' ? 0 : ch == 'B' ? 1 : ch == 'X' ? 2 : 3];
  int lx = bx + (HD_BUTTON_SIZE - 4) / 2, ly = by + (HD_BUTTON_SIZE - 5) / 2;
  for (int r = 0; r < 5; r++)
    for (int c = 0; c < 4; c++) {
      uint32 v = img[(ly + r) * w + lx + c];
      if (!(g[r] & 8 >> c) || !(v >> 24))
        continue;
      uint32 dark = ((v >> 16 & 0xff) * 7 / 10) << 16 | ((v >> 8 & 0xff) * 7 / 10) << 8 | (v & 0xff) * 7 / 10;
      Px(cv, x + lx + c, y + ly + r, dark);
    }
}

// Primo pixel visibile (riga e colonna) di una casella: serve ad allineare i
// tasti esattamente al cuore piu' in alto a sinistra
static void TileFirstPixel(uint16 entry, int *row, int *col) {
  uint32 img[64];
  DecodeTile(entry, img, 8);
  *row = 8, *col = 8;
  for (int i = 0; i < 64; i++)
    if (img[i]) {
      if (i / 8 < *row) *row = i / 8;
      if (i % 8 < *col) *col = i % 8;
    }
  if (*row == 8) *row = 0, *col = 0;
}

// "Massimi in giallo nell'HUD": come nell'HUD normale (hud.c), i valori al
// massimo usano la palette gialla
static bool ShowMaxInYellow(int value, int max) {
  return (HdMenu_Features0() & kFeatures0_ShowMaxItemsInYellow) && value == max;
}

// Oggetto dentro un tasto 18x18, con il numero se e' un consumabile; gli
// oggetti di X, L e R solo se Link li ha ancora (come Hud_DrawXLRItems)
static void DrawButtonItem(Canvas *cv, int x, int y, int item) {
  const int S = HD_BUTTON_SIZE;
  if (!item || !Hud_HaveItem(item))
    return;
  DrawIcon(cv, x + 1, y + 1, Hud_GetItemIconTiles(item));
  int count = -1, max = -1;
  if (item == 1 && link_item_bow)
    count = link_num_arrows, max = kMaxArrowsForLevel[link_arrow_upgrades];
  else if (item == kHudItem_Bombs)
    count = link_item_bombs, max = kMaxBombsForLevel[link_bomb_upgrades];
  if (count >= 0) {
    char buf[4];
    int n = count > 99 ? 99 : count;
    buf[0] = '0' + n / 10, buf[1] = '0' + n % 10, buf[2] = 0;
    const char *t = n < 10 ? buf + 1 : buf;
    DrawCount(cv, x + S - 1, y + S - 1, t, ShowMaxInYellow(count, max) ? kYellowDigitColor : 0xf8f8f8);
  }
}

static void DrawNumberTiles(Canvas *cv, int x, int y, int value, int digits, bool yellow) {
  char buf[8];
  int n = 0;
  do {
    buf[n++] = value % 10;
    value /= 10;
  } while (value && n < 7);
  while (n < digits)
    buf[n++] = 0;
  for (int i = n - 1; i >= 0; i--, x += 8)
    DrawTile(cv, x, y, (yellow ? 0x3490 : 0x2490) + buf[i]);
}

// ---------------------------------------------------------------------------
// Contatore del tempo (super bomba posata, gioco della pala) e piano del
// labirinto: nel gioco sono le due caselle a destra nell'HUD originale
// (Hud_SuperBombIndicator, Hud_FloorIndicator), che l'HUD moderno svuota.
// Qui diventano "mm:ss.cc" o "1F"/"B1" in caratteri chiari su una fascia scura
// trasparente con i lati tondi e una piccola Triforza per parte, disegnati da
// zero.

// Cifre 5x7 a tratto doppio (righe dall'alto, 5 bit), poi B e F dei piani
static const uint8 kTimerDigits[10][7] = {
  {0x0e, 0x1b, 0x1b, 0x1b, 0x1b, 0x1b, 0x0e}, {0x06, 0x0e, 0x1e, 0x06, 0x06, 0x06, 0x06},
  {0x0e, 0x1b, 0x03, 0x06, 0x0c, 0x18, 0x1f}, {0x1e, 0x03, 0x03, 0x0e, 0x03, 0x03, 0x1e},
  {0x03, 0x07, 0x0b, 0x13, 0x1f, 0x03, 0x03}, {0x1f, 0x18, 0x1e, 0x03, 0x03, 0x1b, 0x0e},
  {0x0e, 0x18, 0x1e, 0x1b, 0x1b, 0x1b, 0x0e}, {0x1f, 0x03, 0x06, 0x06, 0x0c, 0x0c, 0x0c},
  {0x0e, 0x1b, 0x1b, 0x0e, 0x1b, 0x1b, 0x0e}, {0x0e, 0x1b, 0x1b, 0x0f, 0x03, 0x03, 0x0e},
};
static const uint8 kBandB[7] = { 0x1e, 0x1b, 0x1b, 0x1e, 0x1b, 0x1b, 0x1e };
static const uint8 kBandF[7] = { 0x1f, 0x18, 0x18, 0x1e, 0x18, 0x18, 0x18 };
// piani in italiano come sulla GBA: PT, 1oP, PS1
static const uint8 kBandP[7] = { 0x1e, 0x1b, 0x1b, 0x1e, 0x18, 0x18, 0x18 };
// T larga 6: barra di 2 righe e asta di 2 al centro (con l'asta di 3 sotto una
// riga sola sembrava una I)
static const uint8 kBandT[7] = { 0x3f, 0x3f, 0x0c, 0x0c, 0x0c, 0x0c, 0x0c };
static const uint8 kBandS[7] = { 0x0f, 0x18, 0x18, 0x0e, 0x03, 0x03, 0x1e };
// o in alto (o): 4 colonne
static const uint8 kBandOrd[7] = { 0x6, 0x9, 0x9, 0x6, 0, 0, 0 };
// due punti e punto: 2 colonne
static const uint8 kTimerColon[7] = { 0, 3, 3, 0, 3, 3, 0 };
static const uint8 kTimerDot[7] = { 0, 0, 0, 0, 0, 3, 3 };
// Triforza 7x4 ai due lati
static const uint8 kBandTriforce[4] = { 0x08, 0x1c, 0x22, 0x77 };
enum { kTimerH = 7, kTimerBandH = 13, kBandTriW = 7, kBandTriH = 4 };

// Mescola un colore al pixel che c'e' gia' (a = 0..256)
static void PxBlend(Canvas *cv, int x, int y, uint32 color, int a) {
  int yy = y + cv->oy;
  if ((unsigned)x >= (unsigned)cv->width || (unsigned)yy >= (unsigned)cv->height)
    return;
  uint32 old = ((uint32 *)(cv->pixels + yy * cv->scale * cv->pitch))[x * cv->scale];
  if (g_hud_bri < 15)
    a = a * g_hud_bri / 15;
  int r = ((old >> 16 & 255) * (256 - a) + (color >> 16 & 255) * a) >> 8;
  int g = ((old >> 8 & 255) * (256 - a) + (color >> 8 & 255) * a) >> 8;
  int b = ((old & 255) * (256 - a) + (color & 255) * a) >> 8;
  int bri = g_hud_bri;
  g_hud_bri = 15;  // la luminosita' e' gia' nel peso
  Px(cv, x, y, r << 16 | g << 8 | b);
  g_hud_bri = bri;
}

// Carattere largo 5 (cifre e lettere), 6 (T), 4 (o) o 2 (due punti e punto)
static const uint8 *BandGlyph(char c, int *w) {
  *w = 5;
  if (c >= '0' && c <= '9') return kTimerDigits[c - '0'];
  if (c == 'B') return kBandB;
  if (c == 'F') return kBandF;
  if (c == 'P') return kBandP;
  if (c == 'S') return kBandS;
  *w = 6;
  if (c == 'T') return kBandT;
  *w = 4;
  if (c == 'o') return kBandOrd;
  *w = 2;
  return c == ':' ? kTimerColon : kTimerDot;
}

// Tempo rimasto in fotogrammi: il gioco conta secondi da 62 fotogrammi
// (super_bomb_indicator_unk2) e i fotogrammi del secondo (unk1); finisce
// quando i secondi arrivano a 0. -1 = nessun contatore
static int TimerFrames(void) {
  if (player_is_indoors || sign8(super_bomb_indicator_unk2))
    return -1;
  if (super_bomb_indicator_unk2 == 0)
    return 0;
  return (super_bomb_indicator_unk2 - 1) * 62 + super_bomb_indicator_unk1;
}

// "mm:ss.cc" in tempo vero (60 fotogrammi al secondo): la super bomba
// posata dura ~5,2 s
static void TimerText(int frames, char t[9]) {
  int cs = frames * 100 / 60, mm = cs / 6000;
  if (mm > 99) mm = 99;
  t[0] = '0' + mm / 10, t[1] = '0' + mm % 10, t[2] = ':', t[3] = '0' + cs / 1000 % 6;
  t[4] = '0' + cs / 100 % 10, t[5] = '.', t[6] = '0' + cs / 10 % 10, t[7] = '0' + cs % 10, t[8] = 0;
}

// Piano mostrato dopo un cambio di piano (Hud_FloorIndicator, circa 3 s):
// piano 0 = "1F", -1 = "B1" (in italiano "PT", 1 = "1oP", -1 = "PS1").
// false = niente
static bool FloorText(char t[4]) {
  if (!hud_floor_changed_timer || !player_is_indoors)
    return false;
  int8 f = (int8)dung_cur_floor;
  int n = f >= 0 ? f + 1 : -f;
  if (n > 9)
    return false;
  if (HudIt_Active()) {
    if (f == 0)
      t[0] = 'P', t[1] = 'T', t[2] = 0;
    else if (f > 0)
      t[0] = '0' + f, t[1] = 'o', t[2] = 'P', t[3] = 0;
    else
      t[0] = 'P', t[1] = 'S', t[2] = '0' + n, t[3] = 0;
    return true;
  }
  if (f >= 0)
    t[0] = '0' + n, t[1] = 'F';
  else
    t[0] = 'B', t[1] = '0' + n;
  t[2] = 0;
  return true;
}

// Un punto della fascia: pieno (a < 0) o mescolato al gioco sotto
static void BandPx(Canvas *cv, int x, int y, uint32 col, int a) {
  if (a < 0)
    Px(cv, x, y, col);
  else
    PxBlend(cv, x, y, col, a);
}

// Fascia centrata in cx con il testo t, grandezza h2 in mezzi: 2 = normale
// (contatore), 3 = una volta e mezza (piano: a grandezza 1 al cambio di piano
// quasi non si notava, al doppio era troppo). Ogni pixel dello schermo prende
// il pixel del disegno piu' vicino
static void DrawBand(Canvas *cv, int cx, int y, const char *t, int h2) {
#define BAND_S(n) ((n) * h2 / 2)
  int tw = 0, gw;
  for (int i = 0; t[i]; i++)
    BandGlyph(t[i], &gw), tw += gw + (gw == 5 ? 2 : 1);
  tw--;  // niente spazio dopo l'ultimo carattere
  // margine: Triforza (da 4 a 4 + 7) e uno spazio prima del testo
  int pad = BAND_S(4 + kBandTriW + 2);
  int w = BAND_S(tw) + 2 * pad, h = BAND_S(kTimerBandH), x = cx - w / 2;
  const int sh = 1;  // ombra
  // fascia: lati a semicerchio, interno scuro trasparente, bordo chiaro sottile
  float rad = h * 0.5f;
  for (int yy = 0; yy < h; yy++) {
    float dy = yy + 0.5f - rad;
    int in = (int)(rad - sqrtf(rad * rad - dy * dy) + 0.5f);
    for (int xx = in; xx < w - in; xx++) {
      bool edge = yy == 0 || yy == h - 1 || xx == in || xx == w - 1 - in;
      if (edge)
        BandPx(cv, x + xx, y + yy, 0x9cac98, 110);
      else
        BandPx(cv, x + xx, y + yy, 0x101a14, 170);
    }
  }
  // Triforze ai lati, bianche come i caratteri e con la stessa ombra
  int ty = (h - BAND_S(kBandTriH)) / 2, tx1 = BAND_S(4), tx2 = w - BAND_S(4 + kBandTriW);
  for (int pass = 0; pass < 2; pass++)
    for (int oy = 0; oy < BAND_S(kBandTriH); oy++)
      for (int ox = 0; ox < BAND_S(kBandTriW); ox++) {
        int r = oy * 2 / h2, c = ox * 2 / h2;
        if (!(kBandTriforce[r] >> (kBandTriW - 1 - c) & 1))
          continue;
        int d = pass == 0 ? sh : 0;
        uint32 col = pass == 0 ? 0x000000 : r == 0 ? 0xffffff : 0xeef2e4;
        int al = pass == 0 ? 150 : -1;
        BandPx(cv, x + tx1 + ox + d, y + ty + oy + d, col, al);
        BandPx(cv, x + tx2 + ox + d, y + ty + oy + d, col, al);
      }
  // testo: ombra scura e poi caratteri chiari
  int py = (h - BAND_S(kTimerH)) / 2;
  for (int pass = 0; pass < 2; pass++) {
    int px = pad, adv = 0;
    for (int i = 0; t[i]; i++) {
      const uint8 *g = BandGlyph(t[i], &gw);
      int x0 = BAND_S(adv);
      for (int oy = 0; oy < BAND_S(kTimerH); oy++)
        for (int ox = 0; ox < BAND_S(gw); ox++) {
          int r = oy * 2 / h2, c = ox * 2 / h2;
          if (!(g[r] >> (gw - 1 - c) & 1))
            continue;
          int bx = x + px + x0 + ox, by = y + py + oy;
          if (pass == 0)
            BandPx(cv, bx + sh, by + sh, 0x000000, 150);
          else
            BandPx(cv, bx, by, r <= 1 ? 0xffffff : 0xeef2e4, -1);
        }
      adv += gw + (gw == 5 ? 2 : 1);
    }
  }
#undef BAND_S
}

static void HudDraw(uint8 *pixels, int pitch, int width, int height, int scale);
static void HudAndMap(uint8 *pixels, int pitch, int width, int height, int scale);

// The modern HUD does in every passage what the original one does, which is
// part of the picture (BG3):
// - the game's mosaic on BG3 (Lost Woods passage) breaks it up with the same
//   squares as the PPU (MosaicPhase in ppu.c, HdFx_Mosaic): each pixel of a
//   square takes the HUD pixel of the square's first one, or the picture as
//   it was under the HUD when there the HUD has nothing;
// - the game's windows on BG3 (Ppu.bg3Shown: transition circle, spotlight...)
//   hide it;
// - the soft circle and the prayer ellipse (HdFx_IrisCover) cover it.
// Brightness and forced blank: HudDraw (g_hud_bri).
static uint32 *g_mosaic_under;
static size_t g_mosaic_under_size;

static bool Bg3PartlyHidden(Ppu *ppu) {
  for (int y = 0; y < 240; y++)
    for (int i = 0; i < 8; i++)
      if (ppu->bg3Shown[y][i] != 0xffffffffu)
        return true;
  return false;
}

void HdHud_Draw(uint8 *pixels, int pitch, int width, int height, int scale) {
  Ppu *ppu = g_zenv.ppu;
  int m = ppu->mosaicSize;
  // modern dungeon map: the screen shows the frame kept, not the PPU's
  bool kept = HdInv_MapScreen() && HdInv_MapHasGame();
  bool mosaic = !kept && m > 1 && (ppu->mosaicEnabled & 4);
  bool iris = HdFx_IrisCovering();
  bool win = !kept && ppu->mode != 7 && !ppu->forcedBlank && Bg3PartlyHidden(ppu);
  if ((!ModernHudOn() && !HdInv_MiniMapOn()) || (!mosaic && !iris && !win)) {
    HudAndMap(pixels, pitch, width, height, scale);
    return;
  }
  size_t need = (size_t)width * height;
  if (g_mosaic_under_size < need) {
    uint32 *p = (uint32 *)realloc(g_mosaic_under, need * sizeof(uint32));
    if (!p) {
      HudAndMap(pixels, pitch, width, height, scale);
      return;
    }
    g_mosaic_under = p, g_mosaic_under_size = need;
  }
  for (int y = 0; y < height; y++)
    memcpy(g_mosaic_under + (size_t)y * width, pixels + y * pitch, width * sizeof(uint32));
  HudAndMap(pixels, pitch, width, height, scale);
  int W = width / scale, H = height / scale, ext = (W - 256) / 2;
  if (mosaic) {
  for (int y = 0; y < height; y++) {
    // PPU line y + 1 takes line (y + 1) - (y + 1) % m
    int gy = y / scale, oy = (gy + 1) - (gy + 1) % m - 1;
    oy = (oy < 0 ? 0 : oy) * scale + y % scale;
    uint32 *row = (uint32 *)(pixels + y * pitch);
    const uint32 *orow = (const uint32 *)(pixels + oy * pitch);
    const uint32 *under = g_mosaic_under + (size_t)y * width;
    const uint32 *ounder = g_mosaic_under + (size_t)oy * width;
    for (int x = 0; x < width; x++) {
      int gx = x / scale, ox = gx - ((gx - ext) % m + m) % m;
      ox = (ox < 0 ? 0 : ox) * scale + x % scale;
      if (ox == x && oy == y)
        continue;
      // the first pixel of the square is already final (drawn before)
      row[x] = orow[ox] != ounder[ox] ? orow[ox] : under[x];
    }
  }
  }
  if (!iris && !win)
    return;
  int vx = 0, vy = 0, vw, vh, fw = W, fh = H;
  if (HdView_Active()) {
    HdView_Rect(&vx, &vy, &vw, &vh);
    fw = 256 + ppu->extraLeftRight * 2, fh = g_config.extend_y ? 240 : 224;
    ext = ppu->extraLeftRight;
  }
  for (int y = 0; y < height; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    const uint32 *under = g_mosaic_under + (size_t)y * width;
    int gy = y / scale;
    for (int x = 0; x < width; x++) {
      if (row[x] == under[x])
        continue;  // no HUD here
      int gx = x / scale;
      // GBA view: only the part shown of the frame fw x fh is drawn here
      float k = win && !PpuBg3Shown(ppu, gx + vx - ext, gy + vy) ? 0.0f :
                iris ? HdFx_IrisCover(gx + vx, gy + vy, fw, fh) : 1.0f;
      if (k <= 0)
        row[x] = under[x];
      else if (k < 1)
        row[x] = HdFx_ScaleRgb(row[x], k);
    }
  }
}

// Brightness the HUD and the mini map are drawn with, 0 = not shown. With the
// modern item menu and the modern dungeon map they go as the panel comes and
// are back as soon as it has gone: closing the map that is its state 7 (in 6
// the graphics of the HUD are loaded again), with the game already on the
// screen while the original map still fades the room in (the frame of the PPU
// says nothing of it). After loading a state saved with the map open the game
// does fade in, and they do with it
static int HudBrightness(Ppu *ppu) {
  if (HdInv_Enabled())
    return 0;
  if (HdInv_MapScreen()) {
    if (HdInv_MapHasGame())
      // (the classic HUD, not in the frame kept, comes back with the game:
      // the mini map with it)
      return ModernHudOn() && overworld_map_state >= 7 ? 15 : 0;
    if (overworld_map_state < 8)
      return 0;
  }
  if (!(ppu->screenEnabled[0] & 4) || ppu->mode == 7)
    return 0;  // il gioco stesso non mostra l'HUD (scene, mappa...)
  return ppu->forcedBlank ? 0 : ppu->brightness;
}

static bool g_magic_seen;

static void HudDraw(uint8 *pixels, int pitch, int width, int height, int scale) {
  // A new game starts with no magic: the bar shows from the first magic
  // (a jar or a refill) and then stays, also empty; back to the title or the
  // file select it waits again
  if (main_module_index < 5)
    g_magic_seen = false;
  if (link_magic_power || link_magic_filler)
    g_magic_seen = true;
  bool in_dialog = false, in_menu = InItemMenu();
  if (!ModernHudOn() || (!in_menu && !HudContext(&in_dialog)))
    return;
  g_hud_bri = HudBrightness(g_zenv.ppu);
  if (g_hud_bri == 0)
    return;
  // Come l'HUD originale resta anche nei dialoghi (prima scivolava fuori) e
  // il menu START lo spinge giu' mentre scende
  int push = HudPush(height / scale);
  Canvas cv = { pixels, pitch, width / scale, height / scale, scale, push };
  int W = cv.width, H = cv.height;
  if (push >= H)
    return;

  // --- Cuori (caselle originali 8x8, 10 per riga) ------------------------
  // kModernEdge from every edge, counted
  // from the outermost visible pixels: on the left the frame of the magic bar
  // (2 px left of the hearts), at the top the first heart pixel
  int heart_row, heart_col;
  TileFirstPixel(0x24A0, &heart_row, &heart_col);
  const int x0 = kModernEdge + 2 - heart_col, y0 = kModernEdge - heart_row;
  int hearts = link_health_capacity >> 3;
  int hp = (link_health_current + 3) & ~3;
  // Cuori che si riempiono (fata, pozione, cuore preso): come nell'HUD
  // originale (Hud_AnimateHeartRefill), il cuore appena aggiunto lampeggia
  // con i tile 0x24A3, 0x24A4, 0x24A3 prima di restare pieno; fino al primo
  // lampo mostra ancora com'era prima
  int anim_heart = is_doing_heart_animation ? ((link_health_current & ~7) - 1) >> 3 : -1;
  for (int i = 0; i < hearts; i++) {
    int left = hp - i * 8;
    uint16 t = left >= 8 ? 0x24A0 : left >= 4 ? 0x24A1 : 0x24A2;
    if (i == anim_heart) {
      static const uint16 kAnimHeartPartial[4] = { 0x24A3, 0x24A4, 0x24A3, 0x24A0 };
      int sub = animate_heart_refill_countdown_subpos;
      if (sub)
        t = kAnimHeartPartial[sub - 1];
      else
        t = left - 8 >= 8 ? 0x24A0 : left - 8 >= 4 ? 0x24A1 : 0x24A2;
    }
    DrawTile(&cv, x0 + (i % 10) * 8, y0 + (i / 10) * 8, t);
  }
  int rows = hearts > 10 ? 2 : 1;
  // margine vero dei cuori: primo pixel visibile della casella
  int top = y0 + heart_row, margin = x0 + heart_col;
  int edge = kModernEdge;  // empty pixels right of the buttons
  // the button and R shoulder images end with 1 transparent column
  int bedge = edge - 1, sedge = edge - 1;

  // --- Magia: barra alta 8, larga quanto 10 cuori con la magia potenziata
  // e la meta' con quella normale
  if (g_magic_seen) {
    // il verde comincia e finisce sui bordi dei cuori (10 cuori = 79 px:
    // 8 per cuore, l'ultimo largo 7); il contorno sporge di 2 px per lato
    int iw = link_magic_consumption >= 1 ? 79 : 40;
    int bx = margin - 2, by = y0 + rows * 8 + 4, bw = iw + 4, bh = 8;
    int fill = (link_magic_power * iw + 0x7f) / 0x80;
    if (fill > iw) fill = iw;
    for (int y = 0; y < bh; y++)
      for (int x = 0; x < bw; x++) {
        // angoli appena arrotondati: il pixel dell'angolo resta il gioco
        if ((x == 0 || x == bw - 1) && (y == 0 || y == bh - 1))
          continue;
        uint32 col;
        bool outer = y == 0 || y == bh - 1 || x == 0 || x == bw - 1;
        bool inner = y == 1 || y == bh - 2 || x == 1 || x == bw - 2;
        if (outer)
          col = 0xd8d8d8;
        else if (inner)
          col = 0x585858;
        else if (x - 2 < fill)
          col = y == bh - 3 ? 0x00a800 : 0x00d000;
        else
          col = 0x100c08;
        Px(&cv, bx + x, by + y, col);
      }
  }

  // --- Tasti: il punto piu' alto a filo con i cuori, il piu' a destra con
  // lo stesso margine dei cuori a sinistra
  // I tre tasti Y, A e B, piu' quelli a cui si possono assegnare oggetti: con
  // "Tasto X per gli oggetti" i tasti sono quattro, a rombo con X blu; con
  // "Tasti L e R per gli oggetti" sopra ci sono i dorsali L (sopra Y) e R
  // (sopra A) come su un controller SNES
  const int S = HD_BUTTON_SIZE;
  int yx, yy, ax, ay, bx, by;
  bool show_x = Hud_ItemOnX(), show_lr = Hud_ItemOnLR();
  int gy = top;
  // the items on L and R stick out above the shoulders: the whole interface
  // starts at the top of their icons (drawn 1 px inside the item square),
  // always, so it does not move when an item is given or removed
  int sy = top - HD_SHOULDER_ITEM_Y - 1;
  if (show_lr) {
    int lx = W - bedge - HD_BUTTONS4_W, rx = W - sedge - HD_SHOULDER_W;
    DrawImage(&cv, lx, sy, kHdShoulderL, HD_SHOULDER_W, HD_SHOULDER_H);
    DrawImage(&cv, rx, sy, kHdShoulderR, HD_SHOULDER_W, HD_SHOULDER_H);
    DrawButtonItem(&cv, lx + HD_SHOULDER_L_ITEM_X, sy + HD_SHOULDER_ITEM_Y, hud_cur_item_l);
    DrawButtonItem(&cv, rx + HD_SHOULDER_R_ITEM_X, sy + HD_SHOULDER_ITEM_Y, hud_cur_item_r);
    gy = sy + 1 + HD_SHOULDER_H + 2;
  }
  // buttons of the American controller with English (US) (HdHud_ButtonColor)
  bool us = UsController();
  if (show_x) {
    int gx = W - bedge - HD_BUTTONS4_W;
    const uint32 *img = us ? kHdButtons4Us : kHdButtons4;
    DrawImage(&cv, gx, gy, img, HD_BUTTONS4_W, HD_BUTTONS4_H);
    DrawButtonLetter(&cv, gx, gy, img, HD_BUTTONS4_W, HD_BUTTON4_X_X, HD_BUTTON4_X_Y, 'X');
    DrawButtonLetter(&cv, gx, gy, img, HD_BUTTONS4_W, HD_BUTTON4_Y_X, HD_BUTTON4_Y_Y, 'Y');
    DrawButtonLetter(&cv, gx, gy, img, HD_BUTTONS4_W, HD_BUTTON4_A_X, HD_BUTTON4_A_Y, 'A');
    DrawButtonLetter(&cv, gx, gy, img, HD_BUTTONS4_W, HD_BUTTON4_B_X, HD_BUTTON4_B_Y, 'B');
    yx = gx + HD_BUTTON4_Y_X, yy = gy + HD_BUTTON4_Y_Y;
    ax = gx + HD_BUTTON4_A_X, ay = gy + HD_BUTTON4_A_Y;
    bx = gx + HD_BUTTON4_B_X, by = gy + HD_BUTTON4_B_Y;
    DrawButtonItem(&cv, gx + HD_BUTTON4_X_X, gy + HD_BUTTON4_X_Y, hud_cur_item_x);
  } else {
    int gx = W - bedge - HD_BUTTONS_W;
    const uint32 *img = us ? kHdButtonsUs : kHdButtons;
    DrawImage(&cv, gx, gy, img, HD_BUTTONS_W, HD_BUTTONS_H);
    DrawButtonLetter(&cv, gx, gy, img, HD_BUTTONS_W, HD_BUTTON_Y_X, HD_BUTTON_Y_Y, 'Y');
    DrawButtonLetter(&cv, gx, gy, img, HD_BUTTONS_W, HD_BUTTON_A_X, HD_BUTTON_A_Y, 'A');
    DrawButtonLetter(&cv, gx, gy, img, HD_BUTTONS_W, HD_BUTTON_B_X, HD_BUTTON_B_Y, 'B');
    yx = gx + HD_BUTTON_Y_X, yy = gy + HD_BUTTON_Y_Y;
    ax = gx + HD_BUTTON_A_X, ay = gy + HD_BUTTON_A_Y;
    bx = gx + HD_BUTTON_B_X, by = gy + HD_BUTTON_B_Y;
  }

  // Y: oggetto selezionato
  if (hud_cur_item)
    DrawButtonItem(&cv, yx, yy, hud_cur_item);
  // B: spada
  if (link_sword_type && link_sword_type != 0xff)
    DrawIcon(&cv, bx + 1, by + 1, Hud_GetSwordIconTiles());  // icona del menu, con il livello
  // A: scritta dell'azione dentro il tasto rosso
  if (!in_dialog) {
    const char *label = ActionLabel(StableAction());
    if (*label) {
      // centred on the A button, but never closer to the edge than the buttons
      // (the outline of the text ends 1 px after it)
      int lw = SmallTextWidth(label), lx = IntMin(ax + (S - lw) / 2, W - edge - lw - 1);
      DrawSmallText(&cv, lx, ay + (S - 5) / 2, label, 0xe8e8e8);
    }
  }

  // --- Rupie in basso a sinistra, chiavi del labirinto sopra ---------------
  {
    // kModernEdge from the side and from the bottom
    // (the rupee tile is drawn from its first column to its last row)
    int ry = H - kModernEdge - 8, rx = kModernEdge;
    DrawTile(&cv, rx, ry, 0x3ca8);
    int max_rupees = (HdMenu_Features0() & kFeatures0_CarryMoreRupees) ? 9999 : 999;  // come MaxRupees (hud.c)
    // as many digits as the purse holds (0999 with Carry more rupees)
    DrawNumberTiles(&cv, rx + 10, ry, link_rupees_actual, max_rupees > 999 ? 4 : 3,
                    ShowMaxInYellow(link_rupees_goal, max_rupees));
    if (link_num_keys != 0xff) {
      DrawTile(&cv, rx, ry - 10, 0x2871);
      DrawNumberTiles(&cv, rx + 10, ry - 10, link_num_keys, 1, false);
    }
  }

  // --- Contatore del tempo o piano del labirinto, in alto al centro a filo
  // con i cuori
  char band[9];
  int frames = TimerFrames();
  if (frames >= 0)
    TimerText(frames, band), DrawBand(&cv, W / 2, top, band, 2);
  else if (FloorText(band))
    DrawBand(&cv, W / 2, top, band, 3);
}

// The HUD and the mini map of the modern dungeon map (hd_inv.c): the mini
// map does what the HUD does (classic, GBA or modern): it goes down with the
// START menu, stays in the dialogs, behind their box, and goes with it in the
// passages (HdHud_Draw)
static void MiniMapDraw(uint8 *pixels, int pitch, int width, int height, int scale) {
  bool in_dialog = false;
  if (!HdInv_MiniMapOn() || (!InItemMenu() && !HudContext(&in_dialog)))
    return;
  int bri = HudBrightness(g_zenv.ppu);
  if (!bri)
    return;
  // its white border on the lines of the HUD shown: the modern one has the
  // buttons and the rupees 5 pixels from the right and the bottom, the GBA
  // one 5 pixels from every edge; the classic one has its last heart 16
  // pixels from the right and its top 15 rows down, the same below
  bool five = ModernHudOn() || g_config.gba_hud;
  HdInv_DrawMiniMap(pixels, pitch, width, height, scale, bri,
                    five ? kModernEdge : kClassicEdgeRight, five ? kModernEdge : 15, HudPush(height / scale));
}

static void HudAndMap(uint8 *pixels, int pitch, int width, int height, int scale) {
  HudDraw(pixels, pitch, width, height, scale);
  MiniMapDraw(pixels, pitch, width, height, scale);
}

// ---------------------------------------------------------------------------
// Testo moderno dei dialoghi (opzione ModernText): al posto del riquadro
// originale una fascia scura trasparente come quella del contatore, con
// caratteri chiari e dritti dello stesso stile (hd_text_font.h, disegnati da
// zero con tools/zelda3-script/hud_art/testo.js). Il gioco scrive il messaggio
// come sempre (scorrimento, scelte): qui a ogni fotogramma si ricostruiscono
// dalla RAM le tre righe gia' scritte e si ridisegnano col carattere nuovo,
// andando a capo dove va a capo il gioco. La telepatia (messaggio senza
// riquadro) resta senza fascia. I tasti A B X Y sono cerchi colorati con la
// lettera ritagliata, la faccia di Link e' la testa del suo sprite; solo i cuori (mai usati
// nei dialoghi italiani) si disegnano dal font del gioco.

#include "hd_text_font.h"

enum {
  kMtLines = 3, kMtSlots = 64, kMtSpace = 89,
  kMtPitch = 12, kMtPadX = 10, kMtPadY = 6, kMtRadius = 5,
  kMtBoxW = 24, kMtBoxH = 8,  // riquadro originale in caselle
};
static uint8 g_mt_chars[kMtLines][kMtSlots], g_mt_len[kMtLines];
static bool g_mt_border = true;
// Comparsa morbida: ogni carattere ha il suo numero d'ordine (g_mt_seq) e
// compare quando g_mt_reveal lo raggiunge, sfumando in kMtFadeFrames
// fotogrammi; g_mt_reveal avanza di kMtRevealStep caratteri per fotogramma
// senza superare quelli gia' scritti dal gioco (g_mt_written)
// (velocita' presa dal video di riferimento, 11:12-11:18: circa 75 lettere al
// secondo, ognuna si accende in 3 fotogrammi)
static const float kMtRevealStep = 1.25f, kMtFadeFrames = 3;
static int g_mt_seq[kMtLines][kMtSlots], g_mt_written;
// posizione di ogni carattere nella riga, fissata quando il gioco lo scrive:
// una scelta riscrive solo il cursore e gli spazi davanti, le parole restano
static uint8 g_mt_x[kMtLines][kMtSlots];
// colour of each character (MtColor: 0 = normal white)
static uint8 g_mt_col[kMtLines][kMtSlots];
static float g_mt_reveal;
// caselle del riquadro originale nascoste mentre disegna la PPU; the icon of
// the item to choose (g_mt_kept) is drawn again in the band by DrawKeptIcon
static uint16 g_mt_saved[kMtBoxH][kMtBoxW];
static uint32 g_mt_kept[kMtBoxH];
static bool g_mt_hidden;

// Il carattere nuovo esiste per l'alfabeto inglese e per l'italiano
static bool ModernTextAlphabet(void) {
  const char *l = g_config.language;
  return !l || !*l || StringEqualsNoCase(l, "us") || StringEqualsNoCase(l, "it") ||
         StringEqualsNoCase(l, "redux") || StringEqualsNoCase(l, "es") ||
         StringEqualsNoCase(l, "fr") || StringEqualsNoCase(l, "fr-c") || StringEqualsNoCase(l, "de");
}

// The original text is on the screen: BG3 shown (not the mode 7 world map)
// with text tiles (0x180+) in the box
static bool MtBoxText(void) {
  if (!(TM_copy & 4) || (BGMODE_copy & 7) == 7)
    return false;
  const uint16 *vram = g_zenv.ppu->vram;
  for (int r = 0; r < kMtBoxH; r++)
    for (int c = 0; c < kMtBoxW; c++) {
      int t = vram[(text_msgbox_topleft + r * 32 + c) & 0x7fff] & 0x3ff;
      if (t >= 0x180 && t < 0x180 + 126)
        return true;
    }
  return false;
}

// Racconto dell'intro (modulo 0x14): attivo finche' il testo originale e'
// davvero sullo schermo (caselle del testo 0x180+ nel riquadro di BG3), non
// secondo la scena: nelle dissolvenze prima del cambio scena il gioco e' gia'
// in un altro stato e il testo originale si vedeva ancora. Non nella mappa
// del mondo (modo 7, niente BG3)
// Only from the first story scene on (Attract_EnactStory, attract_state 5):
// before it (the title fading out, the first scene loading and fading in)
// its BG3 tiles there are part of the pictures, not text
// A button pressed during the story skips to the file select (attract_state
// 9): the screen fades out with the story text still on it, so the modern
// text stays there too, if the story had already begun (skipping from the
// title or the first scene loading there is no text yet)
static bool g_mt_story;
static bool MtIntroText(void) {
  if (main_module_index != 20 || attract_state < 5)
    g_mt_story = false;
  else if (attract_state <= 8)
    g_mt_story = true;
  return g_mt_story && MtBoxText();
}

// Dialogues the game shows from its own scene, calling RenderText itself
// after Main_ShowTextMessage: the Triforce (module 25) and Agahnim beaten
// (21). As for the intro, while the original text is on the screen
static bool MtSceneDialogue(void) {
  return (main_module_index == 25 || main_module_index == 21) && MtBoxText();
}

// Dialogues (14/2) and the intro text. The Continue / Save and quit menu
// opened with SELECT (14/11) keeps the original text, by user choice
bool HdText_DialogueShown(void) {
  return main_module_index == 14 && submodule_index == 2 || MtSceneDialogue() || MtIntroText();
}

bool HdText_ModernActive(void) {
  return g_config.modern_text && ModernTextAlphabet() && HdText_DialogueShown();
}

static void MtClearLine(int line) {
  memset(g_mt_chars[line], kMtSpace, kMtSlots);
  memset(g_mt_seq[line], 0, sizeof(g_mt_seq[line]));
  memset(g_mt_x[line], 0, kMtSlots);
  memset(g_mt_col[line], 0, kMtSlots);
  g_mt_len[line] = 0;
}

// Coloured words, as in Ocarina of Time: red for items, weapons and other
// things that matter, blue for people, green for places and for the magic
// (the meter and its power; not the spells, the items or magic in general).
// Only in the modern text: the original text keeps its own colours.
// Colours of the OoT message box, exactly (codes 0x41-0x43 of its text format)
// Yellow (0x46) is used for the gold potion only
enum { kMtColNone, kMtColRed, kMtColGreen, kMtColBlue, kMtColYellow };
static const uint32 kMtColRgb[8] = { 0, 0xff3c3c, 0x46ff50, 0x505aff, 0xe1e132 };

typedef struct MtWord { uint8 col; const char *s; } MtWord;
#define R kMtColRed
#define G kMtColGreen
#define B kMtColBlue
// Written as in the dialogues (case matters); a space also matches a new line.
// The longest name found wins (Libro di Mudora over Mudora)
static const MtWord kMtWordsIt[] = {
  // items and things that matter
  {R, "Triforza"}, {R, "Spada Suprema"}, {R, "Amuleti"}, {R, "Amuleto"},
  {R, "Amuleto del Coraggio"}, {R, "Amuleto della Saggezza"}, {R, "Amuleto della Forza"},
  {R, "Perla Lunare"}, {R, "Libro di Mudora"}, {R, "Specchio Magico"}, {R, "Specchio"},
  {R, "Martello Magico"}, {R, "Grande Chiave"}, {R, "Corazza Blu"}, {R, "Corazza Rossa"},
  {R, "Pozione Magica"}, {R, "Pozione Vita"}, {R, "Pozione Curatutto"}, {R, "Pozione d'Oro"},
  {R, "Ampolla Magica"}, {R, "Fungo"}, {R, "Pala"}, {R, "Lanterna"}, {R, "Boomerang"},
  {R, "Boomerang Magico"}, {R, "Mantello Magico"}, {R, "Mantello"}, {R, "Polvere Magica"},
  {R, "Pinne di Zora"}, {R, "Guanti della Forza"}, {R, "Bracciali del Titano"},
  {R, "Bussola"}, {R, "Mappa"}, {R, "Bacchetta del Ghiaccio"}, {R, "Bacchetta del Fuoco"},
  {R, "Medaglione"}, {R, "Medaglione della Fiamma"}, {R, "Medaglione Sisma"},
  {R, "Medaglione dell'Etere"}, {R, "Bastone di Somaria"}, {R, "Bastone di Byrna"},
  {R, "Retino"}, {R, "Scudo Specchio"}, {R, "Calzari di Pegaso"}, {R, "Arpione"},
  {R, "Ocarina"}, {R, "ocarina"}, {R, "Arco"}, {R, "Frecce"}, {R, "Frecce d'Argento"},
  {R, "Bombe"}, {R, "Bomba"}, {R, "Super Bomba"}, {R, "Rupie"}, {R, "Rupia"},
  {R, "Frammento di Cuore"}, {R, "Portacuori"}, {R, "Cristalli"}, {R, "Cristallo"}, {G, "Magia"},
  {G, "Barra della Magia"}, {G, "Energia Magica"}, {G, "Giare Magiche"},
  {R, "Magia della Fiamma"}, {R, "Magia dell'Etere"}, {R, "Grande Cataclisma"},
  // people
  {B, "Sahasrahla"}, {B, "Ganon"}, {B, "Ganondorf"}, {B, "Zelda"}, {B, "Principessa Zelda"},
  {B, "Agahnim"}, {B, "Zora"}, {B, "Re di Hyrule"}, {B, "Re delle Tenebre"}, {B, "Kiki"},
  {B, "Aginah"}, {B, "Cavalieri"}, {B, "Cavalieri di Hylia"}, {B, "Cavaliere"},
  {B, "Sette saggi"}, {B, "Sette Saggi"}, {B, "Eroe"}, {B, "Cieco"}, {B, "Cieco il Ladrone"},
  {B, "Hinox"}, {B, "Gargoyle"}, {B, "Hylia"}, {B, "Chris Houlihan"},
  // places
  {G, "Hyrule"}, {G, "Castello di Hyrule"}, {G, "Regno di Hylia"}, {G, "Mondo delle Tenebre"},
  {G, "Mondo della Luce"}, {G, "Terra d'Oro"}, {G, "Monte Morte"}, {G, "Santuario"},
  {G, "Bosco Perduto"}, {G, "Cascata dei Desideri"}, {G, "Villaggio Calbarico"},
  {G, "Villaggio dei Reietti"}, {G, "Lago Hylia"}, {G, "Bottega Magica"},
  {G, "Bottega delle Bombe"}, {G, "Deserto Mistero"}, {G, "Roccia Belvedere"},
  {G, "Piramide"}, {G, "Piramide del Mondo delle Tenebre"}, {G, "Torre di Hera"},
  {G, "torre sul Monte Morte"}, {G, "Torre sul Monte"}, {G, "Torre di Ganon"},
  {G, "Palazzo dell'Est"}, {G, "Castello di Sabbia"}, {G, "Dedalo d'Acqua"},
  {G, "Palazzo Cupo"}, {G, "Malapalude"}, {G, "Bosco d'Ossa"}, {G, "Forte Ghiaccio"},
  {G, "Tana dei Ladroni"}, {G, "Rocca Tartaruga"},
};
// English and Redux (both namings where they differ)
static const MtWord kMtWordsEn[] = {
  // items and things that matter
  {R, "Triforce"}, {R, "Master Sword"}, {R, "Pendants"}, {R, "Pendant"},
  {R, "Pendant of Courage"}, {R, "Pendant Of Courage"}, {R, "Pendant of Wisdom"},
  {R, "Pendant Of Wisdom"}, {R, "Pendant of Power"}, {R, "Pendant Of Power"},
  {R, "Moon Pearl"}, {R, "Book of Mudora"}, {R, "Book Of Mudora"}, {R, "Magic Mirror"},
  {R, "Magic Hammer"}, {R, "Hammer"}, {R, "Big Key"}, {R, "Blue Mail"}, {R, "Red Mail"},
  {R, "Medicine of Life"}, {R, "Medicine Of Life"}, {R, "Medicine of Magic"},
  {R, "Medicine Of Magic"}, {R, "Red Potion"}, {R, "Green Potion"}, {R, "Blue Potion"},
  {R, "Gold Potion"}, {R, "Magic Decanter"}, {R, "Mushroom"}, {R, "Shovel"}, {R, "Lamp"},
  {R, "Boomerang"}, {R, "Magical Boomerang"}, {R, "Magic Cape"}, {R, "Magic Powder"},
  {R, "Flippers"}, {R, "Zora's Flippers"}, {R, "Power Glove"}, {R, "Titan's Mitt"},
  {R, "Compass"}, {R, "Map"}, {R, "Ice Rod"}, {R, "Fire Rod"}, {R, "Medallion"},
  {R, "Ether Medallion"}, {R, "Bombos Medallion"}, {R, "Quake Medallion"},
  {R, "Cane of Somaria"}, {R, "Cane Of Somaria"}, {R, "Cane of Byrna"}, {R, "Cane Of Byrna"},
  {R, "Hook Shot"}, {R, "Hookshot"}, {R, "Magic Bottle"}, {R, "Bug Catching Net"},
  {R, "Bug-Catching Net"}, {R, "Mirror Shield"}, {R, "Pegasus Shoes"}, {R, "Flute"},
  {R, "Bow"}, {R, "Arrows"}, {R, "Silver Arrows"}, {R, "Silver Arrow"}, {R, "Bombs"},
  {R, "Bomb"}, {R, "Super Bomb"}, {R, "Rupees"}, {R, "Rupee"}, {R, "Piece of Heart"},
  {R, "Piece Of Heart"}, {R, "Heart Container"}, {R, "Crystals"}, {R, "Crystal"},
  {G, "Magic Meter"}, {G, "Magic Power"}, {R, "Golden Power"}, {R, "Power of Gold"},
  {R, "Power Of Gold"}, {R, "Great Cataclysm"}, {R, "Ether"}, {R, "Bombos"}, {R, "Quake"},
  // people
  {B, "Sahasrahla"}, {B, "Ganon"}, {B, "Ganondorf"}, {B, "Zelda"}, {B, "Princess Zelda"},
  {B, "Agahnim"}, {B, "Agahnim the Dark Wizard"}, {B, "Zora"}, {B, "Zoras"},
  {B, "King of Hyrule"}, {B, "King Of Hyrule"}, {B, "King of Darkness"},
  {B, "King Of Darkness"}, {B, "Kiki"}, {B, "Aginah"}, {B, "Knights"},
  {B, "Knights of Hyrule"}, {B, "Knights Of Hyrule"}, {B, "Hero"}, {B, "Blind"},
  {B, "Blind the Thief"}, {B, "Skeleton Knight"}, {B, "Hinox"}, {B, "Gargoyle"},
  {B, "Hylia"}, {B, "Hylian"}, {B, "Hylians"}, {B, "Wise Men"}, {B, "Sages"},
  {B, "Chris Houlihan"},
  // places
  {G, "Hyrule"}, {G, "Hyrule Castle"}, {G, "Dark World"}, {G, "Light World"},
  {G, "Golden Land"}, {G, "Sacred Realm"}, {G, "Death Mountain"}, {G, "Sanctuary"},
  {G, "Lost Woods"}, {G, "Waterfall of Wishing"}, {G, "Waterfall Of Wishing"},
  {G, "Kakariko"}, {G, "Kakariko Village"}, {G, "Kakariko Town"}, {G, "Village of Outcasts"},
  {G, "Village Of Outcasts"}, {G, "Lake Hylia"}, {G, "Magic Shop"}, {G, "Bomb Shop"},
  {G, "Desert of Mystery"}, {G, "Desert Of Mystery"}, {G, "Spectacle Rock"},
  {G, "Pyramid"}, {G, "Pyramid of Power"}, {G, "House of Lumberjacks"},
  {G, "House Of Lumberjacks"}, {G, "Tower of Hera"}, {G, "Tower Of Hera"},
  {G, "Tower of Ganon"}, {G, "Tower Of Ganon"}, {G, "Ganon's Tower"}, {G, "Agahnim's Tower"},
  {G, "East Palace"}, {G, "Eastern Palace"}, {G, "Desert Palace"}, {G, "Swamp Palace"},
  {G, "Dark Palace"}, {G, "Misery Mire"}, {G, "Skull Woods"}, {G, "Ice Palace"},
  {G, "Thieves' Town"}, {G, "Turtle Rock"},
};
// Spanish (names of the Spanish dialogues)
static const MtWord kMtWordsEs[] = {
  {R, "Trifuerza"}, {R, "Espada Maestra"}, {R, "Colgantes"}, {R, "Colgante"},
  {R, "Colgante del Valor"}, {R, "Colgante de la Sabidur\xed" "a"},
  {R, "Colgante de la Fuerza"}, {R, "Perla de la Luna"}, {R, "Perla Lunar"},
  {R, "Libro de Mudora"}, {R, "Espejo M\xe1gico"}, {R, "Martillo M\xe1gico"},
  {R, "Martillo"}, {R, "Llave Maestra"}, {R, "Cota de Malla Azul"},
  {R, "Cota de Malla Roja"}, {R, "Poci\xf3n Roja"}, {R, "Poci\xf3n Verde"},
  {R, "Poci\xf3n Azul"}, {R, "Poci\xf3n Dorada"}, {R, "Seta"}, {R, "Pala"},
  {R, "L\xe1mpara"}, {R, "Bumer\xe1n"}, {R, "Bumer\xe1n M\xe1gico"}, {R, "Capa M\xe1gica"},
  {R, "Polvos M\xe1gicos"}, {R, "Aletas de Zora"}, {R, "Aletas"}, {R, "Guante de Fuerza"},
  {R, "Guante Tit\xe1n"}, {R, "Br\xfajula"}, {R, "Mapa"}, {R, "Cetro de Hielo"},
  {R, "Cetro de Fuego"}, {R, "Medall\xf3n"}, {R, "Bast\xf3n de Somaria"},
  {R, "Bast\xf3n de Byrna"}, {R, "Escudo Espejo"}, {R, "Zapatos de Pegaso"}, {R, "Gancho"},
  {R, "Ocarina"}, {R, "ocarina"}, {R, "Arco"}, {R, "Flechas"}, {R, "Flechas de Plata"},
  {R, "Bombas"}, {R, "Bomba"}, {R, "S\xfaper Bomba"}, {R, "Rupias"}, {R, "Rupia"},
  {R, "Pieza de Coraz\xf3n"}, {R, "Contenedor de Coraz\xf3n"}, {R, "Cristales"},
  {R, "Cristal"}, {G, "Indicador de Magia"}, {G, "Indicador de magia"},
  {G, "indicador de magia"}, {R, "Poder Dorado"}, {R, "Gran Cataclismo"},
  {R, "Abeja Dorada"}, {G, "Jarras de Magia"}, {R, "Llamarada"}, {R, "Temblor"},
  {R, "\xc9ter"}, {B, "Sahasrahla"}, {B, "Ganon"}, {B, "Ganondorf"}, {B, "Zelda"},
  {B, "Princesa Zelda"}, {B, "Agahnim"}, {B, "Brujo"}, {B, "Zora"}, {B, "Rey de Hyrule"},
  {B, "Kiki"}, {B, "Aginah"}, {B, "Caballeros"}, {B, "Caballeros de Hyrule"},
  {B, "Siete Sabios"}, {B, "Sabios"}, {B, "Siete Doncellas"}, {B, "H\xe9roe"},
  {B, "Cegatox"}, {B, "Hinox"}, {B, "G\xe1rgola"}, {B, "Hylia"}, {B, "Chris Holihan"},
  {G, "Hyrule"}, {G, "Castillo de Hyrule"}, {G, "Mundo de las Tinieblas"},
  {G, "Mundo de la Luz"}, {G, "Tierra Dorada"}, {G, "Monta\xf1" "a de la Muerte"},
  {G, "Santuario"}, {G, "Bosque Perdido"}, {G, "Cascada de los Deseos"}, {G, "Kakariko"},
  {G, "Pueblo Desterrado"}, {G, "Lago Hylia"}, {G, "Tienda de Pociones"},
  {G, "Tienda de Bombas"}, {G, "Pir\xe1mide"}, {G, "Torre de Hera"}, {G, "Torre de Ganon"},
  {G, "Palacio del Este"}, {G, "Palacio del Desierto"}, {G, "Palacio Oscuro"},
  {G, "Palacio del Pantano"}, {G, "Bosque de Esqueletos"}, {G, "Palacio de Hielo"},
  {G, "Roca de la Tortuga"}, {G, "Desierto del Misterio"}, {G, "Desierto Misterioso"},
};
// French (names of the official French dialogues)
static const MtWord kMtWordsFr[] = {
  {R, "Triforce"}, {R, "Excalibur"}, {R, "Pendentifs"}, {R, "Pendentif"},
  {R, "Pendentif du Courage"}, {R, "Pendentif de Sagesse"}, {R, "Pendentif du Pouvoir"},
  {R, "Perle de Lune"}, {R, "Livre de Mudora"}, {R, "Miroir Magique"},
  {R, "Marteau Magique"}, {R, "Marteau"}, {R, "Grande Cl\xe9"},
  {R, "Cotte de Maille Bleue"}, {R, "Cotte de Maille Rouge"}, {R, "Elixir de Vie"},
  {R, "Elixir de Magie"}, {R, "Potion Dor\xe9" "e"}, {R, "Champignon"}, {R, "Pelle"},
  {R, "Lanterne"}, {R, "Boomerang"}, {R, "Boomerang Magique"}, {R, "Cape Magique"},
  {R, "Poudre Magique"}, {R, "Palmes"}, {R, "Palmes de Zora"}, {R, "Gant de la Puissance"},
  {R, "Moufle du Titan"}, {R, "Boussole"}, {R, "Plan"}, {R, "Baguette de Glace"},
  {R, "Baguette de Feu"}, {R, "M\xe9" "daillon"}, {R, "Canne de Somaria"},
  {R, "Canne de Byrna"}, {R, "Filet"}, {R, "Filet \xe0 Papillons"}, {R, "Bouclier Miroir"},
  {R, "Bottes de P\xe9gase"}, {R, "Grappin"}, {R, "Fl\xfbte"}, {R, "Arc"},
  {R, "Fl\xe8" "ches"}, {R, "Fl\xe8" "ches d'Argent"}, {R, "Bombes"}, {R, "Bombe"},
  {R, "Super Bombe"}, {R, "Rubis"}, {R, "Quart de Coeur"}, {R, "R\xe9" "ceptacle de Coeur"},
  {R, "Cristaux"}, {R, "Cristal"}, {G, "Compteur Magique"},
  {G, "Pouvoir Magique"}, {R, "Pouvoir d'Or"},
  {R, "Grand Cataclysme"}, {R, "Abeille d'Or"}, {R, "Flacon Magique"},
  {R, "Flacons Magiques"}, {R, "Secousses"}, {R, "Flammes"}, {R, "Ether"},
  {R, "Vent Polaire"}, {B, "Sahasrahla"}, {B, "Ganon"}, {B, "Ganondorf"}, {B, "Zelda"},
  {B, "Princesse Zelda"}, {B, "Agahnim"}, {B, "Zora"}, {B, "Roi d'Hyrule"}, {B, "Kiki"},
  {B, "Aginah"}, {B, "Chevaliers"}, {B, "Chevaliers d'Hyrule"}, {B, "Sept Sages"},
  {B, "Sages"}, {B, "Hyliens"}, {B, "Hinox"}, {B, "Gargouille"}, {B, "Hylia"},
  {B, "Sahasrahla l'Ancien"}, {B, "H\xe9ros"}, {G, "Hyrule"}, {G, "Ch\xe2teau d'Hyrule"},
  {G, "Royaume d'Hyrule"}, {G, "Monde des T\xe9n\xe8" "bres"},
  {G, "Monde de la Lumi\xe8re"}, {G, "Terre d'Or"}, {G, "Montagne de la Mort"},
  {G, "Sanctuaire"}, {G, "Bois Perdus"}, {G, "Cascade des Voeux"}, {G, "Cocorico"},
  {G, "Village de Cocorico"}, {G, "Village des Hors-La-Loi"}, {G, "Lac Hylia"},
  {G, "Boutique Magique"}, {G, "Pyramide"}, {G, "Tour d'H\xe9ra"}, {G, "Tour de Ganon"},
  {G, "Palais de l'Est"}, {G, "Palais du D\xe9sert"}, {G, "Palais des T\xe9n\xe8" "bres"},
  {G, "Palais du Marais"}, {G, "For\xeat des Squelettes"}, {G, "Palais de Glace"},
  {G, "Rocher de la Tortue"}, {G, "Rocher du Spectacle"}, {G, "D\xe9sert du Myst\xe8re"},
};
// German (names of the official German dialogues)
static const MtWord kMtWordsDe[] = {
  {R, "Triforce"}, {R, "Master-Schwert"}, {R, "Amulette"}, {R, "Amulett"},
  {R, "Amulett des Mutes"}, {R, "Amulett der Weisheit"}, {R, "Amulett der St\xe4rke"},
  {R, "Mondperle"}, {R, "Buch Mudora"}, {R, "Zauberspiegel"}, {R, "Hammer"},
  {R, "Gro\xdf" "er Schl\xfcssel"}, {R, "Blaue R\xfcstung"}, {R, "Rote R\xfcstung"},
  {R, "Lebenselixier"}, {R, "Zauberelixier"}, {R, "Superelixier"}, {R, "Goldelixier"},
  {R, "Fliegenpilz"}, {R, "Schaufel"}, {R, "Lampe"}, {R, "Bumerang"},
  {R, "Zauber-Bumerang"}, {R, "Zauberumhang"}, {R, "Zauberpulver"}, {R, "Schwimmflossen"},
  {R, "Zoras Flossen"}, {R, "Krafthandschuh"}, {R, "Titanenhandschuh"}, {R, "Kompa\xdf"},
  {R, "Karte"}, {R, "Eisstab"}, {R, "Feuerstab"}, {R, "Medaillon"}, {R, "Somaria-Stab"},
  {R, "Byrna-Stab"}, {R, "Schmetterlingsnetz"}, {R, "Spiegelschild"}, {R, "Pegasus-Schuhe"},
  {R, "Enterhaken"}, {R, "Fl\xf6te"}, {R, "Bogen"}, {R, "Pfeile"}, {R, "Silberpfeile"},
  {R, "Bomben"}, {R, "Bombe"}, {R, "Superbombe"}, {R, "Rubine"}, {R, "Rubin"},
  {R, "Herzteil"}, {R, "Herzcontainer"}, {R, "Kristalle"}, {R, "Kristall"},
  {G, "Magieanzeige"}, {G, "Zauberkraft"}, {R, "Goldene Macht"}, {R, "Goldenen Macht"}, {R, "Goldene Biene"},
  {R, "Flasche"}, {R, "Pilz"}, {R, "Kristallen"}, {B, "Sahasrahla"}, {B, "Ganon"},
  {B, "Ganondorf"}, {B, "Zelda"}, {B, "Prinzessin Zelda"}, {B, "Agahnim"}, {B, "Zauberer"},
  {B, "Zora"}, {B, "K\xf6nig von Hyrule"}, {B, "Kiki"}, {B, "Aginah"}, {B, "Ritter"},
  {B, "Ritter von Hyrule"}, {B, "Sieben Weisen"}, {B, "Weisen"}, {B, "Held"},
  {B, "Held der Legende"}, {B, "Hinox"}, {B, "Hylia"}, {B, "Blind"}, {B, "Zoras"},
  {B, "Hylianer"}, {G, "Hyrule"}, {G, "Burg von Hyrule"}, {G, "Schattenwelt"},
  {G, "Lichtwelt"}, {G, "Goldene Land"}, {G, "Goldenen Land"}, {G, "Todesberg"},
  {G, "Kathedrale"}, {G, "Verlorenen W\xe4lder"}, {G, "Verlorene W\xe4lder"},
  {G, "Wasserfall der W\xfcnsche"}, {G, "Kakariko"}, {G, "Dorf der Verbannten"},
  {G, "Hylia-See"}, {G, "Magieshop"}, {G, "Pyramide"}, {G, "Heras Turm"},
  {G, "Ganons Turm"}, {G, "Ost-Palast"}, {G, "W\xfcsten-Palast"},
  {G, "Palast der Dunkelheit"}, {G, "Sumpf-Palast"}, {G, "Skelett-Wald"}, {G, "Eis-Palast"},
  {G, "Schildkr\xf6ten-Felsen"}, {G, "Bombenshop"},
};
// The potion shop (assistant's list of the potions, messages 78 and 398):
// only the colour of each potion is coloured (the names are not), gold in
// yellow
#define Y kMtColYellow
static const MtWord kMtShopIt[] = {
  {R, "rossa"}, {G, "verde"}, {B, "blu"}, {Y, "Oro"},
};
static const MtWord kMtShopEn[] = {
  {R, "Red"}, {G, "Green"}, {B, "Blue"}, {Y, "Gold"},
};
static const MtWord kMtShopEs[] = {
  {R, "Roja"}, {G, "Verde"}, {B, "Azul"}, {Y, "Dorada"},
};
static const MtWord kMtShopFr[] = {
  {R, "Rouge"}, {R, "rouge"}, {G, "Vert"}, {B, "Bleu"}, {Y, "Dor\xe9" "e"},
};
static const MtWord kMtShopDe[] = {
  {R, "rote"}, {R, "Roten"}, {G, "gr\xfcne"}, {B, "blaue"}, {Y, "Goldelixier"},
};
#undef Y
// Buying a potion (messages 114-116, 361 and 398 of the dialogue files): Life
// in red, Magic in green, the blue potion's name in blue. Searched before the
// general list, so these colours win on names of the same length
static const MtWord kMtBuyLifeIt[] = { {R, "energia"} };
static const MtWord kMtBuyMagicIt[] = { {G, "Pozione Magica"}, {G, "Magia"} };
static const MtWord kMtBuyBothIt[] = { {B, "Pozione Curatutto"}, {R, "energia"}, {G, "Magia"} };
static const MtWord kMtBuyGoldIt[] = { {R, "energia"}, {G, "Magia"} };
static const MtWord kMtBuyLifeEn[] = { {R, "Life"} };
static const MtWord kMtBuyMagicEn[] = { {G, "Medicine of Magic"}, {G, "mystic"}, {G, "energy"} };
static const MtWord kMtBuyBothEn[] = { {B, "Medicine of Life and Magic"} };
static const MtWord kMtBuyGoldEn[] = { {R, "Life"}, {G, "magic"} };
static const MtWord kMtBuyLifeEs[] = { {R, "vida"} };
static const MtWord kMtBuyMagicEs[] = { {G, "Poci\xf3n Verde"}, {G, "magia"} };
static const MtWord kMtBuyBothEs[] = { {B, "Poci\xf3n Azul"}, {R, "vida"}, {G, "magia"} };
static const MtWord kMtBuyGoldEs[] = { {R, "vida"}, {G, "magia"} };
static const MtWord kMtBuyLifeFr[] = { {R, "\xe9nergie vitale"} };
static const MtWord kMtBuyMagicFr[] = { {G, "Elixir de Magie"}, {G, "\xe9nergie mystique"} };
static const MtWord kMtBuyBothFr[] = { {B, "Elixir de Vie et de Magie"} };
static const MtWord kMtBuyGoldFr[] = { {R, "vie"}, {G, "magie"} };
static const MtWord kMtBuyLifeDe[] = { {R, "Lebensenergie"}, {R, "Lebenskraft"} };
static const MtWord kMtBuyMagicDe[] = { {G, "Zauberelixier"}, {G, "magischen Kr\xe4" "fte"} };
static const MtWord kMtBuyBothDe[] = { {B, "Superelixier"} };
static const MtWord kMtBuyGoldDe[] = { {R, "Lebens-"}, {G, "Zauber-"} };
#undef R
#undef G
#undef B

typedef struct MtWordList { const MtWord *w; int n; } MtWordList;
#define MT_LIST(a) (MtWordList){ a, countof(a) }
#define MT_INIT(a) { a, countof(a) }

// Language of the loaded dialogues, for the lists and the letter codes
enum { kMtLangEn, kMtLangIt, kMtLangEs, kMtLangFr, kMtLangDe, kMtLangs };

// Words coloured only in one message, none for the others
static MtWordList MtMessageWords(int lang) {
  static const MtWordList kLife[kMtLangs] = { MT_INIT(kMtBuyLifeEn), MT_INIT(kMtBuyLifeIt),
    MT_INIT(kMtBuyLifeEs), MT_INIT(kMtBuyLifeFr), MT_INIT(kMtBuyLifeDe) };
  static const MtWordList kMagic[kMtLangs] = { MT_INIT(kMtBuyMagicEn), MT_INIT(kMtBuyMagicIt),
    MT_INIT(kMtBuyMagicEs), MT_INIT(kMtBuyMagicFr), MT_INIT(kMtBuyMagicDe) };
  static const MtWordList kBoth[kMtLangs] = { MT_INIT(kMtBuyBothEn), MT_INIT(kMtBuyBothIt),
    MT_INIT(kMtBuyBothEs), MT_INIT(kMtBuyBothFr), MT_INIT(kMtBuyBothDe) };
  static const MtWordList kGold[kMtLangs] = { MT_INIT(kMtBuyGoldEn), MT_INIT(kMtBuyGoldIt),
    MT_INIT(kMtBuyGoldEs), MT_INIT(kMtBuyGoldFr), MT_INIT(kMtBuyGoldDe) };
  switch (dialogue_message_index) {
  case 113: case 360: return kLife[lang];
  case 114: return kMagic[lang];
  case 115: return kBoth[lang];
  case kMsg_GoldPotion: return kGold[lang];
  }
  return (MtWordList){ NULL, 0 };
}

// The accented letters (Latin-1) of the Spanish dialogue font and of the
// French and German ones, with their codes (kTextAlphabet_FR / _DE and the
// Spanish alphabet in assets/text_compression.py)
static const uint8 kMtAccentEs[][2] = {
  { 0xe9, 23 }, { 0xf3, 48 }, { 0xf1, 68 }, { 0xfa, 69 }, { 0xe1, 70 }, { 0xed, 81 }, { 0xd1, 98 },
};
static const uint8 kMtAccentFr[][2] = {
  { 0xf6, 90 }, { 0xfc, 95 }, { 0xf4, 96 }, { 0xe8, 102 }, { 0xe9, 103 }, { 0xea, 104 },
  { 0xe0, 105 }, { 0xf9, 106 }, { 0xe7, 107 }, { 0xe2, 108 }, { 0xfb, 109 }, { 0xee, 110 },
  { 0xe4, 111 },
};
static const uint8 kMtAccentDe[][2] = {
  { 0xf6, 90 }, { 0xfc, 95 }, { 0xdf, 96 }, { 0xe8, 102 }, { 0xe9, 103 }, { 0xea, 104 },
  { 0xe0, 105 }, { 0xf9, 106 }, { 0xe7, 107 }, { 0xc4, 108 }, { 0xd6, 109 }, { 0xdc, 110 },
  { 0xe4, 111 },
};

// A name (Latin-1) in letter codes of the dialogue font (kTextAlphabet_US):
// 0-25 A-Z, 26-51 a-z, 52-61 digits, 64 '-', 81 apostrophe, 89 space; the
// accented letters of the Spanish, French and German fonts
static int MtEncode(const char *s, uint8 *out, int max, int lang) {
  const uint8 (*acc)[2] = lang == kMtLangEs ? kMtAccentEs : lang == kMtLangFr ? kMtAccentFr :
                          lang == kMtLangDe ? kMtAccentDe : NULL;
  int nacc = lang == kMtLangEs ? (int)countof(kMtAccentEs) : lang == kMtLangFr ?
             (int)countof(kMtAccentFr) : lang == kMtLangDe ? (int)countof(kMtAccentDe) : 0;
  int n = 0;
  for (; *s && n < max; s++) {
    uint8 c = (uint8)*s;
    int code = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? 26 + c - 'a' :
               c >= '0' && c <= '9' ? 52 + c - '0' : c == '-' ? 64 : c == '\'' ? 81 : kMtSpace;
    for (int i = 0; i < nacc; i++)
      if (acc[i][0] == c)
        code = acc[i][1];
    out[n++] = code;
  }
  return n;
}

// letters and digits, also the accented letters of the Italian font (95-104)
// and of the Spanish, French and German fonts
static bool MtIsLetter(int c, int lang) {
  if (c < 62)
    return true;
  switch (lang) {
  case kMtLangIt: return c >= 95 && c <= 104;
  case kMtLangEs: return c == 68 || c == 69 || c == 70 || c == 81 || c == 98;
  case kMtLangFr: case kMtLangDe: return c == 90 || c == 95 || c == 96 || (c >= 102 && c <= 111);
  }
  return false;
}

// Messages of the overworld signs (Link_PerformRead outdoors, also the one
// shown before the rescue of Zelda): written without colours
static bool MtIsSignMessage(int msg) {
  if (msg == 0x3A || HdLumber_IsSignText(msg))
    return true;
  for (int i = 0; i < (int)(kOverworld_SignText_SIZE / sizeof(uint16)); i++)
    if (kOverworld_SignText[i] == msg)
      return true;
  return false;
}

static bool EsFont(void);
static const uint8 (*FrDeFont(int *n))[2];

static int MtLang(void) {
  int fd;
  if (EsFont())
    return kMtLangEs;
  if (FrDeFont(&fd))
    return HudFr_Active() ? kMtLangFr : kMtLangDe;
  const char *l = g_config.language;
  return l && StringEqualsNoCase(l, "it") ? kMtLangIt : kMtLangEn;
}

// Colours of the names found in s (n codes) into col
static void MtFindWords(const uint8 *s, int n, uint8 *col) {
  if (MtIsSignMessage(dialogue_message_index)) {
    memset(col, 0, n);
    return;
  }
  static const MtWordList kWords[kMtLangs] = { MT_INIT(kMtWordsEn), MT_INIT(kMtWordsIt),
    MT_INIT(kMtWordsEs), MT_INIT(kMtWordsFr), MT_INIT(kMtWordsDe) };
  static const MtWordList kShop[kMtLangs] = { MT_INIT(kMtShopEn), MT_INIT(kMtShopIt),
    MT_INIT(kMtShopEs), MT_INIT(kMtShopFr), MT_INIT(kMtShopDe) };
  int lang = MtLang();
  bool shop = dialogue_message_index == 78 || dialogue_message_index == 398;
  const MtWord *words = shop ? kShop[lang].w : kWords[lang].w;
  int count = shop ? kShop[lang].n : kWords[lang].n;
  MtWordList extra = MtMessageWords(lang);
  memset(col, 0, n);
  for (int i = 0; i < n;) {
    if (!MtIsLetter(s[i], lang) || (i && MtIsLetter(s[i - 1], lang))) {
      i++;
      continue;
    }
    int best = 0, best_col = 0;
    for (int w = 0; w < extra.n + count; w++) {
      const MtWord *word = w < extra.n ? &extra.w[w] : &words[w - extra.n];
      uint8 k[48];
      if (MtEncode(word->s, k, 1, lang) != 1 || k[0] != s[i])
        continue;
      int kn = MtEncode(word->s, k, sizeof(k), lang), j = i, m = 0;
      for (; m < kn && j < n; m++) {
        if (k[m] == kMtSpace) {
          // a space matches one or more spaces or new lines
          if (s[j] != kMtSpace)
            break;
          while (j < n && s[j] == kMtSpace)
            j++;
        } else if (s[j++] != k[m]) {
          break;
        }
      }
      if (m == kn && (j >= n || !MtIsLetter(s[j], lang)) && j - i > best)
        best = j - i, best_col = word->col;
    }
    if (best) {
      memset(col + i, best_col, best);
      i += best;
    } else {
      i++;
    }
  }
}

// Colours of the letters of the loaded message, in the order the game writes
// them (g_mt_msg_col[n], see MtChar); worked out again only when the message
// or the language changes
static uint8 g_mt_msg_col[0x800];
static int g_mt_ord;

static void MtMessageColours(void) {
  static uint8 s[0x800], real[0x800], col[0x800];
  static uint32 last_hash;
  static const char *last_lang;
  int n = Text_MessageLetters(s, real, sizeof(s));
  uint32 h = 2166136261u;
  for (int i = 0; i < n; i++)
    h = (h ^ s[i]) * 16777619u;
  h ^= dialogue_message_index;
  if (h == last_hash && last_lang == g_config.language)
    return;
  last_hash = h, last_lang = g_config.language;
  MtFindWords(s, n, col);
  int k = 0;
  for (int i = 0; i < n; i++)
    if (real[i])
      g_mt_msg_col[k++] = col[i];
}

static int MtAdvance(int c);

static void MtChar(int line, int slot, int c) {
  int ord = g_mt_ord++;
  if ((unsigned)line >= kMtLines || (unsigned)slot >= kMtSlots)
    return;
  g_mt_col[line][slot] = ord < (int)sizeof(g_mt_msg_col) ? g_mt_msg_col[ord] : 0;
  // come VWF_RenderSingle: subito dopo il carattere scritto prima
  g_mt_x[line][slot] = slot ? IntMin(g_mt_x[line][slot - 1] + MtAdvance(g_mt_chars[line][slot - 1]), 255) : 0;
  g_mt_chars[line][slot] = c;
  g_mt_seq[line][slot] = g_mt_written++;
  if (slot >= g_mt_len[line])
    g_mt_len[line] = slot + 1;
}

static void MtLinesUp(void) {
  for (int i = 0; i < kMtLines - 1; i++) {
    memcpy(g_mt_chars[i], g_mt_chars[i + 1], kMtSlots);
    memcpy(g_mt_seq[i], g_mt_seq[i + 1], sizeof(g_mt_seq[i]));
    memcpy(g_mt_x[i], g_mt_x[i + 1], kMtSlots);
    memcpy(g_mt_col[i], g_mt_col[i + 1], kMtSlots);
    g_mt_len[i] = g_mt_len[i + 1];
  }
  MtClearLine(kMtLines - 1);
}

// Righe rimaste sotto una scelta: il gioco carica un messaggio con le sole
// righe della scelta e lo scrive sopra la domanda, che resta. Stanno nella RAM
// libera (finiscono nei salvataggi rapidi): 3 righe di kMtSlots caratteri, le
// lunghezze e le posizioni dei caratteri
#define mt_base_chars ((uint8 *)(g_ram + 0x1F600))
#define mt_base_len ((uint8 *)(g_ram + 0x1F6C0))
#define mt_base_x ((uint8 *)(g_ram + 0x1F700))

// Riga piu' lunga dei messaggi (ricalcolata se cambia la lingua)
static int MtMaxWidth(void) {
  static const uint8 *width_for;
  static int max_w;
  if (width_for != g_zenv.dialogue_blk.ptr)
    width_for = g_zenv.dialogue_blk.ptr, max_w = Text_MaxLineWidth(MtAdvance);
  return max_w;
}

// Le tre righe ricostruite da cio' che il gioco ha gia' scritto (dalla RAM:
// valgono anche dopo un salvataggio rapido o una ricarica dei testi). Le scelte
// riscrivono il messaggio nello stesso ordine: le lettere non ricompaiono
static void MtRebuild(void) {
  for (int i = 0; i < kMtLines; i++) {
    MtClearLine(i);
    g_mt_len[i] = IntMin(mt_base_len[i], kMtSlots);
    memcpy(g_mt_chars[i], mt_base_chars + i * kMtSlots, g_mt_len[i]);
    memcpy(g_mt_x[i], mt_base_x + i * kMtSlots, g_mt_len[i]);
    for (int j = 0; j < g_mt_len[i]; j++)
      g_mt_seq[i][j] = -1;  // gia' comparse
  }
  // lines kept under a choice: their names found in the lines themselves
  if (g_mt_len[0] | g_mt_len[1] | g_mt_len[2]) {
    uint8 s[kMtLines * (kMtSlots + 1)], col[sizeof(s)];
    int n = 0;
    for (int i = 0; i < kMtLines; i++) {
      memcpy(s + n, g_mt_chars[i], g_mt_len[i]);
      n += g_mt_len[i];
      s[n++] = kMtSpace;
    }
    MtFindWords(s, n, col);
    for (int i = 0, p = 0; i < kMtLines; p += g_mt_len[i++] + 1)
      memcpy(g_mt_col[i], col + p, g_mt_len[i]);
  }
  MtMessageColours();
  g_mt_written = 0;
  g_mt_ord = 0;
  Text_ReplayMessage(MtChar, MtLinesUp);
  // pagine delle fanciulle (Correzioni minori GBA): le lettere spariscono da
  // sinistra a destra insieme alla cancellazione del testo classico (168 pixel
  // per riga, qui larga quanto la riga piu' lunga dei messaggi)
  for (int i = 0; i < kMtLines; i++) {
    int cols = Text_PageClearCols(i);
    for (int j = 0; cols && j < g_mt_len[i]; j++)
      if (g_mt_x[i][j] * 42 < cols * MtMaxWidth())
        g_mt_chars[i][j] = kMtSpace;
  }
  // le lettere gia' uscite in alto con lo scorrimento non contano: dopo un
  // salvataggio rapido a meta' messaggio la comparsa parte dalla prima visibile
  int first = g_mt_written;
  for (int i = 0; i < kMtLines; i++)
    for (int j = 0; j < g_mt_len[i]; j++)
      if (g_mt_seq[i][j] >= 0)
        first = IntMin(first, g_mt_seq[i][j]);
  g_mt_reveal = fmaxf(g_mt_reveal, (float)first);
}

void HdText_NewMessage(void) {
  g_mt_reveal = 0;
  memset(mt_base_len, 0, kMtLines);
}

void HdText_KeepLines(void) {
  MtRebuild();
  for (int i = 0; i < kMtLines; i++) {
    memcpy(mt_base_chars + i * kMtSlots, g_mt_chars[i], kMtSlots);
    memcpy(mt_base_x + i * kMtSlots, g_mt_x[i], kMtSlots);
    mt_base_len[i] = g_mt_len[i];
  }
  // la scelta riscrive le sue righe da capo: niente comparsa per quelle
  g_mt_reveal = 1e6f;
}

// Una volta per fotogramma del gioco mentre scrive il messaggio
void HdText_Tick(void) {
  MtRebuild();
  g_mt_reveal = fminf(g_mt_reveal + kMtRevealStep, (float)g_mt_written + kMtRevealStep * kMtFadeFrames);
}

bool HdText_Revealing(void) {
  if (!HdText_ModernActive())
    return false;
  MtRebuild();
  return g_mt_reveal < g_mt_written + kMtRevealStep * kMtFadeFrames;
}

void HdText_RevealAll(void) {
  g_mt_reveal = g_mt_written + kMtRevealStep * kMtFadeFrames;
}

static bool IsDialogBoxTile(int t) {
  // riempimento, cornice (0xf3 angoli, 0xf4 lati sopra e sotto, 0xc8 lati) e
  // le 126 caselle del testo
  return t == 0x7f || t == 0xf3 || t == 0xf4 || t == 0xc8 || (t >= 0x180 && t < 0x180 + 126);
}

void HdText_BeforeRender(Ppu *ppu) {
  g_mt_hidden = false;
  if (!HdText_ModernActive())
    return;
  // con il riquadro l'angolo in alto a sinistra e' la casella 0xf3; la
  // telepatia (comando Window) non lo disegna
  g_mt_border = (ppu->vram[text_msgbox_topleft & 0x7fff] & 0x3ff) == 0xf3;
  // una casella vuota dello strato 3 da mettere al posto del riquadro
  int blank = -1;
  for (int t = 0; t < 1024 && blank < 0; t++) {
    const uint16 *p = &ppu->vram[(ppu->bgLayer[2].tileAdr + t * 8) & 0x7fff];
    if (!(p[0] | p[1] | p[2] | p[3] | p[4] | p[5] | p[6] | p[7]))
      blank = t;
  }
  if (blank < 0)
    return;
  for (int r = 0; r < kMtBoxH; r++) {
    g_mt_kept[r] = 0;
    for (int c = 0; c < kMtBoxW; c++) {
      uint16 *v = &ppu->vram[(text_msgbox_topleft + r * 32 + c) & 0x7fff];
      g_mt_saved[r][c] = *v;
      // the icon of the item to choose is hidden too: HdText_Draw draws it
      // again in the band, on its text line, without the black box
      if (!IsDialogBoxTile(*v & 0x3ff) && r > 0 && r < kMtBoxH - 1 && c > 0 && c < kMtBoxW - 1)
        g_mt_kept[r] |= 1u << c;
      *v = (*v & ~0x3ff) | blank;
    }
  }
  g_mt_hidden = true;
}

void HdText_AfterRender(Ppu *ppu) {
  if (!g_mt_hidden)
    return;
  for (int r = 0; r < kMtBoxH; r++)
    for (int c = 0; c < kMtBoxW; c++)
      ppu->vram[(text_msgbox_topleft + r * 32 + c) & 0x7fff] = g_mt_saved[r][c];
  g_mt_hidden = false;
}

// Larghezza dei simboli presi dal font del gioco (gia' con lo spazio dopo)
static int GameGlyphWidth(int c) {
  MemBlk widths = FindIndexInMemblk(g_zenv.dialogue_font_blk, 1);
  return (unsigned)c < widths.size ? IntMin(widths.ptr[c], 8) : 0;
}

int HdText_ModernGlyph(int c, const uint16 **bits) {
  if ((unsigned)c < kModernTextGlyphs && kModernTextWidth[c]) {
    *bits = kModernTextFont[c];
    return kModernTextWidth[c];
  }
  return 0;
}

const uint16 *HdText_ModernGlyphTop(int c) {
  if ((unsigned)c < kModernTextGlyphs && (kModernTextTop[c][0] | kModernTextTop[c][1]))
    return kModernTextTop[c];
  return NULL;
}

// The codes of the Spanish font that differ from the US one (LangES in
// assets/text_compression.py) and the symbol of the modern font for each
static const uint8 kEsModern[][2] = {
  { 23, 101 },  // e acute (X in the US font)
  { 48, 107 },  // o acute (w)
  { 64, 72 },   // waves (-)
  { 71, 109 },  // n tilde (ankh)
  { 72, 108 },  // u acute (waves)
  { 73, 105 },  // a acute (snake)
  { 81, 106 },  // i acute (')
  { 87, 71 },   // ankh (heart)
  { 90, 73 },   // snake (<)
  { 96, 112 },  // inverted exclamation mark
  { 97, 111 },  // inverted question mark
  { 98, 110 },  // N tilde
  { 99, 23 },   // X, w and hyphen added to the font (AddUsGlyphs, zelda_rtl.c)
  { 100, 48 },
  { 101, 64 },
};

// The Spanish dialogue font is loaded (language "es", in the assets)
static bool EsFont(void) {
  return HudEs_Active() && ZeldaHasLanguage("es");
}

// The codes of the German font that differ from the US one (kTextAlphabet_DE
// in assets/text_compression.py) and the symbol of the modern font for each.
// The arrows are two codes, the left half takes the whole arrow
static const uint8 kDeModern[][2] = {
  { 77, 77 },   // up arrow
  { 78, 143 },
  { 79, 79 },   // left arrow
  { 80, 143 },
  { 90, 123 },  // o diaeresis
  { 95, 113 },  // u diaeresis
  { 96, 124 },  // sharp s
  { 97, 142 },  // colon
  { 98, 78 },   // down arrow
  { 99, 143 },
  { 100, 80 },  // right arrow
  { 101, 143 },
  { 102, 100 }, // e grave
  { 103, 101 }, // e acute
  { 104, 115 }, // e circumflex
  { 105, 99 },  // a grave
  { 106, 104 }, // u grave
  { 107, 121 }, // c cedilla
  { 108, 139 }, // A diaeresis
  { 109, 140 }, // O diaeresis
  { 110, 138 }, // U diaeresis
  { 111, 122 }, // a diaeresis
};

// The French font (kTextAlphabet_FR): as the German one, other letters at
// 96 and 108-110
static const uint8 kFrModern[][2] = {
  { 77, 77 },   // up arrow
  { 78, 143 },
  { 79, 79 },   // left arrow
  { 80, 143 },
  { 90, 123 },  // o diaeresis
  { 95, 113 },  // u diaeresis
  { 96, 117 },  // o circumflex
  { 97, 142 },  // colon
  { 98, 78 },   // down arrow
  { 99, 143 },
  { 100, 80 },  // right arrow
  { 101, 143 },
  { 102, 100 }, // e grave
  { 103, 101 }, // e acute
  { 104, 115 }, // e circumflex
  { 105, 99 },  // a grave
  { 106, 104 }, // u grave
  { 107, 121 }, // c cedilla
  { 108, 114 }, // a circumflex
  { 109, 118 }, // u circumflex
  { 110, 116 }, // i circumflex
  { 111, 122 }, // a diaeresis
};

// The table of the French or German dialogue font if it is loaded (language
// "fr", "fr-c" or "de", in the assets), NULL otherwise
static const uint8 (*FrDeFont(int *n))[2] {
  bool fr = HudFr_Active(), de = HudDe_Active();
  if ((!fr && !de) || !ZeldaHasLanguage(g_config.language))
    return NULL;
  *n = fr ? (int)countof(kFrModern) : (int)countof(kDeModern);
  return fr ? kFrModern : kDeModern;
}

int HdText_ModernCode(int c) {
  if (EsFont()) {
    for (int i = 0; i < (int)countof(kEsModern); i++)
      if (kEsModern[i][0] == c)
        return kEsModern[i][1];
  }
  int n;
  const uint8 (*t)[2] = FrDeFont(&n);
  for (int i = 0; t && i < n; i++)
    if (t[i][0] == c)
      return t[i][1];
  return c;
}

int HdText_GameCode(int m) {
  if (m < 0)
    return -1;
  if (EsFont()) {
    for (int i = 0; i < (int)countof(kEsModern); i++)
      if (kEsModern[i][1] == m)
        return kEsModern[i][0];
    for (int i = 0; i < (int)countof(kEsModern); i++)
      if (kEsModern[i][0] == m)
        return -1;  // that code is another letter in the Spanish font
  }
  int n;
  const uint8 (*t)[2] = FrDeFont(&n);
  if (t) {
    for (int i = 0; i < n; i++)
      if (t[i][1] == m && m != 143)
        return t[i][0];
    // the codes of the table are other letters in the French and German
    // fonts, the codes after them none
    for (int i = 0; i < n; i++)
      if (t[i][0] == m)
        return -1;
    if (m >= 95)
      return -1;
  }
  int size = (int)FindIndexInMemblk(g_zenv.dialogue_font_blk, 1).size;
  if (m >= 99 && size < 105)
    return -1;  // the accented vowels are only in the Italian font
  return m < size ? m : -1;
}

static int MtAdvance(int c) {
  if (c == 74)
    return 8;  // le due meta' della faccia di Link sono attaccate
  int m = HdText_ModernCode(c);
  if ((unsigned)m < kModernTextGlyphs && kModernTextWidth[m])
    return kModernTextWidth[m] + 1;
  return GameGlyphWidth(c);
}

// Simbolo del font del gioco (16 righe, 2 bit per pixel) con i colori della
// palette del testo
static void DrawGameGlyph(Canvas *cv, int x, int y, int c, int clip0, int clip1, int alpha) {
  const uint8 *font = FindIndexInMemblk(g_zenv.dialogue_font_blk, 0).ptr;
  int w = GameGlyphWidth(c), pal = text_tilemap_cur >> 10 & 7;
  for (int r = 0; r < 16; r++) {
    if (y + r < clip0 || y + r >= clip1)
      continue;
    for (int i = 0; i < w; i++) {
      int v = HdFx_GameGlyphPixel(font, c, r, i);
      if (v)
        BandPx(cv, x + i, y + r, HdFx_Bgr15ToRgb(g_zenv.ppu->cgram[pal * 4 + v]), alpha >= 256 ? -1 : alpha);
    }
  }
}

// Una riga del messaggio: ombra scura e poi caratteri chiari, solo le righe
// di pixel fra clip0 e clip1 (scorrimento)
static void DrawModernLine(Canvas *cv, int x, int y, int line, int clip0, int clip1) {
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < g_mt_len[line]; i++) {
      int c = g_mt_chars[line][i], px = x + g_mt_x[line][i], m = HdText_ModernCode(c);
      int w = (unsigned)m < kModernTextGlyphs ? kModernTextWidth[m] : 0;
      // comparsa morbida: 0 = ancora nascosto, 256 = pieno
      float t = (g_mt_reveal - g_mt_seq[line][i]) / (kMtRevealStep * kMtFadeFrames);
      int alpha = g_mt_seq[line][i] < 0 || t >= 1 ? 256 : t <= 0 ? 0 : (int)(t * 256);
      if (!w) {
        // simbolo del gioco, centrato in altezza sulla riga
        if (pass == 1 && alpha)
          DrawGameGlyph(cv, px, y - 4, c, clip0, clip1, alpha);
        continue;
      }
      if (!alpha)
        continue;
      if (c == 74 || c == 75) {
        // faccia di Link: la testa dello sprite di Link vista di fronte
        // (caselle 2-3 e 18-19 di kLinkGraphics, anche con Link biondo o
        // personalizzato) con la sua palette; sporge sopra la riga
        // come il simbolo originale, anche sul margine della fascia
        if (pass == 0)
          continue;
        const uint16 *pal = &g_zenv.ppu->cgram[0xf0];  // palette di Link (sprite 7)
        for (int r = 0; r < 16; r++) {
          int yy = y - 6 + r;
          if (yy < clip0 - 2 || yy >= clip1)
            continue;
          const uint8 *t = kLinkGraphics + (2 + (c - 74) + (r >> 3) * 16) * 32 + (r & 7) * 2;
          for (int b = 0; b < 8; b++) {
            int v = (t[0] >> (7 - b) & 1) | (t[1] >> (7 - b) & 1) << 1 |
                    (t[16] >> (7 - b) & 1) << 2 | (t[17] >> (7 - b) & 1) << 3;
            if (v)
              BandPx(cv, px + b, yy, HdFx_Bgr15ToRgb(pal[v]), alpha >= 256 ? -1 : alpha);
          }
        }
        continue;
      }
      const uint16 *g = kModernTextFont[m], *top = HdText_ModernGlyphTop(m);
      // tasti A B X Y: colori SNES come i tasti dell'HUD (HdHud_ButtonColor)
      uint32 ink = c >= 91 && c <= 94 ? HdHud_ButtonColor("ABXY"[c - 91]) : 0;
      // coloured names: the OoT colour on every line of the letter
      uint32 word = kMtColRgb[g_mt_col[line][i] & 7];
      // the rows above row 0: the mark of an accented capital
      for (int r = top ? -2 : 0; r < kModernTextRows; r++) {
        int yy = y + r + (pass == 0);
        if (yy < clip0 || yy >= clip1)
          continue;
        uint16 bits = r < 0 ? top[r + 2] : g[r];
        for (int b = 0; b < w; b++) {
          if (!(bits >> (w - 1 - b) & 1))
            continue;
          if (pass == 0)
            BandPx(cv, px + b + 1, yy, 0x000000, 150 * alpha >> 8);
          else
            BandPx(cv, px + b, yy, ink ? ink : word ? word :
                   r <= 1 ? 0xffffff : 0xeef2e4, alpha >= 256 ? -1 : alpha);
        }
      }
    }
  }
}

// Icon of the item to choose (the tiles of the original box that are not
// text, g_mt_kept), drawn as in the HUD: the black of its box becomes
// transparent, without a dark outline. Same column as in the original box,
// moved to the middle of the modern line that takes the place of the
// original line it stands on (16 pixel lines from tile row 1)
static void DrawKeptIcon(Canvas *cv, int bx, int by, int ty, int lp, int clip0, int clip1) {
  int r0 = -1;
  for (int r = 0; r < kMtBoxH && r0 < 0; r++)
    if (g_mt_kept[r])
      r0 = r;
  if (r0 < 0)
    return;
  int line = IntMin(IntMax((r0 - 1) >> 1, 0), kMtLines - 1);
  int dy = ty + line * lp + (kModernTextRows - 16) / 2 - (by + r0 * 8);
  for (int r = r0; r < kMtBoxH; r++)
    for (int c = 0; c < kMtBoxW; c++) {
      if (!(g_mt_kept[r] >> c & 1))
        continue;
      uint32 img[64];
      DecodeTile(g_mt_saved[r][c], img, 8);
      for (int i = 0; i < 64; i++) {
        uint32 col = img[i];
        int yy = by + r * 8 + (i >> 3) + dy;
        if (!col || yy < clip0 || yy >= clip1 ||
            (col >> 16 & 0xff) + (col >> 8 & 0xff) + (col & 0xff) < 40)
          continue;
        BandPx(cv, bx + c * 8 + (i & 7), yy, col & 0xffffff, -1);
      }
    }
}

void HdText_Draw(uint8 *pixels, int pitch, int width, int height, int scale) {
  // messaging_module 0: il dialogo e' appena cominciato e il messaggio non e'
  // ancora caricato (nel buffer c'e' ancora quello di prima)
  if (!HdText_ModernActive() || messaging_module == 0)
    return;
  Canvas cv = { pixels, pitch, width / scale, height / scale, scale };
  MtRebuild();
  int bri = g_hud_bri;
  // intro: il testo segue le dissolvenze delle scene
  g_hud_bri = main_module_index == 20 ? (g_zenv.ppu->forcedBlank ? 0 : g_zenv.ppu->brightness) : 15;
  // riquadro originale (come HdText_GetRect): la fascia sta al centro in
  // orizzontale e a filo del suo bordo esterno (sotto o sopra, come il gioco)
  Ppu *ppu = g_zenv.ppu;
  int off = (text_msgbox_topleft - 0x6000) & 0x3ff;
  int bx = (cv.width - 256) / 2 + (off & 31) * 8 - (ppu->bgLayer[2].hScroll & 0xff);
  int by = (off >> 5) * 8 - (ppu->bgLayer[2].vScroll & 0xff);
  // grandezza fissa per tutti i messaggi, come il riquadro originale: larga
  // quanto la riga piu' lunga del gioco (ricalcolata se cambia la lingua), alta
  // tre righe; il testo a sinistra, con le righe usate al centro in altezza
  int max_w = MtMaxWidth();
  // righe con del testo: quelle vuote in cima (cartelli che cominciano dalla
  // seconda riga) non contano, cosi' il testo resta centrato come nel gioco;
  // nelle scelte le righe della domanda restano dove sono
  int lines, first;
  Text_MeasureMessage(&lines, &first);
  if (mt_base_len[0] | mt_base_len[1] | mt_base_len[2])
    first = 0;
  // intro: righe alte come quelle originali (16 pixel), il testo occupa lo
  // stesso spazio e scorre alla stessa altezza; lettere al centro della riga
  bool intro = main_module_index == 20;
  int lp = intro ? 16 : kMtPitch, yoff = intro ? 3 : 0;
  int w = IntMax(max_w - 1, 40) + 2 * kMtPadX, h = kMtLines * lp - 3 + 2 * kMtPadY;
  int x = bx + kMtBoxW * 4 - w / 2;
  int y = (off >> 5) >= 16 ? by + kMtBoxH * 8 - 2 - h : by + 2;
  // senza fascia (telepatia) la prima riga sta dove comincia il testo originale
  if (!g_mt_border)
    x = bx + 9 - kMtPadX, y = by + 9 - kMtPadY;
  if (g_mt_border) {
    // rettangolo con gli angoli tondi, scuro e trasparente come la fascia del
    // contatore (senza bordo)
    int in[66] = { 0 };  // rientro di ogni riga (angoli), con una riga vuota sopra e sotto
    for (int yy = 0; yy < h; yy++) {
      int d = yy < kMtRadius ? kMtRadius - yy : yy >= h - kMtRadius ? yy - (h - 1 - kMtRadius) : 0;
      float dy = d - 0.5f;
      in[yy + 1] = d ? (int)(kMtRadius - sqrtf(kMtRadius * kMtRadius - dy * dy) + 0.5f) : 0;
    }
    in[0] = in[h + 1] = w;
    for (int yy = 0; yy < h; yy++) {
      int a = in[yy + 1];
      for (int xx = a; xx < w - a; xx++) {
        BandPx(&cv, x + xx, y + yy, kHdTextBandColor, kHdTextBandAlpha);
      }
    }
  }
  // righe: durante lo scorrimento salgono insieme al testo del gioco
  int ty = y + yoff + (g_mt_border ? (h - ((lines - first) * lp - 3)) / 2 - first * lp : kMtPadY) - (byte_7E1CDF & 0xf) * lp / 16;
  int clip0 = g_mt_border ? y + 2 : y, clip1 = g_mt_border ? y + h - 2 : y + h;
  for (int i = 0; i < kMtLines; i++)
    DrawModernLine(&cv, x + kMtPadX, ty + i * lp, i, clip0, clip1);
  DrawKeptIcon(&cv, bx, by, ty, lp, y, y + h);
  // triangolo bianco in basso al centro, sul bordo: il messaggio aspetta un
  // tasto (compare quando il testo e' tutto visibile, e va su e giu')
  if (Text_WaitingForKey() && !HdText_Revealing()) {
    static const uint8 kTri[4] = { 0x7f, 0x3e, 0x1c, 0x08 };
    int tx = x + w / 2 - 3, tyy = y + h - 3 + (frame_counter >> 4 & 1);
    for (int pass = 0; pass < 2; pass++)
      for (int r = 0; r < 4; r++)
        for (int c = 0; c < 7; c++)
          if (kTri[r] >> (6 - c) & 1) {
            if (pass == 0)
              BandPx(&cv, tx + c + 1, tyy + r + 1, 0x000000, 150);
            else
              BandPx(&cv, tx + c, tyy + r, r == 0 ? 0xffffff : 0xeef2e4, -1);
          }
  }
  g_hud_bri = bri;
}

// Rewind only (zelda_rtl.c Rewind_FrameIO): the letters of the modern text coming out
void HdHud_RewindIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_mt_reveal) F(g_mt_story) F(g_talk_frame)
#undef F
}

// Rewind only (zelda_rtl.c Rewind_DrawIO): the action shown, the magic bar
void HdHud_RewindDrawIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_action) F(g_magic_seen)
#undef F
}
