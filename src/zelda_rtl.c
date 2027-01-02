#include <math.h>
#include "zelda_rtl.h"
#include "variables.h"
#include "misc.h"
#include "ending.h"
#include "nmi.h"
#include "poly.h"
#include "attract.h"
#include "snes/ppu.h"
#include "snes/snes_regs.h"
#include "snes/dma.h"
#include "spc_player.h"
#include "util.h"
#include "audio.h"
#include "assets.h"
#include "hd_light.h"
#include "hd_fsending.h"
#include "hd_fx.h"
#include "hd_stats.h"
#include "screens_it.h"
#include "hd_water.h"
#include "hd_pit.h"
#include "hd_rumble.h"
#include "hd_hud.h"
#include "hd_inv.h"
#include "hud_it.h"
#include "hd_menu.h"
#include "hd_icegba.h"
#include "hud.h"
#include "messaging.h"
#include "hd_cheats.h"
#include "hd_achieve.h"
#include "load_gfx.h"
ZeldaEnv g_zenv;
uint8 g_ram[131072];

uint32 g_wanted_zelda_features;

static void Startup_InitializeMemory();

typedef struct SimpleHdma {
  const uint8 *table;
  const uint8 *indir_ptr;
  uint8 rep_count;
  uint8 mode;
  uint8 ppu_addr;
  uint8 indir_bank;
} SimpleHdma;
static void SimpleHdma_Init(SimpleHdma *c, DmaChannel *dc);
static void SimpleHdma_DoLine(SimpleHdma *c);

static const uint8 bAdrOffsets[8][4] = {
  {0, 0, 0, 0},
  {0, 1, 0, 1},
  {0, 0, 0, 0},
  {0, 0, 1, 1},
  {0, 1, 2, 3},
  {0, 1, 0, 1},
  {0, 0, 0, 0},
  {0, 0, 1, 1}
};
static const uint8 transferLength[8] = {
  1, 2, 2, 4, 4, 4, 2, 4
};
const uint16 kUpperBitmasks[] = { 0x8000, 0x4000, 0x2000, 0x1000, 0x800, 0x400, 0x200, 0x100, 0x80, 0x40, 0x20, 0x10, 8, 4, 2, 1 };
const uint8 kLitTorchesColorPlus[] = {31, 8, 4, 0};
const uint8 kDungeonCrystalPendantBit[13] = {0, 0, 4, 2, 0, 16, 2, 1, 64, 4, 1, 32, 8};
const int8 kGetBestActionToPerformOnTile_x[4] = { 7, 7, -3, 16 };
const int8 kGetBestActionToPerformOnTile_y[4] = { 6, 24, 12, 12 };
#define AT_WORD(x) (uint8)(x), (x)>>8
// direct
static const uint8 kAttractDmaTable0[13] = {0x20, AT_WORD(0x00ff), 0x50, AT_WORD(0xe018), 0x50, AT_WORD(0xe018), 1, AT_WORD(0x00ff), 0};
static const uint8 kAttractDmaTable1[10] = {0x48, AT_WORD(0x00ff), 0x30, AT_WORD(0xd830), 1, AT_WORD(0x00ff), 0};
static const uint8 kHdmaTableForEnding[19] = {
  0x52, AT_WORD(0x600), 8, AT_WORD(0xe2), 8, AT_WORD(0x602), 5, AT_WORD(0x604), 0x10, AT_WORD(0x606), 0x81, AT_WORD(0xe2), 0,
};
static const uint8 kSpotlightIndirectHdma[7] = {0xf8, AT_WORD(0x1b00), 0xf8, AT_WORD(0x1bf0), 0};
static const uint8 kMapModeHdma0[7] = {0xf0, AT_WORD(0xdd27), 0xf0, AT_WORD(0xde07), 0};
static const uint8 kMapModeHdma1[7] = {0xf0, AT_WORD(0xdee7), 0xf0, AT_WORD(0xdfc7), 0};
static const uint8 kAttractIndirectHdmaTab[7] = {0xf0, AT_WORD(0x1b00), 0xf0, AT_WORD(0x1be0), 0};
static const uint8 kHdmaTableForPrayingScene[7] = {0xf8, AT_WORD(0x1b00), 0xf8, AT_WORD(0x1bf0), 0};

void zelda_ppu_write(uint32_t adr, uint8_t val) {
  assert(adr >= INIDISP && adr <= STAT78);
  ppu_write(g_zenv.ppu, (uint8)adr, val);
}

void zelda_ppu_write_word(uint32_t adr, uint16_t val) {
  zelda_ppu_write(adr, val);
  zelda_ppu_write(adr + 1, val >> 8);
}

static const uint8 *SimpleHdma_GetPtr(uint32 p) {
  switch (p) {

  case 0xCFA87: return kAttractDmaTable0;
  case 0xCFA94: return kAttractDmaTable1;
  case 0xebd53: return kHdmaTableForEnding;
  case 0x0F2FB: return kSpotlightIndirectHdma;
  case 0xabdcf: return kMapModeHdma0;             // mode7
  case 0xabdd6: return kMapModeHdma1;             // mode7
  case 0xABDDD: return kAttractIndirectHdmaTab;   // mode7
  case 0x2c80c: return kHdmaTableForPrayingScene;

  case 0x1b00: return (uint8 *)hdma_table_dynamic;
  case 0x1be0: return (uint8 *)hdma_table_dynamic + 0xe0;
  case 0x1bf0: return (uint8 *)hdma_table_dynamic + 0xf0;
  case 0xadd27: return (uint8*)kMapMode_Zooms1;
  case 0xade07: return (uint8*)kMapMode_Zooms1 + 0xe0;
  case 0xadee7: return (uint8*)kMapMode_Zooms2;
  case 0xadfc7: return (uint8*)kMapMode_Zooms2 + 0xe0;
  case 0x600: return &g_ram[0x600];
  case 0x602: return &g_ram[0x602];
  case 0x604: return &g_ram[0x604];
  case 0x606: return &g_ram[0x606];
  case 0xe2: return &g_ram[0xe2];
  default:
    assert(0);
    return NULL;
  }
}

static void SimpleHdma_Init(SimpleHdma *c, DmaChannel *dc) {
  if (!dc->hdmaActive) {
    c->table = 0;
    return;
  }
  c->table = SimpleHdma_GetPtr(dc->aAdr | dc->aBank << 16);
  c->rep_count = 0;
  c->mode = dc->mode | dc->indirect << 6;
  c->ppu_addr = dc->bAdr;
  c->indir_bank = dc->indBank;
}

static void SimpleHdma_DoLine(SimpleHdma *c) {
  if (c->table == NULL)
    return;
  bool do_transfer = false;
  if ((c->rep_count & 0x7f) == 0) {
    c->rep_count = *c->table++;
    if (c->rep_count == 0) {
      c->table = NULL;
      return;
    }
    if(c->mode & 0x40) {
      c->indir_ptr = SimpleHdma_GetPtr(c->indir_bank << 16 | c->table[0] | c->table[1] * 256);
      c->table += 2;
    }
    do_transfer = true;
  }
  if(do_transfer || c->rep_count & 0x80) {
    for(int j = 0, j_end = transferLength[c->mode & 7]; j < j_end; j++) {
      uint8 v = c->mode & 0x40 ? *c->indir_ptr++ : *c->table++;
      zelda_ppu_write(0x2100 + c->ppu_addr + bAdrOffsets[c->mode & 7][j], v);
    }
  }
  c->rep_count--;
}

// Spostamento visivo della vista (mondo continuo, transizioni veloci)
int g_cam_dx, g_cam_dy;
// Part of it due to the fast transitions (hd_view.c)
int g_view_shift_x, g_view_shift_y;
// Mondo continuo: angolo della vista nel mondo all'ultimo frame, valido
// anche quando la telecamera del gioco salta al cambio d'area
int g_view_wx, g_view_wy;
bool g_view_valid;
// Spostamento totale applicato al fondale nel frame disegnato (vista
// spostata + interpolazione per schermi oltre i 60 Hz), letto anche dallo shader
int g_render_bias_x, g_render_bias_y;
// Frazione di frame trascorsa (0-1) per l'interpolazione; 1 = nessuna
float g_interp_alpha = 1.0f;

extern int g_lamp_cone_idx;

#include "hd_world.h"
#include "hd_cave.h"
#include "hd_burn.h"
#include "hd_trans.h"
#include "hd_triforce.h"
#include "hd_view.h"
#include "hd_zoom.h"
#include "overworld.h"
#include "dungeon.h"
#include "player.h"
#include "ancilla.h"
#include "hd_fspalace.h"

// Passaggio fra due stanze con lo schermo largo: la mappa della PPU e' di
// 512x512 pixel e il gioco ci copia solo la parte della stanza nuova in cui
// entra (256 pixel); il resto contiene ancora la stanza vecchia, anche nei
// punti che le fasce laterali mostrano come stanza nuova (pixel della stanza
// di prima). Per il solo disegno del fotogramma ogni casella visibile si
// prende dalla stanza a cui appartiene nel mondo: la nuova e' gia' tutta in
// dung_bg1/dung_bg2, la vecchia dalla copia della mappa fatta a stanza
// ferma (RoomSeamRemember). Poi si rimette com'era. Lo schermo e' piu' piccolo
// di 512x512, quindi ogni casella della mappa compare una volta sola.
static int g_seam_prev_room = -1, g_seam_prev_x0, g_seam_prev_x1, g_seam_prev_y1;
static bool g_seam_snap_valid;
static uint16 g_seam_snap[2][64 * 64];
enum { kSeamMax = 2 * 64 * 64 };
static uint16 g_seam_addr[kSeamMax], g_seam_old[kSeamMax];
static int g_seam_n;

static int SeamTileAddr(BgLayer *bg, int row, int col) {
  int a = bg->tilemapAdr + ((row & 31) << 5) + (col & 31);
  if ((row & 32) && bg->tilemapHigher)
    a += bg->tilemapWider ? 0x800 : 0x400;
  if ((col & 32) && bg->tilemapWider)
    a += 0x400;
  return a & 0x7fff;
}

static bool RoomSeamActive(void) {
  return HdFx_RoomScroll() && submodule_index == 2 && g_seam_prev_room >= 0 &&
         g_seam_prev_room != dungeon_room_index;
}

// Scorrimento della vista: verso un'altra stanza (7/2) o verso l'altra meta'
// della stessa stanza (7/1)
static bool RoomScrollActive(void) {
  return RoomSeamActive() || (HdFx_RoomScroll() && submodule_index == 1 &&
                              g_seam_prev_room == dungeon_room_index);
}

// Fasce durante lo scorrimento, in pixel della vista disegnata (con lo
// spostamento delle transizioni veloci). room_bounds
// e' gia' quello della parte nuova, g_seam_prev_* quello della parte di prima.
// Dal lato da cui si arriva la parte vecchia si chiude negli ultimi pixel
// prima che la vista arrivi (a fine scorrimento la fascia e' gia' nera); dal
// lato verso cui si va la parte nuova si apre a mano a mano che la vista lascia
// il bordo di quella vecchia. Prima la vecchia restava piena fino all'ultimo
// fotogramma e spariva di colpo, e la nuova compariva tutta al primo.
static void RoomScrollBands(int *left, int *right, int *bottom) {
  int qm = quadrant_fullsize_x >> 1, qy = quadrant_fullsize_y >> 1;
  int vx = BG2HOFS_copy2 + g_render_bias_x, vy = BG2VOFS_copy2 + g_render_bias_y;
  int lo = (int16)room_bounds_x.v[qm], hi = (int16)room_bounds_x.v[qm + 2];
  int ly = (int16)room_bounds_y.v[qy], hy = (int16)room_bounds_y.v[qy + 2];
  int old_lo = g_seam_prev_x0, old_hi = g_seam_prev_x1 - 256, old_hy = g_seam_prev_y1;
  // Towards the new part the band opens as the view leaves the old part's
  // edge; with the view pushed inside the old part (UpdateEdgeLock) the band
  // first shows the old part up to that edge (it went black at once)
  if (vx < lo) {  // verso destra: la parte vecchia e' a sinistra
    *left = IntMax(*left, IntMin(vx - old_lo, lo - vx));
    *right = IntMin(*right, IntMax(vx - old_hi, old_hi - vx));
  } else if (vx > hi) {  // verso sinistra: la parte vecchia e' a destra
    *right = IntMax(*right, IntMin(old_hi - vx, vx - hi));
    *left = IntMin(*left, IntMax(old_lo - vx, vx - old_lo));
  }
  if (vy > hy)  // verso l'alto: la parte vecchia e' sotto
    *bottom = IntMax(*bottom, IntMin(old_hy - vy, vy - hy));
  // (going down the part below is open from the start: with extend_y the
  // view already shows its first rows before the scroll, UpdateEdgeLock;
  // opening it only past the old edge made a black strip for a few frames)
  *left = IntMax(*left, 0), *right = IntMax(*right, 0), *bottom = IntMax(*bottom, 0);
}

// Stanza ferma: si ricorda quale parte se ne vede (per le fasce durante il
// passaggio, quando room_bounds e' gia' della stanza nuova)
static void RoomSeamRemember(void) {
  if (main_module_index != 7 || submodule_index != 0)
    return;
  int qm = quadrant_fullsize_x >> 1, qy = quadrant_fullsize_y >> 1;
  g_seam_prev_room = dungeon_room_index;
  g_seam_prev_x0 = room_bounds_x.v[qm];
  g_seam_prev_x1 = room_bounds_x.v[qm + 2] + 256;
  g_seam_prev_y1 = room_bounds_y.v[qy + 2];
  // copia della mappa della stanza (con le transizioni rapide il gioco copia
  // la stanza nuova gia' nel primo fotogramma del passaggio)
  Ppu *ppu = g_zenv.ppu;
  g_seam_snap_valid = ppu->mode == 1;
  if (g_seam_snap_valid)
    for (int l = 0; l < 2; l++)
      for (int i = 0; i < 64 * 64; i++)
        g_seam_snap[l][i] = ppu->vram[SeamTileAddr(&ppu->bgLayer[l], i >> 6, i & 63)];
}

// A warp door moved the camera by (dx, dy) pixels next to the room Link goes
// to (HdFx_WarpShift): the part left now lies there, also its place in the
// grid of rooms. Its bottom band was black during the scroll
void ZeldaSeamWarpShift(int dx, int dy) {
  if (g_seam_prev_room < 0)
    return;
  g_seam_prev_x0 += dx, g_seam_prev_x1 += dx, g_seam_prev_y1 += dy;
  if (!(dx & 511) && !(dy & 511))
    g_seam_prev_room = (g_seam_prev_room & 0xf00) | ((((g_seam_prev_room >> 4) + (dy >> 9)) & 15) << 4) |
                       (((g_seam_prev_room & 15) + (dx >> 9)) & 15);
}

static void RoomSeamPatch(Ppu *ppu, int width, int height) {
  g_seam_n = 0;
  if (!RoomSeamActive() || ppu->mode != 1 || !g_seam_snap_valid)
    return;
  int ext = (width - 256) / 2;
  int new_room = dungeon_room_index, old_room = g_seam_prev_room;
  // punto del mondo (secondo BG2) all'angolo in alto a sinistra dello schermo
  int base_x = BG2HOFS_copy2 + ppu->bgBiasX - ext, base_y = BG2VOFS_copy2 + ppu->bgBiasY + 1;
  for (int l = 0; l < 2; l++) {
    // With a dark room on either side (the test of the game's own fade) BG1
    // is the light cone of the lantern, which follows Link and not the rooms:
    // it is left as it is. Taken from the rooms, the cone tile across the edge
    // of the screen got the upper layer of the lit room and showed a line of
    // its pixels (west warp door of 0xE9 in the Palace of the Four Swords)
    if (l == 0 && (dung_want_lights_out | dung_want_lights_out_copy))
      continue;
    BgLayer *bg = &ppu->bgLayer[l];
    const uint16 *tm = l == 0 ? dung_bg1 : dung_bg2;
    // BG1 puo' scorrere diverso da BG2 (stanze con il piano che si muove)
    int dx = ((bg->hScroll - ppu->bgLayer[1].hScroll + 512) & 1023) - 512;
    int dy = ((bg->vScroll - ppu->bgLayer[1].vScroll + 512) & 1023) - 512;
    for (int y = -8; y < height + 8; y += 8) {
      int wy = base_y + y;
      for (int x = -8; x < width + 8; x += 8) {
        int wx = base_x + x;
        if (wx < 0 || wy < 0)
          continue;
        int room = (wy >> 9) << 4 | (wx >> 9);
        if (room != new_room && room != old_room)
          continue;
        int lx = wx + dx, ly = wy + dy;
        int row = (ly >> 3) & 63, col = (lx >> 3) & 63;
        uint16 v = room == new_room ? tm[row * 64 + col] : g_seam_snap[l][row * 64 + col];
        int a = SeamTileAddr(bg, row, col);
        if (ppu->vram[a] == v || g_seam_n >= kSeamMax)
          continue;
        g_seam_addr[g_seam_n] = a, g_seam_old[g_seam_n] = ppu->vram[a];
        g_seam_n++;
        ppu->vram[a] = v;
      }
    }
  }
}

// Gli effetti HD (raggi delle finestre, pulviscolo, bagliori, luci, acqua...)
// si disegnano dopo la PPU su tutta l'immagine, anche nelle fasce che la PPU
// ha lasciato nere perche' fuori dalla stanza (o dall'area): li' restavano
// pezzi della stanza vecchia o dell'altra meta' della stanza (i raggi delle
// finestre non si vedevano piu' ma restavano sul nero). Si rimette il nero
// della PPU, cosi' qualunque effetto rispetta le fasce.
static void ClearHiddenBands(Ppu *ppu, uint8 *pixels, size_t pitch, int width, int height) {
  if (ppu->mode == 7 || HdWorld_Active())
    return;
  // modern dungeon map: the frame of the game kept from its opening (it
  // was cleared before being kept), not the map module's narrow screen
  if (HdInv_MapScreen() && overworld_map_state >= 1 && overworld_map_state <= 8)
    return;
  int ext = (width - 256) / 2;
  int x0 = ext - ppu->extraLeftCur, x1 = ext + 256 + ppu->extraRightCur;
  int y1 = IntMin(224 + ppu->extraBottomCur, height);
  if (x0 < 0) x0 = 0;
  if (x1 > width) x1 = width;
  // the START menu pushes BG3 down, HUD included: its rows go with it
  int hud_y0 = IntMax(-(int16)BG3VOFS_copy2, 0), hud_y1 = hud_y0 + 72;
  for (int y = 0; y < height; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    if (y >= y1) {
      memset(row, 0, sizeof(uint32) * width);
      continue;
    }
    if (ppu->hudSplitExt && y >= hud_y0 && y < hud_y1) {
      // HUD classico diviso ai lati (PpuHudSplitSrc): resta anche sul nero
      for (int x = 0; x < width; x++)
        if ((x < x0 || x >= x1) && (row[x] >> 24 & 0xf) != 2)
          row[x] = 0;
      continue;
    }
    if (x0 > 0)
      memset(row, 0, sizeof(uint32) * x0);
    if (x1 < width)
      memset(row + x1, 0, sizeof(uint32) * (width - x1));
  }
}

static void RoomSeamRestore(Ppu *ppu) {
  while (g_seam_n > 0) {
    g_seam_n--;
    ppu->vram[g_seam_addr[g_seam_n]] = g_seam_old[g_seam_n];
  }
}

