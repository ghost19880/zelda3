// Mondo continuo all'esterno (opzione ContinuousWorld).
//
// Il gioco tiene in memoria una sola area alla volta e ferma la telecamera ai
// suoi bordi. Qui la logica del gioco resta intatta:
// - la telecamera "libera" segue Link con la stessa regola del gioco ma senza
//   fermarsi ai bordi; la differenza rispetto alla telecamera del gioco viene
//   applicata solo al disegno;
// - le aree vicine vengono disegnate in immagini: si salva lo stato (RAM e
//   memoria video), si carica l'area con le funzioni del gioco (grafica,
//   colori, mappa delle caselle), si disegna il terreno e si ripristina tutto;
// - nel frame disegnato, il fondale fuori dall'area corrente viene preso da
//   quelle immagini. Col mondo continuo il passaggio fra due aree si fa in
//   un solo frame di gioco; nel passaggio col mosaico (Bosco Perduto), quando
//   la memoria video e' ancora dell'area vecchia, tutto il fondale viene
//   dalle immagini;
// - i nemici delle aree vicine visibili si muovono dal vivo, ognuno in una
//   copia dello stato del gioco preparata per la sua area (piu' sotto).
// I labirinti e le case restano a schermate, come nel gioco.
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "hd_world.h"
#include "zelda_rtl.h"
#include "config.h"
#include "hd_cave.h"
#include "variables.h"
#include "features.h"
#include "assets.h"
#include "overworld.h"
#include "load_gfx.h"
#include "snes/ppu.h"
#include "hd_fx.h"
#include "hd_burn.h"
#include "sprite.h"
#include "sprite_main.h"
#include "ancilla.h"
#include "misc.h"
#include "nmi.h"
#include "hd_menu.h"
#include "hd_water.h"
#include "hud_it.h"
#include "player.h"
#include "player_oam.h"
#include "hd_par.h"
#include "hd_zoom.h"

uint8 Overworld_AreaHead(int square);
extern int g_cam_dx, g_cam_dy;          // vista rispetto alla telecamera del gioco (zelda_rtl.c)
extern uint8 g_sprite_oam_owner[128];   // sprite.c
extern uint8 g_sprite_oam_bits[128];    // sprite.c
extern uint8 g_link_oam_mask[128];      // player_oam.c

static bool FeatureOn(void) {
  return (enhanced_features0 & kFeatures0_ContinuousWorld) != 0;
}

// Dialoghi, inventario, pozioni e menu di salvataggio aperti all'aperto: il
// mondo resta visibile dietro e la vista libera resta ferma dov'era
static bool InFluteArrival(void);

static bool InMenuOverWorld(void) {
  // il mondo fermo in vista (HdFx_SceneModule) sotto menu, dialoghi, pozioni,
  // preghiera, mappa e Ocarina che si scuriscono (fase 0), Salva ed esci e
  // caduta in una buca. L'arrivo con l'Ocarina e' InFluteArrival
  int m = main_module_index;
  return (m == 14 || m == 17 || m == 23) && HdFx_SceneModule() == 9 && !InFluteArrival();
}

// Arrivo con l'Ocarina: dalla fase 7 l'area di arrivo e' caricata e compare
// schiarendosi, poi l'uccello posa Link. La vista libera deve essere gia' al
// suo posto, non spostarsi dopo
static bool InFluteArrival(void) {
  return main_module_index == 14 && submodule_index == 10 && overworld_map_state >= 7;
}

// Cerchio che si chiude entrando in una casa (15) o si apre uscendone (16).
// Con il cerchio morbido (hd_fx.c), disegnato sopra a tutto, il mondo resta
// continuo anche li': la vista e' gia' al suo posto quando il cerchio si apre
// e resta dov'era quando si chiude, invece di scivolare o saltare.
static bool InSoftIris(void) {
  return g_config.fx_soft_iris && (main_module_index == 15 || main_module_index == 16) &&
         !player_is_indoors;
}

// Morte di Link all'aperto: il mondo continuo resta finche' il gioco mostra
// il mondo (prima dello schermo rosso e dopo la fata), con la vista ferma
static bool InDeathOverWorld(void) {
  return saved_module_for_menu == 9 && HdFx_DeathShowsWorld();
}

// Outdoors with the world standing still and the enemies of Link's area still
// drawn by the game: the circle at the doors, Link walking out of a door or
// opening a big one (submodules 9-12), Save and quit. Those of the areas
// around stay too, still (HdWorld_TickNeighbors). Not while Link dies or
// falls into a hole: the game hides its own enemies at once
static bool InStillWorld(void) {
  int m = main_module_index;
  return InSoftIris() || (m == 23 && InMenuOverWorld()) ||
         (m == 9 && submodule_index >= 9 && submodule_index <= 12);
}

// Ritorno dalla mappa del mondo: il gioco ricarica le sovrapposizioni e
// schiarisce lo schermo (sottomoduli 32-34) prima di ridare il controllo
static bool InMapReturn(void) {
  return main_module_index == 9 && submodule_index >= 32 && submodule_index <= 34;
}

// Scenes outdoors outside module 9: past the area edge the wide screen shows
// the areas next to it, as when playing. The view stays the game's one
// (UpdateCamera mode 0)
// - ending: a place outdoors (HdFx_EndingScene);
// - Agahnim beaten (21) after the mirror wave (from step 5: text and spin);
// - Ganon leaving Agahnim (24) once the Pyramid is loaded (state 5 on).
static bool InEndingOverWorld(void) {
  int m = main_module_index;
  return HdFx_EndingScene() == 9 ||
         (m == 21 && submodule_index >= 5 && !player_is_indoors) ||
         (m == 24 && overworld_map_state >= 5);
}

// Every scene with the world outdoors on the screen: play, menus over it, the
// Ocarina arrival, the circle at the doors, Link's death and the endings
static bool WorldSceneOn(void) {
  return main_module_index == 9 || InMenuOverWorld() || InFluteArrival() || InSoftIris() ||
         InDeathOverWorld() || InEndingOverWorld();
}

bool HdWorld_Active(void) {
  if (!FeatureOn() || overworld_screen_index >= 0x80)
    return false;
  return WorldSceneOn() && g_zenv.ppu->mode != 7;
}

// Luminosita' dello schermo (registro INIDISP, 0-15): il gioco la usa per le
// dissolvenze, per esempio all'arrivo con l'Ocarina. La PPU la applica ai
// suoi pixel; a quelli presi dalle immagini delle aree si applica qui.
static int g_bright = 15;

static void UpdateBright(void) {
  Ppu *ppu = g_zenv.ppu;
  g_bright = ppu->forcedBlank ? 0 : ppu->brightness;
}

// World point of the top left pixel of the frame being composed (game camera
// plus the PPU bias; width - 256 = the wide screen columns)
static void FrameCam(int width, int *cam_x, int *cam_y) {
  Ppu *ppu = g_zenv.ppu;
  int ext = (width - 256) / 2;
  *cam_x = (int16)BG2HOFS_copy + ppu->bgBiasX - ext;  // la PPU tiene solo 10 bit
  // +1: la PPU non mostra la sua riga 0, quindi la riga 0 dello schermo e' la
  // riga 1 del fondale
  *cam_y = (int16)BG2VOFS_copy + ppu->bgBiasY + 1;
}

// Regola unica degli effetti sui colori dello schermo (scelta dell'utente,
// 02/11/2026: tutto cio' che e' inquadrato, non solo l'area di Link). Il gioco
// cambia i colori del fondale nella palette dell'area di Link
// (main_palette_buffer, mentre aux_palette_buffer tiene quelli veri): lampi e
// scurimento dei medaglioni (Filter_Majorly_Whiten_Bg, GbaFlash_DimStep),
// lampi delle bombe e di Agahnim, filtro del mulinello (Module09_2E_Whirlpool:
// aggiunge blu e toglie rosso e verde)... Le immagini delle aree vicine hanno
// le loro palette e restavano con i colori normali. Per ogni canale si
// confrontano i colori veri con quelli cambiati e si applica la stessa
// differenza, per valore, ai pixel presi dalle immagini delle aree. Non serve
// durante le dissolvenze verso il nero (HdFx_FadeActive: la PPU disegna gia'
// i colori veri e HdFx_FadePost scurisce tutto lo schermo insieme). Le
// luminosita' (INIDISP) restano a g_bright, la pioggia e i lampi del prologo
// (somma di colori) a OverlayBegin/OverlayBlend
static bool g_pal_map_on;
static bool g_pal_map_obj;  // the game changed the sprite palettes too (the whirlpool)
static int16 g_pal_add[3][32];  // per canale e valore a 5 bit: da aggiungere (0-255)
static bool g_warp_on;          // specchio in corso in questo frame (HdWorld_WarpBeforeRender)

static void PreparePaletteMap(void) {
  g_pal_map_on = false;
  g_pal_map_obj = false;
  // Specchio: main_palette_buffer ha ancora i colori del mondo di prima e
  // aux_palette_buffer gia' quelli del mondo nuovo, la differenza non e' un
  // effetto e tingeva le aree vicine (rosso a destra in 18:9). Lo specchio
  // ha la sua regola: HdWorld_WarpPost schiarisce tutto lo schermo insieme
  if (HdFx_FadeActive() || g_warp_on)
    return;
  // il mulinello cambia anche le palette degli sprite: si contano tutte come
  // prima; negli altri casi solo quelle del fondale (le immagini delle aree
  // sono solo fondale; gli sprite delle copie hanno la loro palette)
  int end = main_module_index == 9 && submodule_index == 0x2e ? 0x100 : 0x80;
  // alla morte di Link il gioco azzera aux_palette_buffer (il cerchio scurisce
  // verso il nero) e tiene i colori veri in mapbak_palette (Death_Func1): col
  // confronto con zero le aree vicine si schiarivano
  const uint16 *real = main_module_index == 18 ? mapbak_palette : aux_palette_buffer;
  // per canale e valore vero: quante volte il gioco lo ha cambiato di d (-31..31)
  static uint8 hist[3][32][63];
  memset(hist, 0, sizeof(hist));
  int cnt[3][32] = { { 0 } };
  bool same = true;
  for (int i = 0x20; i < end; i++) {
    uint16 c = main_palette_buffer[i], a = real[i];
    if (c != a)
      same = false;
    for (int k = 0; k < 3; k++) {
      int av = a >> (5 * k) & 31;
      hist[k][av][(c >> (5 * k) & 31) - av + 31]++;
      cnt[k][av]++;
    }
  }
  if (same)
    return;
  bool any = false;
  for (int k = 0; k < 3; k++) {
    // la differenza piu' frequente per ogni valore (un colore cambiato da solo,
    // per esempio da un'animazione dell'area, non tinge le aree vicine); i
    // valori senza colori nella palette prendono quella dei vicini (interpolata)
    int prev = -1;
    for (int v = 0; v < 32; v++) {
      if (!cnt[k][v])
        continue;
      int best = 31;
      for (int d5 = 0; d5 < 63; d5++)
        if (hist[k][v][d5] > hist[k][v][best] || (hist[k][v][d5] == hist[k][v][best] && abs(d5 - 31) < abs(best - 31)))
          best = d5;
      int d = (best - 31) * 255 / 31;
      any |= d != 0;
      g_pal_add[k][v] = d;
      if (prev < 0) {
        for (int j = 0; j < v; j++)
          g_pal_add[k][j] = d;
      } else {
        for (int j = prev + 1; j < v; j++)
          g_pal_add[k][j] = g_pal_add[k][prev] + (d - g_pal_add[k][prev]) * (j - prev) / (v - prev);
      }
      prev = v;
    }
    for (int j = prev + 1; j < 32; j++)
      g_pal_add[k][j] = prev < 0 ? 0 : g_pal_add[k][prev];
  }
  g_pal_map_on = any;
  g_pal_map_obj = any && end == 0x100;
}

static inline uint32 Dim(uint32 c) {
  if (g_pal_map_on) {
    int ch[3] = { c & 255, c >> 8 & 255, c >> 16 & 255 };  // blu, verde, rosso
    for (int k = 0; k < 3; k++) {
      // canale k della palette SNES: 0 rosso, 1 verde, 2 blu
      int *p = &ch[2 - k];
      int v = *p + g_pal_add[k][*p >> 3];
      *p = v < 0 ? 0 : v > 255 ? 255 : v;
    }
    c = (c & 0xff000000) | ch[2] << 16 | ch[1] << 8 | ch[0];
  }
  if (g_bright >= 15)
    return c;
  return HdFx_DimRgb(c, g_bright);
}

// The one rule for the sprites the continuous world puts on the screen (the
// ones drawn by a copy of the PPU past the edge of the area, the remembered
// enemies, the arrows): the brightness of the screen as the PPU gives it to
// the real sprites, but the colours changed by the game only when it changes
// the sprite palettes too (the whirlpool). The flashes and the darkening of
// the medallions, the bombs and Agahnim change only the background: the
// Ether balls past the edge of the area came out lighter or darker
static inline uint32 DimSprite(uint32 c) {
  if (g_pal_map_on && !g_pal_map_obj) {
    if (g_bright >= 15)
      return c;
    return HdFx_DimRgb(c, g_bright);
  }
  return Dim(c);
}

// Passaggio con mosaico e dissolvenza (aree con la nebbia, come il Bosco
// Perduto): il numero dell'area cambia subito, mentre la memoria video resta
// quella vecchia fino al buio
static bool InMosaicTransition(void) {
  return main_module_index == 9 && submodule_index >= 13 && submodule_index <= 22;
}

// 31: Link's walk at the end of an exit from a special area (see
// InSpecialExit). Not a mosaic: the video memory already holds the new area,
// so the background and the sprite priorities are the PPU's (as a mosaic Link
// was drawn over the hollow log of the Lost Woods instead of inside it), and
// the view follows Link as in play (UpdateCamera mode 1), since the game's
// camera scrolls with him there. Held still, the second exit from the Master
// Sword grove (the game's camera 12 px higher) caught up 12 px at once after
static bool InSpecialExitWalk(void) {
  return main_module_index == 9 && submodule_index == 31;
}

// Mirror and warp tiles (0x23, 0x2c, see InMirrorWarp): Link keeps his place
// in the other world, so the view stays where it is (UpdateCamera mode 3).
// With the game's view it jumped onto him near an area edge, and back after
static bool InWarpView(void) {
  return main_module_index == 9 && (submodule_index == 0x23 || submodule_index == 0x2c) && !player_is_indoors;
}

// Uscita da un'area speciale (Dominio di Zora...), modulo 11: l'area nuova
// arriva a schermo nero (37-40), poi il mosaico si scioglie (41). Il mondo
// continuo e' ancora spento, ma la vista va gia' dove sara' nell'area
static bool InSpecialExit(void) {
  return main_module_index == 11 && submodule_index >= 37 && submodule_index <= 41 &&
         FeatureOn() && BYTE(overworld_screen_index) < 0x80 && g_zenv.ppu->mode != 7;
}

bool HdWorld_BackgroundFromImages(void) {
  return HdWorld_Active() && InMosaicTransition();
}

// The view of the exit from a special area is HdWorld_UpdateCamera's
// (InSpecialExit): the edge lock must not shift it again (UpdateEdgeLock)
bool HdWorld_SpecialExitView(void) {
  return InSpecialExit();
}

// ---------------------------------------------------------------------------
// Specchio e caselle di teletrasporto (Module09_MirrorWarp, sottomoduli 0x23
// e 0x2c). Il gioco fa ondeggiare il fondale riga per riga (HDMA sullo
// scorrimento orizzontale di BG1 e BG2) e lo schiarisce fino al bianco
// avvicinando i colori delle palette al bianco di un passo per volta; il
// mondo nuovo arriva a schermo tutto bianco (AnimateMirrorWarp, fase 8).
// Regola fissa per le aggiunte HD: la PPU disegna il frame senza onda e con i
// colori veri, tutte le aggiunte (mondo continuo, acqua, luci, ombre) lavorano
// su quello come sempre, e alla fine HdWorld_WarpPost applica onda e bianco a
// tutto insieme, come avrebbe fatto il gioco (HUD escluso, sprite non
// ondeggiano). Lo shader riceve l'onda di ogni riga e quanto e' bianco lo
// schermo (HdWorld_WarpRowDx, HdWorld_WarpWhite): le aggiunte restano
// visibili per tutta l'animazione e la seguono.
static int16 g_warp_line_hofs[241];
static float g_warp_dxf[240]; // shift of each screen row (-127..127, whole pixels), also for the shader
static int g_warp_white;      // 0-31: quanto il gioco ha aggiunto ai colori
static int g_warp_floor;      // 0-31: livello sotto cui nessun colore scende
static uint16 g_warp_real_pal[256];  // colori di prima dell'animazione
static uint16 g_warp_cgram[256];     // colori della PPU durante il disegno
// the colours the PPU drew the frame with (the true ones): the weather layer
// over the area images must use them too, or it was whitened twice there (a
// white column at the edge of the wide screen, mirror back from the Swamp)
static uint16 g_warp_drawn_cgram[256];
static uint16 g_warp_bg1, g_warp_bg2;
static uint8 *g_warp_mask;    // 0 fondale, 1 sprite, 2 HUD (dal frame della PPU)
static uint32 *g_warp_row;
static int g_warp_cap;

// Solo con l'acqua realistica o con uno shader: sono loro che ridisegnano lo
// schermo dopo la PPU. Senza, onda e bianco li fa la PPU come nell'originale.
// (Zoomed out always: the PPU draws only a part of the picture)
static bool InMirrorWarp(void) {
  return (g_config.fx_water || Host_HasShader() || HdZoom_Big()) && main_module_index == 9 && (submodule_index == 0x23 || submodule_index == 0x2c) &&
         subsubmodule_index >= 1 && !player_is_indoors && BYTE(overworld_screen_index) < 0x80;
}

// (AnimateMirrorWarp draws the new world in its step 7)
bool HdWorld_WarpShowsOldWorld(void) {
  return main_module_index == 9 && (submodule_index == 0x23 || submodule_index == 0x2c) &&
         subsubmodule_index >= 1 && !player_is_indoors && overworld_map_state < 7;
}

// Single rule for what the continuous world draws: the world on the screen
// (0 or 0x40) and the area of Link in it. At the start of the mirror warp the
// game already names the area of the other world while the screen still shows
// the old one: the animated shore cells of the Dark World neighbours were left
// out (holes of backdrop colour along the rivers) as of another world
static int ShownWorld(void) {
  return (BYTE(overworld_screen_index) & 0x40) ^ (HdWorld_WarpShowsOldWorld() ? 0x40 : 0);
}

static int ShownArea(void) {
  return (BYTE(overworld_screen_index) & 0x3f) | ShownWorld();
}

static bool WarpFiltered(int i) {
  return (i >= 0x20 && i < 0xd8) || (i >= 0xe0 && i < 0xf0);
}

void HdWorld_RewindWarpIO(SaveLoadFunc *func, void *ctx) {
  func(ctx, g_warp_real_pal, sizeof(g_warp_real_pal));
}

void HdWorld_WarpBeforeRender(void) {
  Ppu *ppu = g_zenv.ppu;
  g_warp_white = g_warp_floor = 0;
  g_warp_on = InMirrorWarp();
  memset(g_warp_dxf, 0, sizeof(g_warp_dxf));
  if (!g_warp_on) {
    memcpy(g_warp_real_pal, main_palette_buffer, sizeof(g_warp_real_pal));
    return;
  }
  bool loaded = overworld_map_state >= 9;
  if (darkening_or_lightening_screen == 2) {
    // verso il bianco: ogni colore sale di un passo per palette_filter_countdown
    g_warp_white = palette_filter_countdown > 31 ? 31 : palette_filter_countdown;
  } else if (!loaded) {
    g_warp_floor = 31;  // tutto bianco finche' non arrivano i colori nuovi
  } else {
    // dal bianco ai colori nuovi (aux_palette_buffer): ogni colore scende di
    // un passo e si ferma al suo valore, quindi il colore e' il piu' alto fra
    // il suo e un livello comune (lo schermo passa per il grigio)
    for (int i = 0x20; i < 0xd8; i++) {
      uint16 c = main_palette_buffer[i], a = aux_palette_buffer[i];
      for (int k = 0; k < 15; k += 5) {
        int v = c >> k & 31;
        if (v != (a >> k & 31) && v > g_warp_floor)
          g_warp_floor = v;
      }
    }
  }
  // la PPU disegna con i colori veri: quelli di prima, poi quelli nuovi
  const uint16 *real = loaded ? aux_palette_buffer : g_warp_real_pal;
  memcpy(g_warp_cgram, ppu->cgram, sizeof(g_warp_cgram));
  for (int i = 0; i < 256; i++)
    if (WarpFiltered(i))
      ppu->cgram[i] = real[i];
  ppu->cgram[0] = real[0x20];  // il fondale segue il colore 0x20 (PaletteFilter_StartBlindingWhite)
  memcpy(g_warp_drawn_cgram, ppu->cgram, sizeof(g_warp_drawn_cgram));
  g_warp_bg1 = BG1HOFS_copy, g_warp_bg2 = BG2HOFS_copy;
}

// Dopo l'HDMA di ogni riga: si ricorda l'onda e la si toglie
void HdWorld_WarpLine(int line) {
  Ppu *ppu = g_zenv.ppu;
  if ((unsigned)line < 241)
    g_warp_line_hofs[line] = ppu->bgLayer[1].hScroll;
  if (g_warp_on && (HDMAEN_copy & 0xc0)) {
    ppu->bgLayer[0].hScroll = g_warp_bg1;
    ppu->bgLayer[1].hScroll = g_warp_bg2;
  }
}

void HdWorld_WarpAfterRender(void) {
  if (!g_warp_on)
    return;
  memcpy(g_zenv.ppu->cgram, g_warp_cgram, sizeof(g_warp_cgram));
  if (!(HDMAEN_copy & 0xc0))
    return;
  // la riga y dello schermo e' la riga y + 1 della PPU (la riga 0 non si vede)
  for (int y = 0; y < 240; y++) {
    int d = (g_warp_line_hofs[y + 1] - BG2HOFS_copy2) & 0x3ff;
    d = d >= 0x200 ? d - 0x400 : d;
    d = d < -127 ? -127 : d > 127 ? 127 : d;
    g_warp_dxf[y] = (float)d;
  }
}

static bool WarpBuffers(int n, int width) {
  n += width * kHdParMaxParts;  // (a row for each thread, WarpPostRows)
  if (n > g_warp_cap) {
    free(g_warp_mask), free(g_warp_row);
    g_warp_mask = malloc(n);
    g_warp_row = malloc(n * 4);
    g_warp_cap = g_warp_mask && g_warp_row ? n : 0;
  }
  return g_warp_cap != 0;
}

typedef struct WarpJob {
  uint8 *pixels;
  int pitch, width, height;
} WarpJob;

static void WarpMaskRows(void *ctx, int part, int begin, int end) {
  const WarpJob *j = (const WarpJob *)ctx;
  for (int y = begin; y < end; y++) {
    const uint32 *row = (const uint32 *)(j->pixels + y * j->pitch);
    uint8 *m = g_warp_mask + y * j->width;
    for (int x = 0; x < j->width; x++) {
      uint32 l = row[x] >> 24;
      m[x] = l == 2 ? 2 : (l == 4 || l == 6) ? 1 : 0;
    }
  }
}

// Prima delle aggiunte HD: quali pixel sono sprite e HUD (alcuni effetti poi
// segnano i loro pixel come sprite, per lo shader)
void HdWorld_WarpMask(uint8 *pixels, int pitch, int width, int height) {
  if (!g_warp_on || !WarpBuffers(width * height, width))
    return;
  WarpJob j = { pixels, pitch, width, height };
  HdPar_For(WarpMaskRows, &j, height);
}

static inline uint32 WarpWhiten(uint32 c, int add, int lo) {
  int r = (c >> 16 & 255) + add, g = (c >> 8 & 255) + add, b = (c & 255) + add;
  r = r > 255 ? 255 : r < lo ? lo : r;
  g = g > 255 ? 255 : g < lo ? lo : g;
  b = b > 255 ? 255 : b < lo ? lo : b;
  return (c & 0xff000000) | r << 16 | g << 8 | b;
}

// Shift of row y of the picture: zoomed out the wave is as many times larger
// as the picture, so on the screen it is the same
static int WarpDx(int y, int height) {
  if (!HdZoom_Big())
    return y < 240 ? (int)g_warp_dxf[y] : 0;
  int fx, fy, fw, fh;
  HdZoom_Frame(&fx, &fy, &fw, &fh);
  float at = (y + 0.5f) * fh / height - 0.5f;
  int r = IntMax((int)at, 0), r2 = IntMin(r + 1, fh - 1);
  float d = g_warp_dxf[r] + (g_warp_dxf[r2] - g_warp_dxf[r]) * (at > r ? at - r : 0);
  return (int)floorf(d * height / fh + 0.5f);
}

static void WarpPostRows(void *ctx, int part, int begin, int end) {
  const WarpJob *j = (const WarpJob *)ctx;
  int width = j->width;
  uint32 *copy = g_warp_row + part * width;
  int add = g_warp_white * 255 / 31, lo = g_warp_floor * 255 / 31;
  bool white = add || lo;
  for (int y = begin; y < end; y++) {
    uint32 *row = (uint32 *)(j->pixels + y * j->pitch);
    const uint8 *m = g_warp_mask + y * width;
    int dx = WarpDx(y, j->height);
    if (dx)
      memcpy(copy, row, width * 4);
    for (int x = 0; x < width; x++) {
      if (m[x] == 2)
        continue;  // l'HUD non ondeggia e non diventa bianco
      uint32 c = row[x];
      if (dx && !m[x]) {
        // il fondale si sposta; dietro gli sprite resta il suo pixel
        int sx = x + dx;
        if (sx >= 0 && sx < width && !m[sx])
          c = copy[sx];
      }
      row[x] = white ? WarpWhiten(c, add, lo) : c;
    }
  }
}

void HdWorld_WarpPost(uint8 *pixels, int pitch, int width, int height) {
  if (!g_warp_on || !g_warp_cap)
    return;
  WarpJob j = { pixels, pitch, width, height };
  HdPar_For(WarpPostRows, &j, height);
}

float HdWorld_WarpWhite(void) {
  int w = g_warp_white > g_warp_floor ? g_warp_white : g_warp_floor;
  return g_warp_on ? w / 31.0f : 0.0f;
}

// (zoomed out the rows of the shader are not these: its clouds do not wave)
const float *HdWorld_WarpRowDx(void) {
  static const float kStill[240];
  return HdZoom_Big() ? kStill : g_warp_dxf;
}

// ---------------------------------------------------------------------------
// Area corrente

static void AreaRect(int head, int *x, int *y, int *size) {
  int i = head & 0x3f;
  *x = kOverworld_OffsetBaseX[i];
  *y = kOverworld_OffsetBaseY[i];
  *size = kOverworldMapIsSmall[i] ? 512 : 1024;
}

// Is (x, y) inside the s x s square at (ax, ay)?
static inline bool InSquare(int x, int y, int ax, int ay, int s) {
  return x >= ax && x < ax + s && y >= ay && y < ay + s;
}

bool HdWorld_InsideCurrentArea(int wx, int wy) {
  int x, y, s;
  AreaRect(overworld_screen_index, &x, &y, &s);
  return InSquare(wx, wy, x, y, s);
}

bool HdWorld_InsideArea(int head, int wx, int wy) {
  int x, y, s;
  AreaRect(head, &x, &y, &s);
  return InSquare(wx, wy, x, y, s);
}

// ---------------------------------------------------------------------------
// Mondo persistente: il gioco dimentica cespugli tagliati, sassi sollevati,
// buche e nemici a ogni cambio d'area. Qui si ricordano per area:
// - le caselle modificate (la lista del gioco memorized_tile_*, che contiene
//   la casella nuova) si copiano a ogni frame e si riscrivono rientrando,
//   prima che il gioco costruisca l'immagine dell'area. Restano finche' Link
//   resta all'aperto;
// - i nemici: quelli sconfitti non ricompaiono, quelli vivi tornano dove
//   erano, con la loro vita e il loro stato (tutti i dati del loro posto nelle
//   tabelle del gioco). Si dimenticano quando la loro area non tocca piu'
//   quella di Link e non e' fra le ultime attraversate (AreaKept, la scia).
// - l'aspetto dei nemici vivi l'ultima volta che erano sullo schermo: cosi'
//   si vedono, fermi, oltre il bordo dell'area quando la loro area non si
//   muove dal vivo;
// - le frecce rimaste piantate nei muri (Ancilla0A_ArrowInTheWall): restano
//   come le caselle e si disegnano qui.
// Entrando in una casa o in un labirinto, e caricando un salvataggio, tutto
// il mondo esterno torna com'era.

// Tutte le caselle cambiate (la lista del gioco ha posto solo per 256): erba
// tagliata, buche della pala, cespugli, sassi...
enum { kMaxExtra = 2048 };
enum { kMaxKilled = 256, kMaxAlive = 16 };
enum { kMaxArrows = 64 };  // per area; oltre, la piu' vecchia sparisce

// Tabelle del gioco con un valore per ogni nemico (indirizzo in g_ram, byte)
typedef struct SpriteField { uint32 addr; uint8 size; } SpriteField;
static const SpriteField kSpriteFields[] = {
  {0xB58,1},{0xB6B,1},{0xB89,1},{0xBA0,1},{0xBB0,1},{0xBC0,2},{0xBE0,1},
  {0xC9A,1},{0xCAA,1},{0xCBA,1},{0xCD2,1},{0xCE2,1},
  {0xD00,1},{0xD10,1},{0xD20,1},{0xD30,1},{0xD40,1},{0xD50,1},{0xD60,1},{0xD70,1},
  {0xD80,1},{0xD90,1},{0xDA0,1},{0xDB0,1},{0xDC0,1},{0xDD0,1},{0xDE0,1},{0xDF0,1},
  {0xE00,1},{0xE10,1},{0xE20,1},{0xE30,1},{0xE40,1},{0xE50,1},{0xE60,1},{0xE70,1},
  {0xE80,1},{0xE90,1},{0xEA0,1},{0xEB0,1},{0xEC0,1},{0xED0,1},{0xEE0,1},{0xEF0,1},
  {0xF00,1},{0xF10,1},{0xF20,1},{0xF30,1},{0xF40,1},{0xF50,1},{0xF60,1},{0xF70,1},
  {0xF80,1},{0xF90,1},
  {0x1F9C2,1},{0x1FA1C,1},{0x1FA2C,1},{0x1FA3C,1},{0x1FA4C,1},
  {0x1F580,1},  // spr_disturbed (vedi "La schermata di ogni nemico")
};
enum { kRecSize = 64 };

typedef struct EnemyRec {
  uint16 blk;
  int x, y, z;
  uint8 data[kRecSize];
} EnemyRec;

// Freccia piantata: i pezzi del suo disegno (sprite 8x8 della prima tabella
// OBJ), rispetto alla sua posizione nel mondo
typedef struct ArrowRec {
  uint16 x, y;
  uint8 n, chr[2], flags[2];
  int8 dx[2], dy[2];
} ArrowRec;

typedef struct AreaState {
  bool used;
  uint32 version;  // cambia solo con le caselle (l'immagine va ridisegnata)
  int n_killed, n_alive;
  // tutte le caselle cambiate, anche quelle che il gioco non mette nella sua
  // lista (erba alta tagliata, buche della pala) o che non ci stanno piu'
  int n_extra;
  uint16 extra_pos[kMaxExtra], extra_val[kMaxExtra];
  uint16 killed[kMaxKilled];
  EnemyRec alive[kMaxAlive];
  int n_arrows;
  ArrowRec arrows[kMaxArrows];
} AreaState;

static AreaState g_states[128];
static uint32 g_state_epoch = 1;
static bool g_any_state;
// entries of the game's list of changed tiles already taken, and their area (TakeGameTiles)
static int g_listed, g_listed_area = -1;

// Nemici che seguono Link fuori dalla loro area (vedi "Nemici che seguono
// Link"): area d'origine e posto nella sua tabella. Stanno nella RAM libera
// dopo le tabelle degli oggetti in volo, cosi' finiscono anche nei
// salvataggi: caricandone uno, o quando l'area d'origine dimentica i suoi
// nemici (Link lontano), l'area non deve rimetterli al loro posto, altrimenti
// ce ne sarebbero due.
#define carried_area ((uint8*)(g_ram+0x1F520))   // 0x80 | area, 0 = nessuna
#define carried_type ((uint8*)(g_ram+0x1F530))
#define carried_blk ((uint16*)(g_ram+0x1F540))

// Frame da cui ogni sprite non guarda il terreno (Sprite_CheckTileProperty),
// nella RAM libera cosi' ogni copia delle aree vicine ha i suoi. Chi non lo
// guarda (corvi, api, pietre degli Octorok...) va dove vuole e passa da
// un'area all'altra; chi cammina resta nella sua area
#define untouched_frames ((uint8*)(g_ram+0x1F560))
enum { kFreeMoverFrames = 16 };

void HdWorld_SpriteFrame(int k) {
  if (untouched_frames[k] < 255)
    untouched_frames[k]++;
}

void HdWorld_SpriteTouchedTiles(int k) {
  untouched_frames[k] = 0;
}

static bool FreeMover(int k) {
  return untouched_frames[k] >= kFreeMoverFrames;
}

