// Stanza di sotto nelle buche dei labirinti (FxPitDepth)
//
// Al posto della trama scura delle buche si vede, sfocata e in ombra,
// la stanza in cui si cade (dung_hdr_travel_destinations[0]). Cadendo Link
// tiene la stessa posizione dentro la stanza, quindi ogni punto della buca
// corrisponde allo stesso punto (x & 0x1ff, y & 0x1ff) della stanza di sotto.
//
// La stanza di sotto si costruisce una volta entrando nella stanza, come fa il
// mondo continuo con le aree vicine (hd_world.c RenderArea): copia di RAM e
// VRAM, caricamento con le funzioni del gioco, disegno in un'immagine 512x512,
// poi tutto torna com'era. A ogni fotogramma si sostituiscono solo i pixel
// "vuoto" delle caselle con attributo 0x20 (buca); il bordo disegnato resta.
// Effetto profondita': la stanza di sotto e' piu' lontana, quindi rimpicciolita
// verso il centro dello schermo (scorre piu' lenta della telecamera) e in
// ombra sotto i bordi della buca.
//
// Transizioni: ogni stanza tiene la sua mappa delle buche e la sua immagine
// (le ultime due stanze), e ogni pixel usa la stanza in cui sta nel mondo
// (512x512 per stanza). Cosi' nello scorrimento fra due stanze e nella
// dissolvenza della caduta le buche non tornano alla trama originale.

#include "hd_pit.h"
#include "features.h"
#include "hd_fx.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "dungeon.h"
#include "assets.h"
#include "load_gfx.h"
#include "misc.h"
#include "snes/ppu.h"
#include "sprite.h"
#include "sprite_main.h"
#include "hd_world.h"
#include "hd_trans.h"
#include "overworld.h"
#include <stdlib.h>
#include <string.h>


enum {
  kRoomPx = 512,
  kAttrPit = 0x20,
  kEntries = 2,
};

// The room below is far down: drawn kBelowScale times its size around the
// centre of the screen, so it also scrolls that much slower than the pits, and
// a little out of focus (two box blurs of radius kBelowBlur, in its pixels)
static const float kBelowScale = 0.72f;
enum { kBelowBlur = 1 };
static const float kShadeTop = 18.0f;  // ombra del bordo in alto (pixel)
static const float kShadeSide = 10.0f; // ombra dei bordi ai lati e in basso

typedef struct PitRoom {
  int room;            // stanza con le buche (-1 = posto libero)
  int dest;            // stanza di sotto (-1 = nessuna: buche normali)
  uint32 last_use;
  uint8 pit[64 * 64];  // 1 = casella buca (attributo 0x20 di BG2 o BG1)
  uint8 hole[2][128];  // colori del "vuoto" (palette*16 + indice) per BG1/BG2
  uint8 show[64 * 64]; // 1 = casella di una buca grande: ci si vede la stanza sotto
  uint8 plain[64 * 64]; // pit cell the shader does not paint: 1 = its void colours, 2 = whole
  bool holes_known;
  bool black;          // il gioco disegna le buche nere: stanza di sotto nascosta
  uint32 *img;         // stanza di sotto: 0x00RRGGBB, gia' sfocata e scurita
} PitRoom;

static PitRoom g_rooms[kEntries] = { { -1, -1 }, { -1, -1 } };
static uint32 g_use;

static inline uint32 Pack(int r, int g, int b) {
  return (uint32)r << 16 | (uint32)g << 8 | (uint32)b;
}

// Screen brightness (INIDISP) clamped to 0-15
static inline int ScreenBright(const Ppu *ppu) {
  return ppu->brightness > 15 ? 15 : ppu->brightness;
}

// How the game shows the upper layer (BG1) of a room over its floor (BG2), from
// the layer property of its header (Dungeon_ResetTorchBackgroundAndPlayer and
// Dungeon_HandleTranslucencyAndPalette)
enum { kBg1_Hidden, kBg1_Under, kBg1_Half, kBg1_Over, kBg1_Add };
static const uint8 kBg1Mode[8] = {
  kBg1_Hidden, kBg1_Under, kBg1_Under, kBg1_Over, kBg1_Half, kBg1_Under, kBg1_Under, kBg1_Add,
};

// Pixel (col, row) of a tile of the room's tile maps: palette * 16 + index,
// 0 = transparent
static inline int RoomTilePixel(const uint16 *chr, uint16 e, int col, int row) {
  const uint16 *t = &chr[(e & 0x3ff) * 16 + ((e & 0x8000) ? 7 - row : row)];
  int v = HdFx_Pixel4bpp(t[0], t[8], (e & 0x4000) ? col : 7 - col);
  return v ? (e >> 10 & 7) * 16 + v : 0;
}

// Disegna gli strati della stanza caricata in questo momento (dung_bg2 e
// dung_bg1, 64x64 caselle 8x8) con la grafica della VRAM e i colori pal
static void DrawLoadedRoom(uint32 *dst, const uint16 *pal, int bg2_prop) {
  Ppu *ppu = g_zenv.ppu;
  const uint16 *chr = &ppu->vram[ppu->bgLayer[1].tileAdr & 0x7fff];
  int mode = kBg1Mode[bg2_prop & 7];
  for (int y = 0; y < kRoomPx; y++) {
    for (int x = 0; x < kRoomPx; x++) {
      int cell = (y >> 3) * 64 + (x >> 3);
      uint16 e2 = dung_bg2[cell], e1 = dung_bg1[cell];
      int floor = RoomTilePixel(chr, e2, x & 7, y & 7);
      int upper = mode == kBg1_Hidden ? 0 : RoomTilePixel(chr, e1, x & 7, y & 7);
      uint32 c = HdFx_Bgr15ToRgb(pal[floor]);
      if (upper) {
        uint32 u = HdFx_Bgr15ToRgb(pal[upper]);
        if (!floor || (mode == kBg1_Over && ((e1 & 0x2000) || !(e2 & 0x2000)))) {
          c = u;
        } else if (mode == kBg1_Half || mode == kBg1_Add) {
          int r = (c >> 16 & 0xff) + (u >> 16 & 0xff), g = (c >> 8 & 0xff) + (u >> 8 & 0xff), b = (c & 0xff) + (u & 0xff);
          c = mode == kBg1_Half ? Pack(r >> 1, g >> 1, b >> 1) : Pack(IntMin(r, 255), IntMin(g, 255), IntMin(b, 255));
        }
      }
      dst[y * kRoomPx + x] = c;
    }
  }
}

// ---------------------------------------------------------------------------
// Oggetti fermi della stanza di sotto (sprite che non si muovono da soli):
// statue spostabili, interruttori di cristallo e a pressione, respingenti.
// Lampade, torce, vasi, scrigni e statue decorative sono gia' caselle dello
// sfondo. I nemici no: fermi in una posa sembrerebbero strani.

static bool IsStillObject(uint8 type) {
  return type == 0x1c || type == 0x1e || type == 0x21 || type == 0x93;
}

static void DrawStillObject(int k) {
  switch (sprite_type[k]) {
  case 0x1c: MovableStatue_Draw(k); break;
  case 0x1e: SpriteDraw_SingleLarge(k); break;
  case 0x21: PushSwitch_Draw(k); break;
  case 0x93: Bumper_Draw(k); break;
  }
}