static void ConfigurePpuSideSpace() {
  // Let PPU impl know about the maximum allowed extra space on the sides and bottom
  int extra_right = 0, extra_left = 0, extra_bottom = 0;
  bool room_scroll = false;
//  printf("main %d, sub %d  (%d, %d, %d)\n", main_module_index, submodule_index, BG2HOFS_copy2, room_bounds_x.v[2 | (quadrant_fullsize_x >> 1)], quadrant_fullsize_x >> 1);
  // la scena in vista (HdFx_SceneModule: cerchio, cadute, vittorie, morte...);
  // sotto le mappe e gli altri menu quella da cui si e' aperto
  int mod = HdFx_SceneModule();
  if (mod == 14)
    mod = saved_module_for_menu;
  // ending: the place shown (HdFx_EndingScene). Not the Triforce room (25):
  // it is drawn for 256 pixels only (the 3D Triforce tiles and a repeated
  // altar in the bands), so its bands stay black
  if (HdFx_EndingScene() && main_module_index != 25)
    mod = HdFx_EndingScene();
  // mappa del mondo e mappa dell'Ocarina: nuvole anche oltre il bordo della mappa
  g_zenv.ppu->m7CloudFill = main_module_index == 14 && (submodule_index == 7 || submodule_index == 10);
  g_zenv.ppu->bg1ConeQuadrant = (mod == 7 && hdr_dungeon_dark_with_lantern && TS_copy != 0) ? g_lamp_cone_idx : -1;
  g_zenv.ppu->coneClampFixed = g_zenv.ppu->bg1ConeQuadrant >= 0 && dung_num_lit_torches != 0 &&
                               (enhanced_features0 & kFeatures0_GbaMinorFixes);
  // 11: aree speciali (Dominio di Zora...): come l'esterno, le fasce si
  // aprono solo dove l'area ha davvero dei pixel
  if (mod == 9 || mod == 11) {
    if (main_module_index == 14 && submodule_index == 7 && overworld_map_state >= 4) {
      // World map
      extra_left = kPpuExtraLeftRight, extra_right = kPpuExtraLeftRight;
      extra_bottom = 16;
    } else {
      // outdoors
      extra_left = BG2HOFS_copy2 - ow_scroll_vars0.xstart;
      extra_right = ow_scroll_vars0.xend - BG2HOFS_copy2;
      extra_bottom = ow_scroll_vars0.yend - BG2VOFS_copy2;
    }
  } else if (mod == 7 && HdFx_EndingScene() && !FsEnding_InScenes()) {
    // Ending room: the bands from its entrance data (Credits_LoadScene_Dungeon
    // loads it with Dungeon_LoadEntrance), not from the RAM, which can keep
    // the bounds of another room: then the other half of the tile map, never
    // drawn, showed as stray pixels on the right. The boss rooms after the
    // palace have no SNES entrance: their bounds are set with them
    // (FsEnding_LoadEntrance), the rule of the rooms below
    int i = WORD(which_entrance);
    const uint8 *rc = kEntranceData_relativeCoords + i * 8;
    int qm = kEntranceData_quadrant1[i] >> 5, qy = (kEntranceData_quadrant1[i] & 0xf) >> 1;
    extra_left = IntMax(BG2HOFS_copy2 - (rc[4 + qm] << 8), 0);
    extra_right = IntMax((rc[6 + qm] << 8) - BG2HOFS_copy2, 0);
    extra_bottom = IntMax((rc[2 + qy] << 8 | 0x10) - BG2VOFS_copy2, 0);
  } else if (mod == 7) {
    // indoors (anche col cono della Lanterna: la PPU tiene solo il suo
    // quadrante di BG1, vedi PpuClipLampCone)
    int qm = quadrant_fullsize_x >> 1;
    extra_left = IntMax(BG2HOFS_copy2 - room_bounds_x.v[qm], 0);
    extra_right = IntMax(room_bounds_x.v[qm + 2] - BG2HOFS_copy2, 0);

    int qy = quadrant_fullsize_y >> 1;
    extra_bottom = IntMax(room_bounds_y.v[qy + 2] - BG2VOFS_copy2, 0);
    // scorrimento verso un'altra stanza o l'altra meta' (RoomScrollBands;
    // the still room is remembered once per game frame, in ZeldaRunFrame)
    room_scroll = RoomScrollActive();
  } else if (mod == 20 && attract_sequence >= 2 && attract_sequence <= 4) {
    // Rooms of the intro (throne room, Zelda's cell, the maiden's warp): as
    // indoors, only the room part the game uses. Their camera is kept within
    // 512 pixels (Attract_PrepFinish), the bounds are those of the room
    int qm = quadrant_fullsize_x >> 1, qy = quadrant_fullsize_y >> 1;
    int lx = room_bounds_x.v[qm] & 0x1ff, ly = room_bounds_y.v[qy] & 0x1ff;
    int hx = lx + room_bounds_x.v[qm + 2] - room_bounds_x.v[qm];
    int hy = ly + room_bounds_y.v[qy + 2] - room_bounds_y.v[qy];
    extra_left = IntMax(BG2HOFS_copy2 - lx, 0);
    extra_right = IntMax(hx - BG2HOFS_copy2, 0);
    extra_bottom = IntMax(hy - BG2VOFS_copy2, 0);
  } else if (mod == 26 && !Credits_StepIsScene(submodule_index)) {
    // the last screen of the ending (the Triforce, the deaths, the end): its
    // sky and trees (BG2) fill the whole 64-column map, so they go on to the
    // edges; the texts stay in the middle
    extra_left = kPpuExtraLeftRight, extra_right = kPpuExtraLeftRight;
    extra_bottom = 16;
  } else if (mod == 20 || mod == 0 || mod == 1 || mod == 18 || ScreensIt_FileSelectShown(g_zenv.ppu)) {
    // (18: schermo rosso e nero della morte, senza il mondo)
    extra_left = kPpuExtraLeftRight, extra_right = kPpuExtraLeftRight;
    extra_bottom = 16;
  }
  if (HdWorld_Active()) {
    // Mondo continuo: oltre il bordo il fondale arriva dalle immagini delle aree
    PpuSetExtraSideSpace(g_zenv.ppu, kPpuExtraLeftRight, kPpuExtraLeftRight, 16);
    return;
  }
  // (schermo rosso e nero della morte: tutto lo schermo, senza spostamento)
  if ((g_render_bias_x | g_render_bias_y) && mod != 18) {
    // Un valore negativo (durante le transizioni) vuol dire "nessun limite"
    if (extra_left >= 0) extra_left = IntMax(extra_left + g_render_bias_x, 0);
    if (extra_right >= 0) extra_right = IntMax(extra_right - g_render_bias_x, 0);
    if (extra_bottom >= 0) extra_bottom = IntMax(extra_bottom - g_render_bias_y, 0);
  }
  if (room_scroll)
    RoomScrollBands(&extra_left, &extra_right, &extra_bottom);
  PpuSetExtraSideSpace(g_zenv.ppu, extra_left, extra_right, extra_bottom);
}

// Posizione visiva della telecamera negli ultimi due frame di gioco
static int g_vis_prev_x, g_vis_prev_y, g_vis_cur_x, g_vis_cur_y;

// Wide screen outdoors without the continuous world: the game stops its
// camera at the area edge for a 256x224 screen, so the bands past the edge
// were black (Link stayed in the middle), as were the 16 extra rows of
// "extend_y" at the bottom edge. The view is pushed back inside the area so
// the screen always shows it, as the 4:3 screen does. One rule: the view
// shift is g_edge_d (x, y), also read by the sprite margins (ZeldaEdgeLockDx)
static int g_edge_d[2], g_edge_from[2];
static bool g_edge_snap = true, g_edge_settle, g_edge_in_trans;
static float g_edge_prog;  // furthest view progress of the passage (EdgeTransProgress)
int g_view_extra_top, g_view_extra_bottom;  // sprite.h SpriteDraw_YVisible

int ZeldaEdgeLockDx(void) {
  return g_edge_d[0];
}

// Top-left corner and size of an outdoor area (any of its screens), as
// hd_world.c AreaRect
static void OwAreaRect(int screen, int *x, int *y, int *size) {
  int i = screen & 0x3f;
  *x = kOverworld_OffsetBaseX[i], *y = kOverworld_OffsetBaseY[i];
  *size = kOverworldMapIsSmall[i] ? 512 : 1024;
}

// What the screen shows past the game's 256x224 one: left and right bands,
// extra rows at the bottom (extend_y)
static int EdgeExtra(int axis) {
  Ppu *ppu = g_zenv.ppu;
  if (axis == 0)
    return ppu->extraLeftRight;
  return (ppu->renderFlags & kPpuRenderFlags_Height240) ? 16 : 0;
}

// Shift along an axis that keeps the screen inside the area whose game camera
// goes from lo to hi: in x the bands on both sides, in y the extra rows below
static int EdgeLockTarget(int axis, int g, int lo, int hi) {
  int e = EdgeExtra(axis);
  int a = lo + (axis == 0 ? e : 0), b = hi - e;
  if (a > b)  // area narrower than the screen: centred
    return (lo + hi) / 2 - g;
  return g < a ? a - g : g > b ? b - g : 0;
}

static void EdgeSettle(int axis, int t) {
  int d = t - g_edge_d[axis];
  if (abs(d) <= 2) {
    g_edge_d[axis] = t;
  } else {
    int step = d / 5;
    g_edge_d[axis] += step ? step : (d > 0 ? 1 : -1);
  }
}

// Shifts along an axis that keep the screen inside the area (as
// EdgeLockTarget); false if the area is narrower than the screen
static bool EdgeLockRange(int axis, int g, int lo, int hi, int *dmin, int *dmax) {
  int e = EdgeExtra(axis);
  *dmin = lo + (axis == 0 ? e : 0) - g, *dmax = hi - e - g;
  return *dmin <= *dmax;
}

// Game camera along each axis in the frame before (EdgeFollow)
static int g_edge_prev_g[2];

// After a passage the shift left over goes to its target only while the game
// camera moves along that axis, as long as the screen stays inside the area:
// the view stays still while Link stands or walks across. It used to slide
// back by itself (23 px sideways after going down from area 0x10 to 0x18).
// Towards the camera's move it adds one pixel a frame, against it the view
// waits for the camera
static void EdgeFollow(int axis, int t, int g, int lo, int hi) {
  int d = g_edge_d[axis], dmin, dmax;
  if (!EdgeLockRange(axis, g, lo, hi, &dmin, &dmax) || d < dmin || d > dmax) {
    EdgeSettle(axis, t);
    return;
  }
  int dg = g - g_edge_prev_g[axis], want = t - d;
  if (dg == 0 || want == 0 || abs(dg) > 16)
    return;
  int step = (want > 0) != (dg > 0) ? IntMin(abs(dg), abs(want)) : 1;
  g_edge_d[axis] += want > 0 ? step : -step;
}

// Rooms, as outdoors: the view stays inside the part of the room the game
// shows. Down, the extra rows (extend_y): in the upper part of a room the
// camera stops 16 rows before the part below, which the game hides, and they
// were black until the scroll to the lower part. Sideways the view stays
// centred on the game camera, as in snesrev: stopped at the side walls it
// slid sideways in the scrolls up and down (85 px into the Lanmolas' room)
static int EdgeRoomTarget(int axis, int g) {
  if (axis == 0)
    return 0;
  int qy = quadrant_fullsize_y >> 1;
  // signed: after Ganon dies his room's top bound is -64; read as 65472 the
  // view went 32728 rows away and Link and the sprites were not drawn
  return EdgeLockTarget(1, g, (int16)room_bounds_y.v[qy], (int16)room_bounds_y.v[qy + 2]);
}

// Fast transitions: the progress of the view (HdTrans_ViewProgress) only goes
// forward within a passage. In its last steps, with the scroll over, the
// passage can restart in hd_trans.c with its progress at 0: the view went
// back to the shift it had at the start and, once the room was still, slid
// again to the same place (a jump of 16 px going up into a room)
static float EdgeTransProgress(float prog) {
  if (prog < g_edge_prog)
    prog = g_edge_prog;
  return g_edge_prog = prog;
}

// The map of a dungeon is open (steps 1-5, classic or modern): the scroll is
// the map's, not the room's
static bool DungeonMapScrolls(void) {
  return main_module_index == 14 && submodule_index == 3 && player_is_indoors &&
         overworld_map_state >= 1 && overworld_map_state <= 5;
}

// State of UpdateEdgeLock between two game frames (explained there)
static int s_kind;
static bool s_warp, s_follow_x, s_follow_y;
static int s_pass_gy = -1;
static int s_scroll;  // 0 none, 1 start seen, 2 scrolling (target known)
static int s_held_area = -1;  // area at the start of a passage held below
static int s_scroll_axis, s_scroll_cam0, s_scroll_end, s_scroll_to[2], s_scroll_from[2];

static void UpdateEdgeLock(int gx, int gy, bool trans) {
  int prev_g[2] = { g_edge_prev_g[0], g_edge_prev_g[1] };
  g_edge_prev_g[0] = gx, g_edge_prev_g[1] = gy;
  int mod = HdFx_SceneModule();
  if (mod == 14)
    mod = saved_module_for_menu;
  bool off = HdWorld_Active() || HdWorld_SpecialExitView() || HdFx_EndingScene() || g_zenv.ppu->mode == 7;
  // 1 = outdoors, 2 = room
  int kind = off ? 0 :
      (mod == 9 || mod == 11) && overworld_screen_index < 0x80 && (EdgeExtra(0) | EdgeExtra(1)) ? 1 :
      mod == 7 && EdgeExtra(1) ? 2 : 0;
  if (kind != s_kind && !(main_module_index == 14 && g_zenv.ppu->mode == 7))
    g_edge_snap = true, s_kind = kind;  // another scene: no slide from the old shift
  if (kind == 0) {
    // (world map in mode 7: held, the shift comes back when it closes)
    if (!(main_module_index == 14 && g_zenv.ppu->mode == 7))
      g_edge_d[0] = g_edge_d[1] = 0;
    g_edge_in_trans = false;
    return;
  }
  // The map of a dungeon scrolls from 0: the room's scroll is back at step 6.
  // A state loaded with the map open has its shift still to take (snap): taken
  // from the map's scroll it was wrong, and the room came back 16 pixels off
  // until the map had closed
  if (DungeonMapScrolls()) {
    if (g_edge_snap)
      g_edge_d[0] = g_edge_d[1] = 0;
    return;
  }
  if (kind == 2) {
    // Warp tile: Link stays where he is on the screen, as in the 4:3 view
    // (on GBA too): the shift is held through the warp and after it, then
    // taken only while the game camera moves (it used to slide sideways once
    // the new room showed, or Link jumped across the black screen)
    if (main_module_index == 7 && submodule_index == 0x15)
      s_warp = true;
    int g[2] = { gx, gy };
    int t[2] = { EdgeRoomTarget(0, gx), EdgeRoomTarget(1, gy) };
    // A passage in which the game camera does not move up or down (a scroll
    // to the room on the left or right) leaves the view where it is along y:
    // the extra rows of the new room part could ask for another shift (12 px
    // up from a room with two parts into one with the upper part only), and
    // the view drifted up or down in a sideways scroll. The rest is taken
    // later, only while the game camera moves along y (EdgeFollow)
    bool passage = trans || (main_module_index == 7 && submodule_index != 0 && !g_edge_snap);
    if (passage && s_pass_gy < 0)
      s_pass_gy = gy;
    if (trans) {
      // room scroll (HdTrans_ViewProgress): room_bounds is already the new part's
      if (!g_edge_in_trans)
        g_edge_in_trans = true, g_edge_from[0] = g_edge_d[0], g_edge_from[1] = g_edge_d[1], g_edge_prog = 0;
      g_edge_snap = false, g_edge_settle = true;
      int axis, cam_end;
      float prog;
      if (!HdTrans_ViewProgress(&axis, &cam_end, &prog)) {
        g_edge_d[0] = g_edge_d[1] = 0;
        return;
      }
      prog = EdgeTransProgress(prog);
      for (int i = 0; i < 2; i++) {
        int to = i == 1 && axis == 0 ? g_edge_from[1] : EdgeRoomTarget(i, axis == i ? cam_end : g[i]);
        g_edge_d[i] = (int)floorf(g_edge_from[i] + (to - g_edge_from[i]) * prog + 0.5f);
      }
      return;
    }
    g_edge_in_trans = false;
    // Spiral stairs: the screen is faded out before the new room is loaded
    // (step 3 on), so the view takes its place in the dark. It used to keep
    // the shift of the room left and slide to the new one after Link had
    // arrived (85 px, from a wide room by its west wall to a narrow one)
    if (main_module_index == 7 && submodule_index == 0x0e && subsubmodule_index >= 3) {
      g_edge_d[0] = t[0], g_edge_d[1] = t[1];
      g_edge_settle = false, s_follow_x = s_follow_y = false;
      s_pass_gy = -1;
      return;
    }
    // Slow passages of the room (no fast transitions: scroll to the other
    // part, stairs...): room_bounds is already the new part's from the start,
    // so the target jumped there at once (up to a whole screen) while the game
    // still scrolled. Held as outdoors, then it slides to its place
    if (passage) {
      g_edge_settle = true;
      return;
    }
    if (s_pass_gy >= 0) {
      s_follow_y = (s_pass_gy == gy || s_warp) && main_module_index == 7;
      s_follow_x = s_warp && main_module_index == 7;
      s_pass_gy = -1;
    }
    s_warp = false;
    if (main_module_index != 7 || g_edge_snap || !g_edge_settle) {
      // (menus over the room: held, unless the scene just changed)
      if (main_module_index == 7 || g_edge_snap)
        g_edge_d[0] = t[0], g_edge_d[1] = t[1], g_edge_snap = false, g_edge_settle = false, s_follow_y = false,
        s_follow_x = false;
    } else {
      if (s_follow_x) {
        int want = t[0] - g_edge_d[0], dg = gx - prev_g[0];
        if (want != 0 && dg != 0 && abs(dg) <= 16) {
          int step = (want > 0) != (dg > 0) ? IntMin(abs(dg), abs(want)) : 1;
          g_edge_d[0] += want > 0 ? step : -step;
        }
        s_follow_x = g_edge_d[0] != t[0];
      } else {
        EdgeSettle(0, t[0]);
      }
      if (s_follow_y) {
        // (as outdoors, without its check that the view stays inside: here
        // past it there are only the hidden rows of the room)
        int want = t[1] - g_edge_d[1], dg = gy - prev_g[1];
        if (want != 0 && dg != 0 && abs(dg) <= 16) {
          int step = (want > 0) != (dg > 0) ? IntMin(abs(dg), abs(want)) : 1;
          g_edge_d[1] += want > 0 ? step : -step;
        }
        s_follow_y = g_edge_d[1] != t[1];
      } else {
        EdgeSettle(1, t[1]);
      }
      g_edge_settle = g_edge_d[0] != t[0] || g_edge_d[1] != t[1];
    }
    return;
  }
  int g[2] = { gx, gy };
  if (trans) {
    // Fast transition: one smooth move from the shift at its start to the
    // one at its end, along with the view (HdTrans_ViewProgress). The new
    // area's camera bounds arrive only at the end of the passage: its edges
    // come from the area index and size, set at its start
    if (!g_edge_in_trans)
      g_edge_in_trans = true, g_edge_from[0] = g_edge_d[0], g_edge_from[1] = g_edge_d[1], g_edge_prog = 0;
    g_edge_snap = false, g_edge_settle = true;  // any rest slides away after
    int axis, cam_end;
    float prog;
    if (!HdTrans_ViewProgress(&axis, &cam_end, &prog)) {
      g_edge_d[0] = g_edge_d[1] = 0;
      return;
    }
    prog = EdgeTransProgress(prog);
    int org[2], size;
    OwAreaRect(overworld_screen_index, &org[0], &org[1], &size);
    // camera bounds as Overworld_SetCameraBoundaries (kOverworld_Size1/2)
    int hi[2] = { org[0] + size - 256, org[1] + size - 512 + 0x11e };
    for (int i = 0; i < 2; i++) {
      int end = axis == i ? cam_end : g[i];
      int to = EdgeLockTarget(i, end, org[i], hi[i]);
      // across the passage the view stays where it is if the new area
      // allows it (EdgeFollow takes the rest later): it went sideways
      // with the scroll down from area 0x10 into 0x18
      int dmin, dmax;
      if (axis != i && EdgeLockRange(i, end, org[i], hi[i], &dmin, &dmax))
        to = IntMin(IntMax(g_edge_from[i], dmin), dmax);
      g_edge_d[i] = (int)floorf(g_edge_from[i] + (to - g_edge_from[i]) * prog + 0.5f);
    }
    return;
  }
  g_edge_in_trans = false;
  int t[2] = { EdgeLockTarget(0, gx, ow_scroll_vars0.xstart, ow_scroll_vars0.xend),
               EdgeLockTarget(1, gy, ow_scroll_vars0.ystart, ow_scroll_vars0.yend) };
  if (main_module_index != 9 && main_module_index != 11) {
    // circle opening or closing on the area: right away; menus, dialogues
    // and potions over the area: the view stays where it is. The flute brings
    // Link to another area, which fades in from black (step 7 on): its own
    // shift right away. The one of the area left was kept for the whole fade,
    // with a black band at the edge (71 px on the Death Mountain)
    bool flute_arrival = main_module_index == 14 && submodule_index == 10 && overworld_map_state >= 7;
    if (main_module_index == 15 || main_module_index == 16 || flute_arrival || g_edge_snap)
      g_edge_d[0] = t[0], g_edge_d[1] = t[1], g_edge_snap = false, g_edge_settle = false;
    return;
  }
  // Scroll of the game's own passage between two areas (slow transitions, and
  // always the ones of areas with overlays, as from 0x42 into the woods 0x40,
  // which the fast ones do not cover): the shift moved only after the scroll,
  // a slide of up to twice the band. It goes along with the game camera
  // instead, from the shift at the start of the scroll to the one of the
  // camera's target in the new area (bounds from the area index, as above)
  // The start of the scroll gives the camera's start and the shift to leave;
  // its first step the camera's target (kept: the ease off at the end changes
  // the game's one), followed up to the end of the ease off
  int sm = submodule_index;
  bool start = sm == 5 || sm == 0x13, run = sm == 6 || sm == 0x14, ease = sm == 7 || sm == 0x15;
  if (start && !g_edge_snap) {
    int y = overworld_screen_transition & 3;
    s_scroll = 1, s_scroll_axis = y < 2 ? 1 : 0, s_scroll_cam0 = g[s_scroll_axis];
    s_scroll_from[0] = g_edge_d[0], s_scroll_from[1] = g_edge_d[1];
  } else if ((run && s_scroll >= 1) || (ease && s_scroll == 2)) {
    int axis = s_scroll_axis;
    if (s_scroll == 1) {
      int y = overworld_screen_transition & 3;
      s_scroll_end = (&up_down_scroll_target)[y] - (y == 0 ? 2 : 0);
      int org[2], size;
      OwAreaRect(overworld_screen_index, &org[0], &org[1], &size);
      int hi[2] = { org[0] + size - 256, org[1] + size - 512 + 0x11e };
      for (int i = 0; i < 2; i++)
        s_scroll_to[i] = EdgeLockTarget(i, axis == i ? s_scroll_end : g[i], org[i], hi[i]);
      s_scroll = 2;
    }
    int span = s_scroll_end - s_scroll_cam0;
    if (span == 0 || abs(span) > 1024) {
      s_scroll = 0;
    } else {
      float prog = (float)(g[axis] - s_scroll_cam0) / (float)span;
      prog = prog < 0 ? 0 : prog > 1 ? 1 : prog;
      for (int i = 0; i < 2; i++)
        g_edge_d[i] = (int)floorf(s_scroll_from[i] + (s_scroll_to[i] - s_scroll_from[i]) * prog + 0.5f);
      g_edge_settle = true;  // any rest slides away after
      return;
    }
  } else if (!start && !run && !ease) {
    s_scroll = 0;
  }
  // Link walking out of a house (10, 11) or out of a special area (31: under
  // the bridge, the Master Sword woods): the game camera follows him as in
  // play, so the shift does too. Held, the view went 11 px with the camera
  // and then came back once play went on
  bool exit_walk = main_module_index == 9 && (sm == 10 || sm == 11 || sm == 31);
  if (submodule_index != 0 && !exit_walk) {
    // other passages (warps): held, then it slides back. One that loads
    // another area (whirlpool, special areas) takes the new area's shift
    // there: the old one was kept over the new area for the whole trip and
    // slid away only once play went on (96 px in 18:9 from the whirlpool of
    // 0x3F into 0x12)
    if (s_held_area >= 0 && s_held_area != overworld_screen_index)
      g_edge_snap = true;
    s_held_area = overworld_screen_index;
    if (g_edge_snap)
      g_edge_d[0] = t[0], g_edge_d[1] = t[1], g_edge_snap = false;
    g_edge_settle = true;
    return;
  }
  s_held_area = -1;
  if (g_edge_snap || !g_edge_settle) {
    g_edge_d[0] = t[0], g_edge_d[1] = t[1], g_edge_snap = false, g_edge_settle = false;
  } else {
    g_edge_prev_g[0] = prev_g[0], g_edge_prev_g[1] = prev_g[1];
    EdgeFollow(0, t[0], gx, ow_scroll_vars0.xstart, ow_scroll_vars0.xend);
    EdgeFollow(1, t[1], gy, ow_scroll_vars0.ystart, ow_scroll_vars0.yend);
    g_edge_prev_g[0] = gx, g_edge_prev_g[1] = gy;
    g_edge_settle = g_edge_d[0] != t[0] || g_edge_d[1] != t[1];
  }
}

