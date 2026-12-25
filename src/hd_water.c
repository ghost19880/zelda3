// Acqua come in Four Swords Adventures (opzione FxWater). Lavora sull'immagine
// gia' disegnata, sui pixel d'acqua marcati con il layer 7 (HdFx_MarkWater):
//  1. profondita' e schiuma: il colore si schiarisce verso le rive e attorno a
//     sassi e pali, con una fascia di schiuma e increspature che si allontanano;
//  2. superficie viva: macchie chiare che scorrono piano;
//  3. cascate (caselle 0x1ca-0x1cd con la palette 7, piu' i bordi diagonali e
//     l'entrata nascosta): colonne che scorrono, bordo chiaro in cima (solo
//     dove c'e' la cima vera), schiuma e nebbia alla base;
//  4. vasche dei villaggi (caselle 0x126/0x127/0x136/0x137): per il gioco
//     non sono acqua, ma la loro acqua si disegna come le fontane.
// Le luci (illuminazione dinamica, ombre morbide, buio) restano: il colore
// nuovo si moltiplica per il rapporto fra il pixel illuminato e lo stesso
// pixel prima delle luci (HdWater_BeforeEffects ne fa una copia).
// The steps that find the shore look at the whole picture in groups of pixels
// (Group) and then only at the few they are about, on the game's thread; the
// painting goes by pieces of the picture, on a few more (hd_par.c).
#if (defined(_M_X64) || defined(__SSE2__)) && !defined(__TINYC__)
#define WATER_SSE2 1  // 16 pixels at a time (Group below)
#include <emmintrin.h>
#ifdef _MSC_VER
#include <intrin.h>
#endif
#else
#define WATER_SSE2 0
#endif
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "hd_water.h"
#include "hd_fx.h"
#include "hd_par.h"
#include "hd_light.h"
#include "hd_world.h"
#include "hd_zoom.h"
#include "tile_detect.h"
#include "overworld.h"
#include "hd_burn.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "dungeon.h"
#include "snes/ppu.h"
#include "hd_fspalace.h"
#include "hd_trans.h"

// The world the screen shows: at the start of a world change (portal, mirror)
// the area index is already the new one while the old world is still drawn,
// and the water of the Light World got the Dark World rules (black foam over
// its pale dots) for a few frames
static bool DarkWorldShown(void) {
  return ((overworld_screen_index & 0x40) != 0) != HdWorld_WarpShowsOldWorld();
}

enum {
  kLayerHud = 2,
  kLayerWater = 7,
  kDistUnit = 3,          // distanze in terzi di pixel (passi 3 e 4)
  kBlurRadius = 7,        // media dei colori dell'acqua (toglie il disegno a righe dello SNES)
  kMaxMist = 320,
};

// Groups of pixels for the steps that look at the whole picture, one byte per
// pixel: 16 at a time with SSE2 (every 64-bit PC), 8 in an integer elsewhere
// (TCC, ARM). A test gives a mask, GroupBits a bit per pixel
#if WATER_SSE2
enum { kGroup = 16 };
typedef __m128i Group;
static inline Group GroupLoad(const uint8 *p) { return _mm_loadu_si128((const __m128i *)p); }
static inline void GroupStore(uint8 *p, Group a) { _mm_storeu_si128((__m128i *)p, a); }
static inline Group GroupOf(int v) { return _mm_set1_epi8((char)v); }
static inline Group GroupIs(const uint8 *p, int v) { return _mm_cmpeq_epi8(GroupLoad(p), _mm_set1_epi8((char)v)); }
static inline Group GroupAtLeast(const uint8 *p, int v) {
  Group a = GroupLoad(p);
  return _mm_cmpeq_epi8(_mm_max_epu8(a, _mm_set1_epi8((char)v)), a);
}
static inline Group GroupAnd(Group a, Group b) { return _mm_and_si128(a, b); }
static inline Group GroupOr(Group a, Group b) { return _mm_or_si128(a, b); }
static inline Group GroupAndNot(Group a, Group b) { return _mm_andnot_si128(b, a); }  // a and not b
// any of these bits
static inline Group GroupHas(const uint8 *p, int bits) {
  Group none = _mm_cmpeq_epi8(_mm_and_si128(GroupLoad(p), _mm_set1_epi8((char)bits)), _mm_setzero_si128());
  return _mm_andnot_si128(none, _mm_set1_epi8(-1));
}
// sprite layers (4 and 6) of colours 0xLLRRGGBB
static inline Group GroupSpriteLayer(const uint32 *p) {
#define LAYERS(n) _mm_srli_epi32(_mm_loadu_si128((const __m128i *)(p + n)), 24)
  Group a = _mm_packs_epi32(LAYERS(0), LAYERS(4)), b = _mm_packs_epi32(LAYERS(8), LAYERS(12));
#undef LAYERS
  return _mm_cmpeq_epi8(_mm_and_si128(_mm_packus_epi16(a, b), _mm_set1_epi8((char)0xfd)), _mm_set1_epi8(4));
}
// a bit per pixel
static inline unsigned GroupBits(Group a) { return (unsigned)_mm_movemask_epi8(a); }
static inline int LowestBit(unsigned m) {
#ifdef _MSC_VER
  unsigned long i;
  _BitScanForward(&i, m);
  return (int)i;
#else
  return __builtin_ctz(m);
#endif
}
#else
enum { kGroup = 8 };
// (a mask has only the top bit of each byte)
typedef uint64 Group;
#define EACH_BYTE(v) ((uint64)(v) * 0x0101010101010101ull)
#define TOP_BITS 0x8080808080808080ull
static inline Group GroupLoad(const uint8 *p) { return *(const uint64 *)p; }
// top bit of the bytes that are not 0
#define NOT_ZERO(t) ((((t) & ~TOP_BITS) + ~TOP_BITS | (t)) & TOP_BITS)
static inline Group GroupIs(const uint8 *p, int v) {
  uint64 t = *(const uint64 *)p ^ EACH_BYTE(v);
  return NOT_ZERO(t) ^ TOP_BITS;
}
static inline Group GroupAtLeast(const uint8 *p, int v) {
  uint64 a = *(const uint64 *)p, b = EACH_BYTE(v), low = (a | TOP_BITS) - (b & ~TOP_BITS);
  return ((a & ~b) | (~(a ^ b) & low)) & TOP_BITS;
}
static inline Group GroupHas(const uint8 *p, int bits) {
  uint64 t = *(const uint64 *)p & EACH_BYTE(bits);
  return NOT_ZERO(t);
}
#define GroupAnd(a, b) ((a) & (b))
#define GroupOr(a, b) ((a) | (b))
#define GroupAndNot(a, b) ((a) & ~(b))
static inline Group GroupSpriteLayer(const uint32 *p) {
  const uint64 *q = (const uint64 *)p;
  uint64 m = 0;
  for (int k = 0; k < 4; k++) {
    uint64 t = (q[k] >> 24 & 0x000000fd000000fdull) ^ 0x0000000400000004ull;
    t = (0x0000010000000100ull - t) & 0x0000010000000100ull;  // where it is 0
    if (t)
      m |= ((t >> 1 & 0x80) | (t >> 25 & 0x8000)) << k * 16;
  }
  return m;
}
static inline unsigned GroupBits(Group a) { return (unsigned)((a >> 7) * 0x0102040810204080ull >> 56); }
static inline int LowestBit(unsigned m) {
  static const uint8 kLowest[16] = { 0, 0, 1, 0, 2, 0, 1, 0, 3, 0, 1, 0, 2, 0, 1, 0 };
  return m & 15 ? kLowest[m & 15] : 4 + kLowest[m >> 4];
}
#endif

static inline float FloatMin(float a, float b) {
  return a < b ? a : b;
}
static inline float FloatMax(float a, float b) {
  return a > b ? a : b;
}

// Threads worth waking up for a job on n pixels, besides the game's own: it
// costs too. TCC does no optimisation, each pixel takes much longer there
#ifdef __TINYC__
enum { kPixelsPerThread = 5000 };
#else
enum { kPixelsPerThread = 20000 };
#endif

// The pictures of the steps, one value per pixel, in rows of g_stride: the
// width in whole groups of 16 pixels plus one group of margin, and a row of
// margin above and below. The margin is never water nor land (g_kind 0):
// the steps look at the pixels around without checking the edges
enum { kPixAlign = 16 };
static int g_stride, g_rows;
static uint32 *g_pre;     // l'immagine prima di ombre e luci
static bool g_pre_valid;
// Che cosa e' ogni pixel: 0 altro, 1 acqua, 2 cascata, 3 riva (terreno), 6 sprite
// sopra la cascata o il getto (non la interrompono), 7 sprite sopra l'acqua
// (acqua per i calcoli, ma lo sprite non si ridipinge). Valori di passaggio
// dentro i singoli passi: 4 e 5 (segni da riempire o da scartare)
static uint8 *g_kind;
static uint8 *g_depth;    // 0 = non si sa, 1 = acqua alta (0x08), 2 = acqua bassa (0x09)
static uint8 *g_fixed;    // 1 = onda animata dello SNES: acqua in ogni fase (g_anim_var)
static uint8 *g_spr;      // 1 = pixel di uno sprite: un buco per l'acqua (FillSpriteHoles)
                          // 2 = a place name of the ending: kept, but water and shore come
                          // from the real background under it, not from the nearest pixel
static uint8 *g_near;     // g_near_cap - distance (ComputeDistance); steps done in the
                          // steps that go from pixel to pixel (GrowShore, GrowBluishWater)
static int g_near_cap;
static uint8 *g_look;     // what its colour looks like (MarkColors)
static uint32 *g_queue;   // lists of pixels, two values per pixel of the picture
static uint8 *g_buf;      // all of them, one after the other
static int g_buf_cap;

// Distance of pixel i, in thirds of pixel, up to g_near_cap
static inline int DistAt(int i) {
  return g_near_cap - g_near[i];
}

static uint8 g_flood[4096];
static int g_flood_room = -1;
static uint8 g_flood_bridge[4096];  // passerelle sopra l'acqua allagata
static bool g_flood_bridge_valid;

void HdWater_ClearFlood(void) {
  memset(g_flood, 0, sizeof(g_flood));
  g_flood_bridge_valid = false;
  g_flood_room = dungeon_room_index;
}

void HdWater_MarkFlood(int pos) {
  g_flood[pos & 0xfff] = 1;
}

// stanza della diga (anche prima di tirare la leva); mentre la chiusa si
// riempie l'acqua si vede solo dentro la finestra che scende (HdFx_MarkWater)
enum { kDamRoom = 0x10b };
static bool FloodRoom(void) {
  return player_is_indoors && dungeon_room_index == kDamRoom;
}

// Dungeon_LoadAttribute_Selectable (scale, passaggi fra stanze) ricarica la
// tabella a pezzi: nella fase 1 sono gia' nuovi solo i primi
// dung_draw_height_indicator, gli altri sono della stanza di prima; nelle fasi
// 1 e 2 mancano ancora scale e interruttori sopra le caselle (le scale della
// stanza della leva hanno sotto caselle d'acqua: un alone bianco). La tabella
// finita si calcola qui su una copia della RAM, che poi torna com'era
// Nello scorrimento fra due stanze si vedono la vecchia e la nuova, ma la
// tabella e' una: per la vecchia vale la copia presa quando era ferma
static uint8 g_attr_cache[0x2000], g_attr_prev[0x2000];
static bool g_attr_cached;
static int g_attr_prev_room = -1;

// The finished table on a copy of the RAM: the tiles from tile_from on (none
// if tile_from < 0), then stairs, switches and the other objects
static void BuildAttrCache(int tile_from) {
  static uint8 save[sizeof(g_ram)];
  memcpy(save, g_ram, sizeof(g_ram));
  if (tile_from >= 0) {
    for (int i = tile_from; i < 0x2000; i++) {
      uint16 e = dung_bg2[i];
      uint8 v = attributes_for_tile[e & 0x3ff];
      dung_bg2_attr_table[i] = v >= 0x10 && v < 0x1c ? v | e >> 14 : v;  // come il gioco
    }
  }
  Dungeon_LoadObjectAttribute();
  memcpy(g_attr_cache, dung_bg2_attr_table, sizeof(g_attr_cache));
  memcpy(g_ram, save, sizeof(g_ram));
  g_attr_cached = true;
}

// Ending room: what the game does after drawing a room it enters
// (Dungeon_LoadAndDrawRoom in Module06): the attributes of the room's tile
// set (0x140-0x1bf), then the whole table, on a copy of the RAM
static void BuildEndingAttrCache(void) {
  static uint8 save[sizeof(g_ram)];
  memcpy(save, g_ram, sizeof(g_ram));
  Dungeon_LoadCustomTileAttr();
  Dungeon_LoadAttributeTable();
  memcpy(g_attr_cache, dung_bg2_attr_table, sizeof(g_attr_cache));
  memcpy(g_ram, save, sizeof(g_ram));
}

// Every game frame, also the ones not drawn (turbo): the table of the still
// room, for when it is the one being left
void HdWater_KeepAttrs(void) {
  int st = overworld_map_state;
  if (main_module_index == 7 && submodule_index == 0 && (st == 0 || st == 5)) {
    memcpy(g_attr_prev, dung_bg2_attr_table, sizeof(g_attr_prev));
    g_attr_prev_room = dungeon_room_index;
  }
}

void HdWater_PrepareAttrs(void) {
  g_attr_cached = false;
  // Ending rooms (HdFx_EndingScene: Sanctuary, fairy fountain, smithy): the
  // game draws them without the attributes of their tiles and without their
  // attribute table, which stay those of the last room played (no water in
  // the fountain). Built once per scene, when the room is drawn (the odd step
  // after the loading one)
  static int ending_scene = -1;
  if (HdFx_EndingScene() == 7) {
    if (!(submodule_index & 1))
      return;
    if (ending_scene != submodule_index) {
      BuildEndingAttrCache();
      ending_scene = submodule_index;
    }
    g_attr_cached = true;
    return;
  }
  ending_scene = -1;
  if (main_module_index != 7)
    return;
  int st = overworld_map_state;
  if (submodule_index == 0 && (st == 0 || st == 5))
    return;  // (kept by HdWater_KeepAttrs)
  // (nella fase 0 la tabella e' gia' giusta: dopo lo specchio la stanza e'
  // caricata tutta, con l'acqua della chiusa che le caselle non hanno)
  if (st != 1 && st != 2)
    return;
  BuildAttrCache(st == 1 ? dung_draw_height_indicator : -1);
}

// Tabella degli attributi finita della stanza caricata (anche luci, buche...)
const uint8 *HdWater_AttrTable(void) {
  return g_attr_cached ? g_attr_cache : dung_bg2_attr_table;
}

uint8 HdWater_DungAttr(int i, int wx, int wy) {
  i &= 0x1fff;
  int room = (wy >> 9 & 15) << 4 | (wx >> 9 & 15);
  // Vitreous' room: the tiles of his slime have the attributes of water,
  // and the HD water drew a square of water over it
  if (room == 0x90)
    return 0;
  // the room left is drawn in its square, the one beside the new room after
  // a warp door (HdTrans_OldRoomSquare): its water vanished there
  int sq = HdTrans_OldRoomSquare();
  int prev = sq >= 0 ? sq : g_attr_prev_room & 0xff;
  if (HdFx_DungeonPassing() && room == prev && room != (dungeon_room_index & 0xff))
    return g_attr_prev[i];
  // frozen water (hd_burn.c) is ice for the game: the HD water still flows
  // under the ice, and shows in the holes of the thaw
  return HdBurn_UnfrozenAttr(i, g_attr_cached ? g_attr_cache[i] : dung_bg2_attr_table[i]);
}

// Le case non sono labirinti (cur_palace_index_x2 0xff): nei labirinti le
// stesse caselle sono altre cose
bool HdWater_IsTubCell(int pos) {
  if ((cur_palace_index_x2 & 0xff) != 0xff)
    return false;
  uint16 e = dung_bg2[pos & 0xfff];
  int t = e & 0x3ff;
  return ((e >> 10) & 7) == 4 && ((t >= 0x1a0 && t <= 0x1a3) || t == 0x194 || t == 0x195);
}

// Interno della vasca: viola-blu (695cdb, bordo scuro 382ab1); il bordo
// marrone della vasca resta com'e' e fa da riva
bool HdWater_IsTubColor(uint32 c) {
  int r = c >> 16 & 0xff, g = c >> 8 & 0xff, b = c & 0xff;
  return b >= r + 50 && b >= g + 50;
}

// Dallo stato del gioco (bit 0x800 della stanza: leva tirata), cosi' vale
// anche caricando uno stato salvato: le caselle si ricalcolano se mancano
bool HdWater_IsFlood(int pos) {
  if (!FloodRoom() || !(dung_savegame_state_bits & 0x800))
    return false;
  if (g_flood_room != kDamRoom)
    Dungeon_MarkWaterFlooring();
  return g_flood[pos & 0xfff];
}

// Passerelle sopra l'acqua della diga: caselle non allagate fra due caselle
// allagate della stessa riga (o colonna), al massimo 12, che cominciano e
// finiscono con la ringhiera (attributo 0x02). L'acqua passa sotto: niente riva
static void FindFloodBridges(void) {
  memset(g_flood_bridge, 0, sizeof(g_flood_bridge));
  for (int pass = 0; pass < 2; pass++) {
    for (int a = 0; a < 64; a++) {
      for (int b = 1; b < 63; b++) {
        int p0 = pass ? b * 64 + a : a * 64 + b, step = pass ? 64 : 1;
        if (g_flood[p0] || !g_flood[p0 - step] || dung_bg2_attr_table[p0] != 0x02)
          continue;
        int e = b;
        while (e < 64 && !g_flood[pass ? e * 64 + a : a * 64 + e])
          e++;
        int pl = pass ? (e - 1) * 64 + a : a * 64 + e - 1;
        if (e < 64 && e - b <= 12 && dung_bg2_attr_table[pl] == 0x02)
          for (int i = b; i < e; i++)
            g_flood_bridge[pass ? i * 64 + a : a * 64 + i] = 1;
        b = e;
      }
    }
  }
  g_flood_bridge_valid = true;
}

static bool FloodBridgeAt(int wx, int wy) {
  int pos = HdWater_DungPos(wx, wy);
  if (!FloodRoom() || !(dung_savegame_state_bits & 0x800))
    return false;
  HdWater_IsFlood(pos);  // ricalcola le caselle allagate se mancano
  if (!g_flood_bridge_valid)
    FindFloodBridges();
  return g_flood_bridge[pos];
}

static inline uint32 Hash2(int x, int y) {
  uint32 h = (uint32)x * 374761393u + (uint32)y * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return h ^ (h >> 16);
}

static inline float Rnd(int x, int y) {
  return (Hash2(x, y) & 0xffff) * (1.0f / 65535.0f);
}

// Rumore a valori, morbido, fra 0 e 1
static float Noise(float x, float y) {
  float fx = floorf(x), fy = floorf(y);
  int ix = (int)fx, iy = (int)fy;
  float tx = x - fx, ty = y - fy;
  tx = tx * tx * (3 - 2 * tx), ty = ty * ty * (3 - 2 * ty);
  float a = Rnd(ix, iy), b = Rnd(ix + 1, iy), c = Rnd(ix, iy + 1), d = Rnd(ix + 1, iy + 1);
  return a + (b - a) * tx + (c - a) * ty + (a - b - c + d) * tx * ty;
}

static uint32 g_water_rng = 0x9e3779b9u;  // (HdWater_RewindIO)
// The area of the last frame of play outdoors, for the scroll to the next
// one (left_area in HdWater_Apply). In the rewind and in quick saves: one
// made during the scroll took the area of the session before
static int s_rest_area = -1;
static float Rand01(void) {
  uint32 s = g_water_rng;
  s ^= s << 13, s ^= s >> 17, s ^= s << 5;
  g_water_rng = s;
  return (s & 0xffffff) * (1.0f / 16777216.0f);
}

// Colore (0-15) del pixel della casella animata dell'acqua "tile" (0-31) nella
// fase ph (0-2): le tre fasi stanno nella RAM a 0xa680 (0x400 l'una), riga
// row, bit = 7 - colonna
static inline int AnimTilePixel(int ph, int tile, int row, int bit) {
  const uint8 *p = &g_ram[0xa680 + ph * 0x400 + tile * 32];
  return HdFx_Pixel4bpp(p[row * 2] | p[row * 2 + 1] << 8, p[16 + row * 2] | p[17 + row * 2] << 8, bit);
}

static bool InScene(int *mod_out) {
  // off as soon as the zoom makes the picture larger (hd_zoom.c): on all that
  // water it is the slowest of the effects, and the game's own water shows
  return g_config.fx_water && !HdZoom_Big() && HdFx_InGameplay(mod_out);
}

static bool EnsureBuffers(int w, int h) {
  int stride = ((w + kPixAlign - 1) & ~(kPixAlign - 1)) + kPixAlign, n = stride * (h + 2);
  if (stride == g_stride && h == g_rows)
    return true;
  enum { kBytes = 4 + 2 * 4 + 6 };  // g_pre, g_queue, then the six of one byte
  if (n > g_buf_cap) {
    uint8 *p = realloc(g_buf, (size_t)n * kBytes);
    if (!p)
      return false;
    g_buf = p, g_buf_cap = n;
  }
  memset(g_buf, 0, (size_t)n * kBytes);
  g_pre = (uint32 *)g_buf + stride;
  g_queue = (uint32 *)g_buf + n;
  uint8 *b = g_buf + (size_t)n * 12 + stride;
  g_kind = b, g_depth = b + n, g_fixed = b + n * 2, g_spr = b + n * 3, g_near = b + n * 4, g_look = b + n * 5;
  g_stride = stride, g_rows = h;
  return true;
}

// Sprite trasparenti sull'acqua (la regina delle fate che sale dalla vasca,
// la fata grassa della Piramide): la PPU li somma allo schermo secondario,
// cioe' all'acqua del gioco, e attraverso lo sprite si vedeva l'acqua
// originale. La PPU scrive qui il colore dello sprite da solo (objMathOut):
// sotto questi pixel l'acqua HD si dipinge (KeepSpritesOverWater) e poi lo
// sprite si somma all'acqua nuova come fa la PPU (AddSeeThroughSprites)
static uint32 *g_obj_math;
static int g_obj_math_cap;
static bool g_obj_math_valid;
static int g_num_see_through;

void HdWater_BeforeRender(Ppu *ppu, int width, int height) {
  int mod;
  ppu->objMathOut = NULL;
  g_obj_math_valid = false;
  if (!InScene(&mod) || ppu->mode == 7)
    return;
  int n = width * height;
  if (n > g_obj_math_cap) {
    uint32 *p = realloc(g_obj_math, n * sizeof(uint32));
    if (!p)
      return;
    g_obj_math = p, g_obj_math_cap = n;
  }
  memset(g_obj_math, 0, n * sizeof(uint32));
  ppu->objMathOut = g_obj_math;
  ppu->objMathStride = width;
}

void HdWater_AfterRender(Ppu *ppu) {
  g_obj_math_valid = ppu->objMathOut != NULL;
  ppu->objMathOut = NULL;
}

void HdWater_BeforeEffects(uint8 *pixels, int pitch, int width, int height) {
  int mod;
  g_pre_valid = false;
  if (!InScene(&mod) || !EnsureBuffers(width, height))
    return;
  for (int y = 0; y < height; y++)
    memcpy(g_pre + y * g_stride, pixels + y * pitch, width * sizeof(uint32));
  g_pre_valid = true;
}

// ---------------------------------------------------------------------------
// Caselle delle cascate

