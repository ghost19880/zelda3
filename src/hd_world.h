// Mondo continuo all'esterno (opzione ContinuousWorld): oltre il bordo
// dell'area si vedono le aree vicine e la telecamera segue Link fino al bordo.
#ifndef ZELDA3_HD_WORLD_H_
#define ZELDA3_HD_WORLD_H_

#include "types.h"

// Attivo in questo frame (all'esterno, nel Mondo della Luce o delle Tenebre)
bool HdWorld_Active(void);
// Mirror and warp tiles: the area number changes as soon as they start, but
// the screen shows the world left behind until the new one is drawn
bool HdWorld_WarpShowsOldWorld(void);
// Una volta per frame di gioco: posizione della telecamera "libera", cioe'
// quella che il gioco avrebbe se non si fermasse ai bordi dell'area
void HdWorld_UpdateCamera(int *cam_x, int *cam_y);
// Ai quattro bordi della mappa del mondo la vista si ferma come nel gioco, e
// anche fra montagna e pianura (MountainAbove, PlainBelow, OtherLevelAt):
// riporta dentro la posizione (x, y) della telecamera se mostrerebbe il vuoto
// o l'altro livello
void HdWorld_ClampView(int *cam_x, int *cam_y);
// Zoom (hd_zoom.c): the part of the world a picture of w x h pixels around row
// cy can show from Link's area, and the rows of the largest one
void HdWorld_ZoomBorders(int cy, int w, int h, int *x0, int *y0, int *x1, int *y1);
int HdWorld_ZoomMaxRows(float ratio, int max);
// Dopo il disegno della PPU: il fondale fuori dall'area corrente (e durante
// il passaggio fra aree, tutto il fondale) viene preso dalle immagini delle aree
void HdWorld_Composite(uint8 *pixels, int pitch, int width, int height);
// Vero se il punto del mondo e' dentro l'area corrente
bool HdWorld_InsideCurrentArea(int wx, int wy);
// The world point is inside the area (head index)
bool HdWorld_InsideArea(int head, int wx, int wy);
// Area (head, with the world bit 0x40) shown at world point wx, wy; -1 when
// the continuous world is off or outside the map
int HdWorld_AreaHeadAt(int wx, int wy);
// Is the 8x8 cell at that point empty (all background) in the image of its area?
bool HdWorld_IsEmptyCell(int wx, int wy);
// Disegna in pix (w x h, 0x00RRGGBB) il pezzo di mondo (world 0 chiaro, 0x40
// oscuro) dal punto (x0, y0): viste dalle stanze sopra il mondo (hd_pit.c)
bool HdWorld_DrawWorldRect(int world, int x0, int y0, int w, int h, uint32 *pix);
// Save and put back the whole game RAM and VRAM around loading another area
// or room just to draw it (one saved copy: calls must not nest)
void HdWorld_SaveRamVram(void);
void HdWorld_RestoreRamVram(void);
// Vero se in questo frame tutto il fondale viene dalle immagini delle aree
// (passaggio fra aree): gli strati del gioco li' sono solo da coprire
bool HdWorld_BackgroundFromImages(void);
// Exit from a special area (module 11): the view is already the world's one
bool HdWorld_SpecialExitView(void);

// Mondo persistente (cespugli, sassi, buche, nemici sconfitti per area)
void HdWorld_ResetStates(void);
// Dopo il caricamento di un salvataggio: chi seguiva Link resta sconfitto nella sua area
void HdWorld_AfterLoad(void);
// Every area image drawn again (after a change of language)
void HdWorld_RedrawImages(void);
// Memory of the continuous world in quick saves and in the rewind: saves or
// loads, then HdWorld_MemoryLoaded (new_epoch for a loaded game)
#include "snes/saveload.h"
void HdWorld_MemoryIO(SaveLoadFunc *func, void *ctx);
void HdWorld_MemoryLoaded(bool new_epoch);
// Rewind and quick saves: the view and the enemies around (fixed size), then
// the live copies of the areas around (only those in use), see zelda_rtl.c HdAnim_IO
void HdWorld_RewindIO(SaveLoadFunc *func, void *ctx);
// The colours of the world left with the mirror, only in the rewind
void HdWorld_RewindWarpIO(SaveLoadFunc *func, void *ctx);
void HdWorld_LiveIO(SaveLoadFunc *func, void *ctx, bool load);
void HdWorld_DropLive(void);
// Dopo aver decompresso l'area corrente: riscrive le caselle ricordate
void HdWorld_EnterAreaTiles(bool memorize);
// Dopo che il gioco ha azzerato la sua lista: la riempie di nuovo
void HdWorld_RememberTiles(void);
// Dopo aver letto i nemici dell'area: quelli sconfitti non ricompaiono
void HdWorld_RestoreKilled(void);
// Ogni casella cambiata dell'area corrente (anche quelle che il gioco non
// memorizza o per cui la sua lista non ha posto)
void HdWorld_RememberExtraTile(uint16 pos, uint16 value);
// Continuous world: the digging game man set up again takes the dug holes of
// his area away; once per frame of the man, the tiles near the view drawn again
void HdWorld_ResetDugHoles(void);
bool HdWorld_TileWrapsIntoSight(uint16 pos);
void HdWorld_DugHolesFrame(void);
// La freccia k, ferma in un muro, resta li' finche' il mondo non torna com'era.
// Vero se da ora la disegna hd_world.c (l'oggetto in volo si puo' togliere)
bool HdWorld_KeepArrow(int k);
// Link's arrows and Somaria's blasts past the game's frame (ancilla.c Ancilla_FliesOn): true while
// the world goes on at (x, y); their pieces of this game frame, world pixels
bool HdWorld_ArrowCanFly(int x, int y);
void HdWorld_ClearFarPieces(void);
void HdWorld_AddFarPiece(int x, int y, uint8 chr, uint8 flags);
bool HdWorld_KeepEnemyArrow(int k, const uint8 *chr, const uint8 *flags, const int8 *dx, const int8 *dy);