// Outdoors without the continuous world the PPU map holds only what the game
// loaded around its camera (the wide bands included); a small area entered by
// a scroll has a part still from the area before, and an area change writes
// the new columns over the far side of the 512 px map. The view pushed inside
// the area (UpdateEdgeLock) shows up to twice the band on one side, so for
// the drawing of the frame every visible tile past the loaded columns is
// taken from the map of the area it belongs to: the current one from
// dung_bg2, the one just left from its copy made while the game was still
// (OwSeamRemember). RoomSeamRestore puts the map back. Same idea as the room
// seam above
static uint16 g_ow_snap[64 * 64];
static int g_ow_snap_area = -1;

static bool OwSeamScene(void) {
  int mod = HdFx_SceneModule(), live;
  // the HD additions are off while the outdoor map is not loaded yet (the
  // mirror wave after Agahnim, the even steps of the ending): dung_bg2 still
  // holds the room, whose tiles read as map16 numbers went past the end of
  // the map8 table (crash on the way to the Pyramid)
  if (mod != 14 && !HdFx_InGameplay(&live))
    return false;
  if (mod == 14)
    mod = saved_module_for_menu;
  return (mod == 9 || mod == 11) && !HdWorld_Active() && overworld_screen_index < 0x80 &&
         (EdgeExtra(0) | EdgeExtra(1)) != 0 && g_zenv.ppu->mode == 1;
}

static void OwSeamRemember(void) {
  if (main_module_index != 9 || submodule_index != 0 || !OwSeamScene())
    return;
  memcpy(g_ow_snap, dung_bg2, sizeof(g_ow_snap));
  g_ow_snap_area = overworld_screen_index & 0x3f;
}

// A tile of an area other than the current one and the one just left, in
// sight at the corner of a passage (the view pushed sideways inside one of
// them): from the world map (HdWorld_AnyAreaTile). It showed whatever the
// tile map held there
static bool InAnyArea(int wx, int wy, uint16 *m16) {
  int v = HdWorld_AnyAreaTile(wx, wy);
  if (v < 0)
    return false;
  *m16 = (uint16)v;
  return true;
}

static void OwSeamPatch(Ppu *ppu, int width, int height) {
  if (!OwSeamScene())
    return;
  int ext = (width - 256) / 2;
  int gx = BG2HOFS_copy2, gy = BG2VOFS_copy2;
  // columns the game keeps loaded (whole 16 px ones), as LoadedColumns, and
  // the rows of its 224 line screen (the extra ones of extend_y count as not
  // loaded: dung_bg2 has them anyway)
  int in_x0 = (gx - ext + 15) & ~15, in_x1 = (gx + 256 + ext) & ~15;
  int in_y0 = (gy + 1 + 15) & ~15, in_y1 = (gy + 1 + 224) & ~15;
  int base_x = gx + ppu->bgBiasX - ext, base_y = gy + ppu->bgBiasY + 1;
  if (base_x >= in_x0 && base_x + width <= in_x1 && base_y >= in_y0 && base_y + height <= in_y1)
    return;
  int ax, ay, as, ox = 0, oy = 0, os = 0;
  OwAreaRect(overworld_screen_index, &ax, &ay, &as);
  bool old = g_ow_snap_area >= 0 && g_ow_snap_area != (overworld_screen_index & 0x3f);
  if (old)
    OwAreaRect(g_ow_snap_area, &ox, &oy, &os);
  const uint16 *map8 = GetMap16toMap8Table();
  BgLayer *bg = &ppu->bgLayer[1];
  for (int y = -8; y < height + 8; y += 8) {
    int wy = (base_y + y) & ~7;
    for (int x = -8; x < width + 8; x += 8) {
      int wx = (base_x + x) & ~7;
      if (wx >= in_x0 && wx < in_x1 && wy >= in_y0 && wy < in_y1)
        continue;
      uint16 m16;
      if (wx >= ax && wx < ax + as && wy >= ay && wy < ay + as)
        m16 = dung_bg2[((wy - ay) >> 4) * 64 + ((wx - ax) >> 4)];
      else if (old && wx >= ox && wx < ox + os && wy >= oy && wy < oy + os)
        m16 = g_ow_snap[((wy - oy) >> 4) * 64 + ((wx - ox) >> 4)];
      else if (!InAnyArea(wx, wy, &m16))
        continue;
      uint16 v = map8[m16 * 4 + (wy >> 3 & 1) * 2 + (wx >> 3 & 1)];
      int a = SeamTileAddr(bg, wy >> 3 & 63, wx >> 3 & 63);
      if (ppu->vram[a] == v || g_seam_n >= kSeamMax)
        continue;
      g_seam_addr[g_seam_n] = a, g_seam_old[g_seam_n] = ppu->vram[a];
      g_seam_n++;
      ppu->vram[a] = v;
    }
  }
}

// The classic dungeon map is on the screen (from its drawing to its fade to
// black): a screen of its own, without the room's view
static bool ClassicDungeonMapShown(void) {
  return DungeonMapScrolls() && !HdInv_MapScreen();
}

// Displays above 60 Hz: where each owner of sprite pieces was at the last two
// game frames (Link on the ground and as drawn in the air, the 16 enemies,
// the ancillae), so that between two game frames its pieces are drawn between
// the two places, as the scenery is (SpriteInterpPatch)
typedef struct InterpPlace { int16 x, y; uint16 on; } InterpPlace;
enum { kInterpLink, kInterpLinkAir, kInterpSprite, kInterpAncilla = kInterpSprite + 16,
       kInterpPlaces = kInterpAncilla + kAncilla_Slots };
static InterpPlace g_interp_place[2][kInterpPlaces];  // [0] previous frame, [1] last frame
static uint8 g_interp_place_frame[2];                // frame_counter of each
int LinkOam_DrawnHeight(void);                       // player_oam.c
extern uint16 g_sprite_drawn_frame[16], g_sprite_drawn_x[16], g_sprite_drawn_y[16];  // sprite.c
extern uint16 g_ancilla_drawn_frame[kAncilla_Slots], g_ancilla_drawn_x[kAncilla_Slots], g_ancilla_drawn_y[kAncilla_Slots];  // ancilla.c

// The place where the owner was drawn in the frame when known (many enemies
// draw before they move: their place at the end of the frame is one frame
// ahead of their pieces, and the pieces went back by a pixel at every frame),
// otherwise its place. "on" tells the two apart: only places of the same
// kind are compared
static void InterpPlacesRemember(void) {
  memcpy(g_interp_place[0], g_interp_place[1], sizeof(g_interp_place[1]));
  g_interp_place_frame[0] = g_interp_place_frame[1];
  g_interp_place_frame[1] = frame_counter;
  InterpPlace *p = g_interp_place[1];
  uint16 now = frame_counter | 0x100;
  int lx = link_x_coord + g_trans_link_dx, ly = link_y_coord + g_trans_link_dy;
  p[kInterpLink] = (InterpPlace){ (int16)lx, (int16)ly, 1 };
  p[kInterpLinkAir] = (InterpPlace){ (int16)lx, (int16)(ly - LinkOam_DrawnHeight()), 1 };
  for (int k = 0; k < 16; k++) {
    InterpPlace *q = &p[kInterpSprite + k];
    if (g_sprite_drawn_frame[k] == now) {
      *q = (InterpPlace){ (int16)g_sprite_drawn_x[k], (int16)g_sprite_drawn_y[k], 2 };
    } else {
      int z = sprite_z[k] >= 0xf0 ? (int8)sprite_z[k] : sprite_z[k];
      *q = (InterpPlace){ (int16)(sprite_x_hi[k] << 8 | sprite_x_lo[k]),
                          (int16)((sprite_y_hi[k] << 8 | sprite_y_lo[k]) - z), sprite_state[k] != 0 };
    }
  }
  // the medallion spells have no place of their own (ResolveSpritePositions)
  for (int k = 0; k < kAncilla_Slots; k++) {
    uint8 t = ancilla_type[k];
    bool drawn = g_ancilla_drawn_frame[k] == now;
    p[kInterpAncilla + k] = (InterpPlace){ (int16)(drawn ? g_ancilla_drawn_x[k] : ancilla_x_hi[k] << 8 | ancilla_x_lo[k]),
                                           (int16)(drawn ? g_ancilla_drawn_y[k] : ancilla_y_hi[k] << 8 | ancilla_y_lo[k]),
                                           (t == 0x18 || t == 0x19 || t == 0x1c || !t) ? 0 : t | drawn << 8 };
  }
}

// Va chiamata una volta per frame di gioco (non per ogni disegno). La vista
// e' quella del gioco, oppure con il mondo continuo la telecamera "libera"
// che non si ferma ai bordi dell'area; le transizioni veloci la spostano
// durante il passaggio.
static void ZeldaUpdateCamera() {
  int gx = BG2HOFS_copy2, gy = BG2VOFS_copy2;
  int lx = gx, ly = gy;
  HdWorld_UpdateCamera(&lx, &ly);
  // Transizioni veloci: durante il passaggio la vista la decide hd_trans.c
  int trans_x, trans_y;
  // (without the edge shift, which moves on its own: UpdateEdgeLock)
  bool trans = HdTrans_Update(g_cam_dx - g_edge_d[0], g_cam_dy - g_edge_d[1], &trans_x, &trans_y);
  // la vista non deve uscire dalla mappa del mondo
  HdWorld_ClampView(&lx, &ly);
  UpdateEdgeLock(gx, gy, trans);
  lx += g_edge_d[0], ly += g_edge_d[1];
  g_cam_dx = lx - gx;
  g_cam_dy = ly - gy;
  g_view_shift_x = trans ? trans_x : 0, g_view_shift_y = trans ? trans_y : 0;
  if (trans)
    g_cam_dx += trans_x, g_cam_dy += trans_y;
  g_view_wx = lx, g_view_wy = ly;
  // (ending: its figures are drawn at the game camera, not in a world view)
  g_view_valid = HdWorld_Active() && !HdFx_EndingScene();
  // rows shown above the game camera (edge lock, fast transitions): the
  // sprite pieces there are drawn too (SpriteDraw_YVisible)
  // The sprites of the next frame draw before its camera moves: in a scroll
  // passage the game camera goes up to 16 pixels a frame, so 16 more rows
  // (the top of the lumberjacks' tree canopy vanished every other frame)
  g_view_extra_top = g_view_valid || g_cam_dy >= 0 ? 0 : 16 - g_cam_dy;
  g_view_extra_bottom = g_view_valid || g_cam_dy <= 0 ? 0 : 16 + g_cam_dy;
  g_vis_prev_x = g_vis_cur_x, g_vis_prev_y = g_vis_cur_y;
  g_vis_cur_x = gx + g_cam_dx, g_vis_cur_y = gy + g_cam_dy;
  InterpPlacesRemember();
}

// Calcola lo spostamento da applicare al disegno. Con lo schermo oltre i
// 60 Hz, fra due frame di gioco si disegna il fondale a meta' strada fra la
// posizione precedente e quella attuale. The sprites are not moved with it:
// each follows its owner instead (SpriteInterpPatch), so Link, whom the view
// follows, stays still. g_interp_view_dx/dy is the view's move since the frame
// before when the scenery is interpolated (0 when it is not).
static int g_interp_view_dx, g_interp_view_dy;
static void ApplyRenderBias() {
  int ix = 0, iy = 0;
  g_interp_view_dx = g_interp_view_dy = 0;
  if (g_interp_alpha < 1.0f) {
    int dx = g_vis_cur_x - g_vis_prev_x, dy = g_vis_cur_y - g_vis_prev_y;
    if (abs(dx) <= 24 && abs(dy) <= 24) {
      float back = 1.0f - g_interp_alpha;
      ix = -(int)floorf(dx * back + 0.5f);
      iy = -(int)floorf(dy * back + 0.5f);
      g_interp_view_dx = dx, g_interp_view_dy = dy;
    }
  }
  g_render_bias_x = g_cam_dx + ix;
  g_render_bias_y = g_cam_dy + iy;
  Ppu *ppu = g_zenv.ppu;
  int obj_x = g_cam_dx, obj_y = g_cam_dy;
  // Mode 7 (mappa del mondo, dell'Ocarina): la telecamera libera del mondo
  // continuo non c'entra; con Link vicino al bordo dell'area spostava di
  // decine di pixel l'icona di Link e i segnalini rispetto alla mappa
  // The classic dungeon map likewise: the room's view (the edge lock of the
  // extend_y rows) moved its floors and sprites 16 pixels down
  if (ppu->mode == 7 || ClassicDungeonMapShown())
    g_render_bias_x = g_render_bias_y = obj_x = obj_y = g_interp_view_dx = g_interp_view_dy = 0;
  ppu->bgBiasX = g_render_bias_x, ppu->bgBiasY = g_render_bias_y;
  ppu->objBiasX = obj_x, ppu->objBiasY = obj_y;
}

// The bands beside the 256 pixels that show the place: the next game frame reads
// them (Sprite_PrepOamCoordOrDoubleRet pauses the enemies out of them), so they are
// worked out after every game frame, not only when one is drawn. Before, in
// turbo and in the rewind the enemies in the bands followed another frame's
static void UpdateSideSpace(void) {
  ApplyRenderBias();
  if (g_zenv.ppu->extraLeftRight != 0 || (g_zenv.ppu->renderFlags & kPpuRenderFlags_Height240))
    ConfigurePpuSideSpace();
}

extern uint8 g_link_oam_ground[128];  // player_oam.c
int LinkOam_DrawnHeight(void);        // player_oam.c
extern uint8 g_link_oam_mask[128], g_link_oam_real_f0[128], g_sprite_oam_owner[128], g_oam_real_f0[128];
extern uint8 g_ancilla_oam_owner[128];  // ancilla.c
extern uint16 g_ancilla_oam_frame[128];
extern uint16 g_follower_drawn_x, g_follower_drawn_y, g_follower_drawn_frame;  // tagalong.c

