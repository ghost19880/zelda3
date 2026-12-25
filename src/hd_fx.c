// Effetti visivi aggiuntivi. Lavorano sull'immagine gia' disegnata dalla PPU
// (pixel 0xLLRRGGBB, dove LL e' il layer di provenienza: 2 = HUD, 4/6 = sprite)
// e non toccano la logica di gioco.
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "hd_fsending.h"
#include "hd_fx.h"
#include "hd_inv.h"
#include "tile_detect.h"
#include "hd_light.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "snes/ppu.h"
#include "hd_world.h"
#include "hd_cave.h"
#include "overworld.h"
#include "hd_burn.h"
#include "hd_water.h"
#include "hd_fspalace.h"
#include "tagalong.h"
#include "ancilla.h"
#include "sprite.h"
#include "sprite_main.h"
#include "assets.h"
#include "load_gfx.h"
#include "player_oam.h"
#include "player.h"
#include "hd_par.h"
#include "hd_zoom.h"

static bool FloorCovers(int x, int y);
static int SuperBombScale(uint8 fc);
static int SuperBombPulse(uint8 fc);
// The big bombs of the ending after the palace drawn this frame: OAM entry
// and the bomb sprite (-1: held by a Hinox, not lit)
static uint8 g_big_bomb_oam[4];
static int8 g_big_bomb_owner[4];
static int g_num_big_bombs;

const uint16 *Dungeon_GetObjectTiles(int subtype, int idx);

// ---------------------------------------------------------------------------
// Utilita'

static uint32 g_rng = 0x12345678;
static float Rand01() {
  g_rng = g_rng * 1664525 + 1013904223;
  return (g_rng >> 8) * (1.0f / 16777216.0f);
}

static inline bool IsHud(uint32 c) {
  return (c >> 24) == 2;
}

static inline bool IsSprite(uint32 c) {
  uint32 l = c >> 24;
  return l == 4 || l == 6;
}

// Somma un colore al pixel (luce additiva); l'HUD resta intatto
static inline void AddColor(uint32 *p, float r, float g, float b, float a) {
  if (!IsHud(*p))
    *p = HdFx_AddRgb(*p, r, g, b, a);
}

// Sposta il pixel verso un colore, tenendo il layer
static inline void MixPixel(uint32 *p, int r, int g, int b, float a) {
  *p = HdFx_MixRgb(*p, r, g, b, a);
}

// Segna il pixel come "sprite": lo shader four sword non lo dipinge (lo
// cancellerebbe, essendo largo un solo pixel) ma gli applica il colore
static inline void MarkSharp(uint32 *p) {
  if (!IsSprite(*p) && !IsHud(*p))
    *p = (*p & 0x00ffffff) | 4u << 24;
}

// Ending scenes without the HUD, shown as a place of the game (0 = none).
// Effects, wide screen and shader follow that scene; the HUD does not (it
// uses HdFx_SceneModule), the continuous world only outdoors (hd_world.c)
// - Triforce room (module 25): a special area (11), shown from step 5 on
//   (steps 2-4 load it with the screen off);
// - ending (26): steps 0-31 show the places of the world, outdoors or in a
//   room (2-3 Sanctuary, 20-21 fairy fountain, 22-23 smithy); after the
//   Palace of the Four Swords also steps 0x28-0x4B (hd_fsending.c), the
//   boss rooms from 0x3A.
int HdFx_EndingScene(void) {
  int sub = submodule_index;
  if (main_module_index == 25)
    return subsubmodule_index >= 5 ? 11 : 0;
  if (main_module_index != 26 || !Credits_StepIsScene(sub))
    return 0;
  return Credits_SceneIndoors(sub) ? 7 : 9;
}

// Agahnim beaten (module 21), steps 1-4: the mirror waves the screen and
// whitens it. The PPU does it as in the original (the wide bands wave with
// the rest); the HD additions start after the wave, when the text comes
static bool InAgahnimWave(void) {
  return main_module_index == 21 && submodule_index < 5;
}

// The same wave once the Pyramid is drawn (AnimateMirrorWarp, step 7 on):
// the rest of the wave and its dewaving show the outdoor area
static bool AgahnimWaveOutdoors(void) {
  return InAgahnimWave() && submodule_index >= 2 && overworld_map_state >= 8 && !player_is_indoors;
}

// Si vede il gioco: dentro (7), fuori (9) o in un'area speciale (11: Dominio
// di Zora, Piedistallo...), anche sotto inventario e dialoghi, nelle ricariche
// e mentre il cerchio si apre o si chiude (HdFx_SceneModule), altrimenti gli
// effetti comparivano dopo la schermata o sparivano prima dell'uscita.
// Prima acqua, luci ed effetti avevano ognuno il suo controllo, un po' diverso
bool HdFx_InGameplay(int *mod_out) {
  int mod = HdFx_SceneModule();
  if (HdFx_EndingScene())
    mod = HdFx_EndingScene();
  *mod_out = mod;
  if (InAgahnimWave())
    return false;
  // ending (26), even steps: the next place is being loaded with the screen
  // black, and its tile map still holds the previous place (a room's tiles
  // read as outdoor map16 numbers went past the end of the map8 table)
  if (main_module_index == 26 && Credits_StepIsScene(submodule_index) && !(submodule_index & 1))
    return false;
  return mod == 7 || mod == 9 || mod == 11;
}

// The scene module mod is outdoors: an area of the world (9) or a special
// outdoor area (11: Zora's waterfall, the Master Sword's wood...)
bool HdFx_OutdoorScene(int mod) {
  return mod == 9 || mod == 11;
}

// Outdoors without the continuous world the view stops at the area's edge,
// yet the screen starts at PPU line 1: with the view at its lowest the last
// line shows the first row past the area, which the game never loads (a
// stray green line, also under the water south of Zora's waterfall). That
// line shows the area's last row again. Called by the PPU line loop
// (zelda_rtl.c) before each line and after it (before = false) to restore
void HdFx_AreaEdgeLine(int line, bool before) {
  static uint16 saved[2];
  static bool shifted;
  Ppu *ppu = g_zenv.ppu;
  if (!before) {
    if (shifted)
      ppu->bgLayer[0].vScroll = saved[0], ppu->bgLayer[1].vScroll = saved[1], shifted = false;
    return;
  }
  if (line < 224 || ppu->mode == 7 || HdWorld_Active() ||
      ppu->bgLayer[1].vScroll + ppu->bgBiasY + line != ow_scroll_vars0.yend + 224)
    return;
  int mod = HdFx_SceneModule();
  if (mod == 14)
    mod = saved_module_for_menu;
  // (not while the game scrolls or changes area, phases != 0 of 9 and 11;
  // the still scenes of other modules, iris, death, save and quit, falling
  // into a hole, have phases != 0 too and kept the stray line before)
  if (!HdFx_OutdoorScene(mod) ||
      ((main_module_index == 9 || main_module_index == 11) && submodule_index != 0))
    return;
  saved[0] = ppu->bgLayer[0].vScroll, saved[1] = ppu->bgLayer[1].vScroll;
  ppu->bgLayer[0].vScroll = (saved[0] - 1) & 0x3ff;
  ppu->bgLayer[1].vScroll = (saved[1] - 1) & 0x3ff;
  shifted = true;
}

// Avanza le animazioni una volta per frame di gioco (non per ogni disegno)
static uint8 g_last_frame;
static uint8 g_step_frame;  // game frame of the step being taken (HdFx_AfterLight)
int HdFx_GameSteps(uint8 *last) {
  int n = (uint8)(frame_counter - *last);
  *last = frame_counter;
  return n > 128 ? 1 : n;
}

// ---------------------------------------------------------------------------
// Riconoscimento della lava sullo schermo (celle di 8x8 pixel)

enum { kCellNone, kCellLava };
enum { kMaxCellsX = 64, kMaxCellsY = 32 };
static uint8 g_cells[kMaxCellsY][kMaxCellsX];
static int g_cells_w, g_cells_h;
static bool g_any_lava;

// Parola della mappa dei tile di un layer nel punto (x, y) dello schermo (x
// relativo alla parte centrale da 256 pixel), come la legge la PPU
static uint16 BgTileAt(Ppu *ppu, int layer, int x, int y, int bias_x, int bias_y) {
  BgLayer *bg = &ppu->bgLayer[layer];
  // (screen row 0 is background row 1, as in HdWorld_Composite)
  uint32 yy = y + bg->vScroll + bias_y + 1, xx = x + bg->hScroll + bias_x;
  return ppu->vram[HdFx_VramMapAdr(bg, (xx >> 3) & 63, (yy >> 3) & 63) & 0x7fff];
}

// Il fondale all'aperto e' largo 64x64 caselle (512 px) e il gioco ci scrive
// ogni punto del mondo a (x & 511, y & 511): nello scorrimento fra due aree
// la parte vecchia resta li' finche' si vede, mentre la mappa del gioco e'
// gia' della nuova (prima il prato accanto al lago diventava acqua)
int HdFx_OwShownEntry(int wx, int wy) {
  if (wx < 0 || wy < 0 || overworld_screen_index >= 0x80 || HdWorld_Active() ||
      HdWorld_InsideCurrentArea(wx, wy))
    return -1;
  const BgLayer *bg = &g_zenv.ppu->bgLayer[1];
  int tx = wx >> 3 & 63, ty = wy >> 3 & 63;
  uint16 adr = HdFx_VramMapAdr(bg, tx, ty);
  return g_zenv.ppu->vram[adr & 0x7fff];
}