// Casella 8x8 (numero, palette, ribaltamenti) del terreno nel punto del mondo,
// anche fuori dall'area corrente col mondo continuo; -1 se non si sa
static int CellEntry(int wx, int wy) {
  if (wx < 0 || wy < 0)
    return -1;
  if (overworld_screen_index >= 0x80) {
    // Special areas (Zora's waterfall...) go on in the world past their edge
    // (south of the waterfall the river of the Light World): a cell past the
    // edge is the edge's own, not the far side of the map, so no shore there
    wx = IntMin(IntMax(wx, ow_scroll_vars0.xstart), ow_scroll_vars0.xend + 255);
    wy = IntMin(IntMax(wy, ow_scroll_vars0.ystart), ow_scroll_vars0.yend + 223);
  }
  int shown = HdFx_OwShownEntry(wx, wy);
  if (shown >= 0)
    return shown;
  if (HdWorld_Active() && (HdWorld_BackgroundFromImages() || !HdWorld_InsideCurrentArea(wx, wy))) {
    int m16 = HdWorld_WorldTile(wx, wy);
    if (m16 >= 0)
      return GetMap16toMap8Table()[m16 * 4 + ((wy >> 3) & 1) * 2 + ((wx >> 3) & 1)];
    if (!HdWorld_InsideCurrentArea(wx, wy))
      return -1;
  }
  return Overworld_GetMap8AtLocation((uint16)wx >> 3, (uint16)wy);
}

int HdWater_OwEntry(int wx, int wy) {
  return CellEntry(wx, wy);
}

// Le cascate dell'esterno (Cascata dei Desideri, Dominio di Zora e le altre):
// bordo in cima 0x1ca-0x1cb, corpo 0x1cc, fondo 0x1cd, sempre con la palette 7
// (HdWater_IsWaterfallEntry, hd_water.h)

// Bordi diagonali delle cascate (palette 7): mezza casella e' cascata, il
// resto roccia. Nel Dominio di Zora e alla Cascata dei Desideri
static bool IsWaterfallEdgeTile(int t) {
  return t == 0x1c8 || t == 0x1e5 || t == 0x1e6 || (t >= 0x1f3 && t <= 0x1f6);
}

// A fall cell 0x1ca-0x1cd within two cells of (wx, wy) on the side dir
static bool FallNear(int wx, int wy, int dir) {
  for (int i = 1; i <= 2; i++)
    if (HdWater_IsWaterfallEntry(CellEntry(wx + dir * 8 * i, wy)))
      return true;
  return false;
}

// The outdoor cell at world pixel (wx, wy) belongs to a waterfall, as the HD
// water draws it (FindFallParts): the falls 0x1ca-0x1cd, the water with
// palette 7 between them (the hidden entrance of the Waterfall of Wishing)
// and the diagonal edges beside them. Ice never covers them (hd_burn.c)
bool HdWater_IsFallCellAt(int wx, int wy) {
  int e = CellEntry(wx, wy);
  if (e < 0 || (e >> 10 & 7) != 7)
    return false;
  if (HdWater_IsWaterfallEntry(e))
    return true;
  bool left = FallNear(wx, wy, -1), right = FallNear(wx, wy, 1);
  return IsWaterfallEdgeTile(e & 0x3ff) ? left || right : left && right;
}

// caselle esaminate anche oltre i bordi dello schermo (kCellMargin per lato):
// un ponte si riconosce dall'acqua ai due lati, che puo' essere fuori schermo
enum { kCellMargin = 20, kScreenCellsX = 72 + 2 * kCellMargin, kScreenCellsY = 34 + 2 * kCellMargin };
// (zoomed out, hd_zoom.c, the picture is larger: up to 1024 rows in 18:9)
enum { kMaxCellsX = 262 + 2 * kCellMargin, kMaxCellsY = 132 + 2 * kCellMargin };
static int g_ncx = kScreenCellsX, g_ncy = kScreenCellsY;  // cells in use (ClassifyCells)

// casella (indici di g_cells e delle altre tabelle) del pixel x, y dello
// schermo; restituisce la colonna, la riga va in *cy
static inline int CellXY(int x, int y, int cam_x, int cam_y, int ext, int *cy) {
  int wx = x - ext + cam_x, wy = y + cam_y;
  int cx = (wx >> 3) - (((cam_x - ext) & ~7) >> 3) + kCellMargin;
  *cy = (wy >> 3) - ((cam_y & ~7) >> 3) + kCellMargin;
  return cx;
}
enum { kCellOther, kCellFall, kCellWater, kCellUnknown, kCellShallow, kCellBridge, kCellSky,
       kCellFallEdge, kCellTrough, kCellWarp };
static uint8 g_cells[kMaxCellsY][kMaxCellsX];
// casella animata (onde sulla riva, 32 caselle dalla kAnimFirst): numero da 0,
// bit 8 ribaltata in orizzontale, bit 9 in verticale; -1 se non lo e'
static int16 g_cell_anim[kMaxCellsY][kMaxCellsX];
// Mondo Oscuro: ogni casella animata (anche bordi e diagonali della riva,
// che non hanno l'attributo dell'acqua), -1 se no (MarkDarkShoreCells)
static int16 g_cell_shore[kMaxCellsY][kMaxCellsX];
static uint8 g_cell_attr[kMaxCellsY][kMaxCellsX];
static int16 g_cell_entry[kMaxCellsY][kMaxCellsX];  // casella 8x8 senza ribaltamenti, -1 se non si sa
static bool g_cell_lip[kMaxCellsY][kMaxCellsX];     // cima vera di una cascata

static inline bool IsWaterCell(int v) {
  return v == kCellWater || v == kCellShallow;
}

// Ponti sull'acqua (quello del castello, quello del lago Hylia...): l'acqua
// passa sotto, quindi i loro lati non sono una riva e non fanno schiuma. Un
// ponte e' una fila di celle non d'acqua, larga da 4 a 16 celle, con acqua ai
// due capi, le ringhiere (attributo 0x02) come prima e ultima cella e in
// mezzo il piano su cui si cammina (0x00); e i suoi lati sono dritti e
// paralleli: la stessa fila si ripete per almeno 12 celle di lunghezza,
// contando anche dove le ringhiere (le stesse caselle) continuano sulla terra
// (il ponte del fiume a est del castello passa su sole 7 celle d'acqua).
// Isole (anche quelle con i bordi 0x02, lago Hylia) e sassi non sono cosi'
enum { kBridgeMinLength = 12 };
static uint32 g_bridge_tag[kMaxCellsY][kMaxCellsX];

static void FindBridges(void) {
  for (int pass = 0; pass < 2; pass++) {
    int n = pass ? g_ncx : g_ncy, len = pass ? g_ncy : g_ncx;
#define CELL(a, i) (pass ? g_cells[i][a] : g_cells[a][i])
#define ATTR(a, i) (pass ? g_cell_attr[i][a] : g_cell_attr[a][i])
#define TAG(a, i) (*(pass ? &g_bridge_tag[i][a] : &g_bridge_tag[a][i]))
#define ENT(a, i) (pass ? g_cell_entry[i][a] : g_cell_entry[a][i])
    for (int cy = 0; cy < g_ncy; cy++)
      memset(g_bridge_tag[cy], 0, g_ncx * sizeof(g_bridge_tag[0][0]));
    // file candidate: TAG sulla prima cella = inizio e fine della fila
    bool found = false;
    for (int a = 0; a < n; a++) {
      for (int b = 1; b < len - 1; b++) {
        if (!IsWaterCell(CELL(a, b - 1)) || IsWaterCell(CELL(a, b)) || ATTR(a, b) != 0x02)
          continue;
        int rail = 0;
        while (b + rail < len && ATTR(a, b + rail) == 0x02)
          rail++;
        int e = b, deck = 0;
        while (e < len && !IsWaterCell(CELL(a, e)) && CELL(a, e) != kCellUnknown)
          deck += ATTR(a, e) == 0x00, e++;
        if (e < len && IsWaterCell(CELL(a, e)) && e - b >= 4 && deck >= 2 && ATTR(a, e - 1) == 0x02) {
          // il ponte finisce con la ringhiera dopo il piano, larga come quella
          // d'inizio: un sasso attaccato alla ringhiera (castello) resta un
          // sasso, con la sua schiuma
          int last = e - 1;
          while (ATTR(a, last) != 0x00)
            last--;
          int end = last + 1;
          while (end < e && end <= last + rail && ATTR(a, end) == 0x02)
            end++;
          if (end - b <= 16)
            TAG(a, b) = ((uint32)end << 16 | b) + 1, found = true;
        }
        b = e - 1;
      }
    }
    // ponte solo dove la stessa fila (stesso inizio e stessa fine) si ripete
    for (int a = 0; a < n && found; a++) {
      for (int b = 0; b < len; b++) {
        uint32 tag = TAG(a, b);
        if (!tag)
          continue;
        int lo = a, hi = a;
        while (lo > 0 && TAG(lo - 1, b) == tag) lo--;
        while (hi < n - 1 && TAG(hi + 1, b) == tag) hi++;
        // le ringhiere che continuano sulla terra (stesse caselle ai due lati)
        int end = (tag - 1) >> 16;
        int16 e0 = ENT(a, b), e1 = ENT(a, end - 1);
        while (lo > 0 && e0 >= 0 && ENT(lo - 1, b) == e0 && ENT(lo - 1, end - 1) == e1)
          lo--;
        while (hi < n - 1 && e0 >= 0 && ENT(hi + 1, b) == e0 && ENT(hi + 1, end - 1) == e1)
          hi++;
        if (hi - lo + 1 < kBridgeMinLength)
          continue;
        for (int r = lo; r <= hi; r++)
          for (int i = b; i < end; i++)
            if (!IsWaterCell(CELL(r, i))) {
              if (pass) g_cells[i][r] = kCellBridge; else g_cells[r][i] = kCellBridge;
            }
      }
    }
#undef CELL
#undef ATTR
#undef TAG
#undef ENT
  }
}

bool HdWater_IsSky(int wx, int wy) {
  int col = wx >> 9, row = wy >> 9;
  if ((row == 0 && col >= 3) || (row == 1 && col >= 3 && col <= 6))
    return true;
  // la Piramide (Mondo Oscuro, 0x5b) non e' cielo: il vuoto attorno alla cima
  // e' il colore di fondo, che HdFx_MarkWater non segna come acqua, e il
  // fossato sotto e' acqua vera (prima restava com'era, senza acqua HD)
  return false;
}

// Vero se c'e' una cella di cascata (cima, corpo o fondo) nella stessa fila,
// a sinistra (dir -1) o a destra (dir 1), a non piu' di due celle
static bool FallBeside(int cy, int cx, int dir) {
  for (int i = 1; i <= 2; i++) {
    int x = cx + dir * i;
    if (x >= 0 && x < g_ncx && g_cells[cy][x] == kCellFall)
      return true;
  }
  return false;
}

static bool LipBeside(int cy, int cx) {
  for (int i = -2; i <= 2; i++) {
    int x = cx + i;
    if (i && x >= 0 && x < g_ncx && g_cells[cy][x] == kCellFall && g_cell_lip[cy][x])
      return true;
  }
  return false;
}

// Le parti delle cascate che non sono le caselle 0x1ca-0x1cd:
// - l'acqua con la palette 7 in mezzo a una cascata (l'entrata nascosta della
//   Cascata dei Desideri, caselle 0x1c6/0x1c7) e' cascata: deve sembrare una
//   cascata come le altre;
// - i bordi diagonali accanto alla cascata: i loro pixel blu sono cascata (il
//   resto e' roccia), con la cima se sono accanto alla cima
static void FindFallParts(void) {
  for (int cy = 0; cy < g_ncy; cy++) {
    for (int cx = 0; cx < g_ncx; cx++) {
      int e = g_cell_entry[cy][cx], v = g_cells[cy][cx];
      if (e < 0 || (e >> 10 & 7) != 7)
        continue;
      // (0x1c6/0x1c7 sono anche onde animate della riva: qui non lo sono,
      // se no l'entrata si vedeva come acqua in mezzo alla cascata)
      if (IsWaterCell(v) && FallBeside(cy, cx, -1) && FallBeside(cy, cx, 1))
        g_cells[cy][cx] = kCellFall, g_cell_anim[cy][cx] = -1;
    }
    for (int cx = 0; cx < g_ncx; cx++) {
      int e = g_cell_entry[cy][cx];
      // 0x1c8, accanto alla cima, per il gioco e' acqua (0x08)
      int v = g_cells[cy][cx];
      if (e < 0 || (e >> 10 & 7) != 7 || (v != kCellOther && !IsWaterCell(v)) || !IsWaterfallEdgeTile(e & 0x3ff))
        continue;
      if (FallBeside(cy, cx, -1) || FallBeside(cy, cx, 1)) {
        g_cells[cy][cx] = kCellFallEdge;
        g_cell_lip[cy][cx] = LipBeside(cy, cx);
        g_cell_anim[cy][cx] = -1;  // 0x1c8 non e' un'onda: angoli bianchi in cima
      }
    }
  }
}

// Vasche dei villaggi: 2 file di caselle con la palette 7, 0x126/0x127 sopra
// e 0x136/0x137 sotto (la stessa casella + 0x10). Dentro i pixel azzurri
// sono acqua
bool HdWater_IsTroughPair(int e, int b) {
  if (e < 0 || b < 0 || (e >> 10 & 7) != 7 || (b >> 10 & 7) != 7)
    return false;
  int t = e & 0x3ff;
  return (t == 0x126 || t == 0x127) && (b & 0x3ff) == t + 0x10;
}

bool HdWater_IsRockEntry(int e) {
  int t = e & 0x3ff;
  return e >= 0 && (e >> 10 & 7) == 7 && (t == 0x1e1 || t == 0x1cf);
}

static void FindTroughs(void) {
  for (int cy = 0; cy < g_ncy - 1; cy++) {
    for (int cx = 0; cx < g_ncx; cx++) {
      if (HdWater_IsTroughPair(g_cell_entry[cy][cx], g_cell_entry[cy + 1][cx]) && g_cells[cy][cx] == kCellOther &&
          g_cells[cy + 1][cx] == kCellOther)
        g_cells[cy][cx] = g_cells[cy + 1][cx] = kCellTrough;
    }
  }
}

// Onde animate dello SNES sulla riva (caselle 0x1c0-0x1df all'aperto): i
// pixel scuri degli archi cambiano a ogni fase (ogni 9 fotogrammi) e la riva
// HD, fatta coi colori, saltava avanti e indietro (archi presi per sassi con
// la schiuma, soprattutto quando la terra e' fuori dallo schermo). Un pixel
// che cambia fra le tre fasi e' sempre acqua; quelli fissi seguono i colori.
// g_anim_var[0][casella][riga]: bit 7 - x se il pixel cambia; [1]: the same
// for the tile flipped left to right
static uint8 g_anim_var[2][32][8];
static int g_anim_first = -1;   // prima casella animata, -1 se non si sa

static void ComputeAnimMask(void) {
  g_anim_first = -1;
  if (animated_tile_vram_addr != 0x3c00)
    return;
  g_anim_first = (animated_tile_vram_addr - 0x2000) >> 4;
  for (int tile = 0; tile < 32; tile++) {
    for (int row = 0; row < 8; row++) {
      uint8 diff = 0, flipped = 0;
      int idx0[8];
      for (int ph = 0; ph < 3; ph++) {
        for (int x = 0; x < 8; x++) {
          int v = AnimTilePixel(ph, tile, row, 7 - x);
          if (ph == 0)
            idx0[x] = v;
          else if (v != idx0[x])
            diff |= 0x80 >> x, flipped |= 1 << x;
        }
      }
      g_anim_var[0][tile][row] = diff, g_anim_var[1][tile][row] = flipped;
    }
  }
}

// The animated cell (g_cell_anim) under the pixel (x, y) of the screen, -1 if
// none; in px, py the pixel of its tile, flips included
static inline int AnimCellAt(int x, int y, int cam_x, int cam_y, int ext, int *px, int *py) {
  int cy, cx = CellXY(x, y, cam_x, cam_y, ext, &cy);
  if (cx < 0 || cy < 0 || cx >= g_ncx || cy >= g_ncy)
    return -1;
  int a = g_cell_anim[cy][cx];
  if (a < 0)
    return -1;
  *px = (x - ext + cam_x) & 7, *py = (y + cam_y) & 7;
  if (a & 0x100) *px = 7 - *px;
  if (a & 0x200) *py = 7 - *py;
  return a;
}

// Il pixel (x, y) dello schermo e' un pixel che cambia di una casella animata?
static bool AnimWaterPixel(int x, int y, int cam_x, int cam_y, int ext) {
  int px, py, a = AnimCellAt(x, y, cam_x, cam_y, ext, &px, &py);
  if (a < 0)
    return false;
  return (g_anim_var[0][a & 0x1f][py] >> (7 - px) & 1) != 0;
}

// Nel Mondo Chiaro le onde animate della riva non hanno sempre l'attributo
// dell'acqua, ma anche i fiori sono animati: contano solo le caselle animate
// accanto all'acqua, o accanto (al massimo 2 passi) a quelle che lo sono
static void KeepShoreAnim(void) {
  static uint8 keep[kMaxCellsY][kMaxCellsX];
  for (int cy = 0; cy < g_ncy; cy++)
    for (int cx = 0; cx < g_ncx; cx++)
      keep[cy][cx] = g_cells[cy][cx] == kCellWater || g_cells[cy][cx] == kCellShallow;
  for (int step = 0; step < 3; step++) {
    for (int cy = 0; cy < g_ncy; cy++) {
      for (int cx = 0; cx < g_ncx; cx++) {
        if (keep[cy][cx] || g_cell_anim[cy][cx] < 0)
          continue;
        for (int dy = -1; dy <= 1 && !keep[cy][cx]; dy++)
          for (int dx = -1; dx <= 1; dx++) {
            int y = cy + dy, x = cx + dx;
            if (y >= 0 && x >= 0 && y < g_ncy && x < g_ncx && keep[y][x] && keep[y][x] < 2 + step) {
              keep[cy][cx] = 2 + step;
              break;
            }
          }
      }
    }
  }
  for (int cy = 0; cy < g_ncy; cy++)
    for (int cx = 0; cx < g_ncx; cx++)
      if (!keep[cy][cx])
        g_cell_anim[cy][cx] = -1;
}

typedef struct CellJob {
  int width, height, cam_x, cam_y, ext;
  bool any[kHdParMaxParts];
} CellJob;

static void CellRows(void *ctx, int part, int begin, int end) {
  CellJob *j = (CellJob *)ctx;
  int width = j->width, height = j->height, cam_x = j->cam_x, cam_y = j->cam_y, ext = j->ext;
  bool world = overworld_screen_index < 0x80;  // non nelle aree speciali (Dominio di Zora...)
  bool dark = DarkWorldShown(), game_map = world && !HdWorld_BackgroundFromImages();
  const uint8 *attr8 = GetMap8toTileAttr();
  int x0 = ((cam_x - ext) & ~7) - kCellMargin * 8, y0 = (cam_y & ~7) - kCellMargin * 8;
  bool any = false;
  for (int cy = begin; cy < end; cy++) {
    bool in_map = false;  // cells of the current area, from the game's map (CellEntry)
    for (int cx = 0; cx < g_ncx; cx++) {
      int wx = x0 + cx * 8, wy = y0 + cy * 8;
      if (cx == 0 || (wx & 511) == 0)
        in_map = game_map && wx >= 0 && wy >= 0 && HdWorld_InsideCurrentArea(wx, wy);
      uint8 v = kCellOther;
      g_cell_attr[cy][cx] = 0;
      g_cell_entry[cy][cx] = -1;
      g_cell_lip[cy][cx] = false;
      g_cell_anim[cy][cx] = -1;
      g_cell_shore[cy][cx] = -1;
      if (world && HdWater_IsSky(wx, wy)) {
        v = kCellSky;
      } else if (wx < cam_x - ext + width + kCellMargin * 8 && wy < cam_y + height + kCellMargin * 8) {
        int e = in_map ? Overworld_GetMap8AtLocation((uint16)wx >> 3, (uint16)wy) : CellEntry(wx, wy);
        if (e >= 0) {
          g_cell_attr[cy][cx] = attr8[e & 0x1ff];
          g_cell_entry[cy][cx] = (int16)(e & 0x1fff);
          g_cell_lip[cy][cx] = HdWater_IsWaterfallEntry(e) && (e & 0x3ff) <= 0x1cb;
          // il portale fra i due mondi (0x1df, attributo 0x4b) e' una casella
          // animata come le onde della riva, ma non e' acqua; nel Mondo Oscuro
          // anche i fiori (crocette chiare): li' contano solo le caselle d'acqua
          // (nel Mondo Chiaro alcune onde della riva hanno altri attributi)
          int at = (e & 0x3ff) - g_anim_first, ea = attr8[e & 0x1ff];
          // animated cell: tile number, flips (bits 8-9) and palette (bits 10-12)
          bool anim = g_anim_first >= 0 && at >= 0 && at < 32 && !HdWater_IsWaterfallEntry(e) && ea != 0x4b;
          int16 code = (int16)(at | (e & 0x4000 ? 0x100 : 0) | (e & 0x8000 ? 0x200 : 0) | (e & 0x1c00));
          if (dark && anim)
            g_cell_shore[cy][cx] = code;
          if (anim && (!dark || HdWater_IsWaterAttr((uint8)ea)))
            g_cell_anim[cy][cx] = code;
        }
        if (e < 0)
          v = kCellUnknown;
        else if (HdWater_IsWaterfallEntry(e))
          v = kCellFall, any = true;
        else if (attr8[e & 0x1ff] == 0x08)
          v = kCellWater;
        else if (attr8[e & 0x1ff] == 0x09)
          v = kCellShallow;
        else if (attr8[e & 0x1ff] == 0x4b)
          v = kCellWarp;
      }
      g_cells[cy][cx] = v;
    }
  }
  j->any[part] |= any;
}

// Che cosa e' ogni cella 8x8 della vista all'aperto: cascata, acqua (attributo
// 0x08/0x09) o altro. Vero se c'e' una cascata
static bool ClassifyCells(int width, int height, int cam_x, int cam_y, int ext) {
  g_ncx = IntMin(IntMax(kScreenCellsX, width / 8 + 2 + 2 * kCellMargin), kMaxCellsX);
  g_ncy = IntMin(IntMax(kScreenCellsY, height / 8 + 2 + 2 * kCellMargin), kMaxCellsY);
  CellJob j = { width, height, cam_x, cam_y, ext };
  // the maps of the areas are read here, once: not by the threads
  int x0 = IntMax(cam_x - ext - (kCellMargin + 1) * 8, 0), y0 = IntMax(cam_y - (kCellMargin + 1) * 8, 0);
  for (int y = y0; y < cam_y + height + (kCellMargin + 1) * 8; y = (y | 511) + 1)
    for (int x = x0; x < cam_x - ext + width + (kCellMargin + 1) * 8; x = (x | 511) + 1)
      CellEntry(x, y);
  HdPar_ForMax(CellRows, &j, g_ncy, g_ncx * g_ncy / kPixelsPerThread);
  bool any = false;
  for (int p = 0; p < kHdParMaxParts; p++)
    any |= j.any[p];
  if (!DarkWorldShown())
    KeepShoreAnim();
  if (any)
    FindFallParts();
  FindTroughs();
  FindBridges();
  return any;
}

// Bocche che versano acqua dal muro (Palazzo della Palude): nel pavimento (BG2)
// la casella 0x1b2 con la palette 7 e' l'acqua dentro la bocca, sotto la
// 0x1b3 e' il getto che cade nella vasca. Si disegnano come una piccola
// cascata. 1 = dentro la bocca (solo i pixel azzurri), 2 = getto, 0 = altro
static bool IsSpoutTile(uint16 e, int t) {
  return (e >> 10 & 7) == 7 && (e & 0x3ff) == t;
}