// Displays above 60 Hz, between two game frames: the scenery is drawn between
// the last two places of the view (ApplyRenderBias), and so is each sprite
// piece between the last two places of its owner. Before, the pieces stayed
// on the last frame: with the view scrolling, the enemies and what lies on
// the ground shook against the ground (one pixel back and forth 60 times a
// second). Link, whom the view follows, moves with it and stays still. The
// pieces of the enemies and ancillae follow their own move, so they no longer
// go in 60 Hz steps either; the garnishes and the pieces with a place of their
// own are on the ground; the others (screen pieces, the follower) stay as
// they are. The game's OAM is moved for the drawing only and put back after
// it (SpriteInterpRestore), so that every reader of the pieces sees the same
// place.
static int g_interp_oam_n;
static uint8 g_interp_oam_idx[128];
static uint16 g_interp_oam_old[128], g_interp_oam_new[128], g_interp_oam_hi_old[16];

static int InterpRound(float v) {
  return (int)floorf(v + 0.5f);
}

static void SpriteInterpPatch(Ppu *ppu) {
  g_interp_oam_n = 0;
  if (g_interp_alpha >= 1.0f || (uint8)(g_interp_place_frame[1] - g_interp_place_frame[0]) != 1 ||
      g_interp_place_frame[1] != frame_counter)
    return;
  extern uint16 g_garnish_oam_frame[128], g_oam_own_place_frame[128];
  float back = 1.0f - g_interp_alpha;
  bool air = LinkOam_DrawnHeight() > 0;
  memcpy(g_interp_oam_hi_old, &ppu->oam[0x100], sizeof(g_interp_oam_hi_old));
  for (int i = 0; i < 128; i++) {
    uint16 v = ppu->oam[i * 2];
    int yy = v >> 8;
    if (yy == 0xf0)
      continue;  // not shown (SetOamHelper0)
    int k = -1, o = g_sprite_oam_owner[i], a = g_ancilla_oam_owner[i];
    uint16 now = frame_counter | 0x100;
    if (g_link_oam_mask[i])
      k = air && !g_link_oam_ground[i] ? kInterpLinkAir : kInterpLink;
    else if (o < 16)
      k = kInterpSprite + o;
    else if (o == 0xff && g_ancilla_oam_frame[i] == now && a < kAncilla_Slots)
      k = kInterpAncilla + a;
    else if (!(g_garnish_oam_frame[i] == now || g_oam_own_place_frame[i] == now))
      continue;
    // the owner's own move since the frame before; one that has just
    // appeared (or jumped far) is taken as still on the ground
    int mx = 0, my = 0;
    if (k >= 0) {
      const InterpPlace *p0 = &g_interp_place[0][k], *p1 = &g_interp_place[1][k];
      if (p0->on && p0->on == p1->on) {
        mx = (int16)(p1->x - p0->x), my = (int16)(p1->y - p0->y);
        if (abs(mx) > 24 || abs(my) > 24)
          mx = my = 0;
      }
    }
    // how far the piece still moves on the screen (its owner's move less the
    // view's), rounded once: rounding the two moves apart, Link, whom the view
    // follows at a different pace, shook by one pixel
    int dx = InterpRound((g_interp_view_dx - mx) * back), dy = InterpRound((g_interp_view_dy - my) * back);
    int ny = (yy + dy) & 0xff;
    if (ny == 0xf0)
      dy = 0, ny = yy;  // would hide it
    if (dx == 0 && dy == 0)
      continue;
    int hw = 0x100 + (i >> 3), sh = (i & 7) * 2;
    int x = ((v & 0xff) | (ppu->oam[hw] >> sh & 1) << 8) + dx;
    uint16 nv = (uint16)(ny << 8 | (x & 0xff));
    ppu->oam[i * 2] = nv;
    ppu->oam[hw] = (ppu->oam[hw] & ~(1 << sh)) | (x >> 8 & 1) << sh;
    g_interp_oam_idx[g_interp_oam_n] = (uint8)i;
    g_interp_oam_old[g_interp_oam_n] = v, g_interp_oam_new[g_interp_oam_n++] = nv;
  }
}

// The pieces back where the game put them (what was changed in the meantime,
// as the ending logo moved by screens_it.c, is kept)
static void SpriteInterpRestore(Ppu *ppu) {
  if (g_interp_oam_n == 0)
    return;
  for (int n = 0; n < g_interp_oam_n; n++) {
    int i = g_interp_oam_idx[n], hw = 0x100 + (i >> 3), sh = (i & 7) * 2;
    if (ppu->oam[i * 2] == g_interp_oam_new[n])
      ppu->oam[i * 2] = g_interp_oam_old[n];
    ppu->oam[hw] = (ppu->oam[hw] & ~(1 << sh)) | (g_interp_oam_hi_old[i >> 3] & (1 << sh));
  }
  g_interp_oam_n = 0;
}

// Fra v + k*period sceglie il valore la cui posizione sullo schermo (v - bias)
// cade nella finestra [lo, lo + period)
static int WrapInto(int v, int period, int bias, int lo) {
  int s = v - bias - lo;
  s = ((s % period) + period) % period;
  return s + lo + bias;
}

// Con la vista spostata (telecamera libera o transizioni) la posizione degli
// sprite, relativa alla telecamera del gioco, va reinterpretata:
// - in verticale ha 8 bit: si sceglie il valore (a passi di 256) piu' vicino
//   a un oggetto vero del gioco (Link, nemici, oggetti in volo), visto che
//   ogni sprite si disegna vicino al suo;
// - in orizzontale ha 9 bit: il valore si legge nella finestra da 128 pixel
//   prima a 384 dopo la vista (gli sprite restano in vita fino a poco oltre
//   la vista: Sprite_PrepOamCoordOrDoubleRet, Ancilla_SetOam). I pezzi di
//   Link fanno eccezione: il gioco scrive
//   il 9° bit dando per scontato che Link sia sullo schermo, quindi si prende
//   il valore (a passi di 256) piu' vicino a Link.
// Ending scenes on the wide screen: a piece with x 256-511 (9 bits) is off
// the SNES screen on either side, and the PPU took the ones past the right
// band for the left one. The two boys at the right of the Kakariko scene, off
// the screen, showed at its left edge: each piece goes to the side where a
// figure of the scene is (Credits_SceneSpriteCount)
static bool ResolveEndingSpriteX(Ppu *ppu) {
  if (main_module_index != 26 || !Credits_StepIsScene(submodule_index) || !(submodule_index & 1) ||
      ppu->extraLeftRight == 0 || ppu->objBiasX != 0 || ppu->objBiasY != 0)
    return false;
  int ox[16], n = Credits_SceneSpriteCount();
  for (int k = 0; k < n; k++)
    ox[k] = (int16)((sprite_x_hi[k] << 8 | sprite_x_lo[k]) - BG2HOFS_copy2);
  for (int i = 0; i < 128; i++) {
    int x = (ppu->oam[i * 2] & 0xff) + (ppu->oam[0x100 + (i >> 3)] >> ((i & 7) * 2) & 1) * 256;
    if (x >= 256) {
      int best = 1 << 30, at = x;
      for (int c = 0; c < 2; c++)
        for (int k = 0; k < n; k++) {
          int d = abs(x - c * 512 - ox[k]);
          if (d < best)
            best = d, at = x - c * 512;
        }
      x = at;
    }
    ppu->objX[i] = (int16)x;
  }
  ppu->objXValid = true;
  return true;
}

// MiscBugFixes: walking into the arch of a spiral staircase, Link's head
// showed over the arch for a few frames (the game hides him behind it only
// once the staircase starts, by moving the sprites to the sub screen). His
// pieces show only from the top of the opening down, while he is in it
static void SpiralArchClip(Ppu *ppu) {
  memset(ppu->objClipOn, 0, sizeof(ppu->objClipOn));
  if (!(enhanced_features0 & kFeatures0_MiscBugFixes) || main_module_index != 7 ||
      (submodule_index != 0 && submodule_index != 14))
    return;
  const uint8 *attr = dung_bg2_attr_table + (link_is_on_lower_level ? 0x1000 : 0);
  int col = ((link_x_coord + 8) & 0x1f8) >> 3, row = (link_y_coord & 0x1f8) >> 3;
  // the opening: spiral staircase tiles (0x5e/0x5f, the 0x3x step) in
  // Link's column, at most 3 rows above his feet; its top row
  int top = -1;
  for (int r = row + 1; r >= 0 && r >= row - 3; r--) {
    uint8 a = attr[r * 64 + col];
    if (a == 0x5e || a == 0x5f || (a & 0xf8) == 0x30)
      top = r;
    else if (top >= 0)
      break;
  }
  if (top < 0)
    return;
  // the beam of the arch ends 14 rows below the first staircase row
  ppu->objClipY = ((link_y_coord & ~0x1ff) | top << 3) + 14 - BG2VOFS_copy2;
  for (int i = 0; i < 128; i++)
    ppu->objClipOn[i] = g_link_oam_mask[i];
}

static void ResolveSpritePositions(Ppu *ppu) {
  ppu->objYValid = ppu->objXValid = false;
  if (ResolveEndingSpriteX(ppu))
    return;
  // Classic dungeon map: its sprites (Link's head, floor labels, boss skull)
  // are placed on the screen, not in the world. Taken near Link or the
  // enemies of the room they went 256 pixels down, off the screen, with the
  // continuous world on
  if (ClassicDungeonMapShown())
    return;
  // col mondo continuo anche senza spostamento: i nemici fuori dallo schermo
  // del gioco hanno la posizione vera (SetOamHelper0 non li nasconde)
  if (ppu->objBiasY == 0 && ppu->objBiasX == 0 && !g_view_valid && !(g_trans_link_dx | g_trans_link_dy))
    return;
  int link_x = (int16)(link_x_coord - BG2HOFS_copy2) + 8;
  // Si confronta anche la x: un nemico fermo 256 pixel piu' in alto ma
  // lontano in orizzontale non deve "rubare" i pezzi di uno sprite vicino
  // (il corpo del vecchio della Montagna spariva sopra lo schermo)
  int oy[41], ox[41], n = 0, cy = BG2VOFS_copy2, cx = BG2HOFS_copy2;  // [40]: scratch
  int slot[16];  // posto di ogni nemico in oy/ox, -1 = non attivo
  oy[n] = (int16)(link_y_coord - cy), ox[n++] = link_x - 8;
  // Link in the air (any fall or jump: cliffs, ledges, holes, knock-back) is
  // drawn link_z_coord higher, and the game keeps only the low byte of the
  // height (the 8 bit OAM y wraps back on the SNES). In a long fall from a
  // cliff the height is over 128 and his body was taken 256 pixels lower, off
  // the screen: his pieces also refer to where he is drawn (the shadow stays
  // on the ground reference, his other pieces on the air one)
  int link_refs = 1;
  int link_z = LinkOam_DrawnHeight();
  if (link_z > 0)
    oy[n] = (int16)(link_y_coord - link_z - cy), ox[n++] = link_x - 8, link_refs = 2;
  // An enemy that drew its pieces this frame and was then removed (an area
  // change clears the old area's enemies after they drew) keeps its place:
  // its pieces are still on the screen this frame. Without it they took the
  // nearest object, 256 pixels away (a Death Mountain rock at the bottom of
  // the screen showed for one frame at the top, without its shadow)
  // Link's companion (the purple chest, Zelda, the old man...), drawn where
  // Link was a few steps ago: jumping down a ledge behind Link the chest took
  // another object 256 pixels up and vanished off the screen for 15 frames
  if (g_follower_drawn_frame == (frame_counter | 0x100) && follower_indicator)
    oy[n] = (int16)(g_follower_drawn_y + 8 - cy), ox[n++] = (int16)(g_follower_drawn_x - cx);
  extern bool g_cached_oam_ref[128];
  extern uint16 g_cached_oam_x[128], g_cached_oam_y[128];
  extern uint16 g_garnish_oam_frame[128], g_garnish_oam_x[128], g_garnish_oam_y[128];
  extern uint16 g_oam_own_place_frame[128], g_oam_own_place_x[128], g_oam_own_place_y[128];
  bool drew[16] = { 0 };
  for (int i = 0; i < 128; i++)
    if (g_sprite_oam_owner[i] < 16)
      drew[g_sprite_oam_owner[i]] = true;
  for (int k = 0; k < 16; k++)
    if (slot[k] = -1, sprite_state[k] || drew[k]) {
      slot[k] = n;
      // A height of 0xF0 or more is under the ground, as the game reads it
      // (sign8): a Lanmola under the sand. Taken as 240 pixels up, the sand
      // mound it comes out of went 256 pixels up, off the screen. What falls
      // from the sky starts at most at 224 (overlord.c)
      int z = sprite_z[k] >= 0xf0 ? (int8)sprite_z[k] : sprite_z[k];
      oy[n] = (int16)((sprite_y_hi[k] << 8 | sprite_y_lo[k]) - z - cy);
      ox[n++] = (int16)((sprite_x_hi[k] << 8 | sprite_x_lo[k]) - cx);
      // parked by the game off the world (the Swamola under water): its
      // pieces still shown are where it drew them, not by its far place
      if (HdWorld_SpriteParked(k) && g_sprite_drawn_frame[k] == (frame_counter | 0x100))
        oy[n - 1] = (int16)(g_sprite_drawn_y[k] - cy), ox[n - 1] = (int16)(g_sprite_drawn_x[k] - cx);
    }
  // place of each ancilla in oy/ox, -1 = not active or far from the view.
  // The medallion spells (Ether 0x18, Bombos 0x19, Quake 0x1c) have no place
  // of their own: their x/y hold a counter or what the ancilla before them
  // left there, and they draw on the screen (bombos_x/y_coord, Ether's orbs
  // around Link), so their pieces refer to the middle of the screen shown
  // (HdWorld_ScreenRect); with the leftover place under the screen the
  // Bombos flames went 256 pixels down, off the screen
  int aslot[kAncilla_Slots];
  int srx, sry, srw, srh;
  HdWorld_ScreenRect(&srx, &sry, &srw, &srh);
  for (int k = 0; k < kAncilla_Slots; k++)
    if (aslot[k] = -1, ancilla_type[k] && n < 40) {
      uint8 t = ancilla_type[k];
      int ay = (int16)((ancilla_y_hi[k] << 8 | ancilla_y_lo[k]) - cy);
      int ax = (int16)((ancilla_x_hi[k] << 8 | ancilla_x_lo[k]) - cx);
      if (t == 0x18 || t == 0x19 || t == 0x1c)
        ay = (int16)(sry - cy) + srh / 2, ax = (int16)(srx - cx) + srw / 2;
      if (abs(ax - 128) > 512 || abs(ay - 112) > 512)
        continue;
      aslot[k] = n;
      oy[n] = ay, ox[n++] = ax;
    }
  for (int i = 0; i < 128; i++) {
    int lo = ppu->oam[i * 2] & 0xff, yy = ppu->oam[i * 2] >> 8;
    int hi = ppu->oam[0x100 + (i >> 3)] >> ((i & 7) * 2) & 1;
    int x;
    if (g_link_oam_mask[i]) {
      x = lo;
      while (x + 4 < link_x - 128) x += 256;
      while (x + 4 >= link_x + 128) x -= 256;
    } else {
      x = WrapInto(lo + hi * 256, 512, 0, ppu->objBiasX - 128);  // attorno alla vista
    }
    ppu->objX[i] = (int16)x;
    // i pezzi di Link si riferiscono solo a Link (oy[0]): un nemico 256 pixel
    // piu' in la' li porterebbe fuori dallo schermo. Allo stesso modo i pezzi
    // di un nemico si riferiscono solo a lui (la spada di un soldato fuori
    // dallo schermo non deve finire accanto a Link); per gli altri (oggetti in
    // volo, effetti) l'oggetto piu' vicino. The pieces of an ancilla refer
    // only to it (an enemy off the screen took a ball of the Ether)
    int k0 = 0, k1 = n, o = g_sprite_oam_owner[i], a = g_ancilla_oam_owner[i];
    if (g_link_oam_mask[i])
      k0 = link_refs == 2 && !g_link_oam_ground[i], k1 = k0 + 1;
    else if (g_oam_own_place_frame[i] == (frame_counter | 0x100))  // its own place (sprite.c)
      oy[40] = (int16)(g_oam_own_place_y[i] - cy), ox[40] = (int16)(g_oam_own_place_x[i] - cx), k0 = 40, k1 = 41;
    else if (o < 16 && slot[o] >= 0)
      k0 = slot[o], k1 = k0 + 1;
    else if (o == 0xff && g_ancilla_oam_frame[i] == (frame_counter | 0x100) && a < kAncilla_Slots && aslot[a] >= 0)
      k0 = aslot[a], k1 = k0 + 1;
    else if (o == 0xff && g_cached_oam_ref[i])  // enemy of the room being left
      oy[40] = (int16)(g_cached_oam_y[i] - cy), ox[40] = (int16)(g_cached_oam_x[i] - cx), k0 = 40, k1 = 41;
    else if (o == 0xff && g_garnish_oam_frame[i] == (frame_counter | 0x100))  // a garnish (sprite.c)
      oy[40] = (int16)(g_garnish_oam_y[i] - cy), ox[40] = (int16)(g_garnish_oam_x[i] - cx), k0 = 40, k1 = 41;
    // A piece with its own owner takes, of the 9 bit x (steps of 512), the
    // value nearest to it. Scrolling to the next area the enemies of the area
    // being left still draw: one 173 pixels past the left edge (-173) read as
    // 339 and showed at the right edge of the wide screen
    if (!g_link_oam_mask[i] && k1 - k0 == 1) {
      int bx = x;
      for (int c = -1; c <= 1; c++)
        if (abs(x + c * 512 - ox[k0]) < abs(bx - ox[k0]))
          bx = x + c * 512;
      ppu->objX[i] = (int16)(x = bx);
    }
    // With a single reference (the piece's own owner) the search also goes
    // two turns away: when Link enters the area below, the game camera jumps
    // down by up to 224 pixels while the view stays, and a Death Mountain
    // rock just above the view was then 290 pixels above the game camera,
    // out of the -256..511 range: it showed 256 pixels lower, in mid-screen,
    // for 3 frames
    int best = 1 << 30, y = yy, turns = k1 - k0 == 1 ? 2 : 1;
    for (int c = -turns; c <= turns; c++)
      for (int k = k0; k < k1; k++) {
        int d = abs(yy + c * 256 - oy[k]) + abs(x - ox[k]);
        if (d < best)
          best = d, y = yy + c * 256;
      }
    // transizioni veloci: Link si disegna dove cammina a velocita' costante
    if (g_link_oam_mask[i])
      x += g_trans_link_dx, y += g_trans_link_dy, ppu->objX[i] = (int16)x;
    ppu->objY[i] = (int16)y;
    // i pezzi di Link hanno la loro tabella; gli altri scritti con la y vera
    // 0xf0 (SetOamHelper0) non sono nascosti
    ppu->objShowF0[i] = g_link_oam_real_f0[i] || (!g_link_oam_mask[i] && g_oam_real_f0[i] && yy == 0xf0);
  }
  ppu->objYValid = ppu->objXValid = true;
}

// The features the game takes at its next frame (ZeldaRunFrame): the options
// chosen, also in the options menu while it is open
static uint32 WantedFeatures(void) {
  // the modern item menu has the bottles always shown: extended inventory
  uint32 wanted = g_wanted_zelda_features | (HdInv_Option() ? kFeatures0_ExtendedInventory : 0);
  // "Switch items" with items on L and R: on LT and RT, so only while a
  // pad is connected or the keyboard has keys for them
  if (Hud_ItemOnLR() && !Host_TriggersAvailable())
    wanted &= ~(kFeatures0_SwitchLR | kFeatures0_SwitchLRLimit);
  // those the place of Link was loaded with stay as they are until he is out
  uint32 held = HdMenu_HeldFeatures();
  wanted = (wanted & ~held) | (enhanced_features0 & held);
  // inside the Palace of the Four Swords the game changing bug fixes (Mothula
  // is hurt by the sword, as on GBA) and "Sword and items as on GBA" (needed
  // to complete it) are always on; they go back to the options chosen as
  // soon as Link is out
  if (FsPalace_LinkInside())
    wanted |= kFeatures0_GameChangingBugFixes | kFeatures0_SwordAndItems;
  return wanted;
}