static void ClassifyCells(const uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y) {
  Ppu *ppu = g_zenv.ppu;
  int ext = (width - 256) / 2;
  g_cells_w = IntMin((width + 7) / 8, kMaxCellsX);
  g_cells_h = IntMin((height + 7) / 8, kMaxCellsY);
  g_any_lava = false;
  memset(g_cells, 0, sizeof(g_cells));
  // Lava is only indoors: outdoors the animated tiles are water, shore
  // ripples and flowers, and the brown stumps in the Dark World swamp
  // (846339) passed HdFx_IsLavaRgb, so the heat haze bent the water edge
  // around them and the HD water turned it into a moving light strip
  if (ppu->mode != 1 || !animated_tile_vram_addr || !player_is_indoors)
    return;
  for (int layer = 0; layer < 2; layer++) {
    // Tile animati del fondale: 32 caratteri caricati all'indirizzo
    // animated_tile_vram_addr (acqua, lava, fiamme a seconda del luogo)
    int first = (animated_tile_vram_addr - ppu->bgLayer[layer].tileAdr) >> 4;
    if (first < 0 || first > 0x3ff)
      continue;
    for (int cy = 0; cy < g_cells_h; cy++) {
      for (int cx = 0; cx < g_cells_w; cx++) {
        int sx = cx * 8 + 4, sy = cy * 8 + 4;
        if (sx >= width || sy >= height)
          continue;
        int ch = BgTileAt(ppu, layer, sx - ext, sy, bias_x, bias_y) & 0x3ff;
        if (ch < first || ch >= first + 32)
          continue;
        uint32 c = ((const uint32 *)(pixels + sy * pitch))[sx];
        if (HdFx_IsHudOrSprite(c))
          continue;
        if (HdFx_DungWarpAt(sx - ext + BG2HOFS_copy2 + bias_x, sy + 1 + BG2VOFS_copy2 + bias_y))
          continue;
        if (HdFx_IsLavaRgb((c >> 16) & 0xff, (c >> 8) & 0xff, c & 0xff))
          g_cells[cy][cx] = kCellLava, g_any_lava = true;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// 7. Calore sopra la lava: l'aria tremola appena, con un'onda ancorata al mondo
// (non scivola quando la telecamera si sposta) e spostamenti sotto il pixel

uint32 g_fx_frames;  // contatore dei frame di gioco che non si azzera (frame_counter e' a 8 bit)

// (k 0-1: il risultato sta fra i due colori)
static inline uint32 MixColor(uint32 a, uint32 b, float k) {
  return HdFx_MixRgb(a, (b >> 16) & 0xff, (b >> 8) & 0xff, b & 0xff, k);
}

static void ApplyHeatHaze(uint8 *pixels, int pitch, int width, int height, int cam_y) {
  // intensita' per cella: piena sulla lava, sfuma nelle due file sopra
  static float mask[kMaxCellsY][kMaxCellsX];
  memset(mask, 0, sizeof(mask));
  static const float kFade[3] = { 1.0f, 0.55f, 0.25f };
  for (int cy = 0; cy < g_cells_h; cy++)
    for (int cx = 0; cx < g_cells_w; cx++)
      if (g_cells[cy][cx] == kCellLava)
        for (int k = 0; k <= 2 && cy - k >= 0; k++)
          if (mask[cy - k][cx] < kFade[k])
            mask[cy - k][cx] = kFade[k];
  static uint32 tmp[kPpuXPixels + 8];
  float t = g_fx_frames * 0.06f;
  for (int y = 0; y < height; y++) {
    // riga dell'intensita' interpolata fra i centri delle celle
    float fy = (y - 3.5f) / 8.0f;
    int cy0 = (int)floorf(fy), cy1 = cy0 + 1;
    float ky = fy - cy0;
    if (cy0 >= g_cells_h)
      break;
    float wave = sinf((y + cam_y) * 0.30f + t) * 0.8f + sinf((y + cam_y) * 0.11f - t * 0.7f) * 0.35f;
    uint32 *row = (uint32 *)(pixels + y * pitch);
    memcpy(tmp, row, width * 4);
    for (int x = 0; x < width; x++) {
      float fx = (x - 3.5f) / 8.0f;
      int cx0 = (int)floorf(fx), cx1 = cx0 + 1;
      float kx = fx - cx0;
      float m00 = (cy0 >= 0 && cx0 >= 0) ? mask[cy0][cx0] : 0;
      float m01 = (cy0 >= 0 && cx1 < g_cells_w) ? mask[cy0][cx1] : 0;
      float m10 = (cy1 < g_cells_h && cx0 >= 0) ? mask[cy1][cx0] : 0;
      float m11 = (cy1 < g_cells_h && cx1 < g_cells_w) ? mask[cy1][cx1] : 0;
      float m = (m00 * (1 - kx) + m01 * kx) * (1 - ky) + (m10 * (1 - kx) + m11 * kx) * ky;
      if (m < 0.02f || HdFx_IsHudOrSprite(tmp[x]))
        continue;  // Link e i nemici non si deformano
      // spostamento fino a poco piu' di un pixel, fra due pixel vicini
      float shift = wave * m;
      int s0 = (int)floorf(shift);
      float k = shift - s0;
      int xa = x + s0, xb = xa + 1;
      if (xa < 0 || xb >= width || HdFx_IsHudOrSprite(tmp[xa]) || HdFx_IsHudOrSprite(tmp[xb]))
        continue;
      row[x] = MixColor(tmp[xa], tmp[xb], k);
    }
  }
}

// ---------------------------------------------------------------------------
// Boomerang trail as in Four Swords Adventures (FsaItems): the boomerang
// leaves copies of itself, frozen in the pose of that moment and fixed in the
// world, that fade out evenly. Values from the FSA code (main.dol, afterimage
// type 17 used by the boomerang): a copy every 4 frames, each one lasting 20
// frames, the sprite colours brightened by 127 per channel, alpha 191/255
// fading linearly to 0; copies are made while it hovers as well. The FSA
// boomerang flies 6 pixels a frame (9 the upgraded one), ours 2 (3 the magic
// one): exactly 3 times slower, so every time is 3 times longer (a copy every
// 12 frames, 60 frames of life) and the copies are as far apart and the trail
// as long as in FSA (24 / 36 pixels apart, 120 / 180 pixels of trail).
enum { kBoomGhosts = 10, kBoomGhostPeriod = 4 * 3, kBoomGhostLife = 20 * 3, kBoomGhostFirst = 4 };

typedef struct BoomGhost {
  int16 x, y;           // world position of the top left corner
  uint8 age;
  bool on;
  bool low;             // thrown on the lower floor: hidden where the floor covers
  uint16 col[16 * 16];  // 0 = transparent, else 0x8000 | BGR555 of the sprite pixel
} BoomGhost;

static BoomGhost g_boom_ghost[kBoomGhosts];
static uint8 g_boom_ghost_frame, g_boom_ghost_seen;
static int g_boom_ghost_timer, g_boom_ghost_count;

// Called every frame while the boomerang flies: the number of the copy due in
// this frame within the throw (0 = the first one), or -1 when none is due
int HdFx_BoomerangGhostDue(void) {
  // a new throw (not seen in the last frames): the first copy comes after
  // kBoomGhostFirst frames, just off Link's hand
  if ((uint8)(frame_counter - g_boom_ghost_seen) > 2)
    g_boom_ghost_timer = kBoomGhostPeriod - kBoomGhostFirst, g_boom_ghost_count = 0;
  g_boom_ghost_seen = frame_counter;
  if (++g_boom_ghost_timer < kBoomGhostPeriod)
    return -1;
  g_boom_ghost_timer = 0;
  return g_boom_ghost_count++;
}

void HdFx_BoomerangGhost(int wx, int wy, int tile, uint8 flags) {
  BoomGhost *g = &g_boom_ghost[0];
  for (int i = 0; i < kBoomGhosts; i++) {
    BoomGhost *t = &g_boom_ghost[i];
    if (!t->on) {
      g = t;
      break;
    }
    if (t->age > g->age)
      g = t;
  }
  // the 16x16 sprite read from the VRAM as the PPU draws it (flips included)
  const Ppu *ppu = g_zenv.ppu;
  int adr = (flags & 1) ? ppu->objTileAdr2 : ppu->objTileAdr1;
  int pal = 0x80 + 16 * (flags >> 1 & 7);
  bool any = false;
  for (int r = 0; r < 16; r++) {
    int sr = (flags & 0x80) ? 15 - r : r;
    for (int c = 0; c < 16; c++) {
      int sc = (flags & 0x40) ? 15 - c : c;
      int used = ((((tile & 0xff) >> 4) + (sr >> 3)) << 4) | (((tile & 0xf) + (sc >> 3)) & 0xf);
      const uint16 *a = &ppu->vram[(adr + used * 16 + (sr & 7)) & 0x7fff];
      int v = HdFx_Pixel4bpp(a[0], a[8], 7 - (sc & 7));
      uint16 col = 0;
      if (v) {
        col = 0x8000 | ppu->cgram[pal + v];
        any = true;
      }
      g->col[r * 16 + c] = col;
    }
  }
  g->x = (int16)wx, g->y = (int16)wy;
  g->age = 0;
  g->on = any;
  g->low = HdFx_UnderFloor(link_is_on_lower_level);  // Link's boomerang, on his floor
}

static void DrawBoomerangGhosts(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y) {
  // the copies age with the game frames (not while the game is paused)
  int steps = HdFx_GameSteps(&g_boom_ghost_frame);
  int order[kBoomGhosts], n = 0;
  for (int i = 0; i < kBoomGhosts; i++) {
    BoomGhost *g = &g_boom_ghost[i];
    if (g->on && steps) {
      if (g->age + steps >= kBoomGhostLife)
        g->on = false;
      else
        g->age += steps;
    }
    if (!g->on)
      continue;
    // youngest first: the copies become sprite pixels, so where two overlap
    // the newer one stays in front
    int j = n++;
    for (; j > 0 && g_boom_ghost[order[j - 1]].age > g->age; j--)
      order[j] = order[j - 1];
    order[j] = i;
  }
  int ext = (width - 256) / 2;
  int cam_x = BG2HOFS_copy2 + bias_x, cam_y = BG2VOFS_copy2 + bias_y;
  for (int o = 0; o < n; o++) {
    BoomGhost *g = &g_boom_ghost[order[o]];
    // alpha 191/255 when new (FSA), fading out evenly
    float a = (191.0f / 255.0f) * (kBoomGhostLife - g->age) / kBoomGhostLife;
    int sx = g->x - cam_x + ext, sy = g->y - cam_y;
    for (int r = 0; r < 16; r++) {
      int y = sy + r;
      if (y < 0 || y >= height)
        continue;
      uint32 *row = (uint32 *)(pixels + y * pitch);
      for (int c = 0; c < 16; c++) {
        int x = sx + c;
        uint16 col = g->col[r * 16 + c];
        if (!col || x < 0 || x >= width || HdFx_IsHudOrSprite(row[x]) || (g->low && FloorCovers(x, y)))
          continue;
        // the sprite colour plus 127 per channel (FSA), drawn after the lights
        // and marked as a sprite (layer 4): neither the light nor the Four
        // Swords shader changes it
        int cr = IntMin((col & 31) * 255 / 31 + 127, 255);
        int cg = IntMin((col >> 5 & 31) * 255 / 31 + 127, 255);
        int cb = IntMin((col >> 10 & 31) * 255 / 31 + 127, 255);
        row[x] = (HdFx_MixRgb(row[x], cr, cg, cb, a) & 0xffffff) | 4u << 24;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Hammer blow as in Four Swords Adventures (FsaItems). Measured in Dolphin on
// FSA's plain hammer blow, frame by frame against the frame before the hit (a
// sprite pixel of FSA is one of ours, FSA runs at 50 Hz: times * 1.2):
// - the ground near the hit drops 6.5 pixels at once (all of it up to 25
//   pixels away, less and less up to 85), comes back to 3.5 in 5 frames and
//   then snaps back, Link and the enemies on it as well: the screen far away
//   does not move;
// - a light opens out from the hit, measured as the mean brightness at each
//   distance against the frame before the blow (zt-lavoro/fuoco/radial.js):
//   first a disc about 17 pixels wide, brighter towards its edge (+60 of 255
//   there, alpha about 0.32) for 5 frames; then it turns into a thin ring,
//   clear inside, going out evenly at 3.1 pixels a frame from 22 pixels to 50
//   (frame 13), about +30 bright (alpha 0.18) and 6 pixels thick at first,
//   fainter and thinner as it goes (2 pixels and alpha 0.05 in its last
//   frame), gone at frame 14: a soft white rim at its reach before it goes;
// - a pale cloud about 10 pixels wide stays on the hit for 15 frames and then
//   fades out in about 20.
// Our own drawing of those numbers: nothing from FSA.
enum {
  kHammerWaves = 4,
  kHammerJoltLife = 6, kHammerJoltReach = 85,    // ground drop
  kHammerPuffHold = 18, kHammerPuffLife = 42,    // cloud on the hit
  kHammerWaveBox = 2 * (kHammerJoltReach + 10),
};
static const float kHammerDiscLife = 4.8f, kHammerDiscRadius = 17, kHammerDiscAlpha = 0.32f;
static const float kHammerRingStart = 22, kHammerRingSpeed = 3.1f, kHammerRingEnd = 14.4f;

// The ring of the plain blow at t frames: radius, alpha, thickness (full
// width at half height); false while there is none
static bool PlainRing(float t, float *r, float *a, float *w) {
  if (t < kHammerDiscLife || t >= kHammerRingEnd)
    return false;
  *r = kHammerRingStart + kHammerRingSpeed * (t - kHammerDiscLife);
  *a = t < 9.6f ? 0.18f : t < 13.2f ? 0.18f - 0.13f * (t - 9.6f) / 3.6f :
       0.05f * (kHammerRingEnd - t) / (kHammerRingEnd - 13.2f);
  float wd = 6 - 0.55f * (t - 6);
  *w = wd < 6 ? (wd > 2 ? wd : 2) : 6;
  return true;
}

// The charged blow (Link_HammerBlowCharged), measured the same way on FSA's
// charged blow (Dolphin video, 50 frames a second: times * 1.2):
// - the whole screen but the HUD jolts up and down, only up and down, about 2
//   pixels, the other way every 2 frames, less and less, still in 24 frames;
// - near the hit the ground drops 12 pixels (all of it up to 25 pixels away,
//   nothing at 60) and stays down 22 frames, then snaps back;
// - a ripple goes out across the whole screen and the ground itself rises
//   with it (everything on the ground it crosses bends: cliffs, shores; not
//   Link nor the enemies, they only follow the jolt), its crest at
//   47 + 2.63 t pixels. The ground: a swell about 50 pixels behind the crest,
//   up 6.8 pixels at 63 pixels from the hit and 3.5 at 112 (7 * 63 / d), with
//   a small dip (a quarter of it) ahead of it (ChargedSwell). Its light: from
//   outside in a bright crest about 8 pixels wide, a dark trough 33 pixels
//   wide, darker inwards, a sharp step to a bright band 25 pixels wide, then
//   nothing. Its light is partly the same all round and partly from one side:
//   lit as from the top left, so towards the bottom right the trough is
//   darkest and the band brightest and towards the top left the other way
//   round, along the other diagonal only the part all round
//   (ChargedRipple: brightness against the frame before, of 255);
// - a thin bright ring, fast (7.9 pixels a frame), from about 68 pixels at
//   frame 5 to 131 at frame 13, then gone;
// - a big white flash on the hit for 2-3 frames and the cloud twice as big.
enum {
  kChargedShakeLife = 24,
  kChargedDropLife = 22, kChargedDropFull = 25, kChargedDropReach = 60,
  kChargedFlashLife = 3,
  kChargedRingFade = 60, kChargedLife = 90,
};
static const float kChargedDrop = 12;
static const float kChargedCrestStart = 47, kChargedCrestSpeed = 2.63f, kChargedSwell = 6.8f;
static const float kChargedFastStart = 5, kChargedFastEnd = 14, kChargedFastSpeed = 7.9f, kChargedFastFrom = 68;

// The ripple of light of the charged blow at s pixels from its crest
// (negative inside): brightness change (of 255) the same all round (*iso) and
// lit from the top left (*dir, times the cosine towards the bottom right).
// The edges are soft as in FSA: the dark one inside goes from about 0 to -50
// in 5-6 pixels, the crest fades out in 7, smooth steps between the points
static void ChargedRipple(float s, float *iso, float *dir) {
  static const float kS[] = { -80, -70, -51, -45, -40, -11, -6, 2, 9 };
  static const float kIso[] = { 0, 0, 0, -13, -16, -5, 11, 11, 0 };
  static const float kDir[] = { 0, 30, 12, -42, -50, -15, 20, 20, 0 };
  *iso = *dir = 0;
  if (s <= kS[0] || s >= kS[8])
    return;
  int i = 0;
  while (s > kS[i + 1])
    i++;
  float f = (s - kS[i]) / (kS[i + 1] - kS[i]);
  f = f * f * (3 - 2 * f);
  *iso = kIso[i] + (kIso[i + 1] - kIso[i]) * f;
  *dir = kDir[i] + (kDir[i + 1] - kDir[i]) * f;
}

// Height of the ground in the ripple of the charged blow at s pixels from its
// crest, 1 at the top of the swell (where the light of ChargedRipple turns
// from the lit slope to the dark one), smooth steps between the points
static float ChargedSwell(float s) {
  static const float kS[] = { -85, -70, -51, -40, -25, -11, 2, 9 };
  static const float kH[] = { 0, 0.35f, 1, 0.85f, 0.2f, -0.25f, -0.1f, 0 };
  if (s <= kS[0] || s >= kS[7])
    return 0;
  int i = 0;
  while (s > kS[i + 1])
    i++;
  float f = (s - kS[i]) / (kS[i + 1] - kS[i]);
  f = f * f * (3 - 2 * f);
  return kH[i] + (kH[i + 1] - kH[i]) * f;
}

// Adds v of 255 to the brightness of c (towards white or black)
static uint32 AddBrightness(uint32 c, float v) {
  float l = 0.299f * ((c >> 16) & 0xff) + 0.587f * ((c >> 8) & 0xff) + 0.114f * (c & 0xff);
  if (v > 0)
    return l < 254 ? HdFx_MixRgb(c, 255, 255, 255, HdFx_Clamp01(v / (255 - l))) : c;
  return l > 1 ? HdFx_MixRgb(c, 0, 0, 0, HdFx_Clamp01(-v / l)) : c;
}

typedef struct HammerWave {
  int16 x, y;  // world position of the hit
  uint8 age;
  bool on;
  bool charged;
  bool low;  // on the lower floor: no cloud where the floor covers (the wave stays)
} HammerWave;

static HammerWave g_hammer_wave[kHammerWaves];
static uint8 g_hammer_wave_frame;

// Bombs going off, Link's (ancilla 7) and the enemies' (sprite 0x4a): the
// blows of the hammer leave their explosion as the game draws it, not moved
// nor lit. Boxes on the screen around the explosion (its pieces reach 12
// pixels out on every side of its 16x16 middle for the enemies' bombs, 17 for
// Link's: AncillaDraw_Explosion)
enum { kMaxBlasts = 16, kBlastMargin = 18 };
typedef struct BlastBox { int x0, y0, x1, y1; } BlastBox;
static BlastBox g_blast[kMaxBlasts];
static int g_blast_n;

static void AddBlast(int sx, int sy) {
  if (g_blast_n < kMaxBlasts)
    g_blast[g_blast_n++] = (BlastBox){ sx - kBlastMargin, sy - kBlastMargin, sx + 16 + kBlastMargin, sy + 16 + kBlastMargin };
}

static void FindBlasts(int cam_x, int cam_y, int ext) {
  g_blast_n = 0;
  for (int k = 0; k < kAncilla_Slots; k++)
    if (ancilla_type[k] == 7 && ancilla_item_to_link[k] != 0)
      AddBlast(Ancilla_GetX(k) - 8 - cam_x + ext, Ancilla_GetY(k) - 8 - (int8)ancilla_z[k] - cam_y);  // its middle
  for (int k = 0; k < 16; k++)
    if (sprite_state[k] && sprite_type[k] == 0x4a && sprite_C[k] >= 2)
      AddBlast(Sprite_GetX(k) - cam_x + ext, Sprite_GetY(k) - sprite_z[k] - cam_y);
}

// a sprite pixel of an explosion at (px, py) on the screen
static bool IsBlastPixel(uint32 c, int px, int py) {
  uint32 l = c >> 24;
  if (!g_blast_n || (l != 4 && l != 6))
    return false;
  for (int i = 0; i < g_blast_n; i++)
    if (px >= g_blast[i].x0 && px < g_blast[i].x1 && py >= g_blast[i].y0 && py < g_blast[i].y1)
      return true;
  return false;
}

// Strength of the ripple of light of the charged blow at t frames: full, a
// bit weaker after 20 frames, fading out from kChargedRingFade
static float ChargedRippleAmp(int t) {
  if (t >= kChargedLife)
    return 0;
  float a = t < 20 ? 1 : 0.85f;
  if (t >= kChargedRingFade)
    a *= 1 - (float)(t - kChargedRingFade) / (kChargedLife - kChargedRingFade);
  return a;
}

// The charged blow over the whole picture (src: copy of it as it was)
static void DrawChargedBlow(HammerWave *w, uint32 *src, uint8 *pixels, int pitch,
                            int width, int height, float cx, float cy) {
  int t = w->age - 1;  // 0 in the first frame drawn
  int shake = 0;
  if (t < kChargedShakeLife) {
    shake = (int)(2.0f * (kChargedShakeLife - t) / kChargedShakeLife + 0.5f);
    if ((t >> 1) & 1)
      shake = -shake;
  }
  float drop = t < kChargedDropLife ? kChargedDrop : 0;
  float crest = kChargedCrestStart + kChargedCrestSpeed * t, amp = ChargedRippleAmp(t);
  // the fast thin ring
  bool fast = t >= kChargedFastStart && t < kChargedFastEnd;
  float fast_r = kChargedFastFrom + kChargedFastSpeed * (t - kChargedFastStart);
  float fast_v = !fast ? 0 : t < kChargedFastEnd - 3 ? 20 : 20 * (kChargedFastEnd - t) / 3;
  float puff_a = t < kHammerPuffHold ? 0.35f :
      0.35f * (float)(kHammerPuffLife - 1 - t) / (kHammerPuffLife - 1 - kHammerPuffHold);
  if (puff_a < 0)
    puff_a = 0;
  float flash_a = t < kChargedFlashLife ? 0.75f * (kChargedFlashLife - t) / kChargedFlashLife : 0;
  for (int y = 0; y < height; y++)
    memcpy(src + y * width, pixels + y * pitch, width * 4);
  for (int py = 0; py < height; py++) {
    uint32 *row = (uint32 *)(pixels + py * pitch);
    float dy = py + 0.5f - cy;
    for (int px = 0; px < width; px++) {
      uint32 c = src[py * width + px];
      if ((c >> 24) == 2 || IsBlastPixel(c, px, py))
        continue;  // the HUD and the explosions stay
      // Link and the enemies only follow the jolt (FSA's camera shake): the
      // drop and the swell bend the ground under them, not them (measured on
      // FSA's charged blow: Link stays where he is while the cliff behind him
      // and the ground around him move)
      int jy = py - shake;
      uint32 sp = jy >= 0 && jy < height ? src[jy * width + px] : 0x02000000;
      if (((sp >> 24) == 4 || (sp >> 24) == 6) && !IsBlastPixel(sp, px, jy)) {
        row[px] = sp;
        continue;
      }
      float dx = px + 0.5f - cx;
      float d = sqrtf(dx * dx + dy * dy);
      // whole ground shift here: jolt and drop near the hit
      float sh = (float)shake;
      if (drop > 0 && d < kChargedDropReach)
        sh += drop * (d <= kChargedDropFull ? 1 : (kChargedDropReach - d) / (kChargedDropReach - kChargedDropFull));
      // the swell of the ripple: the ground rises (drawn higher up)
      if (amp > 0)
        sh -= amp * kChargedSwell * 63 / (d > 40 ? d : 40) * ChargedSwell(d - crest);
      int iy = py - (int)floorf(sh + 0.5f);
      if (iy != py || HdFx_IsHudOrSprite(c)) {
        // the ground from there: under a sprite or the HUD it is not drawn,
        // the nearest ground above or below it in the same column stands in
        int gy = -1;
        for (int k = 0; k <= 32 && gy < 0; k++) {
          for (int sgn = -1; sgn <= 1; sgn += 2) {
            int y = iy + sgn * k;
            if (y >= 0 && y < height && !HdFx_IsHudOrSprite(src[y * width + px])) {
              gy = y;
              break;
            }
          }
        }
        if (gy >= 0)
          c = src[gy * width + px];
      }
      row[px] = c;
      if (HdFx_IsHudOrSprite(c))
        continue;
      // the ripple of light, lit from the top left, and the fast thin ring
      // (on the lower floor not over the floor tiles, as the cloud)
      bool covered = w->low && FloorCovers(px, py);
      float v = 0;
      if (amp > 0 && d > 1 && !covered) {
        float iso, dir;
        ChargedRipple(d - crest, &iso, &dir);
        v = amp * (iso + dir * (dx + dy) * 0.70710678f / d);
      }
      if (fast_v > 0 && !covered) {
        float e = (d - fast_r) / 2.5f;
        if (e > -4 && e < 4)
          v += fast_v * expf(-0.5f * e * e);
      }
      if (v > 0.5f || v < -0.5f)
        c = AddBrightness(c, v);
      float a = 0;
      if (puff_a > 0 && d < 40 && !covered)
        a += puff_a * expf(-(d / 14) * (d / 14));
      if (a > 0.003f)
        c = HdFx_MixRgb(c, 255, 255, 255, a > 1 ? 1 : a);
      if (flash_a > 0 && d < 60 && !covered)
        c = HdFx_MixRgb(c, 255, 250, 225, flash_a * expf(-(d / 18) * (d / 18)));
      row[px] = c;
    }
  }
}

void HdFx_HammerWave(int wx, int wy, bool charged) {
  HammerWave *w = &g_hammer_wave[0];
  for (int i = 0; i < kHammerWaves; i++) {
    HammerWave *t = &g_hammer_wave[i];
    if (!t->on) {
      w = t;
      break;
    }
    if (t->age > w->age)
      w = t;
  }
  w->x = (int16)wx, w->y = (int16)wy;
  w->age = 0;
  w->on = true;
  w->charged = charged;
  w->low = HdFx_UnderFloor(link_is_on_lower_level);
}

// Drawn after the HD water, the fog and the other HD effects (zelda_rtl.c):
// the ground drop moves the finished picture, so the water drawn over its
// tiles and the water marks the shader reads move with the shore instead of
// staying where the ground was (stripes along the edge of the water).
void HdFx_HammerWaves(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y) {
  int mod;
  if (!HdFx_InGameplay(&mod))
    return;
  // the blows age with the game frames (not while the game is paused)
  int steps = HdFx_GameSteps(&g_hammer_wave_frame);
  static uint32 src[kHammerWaveBox * kHammerWaveBox];
  int ext = (width - 256) / 2;
  int cam_x = BG2HOFS_copy2 + bias_x, cam_y = BG2VOFS_copy2 + bias_y;
  FindBlasts(cam_x, cam_y, ext);
  for (int i = 0; i < kHammerWaves; i++) {
    HammerWave *w = &g_hammer_wave[i];
    if (w->on && steps) {
      if (w->age + steps >= (w->charged ? kChargedLife : kHammerPuffLife))
        w->on = false;
      else
        w->age += steps;
    }
    if (!w->on)
      continue;
    if (w->charged) {
      // the whole picture: a copy of it as large as it is
      static uint32 *full;
      static int full_size;
      if (full_size < width * height) {
        free(full);
        full = (uint32 *)malloc((size_t)width * height * 4);
        full_size = full ? width * height : 0;
      }
      if (full)
        DrawChargedBlow(w, full, pixels, pitch, width, height,
                        (float)(w->x - cam_x + ext), (float)(w->y - cam_y));
      continue;
    }
    int t = w->age - 1;  // 0 in the first frame drawn
    // ground drop: 6.5 pixels, 3.5 after 5 frames, gone after 6
    float drop = t < kHammerJoltLife ? 6.5f - 3.0f * t / (kHammerJoltLife - 1) : 0;
    // first a small bright disc, then a thin ring running out (measured on FSA)
    float ft = (float)t;
    bool disc = ft < kHammerDiscLife;
    float ring_r = 0, ring_a = 0, ring_w = 1;
    bool ring = PlainRing(ft, &ring_r, &ring_a, &ring_w);
    float ring_s = ring_w / 2.355f;
    // cloud on the hit
    float puff_a = t < kHammerPuffHold ? 0.3f :
        0.3f * (float)(kHammerPuffLife - 1 - t) / (kHammerPuffLife - 1 - kHammerPuffHold);
    float reach = 14;
    if (disc)
      reach = kHammerDiscRadius + 4;
    if (ring && ring_r + 3 * ring_s + 2 > reach)
      reach = ring_r + 3 * ring_s + 2;
    if (drop > 0)
      reach = kHammerJoltReach + 8;
    float cx = (float)(w->x - cam_x + ext), cy = (float)(w->y - cam_y);
    int x0 = (int)floorf(cx - reach), y0 = (int)floorf(cy - reach);
    int bw = (int)ceilf(2 * reach), bh = bw;
    if (bw > kHammerWaveBox)
      bw = bh = kHammerWaveBox;
    if (x0 + bw <= 0 || y0 + bh <= 0 || x0 >= width || y0 >= height)
      continue;
    // copy of the box as it was, so the moved pixels are read from the ground
    for (int y = 0; y < bh; y++)
      for (int x = 0; x < bw; x++) {
        int px = x0 + x, py = y0 + y;
        src[y * bw + x] = (px >= 0 && py >= 0 && px < width && py < height) ?
            ((uint32 *)(pixels + py * pitch))[px] : 0x02000000;  // outside: like the HUD, never read
      }
    for (int y = 0; y < bh; y++) {
      int py = y0 + y;
      if (py < 0 || py >= height)
        continue;
      uint32 *row = (uint32 *)(pixels + py * pitch);
      for (int x = 0; x < bw; x++) {
        int px = x0 + x;
        if (px < 0 || px >= width)
          continue;
        uint32 c = src[y * bw + x];
        if ((c >> 24) == 2 || IsBlastPixel(c, px, py))
          continue;  // the HUD and the explosions stay
        float dx = px + 0.5f - cx, dy = py + 0.5f - cy;
        float d = sqrtf(dx * dx + dy * dy);
        // the ground moved down, with whatever stands on it: read it higher
        // up, whole pixels so the drawings stay sharp
        if (drop > 0 && d < kHammerJoltReach) {
          float shift = drop * (d <= 25 ? 1 : (kHammerJoltReach - d) / (kHammerJoltReach - 25));
          int iy = y - (int)(shift + 0.5f);
          if (iy != y) {
            uint32 s = iy >= 0 ? src[iy * bw + x] : 0x02000000;
            if ((s >> 24) != 2 && !IsBlastPixel(s, px, y0 + iy))
              c = s;
          }
        }
        row[px] = c;
        if (HdFx_IsHudOrSprite(c))
          continue;  // the disc, the ring and the cloud only on the ground
        // disc: brighter towards its edge, soft outside it
        float a = 0;
        // on the lower floor the white of the blow (disc, ring, cloud) stays
        // under the floor tiles: only the jolt of the ground goes over them
        bool covered = w->low && FloorCovers(px, py);
        if (disc && !covered) {
          float e = d - kHammerDiscRadius;
          if (e < 3)
            a = kHammerDiscAlpha * (e >= 0 ? 1 - e / 3 :
                HdFx_Smooth(0.3f * kHammerDiscRadius, kHammerDiscRadius, d));
        }
        if (ring && ring_a > 0.003f && !covered) {
          float e = (d - ring_r) / ring_s;
          if (e > -3 && e < 3)
            a += ring_a * expf(-0.5f * e * e);
        }
        // cloud on the hit
        if (puff_a > 0 && d < 20 && !covered)
          a += puff_a * expf(-(d / 7) * (d / 7));
        row[px] = a > 0.003f ? HdFx_MixRgb(c, 255, 255, 255, a > 1 ? 1 : a) : c;
      }
    }
  }
}

void HdFx_BeforeLight(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y) {
  int mod;
  if (!HdFx_InGameplay(&mod))
    return;
  if (!g_config.fx_heat)
    return;
  ClassifyCells(pixels, pitch, width, height, bias_x, bias_y);
  if (g_any_lava)
    ApplyHeatHaze(pixels, pitch, width, height, BG2VOFS_copy2 + bias_y);
}

// ---------------------------------------------------------------------------
// Particelle (braci e pulviscolo), in coordinate del mondo

typedef struct Particle {
  float x, y, vx, vy;
  uint16 age, life;
  uint8 kind;  // 0 = brace, 1 = pulviscolo, 2 = spruzzo di pioggia, 3 = fumo dell'incendio, 4 = bagliore di un vortice, 5 = scintilla di un portale, 6 = bomb fuse smoke puff, 7 = bomb fuse spark
  int8 dir;    // brace di una torcia: a sinistra (-1) o a destra (1) dalle pareti laterali, in basso (2) dalla parete sud
  bool low;    // from something of the lower floor: hidden where the floor covers it (FloorCovers)
} Particle;

// Floor map of the last frame drawn (Ppu.floorCoverOut, filled while the PPU
// draws the game): where the tiles of the floor above (low or high priority)
// cover the sprites of the lower floor
static uint8 *g_floor_cover;
static int g_floor_cover_cap, g_floor_cover_w, g_floor_cover_h;
static bool g_floor_cover_valid;

static bool FloorCovers(int x, int y) {
  return g_floor_cover_valid && x >= 0 && y >= 0 && x < g_floor_cover_w && y < g_floor_cover_h &&
         g_floor_cover[y * g_floor_cover_w + x];
}

// A high priority tile of the floor above (a tree top, a wall top) is drawn
// here: it covers the sprites of OBJ priority 0-2
static bool FloorCoversHigh(int x, int y) {
  return g_floor_cover_valid && x >= 0 && y >= 0 && x < g_floor_cover_w && y < g_floor_cover_h &&
         g_floor_cover[y * g_floor_cover_w + x] == 2;
}

// Something of the lower floor (Link, his items, a bomb) is drawn under the
// floor tiles (priority 1), except where that layer is over the floor
// (FsPalace_LowerLayerOverFloor): its HD effects as well
bool HdFx_UnderFloor(bool lower_floor) {
  return player_is_indoors && lower_floor && !FsPalace_LowerLayerOverFloor();
}

enum { kMaxParticles = 700 };
static Particle g_particles[kMaxParticles];
static int g_num_particles;

static Particle *NewParticle() {
  if (g_num_particles >= kMaxParticles)
    return NULL;
  Particle *p = &g_particles[g_num_particles++];
  memset(p, 0, sizeof(*p));
  return p;
}

static void UpdateParticles() {
  int n = 0;
  for (int i = 0; i < g_num_particles; i++) {
    Particle *p = &g_particles[i];
    if (++p->age >= p->life)
      continue;
    p->x += p->vx, p->y += p->vy;
    if (p->kind == 0 && (p->dir == -1 || p->dir == 1))
      p->vy += (Rand01() - 0.5f) * 0.06f;  // di lato ondeggiano in su e in giu'
    else if (p->kind == 0 || p->kind == 4 || p->kind == 5 || p->kind == 6)
      p->vx += (Rand01() - 0.5f) * 0.06f;  // le braci ondeggiano salendo
    else if (p->kind == 7)
      p->vx *= 0.85f, p->vy *= 0.85f;  // fuse sparks slow down quickly
    else if (p->kind == 1)
      p->vx += (Rand01() - 0.5f) * 0.01f, p->vy += (Rand01() - 0.5f) * 0.01f;
    g_particles[n++] = *p;
  }
  g_num_particles = n;
}

// Fades in over the first 15% of the life k (0-1) and out over the rest
static inline float FadeInOut(float k) {
  return k < 0.15f ? k / 0.15f : (1.0f - k) / 0.85f;
}

// Bright core c (color r, g, b at a * 1.2) with a small cross halo (hr, hg,
// hb at a * 0.55), all marked sharp for the shader
static void DrawSpark(uint32 *c, int pitch, float a, float r, float g, float b, float hr, float hg, float hb) {
  uint32 *up = (uint32 *)((uint8 *)c - pitch), *dn = (uint32 *)((uint8 *)c + pitch);
  AddColor(c, r, g, b, a * 1.2f);
  AddColor(c - 1, hr, hg, hb, a * 0.55f);
  AddColor(c + 1, hr, hg, hb, a * 0.55f);
  AddColor(up, hr, hg, hb, a * 0.55f);
  AddColor(dn, hr, hg, hb, a * 0.55f);
  MarkSharp(c), MarkSharp(c - 1), MarkSharp(c + 1), MarkSharp(up), MarkSharp(dn);
}

// Bomb fuse smoke (Items as in FSA): measured on FSA, our own shape. A puff
// is born small on the fuse tip and grows while it rises about 17 pixels:
// light grey inside, a white rim and a white curl in its upper half, fading
// in quickly and out over the last third of its life (k 0-1). The puffs are
// painted on their own canvas and laid on the screen once at kFuseSmokeAlpha,
// so where they overlap the smoke stays just as transparent
enum { kFusePuffEvery = 4, kFusePuffLife = 32 };
static const float kFuseSmokeAlpha = 0.5f;

typedef struct SmokeCanvas {
  uint32 *col;  // colour, bit 24 = sharp line
  uint8 *a;     // coverage 0-255
  uint8 *lo;    // 1: painted only by puffs of the lower floor (Particle.low)
  int size, w, h, x0, y0, x1, y1;
} SmokeCanvas;
static SmokeCanvas g_smoke;
static bool g_smoke_low;  // the puff being painted is of the lower floor

static void SmokePut(int qx, int qy, int r, int g, int b, float a, bool sharp) {
  SmokeCanvas *s = &g_smoke;
  int i = qy * s->w + qx;
  uint8 na = (uint8)(a * 255.0f + 0.5f);
  s->col[i] = (uint32)r << 16 | (uint32)g << 8 | (uint32)b | (sharp ? 1u << 24 : 0);
  s->lo[i] = s->a[i] ? s->lo[i] & g_smoke_low : g_smoke_low;
  if (s->a[i] < na)
    s->a[i] = na;
  if (qx < s->x0) s->x0 = qx;
  if (qy < s->y0) s->y0 = qy;
  if (qx > s->x1) s->x1 = qx;
  if (qy > s->y1) s->y1 = qy;
}

// pass 0 paints the fill, pass 1 the rim and the curl
static void DrawFusePuff(int x, int y, float k, int pass) {
  float a = k < 0.1f ? k / 0.1f : k > 0.6f ? (1.0f - k) / 0.4f : 1.0f;
  float r = 1.6f + 2.6f * sqrtf(k);
  // the curl: a ring of half the radius, a little left and down of the middle
  float cx = -0.2f * r, cy = 0.15f * r, cr = 0.5f * r;
  int ir = (int)ceilf(r);
  for (int dy = -ir; dy <= ir; dy++) {
    for (int dx = -ir; dx <= ir; dx++) {
      float d = sqrtf((float)(dx * dx + dy * dy));
      int qx = x + dx, qy = y + dy;
      if (d > r || qx < 0 || qy < 0 || qx >= g_smoke.w || qy >= g_smoke.h)
        continue;
      float dc = sqrtf((dx - cx) * (dx - cx) + (dy - cy) * (dy - cy));
      // lit from the top left: the lower right side of the puff is in shade
      bool shade = dx + dy > 0.35f * r;
      if (pass == 0) {
        if (shade)
          SmokePut(qx, qy, 182, 182, 184, a, false);
        else
          SmokePut(qx, qy, 222, 222, 220, a, false);
      } else if (d > r - 1.0f) {
        if (shade)
          SmokePut(qx, qy, 128, 128, 134, a, true);
        else
          SmokePut(qx, qy, 252, 252, 250, a, true);
      } else if (r >= 3.0f && fabsf(dc - cr) < 0.55f && dy - cy <= 0.5f) {
        SmokePut(qx, qy, 250, 250, 248, a, true);
      }
    }
  }
}

// Paints every puff on the canvas and lays it on the screen
static void DrawFuseSmoke(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y, int ext) {
  bool any = false;
  for (int i = 0; i < g_num_particles && !any; i++)
    any = g_particles[i].kind == 6;
  if (!any)
    return;
  SmokeCanvas *s = &g_smoke;
  if (s->size < width * height) {
    free(s->col), free(s->a), free(s->lo);
    s->size = width * height;
    s->col = (uint32 *)malloc(s->size * sizeof(uint32));
    s->a = (uint8 *)calloc(s->size, 1);
    s->lo = (uint8 *)calloc(s->size, 1);
    if (!s->col || !s->a || !s->lo) {
      free(s->col), free(s->a), free(s->lo);
      memset(s, 0, sizeof(*s));
      return;
    }
  }
  s->w = width, s->h = height;
  s->x0 = width, s->y0 = height, s->x1 = -1, s->y1 = -1;
  // all the fills and then all the lines: every puff keeps its outline
  // inside the column
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < g_num_particles; i++) {
      Particle *p = &g_particles[i];
      if (p->kind == 6) {
        g_smoke_low = p->low;
        DrawFusePuff((int)floorf(p->x - cam_x + ext + 0.5f), (int)floorf(p->y - cam_y + 0.5f),
                     (float)p->age / p->life, pass);
      }
    }
  }
  for (int y = s->y0; y <= s->y1; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    for (int x = s->x0; x <= s->x1; x++) {
      int i = y * width + x;
      if (!s->a[i])
        continue;
      uint32 c = s->col[i];
      float a = s->a[i] * (kFuseSmokeAlpha / 255.0f);
      s->a[i] = 0;
      if (IsHud(row[x]) || (s->lo[i] && FloorCovers(x, y)))
        continue;
      MixPixel(&row[x], c >> 16 & 255, c >> 8 & 255, c & 255, a);
      if (c >> 24)
        MarkSharp(&row[x]);
    }
  }
}

// The burning fuse with its tip at world tx, ty: a puff every kFusePuffEvery
// frames (seed: the bomb's slot, so the bombs do not puff together) and a
// few sparks. false when there is no room for more particles
static bool SpawnFuse(float tx, float ty, bool low, int seed) {
  if ((g_step_frame + seed) % kFusePuffEvery == 0) {
    Particle *p = NewParticle();
    if (!p)
      return false;
    p->kind = 6;
    p->low = low;
    p->life = kFusePuffLife;
    p->x = tx + (Rand01() - 0.5f), p->y = ty;
    p->vx = (Rand01() - 0.5f) * 0.2f;
    p->vy = -0.48f - Rand01() * 0.1f;
  }
  for (int i = 0; i < 2; i++) {
    Particle *p = NewParticle();
    if (!p)
      return false;
    float ang = Rand01() * 6.2832f, sp = 0.3f + Rand01() * 0.4f;
    p->kind = 7;
    p->low = low;
    p->life = 5 + (int)(Rand01() * 5);
    p->x = tx, p->y = ty;
    p->vx = cosf(ang) * sp, p->vy = sinf(ang) * sp - 0.1f;
  }
  return true;
}

// Once per game frame: every bomb with a burning fuse (also carried or
// thrown) sends up a puff every kFusePuffEvery frames and a few sparks.
// Link's: the fuse bends to the right, its tip is 6 pixels right of and 6
// up from the bomb's point (Bomb_Draw, sprite pixels measured with ztest).
// The enemies' (sprite 0x4a with sprite_C 1, SpriteBomb_ExplosionIncoming)
// are the same 16x16 picture (char 0x6e) drawn from the sprite's point: the
// tip is 14 right of and 2 down from it. The blasts with no bomb (sprite_C
// 3, Sprite_SpawnSuperficialBombBlast: Helmasaur's mask...) have no fuse
static void SpawnFuseSmoke(void) {
  // (the scenes of the ending after the palace run in its steps)
  if (submodule_index && !FsEnding_InScenes())
    return;
  for (int k = 0; k < kAncilla_Slots; k++) {
    if (ancilla_type[k] != 7 || ancilla_item_to_link[k] != 0 || g_bomb_frozen[k])
      continue;  // (frozen by the Ice Rod: the fuse is out)
    int z = (int8)ancilla_z[k];
    if (z == -1)
      z = 0;
    if (z == 0 && ancilla_tile_attr[k] == 9)
      continue;  // in deep water the fuse is out
    float tx = (float)(ancilla_x_hi[k] << 8 | ancilla_x_lo[k]) + 6;
    float ty = (float)(ancilla_y_hi[k] << 8 | ancilla_y_lo[k]) - z - 6;
    if (!SpawnFuse(tx, ty, HdFx_UnderFloor(ancilla_floor[k] != 0), k))
      return;
  }
  for (int k = 0; k < 16; k++) {
    // on the ground, carried or thrown (9, 10); frozen by the Ice Rod
    // (sprite_unk5, SpriteBomb_Frozen) the fuse is out
    if (sprite_state[k] < 9 || sprite_type[k] != 0x4a || sprite_C[k] != 1 || sprite_unk5[k])
      continue;
    // the big bomb a Hinox throws in the ending: its own fuse, below
    if (sprite_graphics[k] == 1 && FsEnding_InScenes())
      continue;
    // the bomb that looks like the head of the maiden (GBA fixes): no fuse
    if (SpriteBomb_GbaMaidenHead(k))
      continue;
    float tx = (float)Sprite_GetX(k) + 14;
    float ty = (float)(Sprite_GetY(k) - sprite_z[k]) + 2;
    if (!SpawnFuse(tx, ty, HdFx_UnderFloor(sprite_floor[k] != 0), k + kAncilla_Slots))
      return;
  }
  // The super bomb (follower 13, its 16x16 picture 0x22 in the OAM the game
  // wrote this frame, Tagalong_Draw), only once set down with its timer
  // running (follower_dropped, super_bomb_indicator_unk2 3 -> 0): while it
  // follows Link the fuse is not lit. The tip of
  // its fuse is 5.5 pixels above the middle of the picture and 5.5 to the
  // right, to the left when it is drawn mirrored (OAM flag 0x40, as the game
  // draws it behind Link; measured with ztest). With the GBA
  // fixes the picture swells and shrinks around its middle (SuperBombScale):
  // the tip moves with it (checked at 1.21x and 1.35x). Outdoors only: no
  // lower floor
  if (follower_indicator == 13 && follower_dropped && !sign8(super_bomb_indicator_unk2) &&
      g_super_bomb_oam < 128) {
    const OamEnt *o = (const OamEnt *)&g_ram[0x800] + g_super_bomb_oam;
    if (o->charnum == 0x22 && o->y != 0xf0) {
      int x9 = o->x | (bytewise_extended_oam[g_super_bomb_oam] & 1) << 8;
      if (x9 >= 0x180)
        x9 -= 512;  // left of the screen
      int s = SuperBombScale(frame_counter);
      float f = s ? s / 256.0f : 1.0f;
      float mx = x9 + 8.0f, my = o->y + 1 + 8.0f;  // middle (OAM y: the line above)
      float dx = (o->flags & 0x40) ? -5.5f : 5.5f;
      float tx = BG2HOFS_copy2 + mx + dx * f - 0.5f, ty = BG2VOFS_copy2 + my - 5.5f * f - 0.5f;
      SpawnFuse(tx, ty, false, 2 * kAncilla_Slots + 16);
    }
  }
  // The big bomb a Hinox throws in the ending after the palace: lit as the
  // other bombs, its fuse as the follower's (not mirrored)
  for (int j = 0; j < g_num_big_bombs && FsEnding_InScenes(); j++) {
    int k = g_big_bomb_owner[j], i = g_big_bomb_oam[j];
    if (k < 0 || sprite_state[k] < 9 || sprite_type[k] != 0x4a)
      continue;
    const OamEnt *o = (const OamEnt *)&g_ram[0x800] + i;
    if (o->charnum != 0x22 || o->y == 0xf0)
      continue;
    int x9 = o->x | (bytewise_extended_oam[i] & 1) << 8;
    if (x9 >= 0x180)
      x9 -= 512;
    float f = (enhanced_features0 & kFeatures0_GbaMinorFixes) ? SuperBombPulse(frame_counter) / 256.0f : 1.0f;
    float mx = x9 + 8.0f, my = o->y + 1 + 8.0f;
    SpawnFuse(BG2HOFS_copy2 + mx + 5.5f * f - 0.5f, BG2VOFS_copy2 + my - 5.5f * f - 0.5f,
              false, k + kAncilla_Slots);
  }
}

// Light blue pixel of a rain splash (a: 0-1) on screen pixel x, y
static void SplashPixel(uint8 *pixels, int pitch, int width, int height, int x, int y, float a) {
  if (x < 0 || y < 0 || x >= width || y >= height || a <= 0)
    return;
  uint32 *q = (uint32 *)(pixels + y * pitch) + x;
  if (IsHud(*q))
    return;
  *q = HdFx_MixRgb(*q, 205, 225, 250, a);
  MarkSharp(q);
}

// A drop hitting the ground (k: 0-1 of its life), seen from above: a bright
// point of impact, then a crown ring (flattened by the view) that widens and
// fades, and two droplets that jump out to the sides and fall back
static void DrawRainSplash(uint8 *pixels, int pitch, int width, int height, int x, int y, float k) {
  if (k < 0.25f) {
    float a = 0.75f * (1.0f - k / 0.25f);
    SplashPixel(pixels, pitch, width, height, x, y, a);
    SplashPixel(pixels, pitch, width, height, x, y - 1, a * 0.6f);
  }
  if (k >= 0.1f) {
    float t = (k - 0.1f) / 0.9f;
    float rx = 1.2f + 3.8f * t, ry = rx * 0.45f, a = 0.75f * (1.0f - t);
    int lx = -100, ly = -100;
    for (int i = 0; i < 20; i++) {
      float ang = i * (6.2831853f / 20);
      int px = x + (int)floorf(cosf(ang) * rx + 0.5f), py = y + (int)floorf(sinf(ang) * ry + 0.5f);
      if (px == lx && py == ly)
        continue;
      lx = px, ly = py;
      // the far side of the ring catches less light
      SplashPixel(pixels, pitch, width, height, px, py, sinf(ang) < 0 ? a * 0.6f : a);
    }
  }
  if (k >= 0.1f && k < 0.7f) {
    float t = (k - 0.1f) / 0.6f;
    int dx = (int)floorf(1.5f + 3.0f * t + 0.5f), dy = (int)floorf(-4.0f * t * (1.0f - t) * 3.0f + 0.5f);
    float a = 0.75f * (1.0f - t);
    SplashPixel(pixels, pitch, width, height, x - dx, y + dy - 1, a);
    SplashPixel(pixels, pitch, width, height, x + dx, y + dy - 1, a);
  }
}

static void DrawParticles(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y, int ext) {
  // fuse smoke first: the sparks stay in front
  DrawFuseSmoke(pixels, pitch, width, height, cam_x, cam_y, ext);
  for (int i = 0; i < g_num_particles; i++) {
    Particle *p = &g_particles[i];
    int x = (int)floorf(p->x - cam_x + ext + 0.5f), y = (int)floorf(p->y - cam_y + 0.5f);
    if (p->kind == 6 || x < 1 || y < 1 || x >= width - 1 || y >= height - 1)
      continue;
    if (p->low && FloorCovers(x, y))
      continue;  // under the floor, as what it comes from
    // le fasce nere fuori dalla stanza si ripuliscono dopo (ClearHiddenBands)
    float k = (float)p->age / p->life;
    uint32 *c = (uint32 *)(pixels + y * pitch) + x;
    if (IsHud(*c))
      continue;
    if (p->kind == 0) {
      // brace: dal giallo al rosso mentre si spegne
      // nucleo luminoso con un piccolo alone a croce, ben visibile anche con lo shader
      DrawSpark(c, pitch, FadeInOut(k), 255, 225 - 140 * k, 120 - 100 * k, 255, 140 - 60 * k, 40);
    } else if (p->kind == 4) {
      // bagliore magico di un vortice: come una brace, ma bianco azzurrino
      DrawSpark(c, pitch, FadeInOut(k), 255, 255, 255, 170 + 40 * k, 200 + 20 * k, 255);
    } else if (p->kind == 5) {
      // portal spark: warm white core, golden halo
      DrawSpark(c, pitch, FadeInOut(k), 255, 252, 235, 255, 215 - 30 * k, 120 - 40 * k);
    } else if (p->kind == 7) {
      // fuse spark: yellow turning orange, a tiny halo
      DrawSpark(c, pitch, (1.0f - k) * 0.9f, 255, 240 - 90 * k, 140 - 110 * k, 255, 150 - 60 * k, 30);
    } else if (p->kind == 1) {
      // pulviscolo nella luce: compare e scompare lentamente
      float a = sinf(k * 3.14159f) * 0.45f;
      AddColor(c, 255, 245, 215, a);
      MarkSharp(c);
    } else if (p->kind == 3) {
      // fumo dell'incendio: sbuffo grigio chiaro che sale, si allarga e svanisce
      float a = FadeInOut(k) * 0.40f;
      float r = 1.5f + 3.5f * k;
      int ir = (int)ceilf(r);
      for (int dy = -ir; dy <= ir; dy++) {
        for (int dx = -ir; dx <= ir; dx++) {
          float d2 = (float)(dx * dx + dy * dy);
          int qx = x + dx, qy = y + dy;
          if (d2 > r * r || qx < 0 || qy < 0 || qx >= width || qy >= height)
            continue;
          uint32 *q = (uint32 *)(pixels + qy * pitch) + qx;
          if (!IsHud(*q))
            MixPixel(q, 214, 208, 198, a * (1.0f - 0.5f * sqrtf(d2) / r));
        }
      }
    } else {
      DrawRainSplash(pixels, pitch, width, height, x, y, k);
    }
  }
}

// ---------------------------------------------------------------------------
// 1. Braci che salgono dalle fiamme

// Vista dall'alto: una brace che sale tanto sembra scivolare sul pavimento.
// Ogni brace (torce, bracieri, fiamme) fa al massimo kEmberReach pixel in
// qualunque direzione: la vita si accorcia secondo la velocita', cosi' si
// spegne sfumando come prima, solo piu' vicino alla fiamma
enum { kEmberReach = 20 };

static void LimitEmberReach(Particle *p) {
  float sp = sqrtf(p->vx * p->vx + p->vy * p->vy);
  int life = sp > 0.01f ? (int)(kEmberReach / sp) : p->life;
  if (p->life > life)
    p->life = (uint16)IntMax(life, 8);
}

static void SpawnEmbers(int cam_x, int cam_y, int ext) {
  for (int i = 0; i < g_hd_num_fire; i++) {
    HdFire *f = &g_hd_fire[i];
    if (Rand01() > 0.09f * f->strength)
      continue;
    Particle *p = NewParticle();
    if (!p)
      return;
    p->kind = 0;
    p->low = f->low;  // embers of something of the lower floor: under the floor tiles
    p->dir = f->dir;
    p->life = 45 + (int)(Rand01() * 55);
    if (f->dir == 2) {
      // torcia sulla parete sud, rivolta in basso: le braci escono sotto la
      // fiamma e scendono ondeggiando
      p->x = f->x - ext + cam_x + (Rand01() - 0.5f) * 8;
      p->y = f->y + cam_y + 4 + (Rand01() - 0.5f) * 4;
      p->vx = (Rand01() - 0.5f) * 0.3f;
      p->vy = 0.40f + Rand01() * 0.50f;
      LimitEmberReach(p);
      continue;
    }
    if (f->dir) {
      // torcia su una parete laterale: le braci escono dal lato della
      // fiamma, salendo appena
      p->x = f->x - ext + cam_x + f->dir * 4 + (Rand01() - 0.5f) * 4;
      p->y = f->y + cam_y + (Rand01() - 0.5f) * 8;
      p->vx = f->dir * (0.40f + Rand01() * 0.50f);
      p->vy = -0.05f - Rand01() * 0.12f;
      LimitEmberReach(p);
      continue;
    }
    p->x = f->x - ext + cam_x + (Rand01() - 0.5f) * 8;
    p->y = f->y + cam_y - 4 + (Rand01() - 0.5f) * 4;
    p->vx = (Rand01() - 0.5f) * 0.3f;
    p->vy = -0.40f - Rand01() * 0.50f;
    LimitEmberReach(p);
  }
}

// Bagliori magici dai vortici di teletrasporto (sprite 0xBA), cosi' non si
// confondono con le increspature degli Zora che stanno per uscire dall'acqua.
// Nell'area 0x1b (castello, 2x2 schermate del Mondo della Luce) il vortice
// non si disegna: niente bagliori; nemmeno se e' coperto dal ghiaccio (non
// gira e non trasporta). Col mondo continuo il vortice puo' essere di
// un'area vicina: conta la sua posizione, non l'area di Link
static void SpawnWhirlpoolSparkles() {
  // durante i passaggi (specchio, vortice, cambio d'area) niente scintille:
  // il vortice invisibile del castello resta vivo anche quando l'area e' gia'
  // la Piramide e le scintille apparivano nel punto d'arrivo
  if (submodule_index)
    return;
  // anche i mulinelli delle aree vicine inquadrate (HdWorld_ShownSprites)
  static HdShownSprite shown[kHdMaxShown];
  int num_shown = HdWorld_ShownSprites(shown, kHdMaxShown);
  for (int i = 0; i < num_shown; i++) {
    if (shown[i].state != 9 || shown[i].type != 0xba || Rand01() > 0.12f)
      continue;
    int sx = shown[i].x, sy = shown[i].y;
    // centro del disegno: Sprite_BA_Whirlpool lo sposta di 5 pixel a sinistra
    float cx = sx + 3.0f, cy = sy + 8.0f;
    if ((sx >> 9) >= 3 && (sx >> 9) <= 4 && (sy >> 9) >= 3 && (sy >> 9) <= 4)
      continue;
    if (HdBurn_IsFrozenAt(sx + 8, sy + 8))
      continue;
    Particle *p = NewParticle();
    if (!p)
      return;
    float ang = Rand01() * 6.2832f, r = 2.0f + Rand01() * 5.0f;
    p->kind = 4;
    p->life = 40 + (int)(Rand01() * 45);
    p->x = cx + cosf(ang) * r;
    p->y = cy + sinf(ang) * r * 0.6f;
    p->vx = (Rand01() - 0.5f) * 0.3f;
    p->vy = -0.35f - Rand01() * 0.45f;
  }
}

// ---------------------------------------------------------------------------
// Warp tiles (attribute 0x4b, 16x16 blocks): a soft glow on the ground that
// breathes slowly and a few sparks. Outdoors (portals between the worlds,
// blue) the glow is blue with blue-white sparks, in the dungeons (yellow
// tiles) golden. Drawn on the frame (no sprites), only behind the sprites

enum { kMaxPortals = 8 };
static int g_portal_x[kMaxPortals], g_portal_y[kMaxPortals];  // world center
static int g_num_portals;
static bool g_portals_gold;  // dungeon warp tiles

bool HdFx_DungWarpAt(int wx, int wy) {
  int pos = HdWater_DungPos(wx, wy);
  return HdWater_DungAttr(pos, wx, wy) == 0x4b || HdWater_DungAttr(pos + 0x1000, wx, wy) == 0x4b;
}

// Warp tile at cell (col, row) of the loaded room at (ox, oy). In the
// passages the game rebuilds the attribute table a piece per frame and for a
// while it still holds the room before: then the tile of the loaded room must
// be a warp tile too (attributes_for_tile, as Dungeon_LoadBasicAttribute_full),
// or a warp of the room before would glow in the new one. The tiles alone are
// not enough: the warp graphic is an animated character (0x1cf) also used by
// other tiles of the room
static bool DungWarpCell(int ox, int oy, int col, int row) {
  if (!HdFx_DungWarpAt(ox + col * 8, oy + row * 8))
    return false;
  int i = row * 64 + col;
  return !HdFx_DungeonPassing() ||
         attributes_for_tile[dung_bg2[i] & 0x3ff] == 0x4b || attributes_for_tile[dung_bg1[i] & 0x3ff] == 0x4b;
}

// Dungeon warp tiles near the screen: top-left cell of each block
static void FindDungeonPortals(int cam_x, int cam_y, int ext, int width, int height) {
  int ox, oy;
  HdFx_RoomOrigin(HdFx_LoadedRoom(), &ox, &oy);
  for (int row = 0; row < 64; row++) {
    int wy = oy + row * 8;
    if (wy < cam_y - 16 || wy > cam_y + height + 16)
      continue;
    for (int col = 0; col < 64 && g_num_portals < kMaxPortals; col++) {
      int wx = ox + col * 8;
      if (wx < cam_x - ext - 16 || wx > cam_x - ext + width + 16 || !DungWarpCell(ox, oy, col, row))
        continue;
      if ((col > 0 && DungWarpCell(ox, oy, col - 1, row)) || (row > 0 && DungWarpCell(ox, oy, col, row - 1)))
        continue;
      g_portal_x[g_num_portals] = wx + 8, g_portal_y[g_num_portals] = wy + 8;
      g_num_portals++;
    }
  }
}

static bool IsPortalAt(const uint8 *attr8, int wx, int wy) {
  int e = HdWater_OwEntry(wx, wy);
  return e >= 0 && attr8[e & 0x1ff] == 0x4b;
}

static void FindPortals(int cam_x, int cam_y, int ext, int width, int height) {
  g_num_portals = 0;
  g_portals_gold = player_is_indoors;
  if (player_is_indoors) {
    FindDungeonPortals(cam_x, cam_y, ext, width, height);
    return;
  }
  if (overworld_screen_index >= 0x80)
    return;
  const uint8 *attr8 = GetMap8toTileAttr();
  int x0 = (cam_x - ext - 16) & ~15, y0 = (cam_y - 16) & ~15;
  for (int wy = y0; wy < cam_y + height + 16; wy += 16) {
    for (int wx = x0; wx < cam_x - ext + width + 16; wx += 16) {
      if (g_num_portals < kMaxPortals && IsPortalAt(attr8, wx, wy) && IsPortalAt(attr8, wx + 8, wy + 8)) {
        g_portal_x[g_num_portals] = wx + 8, g_portal_y[g_num_portals] = wy + 8;
        g_num_portals++;
      }
    }
  }
}

// (hd_fx.h) The ending scenes (HdFx_EndingScene) always run with a submodule
// and show the lights. Dungeon: in every submodule (it waited for submodule
// 0, so falling into a room its warp tile lit up only when Link landed)
bool HdFx_PlaceLightsShow(void) {
  return HdFx_EndingScene() || HdFx_SceneModule() == 7 || submodule_index == 0;
}

// Once per game frame: portals on screen and their sparks
static bool PortalsPaused(void) {
  return !HdFx_PlaceLightsShow();
}

// find: look for the portals on screen (first of the steps of one draw)
static void StepPortals(int cam_x, int cam_y, int ext, int width, int height, bool find) {
  if (PortalsPaused()) {
    g_num_portals = 0;  // area changes and warps: no glow, no sparks
    return;
  }
  if (find)
    FindPortals(cam_x, cam_y, ext, width, height);
  for (int i = 0; i < g_num_portals; i++) {
    Particle *p;
    if (Rand01() >= 0.06f || !(p = NewParticle()))
      continue;
    p->kind = g_portals_gold ? 5 : 4;
    p->life = 35 + (int)(Rand01() * 30);
    p->x = g_portal_x[i] + (Rand01() - 0.5f) * 14;
    p->y = g_portal_y[i] + 2 + (Rand01() - 0.5f) * 10;
    p->vx = (Rand01() - 0.5f) * 0.2f;
    p->vy = -0.35f * (0.6f + Rand01() * 0.6f);
  }
}

// Soft elliptical glow on the ground, centred on (cx, cy) of the frame. logs:
// top left of a 16x16 block whose brown pixels stay unlit, or NULL
static void AddGroundGlow(uint8 *pixels, int pitch, int width, int height, float cx, float cy, float rx, float ry,
                          uint32 color, float a, const int *logs) {
  float r = (float)(color >> 16 & 0xff), g = (float)(color >> 8 & 0xff), b = (float)(color & 0xff);
  int x0 = IntMax((int)(cx - rx), 0), x1 = IntMin((int)(cx + rx) + 1, width - 1);
  int y0 = IntMax((int)(cy - ry), 0), y1 = IntMin((int)(cy + ry) + 1, height - 1);
  for (int y = y0; y <= y1; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    for (int x = x0; x <= x1; x++) {
      float dx = (x + 0.5f - cx) / rx, dy = (y + 0.5f - cy) / ry;
      float d2 = dx * dx + dy * dy;
      if (d2 >= 1 || HdFx_IsHudOrSprite(row[x]))
        continue;
      if (logs && x >= logs[0] && x < logs[0] + 16 && y >= logs[1] && y < logs[1] + 16 &&
          (row[x] >> 16 & 0xff) >= (row[x] >> 8 & 0xff))
        continue;
      AddColor(&row[x], r, g, b, a * (1 - d2) * (1 - d2));
    }
  }
}

// Soft elliptical glow on the ground around each portal, breathing slowly
static void ApplyPortals(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y, int ext) {
  if (PortalsPaused())
    return;
  const float rx = 22, ry = 16;
  float a = 0.26f + 0.16f * (0.5f + 0.5f * sinf(g_fx_frames * 0.06f));
  for (int i = 0; i < g_num_portals; i++) {
    float cx = (float)(g_portal_x[i] - cam_x + ext), cy = (float)(g_portal_y[i] - cam_y);
    AddGroundGlow(pixels, pitch, width, height, cx, cy, rx, ry, g_portals_gold ? 0xffcd64 : 0x649bff, a, NULL);
  }
}

// Opaque pixels of picture g of a sprite drawn as one 8x8 tile
static int SmallSpritePixels(int k, int g) {
  Ppu *ppu = g_zenv.ppu;
  int adr = ((sprite_oam_flags[k] & 1) ? ppu->objTileAdr2 : ppu->objTileAdr1) + Sprite_SingleSmallChr(k, g) * 16;
  int n = 0;
  for (int r = 0; r < 8; r++) {
    uint16 p01 = ppu->vram[(adr + r) & 0x7fff], p23 = ppu->vram[(adr + 8 + r) & 0x7fff];
    for (int bit = 0; bit < 8; bit++)
      n += HdFx_Pixel4bpp(p01, p23, bit) != 0;
  }
  return n;
}

// Animation clock of each sprite slot: it only advances on the game frames
// where the game moves that sprite (as Sprite_ReturnIfPaused: no frozen
// game, no stairs or transition, the sprite not paused). The HD animations
// tied to a sprite (lights, flickers, glows) use it instead of frame_counter,
// so they stop when the sprite stops (Bari's sparks while Link takes the
// stairs). Not in the saves: after a load only the phase changes
static uint32 g_sprite_clock[16];
static bool g_sprite_moving[16];  // the game moved it in the last frame

void HdFx_TickSpriteClocks(void) {
  for (int k = 0; k < 16; k++) {
    g_sprite_moving[k] = sprite_state[k] && !Sprite_ReturnIfPaused(k);
    g_sprite_clock[k] += g_sprite_moving[k];
  }
}

uint32 HdFx_SpriteClock(int k) {
  return (unsigned)k < 16 ? g_sprite_clock[k] : g_fx_frames;
}

static bool SpriteMoving(int k) {
  return (unsigned)k < 16 && g_sprite_moving[k];
}

// Flicker of the hobo's campfire (sprite k), in step with its flame: the
// game swaps two pictures every 8 frames (Sprite_Hobo_Fire); the light is
// strong with the tall one, weaker with the low one, and goes from one to
// the other in the first 3 frames of each picture. The picture is the one
// the sprite shows (it stays when the sprite is frozen)
float HdFx_CampfirePulse(int k) {
  int tall = SmallSpritePixels(k, 1) > SmallSpritePixels(k, 0) ? 1 : 0;
  int g = sprite_graphics[k] & 1, p = SpriteMoving(k) ? frame_counter & 7 : 7;
  float now = g == tall ? 1.0f : 0.72f, before = g == tall ? 0.72f : 1.0f;
  float w = p >= 2 ? 1.0f : (p + 1) / 3.0f;
  return before + (now - before) * w;
}

// The hobo's campfire under the bridge (sprite 0x2b, sprite_subtype2 2): a
// warm halo that flickers like a flame, drawn on the frame because in
// daylight the light of hd_light.c barely shows; behind the sprites
static void ApplyCampfireGlow(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y, int ext) {
  for (int k = 0; k < 16; k++) {
    if (sprite_type[k] != 0x2b || sprite_state[k] != 9 || sprite_subtype2[k] != 2)
      continue;
    float pulse = HdFx_CampfirePulse(k);
    // centred on the base of the flame, in the middle of the logs (the 16x16
    // block below, logs), as the light of hd_light.c
    float cx = (float)(((Sprite_GetX(k) + 4) & ~15) + 8 - cam_x + ext), cy = (float)(((Sprite_GetY(k) + 8) & ~15) + 5 - cam_y);
    float rx = 34 * (0.94f + 0.06f * pulse), ry = rx * 0.8f, a = 0.42f * pulse;
    // the logs are background tiles: the 16x16 block under the flame (screen
    // row 0 is background row 1); its brown pixels stay unlit, the grass not
    int logs[2] = { ((Sprite_GetX(k) + 4) & ~15) - cam_x + ext, ((Sprite_GetY(k) + 8) & ~15) - cam_y - 1 };
    AddGroundGlow(pixels, pitch, width, height, cx, cy, rx, ry, 0xff963c, a, logs);
  }
}

// ---------------------------------------------------------------------------
// 3. Raggi di luce e pulviscolo dalle finestre

static bool IsLightTile(const uint16 *light, uint16 v) {
  for (int i = 0; i < 16; i++)
    if (light[i] == v)
      return true;
  return false;
}

static bool IsFloorLightTile(uint16 v, int pal) {
  int t = v & 0x3ff;
  return ((v >> 10) & 7) == pal && (t == 0x144 || t == 0x145 || t == 0x154 || t == 0x155 || t == 0x176 || t == 0x12d);
}

typedef struct WindowShaft {
  uint16 x, y, w, h;  // zona di luce della finestra, in pixel nella stanza
  uint8 layer;        // 0 = BG2, 1 = BG1
  uint8 floor;        // 1 = luce sul pavimento: il fascio scende dall'alto fin li'
} WindowShaft;

enum { kMaxShafts = 8 };
static WindowShaft g_shafts[kMaxShafts];
static int g_num_shafts, g_shaft_room = -1, g_shaft_timer;

// Zones of one layer (window light, or floor light with pal when floor):
// each top-left corner without light on the left and above becomes a shaft
static void ScanShafts(int layer, bool floor, const uint16 *light, int pal) {
  const uint16 *tm = layer ? dung_bg1 : dung_bg2;
#define IS_ZONE(r, c) ((r) >= 0 && (c) >= 0 && (r) < 64 && (c) < 64 && \
    (floor ? IsFloorLightTile(tm[(r) * 64 + (c)], pal) : IsLightTile(light, tm[(r) * 64 + (c)])))
  int max_w = floor ? 16 : 8, min_h = floor ? 2 : 3;
  for (int row = 0; row < 64; row++) {
    for (int col = 0; col < 64; col++) {
      if ((floor && (tm[row * 64 + col] & 0x3ff) != 0x144) || !IS_ZONE(row, col) || IS_ZONE(row, col - 1) ||
          IS_ZONE(row - 1, col))
        continue;
      int w = 1, h = 1;
      while (w < max_w && IS_ZONE(row, col + w))
        w++;
      while (h < 16 && IS_ZONE(row + h, col))
        h++;
      if (w < 2 || h < min_h || g_num_shafts >= kMaxShafts)
        continue;
      WindowShaft *sh = &g_shafts[g_num_shafts++];
      sh->x = col * 8, sh->y = row * 8, sh->w = w * 8, sh->h = h * 8, sh->layer = layer, sh->floor = floor;
    }
  }
#undef IS_ZONE
}

// La luce di una finestra ("Window Light", oggetto 0x70 del terzo gruppo) e'
// una zona rettangolare di tile di luce, spesso tutti uguali: ogni zona
// (angolo in alto a sinistra senza luce a sinistra e sopra) diventa un fascio.
// BG1 moving on its own in this room (Trinexx's body is drawn on BG1, as are
// moving floors): its tiles are not the room's, some of them have the same
// numbers as the window light tiles and a shaft appeared on the boss. Once the
// BG1 - BG2 offset changes in a room, BG1 has no windows there
static int g_bg1_dx, g_bg1_dy, g_bg1_room = -1;
static bool g_bg1_moves;

static void TrackMovingBg1(int room) {
  int dx = BG1HOFS_copy2 - BG2HOFS_copy2, dy = BG1VOFS_copy2 - BG2VOFS_copy2;
  if (g_bg1_room != room) {
    g_bg1_room = room, g_bg1_moves = false;
    g_bg1_dx = dx, g_bg1_dy = dy;
  } else if (HdFx_DungeonPassing()) {
    g_bg1_dx = dx, g_bg1_dy = dy;  // passing between rooms: both layers scroll
  } else if ((dx != g_bg1_dx || dy != g_bg1_dy)) {
    g_bg1_moves = true;
  }
  // The room's layer effect already says BG1 moves by itself (2 scrolling
  // floors or walls, 4 Trinexx's body): before it moves (the start of the
  // fight, the ending scene where the body stays still) its tiles are not
  // windows either
  if (dung_hdr_collision_2 == 2 || dung_hdr_collision_2 == 4)
    g_bg1_moves = true;
}

static void ScanWindows() {
  g_num_shafts = 0;
  g_shaft_room = HdFx_LoadedRoom();
  const uint16 *src = Dungeon_GetObjectTiles(3, 0x70);
  uint16 light[16];
  for (int i = 0; i < 16; i++)
    light[i] = src[i];
  for (int layer = 0; layer < 2; layer++)
    if (layer == 0 || !g_bg1_moves)
      ScanShafts(layer, false, light, 0);
  // Luce sul pavimento (oggetto 0x70 + 1, es. Villaggio dei Ladroni): un
  // riquadro con l'angolo 0x144 in alto a sinistra, illuminato da sopra
  int pal = (Dungeon_GetObjectTiles(3, 0x71)[0] >> 10) & 7;
  for (int layer = 0; layer < 2; layer++)
    if (layer == 0 || !g_bg1_moves)
      ScanShafts(layer, true, light, pal);
}

// Brighter streaks of a light shaft, slowly flickering (rx: column in the shaft)
static inline float ShaftStreak(float rx, float t) {
  return 0.75f + 0.25f * sinf(rx * 0.55f + t * 3.0f) * sinf(rx * 0.21f - t * 2.0f);
}

// Dust floating in a light shaft: x + 0-w, y + 0-h in world coordinates
static void SpawnDust(float x, float y, int w, int h) {
  Particle *p = NewParticle();
  if (p) {
    p->kind = 1;
    p->x = x + Rand01() * w;
    p->y = y + Rand01() * h;
    p->vx = (Rand01() - 0.5f) * 0.08f;
    p->vy = (Rand01() - 0.5f) * 0.06f;
    p->life = 90 + (int)(Rand01() * 90);
  }
}

// Fascio verticale che scende dal soffitto e si posa sul riquadro di luce
// (x0, y0 sullo schermo, w x h pixel): dritto da nord a sud, piu' forte
// vicino al pavimento
static void ApplyFloorShaft(uint8 *pixels, int pitch, int width, int height, float x0, float y0, int w, int h,
                            float t, int spawn, int cam_x, int cam_y, int ext) {
  const int kTop = 72;  // altezza del fascio sopra il riquadro
  for (int dy = -kTop; dy < h; dy++) {
    int y = (int)y0 + dy;
    if (y < 0 || y >= height)
      continue;
    uint32 *row = (uint32 *)(pixels + y * pitch);
    // si accende scendendo, pieno sul riquadro e sfuma sul bordo basso
    float fall = dy < 0 ? powf((float)(dy + kTop) / kTop, 1.5f) : 1.0f - IntMax(0, dy - (h - 6)) / 6.0f;
    for (int dx = -6; dx < w + 6; dx++) {
      float rx = (float)dx;
      float edge = rx < 0 ? 1.0f + rx / 6.0f : rx > w ? 1.0f - (rx - w) / 6.0f : 1.0f;
      if (edge <= 0)
        continue;
      int x = (int)x0 + dx;
      if (x < 0 || x >= width || IsHud(row[x]))
        continue;
      float streak = ShaftStreak(rx, t);
      AddColor(&row[x], 255, 240, 205, (dy < 0 ? 0.24f : 0.12f) * fall * edge * streak);
    }
  }
  for (int s = 0; s < spawn; s++)
    if (Rand01() < 0.10f)
      SpawnDust(x0 - ext + cam_x, y0 + cam_y - kTop + 8, w, kTop + h - 16);
}

static void ApplyWindowRays(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y, int ext, int spawn) {
  int room = HdFx_LoadedRoom();
  bool moved = g_bg1_moves;
  TrackMovingBg1(room);
  if (g_shaft_room != room || --g_shaft_timer <= 0 || moved != g_bg1_moves) {
    ScanWindows();
    g_shaft_timer = 30;
  }
  float t = g_fx_frames * 0.02f;
  for (int i = 0; i < g_num_shafts; i++) {
    WindowShaft *sh = &g_shafts[i];
    // posizione sullo schermo con lo scorrimento del layer su cui sta la luce
    int hs = (sh->layer ? BG1HOFS_copy2 : BG2HOFS_copy2) + (cam_x - BG2HOFS_copy2);
    int vs = (sh->layer ? BG1VOFS_copy2 : BG2VOFS_copy2) + (cam_y - BG2VOFS_copy2);
    float x0 = sh->x - (hs & 0x1ff) + ext, y0 = sh->y - (vs & 0x1ff);
    int kW = sh->w, kLen = sh->h + 40;
    if (sh->floor) {
      ApplyFloorShaft(pixels, pitch, width, height, x0, y0, kW, sh->h, t, spawn, cam_x, cam_y, ext);
      continue;
    }
    for (int dy = 0; dy < kLen; dy++) {
      int y = (int)y0 + dy;
      if (y < 0 || y >= height)
        continue;
      uint32 *row = (uint32 *)(pixels + y * pitch);
      // entra piano dall'alto e si spegne sotto la zona di luce originale
      float fall = IntMin(dy, 8) / 8.0f * powf(1.0f - (float)dy / kLen, 0.8f);
      // il fascio si allarga un po' verso il basso e pende leggermente
      float skew = dy * 0.12f, spread = dy * 0.10f;
      for (int dx = -8; dx < kW + 8 + (int)skew; dx++) {
        float rx = dx - skew;
        float edge = 1.0f;
        if (rx < -spread * 0.5f || rx > kW + spread * 0.5f) {
          float d = rx < 0 ? -spread * 0.5f - rx : rx - kW - spread * 0.5f;
          edge = 1.0f - d / 6.0f;
          if (edge <= 0)
            continue;
        }
        int x = (int)x0 + dx;
        if (x < 0 || x >= width || IsHud(row[x]))
          continue;
        // strisce di luce piu' intense che tremolano lentamente
        float streak = ShaftStreak(rx, t);
        AddColor(&row[x], 255, 240, 205, 0.26f * fall * edge * streak);
      }
    }
    // pulviscolo che fluttua nel fascio (in coordinate del mondo)
    for (int s = 0; s < spawn; s++)
      if (Rand01() < 0.10f)
        SpawnDust(x0 - ext + cam_x, y0 + cam_y + 8, kW, kLen - 16);
  }
}

// ---------------------------------------------------------------------------
// 5. Bagliore a raggi quando Link solleva un oggetto ricevuto

static void ApplyItemGlow(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y, int ext) {
  // Pulling the Master Sword: the ceremony (0x35) and the sword Link holds up
  // (0x22, item 0x01) are there together for about 130 frames; one glow only,
  // the held sword's, which stays after the ceremony ends (two overlapping
  // glows, then a jump in place and size)
  bool held = false;
  for (int k = 0; k < kAncilla_Slots; k++)
    held |= ancilla_type[k] == 0x22;
  for (int k = 0; k < kAncilla_Slots; k++) {
    int type = ancilla_type[k];
    // oggetto ricevuto (anche i medaglioni quando Link li solleva) e Spada
    // Suprema; non a terra (0x29: dopo il boss c'e' gia', invisibile, finche'
    // non si prende il portacuore) ne' il cristallo che sale (0x3e)
    if (type != 0x22 && type != 0x35)
      continue;
    if (type == 0x35 && held)
      continue;
    // Centro dell'oggetto come lo disegna il gioco (Ancilla_ReceiveItem_Draw):
    // largo 16 pixel, oppure 8 (spade, bacchette...) se kReceiveItem_Tab1 e' 0;
    // alto 16; gli sprite compaiono una riga sotto la loro coordinata.
    int item = ancilla_item_to_link[k];
    // portacuori e pezzi di cuore: niente raggi, solo per gli oggetti veri
    if (type == 0x22 && (item == 0x17 || item == 0x26 || item == 0x3e || item == 0x3f))
      continue;
    float half_w = (type == 0x35 || (item < 76 && kReceiveItem_Tab1[item])) ? 8.0f : 4.0f;
    float cx = Ancilla_GetX(k) + half_w - cam_x + ext;
    float cy = Ancilla_GetY(k) + 9 - cam_y;
    bool milestone = type == 0x22 && (item == 0x20 || (item >= 0x37 && item <= 0x39));
    bool master_sword = type == 0x22 && item == 0x01;  // as large as the ceremony's
    float big = (type == 0x22 && !milestone && !master_sword) ? 1.0f : 1.5f;
    float radius = 52 * big;
    float rot = g_fx_frames * 0.03f;
    int x0 = IntMax((int)(cx - radius), 0), x1 = IntMin((int)(cx + radius), width - 1);
    int y0 = IntMax((int)(cy - radius), 0), y1 = IntMin((int)(cy + radius), height - 1);
    for (int y = y0; y <= y1; y++) {
      uint32 *row = (uint32 *)(pixels + y * pitch);
      for (int x = x0; x <= x1; x++) {
        if (HdFx_IsHudOrSprite(row[x]))
          continue;  // i raggi stanno dietro a Link e all'oggetto
        float dx = x - cx, dy = y - cy;
        float d = sqrtf(dx * dx + dy * dy) / radius;
        if (d >= 1.0f)
          continue;
        float a = atan2f(dy, dx);
        float ray = powf(fabsf(cosf(a * 4.0f + rot)), 12.0f);
        float core = (1.0f - d) * (1.0f - d);
        float v = (ray * 0.9f + core * 0.5f) * (1.0f - d);
        AddColor(&row[x], 255, 235, 160, v * 0.75f);
      }
    }
  }
}

// Scena della fanciulla (Module07_18_RescuedMaiden): la stanza e' svuotata
// con la casella 0x1ec e il cristallo grande e' un riquadro di caselle 0x1f80
// di BG1 (disegnate dal motore poliedrico) in uno dei posti di kCrystal_Tab0
static bool CrystalCutsceneOn(void) {
  static const uint16 kCrystalPos[3] = { 0x1618, 0x1658, 0x658 };
  if (!player_is_indoors || dung_bg1[0] != 0x1ec)
    return false;
  for (int i = 0; i < 3; i++)
    if (dung_bg1[kCrystalPos[i] >> 1] == 0x1f80)
      return true;
  return false;
}

// Trinexx's body (sprite 0xcb) is drawn by the game on BG1, which in its room
// holds nothing else: for the Four Swords shader it was ground and got the
// still brush strokes of the floor while the body moved over them. While
// Trinexx is there its BG1 pixels (layer 0) count as a sprite (layer 4), like
// its heads
static int TrinexxSlot(void) {  // -1: it is not here
  if (player_is_indoors)
    for (int k = 0; k < 16; k++)
      if (sprite_state[k] && sprite_type[k] == 0xcb)
        return k;
  return -1;
}

static void TrinexxBodyAsSprite(uint8 *pixels, int pitch, int width, int height) {
  if (TrinexxSlot() < 0)
    return;
  for (int y = 0; y < height; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    for (int x = 0; x < width; x++)
      if ((row[x] >> 24) == 0)
        row[x] = (row[x] & 0x00ffffff) | 4u << 24;
  }
}

// Il cristallo dei labirinti (a terra, sollevato da Link e mentre sale) e i
// tre medaglioni dei primi labirinti restano come li disegna il gioco: i loro
// pixel passano al layer 2 (HUD), che lo shader Four Swords non tocca. Lo
// sprite e' 16x16 una riga sotto la coordinata
static void KeepCrystalUnpainted(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y, int ext) {
  if (CrystalCutsceneOn()) {
    // sfondo nero e cristallo come li disegna il gioco; Link e la fanciulla
    // restano dipinti
    for (int y = 0; y < height; y++) {
      uint32 *row = (uint32 *)(pixels + y * pitch);
      for (int x = 0; x < width; x++)
        if (!IsSprite(row[x]))
          row[x] = (row[x] & 0x00ffffff) | 2u << 24;
    }
    return;
  }
  for (int k = 0; k < kAncilla_Slots; k++) {
    int type = ancilla_type[k];
    int item = ancilla_item_to_link[k];  // 0x20 cristallo, 0x37-0x39 medaglioni
    if (!((type == 0x22 || type == 0x29) && (item == 0x20 || (item >= 0x37 && item <= 0x39))) && type != 0x3e)
      continue;
    // a terra si disegna solo dopo il boss (Ancilla29_MilestoneItemReceipt):
    // prima e' invisibile e Link ci puo' passare sopra
    if (type == 0x29 && (!(dung_savegame_state_bits & 0x8000) || byte_7E04C2 != 0))
      continue;
    int lift = type == 0x29 ? (int8)ancilla_z[k] : 0;
    int sx = Ancilla_GetX(k) - cam_x + ext;
    int sy = Ancilla_GetY(k) + 1 - lift - cam_y;
    for (int y = IntMax(sy, 0); y < IntMin(sy + 16, height); y++) {
      uint32 *row = (uint32 *)(pixels + y * pitch);
      for (int x = IntMax(sx, 0); x < IntMin(sx + 16, width); x++)
        if (IsSprite(row[x]))
          row[x] = (row[x] & 0x00ffffff) | 2u << 24;
    }
  }
}

// ---------------------------------------------------------------------------
// 8. Pioggia piu' fitta con spruzzi e lampi che illuminano la scena

typedef struct RainDrop {
  float x, y, speed, len;
  float land;  // screen y where the drop hits the ground (splash)
} RainDrop;

enum { kNumDrops = 220 };
static RainDrop g_drops[kNumDrops];
static bool g_drops_init;
static float g_flash;
static bool g_flash_rise;

// It rains in outdoor area si (with the world bit), whatever draws the rain
// (the game's layer or the improved rain)
bool HdFx_IsRainingInArea(int si) {
  if (si == 0x70)
    return !(save_ow_event_info[0x70] & 0x20);  // Malapalude
  // Prima del salvataggio di Zelda piove nel Mondo della Luce, tranne dove ci
  // sono le nuvole del Monte Morte
  if (sram_progress_indicator >= 2 || (si & 0x40))
    return false;
  // Death Mountain reached in the prologue keeps the rain layer of the area
  // it came from (continuous world): it rains there too
  return (si != 3 && si != 5 && si != 7) || overlay_index == 0x9f;
}

// FxRain, off as soon as the zoom makes the picture larger (as the HD water):
// the game's own rain and lightning show instead
bool HdFx_RainOn(void) {
  return g_config.fx_rain && !HdZoom_Big();
}

// in the old world's area during the mirror and warp tiles, as the game's
// rain layer (it comes with the new world)
static bool IsRaining(int mod) {
  int si = BYTE(overworld_screen_index);
  if (HdWorld_WarpShowsOldWorld())
    si ^= 0x40;
  return mod == 9 && HdFx_IsRainingInArea(si);
}

// Acqua: i pixel del fondale che cadono su caselle d'acqua (profonda 0x08,
// bassa 0x09) vengono marcati con il layer 7, cosi' lo shader sa dove non
// mettere le pennellate (in Four Swords l'acqua non le ha).
enum { kLayerWater = 7 };

// Aree in cui lo sfondo e' il cielo con il panorama sotto le nuvole: la
// Montagna della Morte (chiara e oscura) e la Piramide
bool HdFx_IsBackdropArea(int a) {
  int sc = a & 0x3f;
  return a >= 0 && a < 0x80 && (sc == 0x03 || sc == 0x05 || sc == 0x07 || a == 0x5b);
}

static bool IsBackdropScene(void) {
  return HdFx_IsBackdropArea(BYTE(overworld_screen_index));
}

// Montagna della Morte (chiara e oscura): le nuvole sotto i dirupi sono
// caselle del terreno con la palette 3. Come l'acqua non hanno pennellate
// (lo shader le dipingerebbe come terra); vale anche per le immagini delle
// aree vicine (hd_world.c)
static bool IsMountainScene(void) {
  int a = BYTE(overworld_screen_index), sc = a & 0x3f;
  return a < 0x80 && (sc == 0x03 || sc == 0x05 || sc == 0x07);
}

// Colore v della casella e (della mappa) sulla montagna: le caselle con la
// palette 3 sono il bordo delle nuvole (tutta la casella); in quelle con la
// palette 7 l'interno delle nuvole sono solo i due rosa (colori 13 e 15), gli
// altri colori sono ponti, pilastri e dirupi. Nel Mondo delle Tenebre le
// nuvole grigie sono le stesse caselle dell'interno (0x165, 0x175) con la
// palette 4, e il loro bordo (l'ombra) sono le caselle del bordo rosa
// (0x1c6-0x1cd) con la palette 7, tutta la casella
static bool IsGreyCloudBorder(uint16 e) {
  int t = e & 0x3ff;
  return (e >> 10 & 7) == 7 && t >= 0x1c6 && t <= 0x1cd;
}

bool HdFx_IsCloudTile(uint16 e) {
  int pal = e >> 10 & 7, t = e & 0x3ff;
  return pal == 3 || pal == 7 || (pal == 4 && (t == 0x165 || t == 0x175));
}

bool HdFx_IsCloudColor(uint16 e, int v) {
  int pal = e >> 10 & 7;
  return HdFx_IsCloudTile(e) && (pal == 3 || IsGreyCloudBorder(e) || v == 13 || v == 15);
}

// Pixel di nuvola nella riga row della casella e della mappa (bit 7 = primo
// pixel a sinistra), letti dalla grafica in VRAM come fa la PPU
static uint8 CloudRowMask(uint16 e, int row) {
  int pal = e >> 10 & 7;
  if (pal == 3)
    return 0xff;
  if (!HdFx_IsCloudTile(e))
    return 0;
  Ppu *ppu = g_zenv.ppu;
  const uint16 *t = &ppu->vram[(ppu->bgLayer[1].tileAdr + (e & 0x3ff) * 16) & 0x7fff];
  int rr = (e & 0x8000) ? 7 - row : row;
  uint16 p01 = t[rr], p23 = t[rr + 8];
  uint8 mask = 0;
  for (int col = 0; col < 8; col++) {
    int bit = (e & 0x4000) ? col : 7 - col;
    int v = HdFx_Pixel4bpp(p01, p23, bit);
    if (HdFx_IsCloudColor(e, v))
      mask |= 0x80 >> col;
  }
  return mask;
}

int HdFx_SceneModule(void) {
  int m = main_module_index, sub = submodule_index;
  if (m == 14) {
    // inventario (1), dialoghi (2) e menu salva/esci (11) si aprono sopra il
    // gioco, che resta sotto
    if (sub == 1 || sub == 2 || sub == 11)
      return saved_module_for_menu;
    // pozioni (4 rossa, 8 verde, 9 blu e d'oro) e preghiera nel deserto (5):
    // il gioco resta in vista mentre si riempiono cuori e magia (prima
    // sparivano acqua, shader, luci e particelle per tutta la ricarica)
    if (sub == 4 || sub == 5 || sub == 8 || sub == 9)
      return saved_module_for_menu;
    // Ocarina: prima (0) il mondo si scurisce, dalla fase 7 l'area di arrivo
    // e' gia' caricata e compare, poi scende l'uccello. In mezzo c'e' la mappa
    if (sub == 10 && (overworld_map_state == 0 || overworld_map_state >= 7))
      return 9;
    // mappa del mondo: nella fase 0 il mondo si scurisce ancora sotto
    if (sub == 7 && overworld_map_state == 0)
      return saved_module_for_menu;
    // mappa del labirinto: il labirinto si scurisce (0) e, alla chiusura, si
    // ricarica e si riaccende (dalla fase 6)
    if (sub == 3 && (overworld_map_state == 0 || overworld_map_state >= 6))
      return saved_module_for_menu;
    // modern dungeon map: the frame of the game stays behind the panel the
    // whole time, as under the item menu (none after loading a state saved
    // with the map open: black)
    if (sub == 3 && HdInv_MapHasGame())
      return saved_module_for_menu;
    return 14;
  }
  // cerchio che si chiude (15) o si riapre (16): la scena dentro o fuori
  if (m == 15 || m == 16)
    return player_is_indoors ? 7 : 9;
  // caduta all'ingresso di un labirinto (Module11: buche all'aperto, Link preso
  // dalla Mano): nelle fasi 0-1 si scurisce ancora la scena di prima, dalla
  // fase 3 la stanza nuova e' gia' caricata e si vede mentre Link cade
  if (m == 17)
    return subsubmodule_index >= 3 || player_is_indoors ? 7 : 9;
  // vittoria su un boss (19 pendente, 22 cristallo): la stanza resta in vista
  // mentre si riempiono cuori e magia, Link gira e lo schermo si scurisce
  if ((m == 19 || m == 22) && player_is_indoors)
    return 7;
  // Salva ed esci (23): il gioco si scurisce fermo
  if (m == 23)
    return player_is_indoors ? 7 : 9;
  // Agahnim beaten (21): the mirror takes Link to the Pyramid, where Agahnim
  // speaks and Link spins with the HUD on screen (the wave: InAgahnimWave)
  if (m == 21)
    return player_is_indoors ? 7 : BYTE(overworld_screen_index) >= 0x80 ? 11 : 9;
  // Ganon leaves Agahnim (24): his room until it has faded out (states 0-2;
  // the game already sets player_is_indoors = 0 in state 1), then the
  // Pyramid where the bat crashes (3-4 load it with the screen off)
  if (m == 24)
    return overworld_map_state <= 2 ? 7 : 9;
  // Triforce room (25): up to state 2 the room Link leaves is still on the
  // screen with the HUD, breaking up in the mosaic and fading out; state 2
  // then turns the screen off and loads the Triforce room (no HUD there)
  if (m == 25 && subsubmodule_index <= 2)
    return player_is_indoors ? 7 : 9;
  // morte di Link (18): finche' si vede il mondo e' la scena di prima
  if (HdFx_DeathShowsWorld())
    return saved_module_for_menu;
  // (transizione dello specchio, 9/35 e 9/44: le aggiunte HD restano e
  // seguono onda e bianco del gioco, HdWorld_WarpPost in hd_world.c)
  return m;
}

// The game runs the dungeon room on the screen: module 7, or Ganon leaving
// Agahnim (24) while his room is still shown (HdFx_SceneModule: states 0-2;
// from state 1 the game already says player_is_indoors = 0). The room below
// the pits and the sky under Ganon's Tower vanished as soon as Agahnim died.
// Same for the mirror wave after the first Agahnim (21) while his room is
// shown (indoors): the land under the tower turned flat blue
bool HdFx_DungeonRoomRuns(void) {
  int m = main_module_index;
  return m == 7 || ((m == 24 || m == 21 || m == 25) && HdFx_SceneModule() == 7);
}

// Morte di Link (modulo 18): il mondo resta sullo schermo mentre Link cade e
// il cerchio si chiude, poi il gioco spegne BG1 e BG2 (TM, schermo rosso e
// nero) e li riaccende quando la fata lo rianima. Shader, effetti, schermo
// largo e mondo continuo seguono il mondo: niente salti
bool HdFx_DeathShowsWorld(void) {
  return main_module_index == 18 && (TM_copy & 3) != 0;
}

bool HdFx_LiveOverworld(void) {
  return main_module_index == 9 && submodule_index == 0;
}

// The game running outdoors, in an area of the world or in a special outdoor
// area (module 11: Zora's waterfall, the Master Sword's wood...)
bool HdFx_LiveOutdoors(void) {
  return (main_module_index == 9 || main_module_index == 11) && submodule_index == 0;
}

bool HdFx_GameLoaded(void) {
  return main_module_index > 5 && main_module_index != 20;
}

bool HdFx_DungeonPassing(void) {
  return main_module_index == 7 && submodule_index != 0;
}

int g_hd_loaded_room = -1;
int g_hd_screen_bri = 15;

int HdFx_LoadedRoom(void) {
  // a gioco fermo e' sempre la stanza attuale: si ricorda anche dopo aver
  // caricato una partita (savestate), quando Dungeon_LoadRoom non e' ancora
  // passato. Le scale (7/14) cambiano dungeon_room_index subito ma caricano la
  // stanza nuova solo col nero, un centinaio di fotogrammi dopo
  if (!HdFx_DungeonPassing() || g_hd_loaded_room < 0)
    g_hd_loaded_room = dungeon_room_index;
  return g_hd_loaded_room;
}

// Warp door: Link and the camera moved by (dx, dy) next to the room he goes
// to, while the room left (still loaded) is on the screen until the scroll
// ends: its world goes along with them (see HdFx_WarpShift)
static int g_warp_room = -1, g_warp_dx, g_warp_dy;

void HdFx_WarpShift(int dx, int dy) {
  g_warp_room = HdFx_LoadedRoom(), g_warp_dx = dx, g_warp_dy = dy;
  HdLight_ShiftKept(dx, dy);
  ZeldaSeamWarpShift(dx, dy);
}

void HdFx_RoomOrigin(int room, int *ox, int *oy) {
  *ox = (room & 15) << 9, *oy = (room >> 4 & 0x1f) << 9;
  if (!HdFx_DungeonPassing())
    g_warp_room = -1;
  else if (room == g_warp_room)
    *ox += g_warp_dx, *oy += g_warp_dy;
}

bool HdFx_RoomScroll(void) {
  return main_module_index == 7 && (submodule_index == 1 || submodule_index == 2);
}

// Allagamento della diga: l'acqua del piano di sopra si vede solo dentro la
// finestra (per riga sinistra e destra in hdma_table_dynamic) che scende.
// Con lo schermo alto 240 righe la PPU usa la tabella anche per le righe
// 225-239 (AdjustWaterHDMAWindow e FloodDam_PrepFloodHDMA la riempiono fino
// a 240): leggendo solo fino alla 224 l'acqua della diga restava quella del
// gioco nelle ultime righe, in basso
static bool HdFx_FloodWindowShows(int sx, int sy) {
  sy = sy < 0 ? 0 : sy > 239 ? 239 : sy;
  sx = sx < 0 ? 0 : sx > 255 ? 255 : sx;
  uint16 v = hdma_table_dynamic[sy];
  return sx >= (v & 0xff) && sx <= (v >> 8);
}

void HdFx_MarkWater(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y) {
  // anche durante il cerchio di transizione e l'arrivo con l'Ocarina:
  // altrimenti lo shader dipingerebbe l'acqua per qualche fotogramma
  // 11: aree speciali all'aperto (Dominio di Zora, bosco della Spada Suprema...)
  int mod;
  if (!HdFx_InGameplay(&mod))
    return;
  // sulla Montagna della Morte e alla Piramide il vuoto oltre i dirupi e'
  // "acqua profonda" per il gioco, ma sullo schermo e' il cielo: lo sfondo
  // resta sfondo (HdFx_MarkBackdrop), invece di diventare acqua a blocchi
  bool sky = mod == 9 && IsBackdropScene();
  bool mountain = mod == 9 && IsMountainScene();
  int ext = (width - 256) / 2;
  // piano di sopra solo nello schermo secondario, sommato in trasparenza al
  // pavimento (stanza della diga): i suoi pixel risultano del pavimento (BG2)
  bool bg1_sub = mod == 7 && (TS_copy & 1) && !(TM_copy & 1);
  // (non nel cerchio che si apre o si chiude: la finestra e' il cerchio, e
  // dopo lo specchio l'acqua HD arrivava solo alla fine)
  bool iris = main_module_index == 15 || main_module_index == 16 || (main_module_index == 7 && submodule_index == 15);
  bool flood_win = mod == 7 && !iris && (TSW_copy & 1) && (W12SEL_copy & 2);
  // leva della diga appena tirata (RoomTag_WaterGate): finestra e allagamento
  // sono gia' accesi, ma la tabella della finestra la prepara
  // FloodDam_PrepFloodHDMA solo dal fotogramma dopo. Per questo fotogramma come
  // prima della leva (tutto il canale diventava acqua per un attimo)
  bool gate_start = main_module_index == 7 && submodule_index == 13 && subsubmodule_index == 0;
  if (gate_start)
    flood_win = false;
  // leva che svuota la vasca (Module07_0B): le caselle della scala sul
  // pavimento restano acqua per il gioco fino alla fine, l'acqua si vede
  // solo dentro la finestra che si stringe
  bool draining = main_module_index == 7 && submodule_index == 11;
  for (int layer = 0; layer < 2; layer++) {
    // all'aperto conta solo il terreno (BG2); nei labirinti anche il piano di sopra (BG1)
    if (layer == 0 && mod != 7)
      continue;
    int cam_x = (layer ? BG2HOFS_copy2 : BG1HOFS_copy2) + bias_x;
    // (screen row 0 is background row 1, as in HdWorld_Composite)
    int cam_y = (layer ? BG2VOFS_copy2 : BG1VOFS_copy2) + bias_y + 1;
    int x0 = (cam_x - ext) & ~7, y0 = cam_y & ~7;
    for (int wy = y0; wy < cam_y + height; wy += 8) {
      for (int wx = x0; wx < cam_x - ext + width; wx += 8) {
        uint8 attr;
        uint16 cloud_e = 0;  // casella della mappa, se puo' contenere nuvole
        bool flood = false;
        int shown;
        if (mod == 7) {
          int pos = HdWater_DungPos(wx, wy);
          // acqua della chiusa: per il gioco le caselle non cambiano
          flood = !layer && !gate_start && HdWater_IsFlood(pos);
          attr = flood ? 0x08 : HdWater_DungAttr(pos + (layer ? 0 : 0x1000), wx, wy);
        } else if (HdWorld_Active() && (HdWorld_BackgroundFromImages() || !HdWorld_InsideCurrentArea(wx, wy)))
          continue;  // fondale dalle immagini delle aree, con l'acqua gia' segnata; nel
                     // passaggio la mappa del gioco e' ancora quella dell'area vecchia
        else if ((shown = HdFx_OwShownEntry(wx, wy)) >= 0)
          attr = GetMap8toTileAttr()[shown & 0x1ff];
        else {
          attr = Overworld_GetTileAttributeAtLocation((uint16)wx >> 3, (uint16)wy);
          if (mountain) {
            uint16 e = Overworld_GetMap8AtLocation((uint16)wx >> 3, (uint16)wy);
            if (HdFx_IsCloudTile(e))
              cloud_e = e;
            // the sky as a pit (Overworld_IsSkyPit) is drawn as the game's tile
            if (attr == 0x20 && Overworld_IsSkyPit((uint16)wx, (uint16)wy, e))
              attr = GetMap8toTileAttr()[e & 0x1ff];
          }
        }
        bool water = HdWater_IsWaterAttr(attr);
        // vasche blu nelle case: solo i pixel blu dell'interno
        bool tub = mod == 7 && layer && !water && HdWater_IsTubCell(HdWater_DungPos(wx, wy));
        water |= tub;
        // acqua congelata (hd_burn.c): per il gioco e' ghiaccio (0x0f), ma sotto
        // le lastre (HdFx_FrozenWater) si disegna l'acqua
        if (attr == 0x0f && HdFx_OutdoorScene(mod) && HdBurn_IsFrozenAt((uint16)wx, (uint16)wy))
          water = true;
        if (!water && !cloud_e)
          continue;
        for (int y = wy - cam_y; y < wy - cam_y + 8; y++) {
          if (y < 0 || y >= height)
            continue;
          uint32 *row = (uint32 *)(pixels + y * pitch);
          uint8 mask = water ? 0xff : CloudRowMask(cloud_e, (y + cam_y) & 7);
          for (int x = wx - cam_x + ext; x < wx - cam_x + ext + 8; x++) {
            if (x < 0 || x >= width || !(mask & 0x80 >> ((x - ext + cam_x) & 7)))
              continue;
            // anche l'acqua del piano di sopra che si accende con la leva
            // (Palazzo della Palude): si vede solo dentro la finestra, prima
            // una colonna stretta sotto la bocca, poi tutta la vasca
            if ((flood || !layer || draining) && flood_win && !HdFx_FloodWindowShows(x - ext, y))
              continue;
            uint32 l = row[x] >> 24;
            // solo il fondale del layer giusto: HUD (2) e personaggi (4, 6) restano
            if (tub && (l != 1 || !HdWater_IsTubColor(row[x])))
              continue;
            if (l == (uint32)(layer ? 1 : 0) || (layer && l == 5 && !sky) || (!layer && bg1_sub && (l == 1 || l == 5)))
              row[x] = (row[x] & 0x00ffffff) | (uint32)kLayerWater << 24;
          }
        }
      }
    }
  }
}

// Bianco del lampo in corso (0 se non c'e'), solo mentre si vede il gioco
float HdFx_LightningWhite(void) {
  int mod;
  return g_flash >= 0.02f && HdFx_InGameplay(&mod) ? g_flash : 0.0f;
}

// All'aperto con il sole: niente pioggia, niente nebbia del Bosco Perduto
// o della Foresta Maledetta, niente nuvole del Monte della Morte (chiaro e
// oscuro); delle aree speciali solo la Spada Suprema e la cascata di Zora.
bool HdFx_SunnyOutdoors(void) {
  int mod;
  // Anche mentre si carica l'esterno e il cerchio si apre o si chiude
  // all'aperto (uscendo da una casa, entrandoci): altrimenti le nuvole
  // comparirebbero di colpo un attimo dopo
  // Anche con l'Ocarina: mentre il mondo si scurisce e mentre l'area di
  // arrivo compare e scende l'uccello (HdFx_SceneModule)
  bool iris = (main_module_index == 8 || main_module_index == 15 || main_module_index == 16) && !player_is_indoors;
  bool flute = main_module_index == 14 && submodule_index == 10 && HdFx_SceneModule() == 9;
  if (iris || flute)
    mod = 9;
  else if (!HdFx_InGameplay(&mod) || !HdFx_OutdoorScene(mod))
    return false;
  // the Triforce room is a room of its own, not under the sky
  if (main_module_index == 25)
    return false;
  if (IsRaining(mod))
    return false;
  int si = BYTE(overworld_screen_index);
  // Special areas: the Master Sword's wood and Zora's waterfall are in the
  // open (in the sun once it no longer rains in the Light World); not under
  // the bridge (also area 0x80, entered from 0x2d: its view starts at x 0x100)
  if (si >= 0x80)
    return sram_progress_indicator >= 2 && !(si == 0x80 && ow_scroll_vars0.xstart == 0x100);
  switch (si) {
  case 0x00: case 0x03: case 0x05: case 0x07:
  case 0x40: case 0x43: case 0x45: case 0x47:
    return false;
  }
  return true;
}

static void ApplyRain(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y, int ext,
                      int steps) {
  if (!g_drops_init) {
    for (int i = 0; i < kNumDrops; i++) {
      RainDrop *d = &g_drops[i];
      d->land = Rand01() * height, d->y = d->land * Rand01();
      d->x = Rand01() * width + (d->land - d->y) * 0.35f;
      d->speed = 4.5f + Rand01() * 2.5f, d->len = 6 + Rand01() * 5;
    }
    g_drops_init = true;
  }
  for (int i = 0; i < kNumDrops; i++) {
    RainDrop *d = &g_drops[i];
    for (int s = 0; s < steps; s++) {
      d->y += d->speed, d->x -= d->speed * 0.35f;
      // every drop falls to its own point of the ground and splashes there,
      // where its head touches it; then it starts again from the top
      if (d->y >= d->land) {
        float over = d->y - d->land;
        // a splash of an earlier step of this draw is already that much older
        int age = steps - 1 - s;
        Particle *p = age < 14 ? NewParticle() : NULL;
        if (p) {
          p->kind = 2;
          p->x = d->x + over * 0.35f - ext + cam_x, p->y = d->land + cam_y;
          p->life = 14, p->age = (uint16)age;
        }
        // the point of the ground is chosen first, even over the whole
        // screen; the drop starts above it, to the right by its slant
        d->y = -Rand01() * 20, d->land = Rand01() * height;
        d->x = Rand01() * width + (d->land - d->y) * 0.35f;
      }
    }
    for (int j = 0; j < (int)d->len; j++) {
      int x = (int)(d->x + j * 0.35f), y = (int)(d->y - j);
      if (x < 0 || y < 0 || x >= width || y >= height)
        continue;
      uint32 *c = (uint32 *)(pixels + y * pitch) + x;
      if (!IsHud(*c)) {
        // la goccia schiarisce verso un azzurro chiaro: si vede su ogni fondo
        float k = 0.62f * (1.0f - (float)j / d->len);
        *c = HdFx_MixRgb(*c, 205, 220, 245, k);
        MarkSharp(c);
      }
    }
  }
}

static void StepLightning(int steps) {
  // Meno flash GBA: the flash follows the GBA's times (GbaFlash_RainStep): on
  // at frame 3 with the thunder and at 92, full while its level goes from 31
  // down to 16 (30 frames), then out by 16 -> 10 (12 frames)
  if (enhanced_features0 & kFeatures0_DimFlashesGba) {
    int lv = GbaFlash_RainLevel();
    g_flash = (IntMin(lv, 16) - 10) / 6.0f;
    if (g_flash < 0)
      g_flash = 0;
    g_flash_rise = false;
    return;
  }
  // As the SNES (OverworldOverlay_HandleRain): three flashes in each cycle of
  // 256 frames, where the game's ones start: at 3 and 88 short (2 frames on
  // the SNES) and at 36 the long one with the thunder (8 frames). Each comes
  // on in a few frames and goes out softly. Worked out from frame_counter, as
  // the thunder: always in step with it, also after a rewind or a quick load
  static const struct { uint8 start, rise, hold; float fall; } kFlashes[3] = {
    { 3, 2, 0, 0.85f }, { 36, 4, 4, 0.95f }, { 88, 2, 0, 0.85f },
  };
  (void)steps;
  float f = 0;
  for (int i = 0; i < 3; i++) {
    int t = (uint8)(frame_counter - kFlashes[i].start), r = kFlashes[i].rise;
    float v = t < r ? (t + 1) / (float)r :
              t < r + kFlashes[i].hold ? 1.0f : powf(kFlashes[i].fall, (float)(t - r - kFlashes[i].hold + 1));
    if (v > f)
      f = v;
  }
  // Fewer flashes (VC): as faint as the VC's flash, which adds 2 instead of
  // 14 to the colours (Filter_Majorly_Whiten_Color)
  if (enhanced_features0 & kFeatures0_DimFlashes)
    f *= 2.0f / 14.0f;
  g_flash = f, g_flash_rise = false;
}

// Lo schiarimento del lampo va dopo l'acqua HD (hd_water.c) e le lastre di
// ghiaccio: fatto prima, l'acqua HD si disegnava sopra a un fondale gia'
// schiarito e nel lampeggio si vedeva l'acqua del gioco sotto
void HdFx_Lightning(uint8 *pixels, int pitch, int width, int height) {
  int mod;
  if (g_flash < 0.02f || !HdFx_InGameplay(&mod))
    return;
  for (int y = 0; y < height; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    for (int x = 0; x < width; x++) {
      if (IsHud(row[x]))
        continue;
      row[x] = HdFx_MixRgb(row[x], 235, 240, 255, g_flash * 0.40f);
    }
  }
}

// Improved rain replaces the game's drops. The game's rain layer (overlay
// 0x9f on BG1 of the sub screen) is dark grey (colour 1) with drops and
// splashes drawn in colours 2-4; half added to the scene it darkens the storm
// (and added in full it makes the lightning). While the PPU draws and the
// continuous world composites the layer (HdWorld_Composite reads it from
// VRAM), every drawn pixel of its tiles becomes colour 1: the storm stays as
// dark and the flashes as bright, only our drops fall (ApplyRain).
enum { kRainMaxChars = 64 };
static uint16 g_rain_chr[kRainMaxChars], g_rain_saved[kRainMaxChars][16];
static int g_rain_num_chr;
static bool g_rain_flat;  // this frame the layer was flattened (HdFx_RainFlat)

bool HdFx_RainFlat(void) {
  return g_rain_flat;
}

void HdFx_RainBeforeRender(Ppu *ppu) {
  g_rain_num_chr = 0;
  g_rain_flat = false;
  int mod;
  if (!HdFx_RainOn() || BYTE(overlay_index) != 0x9f || !(ppu->screenEnabled[1] & 1) ||
      !HdFx_InGameplay(&mod) || !IsRaining(mod))
    return;
  const BgLayer *bg = &ppu->bgLayer[0];
  int n = 1024 << bg->tilemapWider << bg->tilemapHigher;
  static uint8 seen[1024 / 8];
  memset(seen, 0, sizeof(seen));
  for (int i = 0; i < n && g_rain_num_chr < kRainMaxChars; i++) {
    int chr = ppu->vram[(bg->tilemapAdr + i) & 0x7fff] & 0x3ff;
    if (seen[chr >> 3] & (1 << (chr & 7)))
      continue;
    seen[chr >> 3] |= 1 << (chr & 7);
    int adr = (bg->tileAdr + chr * 16) & 0x7fff;
    if (adr + 16 > 0x8000)
      continue;
    uint16 *t = &ppu->vram[adr];
    g_rain_chr[g_rain_num_chr] = (uint16)adr;
    memcpy(g_rain_saved[g_rain_num_chr++], t, 32);
    for (int r = 0; r < 8; r++) {
      // planes 0-1 in the first 8 words, 2-3 in the next 8
      int drawn = (t[r] | t[r] >> 8 | t[r + 8] | t[r + 8] >> 8) & 0xff;
      t[r] = (uint16)drawn, t[r + 8] = 0;
    }
  }
  g_rain_flat = g_rain_num_chr > 0;
}

void HdFx_RainAfterComposite(Ppu *ppu) {
  for (int i = 0; i < g_rain_num_chr; i++)
    memcpy(&ppu->vram[g_rain_chr[i]], g_rain_saved[i], 32);
  g_rain_num_chr = 0;
}

// ---------------------------------------------------------------------------
// 7. Incendio di cespugli ed erba (hd_burn.c): le fiamme del gioco su ogni
// tile che brucia, fumo quando si spegne e terreno annerito

static inline float Hash01(uint32 v) {
  v ^= v >> 16, v *= 0x7feb352d, v ^= v >> 15, v *= 0x846ca68b, v ^= v >> 16;
  return (v & 0xffffff) * (1.0f / 16777216.0f);
}

// Annerisce la tile: s = quanto (0-1), con un bordo morbido che sborda un po'
static void DrawScorchTile(uint8 *pixels, int pitch, int width, int height, int sx, int sy, uint8 seed, float s) {
  for (int y = -2; y < 18; y++) {
    int py = sy + y;
    if (py < 0 || py >= height)
      continue;
    uint32 *row = (uint32 *)(pixels + py * pitch);
    for (int x = -2; x < 18; x++) {
      int px = sx + x;
      if (px < 0 || px >= width || HdFx_IsHudOrSprite(row[px]))
        continue;
      float dx = x - 7.5f, dy = y - 7.5f;
      float d = sqrtf(dx * dx + dy * dy);
      float e = d < 7.0f ? 1.0f : d > 11.0f ? 0.0f : (11.0f - d) * 0.25f;
      if (e <= 0)
        continue;
      float n = 0.65f + 0.35f * Hash01(seed * 977 + (x + 2) * 31 + (y + 2));
      MixPixel(&row[px], 48, 34, 22, s * e * n);
    }
  }
}

// Casella 8x8 degli sprite (prima tabella della memoria video) con la palette
// pal degli sprite, letta da VRAM e CGRAM come la disegnerebbe la PPU
// (always sprite palette 1, the one of the flames)
static void DrawObjTile(uint8 *pixels, int pitch, int width, int height, int sx, int sy,
                        int chr, bool hflip, bool behind_link) {
  enum { pal = 1 };
  Ppu *ppu = g_zenv.ppu;
  int adr = ppu->objTileAdr1 + chr * 16;
  for (int r = 0; r < 8; r++) {
    int py = sy + r;
    if (py < 0 || py >= height)
      continue;
    uint32 *row = (uint32 *)(pixels + py * pitch);
    uint16 p01 = ppu->vram[(adr + r) & 0x7fff], p23 = ppu->vram[(adr + r + 8) & 0x7fff];
    for (int c = 0; c < 8; c++) {
      int px = sx + c, bit = hflip ? c : 7 - c;
      int v = HdFx_Pixel4bpp(p01, p23, bit);
      if (v == 0 || px < 0 || px >= width || IsHud(row[px]))
        continue;
      // Link (e chi e' con lui) davanti al fuoco resta visibile
      if (behind_link && IsSprite(row[px]))
        continue;
      row[px] = 4u << 24 | HdFx_Bgr15ToRgb(ppu->cgram[0x80 + pal * 16 + v]);
    }
  }
}

// Le fiamme del gioco: quelle dei nemici bruciati dalla Bacchetta del Fuoco
// (SpriteModule_Burn e Flame_Draw), con la stessa sequenza di fotogrammi
// e la palette 1 degli sprite, come se la tile fosse un nemico che brucia
static void DrawFlamesTile(uint8 *pixels, int pitch, int width, int height, int sx, int sy,
                           const HdBurnTile *b, bool behind_link) {
  static const uint8 kFlame_Gfx[9] = { 5, 4, 3, 1, 2, 0, 3, 0, 1 };
  static const uint8 kFlame_Char[5] = { 0x8e, 0xa0, 0x8e, 0xa0, 0xa2 };
  int j = kHdBurnTime - 1 - b->age;
  if (j < 0)
    return;
  int gfx = kFlame_Gfx[j >> 3 > 8 ? 8 : j >> 3];
  sy -= 2;  // un poco sopra la tile, come la fiamma sopra i piedi del nemico
  if (gfx == 5) {
    DrawObjTile(pixels, pitch, width, height, sx, sy - 6, 0xa4, false, behind_link);
    DrawObjTile(pixels, pitch, width, height, sx + 8, sy - 6, 0xa5, false, behind_link);
    return;
  }
  int chr = kFlame_Char[gfx];
  bool hflip = gfx == 2 || gfx == 3;
  for (int t = 0; t < 4; t++) {
    int tx = t & 1, ty = t >> 1;
    DrawObjTile(pixels, pitch, width, height, sx + (hflip ? 1 - tx : tx) * 8, sy + ty * 8,
                chr + tx + ty * 16, hflip, behind_link);
  }
}

// Colori del ghiaccio: i colori 1-7 della palette 2 degli sprite, con cui il
// gioco disegna i nemici congelati dalla Bacchetta del Ghiaccio
// (Sprite_DrawMultiple; gli altri sono bianco, rosa e arancio), ordinati dal
// piu' scuro al piu' chiaro
// Numbers (1-7) of these colors from the darkest to the lightest, by
// r * 3 + g * 6 + b on the 5-bit values (also HdFx_IceBeforeRender)
static void IceOrder(const Ppu *ppu, int order[7]) {
  int lum[7];
  for (int i = 0; i < 7; i++) {
    uint16 c = ppu->cgram[0x80 + 2 * 16 + 1 + i];
    int l = (c & 31) * 3 + (c >> 5 & 31) * 6 + (c >> 10 & 31), j = i;
    while (j > 0 && lum[j - 1] > l)
      lum[j] = lum[j - 1], order[j] = order[j - 1], j--;
    lum[j] = l, order[j] = 1 + i;
  }
}

static int IceRamp(uint32 *ramp) {
  Ppu *ppu = g_zenv.ppu;
  int order[7];
  IceOrder(ppu, order);
  for (int j = 0; j < 7; j++)
    ramp[j] = HdFx_Bgr15ToRgb(ppu->cgram[0x80 + 2 * 16 + order[j]]);
  return 7;
}

// Frozen tile f just formed: grows in 8 frames (0-1)
static inline float IceGrow(const HdBurnTile *f) {
  return f->age < 8 ? (f->age + 1) / 8.0f : 1.0f;
}

// Tile of 16x16 pixels at sx, sy close enough to the screen to be drawn
static inline bool TileNearScreen(int sx, int sy, int width, int height) {
  return sx > -20 && sy > -20 && sx < width + 4 && sy < height + 4;
}

// White cross glint of a frozen tile at phase ph (0-11) of its flash, in a
// place given by seed; core and halo: strength of the center and of the arms
static void DrawGlint(uint8 *pixels, int pitch, int width, int height, int sx, int sy, uint8 seed, int ph,
                      float core, float halo) {
  float a = (ph < 6 ? ph : 12 - ph) / 6.0f;
  int gx = sx + 3 + seed % 10, gy = sy + 3 + (seed >> 4) % 10;
  static const int8 kCross[5][2] = { {0, 0}, {-1, 0}, {1, 0}, {0, -1}, {0, 1} };
  for (int i = 0; i < 5; i++) {
    int px = gx + kCross[i][0], py = gy + kCross[i][1];
    if (px < 0 || py < 0 || px >= width || py >= height)
      continue;
    uint32 *p = (uint32 *)(pixels + py * pitch) + px;
    if (!IsHud(*p) && !IsSprite(*p))
      MixPixel(p, 255, 255, 255, a * (i == 0 ? core : halo));
  }
}

// Congela la tile: i colori diventano quelli del ghiaccio secondo la loro
// luminosita' (piu' chiari), con un bordo morbido; ogni tanto un luccichio
static void DrawFrozenTile(uint8 *pixels, int pitch, int width, int height, int sx, int sy,
                           const HdBurnTile *f, const uint32 *ramp, int nramp, bool weather) {
  float grow = IceGrow(f);
  for (int y = -1; y < 17; y++) {
    int py = sy + y;
    if (py < 0 || py >= height)
      continue;
    uint32 *row = (uint32 *)(pixels + py * pitch);
    for (int x = -1; x < 17; x++) {
      int px = sx + x;
      if (px < 0 || px >= width || HdFx_IsHudOrSprite(row[px]))
        continue;
      float dx = x - 7.5f, dy = y - 7.5f;
      float d = sqrtf(dx * dx + dy * dy);
      float e = d < 8.0f ? 1.0f : d > 10.5f ? 0.0f : (10.5f - d) * 0.4f;
      if (e <= 0)
        continue;
      // under the rain: the shade comes from the bush without the rain layer,
      // and the layer goes over the ice (as the game sums it over the bush)
      int l = HdFx_Luma(weather ? HdWorld_WeatherOff(row[px], px, py) : row[px]) / 10;
      float t = 0.30f + 0.70f * l / 255.0f;
      int idx = (int)(t * (nramp - 1) + 0.5f);
      uint32 ic = ramp[idx < 0 ? 0 : idx >= nramp ? nramp - 1 : idx];
      if (weather)
        ic = HdWorld_WeatherOnto(ic, px, py);
      MixPixel(&row[px], (ic >> 16) & 0xff, (ic >> 8) & 0xff, ic & 0xff, 0.85f * e * grow);
    }
  }
  // luccichio: un punto bianco a forma di croce che si accende e si spegne
  int ph = (int)((g_fx_frames + f->seed * 7) % 96);
  if (ph < 12)
    DrawGlint(pixels, pitch, width, height, sx, sy, f->seed, ph, 0.95f, 0.6f);
}

// Rumore a valori morbido (0-1): cella gx, gy e posizione fx, fy (0-1) dentro
// la cella. Lo usano il ghiaccio (IceNoise) e la nebbia (FogNoise)
static float ValueNoise(int gx, int gy, float fx, float fy, uint32 salt) {
  fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy);
  float a = Hash01((uint32)gx * 73856093u ^ (uint32)gy * 19349663u ^ salt);
  float b = Hash01((uint32)(gx + 1) * 73856093u ^ (uint32)gy * 19349663u ^ salt);
  float c = Hash01((uint32)gx * 73856093u ^ (uint32)(gy + 1) * 19349663u ^ salt);
  float d = Hash01((uint32)(gx + 1) * 73856093u ^ (uint32)(gy + 1) * 19349663u ^ salt);
  return a + (b - a) * fx + (c - a + (a - b - c + d) * fx) * fy;
}

// sui pixel del mondo, a celle di "scale" pixel
static float IceNoise(int wx, int wy, int scale, uint32 salt) {
  int gx = wx / scale, gy = wy / scale;
  return ValueNoise(gx, gy, (float)(wx - gx * scale) / scale, (float)(wy - gy * scale) / scale, salt);
}

// The game's own ice floor tile of Ganon's Tower (room 0x4c, chars 0x1ba-0x1bd,
// in the dungeon's animated tiles at VRAM 0x3b00): chars 10-13 of background
// sheet 0x5e (kDungAnimatedTiles of tile theme 0x0e; 3bpp, low half: pixel =
// colour 0-7) with palette row 7 of dungeon palette set 13
// (palette_main_indoors 0x1a). Read once from the ROM's graphics, so no art
// is stored in the source
enum { kIceFloorSheet = 0x5e, kIceFloorChar = 10, kIceFloorPalSet = 13, kIceFloorPalRow = 7 };
// colour index (0-7) of each pixel of the tile and the colours of the row
static uint8 g_ice_floor[16 * 16];
static uint32 g_ice_floor_pal[8];
static bool g_ice_floor_ready;
// colour indices of the tile: 2 dark outline, 4 light inner frame, 3 fill
enum { kIceOutline = 2, kIceFill = 3, kIceFrame = 4 };

static void BuildIceFloor(void) {
  if (g_ice_floor_ready)
    return;
  static uint8 sheet[0x1000];
  Decomp_bg(sheet, kIceFloorSheet);
  // palette rows 2-7 of a set: 15 colours each, from colour 1
  const uint16 *pal = kPalette_DungBgMain + kIceFloorPalSet * 90 + (kIceFloorPalRow - 2) * 15;
  for (int v = 1; v < 8; v++)
    g_ice_floor_pal[v] = HdFx_Bgr15ToRgb(pal[v - 1]);
  for (int q = 0; q < 4; q++) {
    // 3bpp char: planes 0-1 in 16 bytes, then plane 2 in 8
    const uint8 *t = sheet + (kIceFloorChar + q) * 24;
    for (int y = 0; y < 8; y++)
      for (int x = 0; x < 8; x++) {
        int b = 7 - x;
        g_ice_floor[((q >> 1) * 8 + y) * 16 + (q & 1) * 8 + x] =
            (t[y * 2] >> b & 1) | (t[y * 2 + 1] >> b & 1) << 1 | (t[16 + y] >> b & 1) << 2;
      }
  }
  g_ice_floor_ready = true;
}

// Frozen water is drawn in two passes over a coverage map of the screen:
// g_ice_cover = strength (0-255, 0 also in the holes of the thaw) and
// g_ice_kind (0 = no ice; kIceKindTile:
// the ice tile with its own frame, the Ice Rod's; kIceKindBlock: one block,
// the tile without its frame, the Ether's and the shore). The outer edge of
// the ice, wherever it meets water or land, gets the tile's frame (dark
// outline, then the light line); the holes of the thaw have no frame
enum { kIceKindTile = 1, kIceKindBlock = 2 };
static uint8 *g_ice_cover, *g_ice_kind;
static int g_ice_cover_size;

// strength of the ice of tile f at world pixel (wx, wy): it grows in, and in
// the last kHdThawTime frames opens up in patches that turn back to water
static int IceStrength(const HdBurnTile *f, int wx, int wy) {
  float a = IceGrow(f);
  int left = HdBurn_IceLeft(f);
  float rem = left <= 0 ? 0.0f : (float)left / HdBurn_ThawTime(f);
  if (rem < 1.0f) {
    float hole = IceNoise(wx, wy, 6, 0x3ce + f->seed);
    float k = (rem * 1.15f - hole) / 0.12f;
    a *= (k < 0 ? 0 : k > 1 ? 1 : k) * (0.6f + 0.4f * rem);
  }
  return a <= 0 ? 0 : a >= 1 ? 255 : (int)(a * 255 + 0.5f);
}

static void CoverIce(int i, int s, int kind) {
  if (s > g_ice_cover[i])
    g_ice_cover[i] = (uint8)s;
  if (kind > g_ice_kind[i])
    g_ice_kind[i] = (uint8)kind;
}

// Pixel of the background (layer 0 or 1) with one of the n colours
static bool ShoreWaterColor(uint32 p, const uint32 *colors, int n) {
  if ((p >> 24) > 1)
    return false;
  for (int k = 0; k < n; k++)
    if (colors[k] == (p & 0xffffff))
      return true;
  return false;
}

// Marks tile f (at screen sx, sy) in the coverage map: its water cells, and
// up to 8 px around it the pixels drawn as water in cells that are not water
// for the game (the shore of the land tiles), so the ice reaches the land
static void CoverIceTile(const uint8 *pixels, int pitch, int width, int height, int sx, int sy,
                         const HdBurnTile *f) {
  int kind = f->water == kHdIceRod ? kIceKindTile : kIceKindBlock;
  // once per tile, not per pixel (the Ether freezes a whole screen): the
  // water cells of the tile and of the 8 around it, and the waterfall cells
  // of the 4x4 cells of 8 pixels the loop goes over
  uint8 near_cells[3][3];
  bool fall[4][4];
  for (int j = 0; j < 3; j++)
    for (int i = 0; i < 3; i++)
      near_cells[j][i] = HdBurn_WaterCells((uint16)(f->x + (i - 1) * 16), (uint16)(f->y + (j - 1) * 16));
  for (int j = 0; j < 4; j++)
    for (int i = 0; i < 4; i++)
      fall[j][i] = !player_is_indoors && HdWater_IsFallCellAt(f->x - 8 + i * 8, f->y - 8 + j * 8);
  // the colours of the water in the water cells around (deep water too):
  // without the HD water (FxWater off) nothing marks the water pixels of the
  // shore cells as water (layer 7; the dark water under a cliff is wall for
  // the game), so there a pixel of the background with one of these colours
  // is water too and the ice reaches the shore as with the HD water
  uint32 colors[16];
  int n_colors = 0;
  for (int y = -8; y < 24 && n_colors < 16; y++) {
    int py = sy + y;
    if (py < 0 || py >= height)
      continue;
    const uint32 *row = (const uint32 *)(pixels + py * pitch);
    for (int x = -8; x < 24 && n_colors < 16; x++) {
      int px = sx + x, cell = ((f->y + y) >> 3 & 1) * 2 + ((f->x + x) >> 3 & 1);
      if (px < 0 || px >= width || !(near_cells[(y + 16) >> 4][(x + 16) >> 4] >> cell & 1) ||
          ((row[px] >> 24) > 1 && (row[px] >> 24) != kLayerWater))
        continue;
      uint32 c = row[px] & 0xffffff;
      int k = 0;
      while (k < n_colors && colors[k] != c)
        k++;
      if (k == n_colors)
        colors[n_colors++] = c;
    }
  }
  for (int y = -8; y < 24; y++) {
    int py = sy + y;
    if (py < 0 || py >= height)
      continue;
    const uint32 *row = (const uint32 *)(pixels + py * pitch);
    int wy = f->y + y;
    for (int x = -8; x < 24; x++) {
      int px = sx + x;
      if (px < 0 || px >= width)
        continue;
      int wx = f->x + x;
      bool inside = x >= 0 && x < 16 && y >= 0 && y < 16;
      int cell = (wy >> 3 & 1) * 2 + (wx >> 3 & 1);
      uint8 cells = near_cells[(y + 16) >> 4][(x + 16) >> 4];
      if (cells >> cell & 1) {
        if (!inside)
          continue;  // water of another tile: frozen or not, it is its own
      } else if ((row[px] >> 24) != kLayerWater && !ShoreWaterColor(row[px], colors, n_colors)) {
        continue;  // land, or a sprite over the shore
      } else if (fall[(y + 8) >> 3][(x + 8) >> 3]) {
        continue;  // a waterfall, drawn as water: it never freezes
      }
      CoverIce(py * width + px, IceStrength(f, wx, wy), inside && (cells >> cell & 1) ? kind : kIceKindBlock);
    }
  }
}

static inline bool IceOutside(int width, int height, int px, int py) {
  if (px < 0 || py < 0 || px >= width || py >= height)
    return false;  // the edge of the screen is not an edge of the ice
  return g_ice_kind[py * width + px] == 0;
}

void HdFx_FrozenWater(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y) {
  // outdoors, and indoors in houses and caves (HdBurn_GetFrozen)
  int scene = HdFx_SceneModule();
  if (player_is_indoors ? scene != 7 : !HdFx_OutdoorScene(scene))
    return;
  const HdBurnTile *tiles;
  int n = HdBurn_GetFrozen(&tiles);
  if (n == 0)
    return;
  BuildIceFloor();
  int size = width * height;
  if (size > g_ice_cover_size) {
    uint8 *c = realloc(g_ice_cover, size), *k = realloc(g_ice_kind, size);
    if (c)
      g_ice_cover = c;
    if (k)
      g_ice_kind = k;
    if (!c || !k)
      return;
    g_ice_cover_size = size;
  }
  memset(g_ice_cover, 0, size);
  memset(g_ice_kind, 0, size);
  int ext = (width - 256) / 2;
  // (screen row 0 is background row 1, as in HdWorld_Composite)
  int cam_x = BG2HOFS_copy2 + bias_x, cam_y = BG2VOFS_copy2 + bias_y + 1;
  bool any = false;
  for (int i = 0; i < n; i++) {
    const HdBurnTile *f = &tiles[i];
    if (!f->water || !HdBurn_TileShown(f))
      continue;
    int sx = f->x - cam_x + ext, sy = f->y - cam_y;
    if (sx > -28 && sy > -28 && sx < width + 12 && sy < height + 12) {
      CoverIceTile(pixels, pitch, width, height, sx, sy, f);
      any = true;
    }
  }
  if (!any)
    return;
  static const int8 kNear[4][2] = { {-1, 0}, {1, 0}, {0, -1}, {0, 1} };
  static const int8 kFar[8][2] = { {-2, 0}, {2, 0}, {0, -2}, {0, 2}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1} };
  bool weather = HdWorld_WeatherBegin();  // the ice lies under the rain
  for (int py = 0; py < height; py++) {
    uint32 *row = (uint32 *)(pixels + py * pitch);
    const uint8 *cover = g_ice_cover + py * width, *kind = g_ice_kind + py * width;
    for (int px = 0; px < width; px++) {
      if (!cover[px] || HdFx_IsHudOrSprite(row[px]))
        continue;
      int v = 0;
      for (int j = 0; j < 4 && !v; j++)
        if (IceOutside(width, height, px + kNear[j][0], py + kNear[j][1]))
          v = kIceOutline;
      for (int j = 0; j < 8 && !v; j++)
        if (IceOutside(width, height, px + kFar[j][0], py + kFar[j][1]))
          v = kIceFrame;
      if (!v) {
        int tx = (px - ext + cam_x) & 15, ty = (py + cam_y) & 15;
        v = g_ice_floor[ty * 16 + tx];
        // one block: the frame of the tile becomes fill
        if (kind[px] == kIceKindBlock && (tx < 2 || tx > 13 || ty < 2 || ty > 13))
          v = kIceFill;
      }
      // the ice is drawn after the light (HdLight_Apply): it gets the same
      // light as the scenery (fires, Zora's fireballs, the Lantern, dark rooms)
      // (the light falls on the scenery with the rain layer already summed:
      // the layer first, then the light)
      uint32 ic = g_ice_floor_pal[v];
      if (weather)
        ic = HdWorld_WeatherOnto(ic, px, py);
      ic = HdLight_Relight(px, py, ic);
      MixPixel(&row[px], ic >> 16 & 0xff, ic >> 8 & 0xff, ic & 0xff, cover[px] / 255.0f);
      if ((row[px] >> 24) == kLayerWater)
        row[px] = (row[px] & 0x00ffffff) | 1u << 24;  // non piu' acqua per lo shader
    }
  }
  // luccichio, come sui cespugli congelati
  for (int i = 0; i < n; i++) {
    const HdBurnTile *f = &tiles[i];
    if (!f->water || !HdBurn_TileShown(f) || HdBurn_IceLeft(f) < HdBurn_ThawTime(f))
      continue;
    int sx = f->x - cam_x + ext, sy = f->y - cam_y;
    int ph = (int)((g_fx_frames + f->seed * 7) % 128);
    if (ph < 12 && TileNearScreen(sx, sy, width, height) && (HdBurn_WaterCells(f->x, f->y) & 9) == 9)
      DrawGlint(pixels, pitch, width, height, sx, sy, f->seed, ph, 0.9f, 0.5f);
  }
}


static void ApplyBurning(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y, int ext, int steps) {
  const HdBurnTile *tiles;
  int n = HdBurn_GetFrozen(&tiles);
  if (n) {
    uint32 ramp[7];
    int nramp = IceRamp(ramp);
    bool weather = HdWorld_WeatherBegin();  // the ice lies under the rain
    for (int i = 0; i < n; i++) {
      const HdBurnTile *f = &tiles[i];
      if (f->water || !HdBurn_TileShown(f))
        continue;  // l'acqua ghiacciata la disegna HdFx_FrozenWater
      int sx = f->x - cam_x + ext, sy = f->y - cam_y;
      if (TileNearScreen(sx, sy, width, height))
        DrawFrozenTile(pixels, pitch, width, height, sx, sy, f, ramp, nramp, weather);
    }
  }
  n = HdBurn_GetScorched(&tiles);
  bool live = HdFx_LiveOutdoors();
  for (int i = 0; i < n; i++) {
    const HdBurnTile *s = &tiles[i];
    if (!HdBurn_ScorchShown(s))
      continue;
    float k = (float)s->age / kHdScorchTime;
    int sx = s->x - cam_x + ext, sy = s->y - cam_y;
    if (TileNearScreen(sx, sy, width, height))
      DrawScorchTile(pixels, pitch, width, height, sx, sy, s->seed, 0.62f - 0.10f * k);
    // fumo appena il fuoco si spegne (went out in one of the steps of this draw)
    if (live && s->age >= 1 && s->age <= steps) {
      for (int j = 0; j < 4; j++) {
        Particle *p = NewParticle();
        if (!p)
          break;
        p->kind = 3;
        p->x = s->x + 3 + Rand01() * 10, p->y = s->y + 2 + Rand01() * 10;
        p->vx = (Rand01() - 0.5f) * 0.25f, p->vy = -0.25f - Rand01() * 0.3f;
        p->life = 50 + (int)(Rand01() * 40);
      }
    }
  }
  n = HdBurn_GetBurning(&tiles);
  if (n == 0)
    return;
  // dall'alto in basso: le fiamme delle tile piu' in basso coprono quelle dietro
  static int order[kHdMaxBurning];
  int m = 0;
  for (int i = 0; i < n && m < kHdMaxBurning; i++) {
    int j = m++;
    while (j > 0 && tiles[order[j - 1]].y > tiles[i].y)
      order[j] = order[j - 1], j--;
    order[j] = i;
  }
  int link_feet = link_y_coord + 20;
  for (int o = 0; o < m; o++) {
    const HdBurnTile *b = &tiles[order[o]];
    int sx = b->x - cam_x + ext, sy = b->y - cam_y;
    if (sx < -24 || sy < -16 || sx >= width + 8 || sy >= height + 16)
      continue;
    // la pianta si annerisce mentre brucia
    DrawScorchTile(pixels, pitch, width, height, sx, sy, b->seed, 0.55f * b->age / kHdBurnTime);
    DrawFlamesTile(pixels, pitch, width, height, sx, sy, b, b->y + 15 < link_feet);
    for (int s = 0; s < steps && live; s++) {
      if (Rand01() >= 0.05f)
        continue;
      Particle *p = NewParticle();
      if (p) {
        p->kind = 3;
        p->x = b->x + 4 + Rand01() * 8, p->y = b->y - 2;
        p->vx = (Rand01() - 0.5f) * 0.2f, p->vy = -0.35f - Rand01() * 0.25f;
        p->life = 40 + (int)(Rand01() * 30);
      }
    }
  }
}

static bool g_after_ice_on;  // (HdFx_AfterIce)
static int g_after_ice_steps;

void HdFx_AfterLight(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y) {
  int mod;
  if (!HdFx_InGameplay(&mod)) {
    g_num_particles = 0;
    g_last_frame = frame_counter;  // back in the game: no catching up
    return;
  }
  DrawBoomerangGhosts(pixels, pitch, width, height, bias_x, bias_y);
  int ext = (width - 256) / 2;
  int cam_x = BG2HOFS_copy2 + bias_x, cam_y = BG2VOFS_copy2 + bias_y;
  // one step per game frame run since the last draw (HdFx_GameSteps: turbo)
  int steps = HdFx_GameSteps(&g_last_frame);
  for (int s = 0; s < steps; s++) {
    g_step_frame = (uint8)(frame_counter - (steps - 1 - s));
    g_fx_frames++;
    UpdateParticles();
    if (g_config.fx_heat)
      SpawnEmbers(cam_x, cam_y, ext);
    if (g_config.fx_whirlpool && mod == 9)
      SpawnWhirlpoolSparkles();
    if (g_config.fsa_items && (mod == 9 || mod == 7 || FsEnding_InScenes()))
      SpawnFuseSmoke();
    if (g_config.fx_heat && (mod == 9 || mod == 7))
      StepPortals(cam_x, cam_y + 1, ext, width, height, s == 0);
    else
      g_num_portals = 0;
  }
  // window light, ice and scorch sit on background tiles: screen row 0 is
  // background row 1 (HdWorld_Composite); sprites and particles have no +1
  if (g_config.fx_window_rays && mod == 7)
    ApplyWindowRays(pixels, pitch, width, height, cam_x, cam_y + 1, ext, steps);
  if (g_config.fx_item_glow)
    ApplyItemGlow(pixels, pitch, width, height, cam_x, cam_y, ext);
  KeepCrystalUnpainted(pixels, pitch, width, height, cam_x, cam_y, ext);
  TrinexxBodyAsSprite(pixels, pitch, width, height);
  if (HdFx_OutdoorScene(mod))
    ApplyBurning(pixels, pitch, width, height, cam_x, cam_y + 1, ext, steps);
  if (g_config.fx_heat && (mod == 9 || mod == 7))
    ApplyPortals(pixels, pitch, width, height, cam_x, cam_y + 1, ext);
  if (g_config.fx_heat && mod == 11)
    ApplyCampfireGlow(pixels, pitch, width, height, cam_x, cam_y, ext);
  g_after_ice_steps = steps;
  g_after_ice_on = true;
}

// Particles (rain splashes, embers, smoke...) and the improved rain's drops,
// drawn after the frozen water (HdFx_FrozenWater): the ice of the Ice Rod and
// the Ether lies under the rain, as it lies under the game's rain layer
// (HdWorld_WeatherOnto)
void HdFx_AfterIce(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y) {
  if (!g_after_ice_on)
    return;
  g_after_ice_on = false;
  int mod;
  if (!HdFx_InGameplay(&mod))
    return;
  int ext = (width - 256) / 2;
  int cam_x = BG2HOFS_copy2 + bias_x, cam_y = BG2VOFS_copy2 + bias_y;
  int steps = g_after_ice_steps;
  DrawParticles(pixels, pitch, width, height, cam_x, cam_y, ext);
  if (HdFx_RainOn() && IsRaining(mod)) {
    ApplyRain(pixels, pitch, width, height, cam_x, cam_y, ext, steps);
    StepLightning(steps);
  } else {
    g_flash = 0, g_flash_rise = false;
  }
}

// ---------------------------------------------------------------------------
// Nebbia del Bosco Perduto (e del bosco della Spada Suprema) prima della
// Spada Suprema. Il gioco la disegna con uno strato BG1 che copre tutto lo
// schermo, fermo, che scivola in diagonale: ogni pixel diventa (terreno +
// nebbia) / 2, con la nebbia quasi ovunque blu scuro (il bosco cupo) e a
// chiazze squadrate chiare. Qui la stessa somma, con gli stessi due colori
// letti dalla memoria video, ma le chiazze sono due veli legati al mondo:
// banchi grandi che scorrono lenti a terra e sbuffi piu' vicini alla
// telecamera (si spostano di piu' quando la vista si muove), morbidi, piu'
// fitti in certi punti e piu' radi in altri, e piu' radi attorno a Link.
// Segue la luminosita' del gioco (dissolvenze) e passa dal mosaico dei
// passaggi fra le aree come il resto.

static bool g_fog_on, g_fog_scene;
static uint8 g_fog_saved_sub, g_fog_saved_math, g_fog_last_frame;
static uint32 g_fog_t;
// colori della nebbia del gioco (5 bit, fino a 62: dove lo strato e'
// trasparente la PPU somma il colore fisso senza dimezzare = 2 volte il fisso)
// tre tonalita': scuro, medio (il piu' usato) e chiaro
static int g_fog_shade[3], g_fog_mid[3], g_fog_light[3];

// densita' calcolata ogni kFogCell pixel e poi interpolata
// (up to the largest picture of the zoom, hd_zoom.c)
enum { kFogCell = 4, kFogMaxW = 560, kFogMaxH = 264 };
static float g_fog_alpha[kFogMaxH][kFogMaxW];
// quanto si schiariscono in piu' le nuvole chiare nel Bosco d'Ossa
static const float kFogDarkWorldLight = 1.8f;

// La nebbia del bosco (del gioco) e' sullo schermo
static bool ForestFogScene(Ppu *ppu) {
  if (player_is_indoors || ppu->mode == 7)
    return false;
  // 0x9d: Bosco Perduto prima della Spada Suprema (dopo e' 0x9e, le chiome)
  // e Bosco d'Ossa (0x40, stessa nebbia con i colori del Mondo delle Tenebre,
  // presi dallo strato come nel Bosco Perduto). 0x97: bosco della Spada Suprema
  uint8 oi = BYTE(overlay_index);
  if (oi != 0x9d && oi != 0x97)
    return false;
  // come OverlayBegin (hd_world.c): lo strato e' davvero sommato a meta'
  return (ppu->screenEnabled[1] & 1) && !(ppu->screenEnabled[0] & 1) && ppu->addSubscreen &&
         !ppu->subtractColor && (ppu->mathEnabled & 2) && ppu->halfColor;
}

// Il colore piu' frequente dello strato (il medio) e, fra quelli usati in
// almeno il 2% dei punti, il piu' scuro e il piu' chiaro (le chiazze)
static void FogSampleColors(Ppu *ppu) {
  enum { kMax = 32 };
  int key[kMax], cnt[kMax], n = 0;
  int w = 256 + 2 * ppu->extraLeftRight;
  for (int sy = 4; sy < 224; sy += 10) {
    for (int sx = 3; sx < w; sx += 10) {
      int c = HdWorld_OverlayColorAt(sx, sy), k;
      if (c < 0)
        k = ppu->fixedColorR * 2 | ppu->fixedColorG * 2 << 6 | ppu->fixedColorB * 2 << 12;
      else
        k = (c & 31) | (c >> 5 & 31) << 6 | (c >> 10 & 31) << 12;
      int i = 0;
      while (i < n && key[i] != k) i++;
      if (i == n) {
        if (n == kMax)
          continue;
        key[n] = k, cnt[n++] = 0;
      }
      cnt[i]++;
    }
  }
  if (n == 0)
    return;
  #define FOG_LUM(k) (((k) & 63) * 3 + ((k) >> 6 & 63) * 6 + ((k) >> 12 & 63))
  int mid = 0, total = 0;
  for (int i = 0; i < n; i++) {
    total += cnt[i];
    if (cnt[i] > cnt[mid])
      mid = i;
  }
  int shade = mid, light = mid;
  for (int i = 0; i < n; i++) {
    if (cnt[i] * 50 < total)
      continue;
    if (FOG_LUM(key[i]) < FOG_LUM(key[shade])) shade = i;
    if (FOG_LUM(key[i]) > FOG_LUM(key[light])) light = i;
  }
  #undef FOG_LUM
  for (int c = 0; c < 3; c++) {
    g_fog_shade[c] = key[shade] >> (6 * c) & 63;
    g_fog_mid[c] = key[mid] >> (6 * c) & 63;
    g_fog_light[c] = key[light] >> (6 * c) & 63;
  }
}

// Fog colors of the two forests (Lost Woods, Skull Woods) for when they are
// seen from the area next to them (continuous world): measured on the game's
// layer (see FogSampleColors), replaced by the real ones once seen in the area
static int g_near_fog[2][3][3] = {
  { { 2, 6, 14 }, { 7, 13, 29 }, { 18, 29, 31 } },  // shade, mid, light
  { { 0, 0, 0 }, { 3, 3, 4 }, { 7, 7, 11 } },
};

// Area (head) with the forest fog: Lost Woods before the Master Sword is
// taken, Skull Woods always (as Overworld_LoadOverlays, overlay 0x9d)
static bool FogArea(int head) {
  return head == 0x40 || (head == 0x00 && !(save_ow_event_info[0x80] & 0x40));
}

void HdFx_FogBeforeRender(Ppu *ppu) {
  g_fog_scene = ForestFogScene(ppu);
  g_fog_on = g_config.fx_fog && g_fog_scene;
  if (!g_fog_scene)
    return;
  FogSampleColors(ppu);
  if (BYTE(overlay_index) == 0x9d) {
    int w = (overworld_screen_index & 0x40) != 0;
    for (int c = 0; c < 3; c++) {
      g_near_fog[w][0][c] = g_fog_shade[c];
      g_near_fog[w][1][c] = g_fog_mid[c];
      g_near_fog[w][2][c] = g_fog_light[c];
    }
  }
  if (!g_fog_on)
    return;
  // la PPU non disegna la nebbia del gioco
  g_fog_saved_sub = ppu->screenEnabled[1], g_fog_saved_math = ppu->mathEnabled;
  ppu->screenEnabled[1] &= ~1;
  ppu->mathEnabled = 0;
}

void HdFx_FogAfterRender(Ppu *ppu) {
  if (g_fog_on)
    ppu->screenEnabled[1] = g_fog_saved_sub, ppu->mathEnabled = g_fog_saved_math;
}

bool HdFx_FogReplacesOverlay(void) {
  return g_fog_on;
}

bool HdFx_ForestFogScene(void) {
  return g_fog_scene;
}

// Rumore a valori morbido (0-1, ValueNoise), coordinate in celle
static float FogNoise(float x, float y, uint32 salt) {
  float flx = floorf(x), fly = floorf(y);
  return ValueNoise((int)flx, (int)fly, x - flx, y - fly, salt);
}

static float near_w[kFogMaxH][kFogMaxW];  // how much each cell is in the forest

typedef struct FogJob {
  uint8 *pixels;
  int pitch, width, gw, gh, ox, oy;
  float cam_x, cam_y, t, lx, ly;
  bool near, edged, clouds;  // edged: the fog stops at the edge of the forest,
  float far_k;               // by how much (1 = none past it)
  float mid[3], up[3], down[3];
  uint8 math;
} FogJob;

static void FogCells(void *ctx, int part, int y0, int y1) {
  const FogJob *j = (const FogJob *)ctx;
  int gw = j->gw, ox = j->ox, oy = j->oy;
  float cam_x = j->cam_x, cam_y = j->cam_y, t = j->t, lx = j->lx, ly = j->ly;
  bool near = j->near, clouds = j->clouds;
  for (int gy = y0; gy < y1; gy++) {
    for (int gx = 0; gx < gw; gx++) {
      if (!clouds || (j->edged && j->far_k >= 1 && near_w[gy][gx] == 0)) {
        g_fog_alpha[gy][gx] = 0;
        continue;
      }
      float sx = (float)(gx * kFogCell - ox), sy = (float)(gy * kFogCell - oy);
      // banchi grandi a terra, legati al mondo, scorrono lenti verso sud-est
      float wx = cam_x + sx - t * 0.12f, wy = cam_y + sy - t * 0.05f;
      // tre ottave: nuvole grandi con il bordo a sbuffi
      float n1 = FogNoise(wx / 112.0f, wy / 112.0f, 0x51) * 0.55f + FogNoise(wx / 48.0f, wy / 48.0f, 0x52) * 0.30f +
                 FogNoise(wx / 20.0f, wy / 20.0f, 0x55) * 0.15f;
      // sbuffi vicini alla telecamera: si spostano piu' del terreno
      float px = cam_x * 1.35f + sx + t * 0.22f, py = cam_y * 1.35f + sy - t * 0.09f;
      float n2 = FogNoise(px / 40.0f, py / 40.0f, 0x53) * 0.7f + FogNoise(px / 18.0f, py / 18.0f, 0x54) * 0.3f;
      // nuvole piene (il chiaro dell'originale, al centro anche un po' di piu')
      float d = 1.15f * HdFx_Smooth(0.54f, 0.68f, n1) + 0.50f * HdFx_Smooth(0.62f, 0.80f, n2);
      // piu' rada attorno a Link (not from outside: he is not in it)
      float dx = sx - lx, dy = (sy - ly) * 1.25f;
      if (!near)
        d *= 0.45f + 0.55f * HdFx_Smooth(18.0f, 84.0f, sqrtf(dx * dx + dy * dy));
      if (d > 1.15f) d = 1.15f;
      // chiazze scure a terra, fra una nuvola e l'altra (valori negativi)
      float n3 = FogNoise(wx / 72.0f, wy / 72.0f, 0x56) * 0.7f + FogNoise(wx / 28.0f, wy / 28.0f, 0x57) * 0.3f;
      float e = HdFx_Smooth(0.58f, 0.70f, n3) * (1.0f - (d < 1.0f ? d : 1.0f));
      g_fog_alpha[gy][gx] = d - e;
    }
  }
}

static void FogRows(void *ctx, int part, int y0, int y1) {
  const FogJob *j = (const FogJob *)ctx;
  uint8 *pixels = j->pixels;
  int pitch = j->pitch, width = j->width, gw = j->gw, gh = j->gh, ox = j->ox, oy = j->oy;
  const float *mid = j->mid, *up = j->up, *down = j->down;
  bool edged = j->edged;
  uint8 math = j->math;
  for (int y = y0; y < y1; y++) {
    int gy = (y + oy) / kFogCell;
    if (gy + 1 >= gh)
      break;
    float fy = (float)(y + oy - gy * kFogCell) * (1.0f / kFogCell);
    const float *a0 = g_fog_alpha[gy], *a1 = g_fog_alpha[gy + 1];
    uint32 *row = (uint32 *)(pixels + y * pitch);
    for (int x = 0; x < width; x++) {
      int gx = (x + ox) / kFogCell;
      if (gx + 1 >= gw)
        break;
      // solo dove la PPU somma lo strato: non l'HUD ne' gli sprite con le
      // palette 0-3 (layer 6), che nell'originale restano fuori dalla nebbia
      uint32 l = row[x] >> 24;
      if (l == 2 || l == 6 || (l < 6 && !(math >> l & 1)))
        continue;
      float fx = (float)(x + ox - gx * kFogCell) * (1.0f / kFogCell);
      float k = 1.0f;
      if (edged) {
        const float *w0 = near_w[gy], *w1 = near_w[gy + 1];
        float wt = w0[gx] + (w0[gx + 1] - w0[gx]) * fx, wb = w1[gx] + (w1[gx + 1] - w1[gx]) * fx;
        k = 1 - j->far_k * (1 - (wt + (wb - wt) * fy));
        if (k <= 0)
          continue;
      }
      float top = a0[gx] + (a0[gx + 1] - a0[gx]) * fx, bot = a1[gx] + (a1[gx + 1] - a1[gx]) * fx;
      float a = top + (bot - top) * fy;
      // come la PPU: (terreno + nebbia) / 2
      uint32 v = row[x];
      const float *dir = a < 0 ? down : up;  // con a < 0: medio - (medio - scuro) * |a|
      int r = ((int)(v >> 16 & 255) + (int)(mid[0] + dir[0] * a)) >> 1;
      int g = ((int)(v >> 8 & 255) + (int)(mid[1] + dir[1] * a)) >> 1;
      int b = ((int)(v & 255) + (int)(mid[2] + dir[2] * a)) >> 1;
      if (k < 1.0f) {  // area border seen from outside: fades in
        r = (int)(v >> 16 & 255) + (int)((r - (int)(v >> 16 & 255)) * k);
        g = (int)(v >> 8 & 255) + (int)((g - (int)(v >> 8 & 255)) * k);
        b = (int)(v & 255) + (int)((b - (int)(v & 255)) * k);
      }
      row[x] = (v & 0xff000000) | HdFx_ClampByte(r) << 16 | HdFx_ClampByte(g) << 8 | HdFx_ClampByte(b);
    }
  }
}

void HdFx_Fog(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y) {
  Ppu *ppu = g_zenv.ppu;
  int bri = ppu->forcedBlank ? 0 : ppu->brightness;
  // Continuous world: a forest with the fog seen from the area next to it
  // keeps its fog (with the same look), only over that area, so the
  // different zone shows before the mosaic change
  bool near = !g_fog_scene && HdWorld_Active() && !player_is_indoors && ppu->mode != 7;
  if ((!g_fog_on && !near) || bri == 0)
    return;
  // Zoomed out (hd_zoom.c) the fog the game lays over the whole screen stays,
  // little by little, over the forest too
  float zoomed = g_fog_on && BYTE(overlay_index) == 0x9d ? HdZoom_Amount() : 0;
  int ext = (width - 256) / 2;
  float cam_x = (float)(BG2HOFS_copy2 + bias_x - ext), cam_y = (float)(BG2VOFS_copy2 + bias_y);
  // the cells are fixed in the world (offset ox, oy on the screen): fixed on
  // the screen, each pixel of scrolling moved every cell over the ground and
  // the fog (and its edge seen from outside) shimmered at every step
  int ox = (int)cam_x & (kFogCell - 1), oy = (int)cam_y & (kFogCell - 1);
  int gw = width / kFogCell + 3, gh = height / kFogCell + 3;
  if (gw > kFogMaxW) gw = kFogMaxW;
  if (gh > kFogMaxH) gh = kFogMaxH;
  // near_w: how much each cell lies in the forest (0-1, softened over ~24 px
  // at the area border); screen row 0 is background row 1
  if (near || zoomed > 0) {
    int wx0 = (int)cam_x, wy0 = (int)cam_y + 1;
    bool any = false;
    for (int y = 0; y <= height + 64 && !any; y += 64)
      for (int x = 0; x <= width + 64 && !any; x += 64)
        any = FogArea(HdWorld_AreaHeadAt(wx0 + IntMin(x, width), wy0 + IntMin(y, height)));
    if (!any && near)
      return;
    for (int gy = 0; gy < gh; gy++)
      for (int gx = 0; gx < gw; gx++) {
        int n = 0;
        for (int dy = -12; dy <= 12; dy += 12)
          for (int dx = -12; dx <= 12; dx += 12)
            n += FogArea(HdWorld_AreaHeadAt(wx0 + gx * kFogCell - ox + dx, wy0 + gy * kFogCell - oy + dy));
        near_w[gy][gx] = n * (1.0f / 9);
      }
  }
  // la nebbia si muove solo mentre si gioca (non nei menu)
  int fog_steps = HdFx_GameSteps(&g_fog_last_frame);
  if (main_module_index == 9 || main_module_index == 11)
    g_fog_t += fog_steps;
  float t = (float)g_fog_t;
  // centro di Link sullo schermo
  float lx = link_x_coord + 8 - cam_x, ly = link_y_coord + 12 - LinkOam_DrawnHeight() - cam_y;
  // without the HD fog the forest seen from outside gets the game's main
  // fog color only (flat, like most of its layer)
  bool clouds = g_config.fx_fog;
  FogJob j = { pixels, pitch, width, gw, gh, ox, oy, cam_x, cam_y, t, lx, ly, near, near || zoomed > 0, clouds, near ? 1 : zoomed };
  HdPar_For(FogCells, &j, gh);
  // colori della nebbia a 8 bit, con la luminosita' del gioco: densita' 0 =
  // medio, verso 1 il chiaro, verso -1 lo scuro
  // nel Bosco d'Ossa (Mondo delle Tenebre) il chiaro dello strato e' poco
  // distante dal medio: le nuvole chiare si fanno un po' piu' evidenti
  float mid[3], up[3], down[3];
  float up_k = (overworld_screen_index & 0x40) ? kFogDarkWorldLight : 1.0f;
  const int (*fc)[3] = g_near_fog[(overworld_screen_index & 0x40) != 0];
  for (int c = 0; c < 3; c++) {
    int sh = near ? fc[0][c] : g_fog_shade[c], md = near ? fc[1][c] : g_fog_mid[c];
    int li = near ? fc[2][c] : g_fog_light[c];
    mid[c] = md * 8.25f * bri / 15;
    up[c] = (li * 8.25f * bri / 15 - mid[c]) * up_k;
    down[c] = mid[c] - sh * 8.25f * bri / 15;
  }
  // layers summed with the fog: the game's own, or as its CGADSUB 0x72
  uint8 math = near ? 0x32 : g_fog_saved_math;
  memcpy(j.mid, mid, sizeof(mid)), memcpy(j.up, up, sizeof(up)), memcpy(j.down, down, sizeof(down));
  j.math = math;
  HdPar_For(FogRows, &j, height);
}

// ---------------------------------------------------------------------------
// Sfocatura del gioco dietro inventario, dialoghi, menu di salvataggio e menu
// opzioni: il gioco sotto si sfoca e si scurisce con una breve dissolvenza,
// mentre l'interfaccia (layer 2) resta nitida. I pixel dell'interfaccia non
// entrano nella media, cosi' i riquadri non "sbavano" sul gioco.

bool HdMenu_IsOpen();
bool Host_PauseDimmed();
bool Host_Paused();

static int32 *g_blur_buf, *g_blur_tmp;
static int g_blur_cap;

enum { kBlurRadius = 3 };

// The steps of BlurRect, each one split among the threads (HdPar_For)
typedef struct BlurJob {
  const uint8 *pixels;  // the rectangle
  int pitch, w, h, step, cw, ch;
  bool all, last;
} BlurJob;

// A picture drawn bigger than the game (the world map with the HD Mode 7) is
// blurred in cells of g_blur_step x g_blur_step pixels, the game's own pixels:
// the same blur as on the rest of the game, and 16 times less work at 4x,
// where the options menu over the map dropped to a few draws per second.
// BlurRow gives the cells of the row y of the rectangle, BlurCol the offset
// in it of the cell holding the pixel x
static int g_blur_step = 1, g_blur_cells_w, *g_blur_col, g_blur_col_cap;

static inline const int32 *BlurRow(const int32 *acc, int y) {
  return acc + (y / g_blur_step) * g_blur_cells_w * 4;
}
#define BlurCol(x) g_blur_col[x]

// Rows y0 to y1 - 1 of the cells. One pixel per cell, the middle one: after the
// blur it is as good as the average of the cell, and step * step times less
// reading
static void BlurReadRows(void *ctx, int part, int y0, int y1) {
  const BlurJob *j = (const BlurJob *)ctx;
  for (int cy = y0; cy < y1; cy++) {
    int y = IntMin(cy * j->step + j->step / 2, j->h - 1);
    const uint32 *row = (const uint32 *)(j->pixels + y * j->pitch);
    int32 *b = g_blur_buf + cy * j->cw * 4;
    for (int cx = 0; cx < j->cw; cx++, b += 4) {
      uint32 c = row[IntMin(cx * j->step + j->step / 2, j->w - 1)];
      bool ui = !j->all && IsHud(c);
      b[0] = ui ? 0 : (c >> 16) & 0xff;
      b[1] = ui ? 0 : (c >> 8) & 0xff;
      b[2] = ui ? 0 : c & 0xff;
      b[3] = ui ? 0 : 1;
    }
  }
}

// Moving sum along the rows, from g_blur_buf to g_blur_tmp
static void BlurAlongRows(void *ctx, int part, int y0, int y1) {
  enum { r = kBlurRadius };
  int n = ((const BlurJob *)ctx)->cw;
  for (int y = y0; y < y1; y++) {
    const int32 *src = g_blur_buf + y * n * 4;
    int32 *dst = g_blur_tmp + y * n * 4;
    int32 s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    for (int i = -r; i <= r; i++) {
      const int32 *p = src + (i < 0 ? 0 : i >= n ? n - 1 : i) * 4;
      s0 += p[0], s1 += p[1], s2 += p[2], s3 += p[3];
    }
    for (int i = 0; i < n; i++, dst += 4) {
      dst[0] = s0, dst[1] = s1, dst[2] = s2, dst[3] = s3;
      const int32 *out = src + (i < r ? 0 : i - r) * 4, *in = src + (i + r + 1 >= n ? n - 1 : i + r + 1) * 4;
      s0 += in[0] - out[0], s1 += in[1] - out[1], s2 += in[2] - out[2], s3 += in[3] - out[3];
    }
  }
}

// Moving sum along the columns x0 to x1 - 1, from g_blur_tmp back to
// g_blur_buf. It goes row by row (each row of sums comes from the one above
// it): column by column every step was a jump of a whole row in memory
static void BlurAlongCols(void *ctx, int part, int x0, int x1) {
  enum { r = kBlurRadius };
  const BlurJob *j = (const BlurJob *)ctx;
  int n = j->ch, stride = j->cw * 4, w = (x1 - x0) * 4;
  const int32 *src = g_blur_tmp + x0 * 4;
  int32 *dst = g_blur_buf + x0 * 4;
  memset(dst, 0, w * sizeof(int32));
  for (int i = -r; i <= r; i++) {
    const int32 *p = src + (i < 0 ? 0 : i >= n ? n - 1 : i) * stride;
    for (int x = 0; x < w; x++)
      dst[x] += p[x];
  }
  for (int y = 1; y < n; y++) {
    int32 *d = dst + y * stride;
    const int32 *up = d - stride;
    const int32 *in = src + IntMin(y + r, n - 1) * stride, *out = src + IntMax(y - 1 - r, 0) * stride;
    for (int x = 0; x < w; x++)
      d[x] = up[x] + in[x] - out[x];
  }
  if (!j->last)
    return;
  // averages (how many = 1), once per cell instead of once per pixel
  for (int y = 0; y < n; y++)
    for (int32 *b = dst + y * stride, *e = b + w; b != e; b += 4)
      if (b[3] > 1) {
        float inv = 1.0f / b[3];
        b[0] = (int32)(b[0] * inv), b[1] = (int32)(b[1] * inv), b[2] = (int32)(b[2] * inv), b[3] = 1;
      }
}

// Average (r, g, b, 1 or 0 if none) of the w x h rectangle at x0, y0 with two
// horizontal and vertical passes of radius 3 (almost a gaussian), the HUD
// left out of the average unless all; read with BlurRow and BlurCol. NULL
// without memory
static const int32 *BlurRect(const uint8 *pixels, int pitch, int x0, int y0, int w, int h, bool all) {
  int step = IntMax(1, h / 224);
  int cw = (w + step - 1) / step, ch = (h + step - 1) / step;
  if (cw * ch > g_blur_cap) {
    free(g_blur_buf), free(g_blur_tmp);
    g_blur_buf = malloc(cw * ch * 16);
    g_blur_tmp = malloc(cw * ch * 16);
    g_blur_cap = g_blur_buf && g_blur_tmp ? cw * ch : 0;
    if (!g_blur_cap)
      return NULL;
  }
  if (w > g_blur_col_cap) {
    free(g_blur_col);
    g_blur_col = malloc(w * sizeof(int));
    g_blur_col_cap = g_blur_col ? w : 0;
    if (!g_blur_col)
      return NULL;
  }
  for (int x = 0; x < w; x++)
    g_blur_col[x] = x / step * 4;
  g_blur_step = step, g_blur_cells_w = cw;
  BlurJob j = { pixels + y0 * pitch + x0 * 4, pitch, w, h, step, cw, ch, all, false };
  HdPar_For(BlurReadRows, &j, ch);
  for (int pass = 0; pass < 2; pass++) {
    j.last = pass == 1;
    HdPar_For(BlurAlongRows, &j, ch);
    HdPar_For(BlurAlongCols, &j, cw);
  }
  return g_blur_buf;
}

// Dialoghi: dentro il riquadro (trasparente) il gioco si sfoca, testo e
// cornice (interfaccia, strato 2) restano nitidi. Solo con la cornice: la
// telepatia di Zelda non ha riquadro e resta com'e'.
void HdFx_DialogGlass(uint8 *pixels, int pitch, int width, int height) {
  if (!g_config.fx_menu_blur || main_module_index != 14 || submodule_index != 2)
    return;
  // riquadro del dialogo (come HdText_GetRect): 24 x 8 caselle di BG3
  int off = (text_msgbox_topleft - 0x6000) & 0x3ff;
  Ppu *ppu = g_zenv.ppu;
  int ext = (width - 256) / 2;
  int x0 = ext + (off & 31) * 8 - (ppu->bgLayer[2].hScroll & 0xff), y0 = (off >> 5) * 8 - (ppu->bgLayer[2].vScroll & 0xff);
  int x1 = IntMin(x0 + 24 * 8, width), y1 = IntMin(y0 + 8 * 8, height);
  x0 = IntMax(x0, 0), y0 = IntMax(y0, 0);
  int w = x1 - x0, h = y1 - y0;
  if (w < 16 || h < 16)
    return;
  // la cornice: quasi tutta la riga 2 del riquadro e' interfaccia
  int frame = 0;
  const uint32 *fr = (const uint32 *)(pixels + (y0 + 2) * pitch);
  for (int x = x0; x < x1; x++)
    frame += IsHud(fr[x]);
  if (frame * 10 < w * 7)
    return;
  // Only inside the frame: the 24 x 8 tiles also hold a pixel or two of the
  // game around the border (the frame's tiles are not full), which were
  // blurred too and the blur came out of the box. A pixel is inside with the
  // frame on its left and right in its row and above and below in its column
  static int16 row_l[240], row_r[240], col_t[512], col_b[512];
  if (h > 240 || w > 512)
    return;
  for (int y = 0; y < h; y++)
    row_l[y] = w, row_r[y] = -1;
  for (int x = 0; x < w; x++)
    col_t[x] = h, col_b[x] = -1;
  for (int y = 0; y < h; y++) {
    const uint32 *row = (const uint32 *)(pixels + (y0 + y) * pitch) + x0;
    for (int x = 0; x < w; x++) {
      if (!IsHud(row[x]))
        continue;
      if (row_l[y] > x) row_l[y] = x;
      row_r[y] = x;
      if (col_t[x] > y) col_t[x] = y;
      col_b[x] = y;
    }
  }
  // come dietro i menu: l'interfaccia non entra nella media
  const int32 *acc = BlurRect(pixels, pitch, x0, y0, w, h, false);
  if (!acc)
    return;
  for (int y = 0; y < h; y++) {
    uint32 *row = (uint32 *)(pixels + (y0 + y) * pitch) + x0;
    const int32 *brow = BlurRow(acc, y);
    for (int x = 0; x < w; x++) {
      const int32 *b = brow + BlurCol(x);
      uint32 c = row[x];
      if (IsHud(c) || b[3] == 0)
        continue;
      if (x <= row_l[y] || x >= row_r[y] || y <= col_t[x] || y >= col_b[x])
        continue;
      // strato 2 (interfaccia): lo shader lascia il riquadro sfocato com'e',
      // senza pennellate e ombre nitide sopra
      row[x] = 2u << 24 | HdFx_ClampByte(b[0] / b[3]) << 16 | HdFx_ClampByte(b[1] / b[3]) << 8 | HdFx_ClampByte(b[2] / b[3]);
    }
  }
}

static uint8 g_blur_frame;   // game frame of the last draw (HdFx_MenuBlur)
static float g_blur_amount;  // 0 = niente sfocatura, 1 = piena

// Blur in progress: the shader is not applied while there is some
static bool MenuBlurActive(void) {
  // sulla mappa del mondo (Mode 7) la sfocatura non viene disegnata
  return g_blur_amount > 0 && g_zenv.ppu->mode != 7;
}

// How much of the menu blur is on screen (0-1): the GL shader fades with it
float HdFx_MenuBlurAmount(void) {
  return MenuBlurActive() ? g_blur_amount : 0.0f;
}

// What HdFx_MenuBlur did to the game (not the interface) in this draw: the
// options menu over the inventory adds only what is missing (HdFx_BlurAll,
// HdFx_GameDark), so the game stays as it was instead of being blurred twice
static float g_blur_applied, g_blur_dark = 1.0f;

float HdFx_GameDark(void) {
  return g_blur_dark;
}

float HdFx_GameBlur(void) {
  return g_blur_applied;
}

// The blurred picture mixed into the rows of the frame: hud_a and game_a (of
// 256) of it over the interface and over the game, then keep of 256
typedef struct BlurMixJob {
  uint8 *pixels;
  const int32 *acc;
  int pitch, width, hud_a, game_a, keep;
} BlurMixJob;

static void BlurMixRows(void *ctx, int part, int y0, int y1) {
  const BlurMixJob *j = (const BlurMixJob *)ctx;
  for (int y = y0; y < y1; y++) {
    uint32 *row = (uint32 *)(j->pixels + y * j->pitch);
    const int32 *brow = BlurRow(j->acc, y);
    for (int x = 0; x < j->width; x++) {
      const int32 *b = brow + BlurCol(x);
      uint32 c = row[x];
      int a = IsHud(c) ? j->hud_a : j->game_a, k = 256 - a;
      if (a <= 0 || b[3] == 0)
        continue;
      int r = ((((c >> 16) & 0xff) * k + b[0] * a) >> 8) * j->keep >> 8;
      int g = ((((c >> 8) & 0xff) * k + b[1] * a) >> 8) * j->keep >> 8;
      int bl = (((c & 0xff) * k + b[2] * a) >> 8) * j->keep >> 8;
      row[x] = (c & 0xff000000) | HdFx_ClampByte(r) << 16 | HdFx_ClampByte(g) << 8 | HdFx_ClampByte(bl);
    }
  }
}

void HdFx_MenuBlur(uint8 *pixels, int pitch, int width, int height) {
  g_blur_applied = 0, g_blur_dark = 1.0f;
  HdFx_DialogGlass(pixels, pitch, width, height);
  float amount = g_blur_amount;
  int steps = HdFx_GameSteps(&g_blur_frame);  // (turbo: several game frames)
  int mod = main_module_index, sub = submodule_index;
  // inventario (1), menu di salvataggio (11) e menu opzioni; non i dialoghi
  bool want = g_config.fx_menu_blur &&
      ((mod == 14 && (sub == 1 || sub == 11)) || HdMenu_IsOpen() ||
       (HdInv_MapScreen() && overworld_map_state < 5));
  // menu closed: the blur fades out as it faded in (at once if turned off)
  if (!want && (!g_config.fx_menu_blur || amount <= 0)) {
    g_blur_amount = 0;
    return;
  }
  // con il menu opzioni aperto il gioco e' fermo: la dissolvenza va avanti
  // comunque, un passo per ogni disegno; also during the pause, where the
  // main loop keeps drawing while the blur fades out
  if (HdMenu_IsOpen() || Host_Paused())
    steps = 1;
  if (steps) {
    float step = (want ? 1.0f / 8 : -1.0f / 8) * steps;
    amount = amount + step > 1 ? 1 : amount + step < 0 ? 0 : amount + step;
    g_blur_amount = amount;
  }
  if (amount <= 0)
    return;
  // due passate orizzontali e verticali di raggio 3: quasi una gaussiana.
  // Under the options menu the interface is blurred too (HdMenu_DrawUnder,
  // HdFx_BlurAll), the game only once
  const int32 *acc = BlurRect(pixels, pitch, 0, 0, width, height, false);
  if (!acc)
    return;
  // during the dimmed pause the darkening is the pause one (HdMenu_DrawUnder)
  float dark = Host_PauseDimmed() ? 1.0f : 1.0f - 0.30f * amount;
  g_blur_applied = amount, g_blur_dark = dark;
  BlurMixJob j = { pixels, acc, pitch, width, 0, (int)(amount * 256), (int)(dark * 256) };
  HdPar_For(BlurMixRows, &j, height);
}

void HdFx_BlurAll(uint8 *pixels, int pitch, int width, int height, float amount) {
  if (amount <= 0)
    return;
  // the game already blurred by HdFx_MenuBlur (inventory, or the same fade
  // of the options menu) only gets what is missing
  int hud_ai = (int)(amount * 256), game_ai = (int)((amount - g_blur_applied) * 256);
  const int32 *acc = BlurRect(pixels, pitch, 0, 0, width, height, true);
  if (!acc)
    return;
  BlurMixJob j = { pixels, acc, pitch, width, hud_ai, game_ai, 256 };
  HdPar_For(BlurMixRows, &j, height);
}

// ---------------------------------------------------------------------------
// Cerchio di transizione morbido. Il gioco disegna un'ellisse con le finestre
// dello SNES, che arrivano solo ai 256 pixel centrali: in 16:9 le fasce
// laterali restavano nere e si accendevano di colpo alla fine. Qui, mentre il
// cerchio e' in corso, la PPU disegna tutto (HdFx_IrisBeforeRender) e il
// cerchio viene tracciato a parte su tutta la larghezza, con il bordo sfumato.
// Il raggio e' la frazione di quello del gioco (0-126) rispetto alla distanza
// dell'angolo piu' lontano: aperto del tutto copre l'intero schermo.

extern int g_hd_iris_x, g_hd_iris_y, g_hd_iris_r;
extern uint8 g_hd_iris_frame;
extern bool g_hd_iris_valid;

static uint16 g_iris_saved_table[240];
static bool g_iris_override;

// Preghiera nel deserto con lo schermo largo: la finestra del gioco (ellisse
// attorno a Link) sta nei 256 pixel originali, quindi le fasce ai lati
// restavano nere e l'ellisse si vedeva tagliata dritta. Si apre la finestra
// su tutta la riga e l'ellisse si applica dopo su tutta la larghezza, con i
// bordi veri calcolati dal gioco (messaging.c); fuori resta nero
extern int16 g_prayer_iris_l[240], g_prayer_iris_r[240];
static bool g_prayer_override;

static bool PrayerIrisActive(Ppu *ppu) {
  return main_module_index == 14 && submodule_index == 5 && subsubmodule_index >= 3 &&
         (HDMAEN_copy & 0x80) && ppu->extraLeftRight > 0;
}

static bool IrisActive(void) {
  if (!g_config.fx_soft_iris || !g_hd_iris_valid)
    return false;
  if ((uint8)(frame_counter - g_hd_iris_frame) > 1) {
    g_hd_iris_valid = false;
    return false;
  }
  return true;
}

void HdFx_IrisBeforeRender(Ppu *ppu) {
  g_iris_override = IrisActive();
  g_prayer_override = !g_iris_override && PrayerIrisActive(ppu);
  if (!g_iris_override && !g_prayer_override)
    return;
  memcpy(g_iris_saved_table, hdma_table_dynamic, sizeof(g_iris_saved_table));
  for (int i = 0; i < 240; i++)
    hdma_table_dynamic[i] = 0xff00;  // finestra su tutta la riga
  ppu->windowFullSides = true;
}

void HdFx_IrisAfterRender(Ppu *ppu) {
  if (!g_iris_override && !g_prayer_override)
    return;
  memcpy(hdma_table_dynamic, g_iris_saved_table, sizeof(g_iris_saved_table));
  ppu->windowFullSides = false;
}

// ---------------------------------------------------------------------------
// Dissolvenze delle palette (scale, cambi di piano, porte che scuriscono,
// ritorno con la fata): il gioco avvicina a passi i colori del fondale
// (main_palette_buffer) al nero partendo da quelli veri (aux_palette_buffer,
// ApplyPaletteFilter_bounce). Acqua, luci e ombre riconoscono le cose dai
// colori: con i colori scuriti i muri diventavano acqua e la schiuma bianca
// restava sullo schermo quasi nero. Stessa regola dello specchio: la PPU
// disegna il fondale con i colori veri, le aggiunte HD lavorano su un
// fotogramma normale e alla fine HdFx_FadePost scurisce tutto insieme come
// avrebbe fatto il gioco. Alla morte di Link i colori veri sono in
// mapbak_palette (Death_Func1): il cerchio li scurisce, la fata li riaccende.
// Il passo dipende solo dal valore (0-31) di ogni
// componente, uguale per rosso, verde e blu: la tabella si ricava dalle
// coppie (vero, scurito) della palette. Sprite e HUD restano quelli della PPU.

static bool g_fade_on;
static uint8 g_fade_map[256];  // componente a 8 bit vera -> scurita
static uint16 g_fade_cgram[0x80];
static uint16 g_fade_real[0x80];  // i colori veri del fondale
static uint8 *g_fade_mask;     // 1: fondale da scurire (dal frame della PPU)
static int g_fade_cap;

static bool FadeEntry(int i) {
  return i == 0 || (i >= 0x20 && i < 0x80);
}

static const uint16 *FadeRealPalette(void) {
  return main_module_index == 18 ? mapbak_palette : aux_palette_buffer;
}

static bool PrepareFadeMap(const Ppu *ppu) {
  const uint16 *real = FadeRealPalette();
  int m5[32];
  for (int v = 0; v < 32; v++)
    m5[v] = -1;
  bool differ = false;
  for (int i = 0; i < 0x80; i++) {
    if (!FadeEntry(i))
      continue;
    uint16 c = ppu->cgram[i], a = real[i];
    for (int k = 0; k < 15; k += 5) {
      int av = a >> k & 31, cv = c >> k & 31;
      if (cv > av || (m5[av] >= 0 && m5[av] != cv))
        return false;  // non e' una dissolvenza verso il nero
      m5[av] = cv;
      differ |= cv != av;
    }
  }
  if (!differ)
    return false;
  // i valori che la palette non usa: in mezzo fra i vicini
  if (m5[0] < 0)
    m5[0] = 0;
  int prev = 0;
  for (int v = 1; v < 32; v++) {
    if (m5[v] < 0)
      continue;
    for (int j = prev + 1; j < v; j++)
      m5[j] = m5[prev] + (m5[v] - m5[prev]) * (j - prev) / (v - prev);
    prev = v;
  }
  for (int j = prev + 1; j < 32; j++)
    m5[j] = m5[prev] * j / (prev ? prev : 1);
  for (int x = 0; x < 256; x++) {
    float fv = x * 31.0f / 255.0f;
    int lo = (int)fv, hi = lo < 31 ? lo + 1 : 31;
    float a = (float)(m5[lo] << 3 | m5[lo] >> 2), b = (float)(m5[hi] << 3 | m5[hi] >> 2);
    int out = (int)(a + (b - a) * (fv - lo) + 0.5f);
    g_fade_map[x] = (uint8)(out > x ? x : out);
  }
  return true;
}

void HdFx_FadeBeforeRender(Ppu *ppu) {
  g_fade_on = false;
  int mod;
  // (lo specchio ha la sua regola, HdWorld_WarpBeforeRender)
  if (main_module_index == 9 && (submodule_index == 0x23 || submodule_index == 0x2c))
    return;
  // (the game's brightness: the PPU draws at 15 also in INIDISP fades)
  if ((!HdFx_InGameplay(&mod) && !HdFx_DeathShowsWorld()) || g_hd_screen_bri != 15)
    return;
  if (!PrepareFadeMap(ppu))
    return;
  g_fade_on = true;
  memcpy(g_fade_cgram, ppu->cgram, sizeof(g_fade_cgram));
  memcpy(g_fade_real, FadeRealPalette(), sizeof(g_fade_real));
  for (int i = 0; i < 0x80; i++)
    if (FadeEntry(i))
      ppu->cgram[i] = g_fade_real[i];
}

void HdFx_FadeAfterRender(Ppu *ppu) {
  if (g_fade_on)
    memcpy(ppu->cgram, g_fade_cgram, sizeof(g_fade_cgram));
}

bool HdFx_FadeActive(void) {
  return g_fade_on;
}

// Colore i della palette pal (main_palette_buffer o la CGRAM) come lo vede
// la PPU nel disegno: durante la dissolvenza quello vero per il fondale
uint16 HdFx_RealBg(const uint16 *pal, int i) {
  if (i == kHdCave_DarkColor)  // unused by the game: the hole of hd_cave.c
    return HdCave_DarkColor(HdFx_RealBg(pal, kHdCave_RockColor));
  // An area loaded only to make its image (continuous world) has its own true
  // colours: made during the mirror warp, or a fade, it got those of the area
  // of Link and kept them (white hedges at the Palace of Darkness)
  if (pal == main_palette_buffer && HdWorld_RamLent())
    return pal[i];
  // Single rule for the mirror warp too: the effects (HD water, lights, pits)
  // read the colours drawn, not the whitened palette (the Dark World shore
  // lost its HD look as soon as the warp began to fade to white)
  const uint16 *warp = HdWorld_WarpDrawnColors();
  if (warp)
    return warp[i];
  return g_fade_on && FadeEntry(i) ? g_fade_real[i] : pal[i];
}

// Prima delle aggiunte HD: quali pixel sono fondale (alcuni effetti poi
// segnano i loro pixel come sprite, per lo shader)
void HdFx_FadeMask(uint8 *pixels, int pitch, int width, int height) {
  if (!g_fade_on)
    return;
  int n = width * height;
  if (n > g_fade_cap) {
    free(g_fade_mask);
    g_fade_mask = malloc(n);
    g_fade_cap = g_fade_mask ? n : 0;
  }
  if (!g_fade_mask) {
    g_fade_on = false;
    return;
  }
  for (int y = 0; y < height; y++) {
    const uint32 *row = (const uint32 *)(pixels + y * pitch);
    uint8 *m = g_fade_mask + y * width;
    for (int x = 0; x < width; x++)
      m[x] = !HdFx_IsHudOrSprite(row[x]);
  }
}

void HdFx_FadePost(uint8 *pixels, int pitch, int width, int height) {
  if (!g_fade_on || width * height > g_fade_cap)
    return;
  for (int y = 0; y < height; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    const uint8 *m = g_fade_mask + y * width;
    for (int x = 0; x < width; x++) {
      if (!m[x])
        continue;
      uint32 c = row[x];
      row[x] = (c & 0xff000000) | g_fade_map[c >> 16 & 255] << 16 | g_fade_map[c >> 8 & 255] << 8 | g_fade_map[c & 255];
    }
  }
}

// ---------------------------------------------------------------------------
// Violet night of the GBA over the whole scene (GbaFlash_NightTint). Mixed by
// the PPU, the HD effects and the paint of the shader came over it at full
// strength; on the GBA it is a layer over everything but the texts. The PPU
// only says which pixels it covers, and it is laid over the finished picture,
// with the GBA's weights (GbaFlash_NightWeights).
static uint8 *g_veil_mask;
static uint32 *g_veil, *g_veil_ref, *g_veil_out;
static int g_veil_cap, g_veil_w, g_veil_h;
static bool g_veil_on;     // for the frame being drawn
static bool g_veil_ready;  // for the frame to be shown
static uint16 g_veil_tint;
static uint8 g_veil_a, g_veil_b;  // sixteenths of its colour and of the scene
static float g_veil_keep;

void HdFx_VeilBeforeRender(Ppu *ppu, int width, int height, bool later) {
  g_veil_on = g_veil_ready = false;
  ppu->gbaTintMask = NULL;
  if (!ppu->gbaTint || !later || ppu->mode == 7)
    return;
  int n = width * height;
  if (n > g_veil_cap) {
    free(g_veil_mask), free(g_veil), free(g_veil_ref), free(g_veil_out);
    g_veil_mask = malloc(n);
    g_veil = malloc(n * sizeof(uint32));
    g_veil_ref = malloc(n * sizeof(uint32));
    g_veil_out = malloc(n * sizeof(uint32));
    g_veil_cap = g_veil_mask && g_veil && g_veil_ref && g_veil_out ? n : 0;
    if (!g_veil_cap)
      return;  // mixed by the PPU
  }
  memset(g_veil_mask, 0, n);
  g_veil_w = width, g_veil_h = height;
  g_veil_tint = ppu->gbaTint;
  g_veil_a = ppu->gbaTintA, g_veil_b = ppu->gbaTintB;
  ppu->gbaTintMask = g_veil_mask;
  ppu->gbaTintStride = width;
  ppu->gbaTintOwner = ppu;
  g_veil_on = true;
}

void HdFx_VeilAfterRender(Ppu *ppu) {
  ppu->gbaTintMask = NULL;
}

void HdFx_VeilReady(const uint8 *pixels, int pitch, int width, int height, int bri) {
  if (!g_veil_on || width != g_veil_w || height != g_veil_h)
    return;
  uint32 c = (uint32)((16 - g_veil_b) * 255 + 8) / 16 << 24;  // what goes of the scene
  for (int i = 0; i < 3; i++) {
    int v = g_veil_tint >> (i * 5) & 31;
    c |= (uint32)((v << 3 | v >> 2) * g_veil_a >> 4) << (16 - i * 8);
  }
  for (int i = 0; i < width * height; i++)
    g_veil[i] = g_veil_mask[i] ? c : 0;
  // it goes dark with the picture
  HdFx_SoftIris((uint8 *)g_veil, width * 4, width, height);
  if (bri < 15)
    for (int i = 0; i < width * height; i++)
      g_veil[i] = HdFx_DimRgb(g_veil[i], bri);
  for (int y = 0; y < height; y++)
    memcpy(g_veil_ref + y * width, pixels + y * pitch, width * 4);
  g_veil_keep = 1.0f;
  g_veil_ready = true;
}

void HdFx_VeilDark(float keep) {
  g_veil_keep = keep;
}

// The part of the veil left under a see-through black over the scene (shadow of
// the texts), 0 if now is something else
static uint32 VeilUnderShadow(uint32 now, uint32 was, uint32 veil) {
  int s0 = HdFx_Luma(now), s1 = HdFx_Luma(was);
  if (s1 == 0 || s0 >= s1)
    return 0;
  for (int s = 0; s < 24; s += 8)
    if (abs((int)(now >> s & 255) - (int)(was >> s & 255) * s0 / s1) > 3)
      return 0;
  // the alpha is what is taken from the scene: it stays whole
  return HdFx_ScaleRgb(veil, (float)s0 / s1);
}

// Not over what was drawn in the picture since (HUD, texts, menus)
static uint32 VeilAt(uint32 now, int i) {
  uint32 was = g_veil_ref[i];
  if (now >> 24 == 2 && (was >> 24 != 2 || (g_veil_keep == 1.0f && now != was)))
    return g_veil[i] ? VeilUnderShadow(now, was, g_veil[i]) : 0;
  return g_veil_keep < 1.0f ? HdFx_ScaleRgb(g_veil[i], g_veil_keep) : g_veil[i];
}

static uint32 VeilMix(uint32 c, uint32 v) {
  if (!v)
    return c;
  uint32 out = c & 0xff000000;
  for (int s = 0; s < 24; s += 8)
    out |= (uint32)IntMin((int)((c >> s & 255) * g_veil_b >> 4) + (int)(v >> s & 255), 255) << s;
  return out;
}

uint32 HdFx_VeilPixel(uint32 c, int x, int y) {
  return g_veil_ready ? VeilMix(c, VeilAt(c, y * g_veil_w + x)) : c;
}

const uint32 *HdFx_VeilOverlay(const uint8 *pixels, int pitch, int x, int y, int w, int h) {
  if (!g_veil_ready || x < 0 || y < 0 || x + w > g_veil_w || y + h > g_veil_h)
    return NULL;
  for (int yy = 0; yy < h; yy++) {
    const uint32 *row = (const uint32 *)(pixels + (y + yy) * pitch) + x;
    for (int xx = 0; xx < w; xx++)
      g_veil_out[yy * w + xx] = VeilAt(row[xx], (y + yy) * g_veil_w + x + xx);
  }
  return g_veil_out;
}

void HdFx_VeilApply(uint8 *pixels, int pitch) {
  if (!g_veil_ready)
    return;
  for (int y = 0; y < g_veil_h; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    for (int x = 0; x < g_veil_w; x++)
      row[x] = VeilMix(row[x], VeilAt(row[x], y * g_veil_w + x));
  }
}

// ---------------------------------------------------------------------------
// White lift of the scene, whatever the game uses for it (palettes going
// white, fixed color added by color math, palette flashes): every scenery
// pixel gets at least that much white, so the darkest one on screen tells how
// much. Shadows, cloud shadows and brush strokes (HD and shader) are put under
// that white, c = w + (c - w) * k, and fade out together with the scene
// instead of staying dark on top of it. Measured on the PPU frame, before the
// HD additions (which are darker). The mirror and the lightning have their
// own value (MirrorWarp): there the PPU draws the real colors.
static int g_white_floor;  // 0-255

enum { kNaturalDark = 40 };  // anything this dark on screen: a normal scene

typedef struct DarkestJob {
  const uint8 *pixels;
  int pitch, x0, x1, lo[kHdParMaxParts];
  volatile bool found;  // one as dark as kNaturalDark: enough for all the parts
} DarkestJob;

static void DarkestRows(void *ctx, int part, int y0, int y1) {
  DarkestJob *j = (DarkestJob *)ctx;
  int lo = j->lo[part];
  for (int y = y0; y < y1 && !j->found; y++) {
    const uint32 *row = (const uint32 *)(j->pixels + y * j->pitch);
    for (int x = j->x0; x < j->x1; x++) {
      uint32 c = row[x];
      if (HdFx_IsHudOrSprite(c))
        continue;
      int m = IntMin(IntMin(c >> 16 & 255, c >> 8 & 255), c & 255);
      if (m < lo && (lo = m) <= kNaturalDark) {
        j->found = true;
        break;
      }
    }
  }
  j->lo[part] = lo;
}

void HdFx_MeasureWhite(const uint8 *pixels, int pitch, int width, int height) {
  // only the part the PPU draws (as ClearHiddenBands in zelda_rtl.c): the
  // bands the game leaves empty (4:3 scenes such as the Triforce room) are
  // black and are not scenery
  Ppu *ppu = g_zenv.ppu;
  int x0 = 0, x1 = width, y1 = height;
  if (ppu->mode != 7 && !HdWorld_Active()) {
    int ext = (width - 256) / 2;
    x0 = IntMax(ext - ppu->extraLeftCur, 0), x1 = IntMin(ext + 256 + ppu->extraRightCur, width);
    y1 = IntMin(224 + ppu->extraBottomCur, height);
  }
  DarkestJob j = { pixels, pitch, x0, x1 };
  for (int p = 0; p < kHdParMaxParts; p++)
    j.lo[p] = 256;
  HdPar_For(DarkestRows, &j, y1);
  int lo = 256;
  for (int p = 0; p < kHdParMaxParts; p++)
    lo = IntMin(lo, j.lo[p]);
  if (lo > 255)
    lo = 0;  // no scenery on screen
  // bright but normal scenes (darkest pixel 0.1 outdoors) keep their effects
  g_white_floor = (int)(lo * HdFx_Smooth(0.16f, 0.36f, lo / 255.0f) + 0.5f);
}

float HdFx_WhiteFloor(void) {
  return g_white_floor / 255.0f;
}

// Darkens c by k under the game's white (HdFx_MeasureWhite)
static uint32 ScaleUnderWhite(uint32 c, float k) {
  int w = g_white_floor;
  if (!w)
    return HdFx_ScaleRgb(c, k);
  int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
  r = r > w ? w + (int)((r - w) * k) : r;
  g = g > w ? w + (int)((g - w) * k) : g;
  b = b > w ? w + (int)((b - w) * k) : b;
  return (c & 0xff000000) | r << 16 | g << 8 | b;
}

// Pixels of the game's sprites and HUD (as the PPU and HdWorld_Composite drew
// them), taken before the HD effects: the HD drops, splashes, embers and
// sparks are marked sharp (MarkSharp) with the sprite layer, but unlike the
// sprites the game's mosaic must break them up too
static uint8 *g_mosaic_keep;
static int g_mosaic_keep_size;
static bool g_mosaic_keep_valid;

static bool MosaicActive(void) {
  Ppu *ppu = g_zenv.ppu;
  return ppu->mosaicSize > 1 && (ppu->mosaicEnabled & 3);
}

void HdFx_MosaicBeforeEffects(uint8 *pixels, int pitch, int width, int height) {
  g_mosaic_keep_valid = false;
  if (!MosaicActive())
    return;
  if (g_mosaic_keep_size < width * height) {
    uint8 *p = (uint8 *)realloc(g_mosaic_keep, width * height);
    if (!p)
      return;
    g_mosaic_keep = p, g_mosaic_keep_size = width * height;
  }
  for (int y = 0; y < height; y++) {
    const uint32 *row = (const uint32 *)(pixels + y * pitch);
    uint8 *k = g_mosaic_keep + y * width;
    for (int x = 0; x < width; x++)
      k[x] = HdFx_IsHudOrSprite(row[x]);
  }
  g_mosaic_keep_valid = true;
}

// HUD or a sprite of the game (pixel x, y now c): not broken up by the mosaic
static inline bool MosaicKeeps(uint32 c, int x, int y, int width) {
  if (IsHud(c))
    return true;
  if (g_mosaic_keep_valid)
    return g_mosaic_keep[y * width + x] != 0;
  return HdFx_IsHudOrSprite(c);
}

void HdFx_Mosaic(uint8 *pixels, int pitch, int width, int height) {
  // mosaico del gioco (mulinello, specchio nei labirinti): la PPU sgrana gli
  // sfondi, ma acqua e luci HD sono disegnate dopo, pixel per pixel. Si
  // sgrana tutto con gli stessi quadrati della PPU, cosi' l'HD resta e non
  // c'e' lo scatto all'immagine originale
  Ppu *ppu = g_zenv.ppu;
  int m = ppu->mosaicSize;
  if (!MosaicActive()) {
    g_mosaic_keep_valid = false;
    return;
  }
  int ext = (width - 256) / 2;
  for (int y = 0; y < height; y++) {
    // riga della PPU: linea y + 1, che prende la linea (y + 1) - (y + 1) % m
    int sy = (y + 1) - (y + 1) % m - 1;
    if (sy < 0)
      sy = 0;
    uint32 *row = (uint32 *)(pixels + y * pitch);
    const uint32 *src = (const uint32 *)(pixels + sy * pitch);
    for (int x = 0; x < width; x++) {
      if (MosaicKeeps(row[x], x, y, width))
        continue;  // HUD e sprite restano
      int sx = x - (((x - ext) % m + m) % m);
      if (sx < 0)
        sx = 0;
      if (sx == x && sy == y)
        continue;
      uint32 c = src[sx];
      if (MosaicKeeps(c, sx, sy, width))
        continue;  // sotto uno sprite il colore del fondale non si sa
      row[x] = c;
    }
  }
}

static void PrayerIris(uint8 *pixels, int pitch, int width, int height) {
  Ppu *ppu = g_zenv.ppu;
  int ext = (width - 256) / 2;
  // fuori dalla finestra il gioco taglia a nero (CGWSEL)
  uint32 back = 5u << 24;
  // come gli sprite, l'ellisse segue Link se la vista e' spostata
  for (int y = 0; y < height; y++) {
    int gy = y + ppu->objBiasY;
    int l = 1, r = 0;
    if (gy >= 0 && gy < 240)
      l = g_prayer_iris_l[gy], r = g_prayer_iris_r[gy];
    l += ext - ppu->objBiasX, r += ext - ppu->objBiasX;
    uint32 *row = (uint32 *)(pixels + y * pitch);
    for (int x = 0; x < width; x++)
      if (x < l || x > r)
        row[x] = back;
  }
}

enum { kIrisSoft = 8 };

// The game draws an oval twice as wide as it is tall (IrisSpotlight_
// CalculateCircleValue: half width 2r, half height r) centred on Link. The
// soft one has the same shape and centre, and the same size until near the
// end; growing it reaches the farthest corner of the picture when the
// game's is fully open (126), so that it also covers the wide screen.
static void IrisCircle(int width, int height, float *pcx, float *pcy, float *pr) {
  const float kSoft = kIrisSoft;
  int ext = (width - 256) / 2;
  // con la vista spostata (mondo continuo) Link, e con lui il centro del
  // cerchio, si disegna spostato come gli sprite
  Ppu *ppu = g_zenv.ppu;
  float cx = g_hd_iris_x - ppu->objBiasX + ext, cy = g_hd_iris_y - ppu->objBiasY;
  float far2 = 0;
  for (int k = 0; k < 4; k++) {
    float dx = ((k & 1 ? width : 0) - cx) * 0.5f, dy = (k & 2 ? height : 0) - cy;
    if (dx * dx + dy * dy > far2)
      far2 = dx * dx + dy * dy;
  }
  // the growth only over the last four steps of the game (7 a frame, the
  // last one, 119, already covering everything, soft edge included), so
  // that before it the oval is the game's
  float r = g_hd_iris_r, extra = sqrtf(far2) + 2 * kSoft - r, t = (r - 91) * (1.0f / 28);
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  *pcx = cx, *pcy = cy;
  *pr = r + (extra > 0 ? extra * t * t * (3 - 2 * t) : 0);
}

// How far inside the soft edge of the oval of half height r the pixel is, in
// pixels across the edge (0 or less: black). The soft edge straddles the
// game's edge, half inside and half outside
static float IrisInside(float dx, float dy, float r) {
  if (r <= 0)
    return 0;  // closed: the game shows nothing
  float hx = dx * 0.5f, d = sqrtf(hx * hx + dy * dy);
  if (d < 1e-3f)
    return r + kIrisSoft * 0.5f;
  // gradient of the oval distance, to measure the edge in screen pixels
  float g = sqrtf(hx * hx * 0.25f + dy * dy) / d;
  return (r - d) / g + kIrisSoft * 0.5f;
}

bool HdFx_IrisCovering(void) {
  return g_iris_override || g_prayer_override;
}

// The original HUD is part of the picture, so the circle covers it too
float HdFx_IrisCover(int x, int y, int width, int height) {
  Ppu *ppu = g_zenv.ppu;
  if (g_prayer_override) {
    int ext = (width - 256) / 2, gy = y + ppu->objBiasY, l = 1, r = 0;
    if (gy >= 0 && gy < 240)
      l = g_prayer_iris_l[gy], r = g_prayer_iris_r[gy];
    l += ext - ppu->objBiasX, r += ext - ppu->objBiasX;
    if (x < l || x > r)
      return 0;
  }
  if (!g_iris_override)
    return 1;
  float cx, cy, r;
  IrisCircle(width, height, &cx, &cy, &r);
  float k = IrisInside(x - cx, y - cy, r) / kIrisSoft;
  if (k >= 1)
    return 1;
  if (k <= 0)
    return 0;
  return k * k * (3 - 2 * k);
}

void HdFx_SoftIris(uint8 *pixels, int pitch, int width, int height) {
  if (g_prayer_override)
    PrayerIris(pixels, pitch, width, height);
  if (!g_iris_override)
    return;
  const float kSoft = kIrisSoft;
  float cx, cy, r;
  IrisCircle(width, height, &cx, &cy, &r);
  // well inside: the oval shrunk by the soft edge (the edge is at most kSoft
  // high there, 2 kSoft wide)
  float in = r > kSoft ? r - kSoft : 0;
  for (int y = 0; y < height; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    float dy = y - cy;
    for (int x = 0; x < width; x++) {
      float hx = (x - cx) * 0.5f;
      if (hx * hx + dy * dy < in * in)
        continue;
      float k = IrisInside(x - cx, dy, r) / kSoft;
      if (k >= 1)
        continue;
      if (k < 0) k = 0;
      k = k * k * (3 - 2 * k);
      row[x] = HdFx_ScaleRgb(row[x], k);
    }
  }
}

// ---------------------------------------------------------------------------
// Ombre di Link e dei nemici a terra: la sagoma di ogni sprite viene
// "sdraiata" a terra partendo dai piedi (il pixel piu' basso di ogni colonna),
// inclinata verso il basso a destra come le ombre dello shader, sfocata e
// usata per scurire il fondale. Sprite e HUD non vengono scuriti.
// Fanno ombra solo i pezzi di Link a terra e dei nemici a terra che nel gioco
// hanno l'ombra: per questi l'ombra del gioco si nasconde. I nemici in volo
// (o mentre saltano) tengono l'ombra del gioco; effetti, oggetti in volo e
// resti non fanno ombra. La PPU segna pixel per pixel da quale voce OAM viene
// lo sprite (objShadowOut).

static float *g_shadow, *g_shadow_tmp;
// shadows of who is drawn under the floor tiles (OBJ priority 0-1: the lower
// floor): they fall only where the floor does not cover (FloorCovers)
static float *g_shadow_lo;
static bool g_cast_low[256];  // by code of who casts, from HdFx_ShadowMarks
// shadows of who is drawn over the high priority tiles too (OBJ priority 3):
// they fall on everything. The others (priority 2, Link as a rule) stay under
// the high priority tiles that cover them, a tree top or a wall top
// (FloorCoversHigh)
static float *g_shadow_top;
static bool g_cast_top[256];
static int g_shadow_cap;
// rectangle written in the maps by the last frame (x0, y0, x1, y1) and the
// width it refers to (HdFx_SpriteShadows)
static int g_shadow_dirty[4], g_shadow_dirty_w;
static uint8 *g_shadow_src;   // who casts from this pixel (HdFx_ShadowMarks), 0 nobody
static int g_shadow_src_cap;
static bool g_shadow_src_valid;
static uint16 g_hidden_oam[128];
static uint8 g_hidden_idx[128];
static int g_num_hidden;

extern uint8 g_link_oam_mask[128], g_sprite_oam_owner[128];

// Ombra del gioco (SpriteDraw_Shadow): casella 0x6c (grande) o 0x38 (piccola)
// della prima tabella, palette 4
static bool IsGameShadowTile(uint16 oam1) {
  return (oam1 >> 9 & 7) == 4 && ((oam1 & 0x1ff) == 0x6c || (oam1 & 0x1ff) == 0x38);
}

// Water ripples around an enemy standing in shallow water (SpriteDraw_WaterRipple:
// tiles 0xd8-0xda of the first table, palette 2; the walking Zoras): they lie
// on the water, so they cast no soft shadow
static bool IsWaterRippleTile(uint16 oam1) {
  return (oam1 >> 9 & 7) == 2 && (oam1 & 0x1ff) >= 0xd8 && (oam1 & 0x1ff) <= 0xda;
}

// Nemici che non camminano: volano o fluttuano (corvi, avvoltoi, pipistrelli,
// api, fate, Poe, Bari, Zirro...), stanno in acqua o sui muri, o sono oggetti
// fissi (interruttori, statue, Beamos, trappole, barre di fuoco). Non fanno
// l'ombra morbida: tengono quella del gioco, se ce l'hanno.
// Enemies that fly or hop, even rarely (a woken Stal or Armos, Tektites,
// Blobs, an enemy dropping from the ceiling...): their soft shadow flashed on
// and off with the game's oval at each bounce. One rule for all of them: an
// enemy that has been in the air at least once keeps the game's shadow for
// good and never casts a soft one. The mark (sprite type + 1, so a new enemy
// in the same slot starts clean) is in free RAM: each copy of the neighbour
// areas has its own
void HdFx_SpriteHopStep(int k) {
  uint8 *mark = &g_sprite_hop_age[k];
  uint8 me = sprite_type[k] + 1;
  if (!sprite_state[k])
    *mark = 0;
  else if (sprite_z[k] != 0)
    *mark = me;
  else if (*mark != me)
    *mark = 0;
}

static bool Hopping(int k) {
  return g_sprite_hop_age[k] != 0 && g_sprite_hop_age[k] == (uint8)(sprite_type[k] + 1);
}

static bool IsNotWalkingType(uint8 t) {
  static const uint8 kTypes[] = {
    0x00, 0x01, 0x02, 0x15, 0x19, 0x1c, 0x1e, 0x23, 0x24, 0x2d, 0x38, 0x3a, 0x52,
    0x54, 0x55, 0x59, 0x5b, 0x5c, 0x61, 0x6f, 0x72, 0x79, 0x7d, 0x7e, 0x7f, 0x81,
    0x82, 0x88, 0x8a, 0x8c, 0x90, 0x95, 0x96, 0x97, 0x98, 0x9a, 0xa0, 0xa2, 0xa3,
    0xa4, 0xa8, 0xa9, 0xb2, 0xb3, 0xbe, 0xc5, 0xc6, 0xc8, 0xcf, 0xe3,
    0x14, 0x21,  // oggetti: grata della Citta' dei Ladri, leva dell'acqua
    0xba,        // vortice che porta Link nell'acqua
    0x3b,        // albero da colpire con lo scatto (sopra quello del fondale)
    0xc2,        // falling rock: it touches the ground (z = 0) for one frame at
                 // each bounce, and its soft shadow flashed while its game
                 // shadow went; it always keeps the game shadow
    0x57,        // Desert Palace statue: no soft shadow only while it slides
    0x62,        // the Master Sword in its pedestal: the game draws its shadow
    0xd3,        // Stal awake: it hops and touches the ground for one frame
                 // at each bounce, the same flashing shadow as the falling rock
  };
  for (int i = 0; i < (int)sizeof(kTypes); i++)
    if (kTypes[i] == t)
      return true;
  return false;
}

// Nemici travestiti o nascosti: finche' sembrano un oggetto o non sono usciti
// non fanno ombra morbida, altrimenti l'ombra li tradirebbe (restano col
// disegno originale); la fanno solo da attivi
// Enemies disguised as a piece of the scenery: while they look like it the
// Four Swords shader also paints them as the scenery (HdFx_AsBgBeforeRender)
static bool DisguisedAsScenery(int k) {
  int ai = sprite_ai_state[k];
  switch (sprite_type[k]) {
  // Hoarder under a bush or a rock, only while still: with Link near it runs
  // with its cover on while sprite_delay_main counts (Sprite_Hoarder_Covered)
  case 0x17: case 0x3e: return ai == 0 && !sprite_delay_main[k];
  case 0xd3: return ai == 0;             // Stal, il sasso a teschio, mentre dorme
  case 0xa1: return ai < 2;              // Freezor: statua nel muro finche' non si stacca
  case 0x51: return ai == 0;             // Armos: a statue until it wakes up and hops
  // Eyegore: a statue except while it walks. In some rooms the same sprites
  // are Goriyas (sprite_B set by SpritePrep_Eyegore): ordinary enemies
  case 0x83: case 0x84: return ai != 2 && !sprite_B[k];
  // Desert Palace statues: still until the Book of Mudora is read, then they
  // shake and slide away (ai = byte_7E02F0) and stop for good (ai 128)
  case 0x57: return ai == 0 || (ai & 0x80);
  // Canopy of the lumberjacks' tree, part of the tree until a dash shakes it
  // (ai 1); the falling leaves (subtype2 from 1) are not
  case 0x3b: return ai == 0 && !sprite_subtype2[k];
  // Medallion tablet (Ether, Bombos): a monolith of the scenery until Link
  // reads it with the Master Sword (ai 1, it starts to sink); its dust
  // clouds (subtype2 1) are not
  case 0xf2: return ai == 0 && !sprite_subtype2[k];
  }
  return false;
}

// Scenery sprites that still cast the soft shadow: the medallion tablet
// stands on the ground, while still and while it sinks (not once flat, ai 3)
static bool SceneryWithShadow(int k) {
  return sprite_type[k] == 0xf2 && !sprite_subtype2[k] && sprite_ai_state[k] < 3;
}

// Items for sale with their price digits below: no soft shadow, they lie on
// the counter (sprite 0xBB from 7 on, every shop including the GBA one of
// hd_gbashop.c; the bombs of the bomb shop, 0xB5 1-2). The clerks keep it
static bool ShopItem(int k) {
  uint8 t = sprite_subtype2[k];
  return (sprite_type[k] == 0xbb && t >= 7) || (sprite_type[k] == 0xb5 && (t == 1 || t == 2));
}

static bool HiddenEnemy(int k) {
  int ai = sprite_ai_state[k];
  if (DisguisedAsScenery(k))
    return true;
  switch (sprite_type[k]) {
  case 0x8f: return ai < 2;              // Zol: nascosto o mentre esce dal pavimento
  case 0x64: return ai != 2;             // Debirando: fuori solo quando sputa fuoco
  case 0x73: return sprite_E[k] == 2;    // non e' un nemico: il blocco del Santuario
  case 0x56: return sprite_B[k] < 2;     // walking Zora under water or surfacing: its whirlpool
                                         // is the river Zora's (Zora_Draw), no shadow as 0x55
  // only sand while they come out or go back under it (as the Zol)
  case 0x4c: return ai != 3;             // Geldman: a sand mound
  case 0x71: return ai != 2;             // Leever: sand and rings
  // Agahnim (both fights, his copies too) as a shadow on the floor when he
  // vanishes, slides and comes back, or dark when beaten (frames 12-17): the
  // game draws no shadow under them, they are one
  case 0x7a: return sprite_graphics[k] >= 12;
  }
  return false;
}

// Riga dello schermo della voce OAM i (come in ppu_evaluateSprites)
static int OamScreenY(Ppu *ppu, int i, int bottom) {
  int yy = ppu->oam[i * 2] >> 8;
  int sy = ppu->objYValid ? ppu->objY[i] : yy >= bottom ? yy - 256 : yy;
  return sy - ppu->objBiasY;
}

// The soft shadow rule for the OAM entries of ppu, from the sprites now in RAM:
// cast[i] = entry i casts the soft shadow (0 no, else who: kCastLink or
// kCastEnemy + the enemy's slot, so each one's shadow starts from its own
// feet even when it touches another sprite), hide[i] = entry i is the game's
// shadow of an enemy on the ground (it goes). owner = enemy of each entry
// (0xff none), link = Link's entries (NULL: no Link, a neighbour area's
// copy). False when the soft shadows are off
enum { kCastLink = 1, kCastEnemy = 2 };

bool HdFx_ShadowMarks(Ppu *ppu, int height, const uint8 *owner, const uint8 *link, uint8 *cast, bool *hide) {
  int mod;
  if (!g_config.fx_sprite_shadows || !HdFx_InGameplay(&mod) || ppu->mode == 7)
    return false;
  // the game leaves link_z_coord at 0x00ff when it loads a place (Link on
  // the ground): read as 255 pixels up, Link had no shadow until he moved
  // (falling into a pit or the sky Link is no longer on the ground)
  bool link_on_ground = LinkOam_DrawnHeight() == 0 && link_player_handler_state != kPlayerState_FallingIntoHole;
  // Per ogni nemico: dov'e' la sua ombra del gioco e dove finisce il corpo.
  // Un nemico che cammina e' a terra se non e' in aria (sprite_z) e, quando
  // ha l'ombra del gioco, se questa tocca i piedi: in volo fra corpo e ombra
  // c'e' spazio, anche per chi si alza senza usare sprite_z
  int bottom = height > 224 ? 240 : 224;
  int shadow_top[16], body_bottom[16];
  for (int k = 0; k < 16; k++)
    shadow_top[k] = 1 << 20, body_bottom[k] = -(1 << 20);
  for (int i = 0; i < 128; i++) {
    int o = owner[i];
    if (o >= 16 || (link && link[i]) || (ppu->oam[i * 2] >> 8) == 0xf0)
      continue;
    int y = OamScreenY(ppu, i, bottom);
    int size = (ppu->oam[0x100 + (i >> 3)] >> ((i & 7) * 2) & 2) ? 16 : 8;
    if (IsGameShadowTile(ppu->oam[i * 2 + 1])) {
      if (y < shadow_top[o]) shadow_top[o] = y;
    } else if (y + size > body_bottom[o]) {
      body_bottom[o] = y + size;
    }
  }
  // The ending's characters (ending.c marks their entries): their sprite
  // state and type are leftovers, so only the air mark counts (birds, the
  // ones that hop or rise: g_sprite_hop_age)
  // (the palace scenes run the game's own enemies: the rule of the game)
  bool ending = main_module_index == 26 && !FsEnding_InScenes();
  bool ground[16];
  for (int k = 0; k < 16; k++)
    ground[k] = ending ? !g_sprite_hop_age[k] && sprite_z[k] == 0 &&
                         (shadow_top[k] == (1 << 20) || shadow_top[k] <= body_bottom[k] + 2) :
                ((sprite_state[k] == 9 || sprite_state[k] == 11) && sprite_type[k] < 0xd8 &&
                !IsNotWalkingType(sprite_type[k]) && sprite_z[k] == 0 && !Hopping(k) &&
                !HiddenEnemy(k) && !ShopItem(k) &&
                (shadow_top[k] == (1 << 20) || shadow_top[k] <= body_bottom[k] + 2)) ||
                (sprite_state[k] == 9 && sprite_z[k] == 0 && SceneryWithShadow(k));
  // Fewer flashes (GBA): a hit enemy turns grey with its shadow (HdFx_GreyMarks):
  // while its shadow is grey the game's one stays, grey and shaking with the
  // body, in place of the soft one
  uint8 grey[128], shake[128];
  if (HdFx_GreyMarks(ppu, link, grey, shake))
    for (int i = 0; i < 128; i++)
      if (grey[i] && owner[i] < 16 && IsGameShadowTile(ppu->oam[i * 2 + 1]))
        ground[owner[i]] = false;
  memset(g_cast_low, 0, sizeof(g_cast_low));
  memset(g_cast_top, 0, sizeof(g_cast_top));
  for (int i = 0; i < 128; i++) {
    bool shadow = IsGameShadowTile(ppu->oam[i * 2 + 1]);
    int o = owner[i];
    cast[i] = 0, hide[i] = false;
    if (link && link[i]) {
      cast[i] = !shadow && link_on_ground && !(g_link_dive_timer && player_is_indoors) ? kCastLink : 0;  // sott'acqua al chiuso niente ombra, come su GBA
    } else if (o < 16 && shadow && !ending && DisguisedAsScenery(o)) {
      hide[i] = true;  // a statue has no shadow: the game's one would give it away
    } else if (o < 16 && ground[o]) {
      if (shadow)
        hide[i] = true;
      else
        cast[i] = !IsWaterRippleTile(ppu->oam[i * 2 + 1]) ? kCastEnemy + o : 0;
    }
    if (cast[i] && (ppu->oam[i * 2 + 1] >> 12 & 3) <= 1 && !ppu->objOnTop)
      g_cast_low[cast[i]] = true;  // under the floor tiles: the lower floor
    if (cast[i] && ((ppu->oam[i * 2 + 1] >> 12 & 3) == 3 || ppu->objOnTop))
      g_cast_top[cast[i]] = true;  // over the high priority tiles as well
  }
  return true;
}

// Hides the game's shadow entries marked by HdFx_ShadowMarks (y = 0xF0, not
// drawn); HdFx_ShowHiddenShadows puts them back after the drawing
int HdFx_HideShadows(Ppu *ppu, const bool *hide, uint8 *idx, uint16 *saved) {
  int n = 0;
  for (int i = 0; i < 128; i++)
    if (hide[i]) {
      idx[n] = i, saved[n++] = ppu->oam[i * 2];
      ppu->oam[i * 2] = (ppu->oam[i * 2] & 0xff) | 0xf000;
      ppu->objShowF0[i] = 0;
    }
  return n;
}

void HdFx_ShowHiddenShadows(Ppu *ppu, const uint8 *idx, const uint16 *saved, int n) {
  for (int j = 0; j < n; j++)
    ppu->oam[idx[j] * 2] = saved[j];
}

// The map of the pixels that cast a soft shadow in this frame (the frame's
// width), NULL without soft shadows: the sprites of the neighbour areas,
// drawn apart, add theirs (hd_world.c)
uint8 *HdFx_ShadowSource(void) {
  return g_shadow_src_valid ? g_shadow_src : NULL;
}

// The floor map the PPU fills while it draws the game (FloorCovers)
static void FloorCoverBeforeRender(Ppu *ppu, int width, int height) {
  ppu->floorCoverOut = NULL;
  g_floor_cover_valid = false;
  int n = width * height;
  if (n > g_floor_cover_cap) {
    free(g_floor_cover);
    g_floor_cover = malloc(n);
    g_floor_cover_cap = g_floor_cover ? n : 0;
    if (!g_floor_cover)
      return;
  }
  memset(g_floor_cover, 0, n);
  g_floor_cover_w = width, g_floor_cover_h = height;
  ppu->floorCoverOut = g_floor_cover;
  ppu->floorCoverStride = width;
  ppu->floorCoverOwner = ppu;
}

void HdFx_ShadowsBeforeRender(Ppu *ppu, int width, int height) {
  FloorCoverBeforeRender(ppu, width, height);
  ppu->objShadowOut = NULL;
  g_num_hidden = 0;
  g_shadow_src_valid = false;
  bool hide[128];
  if (!HdFx_ShadowMarks(ppu, height, g_sprite_oam_owner, g_link_oam_mask, ppu->objCastShadow, hide))
    return;
  int n = width * height;
  if (n > g_shadow_src_cap) {
    free(g_shadow_src);
    g_shadow_src = malloc(n);
    g_shadow_src_cap = g_shadow_src ? n : 0;
    if (!g_shadow_src) {
      memset(ppu->objCastShadow, 0, sizeof(ppu->objCastShadow));
      return;
    }
  }
  memset(g_shadow_src, 0, n);
  g_num_hidden = HdFx_HideShadows(ppu, hide, g_hidden_idx, g_hidden_oam);
  ppu->objShadowOut = g_shadow_src;
  ppu->objShadowStride = width;
}

// Pezzi di ghiaccio: il cespuglio congelato portato o lanciato (sprite 0xEC con
// sprite_unk5) e i suoi pezzi (resti 0x48/0x58 della prima tabella con la
// palette 2, che il gioco non usa cosi'). I loro colori sono quelli della
// palette 6 (vasi, rocce e cespugli): ognuno diventa il blu dei nemici
// congelati (colori 1-7 della palette 2) con la luminosita' piu' vicina
// Pieces of a Deadrock broken by the hammer (Deadrock_BreakIntoRock, drawn
// with the grey stone of sprite palette 1): drawn in the Deadrock's palette
// with the colours of the state it was in: the light rim of the pieces (9)
// as its dark outline (5), the light grey (14) and the grey (15) as its
// light and dark brown walking (4, 3) or light and dark purple as stone (6, 7)
static void RecolorDeadrockPieces(Ppu *ppu) {
  extern uint8 g_garnish_recolor[30], g_recolor_oam_pal[128];
  extern uint16 g_recolor_oam_frame[128];
  for (int j = 0; j < 30; j++)
    if (garnish_type[j] != 22)
      g_garnish_recolor[j] = 0;
  for (int v = 0; v < 16; v++) {
    ppu->recolorRemap[0][v] = v == 0 ? 0 : v == 9 ? 5 : v == 15 ? 3 : 4;
    ppu->recolorRemap[1][v] = v == 0 ? 0 : v == 9 ? 5 : v == 15 ? 7 : 6;
  }
  for (int i = 0; i < 128; i++)
    if (g_recolor_oam_frame[i] == (frame_counter | 0x100) && !g_link_oam_mask[i])
      ppu->objRecolor[i] = g_recolor_oam_pal[i];
}

void HdFx_IceBeforeRender(Ppu *ppu) {
  extern uint8 g_ancilla_oam_owner[128];  // ancilla.c
  extern uint16 g_ancilla_oam_frame[128];
  int mod;
  memset(ppu->objIce, 0, sizeof(ppu->objIce));
  memset(ppu->objRecolor, 0, sizeof(ppu->objRecolor));
  if (!HdFx_InGameplay(&mod))
    return;
  RecolorDeadrockPieces(ppu);
  if (!(enhanced_features0 & kFeatures0_BurnAndFreeze))
    return;
  // i blu 1-7 della palette 2 in ordine di luminosita', scelti con la stessa
  // formula di DrawFrozenTile: sollevato il cespuglio resta del colore che
  // aveva a terra. One table for each sprite palette the colours come from
  int order[7];
  IceOrder(ppu, order);
  for (int p = 0; p < 8; p++) {
    ppu->iceRemap[p][0] = 0;
    for (int v = 1; v < 16; v++) {
      uint16 c = ppu->cgram[0x80 + p * 16 + v];
      int l = (c & 31) * 3 + (c >> 5 & 31) * 6 + (c >> 10 & 31);
      float t = 0.30f + 0.70f * l / 310.0f;
      int idx = (int)(t * 6 + 0.5f);
      ppu->iceRemap[p][v] = order[idx < 0 ? 0 : idx > 6 ? 6 : idx];
    }
  }
  for (int i = 0; i < 128; i++) {
    uint16 oam1 = ppu->oam[i * 2 + 1];
    int pal = oam1 >> 9 & 7, chr = oam1 & 0x1ff;
    if (g_link_oam_mask[i])
      continue;
    int o = g_sprite_oam_owner[i], a = g_ancilla_oam_owner[i];
    // pulverized by the hammer (SpriteModule_Poof): already in the game's blue
    if (o < 16 && sprite_state[o] == 2)
      continue;
    // a bomb frozen by the Ice Rod (Bombs_Freeze), not its shadow: its own
    // colours turned into the blues
    bool shadow = chr == 0x6c || chr == 0x38;
    if (o < 16 && sprite_type[o] == 0x4a && sprite_C[o] == 1 && sprite_unk5[o] && !shadow) {
      ppu->objIce[i] = 1 + pal;
      continue;
    }
    if (o == 0xff && g_ancilla_oam_frame[i] == (frame_counter | 0x100) && a < kAncilla_Slots &&
        ancilla_type[a] == 7 && ancilla_item_to_link[a] == 0 && g_bomb_frozen[a] && !shadow) {
      ppu->objIce[i] = 1 + pal;
      continue;
    }
    // the frozen bush (outdoors) and the pieces of ice (also of a bomb)
    if (pal != 2)
      continue;
    if (o < 16)
      ppu->objIce[i] = sprite_type[o] == 0xec && sprite_unk5[o] != 0 ? 1 + 6 : 0;
    else if (!player_is_indoors)
      ppu->objIce[i] = chr == 0x48 || chr == 0x58 ? 1 + 6 : 0;
  }
}

// Fewer flashes (GBA): the GBA draws every piece written for an enemy whose
// obj_prio has palette bits (0xe) with its sprite palette 8, a flat grey
// 0x5ad6 with colour 5 0x39ce (OAM writer 0x80c6efe, palette 0x843b548).
// Here those entries are marked for the PPU (objGrey), with the half of the
// palette the piece has without obj_prio (palettes 4-7 take part in the
// colour math), and the grey goes into colour 0 of sprite palettes 0/1 and 4/5.
// The same writer moves every piece (shadow included) of an enemy whose hit
// timer runs 2 pixels right on the frames the timer is odd: it shakes (objShake)
extern uint8 g_sprite_oam_bits[128];  // sprite.c
static const uint8 kGreyCgram[4] = { 0x80, 0x90, 0xc0, 0xd0 };
static uint16 g_grey_saved[4];
static bool g_grey_set;

// The one rule for who is grey and shakes, for every drawing of the enemies:
// the game, those drawn apart and the areas around (hd_world.c). Only marks
// the entries; link: those of Link, NULL for the copy of an area around.
// True with a grey one
bool HdFx_GreyMarks(const Ppu *ppu, const uint8 *link, uint8 *grey, uint8 *shake) {
  memset(grey, 0, 128);
  memset(shake, 0, 128);
  if (!(enhanced_features0 & kFeatures0_DimFlashesGba) || ppu->mode == 7)
    return false;
  bool any = false;
  // the hit enchanted rock (Garnish17_GbaRockFlash, palette 6: upper half)
  if (link && g_gba_rock_flash_frame == (frame_counter | 0x100) && g_gba_rock_flash_oam < 128) {
    grey[g_gba_rock_flash_oam] = 2;
    any = true;
  }
  for (int i = 0; i < 128; i++) {
    int o = g_sprite_oam_owner[i];
    if (o >= 16 || (link && link[i]))
      continue;
    if (sprite_hit_timer[o])
      shake[i] = (sprite_hit_timer[o] & 1) * 2;
    // the bits the piece was drawn with: the enemy may have changed them since
    if (!(sprite_obj_prio[o] & 0xe) && !sprite_hit_timer[o])
      continue;
    int bits = g_sprite_oam_bits[i];
    if (!bits)
      continue;
    int pal = (ppu->oam[i * 2 + 1] >> 9 & 7) ^ (bits >> 1);
    grey[i] = pal >= 4 ? 2 : 1;
    any = true;
  }
  return any;
}

void HdFx_GreyColors(Ppu *ppu, uint16 saved[4]) {
  for (int i = 0; i < 4; i++) {
    saved[i] = ppu->cgram[kGreyCgram[i]];
    ppu->cgram[kGreyCgram[i]] = (i & 1) ? 0x39ce : 0x5ad6;
  }
}

void HdFx_GreyColorsBack(Ppu *ppu, const uint16 saved[4]) {
  for (int i = 0; i < 4; i++)
    ppu->cgram[kGreyCgram[i]] = saved[i];
}

void HdFx_GreyBeforeRender(Ppu *ppu) {
  g_grey_set = HdFx_GreyMarks(ppu, g_link_oam_mask, ppu->objGrey, ppu->objShake);
  if (g_grey_set)
    HdFx_GreyColors(ppu, g_grey_saved);
}

void HdFx_GreyAfterRender(Ppu *ppu) {
  if (g_grey_set)
    HdFx_GreyColorsBack(ppu, g_grey_saved);
  g_grey_set = false;
}

// Oggetti spinti che da fermi sono caselle del fondale: il blocco dei
// labirinti (Sprite_HandlePushedBlocks_One, Sprite_Dungeon_DrawSinglePushBlock)
// e la lapide (Ancilla24_Gravestone) mentre si muovono sono sprite, e lo
// shader Four Swords smetteva di dipingerli fino a quando si fermavano.
// Chi li disegna segna le voci OAM con il fotogramma (frame_counter | 0x100):
// valgono solo per il fotogramma in cui sono state scritte
static uint16 g_oam_as_bg[128];

void HdFx_OamAsBackground(const void *oam, int n) {
  int i = (int)((const uint8 *)oam - &g_ram[0x800]) >> 2;
  for (; n > 0 && i >= 0 && i < 128; n--, i++)
    g_oam_as_bg[i] = frame_counter | 0x100;
}

// The OAM entries of the enemies disguised as the scenery, from the sprites
// now in RAM (owner: enemy of each entry, link: Link's entries or NULL). Also
// for the copies of the neighbour areas (hd_world.c): a sleeping Stal of the
// area beside was painted only once Link's area took it in
void HdFx_DisguisedMarks(const uint8 *owner, const uint8 *link, uint8 *out) {
  bool disguised[16];
  for (int k = 0; k < 16; k++)
    disguised[k] = sprite_state[k] && DisguisedAsScenery(k);
  for (int i = 0; i < 128; i++)
    out[i] = owner[i] < 16 && !(link && link[i]) && disguised[owner[i]];
}

void HdFx_AsBgBeforeRender(Ppu *ppu) {
  HdFx_DisguisedMarks(g_sprite_oam_owner, g_link_oam_mask, ppu->objAsBg);
  for (int i = 0; i < 128; i++)
    ppu->objAsBg[i] |= g_oam_as_bg[i] == (frame_counter | 0x100);}

// Immersione al chiuso come su GBA (0x80a5298): Link resta sopra il fondale
// della vasca ma la PPU lo mescola a meta' con l'acqua (BG1 sullo schermo
// secondario nelle stanze allagate); prima spariva sotto il fondale
void HdFx_DiveBeforeRender(Ppu *ppu) {
  bool on = g_link_dive_timer && player_is_indoors;
  for (int i = 0; i < 128; i++)
    ppu->objUnderWater[i] = on && g_link_oam_mask[i];
}

// Super bomba come su GBA (0x8116afc, sprite affine a doppia dimensione):
// segue Link gonfiandosi e sgonfiandosi con il contatore dei fotogrammi,
// lato = (288 -/+ seno / 4) / 256 (0,875x - 1,375x, periodo 256 fotogrammi);
// posata, nell'ultimo secondo prima dello scoppio cresce da 1x a 2x
// The size of the super bomb (256 = 1x) for frame_counter fc, around the
// middle of its 16x16 picture; 0 when it is not scaled (GBA fixes off)
// The GBA swelling and shrinking: (288 -/+ sine / 4) / 256, 256 frames
static int SuperBombPulse(uint8 fc) {
  int v = (int)(256 * sinf((fc & 127) * 3.14159265f / 128)) >> 2;
  return fc & 128 ? 288 + v : 288 - v;
}

static int SuperBombScale(uint8 fc) {
  if (!(enhanced_features0 & kFeatures0_GbaMinorFixes))
    return 0;
  int s;
  if (super_bomb_indicator_unk2 <= 1) {
    s = 512 - super_bomb_indicator_unk1 * 256 / 62;
  } else {
    s = SuperBombPulse(fc);
  }
  return IntMax(s, 1);
}

void HdFx_MarkBigBomb(int oam_index, int k) {
  if (g_num_big_bombs < 4 && oam_index >= 0 && oam_index < 128) {
    g_big_bomb_oam[g_num_big_bombs] = (uint8)oam_index;
    g_big_bomb_owner[g_num_big_bombs++] = (int8)k;
  }
}

void HdFx_ClearBigBombs(void) {
  g_num_big_bombs = 0;
}

void HdFx_SuperBombBeforeRender(Ppu *ppu) {
  memset(ppu->objScale, 0, sizeof(ppu->objScale));
  // the ending after the palace (GBA 0x8116afc there too): it only swells
  // and shrinks, with the GBA fixes; without them it stays as it is
  if (FsEnding_InScenes() && (enhanced_features0 & kFeatures0_GbaMinorFixes)) {
    for (int j = 0; j < g_num_big_bombs; j++) {
      int i = g_big_bomb_oam[j];
      if ((ppu->oam[i * 2 + 1] & 0xff) == 0x22)
        ppu->objScale[i] = (uint16)SuperBombPulse(frame_counter);
    }
    return;
  }
  // The bomb that looks like the head of the maiden (GBA fixes,
  // SpriteBomb_GbaMaidenHead): the GBA bomb calls the same 0x8116afc when its
  // frame is 1 (0x80e54d2), so it swells and shrinks as the super bomb
  for (int i = 0; i < 128; i++) {
    int o = g_sprite_oam_owner[i];
    if (o < 16 && SpriteBomb_GbaMaidenHead(o) && (ppu->oam[i * 2 + 1] & 0xff) == 0x22)
      ppu->objScale[i] = (uint16)SuperBombPulse(frame_counter);
  }
  if (follower_indicator != 13 ||
      g_super_bomb_oam >= 128 || (ppu->oam[g_super_bomb_oam * 2 + 1] & 0xff) != 0x22)
    return;
  ppu->objScale[g_super_bomb_oam] = (uint16)SuperBombScale(frame_counter);
}

void HdFx_ShadowsAfterRender(Ppu *ppu) {
  for (int j = 0; j < g_num_hidden; j++)
    ppu->oam[g_hidden_idx[j] * 2] = g_hidden_oam[j];
  g_num_hidden = 0;
  g_shadow_src_valid = ppu->objShadowOut != NULL;
  ppu->objShadowOut = NULL;
  g_floor_cover_valid = ppu->floorCoverOut != NULL;
  ppu->floorCoverOut = NULL;
}

// Blur of the rectangle [x0, x1) x [y0, y1) of a w x h map
static void BoxBlurF(const float *src, float *dst, int w, int h, int dx, int dy,
                     int x0, int y0, int x1, int y1) {
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++) {
      float s = 0;
      for (int k = -1; k <= 1; k++) {
        int xx = x + k * dx, yy = y + k * dy;
        if (xx >= 0 && xx < w && yy >= 0 && yy < h)
          s += src[yy * w + xx];
      }
      dst[y * w + x] = s * (1.0f / 3);
    }
}

// Trinexx lies on the floor, wide and low: the shadow of who stands (each
// column from its own feet) made it a thin blade under the head, and its
// shell, which the game draws on BG1, had none. All its pieces (shell, legs,
// tail, necks, heads, and the snake left without the shell) are one body
// whose outline falls to the right and down by its height, which follows
// the thickness of the body there: much for the shell, little for the tail.
static bool IsTrinexxCode(int who) {
  if (who < kCastEnemy || who >= kCastEnemy + 16)
    return false;
  uint8 type = sprite_type[who - kCastEnemy];
  return type >= 0xcb && type <= 0xcd;
}

// Its shell joins the map of who casts (TrinexxBodyAsSprite: in its room
// BG1, layer 0, holds nothing else)
static void AddTrinexxShell(const uint8 *pixels, int pitch, int width, int height, int slot) {
  for (int y = 0; y < height; y++) {
    const uint32 *row = (const uint32 *)(pixels + y * pitch);
    for (int x = 0; x < width; x++)
      if ((row[x] >> 24) == 0)
        g_shadow_src[y * width + x] = kCastEnemy + slot;
  }
}

// Marks in map the shadow of the pixels of Trinexx within the sources' box
// (x0, y0, x1, y1) and widens box to what it wrote. tmp: the length of the
// vertical run of each pixel (the marks cover the sources too, so the blur
// overwrites it)
static void TrinexxShadow(float *map, float *tmp, int width, int height, int x0, int y0, int x1, int y1, int box[4]) {
  enum { kMaxHeight = 11 };
  for (int x = x0; x < x1; x++)
    for (int y = y0, e; y < y1; y = e) {
      for (e = y; e < y1 && IsTrinexxCode(g_shadow_src[e * width + x]); e++) {}
      for (int i = y; i < e; i++)
        tmp[i * width + x] = (float)(e - y);
      e += e == y;
    }
  for (int y = y0; y < y1; y++)
    for (int x = x0, e; x < x1; x = e) {
      for (e = x; e < x1 && IsTrinexxCode(g_shadow_src[y * width + e]); e++) {}
      for (int i = x; i < e; i++) {
        int h = IntMin(IntMin((int)tmp[y * width + i], e - x) * 2 / 5, kMaxHeight);
        for (int t = 0; t <= h; t++) {
          int sx = i + t, sy = y + t / 2;
          if (sx >= width || sy >= height)
            break;
          map[sy * width + sx] = 1;
        }
        box[0] = IntMin(box[0], i), box[1] = IntMin(box[1], y);
        box[2] = IntMax(box[2], IntMin(i + h + 1, width)), box[3] = IntMax(box[3], IntMin(y + h / 2 + 1, height));
      }
      e += e == x;
    }
}

void HdFx_SpriteShadows(uint8 *pixels, int pitch, int width, int height) {
  int mod;
  if (!g_config.fx_sprite_shadows || !HdFx_InGameplay(&mod) || !g_shadow_src_valid)
    return;
  int n = width * height;
  if (n > g_shadow_cap) {
    free(g_shadow), free(g_shadow_tmp), free(g_shadow_lo), free(g_shadow_top);
    g_shadow = malloc(n * sizeof(float));
    g_shadow_tmp = malloc(n * sizeof(float));
    g_shadow_lo = malloc(n * sizeof(float));
    g_shadow_top = malloc(n * sizeof(float));
    g_shadow_cap = g_shadow && g_shadow_tmp && g_shadow_lo && g_shadow_top ? n : 0;
    g_shadow_dirty_w = 0;  // new maps: cleared whole
    if (!g_shadow_cap)
      return;
  }
  // Only the rectangle with shadows is worked on: the maps are cleared where
  // the previous frame wrote (or entirely after a size change), the sources
  // are looked for in their bounding box, and the blur and the darkening stay
  // within the marks plus the blur reach (2 pixels). Same result as the whole
  // screen, at a fraction of the cost.
  int dx0 = g_shadow_dirty[0], dy0 = g_shadow_dirty[1], dx1 = g_shadow_dirty[2], dy1 = g_shadow_dirty[3];
  if (g_shadow_dirty_w != width) {
    memset(g_shadow, 0, n * sizeof(float));
    memset(g_shadow_tmp, 0, n * sizeof(float));
    memset(g_shadow_lo, 0, n * sizeof(float));
    memset(g_shadow_top, 0, n * sizeof(float));
    g_shadow_dirty_w = width, dx0 = dy0 = dx1 = dy1 = 0;
  }
  for (int y = dy0; y < dy1; y++) {
    memset(g_shadow + y * width + dx0, 0, (dx1 - dx0) * sizeof(float));
    memset(g_shadow_tmp + y * width + dx0, 0, (dx1 - dx0) * sizeof(float));
    memset(g_shadow_lo + y * width + dx0, 0, (dx1 - dx0) * sizeof(float));
    memset(g_shadow_top + y * width + dx0, 0, (dx1 - dx0) * sizeof(float));
  }
  memset(g_shadow_dirty, 0, sizeof(g_shadow_dirty));
  int trinexx = TrinexxSlot();
  if (trinexx >= 0)
    AddTrinexxShell(pixels, pitch, width, height, trinexx);
  // and the lowest row of each one who casts: its feet, for the columns
  // where a sprite in front of it hides them
  int sx0 = width, sx1 = 0, sy0 = height, sy1 = 0;
  int feet[256];
  for (int i = 0; i < 256; i++)
    feet[i] = -1;
  for (int y = 0; y < height; y++) {
    const uint8 *src = g_shadow_src + y * width;
    static const uint8 kNone[64];
    for (int x = 0; x < width; x++)
      if (!(x & 63) && x + 64 <= width && !memcmp(src + x, kNone, 64)) {
        x += 63;
      } else if (src[x]) {
        if (x < sx0) sx0 = x;
        if (x >= sx1) sx1 = x + 1;
        if (y < sy0) sy0 = y;
        sy1 = y + 1;
        feet[src[x]] = y;
      }
  }
  bool any = false, any_lo = false, any_top = false;
  int mx0 = width, mx1 = 0, my0 = height, my1 = 0;
  // In the ending the place names are drawn over the characters: a piece of
  // a character under a letter still casts its shadow (it went when a name
  // passed over Link and his uncle)
  bool ending = HdFx_EndingScene() != 0;
  // a sprite painted as the scenery (layer kPpuLayerObjAsBg) casts too when
  // its entry is marked (SceneryWithShadow: the medallion tablet)
#define CASTS(p) (IsSprite(p) || (p) >> 24 == kPpuLayerObjAsBg || (ending && IsHud(p)))
  // Each column is cut where who casts changes: a sprite touching another
  // one (an enemy behind Link, two soldiers side by side) keeps its own
  // shadow, from its own feet. Before, the two shapes were one and the shadow
  // of the one behind started from the feet of the one in front, under that
  // one's shadow: it was gone as soon as a sprite came near
  for (int x = sx0; x < sx1; x++) {
    int y = sy0;
    while (y < sy1) {
      int who = g_shadow_src[y * width + x];
      if (!who || (trinexx >= 0 && IsTrinexxCode(who)) || !CASTS(*(uint32 *)(pixels + y * pitch + x * 4))) {
        y++;
        continue;
      }
      int y0 = y;
      while (y < sy1 && CASTS(*(uint32 *)(pixels + y * pitch + x * 4)) && g_shadow_src[y * width + x] == who)
        y++;
      int foot = y - 1;
      // cut by another sprite that casts, in front of this one's feet: the
      // feet are this one's lowest row
      if (y < sy1 && g_shadow_src[y * width + x] && feet[who] > foot)
        foot = feet[who];
      // ogni pixel alto h sopra i piedi finisce spostato a destra e in basso
      for (int yy = y0; yy <= foot; yy++) {
        int h = foot - yy;
        int sx = x + (h * 5 + 5) / 10, sy = foot + (h * 3 + 10) / 20;
        if (sx < width && sy < height) {
          if (g_cast_low[who])
            g_shadow_lo[sy * width + sx] = 1, any_lo = true;
          else if (g_cast_top[who])
            g_shadow_top[sy * width + sx] = 1, any_top = true;
          else
            g_shadow[sy * width + sx] = 1;
          any = true;
          if (sx < mx0) mx0 = sx;
          if (sx >= mx1) mx1 = sx + 1;
          if (sy < my0) my0 = sy;
          if (sy >= my1) my1 = sy + 1;
        }
      }
    }
  }
#undef CASTS
  if (trinexx >= 0 && sx0 < sx1) {
    // drawn over everything, as its sprites (OBJ priority 3)
    int box[4] = { mx0, my0, mx1, my1 };
    TrinexxShadow(g_shadow_top, g_shadow_tmp, width, height, sx0, sy0, sx1, sy1, box);
    mx0 = box[0], my0 = box[1], mx1 = box[2], my1 = box[3];
    if (mx0 < mx1)
      any = any_top = true;
  }
  if (!any)
    return;
  dx0 = IntMax(mx0 - 2, 0), dx1 = IntMin(mx1 + 2, width);
  dy0 = IntMax(my0 - 2, 0), dy1 = IntMin(my1 + 2, height);
  g_shadow_dirty[0] = dx0, g_shadow_dirty[1] = dy0, g_shadow_dirty[2] = dx1, g_shadow_dirty[3] = dy1;
  for (int pass = 0; pass < 2; pass++) {
    BoxBlurF(g_shadow, g_shadow_tmp, width, height, 1, 0, dx0, dy0, dx1, dy1);
    BoxBlurF(g_shadow_tmp, g_shadow, width, height, 0, 1, dx0, dy0, dx1, dy1);
    if (any_lo) {
      BoxBlurF(g_shadow_lo, g_shadow_tmp, width, height, 1, 0, dx0, dy0, dx1, dy1);
      BoxBlurF(g_shadow_tmp, g_shadow_lo, width, height, 0, 1, dx0, dy0, dx1, dy1);
    }
    if (any_top) {
      BoxBlurF(g_shadow_top, g_shadow_tmp, width, height, 1, 0, dx0, dy0, dx1, dy1);
      BoxBlurF(g_shadow_tmp, g_shadow_top, width, height, 0, 1, dx0, dy0, dx1, dy1);
    }
  }
  for (int y = dy0; y < dy1; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    const float *m = g_shadow + y * width, *ml = g_shadow_lo + y * width, *mt = g_shadow_top + y * width;
    for (int x = dx0; x < dx1; x++) {
      // priority 2 shadows go under the high priority tiles (a tree top),
      // the lower floor's under every floor tile, priority 3 ones on all
      float v = (FloorCoversHigh(x, y) ? 0 : m[x]) + (any_lo && !FloorCovers(x, y) ? ml[x] : 0) +
                (any_top ? mt[x] : 0);
      if (v < 0.01f || IsSprite(row[x]) || IsHud(row[x]) || (trinexx >= 0 && (row[x] >> 24) == 0))
        continue;
      float k = 1.0f - 0.42f * (v > 1 ? 1 : v);
      row[x] = ScaleUnderWhite(row[x], k);
    }
  }
}

// ---------------------------------------------------------------------------
// Sky or ground. On Death Mountain and at the Pyramid the background (where the
// terrain is transparent) is the sky with the clouds, which the shader must
// leave as it is: layer 3 (not used outdoors) instead of 5. But it also shows
// in thin strips around the crowns of the trees, and there it is ground: not
// painted, the shadows and the clouds of the shader skip it and leave squares.
// Sky is the background within kSkyReach pixels of an empty 8x8 cell. The rule
// looks at the map, not at the picture, so it is the same in Link's area, in
// the images of the areas around (hd_world.c, all their background is 3) and
// at the edge of the screen, where only a piece of the cells is in view
enum { kSkyReach = 10 };

static bool IsEmptyCell(int wx, int wy) {
  bool inside = HdWorld_InsideCurrentArea(wx, wy);
  if (HdWorld_Active() && (!inside || HdWorld_BackgroundFromImages() || HdWorld_WarpShowsOldWorld()))
    return HdWorld_IsEmptyCell(wx, wy);
  if (!inside)
    return false;
  Ppu *ppu = g_zenv.ppu;
  uint16 e = Overworld_GetMap8AtLocation((uint16)wx >> 3, (uint16)wy);
  const uint16 *t = &ppu->vram[(ppu->bgLayer[1].tileAdr + (e & 0x3ff) * 16) & 0x7fff];
  for (int i = 0; i < 16; i++)
    if (t[i])
      return false;
  return true;
}

static bool IsBackdropCell(int wx, int wy) {
  return HdFx_IsBackdropArea(HdWorld_Active() ? HdWorld_AreaHeadAt(wx, wy) : BYTE(overworld_screen_index));
}

// Pixels from the pixel p (0-7) of a cell to the cell d cells away
static inline int CellDistance(int p, int d) {
  return d > 0 ? d * 8 - p : d < 0 ? p - d * 8 - 7 : 0;
}

void HdFx_MarkBackdrop(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y) {
  int mod;
  // the sky behind the Pyramid stays without brush strokes during the wave
  // after Agahnim too, as in the mirror's (only a mark on the pixels: the
  // wave stays the game's)
  bool live = HdFx_InGameplay(&mod);
  if (!live && AgahnimWaveOutdoors())
    live = true, mod = 9;
  if (!live || mod != 9 || overworld_screen_index >= 0x80)
    return;
  // (screen row 0 is background row 1, as in HdWorld_Composite)
  int cam_x = (int16)BG2HOFS_copy + bias_x - (width - 256) / 2, cam_y = (int16)BG2VOFS_copy + bias_y + 1;
  int cx0 = cam_x >> 3, cx1 = (cam_x + width - 1) >> 3;
  int cy0 = cam_y >> 3, cy1 = (cam_y + height - 1) >> 3;
  // the cells in view and two more around: 0 not looked up yet, 1 terrain, 2 empty
  static uint8 *cells;
  static int cap;
  int cw = cx1 - cx0 + 5, n = cw * (cy1 - cy0 + 5);
  if (n > cap) {
    free(cells);
    cells = malloc(n);
    cap = cells ? n : 0;
    if (!cells)
      return;
  }
  memset(cells, 0, n);
  for (int cy = cy0; cy <= cy1; cy++) {
    for (int cx = cx0; cx <= cx1; cx++) {
      if (!IsBackdropCell(cx * 8, cy * 8))
        continue;
      int sx = cx * 8 - cam_x, sy = cy * 8 - cam_y;
      int near_n = -1;  // empty cells around, looked up at the first background pixel
      int8 near_x[25], near_y[25];
      for (int y = IntMax(sy, 0); y < IntMin(sy + 8, height); y++) {
        uint32 *row = (uint32 *)(pixels + y * pitch);
        for (int x = IntMax(sx, 0); x < IntMin(sx + 8, width); x++) {
          uint32 l = row[x] >> 24;
          if (l != 5 && l != 3)
            continue;
          if (near_n < 0) {
            near_n = 0;
            for (int dy = -2; dy <= 2; dy++) {
              for (int dx = -2; dx <= 2; dx++) {
                uint8 *c = &cells[(cy - cy0 + 2 + dy) * cw + (cx - cx0 + 2 + dx)];
                int wx = (cx + dx) * 8, wy = (cy + dy) * 8;
                if (!*c)
                  *c = IsBackdropCell(wx, wy) && IsEmptyCell(wx, wy) ? 2 : 1;
                if (*c == 2)
                  near_x[near_n] = dx, near_y[near_n++] = dy;
              }
            }
          }
          bool sky = false;
          for (int i = 0; i < near_n && !sky; i++)
            sky = CellDistance(x - sx, near_x[i]) <= kSkyReach && CellDistance(y - sy, near_y[i]) <= kSkyReach;
          row[x] = (row[x] & 0x00ffffff) | (sky ? 3u : 5u) << 24;
        }
      }
    }
  }
}


// After loading a quick save: the room in view is the loaded one, and the
// particles, window rays and lightning of the old place are gone
void HdFx_ResetAfterLoad(void) {
  g_hd_loaded_room = dungeon_room_index;
  g_num_particles = 0;
  g_shaft_room = -1;
  g_flash = 0, g_flash_rise = false;
  memset(g_boom_ghost, 0, sizeof(g_boom_ghost));
  memset(g_hammer_wave, 0, sizeof(g_hammer_wave));
}

// Rewind and quick saves (zelda_rtl.c HdAnim_IO): rain, particles, boomerang copies,
// hammer waves, window light, fog and the other effects that move with time
// go back with the game; the same calls save and load
void HdFx_RewindIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_rng) F(g_last_frame) F(g_fx_frames)
  F(g_boom_ghost) F(g_boom_ghost_frame) F(g_boom_ghost_seen) F(g_boom_ghost_timer) F(g_boom_ghost_count)
  F(g_hammer_wave) F(g_hammer_wave_frame)
  F(g_particles) F(g_num_particles)
  F(g_shafts) F(g_num_shafts) F(g_shaft_room) F(g_shaft_timer)
  F(g_drops) F(g_drops_init) F(g_flash) F(g_flash_rise)
  F(g_fog_t) F(g_fog_last_frame) F(g_blur_amount) F(g_white_floor)
#undef F
}

