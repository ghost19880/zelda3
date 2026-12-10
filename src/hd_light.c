// Illuminazione dinamica: aloni caldi attorno alle fonti di luce e stanze buie
// illuminate solo dalle fiamme accese. Lavora sull'immagine gia' disegnata dalla
// PPU (prima dello shader), senza toccare la logica di gioco.
#include <math.h>
#include <string.h>
#include "hd_light.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "snes/ppu.h"
#include "hd_fx.h"
#include "dungeon.h"
#include "hd_burn.h"
#include "hd_trans.h"
#include "hd_world.h"
#include "hd_water.h"
#include "ancilla.h"
#include "sprite.h"

enum { kMaxLights = 480, kMaxDecor = 24 };

// Torce a muro e bracieri decorativi trovati nella mappa della stanza
typedef struct DecorLight {
  uint16 x, y;   // centro della fiamma, in pixel dentro la stanza (0-511)
  uint8 phase;   // sfasamento della pulsazione
  int8 dir;      // verso della fiamma e delle braci: -1 sinistra, 1 destra (pareti laterali), 2 in basso (parete sud)
} DecorLight;

static DecorLight g_decor[kMaxDecor];
static int g_num_decor;
static int g_decor_room = -1;
static int g_decor_scan_timer;

const uint16 *Dungeon_GetObjectTiles(int subtype, int idx);

typedef struct Light {
  float x, y;        // centro sullo schermo (pixel del frame)
  float radius;
  float r, g, b;     // intensita' per canale
} Light;

static Light g_lights[kMaxLights];
static int g_num_lights;
// Fate del frame (centro sullo schermo e intensita'): il loro bagliore si
// aggiunge ai colori invece di moltiplicarli, cosi' si vede anche sulla fata
// stessa, chiara, e con il raggio piccolo
enum { kMaxFairies = 16 };
static float g_fairy_x[kMaxFairies], g_fairy_y[kMaxFairies], g_fairy_m[kMaxFairies];
// raggio dell'alone (9 la fata piccola, 24 la grande fata: circa 2,7 volte piu'
// grande) e meta' lato del riquadro in cui si controlla che si veda
static float g_fairy_r[kMaxFairies];
static int g_fairy_box[kMaxFairies];
// Color of the glow, added to the background (0xRRGGBB)
static uint32 g_fairy_c[kMaxFairies];
// The glow starts from the flame of the sprite's lantern (Poe), found on the
// screen near the sprite: it moves to the side the sprite faces
static bool g_fairy_lantern[kMaxFairies];
enum { kFairyGlowColor = 0x55415a, kGhostGlowColor = 0x6e2814 };
// Glow that multiplies the colours instead of adding (0: added): 1 + gain at
// the centre. It brightens the floor keeping its tint
static float g_fairy_gain[kMaxFairies];
static int g_num_fairies;
static float g_ambient = 1.0f;        // luce ambiente attuale (si avvicina gradualmente all'obiettivo)
// Contrasto delle stanze buie con 1-2 torce: si sottrae g_ambient_sub (0-255) da
// ogni colore e si moltiplica un po' di piu' (vedi HdLight_Apply), cosi' i colori
// scuri scendono di piu' e quelli chiari meno, come nel gioco originale
static float g_ambient_sub = 0.0f;
static int g_ambient_place = -1;      // stanza (o -2 all'aperto) a cui si riferisce g_ambient
static bool g_dark_override;          // buio originale sospeso durante il disegno
static bool g_lit_dark_room;          // stanza buia gia' illuminata del tutto dalle torce
static uint8 g_saved_fixed[3], g_saved_sub_enabled;
static float *g_factor;               // fattori di luce per pixel (3 canali)
static int g_factor_cap;
// g_factor holds this frame's light (HdLight_Relight): its width, and the
// extra multiplication and the colour subtracted that went with it
static bool g_factor_valid;
static int g_factor_w, g_factor_sub;
static float g_factor_extra;
int g_hd_light_sub;

// la scena di gioco in vista, come per gli altri effetti HD (prima qui un
// controllo a parte: luci spente nel cerchio 15/16 e nelle aree speciali 11):
// HdFx_InGameplay

// Stanza buia del gioco (serve la Lanterna o le torce)
static bool IsDarkRoom(int mod) {
  return mod == 7 && dung_want_lights_out;
}

// Luce durante i passaggi fra le stanze (Module07, sottomodulo diverso da 0).
// Tre casi, ognuno con il suo stato:
// - g_fade_dark: nella dissolvenza (Module07_02, da e verso le stanze buie) il
//   gioco carica subito la stanza nuova, buio compreso, mentre quella vecchia
//   sta ancora sfumando (fasi 0-2, la 2 e' Module07_02_FadedFilter, un filtro
//   della palette). Fino al nero la stanza vecchia tiene la sua luce (prima
//   diventava nera al primo fotogramma)
// - g_dark_hold: il gioco azzera per un po' hdr_dungeon_dark_with_lantern
//   anche se la stanza e' buia (la stanza da Lanterna saliva alla penombra
//   mentre Link usciva), e entrando in una stanza da Lanterna il valore arriva
//   gia' durante la dissolvenza (compariva in penombra e diventava nera di
//   colpo): per tutto il passaggio vale il piu' buio visto
// - g_snap_pending: nella stanza nuova la luce e' subito quella giusta, anche
//   durante il passaggio, invece di salire piano come accendendo le torce
// Una sola foto della luce a stanza ferma non basta: la stanza nuova deve
// avere la sua luce prima che il passaggio finisca
static bool g_fade_dark;              // stanza buia, quella di prima durante la dissolvenza
static float g_dark_hold;             // luce minima delle stanze buie nel passaggio
static bool g_snap_pending;           // stanza nuova: luce subito giusta

static bool FadeHoldsOldRoom(void) {
  return main_module_index == 7 && submodule_index == 2 && subsubmodule_index <= 2;
}

static bool RoomLooksDark(int mod) {
  return FadeHoldsOldRoom() ? g_fade_dark : IsDarkRoom(mod);
}

// Dark room without the Lantern and with no torch lit: the game shows it all
// black (fixed colour 31 subtracted from everything, sprites too). The dynamic
// light leaves the game's darkness as it is, so the picture is the same with
// and without it
static bool PitchBlackRoom(bool dark) {
  return dark && !link_item_torch && dung_num_lit_torches == 0;
}

bool HdLight_PitchBlack(void) {
  int mod;
  return HdFx_InGameplay(&mod) && PitchBlackRoom(RoomLooksDark(mod));
}

// Torce accendibili della stanza. Il gioco azzera la fine dell'elenco subito
// dopo aver caricato la stanza, ma le torce restano marcate nella tabella degli
// attributi dei tile con i valori 0xC0-0xCF (0xC0 + numero della torcia): e' da
// li' che il gioco stesso capisce quale torcia si sta accendendo.
static uint16 GetTorchMask() {
  uint16 mask = 0;
  // nei passaggi la tabella in RAM e' ancora in parte della stanza di prima:
  // si usa quella finita (hd_water.c)
  const uint8 *attr = HdWater_AttrTable();
  for (int i = 0; i < 0x2000; i++)
    if ((attr[i] & 0xf0) == 0xc0)
      mask |= 1 << (attr[i] & 0xf);
  return mask;
}

// Quante torce ci sono e quante sono accese (mask: GetTorchMask)
static void CountTorches(uint16 mask, int *total, int *lit) {
  int start = dung_index_of_torches_start >> 1;
  *total = *lit = 0;
  for (int k = 0; k < 16; k++) {
    if (!(mask >> k & 1))
      continue;
    (*total)++;
    if (dung_object_tilemap_pos[start + k] & 0x8000)
      (*lit)++;
  }
}

// Forme da cercare: sottotipo e numero dell'oggetto, posizione di due tile della
// sua grafica (per evitare falsi riconoscimenti) e centro della fiamma.
typedef struct DecorShape {
  uint8 subtype, idx;    // subtype 0: si usano direttamente i tile t0/t1
  uint8 src0, src1;      // indici dei due tile nella grafica dell'oggetto
  uint8 dx1, dy1;        // posizione del secondo tile rispetto al primo
  uint8 cx, cy;          // centro della fiamma in pixel rispetto al primo tile
  uint16 t0, t1;
  bool side;             // torcia su una parete laterale (vedi DecorLight.dir)
  bool down;             // torcia sulla parete sud, fiamma rivolta in basso
} DecorShape;

static const DecorShape kDecorShapes[] = {
  { 1, 0x55, 0, 1, 1, 0, 16, 8 },   // torce a muro sulle pareti nord/sud (4x2 tile)
  { 1, 0x56, 0, 1, 1, 0, 16, 8, 0, 0, false, true },  // parete sud: caselle ribaltate, fiamma in basso
  { 1, 0x7f, 0, 4, 1, 0, 8, 16, 0, 0, true },   // torce a muro sulle pareti ovest/est (2x4 tile)
  { 1, 0x80, 0, 4, 1, 0, 8, 16, 0, 0, true },
  { 2, 0x20, 0, 2, 1, 0, 8, 8 },    // torcia sempre accesa (2x2 tile)
  // Braciere (come quelli del Santuario): 2x4 tile, fiamma nei due tile in alto
  { 0, 0, 0, 0, 1, 0, 8, 8, 0x2dc2, 0x6dc2 },
};

// Confronto dei tile ignorando palette (bit 10-12) e priorita' (bit 13): la
// stessa torcia puo' essere disegnata sopra o sotto gli sprite
#define TILE_KEY(t) ((t) & ~0x3c00)

static void AddDecor(int x, int y, int dir) {
  for (int i = 0; i < g_num_decor; i++)
    if (abs(g_decor[i].x - x) < 12 && abs(g_decor[i].y - y) < 12)
      return;  // stessa fiamma trovata in entrambi i livelli
  if (g_num_decor >= kMaxDecor)
    return;
  DecorLight *d = &g_decor[g_num_decor++];
  d->x = x, d->y = y, d->phase = (uint8)(x * 7 + y * 13), d->dir = (int8)dir;
}