static void ZeldaDrawPpuFrameWith(uint8 *pixel_buffer, size_t pitch, uint32 render_flags);

// Under the options menu the game is stopped and gets the options chosen there
// at its next frame: the frame behind the menu is drawn with them already (the
// HD effects read them while drawing), then the game gets its own value back,
// so its memory and the replay log do not change. Not the options whose look
// is also built in the game's memory, which only the game can do: the
// continuous world, the inventory layout and the Ice Palace blocks. The
// counters row of the classic HUD (4 rupee digits, digits in yellow) is built
// again in VRAM only for this picture (Hud_CountersPreview)
void ZeldaDrawPpuFrame(uint8 *pixel_buffer, size_t pitch, uint32 render_flags) {
  static const uint32 kBuiltByGame = kFeatures0_ContinuousWorld | kFeatures0_ExtendedInventory |
      kFeatures0_IcePalaceGba;
  static const uint32 kHudCounters = kFeatures0_CarryMoreRupees | kFeatures0_ShowMaxItemsInYellow;
  uint32 kept = enhanced_features0;
  uint16 hud_saved[48];
  bool hud_patched = false;
  if (HdMenu_IsOpen() && animated_tile_data_src != 0) {
    enhanced_features0 = (WantedFeatures() & ~kBuiltByGame) | (kept & kBuiltByGame);
    if ((enhanced_features0 ^ kept) & kHudCounters)
      hud_patched = Hud_CountersPreview(hud_saved);
  }
  ZeldaDrawPpuFrameWith(pixel_buffer, pitch, render_flags);
  if (hud_patched)
    Hud_CountersRestore(hud_saved);
  enhanced_features0 = kept;
}

static void ZeldaDrawPpuFrameWith(uint8 *pixel_buffer, size_t pitch, uint32 render_flags) {
  SimpleHdma hdma_chans[2];

  // Lampi della pioggia come su GBA: fusione al posto della somma a meta'
  g_zenv.ppu->gbaBlend = GbaFlash_RainBlend();
  g_zenv.ppu->gbaTint = GbaFlash_NightTint();
  GbaFlash_NightWeights(&g_zenv.ppu->gbaTintA, &g_zenv.ppu->gbaTintB);
  // Screen brightness (INIDISP fades), one rule for everything: the PPU and
  // every HD effect draw at full brightness and the whole picture is dimmed
  // at the end of this function, so rain, rays, embers, flames... fade
  // to black with the game. Not with the 4x Mode 7 picture (no HD effects).
  // Set before PpuBeginDrawing, which builds the PPU's brightness tables
  // modern dungeon map: no fade to black, the game stays behind the panel
  // (HdInv_MapBackdrop)
  // (without that frame, after loading a state saved with the map open,
  // the game comes back with the fade of the original map)
  bool map_keep = HdInv_MapScreen() && (overworld_map_state < 8 || HdInv_MapHasGame());
  bool map_fb = g_zenv.ppu->forcedBlank;
  uint8 map_bri = g_zenv.ppu->brightness;
  if (map_keep)
    g_zenv.ppu->forcedBlank = false, g_zenv.ppu->brightness = 15;
  int screen_bri = g_zenv.ppu->forcedBlank ? 0 : g_zenv.ppu->brightness;
  g_hd_screen_bri = screen_bri;
  uint8 game_bri = g_zenv.ppu->brightness;
  bool bri_post = screen_bri < 15 && PpuGetCurrentRenderScale(g_zenv.ppu, render_flags) == 1;
  if (bri_post && !g_zenv.ppu->forcedBlank)
    g_zenv.ppu->brightness = 15;
  PpuBeginDrawing(g_zenv.ppu, pixel_buffer, pitch, render_flags);

  dma_startDma(g_zenv.dma, HDMAEN_copy, true);

  SimpleHdma_Init(&hdma_chans[0], &g_zenv.dma->channel[6]);
  SimpleHdma_Init(&hdma_chans[1], &g_zenv.dma->channel[7]);

  // Cheat: Let the PPU impl know about the hdma perspective correction so it can avoid guessing.
  if ((render_flags & kPpuRenderFlags_4x4Mode7) && g_zenv.ppu->mode == 7) {
    if (hdma_chans[0].table == kMapModeHdma0)
      PpuSetMode7PerspectiveCorrection(g_zenv.ppu, kMapMode_Zooms1[0], kMapMode_Zooms1[223]);
    else if (hdma_chans[0].table == kMapModeHdma1)
      PpuSetMode7PerspectiveCorrection(g_zenv.ppu, kMapMode_Zooms2[0], kMapMode_Zooms2[223]);
    else if (hdma_chans[0].table == kAttractIndirectHdmaTab)
      PpuSetMode7PerspectiveCorrection(g_zenv.ppu, hdma_table_dynamic[0], hdma_table_dynamic[223]);
    else
      PpuSetMode7PerspectiveCorrection(g_zenv.ppu, 0, 0);
  }

  ApplyRenderBias();

  if (g_zenv.ppu->extraLeftRight != 0 || render_flags & kPpuRenderFlags_Height240)
    ConfigurePpuSideSpace();
  else
    g_zenv.ppu->m7CloudFill = false;
  // mappa progressiva (anche in 4:3): nuvole sulle aree mai visitate
  g_zenv.ppu->m7Fog = MapFog_Frame();
  g_zenv.ppu->m7FogClouds = g_zenv.ppu->m7Fog ? MapFog_CloudTiles() : NULL;
  if (g_zenv.ppu->m7Fog)
    g_zenv.ppu->m7CloudFill = true;

  int height = render_flags & kPpuRenderFlags_Height240 ? 240 : 224;
  // Width of the rendered frame, wide-screen bands included
  int frame_w = 256 + 2 * g_zenv.ppu->extraLeftRight;
  // 3:2 as on the GBA: which part of the frame is shown, BG3 drawn apart
  HdView_BeforeRender(g_zenv.ppu, frame_w, height);
  // Zoom: the picture is larger than the frame, which the PPU draws as always
  // at its place inside it (hd_zoom.c)
  int pic_w = frame_w, pic_h = height, pic_x = 0, pic_y = 0;
  if (HdZoom_Big()) {
    int vw, vh;
    // The game's frame can have Link far from its middle (out of a house, along
    // the edge of an area): the picture is around Link. His place in the frame
    // is without g_interp_alpha, as he is drawn (SpriteInterpPatch)
    int z = (allow_scroll_z && link_z_coord != 0xffff) ? link_z_coord : 0;
    int cx = (int16)(link_x_coord + g_trans_link_dx + 8 - BG2HOFS_copy2 - g_cam_dx) + g_zenv.ppu->extraLeftRight;
    int cy = (int16)(link_y_coord - z + g_trans_link_dy + 12 - BG2VOFS_copy2 - g_cam_dy - 1);
    HdZoom_Place((int16)BG2HOFS_copy + g_render_bias_x - g_zenv.ppu->extraLeftRight,
                 (int16)BG2VOFS_copy + g_render_bias_y + 1, cx, cy);
    HdZoom_Size(&pic_w, &pic_h);
    HdZoom_Frame(&pic_x, &pic_y, &vw, &vh);
    g_zenv.ppu->renderBuffer = pixel_buffer + pic_y * pitch + pic_x * 4;
  }
  int pic_at = pic_y * pic_w + pic_x;

  SpriteInterpPatch(g_zenv.ppu);
  ResolveSpritePositions(g_zenv.ppu);
  SpiralArchClip(g_zenv.ppu);
  // Durante il passaggio fra aree, dove la telecamera del gioco e' lontana
  // da Link, gli strati del gioco contengono caselle dell'area nuova messe a
  // caso (anche chiome d'albero davanti a Link); il fondale arriva dalle
  // immagini delle aree, quindi gli sprite vanno sempre davanti
  g_zenv.ppu->objOnTop = HdWorld_BackgroundFromImages();
  g_zenv.ppu->objMathAll = HdFx_DarkCoversSprites();
  g_zenv.ppu->objPrioGba = FsEnding_InScenes();
  HdFx_DarkPaletteFilterCheck();
  // old area of a scroll passage: what the area change loaded, before the
  // VRAM patches below
  HdTrans_OldAreaPrepare();
  // French and German: the HUD graphics of their official version, before
  // everything that reads them (HUD, maps, menus)
  HudLang_BeforeRender(g_zenv.ppu);
  // purple of the Palace of the Four Swords in the item menu (hud.c)
  static uint16 fs_swords_pal[8];
  Hud_FsSwordsBeforeRender(g_zenv.ppu, fs_swords_pal);
  // stanza di sotto per le buche: prima delle modifiche alla VRAM per il disegno
  HdPit_BeforeRender();
  RoomSeamPatch(g_zenv.ppu, frame_w, height);
  OwSeamPatch(g_zenv.ppu, frame_w, height);
  HdLight_BeforeRender(g_zenv.ppu);
  HdHud_BeforeRender(g_zenv.ppu);
  HdText_BeforeRender(g_zenv.ppu);
  HdInv_BeforeRender(g_zenv.ppu);
  HudIt_BeforeRender(g_zenv.ppu);
  Overworld_GbaCharsBeforeRender(g_zenv.ppu);
  HdFx_IrisBeforeRender(g_zenv.ppu);
  HdFx_ShadowsBeforeRender(g_zenv.ppu, pic_w, pic_h);
  HdWater_BeforeRender(g_zenv.ppu, pic_w, pic_h);
  if (pic_at) {
    Ppu *ppu = g_zenv.ppu;
    if (ppu->floorCoverOut) ppu->floorCoverOut += pic_at;
    if (ppu->objShadowOut) ppu->objShadowOut += pic_at;
    if (ppu->objMathOut) ppu->objMathOut += pic_at;
  }
  HdFx_IceBeforeRender(g_zenv.ppu);
  HdFx_DiveBeforeRender(g_zenv.ppu);
  HdFx_AsBgBeforeRender(g_zenv.ppu);
  HdFx_SuperBombBeforeRender(g_zenv.ppu);
  HdFx_FogBeforeRender(g_zenv.ppu);
  HdFx_RainBeforeRender(g_zenv.ppu);
  // the sprites it draws apart (an enemy over the edge of the area or out of
  // its own area) need the grey marks of this frame; its colours go into the
  // copy of the PPU that draws them (RenderApart)
  HdFx_GreyMarks(g_zenv.ppu, g_link_oam_mask, g_zenv.ppu->objGrey, g_zenv.ppu->objShake);
  HdWorld_BeforeRender(frame_w, height);
  // specchio: la PPU disegna senza onda e con i colori veri (vedi hd_world.c)
  HdWorld_WarpBeforeRender();
  HdFx_MosaicBeforeRender(g_zenv.ppu);
  // dissolvenze delle palette: lo stesso per il fondale (vedi hd_fx.c)
  HdFx_FadeBeforeRender(g_zenv.ppu);
  // sharp Triforce: its sprites left out of the frame and measured
  HdTri_BeforeRender(g_zenv.ppu, frame_w, height);

  // Mostra il massimo in giallo: le cifre al massimo dell'HUD classico hanno il
  // giallo della versione GBA (#FFDE52) solo nel colore di riempimento, senza
  // toccare stivali, scudo e altre icone che usano la stessa palette 5
  uint16 cg10 = g_zenv.ppu->cgram[0x10];
  g_zenv.ppu->bg3MaxDigits = (enhanced_features0 & kFeatures0_ShowMaxItemsInYellow) && g_zenv.ppu->mode != 7;
  if (g_zenv.ppu->bg3MaxDigits)
    g_zenv.ppu->cgram[0x10] = kHdMaxDigitBgr15;
  HdFx_GreyBeforeRender(g_zenv.ppu);
  // GBA night: over the finished picture (the old renderer mixes it itself)
  HdFx_VeilBeforeRender(g_zenv.ppu, pic_w, pic_h, (render_flags & kPpuRenderFlags_NewRenderer) &&
                        PpuGetCurrentRenderScale(g_zenv.ppu, render_flags) == 1);
  if (g_zenv.ppu->gbaTintMask)
    g_zenv.ppu->gbaTintMask += pic_at;
  HdCave_ColorBeforeLines(g_zenv.ppu);
  HdTrans_OldAreaRender(frame_w, height);
  HdWorld_WarpLine(0);
  for (int i = 0; i <= height; i++) {
    if (i == 128 && irq_flag) {
      zelda_ppu_write(BG3HOFS, selectfile_var8);
      zelda_ppu_write(BG3HOFS, selectfile_var8 >> 8);
      zelda_ppu_write(BG3VOFS, 0);
      zelda_ppu_write(BG3VOFS, 0);
      if (irq_flag & 0x80) {
        irq_flag = 0;
        zelda_snes_dummy_write(NMITIMEN, 0x81);
      }
    }
    HdFx_AreaEdgeLine(i, true);
    ScreensIt_Bg3LineBegin(g_zenv.ppu, i);
    ppu_runLine(g_zenv.ppu, i);
    ScreensIt_Bg3LineEnd(g_zenv.ppu);
    HdFx_AreaEdgeLine(i, false);
    SimpleHdma_DoLine(&hdma_chans[0]);
    SimpleHdma_DoLine(&hdma_chans[1]);
    HdWorld_WarpLine(i + 1);
  }
  HdTrans_OldAreaComposite(pixel_buffer, (int)pitch, frame_w, height);
  HdCave_ColorAfterLines(g_zenv.ppu);
  HdFx_GreyAfterRender(g_zenv.ppu);
  HdFx_VeilAfterRender(g_zenv.ppu);
  HdTri_AfterRender(g_zenv.ppu);
  HdView_AfterRender(g_zenv.ppu, bri_post ? screen_bri : 15);
  HdWorld_WarpAfterRender();
  HdFx_MosaicAfterRender(g_zenv.ppu);
  HdFx_FadeAfterRender(g_zenv.ppu);
  if (g_zenv.ppu->bg3MaxDigits)
    g_zenv.ppu->cgram[0x10] = cg10;
  HdText_AfterRender(g_zenv.ppu);
  HdInv_AfterRender(g_zenv.ppu);
  Overworld_GbaCharsAfterRender(g_zenv.ppu);
  HudIt_AfterRender(g_zenv.ppu);
  HdLight_AfterRender(g_zenv.ppu);
  HdFx_IrisAfterRender(g_zenv.ppu);
  HdFx_ShadowsAfterRender(g_zenv.ppu);
  HdWater_AfterRender(g_zenv.ppu);
  HdFx_FogAfterRender(g_zenv.ppu);
  HudLang_AfterRender(g_zenv.ppu);
  Hud_FsSwordsAfterRender(g_zenv.ppu, fs_swords_pal);
  // from here on the whole picture
  HdZoom_SceneBegin(g_zenv.ppu);
  frame_w = pic_w, height = pic_h;
  HdWorld_Composite(pixel_buffer, (int)pitch, frame_w, height);
  HdFx_RainAfterComposite(g_zenv.ppu);
  HdWorld_WarpMask(pixel_buffer, (int)pitch, frame_w, height);
  HdFx_FadeMask(pixel_buffer, (int)pitch, frame_w, height);
  // how white the game made the scene (for shadows and the shader)
  HdFx_MeasureWhite(pixel_buffer, (int)pitch, frame_w, height);

  // Illuminazione dinamica (non sulla mappa del mondo in Mode 7)
  if (g_zenv.ppu->mode != 7) {
    // the game's sprites and HUD, before the HD effects mark theirs sharp
    HdFx_MosaicBeforeEffects(pixel_buffer, (int)pitch, frame_w, height);
    // tabella degli attributi finita (nei passaggi la RAM e' rifatta a pezzi):
    // una volta per fotogramma, per luci, acqua e buche
    HdWater_PrepareAttrs();
    // all black in the game (dark room, no Lantern, no torch lit): the HD
    // scenery effects would paint over the darkness, so they are not drawn
    bool pitch_black = HdLight_PitchBlack();
    if (!pitch_black) {
      HdPit_Apply(pixel_buffer, (int)pitch, frame_w, height);
      HdWater_BeforeEffects(pixel_buffer, (int)pitch, frame_w, height);
      HdFx_SpriteShadows(pixel_buffer, (int)pitch, frame_w, height);
      HdFx_BeforeLight(pixel_buffer, (int)pitch, frame_w, height, g_render_bias_x, g_render_bias_y);
    }
    HdLight_Apply(pixel_buffer, (int)pitch, frame_w, height, g_render_bias_x, g_render_bias_y);
    if (!pitch_black) {
      HdFx_AfterLight(pixel_buffer, (int)pitch, frame_w, height, g_render_bias_x, g_render_bias_y);
      HdFx_MarkWater(pixel_buffer, (int)pitch, frame_w, height, g_render_bias_x, g_render_bias_y);
      HdFx_MarkBackdrop(pixel_buffer, (int)pitch, frame_w, height, g_render_bias_x, g_render_bias_y);
      HdPit_MarkPlain(pixel_buffer, (int)pitch, frame_w, height);
      HdWater_Apply(pixel_buffer, (int)pitch, frame_w, height, g_render_bias_x, g_render_bias_y);
      HdFx_FrozenWater(pixel_buffer, (int)pitch, frame_w, height, g_render_bias_x, g_render_bias_y);
      HdFx_AfterIce(pixel_buffer, (int)pitch, frame_w, height, g_render_bias_x, g_render_bias_y);
      HdFx_Fog(pixel_buffer, (int)pitch, frame_w, height, g_render_bias_x, g_render_bias_y);
      HdLight_FairyGlow(pixel_buffer, (int)pitch, frame_w, height);
      HdFx_Lightning(pixel_buffer, (int)pitch, frame_w, height);
      HdFx_HammerWaves(pixel_buffer, (int)pitch, frame_w, height, g_render_bias_x, g_render_bias_y);
    }
    HdFx_Mosaic(pixel_buffer, (int)pitch, frame_w, height);
    // dissolvenza delle palette del gioco su tutto, aggiunte HD comprese
    HdFx_FadePost(pixel_buffer, (int)pitch, frame_w, height);
    // specchio: onda e bianco del gioco su tutto, aggiunte HD comprese
    HdWorld_WarpPost(pixel_buffer, (int)pitch, frame_w, height);
    HdFx_SoftIris(pixel_buffer, (int)pitch, frame_w, height);
    // the modern dungeon map keeps the frame as it is shown
    if (HdInv_MapScreen() && overworld_map_state == 0)
      ClearHiddenBands(g_zenv.ppu, pixel_buffer, pitch, frame_w, height);
    HdInv_MapBackdrop(pixel_buffer, (int)pitch, frame_w, height);
    HdFx_MenuBlur(pixel_buffer, (int)pitch, frame_w, height);
  }
  if (bri_post) {
    g_zenv.ppu->brightness = game_bri;
    for (int y = 0; y < height; y++) {
      uint32 *row = (uint32 *)(pixel_buffer + y * pitch);
      for (int x = 0; x < frame_w; x++)
        row[x] = HdFx_DimRgb(row[x], screen_bri);
    }
  }
  if (map_keep)
    g_zenv.ppu->forcedBlank = map_fb, g_zenv.ppu->brightness = map_bri;
  SpriteInterpRestore(g_zenv.ppu);
  HdFx_VeilReady(pixel_buffer, (int)pitch, frame_w, height, screen_bri);
  ClearHiddenBands(g_zenv.ppu, pixel_buffer, pitch, frame_w, height);
  HdZoom_SceneEnd(g_zenv.ppu);
  RoomSeamRestore(g_zenv.ppu);
}