// Pezzi OAM scritti dal disegno di uno sprite, nell'immagine della stanza:
// cam = angolo della "telecamera" usata per il disegno, in coordinate della
// stanza. Dall'ultimo al primo: quelli prima stanno davanti (come la PPU)
static void PaintOam(uint32 *dst, const uint16 *pal, int cam_x, int cam_y) {
  Ppu *ppu = g_zenv.ppu;
  for (int i = 127; i >= 0; i--) {
    const OamEnt *o = &oam_buf[i];
    if (o->y == 0xf0)
      continue;
    uint8 ext = bytewise_extended_oam[i];
    int size = ext & 2 ? 16 : 8;
    int sx = o->x | (ext & 1) << 8;
    if (sx >= 256)
      sx -= 512;
    // il pezzo con y = n comincia sulla riga n + 1, come il fondale
    int x0 = cam_x + sx, y0 = cam_y + o->y + 1;
    int adr = (o->flags & 1) ? ppu->objTileAdr2 : ppu->objTileAdr1;
    int pbase = 0x80 + 16 * (o->flags >> 1 & 7);
    for (int r = 0; r < size; r++) {
      int y = y0 + r;
      if (y < 0 || y >= kRoomPx)
        continue;
      int rr = (o->flags & 0x80) ? size - 1 - r : r;
      for (int c = 0; c < size; c++) {
        int x = x0 + c;
        if (x < 0 || x >= kRoomPx)
          continue;
        int cc = (o->flags & 0x40) ? size - 1 - c : c;
        int tile = (((o->charnum >> 4) + (rr >> 3)) << 4) | (((o->charnum & 0xf) + (cc >> 3)) & 0xf);
        const uint16 *t = &ppu->vram[(adr + tile * 16 + (rr & 7)) & 0x7fff];
        int v = HdFx_Pixel4bpp(t[0], t[8], 7 - (cc & 7));
        if (v)
          dst[y * kRoomPx + x] = HdFx_Bgr15ToRgb(pal[pbase + v]);
      }
    }
  }
}

// Nella stanza appena caricata (dentro la copia di BuildImage): carica gli
// sprite come entrando, prepara e disegna solo gli oggetti fermi
static void DrawStillObjects(uint32 *dst, const uint16 *pal, int room) {
  static uint8 real_f0[128];
  memcpy(real_f0, g_oam_real_f0, sizeof(real_f0));  // fuori dalla RAM del gioco
  for (int k = 0; k < 16; k++)
    sprite_state[k] = 0;
  dungeon_room_index2 = room;
  Dungeon_LoadSprites();
  int base_x = (room & 15) * kRoomPx, base_y = (room >> 4) * kRoomPx;
  for (int k = 0; k < 16; k++) {
    if (sprite_state[k] != 8 || !IsStillObject(sprite_type[k]))
      continue;
    SpriteModule_Initialize(k);
    Sprite_Get16BitCoords(k);
    // telecamera attorno all'oggetto: le coordinate OAM restano piccole
    BG2HOFS_copy2 = cur_sprite_x - 128, BG2VOFS_copy2 = cur_sprite_y - 112;
    for (int i = 0; i < 128; i++)
      oam_buf[i].y = 0xf0;
    oam_cur_ptr = 0x800, oam_ext_cur_ptr = 0xa20;
    DrawStillObject(k);
    PaintOam(dst, pal, BG2HOFS_copy2 - base_x, BG2VOFS_copy2 - base_y);
  }
  memcpy(g_oam_real_f0, real_f0, sizeof(real_f0));
}

// Farther down: in the shade, with the colours of the room itself (they were
// also turned towards a cold grey: the floor did not look like the one Link
// lands on)
static void Darken(uint32 *img) {
  for (int i = 0; i < kRoomPx * kRoomPx; i++) {
    uint32 c = img[i];
    // about three quarters of the light (a bit lighter than the first two
    // thirds, asked by the user)
    img[i] = Pack((c >> 16 & 0xff) * 77 / 100, (c >> 8 & 0xff) * 77 / 100, (c & 0xff) * 77 / 100);
  }
}

static void BlurImage(uint32 *img, uint32 *tmp, int w, int h, int r);

static void BuildImage(uint32 *img, int dest) {
  Ppu *ppu = g_zenv.ppu;
  static uint16 pal[256];
  HdWorld_SaveRamVram();
  // palette 0 e 1 (HUD, usate anche da qualche casella) restano quelle di ora
  memcpy(pal, main_palette_buffer, sizeof(pal));

  // come entrando nella stanza (vedi anche ztest ZTEST_ROOMDUMP)
  dungeon_room_index = dest;
  int loaded = g_hd_loaded_room;  // la stanza vera resta quella caricata
  Dungeon_LoadRoom();
  g_hd_loaded_room = loaded;
  int bg2_prop = dung_hdr_bg2_properties;
  InitializeTilesets();
  // caselle animate (punte, ecc.: 0x1b0-0x1cf, VRAM 0x3b00): InitializeTilesets
  // ci mette la grafica fissa del tileset (quadrati arancioni) e il gioco le
  // copia a ogni giro dalla RAM (nmi.c). Qui il primo fotogramma, fermo
  DecompressAnimatedDungeonTiles(kDungAnimatedTiles[main_tile_theme_index]);
  memcpy(&ppu->vram[0x3b00], &g_ram[0xa680], 0x400);
  Overworld_GbaDungeonChars(ppu);  // as the room is drawn when Link is in it
  overworld_palette_aux_or_main = 0;
  Palette_Load_DungeonSet();
  memcpy(pal + 0x20, aux_palette_buffer + 0x20, (0x80 - 0x20) * sizeof(uint16));
  DrawLoadedRoom(img, pal, bg2_prop);
  // palette sprite 5 e 6 della stanza di sotto (le altre sono comuni)
  Palette_Load_Sp5L();
  Palette_Load_Sp6L();
  memcpy(pal + 0xd1, aux_palette_buffer + 0xd1, 7 * sizeof(uint16));
  memcpy(pal + 0xe1, aux_palette_buffer + 0xe1, 7 * sizeof(uint16));
  DrawStillObjects(img, pal, dest);

  HdWorld_RestoreRamVram();

  Darken(img);
  uint32 *tmp = malloc(kRoomPx * kRoomPx * sizeof(uint32));
  if (tmp) {
    BlurImage(img, tmp, kRoomPx, kRoomPx, kBelowBlur);
    BlurImage(img, tmp, kRoomPx, kRoomPx, kBelowBlur);
    free(tmp);
  }
}

// Stanza di sotto delle buche della stanza attuale, -1 se le buche non
// portano a un'altra stanza (o fanno solo danno). For the other rooms (not
// loaded, or still on screen while Link falls) from their header in the ROM
static int PitDestination(int room) {
  bool here = room == dungeon_room_index;
  int dest = here ? dung_hdr_travel_destinations[0] : GetRoomHeaderPtr(room)[9];
  if (dest == 0 || dest == (room & 0xff) ||
      (here ? Dungeon_IsPitThatHurtsPlayer() : Dungeon_PitsHurtPlayerIn(room)))
    return -1;
  return dest;
}