// Il punto del mondo e' nella stanza caricata: nello scorrimento fra due
// stanze la mappa delle caselle e' gia' della nuova anche per l'altra
static bool InLoadedRoom(int wx, int wy) {
  return ((wy >> 9 & 15) << 4 | (wx >> 9 & 15)) == (HdFx_LoadedRoom() & 0xff);
}

static int SpoutIn(const uint16 *m, int pos) {
  uint16 e = m[pos];
  if (IsSpoutTile(e, 0x1b2))
    return pos < 64 * 63 && IsSpoutTile(m[pos + 64], 0x1b3) ? 1 : 0;
  // in fondo al getto la fila di schiuma 0x1b5 e' la fine del getto (3),
  // anche con la vasca piena (per il gioco e' acqua: i suoi puntini azzurri
  // diventavano isolette con la schiuma attorno)
  if (IsSpoutTile(e, 0x1b5) && pos >= 64) {
    for (int d = -1; d <= 1; d++) {
      int p = pos + d;
      if ((p >> 6) == (pos >> 6) && IsSpoutTile(m[p - 64], 0x1b3))
        return 3;
    }
    return 0;
  }
  // il getto e' largo 4 caselle, la bocca 2: valgono anche le caselle del
  // getto accanto (fino a 2) a una che sta sotto la bocca
  if (IsSpoutTile(e, 0x1b3) && pos >= 64) {
    for (int d = -2; d <= 2; d++) {
      int p = pos + d;
      if ((p >> 6) != (pos >> 6) || !IsSpoutTile(m[p], 0x1b3))
        continue;
      if (IsSpoutTile(m[p - 64], 0x1b2) || (d == 0 && IsSpoutTile(m[p - 64], 0x1b3)))
        return 2;
    }
  }
  return 0;
}

// Nei passaggi fra due stanze dung_bg1/dung_bg2 sono gia' della stanza
// nuova: per quella che si lascia le caselle si leggono dalle mappe in VRAM,
// cioe' da quello che c'e' sullo schermo (64x64 caselle = 512 pixel del mondo,
// come gli indici di dung_bg2). Rifatte a ogni fotogramma solo nei passaggi
static uint16 g_vmap[2][64 * 64];  // [0] BG1, [1] BG2
static bool g_vmap_ok;

static void CopyVramMaps(void) {
  Ppu *ppu = g_zenv.ppu;
  for (int n = 0; n < 2; n++) {
    const BgLayer *bg = &ppu->bgLayer[n];
    for (int ty = 0; ty < 64; ty++)
      for (int tx = 0; tx < 64; tx++) {
        uint16 adr = HdFx_VramMapAdr(bg, tx, ty);
        g_vmap[n][ty * 64 + tx] = ppu->vram[adr & 0x7fff];
      }
  }
}

// bocche e getti sul pavimento (BG2) o sul piano di sopra (BG1, stanza 0x66);
// nella stanza che si lascia (passaggi) dalle mappe in VRAM: prima la cascata
// tornava quella del gioco appena si caricava la stanza nuova
static int SpoutAt(int wx, int wy) {
  int pos = HdWater_DungPos(wx, wy);
  if (!InLoadedRoom(wx, wy)) {
    if (!g_vmap_ok)
      return 0;
    int v = SpoutIn(g_vmap[1], pos);
    return v ? v : SpoutIn(g_vmap[0], pos);
  }
  int v = SpoutIn(dung_bg2, pos);
  return v ? v : SpoutIn(dung_bg1, pos);
}

static bool MapHasSpouts(const uint16 *m, int n) {
  for (int pos = 64; pos < n; pos++)
    if ((pos & 0xfff) >= 64 && IsSpoutTile(m[pos], 0x1b3) && IsSpoutTile(m[pos - 64], 0x1b2))
      return true;
  return false;
}

static bool RoomHasSpouts(void) {
  g_vmap_ok = false;
  if (HdFx_DungeonPassing()) {
    CopyVramMaps();
    g_vmap_ok = true;
  }
  return MapHasSpouts(dung_bg2, 0x2000) ||
         (g_vmap_ok && (MapHasSpouts(g_vmap[1], 64 * 64) || MapHasSpouts(g_vmap[0], 64 * 64)));
}

// Nei labirinti: acqua bassa (0x09) o alta (0x08) nel punto del mondo, dal
// piano di sotto o da quello di sopra (come HdFx_MarkWater)
static int DungeonDepthAt(int wx, int wy) {
  int i = HdWater_DungPos(wx, wy);
  if (HdWater_IsTubCell(i))
    return 1;  // vasca: acqua alta
  uint8 a = HdWater_DungAttr(i, wx, wy), b = HdWater_IsFlood(i) ? 0x08 : HdWater_DungAttr(i + 0x1000, wx, wy);
  return a == 0x09 || b == 0x09 ? 2 : a == 0x08 || b == 0x08 ? 1 : 0;
}

static inline int CellAt(int x, int y, int cam_x, int cam_y, int ext) {
  int cy, cx = CellXY(x, y, cam_x, cam_y, ext, &cy);
  return cx >= 0 && cy >= 0 && cx < g_ncx && cy < g_ncy ? g_cells[cy][cx] : kCellUnknown;
}

// Riga del mondo dove comincia la cima della cascata sopra il pixel, -1 se il
// pixel non e' nella cima: la fascia chiara si misura da li', uguale per
// tutte le colonne (anche quelle dei bordi diagonali, che cominciano piu' giu')
static int LipTop(int x, int y, int cam_x, int cam_y, int ext) {
  int y0 = ((cam_y & ~7) >> 3) - kCellMargin;
  int cy, cx = CellXY(x, y, cam_x, cam_y, ext, &cy);
  if (cx < 0 || cy < 0 || cx >= g_ncx || cy >= g_ncy || !g_cell_lip[cy][cx])
    return -1;
  while (cy > 0 && g_cell_lip[cy - 1][cx])
    cy--;
  return (cy + y0) * 8;
}

// ---------------------------------------------------------------------------
// Distanza in pixel (trasformata a due passate, 3 in orizzontale e verticale,
// 4 in diagonale) dai pixel con g_kind fra seed_lo e seed_hi (dalla riva:
// terreno e cascate, cosi' c'e' schiuma anche alla base delle cascate). L'HUD
// e' "trasparente", gli sprite valgono come lo sfondo sotto (ClassifyRows);
// fuori dall'immagine non c'e' riva.
// Kept upside down, as nearness (limit - distance, 0 = at the limit or
// farther): it fits in a byte and stops at 0 by itself, so 16 pixels go
// together and the margin around the picture needs no care

// One row of n pixels: from the row beside it (above going down, below going
// up), then from the pixels on its left (back: on its right)
#if WATER_SSE2
static inline Group FromBeside(const uint8 *row, const uint8 *beside) {
  Group straight = _mm_subs_epu8(GroupLoad(beside), _mm_set1_epi8(3));
  Group across = _mm_subs_epu8(_mm_max_epu8(GroupLoad(beside - 1), GroupLoad(beside + 1)), _mm_set1_epi8(4));
  return _mm_max_epu8(GroupLoad(row), _mm_max_epu8(straight, across));
}

static void SpreadRow(uint8 *row, const uint8 *beside, int n) {
  const Group ramp = _mm_setr_epi8(3, 6, 9, 12, 15, 18, 21, 24, 27, 30, 33, 36, 39, 42, 45, 48);
  int last = 0;
  for (int x = 0; x < n; x += 16) {
    Group t = FromBeside(row + x, beside + x);
    if (!last && GroupBits(_mm_cmpeq_epi8(t, _mm_setzero_si128())) == 0xffff) {
      _mm_storeu_si128((__m128i *)(row + x), t);
      continue;  // nothing near
    }
    t = _mm_max_epu8(t, _mm_subs_epu8(_mm_slli_si128(t, 1), _mm_set1_epi8(3)));
    t = _mm_max_epu8(t, _mm_subs_epu8(_mm_slli_si128(t, 2), _mm_set1_epi8(6)));
    t = _mm_max_epu8(t, _mm_subs_epu8(_mm_slli_si128(t, 4), _mm_set1_epi8(12)));
    t = _mm_max_epu8(t, _mm_subs_epu8(_mm_slli_si128(t, 8), _mm_set1_epi8(24)));
    t = _mm_max_epu8(t, _mm_subs_epu8(_mm_set1_epi8((char)last), ramp));
    _mm_storeu_si128((__m128i *)(row + x), t);
    last = _mm_extract_epi16(t, 7) >> 8;
  }
}

static void SpreadRowBack(uint8 *row, const uint8 *beside, int n) {
  const Group ramp = _mm_setr_epi8(48, 45, 42, 39, 36, 33, 30, 27, 24, 21, 18, 15, 12, 9, 6, 3);
  int last = 0;
  for (int x = n - 16; x >= 0; x -= 16) {
    Group t = FromBeside(row + x, beside + x);
    if (!last && GroupBits(_mm_cmpeq_epi8(t, _mm_setzero_si128())) == 0xffff) {
      _mm_storeu_si128((__m128i *)(row + x), t);
      continue;
    }
    t = _mm_max_epu8(t, _mm_subs_epu8(_mm_srli_si128(t, 1), _mm_set1_epi8(3)));
    t = _mm_max_epu8(t, _mm_subs_epu8(_mm_srli_si128(t, 2), _mm_set1_epi8(6)));
    t = _mm_max_epu8(t, _mm_subs_epu8(_mm_srli_si128(t, 4), _mm_set1_epi8(12)));
    t = _mm_max_epu8(t, _mm_subs_epu8(_mm_srli_si128(t, 8), _mm_set1_epi8(24)));
    t = _mm_max_epu8(t, _mm_subs_epu8(_mm_set1_epi8((char)last), ramp));
    _mm_storeu_si128((__m128i *)(row + x), t);
    last = _mm_cvtsi128_si32(t) & 0xff;
  }
}
#else
// Mostly land (all at the limit) and open water (all 0): only the pixels
// between the two are worked out
static bool SkipGroup(const uint8 *row, const uint8 *beside, int *last) {
  uint64 v = *(const uint64 *)row;
  if (v == EACH_BYTE(g_near_cap)) {
    *last = g_near_cap;
    return true;
  }
  return !v && !*last && !*(const uint64 *)beside && !beside[-1] && !beside[8];
}

static void SpreadRow(uint8 *row, const uint8 *beside, int n) {
  int last = 0;
  for (int x = 0; x < n; x += 8) {
    if (SkipGroup(row + x, beside + x, &last))
      continue;
    int left = beside[x - 1], mid = beside[x];
    for (int i = x; i < x + 8; i++) {
      int v = row[i] + 3, right = beside[i + 1];
      if (last > v) v = last;
      if (mid > v) v = mid;
      if (left - 1 > v) v = left - 1;
      if (right - 1 > v) v = right - 1;
      left = mid, mid = right;
      row[i] = (uint8)(last = v - 3);
    }
  }
}

static void SpreadRowBack(uint8 *row, const uint8 *beside, int n) {
  int last = 0;
  for (int x = n - 8; x >= 0; x -= 8) {
    if (SkipGroup(row + x, beside + x, &last))
      continue;
    int right = beside[x + 8], mid = beside[x + 7];
    for (int i = x + 7; i >= x; i--) {
      int v = row[i] + 3, left = beside[i - 1];
      if (last > v) v = last;
      if (mid > v) v = mid;
      if (left - 1 > v) v = left - 1;
      if (right - 1 > v) v = right - 1;
      right = mid, mid = left;
      row[i] = (uint8)(last = v - 3);
    }
  }
}
#endif

// Distanza dai pixel con g_kind seed_lo o seed_hi, fino a cap_px pixel
// (oltre vale cap_px): ogni uso chiede solo quanto gli serve
static void ComputeDistance(int w, int h, int seed_lo, int seed_hi, int cap_px) {
  int n = g_stride - kPixAlign;
  g_near_cap = cap_px * kDistUnit;
  for (int y = 0; y < h; y++) {
    const uint8 *k = g_kind + y * g_stride;
    uint8 *d = g_near + y * g_stride;
#if WATER_SSE2
    for (int x = 0; x < n; x += 16)
      GroupStore(d + x, GroupAnd(GroupOr(GroupIs(k + x, seed_lo), GroupIs(k + x, seed_hi)), GroupOf(g_near_cap)));
#else
    for (int x = 0; x < n; x += 8) {
      uint64 m = GroupIs(k + x, seed_lo) | GroupIs(k + x, seed_hi);
      *(uint64 *)(d + x) = (m >> 7) * g_near_cap;
    }
#endif
  }
  for (int y = 0; y < h; y++)
    SpreadRow(g_near + y * g_stride, g_near + (y - 1) * g_stride, n);
  for (int y = h - 1; y >= 0; y--)
    SpreadRowBack(g_near + y * g_stride, g_near + (y + 1) * g_stride, n);
}

// The squares of kWetSide pixels with water (or a waterfall) in them or in one
// of the 8 around, the only ones the steps of the shore look at: they move the
// shore by less than that
enum { kWetSide = 64 };
static uint8 *g_wet;
static int g_wet_cap, g_wet_nx, g_wet_ny;

static bool SquareHasWater(int x0, int y0, int x1, int y1) {
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x += kGroup) {
      const uint8 *k = g_kind + y * g_stride + x;
      if (GroupBits(GroupOr(GroupIs(k, 1), GroupIs(k, 2))))
        return true;
    }
  return false;
}

static bool FindWetSquares(int w, int h) {
  int nx = (w + kWetSide - 1) / kWetSide, ny = (h + kWetSide - 1) / kWetSide, n = nx * ny;
  if (n * 2 > g_wet_cap) {
    uint8 *p = realloc(g_wet, n * 2);
    if (!p)
      return false;
    g_wet = p, g_wet_cap = n * 2;
  }
  g_wet_nx = nx, g_wet_ny = ny;
  memset(g_wet, 0, n);
  for (int y = 0; y < ny; y++)
    for (int x = 0; x < nx; x++) {
      int x0 = x * kWetSide, y0 = y * kWetSide;
      if (!SquareHasWater(x0, y0, IntMin(x0 + kWetSide, w), IntMin(y0 + kWetSide, h)))
        continue;
      for (int yy = IntMax(y - 1, 0); yy <= IntMin(y + 1, ny - 1); yy++)
        for (int xx = IntMax(x - 1, 0); xx <= IntMin(x + 1, nx - 1); xx++)
          g_wet[yy * nx + xx] = true;
    }
  return true;
}

// The next run of wet pixels of row y from *x1 on: *x0 to *x1
static inline bool NextWet(int y, int w, int *x0, int *x1) {
  const uint8 *wet = g_wet + y / kWetSide * g_wet_nx;
  int b = (*x1 + kWetSide - 1) / kWetSide;
  while (b < g_wet_nx && !wet[b])
    b++;
  *x0 = b * kWetSide;
  while (b < g_wet_nx && wet[b])
    b++;
  *x1 = IntMin(b * kWetSide, w);
  return *x0 < *x1;
}

// Colori dell'acqua di questa scena: i piu' frequenti fra i pixel marcati
// (prima delle luci, quindi i colori della palette). Servono a trovare la riva
// vera: le caselle di riva per il gioco non sono acqua, ma contengono pezzi
// d'acqua (senza, la schiuma farebbe gli scalini delle caselle 8x8), e quelle
// d'acqua contengono le linee scure della riva.
enum { kMaxColors = 64, kMaxWaterColors = 8 };
static uint32 g_water_colors[kMaxWaterColors];
static int g_num_water_colors, g_water_min_luma;
static uint32 g_first_color;  // the first of the last draw

// Stessa tinta: il verde e il blu rispetto al rosso vanno nello stesso verso
// (o sono quasi uguali al rosso)
static bool SameTint(uint32 a, uint32 b) {
  int ar = a >> 16 & 0xff, ag = a >> 8 & 0xff, ab = a & 0xff;
  int br = b >> 16 & 0xff, bg = b >> 8 & 0xff, bb = b & 0xff;
  bool g_ok = abs(ag - ar) <= 12 || abs(bg - br) <= 12 || (ag - ar) * (bg - br) > 0;
  bool b_ok = abs(ab - ar) <= 12 || abs(bb - br) <= 12 || (ab - ar) * (bb - br) > 0;
  return g_ok && b_ok;
}

// Nei labirinti l'acqua e' sempre azzurra o verde: le caselle che il gioco
// segna come acqua ma che sullo schermo sono asciutte (la cima della scala che
// scende nell'acqua del Palazzo della Palude, stanza 0x28) non danno i colori
// dell'acqua. Col loro grigio viola l'acqua si allargava sui muri vicini
// (ShorePixels arriva a 48 pixel) con un alone di schiuma bianca
static bool IsWaterTint(uint32 c);

// How many pixels of each colour, in the order they are met; past kMaxColors
// only the first ones count
typedef struct ColorCount {
  uint32 col[kMaxColors];
  int cnt[kMaxColors], inner[kMaxColors], nc;
} ColorCount;

static inline uint32 ColorHash(uint32 c) {
  return c * 2654435761u >> 23;  // 0-511
}

static void CountColors(ColorCount *cc, int w, int h, bool tint_only) {
  uint8 slot[512];  // colour of each hash, + 1: a guess, checked
  memset(slot, 0, sizeof(slot));
  cc->nc = 0;
  int inner_max = g_near_cap - 4 * kDistUnit;
  for (int y = 0; y < h; y++)
    for (int x0, x1 = 0; NextWet(y, w, &x0, &x1);)
      for (int x = x0; x < x1; x += kGroup) {
        int i = y * g_stride + x;
        // le onde animate non contano: hanno i colori della fase
        unsigned m = GroupBits(GroupAnd(GroupIs(g_kind + i, 1), GroupIs(g_fixed + i, 0)));
        for (; m; m &= m - 1) {
          int p = i + LowestBit(m);
          if (g_spr[p])
            continue;
          uint32 c = g_pre[p] & 0xffffff, hash = ColorHash(c);
          int k = slot[hash] - 1;
          if (k < 0 || cc->col[k] != c) {
            if (tint_only && !IsWaterTint(c))
              continue;
            for (k = 0; k < cc->nc && cc->col[k] != c; k++) {}
            if (k == kMaxColors)
              continue;
            if (k == cc->nc)
              cc->col[k] = c, cc->cnt[k] = 0, cc->inner[k] = 0, cc->nc++;
            slot[hash] = (uint8)(k + 1);
          }
          cc->cnt[k]++;
          cc->inner[k] += g_near[p] <= inner_max;
        }
      }
}

static void FindWaterColors(int w, int h, int n_water, bool tint_only, bool prefer_tint) {
  static ColorCount cc;
  CountColors(&cc, w, h, tint_only);
  uint32 *col = cc.col;
  int *cnt = cc.cnt, *inner = cc.inner, nc = cc.nc;
  // il bordo scuro delle vasche e le linee della riva stanno solo vicino alla
  // riva: non sono colori dell'acqua anche se sono frequenti
  for (int j = 0; j < nc; j++)
    if (inner[j] * 10 < cnt[j] * 3)
      cnt[j] = 0;
  // Dark World: with only a strip of water next to a cliff on screen, the
  // cliff's dark base (211000) outnumbers the green water (005229) and became
  // the first colour; the tint rule below then threw the green away and the
  // water was painted almost black. The first colour must look like water
  // when one of the frequent colours does
  bool want_tint = false;
  if (prefer_tint)
    for (int j = 0; j < nc; j++)
      if (cnt[j] > 0 && cnt[j] * 50 >= n_water && IsWaterTint(col[j]))
        want_tint = true;
  g_num_water_colors = 0;
  g_water_min_luma = 1 << 30;
  int found[kMaxWaterColors];
  for (int k = 0; k < kMaxWaterColors; k++) {
    int best = -1;
    for (int j = 0; j < nc; j++)
      if (cnt[j] > 0 && (best < 0 || cnt[j] > cnt[best]) &&
          !(want_tint && !g_num_water_colors && !IsWaterTint(col[j])))
        best = j;
    // solo i colori che fanno almeno il 2% dell'acqua
    if (best < 0 || cnt[best] * 50 < n_water)
      break;
    // tinta opposta a quella del colore principale (piu' rosso che verde e blu
    // mentre l'acqua e' verde o blu): e' la base scura delle scogliere del
    // Mondo Oscuro, larga e frequente, non acqua
    if (g_num_water_colors && !SameTint(col[best], g_water_colors[0])) {
      cnt[best] = 0;
      k--;
      continue;
    }
    found[g_num_water_colors] = cnt[best];
    g_water_colors[g_num_water_colors++] = col[best];
    if (HdFx_Luma(col[best]) < g_water_min_luma)
      g_water_min_luma = HdFx_Luma(col[best]);
    cnt[best] = 0;
  }
  // Il primo colore e' quello delle onde animate della riva (BlurRows). Con due
  // colori quasi alla pari (acqua alta e bassa, Laghetto della Montagna) il piu'
  // frequente cambiava a ogni fase delle onde (9 fotogrammi) e la fascia lungo
  // la riva si schiariva e si scuriva: resta quello di prima finche' e' ancora
  // un colore dell'acqua con almeno il 60% dei pixel del primo
  for (int j = 1; j < g_num_water_colors; j++) {
    if (g_water_colors[j] == g_first_color && found[j] * 10 >= found[0] * 6) {
      uint32 c = g_water_colors[0];
      g_water_colors[0] = g_water_colors[j], g_water_colors[j] = c;
      break;
    }
  }
  if (g_num_water_colors)
    g_first_color = g_water_colors[0];
}

// Screen brightness (INIDISP fades): the water is drawn at full brightness
// like everything else and the whole picture is dimmed afterwards
// (ZeldaDrawPpuFrame), so colours and thresholds are those at full light.
// SNES BGR555 colour in 0xRRGGBB, as the PPU draws it (ppu.c, brightnessMult)
static inline uint32 SnesColor(uint16 c15) {
  return HdFx_Bgr15ToRgb(c15);
}

// Azzurro o blu: la fascia scura lungo la riva, le sue onde animate (gli
// ovali dello SNES) e la linea chiara della riva. Erba, terra e rocce no
// La notte di pioggia dell'inizio (prima di salvare Zelda) ha i colori piu'
// scuri: la fascia lungo la riva (2d3952) ha il blu solo 37 sopra il rosso e
// diventava terra, con la schiuma bianca a scalini attorno (g_night)
static bool g_night;

static inline bool IsBluish(uint32 c) {
  int cr = c >> 16 & 0xff, cg = c >> 8 & 0xff, cb = c & 0xff;
  return cb >= cr + (g_night ? 30 : 40) && cb >= cg + 16 && cb > cr;
}

// Pixel di cascata nei bordi diagonali accanto alla cascata: azzurro, e nel
// Mondo Oscuro (cascate verdi) anche verde chiaro; il resto e' roccia
static inline bool IsFallEdgeColor(uint32 c) {
  if (IsBluish(c))
    return true;
  int cr = c >> 16 & 0xff, cg = c >> 8 & 0xff, cb = c & 0xff;
  return DarkWorldShown() && cg >= cr + 40 && cg >= cb;
}

// Azzurro, blu o verde: i colori dell'acqua nei labirinti (FindWaterColors)
static bool IsWaterTint(uint32 c) {
  int cr = c >> 16 & 0xff, cg = c >> 8 & 0xff, cb = c & 0xff;
  return IsBluish(c) || (cg >= cr + 40 && cg + 16 >= cb);
}