// La schermata di ogni nemico. Sullo SNES un nemico viveva solo nella
// schermata di Link; nel mondo unico ognuno "vede" solo attorno a se':
// - la sua "schermata" e' quella del gioco originale, dove un nemico restava
//   attivo fino a 64 pixel oltre lo schermo (256x224) con Link al centro:
//   128 + 64 = 192 pixel in orizzontale, 112 + 64 = 176 in verticale;
//   with the wide screen the game keeps enemies active up to 64 pixels past
//   the side bands and past the 240 rows, so the screen grows by the band
//   and by the extra rows (SightX, SightY);
// - one rule for every enemy and every aspect ratio: an enemy that shows on
//   the screen sees Link (EnemySeesLink), also when Link is not in the middle
//   of the view (world edges, smooth camera). Before, in 18:9 (bands of
//   96 px) an enemy between 192 and 224 px from Link was on screen but did
//   not see him: the red soldier 0x45, who only runs at Link, stood still at
//   the edge of the view;
// - se Link e' fuori dalla sua schermata non lo vede (durante il suo passo
//   crede che Link sia lontanissimo) e non si allontana oltre la stessa
//   distanza dal suo punto di partenza (fa da muro, o torna dov'era);
// - come con le tessere del gioco originale vede Link solo se Link e' nella
//   sua area. Eccezioni: chi lo ha visto e lo sta seguendo (Chasing, lo segue
//   anche fuori dalla sua area) e, con Link nell'area accanto, chi e' a meno di
//   kBorderSight pixel da lui (3 volte Link: un nemico vicino al confine);
// - chi ha perso Link (lo vedeva e ora non piu') non lo insegue piu': per
//   lui Link e' lontanissimo in basso a destra, e prima ci scivolava contro.
//   I soldati tornano a guardarsi intorno e a camminare come prima di
//   vederlo; gli altri restano dove sono (finche' Link non torna o non e' a
//   3 schermate, quando tornano a casa);
// - chi non vede Link non va verso il Link finto: un passo in basso a destra
//   si annulla (il soldato rosso 0x45 corre sempre verso Link: prima
//   scendeva da solo dal castello verso la casa di Link e, avvicinandosi,
//   contava come inseguitore);
// - chi non vede Link non sente neanche i rumori (sprite_alert_flag, per
//   esempio una freccia contro un muro), che nell'originale arrivavano solo
//   ai nemici sullo schermo;
// - un nemico disturbato (ha visto Link o ha perso vita) torna al punto di
//   partenza con la vita piena quando Link e' a piu' di 3 schermate: il
//   gioco lo toglie e lo ricarica dalla tabella dell'area. Lo stesso per i
//   nemici sconfitti, con Link a 3 schermate dal loro punto di partenza;
// - chi ha perso Link fuori dalla sua schermata ed e' fuori dalla vista
//   sparisce e ricompare al suo posto, come nel gioco originale (prima
//   restava dove aveva perso Link, per esempio i fantasmi del cimitero).
enum { kSightX = 192, kSightY = 176, kResetDistance = 3 * 256, kBorderSight = 48 };
// bit 0: disturbato; bit 1: ha visto Link (finche' non lo perde)
#define spr_disturbed ((uint8*)(g_ram+0x1F580))

static int g_sight_k = -1;
static bool g_sight_sees, g_sight_lost;
static uint16 g_sight_lx, g_sight_ly;
static int g_sight_px, g_sight_py;
static uint8 g_sight_hp, g_sight_state, g_sight_alert;

static bool IsAreaEnemy(int k);
static bool PersistOutdoors(void);
static void DropCompanionsOf(int k, int area);
static int SpriteWorldX(int k);
static int SpriteWorldY(int k);
static int HeadAt(int wx, int wy);
static bool Chasing(int k);

static bool SightOn(int k) {
  return PersistOutdoors() && main_module_index == 9 && IsAreaEnemy(k);
}

// The game marked table entry blk of the loaded area as already loaded
static inline bool WasLoaded(int blk) {
  return (overworld_sprite_was_loaded[blk >> 3] & (0x80 >> (blk & 7))) != 0;
}

// Punto di partenza di un nemico dell'area caricata dal suo blocco nella
// tabella (sprite_N_word): angolo in alto a sinistra della casella 16x16
static void BlkHome(uint16 blk, int *hx, int *hy) {
  *hx = (sprcoll_x_base & 0xff00) + ((blk >> 8 & 3) << 8) + (blk << 4 & 0xf0);
  *hy = (sprcoll_y_base & 0xff00) + ((blk >> 10) << 8) + (blk & 0xf0);
}

// Centre of the 16x16 starting square of the table entry blk
static void BlkCenter(uint16 blk, int *hx, int *hy) {
  BlkHome(blk, hx, hy);
  *hx += 8, *hy += 8;
}

// Punto di partenza (centro) del nemico k
static void HomeOf(int k, int *hx, int *hy) {
  BlkCenter(sprite_N_word[k], hx, hy);
}

// Half size of an enemy's screen: kSightX/kSightY plus the wide screen band
// and half of the extra rows (240 instead of 224)
static int SightX(void) {
  return kSightX + g_zenv.ppu->extraLeftRight;
}
static int SightY(void) {
  return kSightY + ((g_zenv.ppu->renderFlags & kPpuRenderFlags_Height240) ? 8 : 0);
}

// Distanza "a rettangolo": vale kSightLimit sul bordo della schermata
#define kSightLimit (SightX() * SightY())
static int Dist2(int x0, int y0, int x1, int y1) {
  int dx = abs(x1 - x0) * SightY(), dy = abs(y1 - y0) * SightX();
  return dx > dy ? dx : dy;
}

void HdWorld_SpriteSpawned(int k) {
  spr_disturbed[k] = 0;
  // The game writes the area in the first step of the enemy
  // (SpritePrep_LoadProperties). With the continuous world the change of area
  // ends before that step, and Sprite_InitializeSlots found here the area of
  // whoever had the slot before: it removed the new enemy (a talking tree),
  // which then counted as defeated
  if (PersistOutdoors())
    sprite_room[k] = overworld_area_index;
}

// Nemici tolti da ResetEnemy: tornano a casa solo quando la telecamera non
// inquadra la casa (prima ricomparivano subito, anche sotto gli occhi di
// Link: il corvo che scappa tornava al suo posto e attaccava di nuovo)
static uint8 g_hold[128][0x200];

// Toglie il nemico: Sprite_OverworldLoadAllEnemies lo ricarica al suo posto
// con la vita piena
static void ResetEnemy(int k) {
  uint16 blk = sprite_N_word[k];
  uint8 bit = 0x80 >> (blk & 7);
  DropCompanionsOf(k, BYTE(overworld_screen_index));  // reloaded, it makes them again
  sprite_state[k] = 0;
  spr_disturbed[k] = 0;
  overworld_sprite_was_loaded[blk >> 3] &= ~bit;
  g_hold[BYTE(overworld_screen_index) & 0x7f][blk >> 3] |= bit;
}

bool HdWorld_LiveView(void) {
  return g_view_valid && !g_hd_neighbor_tick && HdWorld_Active();
}

// Regola unica per gli effetti che riguardano "lo schermo" (Bombos, Etere,
// fuoco e ghiaccio sulle caselle...): il riquadro del mondo che si vede
// davvero, cioe' la telecamera mostrata (anche quella libera del mondo
// continuo, g_cam_dx) con le fasce dello schermo largo e le righe in piu'.
// Mai la telecamera del gioco a 256 px (BG2HOFS_copy2 da solo).
void HdWorld_ScreenRect(int *x, int *y, int *w, int *h) {
  Ppu *ppu = g_zenv.ppu;
  int ext = ppu->extraLeftRight;
  int ox, oy;
  HdWorld_ScreenOrigin(&ox, &oy);
  *x = ox - ext, *y = oy;
  *w = 256 + 2 * ext;
  *h = (ppu->renderFlags & kPpuRenderFlags_Height240) ? 240 : 224;
}

// Angolo in alto a sinistra dei 256 px centrali dello schermo mostrato (dove
// il gioco originale mette x = 0): per gli effetti posizionati con una tavola
// fatta per lo schermo (oggetti che cadono, sassi, fulmini dall'alto). Nel
// passo delle copie delle aree vicine la telecamera della copia e' gia' la
// vista (SetLiveCamera, una riga piu' su)
void HdWorld_ScreenOrigin(int *x, int *y) {
  if (g_hd_neighbor_tick) {
    *x = BG2HOFS_copy2, *y = (uint16)(BG2VOFS_copy2 + 1);
    return;
  }
  *x = (uint16)(BG2HOFS_copy2 + g_cam_dx);
  *y = (uint16)(BG2VOFS_copy2 + g_cam_dy);
}

bool HdWorld_BoxInView(int x, int y, int w, int h, int m) {
  int px, py, pw, ph;
  if (HdZoom_InScene() && HdZoom_PictureWorld(&px, &py, &pw, &ph))
    return x + w + m > px && x - m < px + pw && y + h + m > py && y - m < py + ph;
  int ext = g_zenv.ppu->extraLeftRight;
  return x + w + m > g_view_wx - ext && x - m < g_view_wx + 256 + ext &&
         y + h + m > g_view_wy && y - m < g_view_wy + 240;
}

// Il quadrato 16x16 (uno sprite) in (x, y) tocca la vista allargata di m
static bool InView(int x, int y, int m) {
  return HdWorld_BoxInView(x, y, 16, 16, m);
}

// Sprite_OverworldLoadAllEnemies: vero se il nemico tolto deve ancora
// aspettare (la sua casa e' nella vista, con 32 pixel di margine)
bool HdWorld_HoldReload(uint16 blk) {
  uint8 *hold = &g_hold[BYTE(overworld_screen_index) & 0x7f][blk >> 3], bit = 0x80 >> (blk & 7);
  if (!(*hold & bit))
    return false;
  int hx, hy;
  BlkHome(blk, &hx, &hy);
  if (InView(hx, hy, 32))
    return true;
  *hold &= ~bit;
  return false;
}

// Corvo che scappa e avvoltoio sveglio: come nell'originale volano finche'
// escono dalla vista, poi spariscono (l'avvoltoio sveglio lontano da Link
// sparisce subito e torna a dormire a casa).
// Also the Haunted Grove animals (0x9e-0xa0) running away when the flute boy
// vanishes: their "own screen" wall parked them just outside the area, seen
// in the wide band
static bool FliesUntilOffscreen(int k) {
  return (sprite_type[k] == 0x00 && sprite_ai_state[k] == 3) ||
         (sprite_type[k] == 0x01 && sprite_ai_state[k] == 1) ||
         (sprite_type[k] >= 0x9e && sprite_type[k] <= 0xa0 && sprite_ai_state[k] != 0);
}

// Unica regola della vista (before the area check of HdWorld_SpriteBegin):
// Link within the enemy's screen, or the enemy (16x16 at x, y) on the screen
// shown, so that nothing seen on screen stands still for lack of Link
static bool EnemySeesLink(int x, int y, int lx, int ly) {
  return Dist2(x + 8, y + 8, lx, ly) <= kSightLimit ||
         (g_view_valid && InView(x, y, 0));
}

void HdWorld_SpriteBegin(int k) {
  g_sight_k = -1;
  g_sight_lost = false;
  if (!sprite_state[k] || !SightOn(k))
    return;
  // chi sta cadendo, affogando, esplodendo, morendo o bruciando (stati 1-7)
  // non guarda Link: un soldato ucciso mentre inseguiva restava in stato 3/4
  // e perdendo Link riceveva sprite_delay_main 160, che allunga la morte
  // (lo sbuffo di SpriteDeath_DrawPoof ricomincia ogni 32 e moriva 4 volte)
  if (sprite_state[k] < 8 || HdWorld_SpriteParked(k))
    return;
  g_sight_k = k;
  g_sight_px = SpriteWorldX(k), g_sight_py = SpriteWorldY(k);
  g_sight_hp = sprite_health[k], g_sight_state = sprite_state[k];
  int lx = link_x_coord + 8, ly = link_y_coord + 12;
  g_sight_sees = EnemySeesLink(g_sight_px, g_sight_py, lx, ly);
  if (g_sight_sees && HeadAt(lx, ly) != BYTE(overworld_screen_index) && !((spr_disturbed[k] & 2) && Chasing(k))) {
    int dx = abs(g_sight_px + 8 - lx), dy = abs(g_sight_py + 8 - ly);
    g_sight_sees = (dx > dy ? dx : dy) <= kBorderSight;
  }
  // il corvo che scappa (Sprite_Raven, stato 3) continua a volare via da
  // Link e l'avvoltoio sveglio (Sprite_01_Vulture_bounce, stato 1)
  // continua a girargli attorno, anche fuori dalla loro schermata, finche'
  // escono dalla vista
  if (FliesUntilOffscreen(k))
    g_sight_sees = true;
  if (g_sight_sees) {
    spr_disturbed[k] = 3;
    return;
  }
  if (spr_disturbed[k] & 2) {
    uint8 t = sprite_type[k];
    if (t >= 0x41 && t <= 0x43 && !sprite_C[k]) {
      // soldato (Guard_Main): smette di inseguire e si guarda intorno
      if (sprite_ai_state[k] == 3 || sprite_ai_state[k] == 4) {
        sprite_ai_state[k] = 2;
        sprite_delay_main[k] = 160;
        sprite_x_vel[k] = sprite_y_vel[k] = 0;
      }
      spr_disturbed[k] &= ~2;
    } else {
      // gli altri si fermano per questo passo e poi tornano a fare quello che
      // facevano senza Link. Prima il segno restava: chi aveva visto Link
      // veniva rimesso al suo posto a ogni passo e restava fermo per sempre
      // appena oltre la vista (i granchi del Lago Hylia sul bordo dello
      // schermo largo)
      g_sight_lost = true;
      spr_disturbed[k] &= ~2;
    }
  }
  g_sight_alert = sprite_alert_flag;
  sprite_alert_flag = 0;
  // Link lontano: per questo nemico sta molto piu' in la' (anche il byte
  // basso della distanza e' grande, per chi guarda solo quello)
  g_sight_lx = link_x_coord, g_sight_ly = link_y_coord;
  link_x_coord = g_sight_px + 0x780;
  link_y_coord = g_sight_py + 0x780;
}

void HdWorld_SpriteEnd(int k, bool offscreen) {
  if (g_sight_k != k)
    return;
  g_sight_k = -1;
  if (!g_sight_sees) {
    link_x_coord = g_sight_lx, link_y_coord = g_sight_ly;
    sprite_alert_flag = g_sight_alert;
  }
  if (!sprite_state[k] || HdWorld_SpriteParked(k))
    return;  // (parked by the game in this step: not put back where it was)
  // l'avvoltoio si sveglia 160 fotogrammi dopo essere comparso: qui conta
  // solo il tempo con Link nella sua schermata
  if (sprite_type[k] == 0x01 && sprite_ai_state[k] == 0 && !g_sight_sees)
    sprite_subtype2[k] = 0;
  // corvo o avvoltoio fuori dalla vista: sparisce come nell'originale e
  // torna al suo posto quando la telecamera non lo inquadra (HdWorld_HoldReload)
  if (offscreen && FliesUntilOffscreen(k)) {
    ResetEnemy(k);
    return;
  }
  if (g_sight_state == 9 && sprite_state[k] == 9 && sprite_health[k] < g_sight_hp)
    spr_disturbed[k] |= 1;
  // (non il primo passo: SpritePrep sposta molti nemici di 8 pixel in basso a
  // destra, per esempio le statue del Deserto della Pazzia)
  if (!g_sight_sees && (g_sight_lost || (g_sight_state != 8 && SpriteWorldX(k) > g_sight_px && SpriteWorldY(k) > g_sight_py))) {
    // ha perso Link (resta dov'e') o va verso il Link finto
    Sprite_SetX(k, g_sight_px);
    Sprite_SetY(k, g_sight_py);
  }
  if (g_sight_sees || !IsAreaEnemy(k))
    return;
  // oltre il raggio da casa si puo' solo tornare indietro
  int hx, hy;
  HomeOf(k, &hx, &hy);
  int now = Dist2(SpriteWorldX(k) + 8, SpriteWorldY(k) + 8, hx, hy);
  int before = Dist2(g_sight_px + 8, g_sight_py + 8, hx, hy);
  if (now > kSightLimit && now > before) {
    Sprite_SetX(k, g_sight_px);
    Sprite_SetY(k, g_sight_py);
    now = before;
  }
  if (offscreen && now > kSightLimit)
    ResetEnemy(k);
}

// Sprite_CheckTileProperty: il punto (x, y) oltre il raggio da casa, e piu'
// lontano del nemico, fa da muro (cosi' chi cammina si gira come davanti a
// un ostacolo)
bool HdWorld_LeashWall(int k, uint16 x, uint16 y) {
  if (g_sight_k != k || g_sight_sees)
    return false;
  int hx, hy;
  HomeOf(k, &hx, &hy);
  int d = Dist2(x, y, hx, hy);
  return d > kSightLimit &&
         d > Dist2(SpriteWorldX(k) + 8, SpriteWorldY(k) + 8, hx, hy);
}

// Sprite_SpawnProbeAlways: le sonde dei soldati (che "vedono" Link quando lo
// toccano) usano solo i posti 0-9. Col mondo tutto attivo un'area con molti
// nemici li occupa tutti (0x75 nel Mondo delle Tenebre ne elenca 22) e i soldati
// non vedevano mai Link: chi lo vede puo' usare anche i posti 10-14 (il 15
// resta ai colpi dei nemici)
bool HdWorld_ProbeMoreSlots(int k) {
  return g_sight_k == k && g_sight_sees;
}

// Nemici sconfitti gia' fatti ricomparire mentre Link era lontano: alcuni
// (legati agli eventi) il gioco li toglie appena caricati, e senza questo
// ricomparirebbero a ogni frame. Si libera quando Link torna vicino.
static uint8 g_revived[128][0x200];

// Nemici che hanno perso Link fuori dalla loro area e aspettano di tornare a
// casa (HdWorld_CarriedLost): restano sconfitti finche' Link e' nella loro area
enum { kMaxHoming = 32 };
static struct { uint8 area; uint16 blk; } g_homing[kMaxHoming];
static int g_n_homing;
static void ReturnHome(int a, uint16 blk);
static void ReturnHomeWhenAway(void);

static bool IsHoming(int a, uint16 blk) {
  for (int i = 0; i < g_n_homing; i++)
    if (g_homing[i].area == a && g_homing[i].blk == blk)
      return true;
  return false;
}

static bool FarFromLink(int x, int y, int lx, int ly) {
  int dx = abs(x - (lx + 8)), dy = abs(y - (ly + 12));
  return (dx > dy ? dx : dy) > kResetDistance;
}

// Vero se il nemico (area, posto nella tabella) segue Link nel gioco vero:
// la sua area lo conta sconfitto, ma non deve ricomparire (main_ram = RAM
// del gioco vero, anche durante il passo di una copia)
static bool CarriedFrom(const uint8 *main_ram, int area, uint16 blk) {
  for (int k = 0; k < 16; k++)
    if (main_ram[0x1F520 + k] == (0x80 | area) &&
        (main_ram[0x1F540 + k * 2] | main_ram[0x1F541 + k * 2] << 8) == blk)
      return true;
  return false;
}

// The running man of Kakariko (0x74): in the original he runs off the
// screen and is gone, and he is back at his place at every change of
// screen. Here, once he ran, he is gone as soon as he is out of sight
// (kept as loaded, so the area does not reload him) and he is back at his
// place when Link is out of the village area.
// The two snitch ladies (0x34, 0x3D) follow the same rule: once they told
// the guards they go into their house and the game removes them; they are
// back at their place when Link is out of the village area
enum { kMaxRunnersGone = 4 };
static struct { uint8 area; uint16 blk; } g_runner_gone[kMaxRunnersGone];
static int g_n_runners_gone;

static bool RunnerGone(int a, uint16 blk) {
  for (int i = 0; i < g_n_runners_gone; i++)
    if (g_runner_gone[i].area == a && g_runner_gone[i].blk == blk)
      return true;
  return false;
}

static bool IsSnitchLady(int k) {
  return sprite_type[k] == 0x34 || (sprite_type[k] == 0x3d && !sprite_subtype[k]);
}

static void UpdateRunningMen(int lx, int ly) {
  int area = BYTE(overworld_screen_index) & 0x7f;
  bool inside = HdWorld_InsideCurrentArea(lx + 8, ly + 12);
  for (int k = 0; k < 16; k++) {
    if (IsAreaEnemy(k) && IsSnitchLady(k) && sprite_ai_state[k]) {
      if (!inside)
        ResetEnemy(k);
      else if (sprite_ai_state[k] >= 3 && !RunnerGone(area, sprite_N_word[k]) &&
               g_n_runners_gone < kMaxRunnersGone) {
        // in her house: the game removes her on her next step
        g_runner_gone[g_n_runners_gone].area = area;
        g_runner_gone[g_n_runners_gone++].blk = sprite_N_word[k];
      }
      continue;
    }
    if (!IsAreaEnemy(k) || sprite_type[k] != 0x74)
      continue;
    int x = SpriteWorldX(k), y = SpriteWorldY(k), hx, hy;
    HomeOf(k, &hx, &hy);
    bool moved = sprite_ai_state[k] != 0 || sprite_B[k] != 0 ||
                 abs(x + 8 - hx) > 8 || abs(y + 8 - hy) > 8;
    if (!moved)
      continue;
    if (!inside) {
      ResetEnemy(k);  // Link left the village: back home
    } else if (!InView(x, y, 32) && g_n_runners_gone < kMaxRunnersGone) {
      g_runner_gone[g_n_runners_gone].area = area;
      g_runner_gone[g_n_runners_gone++].blk = sprite_N_word[k];
      sprite_state[k] = 0;  // gone, as off the screen in the original
      spr_disturbed[k] = 0;
    }
  }
  if (inside)
    return;
  for (int i = 0; i < g_n_runners_gone;) {
    if (g_runner_gone[i].area != area) {
      i++;
      continue;
    }
    uint16 blk = g_runner_gone[i].blk;
    uint8 bit = 0x80 >> (blk & 7);
    bool active = false;  // already reloaded by the game (area loaded again)
    for (int k = 0; k < 16 && !active; k++)
      active = sprite_state[k] && sprite_N_word[k] == blk;
    if (!active) {
      overworld_sprite_was_loaded[blk >> 3] &= ~bit;  // reloaded at his place
      g_hold[area][blk >> 3] |= bit;                  // when it is out of view
    }
    g_runner_gone[i] = g_runner_gone[--g_n_runners_gone];
  }
}

// Con Link a piu' di 3 schermate i nemici disturbati tornano come all'inizio
// e quelli sconfitti ricompaiono (Sprite_OverworldLoadAllEnemies li ricarica
// dalla tabella dell'area)
static void ResetFarEnemies(int lx, int ly, const uint8 *main_ram) {
  UpdateRunningMen(lx, ly);
  for (int k = 0; k < 16; k++)
    if (IsAreaEnemy(k) && spr_disturbed[k] && !HdWorld_SpriteParked(k) && FarFromLink(SpriteWorldX(k) + 8, SpriteWorldY(k) + 8, lx, ly))
      ResetEnemy(k);
  int area = BYTE(overworld_screen_index) & 0x7f;
  uint8 *revived = g_revived[area];
  for (int blk = 0; blk < 0x1000; blk++) {
    uint8 t = sprite_where_in_overworld[blk], bit = 0x80 >> (blk & 7);
    if (!t || t >= 0xf4)
      continue;
    int hx, hy;
    BlkCenter(blk, &hx, &hy);
    if (!FarFromLink(hx, hy, lx, ly)) {
      revived[blk >> 3] &= ~bit;
      continue;
    }
    if (!(overworld_sprite_was_loaded[blk >> 3] & bit) || (revived[blk >> 3] & bit))
      continue;
    bool active = false;
    for (int k = 0; k < 16 && !active; k++)
      active = sprite_state[k] && sprite_N_word[k] == blk;
    if (!active && !CarriedFrom(main_ram, area, blk) && !IsHoming(area, blk) &&
        !RunnerGone(area, blk)) {
      overworld_sprite_was_loaded[blk >> 3] &= ~bit;
      revived[blk >> 3] |= bit;
    }
  }
}

// Nemico dell'area da togliere per fare posto (torna a casa con
// ResetEnemy), fra i posti 0-last tranne skip, il piu' lontano da Link:
// - kPickFar: tranquillo (non disturbato), oltre una volta e mezza la schermata;
// - kPickOffView: tranquillo, fuori dalla vista con kBorderSight di margine
//   (sullo SNES/GBA non sarebbe ancora caricato);
// - kPickOffViewAny: come kPickOffView, anche se disturbato.
// Mai chi e' in mano a Link o lanciato (stato 10, o diverso da 9). -1 se non c'e'
enum { kPickFar, kPickOffView, kPickOffViewAny };
static int PickAreaEnemy(int skip, int last, int mode) {
  int lx = link_x_coord + 8, ly = link_y_coord + 12;
  int far = -1, far_d = mode == kPickFar ? kSightLimit * 3 / 2 : -1;
  for (int j = 0; j <= last; j++) {
    if (j == skip || sprite_state[j] != 9 || !IsAreaEnemy(j) || (spr_disturbed[j] && mode != kPickOffViewAny))
      continue;
    int x = SpriteWorldX(j), y = SpriteWorldY(j);
    if (mode != kPickFar && InView(x, y, kBorderSight))
      continue;
    int d = Dist2(x + 8, y + 8, lx, ly);
    if (d > far_d)
      far = j, far_d = d;
  }
  return far;
}

// Le tabelle del gioco hanno 16 posti e i nemici dell'area ne usano al
// massimo 14 (0-13); alcune aree, soprattutto nel Mondo delle Tenebre, ne
// hanno di piu' (0x75 ne elenca 22) e con tutti i nemici caricati qualcuno
// restava fuori. Quando non c'e' posto, il nemico non caricato con la casa
// piu' vicina a Link, dentro la schermata di Link, prende il posto del nemico
// tranquillo (non disturbato) piu' lontano, oltre una volta e mezza la
// schermata: quello tolto torna a casa quando c'e' di nuovo posto. Uno
// scambio per frame, dopo Sprite_OverworldLoadAllEnemies.
static void MakeRoomNearLink(void) {
  int lx = link_x_coord + 8, ly = link_y_coord + 12;
  int best = -1, best_d = kSightLimit + 1;
  for (int blk = 0; blk < 0x1000; blk++) {
    uint8 t = sprite_where_in_overworld[blk];
    if (!t || t >= 0xf4 || WasLoaded(blk))
      continue;
    // a held enemy cannot be loaded yet (HdWorld_HoldReload): picking it made
    // room for nothing, removing one far enemy per frame
    if (HdWorld_HoldReload(blk))
      continue;
    int hx, hy;
    BlkCenter(blk, &hx, &hy);
    int d = Dist2(hx, hy, lx, ly);
    if (d < best_d)
      best = blk, best_d = d;
  }
  if (best < 0)
    return;
  // stessi posti di Overworld_AllocSprite
  uint8 type = sprite_where_in_overworld[best] - 1;
  int last = type == 0x58 ? 4 : type == 0xd0 ? 5 : (type == 0xeb || type == 0x53 || type == 0xf3) ? 14 : 13;
  int far = PickAreaEnemy(-1, last, kPickFar);
  if (far < 0)
    return;
  ResetEnemy(far);
  Overworld_LoadProximaSpriteIfAlive(best);
}

static void MarkCarried(int k, int area, uint16 blk) {
  carried_area[k] = 0x80 | (area & 0x7f);
  carried_type[k] = sprite_type[k];
  carried_blk[k] = blk;
}

static bool IsMarkedCarried(int k) {
  return (carried_area[k] & 0x80) && sprite_state[k] && sprite_type[k] == carried_type[k] &&
         sprite_N_word[k] == 0xffff;
}

// L'area a conta come sconfitti i suoi nemici che ora seguono Link
static void KeepCarriedKilled(int a) {
  AreaState *st = &g_states[a];
  for (int k = 0; k < 16; k++) {
    if (!IsMarkedCarried(k) || (carried_area[k] & 0x7f) != a)
      continue;
    int i = 0;
    while (i < st->n_killed && st->killed[i] != carried_blk[k])
      i++;
    if (i == st->n_killed && st->n_killed < kMaxKilled)
      st->killed[st->n_killed++] = carried_blk[k];
    st->used = true;
    g_any_state = true;
  }
}

static bool PersistOn(void) {
  return FeatureOn() && BYTE(overworld_screen_index) < 0x80;
}

// Persistent world on and Link outdoors
static bool PersistOutdoors(void) {
  return PersistOn() && !player_is_indoors;
}

// Gioco normale (senza il mondo continuo), all'aperto: frecce piantate e
// oggetti caduti restano anche qui, fino al cambio d'area (NormalGameArrows)
static bool KeepInNormalGame(void) {
  return !FeatureOn() && BYTE(overworld_screen_index) < 0x80 && !player_is_indoors;
}

// Oggetto caduto che sparisce da solo (cuori, rupie, bombe, frecce, magia,
// fata: sprite_stunned e' il suo tempo), non messo dalla tabella dell'area
static bool IsTimedDrop(int k) {
  return sprite_type[k] >= 0xd8 && sprite_type[k] <= 0xe6 && sprite_stunned[k] && sprite_N_word[k] >= 0x1000;
}

// Al chiuso (dungeon e case) le frecce piantate restano nella stanza
// corrente e si dimenticano cambiando stanza (HdWorld_Composite): sono solo
// un disegno, senza effetti sul gioco. Non nelle stanze buie, dove
// resterebbero illuminate
static ArrowRec g_room_arrows[kMaxArrows];
static int g_room_n_arrows, g_room_arrows_room = -1;
static bool g_arrows_loaded;  // HdWorld_MemoryLoaded: HdWorld_AfterLoad keeps them

static void ForgetEnemies(int i) {
  g_states[i].n_killed = g_states[i].n_alive = 0;
}

static void LiveDropAll(void);
static void LiveDropArea(int a);
struct LiveArea;
static bool LiveTakeIn(struct LiveArea *la, int k);
static void TrailClear(void);

void HdWorld_ResetStates(void) {
  // anche i cespugli bruciati ricrescono: niente macchie all'uscita
  // (playing inside a house or cave the list holds the room's frozen water:
  // hd_burn.c clears it itself when the room changes)
  if (!(player_is_indoors && main_module_index == 7))
    HdBurn_Reset();
  LiveDropAll();
  g_n_homing = 0;  // il mondo riparte: tutti i nemici tornano a casa
  g_n_runners_gone = 0;
  TrailClear();
  g_listed_area = -1;
  if (!g_any_state)
    return;
  memset(g_states, 0, sizeof(g_states));
  memset(g_hold, 0, sizeof(g_hold));
  for (int i = 0; i < 128; i++)
    ForgetEnemies(i);
  g_state_epoch++;
  g_any_state = false;
}

// Changing world (mirror, portals, the Pyramid) forgets everything, as going
// indoors does (user's choice, 07/11/2026): the original reloads the area from
// scratch and some scenes rely on it (the flute boy and his animals came back
// in the original, not with the remembered world). Called before the area's
// remembered tiles and enemies are applied (HdWorld_EnterAreaTiles,
// HdWorld_RestoreKilled) and when the current area is remembered
static int g_mem_world = -1;
static void ForgetOnWorldChange(void) {
  if (g_hd_neighbor_tick || player_is_indoors)
    return;
  int w = BYTE(overworld_screen_index) & 0x40;
  if (g_mem_world >= 0 && w != g_mem_world)
    HdWorld_ResetStates();
  g_mem_world = w;
}

static uint32 StateVersion(int head) {
  return g_state_epoch * 65536 + g_states[head & 0x7f].version;
}

// Distanza fra due aree in quadrati di mappa (0 = si toccano); altro mondo = lontanissimo
static int AreaGap(int a, int b) {
  if ((a ^ b) & 0x40)
    return 99;
  int ax, ay, as, bx, by, bs;
  AreaRect(a, &ax, &ay, &as);
  AreaRect(b, &bx, &by, &bs);
  int gx = bx >= ax + as ? bx - (ax + as) : ax >= bx + bs ? ax - (bx + bs) : 0;
  int gy = by >= ay + as ? by - (ay + as) : ay >= by + bs ? ay - (by + bs) : 0;
  return (gx > gy ? gx : gy) / 512;
}

// Scia di Link (scelta dell'utente, 02/11/2026). Restano in memoria (copia
// dal vivo e nemici ricordati) solo le aree che toccano quella di Link, anche
// in diagonale, e le ultime kTrailLen aree attraversate; le altre si
// scaricano e i loro nemici ripartono da quelli di partenza. Quando serve un
// posto per un'azione di Link (HdWorld_FreeSlot) si tolgono per primi gli
// ospiti arrivati dalle aree piu' vecchie della scia
enum { kTrailLen = 3 };
static int g_last_head = -1;  // area di Link all'ultimo frame di gioco (TrackMain)
static int g_trail[kTrailLen] = { -1, -1, -1 };  // [0] = l'ultima lasciata

static void TrailClear(void) {
  for (int i = 0; i < kTrailLen; i++)
    g_trail[i] = -1;
}

// Posto nella scia (0 = l'ultima lasciata, kTrailLen-1 = la piu' vecchia), -1 se non c'e'
static int TrailRank(int head) {
  for (int i = 0; i < kTrailLen; i++)
    if (g_trail[i] >= 0 && (g_trail[i] & 0x7f) == (head & 0x7f))
      return i;
  return -1;
}

// Link passa dall'area old all'area cur: old va in testa alla scia, cur ne
// esce (ora e' l'area di Link). Con un salto (Ocarina, altro mondo, uscita da
// una casa lontana) la scia riparte da zero
static void TrailPush(int old, int cur) {
  if (old < 0 || (old & 0x7f) == (cur & 0x7f))
    return;
  if (AreaGap(old, cur) != 0) {
    TrailClear();
    return;
  }
  int keep[kTrailLen], n = 0;
  for (int i = 0; i < kTrailLen; i++) {
    int h = g_trail[i];
    if (h >= 0 && (h & 0x7f) != (cur & 0x7f) && (h & 0x7f) != (old & 0x7f))
      keep[n++] = h;
  }
  g_trail[0] = old;
  for (int i = 1; i < kTrailLen; i++)
    g_trail[i] = i - 1 < n ? keep[i - 1] : -1;
}

// L'area resta in memoria: e' quella di Link, la tocca o e' nella scia
static bool AreaKept(int head, int cur) {
  return AreaGap(head, cur) == 0 || TrailRank(head) >= 0;
}

static int SpriteWorldX(int k) { return sprite_x_hi[k] << 8 | sprite_x_lo[k]; }
static int SpriteWorldY(int k) { return sprite_y_hi[k] << 8 | sprite_y_lo[k]; }

// The game itself put the sprite far off the world (high byte 0x80, past any
// area), to hide it while its other pieces still show: the Swamola under
// water (its body follows the head's past places and sinks one piece at a
// time). The world rules leave it alone until it comes back: before, the
// head was put back in its area (pieces in the wrong place) or, flying free,
// removed as out of view (the whole worm vanished before sinking)
bool HdWorld_SpriteParked(int k) {
  return ((sprite_x_hi[k] | sprite_y_hi[k]) & 0x80) != 0;
}