static bool RoomHasRoomBelow(int room) {
  int dest = GetRoomHeaderPtr(room)[9];
  return dest != 0 && dest != (room & 0xff) && !Dungeon_PitsHurtPlayerIn(room);
}

// Mappa delle buche della stanza attuale; falso se non ce ne sono. A gioco
// fermo dalla tabella degli attributi del gioco (esatta, anche con le buche
// che si aprono). Nei passaggi il gioco la ricostruisce un pezzo per
// fotogramma (Dungeon_LoadAttribute_Selectable) e per un po' contiene ancora
// la stanza di prima: allora la si ricava dalle caselle, come fa il gioco
// (Dungeon_LoadBasicAttribute_full), quando sono gia' della stanza nuova
static bool ReadPitMap(int room, uint8 *pit, bool *ok) {
  bool any = false, stable = submodule_index == 0;
  *ok = HdFx_LoadedRoom() == room;
  if (!*ok)
    return false;
  for (int i = 0; i < 64 * 64; i++) {
    if (stable)
      pit[i] = dung_bg2_attr_table[i] == kAttrPit || dung_bg1_attr_table[i] == kAttrPit;
    else
      pit[i] = attributes_for_tile[dung_bg2[i] & 0x3ff] == kAttrPit ||
               attributes_for_tile[dung_bg1[i] & 0x3ff] == kAttrPit;
    any |= pit[i];
  }
  return any;
}

static inline bool IsPitCell(const PitRoom *pr, int cx, int cy) {
  return cx >= 0 && cy >= 0 && cx < 64 && cy < 64 && pr->pit[cy * 64 + cx];
}

// Casella interna della buca: anche le 8 vicine sono buca (niente bordo)
static bool IsInnerPitCell(const PitRoom *pr, int cx, int cy) {
  for (int dy = -1; dy <= 1; dy++)
    for (int dx = -1; dx <= 1; dx++)
      if (!IsPitCell(pr, cx + dx, cy + dy))
        return false;
  return true;
}

// Cell of a floor tile that fell (Garnish03_FallingTile): all void, no rim. The
// path they leave is one floor tile wide and has no inner cells
static bool IsFallenTileCell(const PitRoom *pr, int cx, int cy) {
  if (!IsPitCell(pr, cx, cy))
    return false;
  const uint16 *fallen = SrcPtr(0x5aa);  // Dungeon_UpdateTileMapWithCommonTile, 4
  for (int i = 0; i < 4; i++)
    if (((dung_bg2[cy * 64 + cx] ^ fallen[i]) & 0x3ff) == 0)
      return true;
  return false;
}

// Cell that is all void: the colours of the void are read from these
static bool IsVoidCell(const PitRoom *pr, int cx, int cy) {
  return IsInnerPitCell(pr, cx, cy) || IsFallenTileCell(pr, cx, cy);
}

// Colore BGR555 quasi nero (al massimo 2 su 31 per canale)
static bool IsBlack15(uint16 c) {
  return (c & 31) <= 2 && (c >> 5 & 31) <= 2 && (c >> 10 & 31) <= 2;
}