// Colore simile a uno dei colori dell'acqua (somma delle differenze <= tol) e
// della stessa tinta (il blu rispetto al rosso va nello stesso verso): il
// pavimento scuro accanto a un'acqua scura non e' acqua
static inline bool IsNearWaterColor(uint32 c, int tol) {
  int cr = c >> 16 & 0xff, cg = c >> 8 & 0xff, cb = c & 0xff;
  for (int j = 0; j < g_num_water_colors; j++) {
    uint32 w = g_water_colors[j];
    int wr = w >> 16 & 0xff, wg = w >> 8 & 0xff, wb = w & 0xff;
    int d = abs(cr - wr) + abs(cg - wg) + abs(cb - wb);
    if (d <= tol && (d == 0 || (cb - cr) * (wb - wr) > 0))
      return true;
  }
  return false;
}


// Colore sottratto dalle luci in questo frame (g_hd_light_sub): la luce e'
// pixel * fattore - g_light_sub. Il rapporto si calcola senza la sottrazione,
// che si rifa' sul colore dell'acqua (LitColor). Col solo rapporto il fattore
// cambiava col disegno dell'acqua originale (squame visibili nell'acqua HD
// delle stanze buie con 1-2 torce accese)
static float g_light_sub;

// Rapporto fra il pixel illuminato e lo stesso prima delle luci, per canale
static inline void LightRatio(uint32 lit, uint32 pre, float *k) {
  for (int c = 0; c < 3; c++) {
    float a = (float)(lit >> (16 - 8 * c) & 0xff) + g_light_sub, b = (float)(pre >> (16 - 8 * c) & 0xff);
    float v = (a + 6) / (b + 6);
    // vicino al nero il +6 lasciava 1/8 della luce: nelle stanze da Lanterna
    // schiuma e rive si vedevano grigie nel buio (alone bianco). Solo dove la
    // luce ha scurito il pixel: un canale gia' a zero nell'originale (il
    // contorno 000052 dell'erba nel Dominio di Zora) resta com'era
    if (a < 6 && a < b)
      v *= a * (1.0f / 6);
    k[c] = v > 4 ? 4 : v;
  }
}

static inline uint32 PackColor(float r, float g, float b, uint32 layer) {
  int ir = HdFx_ClampByte((int)(r + 0.5f)), ig = HdFx_ClampByte((int)(g + 0.5f)), ib = HdFx_ClampByte((int)(b + 0.5f));
  return layer << 24 | ir << 16 | ig << 8 | ib;
}

// Colore dell'acqua illuminato: k da LightRatio, poi la sottrazione delle luci
static inline uint32 LitColor(float r, float g, float b, const float *k) {
  return PackColor(r * k[0] - g_light_sub, g * k[1] - g_light_sub, b * k[2] - g_light_sub, kLayerWater);
}

// ---------------------------------------------------------------------------
// Nebbia alla base delle cascate (in coordinate del mondo)

typedef struct Mist {
  float x, y, vx, vy, r0, r1;
  uint16 age, life;
} Mist;

static Mist g_mist[kMaxMist];
static int g_num_mist;

enum { kMaxBases = 128 };
static int g_base_x[kMaxBases], g_base_y[kMaxBases], g_num_bases;

static bool g_small_mist;  // getti delle bocche nei labirinti: sbuffi piccoli e radi

static void UpdateMistStep(void);

// one step per game frame run since the last draw (HdFx_GameSteps: turbo)
static void UpdateMist(int steps) {
  for (int s = 0; s < steps; s++)
    UpdateMistStep();
}

static void UpdateMistStep(void) {
  float scale = g_small_mist ? 0.45f : 1.0f;
  int n = 0;
  for (int i = 0; i < g_num_mist; i++) {
    Mist *m = &g_mist[i];
    if (++m->age >= m->life)
      continue;
    m->x += m->vx, m->y += m->vy;
    m->vx += (Rand01() - 0.5f) * 0.02f;
    g_mist[n++] = *m;
  }
  g_num_mist = n;
  // in media uno sbuffo ogni 2 frame ogni 16 pixel di base
  int spawn = (int)(g_num_bases * 0.125f * scale + Rand01());
  for (int s = 0; s < spawn && g_num_mist < kMaxMist; s++) {
    int b = (int)(Rand01() * g_num_bases);
    if (b >= g_num_bases)
      continue;
    Mist *m = &g_mist[g_num_mist++];
    m->x = g_base_x[b] + (Rand01() - 0.5f) * 8;
    m->y = g_base_y[b] - 2 + (Rand01() - 0.5f) * 6;
    m->vx = (Rand01() - 0.5f) * 0.35f;
    m->vy = -0.05f - Rand01() * 0.25f + (Rand01() < 0.35f ? 0.3f : 0);  // un po' sale, un po' scivola sull'acqua
    m->r0 = (4 + Rand01() * 4) * scale;
    m->r1 = (12 + Rand01() * 12) * scale;
    m->age = 0;
    m->life = 60 + (uint16)(Rand01() * 70);
  }
}

// A row of a puff of mist, n pixels, dx from its centre and dy2 = dy * dy. It
// goes to own * (the pixel's colour) + (r, g, b), 0-255
typedef struct MistColor {
  float own, r, g, b;
} MistColor;

static void MistRow(int *__restrict row, int n, float dx0, float dy2, float inv, float alpha, MistColor to) {
  float own = to.own, tr = to.r, tg = to.g, tb = to.b;
  for (int x = 0; x < n; x++) {
    int c = row[x];
    float dx = dx0 + (float)x, q = FloatMax(1 - (dx * dx + dy2) * inv, 0);
    float a = (c & 0x7f000000) == kLayerHud << 24 ? 0 : alpha * q * q;
    float r = (float)(c >> 16 & 0xff), g = (float)(c >> 8 & 0xff), b = (float)(c & 0xff);
    row[x] = (c & ~0xffffff) | (int)(r + (r * own + tr - r) * a + 0.5f) << 16 |
             (int)(g + (g * own + tg - g) * a + 0.5f) << 8 | (int)(b + (b * own + tb - b) * a + 0.5f);
  }
}

// dark: Mondo Oscuro all'aperto, nebbia nera come la schiuma della riva
static void DrawMist(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y, int ext, bool dark) {
  static const MistColor kLight = { 0, 240, 246, 255 }, kDark = { 0.12f, 6, 2, 0 };
  for (int i = 0; i < g_num_mist; i++) {
    Mist *m = &g_mist[i];
    float k = (float)m->age / m->life;
    float rad = m->r0 + (m->r1 - m->r0) * sqrtf(k);
    // compare in fretta, svanisce piano
    float alpha = (k < 0.15f ? k / 0.15f : 1 - (k - 0.15f) / 0.85f) * 0.16f;
    float cx = m->x - cam_x + ext, cy = m->y - cam_y;
    int y0 = IntMax((int)(cy - rad), 0), y1 = IntMin((int)(cy + rad) + 1, height);
    // nelle fasce nere puo' andare: le ripulisce ClearHiddenBands (zelda_rtl.c)
    float inv = 1.0f / (rad * rad);
    for (int y = y0; y < y1; y++) {
      int *row = (int *)(pixels + y * pitch);
      float dy = y - cy, dy2 = dy * dy, half2 = rad * rad - dy2;
      if (half2 <= 0)
        continue;
      float half = sqrtf(half2);
      int x0 = IntMax((int)(cx - half) - 1, 0), x1 = IntMin((int)(cx + half) + 2, width);
      if (x0 < x1)
        MistRow(row + x0, x1 - x0, x0 - cx, dy2, inv, alpha, dark ? kDark : kLight);
    }
  }
}

// ---------------------------------------------------------------------------

// Parte dell'immagine disegnata dal gioco: senza il mondo continuo, nelle aree
// speciali (Dominio di Zora, sotto il ponte...) e al bordo dell'area le fasce
// laterali e la riga in fondo restano nere. Li' l'acqua non c'e'
static int g_vis_x0, g_vis_x1, g_vis_y1;

// Che cosa e' ogni pixel (g_kind)
typedef struct ClassJob {
  const uint8 *pixels;
  int pitch, w, cam_x, cam_y, ext;
  bool outdoors, falls, outside_area;
  int left_area;  // area being scrolled away from (still on the screen), or -1
  bool stream;  // getto che scende nella vasca vuota (leva del Palazzo della Palude)
  bool hud_holes;  // ending: the place names are holes like the sprites
  int n_water[kHdParMaxParts], n_fall[kHdParMaxParts];
  float fall_sum[kHdParMaxParts][3];
} ClassJob;

// Dentro la bocca: getto dal primo pixel azzurro della colonna in giu' (il
// labbro scuro della bocca sopra l'acqua faceva una riga a trattini)
static bool SpoutWaterBelow(int x, int y, int cam_y) {
  for (int yy = y, n = (y + cam_y) & 7; yy >= 0 && n >= 0; yy--, n--)
    if (IsBluish(g_pre[yy * g_stride + x]))
      return true;
  return false;
}

static bool DungeonWaterUnderSprite(int x, int y, int ext);

// Adds the color c of a waterfall pixel to the sums s (average waterfall color)
static inline void AddFallColor(float *s, uint32 c) {
  s[0] += c >> 16 & 0xff, s[1] += c >> 8 & 0xff, s[2] += c & 0xff;
}

// The cells with nothing special (most of the picture): what a pixel is and
// its depth by its layer alone, the same rules as in ClassifyRows below.
// g_plain_kind[1]: outside the area without the continuous world, no shore
enum { kLutLayers = 16 };
static uint8 g_plain_kind[2][kCellWarp + 1][kLutLayers], g_plain_depth[kCellWarp + 1][kLutLayers];

static bool IsPlainCell(int cell) {
  return cell == kCellOther || cell == kCellWater || cell == kCellShallow || cell == kCellSky || cell == kCellUnknown;
}

static void MakePlainTables(void) {
  for (int cell = 0; cell <= kCellWarp; cell++)
    for (int l = 0; l < kLutLayers; l++) {
      bool water = IsWaterCell(cell), ground = l <= 1 || l == 5 || l == kLayerWater;
      g_plain_depth[cell][l] = !water || !ground ? 0 : cell == kCellShallow ? 2 : 1;
      bool is_water = l == kLayerWater && (water || cell == kCellUnknown);
      bool land = l == kLayerWater ? cell != kCellSky : ground || l == kPpuLayerObjAsBg;
      g_plain_kind[0][cell][l] = is_water ? 1 : land ? 3 : 0;
      g_plain_kind[1][cell][l] = is_water;
    }
}

// The pixels that change in row wy of the animated cell a (g_cell_anim), bit
// 7 = the left one on the screen
static inline uint8 CellWaves(int a, int wy) {
  return g_anim_var[a >> 8 & 1][a & 0x1f][a & 0x200 ? 7 - (wy & 7) : wy & 7];
}

static void ClassifyRows(void *ctx, int part, int y0, int y1) {
  ClassJob *j = (ClassJob *)ctx;
  int w = j->w, cam_x = j->cam_x, cam_y = j->cam_y, ext = j->ext;
  bool outdoors = j->outdoors;
  int n_water = 0, n_fall = 0;
  float fall_sum[3] = { 0 };
  bool quick = outdoors && !j->stream && !j->hud_holes && g_vis_x0 <= 0 && g_vis_x1 >= w;
  for (int y = y0; y < y1; y++) {
    quick = quick && y < g_vis_y1;
    const uint32 *row = (const uint32 *)(j->pixels + y * j->pitch);
    int row_at = y * g_stride;
    uint8 *k = g_kind + row_at, *dp = g_depth + row_at, *fixed = g_fixed + row_at, *spr = g_spr + row_at;
    uint32 *pre = g_pre + row_at;
    memset(fixed, 0, w), memset(spr, 0, w);
    int cell_end = 0;  // the 8x8 cell of x, up to cell_end
    const uint8 *kind_of = NULL, *depth_of = NULL;  // its tables, if plain
    unsigned waves = 0;  // its pixels that change, bit 0 = the last one
    for (int x = 0; x < w; x++) {
      // most pixels: outdoors, scenery, in a cell with nothing special (the
      // same as below in fewer steps)
      if (quick) {
        if (x >= cell_end) {
          int cy, cx = CellXY(x, y, cam_x, cam_y, ext, &cy);
          bool in = cx >= 0 && cy >= 0 && cx < g_ncx && cy < g_ncy;
          int cell = in ? g_cells[cy][cx] : kCellUnknown, anim = in ? g_cell_anim[cy][cx] : -1;
          cell_end = x + 8 - ((x - ext + cam_x) & 7);
          // (the sky has no waves, whatever its tile)
          waves = anim >= 0 && cell != kCellSky ? CellWaves(anim, y + cam_y) : 0;
          // (the edges of the areas are edges of cells too)
          int wx = x - ext + cam_x, wy = y + cam_y;
          bool off = j->outside_area && !HdWorld_InsideCurrentArea(wx, wy) &&
                     !(j->left_area >= 0 && HdWorld_InsideArea(j->left_area, wx, wy));
          kind_of = IsPlainCell(cell) ? g_plain_kind[off][cell] : NULL, depth_of = g_plain_depth[cell];
          // mostly it is all of one layer
          uint32 l = row[x] >> 24, diff = 0;
          if (kind_of && !waves && l != 4 && l != 6 && cell_end == x + 8 && cell_end <= w) {
            for (int i = 1; i < 8; i++)
              diff |= row[x + i] ^ row[x];
            if (!(diff >> 24)) {
              l = l < kLutLayers ? l : kLutLayers - 1;
              memset(k + x, kind_of[l], 8), memset(dp + x, depth_of[l], 8);
              n_water += kind_of[l] == 1 ? 8 : 0;
              x += 7;
              continue;
            }
          }
        }
        if (kind_of) {
          for (int end = IntMin(cell_end, w); x < end; x++) {
            uint32 l = row[x] >> 24;
            if (l == 4 || l == 6)
              break;
            l = l < kLutLayers ? l : kLutLayers - 1;
            int v = kind_of[l];
            // onda animata della riva: acqua in ogni fase
            if (waves >> (cell_end - 1 - x) & 1 && (l <= 1 || l == 5 || l == kLayerWater))
              v = 1, fixed[x] = 1;
            k[x] = v, dp[x] = depth_of[l], n_water += v == 1;
          }
          if (x >= IntMin(cell_end, w)) {
            x--;
            continue;
          }
        }
      }
      uint32 l = row[x] >> 24;
      // l'acqua ignora gli sprite: per lei un pixel di uno sprite e' lo sfondo
      // che c'e' sotto (acqua o terreno, dalla casella; il colore e' gia' quello
      // dello sfondo in g_pre, SpritesShowBackground). Restano sprite (l) solo
      // per i getti e le cascate, che passano dietro senza interrompersi
      uint32 sl = l;
      bool hole = l == 4 || l == 6 || (l == kLayerHud && j->hud_holes);
      if (hole) {
        bool under = outdoors ? IsWaterCell(CellAt(x, y, cam_x, cam_y, ext)) : DungeonWaterUnderSprite(x, y, ext);
        l = under ? kLayerWater : 1;
        // a letter of the ending: from here on it is the background under it
        // (its colour is already there, SpritesShowBackground)
        if (sl == kLayerHud)
          pre[x] = (pre[x] & 0xffffff) | l << 24;
      }
      int cell = outdoors && (l <= 1 || l == 5 || l == kLayerWater) ? CellAt(x, y, cam_x, cam_y, ext) : kCellUnknown;
      dp[x] = cell == kCellShallow ? 2 : cell == kCellWater ? 1 : 0;
      if (!outdoors && l == kLayerWater)
        dp[x] = DungeonDepthAt(x - ext + cam_x, y + cam_y);
      spr[x] = hole && x >= g_vis_x0 && x < g_vis_x1 && y < g_vis_y1 ? (sl == kLayerHud ? 2 : 1) : 0;
      int spout =!outdoors && j->falls ? SpoutAt(x - ext + cam_x, y + cam_y) : 0;
      if (x < g_vis_x0 || x >= g_vis_x1 || y >= g_vis_y1) {
        k[x] = 0;  // fasce nere: non e' una riva
      } else if (cell == kCellWarp) {
        k[x] = 0;  // portale fra i mondi: ne' acqua ne' riva (e' azzurro)
      } else if (spout && (sl == kLayerHud || sl == 4 || sl == 6)) {
        k[x] = 6;  // sprite sopra il getto: non lo interrompono
      } else if ((spout && (l <= 1 || l == 5 || (spout == 3 && l == kLayerWater)) && (spout >= 2 || SpoutWaterBelow(x, y, cam_y))) || (j->stream && l == kLayerWater)) {
        AddFallColor(fall_sum, pre[x]);  // getto della bocca: piccola cascata
        n_fall++;
        k[x] = 2;
      } else if (outdoors && (l <= 1 || l == 5 || l == kLayerWater) && cell != kCellSky &&
                 AnimWaterPixel(x, y, cam_x, cam_y, ext)) {
        k[x] = 1, n_water++;  // onda animata della riva: acqua in ogni fase
        fixed[x] = 1;
      } else if (j->falls && (cell == kCellFall || cell == kCellFallEdge) && (sl == kLayerHud || sl == 4 || sl == 6)) {
        k[x] = 6;  // cuori, Link, nemici sopra la cascata: non la interrompono
      } else if (j->falls && (cell == kCellFall || (cell == kCellFallEdge && IsFallEdgeColor(pre[x]))) && l != 0) {
        AddFallColor(fall_sum, pre[x]);
        n_fall++;
        k[x] = 2;
      } else if (l == kLayerWater && (cell == kCellWater || cell == kCellShallow || cell == kCellUnknown)) {
        k[x] = 1, n_water++;
      } else if (cell == kCellTrough && IsBluish(pre[x])) {
        k[x] = 1, n_water++;  // acqua delle vasche
      } else if (cell == kCellBridge || (!outdoors && l <= 1 && FloodBridgeAt(x - ext + cam_x, y + cam_y))) {
        k[x] = 0;  // ponte: l'acqua passa sotto, non e' una riva
      } else if (j->outside_area && !HdWorld_InsideCurrentArea(x - ext + cam_x, y + cam_y) &&
                 !(j->left_area >= 0 && HdWorld_InsideArea(j->left_area, x - ext + cam_x, y + cam_y))) {
        k[x] = 0;  // fuori dall'area senza mondo continuo: nero, non e' una riva
      } else {
        // anche i pixel d'acqua delle caselle di riva (le onde animate dello
        // SNES sul bordo, casella 0x1c0): sono riva, e quelli azzurri vicino
        // all'acqua diventano acqua qui sotto. Lasciati come erano, quando la
        // telecamera li scopriva lampeggiavano i cerchietti originali.
        // A sliding block (kPpuLayerObjAsBg) is land like the block standing
        // still: it keeps its white edge of foam while it moves
        k[x] = (l <= 1 || l == 5 || l == kPpuLayerObjAsBg || (outdoors && l == kLayerWater && cell != kCellSky)) ? 3 : 0;
      }
    }
    // Mondo Oscuro: nei bordi diagonali della cascata verde fra i trattini
    // verdi ci sono pixel neri; fra due pixel di cascata della stessa riga
    // (nelle caselle della cascata e del suo bordo) e' tutto cascata, se no
    // i lati restavano a strisce. La roccia fuori dal primo pixel verde resta
    if (j->falls && outdoors && DarkWorldShown()) {
      int last = -1;
      for (int x = 0; x < w; x++) {
        if (k[x] != 2)
          continue;
        if (last >= 0 && x - last > 1 && x - last <= 16) {
          bool ok = true;
          for (int i = last + 1; i < x && ok; i++) {
            int c = CellAt(i, y, cam_x, cam_y, ext);
            uint32 l = row[i] >> 24;
            ok = (c == kCellFall || c == kCellFallEdge) && (l <= 1 || l == 5 || l == kLayerWater);
          }
          for (int i = last + 1; i < x && ok; i++) {
            if (k[i] == 1)
              n_water--;
            AddFallColor(fall_sum, pre[i]);
            n_fall++;
            k[i] = 2, fixed[i] = 0;
          }
        }
        last = x;
      }
    }
  }
  j->n_water[part] += n_water, j->n_fall[part] += n_fall;
  for (int c = 0; c < 3; c++)
    j->fall_sum[part][c] += fall_sum[c];
}

// Small islands in the water (poles, rocks, plants; FindSmallIslands): their
// cells, and those cells grown by one (the ring around them)
static uint8 g_cell_own[kMaxCellsY][kMaxCellsX], g_cell_near1[kMaxCellsY][kMaxCellsX];
static bool g_islands_valid;

// Mondo Oscuro: la riva e' la base nera della scogliera con le linee verdi
// animate dello SNES. Nel Mondo Chiaro le onde diventano acqua con la schiuma
// bianca, qui restavano le linee originali: la fascia diventa acqua
// (DarkShoreToWater) e la schiuma e' la stessa, ma nera (PaintWaterRow)
// Tutto per caselle calcolato una volta per frame (maschere separabili) e i
// pixel in parallelo: prima ogni pixel guardava piu' caselle e il Mondo
// Oscuro costava 2 ms in piu' di una scena uguale del Mondo Chiaro
static uint8 g_cell_border[kMaxCellsY][kMaxCellsX];     // riva nella casella o in una delle 4 accanto
static uint32 g_cell_dark[kMaxCellsY][kMaxCellsX];      // colore piu' scuro della casella di riva

static int ShoreCellOf(int x, int y, int cam_x, int cam_y, int ext) {
  int cy, cx = CellXY(x, y, cam_x, cam_y, ext, &cy);
  if (cx < 0 || cy < 0 || cx >= g_ncx || cy >= g_ncy)
    return -1;
  return g_cell_shore[cy][cx];
}

// The cells of a row also where another row has a 1
static void AddCells(uint8 *__restrict dst, const uint8 *__restrict src, int n) {
  for (int k = 0; k < n; k++)
    dst[k] |= src[k];
}

// dst[y][x] = 1 se src (0 o 1) ha un 1 nel quadrato di lato 2r+1 (in due passi)
static void DilateCells(uint8 dst[kMaxCellsY][kMaxCellsX], uint8 src[kMaxCellsY][kMaxCellsX], int r) {
  static uint8 tmp[kMaxCellsY][kMaxCellsX];
  for (int cy = 0; cy < g_ncy; cy++) {
    memcpy(tmp[cy], src[cy], g_ncx);
    for (int d = 1; d <= r; d++) {
      AddCells(tmp[cy], src[cy] + d, g_ncx - d);
      AddCells(tmp[cy] + d, src[cy], g_ncx - d);
    }
  }
  for (int cy = 0; cy < g_ncy; cy++) {
    memcpy(dst[cy], tmp[cy], g_ncx);
    for (int yy = IntMax(cy - r, 0); yy <= IntMin(cy + r, g_ncy - 1); yy++)
      if (yy != cy)
        AddCells(dst[cy], tmp[yy], g_ncx);
  }
}