void HdmaSetup(uint32 addr6, uint32 addr7, uint8 transfer_unit, uint8 reg6, uint8 reg7, uint8 indirect_bank) {
  Dma *dma = g_zenv.dma;
  if (addr6) {
    dma_write(dma, DMAP6, transfer_unit);
    dma_write(dma, BBAD6, reg6);
    dma_write(dma, A1T6L, addr6);
    dma_write(dma, A1T6H, addr6 >> 8);
    dma_write(dma, A1B6, addr6 >> 16);
    dma_write(dma, DAS60, indirect_bank);
  }
  dma_write(dma, DMAP7, transfer_unit);
  dma_write(dma, BBAD7, reg7);
  dma_write(dma, A1T7L, addr7);
  dma_write(dma, A1T7H, addr7 >> 8);
  dma_write(dma, A1B7, addr7 >> 16);
  dma_write(dma, DAS70, indirect_bank);
}

static void ZeldaInitializationCode() {
  zelda_snes_dummy_write(NMITIMEN, 0);
  zelda_snes_dummy_write(HDMAEN, 0);
  zelda_snes_dummy_write(MDMAEN, 0);

  Sound_LoadIntroSongBank();

  Startup_InitializeMemory();

  animated_tile_data_src = 0xa680;
  dma_source_addr_9 = 0xb280;
  dma_source_addr_14 = 0xb280 + 0x60;
  zelda_snes_dummy_write(NMITIMEN, 0x81);
}

static void ClearOamBuffer() {  // 80841e
  for (int i = 0; i < 128; i++)
    oam_buf[i].y = 0xf0;
  memset(g_oam_real_f0, 0, sizeof(g_oam_real_f0));
}

static void ZeldaRunGameLoop() {
  frame_counter++;
  ClearOamBuffer();
  // gold potion: its effect runs out in every frame of the game loop, menus
  // and dialogues included, as in BS Zelda (808abd)
  if (g_gold_potion_timer)
    g_gold_potion_timer--;
  Module_MainRouting();
  NMI_PrepareSprites();
  nmi_boolean = 0;
}

void ZeldaInitialize() {
  g_zenv.dma = dma_init(NULL);
  g_zenv.ppu = ppu_init();
  g_zenv.ram = g_ram;
  g_zenv.sram = (uint8*)calloc(8192, 1);
  g_zenv.vram = g_zenv.ppu->vram;
  g_zenv.player = SpcPlayer_Create();
  SpcPlayer_Initialize(g_zenv.player);
  dma_reset(g_zenv.dma);
  ppu_reset(g_zenv.ppu);
}

static void ZeldaRunPolyLoop() {
  if (intro_did_run_step && !nmi_flag_update_polyhedral) {
    Poly_RunFrame();
    intro_did_run_step = 0;
    nmi_flag_update_polyhedral = 0xff;
  }
}

void ZeldaRunFrameInternal(uint16 input, int run_what) {
  if (animated_tile_data_src == 0)
    ZeldaInitializationCode();

  if (run_what & 2)
    ZeldaRunPolyLoop();
  if (run_what & 1)
    ZeldaRunGameLoop();
  Interrupt_NMI(input);
  if (run_what & 1)
    HdRumble_Tick();
}


static int IncrementCrystalCountdown(uint8 *a, int v) {
  int t = *a + v;
  *a = t;
  return t >> 8;
}

int frame_ctr_dbg;
static uint8 *g_emu_memory_ptr;
static ZeldaRunFrameFunc *g_emu_runframe;
static ZeldaSyncAllFunc *g_emu_syncall;

void ZeldaSetupEmuCallbacks(uint8 *emu_ram, ZeldaRunFrameFunc *func, ZeldaSyncAllFunc *sync_all) {
  g_emu_memory_ptr = emu_ram;
  g_emu_runframe = func;
  g_emu_syncall = sync_all;
}

static void EmuSynchronizeWholeState() {
  if (g_emu_syncall)
    g_emu_syncall();
}

// |ptr| must be a pointer into g_ram, will synchronize the RAM memory with the
// emulator.
static void EmuSyncMemoryRegion(void *ptr, size_t n) {
  uint8 *data = (uint8 *)ptr;
  assert(data >= g_ram && data < g_ram + 0x20000);
  if (g_emu_memory_ptr)
    memcpy(g_emu_memory_ptr + (data - g_ram), data, n);
}

static void Startup_InitializeMemory() {  // 8087c0
  memset(g_ram + 0x0, 0, 0x2000);
  main_palette_buffer[0] = 0;
  srm_var1 = 0;
  uint8 *sram = g_zenv.sram;
  if (WORD(sram[0x3e5]) != 0x55aa)
    WORD(sram[0x3e5]) = 0;
  if (WORD(sram[0x8e5]) != 0x55aa)
    WORD(sram[0x8e5]) = 0;
  if (WORD(sram[0xde5]) != 0x55aa)
    WORD(sram[0xde5]) = 0;
  INIDISP_copy = 0x80;
  flag_update_cgram_in_nmi++;
}

void ByteArray_AppendVl(ByteArray *arr, uint32 v) {
  for (; v >= 255; v -= 255)
    ByteArray_AppendByte(arr, 255);
  ByteArray_AppendByte(arr, v);
}

void saveFunc(void *ctx_in, void *data, size_t data_size) {
  ByteArray_AppendData((ByteArray *)ctx_in, data, data_size);
}

typedef struct LoadFuncState {
  uint8 *p, *pend;
} LoadFuncState;

void loadFunc(void *ctx, void *data, size_t data_size) {
  LoadFuncState *st = (LoadFuncState *)ctx;
  assert(st->pend - st->p >= data_size);
  memcpy(data, st->p, data_size);
  st->p += data_size;
}

static void InternalSaveLoad(SaveLoadFunc *func, void *ctx) {
  uint8 junk[58] = { 0 };
  func(ctx, junk, 27);
  func(ctx, g_zenv.player->ram, 0x10000);  // apu ram
  func(ctx, junk, 40); // junk
  dsp_saveload(g_zenv.player->dsp, func, ctx); // 3024 bytes of dsp
  func(ctx, junk, 15); // spc junk
  dma_saveload(g_zenv.dma, func, ctx); // 192 bytes of dma state
  ppu_saveload(g_zenv.ppu, func, ctx); // 66619 + 512 + 174
  func(ctx, g_zenv.sram, 0x2000);  // 8192 bytes of sram
  func(ctx, junk, 58); // snes junk
  func(ctx, g_zenv.ram, 0x20000);  // 0x20000 bytes of ram
  func(ctx, junk, 4); // snes junk
}

static void HdResetAfterLoad(LoadFuncState *hd, bool anim);
static void Rewind_Clear(void);
static void Rewind_MakePatch(ByteArray *out, const uint8 *old, const uint8 *now, size_t size);
static void Rewind_ApplyPatch(uint8 *state, size_t size, const uint8 *p, size_t psize);

void ZeldaReset(bool preserve_sram) {
  Rewind_Clear();
  frame_ctr_dbg = 0;
  dma_reset(g_zenv.dma);
  ppu_reset(g_zenv.ppu);
  memset(g_zenv.ram, 0, 0x20000);
  if (!preserve_sram)
    memset(g_zenv.sram, 0, 0x2000);
  ZeldaApuLock();
  ZeldaRestoreMusicAfterLoad_Locked(true);
  ZeldaApuUnlock();
  EmuSynchronizeWholeState();

}

// hd: the HD state saved with the game (HdState_IO, with HdAnim_IO after it
// when anim), or NULL (old saves, replays)
static void LoadSnesState(SaveLoadFunc *func, void *ctx, LoadFuncState *hd, bool anim) {
  Rewind_Clear();  // the frames kept for the rewind belong to the old game
  // Do the actual loading
  ZeldaApuLock();
  InternalSaveLoad(func, ctx);
  memcpy(g_zenv.ram + 0x1DBA0, g_zenv.ram + 0x1b00, 224 * 2); // hdma table was moved

  ZeldaRestoreMusicAfterLoad_Locked(false);
  ZeldaApuUnlock();
  EmuSynchronizeWholeState();
  HdResetAfterLoad(hd, anim);
}

// The HD state that goes with the game (quick saves and rewind): fires,
// burnt and frozen tiles, the memory of the continuous world and the arrows
// stuck in the walls. The same calls save and load. The rest (particles,
// light, the view...) is worked out again from the game
static void HdState_IO(SaveLoadFunc *func, void *ctx) {
  HdBurn_SaveLoad(func, ctx);
  HdWorld_MemoryIO(func, ctx);
  // the FsaItems state of Link and of the objects in flight: before, rewind
  // and quick saves kept the ring of a charged hammer blow going, or turned
  // a charged arrow in flight into an ordinary one
  Link_FsaIO(func, ctx);
  Ancilla_FsaIO(func, ctx);
}

// What moves with time in the HD effects (rain, particles, waves and mist,
// light, the view, the enemies of the areas around...), in the rewind every
// frame and in quick saves, so that all of it goes back with the game or
// comes back with the save. After HdState_IO. The fixed part first, then the
// live copies of the areas around (their number changes)
// What moves with each game frame (ZeldaRunFrame): the view
static void HdAnim_FrameIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_cam_dx) F(g_cam_dy) F(g_view_wx) F(g_view_wy) F(g_view_valid)
  F(g_vis_prev_x) F(g_vis_prev_y) F(g_vis_cur_x) F(g_vis_cur_y)
  F(g_trans_link_dx) F(g_trans_link_dy)
#undef F
  HdWorld_RewindIO(func, ctx);
}

// What moves when a new game frame is drawn: rain, particles, water, light
static void HdAnim_DrawIO(SaveLoadFunc *func, void *ctx) {
  HdFx_RewindIO(func, ctx);
  HdWater_RewindIO(func, ctx);
  HdLight_RewindIO(func, ctx);
  HdPit_RewindIO(func, ctx);
}

static void HdAnim_FixedIO(SaveLoadFunc *func, void *ctx) {
  HdAnim_FrameIO(func, ctx);
  HdAnim_DrawIO(func, ctx);
}

static void HdAnim_IO(SaveLoadFunc *func, void *ctx, bool load) {
  HdAnim_FixedIO(func, ctx);
  HdWorld_LiveIO(func, ctx, load);  // the live copies of the areas around (each game frame)
}

// Loading of the HD state: never past its end (a damaged save), the rest is
// zero and g_hd_load_bad says so
static bool g_hd_load_bad;
static void HdLoadFunc(void *ctx, void *data, size_t data_size) {
  LoadFuncState *st = (LoadFuncState *)ctx;
  if ((size_t)(st->pend - st->p) < data_size) {
    memset(data, 0, data_size);
    st->p = st->pend;
    g_hd_load_bad = true;
    return;
  }
  memcpy(data, st->p, data_size);
  st->p += data_size;
}

// Every HD effect starts again from the game (no HD state, or a bad one)
static void HdResetEffects(void) {
  g_seam_prev_room = -1;
  HdFx_ResetAfterLoad();
  HdLight_ResetAfterLoad();
  HdPit_ResetAfterLoad();
  HdTrans_ResetAfterLoad();
  g_edge_snap = true;
}

// Every HD effect starts again from the loaded game (quick saves and rewind),
// with the HD state saved with it when there is one (anim: with what moves
// with time too, HdAnim_IO)
static void HdResetAfterLoad(LoadFuncState *hd, bool anim) {
  HdBurn_Forget();  // the loaded RAM is not touched (water frozen indoors)
  HdWorld_ResetStates();  // il mondo persistente riparte dal salvataggio
  g_hd_load_bad = false;
  if (hd) {
    HdState_IO(&HdLoadFunc, hd);
    if (g_hd_load_bad) {  // a damaged save: as one without HD state
      HdBurn_Forget();
      HdWorld_ResetStates();
      hd = NULL;
    } else {
      HdBurn_Loaded();
      HdWorld_MemoryLoaded(true);
    }
  }
  HdWorld_AfterLoad();
  // every HD effect starts again from the loaded game, not from the old place
  HdResetEffects();
  // then goes on from where it was, when saved with the game
  if (hd && anim) {
    HdAnim_IO(&HdLoadFunc, hd, true);
    if (g_hd_load_bad) {
      HdWorld_DropLive();
      HdResetEffects();
    }
    HdLight_AfterStateLoad();
  }
}

static void SaveSnesState(SaveLoadFunc *func, void *ctx) {
  memcpy(g_zenv.ram + 0x1b00, g_zenv.ram + 0x1DBA0, 224 * 2); // hdma table was moved
  ZeldaApuLock();
  ZeldaSaveMusicStateToRam_Locked();
  InternalSaveLoad(func, ctx);
  ZeldaApuUnlock();
}

typedef struct StateRecorder {
  uint16 last_inputs;
  uint32 frames_since_last;
  uint32 total_frames;

  // For replay
  uint32 replay_pos, replay_pos_last_complete;
  uint32 replay_frame_counter;
  uint32 replay_next_cmd_at;
  uint8 replay_cmd;
  bool replay_mode;

  ByteArray log;
  ByteArray base_snapshot;
} StateRecorder;

static StateRecorder state_recorder;

void StateRecorder_Init(StateRecorder *sr) {
  memset(sr, 0, sizeof(*sr));
}

void StateRecorder_RecordCmd(StateRecorder *sr, uint8 cmd) {
  int frames = sr->frames_since_last;
  sr->frames_since_last = 0;
  int x = (cmd < 0xc0) ? 0xf : 0x1;
  ByteArray_AppendByte(&sr->log, cmd | (frames < x ? frames : x));
  if (frames >= x)
    ByteArray_AppendVl(&sr->log, frames - x);
}

void StateRecorder_Record(StateRecorder *sr, uint16 inputs) {
  uint16 diff = inputs ^ sr->last_inputs;
  if (diff != 0) {
    sr->last_inputs = inputs;
    //    printf("0x%.4x %d: ", diff, sr->frames_since_last);
    //    size_t lb = sr->log.size;
    for (int i = 0; i < 12; i++) {
      if ((diff >> i) & 1)
        StateRecorder_RecordCmd(sr, i << 4);
    }
    //    while (lb < sr->log.size)
    //      printf("%.2x ", sr->log.data[lb++]);
    //    printf("\n");
  }
  sr->frames_since_last++;
  sr->total_frames++;
}

void StateRecorder_RecordPatchByte(StateRecorder *sr, uint32 addr, const uint8 *value, int num) {
  assert(addr < 0x20000);

  //  printf("%d: PatchByte(0x%x, 0x%x. %d): ", sr->frames_since_last, addr, *value, num);
  //  size_t lb = sr->log.size;
  int lq = (num - 1) <= 3 ? (num - 1) : 3;
  StateRecorder_RecordCmd(sr, 0xc0 | (addr & 0x10000 ? 2 : 0) | lq << 2);
  if (lq == 3)
    ByteArray_AppendVl(&sr->log, num - 1 - 3);
  ByteArray_AppendByte(&sr->log, addr >> 8);
  ByteArray_AppendByte(&sr->log, addr);
  for (int i = 0; i < num; i++)
    ByteArray_AppendByte(&sr->log, value[i]);
  //  while (lb < sr->log.size)
  //    printf("%.2x ", sr->log.data[lb++]);
  //  printf("\n");
}

// The quick save being read by SaveLoadSlot, named when it is cut short
static const char *g_state_file_name;

void ReadFromFile(FILE *f, void *data, size_t n) {
  if (fread(data, 1, n, f) != n) {
    if (g_state_file_name) {
      char buf[256];
      snprintf(buf, sizeof(buf), "The quick save %s is damaged and cannot be loaded.", g_state_file_name);
      DieCode("savestate", g_state_file_name, buf);
    }
    Die("fread failed\n");
  }
}

// The HD state at the end of a quick save: "HDS1", its size, the size of
// its packed form, the layout of this version (HdLayout), then only its
// non-zero words (the patch of the rewind against all zeros: most of the
// memory of the continuous world is empty). Older versions of the game stop
// reading before it, older saves have none
static const uint8 kHdStateMagic[4] = { 'H', 'D', 'S', '1' };

// Changes with the sizes of what is saved: a save of another version is not loaded
static uint32 HdLayout(void) {
  ByteArray state = { 0 }, anim = { 0 };
  HdState_IO(&saveFunc, &state);
  HdAnim_FixedIO(&saveFunc, &anim);
  uint32 r = (uint32)state.size * 2654435761u ^ (uint32)anim.size * 40503u ^
      (uint32)sizeof(Ppu) * 97u ^ (uint32)sizeof(g_ram);
  ByteArray_Destroy(&state);
  ByteArray_Destroy(&anim);
  return r;
}

static void HdState_Write(FILE *f) {
  ByteArray raw = { 0 }, packed = { 0 };
  HdState_IO(&saveFunc, &raw);
  HdAnim_IO(&saveFunc, &raw, false);
  uint8 *zero = calloc(raw.size ? raw.size : 1, 1);
  if (zero) {
    Rewind_MakePatch(&packed, raw.data, zero, raw.size);
    uint32 sizes[3] = { (uint32)raw.size, (uint32)packed.size, HdLayout() };
    fwrite(kHdStateMagic, 1, 4, f);
    fwrite(sizes, 1, sizeof(sizes), f);
    fwrite(packed.data, 1, packed.size, f);
    free(zero);
  }
  ByteArray_Destroy(&raw);
  ByteArray_Destroy(&packed);
}

// false without a good HD state (an older save, or one of another version)
static bool HdState_Read(FILE *f, ByteArray *out) {
  uint8 magic[4];
  uint32 sizes[3];
  if (fread(magic, 1, 4, f) != 4 || memcmp(magic, kHdStateMagic, 4) ||
      fread(sizes, 1, sizeof(sizes), f) != sizeof(sizes))
    return false;
  if (sizes[2] != HdLayout() || sizes[0] > (64u << 20) || sizes[1] > 64ull * sizes[0] + 64)
    return false;
  uint8 *packed = malloc(sizes[1] ? sizes[1] : 1);
  if (!packed)
    return false;
  bool ok = fread(packed, 1, sizes[1], f) == sizes[1];
  if (ok) {
    ByteArray_Resize(out, sizes[0]);
    memset(out->data, 0, sizes[0]);
    Rewind_ApplyPatch(out->data, sizes[0], packed, sizes[1]);
  }
  free(packed);
  return ok;
}

void StateRecorder_Load(StateRecorder *sr, FILE *f, bool replay_mode) {
  // todo: fix robustness on invalid data.
  uint32 hdr[8] = { 0 };
  ReadFromFile(f, hdr, sizeof(hdr));

  assert(hdr[0] == 1);

  sr->total_frames = hdr[1];
  ByteArray_Resize(&sr->log, hdr[2]);
  ReadFromFile(f, sr->log.data, sr->log.size);
  sr->last_inputs = hdr[3];
  sr->frames_since_last = hdr[4];

  ByteArray_Resize(&sr->base_snapshot, (hdr[5] & 1) ? hdr[6] : 0);
  ReadFromFile(f, sr->base_snapshot.data, sr->base_snapshot.size);

  sr->replay_next_cmd_at = 0;

  sr->replay_mode = replay_mode;
  if (replay_mode) {
    sr->frames_since_last = 0;
    sr->last_inputs = 0;
    sr->replay_pos = sr->replay_pos_last_complete = 0;
    sr->replay_frame_counter = 0;
    // Load snapshot from |base_snapshot_|, or reset if empty.

    if (sr->base_snapshot.size) {
      LoadFuncState state = { sr->base_snapshot.data, sr->base_snapshot.data + sr->base_snapshot.size };
      LoadSnesState(&loadFunc, &state, NULL, false);
      assert(state.p == state.pend);
    } else {
      ZeldaReset(false);
    }
  } else {
    // Resume replay from the saved position?
    sr->replay_pos = sr->replay_pos_last_complete = hdr[5] >> 1;
    sr->replay_frame_counter = hdr[7];
    sr->replay_mode = (sr->replay_frame_counter != 0);

    ByteArray arr = { 0 };
    ByteArray_Resize(&arr, hdr[6]);
    ReadFromFile(f, arr.data, arr.size);
    LoadFuncState state = { arr.data, arr.data + arr.size };
    // the HD state after the game (HdState_Write), missing in older saves
    ByteArray hd = { 0 };
    bool has_hd = HdState_Read(f, &hd);
    LoadFuncState hd_state = { hd.data, hd.data + hd.size };
    LoadSnesState(&loadFunc, &state, has_hd ? &hd_state : NULL, true);
    ByteArray_Destroy(&arr);
    ByteArray_Destroy(&hd);
    assert(state.p == state.pend);
  }
}