// Colori del "vuoto" della stanza e buche in cui si vede la stanza di sotto.
// Solo le buche grandi, con almeno una casella interna (3x3 caselle, 24
// pixel) or at least 6 cells with a 2x2 block (a pit 2 cells wide, room 0x17
// of Ganon's Tower): i fori piccoli sono passaggi (es. gli angoli della
// stanza 0x77 di Hera, 2x2 su BG1) e restano come nell'originale; con l'ombra
// dei bordi diventavano quadrati neri. I colori vengono dalle caselle
// interne di tutta la stanza (non solo quelle sullo schermo: niente cambi
// quando una buca entra dal bordo). Se sono tutti neri il gioco disegna il
// buio (es. la Malapalude, stanza 0x97, anche se sotto c'e'
// una stanza): allora la stanza di sotto non si mostra (also when almost
// black: see the share of lit pixels below)
static void ComputeHoles(PitRoom *pr) {
  Ppu *ppu = g_zenv.ppu;
  memset(pr->hole, 0, sizeof(pr->hole));
  memset(pr->show, 0, sizeof(pr->show));
  memset(pr->plain, 0, sizeof(pr->plain));
  // buche come gruppi di caselle vicine (4 direzioni); grande = con una
  // casella interna
  static uint16 queue[64 * 64];
  static uint8 seen[64 * 64];
  memset(seen, 0, sizeof(seen));
  for (int start = 0; start < 64 * 64; start++) {
    if (!pr->pit[start] || seen[start])
      continue;
    int head = 0, tail = 0;
    bool big = false, square = false;
    queue[tail++] = start, seen[start] = 1;
    while (head < tail) {
      int i = queue[head++], cx = i & 63, cy = i >> 6;
      big |= IsVoidCell(pr, cx, cy);
      square |= IsPitCell(pr, cx + 1, cy) && IsPitCell(pr, cx, cy + 1) && IsPitCell(pr, cx + 1, cy + 1);
      static const int8 kD[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
      for (int d = 0; d < 4; d++) {
        int x = cx + kD[d][0], y = cy + kD[d][1];
        if (x < 0 || y < 0 || x >= 64 || y >= 64)
          continue;
        int j = y * 64 + x;
        if (pr->pit[j] && !seen[j])
          seen[j] = 1, queue[tail++] = j;
      }
    }
    if (big || (square && tail >= 6))
      for (int q = 0; q < tail; q++)
        pr->show[queue[q]] = 1;
    for (int q = 0; q < tail; q++)
      pr->plain[queue[q]] = big ? 1 : 2;
  }
  bool any = false;
  static uint32 count[2][128];  // pixels of each colour inside the pits
  memset(count, 0, sizeof(count));
  for (int n = 0; n < 2; n++) {
    const uint16 *map = n ? dung_bg2 : dung_bg1;
    uint16 chr = ppu->bgLayer[n].tileAdr;
    for (int cy = 0; cy < 64; cy++) {
      for (int cx = 0; cx < 64; cx++) {
        if (!IsVoidCell(pr, cx, cy))
          continue;
        uint16 e = map[cy * 64 + cx];
        const uint16 *t = &ppu->vram[(chr + (e & 0x3ff) * 16) & 0x7fff];
        for (int row = 0; row < 8; row++)
          for (int bit = 0; bit < 8; bit++) {
            int v = HdFx_Pixel4bpp(t[row], t[row + 8], bit);
            int c = v ? (e >> 10 & 7) * 16 + v : 0;
            pr->hole[n][c] = 1, count[n][c]++, any = true;
          }
      }
    }
  }
  // In a passage (falling in, a warp) the room fades in from black: the
  // colours are the target ones, already loaded by the game (aux), or the
  // holes looked black and the room below appeared only on landing
  const uint16 *pal = submodule_index == 0 ? main_palette_buffer : aux_palette_buffer;
  // The game tells the player there is a room below with the pit texture;
  // when it must not know (story: room 0x10 under Ganon's room, the dark
  // pits of room 0x89 in the Eastern Palace) the pits are drawn black, with
  // at most a few very dark edge pixels. Pixels as the PPU shows them (BG1
  // over BG2 over the backdrop): the room below is shown only if at least a
  // quarter of them are not black (textured pits: 35-80%, dark ones: < 16%)
  uint32 seen_px = 0, lit_px = 0;
  for (int cy = 0; cy < 64; cy++) {
    for (int cx = 0; cx < 64; cx++) {
      if (!IsVoidCell(pr, cx, cy))
        continue;
      uint16 e1 = dung_bg1[cy * 64 + cx], e2 = dung_bg2[cy * 64 + cx];
      const uint16 *t1 = &ppu->vram[(ppu->bgLayer[0].tileAdr + (e1 & 0x3ff) * 16) & 0x7fff];
      const uint16 *t2 = &ppu->vram[(ppu->bgLayer[1].tileAdr + (e2 & 0x3ff) * 16) & 0x7fff];
      for (int row = 0; row < 8; row++)
        for (int bit = 0; bit < 8; bit++) {
          int v1 = HdFx_Pixel4bpp(t1[row], t1[row + 8], bit);
          int v2 = HdFx_Pixel4bpp(t2[row], t2[row + 8], bit);
          int c = v1 ? (e1 >> 10 & 7) * 16 + v1 : v2 ? (e2 >> 10 & 7) * 16 + v2 : 0;
          seen_px++;
          lit_px += !IsBlack15(pal[c]);
        }
    }
  }
  bool black = lit_px * 4 < seen_px;
  // Misc bug fixes (as on GBA): nella Malapalude (0x0E) il GBA
  // disegna il pavimento anche nelle buche nere (stanze 0x97 ecc.): qui si
  // vede la stanza di sotto come nelle altre buche; senza la correzione restano nere
  if (black && cur_palace_index_x2 == 0x0e && (enhanced_features0 & kFeatures0_MiscBugFixes))
    black = false;
  // Pits drawn as lava (Turtle Rock, room 0x14): the game shows lava, not a
  // void, so the room below stays hidden like with black pits. Transparent
  // pixels (colour 0, often a whole layer) do not count
  uint32 lava = 0, total = 0;
  for (int n = 0; n < 2; n++)
    for (int c = 1; c < 128; c++) {
      uint16 p = pal[c];
      total += count[n][c];
      if (HdFx_IsLavaRgb((p & 31) << 3, (p >> 5 & 31) << 3, (p >> 10 & 31) << 3))
        lava += count[n][c];
    }
  if (lava * 2 > total)
    black = true;
  pr->black = !any || black;
  pr->holes_known = true;
}

static PitRoom *FindRoom(int room) {
  for (int i = 0; i < kEntries; i++)
    if (g_rooms[i].room == room)
      return &g_rooms[i];
  return NULL;
}

static void ForgetAll(void) {
  for (int i = 0; i < kEntries; i++)
    g_rooms[i].room = -1, g_rooms[i].dest = -1;
}

static void SkyViewBeforeRender(void);

// A room is on the screen (also Agahnim's room while Ganon leaves him, when
// the game already says outdoors: HdFx_DungeonRoomRuns)
static bool RoomIndoors(void) {
  return player_is_indoors || HdFx_DungeonRoomRuns();
}

static bool RoomSceneOn(void) {
  // labirinto (anche scorrimenti, scale e la dissolvenza della caduta) e
  // dialoghi; mai la mappa del mondo in Mode 7
  return RoomIndoors() && g_zenv.ppu->mode == 1 &&
         (HdFx_DungeonRoomRuns() || main_module_index == 14 ||
          // the room stays on screen until the screen changes: the closing
          // circle on the way out (15), boss victory, save and quit...
          HdFx_SceneModule() == 7);
}

static bool SceneOn(void) {
  return g_config.fx_pit && RoomSceneOn();
}

// Entry for a room: the one not used for longest
static PitRoom *NewRoom(int room) {
  PitRoom *pr = &g_rooms[0];
  for (int i = 1; i < kEntries; i++)
    if (g_rooms[i].last_use < pr->last_use)
      pr = &g_rooms[i];
  pr->room = room, pr->dest = -1, pr->holes_known = pr->black = false;
  return pr;
}

// The room below of an entry whose pits are known
static void SetRoomBelow(PitRoom *pr, int dest) {
  pr->dest = -1;
  if (dest < 0)
    return;
  if (!pr->img)
    pr->img = malloc(kRoomPx * kRoomPx * sizeof(uint32));
  if (pr->img) {
    BuildImage(pr->img, dest);
    pr->dest = dest;
  }
}

// The room being left in a scroll, when Link was not in it before: the rewind
// goes back into the scroll from the room after it. It is loaded aside, as the
// room below, only to know its pits
static void PrepareOldRoom(void) {
  int sq = HdTrans_OldRoomSquare();
  int room = sq | (dungeon_room_index & 0x100);
  if (sq < 0 || room == dungeon_room_index || FindRoom(room))
    return;
  int dest = PitDestination(room);
  if (dest < 0)
    return;
  PitRoom *pr = NewRoom(room);
  HdWorld_SaveRamVram();
  int loaded = g_hd_loaded_room;
  dungeon_room_index = room;
  Dungeon_LoadRoom();
  InitializeTilesets();
  Dungeon_LoadCustomTileAttr();
  overworld_palette_aux_or_main = 0;
  Palette_Load_DungeonSet();
  bool ok;
  if (ReadPitMap(room, pr->pit, &ok) && ok)
    ComputeHoles(pr);
  else
    dest = -1;
  g_hd_loaded_room = loaded;
  HdWorld_RestoreRamVram();
  SetRoomBelow(pr, pr->black ? -1 : dest);
}

void HdPit_BeforeRender(void) {
  if (!RoomIndoors()) {
    ForgetAll();
    return;
  }
  // anche durante i passaggi (caduta, scale, scorrimenti): la stanza nuova
  // e' pronta prima che si veda. Se la si legge a meta' (attributi o
  // intestazione non ancora aggiornati) si rifa' al fotogramma dopo; i pixel
  // della stanza vecchia usano la sua voce, che qui non si tocca
  // (RoomSceneOn() reduced: the room was checked above). With the option off
  // only the pits are needed (HdPit_MarkPlain)
  if (g_zenv.ppu->mode != 1 || !HdFx_DungeonRoomRuns())
    return;
  if (g_config.fx_pit)
    SkyViewBeforeRender();
  // New room not loaded yet (falling, stairs): the old one is still on screen,
  // ready since Link was in it. Not when the rewind comes back to it from the
  // room below: it is made here, or its pits were the game's until Link was
  // out of them
  int room = HdFx_LoadedRoom();
  if (room != dungeon_room_index && FindRoom(room))
    return;
  int dest = g_config.fx_pit ? PitDestination(room) : -1;
  PitRoom *pr = FindRoom(room);
  if (!pr)
    pr = NewRoom(room);
  pr->last_use = ++g_use;
  if (g_config.fx_pit)
    PrepareOldRoom();
  // le buche possono cambiare (pavimenti che crollano): mappa a ogni fotogramma
  bool ok, any = ReadPitMap(room, pr->pit, &ok);
  if (!ok)
    return;
  if (!any)
    dest = -1;
  // colori del vuoto a gioco fermo (nelle dissolvenze le palette cambiano)
  if (!any)
    memset(pr->plain, 0, sizeof(pr->plain));
  else if (submodule_index == 0 || !pr->holes_known || pr->black)
    ComputeHoles(pr);
  if (pr->black)
    dest = -1;  // buche nere: niente stanza di sotto (e niente immagine)
  if (dest != pr->dest)
    SetRoomBelow(pr, dest);
}

// ---------------------------------------------------------------------------
// Viste dalle stanze sopra il mondo (con "Stanza sotto le buche")
//
// Le due stanze di Agahnim sono terrazze in cima alle torri: dove il gioco
// disegna il vuoto (fuori dalla stanza e nelle finestre fra le colonne) si
// vede il mondo sotto, appena sfocato e piu' lento della telecamera (e'
// lontano). Il punto del mondo e' quello scelto dall'utente con due
// salvataggi: il Santuario per il primo scontro, la cima del Monte della
// Morte oscuro per il secondo. Il vuoto sono i pixel col colore 15 della
// palette 6 (casella piena 0x0C9) e col colore 7 della palette 7 (parte vuota
// delle caselle diagonali delle pareti): il contorno nero delle pareti e' un
// altro colore (1) e resta.
typedef struct SkyView {
  uint16 room;
  uint8 world;      // 0 = mondo chiaro, 0x40 = mondo oscuro
  int x0, y0, w, h; // pezzo di mondo che si puo' vedere
  int cx, cy;       // punto del mondo al centro della vista (stanza al centro)
  float zoom;       // il mondo rimpicciolito: zoom volte piu' piccolo (< 1: ingrandito)
  uint32 normal;    // colore del vuoto fuori dai lampi (0xRRGGBB)
} SkyView;
// Primo Agahnim: la striscia fra il Monte della Morte (finisce a y 1035) e il
// castello (fossato da y 1470): ne' l'uno ne' l'altro si devono vedere, quindi
// rimpicciolita di 1,75 in modo che 240 righe di schermo coprano 420 pixel di
// mondo. Secondo Agahnim: solo il terreno scuro sopra il ponte (dal terrazzo
// il ponte non si vedrebbe), la zona scelta dall'utente; quel terreno e' gia'
// la montagna vista da lontano, quindi e' ingrandito di 2 (zoom 0,5) per
// riempire lo schermo
static const SkyView kSkyViews[] = {
  { 0x20, 0x00, 1402, 1040, 1280, 420, 2042, 1250, 1.75f, 0x5858f8 },  // il Santuario
  { 0x0d, 0x40, 2740, 48, 235, 136, 2857, 116, 0.5f, 0x000000 },        // cima del Monte della Morte oscuro
};
static const float kViewParallax = 0.25f;  // quanto la vista segue la telecamera
enum { kViewBlur = 2 };                    // sfocatura (raggio in pixel)
enum { kVoidColorA = 6 * 16 + 15, kVoidColorB = 7 * 16 + 7 };
static int g_view_room = -1, g_view_cx, g_view_cy;  // centro scelto, nell'immagine
static int g_view_w, g_view_h;                      // misure dell'immagine
static uint32 g_view_normal;                        // colore normale del vuoto
static uint32 *g_view_img;

static void BlurImage(uint32 *img, uint32 *tmp, int w, int h, int r) {
  const int n = 2 * r + 1;
  for (int pass = 0; pass < 2; pass++) {
    const uint32 *src = pass ? tmp : img;
    uint32 *dst = pass ? img : tmp;
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        int sr = 0, sg = 0, sb = 0;
        for (int k = -r; k <= r; k++) {
          int qx = pass ? x : x + k, qy = pass ? y + k : y;
          qx = qx < 0 ? 0 : qx >= w ? w - 1 : qx;
          qy = qy < 0 ? 0 : qy >= h ? h - 1 : qy;
          uint32 c = src[qy * w + qx];
          sr += c >> 16 & 0xff, sg += c >> 8 & 0xff, sb += c & 0xff;
        }
        dst[y * w + x] = Pack(sr / n, sg / n, sb / n);
      }
  }
}