// Cerca torce e bracieri decorativi nella mappa della stanza (in memoria, quindi
// funziona anche dopo aver caricato un salvataggio)
static void ScanDecorLights() {
  g_num_decor = 0;
  g_decor_room = HdFx_LoadedRoom();
  for (int si = 0; si < (int)countof(kDecorShapes); si++) {
    const DecorShape *sh = &kDecorShapes[si];
    uint16 t0 = sh->t0, t1 = sh->t1;
    if (sh->subtype) {
      const uint16 *src = Dungeon_GetObjectTiles(sh->subtype, sh->idx);
      t0 = src[sh->src0], t1 = src[sh->src1];
    }
    t0 = TILE_KEY(t0), t1 = TILE_KEY(t1);
    if (t0 == t1)
      continue;
    for (int layer = 0; layer < 2; layer++) {
      const uint16 *tm = layer ? dung_bg1 : dung_bg2;
      for (int row = 0; row < 64 - sh->dy1; row++) {
        for (int col = 0; col < 64 - sh->dx1; col++) {
          // la torcia della parete est e' quella della parete ovest ribaltata
          // (Palazzo della Palude): la fiamma e' disegnata a destra
          if (TILE_KEY(tm[row * 64 + col]) == t0 && TILE_KEY(tm[(row + sh->dy1) * 64 + col + sh->dx1]) == t1)
            AddDecor(col * 8 + sh->cx, row * 8 + sh->cy, sh->down ? 2 : !sh->side ? 0 : (tm[row * 64 + col] & 0x4000) ? 1 : -1);
        }
      }
    }
  }
}

// Lantern light: a circle around Link with the two shades of the game's
// cone (full light inside, a darker ring that leaves about 40%), as big as
// the cone's reach facing down (61 and 80 pixels), softened at the edges,
// without a tint.
// It is the only light of the Lantern, in every dark room and in every frame
// (when changing floor the game stops drawing its cone for a few frames:
// the light does not change)
static float *g_lamp, *g_lamp_tmp;
// what is subtracted from each pixel (0-255, 255 outside the light), with
// hard edges as the game does: the sprites get the game's darkness
static float *g_lamp_sub;
static bool g_lamp_valid;
// GBA minor fixes: share of the Lantern that takes each pixel from the room's
// darkness to full light (the GBA cone), instead of adding to the light
static float g_lamp_lerp;

// Background pixel c under the light factors f (contrast: extra, sub); with
// g_lamp_lerp the Lantern (g_lamp[i]) then takes it towards its full colour
static uint32 LitPixel(const float *f, float extra, int sub, uint32 c, int i) {
  float fr = f[0] < 1.35f + extra ? f[0] : 1.35f + extra;
  float fg = f[1] < 1.30f + extra ? f[1] : 1.30f + extra;
  float fb = f[2] < 1.25f + extra ? f[2] : 1.25f + extra;
  int r = (int)(((c >> 16) & 0xff) * fr) - sub, g = (int)(((c >> 8) & 0xff) * fg) - sub, b = (int)((c & 0xff) * fb) - sub;
  r = HdFx_ClampByte(r), g = HdFx_ClampByte(g), b = HdFx_ClampByte(b);
  if (g_lamp_lerp > 0.0f) {
    float v = g_lamp[i] * g_lamp_lerp;
    int cr = c >> 16 & 0xff, cg = c >> 8 & 0xff, cb = c & 0xff;
    if (v > 0.0f) {
      r += r < cr ? (int)((cr - r) * v) : 0;
      g += g < cg ? (int)((cg - g) * v) : 0;
      b += b < cb ? (int)((cb - b) * v) : 0;
    }
  }
  return (c & 0xff000000) | r << 16 | g << 8 | b;
}
static int g_lamp_cap;

static void LampBlur(float *dst, const float *src, int w, int h, int r, bool vert) {
  int len = vert ? h : w, lines = vert ? w : h, step = vert ? w : 1, next = vert ? 1 : w;
  float inv = 1.0f / (2 * r + 1);
  for (int l = 0; l < lines; l++) {
    const float *s = src + l * next;
    float *d = dst + l * next;
    float acc = 0;
    for (int i = -r; i <= r; i++)
      acc += s[IntMin(IntMax(i, 0), len - 1) * step];
    for (int i = 0; i < len; i++) {
      d[i * step] = acc * inv;
      acc += s[IntMin(i + r + 1, len - 1) * step] - s[IntMax(i - r, 0) * step];
    }
  }
}

// Fills g_lamp (0-1 per pixel of the frame); false if there is no light
static bool BuildLanternLight(int width, int height, float link_x, float link_y) {
  if (!link_item_torch)
    return false;
  int n = width * height;
  if (n > g_lamp_cap) {
    free(g_lamp), free(g_lamp_tmp), free(g_lamp_sub);
    g_lamp = malloc(n * sizeof(float)), g_lamp_tmp = malloc(n * sizeof(float));
    g_lamp_sub = malloc(n * sizeof(float));
    g_lamp_cap = g_lamp && g_lamp_tmp && g_lamp_sub ? n : 0;
    if (!g_lamp_cap)
      return false;
  }
  const float r_in = 61, r_out = 80;
  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) {
      float d = hypotf(x - link_x, y - link_y);
      g_lamp[y * width + x] = d < r_in ? 1.0f : d < r_out ? 0.4f : 0.0f;
      g_lamp_tmp[y * width + x] = d < r_in ? 0 : d < r_out ? 48 : 255;
    }
  }
  memcpy(g_lamp_sub, g_lamp_tmp, n * sizeof(float));
  // soft edges: two box blurs (almost a gaussian)
  for (int pass = 0; pass < 2; pass++) {
    LampBlur(g_lamp_tmp, g_lamp, width, height, 5, false);
    LampBlur(g_lamp, g_lamp_tmp, width, height, 5, true);
  }
  return true;
}

static void AddLight(float x, float y, float radius, float r, float g, float b) {
  if (g_num_lights >= kMaxLights)
    return;
  Light *l = &g_lights[g_num_lights++];
  l->x = x, l->y = y, l->radius = radius, l->r = r, l->g = g, l->b = b;
}

// Fiamme del frame (sorgenti delle braci in hd_fx.c), in coordinate dello schermo
HdFire g_hd_fire[kHdMaxFire];
int g_hd_num_fire;
static bool g_fire_low;  // the fires being added are of the lower floor (HdFire.low)

static void AddFireLightDir(float x, float y, float radius, float r, float g, float b, float strength, int dir) {
  AddLight(x, y, radius, r, g, b);
  if (g_hd_num_fire < kHdMaxFire) {
    HdFire *f = &g_hd_fire[g_hd_num_fire++];
    f->x = x, f->y = y, f->strength = strength, f->dir = (int8)dir, f->low = g_fire_low;
  }
}

static void AddFireLight(float x, float y, float radius, float r, float g, float b, float strength) {
  AddFireLightDir(x, y, radius, r, g, b, strength, 0);
}

// Lights of the room left behind in a scroll between rooms (7/2): the game
// loads the next room at the start, while the old one is still on the screen
// and scrolls out, and all its lights (torches, braziers, lava) went dark at
// once. As for the bounds kept leaving a room for the outside (InRoomView),
// the place lights of the last frame Link was in the room are remembered in
// the world and shown again until the scroll ends
enum { kMaxKept = 160 };
static Light g_kept[kMaxKept];
static HdFire g_kept_fire[kMaxKept];
static int g_num_kept, g_num_kept_fire, g_kept_room = -1;
static bool g_old_room_tiles;  // first frames of the scroll, see CollectLights
static int g_keep_from, g_keep_fire_from;

// The room's lights start here in this frame's lists
static void KeepBegin(void) {
  g_keep_from = g_num_lights, g_keep_fire_from = g_hd_num_fire;
}

// ... and end here: remembered in the world (wx0, wy0: the screen's origin)
static void KeepEnd(float wx0, float wy0) {
  for (int i = g_keep_from; i < g_num_lights && g_num_kept < kMaxKept; i++) {
    Light *l = &g_kept[g_num_kept++];
    *l = g_lights[i];
    l->x += wx0, l->y += wy0;
  }
  for (int i = g_keep_fire_from; i < g_hd_num_fire && g_num_kept_fire < kMaxKept; i++) {
    HdFire *f = &g_kept_fire[g_num_kept_fire++];
    *f = g_hd_fire[i];
    f->x += wx0, f->y += wy0;
  }
}

// A warp door moved the world of the room left (HdFx_WarpShift)
void HdLight_ShiftKept(int dx, int dy) {
  for (int i = 0; i < g_num_kept; i++)
    g_kept[i].x += dx, g_kept[i].y += dy;
  for (int i = 0; i < g_num_kept_fire; i++)
    g_kept_fire[i].x += dx, g_kept_fire[i].y += dy;
}

static void ReplayKept(float wx0, float wy0) {
  for (int i = 0; i < g_num_kept; i++) {
    const Light *l = &g_kept[i];
    AddLight(l->x - wx0, l->y - wy0, l->radius, l->r, l->g, l->b);
  }
  for (int i = 0; i < g_num_kept_fire && g_hd_num_fire < kHdMaxFire; i++) {
    HdFire *f = &g_hd_fire[g_hd_num_fire++];
    *f = g_kept_fire[i];
    f->x -= wx0, f->y -= wy0;
  }
}

// Tremolio di torce, bracieri e fate: tf = tempo / 2, ph = fase propria
static inline float FlamePulse(float tf, float ph) {
  return 0.82f + 0.12f * sinf(tf * 1.6f + ph) + 0.06f * sinf(tf * 4.1f + ph * 2.0f);
}

// Luce di una torcia o di un braciere: grande e calda nelle stanze buie,
// piccola altrove
// (grow: radius of a bigger fire, 1 for a torch)
static void TorchLightSized(float x, float y, float pulse, bool dark, int dir, float grow) {
  if (dark)
    AddFireLightDir(x, y, 100 * grow * pulse, 1.30f * pulse, 1.05f * pulse, 0.72f * pulse, 0.8f, dir);
  else
    AddFireLightDir(x, y, 40 * grow * (0.92f + 0.08f * pulse), 0.68f * pulse, 0.44f * pulse, 0.16f * pulse, 0.8f, dir);
}

