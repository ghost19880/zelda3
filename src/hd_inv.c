// Modern item menu (option ModernItemMenu), see hd_inv.h.
//
// Two pages over the darkened game: Items (the grid of the extended
// inventory, with the four bottles always shown in one column) and Quest
// (equipment, the dungeon items while Link is in a dungeon, pendants and
// crystals). Black panel with a thin border, rounded slots, the icons
// of the game (decoded from the HUD tiles in VRAM, as the modern HUD does)
// and the name of what the cursor is on, in capitals, centred, in one size
// for every name. Places of things Link does not have yet stay empty, without
// outlines, so they do not tell what they are. The text uses the font of the
// modern text, or the dialogue font of the game when that option is off.
//
// As in the menus of the GBA Zelda games, an arrow on each side of the panel
// shows the way to the other page, with L/R on it when those buttons are not
// used for items: then L/R are the only way to change page. When L/R hold
// items, the arrows past the edge of the page light the side arrow (the
// cursor stays on the last place) and pressing on (or A) changes page. Each
// page keeps its cursor.
// Opening and closing follow the scroll of the original menu (made shorter,
// HdInv_MenuStep): the game fades darker and the panel fades in, coming down
// a few whole pixels. The pages slide sideways.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hd_inv.h"
#include "hd_hud.h"
#include "hd_fx.h"
#include "zelda_rtl.h"
#include "nmi.h"
#include "variables.h"
#include "features.h"
#include "config.h"
#include "hud.h"
#include "hud_it.h"
#include "snes/ppu.h"
#include "util.h"
#include "messaging.h"
#include "dungeon.h"
#include "load_gfx.h"
#include "assets.h"
#include "hd_menu.h"
#include "hd_fspalace.h"
#include "hd_view.h"

// ---------------------------------------------------------------------------
// State

// The Map page (modern dungeon map) is the third page only with X for items
// (MapAsPage); otherwise the dungeon map opens by itself with X (MapScreen)
enum { kPageItems, kPageQuest, kPageMap };
enum { kSlideFrames = 10 };
enum { kOpenFrames = 12 };  // frames of the opening (232 px of scroll)
enum { kPopFrames = 8 };    // frames of the push of a side arrow

static int g_page;              // page shown
static int g_prev_page;         // page sliding out
static int g_open_page = -1;    // page to open the menu on (the map button)
static int g_map_floor;         // floor shown by the dungeon map
static int g_slide;             // frames of the page slide still to go
static int g_slide_dir;         // +1: the new page comes from the right
static int g_qcur;              // cursor of the Quest page (index in kQuest)
static int g_qfrom = -1;        // place the Quest cursor came from
static int g_arrow;             // -1/+1: cursor on the left/right arrow, 0: on the page
static int g_icur;              // free cursor of the Items page (slot), see FreeCursor
static int g_pop, g_pop_dir;    // frames of the push of the arrow of side g_pop_dir
static bool g_was_open;
static uint8 g_last_frame;
static int g_cursor_frames;     // game frames since the menu opened (cursor beat)
static uint8 g_saved_tm[2];
static bool g_tm_saved;

bool HdInv_Option(void) {
  return g_config.modern_items;
}

bool HdInv_Enabled(void) {
  return g_config.modern_items && main_module_index == 14 && submodule_index == 1 &&
         HdFx_IsPlayModule(saved_module_for_menu);
}

bool HdInv_OnSideArrow(void) {
  return HdInv_Enabled() && g_arrow != 0;
}

bool HdInv_OnMapPage(void) {
  return HdInv_Enabled() && g_page == kPageMap;
}

// A dungeon map can be opened here (as Module07_00_PlayerControl)
static bool MapAvailable(void) {
  return DungeonMap_Available();
}

// Modern dungeon map as the third page of the modern item menu: with X for
// items (the map button is then SELECT once an item is on X, see
// DidPressButtonForMap, and L/R reach the page)
static bool MapAsPage(void) {
  return g_config.modern_map && g_config.modern_items && Hud_ItemOnX() && MapAvailable();
}

static int NumPages(void) {
  return MapAsPage() ? 3 : 2;
}

bool HdInv_OpenMapPage(void) {
  if (!MapAsPage())
    return false;
  g_open_page = kPageMap;
  return true;
}

bool HdInv_MapScreen(void) {
  return g_config.modern_map && main_module_index == 14 && submodule_index == 3;
}

int HdInv_MenuStep(void) {
  return HdInv_Enabled() ? (232 + kOpenFrames - 1) / kOpenFrames : 8;
}

// 0 = closed, 1 = open (the scroll of the original menu)
static float OpenAmount(void) {
  int d = -(int16)BG3VOFS_copy2;
  return d <= 0 ? 0.0f : d >= 232 ? 1.0f : d / 232.0f;
}

// ---------------------------------------------------------------------------
// Layout (SNES pixels)

enum {
  kSlot = 26, kGap = 6, kPad = 10,
  kGridW = 6 * kSlot + 5 * kGap,   // 186: also the width of the Quest page
  kGridH = 4 * kSlot + 3 * kGap,   // 122
  // Quest page: header, 3 rows of equipment, header, the dungeon items.
  // The cursor reaches 3 pixels out of a place (Cursor) and a header is 5
  // rows high with its accents 2 rows above: kCurGap empty rows between
  // every header and the cursor, above and below
  kCurOut = 3, kCurGap = 2, kTextH = 5, kMarkH = 2,
  kHeadH = kTextH + kCurGap + kCurOut,                // 10: header to places
  kQRowGap = 5,
  kQDungeonHead = kHeadH + 3 * kSlot + 2 * kQRowGap + kCurOut + kCurGap + kMarkH,  // 105
  kPageH = kQDungeonHead + kHeadH + kSlot,            // 141
  kBarGap = 6, kBarH = 17,
  kPanelW = kGridW + 2 * kPad,
  kPanelH = kPad + kPageH + kBarGap + kBarH + kPad,
  kTabGap = 5,
  kQuestCols = 3,
  kQuestGridW = kQuestCols * kSlot + (kQuestCols - 1) * kGap,  // 90
  kArrowW = 16, kArrowH = 18,
};

// Quest page: the slots on the left and the round places on the right
typedef struct QuestPlace {
  int what;       // kHudQuest_*
  float x, y;     // centre, from the top left of the page area
  float r;        // radius of a round place, 0 = square slot
  bool dungeon;   // only shown in a dungeon
} QuestPlace;

static QuestPlace kQuest[11 + 3 + 7 + 1 + 4];
static int kQuestCount;

// Index of the first crystal in kQuest
enum { kQuestFirstCrystal = 11 + 3 };

// Places of the four swords of the Palace of the Four Swords (what - this =
// sword 0 green, 1 red, 2 blue, 3 purple), after the kHudQuest_* values
enum { kQuestFsSword0 = 0x40 };

static bool IsFsSwordPlace(int what) {
  return what >= kQuestFsSword0 && what < kQuestFsSword0 + 4;
}

// Mushroom on the Quest page: once the Magic Powder has taken its slot
// among the items (Hud_GetQuestIconTiles)
static bool QuestMushroom(void) {
  return Hud_GetQuestIconTiles(kHudQuest_Mushroom) != NULL;
}

// Built on every use: the third row of equipment has 2 places, 3 with the
// mushroom
static void BuildQuestLayout(void) {
  bool mush = QuestMushroom();
  // left part: equipment in rows of 3, 3 and 2 (centred; 3 with the
  // mushroom, first), dungeon items below
  static const struct { int what; float col; int row; } kGrid[11] = {
    { kHudQuest_Sword, 0, 0 }, { kHudQuest_Shield, 1, 0 }, { kHudQuest_Armor, 2, 0 },
    { kHudQuest_Boots, 0, 1 }, { kHudQuest_Gloves, 1, 1 }, { kHudQuest_Flippers, 2, 1 },
    { kHudQuest_MoonPearl, 0.5f, 2 }, { kHudQuest_HeartPieces, 1.5f, 2 },  // +0.5 with the mushroom
    { kHudQuest_Map, 0, 3 }, { kHudQuest_Compass, 1, 3 }, { kHudQuest_BigKey, 2, 3 },
  };
  int n = 0;
  for (int i = 0; i < 11; i++) {
    int row = kGrid[i].row;
    float top = row < 3 ? kHeadH + row * (kSlot + kQRowGap) : kQDungeonHead + kHeadH;
    float col = kGrid[i].col + (mush && row == 2 ? 0.5f : 0);
    kQuest[n++] = (QuestPlace){ kGrid[i].what, col * (kSlot + kGap) + kSlot / 2.0f,
                                top + kSlot / 2.0f, 0, row == 3 };
  }
  // right part: pendants in a triangle, crystals 2-3-2 (as the original boxes)
  float rx0 = kQuestGridW + 12, cx = (rx0 + kGridW) / 2;
  float py = kHeadH + 10;  // radius 10: the top at kHeadH
  kQuest[n++] = (QuestPlace){ kHudQuest_Pendant0, cx, py, 10 };
  kQuest[n++] = (QuestPlace){ kHudQuest_Pendant1, cx - 13, py + 19, 10 };
  kQuest[n++] = (QuestPlace){ kHudQuest_Pendant2, cx + 13, py + 19, 10 };
  // crystals 8 above the bottom of the page, as before the taller page
  float cy = kPageH - 50, dx = 19, dy = 17;
  const float kCry[7][2] = {
    { -dx / 2, 0 }, { dx / 2, 0 }, { -dx, dy }, { 0, dy }, { dx, dy }, { -dx / 2, 2 * dy }, { dx / 2, 2 * dy },
  };
  for (int i = 0; i < 7; i++)
    kQuest[n++] = (QuestPlace){ kHudQuest_Crystal0 + i, cx + kCry[i][0], cy + kCry[i][1], 8 };
  // the mushroom last, so that the places before keep their index
  kQuest[n++] = (QuestPlace){ kHudQuest_Mushroom, kSlot / 2.0f, kHeadH + 2 * (kSlot + kQRowGap) + kSlot / 2.0f, 0 };
  // the four swords of the Palace of the Four Swords in the row of the
  // dungeon items, round places spread over the whole column (the outer
  // ones touch its sides); centres on whole pixels, so that the four
  // circles are drawn alike
  for (int i = 0; i < 4; i++) {
    float r = 10, step = (kQuestGridW - 2 * r) / 3;
    kQuest[n++] = (QuestPlace){ kQuestFsSword0 + i, roundf(r + i * step),
                                kQDungeonHead + kHeadH + kSlot / 2.0f, r, true };
  }
  kQuestCount = n;
}

static bool InDungeon(void) {
  return cur_palace_index_x2 != 0xff;
}

// Map (0), compass (1) and big key (2) are found in dungeon d: in all but
// Hyrule Castle (1: map and the big key of the guard of the cell, no compass),
// the sewers up to the Sanctuary (0: a dungeon of their own for the game, what
// is found in the castle does not count there), Agahnim's Tower (4) and the
// Palace of the Four Sword (14), with none of them, as the chests and the
// sprites of the game have them. Their slots, on the Quest page and on the
// modern map, only for those
static bool DungeonHasItem(int d, int i) {
  if (d == 1)
    return i != 1;
  return d != 0 && d != 4 && d != 14;
}

static bool QuestDungeonItem(int what) {
  return what >= kHudQuest_Map && what <= kHudQuest_BigKey;
}

// Some dungeon item to have here (the header of their row)
static bool DungeonHasItems(void) {
  int d = DungeonMap_Index();
  return DungeonHasItem(d, 0) || DungeonHasItem(d, 1) || DungeonHasItem(d, 2);
}

// Pendants and crystals (header and places) appear once the game has told
// of them, by the map icons step: 3 when Sahasrahla marks the map after
// speaking of the pendants, 6 on arriving in the Dark World (his telepathic
// message on the crystals); or as soon as Link has one
static bool PendantsKnown(void) {
  return savegame_map_icons_indicator >= 3 || (link_which_pendants & 7);
}

static bool CrystalsKnown(void) {
  return savegame_map_icons_indicator >= 6 || (link_has_crystals & 0x7f);
}

static bool QuestVisible(int i) {
  int w = kQuest[i].what;
  if (IsFsSwordPlace(w))
    return FsPalace_MenuSwords();
  if (w >= kHudQuest_Pendant0 && w <= kHudQuest_Pendant2)
    return PendantsKnown();
  if (w >= kHudQuest_Crystal0 && w < kHudQuest_Crystal0 + 7)
    return CrystalsKnown();
  if (w == kHudQuest_Mushroom)
    return QuestMushroom();
  // with the modern dungeon map the dungeon items are only on the map; in
  // the Palace of the Four Swords their row shows its swords
  if (kQuest[i].dungeon && FsPalace_MenuSwords())
    return false;
  if (kQuest[i].dungeon && QuestDungeonItem(kQuest[i].what) &&
      !DungeonHasItem(DungeonMap_Index(), kQuest[i].what - kHudQuest_Map))
    return false;
  return !kQuest[i].dungeon || (InDungeon() && !g_config.modern_map);
}

// A place the cursor stops on: shown and with something in it (empty ones
// are skipped, as on the Items page)
static bool QuestOwned(int i) {
  int w = kQuest[i].what;
  if (IsFsSwordPlace(w))
    return QuestVisible(i) && (FsPalace_SwordsTaken() >> (w - kQuestFsSword0) & 1);
  return QuestVisible(i) && Hud_GetQuestIconTiles(w) != NULL;
}

// Where the cursor goes when its place is not there: the first place with
// something in it (the clothes are always there)
static int QuestFirst(void) {
  for (int i = 0; i < kQuestCount; i++)
    if (QuestOwned(i))
      return i;
  return 0;
}

// ---------------------------------------------------------------------------
// Names

// Name of what is in a bottle (HudIt_ItemBottle), from the nine of a language
static const char *BottleName(const char *const *names, int b) {
  return b >= 1 && b <= 9 ? names[b - 1] : "";
}

// Spanish: the names of the GBA version (its item menu, its dialogues and the
// list of its ending), the others as in the Spanish translation of pull
// request #2.
// Capitals without accents: the fonts have no accented capitals
static const char *const kBottlesEs[9] = {
  "SETA", "BOTELLA", "POCI\xd3N ROJA", "POCI\xd3N VERDE", "POCI\xd3N AZUL",
  "HADA", "ABEJA", "ABEJA DORADA", "POCI\xd3N DORADA",
};

static const char *ItemNameEs(int item) {
  int bottle = HudIt_ItemBottle(item);
  if (bottle >= 0)
    return BottleName(kBottlesEs, bottle);
  switch (item) {
  case 1: return link_item_bow == 2 ? "ARCO Y FLECHAS" : link_item_bow == 4 ? "FLECHAS DE PLATA" : "ARCO";
  case 2: return "BUMER\xc1N";  // the GBA calls both boomerangs so
  case 3: return "GANCHO";
  case 4: return "BOMBA";
  case 5: return link_item_mushroom != 1 ? "POLVOS M\xc1GICOS" : "SETA";
  case 6: return "CETRO DE FUEGO";
  case 7: return "CETRO DE HIELO";
  case 8: return "LLAMARADA";  // the GBA medallions
  case 9: return "HELADA";
  case 10: return "TEMBLOR";
  case 11: return "LINTERNA";
  case 12: return "MARTILLO M\xc1GICO";
  case 13: return link_item_flute != 1 ? "OCARINA" : "PALA";
  case 14: return "RED";
  case 15: return "LIBRO DE MUDORA";
  case 16: return "PALA";
  case 17: return "VARA DE SOMARIA";
  case 18: return "VARA DE BYRNA";
  case 19: return "CAPA M\xc1GICA";
  case 20: return link_item_mirror != 1 ? "ESPEJO M\xc1GICO" : "";
  }
  return "";
}