static const SkyView *FindSkyView(int room) {
  for (int i = 0; i < (int)(sizeof(kSkyViews) / sizeof(kSkyViews[0])); i++)
    if (kSkyViews[i].room == room)
      return &kSkyViews[i];
  return NULL;
}

// Prepara l'immagine entrando in una delle stanze (una volta): il pezzo di
// mondo disegnato e poi rimpicciolito (ogni pixel e' la media dei pixel di
// mondo che copre)
static void SkyViewBeforeRender(void) {
  int room = dungeon_room_index;
  const SkyView *v = FindSkyView(room);
  // nei passaggi solo a stanza nuova gia' caricata (come le buche)
  if (!v || room == g_view_room || HdFx_LoadedRoom() != room)
    return;
  int w = (int)(v->w / v->zoom), h = (int)(v->h / v->zoom);
  uint32 *img = malloc((size_t)w * h * sizeof(uint32));
  uint32 *tmp = malloc((size_t)w * h * sizeof(uint32));
  uint32 *big = malloc((size_t)v->w * v->h * sizeof(uint32));
  if (img && tmp && big && HdWorld_DrawWorldRect(v->world, v->x0, v->y0, v->w, v->h, big)) {
    for (int y = 0; y < h; y++) {
      int sy0 = (int)(y * v->zoom), sy1 = IntMax(sy0 + 1, IntMin(v->h, (int)((y + 1) * v->zoom)));
      for (int x = 0; x < w; x++) {
        int sx0 = (int)(x * v->zoom), sx1 = IntMax(sx0 + 1, IntMin(v->w, (int)((x + 1) * v->zoom)));
        int sr = 0, sg = 0, sb = 0, n = 0;
        for (int sy = sy0; sy < sy1; sy++)
          for (int sx = sx0; sx < sx1; sx++, n++) {
            uint32 c = big[sy * v->w + sx];
            sr += c >> 16 & 0xff, sg += c >> 8 & 0xff, sb += c & 0xff;
          }
        img[y * w + x] = Pack(sr / n, sg / n, sb / n);
      }
    }
    BlurImage(img, tmp, w, h, kViewBlur);
    free(g_view_img);
    g_view_img = img, img = NULL;
    g_view_room = room, g_view_w = w, g_view_h = h, g_view_normal = v->normal;
    g_view_cx = (int)((v->cx - v->x0) / v->zoom), g_view_cy = (int)((v->cy - v->y0) / v->zoom);
  }
  free(img);
  free(big);
  free(tmp);
}

static int BgColorAt(int n, int x, int y, int ext, int *wx, int *wy);
static inline int PitLayer(uint32 p);