static void TorchLight(float x, float y, float pulse, bool dark, int dir) {
  TorchLightSized(x, y, pulse, dark, dir, 1.0f);
}

static bool IsFireAncilla(int type, float *radius) {
  switch (type) {
  case 0x02: *radius = 36; return true;   // colpo della Bacchetta del Fuoco
  case 0x2f: *radius = 44; return true;   // fiamma della Lanterna
  case 0x19: *radius = 90; return true;   // Medaglione della Fiamma
  case 0x32: *radius = 34; return true;   // palla di fuoco del muro esplosivo
  case 0x33: case 0x0e: case 0x0f: case 0x10: case 0x12:
    *radius = 60; return true;            // esplosioni
  case 0x34: *radius = 50; return true;   // fuoco del Bosco d'Ossa
  }
  return false;
}

// Vero se il punto (coordinate del mondo) sta nella parte della stanza che la
// telecamera puo' mostrare: oltre i muri la mappa 64x64 della stanza ha tile
// vecchi, mai disegnati, che possono sembrare lava o torce
static bool InRoomView(int wx, int wy) {
  // Leaving a room for the outside (circle closing, module 15) the game has
  // already set the bounds of the outdoor area while the room is still on
  // the screen: the room's own bounds, kept from before, are used until it
  // is gone (the torches went dark as soon as Link stepped out)
  // The same in a dungeon scroll to another part of the room (7/1): the
  // bounds of the new part come at its start, and the lights of the part
  // still on the screen went dark at once. There the part left and the new
  // one both count until the scroll ends
  static int x0, x1, y0, y1;
  static bool kept;
  bool scroll = main_module_index == 7 && submodule_index == 1;
  int qx = quadrant_fullsize_x >> 1, qy = quadrant_fullsize_y >> 1;
  int nx0 = room_bounds_x.v[qx], nx1 = room_bounds_x.v[qx + 2] + 256;
  int ny0 = room_bounds_y.v[qy], ny1 = room_bounds_y.v[qy + 2] + 240;
  if (scroll && kept) {
    if (wx >= nx0 && wx < nx1 && wy >= ny0 && wy < ny1)
      return true;
  } else if (main_module_index != 15 || !kept) {
    x0 = nx0, x1 = nx1, y0 = ny0, y1 = ny1;
    kept = main_module_index != 15 && !scroll;
  }
  return wx >= x0 && wx < x1 && wy >= y0 && wy < y1;
}

// Vero se intorno al punto dello schermo (x, y) e' tutto nero: la mappa della
// stanza (64x64 tile) va oltre i muri, e nella parte non disegnata restano
// tile vecchi che possono sembrare torce (braci nel nero accanto alla stanza)
static bool BlackAround(const uint8 *pixels, int pitch, int width, int height, float fx, float fy) {
  static const int8 kPts[5][2] = { {0,0},{-3,-3},{3,-3},{-3,3},{3,3} };
  int seen = 0;
  for (int i = 0; i < 5; i++) {
    int x = (int)fx + kPts[i][0], y = (int)fy + kPts[i][1];
    if (x < 0 || y < 0 || x >= width || y >= height)
      continue;
    if (((const uint32 *)(pixels + y * pitch))[x] & 0xffffff)
      return false;
    seen++;
  }
  return seen > 0;
}

// Raccoglie le luci del frame in coordinate dello schermo
// (torch_mask: GetTorchMask; ext, cam_x, cam_y, t as in HdLight_Apply)
static void CollectLights(const uint8 *pixels, int pitch, int height, int mod, bool dark, int frame_w,
                          uint16 torch_mask, int ext, int cam_x, int cam_y, float t) {
  g_num_lights = 0;
  g_num_fairies = 0;
  g_hd_num_fire = 0;
  // le fiamme di torce e bracieri cambiano fotogramma a meta' velocita'
  // (misc.c): l'alone pulsa con lo stesso ritmo
  float tf = t * 0.5f;

  // lights of the room's tiles: one rule with the warp tiles (hd_fx.h)
  if (mod == 7 && HdFx_PlaceLightsShow()) {
    // Torce accese della stanza
    int room = HdFx_LoadedRoom();
    // origine della stanza caricata: torce e decorazioni sono sue (nei
    // passaggi la telecamera e' per un po' ancora nella stanza di prima)
    int ox, oy;
    HdFx_RoomOrigin(room, &ox, &oy);
    // at the start of the scroll the room number is still the old one while
    // its tiles in RAM already are partly the next room's: no light was found
    // for a frame. Only the kept lights then
    g_old_room_tiles = submodule_index == 2 && room == g_kept_room;
    if (submodule_index == 0)
      g_num_kept = g_num_kept_fire = 0, g_kept_room = room;
    else if (submodule_index == 2)
      ReplayKept((float)(cam_x - ext), (float)cam_y);
    KeepBegin();
    int start = dung_index_of_torches_start >> 1;
    for (int i = g_old_room_tiles ? 16 + start : start; i < start + 16; i++) {
      if (!(torch_mask >> (i - start) & 1))
        continue;
      uint16 pos = dung_object_tilemap_pos[i];
      if (!(pos & 0x8000))
        continue;
      int w = (pos >> 1) & 0xfff;
      float x = ox + (w & 63) * 8 + 8 - cam_x + ext;
      float y = oy + ((w >> 6) & 63) * 8 + 8 - cam_y;
      float flicker = 1.0f + 0.05f * sinf(tf + i * 1.7f) + 0.03f * sinf(tf * 2.3f + i);
      if (dark)
        AddFireLight(x, y - 4, 96 * flicker, 1.25f, 1.05f, 0.80f, 1.0f);
      else
        AddFireLight(x, y - 4, 60 * flicker, 0.45f, 0.30f, 0.12f, 1.0f);
    }
    // Torce a muro e bracieri decorativi: un piccolo alone che pulsa come la
    // fiamma, per far capire che fanno luce. Nelle stanze buie illuminano di piu'.
    // Nei passaggi a ogni fotogramma: il numero della stanza cambia prima che
    // le sue caselle siano caricate, e la prima scansione trovava torce finte
    // (caselle della stanza di prima) per mezzo secondo
    if (g_decor_room != room || HdFx_DungeonPassing() || --g_decor_scan_timer <= 0) {
      ScanDecorLights();
      g_decor_scan_timer = 30;
    }
    for (int i = 0; i < (g_old_room_tiles ? 0 : g_num_decor); i++) {
      DecorLight *d = &g_decor[i];
      if (!InRoomView(ox + d->x, oy + d->y))
        continue;
      float x = ox + d->x - cam_x + ext, y = oy + d->y - cam_y;
      if (BlackAround(pixels, pitch, frame_w, height, x, y))
        continue;
      TorchLight(x, y, FlamePulse(tf, d->phase * 0.1f), dark, d->dir);
    }
    if (submodule_index == 0)
      KeepEnd((float)(cam_x - ext), (float)cam_y);
    // the Lantern's light is added below (BuildLanternLight); without it no
    // light around Link, as in the game
  }
  // Fuoco: fiamme, colpi di fuoco ed esplosioni
  for (int k = 0; k < kAncilla_Slots; k++) {
    float radius;
    // an item of the lower floor: its embers stay under the floor tiles
    g_fire_low = HdFx_UnderFloor(ancilla_floor[k] != 0);
    // Bomba: fa luce solo mentre esplode (fase 1-10), con un lampo che si spegne
    if (ancilla_type[k] == 0x07) {
      int phase = ancilla_item_to_link[k];
      if (phase < 1 || phase > 10)
        continue;
      float fade = 1.0f - (phase - 1) / 11.0f;
      float x = Ancilla_GetX(k) + 8 - cam_x + ext;
      float y = Ancilla_GetY(k) + 8 - cam_y;
      float m = dark ? 1.3f : 1.0f;
      AddFireLight(x, y, 74 * m * (0.6f + 0.4f * fade), 1.0f * fade * m, 0.75f * fade * m, 0.40f * fade * m, 2.0f * fade);
      continue;
    }
    // Super bomb (Ancilla3A_BigBombExplosion): as Link's bomb, a flash fading
    // over the same phases 1-10, larger, and embers from each of its nine
    // explosions (drawn around their point, kSuperBombExplode_X/Y)
    if (ancilla_type[k] == 0x3a) {
      static const int8 kSuperX[9] = { 0, -16, 0, 16, -24, 24, -16, 0, 16 };
      static const int8 kSuperY[9] = { 0, -16, -24, -16, 0, 0, 16, 24, 16 };
      int phase = ancilla_item_to_link[k];
      if (phase < 1 || phase > 10)
        continue;
      float fade = 1.0f - (phase - 1) / 11.0f;
      float x = Ancilla_GetX(k) - cam_x + ext;
      float y = Ancilla_GetY(k) - cam_y;
      float m = dark ? 1.3f : 1.0f;
      AddFireLight(x, y, 110 * m * (0.6f + 0.4f * fade), 1.0f * fade * m, 0.75f * fade * m, 0.40f * fade * m, 2.0f * fade);
      for (int i = 1; i < 9 && g_hd_num_fire < kHdMaxFire; i++) {
        HdFire *f = &g_hd_fire[g_hd_num_fire++];
        f->x = x + kSuperX[i], f->y = y + kSuperY[i], f->strength = 1.5f * fade, f->dir = 0, f->low = g_fire_low;
      }
      continue;
    }
    if (!IsFireAncilla(ancilla_type[k], &radius))
      continue;
    // La Lanterna non fa bagliore dove e' gia' tutto illuminato (all'aperto,
    // stanze normali, stanze buie con le torce accese): solo nel buio
    if (ancilla_type[k] == 0x2f && (!dark || g_ambient >= 0.999f))
      continue;
    float x = Ancilla_GetX(k) + 8 - cam_x + ext;
    float y = Ancilla_GetY(k) + 8 - cam_y;
    radius *= 1.0f + 0.08f * sinf(t * 1.9f + k);
    if (dark)
      AddFireLight(x, y, radius * 1.3f, 1.2f, 0.95f, 0.65f, 0.6f);
    else
      AddFireLight(x, y, radius, 0.55f, 0.32f, 0.10f, 0.6f);
  }
  // The enemies' bombs going off (sprite 0x4a, sprite_C 2: the explosion of
  // a bomb with a fuse) light up and throw embers as Link's: the explosion
  // lasts sprite_delay_aux1 31 -> 0, the flash fades over it as Link's over
  // its phases 1-10. The blasts with no bomb (sprite_C 3,
  // Sprite_SpawnSuperficialBombBlast: Helmasaur's mask...) stay as they were
  for (int k = 0; k < 16; k++) {
    if (!sprite_state[k] || sprite_type[k] != 0x4a || sprite_C[k] != 2)
      continue;
    int d = sprite_delay_aux1[k];
    if (d < 4)
      continue;
    float fade = (d - 3) / 28.0f;
    if (fade > 1)
      fade = 1;
    g_fire_low = HdFx_UnderFloor(sprite_floor[k] != 0);
    float x = Sprite_GetX(k) + 8 - cam_x + ext;
    float y = Sprite_GetY(k) - sprite_z[k] + 8 - cam_y;
    float m = dark ? 1.3f : 1.0f;
    AddFireLight(x, y, 74 * m * (0.6f + 0.4f * fade), 1.0f * fade * m, 0.75f * fade * m, 0.40f * fade * m, 2.0f * fade);
  }
  g_fire_low = false;
  // Cespugli ed erba in fiamme (hd_burn.c): un po' di luce calda e le braci
  if (HdFx_OutdoorScene(mod)) {
    const HdBurnTile *tiles;
    int n = HdBurn_GetBurning(&tiles);
    // con il Medaglione della Fiamma le tile sono centinaia: una luce ogni
    // tanto basta
    int stride = n > 48 ? (n + 47) / 48 : 1;
    for (int i = 0; i < n; i += stride) {
      float age = tiles[i].age;
      float inten = (age < 10 ? age / 10.0f : 1.0f) * (age > kHdBurnTime - 20 ? (kHdBurnTime - age) / 20.0f : 1.0f);
      float x = tiles[i].x + 8 - cam_x + ext, y = tiles[i].y + 4 - cam_y;
      float flicker = 1.0f + 0.10f * sinf(t * 2.3f + tiles[i].seed);
      AddFireLight(x, y, 34 * sqrtf((float)stride) * inten * flicker, 0.40f * inten, 0.22f * inten, 0.06f * inten, 0.7f * inten);
    }
  }
}