void StateRecorder_Save(StateRecorder *sr, FILE *f) {
  uint32 hdr[8] = { 0 };
  ByteArray arr = { 0 };
  SaveSnesState(&saveFunc, &arr);
  assert(sr->base_snapshot.size == 0 || sr->base_snapshot.size == arr.size);

  hdr[0] = 1;
  hdr[1] = sr->total_frames;
  hdr[2] = (uint32)sr->log.size;
  hdr[3] = sr->last_inputs;
  hdr[4] = sr->frames_since_last;
  hdr[5] = sr->base_snapshot.size ? 1 : 0;
  hdr[6] = (uint32)arr.size;
  // If saving while in replay mode, also need to persist
  // sr->replay_pos_last_complete and sr->replay_frame_counter
  // so the replaying can be resumed.
  if (sr->replay_mode) {
    hdr[5] |= sr->replay_pos_last_complete << 1;
    hdr[7] = sr->replay_frame_counter;
  }
  fwrite(hdr, 1, sizeof(hdr), f);
  fwrite(sr->log.data, 1, hdr[2], f);
  fwrite(sr->base_snapshot.data, 1, sr->base_snapshot.size, f);
  fwrite(arr.data, 1, arr.size, f);
  HdState_Write(f);

  ByteArray_Destroy(&arr);
}

void StateRecorder_ClearKeyLog(StateRecorder *sr) {
  printf("Clearing key log!\n");
  sr->base_snapshot.size = 0;
  SaveSnesState(&saveFunc, &sr->base_snapshot);
  ByteArray old_log = sr->log;
  int old_frames_since_last = sr->frames_since_last;
  memset(&sr->log, 0, sizeof(sr->log));
  // If there are currently any active inputs, record them initially at timestamp 0.
  sr->frames_since_last = 0;
  if (sr->last_inputs) {
    for (int i = 0; i < 12; i++) {
      if ((sr->last_inputs >> i) & 1)
        StateRecorder_RecordCmd(sr, i << 4);
    }
  }
  if (sr->replay_mode) {
    // When clearing the key log while in replay mode, we want to keep
    // replaying but discarding all key history up until this point.
    if (sr->replay_next_cmd_at != 0xffffffff) {
      sr->replay_next_cmd_at -= old_frames_since_last;
      sr->frames_since_last = sr->replay_next_cmd_at;
      sr->replay_pos_last_complete = (uint32)sr->log.size;
      StateRecorder_RecordCmd(sr, sr->replay_cmd);
      int old_replay_pos = sr->replay_pos;
      sr->replay_pos = (uint32)sr->log.size;
      ByteArray_AppendData(&sr->log, old_log.data + old_replay_pos, old_log.size - old_replay_pos);
    }
    sr->total_frames -= sr->replay_frame_counter;
    sr->replay_frame_counter = 0;
  } else {
    sr->total_frames = 0;
  }
  ByteArray_Destroy(&old_log);
  sr->frames_since_last = 0;
}

uint16 StateRecorder_ReadNextReplayState(StateRecorder *sr) {
  assert(sr->replay_mode);
  while (sr->frames_since_last >= sr->replay_next_cmd_at) {
    int replay_pos = sr->replay_pos;
    if (replay_pos != sr->replay_pos_last_complete) {
      // Apply next command
      sr->frames_since_last = 0;
      if (sr->replay_cmd < 0xc0) {
        sr->last_inputs ^= 1 << (sr->replay_cmd >> 4);
      } else if (sr->replay_cmd < 0xd0) {
        int nb = 1 + ((sr->replay_cmd >> 2) & 3);
        uint8 t;
        if (nb == 4) do {
          nb += t = sr->log.data[replay_pos++];
        } while (t == 255);
        uint32 addr = ((sr->replay_cmd >> 1) & 1) << 16;
        addr |= sr->log.data[replay_pos++] << 8;
        addr |= sr->log.data[replay_pos++];
        do {
          g_ram[addr & 0x1ffff] = sr->log.data[replay_pos++];
          EmuSyncMemoryRegion(&g_ram[addr & 0x1ffff], 1);
        } while (addr++, --nb);
      } else {
        assert(0);
      }
    }
    sr->replay_pos_last_complete = replay_pos;
    if (replay_pos >= sr->log.size) {
      sr->replay_pos = replay_pos;
      sr->replay_next_cmd_at = 0xffffffff;
      break;
    }
    // Read the next one
    uint8 cmd = sr->log.data[replay_pos++], t;
    int mask = (cmd < 0xc0) ? 0xf : 0x1;
    int frames = cmd & mask;
    if (frames == mask) do {
      frames += t = sr->log.data[replay_pos++];
    } while (t == 255);
    sr->replay_next_cmd_at = frames;
    sr->replay_cmd = cmd;
    sr->replay_pos = replay_pos;
  }
  sr->frames_since_last++;
  // Turn off replay mode after we reached the final frame position
  if (++sr->replay_frame_counter >= sr->total_frames) {
    sr->replay_mode = false;
  }
  return sr->last_inputs;
}

void StateRecorder_StopReplay(StateRecorder *sr) {
  if (!sr->replay_mode)
    return;
  sr->replay_mode = false;
  sr->total_frames = sr->replay_frame_counter;
  sr->log.size = sr->replay_pos_last_complete;
}

#ifdef _DEBUG
// This can be used to read inputs from a text file for easier debugging
int InputStateReadFromFile() {
  static FILE *f;
  static uint32 next_ts, next_keys, cur_keys;
  char buf[64];
  char keys[64];

  while (state_recorder.total_frames == next_ts) {
    cur_keys = next_keys;
    if (!f)
      f = fopen("boss_bug.txt", "r");
    if (fgets(buf, sizeof(buf), f)) {
      if (sscanf(buf, "%d: %s", &next_ts, keys) == 1) keys[0] = 0;
      int i = 0;
      for (const char *s = keys; *s; s++) {
        static const char kKeys[] = "AXsSUDLRBY";
        const char *t = strchr(kKeys, *s);
        assert(t);
        i |= 1 << (t - kKeys);
      }
      next_keys = i;
    } else {
      next_ts = 0xffffffff;
    }
  }

  return cur_keys;
}
#endif

// ---------------------------------------------------------------------------
// Rewind, as in the emulators: while the key is held the game goes back one
// frame per frame shown (real time backwards, as RetroArch with a granularity
// of 1), as far as the last minute (the rewind of the SNES Classic and of
// Nintendo Switch Online); released, the game goes on from there.
// Every game frame the state is saved and only the bytes changed since the
// frame before are kept, with their old values: the newest record turns the
// current state back into the one before it.

enum {
  kRewindFrames = 60 * 60,          // one minute
  kRewindMaxBytes = 256 << 20,      // memory limit, the oldest frames go first
};

typedef struct RewindRec {
  uint8 *data;
  uint32 size;
  // The size of the frame changes when live copies of the areas around come
  // or go (at its end): the patch covers the bytes both frames have, then
  // the rest of the older frame follows as it is
  uint32 prev_size, patch_size;
  // the key log at that frame (the replays stay right after a rewind)
  uint32 log_size, total_frames, frames_since_last;
  uint16 last_inputs;
  // the room loaded at that frame (HdFx_LoadedRoom): while Link falls or takes
  // the stairs it is not the current one, and going back through a fall the
  // pits lost the room below until Link was out of them
  int loaded_room;
} RewindRec;

static RewindRec g_rw[kRewindFrames];
static int g_rw_head, g_rw_count;   // g_rw_head = next record written
static size_t g_rw_bytes;
static ByteArray g_rw_cur, g_rw_new, g_rw_patch;
static RewindRec g_rw_cur_log;      // key log fields of g_rw_cur
static bool g_rw_have_cur, g_rw_loaded;
// Where HdAnim_DrawIO is in a frame, and its copy taken at a step (Rewind_Step)
static size_t g_rw_anim_at, g_rw_anim_end;
static size_t g_rw_draw_size;       // Rewind_DrawIO, at the end of a frame
static ByteArray g_rw_anim;
bool g_rewind_frame;

static void Rewind_Drop(int i) {
  free(g_rw[i].data);
  g_rw_bytes -= g_rw[i].size;
  g_rw[i].data = NULL, g_rw[i].size = 0;
}

static void Rewind_Clear(void) {
  while (g_rw_count) {
    g_rw_head = (g_rw_head + kRewindFrames - 1) % kRewindFrames;
    Rewind_Drop(g_rw_head);
    g_rw_count--;
  }
  g_rw_head = 0;
  g_rw_have_cur = false;
}

static void Rewind_PutVl(ByteArray *a, uint32 v) {
  for (; v >= 0x80; v >>= 7)
    ByteArray_AppendByte(a, (uint8)(v | 0x80));
  ByteArray_AppendByte(a, (uint8)v);
}

static uint32 Rewind_GetVl(const uint8 **p) {
  uint32 v = 0;
  for (int sh = 0;; sh += 7) {
    uint8 b = *(*p)++;
    v |= (uint32)(b & 0x7f) << sh;
    if (!(b & 0x80))
      return v;
  }
}

// Records of (words to skip, words changed, their old values) that turn
// |now| back into |old|; the bytes after the last whole word always go in
static void Rewind_MakePatch(ByteArray *out, const uint8 *old, const uint8 *now, size_t size) {
  out->size = 0;
  size_t words = size / 4, i = 0, last = 0;
  const uint32 *o = (const uint32 *)old, *n = (const uint32 *)now;
  while (i < words) {
    // most of the state stays the same from one frame to the next: 16 words at
    // a time while they are all equal
    while (i + 16 <= words) {
      uint32 diff = 0;
      for (int k = 0; k < 16; k++)
        diff |= o[i + k] ^ n[i + k];
      if (diff)
        break;
      i += 16;
    }
    if (i >= words)
      break;
    if (o[i] == n[i]) {
      i++;
      continue;
    }
    size_t start = i;
    // a run ends after two equal words (one alone costs less than a new record)
    while (i < words && (o[i] != n[i] || (i + 1 < words && o[i + 1] != n[i + 1])))
      i++;
    Rewind_PutVl(out, (uint32)(start - last));
    Rewind_PutVl(out, (uint32)(i - start));
    ByteArray_AppendData(out, old + start * 4, (i - start) * 4);
    last = i;
  }
  ByteArray_AppendData(out, old + words * 4, size - words * 4);
}

static void Rewind_ApplyPatch(uint8 *state, size_t size, const uint8 *p, size_t psize) {
  size_t words = size / 4, w = 0, tail = size - words * 4;
  const uint8 *end = p + psize - tail;
  while (p < end) {
    w += Rewind_GetVl(&p);
    uint32 n = Rewind_GetVl(&p);
    memcpy(state + w * 4, p, n * 4);
    p += n * 4, w += n;
  }
  memcpy(state + words * 4, end, tail);
}

static void Rewind_KeyLog(RewindRec *r) {
  r->log_size = (uint32)state_recorder.log.size;
  r->total_frames = state_recorder.total_frames;
  r->frames_since_last = state_recorder.frames_since_last;
  r->last_inputs = state_recorder.last_inputs;
  r->loaded_room = g_hd_loaded_room;
}

// More state that goes back only with the rewind: passages in progress, which a
// quick save does without (its size stays the same). What moves with each game
// frame, as HdAnim_FrameIO: the fast transitions, the shift of the view at the
// edges, the tiles kept of the room or area being left, the places sprites
// are interpolated between
static void Rewind_FrameIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  HdTrans_RewindIO(func, ctx);
  F(g_view_shift_x) F(g_view_shift_y) F(g_view_extra_top) F(g_view_extra_bottom)
  F(g_edge_d) F(g_edge_from) F(g_edge_snap) F(g_edge_settle) F(g_edge_in_trans) F(g_edge_prog) F(g_edge_prev_g)
  F(s_kind) F(s_warp) F(s_follow_x) F(s_follow_y) F(s_pass_gy) F(s_held_area)
  F(s_scroll) F(s_scroll_axis) F(s_scroll_cam0) F(s_scroll_end) F(s_scroll_to) F(s_scroll_from)
  F(g_seam_prev_room) F(g_seam_prev_x0) F(g_seam_prev_x1) F(g_seam_prev_y1) F(g_seam_snap_valid) F(g_seam_snap)
  F(g_ow_snap) F(g_ow_snap_area)
  F(g_interp_place) F(g_interp_place_frame)
  F(frame_ctr_dbg)  // the time of the shader: the cloud shadows (glsl_shader.c)
#undef F
  HdFx_RewindFrameIO(func, ctx);
  HdWater_RewindKeptIO(func, ctx);
  HdWorld_RewindFrameIO(func, ctx);
  HdHud_RewindIO(func, ctx);
  HdInv_RewindIO(func, ctx);
  HdMenu_RewindIO(func, ctx);
  HdStats_RewindIO(func, ctx);
  HdCave_RewindIO(func, ctx);
  FsPalace_RewindIO(func, ctx);
  Overworld_RewindIO(func, ctx);
  Dungeon_RewindIO(func, ctx);
  GbaFlash_RewindIO(func, ctx);
  Ancilla_RewindIO(func, ctx);
}

// And what moves when a new game frame is drawn, as HdAnim_DrawIO
static void Rewind_DrawIO(SaveLoadFunc *func, void *ctx) {
  HdView_RewindIO(func, ctx);
  HdLight_RewindKeptIO(func, ctx);
  HdWorld_RewindWarpIO(func, ctx);
  HdFx_RewindDrawIO(func, ctx);
  HdWater_RewindDrawIO(func, ctx);
  HdHud_RewindDrawIO(func, ctx);
  HdInv_RewindDrawIO(func, ctx);
  HdCave_RewindDrawIO(func, ctx);
  HdTri_RewindIO(func, ctx);
}

// After every game frame (only with a rewind key or button)
void Rewind_Record(void) {
  // not before the game starts, nor while a replay plays
  if (animated_tile_data_src == 0 || state_recorder.replay_mode) {
    Rewind_Clear();
    return;
  }
  g_rw_new.size = 0;
  SaveSnesState(&saveFunc, &g_rw_new);
  HdState_IO(&saveFunc, &g_rw_new);  // fire, ice and the world's memory go back too
  // and every effect that moves with time (as HdAnim_IO)
  HdAnim_FrameIO(&saveFunc, &g_rw_new);
  g_rw_anim_at = g_rw_new.size;
  HdAnim_DrawIO(&saveFunc, &g_rw_new);
  g_rw_anim_end = g_rw_new.size;
  HdWorld_LiveIO(&saveFunc, &g_rw_new, false);
  Rewind_FrameIO(&saveFunc, &g_rw_new);
  size_t draw_at = g_rw_new.size;
  Rewind_DrawIO(&saveFunc, &g_rw_new);
  g_rw_draw_size = g_rw_new.size - draw_at;
  if (g_rw_have_cur) {
    size_t common = g_rw_cur.size < g_rw_new.size ? g_rw_cur.size : g_rw_new.size;
    Rewind_MakePatch(&g_rw_patch, g_rw_cur.data, g_rw_new.data, common);
    uint32 patch_size = (uint32)g_rw_patch.size;
    ByteArray_AppendData(&g_rw_patch, g_rw_cur.data + common, g_rw_cur.size - common);
    if (g_rw_count == kRewindFrames) {  // full: the oldest frame goes
      Rewind_Drop((g_rw_head + kRewindFrames - g_rw_count) % kRewindFrames);
      g_rw_count--;
    }
    RewindRec *r = &g_rw[g_rw_head];
    *r = g_rw_cur_log;
    r->size = (uint32)g_rw_patch.size;
    r->prev_size = (uint32)g_rw_cur.size, r->patch_size = patch_size;
    r->data = malloc(r->size ? r->size : 1);
    if (!r->data) {
      Rewind_Clear();
      return;
    }
    memcpy(r->data, g_rw_patch.data, r->size);
    g_rw_bytes += r->size;
    g_rw_head = (g_rw_head + 1) % kRewindFrames;
    g_rw_count++;
    while (g_rw_bytes > kRewindMaxBytes && g_rw_count > 1) {
      Rewind_Drop((g_rw_head + kRewindFrames - g_rw_count) % kRewindFrames);
      g_rw_count--;
    }
  }
  ByteArray t = g_rw_cur;
  g_rw_cur = g_rw_new, g_rw_new = t;
  Rewind_KeyLog(&g_rw_cur_log);
  g_rw_have_cur = true;
}

// One frame back; false when there is nothing older (the game stays there).
// The frame before is loaded and the game frame that led to the current one
// is played again with its keys: every HD effect (continuous world, water,
// light...) keeps up with the game as when playing, only drawing the loaded
// frame left them on the place of the frames ahead
bool Rewind_Step(void) {
  if (!g_rw_count || !g_rw_have_cur)
    return false;
  uint16 inputs = g_rw_cur_log.last_inputs;  // pressed in the current frame
  int i = (g_rw_head + kRewindFrames - 1) % kRewindFrames;
  RewindRec *r = &g_rw[i];
  // The drawn effects as they were when the current frame was recorded:
  // drawn up to the frame before it. Played again from the frame before, the
  // current frame is drawn with them one step on, as it was shown (with the
  // effects of the frame before they stayed a step behind the game)
  g_rw_anim.size = 0;
  ByteArray_AppendData(&g_rw_anim, g_rw_cur.data + g_rw_anim_at, g_rw_anim_end - g_rw_anim_at);
  ByteArray_AppendData(&g_rw_anim, g_rw_cur.data + g_rw_cur.size - g_rw_draw_size, g_rw_draw_size);
  size_t common = g_rw_cur.size < r->prev_size ? g_rw_cur.size : r->prev_size;
  Rewind_ApplyPatch(g_rw_cur.data, common, r->data, r->patch_size);
  ByteArray_Resize(&g_rw_cur, r->prev_size);
  memcpy(g_rw_cur.data + common, r->data + r->patch_size, r->prev_size - common);
  g_rw_cur_log = *r;
  g_rw_cur_log.data = NULL, g_rw_cur_log.size = 0;
  Rewind_Drop(i);
  g_rw_head = i;
  g_rw_count--;

  // the key log goes back with the game
  if (state_recorder.log.size >= g_rw_cur_log.log_size)
    state_recorder.log.size = g_rw_cur_log.log_size;
  state_recorder.total_frames = g_rw_cur_log.total_frames;
  state_recorder.frames_since_last = g_rw_cur_log.frames_since_last;
  state_recorder.last_inputs = g_rw_cur_log.last_inputs;

  // as a quick save is loaded; the HD effects start again from it once, at
  // the first step (every frame would throw away the images of the areas
  // around); the music once released (Rewind_End), the sound is off meanwhile
  ZeldaApuLock();
  LoadFuncState st = { g_rw_cur.data, g_rw_cur.data + g_rw_cur.size };
  InternalSaveLoad(&loadFunc, &st);
  memcpy(g_zenv.ram + 0x1DBA0, g_zenv.ram + 0x1b00, 224 * 2); // hdma table was moved
  ZeldaApuUnlock();
  EmuSynchronizeWholeState();
  if (!g_rw_loaded) {
    HdResetAfterLoad(&st, true);
  } else {
    // the next steps: only the saved HD state, the area images stay
    HdState_IO(&loadFunc, &st);
    HdBurn_Loaded();
    HdWorld_MemoryLoaded(false);
    HdAnim_IO(&loadFunc, &st, true);
  }
  Rewind_FrameIO(&loadFunc, &st);
  g_hd_loaded_room = g_rw_cur_log.loaded_room;
  LoadFuncState anim = { g_rw_anim.data, g_rw_anim.data + g_rw_anim.size };
  HdAnim_DrawIO(&loadFunc, &anim);
  Rewind_DrawIO(&loadFunc, &anim);
  g_rw_loaded = true;
  HdMenu_RewindFrame();
  UpdateSideSpace();  // as at the end of the frame loaded
  g_rewind_frame = true;  // no rumble from a frame played again
  ZeldaRunFrame(inputs);
  g_rewind_frame = false;
  return true;
}