static const char *QuestNameEs(int what) {
  switch (what) {
  case kHudQuest_Sword: {
    static const char *const k[4] = { "ESPADA DEL LUCHADOR", "ESPADA MAESTRA", "ESPADA TEMPLADA", "ESPADA DE ORO" };
    int t = link_sword_type;
    return t >= 1 && t <= 4 ? k[t - 1] : "";
  }
  case kHudQuest_Shield: {
    static const char *const k[3] = { "ESCUDO DEL LUCHADOR", "ESCUDO GRANDE", "ESCUDO ESPEJO" };
    int t = link_shield_type;
    return t >= 1 && t <= 3 ? k[t - 1] : "";
  }
  case kHudQuest_Armor: {
    static const char *const k[3] = { "ROPAS VERDES", "ROPAS AZULES", "ROPAS ROJAS" };
    return k[link_armor <= 2 ? link_armor : 0];
  }
  case kHudQuest_Boots: return !link_item_boots ? "" : "ZAPATOS DE PEGASO";
  case kHudQuest_Gloves:
    if (!link_item_gloves) return "";
    return link_item_gloves >= 2 ? "GUANTE DEL TIT\xc1N" : "GUANTE DE FUERZA";
  case kHudQuest_Flippers: return !link_item_flippers ? "" : "ALETAS DE ZORA";
  case kHudQuest_MoonPearl: return !link_item_moon_pearl ? "" : "PERLA DE LA LUNA";
  case kHudQuest_HeartPieces: return "PIEZAS DE CORAZ\xd3N";
  case kHudQuest_Mushroom: return !QuestMushroom() ? "" : "SETA";
  case kHudQuest_Map: return !Hud_GetQuestIconTiles(what) ? "" : "MAPA";
  case kHudQuest_Compass: return !Hud_GetQuestIconTiles(what) ? "" : "BR\xdaJULA";
  case kHudQuest_BigKey: return !Hud_GetQuestIconTiles(what) ? "" : "LLAVE MAESTRA";
  case kHudQuest_Pendant0: return !Hud_GetQuestIconTiles(what) ? "" : "COLGANTE DE LA SABIDUR\xcd" "A";
  case kHudQuest_Pendant1: return !Hud_GetQuestIconTiles(what) ? "" : "COLGANTE DE LA FUERZA";
  case kHudQuest_Pendant2: return !Hud_GetQuestIconTiles(what) ? "" : "COLGANTE DEL VALOR";
  }
  return "";
}

// French and German: the names of the item menu of the official versions,
// the others from their dialogues (where neither has one, a name in their
// style). Latin-1 capitals: French accents and German umlauts are drawn
// above the capitals (TextMark); German capitals write the sharp s as SS
static const char *const kBottlesFr[9] = {
  "CHAMPIGNON", "FLACON", "POTION ROUGE", "POTION VERTE", "POTION BLEUE",
  "F\xc9" "E", "ABEILLE", "ABEILLE D'OR", "POTION DOR\xc9" "E",
};

static const char *const kBottlesDe[9] = {
  "FLIEGENPILZ", "FLASCHE", "LEBENSELIXIER", "ZAUBERELIXIER", "SUPERELIXIER",
  "FEE", "BIENE", "GOLDENE BIENE", "GOLD-ELIXIER",
};

static const char *ItemNameFrDe(int item) {
  bool de = HudDe_Active();
  int bottle = HudIt_ItemBottle(item);
  if (bottle >= 0)
    return BottleName(de ? kBottlesDe : kBottlesFr, bottle);
  switch (item) {
  case 1:
    if (de)
      return link_item_bow == 2 ? "PFEILE UND BOGEN" : link_item_bow == 4 ? "SILBERPFEILE" : "BOGEN";
    return link_item_bow == 2 ? "ARC ET FL\xc8" "CHES" : link_item_bow == 4 ? "FL\xc8" "CHE D'ARGENT" : "ARC";
  case 2:
    if (de)
      return link_item_boomerang == 2 ? "ZAUBER-BUMERANG" : "BUMERANG";
    return link_item_boomerang == 2 ? "BOOMERANG MAGIQUE" : "BOOMERANG";
  case 3: return de ? "ENTERHAKEN" : "GRAPPIN";
  case 4: return de ? "BOMBEN" : "BOMBE";
  case 5:
    if (link_item_mushroom != 1)
      return de ? "MAGISCHER PUDER" : "POUDRE MAGIQUE";
    return de ? "FLIEGENPILZ" : "CHAMPIGNON";
  case 6: return de ? "FEUERSTAB" : "BAGUETTE DE FEU";
  case 7: return de ? "EISSTAB" : "BAGUETTE DE GLACE";
  case 8: return de ? "FEUER-MEDAILLON" : "FLAMMES";
  case 9: return de ? "LUFT-MEDAILLON" : "\xc9" "THER";
  case 10: return de ? "ERDE-MEDAILLON" : "SECOUSSES";
  case 11: return de ? "LAMPE" : "LANTERNE";
  case 12: return de ? "HAMMER" : "MARTEAU MAGIQUE";
  case 13:
    if (link_item_flute != 1)
      return de ? "FL\xd6" "TE" : "FL\xdb" "TE";
    return de ? "SCHAUFEL" : "PELLE";
  case 14: return de ? "SCHMETTERLINGSNETZ" : "FILET \xc0 PAPILLONS";
  case 15: return de ? "BUCH MUDORA" : "LIVRE DE MUDORA";
  case 16: return de ? "SCHAUFEL" : "PELLE";
  case 17: return de ? "SOMARIA-STAB" : "CANNE DE SOMARIA";
  case 18: return de ? "BYRNA-STAB" : "CANNE DE BYRNA";
  case 19: return de ? "MAGISCHER UMHANG" : "CAPE MAGIQUE";
  case 20: return link_item_mirror != 1 ? (de ? "ZAUBERSPIEGEL" : "MIROIR MAGIQUE") : "";
  }
  return "";
}

static const char *QuestNameFrDe(int what) {
  bool de = HudDe_Active();
  switch (what) {
  case kHudQuest_Sword: {
    static const char *const kFr[4] = { "\xc9" "P\xc9" "E DU GUERRIER", "EXCALIBUR", "\xc9" "P\xc9" "E TREMP\xc9" "E", "\xc9" "P\xc9" "E D'OR" };
    static const char *const kDe[4] = { "KRIEGERS SCHWERT", "MASTER-SCHWERT", "SILBER-SCHWERT", "GOLDENES SCHWERT" };
    int t = link_sword_type;
    return t >= 1 && t <= 4 ? (de ? kDe : kFr)[t - 1] : "";
  }
  case kHudQuest_Shield: {
    static const char *const kFr[3] = { "BOUCLIER DU GUERRIER", "BOUCLIER ROUGE", "BOUCLIER MIROIR" };
    static const char *const kDe[3] = { "K\xc4" "MPFERSCHILD", "ROTER SCHILD", "SPIEGELSCHILD" };
    int t = link_shield_type;
    return t >= 1 && t <= 3 ? (de ? kDe : kFr)[t - 1] : "";
  }
  case kHudQuest_Armor: {
    static const char *const kFr[3] = { "TUNIQUE VERTE", "COTTE DE MAILLES BLEUE", "COTTE DE MAILLES ROUGE" };
    static const char *const kDe[3] = { "GR\xdc" "NE R\xdc" "STUNG", "BLAUE R\xdc" "STUNG", "ROTE R\xdc" "STUNG" };
    return (de ? kDe : kFr)[link_armor <= 2 ? link_armor : 0];
  }
  case kHudQuest_Boots: return !link_item_boots ? "" : de ? "PEGASUS-STIEFEL" : "BOTTES DE P\xc9" "GASE";
  case kHudQuest_Gloves:
    if (!link_item_gloves) return "";
    if (link_item_gloves >= 2)
      return de ? "TITANENHANDSCHUH" : "MOUFLE DU TITAN";
    return de ? "KRAFTHANDSCHUH" : "GANT DE LA PUISSANCE";
  case kHudQuest_Flippers: return !link_item_flippers ? "" : de ? "ZORAS FLOSSEN" : "PALMES DE ZORA";
  case kHudQuest_MoonPearl: return !link_item_moon_pearl ? "" : de ? "MONDPERLE" : "PERLE DE LUNE";
  case kHudQuest_HeartPieces: return de ? "HERZTEILE" : "FRAGMENTS DE COEUR";
  case kHudQuest_Mushroom: return !QuestMushroom() ? "" : de ? "FLIEGENPILZ" : "CHAMPIGNON";
  case kHudQuest_Map: return !Hud_GetQuestIconTiles(what) ? "" : de ? "KARTE" : "PLAN";
  case kHudQuest_Compass: return !Hud_GetQuestIconTiles(what) ? "" : de ? "KOMPASS" : "BOUSSOLE";
  case kHudQuest_BigKey: return !Hud_GetQuestIconTiles(what) ? "" : de ? "GROSSER SCHL\xdc" "SSEL" : "GRANDE CL\xc9";
  case kHudQuest_Pendant0: return !Hud_GetQuestIconTiles(what) ? "" : de ? "AMULETT DER WEISHEIT" : "PENDENTIF DE SAGESSE";
  case kHudQuest_Pendant1: return !Hud_GetQuestIconTiles(what) ? "" : de ? "AMULETT DER ST\xc4" "RKE" : "PENDENTIF DU POUVOIR";
  case kHudQuest_Pendant2: return !Hud_GetQuestIconTiles(what) ? "" : de ? "AMULETT DES MUTES" : "PENDENTIF DU COURAGE";
  }
  return "";
}

static const char *const kBottlesEn[9] = {
  "MUSHROOM", "BOTTLE", "LIFE MEDICINE", "MAGIC MEDICINE", "CURE-ALL MEDICINE",
  "FAIRY", "BEE", "GOLDEN BEE", "GOLD MEDICINE",
};

static const char *ItemNameEn(int item) {
  int bottle = HudIt_ItemBottle(item);
  if (bottle >= 0)
    return BottleName(kBottlesEn, bottle);
  switch (item) {
  case 1: return link_item_bow == 2 ? "BOW AND ARROWS" : link_item_bow == 4 ? "BOW AND SILVER ARROWS" : "BOW";
  case 2: return link_item_boomerang == 2 ? "MAGICAL BOOMERANG" : "BOOMERANG";
  case 3: return "HOOKSHOT";
  case 4: return "BOMB";
  case 5: return link_item_mushroom != 1 ? "MAGIC POWDER" : "MUSHROOM";
  case 6: return "FIRE ROD";
  case 7: return "ICE ROD";
  case 8: return "BOMBOS MEDALLION";
  case 9: return "ETHER MEDALLION";
  case 10: return "QUAKE MEDALLION";
  case 11: return "LAMP";
  case 12: return "MAGIC HAMMER";
  case 13: return link_item_flute != 1 ? "FLUTE" : "SHOVEL";
  case 14: return "BUG-CATCHING NET";
  case 15: return "BOOK OF MUDORA";
  case 16: return "SHOVEL";
  case 17: return "CANE OF SOMARIA";
  case 18: return "CANE OF BYRNA";
  case 19: return "MAGIC CAPE";
  case 20: return link_item_mirror != 1 ? "MAGIC MIRROR" : "";
  }
  return "";
}

// Name of an item, in one line
static void ItemName(int item, char *out, int size) {
  const char *s = HudIt_Active() ? HudIt_ItemNameFor(item) : HudEs_Active() ? ItemNameEs(item) :
                  HudFr_Active() || HudDe_Active() ? ItemNameFrDe(item) : ItemNameEn(item);
  int n = 0;
  for (; *s && n < size - 1; s++)
    out[n++] = *s == '\n' ? ' ' : *s;
  out[n] = 0;
}

// The four swords of the Palace of the Four Swords: its sword (the name of
// the palace) and the colour
static const char *FsSwordName(int i) {
  static const char *const kIt[4] = { "QUADRISPADA VERDE", "QUADRISPADA ROSSA", "QUADRISPADA BLU", "QUADRISPADA VIOLA" };
  static const char *const kEn[4] = { "GREEN FOUR SWORD", "RED FOUR SWORD", "BLUE FOUR SWORD", "PURPLE FOUR SWORD" };
  static const char *const kEs[4] = {
    "ESPADA CU\xc1" "DRUPLE VERDE", "ESPADA CU\xc1" "DRUPLE ROJA",
    "ESPADA CU\xc1" "DRUPLE AZUL", "ESPADA CU\xc1" "DRUPLE VIOLETA",
  };
  static const char *const kFr[4] = {
    "\xc9" "P\xc9" "E DE QUATRE VERTE", "\xc9" "P\xc9" "E DE QUATRE ROUGE",
    "\xc9" "P\xc9" "E DE QUATRE BLEUE", "\xc9" "P\xc9" "E DE QUATRE VIOLETTE",
  };
  static const char *const kDe[4] = {
    "GR\xdc" "NES SCHWERT DER VIER", "ROTES SCHWERT DER VIER",
    "BLAUES SCHWERT DER VIER", "VIOLETTES SCHWERT DER VIER",
  };
  return (HudIt_Active() ? kIt : HudEs_Active() ? kEs : HudFr_Active() ? kFr : HudDe_Active() ? kDe : kEn)[i & 3];
}

static const char *QuestName(int what) {
  if (IsFsSwordPlace(what))
    return FsSwordName(what - kQuestFsSword0);
  if (HudEs_Active())
    return QuestNameEs(what);
  if (HudFr_Active() || HudDe_Active())
    return QuestNameFrDe(what);
  bool it = HudIt_Active();
  switch (what) {
  case kHudQuest_Sword: {
    static const char *const kIt[4] = { "SPADA DEL GUERRIERO", "SPADA SUPREMA", "SPADA TEMPRATA", "SPADA D'ORO" };
    static const char *const kEn[4] = { "FIGHTER'S SWORD", "MASTER SWORD", "TEMPERED SWORD", "GOLDEN SWORD" };
    int t = link_sword_type;
    return t >= 1 && t <= 4 ? (it ? kIt : kEn)[t - 1] : "";
  }
  case kHudQuest_Shield: {
    static const char *const kIt[3] = { "SCUDO DEL GUERRIERO", "SCUDO ROSSO", "SCUDO SPECCHIO" };
    static const char *const kEn[3] = { "FIGHTER'S SHIELD", "RED SHIELD", "MIRROR SHIELD" };
    int t = link_shield_type;
    return t >= 1 && t <= 3 ? (it ? kIt : kEn)[t - 1] : "";
  }
  case kHudQuest_Armor: {
    static const char *const kIt[3] = { "ABITI VERDI", "CORAZZA BLU", "CORAZZA ROSSA" };
    static const char *const kEn[3] = { "GREEN CLOTHES", "BLUE MAIL", "RED MAIL" };
    return (it ? kIt : kEn)[link_armor <= 2 ? link_armor : 0];
  }
  case kHudQuest_Boots: return !link_item_boots ? "" : it ? "CALZARI DI PEGASO" : "PEGASUS SHOES";
  case kHudQuest_Gloves:
    if (!link_item_gloves) return "";
    return link_item_gloves >= 2 ? (it ? "BRACCIALI DEL TITANO" : "TITAN'S MITT") : (it ? "GUANTI DELLA FORZA" : "POWER GLOVE");
  case kHudQuest_Flippers: return !link_item_flippers ? "" : it ? "PINNE DI ZORA" : "ZORA'S FLIPPERS";
  case kHudQuest_MoonPearl: return !link_item_moon_pearl ? "" : it ? "PERLA LUNARE" : "MOON PEARL";
  case kHudQuest_HeartPieces: return it ? "FRAMMENTI DI CUORE" : "PIECES OF HEART";
  case kHudQuest_Mushroom: return !QuestMushroom() ? "" : it ? "FUNGO" : "MUSHROOM";
  case kHudQuest_Map: return !Hud_GetQuestIconTiles(what) ? "" : it ? "MAPPA" : "MAP";
  case kHudQuest_Compass: return !Hud_GetQuestIconTiles(what) ? "" : it ? "BUSSOLA" : "COMPASS";
  case kHudQuest_BigKey: return !Hud_GetQuestIconTiles(what) ? "" : it ? "GRANDE CHIAVE" : "BIG KEY";
  // bits of link_which_pendants: 1 Tower of Hera, 2 Desert Palace, 4 Eastern Palace
  case kHudQuest_Pendant0: return !Hud_GetQuestIconTiles(what) ? "" : it ? "AMULETO DELLA SAGGEZZA" : "PENDANT OF WISDOM";
  case kHudQuest_Pendant1: return !Hud_GetQuestIconTiles(what) ? "" : it ? "AMULETO DELLA FORZA" : "PENDANT OF POWER";
  case kHudQuest_Pendant2: return !Hud_GetQuestIconTiles(what) ? "" : it ? "AMULETO DEL CORAGGIO" : "PENDANT OF COURAGE";
  }
  return "";
}