// Light given by an enemy or a projectile: fire (warm, with embers), cold
// (blue), laser (red, no embers) or electric (blue white, flickering)
enum { kLitFire, kLitCold, kLitLaser, kLitElectric };
static bool SpriteLight(const HdShownSprite *s, float *radius, int *kind) {
  *kind = kLitFire;
  switch (s->type) {
  case 0x70: *radius = 34; return true;  // palla di fuoco del Re Helmasaur
  case 0x7e: case 0x7f: *radius = 64; return true;  // rotating fire bar (clockwise, counterclockwise)
  case 0x80: *radius = 30; return true;  // serpente di fuoco
  case 0x87: *radius = 30; return true;  // fiamma dei Kodongo
  case 0xcc: *radius = 48; return true;  // testa di fuoco di Trinexx
  case 0xcd: *radius = 48; *kind = kLitCold; return true;  // Trinexx's ice head
  case 0x7b: *radius = 36; *kind = kLitCold; return true;  // sfere di energia di Agahnim
  }
  // the rest depends on the state of the sprite: only the game's own sprites
  // (k < 0 = a copy from a neighbour area, HdWorld_ShownSprites)
  int k = s->k;
  if (k < 0)
    return false;
  switch (s->type) {
  case 0x55:
    // sprite_E 0 is the Zora itself; 0x54 the fireball of Zoras, Medusa
    // heads, 4-way shooters and Blind (Sprite_SpawnFireball); 20 the blue
    // energy balls (CreateSixBlueBalls)
    if (!sprite_E[k])
      return false;
    *radius = 30;
    if (sprite_E[k] == 20)
      *kind = kLitCold;
    return true;
  case 0xc9:
    // Ganon's fire bats: spiral (anim_clock 3), launched (4), trailer (5)
    if (sprite_anim_clock[k] < 3 || sprite_anim_clock[k] > 5)
      return false;
    *radius = 40;
    return true;
  case 0x95: case 0x96: case 0x97: case 0x98:
    // laser eyes: the beam (sprite_A), and the eye a little while it charges
    *kind = kLitLaser;
    if (sprite_A[k])
      return *radius = 30, true;
    if (sprite_ai_state[k] == 1)
      return *radius = 18, true;
    return false;
  case 0x61:
    // Beamos: the laser (sprite_C 1), and the eye a little while it charges
    *kind = kLitLaser;
    if (sprite_C[k] == 1)
      return *radius = 30, true;
    if (sprite_C[k] == 0 && sprite_ai_state[k] == 3 && sprite_delay_main[k])
      return *radius = 18, true;
    return false;
  case 0x2b:
    // the hobo's campfire under the bridge (sprite_subtype2 2; 0 is the
    // hobo, 1 his bubble, 3 the smoke): light, no embers; in daylight the
    // light is weak, the warm halo is hd_fx.c ApplyCampfireGlow
    if (sprite_subtype2[k] != 2)
      return false;
    *radius = 44;
    return true;
  case 0x89:  // Mothula's beam
    *kind = kLitLaser;
    *radius = 30;
    return true;
  case 0x23: case 0x24:
    // Bari: only while electrified (state 1 with the timer running)
    *kind = kLitElectric;
    if (sprite_ai_state[k] == 1 && sprite_delay_main[k])
      return *radius = 36, true;
    return false;
  case 0x0d:
    // Buzzblob: only while electrified (after a hit, sprite_delay_aux1)
    *kind = kLitElectric;
    if (sprite_delay_aux1[k])
      return *radius = 36, true;
    return false;
  }
  return false;
}

// Fire and ice drawn by the game as garnishes (small effects apart from the
// sprites, Garnish_ExecuteSingle): Ganon's floor flames (0x10) and the
// withering ones (0x11, dimmer as they shrink), Trinexx's fire breath
// (0x0e) and ice breath (0x0c, cold), the Fire Snake's tail (0x01). Same
// warm light as the fire sprites; embers only from Ganon's flames. The rings
// left behind by Mothula's beam (0x02) give the beam's red light, dimmer as
// they vanish: the sprite is only the first ring. The trails of the eye
// lasers stay unlit: there the beam itself already gives light
static void CollectGarnishLights(bool dark, int ext, int cam_x, int cam_y, float t) {
  float m = dark ? 1.3f : 1.0f;
  for (int k = 0; k < 30; k++) {
    int type = garnish_type[k];
    if (type != 0x01 && type != 0x02 && type != 0x0c && type != 0x0e && type != 0x10 && type != 0x11)
      continue;
    // drawn at (x, y - 16) from the camera (Garnish_ReturnIfPrepFails):
    // centre of the 16x16 picture, or of the 8x8 one (0x0e) / 16x8 one (0x11)
    // (Mothula's rings at (x, y), Garnish02_MothulaBeamTrail)
    float x = Garnish_GetX(k) + (type == 0x0e ? 4 : 8) - cam_x + ext;
    float y = Garnish_GetY(k) - (type == 0x0e || type == 0x11 ? 12 : 8) - cam_y;
    if (type == 0x02)
      y += 16;
    if (x < -64 || y < -64 || x > 2 * ext + 256 + 64 || y > 240 + 64)
      continue;
    float pulse = 1.0f + 0.10f * sinf(t * 2.3f + k * 1.7f);
    switch (type) {
    case 0x10:
      AddFireLight(x, y, 30 * pulse * m, 0.60f * m, 0.36f * m, 0.12f * m, 0.35f);
      break;
    case 0x11: {
      float a = garnish_countdown[k] / 8.0f;  // 8 -> 0 while it withers
      AddLight(x, y, 24 * pulse * m, 0.50f * a * m, 0.30f * a * m, 0.10f * a * m);
      break;
    }
    case 0x0e:
      AddLight(x, y, 20 * pulse * m, 0.55f * m, 0.32f * m, 0.10f * m);
      break;
    case 0x01:
      AddLight(x, y, 18 * pulse * m, 0.50f * m, 0.30f * m, 0.10f * m);
      break;
    case 0x02: {
      float a = garnish_countdown[k] / 16.0f;  // 16 -> 0 while the ring lasts
      AddLight(x, y, 30 * m, 0.45f * a * m, 0.12f * a * m, 0.15f * a * m);
      break;
    }
    case 0x0c: {
      float a = HdFx_Clamp01(garnish_countdown[k] / 32.0f);  // fades at the end
      AddLight(x, y, 26 * m, 0.28f * a * m, 0.38f * a * m, 0.70f * a * m);
      break;
    }
    }
  }
}

