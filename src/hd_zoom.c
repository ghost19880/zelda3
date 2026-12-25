// Zoom of the continuous world. The game keeps its own screen and its logic:
// which enemies wake up, the 16 sprite slots and the camera do not depend on
// the zoom. Only the picture grows: around the frame of the PPU there are the
// images of the areas (hd_world.c) and the enemies of their live copies, and
// the HD effects go over all of it. HUD, texts and menus are drawn apart at
// their usual size (hd_view.c).
#include <math.h>
#include <stdlib.h>
#include "hd_zoom.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "config.h"
#include "util.h"
#include "sprite.h"
#include "hd_fx.h"
#include "hd_world.h"

extern int g_render_bias_x, g_render_bias_y;
extern uint16 g_sprite_drawn_frame[16], g_sprite_drawn_x[16], g_sprite_drawn_y[16];  // sprite.c

// Growth of the rows for each second: of the key held, and of the picture
// that follows (faster: at the edge of an area, back from a scene)
static const float kKeySpeed = 1.0f, kFollowSpeed = 4.0f;

static struct {
  int dir;
  float target, shown;  // rows, 0 = not chosen yet
  bool was;             // the world was on the screen in the draw before
  bool on, big, scene;
  int fw, fh, w, h;
  int x, y;             // frame inside the picture
  bool placed;
  int nx, ny;           // the frame in the world
  int cx, cy;           // point of the frame in the middle of the picture
  int pw, ph;           // size of the picture placed last
  int bias_x, bias_y;
} g_z;

bool g_zoom_rec;
ZoomPieces g_zoom_pieces, *g_zoom_list = &g_zoom_pieces;

void HdZoom_Key(int dir) {
  g_z.dir = dir;
}

// Mirror and warp tiles: the picture stays as large as it was, with the waves
// and the white over all of it (HdWorld_WarpPost)
static bool InWarp(void) {
  return main_module_index == 9 && (submodule_index == 0x23 || submodule_index == 0x2c);
}

static bool WorldShown(void) {
  return HdWorld_Active() && g_view_valid && !HdFx_EndingScene() && !player_is_indoors &&
         (g_zenv.ppu->renderFlags & kPpuRenderFlags_NewRenderer) &&
         // whirlpool: its squares are made for the game's screen
         !(main_module_index == 9 && submodule_index == 0x2e);
}

// Scenes the zoom stays in; in the others (death, arrival with the Ocarina)
// the view goes back to Link
static bool Stays(void) {
  int m = main_module_index;
  return m == 9 || m == 15 || m == 16 || (m == 14 && submodule_index != 10);
}

void HdZoom_BeforeDraw(double seconds, int fw, int fh, int *w, int *h) {
  float base = (float)(g_config.view_w ? g_config.view_h : fh);
  float ratio = g_config.view_w ? (float)g_config.view_w / g_config.view_h : (float)fw / fh;
  float dt = seconds > 0.1 ? 0.1f : (float)seconds;
  *w = fw, *h = fh;
  g_z.on = g_z.big = false;
  g_z.fw = fw, g_z.fh = fh;
  bool shown = WorldShown();
  if (!shown) {
    g_z.was = g_zoom_rec = g_z.placed = false;
    return;
  }
  if (g_z.target < base)
    g_z.target = base;
  float limit = (float)HdWorld_ZoomMaxRows(ratio, kZoomMaxRows);
  if (limit < base)
    limit = base;
  bool locked = InWarp() && g_z.was && g_z.shown >= base;
  if (g_z.dir && main_module_index == 9 && !locked) {
    // from the limit of the area the other key answers at once
    float t = g_z.target > limit ? limit : g_z.target;
    t *= expf(g_z.dir * kKeySpeed * dt);
    g_z.target = t < base ? base : t > kZoomMaxRows ? kZoomMaxRows : t;
  }
  float goal = !Stays() ? base : g_z.target < limit ? g_z.target : limit;
  if (locked) {
    // (nothing changes until the other world is there)
  } else if (!g_z.was || g_z.shown < base) {
    g_z.shown = goal;  // the world is back on the screen: at once
  } else {
    float k = expf(kFollowSpeed * dt);
    g_z.shown = goal > g_z.shown ? fminf(g_z.shown * k, goal) : fmaxf(g_z.shown / k, goal);
  }
  g_z.was = true;
  g_z.on = g_z.shown > base + 0.5f;
  g_zoom_rec = g_z.on;
  int rows = (int)(g_z.shown * 0.5f + 0.5f) * 2;
  int cols = (int)(rows * ratio * 0.5f + 0.5f) * 2;
  if (!g_z.on || rows <= fh || cols <= fw) {
    g_z.placed = false;
    return;
  }
  g_z.big = true;
  *w = g_z.w = cols, *h = g_z.h = rows;
}

bool HdZoom_On(void) {
  return g_z.on;
}

bool HdZoom_Big(void) {
  return g_z.big;
}

void HdZoom_Size(int *w, int *h) {
  *w = g_z.big ? g_z.w : g_z.fw, *h = g_z.big ? g_z.h : g_z.fh;
}

float HdZoom_Rows(void) {
  return g_z.shown;
}

float HdZoom_Amount(void) {
  return g_z.big ? HdFx_Clamp01((g_z.h - g_z.fh) / 160.0f) : 0;
}

static int Clamp(int v, int lo, int hi) {
  return v < lo ? lo : v > hi ? hi : v;
}

// First corner of n pixels around mid inside lo..hi
static int Fit(int mid, int n, int lo, int hi) {
  return n >= hi - lo ? (lo + hi - n) / 2 : Clamp(mid - n / 2, lo, hi - n);
}

