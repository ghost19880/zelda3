// Effetti visivi aggiuntivi: braci, raggi dalle finestre, bagliore degli
// oggetti ricevuti, calore sopra la lava, pioggia e lampi.
#ifndef ZELDA3_HD_FX_H_
#define ZELDA3_HD_FX_H_

#include "types.h"
#include "snes/ppu.h"
#include "config.h"

// Frame di gioco dall'avvio (per le animazioni: frame_counter si azzera ogni 256)
extern uint32 g_fx_frames;

// Game frames run since *last, then *last = frame_counter: the unique rule for
// every HD effect that moves while it is drawn. The Turbo key draws one game
// frame in 16 (the replays in turbo one in 128) and screens above 60 Hz can
// run more than one game frame between two draws: each effect takes this many
// steps, so it keeps the game's pace. 0 while the game stands still; a jump
// back (rewind, a loaded game) counts as one step.
int HdFx_GameSteps(uint8 *last);

// ---------------------------------------------------------------------------
// Colori dei pixel dello schermo: 0xLLRRGGBB, LL = strato (2 = HUD, 4 e 6 =
// sprite...). Le funzioni tengono lo strato del pixel

static inline int HdFx_ClampByte(int v) {
  return v < 0 ? 0 : v > 255 ? 255 : v;
}

// Sposta il colore c verso (r, g, b) della frazione a (troncando)
static inline uint32 HdFx_MixRgb(uint32 c, int r, int g, int b, float a) {
  int cr = (c >> 16) & 0xff, cg = (c >> 8) & 0xff, cb = c & 0xff;
  cr += (int)((r - cr) * a), cg += (int)((g - cg) * a), cb += (int)((b - cb) * a);
  return (c & 0xff000000) | HdFx_ClampByte(cr) << 16 | HdFx_ClampByte(cg) << 8 | HdFx_ClampByte(cb);
}

// Somma (r, g, b) * a al colore c (luce additiva)
static inline uint32 HdFx_AddRgb(uint32 c, float r, float g, float b, float a) {
  int cr = HdFx_ClampByte(((c >> 16) & 0xff) + (int)(r * a));
  int cg = HdFx_ClampByte(((c >> 8) & 0xff) + (int)(g * a));
  int cb = HdFx_ClampByte((c & 0xff) + (int)(b * a));
  return (c & 0xff000000) | cr << 16 | cg << 8 | cb;
}