static void FindSmallIslands(void) {
  // per caselle e non per pixel: le caselle arrivano kCellMargin oltre lo
  // schermo, un palo tagliato dal bordo dello schermo resta un palo (prima,
  // toccando il bordo, sembrava terra grande e perdeva l'anello)
  enum { kSmallCells = 16, kSide = kMaxCellsX + 2 };
  // land still to look at, with a margin of nothing around: 2 = big for sure.
  // Fuori dalla mappa nota o sul bordo della griglia: non si sa, e' terra
  static uint8 land[(kMaxCellsY + 2) * kSide];
  static int32 st[kMaxCellsY * kMaxCellsX];
  for (int cy = 0; cy < g_ncy; cy++) {
    uint8 *l = land + (cy + 1) * kSide + 1;
    for (int cx = 0; cx < g_ncx; cx++)
      l[cx] = IsWaterCell(g_cells[cy][cx]) ? 0 : g_cells[cy][cx] == kCellUnknown ? 2 : 1;
    l[-1] = l[g_ncx] = 0;
    for (int cx = 0; cx < g_ncx; cx += cy == 0 || cy == g_ncy - 1 ? 1 : g_ncx - 1)
      l[cx] = l[cx] ? 2 : 0;
    memset(g_cell_own[cy], 0, g_ncx);
  }
  memset(land + (g_ncy + 1) * kSide, 0, kSide);
  for (int sy = 0; sy < g_ncy; sy++)
    for (int sx = 0; sx < g_ncx; sx++) {
      int p = (sy + 1) * kSide + sx + 1, top = 0;
      if (!land[p])
        continue;
      bool big = land[p] == 2;
      st[top++] = p, land[p] = 0;
      for (int head = 0; head < top; head++) {
        p = st[head];
        int q[4] = { p - 1, p + 1, p - kSide, p + kSide };
        for (int k = 0; k < 4; k++) {
          if (!land[q[k]])
            continue;
          big |= land[q[k]] == 2;
          land[q[k]] = 0, st[top++] = q[k];
        }
      }
      if (big || top > kSmallCells)
        continue;
      for (int j = 0; j < top; j++)
        g_cell_own[st[j] / kSide - 1][st[j] % kSide - 1] = 1;
    }
  // the rocks in the water (cells 0x1e1 above and 0x1cf below, palette 7; in
  // the swamp they look like stumps) are islands even when they touch each
  // other (circle of rocks)
  for (int cy = 0; cy < g_ncy; cy++)
    for (int cx = 0; cx < g_ncx; cx++) {
      if (HdWater_IsRockEntry(g_cell_entry[cy][cx]))
        g_cell_own[cy][cx] = 1;
    }
  DilateCells(g_cell_near1, g_cell_own, 1);
  g_islands_valid = true;
}

// il colore piu' scuro della casella animata (la base nera della scogliera)
static uint32 AnimCellDarkest(int a) {
  int tile = a & 0x1f, pal = (a >> 10) & 7, best = 1 << 30;
  uint32 res = 0;
  uint16 seen = 0;
  for (int ph = 0; ph < 3; ph++)
    for (int py = 0; py < 8; py++) {
      for (int s = 0; s < 8; s++) {
        int v = AnimTilePixel(ph, tile, py, s);
        if (!v || (seen >> v & 1))
          continue;
        seen |= 1 << v;
        uint16 c15 = HdFx_RealBg(main_palette_buffer, pal * 16 + v);
        int sum = (c15 & 31) + (c15 >> 5 & 31) + (c15 >> 10 & 31);
        if (sum < best)
          best = sum, res = SnesColor(c15);
      }
    }
  return res;
}

// Colori delle caselle animate della riva (tutte le fasi): le linee verdi
// e la fascia della riva del Mondo Oscuro. Il verde di altre cose accanto
// all'acqua (la struttura del Palazzo della Palude) non e' riva da coprire
enum { kMaxShoreColors = 64 };
static uint32 g_shore_colors[kMaxShoreColors];
static int g_num_shore_colors;

static void AddAnimCellColors(int a) {
  int tile = a & 0x1f, pal = (a >> 10) & 7;
  uint16 seen = 0;
  for (int ph = 0; ph < 3; ph++)
    for (int py = 0; py < 8; py++)
      for (int s = 0; s < 8; s++) {
        int v = AnimTilePixel(ph, tile, py, s);
        if (!v || (seen >> v & 1))
          continue;
        seen |= 1 << v;
        uint32 c = SnesColor(HdFx_RealBg(main_palette_buffer, pal * 16 + v));
        int j = 0;
        while (j < g_num_shore_colors && g_shore_colors[j] != c)
          j++;
        if (j == g_num_shore_colors && j < kMaxShoreColors)
          g_shore_colors[g_num_shore_colors++] = c;
      }
}

static bool IsShoreAnimColor(uint32 c) {
  int r = c >> 16 & 0xff, g = c >> 8 & 0xff, b = c & 0xff;
  for (int j = 0; j < g_num_shore_colors; j++) {
    uint32 s = g_shore_colors[j];
    if (abs(r - (int)(s >> 16 & 0xff)) <= 6 && abs(g - (int)(s >> 8 & 0xff)) <= 6 && abs(b - (int)(s & 0xff)) <= 6)
      return true;
  }
  return false;
}

// conta come riva solo una casella animata a 2 caselle al massimo da una
// casella animata d'acqua (i fiori lontani no); poi le maschere per casella
// usate da DarkShoreToWater
static void MarkDarkShoreCells(void) {
  static uint8 anim[kMaxCellsY][kMaxCellsX], near_anim[kMaxCellsY][kMaxCellsX];
  for (int cy = 0; cy < g_ncy; cy++)
    for (int cx = 0; cx < g_ncx; cx++)
      anim[cy][cx] = g_cell_anim[cy][cx] >= 0;
  DilateCells(near_anim, anim, 2);
  // A shore strip keeps going along touching shore cells with the same
  // palette, even farther than 2 cells from the water ones: the left edge of
  // the pool above the dam in area 0x77 (attribute 0x02, no water cells
  // beside it) kept its original green lines in its lower part
  for (bool grew = true; grew;) {
    grew = false;
    for (int cy = 0; cy < g_ncy; cy++)
      for (int cx = 0; cx < g_ncx; cx++) {
        int a = g_cell_shore[cy][cx];
        if (a < 0 || near_anim[cy][cx])
          continue;
        static const int8 kDir[4][2] = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
        for (int k = 0; k < 4; k++) {
          int y = cy + kDir[k][1], x = cx + kDir[k][0];
          if (y >= 0 && x >= 0 && y < g_ncy && x < g_ncx && near_anim[y][x] && g_cell_shore[y][x] >= 0 &&
              (g_cell_shore[y][x] & 0x1c00) == (a & 0x1c00)) {
            near_anim[cy][cx] = 1, grew = true;
            break;
          }
        }
      }
  }
  // il colore piu' scuro, una volta per casella animata diversa
  static uint32 cache[256];
  static uint8 known[256];
  memset(known, 0, sizeof(known));
  g_num_shore_colors = 0;
  for (int cy = 0; cy < g_ncy; cy++)
    for (int cx = 0; cx < g_ncx; cx++) {
      if (!near_anim[cy][cx])
        g_cell_shore[cy][cx] = -1;
      int a = g_cell_shore[cy][cx];
      if (a < 0)
        continue;
      int key = (a & 0x1f) | ((a >> 10) & 7) << 5;
      if (!known[key])
        cache[key] = AnimCellDarkest(a), known[key] = 1, AddAnimCellColors(a);
      g_cell_dark[cy][cx] = cache[key];
    }
  // the cells of the shore and the 4 beside each
  for (int cy = 0; cy < g_ncy; cy++)
    for (int cx = 0; cx < g_ncx; cx++)
      anim[cy][cx] = g_cell_shore[cy][cx] >= 0;
  for (int cy = 0; cy < g_ncy; cy++) {
    uint8 *border = g_cell_border[cy];
    memcpy(border, anim[cy], g_ncx);
    AddCells(border, anim[cy] + 1, g_ncx - 1), AddCells(border + 1, anim[cy], g_ncx - 1);
    if (cy > 0)
      AddCells(border, anim[cy - 1], g_ncx);
    if (cy < g_ncy - 1)
      AddCells(border, anim[cy + 1], g_ncx);
  }
}

// ---------------------------------------------------------------------------
// The steps of the shore. Each one acts on few pixels: CollectSpots finds them
// going over the whole picture in groups, the step looks at those only

// What the steps ask about the colour of a pixel, all in one byte: the colours
// on the screen are few, each one is looked at once per frame
enum {
  kLook_Water = 1,      // close to a colour of the water (tolerance 24)
  kLook_WaterFar = 2,   // the same with tolerance 48
  kLook_WaterTol = 4,   // the same with the tolerance of ShorePixels
  kLook_Bluish = 8,
  kLook_ShoreGreen = 16,  // Dark World: greens of the animated shore cells
  kLook_ShoreBlack = 32,  // and the black of their band
  kLook_BrightGreen = 64,
  kLook_Ring = 128,     // (of the place, not of the colour) InIslandRing
};

typedef struct LookJob {
  int tol;
  bool dark_shore, have_band;
  uint32 band;
} LookJob;

// Light green pixel of the shore (DarkShoreToWater)
static inline bool IsBrightGreen(uint32 c) {
  int r = c >> 16 & 0xff, g = c >> 8 & 0xff, b = c & 0xff;
  return g >= r + 60 && g >= b + 16;
}

static uint8 LookOfColor(const LookJob *j, uint32 c) {
  int v = 0;
  if (IsNearWaterColor(c, 24)) v |= kLook_Water;
  if (IsNearWaterColor(c, 48)) v |= kLook_WaterFar;
  if (IsNearWaterColor(c, j->tol)) v |= kLook_WaterTol;
  if (IsBluish(c)) v |= kLook_Bluish;
  if (j->dark_shore) {
    int r = c >> 16 & 0xff, g = c >> 8 & 0xff, b = c & 0xff;
    if (g >= r + 8 && g >= b && IsShoreAnimColor(c)) v |= kLook_ShoreGreen;
    if (j->have_band && abs(r - (int)(j->band >> 16 & 0xff)) <= 6 && abs(g - (int)(j->band >> 8 & 0xff)) <= 6 &&
        abs(b - (int)(j->band & 0xff)) <= 6) v |= kLook_ShoreBlack;
    if (IsBrightGreen(c)) v |= kLook_BrightGreen;
  }
  return (uint8)v;
}

// g_look of the wet squares. The colours do not change any more after the first
// FillSpriteHoles
static void MarkColors(int w, int h, const LookJob *j) {
  static uint32 key[512];
  static uint8 look[512];
  memset(key, 0xff, sizeof(key));  // (no colour has 0xff on top)
  for (int y = 0; y < h; y++)
    for (int x0, x1 = 0; NextWet(y, w, &x0, &x1);) {
      const uint32 *pre = g_pre + y * g_stride;
      uint8 *dst = g_look + y * g_stride;
      uint32 last = 0xffffffff;
      uint8 v = 0;
      for (int x = x0; x < x1; x++) {
        uint32 c = pre[x] & 0xffffff;
        if (c != last) {
          uint32 hash = ColorHash(c);
          if (key[hash] != c)
            key[hash] = c, look[hash] = LookOfColor(j, c);
          last = c, v = look[hash];
        }
        dst[x] = v;
      }
    }
}

// Small islands in the water (poles, rocks, plants; FindSmallIslands): their
// cells, and those cells grown by one (the ring around them)
static void MarkIslandRings(int w, int h, int cam_x, int cam_y, int ext) {
  int left = ((cam_x - ext) & ~7) - (cam_x - ext) - kCellMargin * 8, top = (cam_y & ~7) - cam_y - kCellMargin * 8;
  for (int cy = 0; cy < g_ncy; cy++)
    for (int cx = 0; cx < g_ncx; cx++) {
      if (!g_cell_near1[cy][cx])
        continue;
      int x0 = left + cx * 8, y0 = top + cy * 8;
      for (int y = IntMax(y0, 0); y < IntMin(y0 + 8, h); y++)
        for (int x = IntMax(x0, 0); x < IntMin(x0 + 8, w); x++)
          g_look[y * g_stride + x] |= kLook_Ring;
    }
}

enum {
  kSpot_Wave,       // animated wave outside the rings of the islands
  kSpot_ShoreLine,  // water by the shore with the colour of something else
  kSpot_ByFarColor, // shore beside water with a colour far from the water's
  kSpot_NearWater,  // shore near the water with a colour of the water
  kSpot_Bluish,     // blue shore beside the water
  kSpot_ByWater,    // shore beside the water
  kSpot_ShoreDark,  // shore with the green or the black of the Dark World's
  kSpot_ShoreGreen,
  kSpot_BrightGreen,
  kSpot_Ring,       // shore in the rings of the islands
  kSpot_Sprite,     // water with a sprite over it
};

typedef struct SpotJob {
  int what;
  int nearness;  // least g_near (kSpot_ShoreLine, kSpot_NearWater)
  int look;      // colours to leave out (kSpot_ShoreLine) or to take (kSpot_NearWater)
} SpotJob;

// Water that GrowShore turns into shore: colour far from the water's
static inline Group FarFromWater(int i) {
  Group water = GroupAnd(GroupIs(g_kind + i, 1), GroupIs(g_fixed + i, 0));
  return GroupAndNot(water, GroupHas(g_look + i, kLook_WaterFar | kLook_Bluish | kLook_Ring));
}

static inline Group TouchesWater(int i) {
  const uint8 *k = g_kind + i;
  return GroupOr(GroupOr(GroupIs(k - 1, 1), GroupIs(k + 1, 1)), GroupOr(GroupIs(k - g_stride, 1), GroupIs(k + g_stride, 1)));
}

static inline Group SpotsAt(const SpotJob *j, int i) {
  Group land = GroupIs(g_kind + i, 3), water = GroupIs(g_kind + i, 1);
  const uint8 *look = g_look + i;
  switch (j->what) {
  case kSpot_Wave: return GroupAnd(water, GroupAndNot(GroupHas(g_fixed + i, 1), GroupHas(look, kLook_Ring)));
  case kSpot_ShoreLine:
    return GroupAnd(GroupAnd(water, GroupIs(g_fixed + i, 0)),
                    GroupAndNot(GroupAtLeast(g_near + i, j->nearness), GroupHas(look, j->look)));
  case kSpot_ByFarColor:
    return GroupAnd(land, GroupOr(GroupOr(FarFromWater(i - 1), FarFromWater(i + 1)),
                                  GroupOr(FarFromWater(i - g_stride), FarFromWater(i + g_stride))));
  case kSpot_NearWater: return GroupAnd(land, GroupAnd(GroupAtLeast(g_near + i, j->nearness), GroupHas(look, j->look)));
  case kSpot_Bluish: return GroupAnd(GroupAnd(land, GroupHas(look, kLook_Bluish)), TouchesWater(i));
  case kSpot_ByWater: return GroupAnd(land, TouchesWater(i));
  case kSpot_ShoreDark: return GroupAnd(land, GroupHas(look, kLook_ShoreGreen | kLook_ShoreBlack));
  case kSpot_ShoreGreen: return GroupAnd(land, GroupHas(look, kLook_ShoreGreen));
  case kSpot_BrightGreen: return GroupAnd(land, GroupHas(look, kLook_BrightGreen));
  case kSpot_Ring: return GroupAnd(land, GroupHas(look, kLook_Ring));
  default: return GroupAnd(water, GroupOr(GroupHas(g_spr + i, 3), GroupSpriteLayer(g_pre + i)));
  }
}

// Some land beside some water: false in most groups
static inline bool IsShoreGroup(int i) {
  return GroupBits(GroupAnd(GroupIs(g_kind + i, 3), TouchesWater(i))) != 0;
}

// The pixels asked for, in the order of the picture, in list; how many they are
static int CollectSpotsOf(const SpotJob *j, int w, int h, uint32 *list) {
  int n = 0, what = j->what;
  int kind = what == kSpot_Wave || what == kSpot_ShoreLine || what == kSpot_Sprite ? 1 : 3;
  bool beside_water = what == kSpot_ByFarColor || what == kSpot_Bluish || what == kSpot_ByWater;
  for (int y = 0; y < h; y++)
    for (int x0, x1 = 0; NextWet(y, w, &x0, &x1);)
      for (int x = x0; x < x1; x += kGroup) {
        int i = y * g_stride + x;
        if (beside_water ? !IsShoreGroup(i) : !GroupBits(GroupIs(g_kind + i, kind)))
          continue;
        for (unsigned m = GroupBits(SpotsAt(j, i)); m; m &= m - 1)
          list[n++] = i + LowestBit(m);
      }
  return n;
}

static int CollectSpots(int what, int w, int h, uint32 *list) {
  SpotJob j = { what };
  return CollectSpotsOf(&j, w, h, list);
}

static inline void MakeWater(int i) {
  g_kind[i] = 1, g_depth[i] = 0;
}

static inline bool BesideWater(int i) {
  return g_kind[i - 1] == 1 || g_kind[i + 1] == 1 || g_kind[i - g_stride] == 1 || g_kind[i + g_stride] == 1;
}

// The pixels of the list beside the water become water, all together
static void GrowInto(const uint32 *list, int n, uint32 *grown) {
  int top = 0;
  for (int k = 0; k < n; k++)
    if (g_kind[list[k]] == 3 && BesideWater(list[k]))
      grown[top++] = list[k];
  for (int k = 0; k < top; k++)
    MakeWater(grown[k]);
}

// I pezzetti di riva piccoli (meno di 24 pixel) che toccano l'acqua sono
// acqua: i pixel scuri delle onde animate dello SNES sul bordo della riva
// facevano dei cerchietti di schiuma. Sassi e pali sono molto piu' grandi.
static void FillSmallIslands(int w, int h) {
  enum { kSmallIsland = 24 };
  int n = CollectSpots(kSpot_ByWater, w, h, g_queue);
  uint32 *seen = g_queue + n;  // all the pixels looked at
  int total = 0;
  for (int s = 0; s < n; s++) {
    // si parte solo dalla riva attaccata all'acqua e ci si ferma appena il
    // pezzo e' grande o tocca un pezzo grande gia' visto: sulla terra
    // lontana non si fa niente
    int i = g_queue[s];
    if (g_kind[i] != 3)
      continue;
    uint32 *st = seen + total;
    int top = 0, head = 0;
    bool water = false, big = false;
    st[top++] = i, g_kind[i] = 4;
    while (head < top && !big) {
      int p = st[head++], q[4] = { p - 1, p + 1, p - g_stride, p + g_stride };
      for (int j = 0; j < 4; j++) {
        uint8 k = g_kind[q[j]];
        if (k == 3) {
          g_kind[q[j]] = 4, st[top++] = q[j];
          if (top >= kSmallIsland)
            big = true;
        } else if (k == 1) {
          water = true;
        } else if (k == 5) {
          big = true;
        }
      }
    }
    if (water && !big) {
      for (int j = 0; j < top; j++)
        MakeWater(st[j]);
    } else {
      for (int j = 0; j < top; j++)
        g_kind[st[j]] = 5;
      total += top;
    }
  }
  for (int k = 0; k < total; k++)
    g_kind[seen[k]] = 3;
}

// Pixel che cambia di una casella animata della riva: nel Mondo Chiaro sono
// le onde (azzurre o bianche), nel Mondo Oscuro la linea verde della riva che
// si sposta sulla base nera della scogliera. Se in una fase dell'animazione
// il pixel e' nero (molto piu' scuro dell'acqua, non dei suoi colori e non
// azzurro) e' riva: prima diventava acqua e la riva si staccava dai sassi
// The black pixels of a tile with a palette, a byte per row, bit 7 = the left
static void BlackWavePixels(int tile, int pal, uint8 black[8]) {
  for (int py = 0; py < 8; py++) {
    black[py] = 0;
    for (int s = 0; s < 8; s++)
      for (int ph = 0; ph < 3; ph++) {
        int v = AnimTilePixel(ph, tile, py, s);
        // trasparente: il colore di fondo
        uint32 c = SnesColor(HdFx_RealBg(main_palette_buffer, v ? pal * 16 + v : 0));
        if (HdFx_Luma(c) * 3 < g_water_min_luma * 2 && !IsNearWaterColor(c, 48) && !IsBluish(c))
          black[py] |= 1 << s;
      }
  }
}

static void AnimShorePixels(int w, int h, int cam_x, int cam_y, int ext) {
  if (!g_num_water_colors)
    return;
  // the animated ring around rocks and poles stays water, as in the
  // Light World: the foam starts from the rock (it kept the SNES ring
  // with its green line and the foam started further out)
  static uint8 black[256][8], known[256];
  memset(known, 0, sizeof(known));
  int n = CollectSpots(kSpot_Wave, w, h, g_queue);
  for (int k = 0; k < n; k++) {
    int i = g_queue[k], px, py, a = AnimCellAt(i % g_stride, i / g_stride, cam_x, cam_y, ext, &px, &py);
    if (a < 0)
      continue;
    int tile = a & 0x1f, pal = a >> 10 & 7, key = pal << 5 | tile;
    if (!known[key])
      BlackWavePixels(tile, pal, black[key]), known[key] = 1;
    if (black[key][py] >> (7 - px) & 1)
      g_kind[i] = 3, g_fixed[i] = 0;
  }
}

// Nel Mondo Chiaro la fascia delle caselle animate della riva diventa acqua
// fino alla roccia (i suoi colori sono vicini a quelli dell'acqua) e la
// schiuma nasce li'. Nel Mondo Oscuro la fascia e' nera con le linee verdi e
// restava riva: l'acqua finiva 14 pixel prima e la schiuma era su un altro
// bordo. Qui la base nera (il colore piu' scuro delle caselle animate
// d'acqua) e i verdi (linee, archi, fascia oliva) della riva diventano acqua
// col colore dell'acqua (g_fixed); la roccia (marrone, grigio scuro) resta.
// Verde chiaro e nero fino a una casella piu' in la' della riva, l'oliva solo
// a 2 pixel. L'anello verde dei pali resta quello del gioco originale
// (richiesta dell'utente): i suoi pixel non arrivano qui (g_kind 0x43)
static uint32 g_last_band;  // black of the band, kept from the last view with animated tiles
static bool g_have_band;

// il nero della fascia: il piu' scuro fra le caselle animate d'acqua
// (alcune sono tutte acqua, senza la base nera); senza caselle animate
// nella vista quello dell'ultima volta (in mezzo al lago coi pali)
static void FindShoreBand(void) {
  int band_sum = 1 << 30;
  for (int cy = 0; cy < g_ncy; cy++)
    for (int cx = 0; cx < g_ncx; cx++) {
      if (g_cell_anim[cy][cx] < 0 || g_cell_shore[cy][cx] < 0)
        continue;
      uint32 d = g_cell_dark[cy][cx];
      int s = (d >> 16 & 0xff) + (d >> 8 & 0xff) + (d & 0xff);
      if (s < band_sum)
        band_sum = s, g_last_band = d, g_have_band = true;
    }
}