// From one area to the next the borders the view stops at can change: it goes
// to its new place sliding. grown: pixels the picture has grown or shrunk by
// since the last draw, which it follows at once
static int Slide(int at, int to, int grown) {
  int d = to - at, m = IntMax(8 + abs(grown), abs(d) / 8);
  return abs(d) <= m ? to : at + (d > 0 ? m : -m);
}

void HdZoom_Place(int nx, int ny, int cx, int cy) {
  if (!g_z.big)
    return;
  int x0, y0, x1, y1, w = g_z.w, h = g_z.h;
  // Link out of the frame (a scene has moved him): the view stays where it was
  if (cx < 0 || cy < 0 || cx >= g_z.fw || cy >= g_z.fh) {
    cx = g_z.placed ? g_z.cx : g_z.fw / 2;
    cy = g_z.placed ? g_z.cy : g_z.fh / 2;
  }
  g_z.cx = cx, g_z.cy = cy;
  HdWorld_ZoomBorders(ny + cy, w, h, &x0, &y0, &x1, &y1);
  // the frame of the game is always whole inside the picture
  int x = Clamp(nx - Fit(nx + cx, w, x0, x1), 0, w - g_z.fw);
  int y = Clamp(ny - Fit(ny + cy, h, y0, y1), 0, h - g_z.fh);
  g_z.x = Clamp(g_z.placed ? Slide(g_z.x, x, w - g_z.pw) : x, 0, w - g_z.fw);
  g_z.y = Clamp(g_z.placed ? Slide(g_z.y, y, h - g_z.ph) : y, 0, h - g_z.fh);
  g_z.nx = nx, g_z.ny = ny;
  g_z.pw = w, g_z.ph = h;
  g_z.placed = true;
}

void HdZoom_Frame(int *x, int *y, int *w, int *h) {
  *x = g_z.big ? g_z.x : 0, *y = g_z.big ? g_z.y : 0, *w = g_z.fw, *h = g_z.fh;
}

void HdZoom_FrameWorld(int *x, int *y, int *w, int *h) {
  *x = g_z.nx, *y = g_z.ny, *w = g_z.fw, *h = g_z.fh;
}

bool HdZoom_PictureWorld(int *x, int *y, int *w, int *h) {
  if (!g_z.big || !g_z.placed)
    return false;
  *x = g_z.nx - g_z.x, *y = g_z.ny - g_z.y, *w = g_z.w, *h = g_z.h;
  return true;
}

void HdZoom_SceneBegin(Ppu *ppu) {
  if (!g_z.big)
    return;
  g_z.scene = true;
  g_z.bias_x = g_render_bias_x, g_z.bias_y = g_render_bias_y;
  // the picture's 256 middle columns, as those of the frame
  int dx = (g_z.w - g_z.fw) / 2 - g_z.x, dy = -g_z.y;
  g_render_bias_x += dx, g_render_bias_y += dy;
  ppu->bgBiasX += dx, ppu->bgBiasY += dy;
  ppu->objBiasX += dx, ppu->objBiasY += dy;
}

void HdZoom_SceneEnd(Ppu *ppu) {
  if (!g_z.scene)
    return;
  int dx = g_render_bias_x - g_z.bias_x, dy = g_render_bias_y - g_z.bias_y;
  g_render_bias_x = g_z.bias_x, g_render_bias_y = g_z.bias_y;
  ppu->bgBiasX -= dx, ppu->bgBiasY -= dy;
  ppu->objBiasX -= dx, ppu->objBiasY -= dy;
  g_z.scene = false;
}

bool HdZoom_InScene(void) {
  return g_z.scene;
}

int HdZoom_Ext(const Ppu *ppu) {
  return g_z.scene ? (g_z.w - 256) / 2 : ppu->extraLeftRight;
}

// ---------------------------------------------------------------------------
// Pieces of the sprites

void HdZoom_StepBegin(void) {
  g_zoom_list->n = 0, g_zoom_list->area = BYTE(overworld_screen_index);
}

// In the copies all the sprites, in Link's area those that can stick out of
// the frame (or are out of it)
bool HdZoom_KeepSprite(int k, bool offscreen) {
  enum { kMargin = 32 };
  if (!g_zoom_rec || !g_view_valid || HdWorld_SpriteParked(k))
    return false;
  if (offscreen || g_hd_neighbor_tick)
    return true;
  int ext = g_zenv.ppu->extraLeftRight;
  int x = Sprite_GetX(k) - g_view_wx + ext, y = Sprite_GetY(k) - sprite_z[k] - g_view_wy;
  return x < kMargin || y < kMargin || x + 16 + kMargin > g_z.fw || y + 16 + kMargin > g_z.fh;
}

void HdZoom_AddPiece(int k, uint8 x, uint8 y, uint8 chr, uint8 flags, uint8 ext, bool real_f0) {
  if ((y == 0xf0 && !real_f0) || g_zoom_list->n >= kZoomMaxPieces)
    return;
  bool drawn = g_sprite_drawn_frame[k] == (frame_counter | 0x100);
  int sx = drawn ? g_sprite_drawn_x[k] : Sprite_GetX(k);
  int sy = drawn ? g_sprite_drawn_y[k] : Sprite_GetY(k) - sprite_z[k];
  // the low bytes are true, the rest is the turn nearest to the sprite
  ZoomPiece *p = &g_zoom_list->p[g_zoom_list->n++];
  p->x = (int16)(sx + (int8)(uint8)(x + BG2HOFS_copy2 - sx));
  p->y = (int16)(sy + (int8)(uint8)(y + BG2VOFS_copy2 - sy));
  p->chr = chr, p->flags = flags, p->big = (ext & 2) != 0, p->k = (uint8)k;
}