// Colore BGR555 dello SNES in 0xRRGGBB come la PPU (5 bit -> 8: c<<3 | c>>2)
static inline uint32 HdFx_Bgr15ToRgb(uint16 c) {
  uint32 r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
  return (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
}

// Single rule for the yellow of the counters at their maximum
// (ShowMaxItemsInYellow): the GBA draws them with BG palette 8, whose fill
// colour is 0x2b7f (the outline stays black). The classic HUD puts it in
// colour 2 of BG3 palette 5, the modern HUD and the item menu use its RGB
enum { kHdMaxDigitBgr15 = 0x2b7f };
#define HdFx_MaxDigitRgb() HdFx_Bgr15ToRgb(kHdMaxDigitBgr15)

// Luminosita' bri (0-15) come INIDISP: ogni canale * bri / 15
static inline uint32 HdFx_DimRgb(uint32 c, int bri) {
  uint32 r = (c >> 16 & 255) * bri / 15, g = (c >> 8 & 255) * bri / 15, b = (c & 255) * bri / 15;
  return (c & 0xff000000) | r << 16 | g << 8 | b;
}

// Scales every channel of c by k (truncating), keeping the layer
static inline uint32 HdFx_ScaleRgb(uint32 c, float k) {
  return (c & 0xff000000) | (int)(((c >> 16) & 0xff) * k) << 16 |
         (int)(((c >> 8) & 0xff) * k) << 8 | (int)((c & 0xff) * k);
}

// Luminance weight of a 0xRRGGBB color: r * 3 + g * 6 + b
static inline int HdFx_Luma(uint32 c) {
  return (int)(c >> 16 & 0xff) * 3 + (int)(c >> 8 & 0xff) * 6 + (int)(c & 0xff);
}

// Red-orange like lava (not water or anything else)
static inline bool HdFx_IsLavaRgb(int r, int g, int b) {
  return r > 120 && r > g + 30 && b < r / 2;
}

// HUD pixel (layer 2) or sprite pixel (layers 4 and 6)
static inline bool HdFx_IsHudOrSprite(uint32 c) {
  uint32 l = c >> 24;
  return l == 2 || l == 4 || l == 6;
}

static inline float HdFx_Clamp01(float v) {
  return v < 0 ? 0 : v > 1 ? 1 : v;
}

// Smoothstep of v from a to b (0-1)
static inline float HdFx_Smooth(float a, float b, float v) {
  float t = HdFx_Clamp01((v - a) / (b - a));
  return t * t * (3 - 2 * t);
}

// Colore (0-3) del pixel (riga 0-15, colonna 0-7) del simbolo c nel font dei
// dialoghi del gioco (blocco 0 di dialogue_font_blk: due tile 2bpp una sopra
// l'altra, a 16 tile di distanza)
static inline int HdFx_GameGlyphPixel(const uint8 *font, int c, int row, int col) {
  int tile = (c & 0x70) * 2 + (c & 0xf) + (row < 8 ? 0 : 16);
  const uint8 *p = font + tile * 16 + (row & 7) * 2;
  return (p[0] >> (7 - col) & 1) | (p[1] >> (7 - col) & 1) << 1;
}

// Colore (0-15) di un pixel di una tile 4bpp: p01 e p23 sono le due parole
// della riga (piani 0-1 e 2-3, come nella VRAM), bit = 7 - colonna
// Indirizzo in VRAM della casella (tx, ty) di 0..63 nella mappa di uno strato
// (BgLayer *bg): mappe da 32x32 caselle affiancate come dicono Wider/Higher
#define HdFx_VramMapAdr(bg, tx, ty) \
  ((uint16)((bg)->tilemapAdr + (((ty) & 31) << 5 | ((tx) & 31)) + \
            (((tx) & 32) && (bg)->tilemapWider ? 0x400 : 0) + \
            (((ty) & 32) && (bg)->tilemapHigher ? ((bg)->tilemapWider ? 0x800 : 0x400) : 0)))

static inline int HdFx_Pixel4bpp(uint16 p01, uint16 p23, int bit) {
  return (p01 >> bit & 1) | (p01 >> (8 + bit) & 1) << 1 | (p23 >> bit & 1) << 2 | (p23 >> (8 + bit) & 1) << 3;
}

// Color (palette * 16 + index, 0 = transparent) of the 4bpp layer bg at map
// point (px, py), as the PPU draws it (tile flips included)
static inline int HdFx_BgTilePixel(const Ppu *ppu, const BgLayer *bg, int px, int py) {
  px &= 0x3ff, py &= 0x3ff;
  uint16 e = ppu->vram[HdFx_VramMapAdr(bg, px >> 3 & 63, py >> 3 & 63) & 0x7fff];
  int row = (e & 0x8000) ? 7 - (py & 7) : (py & 7);
  int bit = (e & 0x4000) ? (px & 7) : 7 - (px & 7);
  int base = bg->tileAdr + (e & 0x3ff) * 16 + row;
  int v = HdFx_Pixel4bpp(ppu->vram[base & 0x7fff], ppu->vram[(base + 8) & 0x7fff], bit);
  return v ? (e >> 10 & 7) * 16 + v : 0;
}

// Prima dell'illuminazione: riconosce la lava e fa tremolare l'aria sopra
void HdFx_BeforeLight(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y);
// Dopo l'illuminazione: particelle, raggi e bagliori, pioggia e lampi
void HdFx_AfterLight(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y);

// Modulo della scena che si vede sullo schermo (per lo shader e per gli
// effetti sul fondale): 7 = dentro, 9 = fuori, 14 = un menu che copre il gioco.
// Unica regola per shader, effetti HD, schermo largo, HUD moderno e mondo
// continuo: un modulo in cui il gioco resta in vista va aggiunto solo qui
int HdFx_SceneModule(void);
// Module of the game itself: dungeon, overworld or special overworld area
static inline bool HdFx_IsPlayModule(int mod) {
  return mod == 7 || mod == 9 || mod == 11;
}
// Morte di Link con il mondo ancora (o di nuovo) sullo schermo
bool HdFx_DeathShowsWorld(void);
bool HdFx_DungeonRoomRuns(void);
// Si gioca all'aperto (9/0): niente menu, transizioni o scene
bool HdFx_LiveOverworld(void);
bool HdFx_LiveOutdoors(void);
// The scene module mod is outdoors: a world area (9) or a special one (11)
bool HdFx_OutdoorScene(int mod);
// The last screen line past the area's bottom edge repeats the row above
// (PPU line loop, zelda_rtl.c: before and after each line)
void HdFx_AreaEdgeLine(int line, bool before);
// Una partita e' caricata: non titolo, scelta del file o dimostrazione
bool HdFx_GameLoaded(void);
// Labirinto in una fase diversa dal gioco (passaggi fra stanze, scale...)
bool HdFx_DungeonPassing(void);
// Warp tile (attribute 0x4b) of the dungeon room at world point wx, wy, on
// either floor: animated and orange, but it is not lava
bool HdFx_DungWarpAt(int wx, int wy);
// Stanza le cui caselle sono in dung_bg2/dung_bg1 (e torce, oggetti): nei
// passaggi (scale, scorrimenti, buche) il gioco cambia dungeon_room_index
// prima di caricare la stanza nuova, e sullo schermo resta quella di prima.
// Unica regola per tutto cio' che legge le caselle della stanza (luci, raggi,
// buche, acqua): non usare dungeon_room_index per questo
int HdFx_LoadedRoom(void);
// World origin of a room's 512x512 map. Rooms 0x100 and up (houses, caves,
// the smithy) lie below the others: bit 8 counts in y
void HdFx_RoomOrigin(int room, int *ox, int *oy);
// A warp door moved Link and the camera by (dx, dy) pixels (FsPalace_WarpDoor,
// Dungeon_AdjustForTeleportDoors): until the scroll ends the room left keeps
// its place on the screen for every HD effect (torch lights went dark)
void HdFx_WarpShift(int dx, int dy);
// Scritta a fine Dungeon_LoadRoom (dungeon.c); -1 = non si sa
extern int g_hd_loaded_room;
// One rule for every dynamic light that belongs to the tiles of the place
// (torches, braziers, lava, warp tiles): on as soon as the place shows. In a
// dungeon always (they read the loaded room, HdFx_LoadedRoom: right also
// while falling into a room, on stairs and between rooms); outdoors not while
// an area change or a warp replaces the map
bool HdFx_PlaceLightsShow(void);
// Scorrimento verso un'altra stanza (7/2) o l'altra meta' della stanza (7/1)
bool HdFx_RoomScroll(void);
// Si vede il gioco (HdFx_SceneModule 7, 9 o 11): unico controllo per acqua,
// luci, particelle e ombre. *mod_out: il modulo della scena
bool HdFx_InGameplay(int *mod_out);
// Something of the lower floor (lower_floor: Link's level, ancilla_floor) is
// drawn under the floor tiles: its HD effects stay under them too (FloorCovers)
bool HdFx_UnderFloor(bool lower_floor);
int HdFx_EndingScene(void);
// Marca i pixel d'acqua (layer 7) per lo shader
void HdFx_MarkWater(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y);
// Disegna l'acqua ghiacciata dalla Bacchetta del Ghiaccio (hd_burn.c), sopra
// l'acqua di hd_water.c
void HdFx_FrozenWater(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y);
// Schiarimento del lampo, dopo l'acqua HD e il ghiaccio
void HdFx_Lightning(uint8 *pixels, int pitch, int width, int height);
// Quanto e' acceso il lampo (0-1), per lo shader
float HdFx_LightningWhite(void);
// All'aperto con il sole (per le ombre delle nuvole dello shader)
bool HdFx_SunnyOutdoors(void);
// Sfoca e scurisce il gioco dietro inventario, dialoghi e menu
void HdFx_MenuBlur(uint8 *pixels, int pitch, int width, int height);
// The blurred glass of the original dialogue box (part of HdFx_MenuBlur; with
// the GBA view the box is drawn later, hd_view.c)
void HdFx_DialogGlass(uint8 *pixels, int pitch, int width, int height);
// Flicker (0.72-1) of the hobo's campfire, sprite k, in step with its flame
float HdFx_CampfirePulse(int k);
// per-sprite animation clock: runs only while the game moves sprite k
void HdFx_TickSpriteClocks(void);
uint32 HdFx_SpriteClock(int k);
// Under the options menu: the whole frame blurred, the interface (HUD, item
// menu) too; amount 0-1. The game already blurred by HdFx_MenuBlur in this
// draw gets only what is missing
void HdFx_BlurAll(uint8 *pixels, int pitch, int width, int height, float amount);
// How much HdFx_MenuBlur darkened the game in this draw (1 = not at all)
float HdFx_GameDark(void);
// How much HdFx_MenuBlur blurred the game in this draw (0-1)
float HdFx_GameBlur(void);
// How much of the menu blur is on screen (0 = none, 1 = full)
float HdFx_MenuBlurAmount(void);
// Cerchio di transizione (entrate e uscite) morbido e su tutta la larghezza
typedef struct Ppu Ppu;
// Blocchi spinti e lapidi in movimento: le n voci OAM da oam in poi si
// disegnano con il layer kPpuLayerObjAsBg (Ppu.objAsBg), lo shader le dipinge
void HdFx_OamAsBackground(const void *oam, int n);
void HdFx_AsBgBeforeRender(Ppu *ppu);
void HdFx_DisguisedMarks(const uint8 *owner, const uint8 *link, uint8 *out);
// Once per game frame after enemy k's step: how long since it was in the air
void HdFx_SpriteHopStep(int k);
void HdFx_IrisBeforeRender(Ppu *ppu);
void HdFx_IrisAfterRender(Ppu *ppu);
void HdFx_SoftIris(uint8 *pixels, int pitch, int width, int height);
// Transition circle (soft iris, desert prayer ellipse) drawn this frame
bool HdFx_IrisCovering(void);
// How much of pixel x, y of the picture (width x height, wide-screen bands
// included) the circle lets through: 1 all, 0 black
float HdFx_IrisCover(int x, int y, int width, int height);
// Dissolvenze delle palette: la PPU disegna il fondale con i colori veri, le
// aggiunte HD lavorano su quelli e alla fine si scurisce tutto come il gioco
void HdFx_FadeBeforeRender(Ppu *ppu);
void HdFx_FadeAfterRender(Ppu *ppu);
bool HdFx_FadeActive(void);
// colore della palette per gli effetti: durante la dissolvenza quello vero
// (single rule: also during the mirror warp, the colour drawn)
uint16 HdFx_RealBg(const uint16 *pal, int i);
// all'aperto senza mondo continuo: casella map8 che la PPU mostra nel punto del
// mondo fuori dall'area corrente (nel cambio d'area e' la parte vecchia, che
// la mappa del gioco non ha piu'); -1 se il punto e' nell'area o non si usa
int HdFx_OwShownEntry(int wx, int wy);
void HdFx_FadeMask(uint8 *pixels, int pitch, int width, int height);
void HdFx_FadePost(uint8 *pixels, int pitch, int width, int height);
// Violet night of the GBA (Ppu.gbaTint) over the finished picture, the paint of
// the shader included, under the HUD and the texts. BeforeRender and AfterRender
// around the PPU's frame, Ready when its effects are done; Dark: the menus
// darkened the game by keep (0-1). Overlay: the veil for the picture about to be
// shown, cut to the part x, y, w, h, premultiplied (NULL = none); Apply: the
// same put in the pixels, for the output without OpenGL; Pixel: in one, c, at x, y
void HdFx_VeilBeforeRender(Ppu *ppu, int width, int height, bool later);
void HdFx_VeilAfterRender(Ppu *ppu);
void HdFx_VeilReady(const uint8 *pixels, int pitch, int width, int height, int bri);
void HdFx_VeilDark(float keep);
const uint32 *HdFx_VeilOverlay(const uint8 *pixels, int pitch, int x, int y, int w, int h);
void HdFx_VeilApply(uint8 *pixels, int pitch);
uint32 HdFx_VeilPixel(uint32 c, int x, int y);
// White the game added to the whole scene (0-1): shadows go under it
void HdFx_MeasureWhite(const uint8 *pixels, int pitch, int width, int height);
float HdFx_WhiteFloor(void);
// Mosaico del gioco anche sulle aggiunte HD (stessi quadrati della PPU);
// HdFx_MosaicBeforeEffects notes the game's sprites and HUD before the HD
// effects, so the sharp HD drops and sparks are broken up as well
void HdFx_MosaicBeforeEffects(uint8 *pixels, int pitch, int width, int height);
void HdFx_Mosaic(uint8 *pixels, int pitch, int width, int height);
// Cielo e nuvole dietro la Piramide e sul Monte della Morte: lo shader non li dipinge
void HdFx_MarkBackdrop(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y);
// Death Mountain and the Pyramid: the background of the area is the sky
bool HdFx_IsBackdropArea(int a);
// Ombre morbide sotto Link e i nemici che camminano a terra
void HdFx_SpriteShadows(uint8 *pixels, int pitch, int width, int height);
// Prima e dopo il disegno della PPU: sceglie gli sprite che fanno ombra e
// nasconde l'ombra del gioco dei nemici a terra
void HdFx_ShadowsBeforeRender(Ppu *ppu, int width, int height);
bool HdFx_ShadowMarks(Ppu *ppu, int height, const uint8 *owner, const uint8 *link, uint8 *cast, bool *hide);
int HdFx_HideShadows(Ppu *ppu, const bool *hide, uint8 *idx, uint16 *saved);
void HdFx_ShowHiddenShadows(Ppu *ppu, const uint8 *idx, const uint16 *saved, int n);
uint8 *HdFx_ShadowSource(void);
void HdFx_ShadowsAfterRender(Ppu *ppu);
// Cespugli congelati sollevati o lanciati e i loro pezzi (hd_burn.c): la PPU
// li disegna con i blu dei nemici congelati
void HdFx_IceBeforeRender(Ppu *ppu);
// Fewer flashes (GBA): enemies with the palette bits of obj_prio set (hit,
// Kholdstare out of its shell, electric Buzzblob) drawn in the GBA's grey.
// Right around the drawing of the lines (it writes colour 0 of four sprite
// palettes, AfterRender puts them back)
void HdFx_GreyBeforeRender(Ppu *ppu);
void HdFx_GreyAfterRender(Ppu *ppu);
// The same for the sprites drawn by a copy of the PPU (hd_world.c): the marks
// alone, and the colours of the grey in its palettes (after loading them)
bool HdFx_GreyMarks(const Ppu *ppu, const uint8 *link, uint8 *grey, uint8 *shake);
void HdFx_GreyColors(Ppu *ppu, uint16 saved[4]);
void HdFx_GreyColorsBack(Ppu *ppu, const uint16 saved[4]);
// Link sott'acqua al chiuso: la PPU lo mescola con l'acqua come su GBA
void HdFx_DiveBeforeRender(Ppu *ppu);
// Super bomba che si gonfia e si sgonfia come su GBA (scala della sua voce OAM)
void HdFx_SuperBombBeforeRender(Ppu *ppu);
// The big bombs of the ending after the palace (held or thrown by a Hinox):
// the OAM entries drawn this frame, forgotten at the next one
void HdFx_MarkBigBomb(int oam_index, int k);
void HdFx_ClearBigBombs(void);
// Nebbia del Bosco Perduto migliorata: prima del disegno della PPU toglie
// quella del gioco, dopo la rimette nei registri; HdFx_Fog la disegna
void HdFx_FogBeforeRender(Ppu *ppu);
void HdFx_FogAfterRender(Ppu *ppu);
// Improved rain: the game's drops are drawn as the plain dark rain layer from
// before the PPU draws until after HdWorld_Composite (only our drops fall)
void HdFx_RainBeforeRender(Ppu *ppu);
void HdFx_RainAfterComposite(Ppu *ppu);
void HdFx_Fog(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y);
// In questo frame la nebbia del gioco e' sostituita (hd_world.c non la somma)
bool HdFx_FogReplacesOverlay(void);
// Nebbia del bosco sullo schermo (anche quella del gioco): lo shader Four
// Swords non si applica, rovinerebbe l'atmosfera
bool HdFx_ForestFogScene(void);
// It rains in outdoor area si (with the world bit): the game's rain and the
// improved rain fall in the same places
bool HdFx_IsRainingInArea(int si);
// This frame the improved rain drew the game's rain layer flattened to its
// dark storm colour (HdFx_RainBeforeRender)
bool HdFx_RainFlat(void);
// The HD rain and lightning are drawn (option FxRain, not zoomed out)
bool HdFx_RainOn(void);
// Particles and the improved rain's drops, drawn after the frozen water (the
// ice lies under the rain)
void HdFx_AfterIce(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y);
// Sulla Montagna della Morte: la casella e (della mappa) puo' essere nuvola,
// e il suo colore v e' nuvola
bool HdFx_IsCloudTile(uint16 e);
bool HdFx_IsCloudColor(uint16 e, int v);

// After loading a quick save (zelda_rtl.c LoadSnesState)
void HdFx_ResetAfterLoad(void);
// Rewind and quick saves: what moves with time (zelda_rtl.c HdAnim_IO),
// saved and loaded with the game
#include "snes/saveload.h"
void HdFx_RewindIO(SaveLoadFunc *func, void *ctx);
// Four Swords Adventures boomerang: the boomerang drawn at world (wx, wy) with
// OAM tile and flags, flying speed pixels a frame; called every frame of
// flight (hd_fx.c)
int HdFx_BoomerangGhostDue(void);
void HdFx_BoomerangGhost(int wx, int wy, int tile, uint8 flags);
// Four Swords Adventures hammer (FsaItems): shock wave from the world point
// (wx, wy) where the hammer hit the ground (hd_fx.c)
void HdFx_HammerWave(int wx, int wy, bool charged);
void HdFx_HammerWaves(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y);

// Screen brightness of the frame being drawn (INIDISP, 0 = black or forced
// blank): the PPU and the HD effects draw at 15 and the picture is dimmed at
// the end (ZeldaDrawPpuFrame). For decisions, not for colours
extern int g_hd_screen_bri;

// GBA minor fixes: the darkness of the dark rooms covers every sprite, as on
// GBA (on the SNES the sprites of palettes 0-3 stay in sight)
bool HdFx_DarkCoversSprites(void);
// One step of the game's palette fade (ApplyPaletteFilter_bounce): level
// (0-31) of a color at full intensity after the step
void HdFx_DarkPaletteFilterStep(int level);
// Each frame: Link's colors back to normal once the fade is over
void HdFx_DarkPaletteFilterCheck(void);

// Rewind only (zelda_rtl.c): per game frame and per draw
void HdFx_RewindFrameIO(SaveLoadFunc *func, void *ctx);
void HdFx_RewindDrawIO(SaveLoadFunc *func, void *ctx);

#endif  // ZELDA3_HD_FX_H_