static void DarkShoreToWater(int w, int h, int cam_x, int cam_y, int ext) {
  int n = CollectSpots(kSpot_ShoreDark, w, h, g_queue);
  for (int k = 0; k < n; k++) {
    int i = g_queue[k], x = i % g_stride, y = i / g_stride;
    uint32 c = g_pre[i];
    int cy, cx = CellXY(x, y, cam_x, cam_y, ext, &cy);
    if (cx < 0 || cy < 0 || cx >= g_ncx || cy >= g_ncy)
      continue;
    if ((g_look[i] & kLook_ShoreBlack) || (int)(c >> 8 & 0xff) >= (int)(c >> 16 & 0xff) + 40) {
      if (!g_cell_border[cy][cx])
        continue;
    } else if (ShoreCellOf(x, y, cam_x, cam_y, ext) < 0 && ShoreCellOf(x, y + 2, cam_x, cam_y, ext) < 0 &&
               ShoreCellOf(x, y - 2, cam_x, cam_y, ext) < 0 && ShoreCellOf(x + 2, y, cam_x, cam_y, ext) < 0 &&
               ShoreCellOf(x - 2, y, cam_x, cam_y, ext) < 0) {
      continue;
    }
    MakeWater(i), g_fixed[i] = 1;
  }
  // le onde chiare dell'acqua bassa contro la sabbia: nel Mondo Chiaro sono
  // azzurre e diventano acqua (GrowBluishWater), qui sono verdi e restavano
  // riva, una colonna chiara fra la sabbia e la schiuma. I pixel verdi del
  // layer dell'acqua attaccati all'acqua, fino a 3 pixel, sono acqua
  n = CollectSpots(kSpot_ShoreGreen, w, h, g_queue);
  int top = 0;
  for (int k = 0; k < n; k++)
    if (g_pre[g_queue[k]] >> 24 == kLayerWater)
      g_queue[top++] = g_queue[k];
  for (int step = 0; step < 3 && top; step++)
    GrowInto(g_queue, top, g_queue + top);
  // Ponds with plain (not animated) shore cells, such as the one beside the
  // dam in area 0x7b: the bright green highlight drawn inside the black
  // outline stayed the original pixel art, scattered dots over the black
  // foam (in the Light World the same pale dots blend into the white foam).
  // Bright green pixels touching the water, up to 2 pixels, are water too
  n = CollectSpots(kSpot_BrightGreen, w, h, g_queue);
  for (int step = 0; step < 2 && n; step++)
    GrowInto(g_queue, n, g_queue + n);
  // around rocks and poles the ripple drawn in their own cells (the black of
  // the band, the green line) is water too, as the white ripple of the Light
  // World: the foam starts from the rock
  n = CollectSpots(kSpot_Ring, w, h, g_queue);
  int br = g_last_band >> 16 & 0xff, bg = g_last_band >> 8 & 0xff, bb = g_last_band & 0xff;
  for (int k = 0; k < n; k++) {
    int i = g_queue[k];
    uint32 c = g_pre[i];
    int r = c >> 16 & 0xff, g = c >> 8 & 0xff, b = c & 0xff;
    bool black = g_have_band && abs(r - br) + abs(g - bg) + abs(b - bb) <= 12;
    if (black || (g >= r + 40 && (g_look[i] & kLook_ShoreGreen)))
      MakeWater(i);
  }
}

// Fondale sotto uno sprite: il pixel del primo strato acceso (BG1, poi BG2)
// che non e' trasparente, colore BGR555; -1 se trasparente
static int BgUnderSprite(int x, int y, int ext, int *layer, int *wx, int *wy) {
  Ppu *ppu = g_zenv.ppu;
  static const uint8 kTm[2] = { 1, 2 };
  for (int n = 0; n < 2; n++) {
    if (!(TM_copy & kTm[n]))
      continue;
    const BgLayer *bg = &ppu->bgLayer[n];
    int hofs = n ? BG2HOFS_copy : BG1HOFS_copy, vofs = n ? BG2VOFS_copy : BG1VOFS_copy;
    // la riga 0 dello schermo e' la riga 1 del fondale (come HdWorld_Composite)
    int px = (x - ext + hofs + ppu->bgBiasX) & 0xffff, py = (y + 1 + vofs + ppu->bgBiasY) & 0xffff;
    int c = HdFx_BgTilePixel(ppu, bg, px, py);
    if (c) {
      if (layer)
        *layer = n, *wx = px, *wy = py;
      return HdFx_RealBg(ppu->cgram, c);
    }
  }
  return -1;
}

// Nei labirinti: c'e' acqua sotto lo sprite? Come HdFx_MarkWater, dallo
// strato che c'e' davvero sotto: il piano di sopra (BG1, attributi da 0x1000
// e acqua della chiusa) o il pavimento (BG2, piu' il piano di sopra quando e'
// sommato in trasparenza). Lo strato spento non conta: nella stanza 0x28 il
// piano di sopra e' tutto acqua alta anche quando non si vede, e attorno a
// Link il pavimento diventava acqua
static bool DungeonWaterUnderSprite(int x, int y, int ext) {
  int n, wx, wy;
  if (BgUnderSprite(x, y, ext, &n, &wx, &wy) < 0)
    return false;
  int i = HdWater_DungPos(wx, wy);
  bool upper = HdWater_IsFlood(i) || HdWater_IsWaterAttr(HdWater_DungAttr(i + 0x1000, wx, wy));
  if (n == 0)
    return upper;
  bool bg1_sub = (TS_copy & 1) && !(TM_copy & 1);
  return HdWater_IsWaterAttr(HdWater_DungAttr(i, wx, wy)) || HdWater_IsTubCell(i) || (bg1_sub && upper);
}

// L'acqua ignora gli sprite (Link, nemici, oggetti, la trappola che scorre
// lungo la vasca): per tutti i calcoli dell'acqua (riva, colori, schiuma) il
// pixel di uno sprite ha il colore dello sfondo che c'e' sotto, e il suo posto
// e' acqua o terreno come la casella (ClassifyRows). Prima i colori dello
// sprite contavano: un soldato blu nella palude diventava acqua e veniva
// ridipinto, e attorno a chi stava nell'acqua c'era la schiuma della riva
static void SpritesShowBackground(int w, int h, int ext) {
  // the place names of the ending too: the shore goes on under the letters
  // as it is (filled from the nearest pixel, the letters made a shore of
  // their own shape when an island passed under them, with its foam)
  bool letters = HdFx_EndingScene() != 0;
  for (int y = 0; y < h; y++) {
    uint32 *pre = g_pre + y * g_stride;
    for (int x = 0; x < w; x += kGroup) {
      if (!letters && !GroupBits(GroupSpriteLayer(pre + x)))
        continue;
      for (int xx = x; xx < IntMin(x + kGroup, w); xx++) {
        uint32 l = pre[xx] >> 24;
        if (l != 4 && l != 6 && !(l == kLayerHud && letters))
          continue;
        int c15 = BgUnderSprite(xx, y, ext, NULL, NULL, NULL);
        if (c15 >= 0)
          pre[xx] = (pre[xx] & 0xff000000) | SnesColor((uint16)c15);
      }
    }
  }
}

// Regola per tutti gli sprite: per l'acqua sono buchi. Il colore dello sfondo
// sotto (SpritesShowBackground) non sempre c'e' (col mondo continuo il fondale
// viene dalle immagini delle aree, non dalla VRAM) e allora restava il colore
// dello sprite: il contorno nero di fuochi, rane e nemici diventava riva e
// attorno nasceva la fascia nera della schiuma (palude oscura, area 0x73).
// Ogni pixel di uno sprite prende tipo, profondita' e colore dal pixel vero
// piu' vicino (nelle 4 direzioni, fino a 64 pixel): la riva continua sotto lo
// sprite com'e' attorno, e lo sprite non fa mai da riva ne' da acqua. Si rifa'
// dopo ogni passo che cambia la riva, prima delle distanze
// The nearest real pixel of each sprite pixel depends only on g_spr, which is
// fixed after ClassifyRows: it is looked for once per frame, for the pixels of
// the sprites alone (from -1 = none)
typedef struct Hole {
  int32 at, from;
} Hole;
static Hole *g_holes;
static int g_num_holes, g_holes_cap;

static int NearestReal(int x, int y, int w, int h) {
  static const int kDx[4] = { -1, 1, 0, 0 }, kDy[4] = { 0, 0, -1, 1 };
  int best = -1, best_d = 65;
  for (int d = 0; d < 4; d++) {
    int xx = x, yy = y;
    for (int s = 1; s < best_d; s++) {
      xx += kDx[d], yy += kDy[d];
      if (xx < 0 || xx >= w || yy < 0 || yy >= h)
        break;
      int r = yy * g_stride + xx;
      if (g_spr[r] != 1) {
        best = r, best_d = s;
        break;
      }
    }
  }
  return best;
}

static void FindHoles(int w, int h) {
  g_num_holes = 0;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x += kGroup) {
      int i = y * g_stride + x;
      for (unsigned m = GroupBits(GroupIs(g_spr + i, 1)); m; m &= m - 1) {
        if (g_num_holes == g_holes_cap) {
          int cap = g_holes_cap ? g_holes_cap * 2 : 4096;
          Hole *p = realloc(g_holes, cap * sizeof(Hole));
          if (!p)
            return;
          g_holes = p, g_holes_cap = cap;
        }
        int b = LowestBit(m), from = NearestReal(x + b, y, w, h);
        if (from >= 0)
          g_holes[g_num_holes++] = (Hole) { i + b, from };
      }
    }
}

static void FillSpriteHoles(void) {
  for (int k = 0; k < g_num_holes; k++) {
    int i = g_holes[k].at, r = g_holes[k].from;
    if (g_kind[i] == 2 || g_kind[i] == 6)
      continue;  // sopra cascate e getti restano 6 (non le interrompono)
    g_kind[i] = g_kind[r] == 2 ? 6 : g_kind[r], g_depth[i] = g_depth[r], g_fixed[i] = g_fixed[r];
    g_pre[i] = (g_pre[i] & 0xff000000) | (g_pre[r] & 0xffffff);
  }
}

// Alla fine: l'acqua sotto gli sprite resta acqua per le distanze dalla riva,
// ma non si dipinge (7): lo sprite resta com'e'. Gli sprite trasparenti
// (g_obj_math) restano acqua da dipingere: si sommano dopo. Solo se lo strato
// sommato e' quello sotto lo sprite: con la pioggia e le nebbie il gioco
// somma lo strato della pioggia, e lo sprite deve restare com'e'
static bool SeeThroughWater(uint32 math, int x, int y, int ext) {
  int n, wx, wy;
  return BgUnderSprite(x, y, ext, &n, &wx, &wy) >= 0 && n == (int)(math >> 24 & 7);
}

static void KeepSpritesOverWater(int w, int h, int ext) {
  g_num_see_through = 0;
  int n = CollectSpots(kSpot_Sprite, w, h, g_queue);
  for (int k = 0; k < n; k++) {
    int i = g_queue[k], x = i % g_stride, y = i / g_stride;
    if (g_obj_math_valid) {
      uint32 *math = &g_obj_math[y * w + x];
      if ((*math >> 31) && SeeThroughWater(*math, x, y, ext)) {
        g_num_see_through++;
        continue;
      }
      *math = 0;
    }
    g_kind[i] = 7;
  }
}

static inline bool SeeThrough(int x, int y, int w) {
  return g_obj_math_valid && (g_obj_math[y * w + x] >> 31) && g_kind[y * g_stride + x] == 1;
}

// Prima di dipingere gli sprite trasparenti: il pixel illuminato era sprite
// piu' acqua, e la luce (LightRatio) si prende dall'acqua accanto sulla
// stessa riga applicata al colore dell'acqua sotto lo sprite (g_pre)
static void SeeThroughLight(uint8 *pixels, int pitch, int w, int h) {
  for (int y = 0; y < h; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    const uint32 *pre = g_pre + y * g_stride;
    const uint8 *kind = g_kind + y * g_stride;
    int ref = -1;
    for (int x = 0; x < w; x++) {
      uint32 l = pre[x] >> 24;
      if (!SeeThrough(x, y, w)) {
        if (kind[x] == 1 && l != 4 && l != 6)
          ref = x;
        continue;
      }
      int r = ref;
      for (int xx = x + 1; r < 0 && xx < w; xx++) {
        uint32 ll = pre[xx] >> 24;
        if (kind[xx] == 1 && ll != 4 && ll != 6)
          r = xx;
      }
      uint32 out = pre[x] & 0xff000000;
      for (int sh = 0; sh <= 16; sh += 8) {
        float b = (float)(pre[x] >> sh & 0xff), v = b;
        if (r >= 0)
          v = (b + 6) * ((row[r] >> sh & 0xff) + 6.0f) / ((pre[r] >> sh & 0xff) + 6.0f) - 6;
        int iv = v < 0 ? 0 : v > 255 ? 255 : (int)(v + 0.5f);
        out |= (uint32)iv << sh;
      }
      row[x] = out;
    }
  }
}

// Dopo l'acqua: lo sprite si somma all'acqua HD come nella PPU (a meta' se il
// gioco somma a meta'); il pixel torna sprite per gli effetti dopo
static void AddSeeThroughSprites(uint8 *pixels, int pitch, int w, int h) {
  for (int y = 0; y < h; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    for (int x = 0; x < w; x++) {
      if (!SeeThrough(x, y, w))
        continue;
      uint32 o = g_obj_math[y * w + x], out = 4u << 24;
      for (int sh = 0; sh <= 16; sh += 8) {
        int a = row[x] >> sh & 0xff, s = o >> sh & 0xff;
        int v = (o & 0x40000000) ? (a + s) >> 1 : a + s;
        out |= (uint32)(v > 255 ? 255 : v) << sh;
      }
      row[x] = out;
    }
  }
}

// While scrolling between two dungeon rooms the game keeps the old room's
// layers (TM/TS) until the scroll ends. When the new room differs (its floor
// seen through the water or not, kSpiralTab1 in dungeon.c) each room keeps
// its own look: the pool rim of the new room was covered by the water and
// came back at the end, as if the water went down (Swamp Palace)
static bool g_see_mixed, g_see_new;
static int g_see_cam_x, g_see_cam_y, g_see_w;

// Pixel (x, y) of a mixed frame is in the room whose floor shows through
static bool SeeFloorAt(int x, int y) {
  int wx = x + g_see_cam_x, wy = y + g_see_cam_y;
  int room = (wy >> 9 & 15) << 4 | (wx >> 9 & 15);
  return (room == (dungeon_room_index & 0xff)) == g_see_new;
}

// La riva vera, pixel per pixel (i due passi di HdWater_Apply)
typedef struct ShoreJob {
  int reach, tol;
  bool outdoors;
  int cam_x, cam_y, ext;
} ShoreJob;

// First: water marked by the game with the colour of something else is shore
static void ShoreLinePixels(const ShoreJob *j, int w, int h) {
  SpotJob s = { kSpot_ShoreLine, g_near_cap - 4 * kDistUnit,
                kLook_Water | kLook_Ring | (j->outdoors ? kLook_Bluish : 0) };
  int n = CollectSpotsOf(&s, w, h, g_queue);
  for (int k = 0; k < n; k++) {
    int i = g_queue[k];
    if (!(g_see_mixed && SeeFloorAt(i % g_stride, i / g_stride)))
      g_kind[i] = 3;
  }
}

// Then: near the water, shore with the colour of the water is water
static void ShorePixels(const ShoreJob *j, int w, int h) {
  SpotJob s = { kSpot_NearWater, g_near_cap - j->reach, kLook_WaterTol | (j->outdoors ? kLook_Bluish : 0) };
  int n = CollectSpotsOf(&s, w, h, g_queue);
  for (int k = 0; k < n; k++) {
    int i = g_queue[k];
    if (!j->outdoors) {
      int x = i % g_stride, y = i / g_stride, wx = x - j->ext + j->cam_x, wy = y + j->cam_y;
      uint8 attr = HdWater_DungAttr(HdWater_DungPos(wx, wy), wx, wy);
      // nei labirinti l'acqua e' azzurra o verde (IsWaterTint): i muri grigio
      // azzurri accanto alla vasca della stanza 0x28 diventavano acqua.
      // Chests (closed 0x58-0x5d, minigame 0x63, opened 0x27): the inside of
      // an opened one standing in the water (Swamp Palace, room 0x28) has a
      // blue close to the water's and became water
      bool chest = attr == 0x27 || (attr >= 0x58 && attr <= 0x5d) || attr == 0x63;
      if (!IsWaterTint(g_pre[i]) || chest || (g_see_mixed && SeeFloorAt(x, y)))
        continue;
      // pavimento normale (attributo 0x00): li' la riva si cerca solo vicino e
      // con i colori dell'acqua: nel Palazzo del Ghiaccio (stanza 0x120) i
      // puntini azzurri del corridoio largo 32 pixel fra due vasche
      // diventavano acqua con i bagliori
      if (j->tol && attr == 0x00 && (DistAt(i) > 12 * kDistUnit || !IsNearWaterColor(g_pre[i], 0)))
        continue;
    }
    MakeWater(i);
  }
}

// La base scura delle scogliere (Mondo Oscuro) sta dentro le caselle d'acqua
// ed e' larga fino a 12-16 pixel: la riva pixel per pixel (ShorePixels) ne
// prendeva solo i primi 4 e il resto diventava acqua, fino ai sassi, o restava
// a pezzetti. Dalla riva gia' trovata si va avanti nei pixel d'acqua con un
// colore ben diverso da quelli dell'acqua (e non azzurri, come la fascia scura
// lungo la riva del Mondo Chiaro). g_near dal passo fatto: si riempie di
// nuovo dopo
// Water pixel r that GrowShore turns into shore: color far from the water
static inline bool ShoreGrowsInto(int r) {
  return g_kind[r] == 1 && !g_fixed[r] && !(g_look[r] & (kLook_WaterFar | kLook_Bluish | kLook_Ring));
}

static void GrowShore(int w, int h) {
  enum { kMaxSteps = 16 };
  const uint32 kBelow = 1u << 31;
  int n = CollectSpots(kSpot_ByFarColor, w, h, g_queue);
  uint32 *q = g_queue + n;
  int top = 0, s = 0, below = 0, right = -1;
  // the first step goes over the picture in order, and takes in what it has
  // just turned into shore on the right or below: those pixels come in
  // order too, so it goes on with the first among them and the list
  for (;;) {
    int i;
    while (below < top && !(q[below] & kBelow))
      below++;
    if (right >= 0) {
      i = right;
    } else if (s < n && !(below < top && (q[below] & ~kBelow) < g_queue[s])) {
      i = g_queue[s++];
    } else if (below < top) {
      i = q[below++] & ~kBelow;
    } else {
      break;
    }
    right = -1;
    int nb[4] = { i - 1, i + 1, i - g_stride, i + g_stride };
    for (int k = 0; k < 4; k++) {
      int r = nb[k];
      if (!ShoreGrowsInto(r))
        continue;
      g_kind[r] = 3, g_near[r] = 1;
      q[top++] = k == 3 ? r | kBelow : r;
      if (k == 1)
        right = r;
    }
  }
  for (int head = 0; head < top; head++) {
    int p = q[head] & ~kBelow;
    if (g_near[p] >= kMaxSteps)
      continue;
    int nb[4] = { p - 1, p + 1, p - g_stride, p + g_stride };
    for (int k = 0; k < 4; k++) {
      int r = nb[k];
      if (!ShoreGrowsInto(r))
        continue;
      g_kind[r] = 3, g_near[r] = g_near[p] + 1;
      q[top++] = r;
    }
  }
}

// Mondo Oscuro: la fila in fondo alla cascata verde ha una linea scura con dei
// puntini, piu' lunga di un'isoletta: restava riva e faceva dei buchi nella
// schiuma bianca alla base. Un pixel di riva con la cascata subito sopra
// (fino a 3 pixel) e l'acqua subito sotto (fino a 3 pixel) e' acqua
static void FillFallBase(int w, int h) {
  int top = 0;
  for (int y = 1; y < h - 1; y++)
    for (int x = 0; x < w; x += kGroup) {
      int i = y * g_stride + x;
      for (unsigned m = GroupBits(GroupIs(g_kind + i, 3)); m; m &= m - 1) {
        int p = i + LowestBit(m);
        bool up = false, down = false;
        for (int d = 1; d <= 3; d++) {
          if (y - d >= 0 && g_kind[p - d * g_stride] == 2) up = true;
          if (y + d < h && g_kind[p + d * g_stride] == 1) down = true;
        }
        if (up && down)
          g_queue[top++] = p;
      }
    }
  for (int k = 0; k < top; k++)
    MakeWater(g_queue[k]);
}

// L'acqua azzurra attaccata all'acqua (fino a 40 pixel di cammino) e' acqua:
// in mezzo ai gruppi di sassi (fiume a est del castello) ci sono pezzi d'acqua
// dentro caselle di sasso a piu' di 12 pixel dalle caselle d'acqua.
// g_near dal passo fatto: si riempie di nuovo dopo
static void GrowBluishWater(int w, int h) {
  enum { kMaxSteps = 40 };
  uint32 *q = g_queue;
  int top = CollectSpots(kSpot_Bluish, w, h, q);
  for (int k = 0; k < top; k++)
    MakeWater(q[k]), g_near[q[k]] = 1;
  for (int head = 0; head < top; head++) {
    int p = q[head];
    if (g_near[p] >= kMaxSteps)
      continue;
    int nb[4] = { p - 1, p + 1, p - g_stride, p + g_stride };
    for (int k = 0; k < 4; k++) {
      int r = nb[k];
      if (g_kind[r] != 3 || !IsBluish(g_pre[r]))
        continue;
      MakeWater(r), g_near[r] = g_near[p] + 1;
      q[top++] = r;
    }
  }
}

// Corrente (Palazzo della Palude, stanza 0x16): sul piano di sopra le caselle
// d'acqua 0x1b0/0x1b1 con la palette 7 sono animate dal gioco come acqua che
// scorre verso sinistra (a destra se ribaltate). -1 sinistra, 1 destra, 0 ferma
static int FlowAt(int wx, int wy) {
  int pos = HdWater_DungPos(wx, wy);
  uint16 e;
  if (InLoadedRoom(wx, wy))
    e = dung_bg2[0x1000 + pos];
  else if (g_vmap_ok)
    e = g_vmap[0][pos];  // stanza che si lascia: piano di sopra dalla VRAM
  else
    return 0;
  if ((e >> 10 & 7) != 7 || ((e & 0x3ff) != 0x1b0 && (e & 0x3ff) != 0x1b1))
    return 0;
  return e & 0x4000 ? 1 : -1;
}

// The picture is painted in pieces: the threads take one each, and those
// without water are skipped
enum { kPieceW = 128, kPieceH = 64 };

// Media dei colori dell'acqua (prima delle luci) in un quadrato di lato
// 2r+1: toglie le righe dell'acqua dello SNES ma tiene le zone chiare
// dell'acqua bassa e quelle scure dell'acqua profonda.
// Per pixel due numeri che si sommano come numeri interi perche' ogni campo
// resta nel suo spazio (il quadrato ha 225 pixel, 225 * 255 = 57375):
//  colour: blu | verde << 16 | rosso << 32 | quanti << 48
//  depth:  quanti bassi | quanti con profondita' nota << 16
enum { kBlurCols = (kPieceW + 2 * kBlurRadius + 15) & ~15 };
typedef struct BlurRow {
  uint64 colour[kBlurCols];
  uint32 depth[kBlurCols];
} BlurRow;