// Nemico messo dal gioco leggendo la tabella dell'area (non un proiettile o
// un oggetto comparso durante il gioco)
static bool IsAreaEnemy(int k) {
  uint16 blk = sprite_N_word[k];
  if (!sprite_state[k] || blk >= 0x1000)
    return false;
  if (!WasLoaded(blk))
    return false;
  uint8 t = sprite_where_in_overworld[blk];
  return t && t < 0xf4 && (uint8)(t - 1) == sprite_type[k];
}

// Area enemies that create other sprites when they appear (in their
// SpritePrep: the bully of the pink ball, Debirando in its pit, the eyes of
// the talking trees, the antifairy circles...). Those sprites
// are not in the area table, so the persistent world must not bring such an
// enemy back "as it was": it reappears new, with them, as in the original.
// Learned once per area and type, running the preparation on a copy of the
// game RAM with the other slots free. Only what the game never removes off
// screen (sprite_defl_bits bit 7) counts: not the probes a soldier sends
// while its preparation runs its first steps.
typedef struct CompanionInfo { uint8 known, n, types[4]; } CompanionInfo;
static CompanionInfo g_companions[128][256];
static uint8 g_probe_ram[0x20000];

static const CompanionInfo *Companions(int k, int area) {
  CompanionInfo *ci = &g_companions[area & 0x7f][sprite_type[k]];
  if (ci->known)
    return ci;
  memcpy(g_probe_ram, g_ram, sizeof(g_probe_ram));
  for (int j = 0; j < 16; j++)
    if (j != k)
      sprite_state[j] = 0;
  sprite_state[k] = 8;
  int spawner = g_hd_spawner;
  g_hd_spawner = k;
  SpriteModule_Initialize(k);
  g_hd_spawner = spawner;
  uint8 types[4];
  int n = 0;
  for (int j = 0; j < 16; j++)
    if (j != k && sprite_state[j] && (sprite_defl_bits[j] & 0x80) && n < 4)
      types[n++] = sprite_type[j];
  memcpy(g_ram, g_probe_ram, sizeof(g_probe_ram));
  ci->known = 1, ci->n = n;
  memcpy(ci->types, types, n);
  return ci;
}

static bool HasCompanions(int k) {
  return IsAreaEnemy(k) && Companions(k, BYTE(overworld_screen_index))->n != 0;
}

// Mondo vivo: un nemico dell'area che esce dalla vista continua a muoversi
// senza disegnarsi (g_sprite_offscreen, in Sprite_PrepOamCoordOrDoubleRet)
// invece di sparire e ricomparire al punto di partenza.
// Anche gli oggetti caduti che spariscono da soli (IsTimedDrop) restano
// finche' il tempo non scade, invece di sparire appena escono dalla vista.
// Lo stesso per gli ospiti (nemici arrivati da un'altra area, anche quelli
// lanciati da Link): spariscono solo quando Link esce dall'area in cui si
// trovano (HdWorld_BeforeNewSprites; scelta dell'utente, 02/11/2026)
bool HdWorld_KeepOffscreen(int k) {
  if (!PersistOutdoors())
    return false;
  return IsTimedDrop(k) || IsAreaEnemy(k) || (!g_hd_neighbor_tick && IsMarkedCarried(k));
}

// Lo stesso per gli oggetti caduti nel gioco normale (fuori dalla telecamera
// del gioco)
bool HdWorld_KeepDropNormal(int k) {
  return KeepInNormalGame() && IsTimedDrop(k);
}

// I nemici dell'area di Link restano nella loro area: il bordo fa da muro
// come nel gioco originale (chi segue Link ha sprite_N_word 0xffff).
// In the copies of the neighbouring areas the edge is a wall too for who may
// not cross it (LiveTick lets only Link's followers into his area). Before,
// LiveTick only put them back inside after the step: with no wall hit they
// never turned, and a Moblin walking towards the far Link (to the bottom
// right) stood pressed against the right edge for ever
static bool IsFollower(int k, uint8 chase);
static const uint8 *g_live_chase;  // inseguimento nella copia che fa il passo
bool HdWorld_ConfinedToArea(int k) {
  if (!PersistOutdoors() || !IsAreaEnemy(k) || FreeMover(k))
    return false;
  return !g_hd_neighbor_tick || !IsFollower(k, g_live_chase ? g_live_chase[k] : 0);
}

// Riporta dentro la sua area un nemico che ne e' uscito: dov'era prima, o
// (se anche li' era fuori, per esempio in un salvataggio) appena dentro il bordo
static void KeepInArea(int k, int ox, int oy, bool old_valid, int ax, int ay, int as) {
  int x = SpriteWorldX(k), y = SpriteWorldY(k);
  if (InSquare(x + 8, y + 8, ax, ay, as))
    return;
  if (old_valid && InSquare(ox + 8, oy + 8, ax, ay, as)) {
    x = ox, y = oy;
  } else {
    x = x < ax ? ax : x > ax + as - 16 ? ax + as - 16 : x;
    y = y < ay ? ay : y > ay + as - 16 ? ay + as - 16 : y;
  }
  Sprite_SetX(k, x);
  Sprite_SetY(k, y);
}

// Tutti i dati di un nemico (le tabelle di kSpriteFields), da e verso un record
static void SaveFields(int k, uint8 *d) {
  for (int f = 0; f < countof(kSpriteFields); f++) {
    const SpriteField *sf = &kSpriteFields[f];
    memcpy(d, g_ram + sf->addr + k * sf->size, sf->size);
    d += sf->size;
  }
}

static void LoadFields(int k, const uint8 *d) {
  for (int f = 0; f < countof(kSpriteFields); f++) {
    const SpriteField *sf = &kSpriteFields[f];
    memcpy(g_ram + sf->addr + k * sf->size, d, sf->size);
    d += sf->size;
  }
}

// Sprites of a scene the original replays each time Link enters the area,
// never remembered (neither alive nor gone): the Haunted Grove's flute boy
// (0x2e, he vanishes when Link comes near) and his animals (0x9e-0xa0, they
// run away then). Remembered, the boy stayed gone after Link left the area
// and came back, and the animals waited for him forever
// Also the sprites whose preparation looks at Link's companion: the
// locksmith (0x39, he takes the purple chest only when it follows Link as he
// appears), the purple chest (0xb4, gone while it follows Link, back where it
// was if Link loses it) and the smithy (0x1a). Remembered as they were, the
// locksmith seen once without the chest stayed in his idle state and ignored
// the chest brought to him
// And the digging game man (0xd5): in the original, once the time is up he
// only says "come back later" until Link leaves his area; remembered, he said
// it forever and the game could not be played again
static bool IsReplayedScene(uint8 type) {
  return type == 0x2e || (type >= 0x9e && type <= 0xa0) || type == 0x39 || type == 0xb4 || type == 0x1a ||
         type == 0xd5;
}

// Copia i nemici dell'area caricata in questo momento (quella corrente, o
// un'area vicina nella sua copia dello stato del gioco)
static void SnapshotEnemies(void) {
  int a = BYTE(overworld_screen_index) & 0x7f;
  AreaState *st = &g_states[a];
  // nemici vivi
  st->n_alive = 0;
  for (int k = 0; k < 16 && st->n_alive < kMaxAlive; k++) {
    if (!IsAreaEnemy(k) || HasCompanions(k) || IsReplayedScene(sprite_type[k]))
      continue;
    EnemyRec *r = &st->alive[st->n_alive++];
    r->blk = sprite_N_word[k];
    r->x = SpriteWorldX(k), r->y = SpriteWorldY(k), r->z = sprite_z[k];
    SaveFields(k, r->data);
  }
  // nemici sconfitti: gia' comparsi (il gioco lo segna) e non piu' attivi.
  // Quelli usciti dallo schermo il gioco li segna di nuovo come da caricare.
  st->n_killed = 0;
  for (int blk = 0; blk < 0x1000 && st->n_killed < kMaxKilled; blk++) {
    if (!WasLoaded(blk))
      continue;
    uint8 t = sprite_where_in_overworld[blk];
    if (!t || t >= 0xf4 || IsReplayedScene(t - 1))
      continue;  // niente da caricare, o un generatore di nemici
    bool alive = false;
    for (int i = 0; i < st->n_alive && !alive; i++)
      alive = st->alive[i].blk == blk;
    // l'oggetto lasciato dal nemico sconfitto (cuore, rupia...) prende il suo
    // posto e il suo numero: conta solo uno sprite del tipo del nemico,
    // altrimenti uscendo dall'area il nemico tornava subito
    bool active = alive;
    for (int k = 0; k < 16 && !active; k++)
      active = sprite_state[k] && sprite_N_word[k] == blk && sprite_type[k] == (uint8)(t - 1);
    if (!active)
      st->killed[st->n_killed++] = blk;
  }
  st->used = true;
  g_any_state = true;
}

static bool RememberExtraIn(AreaState *st, uint16 pos, uint16 value);

// The game's own list of changed tiles into the memory of the area: some do
// not go through HdWorld_RememberExtraTile (the big doors), others were
// changed while nothing was remembered (a loaded game, the option off). The
// new ones at the end of the list or, when it is another list, those of a
// tile not known yet, with its last value
static void TakeGameTiles(AreaState *st, int a) {
  int n = IntMin(num_memorized_tiles >> 1, 256);
  if (a == g_listed_area && n >= g_listed) {
    for (; g_listed < n; g_listed++)
      RememberExtraIn(st, memorized_tile_addr[g_listed], memorized_tile_value[g_listed]);
    return;
  }
  for (int i = n - 1; i >= 0; i--) {
    int j = 0;
    while (j < st->n_extra && st->extra_pos[j] != memorized_tile_addr[i])
      j++;
    if (j == st->n_extra)
      RememberExtraIn(st, memorized_tile_addr[i], memorized_tile_value[i]);
  }
  g_listed = n, g_listed_area = a;
}

// Copia lo stato dell'area corrente (una volta per frame di gioco)
static void SnapshotArea(void) {
  ForgetOnWorldChange();
  int a = BYTE(overworld_screen_index) & 0x7f;
  AreaState *st = &g_states[a];
  TakeGameTiles(st, a);
  SnapshotEnemies();
}

void HdWorld_RememberExtraTile(uint16 pos, uint16 value) {
  if (!PersistOutdoors())
    return;
  RememberExtraIn(&g_states[BYTE(overworld_screen_index) & 0x7f], pos, value);
}

// Vero se la casella e' cambiata
static bool RememberExtraIn(AreaState *st, uint16 pos, uint16 value) {
  int i = 0;
  while (i < st->n_extra && st->extra_pos[i] != pos)
    i++;
  if (i == kMaxExtra || (i < st->n_extra && st->extra_val[i] == value))
    return false;  // lista piena, o casella gia' ricordata cosi'
  if (i == st->n_extra)
    st->n_extra++;
  st->extra_pos[i] = pos, st->extra_val[i] = value;
  st->used = true;
  st->version++;
  g_any_state = true;
  return true;
}

// Il gioco mostra la stanza: labirinto, o menu, dialoghi e dissolvenze sopra
// di essa (HdFx_SceneModule)
static bool ShowsRoom(void) {
  return HdFx_SceneModule() == 7;
}

// Le frecce piantate restano solo con "Frecce piantate nei muri" (StuckArrows,
// prima dentro BurnAndFreezeInteraction); senza, spariscono come nel gioco originale
static bool ArrowsKept(void) {
  if (!g_config.stuck_arrows)
    return false;
  if (player_is_indoors)
    return main_module_index == 7 && !dung_want_lights_out;
  return PersistOn() || KeepInNormalGame();
}

// Lista delle frecce (di Link e dei nemici insieme) della stanza o dell'area
// corrente
static ArrowRec *ArrowList(int **n) {
  if (player_is_indoors) {
    if (g_room_arrows_room != dungeon_room_index)
      g_room_n_arrows = 0, g_room_arrows_room = dungeon_room_index;
    *n = &g_room_n_arrows;
    return g_room_arrows;
  }
  AreaState *st = &g_states[BYTE(overworld_screen_index) & 0x7f];
  *n = &st->n_arrows;
  return st->arrows;
}

// Posto per una freccia nella lista: la piu' vecchia lascia il posto
static ArrowRec *NewArrow(void) {
  int *n;
  ArrowRec *list = ArrowList(&n);
  if (*n == kMaxArrows) {
    memmove(list, list + 1, (kMaxArrows - 1) * sizeof(ArrowRec));
    (*n)--;
  }
  return &list[*n];
}

static void AddArrow(void) {
  int *n;
  ArrowList(&n);
  (*n)++;
  if (!player_is_indoors) {
    g_states[BYTE(overworld_screen_index) & 0x7f].used = true;
    g_any_state = true;
  }
}

bool HdWorld_KeepArrow(int k) {
  if (!ArrowsKept() || g_hd_neighbor_tick)
    return false;
  ArrowRec *r = NewArrow();
  r->n = Arrow_StuckPieces(k, r->chr, r->flags, r->dx, r->dy);
  if (!r->n)
    return false;
  r->x = Ancilla_GetX(k), r->y = Ancilla_GetY(k);
  AddArrow();
  return true;
}

// Freccia di un nemico (Sprite_1B_Arrow) piantata in un muro: invece di
// sparire resta come quelle di Link, nella stessa lista. Anche nelle copie
// dal vivo delle aree vicine (g_states non e' nella RAM del gioco)
bool HdWorld_KeepEnemyArrow(int k, const uint8 *chr, const uint8 *flags, const int8 *dx, const int8 *dy) {
  if (!ArrowsKept())
    return false;
  ArrowRec *r = NewArrow();
  r->n = 2;
  for (int p = 0; p < 2; p++)
    r->chr[p] = chr[p], r->flags[p] = flags[p], r->dx[p] = dx[p], r->dy[p] = dy[p];
  r->x = Sprite_GetX(k), r->y = Sprite_GetY(k) - sprite_z[k];
  AddArrow();
  return true;
}

static void ApplyTiles(int head) {
  AreaState *st = &g_states[head & 0x7f];
  if (!st->used)
    return;
  for (int i = 0; i < st->n_extra; i++)
    dung_bg2[st->extra_pos[i] >> 1] = st->extra_val[i];
}

void HdWorld_EnterAreaTiles(bool memorize) {
  if (!PersistOn())
    return;
  ForgetOnWorldChange();
  int a = BYTE(overworld_screen_index);
  TrailPush(g_last_head, a);  // (TrackMain non ha ancora visto l'area nuova)
  // i nemici delle aree scaricate tornano quelli di partenza
  for (int i = 0; i < 128; i++)
    if (g_states[i].used && i != (a & 0x7f) && !AreaKept(i, a)) {
      ForgetEnemies(i);
      KeepCarriedKilled(i);  // chi segue Link non torna a casa
      LiveDropArea(i);  // la sua copia dal vivo riparte dai nemici di partenza
    }
  ApplyTiles(a);
  if (memorize)
    HdWorld_RememberTiles();
}

// The changed tiles of the area go in the game's list too, without those it
// never keeps (Overworld_Memorize_Map16_Change)
void HdWorld_RememberTiles(void) {
  if (!PersistOn())
    return;
  AreaState *st = &g_states[BYTE(overworld_screen_index) & 0x7f];
  if (!st->used)
    return;
  for (int i = 0; i < st->n_extra; i++)
    Overworld_Memorize_Map16_Change(st->extra_pos[i], st->extra_val[i]);
}

// Free sprite slots: the enemies the world brings back always leave
// kHdSpareSlots free for what is born while playing (see HdWorld_FreeSlot)
int HdWorld_FreeSlotCount(void) {
  int n = 0;
  for (int i = 0; i < 16; i++)
    n += !sprite_state[i];
  return n;
}

// Highest free sprite slot (15 down to 0), -1 if only the spare ones are left
static int FreeSlotFromTop(void) {
  if (HdWorld_FreeSlotCount() <= kHdSpareSlots)
    return -1;
  int k = 15;
  while (k >= 0 && sprite_state[k])
    k--;
  return k;
}

// Dopo che il gioco ha letto i nemici dell'area appena raggiunta
void HdWorld_RestoreKilled(void) {
  if (!PersistOn())
    return;
  ForgetOnWorldChange();
  AreaState *st = &g_states[BYTE(overworld_screen_index) & 0x7f];
  if (!st->used)
    return;
  for (int i = 0; i < st->n_killed; i++)
    overworld_sprite_was_loaded[st->killed[i] >> 3] |= 0x80 >> (st->killed[i] & 7);
  // i nemici vivi tornano com'erano, ognuno in un posto libero
  // Nearest to Link first: when the slots run out (kHdSpareSlots kept free,
  // a prize left on the ground), the ones left out come back new at their
  // starting point. In slot order that was any of them: walking from 0x6d
  // into the Ice Palace lake (12 enemies) the moboblin already seen walking
  // just below the border jumped back to its start
  int order[kMaxAlive];
  for (int i = 0; i < st->n_alive; i++) {
    int d = abs(st->alive[i].x - link_x_coord) + abs(st->alive[i].y - link_y_coord), j = i;
    for (; j > 0; j--) {
      EnemyRec *p = &st->alive[order[j - 1]];
      if (abs(p->x - link_x_coord) + abs(p->y - link_y_coord) <= d)
        break;
      order[j] = order[j - 1];
    }
    order[j] = i;
  }
  for (int i = 0; i < st->n_alive; i++) {
    EnemyRec *r = &st->alive[order[i]];
    int k = FreeSlotFromTop();
    if (k < 0)
      break;  // niente posto: ricomparira' come nuovo
    LoadFields(k, r->data);
    // It is of this area, whatever its record says: an enemy that had followed
    // Link next door and gone back home still had the other area there, and the
    // game removed it at the end of the change of area (Sprite_InitializeSlots)
    sprite_room[k] = BYTE(overworld_area_index);
    overworld_sprite_was_loaded[r->blk >> 3] |= 0x80 >> (r->blk & 7);
  }
}

// Output layer of a sprite pixel: 4 or 6, or kPpuLayerObjAsBg for the
// sprites painted as the scenery (a sleeping Stal, a Hoarder under its rock:
// HdFx_AsBgBeforeRender). Without the last one the sleeping Stal of the area
// below, drawn apart beyond the border, was dropped and only showed up at the
// area change
static inline bool IsSpriteLayer(uint32 l) {
  return l == 4 || l == 6 || l == kPpuLayerObjAsBg;
}

// HUD or sprite pixel of the frame: it stays over what is drawn in the place
// of the PPU. Before, the scenery only spared layers 4 and 6, and in the
// mosaic of the woods the enemies painted as the scenery vanished at once
static inline bool OverScenery(uint32 c) {
  return c >> 24 == 2 || IsSpriteLayer(c >> 24);
}

// ---------------------------------------------------------------------------
// Telecamera libera

static int g_world_dx, g_world_dy;
static float g_vis_x, g_vis_y;     // posizione della vista libera
static int g_last_lx, g_last_ly;   // Link nel frame precedente
static bool g_vis_valid;
static int g_prev_module;
static int g_prev_area = -1;      // area esterna nel frame precedente
static bool g_prev_mosaic;        // view held still by a mosaic area change last frame
static bool g_vis_glide;          // uscita da una casa: la vista scivola al suo posto

// Free view position rounded to the nearest pixel
static inline int RoundVis(float v) {
  return (int)floorf(v + 0.5f);
}

// Avvicina v a t, muovendosi al massimo quanto Link (m) piu' un quarto di
// pixel; mentre Link cammina la vista non va mai nel verso opposto al suo,
// altrimenti invertendo la direzione la vista "rimbalzerebbe" prima di
// seguirlo
// The catch-up beyond Link's step: a whole pixel on his 1 px steps (walking he
// goes 2, 1, 2, 1: the view then goes 2, 2, smooth), nothing on his 2 px
// ones, a quarter of a pixel standing still or faster. With a quarter of a
// pixel on every step the view went 1, 3, 1, 2: a jolt every 4 frames
static float Approach(float v, float t, int m) {
  int am = abs(m);
  float step = am + (am == 1 ? 1.0f : am == 2 ? 0.0f : 0.25f);
  float d = t > v + step ? step : t < v - step ? -step : t - v;
  if ((m > 0 && d < 0) || (m < 0 && d > 0))
    d = 0;
  return v + d;
}

static void ClampViewArea(int *cam_x, int *cam_y);

static bool g_ease_x, g_ease_y;  // the view is sliding to a limit (HdWorld_ClampView keeps it)

// A view limit that appears all at once (entering an area next to the other
// level of Death Mountain, ClampViewArea): the view slides to it instead of
// jumping there in one frame (120 px going up from 0x12 into 0x0a, 426 px
// going right from 0x02 onto the mountain 0x03). Clamped
// value c of view v, shown last frame at p, Link moving by m: it moves at
// most as much as Link plus 1-8 px per frame (a tenth of the way)
static int EaseLimit(int c, int v, int p, int m) {
  // no limit this frame, or the view was put somewhere else on purpose
  // (bird arrival...): no slide from where it was
  if (c == v || abs(v - p) > abs(m) + 8)
    return c;
  int d = c - p, lim = abs(m) + IntMax(1, IntMin(8, abs(d) / 10));
  return abs(d) <= lim ? c : p + (d > 0 ? lim : -lim);
}

// The game moves its camera when Link (x+8, y+12) reaches scroll_hi going
// right/down, or scroll_low (= hi + 2) going left/up, and then holds him at
// hi - 1 (low + 1 = hi + 3): two points 4 px apart, by the way Link goes
// (Overworld_OperateCameraScroll). One rule for setting the point and for the
// view that follows it: before, the view kept Link at hi and when the game's
// camera started moving Link jumped by 1 px
static int g_scroll_dir_x = 1, g_scroll_dir_y = 1;  // last way of Link (+1, -1)
static bool g_from_whirlpool;  // the last frame without the view was a whirlpool trip
// Free camera: the game's one without the area edges ([0] x, [1] y). It is
// the game's camera while that one is free; held at an edge, it goes on with
// the game's own rule (Overworld_OperateCameraScroll: one pixel per pixel of
// Link's step while Link is past scroll_low going up/left or scroll_hi going
// down/right, the points moving with it; his real step, not his speed, which
// stays on while he pushes against a wall). Before, the view guessed where the
// game holds Link with a fixed rule (ScrollHeldAt), but the game keeps the
// distance it had when its camera started following him: going up from the
// user's save it was 4 px off, and when the game's camera stopped at the area
// edge the view caught up at 1/4 px per frame, in 3 px steps
// In the game's RAM, so that quick saves and rewinding bring them back with
// the view; g_free_valid 0 (an older save) = start again from the rule
#define g_free_cam ((int16*)(g_ram+0x1F5A6))   // [2]
#define g_free_hi ((int16*)(g_ram+0x1F5AA))    // [2]
#define g_free_valid (*(uint8*)(g_ram+0x1F5AE))
#define g_prev_mode (*(uint8*)(g_ram+0x1F5AF))
#define g_last_game ((int16*)(g_ram+0x1F5B0))  // [2]
static void FreeCameraStep(int axis, int game_cam, int game_hi, bool at_edge, int pos, int vel) {
  if (!at_edge) {
    g_free_cam[axis] = game_cam, g_free_hi[axis] = game_hi;
    return;
  }
  if (vel < 0) {
    for (int n = -vel; n > 0 && pos <= g_free_hi[axis] + 2; n--)
      g_free_cam[axis]--, g_free_hi[axis]--;
  } else {
    for (int n = vel; n > 0 && pos >= g_free_hi[axis]; n--)
      g_free_cam[axis]++, g_free_hi[axis]++;
  }
}
static int ScrollHeldAt(int hi, int dir) {
  return dir > 0 ? hi - 1 : hi + 3;
}
static void SetScrollPoint(uint16 *hi, uint16 *low, int at, int dir) {
  *hi = (uint16)(dir > 0 ? at + 1 : at - 3);
  *low = *hi + 2;
}

void HdWorld_UpdateCamera(int *cam_x, int *cam_y) {
  g_ease_x = g_ease_y = false;
  int gx = BG2HOFS_copy2, gy = BG2VOFS_copy2;
  // titolo, selezione file, caricamento, e dentro case e labirinti (6, 7):
  // il mondo esterno torna com'era
  if (main_module_index <= 7) {
    HdWorld_ResetStates();
    memset(carried_area, 0, 16);  // nessuno segue piu' Link
  } else if (HdFx_LiveOverworld() && PersistOn())
    SnapshotArea();
  // La vista resta dov'era e alla fine riprende a seguire Link da li':
  // - mappa del mondo aperta (anche mentre la mappa copre tutto), cosi' alla
  //   chiusura l'inquadratura e' la stessa di prima;
  // - morte di Link, anche sullo schermo rosso;
  // - mondo fermo in vista sotto menu, dialoghi, pozioni... (InMenuOverWorld)
  bool held = (main_module_index == 14 && submodule_index == 7 && saved_module_for_menu == 9) ||
              (main_module_index == 18 && saved_module_for_menu == 9) ||
              (HdWorld_Active() && InMenuOverWorld());
  if (held && g_vis_valid) {
    *cam_x = gx + g_world_dx;
    *cam_y = gy + g_world_dy;
    return;
  }
  int prev_module = g_prev_module;
  g_prev_module = main_module_index;
  // fase 10: Link esce dalla porta dopo il cerchio che si apre (11 when he
  // walks out facing up: it was missing, so the view jumped to the game's
  // camera there and did not glide); fase 9: prima
  // si apre il portone (chiesa, castello): la vista resta su Link
  // Phase 42: Link without flippers carried back to land from deep water,
  // two pixels a frame like walking: the view follows him (it jumped to the
  // game's camera at the start and back to the fixed rule at the end)
  // After the mosaic the game spends one frame in phase 8 (end of the area
  // change) before play: the view stays still there too, otherwise for that
  // frame it showed the game's camera (136 px away) and then snapped on Link
  bool mosaic = InMosaicTransition() || (g_prev_mosaic && main_module_index == 9 && submodule_index == 8);
  int mode = !HdWorld_Active() ? 0 : InFluteArrival() || InSoftIris() ? 1 : main_module_index != 9 ? 0 :
             submodule_index == 0 || submodule_index == 9 || submodule_index == 10 || submodule_index == 11 ||
             submodule_index == 42 || InMapReturn() ||
             InSpecialExitWalk() ? 1 :
             mosaic || InWarpView() ? 3 : 0;
  bool mosaic_ended = g_prev_mosaic && mode == 1;
  bool mosaic_started = !g_prev_mosaic && mode == 3 && mosaic;
  // The game's camera last frame: on the frame the mirror warp starts it
  // still made Link's step (1 px); the view stood still and then came back
  // 2 px instead of the game's 1
  bool warp_started = g_vis_valid && mode == 3 && !mosaic && g_prev_mode != 3;
  int game_dx = gx - g_last_game[0], game_dy = gy - g_last_game[1];
  g_last_game[0] = gx, g_last_game[1] = gy;
  g_prev_mode = mode;
  g_prev_mosaic = mode == 3 && mosaic;
  // Col mondo continuo il passaggio fra aree si fa tutto in un frame di gioco
  // (fasi 1-8 nello stesso frame, InstantWorldTransition): il cambio d'area
  // si riconosce dal numero dell'area
  int area = main_module_index == 9 ? BYTE(overworld_screen_index) : -1;
  bool area_changed = area >= 0 && g_prev_area >= 0 && area != g_prev_area;
  g_prev_area = area;
  if (mode == 0) {
    g_from_whirlpool = main_module_index == 9 && submodule_index == 0x2e;
    g_vis_valid = false;
    g_free_valid = 0;
    g_world_dx = g_world_dy = 0;
    if (InSpecialExit()) {
      int cx = gx, cy = gy;
      ClampViewArea(&cx, &cy);
      g_world_dx = cx - gx, g_world_dy = cy - gy;
      *cam_x = cx, *cam_y = cy;
    }
    return;
  }
  int z = (allow_scroll_z && link_z_coord != 0xffff) ? link_z_coord : 0;
  int lx = link_x_coord + 8, ly = (uint16)(link_y_coord - z + 12);
  int mx = g_vis_valid ? lx - g_last_lx : 0, my = g_vis_valid ? ly - g_last_ly : 0;
  if (mx) g_scroll_dir_x = mx > 0 ? 1 : -1;
  if (my) g_scroll_dir_y = my > 0 ? 1 : -1;
  // view shown last frame (for EaseLimit)
  bool had_view = g_vis_valid;
  int pvx = RoundVis(g_vis_x), pvy = RoundVis(g_vis_y);
  g_last_lx = lx, g_last_ly = ly;
  if (mode == 3) {
    // Mosaico e dissolvenza: la vista resta ferma nel mondo mentre il gioco
    // sposta la sua telecamera nell'area nuova
    if (!g_vis_valid)
      g_vis_x = (float)gx, g_vis_y = (float)gy;
    else if (mosaic_started)
      g_vis_x += mx, g_vis_y += my;  // Link's last step (the boots: 4 px) before the view stops
    else if (warp_started && abs(game_dx) <= 8 && abs(game_dy) <= 8)
      g_vis_x += game_dx, g_vis_y += game_dy;  // the game's camera step that frame, as the original
    // gia' entro i limiti della vista (bordo del mondo, montagna): uscendo
    // dal Dominio di Zora la telecamera del gioco e' oltre e, finita la
    // dissolvenza, la vista saltava di 37 pixel
    // (done after the if/else, the same as for the other modes)
  } else {
    // Appena finito il passaggio il gioco fissa il punto dello schermo in cui
    // tiene Link (camera_*_coord_scroll_hi) a modo suo, anche 20-30 pixel
    // lontano da dove Link e' nella vista. Lo si sposta dove Link e' davvero:
    // la vista continua a seguirlo senza recuperi, e la telecamera del gioco
    // riparte quando la vista la raggiunge.
    // Solo sull'asse del passaggio (0-1 su/giu', 2-3 sinistra/destra): il
    // gioco ricalcola solo quello. Sull'altro asse il punto resta dov'era
    // (al centro, anche con la telecamera ferma al bordo): spostandolo dove
    // stava Link (in fondo allo schermo, con la telecamera ferma al bordo
    // basso) il gioco lo teneva poi li' per sempre e, risalendo, Link restava
    // in basso con la vista spostata giu'
    // (the same at the end of the mosaic: the area changed under it)
    if ((area_changed || mosaic_ended) && g_vis_valid) {
      bool vert = overworld_screen_transition < 2;
      // Link where he was in the view last frame (lx - mx): with this frame's
      // step the view stood still for a frame and Link stayed off by the step
      // (4 px running with the boots, 1-2 walking)
      int px = lx - mx - RoundVis(g_vis_x), py = ly - my - RoundVis(g_vis_y);
      if (vert)
        px = -1;
      else
        py = -1;
      if (px > 16 && px < 240)
        SetScrollPoint(&camera_x_coord_scroll_hi, &camera_x_coord_scroll_low, gx + px, g_scroll_dir_x);
      if (py > 16 && py < 208)
        SetScrollPoint(&camera_y_coord_scroll_hi, &camera_y_coord_scroll_low, gy + py, g_scroll_dir_y);
    }
    // Back to play on the Pyramid (after 21 or 24, whose view is the game's
    // one): the game's scroll point is 3 pixels off Link and the view jumped
    // when the text closed. It moves where Link is, as after an area change
    if (!g_vis_valid && (prev_module == 21 || prev_module == 24)) {
      int px = lx - gx, py = ly - gy;
      if (px > 16 && px < 240)
        SetScrollPoint(&camera_x_coord_scroll_hi, &camera_x_coord_scroll_low, gx + px, g_scroll_dir_x);
      if (py > 16 && py < 208)
        SetScrollPoint(&camera_y_coord_scroll_hi, &camera_y_coord_scroll_low, gy + py, g_scroll_dir_y);
    }
    // Dove sarebbe la telecamera del gioco se non si fermasse ai bordi: tiene
    // Link al punto di scorrimento (camera_*_coord_scroll_hi), che resta fermo
    // quando la telecamera e' bloccata al bordo
    // A new start: the view was not there (the fixed rule, ScrollHeldAt), or
    // the area changed under it (from the view of last frame, so it goes on
    // without a jump to catch up)
    bool sync = !had_view || area_changed || mosaic_ended || !g_free_valid;
    g_free_valid = 1;
    if (sync) {
      g_free_cam[0] = had_view ? pvx : lx - (int16)(ScrollHeldAt(camera_x_coord_scroll_hi, g_scroll_dir_x) - gx);
      g_free_cam[1] = had_view ? pvy : ly - (int16)(ScrollHeldAt(camera_y_coord_scroll_hi, g_scroll_dir_y) - gy);
      // After a whirlpool trip the screen showed the game's camera, held at
      // the area edge with Link off its scroll point: the view starts from
      // there and stays still as on the SNES. From the fixed rule it jumped
      // 22 px as soon as the trip ended
      if (!had_view && g_from_whirlpool)
        g_free_cam[0] = gx, g_free_cam[1] = gy;
      g_free_hi[0] = camera_x_coord_scroll_hi + g_free_cam[0] - gx;
      g_free_hi[1] = camera_y_coord_scroll_hi + g_free_cam[1] - gy;
    }
    g_from_whirlpool = false;
    FreeCameraStep(0, gx, camera_x_coord_scroll_hi, gx == ow_scroll_vars0.xstart || gx == ow_scroll_vars0.xend, lx, mx);
    FreeCameraStep(1, gy, camera_y_coord_scroll_hi, gy == ow_scroll_vars0.ystart || gy == ow_scroll_vars0.yend, ly, my);
    int tx = g_free_cam[0], ty = g_free_cam[1];
    // Oltre il bordo solo dal lato in cui quella del gioco e' ferma
    if (gx != ow_scroll_vars0.xstart && tx < gx) tx = gx;
    if (gx != ow_scroll_vars0.xend && tx > gx) tx = gx;
    if (gy != ow_scroll_vars0.ystart && ty < gy) ty = gy;
    if (gy != ow_scroll_vars0.yend && ty > gy) ty = gy;
    if (!g_vis_valid && prev_module == 16) {
      // Uscita da una casa: durante il cerchio che si apre la vista e' quella
      // del gioco (le aree vicine comparirebbero fuori dal cerchio); da li'
      // scivola dolcemente al suo posto invece di saltare
      g_vis_x = (float)gx, g_vis_y = (float)gy;
      g_vis_glide = true;
    } else if (!g_vis_valid || InFluteArrival()) {
      // Arrivo con l'uccello: il punto di scorrimento si sistema durante la
      // discesa, la vista lo segue subito (prima lo recuperava a 1/4 di
      // pixel per frame e scivolava per secondi dopo l'atterraggio)
      g_vis_x = (float)tx, g_vis_y = (float)ty;
      g_vis_glide = false;
    } else if (g_vis_glide) {
      float dx = tx - g_vis_x, dy = ty - g_vis_y;
      if (fabsf(dx) < 0.5f && fabsf(dy) < 0.5f) {
        g_vis_x = (float)tx, g_vis_y = (float)ty;
        g_vis_glide = false;
      } else {
        g_vis_x += dx * 0.12f, g_vis_y += dy * 0.12f;
      }
    } else {
      // La vista insegue quel punto muovendosi al massimo quanto Link piu'
      // un quarto di pixel per frame: segue sempre Link, e le differenze
      // (dopo un passaggio il gioco ricalcola il punto di scorrimento anche
      // di 30 pixel) si recuperano piano, senza scatti ne' tremolii
      g_vis_x = Approach(g_vis_x, (float)tx, mx);
      g_vis_y = Approach(g_vis_y, (float)ty, my);
    }
  }
  // the view stays within its limits (HdWorld_ClampView; mode != 0 implies
  // HdWorld_Active, so ClampViewArea directly)
  int vx = RoundVis(g_vis_x), vy = RoundVis(g_vis_y);
  int cx = vx, cy = vy;
  ClampViewArea(&cx, &cy);
  if (had_view) {
    int ex = EaseLimit(cx, vx, pvx, mx), ey = EaseLimit(cy, vy, pvy, my);
    g_ease_x = ex != cx, g_ease_y = ey != cy;
    cx = ex, cy = ey;
  }
  if (cx != vx) g_vis_x = (float)cx;
  if (cy != vy) g_vis_y = (float)cy;
  g_vis_valid = true;
  g_world_dx = RoundVis(g_vis_x) - gx;
  g_world_dy = RoundVis(g_vis_y) - gy;
  *cam_x = gx + g_world_dx;
  *cam_y = gy + g_world_dy;
}