// Crystals: all named after their dungeon ("Crystal <dungeon>") when every
// one of those names fits in the name bar, otherwise all "Crystal <n>" (the
// number of the dungeon). d: dungeon index (cur_palace_index_x2 / 2)
static const char *const kCrystalIt[13] = {
  [5] = "CRISTALLO DEDALO D'ACQUA", [6] = "CRISTALLO PALAZZO CUPO",
  [7] = "CRISTALLO MALAPALUDE", [8] = "CRISTALLO BOSCO D'OSSA",
  [9] = "CRISTALLO FORTE GHIACCIO", [11] = "CRISTALLO TANA DEI LADRONI",
  [12] = "CRISTALLO ROCCA TARTARUGA",
};
static const char *const kCrystalEn[13] = {
  [5] = "SWAMP PALACE CRYSTAL", [6] = "DARK PALACE CRYSTAL",
  [7] = "MISERY MIRE CRYSTAL", [8] = "SKULL WOODS CRYSTAL",
  [9] = "ICE PALACE CRYSTAL", [11] = "THIEVES' TOWN CRYSTAL",
  [12] = "TURTLE ROCK CRYSTAL",
};
static const char *const kCrystalEs[13] = {
  [5] = "CRISTAL RUINAS DEL PANTANO", [6] = "CRISTAL PALACIO OSCURO",
  [7] = "CRISTAL GRUTA DE LAS MARISMAS", [8] = "CRISTAL BOSQUE DE OSAMENTAS",
  [9] = "CRISTAL PALACIO DEL HIELO", [11] = "CRISTAL CUEVA DE LOS BANDIDOS",
  [12] = "CRISTAL ROCA DE LA TORTUGA",
};
// French and German: the dungeon names of the options menu (HdMenu_DungeonName)
static const char *const kCrystalFr[13] = {
  [5] = "CRISTAL PALAIS DU MARAIS", [6] = "CRISTAL PALAIS DES T\xc9" "N\xc8" "BRES",
  [7] = "CRISTAL BOURBIER SOUFFRANCE", [8] = "CRISTAL FOR\xca" "T DE SQUELETTES",
  [9] = "CRISTAL PALAIS DE GLACE", [11] = "CRISTAL VILLAGE DES BANDITS",
  [12] = "CRISTAL ROCHER DE LA TORTUE",
};
static const char *const kCrystalDe[13] = {
  [5] = "KRISTALL SUMPFPALAST", [6] = "KRISTALL PALAST DER DUNKELHEIT",
  [7] = "KRISTALL W\xdc" "STENSEE", [8] = "KRISTALL SKELETTWALD",
  [9] = "KRISTALL EISPALAST", [11] = "KRISTALL DRACHENSTATUE",
  [12] = "KRISTALL SCHILDKR\xd6" "TENFELSEN",
};
static const uint8 kCrystalNumber[13] = { [5] = 2, [6] = 1, [7] = 6, [8] = 3, [9] = 5, [11] = 4, [12] = 7 };

static bool NameFits(const char *name);

static void CrystalName(int what, char *out, int size) {
  out[0] = 0;
  if (!Hud_GetQuestIconTiles(what))
    return;
  bool it = HudIt_Active(), es = HudEs_Active(), fr = HudFr_Active(), de = HudDe_Active();
  const char *const *names = it ? kCrystalIt : es ? kCrystalEs : fr ? kCrystalFr : de ? kCrystalDe : kCrystalEn;
  bool all_fit = true;
  for (int d = 5; d < 13; d++)
    if (names[d] && !NameFits(names[d]))
      all_fit = false;
  int bit = 1 << (what - kHudQuest_Crystal0);
  for (int d = 5; d < 13; d++)
    if (kDungeonCrystalPendantBit[d] == bit && kCrystalNumber[d]) {
      if (all_fit)
        snprintf(out, size, "%s", names[d]);
      else
        snprintf(out, size, it ? "CRISTALLO %d" : es || fr ? "CRISTAL %d" : de ? "KRISTALL %d" : "CRYSTAL %d", kCrystalNumber[d]);
      return;
    }
}

// The longest names of each language, for the one size of the name bar
static const char *const kLongestIt[] = {
  "ARCO E FRECCE D'ARGENTO", "BACCHETTA DEL GHIACCIO", "AMULETO DELLA SAGGEZZA",
  "RETINO PER FARFALLE", "POZIONE CURATUTTO", "BRACCIALI DEL TITANO",
};
static const char *const kLongestEn[] = {
  "BOW AND SILVER ARROWS", "PENDANT OF WISDOM", "PENDANT OF COURAGE",
  "BUG-CATCHING NET", "MAGICAL BOOMERANG", "FIGHTER'S SHIELD",
};
static const char *const kLongestEs[] = {
  "FLECHAS DE PLATA", "PIEZAS DE CORAZ\xd3N", "COLGANTE DE LA SABIDUR\xcd" "A",
  "ROPAS AZULES", "ESPADA DEL LUCHADOR", "ESCUDO DEL LUCHADOR",
};
static const char *const kLongestFr[] = {
  "COTTE DE MAILLES BLEUE", "COTTE DE MAILLES ROUGE", "PENDENTIF DE SAGESSE",
  "PENDENTIF DU COURAGE", "GANT DE LA PUISSANCE", "BOUCLIER DU GUERRIER",
};
static const char *const kLongestDe[] = {
  "AMULETT DER WEISHEIT", "SCHMETTERLINGSNETZ", "SILBER-SCHWERT",
  "AMULETT DER ST\xc4" "RKE", "AMULETT DES MUTES", "TITANENHANDSCHUH",
};

// ---------------------------------------------------------------------------
// Drawing at the output resolution

typedef struct Dst {
  uint8 *pixels;
  int pitch, width, height, s;
  int cx0, cy0, cx1, cy1;  // clip (output pixels)
  float alpha;
} Dst;

static Dst g_d;

static void Blend(int x, int y, uint32 col, float a) {
  a *= g_d.alpha;
  if (a <= 0.0f || x < g_d.cx0 || y < g_d.cy0 || x >= g_d.cx1 || y >= g_d.cy1)
    return;
  uint32 *p = (uint32 *)(g_d.pixels + y * g_d.pitch) + x;
  if (a >= 1.0f) {
    *p = (col & 0xffffff) | 0x02000000;  // alpha 2 = HUD: the shader leaves it
    return;
  }
  uint32 c = *p;
  int k = (int)(a * 256);
  int r = (c >> 16 & 0xff) + (((int)(col >> 16 & 0xff) - (int)(c >> 16 & 0xff)) * k >> 8);
  int g = (c >> 8 & 0xff) + (((int)(col >> 8 & 0xff) - (int)(c >> 8 & 0xff)) * k >> 8);
  int b = (c & 0xff) + (((int)(col & 0xff) - (int)(c & 0xff)) * k >> 8);
  *p = (a >= 0.5f ? 0x02000000 : (c & 0xff000000)) | r << 16 | g << 8 | b;
}

// Signed distance of a rounded rectangle (output pixels)
static float RRDist(float px, float py, float x, float y, float w, float h, float r) {
  float qx = fabsf(px - (x + w * 0.5f)) - (w * 0.5f - r), qy = fabsf(py - (y + h * 0.5f)) - (h * 0.5f - r);
  float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
  float in = qx > qy ? qx : qy;
  return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - r;
}

// Rounded rectangle in SNES pixels: filled (t = 0) or its outline t thick.
// col2 != col: vertical gradient from col (top) to col2 (bottom)
static void RoundRect(float x, float y, float w, float h, float r, float t, uint32 col, uint32 col2, float a) {
  float s = (float)g_d.s;
  x *= s, y *= s, w *= s, h *= s, r *= s, t *= s;
  int x0 = (int)floorf(x - t - 1), y0 = (int)floorf(y - t - 1), x1 = (int)ceilf(x + w + t + 1), y1 = (int)ceilf(y + h + t + 1);
  x0 = IntMax(x0, g_d.cx0), y0 = IntMax(y0, g_d.cy0), x1 = IntMin(x1, g_d.cx1), y1 = IntMin(y1, g_d.cy1);
  for (int yy = y0; yy < y1; yy++) {
    uint32 c = col;
    if (col2 != col) {
      float f = (yy - y) / (h > 1 ? h : 1);
      f = f < 0 ? 0 : f > 1 ? 1 : f;
      int k = (int)(f * 256);
      c = 0;
      for (int sh = 0; sh <= 16; sh += 8) {
        int a0 = col >> sh & 0xff, a1 = col2 >> sh & 0xff;
        c |= (uint32)(a0 + ((a1 - a0) * k >> 8)) << sh;
      }
    }
    for (int xx = x0; xx < x1; xx++) {
      float d = RRDist(xx + 0.5f, yy + 0.5f, x, y, w, h, r);
      if (t > 0)
        d = fabsf(d) - t * 0.5f;
      float cov = 0.5f - d;
      if (cov > 0)
        Blend(xx, yy, c, a * (cov > 1 ? 1 : cov));
    }
  }
}

static void Circle(float cx, float cy, float r, float t, uint32 col, float a) {
  RoundRect(cx - r, cy - r, 2 * r, 2 * r, r, t, col, col, a);
}

// One SNES pixel at (x, y) (output pixels of its top left corner)
static void Block(int x, int y, int size, uint32 col, float a) {
  for (int yy = 0; yy < size; yy++)
    for (int xx = 0; xx < size; xx++)
      Blend(x + xx, y + yy, col, a);
}

// ---------------------------------------------------------------------------
// Icons from the HUD tiles (as in hd_hud.c)

static void DecodeTile(uint16 entry, uint32 *out, int stride) {
  Ppu *ppu = g_zenv.ppu;
  // over the dungeon map module the HUD colours are the map's
  // (hud_palette 1): the game's ones (hud_palette 0) from the ROM
  const uint16 *cg = HdInv_MapScreen() ? kHudPalData : ppu->cgram;
  int tile = entry & 0x3ff, pal = entry >> 10 & 7;
  bool hf = entry & 0x4000, vf = entry & 0x8000;
  uint16 base = ppu->bgLayer[2].tileAdr + tile * 8;
  for (int r = 0; r < 8; r++) {
    uint16 w = ppu->vram[(base + (vf ? 7 - r : r)) & 0x7fff];
    for (int c = 0; c < 8; c++) {
      int bit = hf ? c : 7 - c;
      int v = (w >> bit & 1) | (w >> (8 + bit) & 1) << 1;
      out[r * stride + c] = v ? (HdFx_Bgr15ToRgb(cg[pal * 4 + v]) | 0xff000000) : 0;
    }
  }
}

// 16x16 icon centred on (cx, cy) (SNES pixels, the centre of its visible
// pixels), with a dark outline of one pixel as in the modern HUD
static void DecodeIcon(const uint16 *t, uint32 *img) {
  DecodeTile(t[0], img, 16);
  DecodeTile(t[1], img + 8, 16);
  DecodeTile(t[2], img + 8 * 16, 16);
  DecodeTile(t[3], img + 8 * 16 + 8, 16);
}

// 16x16 picture (0 = transparent) centred on (cx, cy) with the outline. The
// black of the picture next to its outside is its outline (drawn with ours);
// the black inside it (the armour) shows the background of the menu
// clip > 0: the outline is drawn only within that distance of (cx, cy), so
// that the outline of a long picture in a round place (the diagonal swords)
// does not cover its grey and dent the circle
static void DrawIconImgClip(const uint32 *src, float cx, float cy, float clip) {
  // img: the pixels drawn, without any black (also the black around the
  // picture in its tiles)
  uint32 img[16 * 16];
  uint8 dark[16 * 16];
  int bx0 = 16, by0 = 16, bx1 = -1, by1 = -1;
  for (int i = 0; i < 256; i++) {
    uint32 c = src[i];
    // black: also the near black of the icon colours (0x15-0x17)
    dark[i] = c && (c >> 16 & 0xff) < 0x20 && (c >> 8 & 0xff) < 0x20 && (c & 0xff) < 0x20;
    img[i] = dark[i] ? 0 : c;
    if (img[i]) {
      int x = i & 15, y = i >> 4;
      bx0 = IntMin(bx0, x), bx1 = IntMax(bx1, x), by0 = IntMin(by0, y), by1 = IntMax(by1, y);
    }
  }
  if (bx1 < 0)
    return;
  // outside (18x18 with a border): from the border through the empty
  // pixels and the black ones not touching a colour; the black touching a
  // colour is a wall, and the outline when it touches the outside
  uint8 out[18 * 18] = {0}, edge[18 * 18];
  int stack[18 * 18], sp = 0;
  out[0] = 1, stack[sp++] = 0;
  while (sp) {
    int p = stack[--sp], r = p / 18 - 1, c = p % 18 - 1;
    for (int k = 0; k < 4; k++) {
      int rr = r + (k == 0) - (k == 1), cc = c + (k == 2) - (k == 3);
      if (rr < -1 || rr > 16 || cc < -1 || cc > 16 || out[(rr + 1) * 18 + cc + 1])
        continue;
      if (rr >= 0 && rr < 16 && cc >= 0 && cc < 16) {
        int i = rr * 16 + cc;
        if (img[i])
          continue;
        if (dark[i] && ((cc > 0 && img[i - 1]) || (cc < 15 && img[i + 1]) ||
                        (rr > 0 && img[i - 16]) || (rr < 15 && img[i + 16])))
          continue;
      }
      out[(rr + 1) * 18 + cc + 1] = 1, stack[sp++] = (rr + 1) * 18 + cc + 1;
    }
  }
  memcpy(edge, out, sizeof(edge));
  for (int i = 0; i < 256; i++)
    if (dark[i] && !out[(i / 16 + 1) * 18 + i % 16 + 1]) {
      int p = (i / 16 + 1) * 18 + i % 16 + 1;
      edge[p] = out[p - 1] || out[p + 1] || out[p - 18] || out[p + 18];
    }
  int s = g_d.s;
  // top left of the icon, on whole SNES pixels of the panel
  int ox = (int)floorf((cx - (bx0 + bx1 + 1) * 0.5f) * s + 0.5f);
  int oy = (int)floorf((cy - (by0 + by1 + 1) * 0.5f) * s + 0.5f);
  for (int r = -1; r <= 16; r++)
    for (int c = -1; c <= 16; c++) {
      if (!edge[(r + 1) * 18 + c + 1])
        continue;
      bool near = false;
      for (int k = 0; k < 4 && !near; k++) {
        int rr = r + (k == 0) - (k == 1), cc = c + (k == 2) - (k == 3);
        near = rr >= 0 && rr < 16 && cc >= 0 && cc < 16 && img[rr * 16 + cc];
      }
      if (near && clip > 0) {
        float dx = (ox + (c + 0.5f) * s) / s - cx, dy = (oy + (r + 0.5f) * s) / s - cy;
        near = dx * dx + dy * dy <= clip * clip;
      }
      if (near)
        Block(ox + c * s, oy + r * s, s, 0x181418, 1);
    }
  for (int i = 0; i < 256; i++)
    if (img[i])
      Block(ox + (i & 15) * s, oy + (i >> 4) * s, s, img[i], 1);
}