// n pixels from i on: only water counts (also under the sprites, 7). Le onde
// animate contano col colore dell'acqua, non con quello della fase (gli archi
// scuri facevano una macchia che cambiava ogni 9 fotogrammi)
static void ReadBlurRow(BlurRow *b, int i, int n, uint32 wave_colour) {
#if WATER_SSE2
  const Group zero = _mm_setzero_si128(), one = _mm_set1_epi8(1), wave = _mm_set1_epi32((int)(wave_colour & 0xffffff));
  const Group rgb = _mm_set1_epi32(0xffffff), counted = _mm_set1_epi32(1 << 24);
  for (int k = 0; k < n; k += 16) {
    Group water = GroupOr(GroupIs(g_kind + i + k, 1), GroupIs(g_kind + i + k, 7));
    if (!GroupBits(water)) {
      memset(b->colour + k, 0, 16 * sizeof(uint64)), memset(b->depth + k, 0, 16 * sizeof(uint32));
      continue;
    }
    Group waves = wave_colour ? GroupHas(g_fixed + i + k, 0xff) : zero;
    // each byte of a mask four times: a pixel
    Group water2[2] = { _mm_unpacklo_epi8(water, water), _mm_unpackhi_epi8(water, water) };
    Group waves2[2] = { _mm_unpacklo_epi8(waves, waves), _mm_unpackhi_epi8(waves, waves) };
    for (int q = 0; q < 4; q++) {
      Group w2 = water2[q >> 1], v2 = waves2[q >> 1];
      Group is = q & 1 ? _mm_unpackhi_epi16(w2, w2) : _mm_unpacklo_epi16(w2, w2);
      Group wv = q & 1 ? _mm_unpackhi_epi16(v2, v2) : _mm_unpacklo_epi16(v2, v2);
      Group c = _mm_and_si128(_mm_loadu_si128((const __m128i *)(g_pre + i + k + q * 4)), rgb);
      c = _mm_or_si128(_mm_andnot_si128(wv, c), _mm_and_si128(wv, wave));
      c = _mm_and_si128(_mm_or_si128(c, counted), is);
      _mm_storeu_si128((__m128i *)(b->colour + k + q * 4), _mm_unpacklo_epi8(c, zero));
      _mm_storeu_si128((__m128i *)(b->colour + k + q * 4 + 2), _mm_unpackhi_epi8(c, zero));
    }
    Group low = _mm_and_si128(_mm_and_si128(GroupIs(g_depth + i + k, 2), water), one);
    Group known = _mm_and_si128(_mm_and_si128(GroupHas(g_depth + i + k, 0xff), water), one);
    Group low0 = _mm_unpacklo_epi8(low, zero), low1 = _mm_unpackhi_epi8(low, zero);
    Group known0 = _mm_unpacklo_epi8(known, zero), known1 = _mm_unpackhi_epi8(known, zero);
    _mm_storeu_si128((__m128i *)(b->depth + k), _mm_unpacklo_epi16(low0, known0));
    _mm_storeu_si128((__m128i *)(b->depth + k + 4), _mm_unpackhi_epi16(low0, known0));
    _mm_storeu_si128((__m128i *)(b->depth + k + 8), _mm_unpacklo_epi16(low1, known1));
    _mm_storeu_si128((__m128i *)(b->depth + k + 12), _mm_unpackhi_epi16(low1, known1));
  }
#else
  for (int k = 0; k < n; k++) {
    int p = i + k;
    b->colour[k] = 0, b->depth[k] = 0;
    if (g_kind[p] != 1 && g_kind[p] != 7)
      continue;
    uint32 c = g_fixed[p] && wave_colour ? wave_colour : g_pre[p];
    b->colour[k] = (c & 0xff) | (c & 0xff00) << 8 | (uint64)(c & 0xff0000) << 16 | 1ull << 48;
    b->depth[k] = (g_depth[p] == 2) | (uint32)(g_depth[p] != 0) << 16;
  }
#endif
}

typedef struct PaintJob {
  uint8 *pixels;
  int pitch, w, h, cam_x, cam_y, ext;
  float t;
  bool outdoors, see_floor, dark_shore;
  float vflow_y;  // how far the water of effect 8 has run south (g_vflow_y)
  bool old_vflow;  // the room left in a scroll has that current (g_old_vspeed)
  int pieces_x;
} PaintJob;

// Il pavimento (BG2) nel punto del mondo, come lo disegnerebbe la PPU senza
// l'acqua del piano di sopra: casella di dung_bg2, grafica dalla VRAM
// Le caselle animate dell'acqua (0x1b0-0x1bf con la palette 7: getto e schiuma
// sotto le bocche) non sono pavimento: i loro archi SNES traspariva sotto
// l'acqua HD. Li' niente fondo (kNoFloor)
enum { kNoFloor = 0xffffffff };
static uint32 FloorColor(int wx, int wy) {
  Ppu *ppu = g_zenv.ppu;
  int pos = HdWater_DungPos(wx, wy);
  // stanza che si lascia (passaggi): il pavimento e' quello in VRAM
  uint16 e = !InLoadedRoom(wx, wy) && g_vmap_ok ? g_vmap[1][pos] : dung_bg2[pos];
  if ((e >> 10 & 7) == 7 && (e & 0x3f0) == 0x1b0)
    return kNoFloor;
  int r = e & 0x8000 ? 7 - (wy & 7) : wy & 7, bit = e & 0x4000 ? wx & 7 : 7 - (wx & 7);
  int adr = ppu->bgLayer[1].tileAdr + (e & 0x3ff) * 16 + r;
  uint16 p01 = ppu->vram[adr & 0x7fff], p23 = ppu->vram[(adr + 8) & 0x7fff];
  int v = HdFx_Pixel4bpp(p01, p23, bit);
  return SnesColor(HdFx_RealBg(ppu->cgram, v ? (e >> 10 & 7) * 16 + v : 0));
}

// ---------------------------------------------------------------------------
// The water pixels of a row of a piece, a list for each quantity: the loops
// over them are plain, so that the compiler does 4 pixels at a time

// Smoothstep as HdFx_Smooth, for those loops (no calls in it: TCC makes them all)
static inline float Smooth(float a, float b, float v) {
  float s = (v - a) / (b - a);
  s = s < 0 ? 0 : s;
  s = s > 1 ? 1 : s;
  return s * s * (3 - 2 * s);
}

// out = Noise(x * scale + move + shift, y), x never going back. The noise is
// linear between two corners of its cells once y is given: the corners of the
// row are worked out once, the pixels only go from one to the next
static void NoiseRow(float *__restrict out, const float *__restrict x, int n, float scale, float move, float shift, float y) {
  enum { kMaxCorners = kPieceW };
  float corner[kMaxCorners + 1], step[kMaxCorners], tx[kPieceW];
  int cell[kPieceW];
  int first = (int)floorf(x[0] * scale + move + shift);
  for (int k = 0; k < n; k++) {
    float v = x[k] * scale + move + shift - (float)first, f = (float)(int)v;
    float s = v - f;
    cell[k] = (int)v, tx[k] = s * s * (3 - 2 * s);
  }
  float fy = floorf(y), ty = y - fy;
  int iy = (int)fy, corners = IntMin(cell[n - 1] + 1, kMaxCorners);
  ty = ty * ty * (3 - 2 * ty);
  for (int k = 0; k <= corners; k++) {
    float up = Rnd(first + k, iy);
    corner[k] = up + (Rnd(first + k, iy + 1) - up) * ty;
  }
  for (int k = 0; k < corners; k++)
    step[k] = corner[k + 1] - corner[k];
  for (int k = 0; k < n; k++)
    out[k] = corner[cell[k]] + step[cell[k]] * tx[k];
}

// sinf of the n values
static void SinRow(float *__restrict v, int n) {
  for (int k = 0; k < n; k++) {
    // half turns taken away (pi in three parts, the first ones exact), then the series
    int q = (int)(v[k] * 0.318309886f + (v[k] < 0 ? -0.5f : 0.5f));
    float f = (float)q, a = v[k] - f * 3.140625f - f * 9.67502593994140625e-4f - f * 1.509957990978376432e-7f, b = a * a;
    float s = a + a * b * (-1.0f / 6 + b * (1.0f / 120 + b * (-1.0f / 5040 + b * (1.0f / 362880 - b * (1.0f / 39916800)))));
    v[k] = s * (float)(1 - 2 * (q & 1));
  }
}

// Colour part to 0-255
static inline int ToByte(float v) {
  v = v < 0 ? 0 : v;
  v = v > 255 ? 255 : v;
  return (int)(v + 0.5f);
}

typedef struct WaterRow {
  int n;  // pixels, and up to a multiple of 4 the last one repeated
  int x[kPieceW], dist[kPieceW];
  uint64 colour[kPieceW];  // sums of the square of the mean (BlurRow)
  uint32 depth[kPieceW];
  int off[kPieceW];  // pixels of the square off the picture
  int flow;    // current of the room of these pixels (FlowAt)
  bool vflow;  // (room effect 8)
} WaterRow;

static float g_deep_at[27 * kDistUnit + 1];  // how deep by the distance from the shore

static void PaintWaterRow(const PaintJob *j, WaterRow *s, int y) {
  int n = s->n;
  if (!n)
    return;
  for (; n & 3; n++) {
    s->x[n] = s->x[n - 1], s->dist[n] = s->dist[n - 1], s->off[n] = s->off[n - 1];
    s->colour[n] = s->colour[n - 1], s->depth[n] = s->depth[n - 1];
  }
  float t = j->t, wy = (float)(y + j->cam_y);
  float wx[kPieceW], mean[3][kPieceW], col[3][kPieceW], light[3][kPieceW];
  float deep[kPieceW], sf[kPieceW], shallow[kPieceW], a[kPieceW], b[kPieceW], c[kPieceW];
  // nella corrente il disegno della superficie scorre (0.5 pixel per frame)
  // Water flowing south (room effect 8, Palace of the Four Swords): the
  // surface runs down with the current (FsPalace_CurrentSpeed)
  float move = s->flow ? s->flow * t * 0.5f : 0;
  if (s->vflow)
    wy -= j->vflow_y;
  // quanta acqua c'e' nel quadrato della media (225 pixel), contando come
  // acqua la parte fuori dallo schermo: ai bordi dell'immagine il quadrato
  // e' tagliato e l'acqua sembrava poca (righe delle fontane sui bordi)
  float low[kPieceW], known[kPieceW], count[kPieceW], amount[kPieceW];
  bool any_low = false, any_small = false;
  for (int k = 0; k < n; k++) {
    uint64 c = s->colour[k];
    uint32 d = s->depth[k], lo = (uint32)c;
    int cnt = (int)(c >> 48);
    wx[k] = (float)(s->x[k] - j->ext + j->cam_x) - move;
    deep[k] = g_deep_at[s->dist[k]];
    mean[0][k] = (float)((int)(c >> 32) & 0xffff), mean[1][k] = (float)(int)(lo >> 16), mean[2][k] = (float)(int)(lo & 0xffff);
    count[k] = (float)cnt, low[k] = (float)(int)(d & 0xffff), known[k] = (float)(int)(d >> 16);
    amount[k] = (float)(cnt + s->off[k]);
    any_low |= (d & 0xffff) != 0, any_small |= cnt + s->off[k] < 60;
  }
  // Acqua bassa (0x09) e alta (0x08) ben distinguibili, con un passaggio
  // morbido (media sul quadrato di 15 pixel). I colori restano quelli
  // dell'acqua originale (azzurro e blu in Hyrule, verde chiaro e scuro
  // nel Mondo Oscuro): l'alta un po' piu' scura al largo, la bassa quasi
  // uguale, e riflessi, macchie e schiuma prendono la tinta dell'acqua
  // invece di un azzurro fisso (prima l'acqua era piu' chiara e la palude
  // del Mondo Oscuro diventava verde menta).
  // Dove non si sa (acqua delle caselle di riva) vale la media dei vicini
  for (int k = 0; k < n; k++) {
    sf[k] = low[k] / FloatMax(known[k], 1);
    shallow[k] = Smooth(0.2f, 0.8f, sf[k]);
    float dk = 1.02f - 0.14f * deep[k];
    a[k] = dk + (1.04f - dk) * shallow[k];
    b[k] = 1.0f / count[k];
  }
  for (int ch = 0; ch < 3; ch++)
    for (int k = 0; k < n; k++) {
      mean[ch][k] = mean[ch][k] * b[k];
      col[ch][k] = mean[ch][k] * a[k];
      // tinta chiara dell'acqua: verso il bianco ma con il suo colore
      light[ch][k] = mean[ch][k] + (255 - mean[ch][k]) * 0.55f;
    }
  if (any_low) {
    NoiseRow(a, wx, n, 1 / 7.0f, t * 0.012f, 0, wy * (1 / 7.0f) - t * 0.008f);
    NoiseRow(b, wx, n, 1 / 5.0f, -(t * 0.010f), 31, wy * (1 / 5.0f) + t * 0.009f);
    for (int k = 0; k < n; k++) {
      float c1 = 1 - fabsf(a[k] * 2 - 1), c2 = 1 - fabsf(b[k] * 2 - 1);
      a[k] = (Smooth(0.80f, 0.97f, c1) * 0.6f + Smooth(0.82f, 0.98f, c2) * 0.4f) * shallow[k] * 0.22f;
    }
    for (int k = 0; k < n; k++) {
      // dove il fondale scende: una linea scura morbida
      b[k] = 1 - 0.16f * Smooth(0.5f, 1, FloatMin(sf[k], 1 - sf[k]) * 2);
    }
    for (int ch = 0; ch < 3; ch++)
      for (int k = 0; k < n; k++)
        col[ch][k] = (col[ch][k] + (light[ch][k] - col[ch][k]) * a[k]) * b[k];
  }
  // macchie chiare che scorrono piano (come i riflessi del cielo di Four Swords)
  // e increspature leggere
  NoiseRow(a, wx, n, 1 / 46.0f, t * 0.0040f, 0, wy * (1 / 46.0f) + t * 0.0025f);
  NoiseRow(b, wx, n, 1 / 17.0f, -(t * 0.0060f), 0, wy * (1 / 17.0f) + t * 0.0015f);
  NoiseRow(c, wx, n, 0.11f, 0, 0, wy * 0.11f + t * 0.01f);
  for (int k = 0; k < n; k++) {
    a[k] = Smooth(0.52f, 0.64f, a[k] * 0.65f + b[k] * 0.35f) * (0.35f + 0.65f * deep[k]) * (1 - shallow[k]);
    c[k] = wx[k] * 0.31f + wy * 0.13f + t * 0.07f + 6.0f * c[k];
  }
  SinRow(c, n);
  for (int ch = 0; ch < 3; ch++)
    for (int k = 0; k < n; k++)
      col[ch][k] = col[ch][k] + mean[ch][k] * 0.10f * a[k] + c[k] * 2;
  // corrente: strisce chiare allungate che vanno con l'acqua
  if (s->flow || s->vflow) {  // (south: the same streaks, lengthwise along the current)
    float x1 = s->flow ? 22.0f : 3.5f, y1 = s->flow ? 3.5f : 22.0f, x2 = s->flow ? 9.0f : 2.5f, y2 = s->flow ? 2.5f : 9.0f;
    NoiseRow(a, wx, n, 1 / x1, 0, 0, wy * (1 / y1));
    NoiseRow(b, wx, n, 1 / x2, 0, s->flow ? 0 : 17.0f, wy * (1 / y2) + (s->flow ? 17 : 0));
    for (int k = 0; k < n; k++)
      a[k] = Smooth(0.55f, 0.70f, a[k] * 0.7f + b[k] * 0.3f) * 0.38f;
    for (int ch = 0; ch < 3; ch++)
      for (int k = 0; k < n; k++)
        col[ch][k] += (light[ch][k] - col[ch][k]) * a[k];
  }
  // nei labirinti l'acqua profonda e' trasparente come nel gioco originale:
  // si vede il fondo, il pavimento senza l'acqua del gioco (FloorColor).
  // Quanta e' profonda nel quadrato della media, cosi' non c'e' uno scalino
  if (j->see_floor || g_see_mixed) {
    for (int k = 0; k < s->n; k++) {
      if (!known[k] || !(j->see_floor || SeeFloorAt(s->x[k], y)))
        continue;
      // un po' scura: il fondo si intravede (meno limpida)
      float deepf = HdFx_Clamp01((known[k] - low[k]) * (1.0f / count[k])), dark = 1 - 0.18f * deepf;
      uint32 fc = FloorColor(s->x[k] - j->ext + j->cam_x, y + j->cam_y);
      float r = col[0][k], g = col[1][k], bl = col[2][k];
      // only the floor's light and shade, not its colour: the game's pixel
      // has it already, and a brown floor turned the blue water grey
      if (fc != kNoFloor) {
        float fl = (fc >> 16 & 0xff) * 0.3f + (fc >> 8 & 0xff) * 0.59f + (fc & 0xff) * 0.11f;
        float dl = (fl - (r * 0.3f + g * 0.59f + bl * 0.11f)) * (0.35f * deepf);
        r += dl, g += dl, bl += dl;
      }
      col[0][k] = r * dark, col[1][k] = g * dark, col[2][k] = bl * dark;
    }
  }
  // negli specchi d'acqua piccoli (fontane delle statue) le macchie non si
  // vedono: righe chiare che scorrono, come l'acqua che si muove
  if (any_small) {
    NoiseRow(a, wx, n, 0.25f, 0, 0, wy * 0.25f - t * 0.02f);
    for (int k = 0; k < n; k++)
      a[k] = wy * 0.9f - t * 0.20f + wx[k] * 0.35f + a[k] * 3;
    SinRow(a, n);
    for (int k = 0; k < n; k++)
      a[k] = Smooth(0.35f, 0.9f, a[k]) * (1 - Smooth(25, 60, amount[k]));
    for (int ch = 0; ch < 3; ch++)
      for (int k = 0; k < n; k++)
        col[ch][k] += (light[ch][k] - col[ch][k]) * a[k] * 0.7f;
  }

  // schiuma: fascia vicino alla riva e increspature che se ne allontanano
  // (oltre 15 pixel dalla riva fascia e increspature sono zero: al largo
  // non si calcolano, e' la maggior parte dell'acqua)
  int shore[kPieceW], m = 0;
  for (int k = 0; k < s->n; k++)
    if (s->dist[k] < 15 * kDistUnit)
      shore[m++] = k;
  if (m) {
    float d[kPieceW], nx[kPieceW], width[kPieceW], foam[kPieceW];
    for (int k = 0; k < m; k++)
      nx[k] = wx[shore[k]], d[k] = (float)s->dist[shore[k]] / kDistUnit;
    int m4 = m;
    for (; m4 & 3; m4++)
      nx[m4] = nx[m4 - 1], d[m4] = d[m4 - 1];
    NoiseRow(a, nx, m4, 0.1f, 0, 0, wy * 0.1f);
    for (int k = 0; k < m4; k++)
      width[k] = t * 0.045f + a[k] * 6.283f;
    SinRow(width, m4);
    // the same width everywhere, as in the Light World (the black foam
    // of the Dark World coast was 1.2 times wider)
    for (int k = 0; k < m4; k++) {
      width[k] = 2.0f + 0.9f * width[k];
      foam[k] = (1 - Smooth(width[k] - 1.0f, width[k] + 1.3f, d[k])) * 0.85f;
    }
    // al chiuso niente increspature: nelle vasche strette si spezzavano in
    // archi chiari che sembravano le onde dello SNES (sotto le bocche)
    if (j->outdoors) {
      NoiseRow(a, nx, m, 1 / 22.0f, 0, 0, wy * (1 / 22.0f));
      NoiseRow(b, nx, m, 0.2f, t * 0.01f, 0, wy * 0.2f);
      for (int k = 0; k < m; k++) {
        float ph = t * 0.012f + a[k] * 2;
        ph -= (float)(int)ph;  // (never below 0)
        float dd = d[k] - (width[k] + 1.5f + ph * 8);
        if (dd > -4 && dd < 4 && b[k] > 0.30f) {
          float ring = (1 - ph) * expf(-dd * dd * 0.9f) * 0.45f * HdFx_Smooth(0.30f, 0.60f, b[k]);
          if (ring > foam[k]) foam[k] = ring;
        }
      }
    }
    // Mondo Oscuro vicino alla riva nera della scogliera: la stessa schiuma
    // del Mondo Chiaro, ma nera e piena (le piante nell'acqua restano col
    // filo chiaro)
    // nel Mondo Oscuro all'aperto la schiuma e' sempre nera, come quella
    // bianca del Mondo Chiaro (prima vicino ai bordi a caselle: a meta' riva
    // si passava a quella chiara)
    bool dark_foam = j->dark_shore;
    for (int k = 0; k < m; k++) {
      int at = shore[k];
      float br = mean[0][at], bg = mean[1][at], bb = mean[2][at];
      // meno schiuma sull'acqua marrone e su quella verde delle paludi (nel
      // Mondo Oscuro le piante nell'acqua sono tante: la schiuma attorno a
      // ognuna schiariva tutta la palude), solo un filo chiaro sulla verde
      float blue = HdFx_Clamp01(FloatMin((bb - br) / 70 + 0.35f, (bb - bg) / 60 + 0.6f));
      blue = FloatMax(blue, 0.3f * HdFx_Clamp01((bg - bb) / 40));
      // poca schiuma negli specchi d'acqua piccoli (l'acqua delle statue):
      // amount e' quanta acqua c'e' nel quadrato della media (225 pixel)
      float f = foam[k] * ((dark_foam ? 1.0f : blue) * (0.2f + 0.8f * HdFx_Smooth(50, 150, amount[at])));
      if (g_night)
        f *= 0.45f;  // di notte la schiuma non spicca bianca sull'acqua scura
      // schiuma chiara con la tinta dell'acqua (bianco azzurro in Hyrule,
      // bianco verde nel Mondo Oscuro), quella nera appena con la tinta
      float fr = br + (255 - br) * 0.80f, fg = bg + (255 - bg) * 0.80f, fb = bb + (255 - bb) * 0.80f;
      if (dark_foam)
        fr = br * 0.12f + 6, fg = bg * 0.12f + 2, fb = bb * 0.12f;
      col[0][at] += (fr - col[0][at]) * f, col[1][at] += (fg - col[1][at]) * f, col[2][at] += (fb - col[2][at]) * f;
    }
  }

  // the light: as it was on the game's pixel (LightRatio); mostly there is none
  uint32 *row = (uint32 *)(j->pixels + y * j->pitch);
  const uint32 *pre = g_pre + y * g_stride;
  uint32 changed = 0;
  for (int k = 0; k < s->n; k++)
    changed |= (row[s->x[k]] ^ pre[s->x[k]]) & 0xffffff;
  if (changed || g_light_sub) {
    for (int k = 0; k < s->n; k++) {
      float lk[3];
      LightRatio(row[s->x[k]], pre[s->x[k]], lk);
      for (int ch = 0; ch < 3; ch++)
        col[ch][k] = col[ch][k] * lk[ch] - g_light_sub;
    }
  }
  int out[kPieceW];
  for (int k = 0; k < n; k++)
    out[k] = kLayerWater << 24 | ToByte(col[0][k]) << 16 | ToByte(col[1][k]) << 8 | ToByte(col[2][k]);
  for (int k = 0; k < s->n; k++)
    row[s->x[k]] = out[k];
}

// Row y of the water pixels of a piece from x0 to x1, with the sums of the
// 2r+1 rows around, by column (sum, from x0 - r)
static void PaintPieceRow(const PaintJob *j, const BlurRow *sum, int x0, int x1, int y) {
  enum { r = kBlurRadius, kSide = 2 * kBlurRadius + 1 };
  const uint8 *kind = g_kind + y * g_stride, *nearness = g_near + y * g_stride;
  int qy = IntMin(y + r, j->h - 1) - IntMax(y - r, 0) + 1;
  WaterRow s;
  s.n = 0, s.flow = 0, s.vflow = false;
  uint64 colour = 0;
  uint32 depth = 0;
  for (int k = 0; k < 2 * r; k++)
    colour += sum->colour[k], depth += sum->depth[k];
  for (int x = x0; x < x1; x++) {
    int o = x - x0;
    colour += sum->colour[o + 2 * r], depth += sum->depth[o + 2 * r];
    if (kind[x] == 1) {
      if (!j->outdoors) {
        int wx = x - j->ext + j->cam_x, wy = y + j->cam_y, flow = FlowAt(wx, wy);
        // (in a scroll the room left keeps its own current: its streaks went)
        bool here = !HdFx_DungeonPassing() || InLoadedRoom(wx, wy);
        bool vflow = !flow && (here ? dung_hdr_collision_2 == 8 : j->old_vflow);
        if (s.n && (flow != s.flow || vflow != s.vflow))
          PaintWaterRow(j, &s, y), s.n = 0;
        s.flow = flow, s.vflow = vflow;
      }
      int k = s.n++;
      s.x[k] = x, s.dist[k] = g_near_cap - nearness[x];
      s.colour[k] = colour, s.depth[k] = depth;
      int qx = IntMin(x + r, j->w - 1) - IntMax(x - r, 0) + 1;
      s.off[k] = kSide * kSide - qx * qy;
    }
    colour -= sum->colour[o], depth -= sum->depth[o];
  }
  PaintWaterRow(j, &s, y);
}