// Aree vicine dal vivo: una volta per frame di gioco, dopo la telecamera, i
// nemici delle aree vicine visibili fanno un passo
void HdWorld_TickNeighbors(void);
// Vero mentre si muovono i nemici di un'area vicina (nella sua copia dello
// stato del gioco): niente effetti su quello che vale per tutto il gioco
extern bool g_hd_neighbor_tick;

// Mondo unico: la casella (map16) nel punto del mondo (in pixel) fuori
// dall'area corrente, presa dalla mappa di tutto il mondo; -1 nell'area
// corrente o se non serve (dentro case e labirinti, mondo unico spento)
int HdWorld_WorldTile(int px, int py);
// The map16 tile at a world point of any outdoor area of the current world,
// read when first needed (also without the continuous world); -1 off the map
// or indoors
int HdWorld_AnyAreaTile(int px, int py);
// Vero se il terreno fuori dall'area corrente viene dalla mappa del mondo
bool HdWorld_SeamlessOn(void);
// Vero se il punto e' fuori dall'area corrente (solo col mondo unico)
bool HdWorld_OutsideArea(int px, int py);
// Regola unica per gli oggetti di Link oltre il bordo dell'area: vero se il
// terreno nel punto e' noto (area corrente, o col mondo unico la mappa del
// mondo); falso solo oltre la fine del mondo
bool HdWorld_TerrainKnown(int px, int py);
// Al cambio d'area, prima che il gioco carichi la nuova
void HdWorld_LeaveArea(void);
// Angolo della vista nel mondo all'ultimo frame (zelda_rtl.c), se valido
extern int g_view_wx, g_view_wy;
extern bool g_view_valid;