static void DrawIconImg(const uint32 *src, float cx, float cy) {
  DrawIconImgClip(src, cx, cy, 0);
}

static void DrawIcon(const uint16 *t, float cx, float cy) {
  uint32 img[16 * 16];
  DecodeIcon(t, img);
  DrawIconImg(img, cx, cy);
}

// ---------------------------------------------------------------------------
// Text

// Marks of the accented capitals
enum { kMarkNone, kMarkAcute, kMarkGrave, kMarkCircumflex, kMarkDiaeresis, kMarkCedilla };

// Accented capitals (Latin-1) of Spanish, French and German: the capital
// without the mark, and the mark (*mark). The fonts of the names have none:
// the mark is drawn above (the cedilla below), TextMark
static char AccentBase(char ch, int *mark) {
  static const char kFrom[] = "\xc1\xc9\xcd\xd3\xda" "\xc0\xc8\xd9" "\xc2\xca\xce\xd4\xdb" "\xc4\xcb\xcf\xd6\xdc" "\xc7";
  static const char kTo[] = "AEIOU" "AEU" "AEIOU" "AEIOU" "C";
  static const uint8 kMark[] = {
    kMarkAcute, kMarkAcute, kMarkAcute, kMarkAcute, kMarkAcute,
    kMarkGrave, kMarkGrave, kMarkGrave,
    kMarkCircumflex, kMarkCircumflex, kMarkCircumflex, kMarkCircumflex, kMarkCircumflex,
    kMarkDiaeresis, kMarkDiaeresis, kMarkDiaeresis, kMarkDiaeresis, kMarkDiaeresis,
    kMarkCedilla,
  };
  const char *p = ch ? strchr(kFrom, ch) : NULL;
  *mark = p ? kMark[p - kFrom] : kMarkNone;
  return p ? kTo[p - kFrom] : ch;
}

// Code of a character in the dialogue alphabet (modern font and game font)
static int FontCode(char ch) {
  int mark;
  ch = AccentBase(ch, &mark);
  if ((uint8)ch == 0xd1) return 110;  // N with a tilde (modern font)
  if (ch >= 'A' && ch <= 'Z') return ch - 'A';
  if (ch >= 'a' && ch <= 'z') return 26 + ch - 'a';
  if (ch >= '0' && ch <= '9') return 52 + ch - '0';
  switch (ch) {
  case '!': return 62;
  case '?': return 63;
  case '-': return 64;
  case '.': return 65;
  case ',': return 66;
  case '\'': return 81;
  }
  return -1;
}

enum { kSpaceW = 3 };

// Code of a character in the game font of the loaded language (the Spanish
// one has other codes), -1 if it has none (drawn as a space)
static int GameCode(char ch) {
  return HdText_GameCode(FontCode(ch));
}

// Modern text off: the dialogue font of the game (16 rows, 2 bits a pixel)
static const uint8 *g_gf_data, *g_gf_width;
static int g_gf_count, g_gf_top, g_gf_h;

// Loads the game font and finds the rows its capitals use (with the shadow)
static bool GameFontLoad(void) {
  MemBlk data = FindIndexInMemblk(g_zenv.dialogue_font_blk, 0);
  MemBlk width = FindIndexInMemblk(g_zenv.dialogue_font_blk, 1);
  if (!data.ptr || !width.ptr || width.size < 26)
    return false;
  if (data.ptr != g_gf_data) {
    g_gf_data = data.ptr, g_gf_width = width.ptr, g_gf_count = (int)width.size;
    int top = 16, bottom = -1;
    for (int c = 0; c < 26; c++)
      for (int r = 0; r < 16 && HdText_GameCode(c) == c; r++)
        for (int i = 0; i < 8; i++)
          if (HdFx_GameGlyphPixel(g_gf_data, c, r, i))
            top = IntMin(top, r), bottom = IntMax(bottom, r);
    g_gf_top = bottom >= 0 ? top : 0;
    g_gf_h = bottom >= 0 ? bottom - top + 1 : 16;
  }
  return true;
}

static bool UseGameFont(void) {
  return !g_config.modern_text && GameFontLoad();
}

// Advance of a character of the game font (code < 0: a space)
static int GameAdvance(int code) {
  if (code < 0)
    return g_gf_count > 89 && g_gf_width[89] ? g_gf_width[89] : 4;
  return code < g_gf_count ? IntMin(g_gf_width[code], 8) : 0;
}

// Height of the capitals in font pixels
static int TextH(void) {
  return UseGameFont() ? g_gf_h : 7;
}

// Width in font pixels
static int TextW(const char *s) {
  int w = 0;
  if (UseGameFont()) {
    for (; *s; s++)
      w += GameAdvance(GameCode(*s));
    return w ? w - 1 : 0;
  }
  for (; *s; s++) {
    const uint16 *bits;
    int gw = FontCode(*s) >= 0 ? HdText_ModernGlyph(FontCode(*s), &bits) : 0;
    w += (gw ? gw : kSpaceW) + 1;
  }
  return w ? w - 1 : 0;
}

// The mark of a capital gw font pixels wide at x, h high: the acute accent
// two pixels leaning right, one row above the capital left free; the grave
// accent the same leaning left, the circumflex a pixel over two, the
// diaeresis two pixels side by side; the cedilla two pixels under the
// capital, leaning left
static void TextMark(int x, int y, int gw, int h, int mark, int fp, uint32 col) {
  int c = gw / 2;
  switch (mark) {
  case kMarkAcute:
    Block(x + (c + 1) * fp, y - 3 * fp, fp, col, 1);
    Block(x + c * fp, y - 2 * fp, fp, col, 1);
    break;
  case kMarkGrave:
    Block(x + (c - 1) * fp, y - 3 * fp, fp, col, 1);
    Block(x + c * fp, y - 2 * fp, fp, col, 1);
    break;
  case kMarkCircumflex:
    Block(x + c * fp, y - 3 * fp, fp, col, 1);
    Block(x + (c - 1) * fp, y - 2 * fp, fp, col, 1);
    Block(x + (c + 1) * fp, y - 2 * fp, fp, col, 1);
    break;
  case kMarkDiaeresis:
    Block(x + (c - 1) * fp, y - 2 * fp, fp, col, 1);
    Block(x + (c + 1) * fp, y - 2 * fp, fp, col, 1);
    break;
  case kMarkCedilla:
    Block(x + c * fp, y + h * fp, fp, col, 1);
    Block(x + (c - 1) * fp, y + (h + 1) * fp, fp, col, 1);
    break;
  }
}

// Text with font pixels of fp output pixels, top left of the capitals at
// (x, y) output pixels. Game font: only the body of the letters (its color
// 1, the dark outline of the dialogues, is left out)
static void Text(const char *s, int x, int y, int fp, uint32 col) {
  if (UseGameFont()) {
    for (; *s; s++) {
      int code = GameCode(*s), mark;
      AccentBase(*s, &mark);
      if (mark && code >= 0)
        TextMark(x, y, GameAdvance(code) - 1, g_gf_h, mark, fp, col);
      if (code >= 0 && code < g_gf_count)
        for (int r = 0; r < g_gf_h; r++)
          for (int i = 0; i < 8; i++) {
            int v = HdFx_GameGlyphPixel(g_gf_data, code, g_gf_top + r, i);
            if (v >= 2)
              Block(x + i * fp, y + r * fp, fp, col, 1);
          }
      x += GameAdvance(code) * fp;
    }
    return;
  }
  for (; *s; s++) {
    const uint16 *bits;
    int code = FontCode(*s), gw = code >= 0 ? HdText_ModernGlyph(code, &bits) : 0;
    if (!gw) {
      x += (kSpaceW + 1) * fp;
      continue;
    }
    int mark;
    AccentBase(*s, &mark);
    if (mark)
      TextMark(x, y, gw, 7, mark, fp, col);
    for (int r = 0; r < 9; r++)
      for (int c = 0; c < gw; c++)
        if (bits[r] >> (gw - 1 - c) & 1)
          Block(x + c * fp, y + r * fp, fp, col, 1);
    x += (gw + 1) * fp;
  }
}

// Small capitals of the inventory headers (3x5, HudIt_SmallGlyph), with
// digits and '^' for the degree sign of the Italian floors (1°P)
static const char *const *SmallGlyph(char c) {
  static const char *const kDigit[10][5] = {
    { "###", "#.#", "#.#", "#.#", "###" }, { ".#.", "##.", ".#.", ".#.", "###" },
    { "##.", "..#", ".#.", "#..", "###" }, { "##.", "..#", ".#.", "..#", "##." },
    { "#.#", "#.#", "###", "..#", "..#" }, { "###", "#..", "##.", "..#", "##." },
    { ".##", "#..", "###", "#.#", "###" }, { "###", "..#", ".#.", ".#.", ".#." },
    { "###", "#.#", "###", "#.#", "###" }, { "###", "#.#", "###", "..#", "##." },
  };
  static const char *const kDegree[5] = { "##", "##", "..", "..", ".." };
  static const char *const kHyphen[5] = { "..", "..", "##", "..", ".." };
  if (c >= '0' && c <= '9')
    return kDigit[c - '0'];
  if (c == '^')
    return kDegree;
  if (c == '-')
    return kHyphen;
  int mark;
  return HudIt_SmallGlyph(AccentBase(c, &mark));
}

static int SmallW(const char *s) {
  int w = 0;
  for (; *s; s++) {
    const char *const *g = SmallGlyph(*s);
    w += (g ? (int)strlen(g[0]) : 3) + 1;
  }
  return w ? w - 1 : 0;
}

// The mark of an accented small capital (AccentBase) w pixels wide, in the
// row above it (the cedilla under it)
static void SmallMark(int ox, int oy, int w, int mark, int s_, uint32 col) {
  int c = w / 2, y = mark == kMarkCedilla ? oy + 5 * s_ : oy - 2 * s_;
  switch (mark) {
  case kMarkAcute: Block(ox + IntMin(c + 1, w - 1) * s_, y, s_, col, 1); break;
  case kMarkGrave: Block(ox + IntMax(c - 1, 0) * s_, y, s_, col, 1); break;
  case kMarkCircumflex:
  case kMarkCedilla: Block(ox + c * s_, y, s_, col, 1); break;
  case kMarkDiaeresis:
    Block(ox + IntMax(c - 1, 0) * s_, y, s_, col, 1);
    Block(ox + IntMin(c + 1, w - 1) * s_, y, s_, col, 1);
    break;
  }
}

static void SmallText(const char *s, float x, float y, uint32 col) {
  int s_ = g_d.s, ox = (int)floorf(x * s_ + 0.5f), oy = (int)floorf(y * s_ + 0.5f);
  for (; *s; s++) {
    const char *const *g = SmallGlyph(*s);
    if (!g) {
      ox += 4 * s_;
      continue;
    }
    int w = (int)strlen(g[0]), mark;
    AccentBase(*s, &mark);
    if (mark)
      SmallMark(ox, oy, w, mark, s_, col);
    for (int r = 0; r < 5; r++)
      for (int c = 0; c < w; c++)
        if (g[r][c] == '#')
          Block(ox + c * s_, oy + r * s_, s_, col, 1);
    ox += (w + 1) * s_;
  }
}

// Counts with the game's small refill digits (HdHud_CountMask, as the counts
// of the modern HUD buttons), ending at right and bottom
static void Digits(const char *s, float right, float bottom, uint32 col) {
  uint8 mask[kHdCountMaskH * 32];
  int w = HdHud_CountMask(s, mask, 32), sc = g_d.s;
  int ox = (int)floorf((right - (w - 2) - 1) * sc + 0.5f), oy = (int)floorf((bottom - 6) * sc + 0.5f);
  for (int y = 0; y < kHdCountMaskH; y++)
    for (int x = 0; x < w; x++)
      if (mask[y * 32 + x])
        Block(ox + x * sc, oy + y * sc, sc, mask[y * 32 + x] == 2 ? col : 0x181418, 1);
}

// ---------------------------------------------------------------------------
// Style ("black": dark like the other HD panels, where the game's icons,
// drawn for the dark SNES menu, stand out)

enum {
  kColPanelTop = 0x181818, kColPanelBottom = 0x0c0c0c, kColBorder = 0x000000,
  kColInner = 0x363636, kColSlot = 0x282828, kColSlotEdge = 0x060606,
  kColSlotHi = 0x404040, kColInk = 0xf2f2f2, kColInkSoft = 0xa8a8a8,
  kColAccent = 0xe87028, kColTabOff = 0x181818, kColTabInk = 0x9c9c9c,
  kColTabOn = 0x5a5a5a, kColTabOnInk = 0xffffff, kColBadgeInk = 0xffffff,
  // slot of an item on a button, with more than one item button (as in The
  // Minish Cap)
  kColSlotUsed = 0x5a4a2c, kColSlotUsedHi = 0x7c6844,
};

static void SlotColor(float x, float y, float w, float h, uint32 fill, uint32 hi) {
  RoundRect(x, y, w, h, 3, 0, fill, fill, 1);
  RoundRect(x + 0.25f, y + 0.25f, w - 0.5f, h - 0.5f, 3, 0.5f, kColSlotEdge, kColSlotEdge, 1);
  RoundRect(x + 1, y + h - 1.2f, w - 2, 0.6f, 0.3f, 0, hi, hi, 0.8f);
}

static void Slot(float x, float y, float w, float h) {
  SlotColor(x, y, w, h, kColSlot, kColSlotHi);
}

static void RoundPlace(float cx, float cy, float r) {
  Circle(cx, cy, r, 0, kColSlot, 1);
  Circle(cx, cy, r - 0.25f, 0.5f, kColSlotEdge, 1);
}

// Cursor: four corners just outside the slot
// The corners beat as in The Minish Cap: 16 frames in, 16 frames one pixel
// out on both axes (measured there with mGBA)
static void Cursor(float x, float y, float w, float h) {
  float g = 2 + (g_cursor_frames >> 4 & 1), L = 5, t = 1.5f;
  for (int i = 0; i < 4; i++) {
    float cx = (i & 1) ? x + w + g : x - g, cy = (i & 2) ? y + h + g : y - g;
    float sx = (i & 1) ? -1 : 1, sy = (i & 2) ? -1 : 1;
    RoundRect(sx > 0 ? cx : cx - L, sy > 0 ? cy : cy - t, L, t, 0.6f, 0, kColAccent, kColAccent, 1);
    RoundRect(sx > 0 ? cx : cx - t, sy > 0 ? cy : cy - L, t, L, 0.6f, 0, kColAccent, kColAccent, 1);
  }
}