// Key released: the music goes on from the frame reached
void Rewind_End(void) {
  if (!g_rw_loaded)
    return;
  g_rw_loaded = false;
  ZeldaApuLock();
  ZeldaRestoreMusicAfterLoad_Locked(false);
  ZeldaApuUnlock();
}

// The ending as on the SNES, from the text in the Triforce room to the Master
// Sword scene (measured with Snes9x): there the big 3D Triforce takes two
// frames to draw (steps 9-10) and one while Link walks up to it (11-12); the
// white flash (13) takes three frames a step and every scene of the ending
// takes 40 to 60 frames to load, the screen black. The C game does all of it
// in one frame, so its pictures ran up to 17 s ahead of the music. A lag frame
// runs nothing and keeps the picture, while the music goes on. The loads also
// make up for the music running at 534 samples a frame here and 533.1 on the
// SNES (32040 Hz at 60.0988 fps): the scenes begin with the same note.
enum { kSnesLag_SongBank = 0x20, kSnesLag_Room = 0x40, kSnesLag_Ending = 0x80 };
static const uint8 kSnesLag_Load[17] = {
  59, 46, 58, 54, 58, 59, 54, 57, 57, 60, 47, 45, 58, 58, 58, 52, 38,
};

enum { kSnesLag_SongBankFrames = 45 };

// The credits after the scenes of the Palace of the Four Swords, which only the
// GBA version has (hd_fsending.c): its load, the screen black, takes 131 frames
// (measured in mGBA from the last fade of Ganon's room to the Triforce pieces)
enum { kSnesLag_FsCreditsKey = kSnesLag_Ending | kFsEnding_CreditsStep, kSnesLag_FsCreditsFrames = 131 };

static uint8 SnesLag_Key(void) {
  if (main_module_index == 25 && subsubmodule_index >= 9 && subsubmodule_index <= 14)
    return kSnesLag_Room | subsubmodule_index;
  if (main_module_index == 26 && submodule_index <= 0x20)
    return kSnesLag_Ending | submodule_index;
  if (main_module_index == 26 && submodule_index == kFsEnding_CreditsStep)
    return kSnesLag_FsCreditsKey;
  return 0;
}

// Save and quit: on the SNES the CPU takes about 0.8 s, the screen black, to
// unpack the graphics of the title screen before it loads the overworld songs
// (measured with Snes9x: the sound chip gets the load when the music fade-out
// has run 43 of its 128 ticks). Meanwhile the sound chip plays the save jingle
// to its end. Here the unpacking takes no time, and the load, which silences
// every voice as on the SNES, cut the jingle short: it waits those lag frames.
void SnesLag_LoadOverworldSongsLater(void) {
  g_snes_lag_key = kSnesLag_SongBank;
  g_snes_lag_hold = kSnesLag_SongBankFrames;
}

// true: this frame is one of the SNES lag frames
static bool SnesLag_Hold(void) {
  if (g_snes_lag_key == kSnesLag_SongBank) {
    if (g_snes_lag_hold) {
      g_snes_lag_hold--;
      return true;
    }
    g_snes_lag_key = 0;
    LoadOverworldSongs();
  }
  uint8 key = SnesLag_Key();
  if (key != g_snes_lag_key) {
    g_snes_lag_key = key;
    g_snes_lag_hold = (key == (kSnesLag_Room | 13) || key == (kSnesLag_Room | 14)) ? 1 :
        key == kSnesLag_FsCreditsKey ? kSnesLag_FsCreditsFrames :
        (key & 0x81) == kSnesLag_Ending ? kSnesLag_Load[(key & 0x3f) >> 1] : 0;
  }
  if (!g_snes_lag_hold)
    return false;
  g_snes_lag_hold--;
  return true;
}

// whether the 3D Triforce is drawn this frame: -1 = as the game decides
static int SnesLag_Poly(void) {
  uint8 key = g_snes_lag_key;
  if (key == (kSnesLag_Room | 9) || key == (kSnesLag_Room | 10))
    return (g_snes_lag_poly ^= 1);
  if (key >= (kSnesLag_Room | 11) && key <= (kSnesLag_Room | 13))
    return 1;
  return -1;
}

bool ZeldaRunFrame(int inputs) {

  // Avoid up/down and left/right from being pressed at the same time
  if ((inputs & 0x30) == 0x30) inputs ^= 0x30;
  if ((inputs & 0xc0) == 0xc0) inputs ^= 0xc0;

  inputs = HdMenu_FilterInput(inputs);

  frame_ctr_dbg++;

  bool is_replay = state_recorder.replay_mode;

  // Either copy state or apply state
  if (is_replay) {
    inputs = StateRecorder_ReadNextReplayState(&state_recorder);
  } else {
    //    input_state = InputStateReadFromFile();
    StateRecorder_Record(&state_recorder, inputs);

    // This is whether APUI00 is true or false, this is used by the ancilla code.
    uint8 apui00 = ZeldaIsMusicPlaying();
    if (apui00 != g_ram[kRam_APUI00]) {
      g_ram[kRam_APUI00] = apui00;
      EmuSyncMemoryRegion(&g_ram[kRam_APUI00], 1);
      StateRecorder_RecordPatchByte(&state_recorder, 0x648, &apui00, 1);
    }

    if (animated_tile_data_src != 0) {
      // Whenever we're no longer replaying, we'll remember what bugs were fixed,
      // but only if game is initialized.
      if (g_ram[kRam_BugsFixed] < kBugFix_Latest) {
        g_ram[kRam_BugsFixed] = kBugFix_Latest;
        EmuSyncMemoryRegion(&g_ram[kRam_BugsFixed], 1);
        StateRecorder_RecordPatchByte(&state_recorder, kRam_BugsFixed, &g_ram[kRam_BugsFixed], 1);
      }

      uint8 lake = g_lake_clearing;
      HdMenu_HoldLakeClearing();
      if (g_lake_clearing != lake)
        StateRecorder_RecordPatchByte(&state_recorder, 0x1F5BD, &g_lake_clearing, 1);

      uint32 wanted = WantedFeatures();
      if (enhanced_features0 != wanted) {
        uint32 changed = enhanced_features0 ^ wanted;
        enhanced_features0 = wanted;
        if (changed & kFeatures0_ExtendedInventory)
          Hud_ChangeInventoryStyle((enhanced_features0 & kFeatures0_ExtendedInventory) != 0);
        if (changed & kFeatures0_IcePalaceGba)
          HdIce_ApplyMovableBlocks();
        // the hands of Link with the gloves change color with the GBA fixes
        if ((changed & kFeatures0_GbaMinorFixes) && HdFx_GameLoaded() && link_item_gloves && !link_is_bunny)
          Palette_UpdateGlovesColor();
        EmuSyncMemoryRegion(&enhanced_features0, sizeof(enhanced_features0));
        StateRecorder_RecordPatchByte(&state_recorder, kRam_Features0, (uint8 *)&enhanced_features0, 4);
      }
    }
  }

  int run_what;
  if (g_ram[kRam_BugsFixed] < kBugFix_PolyRenderer) {
    // A previous version of this code alternated the game loop with
    // the poly renderer.
    run_what = (is_nmi_thread_active && thread_other_stack != 0x1f31) ? 2 : 1;
  } else {
    // The snes seems to let poly rendering run for a little
    // while each fram until it eventually completes a frame.
    // Simulate this by rendering the poly every n:th frame.
    run_what = (is_nmi_thread_active && IncrementCrystalCountdown(&g_ram[kRam_CrystalRotateCounter], virq_trigger)) ? 3 : 1;
    EmuSyncMemoryRegion(&g_ram[kRam_CrystalRotateCounter], 1);
  }

  if (SnesLag_Hold()) {
    ZeldaPushApuState();
    return is_replay;
  }
  int poly = SnesLag_Poly();
  if (poly >= 0)
    run_what = (is_nmi_thread_active && poly) ? 3 : 1;

  Cheats_BeforeFrame();
  if (g_emu_runframe == NULL || enhanced_features0 != 0 || g_zenv.dialogue_flags) {
    // can't compare against real impl when running with extra features.
    ZeldaRunFrameInternal(inputs, run_what);
  } else {
    g_emu_runframe(inputs, run_what);
  }
  Cheats_AfterFrame();
  // the white flash: two lag frames after each of its steps
  if (g_snes_lag_key == (kSnesLag_Room | 13) && SnesLag_Key() == g_snes_lag_key)
    g_snes_lag_hold = 2;

  ZeldaPushApuState();
  // the still room is remembered every game frame, also the ones not drawn
  // (above 60 Hz or in turbo): a short stop between two scrolls counts too
  if (g_zenv.ppu->extraLeftRight != 0 || (g_zenv.ppu->renderFlags & kPpuRenderFlags_Height240))
    RoomSeamRemember();
  OwSeamRemember();
  HdWater_KeepAttrs();
  ZeldaUpdateCamera();
  UpdateSideSpace();
  HdWorld_TickNeighbors();  // mondo continuo: nemici delle aree vicine
  HdFx_TickSpriteClocks();  // HD animations of the sprites stop with them

  return is_replay;
}

// Letters of the player's name that some dialogue fonts replaced with letters
// of their own (LangES and LangSV in assets/text_compression.py): their codes
// in the US font. They are added to those fonts after the last character
typedef struct FontMissing {
  const char *lang;
  uint8 first;  // code of the first added one
  uint8 n, us[3];
} FontMissing;
static const FontMissing kFontMissing[] = {
  { "es", 99, 3, { 23, 48, 64 } },  // X w -
  { "sv", 99, 2, { 14, 64 } },      // O -
};
static const FontMissing *g_font_missing;
static uint8 *g_font_added;  // the font block with the added characters

// The code in the loaded dialogue font of a character of the US font used in
// the names
uint8 ZeldaFontCodeOfUs(uint8 c) {
  const FontMissing *m = g_font_missing;
  for (int i = 0; m && i < m->n; i++)
    if (m->us[i] == c)
      return m->first + i;
  return c;
}

// A copy of the loaded font block (characters, widths) with the missing
// letters taken from the US font
static void AddUsGlyphs(const char *language) {
  g_font_missing = NULL;
  const FontMissing *m = NULL;
  for (int i = 0; language && i < (int)countof(kFontMissing); i++)
    if (!strcmp(language, kFontMissing[i].lang))
      m = &kFontMissing[i];
  if (!m)
    return;
  MemBlk us = kDialogueFont(0);
  MemBlk us_font = FindIndexInMemblk(us, 0), us_width = FindIndexInMemblk(us, 1);
  MemBlk font = FindIndexInMemblk(g_zenv.dialogue_font_blk, 0);
  MemBlk width = FindIndexInMemblk(g_zenv.dialogue_font_blk, 1);
  if (font.ptr == us_font.ptr || font.size != 0x1000 || us_font.size != 0x1000 ||
      width.size != m->first || us_width.size <= 64)
    return;
  // packed as in the assets: end of the first block, the blocks, blocks - 1
  size_t size = 2 + font.size + width.size + m->n + 2;
  uint8 *d = malloc(size), *f = d + 2, *w = f + font.size;
  if (!d)
    return;
  WORD(d[0]) = (uint16)font.size;
  memcpy(f, font.ptr, font.size);
  memcpy(w, width.ptr, width.size);
  for (int i = 0; i < m->n; i++) {
    int to = m->first + i, from = m->us[i];
    w[to] = us_width.ptr[from];
    for (int half = 0; half < 32; half += 16)  // the two tiles, as VWF_RenderSingle
      memcpy(f + ((to & 0x70) * 2 + (to & 0xf) + half) * 16,
             us_font.ptr + ((from & 0x70) * 2 + (from & 0xf) + half) * 16, 16);
  }
  WORD(d[size - 2]) = 1;
  free(g_font_added);
  g_font_added = d;
  g_zenv.dialogue_font_blk = (MemBlk) { d, size };
  g_font_missing = m;
}

void ZeldaSetLanguage(const char *language) {
  static const uint8 kDefaultConf[3] = { 0, 0, 0 };
  MemBlk found = { kDefaultConf, 3 };
  if (language) {
    size_t n = strlen(language);
    for (int i = 0; ; i++) {
      MemBlk mb = kDialogueMap(i);
      if (mb.ptr == 0) {
        fprintf(stderr, "Unable to find language '%s'\n", language);
        break;
      }
      MemBlk name = FindIndexInMemblk(mb, 0);
      if (name.size == n && !memcmp(name.ptr, language, n)) {
        found = FindIndexInMemblk(mb, 1);
        break;
      }
    }
  }
  g_zenv.dialogue_blk = kDialogue(found.ptr[0]);
  g_zenv.dialogue_font_blk = kDialogueFont(found.ptr[1]);
  g_zenv.dialogue_flags = found.ptr[2];
  AddUsGlyphs(language);
}

// The dialogue languages in the assets besides US English (always there)
bool ZeldaHasLanguage(const char *language) {
  size_t n = strlen(language);
  for (int i = 0; ; i++) {
    MemBlk mb = kDialogueMap(i);
    if (mb.ptr == 0)
      return false;
    MemBlk name = FindIndexInMemblk(mb, 0);
    if (name.size == n && !memcmp(name.ptr, language, n))
      return true;
  }
}


static const char *const kReferenceSaves[] = {
  "Chapter 1 - Zelda's Rescue.sav",
  "Chapter 2 - After Eastern Palace.sav",
  "Chapter 3 - After Desert Palace.sav",
  "Chapter 4 - After Tower of Hera.sav",
  "Chapter 5 - After Hyrule Castle Tower.sav",
  "Chapter 6 - After Dark Palace.sav",
  "Chapter 7 - After Swamp Palace.sav",
  "Chapter 8 - After Skull Woods.sav",
  "Chapter 9 - After Gargoyle's Domain.sav",
  "Chapter 10 - After Ice Palace.sav",
  "Chapter 11 - After Misery Mire.sav",
  "Chapter 12 - After Turtle Rock.sav",
  "Chapter 13 - After Ganon's Tower.sav",
};

void SaveLoadSlot(int cmd, int which) {
  char name[128];
  if (which & 256) {
    if (cmd == kSaveLoad_Save)
      return;
    sprintf(name, "saves/ref/%s", kReferenceSaves[which - 256]);
  } else {
    sprintf(name, "saves/save%d.sav", which);
  }
  FILE *f = fopen(name, cmd != kSaveLoad_Save ? "rb" : "wb");
  if (f) {
    printf("*** %s slot %d\n",
      cmd == kSaveLoad_Save ? "Saving" : cmd == kSaveLoad_Load ? "Loading" : "Replaying", which);

    if (cmd != kSaveLoad_Save) {
      g_state_file_name = name;
      StateRecorder_Load(&state_recorder, f, cmd == kSaveLoad_Replay);
      g_state_file_name = NULL;
    } else
      StateRecorder_Save(&state_recorder, f);

    fclose(f);
    // a quick save (not the reference chapters) brings its continuous world
    // setting: the state of the world in it depends on that option
    if (cmd == kSaveLoad_Load && !(which & 256) && animated_tile_data_src != 0)
      HdMenu_SetContinuousWorld((enhanced_features0 & kFeatures0_ContinuousWorld) != 0);
    // its achievements are unlocked without notices (also when it is replayed)
    if (cmd != kSaveLoad_Save) {
      HdAch_LoadedState();
      HdStats_LoadedState();
      ScreensIt_LoadedState();
    }
    // the palette in the save is the one of the Link sprite in use when it
    // was made: Link takes the colors of the sprite chosen now (LinkGraphics)
    if (cmd == kSaveLoad_Load && HdFx_GameLoaded()) {
      if (link_is_bunny) {
        LoadGearPalettes_bunny();
      } else {
        LoadActualGearPalettes();
        Palette_UpdateGlovesColor();
      }
    }
  }
}

typedef struct StateRecoderMultiPatch {
  uint32 count;
  uint32 addr;
  uint8 vals[256];
} StateRecoderMultiPatch;


void StateRecoderMultiPatch_Init(StateRecoderMultiPatch *mp) {
  mp->count = mp->addr = 0;
}

void StateRecoderMultiPatch_Commit(StateRecoderMultiPatch *mp) {
  if (mp->count)
    StateRecorder_RecordPatchByte(&state_recorder, mp->addr, mp->vals, mp->count);
}

void StateRecoderMultiPatch_Patch(StateRecoderMultiPatch *mp, uint32 addr, uint8 value) {
  if (mp->count >= 256 || addr != mp->addr + mp->count) {
    StateRecoderMultiPatch_Commit(mp);
    mp->addr = addr;
    mp->count = 0;
  }
  mp->vals[mp->count++] = value;
  g_ram[addr] = value;
  EmuSyncMemoryRegion(&g_ram[addr], 1);
}

void PatchCommand(char c) {
  StateRecoderMultiPatch mp;

  StateRecoderMultiPatch_Init(&mp);
  if (c == 'w') {
    StateRecoderMultiPatch_Patch(&mp, 0xf372, 80);  // health filler
    StateRecoderMultiPatch_Patch(&mp, 0xf373, 80);  // magic filler
    //    b.Patch(0x1FE01, 25);
  } else if (c == 'W') {
    StateRecoderMultiPatch_Patch(&mp, 0xf375, 10);  // link_bomb_filler
    StateRecoderMultiPatch_Patch(&mp, 0xf376, 10);  // link_arrow_filler
    uint16 rupees = link_rupees_goal + 100;
    StateRecoderMultiPatch_Patch(&mp, 0xf360, rupees);  // link_rupees_goal
    StateRecoderMultiPatch_Patch(&mp, 0xf361, rupees >> 8);  // link_rupees_goal
  } else if (c == 'k') {
    Rewind_Clear();  // the frames kept hold positions in the old key log
    StateRecorder_ClearKeyLog(&state_recorder);
  } else if (c == 'o') {
    StateRecoderMultiPatch_Patch(&mp, 0xf36f, 1);
  } else if (c == 'l') {
    StateRecorder_StopReplay(&state_recorder);
  } else if (c == 'E') {
    StateRecoderMultiPatch_Patch(&mp, 0x37f, g_ram[0x37f] ^ 1);
  }
  StateRecoderMultiPatch_Commit(&mp);
}


void ZeldaReadSram() {
  FILE *f = fopen("saves/sram.dat", "rb");
  if (f) {
    if (fread(g_zenv.sram, 1, 8192, f) != 8192)
      fprintf(stderr, "Error reading saves/sram.dat\n");
    fclose(f);
    EmuSynchronizeWholeState();
  }
}

void ZeldaWriteSram() {
  rename("saves/sram.dat", "saves/sram.bak");
  FILE *f = fopen("saves/sram.dat", "wb");
  if (f) {
    fwrite(g_zenv.sram, 1, 8192, f);
    fclose(f);
  } else {
    fprintf(stderr, "Unable to write saves/sram.dat\n");
  }
}