// ---------------------------------------------------------------------------
// Immagini delle aree

enum { kMaxImages = 32 };

// Il gioco ferma la telecamera in modo che delle aree si vedano al massimo le
// prime 510 righe su 512 (o 1022 su 1024): le ultime 2 non si vedono mai e
// contengono pezzi di caselle non pensati per essere visti. Qui al loro posto
// si ripete la riga sopra, e il bordo sud della mappa finisce 2 righe prima.
enum { kHiddenRows = 2, kWorldBottom = 4096 - kHiddenRows };

// Oltre i quattro bordi della mappa del mondo non c'e' nessuna area: la
// vista si ferma come quella del gioco, e con lo schermo largo si ferma
// prima, cosi' neanche le colonne in piu' escono dalla mappa (anche se la
// telecamera del gioco, ferma a 0, le mostrerebbe). In verticale, se il
// gioco mostra qualche riga in piu' (gy), la vista puo' arrivare fin li';
// in fondo pero' il gioco si ferma contando 224 righe: con 240 la vista sale
// delle 16 in piu', cosi' l'ultima riga visibile resta quella del gioco.
// Fra la montagna (0x03, 0x05, 0x07 e le loro parti, anche nel Mondo Oscuro)
// e la pianura non si passa: il bordo dell'area verso l'altro livello fa da
// fine del mondo, come per il gioco (nord per le aree sotto la montagna, sud
// per quelle di montagna, e i lati dove accanto c'e' l'altro livello). Prima
// la vista mostrava l'altro livello nella nebbia e, uscendo dal Dominio di
// Zora, partiva dalla telecamera del gioco e poi saltava su

// Quadrato 512x512 della mappa (riga * 8 + colonna) sul Monte della Morte
static bool IsMountainCell(int cell) {
  static const uint8 kMountain[] = { 0x03, 0x04, 0x0b, 0x0c, 0x05, 0x06, 0x0d, 0x0e, 0x07 };
  for (int i = 0; i < (int)sizeof(kMountain); i++)
    if (kMountain[i] == cell)
      return true;
  return false;
}

// Islands of the map: areas reached from the ones around them only through
// a cave, a warp or the mirror, never by walking. 0 = the plain, 1 = Death
// Mountain (both worlds), 2 = Misery Mire (Dark World, walled in by cliffs),
// 3 = the Ice Palace lake (Dark World) only when Link came by the warp under
// the heavy rock on the Lake Hylia island (lake_warp): walked or swum into
// from the areas around it, it is part of the plain. Only areas of Link's
// island are kept alive as neighbours (HdWorld_TickNeighbors): the others
// are never seen, and their enemies ran for nothing
static int AreaIsland(int cell, bool dark, bool lake_warp) {
  cell &= 0x3f;
  if (IsMountainCell(cell))
    return 1;
  if (dark && (cell == 0x30 || cell == 0x31 || cell == 0x38 || cell == 0x39))
    return 2;
  if (dark && lake_warp && (cell == 0x35 || cell == 0x36 || cell == 0x3d || cell == 0x3e))
    return 3;
  return 0;
}

// Not past the edge of the map, nor from Death Mountain to the plain (the view
// stops there), nor on for ever: a bit more than the zoom can show
bool HdWorld_ArrowCanFly(int x, int y) {
  enum { kArrowRange = 1280 };
  if (x < 0 || y < 0 || x >= 4096 || y >= kWorldBottom || !HdWorld_TerrainKnown(x, y))
    return false;
  if (abs(x - link_x_coord) > kArrowRange || abs(y - link_y_coord) > kArrowRange)
    return false;
  return IsMountainCell((y >> 9) * 8 + (x >> 9)) == IsMountainCell(overworld_screen_index & 0x3f);
}

static bool MountainAbove(int head, int *top) {
  int a = head & 0x3f, x, y, s;
  AreaRect(a, &x, &y, &s);
  if (y == 0)
    return false;
  for (int cx = x; cx < x + s; cx += 512) {
    if (IsMountainCell(((y - 1) >> 9) * 8 + (cx >> 9))) {
      *top = y;
      return true;
    }
  }
  return false;
}

// Colonna accanto all'area (cx) con almeno una casella dell'altro livello
// Only the 512-px cells of rows y0..y1-1 count (the rows in view): on top of
// the eastern mountain (0x05) the right side leads to Turtle Rock (0x07), the
// plain (0x0f) is beside the lower half only, and the view stopped at the
// edge as if the plain were there, with Link pushing it
static bool OtherLevelAt(int cx, int y, int s, int y0, int y1, bool mountain) {
  if (cx < 0 || cx >= 4096)
    return false;
  for (int cy = y; cy < y + s; cy += 512)
    if (cy + 512 > y0 && cy < y1 && IsMountainCell((cy >> 9) * 8 + (cx >> 9)) != mountain)
      return true;
  return false;
}

static bool PlainBelow(int head, int *bottom) {
  int a = head & 0x3f, x, y, s;
  if (a != 0x03 && a != 0x05 && a != 0x07)
    return false;
  AreaRect(a, &x, &y, &s);
  *bottom = y + s;
  return true;
}

void HdWorld_ClampView(int *cam_x, int *cam_y) {
  if (!HdWorld_Active())
    return;
  int x = *cam_x, y = *cam_y;
  ClampViewArea(cam_x, cam_y);
  if (g_ease_x) *cam_x = x;  // sliding to the limit (EaseLimit)
  if (g_ease_y) *cam_y = y;
}

// The same borders for the zoom: its picture reaches further than the areas
// next to Link's, so they are looked for along the whole row and column of it
void HdWorld_ZoomBorders(int cy, int w, int h, int *x0, int *y0, int *x1, int *y1) {
  int a = overworld_screen_index & 0x3f, x, y, s;
  AreaRect(a, &x, &y, &s);
  bool mountain = IsMountainCell(a);
  *x0 = 0, *y0 = 1, *x1 = 4096, *y1 = kWorldBottom;
  for (int c = x; c < x + s; c += 512) {
    for (int r = y - 512; r >= 0; r -= 512)
      if (IsMountainCell((r >> 9) * 8 + (c >> 9)) != mountain) {
        *y0 = IntMax(*y0, r + 512);
        break;
      }
    for (int r = y + s; r < 4096; r += 512)
      if (IsMountainCell((r >> 9) * 8 + (c >> 9)) != mountain) {
        *y1 = IntMin(*y1, r - kHiddenRows);
        break;
      }
  }
  int vy0 = IntMax(IntMin(cy - h / 2, *y1 - h), *y0), vy1 = IntMin(vy0 + h, *y1);
  for (int c = x - 512; c >= 0; c -= 512)
    if (OtherLevelAt(c, y, s, vy0, vy1, mountain)) {
      *x0 = c + 512;
      break;
    }
  for (int c = x + s; c < 4096; c += 512)
    if (OtherLevelAt(c, y, s, vy0, vy1, mountain)) {
      *x1 = c;
      break;
    }
}

int HdWorld_ZoomMaxRows(float ratio, int max) {
  int x0, y0, x1, y1;
  HdWorld_ZoomBorders(link_y_coord, (int)(max * ratio), max, &x0, &y0, &x1, &y1);
  int rows = IntMin(max, (y1 - y0) & ~1);
  return IntMin(rows, (int)((x1 - x0) / ratio) & ~1);
}

static void ClampViewArea(int *cam_x, int *cam_y) {
  Ppu *ppu = g_zenv.ppu;
  int gx = BG2HOFS_copy2, gy = BG2VOFS_copy2;
  int ext = ppu->extraLeftRight;
  // righe dello schermo (240 con extend_y); la riga 0 dello schermo e' la
  // riga 1 del fondale (HdWorld_Composite)
  int rows = (ppu->renderFlags & kPpuRenderFlags_Height240) ? 240 : 224;
  int min_x = ext, max_x = 4096 - 256 - ext;
  int min_y = 0, max_y = kWorldBottom - 1 - rows;
  // (every caller is outdoors: HdWorld_Active or InSpecialExit, so
  // BYTE(overworld_screen_index) < 0x80)
  int bottom;
  if (PlainBelow(overworld_screen_index, &bottom))
    max_y = bottom - kHiddenRows - 1 - rows;
  if (gy < min_y) min_y = gy;
  if (gy - (rows - 224) > max_y) max_y = gy - (rows - 224);
  int top;
  if (MountainAbove(overworld_screen_index, &top) && top > min_y && gy >= top)
    min_y = top;
  int a = overworld_screen_index & 0x3f, x, y, s;
  AreaRect(a, &x, &y, &s);
  bool mountain = IsMountainCell(a);
  // rows in view (the vertical limits come first)
  int vy0 = *cam_y < min_y ? min_y : *cam_y > max_y ? max_y : *cam_y, vy1 = vy0 + rows;
  if (OtherLevelAt(x - 1, y, s, vy0, vy1, mountain) && gx >= x && x + ext > min_x)
    min_x = x + ext;
  if (OtherLevelAt(x + s, y, s, vy0, vy1, mountain) && gx <= x + s - 256 && x + s - 256 - ext < max_x)
    max_x = x + s - 256 - ext;
  if (*cam_x < min_x) *cam_x = min_x;
  if (*cam_x > max_x) *cam_x = max_x;
  if (*cam_y < min_y) *cam_y = min_y;
  if (*cam_y > max_y) *cam_y = max_y;
}

// Casella animata (fiori, acqua...): nell'immagine sarebbe ferma, quindi la
// si ridisegna a ogni frame con il fotogramma attuale del gioco
typedef struct AnimCell {
  uint16 x, y;       // posizione nell'immagine
  uint16 entry;      // casella 8x8 (numero, palette, ribaltamenti)
  uint32 color[16];  // colori della sua palette (0 = fondo), con il layer
} AnimCell;

typedef struct AreaImage {
  uint32 key, version;
  int x, y, size;
  uint32 *pix;     // size * size pixel 0xLLRRGGBB (bit 31: high-priority tile, BgHighAt)
  uint32 last_use;
  AnimCell *anim;
  int n_anim, cap_anim;
  // Dark World Death Mountain only (Overworld_HasAnimatedPalette): palette entry of every
  // pixel and the colours the image was drawn with
  uint8 *idx;
  uint16 pal[128];
  uint16 tiles[64 * 64];  // map16 tiles it was drawn with (as dung_bg2)
  bool empty[128 * 128];  // 8x8 cells that are all background (HdFx_MarkBackdrop)
} AreaImage;

// Caselle animate dell'esterno: la memoria video da 0x3C00 a 0x3FFF, che il
// gioco riscrive a ogni frame
enum { kAnimTileFirst = 0x1c0, kAnimTileEnd = 0x200 };

static AreaImage g_images[kMaxImages];
static uint32 g_use_counter;
static int g_renders_this_frame;
// After loading a game every image is drawn again: the first frame draws all
// those it needs (two a frame left a flat area on the screen for a frame)
static bool g_render_all_next, g_render_all;

// The GBA fixes add tiles to two areas (Overworld_GbaAddTiles), the minor
// fixes the N behind the weathervane of Kakariko (HudIt_AreaUnder)
static uint32 AreaKey(int head) {
  int a = head & 0x7f;
  bool fixed = ((a == 0x5d || a == 0x14) && (enhanced_features0 & kFeatures0_GbaMinorFixes)) ||
               (a == 0x18 && (enhanced_features0 & kFeatures0_MiscBugFixes)) ||
               ((a & 0x3f) == 0x1a && FeatureOn()) ||  // Overworld_RiverShore
               ((a == 0x16 || a == 0x1e || (a & 0x3f) == 0x1b || (a & 0x3f) == 0x22) &&
                Overworld_LakeClearingOn());  // Overworld_LakeClearing, doors of hd_cave.c
  return 1u << 31 | (uint32)fixed << 24 | (uint32)sram_progress_indicator << 16 |
         (uint32)save_ow_event_info[head & 0x7f] << 8 | (head & 0x7f);
}

static inline uint32 Bgr15ToPixel(uint16 c, uint32 layer) {
  return layer << 24 | HdFx_Bgr15ToRgb(c);
}