// Button an item is on (Y, X, L, R): a small badge in the top right corner
// Button badges in the colours of the controller, as the buttons of the
// modern HUD (HdHud_ButtonColor; L and R grey as the shoulders); a dark ring
// keeps them apart from the slot and the icon
static void Badge(float x, float y, char ch) {
  uint32 col = ch == 'L' || ch == 'R' ? 0x7a7a7a : HdHud_ButtonColor(ch);
  Circle(x, y, 4.75f, 0, 0x000000, 1);
  Circle(x, y, 4, 0, col, 1);
  char s[2] = { ch, 0 };
  // dark letter on a light badge (the lavender of the American controller)
  int lum = ((col >> 16 & 0xff) * 3 + (col >> 8 & 0xff) * 6 + (col & 0xff)) / 10;
  SmallText(s, x - SmallW(s) / 2.0f, y - 2.5f, lum > 160 ? 0x202020 : kColBadgeInk);
}

// Size of the names (output pixels a font pixel): the one that fits the
// longest name of the language. The game font stays at its own size
static int NameFontPixel(void) {
  int s = g_d.s;
  if (UseGameFont())
    return s;
  int longest = 1;
  const char *const *l = HudIt_Active() ? kLongestIt : HudEs_Active() ? kLongestEs :
                         HudFr_Active() ? kLongestFr : HudDe_Active() ? kLongestDe : kLongestEn;
  for (int i = 0; i < 6; i++)
    longest = IntMax(longest, TextW(l[i]));
  int fp = IntMin((kGridW - 10) * s / longest, (kBarH - 6) * s / 7);
  return IntMax(fp, 1);
}

static bool NameFits(const char *name) {
  return TextW(name) * NameFontPixel() <= (kGridW - 12) * g_d.s;
}

// Name bar: the name in capitals, centred, in the size of the longest name
// (fp: output pixels a font pixel)
static void NameBarSized(float x, float y, const char *name, int fp) {
  // the bar only when there is something to name
  if (!*name)
    return;
  Slot(x, y, kGridW, kBarH);
  int s = g_d.s;
  int w = TextW(name) * fp, h = TextH() * fp;
  int ox = (int)floorf((x + kGridW / 2.0f) * s - w / 2.0f + 0.5f);
  int oy = (int)floorf((y + kBarH / 2.0f) * s - h / 2.0f + 0.5f);
  Text(name, ox, oy, fp, kColInk);
}

static void NameBar(float x, float y, const char *name) {
  NameBarSized(x, y, name, NameFontPixel());
}

// ---------------------------------------------------------------------------
// Pages (x, y = top left of the page area inside the panel)

// With X and/or L and R for items the cursor moves freely on the grid and
// the button pressed (Y, X, L, R) puts the item under it on that button;
// with Y alone the cursor is the item on Y, as in the game
static bool FreeCursor(void) {
  return Hud_ItemOnX() || Hud_ItemOnLR();
}

// Slot of the cursor on the Items page
static int CursorSlot(void) {
  if (FreeCursor())
    return g_icur >= 0 && g_icur < Hud_MenuSlotCount() ? g_icur : 0;
  return Hud_MenuSlotOf(*GetCurrentItemButtonPtr(GetCurrentItemButtonIndex()));
}

static void DrawItemsPage(float x, float y) {
  int cols = Hud_MenuColumns(), count = Hud_MenuSlotCount();
  int gw = cols * kSlot + (cols - 1) * kGap;
  float gx = x + (kGridW - gw) / 2.0f, gy = y + (kPageH - kGridH) / 2;
  int cs = CursorSlot();
  int cur_item = cs >= 0 ? Hud_MenuItemAt(cs) : 0;
  if (cur_item && !Hud_HaveItem(cur_item))
    cur_item = 0;  // free cursor on an empty slot: no name
  bool bottle_menu = overworld_map_state >= 9 && overworld_map_state <= 10;
  // the four bottles in one column: one long slot instead of four
  int b0 = -1, b1 = -1;
  if (Hud_ExtendedInventory())
    for (int i = 0; i < count; i++) {
      int item = Hud_MenuItemAt(i);
      if (item >= kHudItem_Bottle1 && item <= kHudItem_Bottle4)
        b0 = b0 < 0 ? i : b0, b1 = i;
    }
  bool strip = b0 >= 0 && b1 - b0 == 3 * cols;
  if (strip)
    Slot(gx + (b0 % cols) * (kSlot + kGap), gy + (b0 / cols) * (kSlot + kGap), kSlot, 3 * (kSlot + kGap) + kSlot);
  for (int i = 0; i < count; i++) {
    float sx = gx + (i % cols) * (kSlot + kGap), sy = gy + (i / cols) * (kSlot + kGap);
    int item = Hud_MenuItemAt(i);
    bool have = Hud_HaveItem(item);
    // with more than one item button, the items on a button have a lighter
    // slot (also inside the bottle column)
    bool used = have && FreeCursor() && (item == hud_cur_item ||
        (Hud_ItemOnX() && item == hud_cur_item_x) ||
        (Hud_ItemOnLR() && (item == hud_cur_item_l || item == hud_cur_item_r)));
    if (used)
      SlotColor(sx, sy, kSlot, kSlot, kColSlotUsed, kColSlotUsedHi);
    else if (!(strip && i >= b0 && i <= b1 && i % cols == b0 % cols))
      Slot(sx, sy, kSlot, kSlot);
    if (!have)
      continue;
    DrawIcon(Hud_GetItemIconTiles(item), sx + kSlot / 2.0f, sy + kSlot / 2.0f);
    // counts of arrows and bombs, as in the modern HUD
    int n = -1, max = -1;
    if (item == 1 && link_item_bow)
      n = link_num_arrows, max = kMaxArrowsForLevel[link_arrow_upgrades & 7];
    else if (item == kHudItem_Bombs)
      n = link_item_bombs, max = kMaxBombsForLevel[link_bomb_upgrades & 7];
    if (n >= 0) {
      char buf[4];
      n = n > 99 ? 99 : n;
      if (n >= 10) buf[0] = '0' + n / 10, buf[1] = '0' + n % 10, buf[2] = 0;
      else buf[0] = '0' + n, buf[1] = 0;
      bool yellow = (HdMenu_Features0() & kFeatures0_ShowMaxItemsInYellow) && n == max;
      Digits(buf, sx + kSlot - 2, sy + kSlot - 2, yellow ? HdFx_MaxDigitRgb() : 0xf8f8f8);
    }
    // buttons the item is on (none with Y alone: the cursor is the Y item)
    if (!FreeCursor())
      continue;
    float bx = sx + kSlot - 2, by = sy + 2;
    if (item == hud_cur_item) Badge(bx, by, 'Y'), bx -= 9;
    if (Hud_ItemOnX() && item == hud_cur_item_x) Badge(bx, by, 'X'), bx -= 9;
    if (Hud_ItemOnLR() && item == hud_cur_item_l) Badge(bx, by, 'L'), bx -= 9;
    if (Hud_ItemOnLR() && item == hud_cur_item_r) Badge(bx, by, 'R');
  }
  if (cs >= 0 && !bottle_menu)
    Cursor(gx + (cs % cols) * (kSlot + kGap), gy + (cs / cols) * (kSlot + kGap), kSlot, kSlot);
  // original inventory (only for a moment, the option brings the extended
  // one): the bottle menu, a column of the four bottles beside the slot
  if (bottle_menu && cs >= 0) {
    float bx = gx + (cs % cols + 1) * (kSlot + kGap) - kGap / 2.0f, by = gy;
    RoundRect(bx - 3, by - 3, kSlot + 6, kGridH + 6, 5, 0, kColPanelTop, kColPanelBottom, 1);
    RoundRect(bx - 3, by - 3, kSlot + 6, kGridH + 6, 5, 1, kColBorder, kColBorder, 1);
    for (int i = 0; i < 4; i++) {
      float sy = by + i * (kSlot + kGap);
      Slot(bx, sy, kSlot, kSlot);
      if (link_bottle_info[i])
        DrawIcon(Hud_GetBottleIconTiles(link_bottle_info[i]), bx + kSlot / 2.0f, sy + kSlot / 2.0f);
      if (i == link_item_bottle_index - 1)
        Cursor(bx, sy, kSlot, kSlot);
    }
  }
  if (g_arrow)
    return;
  char name[48];
  ItemName(cur_item, name, sizeof(name));
  NameBar(x, y + kPageH + kBarGap, name);
}

static void DrawQuestPage(float x, float y) {
  BuildQuestLayout();
  bool it = HudIt_Active(), es = HudEs_Active(), fr = HudFr_Active(), de = HudDe_Active();
  float rx0 = x + kQuestGridW + 12, rcx = (rx0 + x + kGridW) / 2, lcx = x + kQuestGridW / 2.0f;
  const char *le = it ? "EQUIPAGGIAMENTO" : es ? "EQUIPO" : fr ? "\xc9" "QUIPEMENT" : de ? "AUSR\xdc" "STUNG" : "EQUIPMENT";
  const char *ld = it ? "OGGETTI LABIRINTO" : es ? "OBJETOS DE MAZMORRA" : fr ? "OBJETS DU DONJON" :
                   de ? "VERLIES-SCH\xc4" "TZE" : "DUNGEON ITEMS";
  const char *lp = it ? "AMULETI" : es ? "COLGANTES" : fr ? "PENDENTIFS" : de ? "AMULETTE" : "PENDANTS";
  const char *lc = it ? "CRISTALLI" : es ? "CRISTALES" : fr ? "CRISTAUX" : de ? "KRISTALLE" : "CRYSTALS";
  SmallText(le, lcx - SmallW(le) / 2.0f, y, kColInkSoft);
  if (InDungeon() && !g_config.modern_map && !FsPalace_MenuSwords() && DungeonHasItems())
    SmallText(ld, lcx - SmallW(ld) / 2.0f, y + kQDungeonHead, kColInkSoft);
  // Palace of the Four Swords: as in the classic menu, the four swords of its
  // bosses under the name of the sword, in round places in the row of the
  // dungeon items (kQuestFsSword0: the cursor stops on those taken)
  if (FsPalace_MenuSwords()) {
    const char *ls = HudIt_FsSwordsName();
    SmallText(ls, lcx - SmallW(ls) / 2.0f, y + kQDungeonHead, kColInkSoft);
  }
  if (PendantsKnown())
    SmallText(lp, rcx - SmallW(lp) / 2.0f, y, kColInkSoft);
  // crystals header just above the first row of crystals
  if (CrystalsKnown())
    SmallText(lc, rcx - SmallW(lc) / 2.0f, y + kQuest[kQuestFirstCrystal].y - 8 - kHeadH, kColInkSoft);
  for (int i = 0; i < kQuestCount; i++) {
    const QuestPlace *q = &kQuest[i];
    if (!QuestVisible(i))
      continue;
    float cx = x + q->x, cy = y + q->y;
    if (q->r > 0)
      RoundPlace(cx, cy, q->r);
    else
      Slot(cx - kSlot / 2.0f, cy - kSlot / 2.0f, kSlot, kSlot);
    if (IsFsSwordPlace(q->what)) {
      // the outline kept 1.5 pixels inside the edge of the circle
      uint32 img[16 * 16];
      Hud_FsSwordPicture(q->what - kQuestFsSword0, img);
      DrawIconImgClip(img, cx, cy, q->r - 1.5f);
      continue;
    }
    const uint16 *t = Hud_GetQuestIconTiles(q->what);
    if (t)
      DrawIcon(t, cx, cy);
    if (q->what == kHudQuest_HeartPieces) {
      char buf[8] = { '0' + (link_heart_pieces & 3), '/', '4', 0 };
      Digits(buf, cx + kSlot / 2.0f - 2, cy + kSlot / 2.0f - 2, 0xf8f8f8);
    }
  }
  if (g_qcur >= kQuestCount || !QuestOwned(g_qcur))
    g_qcur = QuestFirst();
  const QuestPlace *c = &kQuest[g_qcur];
  float cx = x + c->x, cy = y + c->y;
  // the cursor stays on the place also while a side arrow is lit
  if (c->r > 0)
    Cursor(cx - c->r, cy - c->r, 2 * c->r, 2 * c->r);
  else
    Cursor(cx - kSlot / 2.0f, cy - kSlot / 2.0f, kSlot, kSlot);
  if (g_arrow)
    return;
  const char *name = QuestName(c->what);
  char crystal[48];
  if (c->what >= kHudQuest_Crystal0 && c->what < kHudQuest_Crystal0 + 7) {
    CrystalName(c->what, crystal, sizeof(crystal));
    name = crystal;
  }
  NameBar(x, y + kPageH + kBarGap, name);
}

// ---------------------------------------------------------------------------
// Map page (option ModernDungeonMap), laid out as the map of The Minish Cap:
// the floors on the left (Link pointing at his floor, the skull of the
// boss beside its floor, the cursor of the menu on the floor shown), the
// floor of the original map on the right (its tiles pixel for pixel, in the
// colours of the menu), the dungeon items below and the name of the dungeon
// in the bar. The tiles come from the ROM (LoadDungeonMapChr), so the page
// draws the same in the item menu and over the dungeon map module.

enum {
  kMapColW = 60,      // floors column
  kMapAreaH = kQDungeonHead + kHeadH - 7,  // 108: floors and map, 7 above the dungeon items
  kFloorW = 28, kFloorH = 11, kFloorX = 19,
  kFloorMapW = 80,    // 5x5 rooms of 16 pixels
};

enum { kColMapGrid = 0x3a3a3a };

static uint16 g_map_chr[0x1000];  // VRAM words 0x5000-0x5fff of the dungeon map:
                                  // the rooms, the skull, Link's spot
static int g_map_chr_dung = -1;   // dungeon of g_map_chr
static uint32 g_dicon[3][256];    // map, compass, big key
static bool g_dicon_have[3];

static void MapChrLoad(void) {
  int dung = DungeonMap_Index();
  if (g_map_chr_dung == dung || dung < 0 || dung > 14)
    return;
  LoadDungeonMapChr(dung, g_map_chr);
  g_map_chr_dung = dung;
}

// The three dungeon items, from the HUD tiles (DecodeTile takes the game's
// HUD colours also over the dungeon map module, which loads its own: so
// they show also after loading a state saved with the map open)
static void CaptureDungeonIcons(void) {
  for (int i = 0; i < 3; i++) {
    const uint16 *t = Hud_GetQuestIconTiles(kHudQuest_Map + i);
    g_dicon_have[i] = t != NULL;
    if (t)
      DecodeIcon(t, g_dicon[i]);
  }
}

// Pixel of a 4bpp tile (16 words, as in VRAM)
static int Chr4(const uint16 *chr, int r, int c) {
  uint16 a = chr[r], b = chr[r + 8];
  int bit = 7 - c;
  return (a >> bit & 1) | (a >> (8 + bit) & 1) << 1 | (b >> bit & 1) << 2 | (b >> (8 + bit) & 1) << 3;
}

// Colours of the original map turned into the colours of the menu (the
// marks of the map keep theirs)
static uint32 MapColour(uint32 rgb) {
  switch (rgb & 0xffffff) {
  case 0x397be7: return 0xa4a4b4;  // rooms Link has been in
  case 0x00396b: return 0x4a4a5a;  // rooms only the map shows
  }
  return rgb & 0xffffff;
}