static void CollectSpriteLights(bool dark, int ext, int cam_x, int cam_y, float t) {
  // gli sprite del gioco e, col mondo continuo, quelli delle aree vicine
  // inquadrate (HdWorld_ShownSprites)
  static HdShownSprite shown[kHdMaxShown];
  int num_shown = HdWorld_ShownSprites(shown, kHdMaxShown);
  // one pass: fire sprites and fairies are different types, and lights and
  // fairies go to separate lists (each keeps its order)
  for (int i = 0; i < num_shown; i++) {
    const HdShownSprite *s = &shown[i];
    float radius;
    int kind;
    float x = s->x + 8 - cam_x + ext;
    float y = s->y + 8 - s->z - cam_y;
    // the sprite's own time: it stops when the game freezes the sprite
    // (stairs, transitions; hd_fx.c HdFx_SpriteClock)
    float st = s->k >= 0 ? HdFx_SpriteClock(s->k) * 0.21f : t;
    if (SpriteLight(s, &radius, &kind)) {
      float m = dark ? 1.3f : 1.0f;
      if (kind == kLitElectric) {
        // flickers with the picture the sprite shows, so a frozen sprite
        // keeps the light of its frozen picture: the Bari's electric picture
        // (sprite_graphics 2, or 5 when small, Sprite_23_RedBari), the
        // Buzzblob's flash colors (sprite_delay_aux1 >> 1 even); with
        // "Meno flash GBA" it stays on at full strength while the charge lasts
        if (!(enhanced_features0 & kFeatures0_DimFlashesGba)) {
          int k = s->k;
          bool on = s->type == 0x0d ? !(sprite_delay_aux1[k] >> 1 & 1) :
                                      sprite_graphics[k] == (sprite_C[k] ? 5 : 2);
          m *= on ? 1.0f : 0.55f;
        }
        if (s->type == 0x23)  // red Bari: a clearly red light
          AddLight(x, y, radius * m, 0.95f * m, 0.18f * m, 0.10f * m);
        else if (s->type == 0x0d)  // Buzzblob: yellow, an electric current
          AddLight(x, y, radius * m, 0.70f * m, 0.62f * m, 0.16f * m);
        else
          AddLight(x, y, radius * m, 0.45f * m, 0.60f * m, 0.95f * m);
        continue;
      }
      radius *= 1.0f + 0.08f * sinf(st * 2.1f + (s->k >= 0 ? s->k : i));
      if (s->type == 0x2b) {
        // the hobo's campfire: the light from the base of the flame, in the
        // middle of the logs (a 16x16 background block, as in hd_fx.c
        // ApplyCampfireGlow), and no embers: the game draws its own smoke
        x = (float)(((s->x + 4) & ~15) + 8 - cam_x + ext);
        y = (float)(((s->y + 8) & ~15) + 5 - cam_y);
        // flickering with the flame (hd_fx.c), not on its own
        float p = s->k >= 0 ? HdFx_CampfirePulse(s->k) : 1.0f;
        float r = 44 * (0.9f + 0.1f * p) * m;
        AddLight(x, y, r, 0.60f * p * m, 0.36f * p * m, 0.12f * p * m);
        continue;
      }
      if (kind == kLitCold)
        AddLight(x, y, radius * m, 0.30f * m, 0.40f * m, 0.75f * m);
      else if (kind == kLitLaser)
        AddLight(x, y, radius * m, 0.80f * m, 0.22f * m, 0.26f * m);
      else
        AddFireLight(x, y, radius * m, 0.60f * m, 0.36f * m, 0.12f * m, 0.6f);
      continue;
    }
    // Fate: un bagliore appena piu' piccolo dello sprite che pulsa come le torce
    // (stessa formula: intensita' e grandezza insieme, due onde sovrapposte)
    // 0xe3 fata piccola, 0xc8 grande fata (non la sua nuvola che cura Link,
    // stesso tipo con sprite_head_dir 1)
    bool big = s->type == 0xc8 && !s->head_dir;
    // Poe (0x19, Village of Outcasts): a red glow from their lantern's flame
    // (a violet one turned pale green on the grass), smaller than the small
    // fairy's and with a slow breath instead of the flicker
    if (s->type == 0x19) {
      if (g_num_fairies < kMaxFairies) {
        g_fairy_x[g_num_fairies] = x, g_fairy_y[g_num_fairies] = y;
        g_fairy_r[g_num_fairies] = 7.0f;
        g_fairy_box[g_num_fairies] = 10;
        g_fairy_c[g_num_fairies] = kGhostGlowColor;
        g_fairy_lantern[g_num_fairies] = true;
        g_fairy_gain[g_num_fairies] = 0;
        g_fairy_m[g_num_fairies++] = 0.8f + 0.15f * sinf(st * 0.25f + (s->k >= 0 ? s->k : i) * 1.3f);
      }
      continue;
    }
    // Anti-fairies (0x15, 0x77, and 0x82 the group that turns into them): a
    // steady glow of radius 24 that makes the floor 25% brighter next to the
    // sprite (30% at the centre) with the same tint (both measured on photos from the user)
    if (s->type == 0x15 || s->type == 0x77 || s->type == 0x82) {
      if (g_num_fairies < kMaxFairies) {
        g_fairy_x[g_num_fairies] = x, g_fairy_y[g_num_fairies] = y;
        g_fairy_r[g_num_fairies] = 24.0f;
        g_fairy_box[g_num_fairies] = 8;
        g_fairy_c[g_num_fairies] = 0;
        g_fairy_lantern[g_num_fairies] = false;
        g_fairy_gain[g_num_fairies] = 0.30f;
        g_fairy_m[g_num_fairies++] = 1.0f;
      }
      continue;
    }
    if (s->type != 0xe3 && !big)
      continue;
    float pulse = FlamePulse(st * 0.5f, (s->k >= 0 ? s->k : i) * 1.7f);
    if (g_num_fairies < kMaxFairies) {
      g_fairy_x[g_num_fairies] = x, g_fairy_y[g_num_fairies] = y;
      g_fairy_r[g_num_fairies] = big ? 24.0f : 9.0f;
      g_fairy_box[g_num_fairies] = big ? 11 : 6;
      g_fairy_c[g_num_fairies] = kFairyGlowColor;
      g_fairy_lantern[g_num_fairies] = false;
      g_fairy_gain[g_num_fairies] = 0;
      g_fairy_m[g_num_fairies++] = pulse;
    }
  }
  // Regina delle fate (Cascata dei Desideri, Stagno della Felicita') e fata
  // grassa della Piramide: sprite 0x72 con sprite_B (con anche sprite_A sono
  // le scintille). Compare e scompare con la palette 5 degli sprite
  // (PaletteFilter_SP5F): l'alone si accende e si spegne con lei
  for (int k = 0; k < 16; k++) {
    if (!sprite_state[k] || sprite_type[k] != 0x72 || !sprite_B[k] || sprite_A[k] ||
        g_num_fairies >= kMaxFairies)
      continue;
    int now = 0, full = 0;
    for (int i = 1; i < 8; i++) {
      uint16 a = main_palette_buffer[0xd0 + i], b = aux_palette_buffer[0xd0 + i];
      now += (a & 31) + (a >> 5 & 31) + (a >> 10 & 31);
      full += (b & 31) + (b >> 5 & 31) + (b >> 10 & 31);
    }
    float shown = full ? (float)now / full : 1.0f;
    if (shown > 1.0f) shown = 1.0f;
    if (shown < 0.05f)
      continue;
    // alone grande: un respiro lento (un ciclo in circa 150 fotogrammi), senza
    // l'onda veloce delle fate piccole che su questo raggio lampeggiava
    float pulse = 0.88f + 0.10f * sinf(t * 0.2f);  // t = fotogrammi * 0.21
    // disegno di 32x40 (48 alto per la fata grassa) dall'angolo dello sprite
    g_fairy_x[g_num_fairies] = Sprite_GetX(k) + 16 - cam_x + ext;
    g_fairy_y[g_num_fairies] = Sprite_GetY(k) + 22 - (int8)sprite_z[k] - cam_y;
    g_fairy_r[g_num_fairies] = 34.0f;
    g_fairy_box[g_num_fairies] = 14;
    g_fairy_c[g_num_fairies] = kFairyGlowColor;
    g_fairy_lantern[g_num_fairies] = false;
    g_fairy_gain[g_num_fairies] = 0;
    g_fairy_m[g_num_fairies++] = pulse * shown;
  }
}

// Lava (per esempio nella Rocca Tartaruga): sono tile animati del fondale (i
// caratteri 0x1B0-0x1CF contengono acqua o lava a seconda del labirinto, piu' le
// fiamme delle torce). Si considerano lava quelli la cui grafica e' rosso-
// arancio e si aggiunge un alone ogni due tile. L'alone sta sopra la lava:
// sui tile al bordo della pozza e' piu' piccolo e spostato verso l'interno,
// cosi' non illumina i muri e i pavimenti intorno.
// Tile gia' riconosciuti come lava o fiamma nella stanza attuale (un bit per
// tile, BG2 e BG1). Le fiamme e la lava sono animate e in alcuni fotogrammi
// dell'animazione i punti guardati sono trasparenti o poco rossi: un tile
// riconosciuto resta tale finche' Link e' nella stanza, cosi' la luce non lampeggia
static uint8 g_lava_known[2][64 * 64 / 8];
static int g_lava_room = -1;

static bool IsLavaCell(const uint16 *tm, int row, int col, int ox, int oy) {
  if (row < 0 || col < 0 || row >= 64 || col >= 64)
    return false;
  int ch = tm[row * 64 + col] & 0x3ff;
  if (ch < 0x1b0 || ch > 0x1cf || !InRoomView(ox + col * 8 + 4, oy + row * 8 + 4))
    return false;
  if (HdFx_DungWarpAt(ox + col * 8 + 4, oy + row * 8 + 4))
    return false;  // warp tile: it has its own glow (hd_fx.c ApplyPortals)
  uint8 *known = &g_lava_known[tm == dung_bg1][(row * 64 + col) >> 3];
  uint8 bit = 1 << (col & 7);
  if (*known & bit)
    return true;
  // Il colore si legge dalla grafica del tile in VRAM con la sua palette, non
  // dallo schermo: cosi' la lava e le fiamme si trovano in tutta la stanza fin
  // dall'ingresso, anche fuori dalla vista, e fate o nemici rossi sopra
  // l'acqua non contano. Cinque punti del tile (simmetrici: il ribaltamento
  // non conta), decide la maggioranza di quelli non trasparenti.
  Ppu *ppu = g_zenv.ppu;
  uint16 e = tm[row * 64 + col];
  int ta = ppu->bgLayer[tm == dung_bg1 ? 0 : 1].tileAdr + ch * 16, pal = (e >> 10 & 7) * 16;
  static const int8 kPts[5][2] = { {4,4},{1,1},{6,1},{1,6},{6,6} };
  int seen = 0, red = 0;
  for (int i = 0; i < 5; i++) {
    int px = kPts[i][0], py = kPts[i][1];
    int v = HdFx_Pixel4bpp(ppu->vram[(ta + py) & 0x7fff], ppu->vram[(ta + py + 8) & 0x7fff], 7 - px);
    if (!v)
      continue;
    uint16 c = HdFx_RealBg(ppu->cgram, pal + v);
    int r = (c & 31) << 3, g = (c >> 5 & 31) << 3, b = (c >> 10 & 31) << 3;
    seen++;
    red += HdFx_IsLavaRgb(r, g, b);  // rosso-arancio: lava (non acqua o altro)
  }
  if (!seen || red * 2 <= seen)
    return false;
  *known |= bit;
  return true;
}