static bool RowHasWater(int y, int x0, int x1) {
  unsigned m = 0;
  for (int x = x0; x < x1; x += kGroup)
    m |= GroupBits(GroupIs(g_kind + y * g_stride + x, 1));
  return m != 0;
}

// The row b added to the sums, the row a taken away
static void SlideSums(uint64 *__restrict sum, const uint64 *__restrict b, const uint64 *__restrict a, int n) {
  for (int k = 0; k < n; k++)
    sum[k] += b[k] - a[k];
}

static void SlideDepths(uint32 *__restrict sum, const uint32 *__restrict b, const uint32 *__restrict a, int n) {
  for (int k = 0; k < n; k++)
    sum[k] += b[k] - a[k];
}

static void PaintPieces(void *ctx, int part, int begin, int end) {
  const PaintJob *j = (const PaintJob *)ctx;
  enum { r = kBlurRadius, kRows = 2 * kBlurRadius + 1 };
  uint32 wave_colour = g_num_water_colors ? g_water_colors[0] : 0;
  for (int p = begin; p < end; p++) {
    int x0 = p % j->pieces_x * kPieceW, y0 = p / j->pieces_x * kPieceH;
    int x1 = IntMin(x0 + kPieceW, j->w), y1 = IntMin(y0 + kPieceH, j->h), n = x1 - x0 + 2 * r;
    while (y0 < y1 && !RowHasWater(y0, x0, x1))
      y0++;
    while (y0 < y1 && !RowHasWater(y1 - 1, x0, x1))
      y1--;
    if (y0 == y1)
      continue;
    // the last rows read, one after the other in a circle, and their sums
    BlurRow rows[kRows + 1], sum;
    memset(&sum, 0, sizeof(sum));
    memset(rows, 0, sizeof(rows));
    for (int y = y0 - r; y < y1 + r; y++) {
      // (one more than the square, for the row that goes)
      BlurRow *b = &rows[(y - y0 + r) % (kRows + 1)], *a = &rows[(y - y0 + r + 1) % (kRows + 1)];
      if (y >= 0 && y < j->h)
        ReadBlurRow(b, y * g_stride + x0 - r, n, wave_colour);
      else
        memset(b, 0, sizeof(*b));
      SlideSums(sum.colour, b->colour, a->colour, n);
      SlideDepths(sum.depth, b->depth, a->depth, n);
      if (y - r >= y0 && RowHasWater(y - r, x0, x1))
        PaintPieceRow(j, &sum, x0, x1, y - r);
    }
  }
}

// Luce sulle cascate (torce, stanze buie): il rapporto fra l'immagine
// illuminata e quella di prima, medio in un quadrato di 7 pixel della
// cascata. Pixel per pixel le luci che si sommano facevano risaltare il
// disegno del getto originale (strisce scure e puntini azzurri)
static void FallLight(const uint8 *pixels, int pitch, int w, int h, int x, int y, float *k) {
  int a[3] = { 0 }, b[3] = { 0 }, n = 0;
  for (int yy = IntMax(y - 3, 0); yy <= IntMin(y + 3, h - 1); yy++) {
    const uint32 *row = (const uint32 *)(pixels + yy * pitch), *pre = g_pre + yy * g_stride;
    const uint8 *kind = g_kind + yy * g_stride;
    for (int xx = IntMax(x - 3, 0); xx <= IntMin(x + 3, w - 1); xx++) {
      if (kind[xx] != 2)
        continue;
      for (int c = 0; c < 3; c++)
        a[c] += row[xx] >> (16 - 8 * c) & 0xff, b[c] += pre[xx] >> (16 - 8 * c) & 0xff;
      n++;
    }
  }
  for (int c = 0; c < 3; c++) {
    float lit = a[c] + n * g_light_sub, was = (float)b[c], v = (lit + 6 * n) / (was + 6 * n);
    if (lit < 6 * n && lit < was)
      v *= lit / (6 * n);  // nel buio la cascata resta nera (LightRatio)
    k[c] = v > 4 ? 4 : v;
  }
}

static inline bool IsFall(int i) {
  return g_kind[i] == 2 || g_kind[i] == 6;
}

typedef struct FallJob {
  uint8 *pixels;
  int pitch, w, h, cam_x, cam_y, ext;
  float t, r, g, b;  // the mean colour
  bool outdoors, dark, lit;
} FallJob;

// A column of waterfall, from top to bottom
static void PaintFallColumn(const FallJob *j, int x, int top, int bottom, bool foot, const float *light) {
  float t = j->t, wx = (float)(x - j->ext + j->cam_x);
  float speed = 2.2f + Rnd((int)wx >> 1, 77) * 1.2f;
  for (int yy = top; yy <= bottom; yy++) {
    int i = yy * g_stride + x;
    if (g_kind[i] != 2)
      continue;  // coperto da HUD o sprite
    uint32 *p = (uint32 *)(j->pixels + yy * j->pitch) + x;
    float wy = (float)(yy + j->cam_y);
    float v = wy - t * speed;
    float s1 = Noise(wx * (1 / 2.3f), v * (1 / 15.0f)), s2 = Noise(wx * (1 / 5.0f) + 13, v * (1 / 34.0f));
    float st = HdFx_Smooth(0.45f, 0.85f, s1 * 0.6f + s2 * 0.4f);
    // ai lati della colonna la cascata e' piu' scura (tonda)
    int l = 0, rgt = 0;
    while (l < 6 && IsFall(i - l - 1)) l++;
    while (rgt < 6 && IsFall(i + rgt + 1)) rgt++;
    float side = 0.72f + 0.28f * HdFx_Smooth(0, 6, (float)(l < rgt ? l : rgt));
    float r = j->r * side, g = j->g * side, b = j->b * side;
    float a = st * 0.75f;
    // nel Mondo Oscuro le cascate sono nere e verdi: striature, bordo
    // della cima e schiuma vanno verso il nero (come la schiuma della riva)
    float wr = 228, wg = 240, wb = 255;
    if (j->dark)
      wr = r * 0.12f + 6, wg = g * 0.12f + 2, wb = b * 0.12f;
    r += (wr - r) * a, g += (wg - g) * a, b += (wb - b) * a;
    // bordo chiaro nella cima vera (caselle 0x1ca-0x1cb), non sul bordo
    // dello schermo o dell'area (Cascata dei Desideri); schiuma in fondo
    float fby = (float)(bottom - yy);
    int lip_top = j->outdoors ? LipTop(x, yy, j->cam_x, j->cam_y, j->ext) : -1;
    if (lip_top >= 0) {
      float lip = 1 - HdFx_Smooth(0, 6, wy - lip_top);
      if (j->dark)
        r += (r * 0.12f + 6 - r) * lip * 0.7f, g += (g * 0.12f + 2 - g) * lip * 0.7f, b += (b * 0.12f - b) * lip * 0.7f;
      else
        r += (245 - r) * lip * 0.7f, g += (250 - g) * lip * 0.7f, b += (255 - b) * lip * 0.7f;
    }
    if (foot && fby < 7) {
      float f = (1 - HdFx_Smooth(0, 7, fby)) * (0.55f + 0.45f * Noise(wx * 0.3f, wy * 0.3f - t * 0.1f));
      if (j->dark)
        r += (r * 0.12f + 6 - r) * f, g += (g * 0.12f + 2 - g) * f, b += (b * 0.12f - b) * f;
      else
        r += (240 - r) * f, g += (246 - g) * f, b += (255 - b) * f;
    }
    if (light)
      *p = LitColor(r, g, b, &light[(yy - top) * 3]);
    else
      *p = PackColor(r, g, b, kLayerWater);
  }
}

// 3: cascate. The light of all of them first: the painting covers what it reads
static float *g_fall_k;
static int g_fall_k_cap;

static void PaintFalls(const FallJob *j) {
  int w = j->w, h = j->h, bottom_y = 0, top_y = h, n = 0;
  bool lit = false;
  for (int y = 0; y < h; y++) {
    const uint32 *row = (const uint32 *)(j->pixels + y * j->pitch), *pre = g_pre + y * g_stride;
    for (int x = 0; x < w; x += kGroup) {
      int i = y * g_stride + x;
      unsigned m = GroupBits(GroupOr(GroupIs(g_kind + i, 2), GroupIs(g_kind + i, 6)));
      if (m)
        top_y = IntMin(top_y, y), bottom_y = y + 1;
      for (; m; m &= m - 1, n++) {
        int xx = x + LowestBit(m);
        lit |= ((row[xx] ^ pre[xx]) & 0xffffff) != 0;
      }
    }
  }
  lit |= g_light_sub != 0;
  if (lit && n > g_fall_k_cap) {
    float *k = realloc(g_fall_k, n * 3 * sizeof(float));
    if (!k)
      return;
    g_fall_k = k, g_fall_k_cap = n;
  }
  // by column, the light first and the painting then, in the same order
  for (int pass = lit ? 0 : 1; pass < 2; pass++) {
    int at = 0;
    for (int x = 0; x < w; x++) {
      int top = -1;
      for (int y = top_y; y <= bottom_y; y++) {
        bool in = y < bottom_y && IsFall(y * g_stride + x);
        if (in && top < 0)
          top = y;
        if (in && !pass) {
          if (g_kind[y * g_stride + x] == 2)
            FallLight(j->pixels, j->pitch, w, h, x, y, &g_fall_k[at * 3]);
          at++;
        }
        if (in || top < 0)
          continue;
        // colonna di cascata da top a y-1
        int bottom = y - 1, below = (bottom + 1) * g_stride + x;
        // il piede vero: sotto la colonna c'e' acqua. Ai bordi diagonali la
        // colonna finisce contro la roccia: niente schiuma ne' nebbia (prima
        // la nebbia copriva la roccia accanto alla cima, dietro i cuori)
        bool foot = bottom < h - 1 && (g_kind[below] == 1 || g_kind[below] == 7);
        if (pass) {
          PaintFallColumn(j, x, top, bottom, foot, lit ? &g_fall_k[at * 3] : NULL);
          at += y - top;
          // base della cascata: punto della nebbia, ogni 4 colonne
          int wx = x - j->ext + j->cam_x;
          if (foot && (wx & 3) == 0 && g_num_bases < kMaxBases)
            g_base_x[g_num_bases] = wx, g_base_y[g_num_bases++] = bottom + j->cam_y;
        }
        top = -1;
      }
    }
  }
}

static uint8 g_last_frame;
static int g_mist_place = -1;  // stanza o area della nebbia
static uint32 g_time;  // frame di gioco con l'effetto attivo (anche nelle aree speciali)
// How far the water of the current (room effect 8) has run south, in pixels:
// 2 a frame, half a pixel while the torch slows it down, as Link is pushed.
// It went one pixel a frame at all times
static float g_vflow_y;
// Speed of the current of the room being left (0 none), kept from before the
// scroll: the new room's header takes its place as the scroll starts
static float g_old_vspeed;
// Dark World: the steps look also at the cells of the shore, wherever they are
static void WetShoreCells(int w, int h, int cam_x, int cam_y, int ext) {
  int left = ((cam_x - ext) & ~7) - (cam_x - ext) - kCellMargin * 8, top = (cam_y & ~7) - cam_y - kCellMargin * 8;
  for (int cy = 0; cy < g_ncy; cy++)
    for (int cx = 0; cx < g_ncx; cx++) {
      if (!g_cell_border[cy][cx])
        continue;
      int x0 = IntMax(left + cx * 8, 0), y0 = IntMax(top + cy * 8, 0);
      int x1 = IntMin(left + cx * 8 + 7, w - 1), y1 = IntMin(top + cy * 8 + 7, h - 1);
      for (int y = y0 / kWetSide; y0 <= y1 && y <= y1 / kWetSide; y++)
        for (int x = x0 / kWetSide; x0 <= x1 && x <= x1 / kWetSide; x++)
          g_wet[y * g_wet_nx + x] = true;
    }
}

void HdWater_Apply(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y) {
  int mod;
  g_light_sub = (float)g_hd_light_sub;
  if (!g_pre_valid || !InScene(&mod)) {
    g_num_mist = 0;
    return;
  }
  g_pre_valid = false;
  // cambio di stanza o di area (anche per le scale, che non spostano la
  // camera): la nebbia della stanza di prima non resta a mezz'aria
  int place = mod == 7 ? dungeon_room_index : 0x1000 | overworld_screen_index;
  // col mondo continuo le aree vicine sono gia' sullo schermo: passando da
  // un'area all'altra la nebbia (in coordinate del mondo) resta
  bool same_world = mod != 7 && g_mist_place >= 0x1000 && HdWorld_Active() &&
      ((g_mist_place ^ place) & 0x40) == 0 && overworld_screen_index < 0x80 && (g_mist_place & 0xff) < 0x80;
  if (place != g_mist_place && !same_world)
    g_num_mist = 0;
  g_mist_place = place;
  if (g_zenv.ppu->forcedBlank)
    return;  // schermo nero
  g_night = !player_is_indoors && sram_progress_indicator < 2 && !DarkWorldShown();
  int step = HdFx_GameSteps(&g_last_frame);  // game frames since the last draw (turbo)
  g_time += step;
  float t = (float)g_time;
  float vspeed = FsPalace_CurrentSpeed();
  if (!player_is_indoors || !HdFx_DungeonPassing())
    g_old_vspeed = vspeed;
  else if (!vspeed)
    vspeed = g_old_vspeed;
  g_vflow_y = vspeed ? g_vflow_y + step * vspeed : 0;
  int ext = (width - 256) / 2;
  // (screen row 0 is background row 1, as in HdWorld_Composite)
  int cam_x = BG2HOFS_copy2 + bias_x, cam_y = BG2VOFS_copy2 + bias_y + 1;
  int w = width, h = height;
  g_vis_x0 = 0, g_vis_x1 = w, g_vis_y1 = h;
  if (!HdWorld_Active()) {
    Ppu *ppu = g_zenv.ppu;
    g_vis_x0 = ext - ppu->extraLeftCur, g_vis_x1 = ext + 256 + ppu->extraRightCur;
    g_vis_y1 = 224 + ppu->extraBottomCur;
    if (g_vis_x0 < 0) g_vis_x0 = 0;
    if (g_vis_x1 > w) g_vis_x1 = w;
    if (g_vis_y1 > h) g_vis_y1 = h;
  }

  bool outdoors = mod != 7;
  if (outdoors)
    ComputeAnimMask();
  else
    g_anim_first = -1;
  bool falls = outdoors ? ClassifyCells(width, height, cam_x, cam_y, ext) : RoomHasSpouts();
  g_small_mist = !outdoors;
  // col mondo non continuo oltre il bordo dell'area lo schermo e' nero: non
  // deve fare schiuma come una riva
  bool outside_area = mod == 9 && !HdWorld_Active() && overworld_screen_index < 0x80;
  // While the screen scrolls from one area to the next the area index is
  // already the new one, yet most of the screen still shows the area left:
  // its pixels are not black, and its shore lost the foam (the SNES ripples
  // came back) until the scroll was over
  if (main_module_index == 9 && submodule_index == 0)
    s_rest_area = overworld_screen_index;
  int left_area = main_module_index == 9 && submodule_index != 0 && s_rest_area >= 0 &&
      s_rest_area != overworld_screen_index ? s_rest_area : -1;
  // leva che accende l'acqua (Module07_0C, fase 10): la finestra dell'acqua
  // e' una colonna stretta che scende dalla bocca fino al fondo della vasca
  bool stream = !outdoors && main_module_index == 7 && submodule_index == 12 && subsubmodule_index == 10;
  SpritesShowBackground(w, h, ext);
  // the place names of the ending (BG3, over the scene): the water goes on
  // under them as under the sprites, they made a shore and a hole in it
  bool hud_holes = HdFx_EndingScene() != 0;
  ClassJob cj = { pixels, pitch, w, cam_x, cam_y, ext, outdoors, falls, outside_area, left_area, stream, hud_holes };
  MakePlainTables();
  // one more thread for every 60000 pixels: to wake one costs too, and the
  // game's frame alone is not worth many
  HdPar_ForMax(ClassifyRows, &cj, h, w * h / (kPixelsPerThread * 3));
  int n_water = 0, n_fall = 0;
  float fall_sum[3] = { 0 };
  for (int p = 0; p < kHdParMaxParts; p++) {
    n_water += cj.n_water[p], n_fall += cj.n_fall[p];
    for (int c = 0; c < 3; c++)
      fall_sum[c] += cj.fall_sum[p][c];
  }
  if (!n_water && !n_fall) {
    g_num_bases = 0;
    UpdateMist(step);
    DrawMist(pixels, pitch, width, height, cam_x, cam_y, ext, outdoors && DarkWorldShown());
    return;
  }
  FindHoles(w, h);
  FillSpriteHoles();
  if (!FindWetSquares(w, h))
    return;
  // la riva vera, pixel per pixel: vicino all'acqua marcata (12 pixel) i
  // colori dell'acqua sono acqua anche nelle caselle di riva; nell'acqua
  // marcata i colori piu' scuri di quelli dell'acqua sono le linee della riva
  // Nei labirinti la ricerca va piu' lontano (48 pixel): l'acqua ferma delle
  // statue accanto alle vasche (grotta della fata) diventa acqua anche lei,
  // e conta anche un azzurro appena diverso (quello delle statue)
  // acqua del piano di sopra sommata in trasparenza al pavimento (diga): e'
  // acqua tutta la casella, la riva non si cerca dai colori. Il pixel
  // originale cambia con le onde animate del gioco e i cunei del cancello
  // sotto l'acqua facevano una schiuma che lampeggiava
  bool see_floor = !outdoors && (TS_copy & 1) && !(TM_copy & 1);
  g_see_mixed = false;
  if (!outdoors && HdFx_DungeonPassing()) {
    int p = dung_hdr_bg2_properties;
    bool see_new = p == 1 || p == 2 || p >= 4;  // BG1 added on the sub screen
    if (see_new != see_floor) {
      g_see_mixed = true, g_see_new = see_new;
      g_see_cam_x = cam_x - ext, g_see_cam_y = cam_y, g_see_w = w;
      see_floor = false;  // the shore is searched, SeeFloorAt skips that room
    }
  }
  bool dark_shore = outdoors && DarkWorldShown() && g_anim_first >= 0;
  g_islands_valid = false;
  if (dark_shore) {
    MarkDarkShoreCells();
    FindSmallIslands();
    WetShoreCells(w, h, cam_x, cam_y, ext);
  }
  // With see_floor the shore does not change before the painting (only
  // KeepSpritesOverWater, which turns 1 into 7, not a seed): the distance for
  // the painting (27 px) also serves FindWaterColors, which only asks
  // whether it is >= 4 px, and it is not computed again below
  bool dist_done = n_water && see_floor;
  if (n_water) {
    ComputeDistance(w, h, 2, 3, dist_done ? 27 : 5);
    FindWaterColors(w, h, n_water, !outdoors && !see_floor, outdoors && DarkWorldShown());
  }
  if (n_water && !see_floor) {
    // nelle caselle d'acqua della riva i pixel che non sono acqua (linee della
    // riva, pavimento attorno alle vasche) sono attaccati al terreno; i segni
    // d'onda in mezzo all'acqua restano acqua (prima facevano un bordino di
    // schiuma dove non c'e' niente)
    // solo nel Mondo Oscuro: nel Mondo Chiaro la base nera ondulata delle
    // scogliere resta coperta dall'acqua, come prima
    // nella stanza della diga pareti, pilastri e muri hanno colori vicini a
    // quelli dell'acqua: la riva si cerca solo vicino e con i colori giusti
    bool close = outdoors || FloodRoom();
    int reach_px = close ? 12 : 48;
    if (dark_shore)
      FindShoreBand();
    LookJob lj = { close ? 0 : 48, dark_shore, g_have_band, g_last_band };
    MarkColors(w, h, &lj);
    if (dark_shore)
      MarkIslandRings(w, h, cam_x, cam_y, ext);
    if (outdoors && DarkWorldShown()) {
      AnimShorePixels(w, h, cam_x, cam_y, ext);
      FillSpriteHoles();
      ComputeDistance(w, h, 2, 3, 5);  // con la riva cambiata da AnimShorePixels
    }
    ShoreJob sj = { reach_px * kDistUnit, lj.tol, outdoors, cam_x, cam_y, ext };
    ShoreLinePixels(&sj, w, h);
    if (outdoors)
      GrowShore(w, h);
    FillSpriteHoles();
    ComputeDistance(w, h, 1, 1, reach_px + 1);
    ShorePixels(&sj, w, h);
    if (outdoors)
      GrowBluishWater(w, h);
    // nella stanza della diga i puntini del disegno sotto l'acqua facevano
    // tanti scogli di pochi pixel con la schiuma attorno
    if (close)
      FillSmallIslands(w, h);
    // senza cascate (g_kind 2) non c'e' niente da riempire
    if (outdoors && DarkWorldShown() && n_fall)
      FillFallBase(w, h);
    if (dark_shore) {
      DarkShoreToWater(w, h, cam_x, cam_y, ext);
    }
    // only here: without the steps above the fill would repeat the first one
    // (it reads only real pixels and writes only sprite pixels)
    FillSpriteHoles();
  }
  KeepSpritesOverWater(w, h, ext);
  // fino a 27 pixel: piu' in la' l'acqua e' gia' "al largo" (deep = 1)
  if (!dist_done)
    ComputeDistance(w, h, 2, 3, 27);
  // 1 e 2: acqua
  if (g_num_see_through)
    SeeThroughLight(pixels, pitch, w, h);
  if (!g_deep_at[1])
    for (int i = 0; i < (int)countof(g_deep_at); i++)
      g_deep_at[i] = HdFx_Smooth(0, 26, (float)i / kDistUnit);
  PaintJob pj = { pixels, pitch, w, h, cam_x, cam_y, ext, t, outdoors, see_floor, dark_shore, g_vflow_y,
                  player_is_indoors && HdFx_DungeonPassing() && g_old_vspeed != 0, (w + kPieceW - 1) / kPieceW };
  HdPar_ForMax(PaintPieces, &pj, pj.pieces_x * ((h + kPieceH - 1) / kPieceH), n_water / kPixelsPerThread);
  if (g_num_see_through)
    AddSeeThroughSprites(pixels, pitch, w, h);

  // 3: cascate
  g_num_bases = 0;
  if (n_fall) {
    float fk = 1.0f / n_fall;
    FallJob fj = { pixels, pitch, w, h, cam_x, cam_y, ext, t, fall_sum[0] * fk * 0.72f, fall_sum[1] * fk * 0.78f,
                   fall_sum[2] * fk * 0.92f, outdoors, dark_shore };
    PaintFalls(&fj);
  }

  // 4: nebbia alla base delle cascate
  UpdateMist(step);
  DrawMist(pixels, pitch, width, height, cam_x, cam_y, ext, dark_shore);
}

// Rewind and quick saves (zelda_rtl.c HdAnim_IO): the waves and the mist of the waterfalls
// go back with the game; the same calls save and load
void HdWater_RewindIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_water_rng) F(g_last_frame) F(g_time) F(g_mist_place) F(s_rest_area)
  F(g_mist) F(g_num_mist) F(g_base_x) F(g_base_y) F(g_num_bases) F(g_small_mist)
#undef F
}

// Rewind only (zelda_rtl.c Rewind_FrameIO): the attributes of the room being left
void HdWater_RewindKeptIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_attr_prev) F(g_attr_prev_room)
#undef F
}

// Rewind only (zelda_rtl.c Rewind_DrawIO): the current, the colours kept from the last draw
void HdWater_RewindDrawIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_vflow_y) F(g_old_vspeed) F(g_first_color) F(g_last_band) F(g_have_band)
#undef F
}