// One floor of the original map, its top left at (x, y), each pixel of the
// map z x z pixels (the grid lines stay one pixel thick)
static void DrawFloorMapZ(int floor, float x, float y, int z, bool grid) {
  uint16 t[100];
  DungeonMap_FloorTiles(floor, t);
  int s = g_d.s, ox = (int)floorf(x * s + 0.5f), oy = (int)floorf(y * s + 0.5f);
  int sz = s * z;
  // the grid of the rooms, under them (another layer of the original map:
  // its lines one pixel lower than the rooms' tiles)
  for (int k = 0; grid && k <= 5; k++)
    for (int j = 0; j <= 80 * z; j++) {
      Block(ox + k * 16 * sz, oy + z * s + j * s, s, kColMapGrid, 1);
      Block(ox + j * s, oy + z * s + k * 16 * sz, s, kColMapGrid, 1);
    }
  for (int i = 0; i < 100; i++) {
    uint16 e = t[i];
    // BG2 tiles from VRAM 0x2000 (BG12NBA): those of the map are at 0x5000
    int adr = 0x2000 + (e & 0x3ff) * 16 - 0x5000, pal = e >> 10 & 7;
    if (adr < 0 || adr >= 0x1000 || pal < 2)
      continue;
    for (int r = 0; r < 8; r++)
      for (int c = 0; c < 8; c++) {
        int v = Chr4(g_map_chr + adr, (e & 0x8000) ? 7 - r : r, (e & 0x4000) ? 7 - c : c);
        if (!v)
          continue;
        uint32 rgb = MapColour(HdFx_Bgr15ToRgb(kPalette_PalaceMapBg[(pal - 2) * 16 + v]));
        Block(ox + ((i % 10) * 8 + c) * sz, oy + ((i / 10) * 8 + r) * sz, sz, rgb, 1);
      }
  }
}

static void DrawFloorMap(int floor, float x, float y) {
  DrawFloorMapZ(floor, x, y, 1, true);
}

// 8x8 sprite of the second name table (the map sheets at VRAM 0x5000, as
// the attributes of the map sprites pick) into a 16x16 picture, colours from pal
static void SpriteImg(int chr, const uint16 *pal, int ncol, uint32 *img) {
  memset(img, 0, 256 * sizeof(uint32));
  for (int r = 0; r < 8; r++)
    for (int c = 0; c < 8; c++) {
      int v = Chr4(g_map_chr + chr * 16, r, c);
      if (v && v <= ncol)
        img[r * 16 + c] = HdFx_Bgr15ToRgb(pal[v - 1]) | 0xff000000;
    }
}

// The skull of the boss (sprite 0x31 in palette 1, as DungeonMap_DrawBossIcon).
// It uses colours 1 and 5 of that palette, white and the dark outline, as
// the map module has them: fixed here, since the page in the item menu
// is drawn over the game's palettes
static void DrawSkull(float cx, float cy) {
  static const uint16 kSkullPal[5] = { 0x7fff, 0, 0, 0, 0x14a5 };
  uint32 img[256];
  SpriteImg(0x31, kSkullPal, 5, img);
  DrawIconImg(img, cx, cy);
}

// Link's spot (sprite 0x34 with the three colours of the map sprites, as
// DungeonMap_DrawBlinkingIndicator): the 8x8 sprite with its top left at
// (x, y), without the outline of the icons, as the SNES draws it
static void DrawLinkSpot(float x, float y) {
  static const uint8 kPal[4] = { 0, 1, 2, 1 };
  uint32 img[256];
  SpriteImg(0x34, kPalette_PalaceMapSpr + kPal[frame_counter >> 2 & 3] * 7, 7, img);
  int s = g_d.s;
  int px = (int)floorf(x * s + 0.5f), py = (int)floorf(y * s + 0.5f);
  for (int i = 0; i < 256; i++)
    if (img[i])
      Block(px + (i & 15) * s, py + (i >> 4) * s, s, img[i], 1);
}

// Link pointing at his floor with his hand, as on the SNES map
// (DungeonMap_DrawLinkPointing): the pose the dungeon map module loads
// (link_dma_graphics_index 0x250, from 0xa9c0 in the ROM, tile 0x14e of
// kLinkGraphics; 0x1fc is the one of the world map), in OBJ palette 7,
// or 0 with palette_swap_flag. Drawn as the SNES shows it (OAM tile 0,
// no flips): the face with the hand at the bottom right
static void DrawLinkPointing(float cx, float cy) {
  uint32 img[256];
  const uint16 *pal = &g_zenv.ppu->cgram[palette_swap_flag ? 0x80 : 0xf0];
  for (int r = 0; r < 16; r++)
    for (int half = 0; half < 2; half++) {
      const uint8 *t = kLinkGraphics + (0x14e + half + (r >> 3) * 16) * 32 + (r & 7) * 2;
      for (int b = 0; b < 8; b++) {
        int v = (t[0] >> (7 - b) & 1) | (t[1] >> (7 - b) & 1) << 1 |
                (t[16] >> (7 - b) & 1) << 2 | (t[17] >> (7 - b) & 1) << 3;
        img[r * 16 + half * 8 + b] = v ? (HdFx_Bgr15ToRgb(pal[v]) | 0xff000000) : 0;
      }
    }
  DrawIconImg(img, cx, cy);
}

// Floor names as on the map: 1F 2F B1, in Italian PT 1°P PS1 (as on GBA)
static void FloorLabel(int f, char *out, int size) {
  if (HudIt_Active()) {
    if (f == 0)
      snprintf(out, size, "PT");
    else if (f > 0)
      snprintf(out, size, "%d^P", f);
    else
      snprintf(out, size, "PS%d", -f);
  } else {
    if (f >= 0)
      snprintf(out, size, "%dF", f + 1);
    else
      snprintf(out, size, "B%d", -f);
  }
}

// The name in capitals; the names of the options menu are UTF-8: their
// accented letters become Latin-1 capitals (AccentBase), the sharp s SS
static void UpperName(const char *s, char *out, int size) {
  int n = 0;
  for (; s && *s && n < size - 2; s++) {
    uint8 c = (uint8)*s;
    if (c == 0xc3 && ((uint8)s[1] & 0xc0) == 0x80) {
      c = (uint8)(*++s + 0x40);
      if (c == 0xdf) {
        out[n++] = 'S', out[n++] = 'S';
        continue;
      }
      if (c >= 0xe0 && c != 0xf7)
        c -= 0x20;
    } else if (c >= 0x80) {
      continue;  // other letters: none in the names
    }
    out[n++] = c >= 'a' && c <= 'z' ? c - 32 : c;
  }
  out[n] = 0;
}

// Size of the dungeon names: the size of the item names, smaller when the
// longest dungeon name of the language does not fit in it (or the name of
// the Palace of the Four Sword, inside it)
static int MapNameFontPixel(void) {
  int fp = NameFontPixel(), longest = 1;
  char buf[48];
  for (int d = 0; d < 14; d++) {
    UpperName(HdMenu_DungeonName(d), buf, sizeof(buf));
    longest = IntMax(longest, TextW(buf));
  }
  UpperName(HdMenu_DungeonName(DungeonMap_Index()), buf, sizeof(buf));
  longest = IntMax(longest, TextW(buf));
  fp = IntMin(fp, (kGridW - 12) * g_d.s / longest);
  return IntMax(fp, 1);
}

static void MapFloorRange(int *lo, int *hi) {
  DungeonMap_FloorRange(lo, hi);
  if (*hi < *lo)
    *hi = *lo;
}

static void DrawMapPage(float x, float y) {
  MapChrLoad();
  CaptureDungeonIcons();
  int lo, hi;
  MapFloorRange(&lo, &hi);
  g_map_floor = g_map_floor < lo ? lo : g_map_floor > hi ? hi : g_map_floor;
  int boss_floor = -100, bx = 0, by = 0;
  bool boss = DungeonMap_BossSpot(&boss_floor, &bx, &by);
  bool blink_on = (frame_counter & 0xf) < 10;  // the boss icon blinks as on the SNES
  // floors, the highest on top; more room between them when they are few
  int n = hi - lo + 1, gap = n <= 6 ? 4 : 2;
  float total = n * (kFloorH + gap) - gap;
  float top = y + floorf((kMapAreaH - total) / 2);
  char label[16];
  float cur_y = top;
  for (int f = hi; f >= lo; f--) {
    float fy = top + (hi - f) * (kFloorH + gap), fx = x + kFloorX;
    bool on = f == g_map_floor;
    SlotColor(fx, fy, kFloorW, kFloorH, on ? kColTabOn : kColSlot, on ? 0x6e6e6e : kColSlotHi);
    FloorLabel(f, label, sizeof(label));
    SmallText(label, fx + floorf((kFloorW - SmallW(label)) / 2.0f), fy + 3, on ? kColTabOnInk : kColInkSoft);
    if (f == (int8)dung_cur_floor)
      DrawLinkPointing(x + 8, fy + kFloorH / 2.0f);
    if (boss && f == boss_floor && blink_on)
      DrawSkull(fx + kFloorW + 7, fy + kFloorH / 2.0f);
    if (on)
      cur_y = fy;
  }
  Cursor(x + kFloorX, cur_y, kFloorW, kFloorH);
  // the floor shown, in the middle of its slot
  float mx = x + kMapColW, mw = kGridW - kMapColW;
  Slot(mx, y, mw, kMapAreaH);
  float ox = mx + floorf((mw - kFloorMapW) / 2), oy = y + floorf((kMapAreaH - kFloorMapW) / 2);
  DrawFloorMap(g_map_floor, ox, oy);
  int lx, ly;
  if (DungeonMap_LinkSpot(&lx, &ly)) {
    // Link's room: four corners around it, his spot blinking inside. As on
    // the SNES (DungeonMap_DrawLocationMarker) the corners blink on his
    // floor, white and brown (OBJ palettes 4 and 5) 4 frames each, brown
    // while his spot is yellow, and stay red (palette 6), still, in the
    // same place on the other floors
    bool here = g_map_floor == (int8)dung_cur_floor;
    float rx = ox + (lx & ~15), ry = oy + (ly & ~15);
    uint32 corner = !here ? 0xbd395a : (frame_counter >> 2 & 1) ? 0x735a42 : 0xffffff;
    // a 21x21 frame with arms of 6, 3-4 pixels out of the room, measured
    // on the SNES map
    float x0 = rx - 3, x1 = rx + 17, y0 = ry - 2, y1 = ry + 18;
    for (int i = 0; i < 4; i++) {
      float hx = (i & 1) ? x1 - 5 : x0, vx = (i & 1) ? x1 : x0;
      float hy = (i & 2) ? y1 : y0, vy = (i & 2) ? y1 - 5 : y0;
      RoundRect(hx, hy, 6, 1, 0, 0, corner, corner, 1);
      RoundRect(vx, vy, 1, 6, 0, 0, corner, corner, 1);
    }
    if (here)
      DrawLinkSpot(ox + lx - 3, oy + ly - 3);  // where the SNES puts the sprite
  }
  if (boss && boss_floor == g_map_floor && blink_on)
    DrawSkull(ox + bx + 4, oy + by + 4);
  // the dungeon items, where the Quest page has them: a slot only for those
  // the dungeon has (DungeonHasItem), the item in it once Link has it
  int dung = DungeonMap_Index();
  for (int i = 0; i < 3; i++) {
    float sx = x + i * (kSlot + kGap), sy = y + kQDungeonHead + kHeadH;
    if (!DungeonHasItem(dung, i))
      continue;
    Slot(sx, sy, kSlot, kSlot);
    if (g_dicon_have[i])
      DrawIconImg(g_dicon[i], sx + kSlot / 2.0f, sy + kSlot / 2.0f);
  }
  if (g_arrow)
    return;
  char name[48];
  UpperName(HdMenu_DungeonName(DungeonMap_Index()), name, sizeof(name));
  NameBarSized(x, y + kPageH + kBarGap, name, MapNameFontPixel());
}

// ---------------------------------------------------------------------------
// Mini map (option ModernDungeonMap): in the bottom right corner while Link
// plays in a dungeon, the map of his floor twice as large around him, with
// his spot moving with him in real time

enum {
  kMiniZoom = 2,              // a room of the map is 32 pixels
  kMiniW = 28, kMiniH = 14,   // the window on the floor, small and discreet
};

// How lit the picture is in the passages of a dungeon (0-1): falling through
// a pit and other passages darken the colours (ApplyPaletteFilter_bounce)
// from those of the room (aux_palette_buffer) to black and back, without
// the brightness of the PPU. The colours of the background and sprite
// palettes the filter changes, against the ones they go to
static float MiniMapPictureLight(void) {
  if (main_module_index != 7 || submodule_index == 0)
    return 1.0f;
  int now = 0, full = 0;
  for (int j = 0x20; j < 0xf0; j++) {
    if (j >= 0xd8 && j < 0xe0)
      continue;
    uint16 c = main_palette_buffer[j], a = aux_palette_buffer[j];
    now += (c & 0x1f) + (c >> 5 & 0x1f) + (c >> 10 & 0x1f);
    full += (a & 0x1f) + (a >> 5 & 0x1f) + (a >> 10 & 0x1f);
  }
  return full <= 0 || now >= full ? 1.0f : (float)now / full;
}

// not in the room of the boss: nothing hides the fight
bool HdInv_MiniMapOn(void) {
  return g_config.modern_map && MapAvailable() && !DungeonMap_InBossRoom();
}

// A coordinate of Link inside the room that starts at org, in pixels of the
// map. In a doorway the middle of his body is already past the edge of the
// room, or not yet in the new one: it stays at that edge (wrapped with & 0x1ff
// his spot jumped to the opposite side of the room)
static float MiniMapSpot(uint16 pos, int org) {
  int d = (int16)(pos - org);
  if (d < -128 || d >= 512 + 128)  // coordinates of another place
    d &= 0x1ff;
  return IntMin(IntMax(d, 0), 511) / 32.0f;
}

// What the mini map shows (HdInv_DrawMiniMap)
static struct {
  int floor, col, row;
  float lx, ly;    // Link's spot on the floor
  uint16 room;
  uint8 quads;
  bool valid, saw_black;
  uint8 frame;     // game frame of the last draw
  float opacity;
} g_mini = { .opacity = 1.0f };