static void SkyViewApply(uint8 *pixels, int pitch, int width, int height) {
  if (g_view_room < 0 || !SceneOn())
    return;
  Ppu *ppu = g_zenv.ppu;
  int bright = ScreenBright(ppu);
  if (!bright)
    return;
  int ext = ppu->extraLeftRight;
  // centro della vista nel mondo e spostamento lento rispetto al centro stanza
  int vx = BG2HOFS_copy + ppu->bgBiasX + width / 2 - ext, vy = BG2VOFS_copy + ppu->bgBiasY + 1 + height / 2;
  int rcx, rcy;
  HdFx_RoomOrigin(g_view_room, &rcx, &rcy);
  rcx += 256, rcy += 256;
  int ox = g_view_cx - width / 2 + (int)((vx - rcx) * kViewParallax);
  int oy = g_view_cy - height / 2 + (int)((vy - rcy) * kViewParallax);
  // la vista resta dentro l'immagine (in cima al mondo non c'e' niente sopra)
  // Lampi (e dissolvenze): il gioco cambia il colore del vuoto nella
  // palette, nella seconda stanza dal nero al rosso per qualche fotogramma.
  // The view moves towards the current void color by how far that color went
  // from its normal one towards white or black (mean of the channels that
  // changed): it flashes with the sky as the void did, and in the fade to
  // white after the first Agahnim it turns white (adding the difference
  // left the land yellow: the void's blue was already almost full)
  int target[2][3];
  float t[2];
  for (int i = 0; i < 2; i++) {
    uint32 cur = HdFx_Bgr15ToRgb(ppu->cgram[i ? kVoidColorB : kVoidColorA]);
    float sum = 0;
    int nch = 0;
    for (int ch = 0; ch < 3; ch++) {
      int a = cur >> (16 - 8 * ch) & 0xff, b = g_view_normal >> (16 - 8 * ch) & 0xff;
      target[i][ch] = a;
      if (a != b)
        sum += (float)(a - b) / ((a > b ? 255 : 0) - b), nch++;
    }
    t[i] = nch ? sum / nch : 0.0f;
  }
  ox = ox > g_view_w - width ? g_view_w - width : ox, ox = ox < 0 ? 0 : ox;
  oy = oy > g_view_h - height ? g_view_h - height : oy, oy = oy < 0 ? 0 : oy;
  for (int y = 0; y < height; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    for (int x = 0; x < width; x++) {
      int n = PitLayer(row[x]);
      if (n > 1)
        continue;
      int wx, wy;
      int c = BgColorAt(n, x, y, ext, &wx, &wy) & 0x7f;
      if (c != kVoidColorA && c != kVoidColorB)
        continue;
      if ((wy >> 9 & 15) * 16 + (wx >> 9 & 15) != g_view_room)
        continue;
      int ix = x + ox, iy = y + oy;
      ix = ix < 0 ? 0 : ix >= g_view_w ? g_view_w - 1 : ix;
      iy = iy < 0 ? 0 : iy >= g_view_h ? g_view_h - 1 : iy;
      uint32 s = g_view_img[iy * g_view_w + ix];
      int i = c == kVoidColorB;
      const int *d = target[i];
      float k = t[i];
      int r = (int)(s >> 16 & 0xff), g = (int)(s >> 8 & 0xff), b = (int)(s & 0xff);
      r += (int)((d[0] - r) * k), g += (int)((d[1] - g) * k), b += (int)((d[2] - b) * k);
      // strato 3 (fondale, come il cielo della montagna): lo shader Four
      // Swords non lo dipinge
      row[x] = 3u << 24 | Pack(r * bright / 15, g * bright / 15, b * bright / 15);
    }
  }
}

// Punto del mondo dello strato n sotto il pixel (x, y) dello schermo
static inline void WorldAt(int n, int x, int y, int ext, int *wx, int *wy) {
  Ppu *ppu = g_zenv.ppu;
  int hofs = n ? BG2HOFS_copy : BG1HOFS_copy, vofs = n ? BG2VOFS_copy : BG1VOFS_copy;
  // la riga 0 dello schermo e' la riga 1 del fondale (come HdWorld_Composite)
  *wx = (x - ext + hofs + ppu->bgBiasX) & 0xffff, *wy = (y + 1 + vofs + ppu->bgBiasY) & 0xffff;
}

// Punto del fondale (strato n) sotto il pixel (x, y) dello schermo, colore
// (palette*16 + indice, 0 se trasparente) come lo disegna la PPU
static int BgColorAt(int n, int x, int y, int ext, int *wx, int *wy) {
  WorldAt(n, x, y, ext, wx, wy);
  return HdFx_BgTilePixel(g_zenv.ppu, &g_zenv.ppu->bgLayer[n], *wx, *wy);
}

// Strato del pixel per le buche: l'interno delle buche e' spesso trasparente
// e la PPU mostra il colore di fondo (5): vale come pavimento (BG2), colore 0
static inline int PitLayer(uint32 p) {
  int n = p >> 24 & 0xf;
  return n == 5 ? 1 : n;
}

// Stanza del punto del mondo (512x512 pixel per stanza) con le sue buche
static PitRoom *PitsAt(int wx, int wy) {
  PitRoom *pr = FindRoom((wy >> 9) * 16 + (wx >> 9));
  return pr && pr->holes_known ? pr : NULL;
}

// The same, only if the room below is seen in them
static PitRoom *RoomAt(int wx, int wy) {
  PitRoom *pr = PitsAt(wx, wy);
  return pr && pr->dest >= 0 && !pr->black ? pr : NULL;
}

// Distanza in pixel (fino a lim) dal bordo della buca nella direzione (dx, dy)
static int EdgeDist(const PitRoom *pr, int lx, int ly, int dx, int dy, int lim) {
  int cx = lx >> 3, cy = ly >> 3;
  // pixel fino al bordo della casella in quella direzione
  int d = dx > 0 ? 7 - (lx & 7) : dx < 0 ? (lx & 7) : dy > 0 ? 7 - (ly & 7) : (ly & 7);
  while (d < lim) {
    cx += dx, cy += dy;
    if (!IsPitCell(pr, cx, cy))
      return d;
    d += 8;
  }
  return lim;
}

static inline float Clamp01(float v) {
  return v < 0 ? 0 : v > 1 ? 1 : v;
}

// World point the room below shrinks towards (screen centre, depth effect)
static void DepthCenter(const Ppu *ppu, int height, int *cxw, int *cyw) {
  *cxw = BG2HOFS_copy + ppu->bgBiasX + 128;
  *cyw = BG2VOFS_copy + ppu->bgBiasY + 1 + height / 2;
}

// Past its walls the room below is seen mirrored, as if another one was there
static inline int MirrorInRoom(int v) {
  v &= 2 * kRoomPx - 1;
  return v < kRoomPx ? v : 2 * kRoomPx - 1 - v;
}

// Pixel of the room below seen at world point (wx, wy), with the depth effect.
// Between its pixels the colours are mixed: smaller and slower than the
// screen's, they would flicker as the camera moves
static uint32 BelowPixel(const PitRoom *pr, int wx, int wy, int cxw, int cyw) {
  // in 1/256 of a pixel
  const int step = (int)(256 / kBelowScale);
  int fx = ((wx & 0x1ff) - (wx - cxw)) * 256 + (wx - cxw) * step;
  int fy = ((wy & 0x1ff) - (wy - cyw)) * 256 + (wy - cyw) * step;
  int x0 = MirrorInRoom(fx >> 8), x1 = MirrorInRoom((fx >> 8) + 1);
  int y0 = MirrorInRoom(fy >> 8) * kRoomPx, y1 = MirrorInRoom((fy >> 8) + 1) * kRoomPx;
  uint32 ax = fx & 0xff, ay = fy & 0xff;
  uint32 w00 = (256 - ax) * (256 - ay), w10 = ax * (256 - ay), w01 = (256 - ax) * ay, w11 = ax * ay;
  uint32 a = pr->img[y0 + x0], b = pr->img[y0 + x1], c = pr->img[y1 + x0], d = pr->img[y1 + x1];
  uint32 out = 0;
  for (int sh = 0; sh <= 16; sh += 8)
    out |= ((a >> sh & 0xff) * w00 + (b >> sh & 0xff) * w10 + (c >> sh & 0xff) * w01 + (d >> sh & 0xff) * w11) >> 16 << sh;
  return out;
}