// Lava visibile sullo schermo nei due tile a partire da (sx-4, sy-4). Gli
// sprite non contano (Link su un tubo sopra la lava coperta la faceva
// accendere e spegnere mentre camminava). Si ricorda per la stanza: una
// cella vista rossa resta visibile (anche nei fotogrammi scuri
// dell'animazione), una mai vista rossa e' coperta; non ancora vista (fuori
// dallo schermo o sotto uno sprite) fa luce
static uint8 g_lava_vis[2][64 * 64];  // 0 non vista, 1 visibile, 2 coperta

static bool LavaShows(const uint8 *pixels, int pitch, int width, int height, int sx, int sy,
                      int layer, int row, int col) {
  static const int8 kPts[5][2] = { {4,4},{0,0},{12,0},{0,12},{12,12} };
  uint8 *vis = &g_lava_vis[layer][row * 64 + col];
  if (*vis == 1)
    return true;
  bool seen = false;
  for (int i = 0; i < 5; i++) {
    int x = sx - 4 + kPts[i][0] + 2, y = sy - 4 + kPts[i][1] + 2;
    if (x < 0 || y < 0 || x >= width || y >= height)
      continue;
    uint32 c = ((const uint32 *)(pixels + y * pitch))[x];
    if (HdFx_IsHudOrSprite(c))
      continue;
    seen = true;
    if (HdFx_IsLavaRgb(c >> 16 & 255, c >> 8 & 255, c & 255)) {
      *vis = 1;
      return true;
    }
  }
  if (seen)
    *vis = 2;
  return *vis != 2;
}

// Pools of up to this many cells (two tiles apart) are fires, not lakes
enum { kSmallLavaPool = 4 };

// Torches and braziers already have their glow (room pixels)
static bool NearDecor(int x, int y) {
  for (int i = 0; i < g_num_decor; i++)
    if (abs(g_decor[i].x - x) < 16 && abs(g_decor[i].y - y) < 16)
      return true;
  return false;
}

static void CollectLavaLights(const uint8 *pixels, int pitch, int width, int height,
                              bool dark, int ext, int cam_x, int cam_y, float t) {
  // origine della stanza caricata (le caselle lette sono sue)
  int room = HdFx_LoadedRoom();
  int ox, oy;
  HdFx_RoomOrigin(room, &ox, &oy);
  if (g_lava_room != room) {
    g_lava_room = room;
    memset(g_lava_known, 0, sizeof(g_lava_known));
    memset(g_lava_vis, 0, sizeof(g_lava_vis));
  }
  static const int8 kDir[8][2] = { {-1,-1},{0,-1},{1,-1},{-1,0},{1,0},{-1,1},{0,1},{1,1} };
  for (int layer = 0; layer < 2; layer++) {
    const uint16 *tm = layer ? dung_bg1 : dung_bg2;
    // Lava on the grid of every other tile, and its pools (touching at two
    // tiles of distance, as the neighbours below). A small pool (the smithy's
    // forge, a brazier) is a fire, not a lake: the lights of a lake shrink at
    // its edges, and a pool that is all edge gave almost no light
    static uint8 is_lava[32][32], pool_of[32][32];
    static uint16 stack[32 * 32];
    static int pool_n[256], pool_x[256], pool_y[256];
    static bool pool_shows[256];
    int num_pools = 0;
    for (int r = 0; r < 32; r++)
      for (int c = 0; c < 32; c++)
        is_lava[r][c] = IsLavaCell(tm, r * 2, c * 2, ox, oy), pool_of[r][c] = 0xff;
    for (int r = 0; r < 32; r++) {
      for (int c = 0; c < 32; c++) {
        if (!is_lava[r][c] || pool_of[r][c] != 0xff || num_pools >= 255)
          continue;
        int p = num_pools++, sp = 0;
        pool_n[p] = pool_x[p] = pool_y[p] = 0;
        pool_of[r][c] = p, stack[sp++] = r * 32 + c;
        while (sp) {
          int cell = stack[--sp], cr = cell >> 5, cc = cell & 31;
          pool_n[p]++, pool_x[p] += cc, pool_y[p] += cr;
          for (int k = 0; k < 8; k++) {
            int nr = cr + kDir[k][1], nc = cc + kDir[k][0];
            if (nr >= 0 && nc >= 0 && nr < 32 && nc < 32 && is_lava[nr][nc] && pool_of[nr][nc] == 0xff)
              pool_of[nr][nc] = p, stack[sp++] = nr * 32 + nc;
          }
        }
        pool_shows[p] = false;
      }
    }
    for (int row = 0; row < 64; row += 2) {
      for (int col = 0; col < 64; col += 2) {
        if (!is_lava[row >> 1][col >> 1])
          continue;
        int sx = ox + col * 8 + 4 - cam_x + ext, sy = oy + row * 8 + 4 - cam_y;
        // solo vicino allo schermo: in alcune stanze (Rocca Tartaruga) la lava
        // riempie tutta la mappa 64x64 e le prime file esaurivano le luci e le
        // sorgenti delle braci (braci solo a nord, lava piu' scura in basso)
        if (sx < -40 || sx > width + 40 || sy < -40 || sy > height + 40)
          continue;
        // lava coperta (tubi, pedane, muri del piano di sopra): nessuno dei
        // punti visibili e' rosso-arancio
        if (!LavaShows(pixels, pitch, width, height, sx, sy, layer, row, col))
          continue;
        int pool = pool_of[row >> 1][col >> 1];
        if (pool != 0xff && pool_n[pool] <= kSmallLavaPool) {
          pool_shows[pool] = true;  // one light for the whole pool, below
          continue;
        }
        // vicini a due tile di distanza: quanti sono lava e da che parte
        int n = 0, dx = 0, dy = 0;
        for (int k = 0; k < 8; k++) {
          int nr = (row >> 1) + kDir[k][1], nc = (col >> 1) + kDir[k][0];
          if (nr >= 0 && nc >= 0 && nr < 32 && nc < 32 && is_lava[nr][nc])
            n++, dx += kDir[k][0], dy += kDir[k][1];
        }
        float inner = n / 8.0f;  // 1 in mezzo alla pozza, meno sul bordo
        // Le fiamme di torce e bracieri hanno gia' il loro alone
        if (NearDecor(col * 8 + 4, row * 8 + 4))
          continue;
        float pulse = 0.85f + 0.15f * sinf(t * 0.9f + (col + row) * 0.6f);
        // le luci a due tile di distanza si sommano (circa quattro per punto)
        float m = (dark ? 1.4f : 1.0f) * (0.35f + 0.65f * inner);
        float lx = sx + 4 + (n ? dx * 8.0f / n : 0), ly = sy + 4 + (n ? dy * 8.0f / n : 0);
        AddFireLight(lx, ly, 26 * (0.5f + 0.5f * inner) * (dark ? 1.4f : 1.0f),
                     0.26f * pulse * m, 0.12f * pulse * m, 0.03f * pulse * m, 0.25f);
      }
    }
    // Small pools: the light of a torch from their middle, larger with the
    // pool (a single cell is a flame not found among the torches, for
    // example the braziers of the old man's house on Death Mountain)
    for (int p = 0; p < num_pools; p++) {
      if (!pool_shows[p])
        continue;
      int cx = pool_x[p] * 16 / pool_n[p] + 8, cy = pool_y[p] * 16 / pool_n[p] + 8;
      if (NearDecor(cx, cy))
        continue;
      float pulse = FlamePulse(t * 0.5f, ((cx >> 3) * 7 + (cy >> 3) * 13) * 0.1f);
      TorchLightSized(ox + cx - cam_x + ext, oy + cy - cam_y, pulse, dark, 0, 1.0f + 0.25f * (pool_n[p] - 1));
    }
  }
}

void HdLight_BeforeRender(Ppu *ppu) {
  g_dark_override = false;
  int mod;
  if (!g_config.dynamic_light)
    return;
  // Uscendo da una stanza buia illuminata del tutto (Module0F) il buio del
  // gioco tornerebbe per la durata della dissolvenza: resta sospeso
  bool leaving_lit = main_module_index == 15 && g_lit_dark_room && dung_want_lights_out;
  if (!leaving_lit && (!HdFx_InGameplay(&mod) || !RoomLooksDark(mod) || PitchBlackRoom(true)))
    return;
  // Si sospende il buio originale: sottrazione del colore fisso e cono della
  // Lanterna (BG1 sullo schermo secondario). Lo sostituisce HdLight_Apply.
  g_dark_override = true;
  g_saved_fixed[0] = ppu->fixedColorR, g_saved_fixed[1] = ppu->fixedColorG, g_saved_fixed[2] = ppu->fixedColorB;
  g_saved_sub_enabled = ppu->screenEnabled[1];
  ppu->fixedColorR = ppu->fixedColorG = ppu->fixedColorB = 0;
  ppu->screenEnabled[1] &= ~1;
}

void HdLight_AfterRender(Ppu *ppu) {
  if (!g_dark_override)
    return;
  ppu->fixedColorR = g_saved_fixed[0], ppu->fixedColorG = g_saved_fixed[1], ppu->fixedColorB = g_saved_fixed[2];
  ppu->screenEnabled[1] = g_saved_sub_enabled;
}

// The room left is drawn again with its own layer settings during the fast
// transitions (hd_trans.c, OldLayersApply): they brought back the game's
// darkness, and leaving a dark room the Lantern cone of the game showed in
// place of the dynamic light. Suspended there too, as in HdLight_BeforeRender
void HdLight_SuspendDark(Ppu *ppu) {
  if (!g_dark_override)
    return;
  ppu->fixedColorR = ppu->fixedColorG = ppu->fixedColorB = 0;
  ppu->screenEnabled[1] &= ~1;
}