void HdInv_DrawMiniMap(uint8 *pixels, int pitch, int width, int height, int scale, int bri,
                       int edge_r, int edge_b, int drop) {
  // Falling through a pit the game takes Link to the room below as he
  // falls, while the room above is still on the screen and goes dark: the
  // mini map stays on what it showed until the picture is black, then
  // shows the new room (as on the stairs, where the room changes in the dark)
  if (!HdInv_MiniMapOn() || bri <= 0)
    return;
  float light = MiniMapPictureLight();
  bool falling = main_module_index == 7 && submodule_index == 7;
  if (!falling)
    g_mini.saw_black = false;
  else if (light < 0.03f)
    g_mini.saw_black = true;
  // Going out of the dungeon (module 15, the circle closes) the game has
  // already flipped Link's quadrant to the far half of the room: the mini map
  // stays as it was
  bool leaving = main_module_index == 15 && g_mini.room == dungeon_room_index;
  if (!(g_mini.valid && (leaving || (falling && !g_mini.saw_black)))) {
    int c, r, f;
    if (!DungeonMap_LinkRoomAnyFloor(&f, &c, &r))
      return;
    g_mini.floor = f, g_mini.col = c, g_mini.row = r, g_mini.room = dungeon_room_index, g_mini.valid = true;
    g_mini.quads = Dungeon_LinkQuadrantFlags();
    // Link's spot on the 80x80 floor: a pixel of the map is 32 of the room
    // (512 pixels), taken at the middle of his body
    g_mini.lx = c * 16 + MiniMapSpot(link_x_coord + 8, (g_mini.room & 15) * 512);
    g_mini.ly = r * 16 + MiniMapSpot(link_y_coord + 12, (g_mini.room >> 4 & 31) * 512);
  }
  int floor = g_mini.floor;
  float lx = g_mini.lx, ly = g_mini.ly;
  MapChrLoad();
  int W = width / scale, H = height / scale;
  float bx = (float)(W - edge_r - 1 - kMiniW), by = (float)(H - edge_b - 1 - kMiniH + drop);
  if (by - 1 >= H)
    return;
  // The picture under the mini map (border included), to see the sprites
  // through it afterwards
  static uint32 *under;
  static size_t under_size;
  int ux = (int)(bx - 1) * scale, uy = (int)(by - 1) * scale;
  int uw = (kMiniW + 2) * scale, uh = (kMiniH + 2) * scale;
  bool keep = ux >= 0 && uy >= 0 && ux + uw <= width && uy + uh <= height;
  if (keep && under_size < (size_t)uw * uh) {
    uint32 *p = (uint32 *)realloc(under, (size_t)uw * uh * sizeof(uint32));
    if (p)
      under = p, under_size = (size_t)uw * uh;
    else
      keep = false;
  }
  if (keep)
    for (int y = 0; y < uh; y++)
      memcpy(under + y * uw, pixels + (uy + y) * pitch + ux * 4, uw * 4);
  // it goes dark and comes back with the picture (brightness of the PPU and
  // the palette filter of the passages): darker, not transparent
  float dim = bri / 15.0f * light;
  if (dim <= 0.0f)
    return;
  g_d = (Dst){ pixels, pitch, width, height, scale, 0, 0, width, height, keep ? 1.0f : dim };
  // a black rectangle with a white border of one pixel, to stand out from the game
  // (the border in four strips: it fades with the picture, under the black
  // it would show through)
  RoundRect(bx - 1, by - 1, kMiniW + 2, 1, 0, 0, 0xffffff, 0xffffff, 1);
  RoundRect(bx - 1, by + kMiniH, kMiniW + 2, 1, 0, 0, 0xffffff, 0xffffff, 1);
  RoundRect(bx - 1, by, 1, kMiniH, 0, 0, 0xffffff, 0xffffff, 1);
  RoundRect(bx + kMiniW, by, 1, kMiniH, 0, 0, 0xffffff, 0xffffff, 1);
  RoundRect(bx, by, kMiniW, kMiniH, 0, 0, 0x000000, 0x000000, 1);
  // the window follows him, inside the floor
  float vx = lx * kMiniZoom - kMiniW / 2.0f, vy = ly * kMiniZoom - kMiniH / 2.0f;
  vx = vx < 0 ? 0 : vx > 80 * kMiniZoom - kMiniW ? 80 * kMiniZoom - kMiniW : vx;
  vy = vy < 0 ? 0 : vy > 80 * kMiniZoom - kMiniH ? 80 * kMiniZoom - kMiniH : vy;
  // in steps of one pixel of the output, not of the SNES picture: a pixel
  // of the SNES picture is 16 of the room here, it moved in jerks
  vx = floorf(vx * scale) / scale, vy = floorf(vy * scale) / scale;
  g_d.cx0 = IntMax((int)(bx * scale), 0), g_d.cy0 = IntMax((int)(by * scale), 0);
  g_d.cx1 = IntMin((int)((bx + kMiniW) * scale), width);
  g_d.cy1 = IntMin((int)((by + kMiniH) * scale), height);
  float ox = bx - vx, oy = by - vy;
  // the part of the room Link is in shows from the first frame: falling
  // through a pit the game marks it visited only at the end of the fade in
  // (Module07_07_0F_FallingFadeIn), here it is only drawn as visited
  uint16 *info = &save_dung_info[g_mini.room];
  uint16 info_org = *info;
  *info |= g_mini.quads;
  DrawFloorMapZ(floor, ox, oy, kMiniZoom, false);
  *info = info_org;
  // Link: a dot of 2x2 with a dark edge, white and yellow in turn
  float dx = floorf((ox + lx * kMiniZoom) * scale) / scale - 1;
  float dy = floorf((oy + ly * kMiniZoom) * scale) / scale - 1;
  RoundRect(dx - 1, dy - 1, 4, 4, 0, 0, 0x101010, 0x101010, 1);
  uint32 dot = (frame_counter >> 3 & 1) ? 0xf8d038 : 0xffffff;
  RoundRect(dx, dy, 2, 2, 0, 0, dot, dot, 1);
  // When a sprite (Link, enemies, items, a pushed block on the move: layer
  // 4 or kPpuLayerObjAsBg in bits 24-27, ppu.c) is under it, the whole mini
  // map goes to 30% behind it and the sprites stay whole in front, fading
  // in a few game frames
  int steps = HdFx_GameSteps(&g_mini.frame);
  if (!keep)
    return;
  // Under the START menu the game is out of focus: the map is whole over it. The
  // box of a dialog (BG3, layer 2) is in front of it
  bool menu = main_module_index == 14 && submodule_index == 1, box = main_module_index == 14 && !menu;
  bool covered = false;
  for (int i = 0; i < uw * uh && !covered && !menu; i++) {
    int layer = under[i] >> 24 & 0xf;
    covered = layer == 4 || layer == kPpuLayerObjAsBg;
  }
  float target = covered ? 0.3f : 1.0f;
  for (int i = 0; i < steps; i++)
    g_mini.opacity = g_mini.opacity > target ? fmaxf(g_mini.opacity - 0.14f, target) : fminf(g_mini.opacity + 0.14f, target);
  if (!covered && g_mini.opacity >= 1.0f && dim >= 1.0f && !box)
    return;
  int k = (int)(g_mini.opacity * 256), kd = (int)(dim * 256);
  for (int y = 0; y < uh; y++) {
    uint32 *row = (uint32 *)(pixels + (uy + y) * pitch) + ux;
    const uint32 *src = under + y * uw;
    for (int x = 0; x < uw; x++) {
      int layer = src[x] >> 24 & 0xf;
      uint32 m = row[x], s = src[x];
      if (((layer == 4 || layer == kPpuLayerObjAsBg) && !menu) || (box && s >> 24 == 2) || m == s) {
        row[x] = s;
        continue;
      }
      uint32 out = 0;
      for (int sh = 0; sh <= 16; sh += 8) {
        int a = s >> sh & 0xff, b = (m >> sh & 0xff) * kd >> 8;
        out |= (uint32)(a + ((b - a) * k >> 8)) << sh;
      }
      row[x] = (m & 0xff000000) | out;
    }
  }
}

static void DrawPage(int page, float x, float y) {
  if (page == kPageItems)
    DrawItemsPage(x, y);
  else if (page == kPageQuest)
    DrawQuestPage(x, y);
  else
    DrawMapPage(x, y);
}

static const char *PageName(int page) {
  bool it = HudIt_Active(), es = HudEs_Active(), fr = HudFr_Active(), de = HudDe_Active();
  if (page == kPageMap)
    return it ? "MAPPA" : es ? "MAPA" : fr ? "PLAN" : de ? "KARTE" : "MAP";
  // the quest as in the list at the end of the GBA ending ("LA AVENTURA");
  // French and German: the heading of that list in their official versions
  if (page != kPageItems)
    return it ? "AVVENTURA" : es ? "AVENTURA" : fr ? "TA QU\xca" "TE" : de ? "SPIELVERLAUF" : "QUEST";
  return it ? "STRUMENTO" : es ? "OBJETOS" : fr ? "OBJETS" : de ? "GEGENST\xc4" "NDE" : "ITEMS";
}

static int TabH(void) {
  return TextH() + 5;
}

// Page dir steps away from the one shown (L/R and the side arrows go round)
static int PageAt(int dir) {
  int n = NumPages();
  return ((g_page + dir) % n + n) % n;
}

// Tabs above the panel: Items, Quest (and Map); the map opened by itself
// has its tab alone
static void DrawTabs(float cx, float y, bool map_screen) {
  int s = g_d.s, th = TabH();
  int first = map_screen ? kPageMap : 0, n = map_screen ? 1 : NumPages();
  float pad = 7, gap = 5, w[3], sum = gap * (n - 1);
  for (int i = 0; i < n; i++)
    sum += w[i] = TextW(PageName(first + i)) + 2 * pad;
  float x = cx - sum / 2;
  for (int k = 0; k < n; k++) {
    int i = first + k;
    float wi = w[k];
    bool on = map_screen || i == g_page;
    uint32 fill = on ? kColTabOn : kColTabOff;
    RoundRect(x, y, wi, th, th / 2.0f, 0, fill, fill, on ? 1.0f : 0.92f);
    int tx = (int)floorf((x + pad) * s + 0.5f), ty = (int)floorf((y + (th - TextH()) / 2.0f) * s + 0.5f);
    Text(PageName(i), tx, ty, s, on ? kColTabOnInk : kColTabInk);
    x += wi + gap;
  }
}

// Arrow on one side of the panel (dir -1 left, +1 right) to the other page,
// with L or R on it when those buttons change page. x: the panel edge,
// cy: the middle of the page area
static float ArrowX(float x, int dir) {
  return dir < 0 ? x - kArrowW + 5 : x - 5;
}

// Name of LT (dir -1) or RT on the arrow, NULL when nothing can press it
static const char *TriggerLabel(int dir) {
  int btn = dir < 0 ? kGamepadBtn_LT : kGamepadBtn_RT;
  bool key = Config_GetKeyForCmd(dir < 0 ? kKeys_LT : kKeys_RT) != 0;
  if (Host_PadHasTriggers() && (HdMenu_LastInputPad() || !key))
    return Host_PadButtonLabel(btn);
  return key ? (dir < 0 ? "LT" : "RT") : NULL;
}

static void SideArrow(float x, float cy, int dir) {
  float push = g_pop > 0 && g_pop_dir == dir ? floorf(2.0f * g_pop / kPopFrames + 0.5f) : 0;
  float ax = ArrowX(x, dir) + dir * push, ay = cy - kArrowH / 2.0f;
  bool sel = g_arrow == dir;
  uint32 fill = sel ? kColAccent : kColTabOn;
  RoundRect(ax, ay, kArrowW, kArrowH, 5, 0, fill, fill, 1);
  int s = g_d.s;
  // "<L" on the left, "R>" on the right; with L/R used for items the triggers
  // ("<LT", "<L2", "<ZL" as on the pad with triggers used last; "<LT" when
  // the keyboard has a key for it, KeyMap LT/RT), otherwise only the triangle
  const char *l = !Hud_ItemOnLR() ? (dir < 0 ? "L" : "R") : TriggerLabel(dir);
  int lw = l ? SmallW(l) + 1 : 0, w = 4 + lw;
  int x0 = (int)floorf(ax + (kArrowW - w) / 2.0f + 0.5f), cyi = (int)floorf(cy);
  int tx = dir < 0 ? x0 : x0 + lw;
  for (int r = -3; r <= 3; r++)
    for (int c = 0; c <= 3 - abs(r); c++)
      Block((tx + (dir > 0 ? c : 3 - c)) * s, (cyi + r) * s, s, kColTabOnInk, 1);
  if (l)
    SmallText(l, dir < 0 ? x0 + 5 : x0, cyi - 2, kColTabOnInk);
}

// ---------------------------------------------------------------------------

static float EaseInOut(float t) {
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  return t < 0.5f ? 4 * t * t * t : 1 - powf(-2 * t + 2, 3) / 2;
}

// How far the dungeon map opened by itself is open, from the fades of the
// original map (INIDISP 15 frames each way), which the screen does not do
// with this map (ZeldaDrawPpuFrame keeps the game on the screen)
static float MapOpenAmount(void) {
  switch (overworld_map_state) {
  case 0: return 1 - INIDISP_copy / 15.0f;   // the game fades out: the panel comes
  case 1: case 2: case 3: case 4: return 1;
  case 5: return INIDISP_copy / 15.0f;       // the map fades out: the panel goes
  }
  return 0;
}

// Darkens a picture of the game (keep: 256 = as it is)
static void DarkenGame(uint8 *pixels, int pitch, int width, int height, int keep) {
  for (int y = 0; y < height; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    for (int x = 0; x < width; x++) {
      uint32 c = row[x];
      row[x] = (c & 0xff000000) | ((c >> 16 & 0xff) * keep >> 8) << 16 |
               ((c >> 8 & 0xff) * keep >> 8) << 8 | ((c & 0xff) * keep >> 8);
    }
  }
}

static void DrawMenu(uint8 *pixels, int pitch, int width, int height, int scale, float open, bool map_screen) {
  // the page slide and the arrow push go on one step per game frame
  // (HdFx_GameSteps: also the game frames of the turbo)
  int steps = HdFx_GameSteps(&g_last_frame);
  g_slide = g_slide > steps ? g_slide - steps : 0;
  g_pop = g_pop > steps ? g_pop - steps : 0;
  g_cursor_frames += steps;
  // even fade over the whole opening (an ease out made it all happen in
  // the first few frames)
  float e = open * open * (3 - 2 * open);
  // the game behind gets darker (the menu blur, if on, adds its own)
  int keep = (int)(256 - 92 * e);
  DarkenGame(pixels, pitch, width, height, keep);
  // 3:2 and 16:10: the same to the game under the interface. Only in the
  // picture with the menu, the whole screen counted as interface, over the
  // shader: its paint came back all at once when the menu had closed
  if (HdView_Active()) {
    int p;
    uint8 *base = HdView_Base(&p);
    DarkenGame(base, p, width, height, keep);
    uint8 *scene = HdView_Scene(&p);
    int scene_w, scene_h;
    HdView_SceneSize(&scene_w, &scene_h);
    DarkenGame(scene, p, scene_w, scene_h, keep);
    HdView_UiFade(e);
  }
  g_d = (Dst){ pixels, pitch, width, height, scale, 0, 0, width, height, e };
  float cw = (float)width / scale, ch = (float)height / scale;
  float total = TabH() + kTabGap + kPanelH;
  // the panel comes down a few whole pixels: icons (on whole pixels) and
  // slots move together
  float top = floorf((ch - total) / 2) - floorf((1 - e) * 6 + 0.5f);
  float px = floorf((cw - kPanelW) / 2), py = top + TabH() + kTabGap;
  DrawTabs(cw / 2, top, map_screen);
  // soft shadow under the panel
  for (int i = 4; i >= 1; i--)
    RoundRect(px - i * 0.7f, py + 2 - i * 0.7f + i * 0.5f, kPanelW + i * 1.4f, kPanelH + i * 1.4f, 5 + i * 0.7f, 0, 0x000000, 0x000000, 0.10f);
  RoundRect(px, py, kPanelW, kPanelH, 5, 0, kColPanelTop, kColPanelBottom, 1);
  RoundRect(px + 0.5f, py + 0.5f, kPanelW - 1, kPanelH - 1, 4.5f, 1, kColBorder, kColBorder, 1);
  RoundRect(px + 1.6f, py + 1.6f, kPanelW - 3.2f, kPanelH - 3.2f, 3.5f, 1.0f / scale, kColInner, kColInner, 0.8f);
  float ax = px + kPad, ay = py + kPad;
  if (map_screen) {
    // the map opened by itself: no other pages, no side arrows
    DrawPage(kPageMap, ax, ay);
    return;
  }
  // the pages, clipped to the inside of the panel while they slide
  g_d.cx0 = (int)((px + 2) * scale), g_d.cx1 = (int)((px + kPanelW - 2) * scale);
  g_d.cy0 = (int)((py + 2) * scale), g_d.cy1 = (int)((py + kPanelH - 2) * scale);
  g_d.cx0 = IntMax(g_d.cx0, 0), g_d.cy0 = IntMax(g_d.cy0, 0);
  g_d.cx1 = IntMin(g_d.cx1, width), g_d.cy1 = IntMin(g_d.cy1, height);
  if (g_slide > 0) {
    float f = EaseInOut(1 - (float)g_slide / kSlideFrames);
    float off = floorf(f * kPanelW + 0.5f);
    DrawPage(g_prev_page, ax - g_slide_dir * off, ay);
    DrawPage(g_page, ax + g_slide_dir * (kPanelW - off), ay);
  } else {
    DrawPage(g_page, ax, ay);
  }
  // on an arrow: the name of the page it leads to
  if (g_arrow && g_slide == 0)
    NameBar(ax, ay + kPageH + kBarGap, PageName(PageAt(g_arrow)));
  // arrows to the other pages, on the sides of the page area, over the
  // pages (they come into the panel a little: drawn before, the sliding
  // pages covered them)
  g_d.cx0 = 0, g_d.cy0 = 0, g_d.cx1 = width, g_d.cy1 = height;
  float acy = floorf(ay + kPageH / 2.0f);
  SideArrow(px, acy, -1);
  SideArrow(px + kPanelW, acy, 1);
}