// Misc bug fixes (as on GBA): nella Malapalude la casella vuota
// 0x1EC di BG1 (sotto le buche e sotto la grata del pavimento) lascia vedere
// il fondale nero: errore dello SNES. Il GBA ci mette uno strato con un
// intreccio 8x8 col colore 4/10 della palette (0x2545 nella Malapalude, uguale al
// GBA) che scorre a meta' velocita' della telecamera (misurato con mGBA: per
// 16-20 pixel di scorrimento l'intreccio si sposta della meta'), cosi' sembra
// seguire Link. The weave is the game's own: the void of the Moldorm room in
// Ganon's Tower (tile 1 of background sheet 13, colour 10 of palette 4 like
// cgram 0x4a here), read from the ROM's graphics, with each of its bars cut
// in two by one pixel so that it looks like the GBA's. Si guarda la casella di BG1 nella mappa in VRAM (giusto
// anche nei passaggi e nelle dissolvenze). Con "Stanza sotto le buche" al
// posto dell'intreccio si vede la stanza di sotto in tutto il vuoto (buchi
// della grata compresi, piu' scura); nelle buche la disegna poi HdPit_Apply
// con l'ombra dei bordi
enum { kMireFloorSheet = 13, kMireFloorTile = 1 };
// pixels (x, y) of the tile that cut the bars in two
static const uint8 kMireFloorCut[4][2] = { {0, 7}, {7, 0}, {3, 3}, {4, 4} };
static uint8 g_mire_floor[8];  // one bit per pixel, as the tile's rows
static bool g_mire_floor_ready;

static void BuildMireFloor(void) {
  if (g_mire_floor_ready)
    return;
  static uint8 sheet[0x1000];
  Decomp_bg(sheet, kMireFloorSheet);
  // 3bpp tile: planes 0-1 in 16 bytes, then plane 2 in 8 (any colour = weave)
  const uint8 *t = sheet + kMireFloorTile * 24;
  for (int y = 0; y < 8; y++)
    g_mire_floor[y] = t[y * 2] | t[y * 2 + 1] | t[16 + y];
  for (int i = 0; i < 4; i++)
    g_mire_floor[kMireFloorCut[i][1]] &= ~(0x80 >> kMireFloorCut[i][0]);
  g_mire_floor_ready = true;
}
enum { kMireVoidTile = 0x1ec };
static const float kMireBelowShade = 0.45f;
// Scia come lo schermo del GBA: l'intreccio si mescola con le sue ultime
// kMireTrail posizioni (una per fotogramma del gioco). Grata e intreccio hanno
// buchi di 8 pixel e scorrono a velocita' diverse: senza scia il vuoto passa
// da verde a nero ogni 2-3 fotogrammi (uguale al GBA, misurato: 17-50% di nero,
// ma li' lo schermo lo attenua). Da fermo e' identico al GBA
enum { kMireTrail = 4 };
static int g_mire_hx[kMireTrail], g_mire_hy[kMireTrail], g_mire_frame = -1;

static void GbaMireFloor(uint8 *pixels, int pitch, int width, int height) {
  Ppu *ppu = g_zenv.ppu;
  if (!(enhanced_features0 & kFeatures0_MiscBugFixes) || !player_is_indoors ||
      cur_palace_index_x2 != 0x0e || ppu->mode != 1 || ppu->forcedBlank ||
      (main_module_index != 7 && main_module_index != 14 && HdFx_SceneModule() != 7))
    return;
  int bright = ScreenBright(ppu);
  if (!bright)
    return;
  BuildMireFloor();
  uint32 c = HdFx_Bgr15ToRgb(ppu->cgram[0x4a]);
  int r = (c >> 16 & 0xff) * bright / 15, g = (c >> 8 & 0xff) * bright / 15, b = (c & 0xff) * bright / 15;
  int ext = ppu->extraLeftRight;
  const BgLayer *bg = &ppu->bgLayer[0];
  // strato a meta' velocita' della telecamera
  int half_x = (BG2HOFS_copy + ppu->bgBiasX) >> 1, half_y = (BG2VOFS_copy + ppu->bgBiasY) >> 1;
  // posizioni degli ultimi fotogrammi (all'inizio o dopo un salto: tutte uguali)
  // (turbo: several game frames for each draw, the places between are in line)
  int steps = g_mire_frame < 0 ? 0 : (uint8)(frame_counter - g_mire_frame);
  steps = steps > 128 ? 1 : steps;
  int jump = 16 * IntMax(steps, 1);
  if (g_mire_frame < 0 || abs(half_x - g_mire_hx[0]) > jump || abs(half_y - g_mire_hy[0]) > jump) {
    for (int i = 0; i < kMireTrail; i++)
      g_mire_hx[i] = half_x, g_mire_hy[i] = half_y;
  } else if (steps) {
    int old_x = g_mire_hx[0], old_y = g_mire_hy[0];
    for (int i = kMireTrail - 1; i >= 0; i--) {
      if (i >= steps)
        g_mire_hx[i] = g_mire_hx[i - steps], g_mire_hy[i] = g_mire_hy[i - steps];
      else
        g_mire_hx[i] = half_x + (old_x - half_x) * i / steps, g_mire_hy[i] = half_y + (old_y - half_y) * i / steps;
    }
  }
  g_mire_frame = frame_counter;
  // colore per 0..kMireTrail volte "verde" nelle posizioni della scia
  uint32 shade[kMireTrail + 1];
  for (int i = 0; i <= kMireTrail; i++)
    shade[i] = Pack(r * i / kMireTrail, g * i / kMireTrail, b * i / kMireTrail);
  // stanza di sotto: stessa profondita' di HdPit_Apply
  bool below = SceneOn();
  int cxw, cyw;
  DepthCenter(ppu, height, &cxw, &cyw);
  float k = kMireBelowShade * bright / 15.0f;
  int last_room = -1;
  bool last_below = false;
  for (int y = 0; y < height; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    for (int x = 0; x < width; x++) {
      if ((row[x] >> 24 & 0xf) != 5)
        continue;
      int wx, wy;
      WorldAt(0, x, y, ext, &wx, &wy);
      int px = wx & 0x3ff, py = wy & 0x3ff, tx = px >> 3 & 63, ty = py >> 3 & 63;
      uint16 adr = HdFx_VramMapAdr(bg, tx, ty);
      if ((ppu->vram[adr & 0x7fff] & 0x3ff) != kMireVoidTile)
        continue;
      // only where something is below: in a room whose pits lead to no
      // room the void stays black as in the game
      int room = (dungeon_room_index & 0x100) | ((wy >> 9) & 15) << 4 | ((wx >> 9) & 15);
      if (room != last_room)
        last_room = room, last_below = RoomHasRoomBelow(room);
      if (!last_below)
        continue;
      if (below) {
        int bx, by;
        WorldAt(1, x, y, ext, &bx, &by);
        PitRoom *pr = RoomAt(bx, by);
        if (pr) {
          uint32 s = BelowPixel(pr, bx, by, cxw, cyw);
          row[x] = (row[x] & 0xff000000) |
                   Pack((int)((s >> 16 & 0xff) * k), (int)((s >> 8 & 0xff) * k), (int)((s & 0xff) * k));
          continue;
        }
      }
      int n = 0;
      for (int i = 0; i < kMireTrail; i++) {
        int qx = x - ext + g_mire_hx[i], qy = y + 1 + g_mire_hy[i];
        n += g_mire_floor[qy & 7] >> (7 - (qx & 7)) & 1;
      }
      if (n)
        row[x] = (row[x] & 0xff000000) | shade[n];
    }
  }
}