// Disegna il terreno (BG2) dell'area caricata in questo momento. Come fa il
// gioco con l'area corrente (hd_fx.c), l'acqua si marca come layer 7 (niente
// pennellate) e, sulla Montagna della Morte e alla Piramide, lo sfondo come
// layer 3 (fondale che lo shader non tocca).
// changed_only: the image already shows this area, only the tiles that are no
// longer the same are drawn (before, each blade of grass cut drew the whole
// area again: up to 9 ms)
static void DrawLoadedArea(AreaImage *img, bool changed_only) {
  Ppu *ppu = g_zenv.ppu;
  const uint16 *map8 = GetMap16toMap8Table();
  const uint8 *attr8 = GetMap8toTileAttr();
  uint16 chr_base = ppu->bgLayer[1].tileAdr;
  int n16 = img->size / 16;
  int a = BYTE(overworld_screen_index), sc = a & 0x3f;
  // sulla montagna le nuvole non hanno pennellate, come l'acqua (hd_fx.c,
  // HdFx_IsCloudColor)
  bool mountain = sc == 0x03 || sc == 0x05 || sc == 0x07;
  bool backdrop_scene = HdFx_IsBackdropArea(a);
  uint32 backdrop = Bgr15ToPixel(HdFx_RealBg(main_palette_buffer, 0), backdrop_scene ? 3 : 5);
  // the colours the area does not load are those of the area Link came from:
  // with others, all of it is drawn again
  for (int i = 0; i < 128; i++) {
    uint16 c = HdFx_RealBg(main_palette_buffer, i);
    changed_only &= img->pal[i] == c;
    img->pal[i] = c;
  }
  int n = 0;  // the animated cells of the tiles drawn here go
  if (changed_only) {
    for (int i = 0; i < img->n_anim; i++) {
      int p = (img->anim[i].y >> 4) * 64 + (img->anim[i].x >> 4);
      if (img->tiles[p] == dung_bg2[p])
        img->anim[n++] = img->anim[i];
    }
  }
  img->n_anim = n;
  for (int r = 0; r < n16; r++) {
    for (int c = 0; c < n16; c++) {
      uint16 m16 = dung_bg2[r * 64 + c];
      if (changed_only && img->tiles[r * 64 + c] == m16)
        continue;
      img->tiles[r * 64 + c] = m16;
      for (int q = 0; q < 4; q++) {
        uint16 e = map8[m16 * 4 + q];
        int tile = e & 0x3ff, pal = e >> 10 & 7;
        bool hf = (e & 0x4000) != 0, vf = (e & 0x8000) != 0;
        int ox = c * 16 + (q & 1) * 8, oy = r * 16 + (q >> 1) * 8;
        const uint16 *t = &ppu->vram[(chr_base + tile * 16) & 0x7fff];
        const uint16 *it = HudIt_AreaChr(ppu, chr_base, &map8[m16 * 4], q);
        if (it)
          t = it, hf = vf = false;  // a letter of the weathervane in the dialogue language
        uint16 ue = HudIt_AreaUnder(&map8[m16 * 4], q);  // same palette as the tile above it
        const uint16 *ut = ue ? &ppu->vram[(chr_base + (ue & 0x3ff) * 16) & 0x7fff] : NULL;
        uint8 at = attr8[e & 0x1ff];
        bool water = HdWater_IsWaterAttr(at);
        bool cloud_tile = mountain && HdFx_IsCloudTile(e);
        // the pixel of each color of the tile (0 = background), with its layer
        // sulla montagna lo sfondo e' il cielo anche nelle caselle che per
        // il gioco sono acqua profonda (il vuoto oltre i dirupi)
        uint32 color[16];
        color[0] = water && !backdrop_scene ? (backdrop & 0xffffff) | 7u << 24 : backdrop;
        for (int v = 1; v < 16; v++)
          color[v] = Bgr15ToPixel(HdFx_RealBg(main_palette_buffer, pal * 16 + v),
                                  water || (cloud_tile && HdFx_IsCloudColor(e, v)) ? 7 : 1);
        if (tile >= kAnimTileFirst && tile < kAnimTileEnd) {
          if (img->n_anim == img->cap_anim) {
            int cap = img->cap_anim ? img->cap_anim * 2 : 256;
            AnimCell *p = realloc(img->anim, cap * sizeof(AnimCell));
            if (p)
              img->anim = p, img->cap_anim = cap;
          }
          if (img->n_anim < img->cap_anim) {
            AnimCell *ac = &img->anim[img->n_anim++];
            ac->x = ox, ac->y = oy, ac->entry = e;
            memcpy(ac->color, color, sizeof(ac->color));
          }
        }
        bool empty = true;
        for (int row = 0; row < 8; row++) {
          int rr = vf ? 7 - row : row;
          uint16 p01 = t[rr], p23 = t[rr + 8];
          empty &= !(p01 | p23);
          uint32 *dst = img->pix + (oy + row) * img->size + ox;
          for (int col = 0; col < 8; col++) {
            int bit = hf ? col : 7 - col;
            int v = HdFx_Pixel4bpp(p01, p23, bit);
            dst[col] = v ? color[v] | (e & 0x2000 ? 0x80000000u : 0) : color[0];
            if (img->idx)
              img->idx[(oy + row) * img->size + ox + col] = v ? pal * 16 + v : 0;
            if (!v && ut) {
              int ur = ue & 0x8000 ? 7 - row : row;
              dst[col] = color[HdFx_Pixel4bpp(ut[ur], ut[ur + 8], ue & 0x4000 ? col : 7 - col)];
            }
          }
        }
        img->empty[(oy >> 3) * 128 + (ox >> 3)] = empty;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Mappa unica del mondo
//
// Il gioco ha in memoria le caselle (map16) della sola area corrente, e fuori
// dai suoi bordi la mappa "ricomincia" dal lato opposto. Qui si tengono le
// caselle di tutte le aree del mondo, con le modifiche del mondo persistente:
// fuori dall'area corrente Link, i nemici e gli oggetti in volo leggono il
// terreno da qui. Cosi' si puo' stare a cavallo del bordo, e al cambio d'area
// Link non si ferma e non cammina da solo (overworld.c).

typedef struct AreaMap {
  uint32 key, version;  // AreaKey e StateVersion di quando e' stata letta
  uint16 tiles[64 * 64];  // come dung_bg2: 64 caselle per riga
} AreaMap;

static AreaMap g_maps[128];
static uint8 g_map_saved_ram[0x20000];
static uint16 g_map_saved_vram[0x8000];
static bool g_map_building;

// Caselle dell'area caricata in questo momento (dopo le modifiche ricordate)
static void StoreMap(int head) {
  AreaMap *m = &g_maps[head & 0x7f];
  memcpy(m->tiles, dung_bg2, sizeof(m->tiles));
  m->key = AreaKey(head), m->version = StateVersion(head);
}

static bool MapReady(int head) {
  AreaMap *m = &g_maps[head & 0x7f];
  return m->key == AreaKey(head) && m->version == StateVersion(head);
}

// Le caselle di un'area: se mancano si leggono subito, come fa il gioco
// entrando nell'area, salvando e ripristinando tutto (anche a meta' della
// logica del gioco, o nella copia di un'area vicina)
static AreaMap *GetMap(int head) {
  if (MapReady(head))
    return &g_maps[head & 0x7f];
  if (g_map_building)
    return NULL;
  g_map_building = true;
  Ppu *ppu = g_zenv.ppu;
  memcpy(g_map_saved_ram, g_ram, sizeof(g_map_saved_ram));
  memcpy(g_map_saved_vram, ppu->vram, sizeof(g_map_saved_vram));
  overworld_screen_index = head;
  overworld_area_index = head;
  Overworld_LoadGFXAndScreenSize();
  Overworld_DecompressAndDrawAllQuadrants();
  Overworld_HandleOverlaysAndBombDoors();
  ApplyTiles(head);
  StoreMap(head);
  memcpy(g_ram, g_map_saved_ram, sizeof(g_map_saved_ram));
  memcpy(ppu->vram, g_map_saved_vram, sizeof(g_map_saved_vram));
  g_map_building = false;
  return &g_maps[head & 0x7f];
}

// Continuous world: the digging game field starts again with its man. In the
// normal game the dug holes go away when Link leaves the area, and the man
// comes back new; here the area keeps its holes (0xdc9, extra tiles), so they
// are taken away each time the man is set up again: entering the area, or
// the ledge below the dig site with GbaMinorFixes. The original tiles come
// from the area read again without the holes (GetMap); those near the view
// are drawn again a few per frame (HdWorld_DugHolesFrame), the others come
// with the game's scrolling
enum { kDugHole = 0xdc9, kMaxRefill = 256 };
static uint16 g_refill_pos[kMaxRefill];
static int g_n_refill;

void HdWorld_ResetDugHoles(void) {
  if (!PersistOutdoors())
    return;
  if (!g_hd_neighbor_tick)
    g_n_refill = 0;
  int a = BYTE(overworld_screen_index);
  AreaState *st = &g_states[a & 0x7f];
  uint16 holes[kMaxRefill];
  int n = 0, j = 0;
  for (int i = 0; i < st->n_extra; i++) {
    if (st->extra_val[i] == kDugHole && n < kMaxRefill) {
      holes[n++] = st->extra_pos[i];
      continue;
    }
    st->extra_pos[j] = st->extra_pos[i], st->extra_val[j] = st->extra_val[i];
    j++;
  }
  if (!n)
    return;
  st->n_extra = j;
  st->version++;
  AreaMap *m = GetMap(a);
  if (!m)
    return;
  for (int i = 0; i < n; i++) {
    uint16 pos = holes[i];
    if (dung_bg2[pos >> 1] != kDugHole)
      continue;
    dung_bg2[pos >> 1] = m->tiles[pos >> 1];
    if (!g_hd_neighbor_tick)
      g_refill_pos[g_n_refill++] = pos;
  }
}

void HdWorld_DugHolesFrame(void) {
  if (!g_n_refill || g_hd_neighbor_tick)
    return;
  int ax, ay, as;
  AreaRect(overworld_screen_index, &ax, &ay, &as);
  int cx = BG2HOFS_copy2, cy = BG2VOFS_copy2, j = 0;
  for (int i = 0; i < g_n_refill; i++) {
    uint16 pos = g_refill_pos[i];
    int x = ax + (pos >> 1 & 63) * 16, y = ay + (pos >> 7) * 16;
    // window smaller than the 512 x 512 of the tile map: no other tile shares
    // its place. Wider than the view (wide screen, extend_y)
    if (x <= cx - 112 || x >= cx + 352 || y <= cy - 112 || y >= cy + 320)
      continue;
    if (vram_upload_offset + 18 > 0xfe) {
      g_refill_pos[j++] = pos;  // upload list full: next frame
      continue;
    }
    Overworld_DrawMap16(pos, dung_bg2[pos >> 1]);
    nmi_load_bg_from_vram = 1;
  }
  g_n_refill = j;
}

// Overworld_DrawMap16: the SNES tile map is 512 x 512 px and wraps. The game
// keeps in it the 32 x 32 tiles around its camera, from 128 px before it to
// 384 px after it (kOverworld_DrawStrip_Tab), and loads a strip of them as
// the camera moves on. A tile of the area changed outside of them (grass
// burning far away, ...) lands on the place of one of them, which may be in
// sight on the wide screen or about to come in, and shows there as a wrong
// tile. Such a tile is not drawn now: the game draws it from its map
// (overworld_tileattr) when the camera gets near and loads its strip
bool HdWorld_TileWrapsIntoSight(uint16 pos) {
  if (g_hd_neighbor_tick || player_is_indoors || BYTE(overworld_screen_index) >= 0x80 ||
      main_module_index != 9 || submodule_index != 0 || !g_zenv.ppu->extraLeftRight)
    return false;
  int ax, ay, as, sx, sy, sw, sh;
  AreaRect(overworld_screen_index, &ax, &ay, &as);
  int x = ax + (pos >> 1 & 63) * 16, y = ay + (pos >> 7 & 63) * 16;
  // in sight, or near enough to come in at once (also the drawing between
  // two game frames above 60 Hz, up to 24 px back): always drawn
  HdWorld_ScreenRect(&sx, &sy, &sw, &sh);
  if (x + 48 > sx && x - 32 < sx + sw && y + 48 > sy && y - 32 < sy + sh)
    return false;
  int lx = (BG2HOFS_copy2 & ~15) - 128, ly = (BG2VOFS_copy2 & ~15) - 128;
  return x < lx || x >= lx + 512 || y < ly || y >= ly + 512;
}

// Le caselle delle aree vicine valgono anche con il mondo fermo in vista
// (dialoghi, cartelli, menu, pozioni...), come in HdWorld_Active: prima con un
// cartello aperto l'acqua oltre il bordo dell'area perdeva l'effetto HD
static bool WorldMapOn(void) {
  if (!FeatureOn() || player_is_indoors || overworld_screen_index >= 0x80)
    return false;
  return WorldSceneOn();
}

// The map16 tile at a point of the world, from the map of its area (-1: none)
static int AreaTileAt(int px, int py) {
  int head = HeadAt(px, py);
  if (head < 0)
    return -1;
  AreaMap *m = GetMap(head);
  if (!m)
    return -1;
  int ax, ay, as;
  AreaRect(head, &ax, &ay, &as);
  return m->tiles[((py - ay) >> 4) * 64 + ((px - ax) >> 4)];
}

int HdWorld_WorldTile(int px, int py) {
  if (!WorldMapOn() || px < 0 || py < 0 || px >= 4096 || py >= 4096)
    return -1;
  if (HdWorld_InsideCurrentArea(px, py))
    return -1;  // area corrente: vale la mappa del gioco
  return AreaTileAt(px, py);
}

int HdWorld_AnyAreaTile(int px, int py) {
  if (player_is_indoors || overworld_screen_index >= 0x80)
    return -1;
  return AreaTileAt(px, py);
}

bool HdWorld_SeamlessOn(void) {
  return WorldMapOn();
}

bool HdWorld_OutsideArea(int px, int py) {
  return WorldMapOn() && !HdWorld_InsideCurrentArea(px, py);
}

bool HdWorld_TerrainKnown(int px, int py) {
  return !HdWorld_OutsideArea(px, py) || HdWorld_WorldTile(px, py) >= 0;
}

// The guard called by a snitch lady of Kakariko (0x45) is gone at the change
// of area, as in the original (every change of screen removes all sprites);
// with the continuous world he chased Link for ever
// Without it the scroll still shows him: he stays in sight and goes once off
// the screen, as the other sprites of the area left (the persistent flag
// 0x80 of sprite_defl_bits would keep him); he vanished at the start of the
// scroll
void HdWorld_LeaveArea(void) {
  bool seamless = WorldMapOn();
  if (seamless)
    StoreMap(overworld_screen_index);
  for (int k = 0; k < 16; k++)
    if (sprite_state[k] && sprite_type[k] == 0x45) {
      if (seamless)
        sprite_state[k] = 0;
      else
        sprite_defl_bits[k] &= ~0x80;
    }
}

// Una volta per frame di gioco: l'area corrente (con le ultime modifiche) e
// una delle aree del mondo non ancora lette, finche' ci sono tutte
static void UpdateWorldMap(void) {
  // mirror warp, before the change: the loaded tiles are still the old world's,
  // not those of the area the game already names
  if (!HdWorld_WarpShowsOldWorld())
    StoreMap(overworld_screen_index);
  int world = ShownWorld();
  for (int sq = 0; sq < 64; sq++) {
    int head = Overworld_AreaHead(sq) | world;
    if (!MapReady(head)) {
      GetMap(head);
      return;
    }
  }
}

static uint8 g_saved_ram[0x20000];
static uint16 g_saved_vram[0x8000];

// Shared by RenderArea and hd_pit.c BuildImage, never nested: both run while
// a frame is drawn, outside SaveMain (which reuses g_saved_ram during
// HdWorld_TickNeighbors); GetMap, which can run inside them, has its own copy
static bool g_ram_lent;  // the RAM holds an area or room loaded only for its image

bool HdWorld_RamLent(void) {
  return g_ram_lent;
}

void HdWorld_SaveRamVram(void) {
  g_ram_lent = true;
  memcpy(g_saved_ram, g_ram, sizeof(g_saved_ram));
  memcpy(g_saved_vram, g_zenv.ppu->vram, sizeof(g_saved_vram));
}

void HdWorld_RestoreRamVram(void) {
  g_ram_lent = false;
  memcpy(g_ram, g_saved_ram, sizeof(g_saved_ram));
  memcpy(g_zenv.ppu->vram, g_saved_vram, sizeof(g_saved_vram));
}

// Loads area head into the game state the way the game does leaving a house
// (graphics, colors, tile map), plus the remembered tile changes, and stores
// its tile map. The caller saves and restores the real state
static void LoadAreaLikeExit(int head) {
  // Stessa preparazione di quando si esce all'aperto da una casa
  overworld_screen_index = head;
  Overworld_LoadGFXAndScreenSize();
  InitializeTilesets();
  OverworldLoadScreensPaletteSet();
  Overworld_LoadPalettes(kOverworldBgPalettes[head], overworld_sprite_palettes[head]);
  Palette_SetOwBgColor();
  Overworld_CopyPalettesToCache();
  Overworld_DecompressAndDrawAllQuadrants();
  Overworld_HandleOverlaysAndBombDoors();
  ApplyTiles(head);  // cespugli tagliati e simili (mondo persistente)
  StoreMap(head);
}

// Lost Woods canopy (overlay 0x9e, after the Master Sword): the game puts it
// on BG1, summed at half over the forest, only while Link is in the area.
// Seen from the area next to it (continuous world) it is drawn here, so the
// forest looks different before the mosaic change. Built with the forest's
// own graphics and colors while its image is made (RenderArea): 512 x 512,
// 0 = transparent
enum { kCanopyHead = 0x00, kCanopyOverlay = 0x9e, kCanopySize = 512 };
static uint32 *g_canopy, *g_sky;  // g_sky: behind the Pyramid (BakeSky)
static bool g_canopy_ready;

static bool CanopyArea(int head) {
  return head == kCanopyHead && (save_ow_event_info[0x80] & 0x40);
}

static bool BuildOverlay(uint32 **pix, int overlay) {
  if (!*pix && !(*pix = malloc(kCanopySize * kCanopySize * sizeof(uint32))))
    return false;
  Ppu *ppu = g_zenv.ppu;
  uint16 *m16s = (uint16 *)&g_ram[0x4000];
  Overworld_DecompressAndDrawOneQuadrant(m16s, overlay);
  const uint16 *map8 = GetMap16toMap8Table();
  uint16 chr_base = ppu->bgLayer[0].tileAdr;
  for (int r = 0; r < 32; r++) {
    for (int c = 0; c < 32; c++) {
      uint16 m16 = m16s[r * 64 + c];
      for (int q = 0; q < 4; q++) {
        uint16 e = map8[m16 * 4 + q];
        int pal = e >> 10 & 7;
        bool hf = (e & 0x4000) != 0, vf = (e & 0x8000) != 0;
        int ox = c * 16 + (q & 1) * 8, oy = r * 16 + (q >> 1) * 8;
        const uint16 *t = &ppu->vram[(chr_base + (e & 0x3ff) * 16) & 0x7fff];
        for (int row = 0; row < 8; row++) {
          int rr = vf ? 7 - row : row;
          uint32 *dst = *pix + (oy + row) * kCanopySize + ox;
          for (int col = 0; col < 8; col++) {
            int v = HdFx_Pixel4bpp(t[rr], t[rr + 8], hf ? col : 7 - col);
            dst[col] = v ? 0x01000000u | HdFx_Bgr15ToRgb(HdFx_RealBg(main_palette_buffer, pal * 16 + v)) : 0;
          }
        }
      }
    }
  }
  return true;
}

// The sky behind the Pyramid is on BG1 (overlay 0x96), only while Link is in
// that area, and moves half as much as the ground. From the areas around it was
// the plain colour of the ground, and zoomed out the layer does not reach as far
// as the picture: the image of the area has its own, from the top of the area
enum { kPyramidHead = 0x5b, kPyramidOverlay = 0x96 };
static void BakeSky(AreaImage *img) {
  if (!BuildOverlay(&g_sky, kPyramidOverlay))
    return;
  for (int y = 0; y < img->size; y++) {
    uint32 *row = img->pix + y * img->size;
    const uint32 *sky = g_sky + IntMin(y, kCanopySize - 1) * kCanopySize;
    for (int x = 0; x < img->size; x++)
      if (row[x] >> 24 == 3)
        row[x] = 3u << 24 | (sky[x & (kCanopySize - 1)] & 0xffffff);
  }
}

// Zoomed out in that area: its sky from the image, in the game's frame too
static bool SkyFromImage(void) {
  return HdZoom_Big() && ShownArea() == kPyramidHead;
}

static void RenderArea(AreaImage *img, int head, bool changed_only) {
  HdWorld_SaveRamVram();
  LoadAreaLikeExit(head);
  HdCave_Chars(g_zenv.ppu);  // doors of the cave of hd_cave.c
  Overworld_GbaBridgeChars(g_zenv.ppu, head);  // la VRAM si ripristina qui sotto
  DrawLoadedArea(img, changed_only);
  if (CanopyArea(head))
    g_canopy_ready |= BuildOverlay(&g_canopy, kCanopyOverlay);
  if (head == kPyramidHead)
    BakeSky(img);
  HdWorld_RestoreRamVram();
}

// Disegna in pix (w x h, 0x00RRGGBB) il pezzo di mondo (0 chiaro, 0x40
// oscuro) che comincia nel punto (x0, y0), componendo le aree che tocca come
// le disegna il mondo continuo (RenderArea, che salva e rimette RAM e VRAM: va
// bene anche dentro un labirinto). Fuori dalla mappa resta nero. Per le viste
// dalle stanze sopra il mondo (hd_pit.c)
bool HdWorld_DrawWorldRect(int world, int x0, int y0, int w, int h, uint32 *pix) {
  memset(pix, 0, (size_t)w * h * sizeof(uint32));
  for (int sq = 0; sq < 64; sq++) {
    if (Overworld_AreaHead(sq) != sq)
      continue;  // un'area grande una volta sola (dalla sua testa)
    int head = sq | world, ax, ay, as;
    AreaRect(head, &ax, &ay, &as);
    int lx = IntMax(x0, ax), ly = IntMax(y0, ay);
    int rx = IntMin(x0 + w, ax + as), ry = IntMin(y0 + h, ay + as);
    if (lx >= rx || ly >= ry)
      continue;
    AreaImage img = { 0 };
    img.size = as, img.x = ax, img.y = ay;
    img.pix = malloc((size_t)as * as * sizeof(uint32));
    if (!img.pix)
      return false;
    RenderArea(&img, head, false);
    for (int y = ly; y < ry; y++)
      for (int x = lx; x < rx; x++)
        pix[(y - y0) * w + (x - x0)] = img.pix[(y - ay) * as + (x - ax)] & 0xffffff;
    free(img.pix);
    free(img.anim);
  }
  return true;
}

static bool IsCached(int head) {
  uint32 key = AreaKey(head), ver = StateVersion(head);
  for (int i = 0; i < kMaxImages; i++)
    if (g_images[i].key == key && g_images[i].version == ver)
      return true;
  return false;
}

// The images of the areas whose palette the game animates take the colours
// of the moment, entry by entry: with those of
// the loaded area the Tower seen from 0x45 stood still and jumped to another
// colour when Link crossed the border, and the lightning was only guessed by
// value (PreparePaletteMap)
static uint32 g_live_color[128];
static bool g_live_set[128];

static void PrepareLiveColors(const AreaImage *img) {
  int cur = BYTE(overworld_screen_index), head = img->key & 0x7f;
  memset(g_live_set, 0, sizeof(g_live_set));
  if (!img->idx || !Overworld_HasAnimatedPalette(cur) || g_warp_on)
    return;
  const uint16 *real = main_module_index == 18 ? mapbak_palette : aux_palette_buffer;
  for (int i = 0x20; i < 0x80; i++) {
    if (!(i & 15) || img->pal[i] != real[i])
      continue;  // not the same colour in Link's area
    g_live_set[i] = true;
    g_live_color[i] = HdFx_Bgr15ToRgb(HdFx_RealBg(main_palette_buffer, i));
  }
  if ((cur == 0x47) == (head == 0x47))
    return;
  // Turtle Rock has its own fixed colours there, the other two the barrier's
  const uint16 *own = Overworld_BarrierColors(head);
  for (int i = 0; i < 8; i++) {
    g_live_set[0x68 + i] = own != NULL;
    if (own)
      g_live_color[0x68 + i] = HdFx_Bgr15ToRgb(own[i]);
  }
}

// Color c of an area image (palette entry i, 0 = none) as shown now
static inline uint32 ImageColor(uint32 c, int i) {
  if (!g_live_set[i])
    return Dim(c);
  c = (c & 0xff000000) | g_live_color[i];
  return g_bright >= 15 ? c : HdFx_DimRgb(c, g_bright);
}

static AreaImage *GetAreaImage(int head) {
  uint32 key = AreaKey(head), ver = StateVersion(head);
  AreaImage *free_img = NULL;
  for (int i = 0; i < kMaxImages; i++) {
    AreaImage *img = &g_images[i];
    // the same area, with some tiles changed since (StateVersion: the epoch
    // in the high half, a new one draws everything again)
    if (img->key == key && img->version != ver && (img->version ^ ver) >> 16 == 0) {
      RenderArea(img, head, true);
      img->version = ver;
    }
    if (img->key == key && img->version == ver) {
      img->last_use = ++g_use_counter;
      return img;
    }
    if (!free_img || img->last_use < free_img->last_use)
      free_img = img;
  }
  // al massimo due aree nuove per frame, per non rallentare
  if (g_renders_this_frame >= 2 && !g_render_all)
    return NULL;
  g_renders_this_frame++;
  AreaImage *img = free_img;
  int x, y, size;
  AreaRect(head, &x, &y, &size);
  if (!img->pix || img->size != size) {
    free(img->pix);
    img->pix = malloc(size * size * 4);
    if (!img->pix) {
      img->key = 0;
      return NULL;
    }
  }
  img->key = key, img->version = ver, img->x = x, img->y = y, img->size = size;
  img->last_use = ++g_use_counter;
  free(img->idx);
  img->idx = Overworld_HasAnimatedPalette(head) ? malloc(size * size) : NULL;
  RenderArea(img, head, false);
  return img;
}

// Area (testa) che contiene il punto del mondo, o -1 fuori dalla mappa
static int HeadAt(int wx, int wy) {
  if (wx < 0 || wy < 0 || wx >= 4096 || wy >= kWorldBottom)
    return -1;
  // durante lo specchio, prima del cambio, lo schermo mostra il mondo di prima
  return Overworld_AreaHead((wy >> 9) * 8 + (wx >> 9)) | ShownWorld();
}

int HdWorld_AreaHeadAt(int wx, int wy) {
  return HdWorld_Active() ? HeadAt(wx, wy) : -1;
}

bool HdWorld_IsEmptyCell(int wx, int wy) {
  int head = HeadAt(wx, wy);
  uint32 key = head < 0 ? 0 : AreaKey(head);
  for (int i = 0; key && i < kMaxImages; i++)
    if (g_images[i].key == key && g_images[i].pix)
      return g_images[i].empty[((wy - g_images[i].y) >> 3) * 128 + ((wx - g_images[i].x) >> 3)];
  return false;  // not made yet
}

// Columns of the current area that the PPU has around the game camera (ext
// more pixels per side with the wide screen); the rest of the view comes
// from the area images (HdWorld_Composite)
static void LoadedColumns(int ext, int *x0, int *x1) {
  int ax, ay, as;
  AreaRect(overworld_screen_index, &ax, &ay, &as);
  *x0 = (int16)BG2HOFS_copy - ext, *x1 = (int16)BG2HOFS_copy + 256 + ext;
  // mulinello: all'arrivo il gioco carica solo le 256 colonne normali, le
  // altre ripetono un pezzo di mappa finche' il passaggio non e' finito
  if (main_module_index == 9 && submodule_index == 0x2e)
    *x0 += ext, *x1 -= ext;
  // the game loads the map in 16-pixel columns as the camera moves: the
  // outermost one of the wide screen can still hold the old tiles (a strip
  // with a stale background and stray rocks on the left edge when walking
  // left); only whole columns count, the rest comes from the area image
  *x0 = (*x0 + 15) & ~15, *x1 &= ~15;
  if (*x0 < ax) *x0 = ax;
  if (*x1 > ax + as) *x1 = ax + as;
}

// The part of the world the PPU has drawn right in a picture of that width:
// the columns loaded and the rows of the current area; with the zoom, only
// inside the game's frame
static void DrawnByPpu(int width, int *x0, int *y0, int *x1, int *y1) {
  int ax, ay, as;
  AreaRect(overworld_screen_index, &ax, &ay, &as);
  *y0 = ay, *y1 = ay + as - kHiddenRows;
  if (!HdZoom_Big()) {
    LoadedColumns((width - 256) / 2, x0, x1);
    return;
  }
  int fx, fy, fw, fh;
  LoadedColumns(g_zenv.ppu->extraLeftRight, x0, x1);
  HdZoom_FrameWorld(&fx, &fy, &fw, &fh);
  *x0 = IntMax(*x0, fx), *x1 = IntMin(*x1, fx + fw);
  *y0 = IntMax(*y0, fy), *y1 = IntMin(*y1, fy + fh);
  if (SkyFromImage())
    *x1 = *x0, *y1 = *y0;
}

// Where the frame being composed shows the world (set by HdWorld_Composite)
static struct { int cam_x, cam_y, in_x0, in_x1, in_y0, in_y1, ax, ay; } g_bgq;

// Is the screen pixel (sx, sy) a non-transparent BG2 tile pixel with the
// priority bit (tree canopies, roofs, bridges)? The sprites drawn apart (the
// neighbor areas, the guests, the pieces beyond the area border) are pasted
// over the finished frame: without this check they ended up over the canopies
// that hide Link and the enemies of the game
static bool BgHighAt(int sx, int sy) {
  int wx = g_bgq.cam_x + sx, wy = g_bgq.cam_y + sy;
  if (wx >= g_bgq.in_x0 && wx < g_bgq.in_x1 && wy >= g_bgq.in_y0 && wy < g_bgq.in_y1) {
    // drawn by the PPU: the tile of the game's map
    uint16 m16 = dung_bg2[((wy - g_bgq.ay) >> 4) * 64 + ((wx - g_bgq.ax) >> 4)];
    uint16 e = GetMap16toMap8Table()[m16 * 4 + (wy >> 3 & 1) * 2 + (wx >> 3 & 1)];
    if (!(e & 0x2000))
      return false;
    Ppu *ppu = g_zenv.ppu;
    int row = e & 0x8000 ? 7 - (wy & 7) : wy & 7, col = wx & 7;
    const uint16 *t = &ppu->vram[(ppu->bgLayer[1].tileAdr + (e & 0x3ff) * 16) & 0x7fff];
    return HdFx_Pixel4bpp(t[row], t[row + 8], e & 0x4000 ? col : 7 - col) != 0;
  }
  int head = HeadAt(wx, wy);
  if (head < 0)
    return false;
  static int last_head = -1;
  static AreaImage *last_img;
  AreaImage *img = last_head == head && last_img && last_img->key == AreaKey(head) ? last_img : GetAreaImage(head);
  last_head = head, last_img = img;
  if (!img)
    return false;
  int ix = wx - img->x, iy = IntMin(wy - img->y, img->size - kHiddenRows - 1);
  return (unsigned)ix < (unsigned)img->size && (unsigned)iy < (unsigned)img->size &&
         img->pix[iy * img->size + ix] >> 31;
}

// Prepara in anticipo, una per frame, le aree che confinano con quella
// corrente: quando compaiono sullo schermo sono gia' pronte
static void PrefetchNeighbors(void) {
  if (g_renders_this_frame)
    return;
  int ax, ay, as;
  AreaRect(overworld_screen_index, &ax, &ay, &as);
  int sx0 = ax / 512 - 1, sy0 = ay / 512 - 1, sx1 = (ax + as) / 512, sy1 = (ay + as) / 512;
  int px, py, pw, ph;
  if (HdZoom_PictureWorld(&px, &py, &pw, &ph)) {  // a bit more than the zoom shows
    enum { kAhead = 256 };
    sx0 = IntMin(sx0, (px - kAhead) >> 9), sx1 = IntMax(sx1, (px + pw + kAhead) >> 9);
    sy0 = IntMin(sy0, (py - kAhead) >> 9), sy1 = IntMax(sy1, (py + ph + kAhead) >> 9);
  }
  for (int sy = sy0; sy <= sy1; sy++)
    for (int sx = sx0; sx <= sx1; sx++) {
      if (sx < 0 || sy < 0 || sx > 7 || sy > 7)
        continue;
      int head = HeadAt(sx * 512, sy * 512);
      if (head >= 0 && !IsCached(head)) {
        GetAreaImage(head);
        return;
      }
    }
}

// Strato sovrapposto dell'area corrente (nebbia del Bosco Perduto, pioggia e
// buio del temporale, nuvole): il gioco lo mette sullo schermo secondario
// (BG1) e lo somma a meta' al terreno e agli sprite. Sullo schermo copre
// tutto, ma dove il terreno viene dalle immagini delle aree il disegno della
// PPU viene sostituito: lo si somma qui allo stesso modo, leggendolo dalla
// memoria video, su tutto quello che si disegna al posto della PPU (immagini,
// caselle animate), cosi' il tempo atmosferico continua oltre
// il bordo dell'area.
//
// Sulla Montagna della Morte e alla Piramide lo stesso schermo secondario
// porta invece il panorama sotto le nuvole, che scorre piu' lento del
// terreno: il gioco lo somma solo allo sfondo (dove il terreno e'
// trasparente). Le immagini delle aree hanno li' il colore di fondo, a cui
// si somma qui il panorama dal vivo: continua oltre il bordo dell'area e
// non cambia quando si passa da un'area all'altra.
typedef struct OverlayCtx {
  bool on;     // strato sommato a meta' a tutto (nebbia, pioggia, nuvole)
  bool sky;    // strato sommato solo allo sfondo (panorama della montagna)
  bool half;   // somma dimezzata
  int blend;   // al posto della meta': fusione GBA in sedicesimi (Ppu.gbaBlend)
  int x0, y0;  // posizione nello strato del pixel 0,0 dello schermo
  bool flat;   // every drawn pixel of the layer is its colour 1 (improved rain)
} OverlayCtx;

static void OverlayBegin(OverlayCtx *o, int ext) {
  Ppu *ppu = g_zenv.ppu;
  bool sub = (ppu->screenEnabled[1] & 1) && !(ppu->screenEnabled[0] & 1) && ppu->addSubscreen &&
             !ppu->subtractColor && ppu->mode != 7;
  // pioggia del prologo: nei lampi il gioco toglie la meta' (somma piena,
  // CGADSUB 0x32); anche le aree vicine del mondo continuo devono schiarirsi
  o->on = sub && (ppu->mathEnabled & 2) && (ppu->halfColor || Overworld_RainActive());
  o->sky = sub && !o->on && (ppu->mathEnabled & 0x20);
  o->half = ppu->halfColor;
  o->blend = ppu->gbaBlend > 16 ? 16 : ppu->gbaBlend;
  o->x0 = ppu->bgLayer[0].hScroll + ppu->bgBiasX - ext;
  o->y0 = ppu->bgLayer[0].vScroll + ppu->bgBiasY + 1;
  o->flat = false;
  // nebbia del Bosco Perduto migliorata: la disegna hd_fx.c su tutto
  if (HdFx_FogReplacesOverlay())
    o->on = o->sky = false;
}

// Colours the PPU drew the frame with (the mirror swaps them while drawing)
static const uint16 *DrawnCgram(void) {
  return g_warp_on ? g_warp_drawn_cgram : g_zenv.ppu->cgram;
}

const uint16 *HdWorld_WarpDrawnColors(void) {
  return g_warp_on ? g_warp_drawn_cgram : NULL;
}

// Colore (BGR a 15 bit) dello strato BG1 nel pixel sx, sy dello schermo; -1
// dove e' trasparente
static int OverlayColor(const OverlayCtx *o, int sx, int sy) {
  Ppu *ppu = g_zenv.ppu;
  int c = HdFx_BgTilePixel(ppu, &ppu->bgLayer[0], o->x0 + sx, o->y0 + sy);
  if (c && o->flat)
    c = (c & ~0xf) | 1;
  return c ? HdFx_RealBg(DrawnCgram(), c) : -1;
}

int HdWorld_OverlayColorAt(int sx, int sy) {
  OverlayCtx o;
  OverlayBegin(&o, HdZoom_Ext(g_zenv.ppu));
  return OverlayColor(&o, sx, sy);
}

// Fixed color of the color math (COLDATA) as BGR555
static inline int FixedColor15(const Ppu *ppu) {
  return ppu->fixedColorR | ppu->fixedColorG << 5 | ppu->fixedColorB << 10;
}

// Channels r, g, b (>= 0) capped at 255, with the layer byte of c
static inline uint32 PackSat(uint32 c, int r, int g, int b) {
  return (c & 0xff000000) | (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
}

static inline uint32 OverlayBlend(const OverlayCtx *o, uint32 c, int sx, int sy) {
  if (o->sky) {
    uint32 l = c >> 24;
    // only the backdrop, and only where it is the sky: the images of the
    // mountain mark it as layer 3 (DrawLoadedArea), those of the plains as 5
    // (sliding to a limit, EaseLimit, a plain area shows from the mountain:
    // its trees had a blue outline)
    if (l != 3)
      return c;
    // come la PPU: colore di fondo attuale piu' lo strato (somma dimezzata
    // se richiesto), o piu' il colore fisso dove lo strato e' trasparente.
    // Colori a 5 bit, R nei bit bassi.
    Ppu *ppu = g_zenv.ppu;
    int col = OverlayColor(o, sx, sy);
    bool half = o->half && col >= 0;
    if (col < 0)
      col = FixedColor15(ppu);
    int base = DrawnCgram()[0], ch[3];
    for (int k = 0; k < 3; k++) {
      int v = (base >> (5 * k) & 31) + (col >> (5 * k) & 31);
      if (half) v >>= 1;
      if (v > 31) v = 31;
      ch[k] = v << 3 | v >> 2;
    }
    return Dim((c & 0xff000000) | ch[0] << 16 | ch[1] << 8 | ch[2]);
  }
  if (!o->on)
    return c;
  int col = OverlayColor(o, sx, sy);
  if (!o->half) {
    // somma piena come la PPU (lampi): strato, o colore fisso dove e' trasparente
    Ppu *ppu = g_zenv.ppu;
    if (col < 0)
      col = FixedColor15(ppu);
    if (!col)
      return c;
    uint32 oc = Dim(HdFx_Bgr15ToRgb((uint16)col));
    int r = (c >> 16 & 255) + (oc >> 16 & 255), g = (c >> 8 & 255) + (oc >> 8 & 255), b = (c & 255) + (oc & 255);
    return PackSat(c, r, g, b);
  }
  if (col < 0)
    return c;  // trasparente: il terreno resta com'e'
  uint32 oc = HdFx_Bgr15ToRgb((uint16)col);
  // anche lo strato segue la luminosita' del gioco (dissolvenze): senza, con la
  // pioggia le colonne oltre il bordo dell'area restavano chiare mentre il
  // resto dello schermo andava al nero (aprendo e chiudendo la mappa)
  oc = Dim(oc);
  int r = oc >> 16 & 255, g = oc >> 8 & 255, b = oc & 255;
  if (o->blend) {  // lampi della pioggia con Meno flash GBA
    r = ((c >> 16 & 255) + r) * o->blend >> 4, g = ((c >> 8 & 255) + g) * o->blend >> 4, b = ((c & 255) + b) * o->blend >> 4;
    return PackSat(c, r, g, b);
  }
  return (c & 0xff000000) | (((c >> 16 & 255) + r) >> 1) << 16 | (((c >> 8 & 255) + g) >> 1) << 8 | ((c & 255) + b) >> 1;
}

// The weather layer (rain and the storm's dark, fog, clouds) over a colour an
// HD effect draws after the PPU, as the game sums it over the scenery: the
// ice of the Ice Rod and the Ether lies under the rain. With the improved
// rain the layer is the plain storm colour (its drops fall afterwards,
// HdFx_RainOverIce). One context per frame: HdWorld_WeatherBegin
static OverlayCtx g_weather;

bool HdWorld_WeatherBegin(void) {
  OverlayBegin(&g_weather, HdZoom_Ext(g_zenv.ppu));
  g_weather.flat = HdFx_RainFlat();
  return g_weather.on;
}

uint32 HdWorld_WeatherOnto(uint32 c, int sx, int sy) {
  return g_weather.on ? OverlayBlend(&g_weather, c, sx, sy) : c;
}

// The colour under the layer (WeatherOnto undone, for the plain and the
// halved sum): what the scenery looks like without the rain
uint32 HdWorld_WeatherOff(uint32 c, int sx, int sy) {
  if (!g_weather.on || g_weather.blend)
    return c;
  int col = OverlayColor(&g_weather, sx, sy);
  if (!g_weather.half && col < 0)
    col = FixedColor15(g_zenv.ppu);
  if (col <= 0)
    return c;
  uint32 oc = Dim(HdFx_Bgr15ToRgb((uint16)col));
  int ch[3];
  for (int k = 0; k < 3; k++) {
    int v = c >> (8 * k) & 255, o = oc >> (8 * k) & 255;
    v = g_weather.half ? 2 * v - o : v - o;
    ch[k] = v < 0 ? 0 : v > 255 ? 255 : v;
  }
  return (c & 0xff000000) | ch[2] << 16 | ch[1] << 8 | ch[0];
}

// Ridisegna le caselle animate delle immagini visibili con il fotogramma
// d'animazione attuale (stessa memoria video per tutte le aree dello stesso
// mondo), dove il fondale viene dalle immagini
typedef struct AnimJob {
  const AreaImage *img;
  uint8 *pixels;
  int pitch, width, height, cam_x, cam_y, in_x0, in_x1, in_y0, in_y1;
  const OverlayCtx *ov;
} AnimJob;

static void AnimCells(void *ctx, int part, int begin, int end);

static void DrawAnimatedCells(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y,
                              const OverlayCtx *ov) {
  // colonne in cui disegna il gioco (come in HdWorld_Composite): con la
  // telecamera morbida la vista va qualche pixel oltre, e li' anche le celle
  // dell'area corrente vengono dall'immagine (con il disegno di quando e'
  // stata fatta: sui bordi della palude restavano pezzi marroni)
  // (LoadedColumns also clamps them to the current area: same result, they
  // are only compared with cells inside it)
  int in_x0, in_x1, in_y0, in_y1;
  DrawnByPpu(width, &in_x0, &in_y0, &in_x1, &in_y1);
  for (int i = 0; i < kMaxImages; i++) {
    AreaImage *img = &g_images[i];
    if (!img->key || !img->n_anim || ((img->key ^ ShownWorld()) & 0x40) ||
        img->version != StateVersion(img->key & 0x7f) || img->key != AreaKey(img->key & 0x7f))
      continue;  // vuota, dell'altro mondo, o una versione vecchia dell'area (o di prima di un evento)
    if (img->x + img->size <= cam_x || img->x >= cam_x + width ||
        img->y + img->size <= cam_y || img->y >= cam_y + height)
      continue;
    PrepareLiveColors(img);
    AnimJob j = { img, pixels, pitch, width, height, cam_x, cam_y, in_x0, in_x1, in_y0, in_y1, ov };
    if (HdZoom_Big())
      HdPar_For(AnimCells, &j, img->n_anim);
    else
      AnimCells(&j, 0, 0, img->n_anim);
  }
}

// Cells begin..end-1 of an image (each has its own pixels)
static void AnimCells(void *ctx, int part, int begin, int end) {
  const AnimJob *j = (const AnimJob *)ctx;
  const AreaImage *img = j->img;
  const OverlayCtx *ov = j->ov;
  uint8 *pixels = j->pixels;
  int pitch = j->pitch, width = j->width, height = j->height, cam_x = j->cam_x, cam_y = j->cam_y;
  int in_x0 = j->in_x0, in_x1 = j->in_x1, in_y0 = j->in_y0, in_y1 = j->in_y1;
  Ppu *ppu = g_zenv.ppu;
  uint16 chr_base = ppu->bgLayer[1].tileAdr;
  {
    for (int n = begin; n < end; n++) {
      AnimCell *ac = &img->anim[n];
      int sx0 = img->x + ac->x - cam_x, sy0 = img->y + ac->y - cam_y;
      if (sx0 + 8 <= 0 || sy0 + 8 <= 0 || sx0 >= width || sy0 >= height)
        continue;
      // ultime righe nascoste: ripetono l'ultima riga visibile della cella,
      // con il fotogramma d'animazione attuale (come fa HdWorld_Composite con
      // il resto dell'immagine; prima restava il fotogramma dell'immagine, che
      // sulle sponde dei fiumi faceva una riga diversa sul confine)
      int last = img->size - kHiddenRows - 1 - ac->y;
      bool hidden = last < 7;
      // celle allineate a 8 pixel e aree a 512: questi controlli valgono per
      // tutta la cella
      int cwx = img->x + ac->x, cwy = img->y + ac->y;
      bool by_game = HdWorld_InsideCurrentArea(cwx, cwy);
      // in parte oltre le colonne del gioco (the rows only with the zoom)
      bool beyond = by_game && (cwx < in_x0 || cwx + 8 > in_x1 || cwy < in_y0 ||
                                cwy + 8 > (hidden ? in_y1 + kHiddenRows : in_y1));
      if (by_game && !hidden && !beyond)
        continue;  // qui disegna gia' il gioco (tranne le righe nascoste)
      if (HeadAt(cwx, cwy) != (img->key & 0x7f))
        continue;  // coperta da un'altra area (o fuori dalla mappa)
      int e = ac->entry, tile = e & 0x3ff;
      bool hf = (e & 0x4000) != 0, vf = (e & 0x8000) != 0;
      const uint16 *t = &ppu->vram[(chr_base + tile * 16) & 0x7fff];
      for (int row = 0; row < 8; row++) {
        int sy = sy0 + row;
        if ((unsigned)sy >= (unsigned)height)
          continue;
        int src = row;
        bool game_row = by_game;
        if (hidden && row > last)
          src = last, game_row = false;
        else if (by_game && !beyond)
          continue;
        if (game_row && (cwy + row < in_y0 || cwy + row >= in_y1))
          game_row = false;
        uint32 *dst = (uint32 *)(pixels + sy * pitch);
        int rr = vf ? 7 - src : src;
        uint16 p01 = t[rr], p23 = t[rr + 8];
        for (int col = 0; col < 8; col++) {
          int sx = sx0 + col;
          if ((unsigned)sx >= (unsigned)width)
            continue;
          if (game_row && cwx + col >= in_x0 && cwx + col < in_x1)
            continue;
          if (OverScenery(dst[sx]))
            continue;  // HUD e sprite restano davanti
          int bit = hf ? col : 7 - col;
          int v = HdFx_Pixel4bpp(p01, p23, bit);
          uint32 c = ac->color[v];
          if (!v && c >> 24 == 3)  // the sky of the image (BakeSky)
            c = img->pix[(ac->y + src) * img->size + ac->x + col] & 0x7fffffff;
          dst[sx] = OverlayBlend(ov, ImageColor(c, (e >> 10 & 7) * 16 + v), sx, sy);
        }
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Nemici che seguono Link da un'area all'altra
//
// Un nemico che insegue Link non si ferma al bordo della sua area. Quando
// Link passa in un'altra area, o quando il nemico di un'area vicina entra in
// quella di Link, diventa un nemico del gioco vero (puo' ferire ed essere
// colpito) che non appartiene piu' a nessuna area: la sua area lo conta come
// sconfitto finche' il mondo non torna com'era. Se la grafica o i colori dei
// nemici dell'area di Link sono diversi da quelli della sua area, lo si
// disegna a parte con i suoi, in una copia della PPU.

enum { kMaxGuests = 16, kMaxPending = 8 };
// Inseguimento: cresce mentre il nemico si avvicina a Link e cala se si
// allontana; da kChaseFollow in su (e non troppo lontano) il nemico lo segue
enum { kChaseMax = 120, kChaseFollow = 16, kChaseNear = 48, kFollowDist = 192 };
// al cambio d'area segue Link anche chi gli e' cosi' vicino, inseguendolo o no
enum { kNearFollow = 128 };

// Grafica dei nemici: seconda tabella degli sprite e loro colori
typedef struct GuestGfx {
  uint16 vram[0x1000];
  uint16 cgram[0x80];
} GuestGfx;

typedef struct Guest {
  bool used;
  uint8 k, type;
  GuestGfx gfx;
} Guest;

// Nemico che lascia la sua area vicina per entrare in quella di Link
typedef struct Pending {
  EnemyRec rec;
  uint8 area;  // area d'origine, 0xff = colpo o altro oggetto senza area
  GuestGfx gfx;
} Pending;

static Guest g_guests[kMaxGuests];
static Pending g_pending[kMaxPending];
static int g_n_pending, g_pending_room;
static GuestGfx g_area_gfx;  // grafica dell'area corrente all'ultimo frame di gioco
static bool g_area_gfx_valid;
static uint8 g_chase[16], g_chase_type[16];

// Vero se il nemico sta inseguendo Link (vedi ChaseStep), nel gioco vero o
// nella copia dell'area vicina
static bool Chasing(int k) {
  return (g_hd_neighbor_tick ? (g_live_chase ? g_live_chase[k] : 0) : g_chase[k]) >= kChaseFollow;
}
static bool g_carried[16];  // nemico che segue Link fuori dalla sua area
static uint16 g_chase_x[16], g_chase_y[16];
static Ppu *g_guest_ppu;
static uint32 *g_guest_pix, *g_guest_tmp;
static int g_guest_y0, g_guest_y1;  // rows of g_guest_pix with something (DrawGuests)
static int g_guest_w, g_guest_h;
static bool g_guest_drawn;
// Voci OAM del gioco nascoste per questo disegno (si rimettono dopo: con
// piu' disegni per frame di gioco servono ancora)
static uint16 g_hidden_oam[128];
static int16 g_hidden_y[128];
static uint8 g_hidden_f0[128];
static bool g_hidden[128];

static void UnhideObj(Ppu *p, int i) {
  p->oam[i * 2] = g_hidden_oam[i], p->objY[i] = g_hidden_y[i], p->objShowF0[i] = g_hidden_f0[i];
  g_hidden[i] = false;
}

static void SaveGfx(GuestGfx *g, const Ppu *p) {
  for (int i = 0; i < 0x1000; i++)
    g->vram[i] = p->vram[(p->objTileAdr2 + i) & 0x7fff];
  memcpy(g->cgram, p->cgram + 0x80, sizeof(g->cgram));
}

static bool SameGfx(const GuestGfx *g, const Ppu *p) {
  if (memcmp(g->cgram, p->cgram + 0x80, sizeof(g->cgram)))
    return false;
  for (int i = 0; i < 0x1000; i++)
    if (g->vram[i] != p->vram[(p->objTileAdr2 + i) & 0x7fff])
      return false;
  return true;
}

static void LoadGfx(Ppu *p, const GuestGfx *g) {
  for (int i = 0; i < 0x1000; i++)
    p->vram[(p->objTileAdr2 + i) & 0x7fff] = g->vram[i];
  memcpy(p->cgram + 0x80, g->cgram, sizeof(g->cgram));
}

static Guest *GuestFind(int k) {
  for (int i = 0; i < kMaxGuests; i++)
    if (g_guests[i].used && g_guests[i].k == k)
      return &g_guests[i];
  return NULL;
}

static void GuestAdd(int k, const GuestGfx *gfx) {
  Guest *g = GuestFind(k);
  for (int i = 0; i < kMaxGuests && !g; i++)
    if (!g_guests[i].used)
      g = &g_guests[i];
  if (!g)
    return;  // si disegna con la grafica dell'area di Link
  g->used = true, g->k = k, g->type = sprite_type[k];
  memcpy(&g->gfx, gfx, sizeof(GuestGfx));
}

// Via quelli sconfitti, o il cui posto e' passato a un altro nemico
static void GuestsCheck(void) {
  for (int i = 0; i < kMaxGuests; i++) {
    Guest *g = &g_guests[i];
    if (g->used && (!sprite_state[g->k] || sprite_type[g->k] != g->type || sprite_N_word[g->k] != 0xffff))
      g->used = false;
  }
}

static void ChaseStep(uint8 *chase, int ox, int oy, int nx, int ny, int lx, int ly) {
  if (ox == nx && oy == ny)
    return;
  int d0 = abs(ox - lx) + abs(oy - ly), d1 = abs(nx - lx) + abs(ny - ly);
  if (d1 < d0)
    *chase = *chase + 1 > kChaseMax ? kChaseMax : *chase + 1;
  else if (d1 > d0 && d1 >= kChaseNear)  // vicino a Link (colpi, rimbalzi) non cala
    *chase = *chase > 2 ? *chase - 2 : 0;
}

static int LinkDist(int k) {
  return abs(SpriteWorldX(k) - link_x_coord) + abs(SpriteWorldY(k) - link_y_coord);
}

static bool IsFollower(int k, uint8 chase) {
  if (sprite_type[k] == 0x55 && !sprite_E[k])
    return false;  // lo Zora resta nella sua acqua (sprite_E: la sua palla di fuoco)
  // the chimney (smiths' hut) stays on its roof: carried along by Link it made
  // its smoke in the wrong area
  if (sprite_type[k] == 0xd1 && !player_is_indoors && !sprite_ai_state[k])
    return false;
  int d = LinkDist(k);
  return sprite_state[k] == 9 && d < kFollowDist && (chase >= kChaseFollow || d < kNearFollow);
}

// Il nemico k dell'area 'area' diventa un ospite dell'area di Link (come chi
// segue Link oltre il bordo): la sua area lo conta sconfitto (CarriedFrom: non
// ricompare due volte) e si disegna con la grafica della sua area
static void MakeGuest(int k, int area) {
  AreaState *st = &g_states[area & 0x7f];
  uint16 blk = sprite_N_word[k];
  int j = 0;
  for (int i = 0; i < st->n_alive; i++)
    if (st->alive[i].blk != blk)
      st->alive[j++] = st->alive[i];
  st->n_alive = j;
  if (st->n_killed < kMaxKilled)
    st->killed[st->n_killed++] = blk;
  sprite_N_word[k] = 0xffff;
  MarkCarried(k, area, blk);
  if (g_area_gfx_valid)
    GuestAdd(k, &g_area_gfx);
  g_chase[k] = kChaseMax;
  g_carried[k] = true;
}

// Nemico dell'area in mano a Link (stato 10) o lanciato da poco: non si
// toglie mai per fare posto (PickAreaEnemy vuole lo stato 9) e il bordo
// dell'area non lo ferma; se cade in un'altra area diventa un ospite, cioe'
// un nemico che ha perso Link (scelta dell'utente, 02/11/2026)
enum { kThrownFrames = 64 };
static uint8 g_thrown[16];

static void GuestSendHome(int k);
static void SendLeftGuestsHome(int ax, int ay, int as);
static bool GuestInView(int k);
static bool GuestBackHome(int k);
static bool g_left[16];  // guest left behind in view (SendLeftGuestsHome)

// Flyers that chase Link for ever: the Dark World raven (0x00 with sprite_A,
// Sprite_Raven never stops attacking), the bees (0x79, Bee_Main) and the
// awake vulture (0x01 state 1, circling). On the SNES they lived only on
// Link's screen; with the continuous world they followed him across the whole
// map. After kFlyerGiveUp frames with Link out of their home area they give
// up and fly away (the raven with its own flight, the others straight away
// from Link, the vulture rising), and once out of view (bird and shadow)
// they go home (area enemies and guests) or vanish (bees from a hive or a
// bush). Inside their area they behave as in the original
enum { kFlyerGiveUp = 6 * 60 };
static uint16 g_flyer_away[16];
static int16 g_flyer_home[16];   // home area of a bee (where it was first seen)
static uint8 g_flyer_type[16];   // sprite type seen last frame (0xff none)
static bool g_flyer_left[16];    // gave up, flying away

static bool FlyerChases(int k) {
  uint8 t = sprite_type[k];
  return (t == 0x00 && sprite_ai_state[k] == 2 && is_in_dark_world && sprite_A[k]) ||
         (t == 0x79 && sprite_ai_state[k] == 1) || (t == 0x01 && sprite_ai_state[k] == 1);
}

// Home area (head) of flyer k, -1 if unknown
static int FlyerHome(int k) {
  if (IsAreaEnemy(k)) {
    int hx, hy;
    HomeOf(k, &hx, &hy);
    return HeadAt(hx, hy);
  }
  if (IsMarkedCarried(k))
    return carried_area[k] & 0x7f;
  return g_flyer_home[k];
}

// True when k left the game (sent home or removed)
static bool FlyerGiveUp(int k, int x, int y) {
  if (sprite_state[k] != 9 || sprite_type[k] != g_flyer_type[k]) {
    g_flyer_type[k] = sprite_state[k] ? sprite_type[k] : 0xff;
    g_flyer_home[k] = sprite_state[k] ? HeadAt(x + 8, y + 8) : -1;
    g_flyer_away[k] = 0, g_flyer_left[k] = false;
    return false;
  }
  if (g_flyer_left[k]) {
    if (sprite_type[k] == 0x00) {
      sprite_ai_state[k] = 3;  // the raven's own flight
    } else {
      // bee (Bee_Main) and vulture (Sprite_01_Vulture, it also rises) keep
      // their speed while sprite_delay_main runs: straight away from Link
      sprite_delay_main[k] = 40;
      if (sprite_type[k] == 0x01 && sprite_z[k] > 200)
        sprite_z[k] = 200;  // (sprite_z is 8 bits)
      ProjectSpeedRet pt = Sprite_ProjectSpeedTowardsLink(k, sprite_type[k] == 0x01 ? 32 : 24);
      sprite_x_vel[k] = -pt.x, sprite_y_vel[k] = -pt.y;
      // only the bee, a single piece, turns by its flags (Bee_Main); the
      // vulture is drawn in two mirrored halves (Vulture_Draw): mirrored one by
      // one in their place, its wings came apart
      if (sprite_type[k] == 0x79)
        sprite_oam_flags[k] = sprite_oam_flags[k] & ~0x40 | (sign8(-pt.x) ? 0 : 0x40);
    }
    if (InView(x, y - sprite_z[k], 32) || InView(x, y, 32))
      return false;
    g_flyer_left[k] = false;
    if (g_carried[k])
      GuestSendHome(k);
    else if (IsAreaEnemy(k))
      ResetEnemy(k);
    else
      sprite_state[k] = 0;
    return true;
  }
  int home = FlyerHome(k);
  if (!FlyerChases(k) || (home >= 0 && HeadAt(link_x_coord + 8, link_y_coord + 12) == home)) {
    g_flyer_away[k] = 0;
  } else if (++g_flyer_away[k] >= kFlyerGiveUp) {
    g_flyer_away[k] = 0;
    g_flyer_left[k] = true;
  }
  return false;
}

// Una volta per frame di gioco, nell'area corrente
static void TrackMain(void) {
  GuestsCheck();
  int cur = BYTE(overworld_screen_index);
  int ax, ay, as;
  AreaRect(cur, &ax, &ay, &as);
  for (int k = 0; k < 16; k++) {
    if (sprite_state[k] && sprite_type[k] == g_chase_type[k] && HdWorld_SpriteParked(k))
      continue;  // its last place in the world stays in g_chase_x/y
    bool held = sprite_state[k] == 10 && IsAreaEnemy(k);
    if (held)
      g_thrown[k] = kThrownFrames;
    else if (g_thrown[k] && --g_thrown[k] && IsAreaEnemy(k)) {
      if (!InSquare(SpriteWorldX(k) + 8, SpriteWorldY(k) + 8, ax, ay, as))
        MakeGuest(k, cur), g_thrown[k] = 0;
    }
    // i nemici dell'area che camminano (non chi segue Link) non ne escono,
    // neanche quando vengono respinti; chi vola va dove vuole
    if (IsAreaEnemy(k) && !g_carried[k] && !FreeMover(k) && !g_thrown[k])
      KeepInArea(k, g_chase_x[k], g_chase_y[k], sprite_type[k] == g_chase_type[k], ax, ay, as);
    int x = SpriteWorldX(k), y = SpriteWorldY(k);
    if (!sprite_state[k] || sprite_type[k] != g_chase_type[k])
      g_chase[k] = 0, g_chase_type[k] = sprite_state[k] ? sprite_type[k] : 0xff, g_carried[k] = false, g_thrown[k] = 0, g_left[k] = false;
    else
      ChaseStep(&g_chase[k], g_chase_x[k], g_chase_y[k], x, y, link_x_coord, link_y_coord);
    g_chase_x[k] = x, g_chase_y[k] = y;
    if (FlyerGiveUp(k, x, y))
      continue;
    if (!IsMarkedCarried(k))
      carried_area[k] = 0;
  }
  SaveGfx(&g_area_gfx, g_zenv.ppu);
  g_area_gfx_valid = true;
  g_last_head = cur;
  SendLeftGuestsHome(ax, ay, as);
  ReturnHomeWhenAway();
  ResetFarEnemies(link_x_coord, link_y_coord, g_ram);
  UpdateWorldMap();
}

static bool GuestInView(int k) {
  int x = SpriteWorldX(k), y = SpriteWorldY(k);
  return InView(x, y - sprite_z[k], 32) || InView(x, y, 32);
}

// Guests left in an area Link went out of while they were in view
// (HdWorld_BeforeNewSprites): once out of view they go home as the others
// did at the area change; back in Link's area they are guests as before
static void SendLeftGuestsHome(int ax, int ay, int as) {
  for (int k = 0; k < 16; k++) {
    if (!g_left[k])
      continue;
    if (!IsMarkedCarried(k) || InSquare(SpriteWorldX(k) + 8, SpriteWorldY(k) + 8, ax, ay, as)) {
      g_left[k] = false;
      continue;
    }
    if (IsFollower(k, g_chase[k]) || g_thrown[k] || GuestInView(k))
      continue;
    g_left[k] = false;
    if (!GuestBackHome(k))
      GuestSendHome(k);
  }
}

// Guest k leaves the game and goes back home (like an enemy that lost Link,
// HdWorld_CarriedLost); its separate drawing is dropped
static void GuestSendHome(int k) {
  Guest *g = GuestFind(k);
  if (g)
    g->used = false;
  HdWorld_CarriedLost(k);
  sprite_state[k] = 0;
}

// The enemy blk of the area is no longer among the defeated ones
static void ForgetKilled(AreaState *st, uint16 blk) {
  int j = 0;
  for (int i = 0; i < st->n_killed; i++)
    if (st->killed[i] != blk)
      st->killed[j++] = st->killed[i];
  st->n_killed = j;
}

// Guest k stops following Link while it is inside its home area: it becomes
// that area's enemy again, where it stands, and the area's copy moves it on
// (before, it vanished in view when Link changed area). The copy is rebuilt
// from the area's records, so a copy already running picks it up too.
// False when it can't (not at home, area not remembered, no room)
static bool GuestBackHomeIn(int k, struct LiveArea *la);
static bool GuestBackHome(int k) {
  return GuestBackHomeIn(k, NULL);
}

// la: the running copy of its home, which takes it in at once; NULL: the copy
// is made again
static bool GuestBackHomeIn(int k, struct LiveArea *la) {
  if (!IsMarkedCarried(k))
    return false;
  int a = carried_area[k] & 0x7f;
  uint16 blk = carried_blk[k];
  AreaState *st = &g_states[a];
  int ax, ay, as;
  AreaRect(a, &ax, &ay, &as);
  if (!st->used || st->n_alive >= kMaxAlive || IsHoming(a, blk) ||
      !InSquare(SpriteWorldX(k) + 8, SpriteWorldY(k) + 8, ax, ay, as))
    return false;
  ForgetKilled(st, blk);
  sprite_N_word[k] = blk;
  EnemyRec *r = &st->alive[st->n_alive++];
  r->blk = blk;
  r->x = SpriteWorldX(k), r->y = SpriteWorldY(k), r->z = sprite_z[k];
  SaveFields(k, r->data);
  if (!la || !LiveTakeIn(la, k))
    LiveDropArea(a);
  Guest *g = GuestFind(k);
  if (g)
    g->used = false;
  carried_area[k] = 0;
  g_carried[k] = false;
  sprite_state[k] = 0;
  return true;
}

// Removes the sprites that area enemy k created when it appeared (see
// Companions): it leaves, and when it is loaded again it makes new ones
static void DropCompanionsOf(int k, int area) {
  if (!IsAreaEnemy(k))
    return;
  const CompanionInfo *ci = Companions(k, area);
  for (int j = 0; j < 16; j++) {
    if (j == k || !sprite_state[j] || sprite_N_word[j] != 0xffff || GuestFind(j) || IsMarkedCarried(j) ||
        g_thrown[j] || IsFollower(j, g_chase[j]))
      continue;
    for (int i = 0; i < ci->n; i++)
      if (sprite_type[j] == ci->types[i]) {
        sprite_state[j] = 0;
        break;
      }
  }
}

// A sprite without an area (shots, avenger cuccos...) that crosses the border
// with Link keeps the graphics of the area it was born in, as guests do: in
// the new area its tiles and palette are another area's (cuccos turned into
// orange bats)
static void KeepAreaGfx(int k) {
  if (g_area_gfx_valid && sprite_N_word[k] == 0xffff && !GuestFind(k))
    GuestAdd(k, &g_area_gfx);
}

// Area enemies that were chasing Link when he left their area and stay there
// (too far to cross with him): their area's copy starts with the same chase
// (LiveBuild), so they keep running at Link while they see him
// (EnemySeesLink, Chasing) instead of stopping at once (the red soldier left
// behind by a hookshot jump stood still as soon as it was off the screen)
enum { kMaxHandoff = 16 };
typedef struct Handoff { int area; uint16 blk; uint8 chase; } Handoff;
static Handoff g_handoff[kMaxHandoff];
static int g_n_handoff;

// A sprite without an area that the game never removes off screen (the eyes of
// the talking trees, the other pieces in Companions), left out of view: nothing
// would ever free its slot, and the enemies of the next areas had none left
static bool IsLeftPiece(int k) {
  return sprite_N_word[k] == 0xffff && (sprite_defl_bits[k] & 0x80) && !IsMarkedCarried(k) && !IsTimedDrop(k) &&
         !g_thrown[k] && !IsFollower(k, g_chase[k]) && !GuestInView(k);
}

void HdWorld_BeforeNewSprites(void) {
  if (!PersistOn() || g_last_head < 0 || g_last_head == BYTE(overworld_screen_index))
    return;
  g_n_handoff = 0;
  int ax, ay, as;
  AreaRect(BYTE(overworld_screen_index), &ax, &ay, &as);
  // the enemies of the area first: those that stay take their pieces with them
  // (DropCompanionsOf). In slot order the eyes of a talking tree, in the slots
  // before its mouth, already followed Link as shots do, and each visit to the
  // area left more of them
  bool area_enemy[16];
  for (int k = 0; k < 16; k++)
    area_enemy[k] = IsAreaEnemy(k);
  for (int i = 0; i < 32; i++) {
    int k = i & 15;
    if (!sprite_state[k] || area_enemy[k] != (i < 16))
      continue;
    if (IsLeftPiece(k)) {
      Guest *g = GuestFind(k);
      if (g)
        g->used = false;
      sprite_state[k] = 0;
      continue;
    }
    bool area = area_enemy[k], guest = sprite_N_word[k] == 0xffff && GuestFind(k);
    // in mano a Link (o appena lanciato): passa con lui nell'area nuova
    // (prima un nemico dell'area in mano a Link spariva al cambio d'area)
    bool held = area && g_thrown[k];
    if (!area && !guest && !(sprite_N_word[k] == 0xffff && IsFollower(k, g_chase[k]))) {
      // colpi, resti e altri oggetti senza area (pietre degli Octorok...)
      // continuano il loro volo: alla fine del passaggio il gioco li
      // toglierebbe (Sprite_InitializeSlots)
      sprite_room[k] = BYTE(overworld_area_index);
      KeepAreaGfx(k);
      continue;
    }
    // chi vola (corvi...) ed e' gia' nell'area nuova resta con Link
    int cx = SpriteWorldX(k) + 8, cy = SpriteWorldY(k) + 8;
    bool in_new = InSquare(cx, cy, ax, ay, as);
    bool flies_in = FreeMover(k) && in_new;
    if (!IsFollower(k, g_chase[k]) && !flies_in && !held) {
      // ospite che non segue Link: Link esce dall'area in cui si trova, e lui
      // sparisce e torna a casa (come chi perde Link, HdWorld_CarriedLost);
      // se e' gia' nell'area nuova resta
      if (!area && IsMarkedCarried(k) && !in_new) {
        if (GuestBackHome(k))
          continue;
        // still in view (a stunned soldier...): it stays where it is and goes
        // home once out of view (SendLeftGuestsHome), not before Link's eyes
        if (GuestInView(k)) {
          g_left[k] = true;
          sprite_room[k] = BYTE(overworld_area_index);
          continue;
        }
        GuestSendHome(k);
        continue;
      }
      // resta nella sua area (mondo persistente): li' lo muove la sua copia
      if (area) {
        if (g_chase[k] && g_n_handoff < kMaxHandoff) {
          Handoff *h = &g_handoff[g_n_handoff++];
          h->area = g_last_head, h->blk = sprite_N_word[k], h->chase = g_chase[k];
        }
        DropCompanionsOf(k, g_last_head), sprite_state[k] = 0;
      } else
        sprite_room[k] = BYTE(overworld_area_index);
      continue;
    }
    if (area)
      MakeGuest(k, g_last_head);
    else
      KeepAreaGfx(k);
    g_thrown[k] = 0;
    g_chase[k] = kChaseMax;
    g_carried[k] = true;
    // alla fine del passaggio il gioco toglie i nemici nati in un'altra area
    // (Sprite_InitializeSlots): questo ora e' dell'area nuova
    sprite_room[k] = BYTE(overworld_area_index);
  }
}

// I nemici arrivati dalle aree vicine entrano nel gioco vero
// Enemies first, in slots above kHdSpareSlots (FreeSlotFromTop); shots and
// other objects born while playing (area 0xff) after, in any free slot. The
// budgets of LiveTick (PendingFits) match these, so nothing taken out of
// the copy is lost
static void InsertPending(void) {
  for (int pass = 0; pass < 2; pass++)
  for (int i = 0; i < g_n_pending; i++) {
    if ((g_pending[i].area == 0xff) != (pass == 1))
      continue;
    int k = 15;
    if (pass == 0)
      k = FreeSlotFromTop();
    else
      while (k >= 0 && sprite_state[k])
        k--;
    if (k < 0)
      continue;
    LoadFields(k, g_pending[i].rec.data);
    sprite_N_word[k] = 0xffff;
    if (g_pending[i].area != 0xff)
      MarkCarried(k, g_pending[i].area, g_pending[i].rec.blk);
    else
      carried_area[k] = 0;
    g_chase[k] = kChaseMax, g_chase_type[k] = sprite_type[k];
    g_chase_x[k] = SpriteWorldX(k), g_chase_y[k] = SpriteWorldY(k);
    g_carried[k] = true;
    sprite_room[k] = BYTE(overworld_area_index);
    GuestAdd(k, &g_pending[i].gfx);
  }
  g_n_pending = 0;
}

// Memory of the continuous world (changed tiles, defeated and moved enemies,
// enemies held or on the way home) and the arrows stuck in the room walls go
// with the game in quick saves and in the rewind (zelda_rtl.c HdState_IO);
// the same calls save and load
void HdWorld_MemoryIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_any_state) F(g_states) F(g_hold) F(g_revived) F(g_homing) F(g_n_homing) F(g_mem_world)
  F(g_room_arrows) F(g_room_n_arrows) F(g_room_arrows_room)
#undef F
}

// After HdWorld_MemoryIO has loaded. new_epoch: every area image is drawn
// again (a loaded game); without it (a rewind step) an image stays good for
// the same version of its area, as the versions only go up while playing
void HdWorld_MemoryLoaded(bool new_epoch) {
  if (new_epoch)
    g_state_epoch++, g_render_all_next = true;
  g_arrows_loaded = true;
  g_listed_area = -1;
}

// Every area image drawn again (the language changed: hud_it.c)
void HdWorld_RedrawImages(void) {
  for (int i = 0; i < kMaxImages; i++)
    g_images[i].key = 0;
  g_render_all_next = true;
}

// Dopo il caricamento di un salvataggio (il mondo persistente e' ripartito
// da zero): chi seguiva Link resta sconfitto nella sua area
void HdWorld_AfterLoad(void) {
  HdWorld_ClearFarPieces();
  g_render_all_next = true;
  // the free view starts again from the loaded game (not from the old view)
  g_vis_valid = false, g_vis_glide = false;
  g_prev_area = -1, g_prev_module = main_module_index;
  g_world_dx = g_world_dy = 0;
  // the arrows stuck in the room walls come from the save only with the HD
  // state (HdWorld_MemoryIO), not from old saves
  if (!g_arrows_loaded)
    g_room_n_arrows = 0;
  g_arrows_loaded = false;
  memset(g_guests, 0, sizeof(g_guests));
  memset(g_carried, 0, sizeof(g_carried));
  memset(g_thrown, 0, sizeof(g_thrown));
  memset(g_left, 0, sizeof(g_left));
  g_n_handoff = 0;
  g_n_pending = 0;
  g_area_gfx_valid = false;
  g_last_head = BYTE(overworld_screen_index);
  TrailClear();
  for (int k = 0; k < 16; k++) {
    g_chase[k] = 0, g_chase_type[k] = sprite_state[k] ? sprite_type[k] : 0xff;
    g_chase_x[k] = SpriteWorldX(k), g_chase_y[k] = SpriteWorldY(k);
  }
  if (!PersistOutdoors())
    return;
  for (int k = 0; k < 16; k++) {
    if (!IsMarkedCarried(k))
      continue;
    KeepCarriedKilled(carried_area[k] & 0x7f);
    g_carried[k] = true;
    g_chase[k] = kChaseMax;
  }
}

bool HdWorld_Carried(int k) {
  return g_carried[k] && sprite_state[k] && sprite_type[k] == g_chase_type[k] && PersistOn();
}

// One rule for everything Link holds at an area change of the continuous
// world (Sprite_InitializeSlots): before only bushes, fish and area enemies
// (cuccos) were kept, a bomb picked up from the ground vanished
bool HdWorld_KeepsHeld(int k) {
  return main_module_index == 9 && sprite_state[k] == 10 && PersistOn();
}

// Chi sta chiedendo un posto (Sprite_Main): il posto dello sprite che fa il
// suo passo, kHdSpawnerOverlord durante Overlord_Main, -1 fuori (Link, i suoi
// oggetti in volo, le caselle che tocca)
int g_hd_spawner = -1;

// Vero se il posto serve a un'azione di Link: sollevare, tagliare, un
// oggetto che esce da un cespuglio o da una roccia, i suoi colpi. Anche i
// passi di cio' che Link tiene in mano o ha lanciato (cespugli, vasi, pietre
// 0xEC che si rompono)
static bool SpawnForLink(void) {
  int s = g_hd_spawner;
  if (s < 0)
    return true;
  return s < 16 && (sprite_state[s] == 10 || sprite_type[s] == 0xec || g_thrown[s]);
}

// Ospite (nemico arrivato da un'altra area) da togliere per primo: quello
// dell'area piu' vecchia della scia, poi delle piu' recenti, poi gli altri;
// a parita' il piu' lontano da Link. Mai chi e' in mano a Link (stato 10)
static int PickGuest(int skip, int last) {
  int lx = link_x_coord + 8, ly = link_y_coord + 12;
  int best = -1, best_rank = -2, best_d = -1;
  for (int j = 0; j <= last; j++) {
    if (j == skip || sprite_state[j] != 9 || !IsMarkedCarried(j))
      continue;
    int rank = TrailRank(carried_area[j]);
    int d = Dist2(SpriteWorldX(j) + 8, SpriteWorldY(j) + 8, lx, ly);
    if (rank > best_rank || (rank == best_rank && d > best_d))
      best = j, best_rank = rank, best_d = d;
  }
  return best;
}

// Regola fissa dei 16 posti: chi fa nascere uno sprite e non trova posto
// chiama questa funzione (unica per tutti), che libera il posto 0-last (tranne
// k) e lo restituisce, -1 se non puo'. Ordine:
// 1. solo per le azioni di Link (che hanno la precedenza su tutto, scelta
//    dell'utente): gli ospiti, prima quelli delle aree piu' vecchie della scia
//    (spariscono come chi perde Link e tornano a casa, HdWorld_CarriedLost);
// 2. per tutti: il nemico tranquillo dell'area piu' lontano, oltre una volta e
//    mezza la schermata (le palle di fuoco degli Zora, Sprite_SpawnFireball);
// 3. solo per Link: un nemico tranquillo fuori dalla vista (sullo SNES/GBA non
//    sarebbe ancora caricato: le bombe della roccia incantata, le pietre
//    sollevate), poi anche uno disturbato fuori dalla vista.
// I nemici dell'area tolti tornano a casa quando la casa e' fuori dalla vista
int HdWorld_FreeSlot(int k, int last) {
  if (!PersistOutdoors() || main_module_index != 9)
    return -1;
  bool link = SpawnForLink();
  if (link && !g_hd_neighbor_tick) {
    int j = PickGuest(k, last);
    if (j >= 0) {
      GuestSendHome(j);
      return j;
    }
  }
  int j = PickAreaEnemy(k, last, kPickFar);
  if (j < 0 && link)
    j = PickAreaEnemy(k, last, kPickOffView);
  if (j < 0 && link)
    j = PickAreaEnemy(k, last, kPickOffViewAny);
  if (j >= 0)
    ResetEnemy(j);
  return j;
}

static void HideObj(Ppu *p, int i) {
  p->oam[i * 2] = (p->oam[i * 2] & 0xff) | 0xf000;
  p->objShowF0[i] = 0;
  p->objY[i] = -1000;
}

// Per-sprite effects of the game (ice, under water, drawn as background)
// that do not apply to a separate drawing. The grey and the shaking of a hit
// enemy do: they are put back after it (RenderApart, LiveRender)
static void ClearObjEffects(Ppu *p) {
  memset(p->objIce, 0, sizeof(p->objIce));
  memset(p->objRecolor, 0, sizeof(p->objRecolor));
  memset(p->objGrey, 0, sizeof(p->objGrey));
  memset(p->objShake, 0, sizeof(p->objShake));
  memset(p->objUnderWater, 0, sizeof(p->objUnderWater));
  memset(p->objAsBg, 0, sizeof(p->objAsBg));
}

// Starts a drawing of PPU copy p into pix (width wide, mp's render flags)
// with only the sprites, no window, color math or mosaic
static void SpritesOnlyBegin(Ppu *p, uint32 *pix, int width, const Ppu *mp) {
  p->brightness = 15;  // la luminosita' del gioco si applica dopo (Dim)
  p->forcedBlank = false;
  PpuBeginDrawing(p, (uint8 *)pix, width * 4, mp->renderFlags);
  p->screenEnabled[0] = 0x10, p->screenEnabled[1] = 0;  // solo gli sprite
  p->screenWindowed[0] = p->screenWindowed[1] = 0;
  p->mathEnabled = 0, p->addSubscreen = p->subtractColor = p->halfColor = false;
  p->clipMode = p->preventMathMode = 0;
  p->mosaicEnabled = 0, p->mosaicSize = 1;
}

// Disegna a parte (sopra al fondale, dietro all'HUD: DrawGuests) le voci OAM
// scelte, con la grafica gfx (NULL: quella del gioco); nel gioco spariscono
static void RenderApart(const bool *sel, const GuestGfx *gfx, int width, int height) {
  Ppu *mp = g_zenv.ppu;
  if (!g_guest_ppu && !(g_guest_ppu = malloc(sizeof(Ppu))))
    return;
  if (!g_guest_pix || g_guest_w != width || g_guest_h != height) {
    free(g_guest_pix), free(g_guest_tmp);
    g_guest_pix = malloc((size_t)width * height * 4);
    g_guest_tmp = malloc((size_t)width * height * 4);
    g_guest_w = width, g_guest_h = height;
    if (!g_guest_pix || !g_guest_tmp) {
      free(g_guest_pix), free(g_guest_tmp);
      g_guest_pix = g_guest_tmp = NULL;
      return;
    }
  }
  if (!g_guest_drawn) {
    memset(g_guest_pix, 0, (size_t)width * height * 4);
    g_guest_y0 = height, g_guest_y1 = 0;
  }
  // nella copia solo i pezzi scelti; nel gioco spariscono
  Ppu *p = g_guest_ppu;
  memcpy(p, mp, sizeof(Ppu));
  for (int i = 0; i < 128; i++)
    if (sel[i]) {
      g_hidden_oam[i] = mp->oam[i * 2], g_hidden_y[i] = mp->objY[i], g_hidden_f0[i] = mp->objShowF0[i];
      g_hidden[i] = true;
      HideObj(mp, i);
    }
    else
      HideObj(p, i);
  p->objPrioOut = true;  // for BgHighAt in DrawGuests
  if (gfx) {
    LoadGfx(p, gfx);
    ClearObjEffects(p);
    // a hit enemy out of its area is grey and shakes as the others
    memcpy(p->objGrey, mp->objGrey, sizeof(p->objGrey));
    memcpy(p->objShake, mp->objShake, sizeof(p->objShake));
  }
  uint16 grey_saved[4];
  HdFx_GreyColors(p, grey_saved);  // (p is a copy: nothing to put back)
  SpritesOnlyBegin(p, g_guest_tmp, width, mp);
  // l'ombra morbida dei suoi pezzi va nella stessa mappa delle ombre del
  // gioco (objShadowOut e objCastShadow copiati da HdFx_ShadowsBeforeRender,
  // che ha gia' nascosto la sua ombra del gioco)
  // only the rows with its sprites (the others of g_guest_tmp stay old)
  int y0, y1;
  PpuObjRows(p, height, &y0, &y1);
  for (int i = y0 + 1; i <= y1; i++)
    ppu_runLine(p, i);
  int n = 0;
  for (int i = y0 * width; i < y1 * width; i++) {
    uint32 c = g_guest_tmp[i], l = c >> 24 & 15;
    if (IsSpriteLayer(l) && !g_guest_pix[i])
      g_guest_pix[i] = c, n++;
  }
  if (n)
    g_guest_y0 = IntMin(g_guest_y0, y0), g_guest_y1 = IntMax(g_guest_y1, y1);
  if (!n) {
    // niente disegnato (fuori dallo schermo o altro): lo disegna il gioco,
    // anche con la grafica sbagliata, piuttosto che sparire
    for (int i = 0; i < 128; i++)
      if (sel[i])
        UnhideObj(mp, i);
    return;
  }
  g_guest_drawn = true;
}

void HdWorld_BeforeRender(int width, int height) {
  g_guest_drawn = false;
  // every still world of HdWorld_Active (menus, soft iris, death, Ocarina
  // arrival) but the ending: before only play and menus, so in the iris and
  // while Link died a guest was drawn by the PPU with the area's sprite
  // graphics (the wrong look)
  if (!HdWorld_Active() || InEndingOverWorld())
    return;
  Ppu *mp = g_zenv.ppu;
  bool sel[128];
  if (PersistOn()) {
    GuestsCheck();
    for (int gi = 0; gi < kMaxGuests; gi++) {
      Guest *g = &g_guests[gi];
      if (!g->used || SameGfx(&g->gfx, mp))
        continue;
      bool any = false;
      for (int i = 0; i < 128; i++)
        any |= sel[i] = g_sprite_oam_owner[i] == g->k;
      if (any)
        RenderApart(sel, &g->gfx, width, height);
    }
  }
  // Oltre il bordo dell'area il fondale viene dalle immagini delle aree
  // (HdWorld_Composite), ma la PPU ha li' caselle che non c'entrano: uno
  // sprite poteva finire dietro a quelle con la priorita' alta e sparire (il
  // soldato che segue Link, respinto da una freccia oltre il bordo). I pezzi
  // che sporgono oltre il bordo si disegnano a parte, sopra alle immagini.
  // Anche col mondo fermo sotto menu, mappa e dialoghi (InMenuOverWorld):
  // Link sul bordo perdeva lo scudo aprendo il menu. Li' solo i pezzi di Link
  // e dei nemici: quelli del menu vanno sopra all'HUD, non dietro
  bool menu = main_module_index != 9;
  if (InMosaicTransition() || !mp->objXValid || !mp->objYValid ||
      (g_world_dx == 0 && g_world_dy == 0 && mp->extraLeftRight == 0))
    return;
  int ext = (width - 256) / 2;
  int cam_x, cam_y;
  FrameCam(width, &cam_x, &cam_y);  // come HdWorld_Composite
  int ax, ay, as, in_x0, in_x1;
  AreaRect(overworld_screen_index, &ax, &ay, &as);
  LoadedColumns(ext, &in_x0, &in_x1);  // (this is the game's frame, also with the zoom)
  int in_y1 = ay + as - kHiddenRows;
  bool any = false;
  for (int i = 0; i < 128; i++) {
    sel[i] = false;
    if (g_hidden[i] || (menu && !g_link_oam_mask[i] && g_sprite_oam_owner[i] == 0xff))
      continue;
    int yy = mp->oam[i * 2] >> 8;
    if (yy == 0xf0 && !mp->objShowF0[i])
      continue;
    int size = (mp->oam[0x100 + (i >> 3)] >> ((i & 7) * 2) & 2) ? 16 : 8;
    int sx = mp->objX[i] - mp->objBiasX + ext, sy = mp->objY[i] - mp->objBiasY - 1;
    if (sx + size <= 0 || sx >= width || sy + size <= 0 || sy >= height)
      continue;
    int wx = cam_x + sx, wy = cam_y + sy;
    any |= sel[i] = wx < in_x0 || wx + size > in_x1 || wy < ay || wy + size > in_y1;
  }
  if (!any)
    return;
  // con un pezzo si disegnano a parte tutti quelli dello stesso personaggio:
  // divisi tra il gioco e il disegno a parte perdevano l'ordine (Link sul
  // confine aveva lo scudo sopra la testa)
  bool link = false, owner[256] = { 0 };
  for (int i = 0; i < 128; i++)
    if (sel[i]) {
      if (g_link_oam_mask[i])
        link = true;
      else if (g_sprite_oam_owner[i] != 0xff)
        owner[g_sprite_oam_owner[i]] = true;
    }
  // and with Link what is on him (the arrow on the drawn bow, the sparkles of
  // a charge): left to the game, the arrow behind him showed over his body
  extern uint8 g_ancilla_oam_owner[128];  // ancilla.c
  extern uint16 g_ancilla_oam_frame[128];
  int lx = 0, ly = 0;
  bool link_seen = false, on_link[kAncilla_Slots] = { 0 };
  for (int i = 0; i < 128 && !link_seen; i++)
    if (g_link_oam_mask[i] && (mp->oam[i * 2] >> 8 != 0xf0 || mp->objShowF0[i]))
      lx = mp->objX[i], ly = mp->objY[i], link_seen = true;
#define ON_ANCILLA(i) (!menu && !g_hidden[i] && !g_link_oam_mask[i] && g_sprite_oam_owner[i] == 0xff && \
                       g_ancilla_oam_frame[i] == (frame_counter | 0x100) && g_ancilla_oam_owner[i] < kAncilla_Slots)
  for (int i = 0; i < 128 && link_seen; i++)
    if (ON_ANCILLA(i) && (mp->oam[i * 2] >> 8 != 0xf0 || mp->objShowF0[i]) &&
        abs(mp->objX[i] - lx) < 32 && abs(mp->objY[i] - ly) < 32) {
      on_link[g_ancilla_oam_owner[i]] = true;
      link |= sel[i];
    }
  for (int i = 0; i < 128 && link; i++)
    if (ON_ANCILLA(i) && on_link[g_ancilla_oam_owner[i]])
      sel[i] = true;
#undef ON_ANCILLA
  for (int i = 0; i < 128; i++)
    if (!sel[i] && !g_hidden[i] && (g_link_oam_mask[i] ? link : g_sprite_oam_owner[i] != 0xff && owner[g_sprite_oam_owner[i]]))
      sel[i] = true;
  RenderApart(sel, NULL, width, height);
}

static void GuestRestoreOam(void) {
  for (int i = 0; i < 128; i++)
    if (g_hidden[i])
      UnhideObj(g_zenv.ppu, i);
}

// A sprite pixel of a copy (Ppu.objPrioOut) with priority 0-2 goes behind
// the high-priority BG2 tiles (z-buffer level 11, see ppu.c)
static inline bool SpriteBehindBg(uint32 c, int x, int y) {
  return (c >> 28) < 11 && BgHighAt(x, y);
}

// Pastes the sprite pixels (IsSpriteLayer) of rows y0..y1-1 of src, drawn by
// a copy of the PPU, over the frame: behind the HUD, the real sprites and the
// high-priority BG2 tiles
// shadow (or NULL): pixels of pix that cast a soft shadow, marked in the
// game's map (HdFx_ShadowSource) where they are pasted
// pix is as large as the game's frame: with the zoom it goes inside the
// picture (width wide), at the frame's place
static void PasteSprites(uint8 *pixels, int pitch, int width, const uint32 *pix, int y0, int y1,
                         const OverlayCtx *ov, const uint8 *shadow) {
  uint8 *shadow_out = shadow ? HdFx_ShadowSource() : NULL;
  int fx, fy, fw, fh;
  HdZoom_Frame(&fx, &fy, &fw, &fh);
  if (!HdZoom_Big())
    fw = width;
  for (int y = fy + y0; y < fy + y1; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    const uint32 *src = pix + (y - fy) * fw - fx;
    const uint8 *shadow_row = shadow ? shadow + (y - fy) * fw - fx : NULL;
    for (int x = fx; x < fx + fw; x++) {
      uint32 c = src[x], l = c >> 24 & 15, dl = row[x] >> 24;
      if (!IsSpriteLayer(l))
        continue;
      // Under the HUD or a real sprite it is not drawn but still casts its
      // soft shadow, as a covered sprite of the game (objShadowLine in
      // ppu.c): the shadow of an enemy of the area next door was cut where
      // it passed behind Link or under the HUD
      bool covered = dl == 2 || IsSpriteLayer(dl);
      if (!covered && SpriteBehindBg(c, x, y))
        continue;
      if (shadow_out && !shadow_out[y * width + x])
        shadow_out[y * width + x] = shadow_row[x];  // who casts (HdFx_ShadowMarks)
      if (!covered)
        row[x] = OverlayBlend(ov, DimSprite(c & 0x0fffffff), x, y);
    }
  }
}

// I nemici disegnati a parte, sopra al fondale e dietro all'HUD
static void DrawGuests(uint8 *pixels, int pitch, int width, int height, const OverlayCtx *ov) {
  if (!g_guest_drawn || (!HdZoom_Big() && (g_guest_w != width || g_guest_h != height)))
    return;
  // (g_guest_pix holds only sprite pixels, layer 4 or 6, or 0: RenderApart)
  PasteSprites(pixels, pitch, width, g_guest_pix, g_guest_y0, g_guest_y1, ov, NULL);
}

// ---------------------------------------------------------------------------
// Aree vicine dal vivo
//
// Ogni area vicina che tocca la vista ha una copia tutta sua dello stato del
// gioco (RAM e PPU), preparata come quando Link ci arriva: grafica e colori
// dei suoi nemici, mappa delle caselle, nemici letti dalla sua tabella con
// quelli sconfitti o spostati del mondo persistente. A ogni frame di gioco,
// in quella copia, i nemici fanno un passo (Sprite_Main) con la telecamera
// messa sulla vista: si attivano e spariscono come quelli dell'area corrente
// e vedono Link, che li' pero' non puo' essere ferito ne' colpire. Non
// escono dalla loro area (un muro invisibile sul bordo), tranne chi insegue
// Link e entra nella sua area: passa al gioco vero. Il loro stato va nel
// mondo persistente: quando Link entra nell'area il gioco li ritrova dove
// erano. La PPU della copia disegna solo i suoi sprite, che si mettono sul
// fotogramma oltre il bordo.

// Active areas (AreaKept): every area touching Link's one, diagonals included
// (8 around a normal area, up to 12 around a big one), plus the last
// kTrailLen areas crossed. Each has its own copy that takes a step every
// frame. From a big area a neighbor is built only when the view nears its
// border (kBigReach) and dropped when it moves away (kBigKeep); the trail
// always stays. Only the copies touching the view (near, kLiveMargin) are
// drawn. At most one copy is built per frame, the near ones first.
enum { kMaxLive = 64, kLiveMargin = 96 };

typedef struct LiveArea {
  bool used;
  int head;            // area (con il bit del mondo)
  uint32 key;          // AreaKey quando e' stata preparata
  bool near;           // tocca la vista (con il margine): si disegna
  bool fresh;          // ha fatto un passo: gli sprite vanno ridisegnati
  bool drawn;          // pix contiene gli sprite dell'ultimo passo
  int pix_y0, pix_y1;  // rows of pix with sprites (LiveRender), the others are old
  uint8 *ram;          // copia di g_ram
  Ppu *ppu;            // copia della PPU
  uint32 *pix;         // sprite disegnati dalla sua PPU
  int pix_w, pix_h;
  uint8 chase[16], chase_type[16];  // inseguimento di Link (vedi ChaseStep)
  // soft shadows of its sprites, as in the real game (HdFx_ShadowMarks):
  // entries that cast one and game shadows to hide, from its last step, and
  // the pixels that cast one in pix (shadow_on: shadow is filled)
  uint8 cast[128];
  bool hide_shadow[128], marks_on, shadow_on;
  uint8 *shadow;
  uint8 as_bg[128];  // enemies disguised as the scenery (HdFx_DisguisedMarks)
  uint8 grey[128], shake[128];  // hit enemies (HdFx_GreyMarks)
  // zoomed out its sprites are in this list instead (hd_zoom.c)
  bool pieces_on;
  ZoomPieces pieces;
} LiveArea;

// Posizione e stato di Link (quello vero) da dare alle copie
typedef struct LiveLink {
  uint16 x, y, z;
  uint8 lower, facing, frame, freeze;
  uint8 cur;  // area di Link
  int medallion;  // medaglione che colpisce in questo frame (-1 nessuno)
} LiveLink;

static LiveArea g_live[kMaxLive];
static Ppu *g_saved_ppu;
bool g_hd_neighbor_tick;

static void LiveDropAll(void) {
  for (int i = 0; i < kMaxLive; i++)
    g_live[i].used = false;
}

static void LiveDropArea(int a) {
  for (int i = 0; i < kMaxLive; i++)
    if ((g_live[i].head & 0x7f) == a)
      g_live[i].used = false;
}

// The copy takes in enemy k of the real game (sprite_N_word already the one of
// its area), in a free slot. It starts without a chase (ChaseStep finds it
// again): coming into the real game had made it a chaser
static bool LiveTakeIn(LiveArea *la, int k) {
#define IN_COPY(p) (la->ram + ((uint8 *)(p) - g_ram))
  int j = -1;
  for (int i = 0; i < 16; i++) {
    if (!*IN_COPY(&sprite_state[i]))
      j = i;
    else if (!memcmp(IN_COPY(&sprite_N_word[i]), &sprite_N_word[k], 2))
      return false;
  }
  if (j < 0)
    return false;
  for (int f = 0; f < countof(kSpriteFields); f++) {
    const SpriteField *sf = &kSpriteFields[f];
    memcpy(la->ram + sf->addr + j * sf->size, g_ram + sf->addr + k * sf->size, sf->size);
  }
  memcpy(IN_COPY(&sprite_N_word[j]), &sprite_N_word[k], 2);
  *IN_COPY(&sprite_room[j]) = (uint8)la->head;
  uint16 blk = sprite_N_word[k];
  *IN_COPY(&overworld_sprite_was_loaded[blk >> 3]) |= 0x80 >> (blk & 7);
  la->chase[j] = 0, la->chase_type[j] = sprite_type[k];
  return true;
#undef IN_COPY
}

static bool LivePresent(int head) {
  for (int i = 0; i < kMaxLive; i++)
    if (g_live[i].used && g_live[i].head == head)
      return true;
  return false;
}

// ---------------------------------------------------------------------------
// Effetti su tutto cio' che e' inquadrato (scelta dell'utente, 02/11/2026).
// Nel gioco normale gli effetti su tutto lo schermo (medaglioni) valgono per
// gli sprite caricati: il gioco toglie quelli a piu' di 64 pixel dallo
// schermo (Sprite_PrepOamCoordOrDoubleRet). Col mondo continuo i nemici di
// tutta l'area di Link restano caricati e quelli delle aree vicine stanno
// nelle loro copie: qui conta la vista, con lo stesso margine, in tutte le
// aree inquadrate. Gli effetti sulle caselle (Bombos incendia, Etere congela:
// HdBurn_IgniteScreen/FreezeScreen) usano gia' la vista, aree vicine comprese.
// - chi modifica i nemici lo fa nel gioco vero e, durante il passo di ogni
//   copia inquadrata, dentro la copia (CopyEffects);
// - chi li guarda soltanto usa HdWorld_ShownSprites.
enum { kScreenEffectMargin = 64 };
static bool LiveVisibleNow(void);

bool HdWorld_SpriteOnScreen(int k) {
  if (!PersistOutdoors() || !g_view_valid)
    return true;
  return InView(SpriteWorldX(k), SpriteWorldY(k), kScreenEffectMargin);
}

static int g_screen_medallion = -1;  // ancilla del medaglione che colpisce in questo frame

void HdWorld_ScreenMedallion(uint8 type) {
  if (!g_hd_neighbor_tick && PersistOutdoors())
    g_screen_medallion = type;
}

// Durante il passo della copia (RAM della copia caricata): gli effetti del
// gioco vero arrivano anche ai suoi nemici
static void CopyEffects(LiveArea *la, int medallion) {
  if (la->near && medallion >= 0)
    Medallion_DamageShownSprites((uint8)medallion);
  HdBurn_HurtSpritesInArea((uint8)la->head);  // le fiamme delle sue caselle
}

// An absorbable (hearts, rupees, fairies... 0xd8-0xea) hidden under a rock,
// a bush or anything else: outdoors sprite_E is set until it comes out, and
// SpriteDraw_AbsorbableTransient does not draw it. Not shown, so no light,
// glow or sparkle gives it away (the fairy under the bush near Link shone)
static bool HiddenAbsorbable(uint8 type, uint8 e) {
  return type >= 0xd8 && type < 0xd8 + 19 && e != 0;
}

int HdWorld_ShownSprites(HdShownSprite *out, int max) {
  int n = 0;
  for (int k = 0; k < 16 && n < max; k++)
    if (sprite_state[k] && !(!player_is_indoors && HiddenAbsorbable(sprite_type[k], sprite_E[k])))
      out[n++] = (HdShownSprite){ SpriteWorldX(k), SpriteWorldY(k), (int8)sprite_z[k], k,
                                  sprite_type[k], sprite_state[k], sprite_head_dir[k] };
  if (!PersistOutdoors() || !g_view_valid || !LiveVisibleNow())
    return n;
  // stesse tabelle del gioco, lette nella RAM delle copie disegnate
  size_t o_st = sprite_state - g_ram, o_ty = sprite_type - g_ram, o_hd = sprite_head_dir - g_ram;
  size_t o_xl = sprite_x_lo - g_ram, o_xh = sprite_x_hi - g_ram, o_yl = sprite_y_lo - g_ram;
  size_t o_yh = sprite_y_hi - g_ram, o_z = sprite_z - g_ram, o_e = sprite_E - g_ram;
  for (int i = 0; i < kMaxLive; i++) {
    LiveArea *la = &g_live[i];
    if (!la->used || !la->near || !la->drawn)
      continue;
    const uint8 *r = la->ram;
    for (int k = 0; k < 16 && n < max; k++) {
      if (!r[o_st + k] || HiddenAbsorbable(r[o_ty + k], r[o_e + k]))
        continue;
      int x = r[o_xh + k] << 8 | r[o_xl + k], y = r[o_yh + k] << 8 | r[o_yl + k];
      if (InView(x, y, 32))
        out[n++] = (HdShownSprite){ x, y, (int8)r[o_z + k], -1, r[o_ty + k], r[o_st + k], r[o_hd + k] };
    }
  }
  return n;
}

// Margini dall'area grande (HdWorld_TickNeighbors): l'area vicina si prepara
// quando la vista arriva a kBigReach pixel dal suo bordo (una copia nuova per
// frame: c'e' tempo prima che la telecamera la inquadri) e si lascia oltre
// kBigKeep (piu' largo, per non prepararla e lasciarla di continuo)
enum { kBigReach = 192, kBigKeep = 320 };

// Vero se il quadrato di mappa (sx, sy) tocca la vista (vx, vy) allargata di m
static bool SquareInView(int sx, int sy, int vx, int vy, int ext, int m) {
  int x0 = vx - ext - m, x1 = vx + 256 + ext + m, y0 = vy - m, y1 = vy + 240 + m;
  return sx * 512 + 512 > x0 && sx * 512 <= x1 && sy * 512 + 512 > y0 && sy * 512 <= y1;
}

// The same with the zoom: the square touches the picture, margin m included
static bool SquareShown(int sx, int sy, int vx, int vy, int ext, int m) {
  int x, y, w, h;
  if (SquareInView(sx, sy, vx, vy, ext, m))
    return true;
  return HdZoom_PictureWorld(&x, &y, &w, &h) && sx * 512 + 512 > x - m && sx * 512 < x + w + m &&
         sy * 512 + 512 > y - m && sy * 512 < y + h + m;
}

// Un nemico che seguiva Link e lo ha perso di vista (il gioco lo toglie)
// torna alla sua area: li' non conta piu' come sconfitto e ricompare al
// punto di partenza, invece di sparire per sempre: when its home is out of
// view (ReturnHomeWhenAway, g_hold), not before Link's eyes
void HdWorld_CarriedLost(int k) {
  if (!PersistOn() || g_hd_neighbor_tick || !IsMarkedCarried(k))
    return;
  int a = carried_area[k] & 0x7f;
  uint16 blk = carried_blk[k];
  carried_area[k] = 0;
  g_carried[k] = false;
  if (IsHoming(a, blk))
    return;
  if (g_n_homing < kMaxHoming)
    g_homing[g_n_homing].area = a, g_homing[g_n_homing].blk = blk, g_n_homing++;
  else
    ReturnHome(a, blk);
}

// Ritorni a casa in attesa: si fanno al frame dopo, anche con Link nell'area
// della loro casa: ricompaiono solo quando la casa non e' nella vista
// (g_hold, HdWorld_HoldReload). Before, they waited for Link to leave that
// area, and while he stayed there the soldiers that had followed him out
// were missing from it
static void ReturnHomeWhenAway(void) {
  for (int i = 0; i < g_n_homing; i++)
    ReturnHome(g_homing[i].area, g_homing[i].blk);
  g_n_homing = 0;
}

static void ReturnHome(int a, uint16 blk) {
  AreaState *st = &g_states[a];
  ForgetKilled(st, blk);
  uint8 bit = 0x80 >> (blk & 7);
  // ricompare solo quando la telecamera non inquadra la casa (HdWorld_HoldReload):
  // con Link appena oltre il bordo sembrerebbe teletrasportato
  g_hold[a][blk >> 3] |= bit;
  size_t off = (uint8 *)&overworld_sprite_was_loaded[blk >> 3] - g_ram;
  if (a == (BYTE(overworld_screen_index) & 0x7f))
    g_ram[off] &= ~bit;
  for (int i = 0; i < kMaxLive; i++)
    if (g_live[i].used && (g_live[i].head & 0x7f) == a)
      g_live[i].ram[off] &= ~bit;
}

int HdWorld_AreaAt(int px, int py) {
  return WorldMapOn() ? HeadAt(px, py) : -1;
}

// Vero se nell'area i sassi cadono dall'alto (Overlord_SpawnBoulder)
static bool AreaHasBoulders(int head) {
  for (const uint8 *src = GetOverworldSpritePtr(head); src[0] != 0xff; src += 3)
    if (src[2] == 0xf4)
      return true;
  return false;
}

// Solo nelle copie delle aree vicine: un sasso dell'area di Link che scende
// nell'area sotto (visibile col mondo continuo) cade finche' esce dalla vista
bool HdWorld_BoulderGone(int k) {
  if (!g_hd_neighbor_tick)
    return false;
  int x = SpriteWorldX(k), y = SpriteWorldY(k);
  int head = HdWorld_AreaAt(x + 8, y + 8);
  // only once out of view (the 32x32 rock and its height): it vanished in
  // mid-screen as soon as it entered an area without rocks
  return head >= 0 && !AreaHasBoulders(head) &&
         !HdWorld_BoxInView(x - 8, y - 8 - sprite_z[k], 32, 32 + sprite_z[k], 8);
}

// Chimney smoke (the smiths' hut): on the SNES the puff rises until the game
// camera, stopped at the area edge, no longer shows it. With the view past the
// edge the column climbed through the next area: the puff now vanishes when
// its centre passes into another area during its step from (ox, oy). Not
// "outside Link's area": after an area change the puffs still in the air
// would all vanish at once
bool HdWorld_SmokeGone(int k, int ox, int oy) {
  int head = HdWorld_AreaHeadAt(SpriteWorldX(k) + 8, SpriteWorldY(k) + 8);
  return head >= 0 && head != HdWorld_AreaHeadAt(ox + 8, oy + 8);
}

// Una casella di un'area vicina cambia (fuoco che passa il bordo, hd_burn.c):
// la ricorda il mondo persistente (l'area la ritrova entrando), e si
// aggiornano subito la mappa del mondo e la copia dal vivo dell'area;
// l'immagine dell'area si ridisegna da sola (StateVersion)
bool HdWorld_SetWorldTile(int px, int py, uint16 value) {
  // (HdWorld_WorldTile is -1 unless WorldMapOn, which implies PersistOn)
  if (HdWorld_WorldTile(px, py) < 0)
    return false;
  int head = HeadAt(px, py), ax, ay, as;
  AreaRect(head, &ax, &ay, &as);
  int idx = ((py - ay) >> 4) * 64 + ((px - ax) >> 4);
  bool ready = MapReady(head);
  if (!RememberExtraIn(&g_states[head & 0x7f], idx * 2, value))
    return false;
  if (ready) {
    AreaMap *m = &g_maps[head & 0x7f];
    m->tiles[idx] = value;
    m->version = StateVersion(head);
  }
  size_t off = (uint8 *)&dung_bg2[idx] - g_ram;
  for (int i = 0; i < kMaxLive; i++)
    if (g_live[i].used && g_live[i].head == head)
      memcpy(g_live[i].ram + off, &value, 2);
  return true;
}

// Gli sprite delle copie si vedono solo mentre si gioca all'aperto o con un
// menu aperto sopra il mondo (fermi), and in the scenes of InStillWorld
static bool LiveVisibleNow(void) {
  return HdFx_LiveOverworld() || InMenuOverWorld() || InStillWorld();
}

static bool SaveMain(void) {
  if (!g_saved_ppu && !(g_saved_ppu = malloc(sizeof(Ppu))))
    return false;
  memcpy(g_saved_ram, g_ram, sizeof(g_saved_ram));
  memcpy(g_saved_ppu, g_zenv.ppu, sizeof(Ppu));
  return true;
}

static void RestoreMain(void) {
  memcpy(g_ram, g_saved_ram, sizeof(g_saved_ram));
  memcpy(g_zenv.ppu, g_saved_ppu, sizeof(Ppu));
}

// Telecamera della copia sulla vista. Una riga piu' su, e la PPU della copia
// sposta gli sprite di una riga in giu' (objBiasY = 1): con lo spostamento la
// PPU legge le posizioni verticali senza "fare il giro" in fondo allo schermo
static void SetLiveCamera(int vx, int vy) {
  BG2HOFS_copy2 = BG2HOFS_copy = vx;
  BG2VOFS_copy2 = BG2VOFS_copy = vy - 1;
}

// Prepara la copia di un'area partendo dallo stato del gioco (chi chiama
// salva e ripristina lo stato vero)
static bool LiveBuild(LiveArea *la, int head, int vx, int vy) {
  if (!la->ram && !(la->ram = malloc(sizeof(g_saved_ram))))
    return false;
  if (!la->ppu && !(la->ppu = malloc(sizeof(Ppu))))
    return false;
  // come all'uscita da una casa (RenderArea), con in piu' i nemici
  overworld_area_index = head;
  LoadAreaLikeExit(head);
  num_memorized_tiles = 0;
  SetLiveCamera(vx, vy);
  Sprite_DisableAll();  // nemici, oggetti in volo e scintille dell'area corrente
  for (int k = 0; k < 16; k++)
    sprite_state[k] = 0;
  // the sprites are prepared seeing Link's real companion (the purple chest
  // that follows Link is not put back at its place in the copy)
  Sprite_OverworldReloadAll_justLoad();
  follower_indicator = 0;  // il compagno di Link resta con Link
  memcpy(g_zenv.ppu->cgram, main_palette_buffer, 0x200);
  la->used = true;
  la->head = head;
  la->key = AreaKey(head);
  la->fresh = la->drawn = la->near = false;
  memset(la->chase, 0, sizeof(la->chase));
  memset(la->chase_type, 0xff, sizeof(la->chase_type));
  la->marks_on = la->shadow_on = la->pieces_on = false;
  // enemies that were chasing Link as he left this area go on chasing here
  for (int k = 0; k < 16; k++) {
    if (!sprite_state[k])
      continue;
    for (int i = 0; i < g_n_handoff; i++)
      if (g_handoff[i].area == head && g_handoff[i].blk == sprite_N_word[k]) {
        la->chase[k] = g_handoff[i].chase, la->chase_type[k] = sprite_type[k];
        g_handoff[i] = g_handoff[--g_n_handoff];
        break;
      }
  }
  // its own random numbers and its own falling-rock timer: copied from the
  // game they stayed in step with it (the frame counter is shared), and the
  // rocks of two areas fell at the same moment and bounced the same way, two
  // twin rocks moving side by side
  byte_7E0FA1 ^= (uint8)(0x5b + head * 29);
  byte_7E0FFE += (uint8)(21 + head * 13);
  memcpy(la->ram, g_ram, sizeof(g_saved_ram));
  memcpy(la->ppu, g_zenv.ppu, sizeof(Ppu));
  return true;
}

// Regola unica per le armi di Link contro i nemici delle aree vicine: nelle
// copie Link non colpisce, quindi un nemico toccato da un'arma di Link in
// volo (boomerang, frecce, rampino, bacchette, bombe...) o vicino a Link
// (spada, attacco rotante) passa nel gioco vero come ospite, dove viene
// colpito; torna a casa quando Link lascia l'area in cui si trova (come chi
// insegue Link, HdWorld_BeforeNewSprites). Riquadri nel mondo, presi dal
// gioco vero prima dei passi delle copie (CollectLinkHits)
typedef struct LinkHit { int x0, y0, x1, y1; } LinkHit;
enum { kMaxLinkHits = kAncilla_LinkSlots + 1, kLinkReach = 24, kWeaponReach = 12, kBombReach = 32 };
static LinkHit g_link_hits[kMaxLinkHits];
static int g_n_link_hits;

static void CollectLinkHits(void) {
  g_n_link_hits = 0;
  if (link_player_handler_state == kPlayerState_Mirror || link_is_bunny_mirror)
    return;
  int lx = link_x_coord, ly = link_y_coord;
  g_link_hits[g_n_link_hits++] = (LinkHit){ lx - kLinkReach, ly - kLinkReach, lx + 16 + kLinkReach, ly + 24 + kLinkReach };
  // weapons out of view hit nobody in the copies: in the original they only
  // ever met enemies on screen (a boomerang held in mid-air far away pulled
  // every passing enemy of that area into the real game)
  int vx, vy, vw, vh;
  HdWorld_ScreenRect(&vx, &vy, &vw, &vh);
  for (int i = 0; i < kAncilla_LinkSlots && g_n_link_hits < kMaxLinkHits; i++) {
    uint8 rules = Ancilla_WorldRules(ancilla_type[i]);  // elenco unico, ancilla.c
    if (!(rules & kAncWorld_Hits))
      continue;
    int x = Ancilla_GetX(i), y = Ancilla_GetY(i);
    // (arrows and Somaria's blasts fly on also out of it: Ancilla_FliesOn)
    if (ancilla_type[i] != 9 && ancilla_type[i] != 1 && (x + 16 <= vx || x >= vx + vw || y + 16 <= vy || y >= vy + vh))
      continue;
    int r = (rules & kAncWorld_Wide) ? kBombReach : kWeaponReach;
    g_link_hits[g_n_link_hits++] = (LinkHit){ x - r, y - r, x + 16 + r, y + 16 + r };
  }
}

static bool TouchesLinkHit(int k) {
  int x = SpriteWorldX(k), y = SpriteWorldY(k);
  for (int i = 0; i < g_n_link_hits; i++) {
    const LinkHit *h = &g_link_hits[i];
    if (x + 16 > h->x0 && x < h->x1 && y + 16 > h->y0 && y < h->y1)
      return true;
  }
  return false;
}

// An enemy a weapon brought into the real game (CollectLinkHits) and that no
// weapon touches any more, missed or alive after the hit, goes on in the copy
// of its area from where it stands. Before, it kept its slot until Link
// changed area, and once 4 were left (kHdSpareSlots) the arrows flying far
// went through the enemies around. The zoom has no part in it
static void ReturnStruckGuests(int cur) {
  bool collected = false;
  for (int k = 0; k < 16; k++) {
    if (sprite_state[k] != 9 || !IsMarkedCarried(k) || (carried_area[k] & 0x7f) == (cur & 0x7f) ||
        g_thrown[k] || g_flyer_left[k] || sprite_hit_timer[k] || sprite_give_damage[k] || sprite_F[k] ||
        HdWorld_SpriteParked(k))
      continue;
    bool arrow = false;  // stuck in it (Ancilla0A_ArrowInTheWall)
    for (int i = 0; i < kAncilla_Slots; i++)
      arrow |= ancilla_type[i] == 10 && ancilla_S[i] == k;
    if (arrow)
      continue;
    if (!collected)
      CollectLinkHits(), collected = true;
    if (TouchesLinkHit(k))
      continue;
    for (int i = 0; i < kMaxLive; i++)
      if (g_live[i].used && (g_live[i].head & 0x7f) == (carried_area[k] & 0x7f)) {
        GuestBackHomeIn(k, &g_live[i]);
        break;
      }
  }
}

// Room in the real game for one more: all free slots for shots, the free
// slots above kHdSpareSlots for enemies (the rule of the 16 slots). Before,
// enemies counted the spare slots too, were taken out of the copy and then
// found no slot in InsertPending: they vanished
static int g_pending_enemies;
static bool PendingFits(bool enemy) {
  if (g_n_pending >= kMaxPending || g_n_pending >= g_pending_room)
    return false;
  return !enemy || g_pending_enemies < g_pending_room - kHdSpareSlots;
}

// Sprite k of the copy moves to the real game (InsertPending) and leaves the
// copy; area = its home area, 0xff for shots and other objects without one
static void PendingAdd(int k, uint8 area) {
  g_pending_enemies += area != 0xff;
  Pending *pe = &g_pending[g_n_pending++];
  SaveFields(k, pe->rec.data);
  SaveGfx(&pe->gfx, g_zenv.ppu);
  pe->rec.blk = sprite_N_word[k];
  pe->area = area;
  sprite_state[k] = 0;
}

// Un passo dei nemici nella copia
static void LiveTick(LiveArea *la, int vx, int vy, const LiveLink *m) {
  memcpy(g_ram, la->ram, sizeof(g_saved_ram));
  memcpy(g_zenv.ppu, la->ppu, sizeof(Ppu));
  main_module_index = 9, submodule_index = 0;
  flag_unk1 = m->freeze;
  frame_counter = m->frame;
  link_x_coord = m->x, link_y_coord = m->y, link_z_coord = m->z;
  link_is_on_lower_level = m->lower;
  link_direction_facing = m->facing;
  // qui Link non puo' essere ferito ne' colpire, e non parla
  link_disable_sprite_damage = 1;
  player_oam_y_offset = 0x80;
  filtered_joypad_L = filtered_joypad_H = joypad1L_last = joypad1H_last = 0;
  SetLiveCamera(vx, vy);
  Sprite_ActivateAllProxima();
  // new sprites are prepared seeing Link's real companion (as in LiveBuild);
  // the copy's own steps run without it (Sprite_Main moves the companion)
  follower_indicator = g_saved_ram[(uint8 *)&follower_indicator - g_ram];
  Sprite_OverworldLoadAllEnemies();
  follower_indicator = 0;
  MakeRoomNearLink();
  uint8 was[16];
  uint16 px[16], py[16];
  for (int k = 0; k < 16; k++)
    was[k] = sprite_state[k], px[k] = SpriteWorldX(k), py[k] = SpriteWorldY(k);
  for (int i = 0; i < 128; i++)
    oam_buf[i].y = 0xf0;
  // the copy's enemies mark their own OAM entries (for its soft shadows);
  // the real game's marks are kept for its drawing
  uint8 game_owner[128], game_bits[128], game_f0[128];
  memcpy(game_f0, g_oam_real_f0, sizeof(game_f0));
  memcpy(game_owner, g_sprite_oam_owner, sizeof(game_owner));
  memcpy(game_bits, g_sprite_oam_bits, sizeof(game_bits));
  memset(g_sprite_oam_owner, 0xff, sizeof(game_owner));
  g_hd_neighbor_tick = true;
  g_live_chase = la->chase;
  g_zoom_list = &la->pieces;
  la->pieces_on = g_zoom_rec;
  Sprite_Main();
  g_zoom_list = &g_zoom_pieces;
  memcpy(g_oam_real_f0, game_f0, sizeof(game_f0));
  CopyEffects(la, m->medallion);  // medaglioni e fiamme anche qui
  NMI_PrepareSprites();
  g_hd_neighbor_tick = false;
  ResetFarEnemies(m->x, m->y, g_saved_ram);
  for (int k = 0; k < 16; k++) {
    if (!was[k] || !sprite_state[k] || sprite_type[k] != la->chase_type[k])
      la->chase[k] = 0, la->chase_type[k] = sprite_state[k] ? sprite_type[k] : 0xff;
    else if (!HdWorld_SpriteParked(k) && px[k] < 0x8000 && py[k] < 0x8000)
      ChaseStep(&la->chase[k], px[k], py[k], SpriteWorldX(k), SpriteWorldY(k), m->x, m->y);
  }
  // muro invisibile sul bordo dell'area per chi cammina: chi esce torna
  // dov'era. Chi insegue Link ed entra nella sua area passa al gioco vero (la
  // sua area lo conta come sconfitto). I colpi e gli altri oggetti nati
  // durante il gioco (pietre degli Octorok, palle di fuoco degli Zora...) e
  // i nemici che volano (FreeMover) passano il bordo: nell'area di Link
  // entrano nel gioco vero (possono colpirlo), altrove continuano qui
  int ax, ay, as, bx, by, bs;
  AreaRect(la->head, &ax, &ay, &as);
  AreaRect(m->cur, &bx, &by, &bs);
  for (int k = 0; k < 16; k++) {
    if (!sprite_state[k])
      continue;
    // toccato da un'arma di Link: nel gioco vero (vedi CollectLinkHits)
    if (sprite_state[k] == 9 && IsAreaEnemy(k) && TouchesLinkHit(k) && PendingFits(true)) {
      PendingAdd(k, la->head);
      continue;
    }
    if (HdWorld_SpriteParked(k))
      continue;
    int cx = SpriteWorldX(k) + 8, cy = SpriteWorldY(k) + 8;
    if (InSquare(cx, cy, ax, ay, as))
      continue;
    bool enemy = IsAreaEnemy(k);
    bool in_link = InSquare(cx, cy, bx, by, bs);
    // sonda invisibile con cui un soldato cerca Link (Sprite_SpawnProbeAlways):
    // si riferisce al posto del suo soldato, quindi resta in questa copia
    if (!enemy && sprite_type[k] == 0x41) {
      sprite_state[k] = 0;
      continue;
    }
    bool free = FreeMover(k);
    if (in_link && (!enemy || free || (was[k] && IsFollower(k, la->chase[k]))) && PendingFits(enemy)) {
      PendingAdd(k, enemy ? la->head : 0xff);
      continue;
    }
    // colpi e nemici che volano continuano qui (anche nell'area di Link se
    // nel gioco vero non c'e' posto: riprovano al frame dopo)
    if (!enemy || free)
      continue;
    if (was[k]) {
      // (se era gia' fuori, per esempio uscito quando era nell'area di Link,
      // torna appena dentro il bordo invece di restare bloccato fuori)
      KeepInArea(k, px[k], py[k], true, ax, ay, as);
      // Zora che ha scelto dove riemergere oltre il bordo: riprova, altrimenti
      // riemergerebbe nel punto di prima, che puo' essere sulla riva
      if (sprite_type[k] == 0x55 && !sprite_E[k] && sprite_ai_state[k] == 1) {
        sprite_ai_state[k] = 0;
        sprite_delay_main[k] = 0;
        sprite_flags3[k] &= ~0x40;
      }
    } else {
      sprite_state[k] = 0;
    }
  }
  NMI_DoUpdates();  // sprite, colori e grafica nella PPU della copia
  Ppu *cp = g_zenv.ppu;
  la->marks_on = HdFx_ShadowMarks(cp, cp->renderFlags & kPpuRenderFlags_Height240 ? 240 : 224,
                                  g_sprite_oam_owner, NULL, la->cast, la->hide_shadow);
  HdFx_DisguisedMarks(g_sprite_oam_owner, NULL, la->as_bg);
  HdFx_GreyMarks(cp, NULL, la->grey, la->shake);
  memcpy(g_sprite_oam_owner, game_owner, sizeof(game_owner));
  memcpy(g_sprite_oam_bits, game_bits, sizeof(game_bits));
  SnapshotEnemies();
  memcpy(la->ram, g_ram, sizeof(g_saved_ram));
  memcpy(la->ppu, g_zenv.ppu, sizeof(Ppu));
  la->fresh = true;
}

static void GuestsFromCopies(void);

static int g_lake_prev = -1;  // Ice Palace lake: area of the last step, isolated
static bool g_lake_warp;

void HdWorld_TickNeighbors(void) {
  int medallion = g_screen_medallion;  // (messo durante il frame del gioco vero)
  g_screen_medallion = -1;
  // fuori dal mondo esterno le copie non servono piu'; nei menu restano ferme
  bool still = InStillWorld();
  if (!PersistOn() || (main_module_index != 9 && main_module_index != 14 && !still)) {
    LiveDropAll();
    return;
  }
  if ((!HdFx_LiveOverworld() && !still) || !HdWorld_Active())
    return;
  // still: the copies only follow the view, without moving, and those missing
  // are made (coming out of a house, before its circle has opened)
  if (!still) {
    TrackMain();
    ReturnStruckGuests(BYTE(overworld_screen_index));
    GuestsFromCopies();
    // anche nell'area di Link tutti i nemici sono presenti, non solo quelli
    // vicini alla telecamera
    Sprite_OverworldLoadAllEnemies();
    MakeRoomNearLink();
  }
  int cur = BYTE(overworld_screen_index);
  int vx = BG2HOFS_copy2 + g_cam_dx, vy = BG2VOFS_copy2 + g_cam_dy;
  int ext = g_zenv.ppu->extraLeftRight;
  // aree tenute in memoria (AreaKept: quelle che toccano l'area di Link e la
  // scia); vicine = toccano la vista, con un margine (si disegnano, e si
  // preparano per prime). Dall'area grande (2x2 schermate) le vicine si
  // preparano solo quando la vista si avvicina al loro bordo (kBigReach) e
  // si lasciano quando se ne allontana (kBigKeep); la scia resta sempre
  int as;
  {
    int ax, ay;
    AreaRect(cur, &ax, &ay, &as);
  }
  bool big = as > 512;
  int want[64], nw = 0;
  bool want_near[64], want_reach[64], want_hold[64];
  // Only areas of Link's island (AreaIsland): from the mountain the copy of
  // the Sanctuary area below ran with all its enemies, and the other way round
  bool dark = (cur & 0x40) != 0;
  // Ice Palace lake: isolated when Link did not come in from an area next to
  // it in the same world (the warp from the Light World); going into the
  // palace and back out keeps the area, so it stays isolated
  if (cur != g_lake_prev) {
    g_lake_warp = (cur & 0x7f) == 0x75 && g_lake_prev >= 0 && AreaGap(g_lake_prev, cur) != 0;
    g_lake_prev = cur;
  }
  int island = AreaIsland(cur, dark, g_lake_warp);
  for (int sy = 0; sy < 8; sy++)
    for (int sx = 0; sx < 8; sx++) {
      int head = HeadAt(sx * 512, sy * 512), i = 0;
      if (head < 0 || head == cur || AreaIsland(sy * 8 + sx, dark, g_lake_warp) != island)
        continue;
      bool near = SquareShown(sx, sy, vx, vy, ext, kLiveMargin);
      if (!near && !AreaKept(head, cur))
        continue;  // (the zoom shows areas further away too)
      bool reach = near || SquareInView(sx, sy, vx, vy, ext, kBigReach);
      bool hold = near || SquareInView(sx, sy, vx, vy, ext, kBigKeep);
      while (i < nw && want[i] != head)
        i++;
      if (i == nw)
        want[nw] = head, want_near[nw] = near, want_reach[nw] = reach, want_hold[nw++] = hold;
      else
        want_near[i] |= near, want_reach[i] |= reach, want_hold[i] |= hold;
    }
  if (big) {
    int n = 0;
    for (int i = 0; i < nw; i++)
      if (TrailRank(want[i]) >= 0 || want_reach[i] || (want_hold[i] && LivePresent(want[i])))
        want[n] = want[i], want_near[n++] = want_near[i];
    nw = n;
  }
  // via le copie che non servono piu': l'area in cui e' entrato Link (ora la
  // muove il gioco), l'altro mondo, un evento che ha cambiato l'area
  for (int i = 0; i < kMaxLive; i++) {
    LiveArea *la = &g_live[i];
    if (!la->used)
      continue;
    int j = 0;
    while (j < nw && want[j] != la->head)
      j++;
    if (j == nw || la->head == cur || ((la->head ^ cur) & 0x40) || la->key != AreaKey(la->head)) {
      la->used = false;
      continue;
    }
    la->near = want_near[j];
  }
  if (!nw)
    return;
  LiveLink m = { link_x_coord, link_y_coord, link_z_coord, link_is_on_lower_level,
                 link_direction_facing, frame_counter, flag_unk1 || still, (uint8)cur, medallion };
  // posti liberi per i nemici che entrano nell'area di Link
  g_n_pending = g_pending_room = g_pending_enemies = 0;
  for (int k = 0; k < 16; k++)
    g_pending_room += !sprite_state[k];
  if (still)
    g_n_link_hits = 0;
  else
    CollectLinkHits();
  if (!SaveMain())
    return;
  // al massimo un'area nuova per frame, per non rallentare: prima le vicine
  for (int pass = 0, built = 0; pass < 2 && !built; pass++)
    for (int j = 0; j < nw && !built; j++) {
      if (want_near[j] != (pass == 0))
        continue;
      LiveArea *slot = NULL;
      if (LivePresent(want[j]))
        continue;
      for (int i = 0; i < kMaxLive && !slot; i++)
        if (!g_live[i].used)
          slot = &g_live[i];
      if (!slot)
        break;
      LiveBuild(slot, want[j], vx, vy);
      slot->near = want_near[j];
      RestoreMain();
      built = 1;
    }
  for (int i = 0; i < kMaxLive; i++) {
    LiveArea *la = &g_live[i];
    if (la->used)
      LiveTick(la, vx, vy, &m);
  }
  RestoreMain();
  InsertPending();
}

// Chi segue Link prende la grafica della sua area dalla copia dal vivo di
// quell'area, di solito accanto: dopo il caricamento di un salvataggio i
// disegni a parte ripartono da zero, e quella presa dal gioco al passaggio
// d'area puo' non essere completa (il soldato restava senza corpo). Senza
// si disegnerebbe con le tile dell'area di Link, anche pezzi di Link
static void GuestsFromCopies(void) {
  static GuestGfx gfx;
  for (int k = 0; k < 16; k++) {
    if (!IsMarkedCarried(k))
      continue;
    int a = carried_area[k] & 0x7f;
    for (int i = 0; i < kMaxLive; i++) {
      LiveArea *la = &g_live[i];
      if (la->used && (la->head & 0x7f) == a) {
        SaveGfx(&gfx, la->ppu);
        GuestAdd(k, &gfx);
        break;
      }
    }
  }
}

// La PPU della copia disegna solo i suoi sprite, nella vista del frame
static void LiveRender(LiveArea *la, int width, int height) {
  Ppu *p = la->ppu, *mp = g_zenv.ppu;
  if (!la->pix || la->pix_w != width || la->pix_h != height) {
    free(la->pix), free(la->shadow);
    la->shadow = NULL;
    la->pix = malloc((size_t)width * height * 4);
    la->pix_w = width, la->pix_h = height;
    if (!la->pix) {
      la->drawn = false;
      return;
    }
  }
  SpritesOnlyBegin(p, la->pix, width, mp);
  p->extraLeftRight = mp->extraLeftRight;
  p->extraLeftCur = p->extraRightCur = mp->extraLeftRight;
  p->extraBottomCur = mp->extraBottomCur;
  p->objBiasX = 0, p->objBiasY = 1;  // vedi SetLiveCamera
  p->bgBiasX = p->bgBiasY = 0;
  p->objYValid = p->objXValid = p->objOnTop = p->windowFullSides = false;
  p->objPrioOut = true;  // for BgHighAt in DrawLive
  p->objShadowOut = NULL;
  memset(p->objCastShadow, 0, sizeof(p->objCastShadow));
  ClearObjEffects(p);
  memcpy(p->objAsBg, la->as_bg, sizeof(p->objAsBg));  // painted as in Link's area
  memcpy(p->objGrey, la->grey, sizeof(p->objGrey));
  memcpy(p->objShake, la->shake, sizeof(p->objShake));
  uint16 grey_saved[4];
  HdFx_GreyColors(p, grey_saved);
  memset(p->objScale, 0, sizeof(p->objScale));
  // soft shadows as in the real game: the enemies on the ground cast theirs
  // (into la->shadow, added to the game's map in DrawLive) and their game
  // shadow goes; before, an enemy lost its shadow crossing into the copy
  la->shadow_on = false;
  uint8 hid_idx[128];
  uint16 hid_oam[128];
  int n_hid = 0;
  if (la->marks_on && HdFx_ShadowSource()) {
    size_t n = (size_t)width * height;
    if (!la->shadow)
      la->shadow = malloc(n);
    if (la->shadow) {
      memset(la->shadow, 0, n);
      memcpy(p->objCastShadow, la->cast, sizeof(p->objCastShadow));
      p->objShadowOut = la->shadow, p->objShadowStride = width;
      n_hid = HdFx_HideShadows(p, la->hide_shadow, hid_idx, hid_oam);
      la->shadow_on = true;
    }
  }
  PpuObjRows(p, height, &la->pix_y0, &la->pix_y1);
  for (int i = la->pix_y0 + 1; i <= la->pix_y1; i++)
    ppu_runLine(p, i);
  HdFx_ShowHiddenShadows(p, hid_idx, hid_oam, n_hid);
  HdFx_GreyColorsBack(p, grey_saved);
  p->objShadowOut = NULL;
  la->fresh = false;
  la->drawn = true;
}

// Sprites kept piece by piece (hd_zoom.c), with the graphics of p, behind the
// HUD and the real sprites as those of PasteSprites
static void DrawPieces(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y,
                       const ZoomPieces *l, const Ppu *p, const OverlayCtx *ov) {
  for (int i = 0; i < l->n; i++) {
    const ZoomPiece *z = &l->p[i];
    int size = z->big ? 16 : 8, x0 = z->x - cam_x, y0 = z->y - cam_y + 1;
    if (x0 + size <= 0 || y0 + size <= 0 || x0 >= width || y0 >= height)
      continue;
    // an enemy of another area following Link has its own graphics
    Guest *g = p == g_zenv.ppu ? GuestFind(z->k) : NULL;
    uint16 adr = z->flags & 1 ? p->objTileAdr2 : p->objTileAdr1;
    const uint16 *pal = (g ? g->gfx.cgram : p->cgram + 0x80) + (z->flags >> 1 & 7) * 16;
    uint32 layer = (z->flags >> 1 & 7) < 4 ? 6 : 4;
    bool under = (z->flags >> 4 & 3) < 3;
    for (int y = IntMax(-y0, 0); y < size && y0 + y < height; y++) {
      uint32 *row = (uint32 *)(pixels + (y0 + y) * pitch);
      int ty = z->flags & 0x80 ? size - 1 - y : y;
      for (int x = IntMax(-x0, 0); x < size && x0 + x < width; x++) {
        if (OverScenery(row[x0 + x]))
          continue;
        int tx = z->flags & 0x40 ? size - 1 - x : x;
        int chr = ((z->chr + (ty >> 3) * 16) & 0xf0) | ((z->chr + (tx >> 3)) & 0xf);
        const uint16 *t = &p->vram[(adr + chr * 16 + (ty & 7)) & 0x7fff];
        if (g && (z->flags & 1))
          t = &g->gfx.vram[chr * 16 + (ty & 7)];
        int v = HdFx_Pixel4bpp(t[0], t[8], 7 - (tx & 7));
        if (!v || (under && BgHighAt(x0 + x, y0 + y)))
          continue;
        row[x0 + x] = OverlayBlend(ov, DimSprite(Bgr15ToPixel(pal[v], layer)), x0 + x, y0 + y);
      }
    }
  }
}

// Sprite delle aree vicine sul fotogramma, dietro all'HUD e agli sprite veri
static void DrawLive(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y, const OverlayCtx *ov) {
  if (!LiveVisibleNow())
    return;
  int cur = ShownArea(), fx, fy, fw, fh;
  HdZoom_Frame(&fx, &fy, &fw, &fh);
  if (!HdZoom_Big())
    fw = width, fh = height;
  if (g_zoom_pieces.n && g_zoom_pieces.area == BYTE(overworld_screen_index))
    DrawPieces(pixels, pitch, width, height, cam_x, cam_y, &g_zoom_pieces, g_zenv.ppu, ov);
  for (int i = 0; i < kMaxLive; i++) {
    LiveArea *la = &g_live[i];
    if (!la->used || !la->near || la->head == cur || ((la->head ^ cur) & 0x40) || (!la->fresh && !la->drawn))
      continue;
    if (la->pieces_on) {
      DrawPieces(pixels, pitch, width, height, cam_x, cam_y, &la->pieces, la->ppu, ov);
      la->drawn = true;
      continue;
    }
    if (la->fresh || la->pix_w != fw || la->pix_h != fh)
      LiveRender(la, fw, fh);
    if (la->drawn)
      PasteSprites(pixels, pitch, width, la->pix, la->pix_y0, la->pix_y1, ov,
                   la->shadow_on && la->pix_w == fw && la->pix_h == fh ? la->shadow : NULL);
  }
}

// Frecce piantate nei muri (mondo persistente), dietro all'HUD e agli sprite.
// Seguono il fondale (anche la sua posizione interpolata), come i muri.
static void DrawArrowList(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y,
                          const ArrowRec *list, int n) {
  Ppu *ppu = g_zenv.ppu;
  {
    for (int i = 0; i < n; i++) {
      const ArrowRec *r = &list[i];
      for (int p = 0; p < r->n; p++) {
        // gli sprite compaiono una riga sotto la loro coordinata
        int sx0 = r->x + r->dx[p] - cam_x, sy0 = r->y + r->dy[p] - cam_y + 1;
        if (sx0 + 8 <= 0 || sy0 + 8 <= 0 || sx0 >= width || sy0 >= height)
          continue;
        uint8 fl = r->flags[p];
        uint16 adr = (fl & 1) ? ppu->objTileAdr2 : ppu->objTileAdr1;
        const uint16 *t = &ppu->vram[(adr + r->chr[p] * 16) & 0x7fff];
        int pal = 0x80 + (fl >> 1 & 7) * 16;
        bool hf = (fl & 0x40) != 0, vf = (fl & 0x80) != 0;
        for (int row = 0; row < 8; row++) {
          int sy = sy0 + row;
          if ((unsigned)sy >= (unsigned)height)
            continue;
          uint32 *dst = (uint32 *)(pixels + sy * pitch);
          int rr = vf ? 7 - row : row;
          uint16 p01 = t[rr], p23 = t[rr + 8];
          for (int col = 0; col < 8; col++) {
            int sx = sx0 + col;
            if ((unsigned)sx >= (unsigned)width)
              continue;
            int bit = hf ? col : 7 - col;
            int v = HdFx_Pixel4bpp(p01, p23, bit);
            uint32 l = dst[sx] >> 24;
            if (!v || l == 2 || l == 4 || l == 6)
              continue;
            dst[sx] = DimSprite(Bgr15ToPixel(ppu->cgram[pal + v], 4));
          }
        }
      }
    }
  }
}

// Pieces of Link's shots that fly on (ancilla.c Ancilla_FliesOn) and of the
// arrows' sparkles past the game's frame
typedef struct FarPiece { int x, y; uint8 chr, flags; } FarPiece;
static FarPiece g_far_pieces[4 * kAncilla_Slots];
static int g_n_far_pieces;

void HdWorld_ClearFarPieces(void) {
  g_n_far_pieces = 0;
}

void HdWorld_AddFarPiece(int x, int y, uint8 chr, uint8 flags) {
  if (g_n_far_pieces < countof(g_far_pieces))
    g_far_pieces[g_n_far_pieces++] = (FarPiece){ x, y, chr, flags };
}

// Behind the tree canopies as in the game, but for those in front of all
// (priority 3: an arrow shot from a higher ground)
static void DrawFarPieces(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y) {
  for (int i = 0; i < g_n_far_pieces; i++) {
    const FarPiece *f = &g_far_pieces[i];
    if ((f->flags & 0x30) != 0x30 && BgHighAt(f->x + 4 - cam_x, f->y + 5 - cam_y))
      continue;
    ArrowRec r = { 0 };
    r.x = f->x, r.y = f->y, r.n = 1;
    r.chr[0] = f->chr, r.flags[0] = f->flags;
    DrawArrowList(pixels, pitch, width, height, cam_x, cam_y, &r, 1);
  }
}

static void DrawArrows(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y) {
  int cur = ShownArea();
  for (int a = 0; a < 128; a++) {
    AreaState *st = &g_states[a];
    if (st->n_arrows && !((a ^ cur) & 0x40))
      DrawArrowList(pixels, pitch, width, height, cam_x, cam_y, st->arrows, st->n_arrows);
  }
}

// Tutto quello che il mondo persistente aggiunge al fotogramma
static void DrawPersistent(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y,
                           const OverlayCtx *ov) {
  DrawLive(pixels, pitch, width, height, cam_x, cam_y, ov);
  DrawGuests(pixels, pitch, width, height, ov);
  DrawArrows(pixels, pitch, width, height, cam_x, cam_y);
  DrawFarPieces(pixels, pitch, width, height, cam_x, cam_y);
}

// Gioco normale: le frecce piantate dell'area si disegnano sopra lo schermo
// del gioco e si dimenticano al cambio d'area (anche entrando in una casa)
static int g_normal_arrows_area = -1;

static void NormalGameArrows(uint8 *pixels, int pitch, int width, int height) {
  Ppu *ppu = g_zenv.ppu;
  if (player_is_indoors) {
    // al chiuso: le frecce della stanza (anche col mondo continuo)
    if (!g_room_n_arrows || !ShowsRoom())
      return;
    UpdateBright();
    int cam_x, cam_y;
    FrameCam(width, &cam_x, &cam_y);
    DrawArrowList(pixels, pitch, width, height, cam_x, cam_y, g_room_arrows, g_room_n_arrows);
    return;
  }
  if (FeatureOn())
    return;  // col mondo continuo le frecce restano (DrawPersistent)
  int a = KeepInNormalGame() ? BYTE(overworld_screen_index) & 0x7f : -1;
  if (a != g_normal_arrows_area) {
    if (g_normal_arrows_area >= 0)
      g_states[g_normal_arrows_area].n_arrows = 0;
    g_normal_arrows_area = a;
  }
  // the outdoor scene on screen, the single rule as indoors (ShowsRoom): also
  // while the iris closes into a house and while Link dies (they vanished
  // there before the scene did)
  if (a < 0 || !g_states[a].n_arrows || HdFx_SceneModule() != 9 || ppu->mode == 7)
    return;
  UpdateBright();
  int cam_x, cam_y;
  FrameCam(width, &cam_x, &cam_y);
  DrawArrows(pixels, pitch, width, height, cam_x, cam_y);
}

// ---------------------------------------------------------------------------
// Composizione del frame

// The canopy over the forest seen from outside: same half sum as the game,
// and the same parallax (the game moves it 1/4 of the view horizontally and
// 1/2 vertically). Not while the game's own canopy is on the screen
static void DrawNeighborCanopy(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y,
                               const OverlayCtx *ov) {
  if (!g_canopy_ready || (ov->on && BYTE(overlay_index) == kCanopyOverlay))
    return;
  int world = ShownWorld();
  if (world || !CanopyArea(kCanopyHead))
    return;
  int ax, ay, as;
  AreaRect(kCanopyHead, &ax, &ay, &as);
  int x0 = IntMax(ax - cam_x, 0), x1 = IntMin(ax + as - cam_x, width);
  int y0 = IntMax(ay - cam_y, 0), y1 = IntMin(ay + as - kHiddenRows - cam_y, height);
  int px = cam_x - (cam_x >> 2), py = cam_y - (cam_y >> 1);  // canopy moves 1/4 and 1/2 of the view
  for (int y = y0; y < y1; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    const uint32 *src = g_canopy + ((cam_y + y - py) & (kCanopySize - 1)) * kCanopySize;
    for (int x = x0; x < x1; x++) {
      uint32 oc = src[(cam_x + x - px) & (kCanopySize - 1)], c = row[x];
      uint32 l = c >> 24;
      // as the game's color math (BG2, sprites with palettes 4-7, backdrop)
      if (!oc || l == 2 || l == 6 || (l < 6 && !(0x32 >> l & 1)))
        continue;
      oc = Dim(oc & 0xffffff);
      row[x] = (c & 0xff000000) | (((c >> 16 & 255) + (oc >> 16 & 255)) >> 1) << 16 |
               (((c >> 8 & 255) + (oc >> 8 & 255)) >> 1) << 8 | ((c & 255) + (oc & 255)) >> 1;
    }
  }
}

// The scenery of one area in the picture: rows begin..end-1 from y0
typedef struct ImageJob {
  uint8 *pixels;
  int pitch, cam_x, cam_y;
  int x0, y0, x1;              // part of the picture
  int in_x0, in_y0, in_x1, in_y1;  // drawn by the PPU (picture coordinates)
  int fx0, fy0, fx1, fy1;      // the game's frame: HUD and sprites can be there
  const AreaImage *img;        // NULL: not made yet
  uint32 outside;
  const OverlayCtx *ov;
  bool plain;                  // colours as in the image
} ImageJob;

static void ImageSpan(const ImageJob *j, uint32 *row, int y, int x0, int x1, bool check) {
  const AreaImage *img = j->img;
  if (!img) {
    for (int x = x0; x < x1; x++)
      if (!check || !OverScenery(row[x]))
        row[x] = OverlayBlend(j->ov, Dim(j->outside), x, y);
    return;
  }
  // the last rows of an area, hidden in the game, repeat the last one shown
  int iy = IntMin(j->cam_y + y - img->y, img->size - kHiddenRows - 1), ix = j->cam_x - img->x;
  const uint32 *src = img->pix + iy * img->size + ix;
  const uint8 *idx = img->idx ? img->idx + iy * img->size + ix : NULL;
  if (j->plain && !check) {
    for (int x = x0; x < x1; x++)
      row[x] = src[x] & 0x7fffffff;
    return;
  }
  for (int x = x0; x < x1; x++)
    if (!check || !OverScenery(row[x]))
      row[x] = OverlayBlend(j->ov, ImageColor(src[x] & 0x7fffffff, idx ? idx[x] : 0), x, y);
}

static void ImageRows(void *ctx, int part, int begin, int end) {
  const ImageJob *j = (const ImageJob *)ctx;
  for (int y = j->y0 + begin; y < j->y0 + end; y++) {
    uint32 *row = (uint32 *)(j->pixels + y * j->pitch);
    // the row is cut at the frame and at what the PPU has drawn
    bool frame = y >= j->fy0 && y < j->fy1, in = y >= j->in_y0 && y < j->in_y1;
    int cut[6] = { j->x0, frame ? j->fx0 : j->x1, frame && in ? j->in_x0 : j->x1,
                   frame && in ? j->in_x1 : j->x1, frame ? j->fx1 : j->x1, j->x1 };
    for (int i = 1; i < 6; i++)
      cut[i] = IntMax(IntMin(cut[i], j->x1), cut[i - 1]);
    // (an empty part drawn by the PPU: all of the frame comes from the image)
    if (frame && !(in && j->in_x0 < j->in_x1))
      cut[2] = cut[3] = cut[4] = IntMax(IntMin(j->fx1, j->x1), cut[1]);
    if (cut[1] > cut[0]) ImageSpan(j, row, y, cut[0], cut[1], false);
    if (cut[2] > cut[1]) ImageSpan(j, row, y, cut[1], cut[2], true);
    if (cut[4] > cut[3]) ImageSpan(j, row, y, cut[3], cut[4], true);
    if (cut[5] > cut[4]) ImageSpan(j, row, y, cut[4], cut[5], false);
  }
}

static void DrawImages(uint8 *pixels, int pitch, int width, int height, int cam_x, int cam_y,
                       const OverlayCtx *ov, uint32 outside) {
  int x0, y0, x1, y1, fx, fy, fw, fh;
  DrawnByPpu(width, &x0, &y0, &x1, &y1);
  HdZoom_Frame(&fx, &fy, &fw, &fh);
  if (!HdZoom_Big())
    fw = width, fh = height;
  ImageJob j = { pixels, pitch, cam_x, cam_y, 0, 0, 0, x0 - cam_x, y0 - cam_y, x1 - cam_x, y1 - cam_y,
                 fx, fy, fx + fw, fy + fh, NULL, outside, ov };
  for (int sy = IntMax(cam_y, 0) >> 9; sy < 8 && sy * 512 < cam_y + height; sy++) {
    for (int sx = IntMax(cam_x, 0) >> 9; sx < 8 && sx * 512 < cam_x + width; sx++) {
      int head = HeadAt(sx * 512, sy * 512);
      j.x0 = IntMax(sx * 512 - cam_x, 0), j.x1 = IntMin(sx * 512 + 512 - cam_x, width);
      j.y0 = IntMax(sy * 512 - cam_y, 0);
      // off the map nothing is drawn (the view stops before: HdWorld_ClampView)
      int end = IntMin(IntMin(sy * 512 + 512, kWorldBottom) - cam_y, height);
      if (j.in_x0 <= j.x0 && j.in_x1 >= j.x1 && j.in_y0 <= j.y0 && j.in_y1 >= end)
        continue;  // all from the PPU
      j.img = GetAreaImage(head);
      if (j.img)
        PrepareLiveColors(j.img);
      j.plain = !ov->on && !ov->sky && !g_pal_map_on && g_bright >= 15 && (!j.img || !j.img->idx);
      if (HdZoom_Big())
        HdPar_For(ImageRows, &j, end - j.y0);
      else
        ImageRows(&j, 0, 0, end - j.y0);
    }
  }
}

void HdWorld_Composite(uint8 *pixels, int pitch, int width, int height) {
  g_renders_this_frame = 0;
  g_render_all = g_render_all_next;
  g_render_all_next = false;
  GuestRestoreOam();
  // frecce della stanza dimenticate cambiando stanza o uscendo
  int room = player_is_indoors ? dungeon_room_index : -1;
  if (room != g_room_arrows_room)
    g_room_n_arrows = 0, g_room_arrows_room = room;
  if (!HdWorld_Active()) {
    NormalGameArrows(pixels, pitch, width, height);
    return;
  }
  Ppu *ppu = g_zenv.ppu;
  UpdateBright();
  PreparePaletteMap();
  // (mosaic: the whole background comes from the area images)
  bool mosaic = InMosaicTransition();
  int ext = (width - 256) / 2;
  int cam_x, cam_y;
  FrameCam(width, &cam_x, &cam_y);
  OverlayCtx ov;
  OverlayBegin(&ov, ext);
  if (SkyFromImage())
    ov.sky = false;
  int ax, ay, as, in_x0, in_x1;
  AreaRect(overworld_screen_index, &ax, &ay, &as);
  g_bgq.cam_x = cam_x, g_bgq.cam_y = cam_y, g_bgq.ax = ax, g_bgq.ay = ay;
  DrawnByPpu(width, &g_bgq.in_x0, &g_bgq.in_y0, &g_bgq.in_x1, &g_bgq.in_y1);
  in_x0 = g_bgq.in_x0, in_x1 = g_bgq.in_x1;
  if (HdZoom_Big()) {
    // nothing yet around the game's frame (the images cover it, but for the
    // squares of the game's mosaic and the very edge of the map)
    int fx, fy, fw, fh;
    HdZoom_Frame(&fx, &fy, &fw, &fh);
    for (int y = 0; y < height; y++) {
      uint32 *row = (uint32 *)(pixels + y * pitch);
      if (!mosaic && y > 1 && y < height - 2)
        continue;
      bool in = y >= fy && y < fy + fh;
      for (int x = 0; x < width; x++)
        if (!in || x < fx || x >= fx + fw)
          row[x] = 5u << 24;
    }
  }
  // Only when the whole view is inside the rows of the area the PPU has: with
  // extend_y the screen has 240 lines against the game's 224, and with the
  // game's camera less than 16 px from the bottom of the area the last lines
  // are the area below, where the PPU's map wraps to tiles from the top
  bool view_in = cam_y >= ay && cam_y + height <= ay + as - kHiddenRows;
  if (!mosaic && !HdZoom_Big() && g_world_dx == 0 && g_world_dy == 0 && ppu->extraLeftRight == 0 && view_in) {
    DrawPersistent(pixels, pitch, width, height, cam_x, cam_y, &ov);
    PrefetchNeighbors();
    return;
  }
  // La PPU ha le caselle dell'area solo attorno alla telecamera del gioco
  // (LoadedColumns). Ai bordi sinistro e destro del mondo la vista si ferma
  // piu' all'interno (HdWorld_ClampView): le colonne oltre quelle caricate
  // vengono dall'immagine dell'area.
  // area vicina non ancora disegnata (al massimo un frame): colore di fondo
  uint32 outside = Bgr15ToPixel(HdFx_RealBg(main_palette_buffer, 0), ov.sky ? 3 : 5);
  if (!mosaic)
    DrawImages(pixels, pitch, width, height, cam_x, cam_y, &ov, outside);
  int last_head = -2;
  AreaImage *img = NULL;
  // Mosaico del gioco anche sulle immagini (blocchi allineati come nella PPU)
  int msz = mosaic && (ppu->mosaicEnabled & 3) && ppu->mosaicSize > 1 ? ppu->mosaicSize : 1;
  for (int y = 0; mosaic && y < height; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch);
    int wy = cam_y + y;
    if (msz > 1)
      wy = cam_y + (y + 1) - (y + 1) % msz - 1;
    for (int x = 0; x < width; x++) {
      int wx = cam_x + x - (msz > 1 ? x % msz : 0);
      bool inside = wx >= in_x0 && wx < in_x1 && wy >= ay && wy < ay + as - kHiddenRows;
      if (OverScenery(row[x]))
        continue;  // HUD e sprite restano
      int head = HeadAt(wx, wy);
      if (head < 0)
        continue;  // oltre la mappa (la vista si ferma prima: HdWorld_ClampView)
      if (head != last_head) {
        img = GetAreaImage(head);
        last_head = head;
        if (img)
          PrepareLiveColors(img);
      }
      if (!img) {
        if (!inside)
          row[x] = OverlayBlend(&ov, Dim(outside), x, y);
        continue;
      }
      int ix = wx - img->x, iy = wy - img->y;
      if (iy >= img->size - kHiddenRows)
        iy = img->size - kHiddenRows - 1;
      if ((unsigned)ix < (unsigned)img->size && (unsigned)iy < (unsigned)img->size) {
        int o = iy * img->size + ix;
        row[x] = OverlayBlend(&ov, ImageColor(img->pix[o] & 0x7fffffff, img->idx ? img->idx[o] : 0), x, y);
      }
    }
  }
  if (!mosaic) {
    DrawAnimatedCells(pixels, pitch, width, height, cam_x, cam_y, &ov);
    DrawPersistent(pixels, pitch, width, height, cam_x, cam_y, &ov);
  }
  DrawNeighborCanopy(pixels, pitch, width, height, cam_x, cam_y, &ov);
  PrefetchNeighbors();
}

// Rewind and quick saves (zelda_rtl.c HdAnim_IO): the view and the enemies
// following Link or coming into his area go back with the game; the same
// calls save and load
void HdWorld_RewindIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_world_dx) F(g_world_dy) F(g_vis_x) F(g_vis_y) F(g_last_lx) F(g_last_ly) F(g_vis_valid)
  F(g_prev_module) F(g_prev_area) F(g_prev_mosaic) F(g_vis_glide) F(g_ease_x) F(g_ease_y)
  F(g_scroll_dir_x) F(g_scroll_dir_y) F(g_last_head) F(g_trail) F(g_bright)
  F(g_sight_k) F(g_sight_sees) F(g_sight_lost) F(g_sight_lx) F(g_sight_ly) F(g_sight_px) F(g_sight_py)
  F(g_sight_hp) F(g_sight_state) F(g_sight_alert)
  F(g_guests) F(g_pending) F(g_n_pending) F(g_pending_room) F(g_area_gfx) F(g_area_gfx_valid)
  F(g_chase) F(g_chase_type) F(g_carried) F(g_chase_x) F(g_chase_y) F(g_thrown) F(g_left)
  F(g_flyer_away) F(g_flyer_home) F(g_flyer_type) F(g_flyer_left) F(g_handoff) F(g_n_handoff)
  F(g_hd_spawner) F(g_normal_arrows_area)
#undef F
}

// The live copies of the areas around (their enemies keep moving), with
// HdWorld_RewindIO; only the ones in use, so the size changes. load: the
// copies get their memory first if they never had it
void HdWorld_LiveIO(SaveLoadFunc *func, void *ctx, bool load) {
#define F(v) func(ctx, &v, sizeof(v));
  for (int i = 0; i < kMaxLive; i++) {
    LiveArea *la = &g_live[i];
    F(la->used)
    if (!la->used)
      continue;
    if (load && ((!la->ram && !(la->ram = malloc(sizeof(g_saved_ram)))) ||
                 (!la->ppu && !(la->ppu = malloc(sizeof(Ppu))))))
      Die("out of memory\n");
    F(la->head) F(la->key) F(la->near) F(la->chase) F(la->chase_type) F(la->cast)
    F(la->hide_shadow) F(la->marks_on)
    func(ctx, la->ram, sizeof(g_saved_ram));
    // not the lines being drawn (bgBuffers, objBuffer): they change all the time
    func(ctx, la->ppu, offsetof(Ppu, bgBuffers));
    func(ctx, la->ppu->vram, sizeof(Ppu) - offsetof(Ppu, vram));
    if (load)  // its sprites are drawn again at its next step
      la->fresh = la->drawn = la->shadow_on = la->pieces_on = false;
  }
#undef F
}

// A saved HD state that could not be loaded: no live copies
void HdWorld_DropLive(void) {
  LiveDropAll();
}

// Rewind only (zelda_rtl.c Rewind_FrameIO): the running man gone, the isolated lake, the whirlpool
void HdWorld_RewindFrameIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_runner_gone) F(g_n_runners_gone) F(g_lake_prev) F(g_lake_warp) F(g_from_whirlpool)
#undef F
}