void HdInv_Draw(uint8 *pixels, int pitch, int width, int height, int scale) {
  if (HdInv_MapScreen()) {
    float open = MapOpenAmount();
    if (open > 0)
      DrawMenu(pixels, pitch, width, height, scale, open, true);
    return;
  }
  if (!HdInv_Enabled())
    return;
  float open = OpenAmount();
  // state 0/1: the menu is being built, nothing to show yet
  if (open <= 0)
    return;
  DrawMenu(pixels, pitch, width, height, scale, open, false);
}

// ---------------------------------------------------------------------------
// Keys

// Quest page: the nearest place in the direction pressed (dx, dy), -1 if none
// How near a place at (vx, vy) from the cursor is for the direction pressed
// (dx, dy): its distance, if it lies within 60 degrees of that direction
// (a little more for what is off the straight line, so that of two at the
// same distance the straighter wins); < 0 if it is not that way. Any place
// is within 45 degrees of one of the four directions: all can be reached
static float StepScore(float vx, float vy, int dx, int dy) {
  float along = vx * dx + vy * dy, across = fabsf(dx ? vy : vx);
  if (along < 4 || across > along * 1.75f)
    return -1;
  return vx * vx + vy * vy + 1.5f * across * across;
}

// Wrap around, as in the classic menu: past the last place that way, the
// cursor goes to the outermost line of places on the other side of the
// whole page (all its groups as one: equipment, dungeon items, swords,
// pendants and crystals), to the place there most in line with it. Places
// at (x[i], y[i]), ok[i]: one the cursor stops on; -1 if there is none
static int WrapPlace(const float *x, const float *y, const bool *ok, int n, int from, int dx, int dy) {
  // along: how far each place is the way pressed; the outermost line is
  // the one least that way (within a few pixels counts as the same line)
  // only places on the other side of the cursor (not beside it on its line)
  float here = x[from] * dx + y[from] * dy, least = 1e9f;
  for (int i = 0; i < n; i++)
    if (i != from && ok[i] && x[i] * dx + y[i] * dy < here - 4)
      least = fminf(least, x[i] * dx + y[i] * dy);
  if (least > here - 4)
    return -1;
  int best = -1;
  float best_d = 1e9f;
  for (int i = 0; i < n; i++) {
    float along = x[i] * dx + y[i] * dy;
    if (i == from || !ok[i] || along >= here - 4 || along > least + 8)
      continue;
    float d = fabsf(dx ? y[i] - y[from] : x[i] - x[from]);
    if (d < best_d)
      best_d = d, best = i;
  }
  return best;
}

static int QuestStep(int from, int dx, int dy) {
  const QuestPlace *a = &kQuest[from];
  int best = -1;
  float best_d = 1e9f;
  for (int i = 0; i < kQuestCount; i++) {
    if (i == from || !QuestOwned(i))
      continue;
    float d = StepScore(kQuest[i].x - a->x, kQuest[i].y - a->y, dx, dy);
    // of two places just as near (the two lower pendants from the upper
    // one), the one the cursor came from: going back retraces the step
    if (d >= 0 && i == g_qfrom)
      d -= 0.5f;
    if (d >= 0 && d < best_d)
      best_d = d, best = i;
  }
  return best;
}

static int QuestWrap(int from, int dx, int dy) {
  float x[countof(kQuest)], y[countof(kQuest)];
  bool ok[countof(kQuest)];
  for (int i = 0; i < kQuestCount; i++)
    x[i] = kQuest[i].x, y[i] = kQuest[i].y, ok[i] = QuestOwned(i);
  return WrapPlace(x, y, ok, kQuestCount, from, dx, dy);
}

// Nearest slot with an item Link has from slot in direction (dx, dy), by
// position; -1 if there is none that way
static int ItemStep(int slot, int dx, int dy) {
  int cols = Hud_MenuColumns(), count = Hud_MenuSlotCount(), best = -1;
  float best_d = 1e9f;
  for (int k = 0; slot >= 0 && k < count; k++) {
    if (k == slot || !Hud_HaveItem(Hud_MenuItemAt(k)))
      continue;
    float d = StepScore((float)(k % cols - slot % cols) * (kSlot + kGap),
                        (float)(k / cols - slot / cols) * (kSlot + kGap), dx, dy);
    if (d >= 0 && d < best_d)
      best_d = d, best = k;
  }
  return best;
}

static int ItemWrap(int slot, int dx, int dy) {
  enum { kMax = 64 };
  float x[kMax], y[kMax];
  bool ok[kMax];
  int cols = Hud_MenuColumns(), count = IntMin(Hud_MenuSlotCount(), kMax);
  if (slot < 0 || slot >= count)
    return -1;
  for (int k = 0; k < count; k++) {
    x[k] = (float)(k % cols) * (kSlot + kGap), y[k] = (float)(k / cols) * (kSlot + kGap);
    ok[k] = Hud_HaveItem(Hud_MenuItemAt(k));
  }
  return WrapPlace(x, y, ok, count, slot, dx, dy);
}

// The arrows on a page: the next place that way; past the edge up and down
// wrap around, left and right too unless they go on the side arrow (L and R
// hold items: then the side arrow is the way to the other page)
static int ItemMove(int slot, int dx, int dy) {
  int n = ItemStep(slot, dx, dy);
  if (n < 0 && !(dx && Hud_ItemOnLR()))
    n = ItemWrap(slot, dx, dy);
  return n;
}

static int QuestMove(int from, int dx, int dy) {
  int n = QuestStep(from, dx, dy);
  if (n < 0 && !(dx && Hud_ItemOnLR()))
    n = QuestWrap(from, dx, dy);
  return n;
}

// Floor shown by the map one up (dir 1) or down, within the dungeon
static void MapStepFloor(int dir) {
  int lo, hi;
  MapFloorRange(&lo, &hi);
  int f = g_map_floor + dir;
  if (f < lo || f > hi)
    return;
  g_map_floor = f;
  sound_effect_2 = 32;
}

bool HdInv_MapHandleInput(void) {
  if (!HdInv_MapScreen())
    return false;
  uint8 h = filtered_joypad_H;
  if (h & (kJoypadH_Up | kJoypadH_Down))
    MapStepFloor((h & kJoypadH_Up) ? 1 : -1);
  return true;
}

// The game frame under the dungeon map opened by itself: while the
// original map fades the game out (state 0) the frame is kept, and it is
// put back while the map is on (the map module has wiped the game layers)
// and while the game comes back (state 8: Link is drawn again only after
// it). Before the menu blur, which then works as under the item menu
static uint32 *g_map_shot;
static int g_map_shot_w, g_map_shot_h;
static bool g_map_shot_ok;
static int g_map_shot_sx, g_map_shot_sy;  // BG2 scroll of the frame kept
extern int g_render_bias_x, g_render_bias_y;

void HdInv_MapBackdrop(uint8 *pixels, int pitch, int width, int height) {
  if (!HdInv_MapScreen()) {
    g_map_shot_ok = false;
    return;
  }
  int st = overworld_map_state;
  if (st == 0) {
    if (!g_map_shot_ok) {
      // the map opens: its floor is Link's, the cursor beat starts again
      DungeonMap_SyncFloor();
      g_map_floor = (int8)dung_cur_floor;
      g_cursor_frames = 0;
    }
    if (g_map_shot_w != width || g_map_shot_h != height) {
      free(g_map_shot);
      g_map_shot = (uint32 *)malloc(sizeof(uint32) * width * height);
      g_map_shot_w = width, g_map_shot_h = height;
    }
    if (!g_map_shot)
      return;
    for (int y = 0; y < height; y++)
      memcpy(g_map_shot + y * width, pixels + y * pitch, width * 4);
    g_map_shot_sx = BG2HOFS_copy2 + g_render_bias_x;
    g_map_shot_sy = BG2VOFS_copy2 + g_render_bias_y;
    g_map_shot_ok = true;
  } else if (st <= 8 && HdInv_MapHasGame() && g_map_shot_w == width && g_map_shot_h == height) {
    for (int y = 0; y < height; y++)
      memcpy(pixels + y * pitch, g_map_shot + y * width, width * 4);
  } else if (st <= 7) {
    // no frame of the game (a state loaded with the map open): black, as
    // the original map fades the game to, not the original map
    for (int y = 0; y < height; y++)
      memset(pixels + y * pitch, 0, width * 4);
  }
}

// The frame of the game is kept for the map opened by itself (false after
// loading a state saved with the map open: then the game comes back with
// the fade of the original map)
bool HdInv_MapHasGame(void) {
  return g_map_shot_ok && g_map_shot && g_map_shot_w > 0;
}

// The shader paints the frame kept as the game (HdFx_SceneModule), anchored
// where it was: the map module moves the BG2 scroll
bool HdInv_MapShotScroll(int *x, int *y) {
  if (!HdInv_MapScreen() || !HdInv_MapHasGame())
    return false;
  *x = g_map_shot_sx, *y = g_map_shot_sy;
  return true;
}

// Changes page; the new one comes in from side dir. Each page keeps its
// cursor where it was (L/R or a side arrow)
static void SwitchPage(int dir) {
  g_prev_page = g_page;
  g_page = PageAt(dir);
  g_slide = kSlideFrames;
  g_slide_dir = dir;
  g_arrow = 0;
  g_pop = kPopFrames, g_pop_dir = dir;
  sound_effect_2 = 32;
}

bool HdInv_HandleInput(void) {
  if (!HdInv_Enabled())
    return false;
  BuildQuestLayout();
  if (g_qcur >= kQuestCount || !QuestOwned(g_qcur))
    g_qcur = QuestFirst();
  uint8 h = filtered_joypad_H, l = filtered_joypad_L;
  // L and R change page when no item is on them; LT and RT always
  uint8 page_lr = (Hud_ItemOnLR() ? 0 : l & (kJoypadL_L | kJoypadL_R)) | filtered_joypad_lr2;
  if (page_lr) {
    SwitchPage((page_lr & kJoypadL_R) ? 1 : -1);
    return true;
  }
  int dx = (h & kJoypadH_Right) ? 1 : (h & kJoypadH_Left) ? -1 : 0;
  int dy = (h & kJoypadH_Down) ? 1 : (h & kJoypadH_Up) ? -1 : 0;
  // on a side arrow: the same way again (or A) changes page, the other way
  // goes back to the page
  if (g_arrow) {
    if (dx == g_arrow || (l & kJoypadL_A)) {
      SwitchPage(g_arrow);
    } else if (dx == -g_arrow) {
      g_arrow = 0;
      sound_effect_2 = 32;
    }
    return true;
  }
  if (g_page == kPageMap) {
    // Map page: up and down change the floor shown; left and right go on
    // the side arrow when L and R hold items
    if (dy)
      MapStepFloor(-dy);
    else if (dx && Hud_ItemOnLR()) {
      g_arrow = dx;
      sound_effect_2 = 32;
    }
    return true;
  }
  if (g_page == kPageItems && FreeCursor()) {
    int cur = CursorSlot();
    // the button pressed takes the item under the cursor
    int btn = (h & kJoypadH_Y) ? 0 : Hud_ItemOnX() && (l & kJoypadL_X) ? 1 :
              Hud_ItemOnLR() && (l & kJoypadL_L) ? 2 : Hud_ItemOnLR() && (l & kJoypadL_R) ? 3 : -1;
    if (btn >= 0) {
      if (Hud_AssignItem(btn, Hud_MenuItemAt(cur)))
        sound_effect_2 = 32;
      return true;
    }
    // the arrows go to the nearest item Link has that way, as with Y alone,
    // without changing the buttons; with none that way, left and right go
    // on the side arrow (only when L and R hold items: otherwise they change page)
    int n = dx || dy ? ItemMove(cur, dx, dy) : -1;
    if (n >= 0) {
      g_icur = n;
      sound_effect_2 = 32;
    } else if (dx && Hud_ItemOnLR()) {
      g_arrow = dx;
      sound_effect_2 = 32;
    }
    return true;
  }
  if (g_page == kPageItems) {
    // Y alone: the arrows put on Y the nearest item Link has that way (by
    // position, as on the Quest page); with none that way, left and right
    // go on the side arrow
    if (!dx && !dy)
      return false;
    int best = ItemMove(CursorSlot(), dx, dy);
    if (best >= 0) {
      hud_cur_item = Hud_MenuItemAt(best);
      timer_for_flashing_circle = 16;
      sound_effect_2 = 32;
    } else if (dx && Hud_ItemOnLR()) {
      g_arrow = dx;
      sound_effect_2 = 32;
    }
    return true;
  }
  // Quest page: the arrows move the cursor; past the side, on the side arrow
  if (dx || dy) {
    int n = QuestMove(g_qcur, dx, dy);
    if (n >= 0) {
      g_qfrom = g_qcur, g_qcur = n;
      sound_effect_2 = 32;
    } else if (dx && Hud_ItemOnLR()) {
      g_arrow = dx;
      sound_effect_2 = 32;
    }
  }
  return true;
}

// ---------------------------------------------------------------------------

void HdInv_BeforeRender(Ppu *ppu) {
  g_tm_saved = false;
  bool on = HdInv_Enabled();
  if (on && !g_was_open)
    g_arrow = 0, g_slide = 0, g_pop = 0, g_cursor_frames = 0;  // the menu opens: cursor on the page
  if (on && !g_was_open) {
    // opened by the map button (MapAsPage): on the Map page, at Link's floor
    if (g_open_page >= 0)
      g_page = g_open_page;
    g_open_page = -1;
    if (g_page >= NumPages())
      g_page = kPageItems;
    DungeonMap_SyncFloor();
    g_map_floor = (int8)dung_cur_floor;
    // the free cursor starts on the item on Y
    g_icur = Hud_MenuSlotOf(hud_cur_item);
    if (g_icur < 0)
      g_icur = 0;
  }
  g_was_open = on;
  // (the modern map closing without a frame kept: the game itself fades in,
  // with its HUD)
  if (!on && (!HdInv_MapScreen() || (overworld_map_state == 8 && !HdInv_MapHasGame())))
    return;
  // the original menu (and the classic HUD, in the same layer) is not drawn
  g_saved_tm[0] = ppu->screenEnabled[0];
  g_saved_tm[1] = ppu->screenEnabled[1];
  ppu->screenEnabled[0] &= ~4;
  ppu->screenEnabled[1] &= ~4;
  g_tm_saved = true;
}

void HdInv_AfterRender(Ppu *ppu) {
  if (!g_tm_saved)
    return;
  ppu->screenEnabled[0] = g_saved_tm[0];
  ppu->screenEnabled[1] = g_saved_tm[1];
  g_tm_saved = false;
}

// Rewind only (zelda_rtl.c Rewind_FrameIO): page and cursors of the menu
void HdInv_RewindIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_page) F(g_prev_page) F(g_open_page) F(g_map_floor) F(g_slide_dir)
  F(g_qcur) F(g_qfrom) F(g_arrow) F(g_icur) F(g_pop_dir)
#undef F
}

// Rewind only (zelda_rtl.c Rewind_DrawIO): the page sliding, the mini map
void HdInv_RewindDrawIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_slide) F(g_pop) F(g_was_open) F(g_last_frame) F(g_cursor_frames) F(g_mini)
#undef F
}