// Bagliore delle fate: alone rosa chiaro solo sullo sfondo attorno alla fata
// (i pixel degli sprite, livello 4 e 6, restano con i loro colori), raggio fino
// a 9 pixel (24 per la grande fata), che cresce e cala con la pulsazione
static void ApplyFairyGlow(uint8 *pixels, int pitch, int width, int height) {
  for (int i = 0; i < g_num_fairies; i++) {
    int cx = (int)g_fairy_x[i], cy = (int)g_fairy_y[i];
    float m = g_fairy_m[i];
    int kRadius = (int)g_fairy_r[i] + 1, box = g_fairy_box[i];
    float rad = g_fairy_r[i] * m, inv_r2 = 1.0f / (rad * rad);
    // l'alone grande, piu' esteso, e' appena meno intenso al centro
    float peak = box > 6 && !g_fairy_lantern[i] ? m * 0.9f : m;
    if (g_fairy_lantern[i]) {
      // the red sprite pixels near the sprite: the flame (none: hidden)
      int n = 0, sx = 0, sy = 0;
      for (int y = cy - box; y <= cy + box; y++) {
        if (y < 0 || y >= height)
          continue;
        const uint32 *row = (const uint32 *)(pixels + y * pitch);
        for (int x = cx - box; x <= cx + box; x++) {
          if (x < 0 || x >= width)
            continue;
          uint32 c = row[x];
          if (((c >> 24) == 4 || (c >> 24) == 6) && (c >> 16 & 0xff) > 180 && (c >> 8 & 0xff) < 120)
            n++, sx += x, sy += y;
        }
      }
      if (n < 3)
        continue;
      cx = sx / n, cy = sy / n;
    } else {
      // solo se la fata si vede: nascosta (per esempio sotto la chioma di un
      // albero, che il gioco disegna sopra gli sprite) non fa luce
      int seen = 0;
      for (int y = cy - box; y <= cy + box; y++) {
        if (y < 0 || y >= height)
          continue;
        const uint32 *row = (const uint32 *)(pixels + y * pitch);
        for (int x = cx - box; x <= cx + box; x++)
          if (x >= 0 && x < width && ((row[x] >> 24) == 4 || (row[x] >> 24) == 6))
            seen++;
      }
      if (seen < (box > 6 ? 40 : 12))
        continue;
    }
    for (int y = cy - kRadius; y <= cy + kRadius; y++) {
      if (y < 0 || y >= height)
        continue;
      uint32 *row = (uint32 *)(pixels + y * pitch);
      for (int x = cx - kRadius; x <= cx + kRadius; x++) {
        if (x < 0 || x >= width || HdFx_IsHudOrSprite(row[x]))
          continue;  // non sull'HUD e non sugli sprite
        float d2 = (float)((x - cx) * (x - cx) + (y - cy) * (y - cy)) * inv_r2;
        if (d2 >= 1.0f)
          continue;
        if (g_fairy_gain[i] > 0) {
          // multiplied; on very dark pixels (a dark room) a little white is
          // added too, or the glow would not be seen on black
          float a = 1.0f - d2, k = 1.0f + g_fairy_gain[i] * a;
          uint32 p = row[x];
          int pr = p >> 16 & 0xff, pg = p >> 8 & 0xff, pb = p & 0xff;
          float dark = 1.0f - (pr + pg + pb) * (1.0f / (3 * 48));
          float add = dark > 0 ? 36.0f * a * dark : 0;
          row[x] = (p & 0xff000000) | HdFx_ClampByte((int)(pr * k + add)) << 16 |
                   HdFx_ClampByte((int)(pg * k + add)) << 8 | HdFx_ClampByte((int)(pb * k + add));
          continue;
        }
        float a = (1.0f - d2) * peak;
        uint32 c = g_fairy_c[i];
        row[x] = HdFx_AddRgb(row[x], c >> 16 & 0xff, c >> 8 & 0xff, c & 0xff, a);
      }
    }
  }
}

// L'alone delle fate va dopo l'acqua HD (hd_water.c): fatto prima, sui pixel
// schiariti l'acqua HD non si disegnava e si vedeva quella del gioco
void HdLight_FairyGlow(uint8 *pixels, int pitch, int width, int height) {
  if (g_config.dynamic_light)
    ApplyFairyGlow(pixels, pitch, width, height);
  g_num_fairies = 0;
}

// Fata che fa rialzare Link dopo la morte (Module12, fasi 11-13): e' l'ancilla
// 0 (RevivalFairy_Main, ancilla.c), non uno sprite, e nel modulo 18 le luci
// non si calcolano. Si aggiunge da sola all'elenco delle fate
static void CollectRevivalFairy(int width, int bias_x, int bias_y) {
  if (main_module_index != 18 || submodule_index < 11 || submodule_index > 13 ||
      ancilla_step[0] > 2 || g_num_fairies >= kMaxFairies)
    return;
  int ext = (width - 256) / 2;
  int cam_x = BG2HOFS_copy2 + bias_x, cam_y = BG2VOFS_copy2 + bias_y;
  g_fairy_x[g_num_fairies] = Ancilla_GetX(0) + 8 - cam_x + ext;
  g_fairy_y[g_num_fairies] = Ancilla_GetY(0) + 8 - (int8)ancilla_z[0] - cam_y;
  // sprite da 16x16, piu' grande della fata 0xe3: con raggio 9 l'alone
  // restava quasi tutto sotto la fata
  g_fairy_r[g_num_fairies] = 16.0f;
  g_fairy_box[g_num_fairies] = 6;
  g_fairy_c[g_num_fairies] = kFairyGlowColor;
  g_fairy_lantern[g_num_fairies] = false;
  g_fairy_gain[g_num_fairies] = 0;
  g_fairy_m[g_num_fairies++] = FlamePulse(g_fx_frames * 0.21f * 0.5f, 0.0f);
}