// GBA minor fixes: on GBA the light cone of a dark room is a layer in front of
// the sprites, so no sprite shows in the dark. The SNES darkens only the
// sprites of palettes 4-7 (color math): the others (the Bumpers, the
// anti-fairies...) stayed in sight. While Link passes to another room the one
// left stays dark until it has faded out, also when the new room is lit
// (dung_want_lights_out_copy, as in DungeonTransition_RunFiltering)
bool HdFx_DarkCoversSprites(void) {
  if (!(enhanced_features0 & kFeatures0_GbaMinorFixes) || main_module_index != 7)
    return false;
  return dung_want_lights_out || (dung_want_lights_out_copy && submodule_index != 0);
}

// The fade of the game to and from a dark room leaves out the colors of Link,
// his sword and his shield (0xD8-0xDF, 0xF0-0xFF): on the SNES Link stays in
// sight in the black; with the darkness over the sprites a strip of him
// showed beside a warp door while the camera moved (0xE9 to 0xFC of the
// Palace of the Four Swords). On GBA the darkness covers him too.
// His colors take the level that a color at full intensity has at that point
// of the fade, from the aux palette each time (not step by step), so a fade
// that does not end where it began (spiral stairs between a lit and a dark
// room) cannot leave them wrong; HdFx_DarkPaletteFilterCheck puts them back
// once the fade is over
static bool g_dark_faded;