// Nemici che seguono Link: al passaggio in un'altra area, prima che il gioco
// legga i nemici della nuova, chi lo insegue resta con lui
void HdWorld_BeforeNewSprites(void);
// Mondo vivo, nemici fuori dalla vista (Sprite_PrepOamCoordOrDoubleRet): vero
// se il nemico dell'area (o l'oggetto caduto) continua a muoversi senza
// disegnarsi invece di sparire (chi sparisce e seguiva Link torna a casa con
// HdWorld_CarriedLost)
bool HdWorld_KeepOffscreen(int k);
bool HdWorld_SpriteParked(int k);
void HdWorld_SpriteBegin(int k);
void HdWorld_SpriteEnd(int k, bool offscreen);
bool HdWorld_LeashWall(int k, uint16 x, uint16 y);
bool HdWorld_HoldReload(uint16 blk);
bool HdWorld_ProbeMoreSlots(int k);
// Regola fissa dei 16 posti: libera un posto 0-last (tranne k) per lo sprite
// che deve nascere, -1 se non si puo'. Le azioni di Link hanno la precedenza
// (g_hd_spawner: sprite che fa il suo passo in Sprite_Main, -1 fuori)
int HdWorld_FreeSlot(int k, int last);
// Fixed rule of the 16 sprite slots: enemies loaded or brought back by the
// world always leave kHdSpareSlots free (HdWorld_FreeSlotCount = free now)
enum { kHdSpareSlots = 4 };
int HdWorld_FreeSlotCount(void);
// Effetti su tutto lo schermo (medaglioni...): nel gioco normale valgono per
// gli sprite caricati, cioe' quelli inquadrati (il gioco toglie gli altri);
// col mondo continuo per quelli nella vista, anche nelle aree vicine
bool HdWorld_SpriteOnScreen(int k);
// Vista del mondo continuo (g_view_wx/wy, piu' larga della telecamera del
// gioco) in uso nel gioco vero, non nel passo delle copie delle aree vicine
bool HdWorld_LiveView(void);
// Vero se il riquadro w x h in (x, y) del mondo tocca la vista (240 righe,
// fasce dello schermo largo comprese) allargata di m pixel per lato
bool HdWorld_BoxInView(int x, int y, int w, int h, int m);
// Riquadro del mondo inquadrato (telecamera mostrata + fasce + righe): la
// regola unica per tutti gli effetti "su tutto lo schermo"
void HdWorld_ScreenRect(int *x, int *y, int *w, int *h);
// Angolo dei 256 px centrali dello schermo mostrato (x = 0 del gioco originale)
void HdWorld_ScreenOrigin(int *x, int *y);
// Il medaglione colpisce in questo frame: la sua ancilla (tipo) colpisce anche
// i nemici inquadrati nelle copie delle aree vicine
void HdWorld_ScreenMedallion(uint8 type);
// Sprite che si vedono, del gioco (k = posto) e delle aree vicine inquadrate
// (k = -1): per gli effetti che li guardano soltanto (luci, bagliori, scintille)
typedef struct HdShownSprite {
  int x, y, z;  // posizione nel mondo, altezza da terra
  int k;
  uint8 type, state, head_dir;
} HdShownSprite;
enum { kHdMaxShown = 160 };
int HdWorld_ShownSprites(HdShownSprite *out, int max);
enum { kHdSpawnerOverlord = 16 };
extern int g_hd_spawner;
bool HdWorld_KeepDropNormal(int k);
void HdWorld_SpriteSpawned(int k);
void HdWorld_CarriedLost(int k);
// Vero se il bordo dell'area fa da muro per questo nemico (Sprite_CheckTileProperty)
bool HdWorld_ConfinedToArea(int k);
// Ogni frame di ogni sprite (Sprite_ExecuteSingle) e ogni volta che guarda il
// terreno: chi non lo guarda da un po' vola e passa da un'area all'altra
void HdWorld_SpriteFrame(int k);
void HdWorld_SpriteTouchedTiles(int k);
// Mondo unico: area (con il bit del mondo) che contiene il punto, -1 se non
// si sa; e cambio di una casella di un'area diversa da quella corrente (resta
// nel mondo persistente come le altre caselle cambiate)
int HdWorld_AreaAt(int px, int py);
bool HdWorld_SetWorldTile(int px, int py, uint16 value);
// Mondo unico: i sassi che cadono dall'alto (Montagna della Morte) restano
// nelle aree in cui cadono: vero se il sasso k e' entrato in un'altra area
// (nel gioco usciva dallo schermo proprio al bordo dell'area)
bool HdWorld_BoulderGone(int k);
// Continuous world: the chimney's puff k, moved from (ox, oy), has passed into
// another area (it vanishes at that edge)
bool HdWorld_SmokeGone(int k, int ox, int oy);
// Vero se il nemico k sta seguendo Link fuori dalla sua area: il suo posto
// non va dato a un nemico nuovo
bool HdWorld_Carried(int k);
// Continuous world: whatever Link holds (bomb, bush, fish, cucco...) goes
// with him into the next area until he throws it
bool HdWorld_KeepsHeld(int k);
// Prima del disegno della PPU: i nemici arrivati da un'area con grafica
// diversa si disegnano a parte, con la grafica della loro area
void HdWorld_BeforeRender(int width, int height);

// Specchio e caselle di teletrasporto: il fondale ondeggia riga per riga e si
// schiarisce fino al bianco. La PPU disegna senza onda e con i colori veri
// (BeforeRender, Line dopo l'HDMA di ogni riga, AfterRender); Mask dopo la
// composizione, Post dopo tutte le aggiunte HD: onda e bianco su tutto
void HdWorld_WarpBeforeRender(void);
void HdWorld_WarpLine(int line);
void HdWorld_WarpAfterRender(void);
void HdWorld_WarpMask(uint8 *pixels, int pitch, int width, int height);
void HdWorld_WarpPost(uint8 *pixels, int pitch, int width, int height);
// During the mirror warp: the colours the PPU drew the frame with (the game's
// palette and the CGRAM are whitened by the warp filter), otherwise NULL
const uint16 *HdWorld_WarpDrawnColors(void);
// Between HdWorld_SaveRamVram and HdWorld_RestoreRamVram
bool HdWorld_RamLent(void);
// Per lo shader: quanto e' bianco lo schermo (0-1) e l'onda di ogni riga (240)
float HdWorld_WarpWhite(void);
const float *HdWorld_WarpRowDx(void);
// Colore (BGR a 15 bit) dello strato BG1 sommato a tutto (nebbia, pioggia)
// nel pixel sx, sy dello schermo; -1 dove e' trasparente
int HdWorld_OverlayColorAt(int sx, int sy);
// Weather layer (rain, storm, fog) summed over a colour drawn after the PPU,
// as the game does: Begin once per frame (false: no layer), Onto puts it
// over colour c at screen pixel sx, sy, Off takes it away
bool HdWorld_WeatherBegin(void);
uint32 HdWorld_WeatherOnto(uint32 c, int sx, int sy);
uint32 HdWorld_WeatherOff(uint32 c, int sx, int sy);

// Rewind only (zelda_rtl.c Rewind_FrameIO): the running man gone, the isolated lake, the whirlpool
void HdWorld_RewindFrameIO(SaveLoadFunc *func, void *ctx);

#endif  // ZELDA3_HD_WORLD_H_