void HdLight_Apply(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y) {
  int mod;
  // game frames since the last draw (HdFx_GameSteps: turbo)
  static uint8 ambient_frame;
  int steps = HdFx_GameSteps(&ambient_frame);
  if (g_config.dynamic_light)
    CollectRevivalFairy(width, bias_x, bias_y);
  g_hd_num_fire = 0;
  g_hd_light_sub = 0;
  g_factor_valid = false;
  if (!HdFx_InGameplay(&mod) || (!g_config.dynamic_light && !g_config.fx_heat)) {
    g_ambient = 1.0f;
    g_ambient_sub = 0.0f;
    g_ambient_place = -1;
    return;
  }
  // screen frame and camera, the same for every light of the frame
  int ext = (width - 256) / 2;
  int cam_x = BG2HOFS_copy2 + bias_x, cam_y = BG2VOFS_copy2 + bias_y;
  float t = g_fx_frames * 0.21f;
  bool dark = IsDarkRoom(mod);
  bool hold_old = FadeHoldsOldRoom();
  if (hold_old)
    dark = g_fade_dark;
  else
    g_fade_dark = dark;
  // Dark rooms are completely dark, as in the game: only the Lantern and the
  // flames light them (hdr_dungeon_dark_with_lantern = the game draws the
  // Lantern cone, it is not a darker kind of room)
  float dark_ambient = 0.0f;
  // passaggio fra le stanze: vale il piu' buio visto (g_dark_hold, sopra)
  bool passing = HdFx_DungeonPassing();
  if (passing) {
    if (dark_ambient < g_dark_hold)
      g_dark_hold = dark_ambient;
    dark_ambient = g_dark_hold;
  } else {
    g_dark_hold = dark_ambient;
  }
  // Luce ambiente desiderata
  float target = 1.0f, target_sub = 0.0f;
  // lightable torches, read once (CountTorches and CollectLights)
  uint16 torch_mask = dark || mod == 7 ? GetTorchMask() : 0;
  if (dark) {
    int total, lit;
    CountTorches(torch_mask, &total, &lit);
    // Only lightable torches can light the room completely; the darkness
    // follows the game's count, always-lit torches (object 0x20) included: a
    // room with just those keeps the game's darkness (the Death Mountain cave
    // 0xE4 with its two braziers was fully lit)
    bool all_lit = total > 0 && lit >= total;
    lit = dung_num_lit_torches;
    // Come nel gioco ogni torcia accesa, fino a 3, schiarisce un po' tutta la
    // stanza (colore fisso sottratto 31, 8, 4, 0: kLitTorchesColorPlus). In una
    // stanza con meno di 3 torce accenderle tutte la illumina del tutto.
    static const float kTorchAmbient[4] = { 0.0f, 0.40f, 0.70f, 1.0f };
    static const float kTorchSub[4] = { 0.0f, 100.0f, 50.0f, 0.0f };
    target = kTorchAmbient[lit < 3 ? lit : 3];
    target_sub = kTorchSub[lit < 3 ? lit : 3];
    if (all_lit)
      target = 1.0f, target_sub = 0.0f;
    // GBA minor fixes: the GBA's light, the room multiplied by 1 - fixed / 16
    // (50% with one torch, 75% with two, 7/8 in room 0x55), no contrast, and
    // only the third torch lights it completely, as on GBA
    if (enhanced_features0 & kFeatures0_GbaMinorFixes) {
      target = 1.0f - IntMin(Dungeon_LitTorchesColor(lit < 3 ? lit : 3), 16) / 16.0f;
      target_sub = 0.0f;
    }
    if (target < dark_ambient)
      target = dark_ambient;
  } else if (mod == 7) {
    target = 0.86f;  // labirinti: un po' piu' scuri
  }
  // Transizione morbida (circa un secondo per accendere tutta la stanza)
  // solo dentro la stessa stanza, accendendo le torce: entrando in una stanza
  // o in una grotta la luce e' subito quella giusta (una stanza buia parte buia)
  int place = mod == 7 ? dungeon_room_index : -2;
  if (hold_old) {
    target = g_ambient, target_sub = g_ambient_sub;
    place = g_ambient_place;
  }
  if (place != g_ambient_place) {
    g_ambient_place = place;
    g_ambient = target;
    g_ambient_sub = target_sub;
    g_snap_pending = passing;
  }
  // nella stanza nuova la luce e' subito quella giusta, anche durante il passaggio
  if (g_snap_pending) {
    g_snap_pending = passing;
    g_ambient = target;
    g_ambient_sub = target_sub;
  }
  // 6% of the way per game frame
  float approach = steps == 1 ? 0.06f : 1.0f - powf(0.94f, (float)steps);
  g_ambient += (target - g_ambient) * approach;
  if (fabsf(target - g_ambient) < 0.003f)
    g_ambient = target;
  g_ambient_sub += (target_sub - g_ambient_sub) * approach;
  if (fabsf(target_sub - g_ambient_sub) < 0.5f)
    g_ambient_sub = target_sub;
  g_lit_dark_room = dark && g_ambient >= 0.999f && g_ambient_sub == 0.0f;

  CollectLights(pixels, pitch, height, mod, dark, width, torch_mask, ext, cam_x, cam_y, t);
  CollectSpriteLights(dark, ext, cam_x, cam_y, t);
  CollectGarnishLights(dark, ext, cam_x, cam_y, t);
  if (mod == 7 && HdFx_PlaceLightsShow() && !g_old_room_tiles) {
    KeepBegin();
    CollectLavaLights(pixels, pitch, width, height, dark, ext, cam_x, cam_y, t);
    if (submodule_index == 0)
      KeepEnd((float)(cam_x - ext), (float)cam_y);  // the room's lava and braziers, kept too
  }
  if (!g_config.dynamic_light) {
    g_ambient = 1.0f;
    g_ambient_sub = 0.0f;
    // switched on again (options menu): the room's light at once, not
    // approached from full light
    g_ambient_place = -1;
    return;  // servivano solo le sorgenti delle braci
  }
  // all black as in the game (HdLight_BeforeRender keeps its darkness); the
  // first torch lit then brightens the room from black
  if (PitchBlackRoom(dark)) {
    g_ambient = 0.0f, g_ambient_sub = 0.0f;
    g_lit_dark_room = false;
    return;
  }
  if (g_ambient >= 0.999f && g_ambient_sub == 0.0f && g_num_lights == 0)
    return;

  // moltiplicazione in piu' che accompagna la sottrazione del contrasto: con una
  // torcia (sub 100) un colore 100 diventa 25 e uno 140 diventa 75
  float extra = g_ambient_sub * (0.85f / 100.0f);
  int sub = (int)(g_ambient_sub + 0.5f);
  g_hd_light_sub = sub;
  int n = width * height;
  if (n * 3 > g_factor_cap) {
    free(g_factor);
    g_factor = malloc(sizeof(float) * n * 3);
    g_factor_cap = g_factor ? n * 3 : 0;
    if (!g_factor)
      return;
  }
  for (int i = 0; i < n * 3; i++)
    g_factor[i] = g_ambient + extra;
  // A stanza illuminata le fiamme fanno solo un alone leggero
  float light_scale = 1.0f;
  // the Lantern fades out completely as the torches light the room: with the
  // room fully lit it gives no light at all
  float lamp_scale = 1.0f;
  if (dark) {
    float k = (g_ambient - dark_ambient) / (1.0f - dark_ambient);
    k = k < 0 ? 0 : k > 1 ? 1 : k;
    light_scale = 1.0f - k * 0.75f;
    lamp_scale = g_lit_dark_room ? 0.0f : 1.0f - k;
    // GBA minor fixes: the Lantern stays until the torches light the room
    // completely (g_lit_dark_room) and, as the GBA cone, takes the room from
    // its darkness to full light: the centre always at full light (never
    // brighter), the ring partly (g_lamp_lerp, used when applying)
    if (enhanced_features0 & kFeatures0_GbaMinorFixes)
      lamp_scale = g_lit_dark_room ? 0.0f : 1.0f;
  }
  // Nelle stanze buie la luce resta nella stanza (512x512 nel mondo) al centro
  // dello schermo, come il cono della Lanterna del gioco: passando da una porta
  // le fasce dello schermo largo mostrano gia' la stanza vicina, che la luce
  // illuminava (si vedeva un pezzo dell'altra stanza)
  int box_x0 = 0, box_y0 = 0, box_x1 = width - 1, box_y1 = height - 1;
  if (dark) {
    int rx = (cam_x + 128) & ~511, ry = (cam_y + 112) & ~511;
    box_x0 = IntMax(rx - cam_x + ext, 0), box_x1 = IntMin(rx + 511 - cam_x + ext, width - 1);
    box_y0 = IntMax(ry - cam_y, 0), box_y1 = IntMin(ry + 511 - cam_y, height - 1);
  }
  for (int li = 0; li < g_num_lights; li++) {
    Light *l = &g_lights[li];
    int x0 = (int)(l->x - l->radius), x1 = (int)(l->x + l->radius);
    int y0 = (int)(l->y - l->radius), y1 = (int)(l->y + l->radius);
    if (x0 < box_x0) x0 = box_x0;
    if (y0 < box_y0) y0 = box_y0;
    if (x1 > box_x1) x1 = box_x1;
    if (y1 > box_y1) y1 = box_y1;
    float inv_r2 = 1.0f / (l->radius * l->radius);
    for (int y = y0; y <= y1; y++) {
      float dy = y - l->y;
      float *f = g_factor + (y * width + x0) * 3;
      for (int x = x0; x <= x1; x++, f += 3) {
        float dx = x - l->x;
        float d2 = (dx * dx + dy * dy) * inv_r2;
        if (d2 >= 1.0f)
          continue;
        float a = (1.0f - d2);
        a = a * a * light_scale;  // bordo morbido
        f[0] += l->r * a, f[1] += l->g * a, f[2] += l->b * a;
      }
    }
  }
  // the Lantern (with a light flicker): a circle around Link. Neutral as in
  // the game (the cone only takes the dark away): a warm tint would change the
  // room's colours, which come back when a torch lights the whole room
  g_lamp_valid = false;
  g_lamp_lerp = 0.0f;
  float link_x = link_x_coord + g_trans_link_dx + 8 - cam_x + ext;
  if (dark && lamp_scale > 0.0f && BuildLanternLight(width, height, link_x, link_y_coord + g_trans_link_dy + 12 - cam_y)) {
    g_lamp_valid = true;
    float fl = (1.0f + 0.03f * sinf(t * 1.3f)) * lamp_scale;
    float cr = fl, cg = fl, cb = fl;
    if (enhanced_features0 & kFeatures0_GbaMinorFixes)
      g_lamp_lerp = fl > 1.0f ? 1.0f : fl;  // applied in LitPixel, not added
    else for (int i = 0; i < n; i++) {
      float v = g_lamp[i];
      if (v > 0)
        g_factor[i * 3] += cr * v, g_factor[i * 3 + 1] += cg * v, g_factor[i * 3 + 2] += cb * v;
    }
  }
  g_factor_valid = true;
  g_factor_w = width, g_factor_sub = sub, g_factor_extra = extra;
  // Applicazione: l'HUD e i testi (layer 2 nel byte alto) restano intatti.
  // Sprites (layers 4 and 6): the dark hides them as in the game (in a dark
  // room they are seen only where there is light), but a light never makes
  // them brighter than their own colour nor tints them; outside dark rooms
  // they keep their colours. As on the SNES the dark (colour math) only
  // touches sprites with palettes 4-7 (layer 4): those with palettes 0-3
  // (layer 6, for example the anti-fairies) are always seen in full
  for (int y = 0; y < height; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    const float *f = g_factor + y * width * 3;
    for (int x = 0; x < width; x++, f += 3) {
      uint32 c = row[x], layer = c >> 24;
      if (layer == 2)
        continue;
      if (layer == 4 || layer == 6) {
        if (!dark || layer == 6)
          continue;
        float m = (f[0] + f[1] + f[2]) * (1.0f / 3) - extra;
        if (m >= 1.0f)
          continue;
        m = m > 0 ? m : 0;
        if (g_lamp_lerp > 0.0f)  // GBA minor fixes: the Lantern towards full light
          m += g_lamp[y * width + x] * g_lamp_lerp * (1.0f - m);
        int r = (int)((c >> 16 & 0xff) * m), g = (int)((c >> 8 & 0xff) * m), b = (int)((c & 0xff) * m);
        // in the Lantern light the game's kind of darkness (a colour
        // subtracted, hard edges): Link keeps his colours as in the game
        if (g_lamp_valid) {
          int sub = (int)g_lamp_sub[y * width + x];
          r = IntMax(r, (int)(c >> 16 & 0xff) - sub), g = IntMax(g, (int)(c >> 8 & 0xff) - sub);
          b = IntMax(b, (int)(c & 0xff) - sub);
        }
        row[x] = (c & 0xff000000) | r << 16 | g << 8 | b;
        continue;
      }
      row[x] = LitPixel(f, extra, sub, c, y * width + x);
    }
  }
}

uint32 HdLight_Relight(int x, int y, uint32 c) {
  if (!g_factor_valid || x < 0 || y < 0 || x >= g_factor_w)
    return c;
  int i = y * g_factor_w + x;
  return LitPixel(g_factor + i * 3, g_factor_extra, g_factor_sub, c, i);
}

// After loading a quick save: the light starts again from the loaded place
void HdLight_ResetAfterLoad(void) {
  g_ambient_place = -1;
  g_fade_dark = false;
  g_dark_hold = 0;
}

// A state saved with the dynamic light off holds full light: loaded with it
// on, the room's light at once instead of approached from full light (with
// full light as the target this changes nothing)
void HdLight_AfterStateLoad(void) {
  if (g_ambient >= 1.0f && g_ambient_sub == 0.0f)
    g_ambient_place = -1;
}

// Rewind and quick saves (zelda_rtl.c HdAnim_IO): the light of the room (it changes slowly)
// and the torches found go back with the game; the same calls save and load
void HdLight_RewindIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_decor) F(g_num_decor) F(g_decor_room) F(g_decor_scan_timer)
  F(g_ambient) F(g_ambient_sub) F(g_ambient_place) F(g_fade_dark) F(g_dark_hold) F(g_snap_pending)
#undef F
}