static void DarkSetFadedColors(int level) {
  for (int i = 0xd8; i < 0x100; i++) {
    if (i == 0xe0)
      i = 0xf0;
    uint16 a = aux_palette_buffer[i];
    main_palette_buffer[i] = ((a & 0x1f) * level / 31) | ((a >> 5 & 0x1f) * level / 31) << 5 |
                             ((a >> 10 & 0x1f) * level / 31) << 10;
  }
  flag_update_cgram_in_nmi++;
}

void HdFx_DarkPaletteFilterStep(int level) {
  if (!HdFx_DarkCoversSprites()) {
    HdFx_DarkPaletteFilterCheck();
    return;
  }
  g_dark_faded = true;
  DarkSetFadedColors(level);
}

void HdFx_DarkPaletteFilterCheck(void) {
  if (g_dark_faded && !HdFx_DarkCoversSprites()) {
    g_dark_faded = false;
    DarkSetFadedColors(31);
  }
}

// Rewind only (zelda_rtl.c Rewind_FrameIO): the clocks of the sprites, the warp door, the fade
// to a dark room
void HdFx_RewindFrameIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_sprite_clock) F(g_sprite_moving)
  F(g_warp_room) F(g_warp_dx) F(g_warp_dy) F(g_dark_faded)
#undef F
}

// Rewind only (zelda_rtl.c Rewind_DrawIO): BG1 moving by itself, the blur of the menus
void HdFx_RewindDrawIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_bg1_dx) F(g_bg1_dy) F(g_bg1_room) F(g_bg1_moves) F(g_blur_frame)
#undef F
}