void HdPit_Apply(uint8 *pixels, int pitch, int width, int height) {
  GbaMireFloor(pixels, pitch, width, height);
  SkyViewApply(pixels, pitch, width, height);
  if (!SceneOn() || (g_rooms[0].dest < 0 && g_rooms[1].dest < 0))
    return;
  Ppu *ppu = g_zenv.ppu;
  int ext = ppu->extraLeftRight;
  // dissolvenze e luminosita' dello schermo come i pixel veri
  int bright = ScreenBright(ppu);
  int cxw, cyw;
  DepthCenter(ppu, height, &cxw, &cyw);
  for (int y = 0; y < height; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    for (int x = 0; x < width; x++) {
      int n = PitLayer(row[x]);
      if (n > 1)
        continue;
      int wx, wy;
      WorldAt(n, x, y, ext, &wx, &wy);
      PitRoom *pr = RoomAt(wx, wy);
      int lx = wx & 0x1ff, ly = wy & 0x1ff;
      if (!pr || !pr->show[(ly >> 3) * 64 + (lx >> 3)])
        continue;
      // (wx, wy is already the layer point: no second WorldAt)
      if (!pr->hole[n][HdFx_BgTilePixel(ppu, &ppu->bgLayer[n], wx, wy) & 0x7f])
        continue;
      // profondita': il punto della stanza di sotto si avvicina al centro
      uint32 s = BelowPixel(pr, wx, wy, cxw, cyw);
      // ombra dei bordi: forte sotto il bordo in alto, leggera ai lati
      float top = Clamp01(EdgeDist(pr, lx, ly, 0, -1, 32) / kShadeTop);
      float side = Clamp01(EdgeDist(pr, lx, ly, -1, 0, 16) / kShadeSide) *
                   Clamp01(EdgeDist(pr, lx, ly, 1, 0, 16) / kShadeSide) *
                   Clamp01((EdgeDist(pr, lx, ly, 0, 1, 16) + 4) / kShadeSide);
      float k = (0.30f + 0.70f * top) * (0.60f + 0.40f * side) * bright / 15.0f;
      int r = (int)((s >> 16 & 0xff) * k), g = (int)((s >> 8 & 0xff) * k), b = (int)((s & 0xff) * k);
      row[x] = (row[x] & 0xff000000) | Pack(r, g, b);
    }
  }
}

enum { kAnimTiles = 16 };  // animated characters of a room: water or lava (the next 16: flames)

// The character (0-15) with a palette is drawn as lava: most of its pixels are
// lava in its three phases together (one alone can be dark), kept in RAM
static bool IsLavaTile(int tile, int pal) {
  static uint8 lava[kAnimTiles][8];  // 1 = no, 2 = yes, in this frame
  static uint32 frame = ~0u;
  if (frame != g_fx_frames)
    frame = g_fx_frames, memset(lava, 0, sizeof(lava));
  uint8 *known = &lava[tile][pal];
  if (*known)
    return *known == 2;
  int seen = 0, red = 0;
  for (int ph = 0; ph < 3; ph++) {
    const uint16 *t = (const uint16 *)&g_ram[0xa680 + ph * 0x400 + tile * 32];
    for (int i = 0; i < 64; i++) {
      int v = HdFx_Pixel4bpp(t[i >> 3], t[(i >> 3) + 8], i & 7);
      if (!v)
        continue;
      uint32 c = HdFx_Bgr15ToRgb(HdFx_RealBg(g_zenv.ppu->cgram, pal * 16 + v));
      seen++, red += HdFx_IsLavaRgb(c >> 16 & 0xff, c >> 8 & 0xff, c & 0xff);
    }
  }
  *known = red * 2 > seen ? 2 : 1;
  return *known == 2;
}

// The point (wx, wy) of layer n shows lava, also where Link cannot fall into it
// (the forge of the smithy)
static bool LavaAt(int n, int wx, int wy) {
  Ppu *ppu = g_zenv.ppu;
  const BgLayer *bg = &ppu->bgLayer[n];
  uint16 e = ppu->vram[HdFx_VramMapAdr(bg, wx >> 3 & 63, wy >> 3 & 63) & 0x7fff];
  int tile = (e & 0x3ff) - ((animated_tile_vram_addr - bg->tileAdr) >> 4);
  return tile >= 0 && tile < kAnimTiles && IsLavaTile(tile, e >> 10 & 7) && !HdFx_DungWarpAt(wx, wy);
}

// The Four Swords shader does not paint the inside of the pits, black, with the
// room below or with lava, nor any other lava: layer 3, as the sky
// (HdFx_MarkBackdrop). The rim drawn around them stays painted
void HdPit_MarkPlain(uint8 *pixels, int pitch, int width, int height) {
  if (!RoomSceneOn())
    return;
  Ppu *ppu = g_zenv.ppu;
  int ext = ppu->extraLeftRight;
  for (int y = 0; y < height; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    // room, kind and lava are the same for a whole 8x8 cell: looked up once
    // for each cell the row crosses, on each layer
    struct { bool known, lava; int col, plain; const PitRoom *pr; } cell[2] = { 0 };
    for (int x = 0; x < width; x++) {
      int n = PitLayer(row[x]);
      if (n > 1)
        continue;
      int wx, wy;
      WorldAt(n, x, y, ext, &wx, &wy);
      if (!cell[n].known || cell[n].col != wx >> 3) {
        const PitRoom *pr = PitsAt(wx, wy);
        cell[n].known = true, cell[n].col = wx >> 3, cell[n].pr = pr;
        cell[n].plain = pr ? pr->plain[((wy & 0x1ff) >> 3) * 64 + ((wx & 0x1ff) >> 3)] : 0;
        cell[n].lava = LavaAt(n, wx, wy);
      }
      int plain = cell[n].plain;
      if (plain == 2 || cell[n].lava ||
          (plain && cell[n].pr->hole[n][HdFx_BgTilePixel(ppu, &ppu->bgLayer[n], wx, wy) & 0x7f]))
        row[x] = (row[x] & 0xffffff) | 3u << 24;
    }
  }
}

// After loading a quick save: the rooms seen through the pits are read again
void HdPit_ResetAfterLoad(void) {
  for (int i = 0; i < kEntries; i++)
    g_rooms[i].room = -1;
}

// Rewind and quick saves (zelda_rtl.c HdAnim_IO): the trail in the Swamp Palace pit goes
// back with the game; the same calls save and load
void HdPit_RewindIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_mire_hx) F(g_mire_hy) F(g_mire_frame)
#undef F
}
