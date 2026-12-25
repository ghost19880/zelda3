// 3:2 as on the GBA and 16:10 for the Steam Deck. The game draws its frame as
// always (3:2: 336 x 224, or 360 x 240 with extend_y); of it the window shows a
// part, enlarged (Config.view_w, view_h): in 3:2 the 240 x 160 pixels the GBA
// shows, in 16:10 320 x 200, a quarter of the 1280 x 800 of the Steam Deck.
// Texts and menus are laid out for the whole frame: they are drawn apart, at
// their usual size, over the enlarged part; the HUD is laid out on the width of
// the part and drawn in it, so that its pixels are as large as the game's.
//
// Where the GBA version keeps its view (from its code, and measured while
// walking): outdoors Link is 111 pixels from the left and about 68 from the
// top (61-71, it depends on the last exit or edge); in a room the view is 8
// pixels right of the SNES camera, and from top to bottom it has a camera of
// its own (g_room_view): still until Link walks past a row that depends on the
// entrance he came in by. Always inside the 256 x 224 of the SNES camera, so
// that it stops at the edges of areas and rooms as the GBA does. The 320 x 200
// view has the same middle; wider than the SNES camera, it has its middle
// column, as the wide screens.
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "hd_view.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "config.h"
#include "util.h"
#include "hd_fx.h"
#include "hd_hud.h"
#include "hd_trans.h"
#include "hd_world.h"
#include "hd_zoom.h"

enum {
  // Link's point from the middle of the view outdoors (on the GBA 111 and 68
  // from the corner)
  kOutLinkX = -9, kOutLinkY = -12,
  // Rows of the GBA screen, and those the SNES camera shows more than it
  kGbaRows = 160, kGbaLessRows = 224 - kGbaRows,
  // Link's row when the view of a room starts moving up: from an entrance,
  // and from a room above or below
  kEntranceLinkY = 75, kEdgeLinkY = 76,
  kLinksHouse = 0x104,
  kRecoverSpeed = 4,  // pixels a frame the view goes back with after a fall
  kNoHud = -0x7fff,  // no row of the HUD on this line
  kOpenFrames = 24,  // GAME OVER: frames to go to the whole frame
};

// Layer byte of a pixel of BG3 in the picture without the interface
#define kUiPixel 0xff000000u

extern int g_render_bias_x, g_render_bias_y;
extern int g_view_shift_x, g_view_shift_y;

static struct {
  bool on;
  bool has;               // prev and cur are of the scene shown
  int prev[2], cur[2];    // top left of the view, world pixels
  int cam[2];             // SNES camera cur was set with, as shown
  bool pass;              // in a passage from one screen to another
  float pass_at;          // place of the view inside the SNES one, on its axis
  int recover;            // rows still to go back after a fall
  uint8 frame;            // game frame of cur (HdFx_GameSteps)
  int open;               // 0 = the part, kOpenFrames = the whole frame
  int x, y, w, h;         // shown part of the frame
  int fw, fh, bri;
  int fade;               // opacity of the menu drawn (HdView_UiFade), 256 = full
  size_t cap;
  uint32 *bg3, *scene, *base, *pic, *ui, *crop;
  uint32 *kept_base, *kept_pic;  // HdView_KeepUi
  // zoomed out: the interface's picture and, with a part shown, the HUD's
  bool zoom, big;
  uint8 *frame_px;        // big: the picture, not copied into scene
  int frame_pitch;
  uint32 *hud, *hud_base;
} g_v;

bool HdView_Active(void) {
  return g_v.on;
}

static bool Wanted(Ppu *ppu) {
  if (HdZoom_On())
    return true;
  if (!g_config.view_w || ppu->extraLeftRight == 0 || ppu->mode == 7 || HdFx_EndingScene() ||
      !(ppu->renderFlags & kPpuRenderFlags_NewRenderer))
    return false;
  int mod = HdFx_SceneModule();
  // death: Link alone on the red and black screen too
  return mod == 7 || mod == 9 || mod == 11 || main_module_index == 18;
}

static bool Grow(int n) {
  if (g_v.cap >= (size_t)n)
    return true;
  uint32 **bufs[] = { &g_v.bg3, &g_v.scene, &g_v.base, &g_v.pic, &g_v.ui, &g_v.crop, &g_v.hud, &g_v.hud_base,
                      &g_v.kept_base, &g_v.kept_pic };
  g_v.cap = 0;
  for (int i = 0; i < countof(bufs); i++) {
    free(*bufs[i]);
    if (!(*bufs[i] = (uint32 *)malloc(n * sizeof(uint32))))
      return false;
  }
  g_v.cap = n;
  return true;
}

static int Clamp(int v, int lo, int hi) {
  return v < lo ? lo : v > hi ? hi : v;
}

static int LinkRow(void) {
  int z = (allow_scroll_z && link_z_coord != 0xffff) ? link_z_coord : 0;
  return (uint16)(link_y_coord - z);
}

// The GBA camera of a room goes from lo to hi: as the SNES one, but down to
// the last of its fewer rows. In Link's house it does not go up to the dark
// above the wall
static void RoomRange(int *lo, int *hi) {
  int q = quadrant_fullsize_y >> 1;
  *lo = room_bounds_y.v[q], *hi = room_bounds_y.v[q + 2] + kGbaLessRows;
  if (dungeon_room_index == kLinksHouse)
    *lo = IntMax(*lo, ((dungeon_room_index & 0x1f0) << 5) + 0x130);
}

// The camera where it stops after a walk of Link to row ly, for a SNES camera
// at cy
static int RoomRest(int ly, int cy) {
  int lo, hi, off = g_room_view.link_y ? g_room_view.link_y : kEdgeLinkY;
  int y = Clamp(ly - off - 1, cy, cy + kGbaLessRows);
  // (from room to room the range is already that of the new one)
  if (dungeon_room_index != kLinksHouse)
    return y;
  RoomRange(&lo, &hi);
  return IntMax(y, lo);
}

// The camera stays where it is as long as only Link moves; when the SNES one
// was moved (from room to room) it starts again from him, but a room at the
// same height on another floor keeps it
static void RoomSync(uint16 snes_y) {
  RoomView *v = &g_room_view;
  uint16 moved = snes_y - v->snes_y;
  if (!v->link_y || moved & 0x1ff)
    v->y = RoomRest(LinkRow(), BG2VOFS_copy2);
  else
    v->y += moved;
  if (!v->link_y)  // a game saved before this was kept
    v->link_y = kEdgeLinkY;
  v->snes_y = BG2VOFS_copy2;
}

void HdView_RoomEntrance(int i, bool start) {
  // Entrances of houses and caves where Link is 16 pixels lower
  static const uint8 kLower[] = {
    0x01, 0x0d, 0x0e, 0x0f, 0x10, 0x3c, 0x3e, 0x3f, 0x40, 0x44, 0x46, 0x49, 0x4b, 0x4c, 0x51,
    0x57, 0x58, 0x5c, 0x5d, 0x5e, 0x60, 0x63, 0x64, 0x65, 0x67, 0x6b, 0x6d, 0x6f, 0x71, 0x72,
  };
  RoomView *v = &g_room_view;
  // the new game starts in bed with the camera of entrance 0
  bool bed = i == 0 && (!start || !sram_progress_indicator);
  int off = kEntranceLinkY;
  if (bed)
    off = 92;
  else if (!start)
    off = i == 0x43 ? 88 : i == 0x59 ? 107 : memchr(kLower, i, sizeof(kLower)) ? 91 : off;
  v->link_y = off;
  // At the bottom of what the SNES shows, but for the bed, the top door of
  // room 0x103 and the fall to Ganon
  int cy = BG2VOFS_copy2;
  v->y = bed ? cy + 56 : start ? RoomRest(link_y_coord, cy) : i == 0x43 ? cy : i == 0x7b ? cy + 32 : cy + kGbaLessRows;
  v->snes_y = cy;
}

void HdView_RoomEdge(void) {
  g_room_view.link_y = kEdgeLinkY;
}

// Dungeon_HandleCamera with the point and the range of the GBA
void HdView_RoomWalk(uint16 snes_y) {
  RoomView *v = &g_room_view;
  RoomSync(snes_y);
  int lo, hi, ly = LinkRow(), vel = (int8)link_y_vel;
  RoomRange(&lo, &hi);
  for (int n = abs(vel); n; n--) {
    if (vel < 0 ? ly <= v->y + v->link_y && v->y > lo : ly >= v->y + v->link_y + 2 && v->y < hi)
      v->y += vel < 0 ? -1 : 1;
  }
}

void HdView_RoomCache(void) {
  RoomView *v = &g_room_view;
  if (!player_is_indoors)
    return;
  RoomSync(BG2VOFS_copy2);
  v->cached_link_y = v->link_y, v->cached_y = v->y;
}

// The SNES camera goes back in steps while Link is away: the view does the
// same, also after he is back when it has further to go
void HdView_RoomRecover(void) {
  RoomView *v = &g_room_view;
  if (!v->cached_link_y)
    return;
  g_v.recover += (int16)(v->y - v->cached_y);
  v->link_y = v->cached_link_y, v->y = v->cached_y;
  v->snes_y = BG2VOFS_copy2;
}

// Scroll from a room or an area to the next one: its axis and where the SNES
// camera stops
static bool Passage(int *axis, int *cam_end) {
  HdTransPlan plan;
  if (HdFx_RoomScroll() && Dungeon_TransitionPlan(&plan)) {
    *axis = plan.axis, *cam_end = plan.cam_end;
    return true;
  }
  if (main_module_index != 9 || submodule_index < 1 || submodule_index > 8)
    return false;
  int i = overworld_screen_transition & 3;
  *axis = i < 2, *cam_end = (&up_down_scroll_target)[i];
  return true;
}

// In a passage the view goes from the edge of the old screen to that of the
// new one along with the SNES camera, at the same pace. Kept on Link inside
// the SNES view, it stopped at his walk in the middle of the scroll
static void PassageStep(int *t, const int *cam, const int *room_for, bool fixed_x) {
  int axis, cam_end;
  if (!g_v.has || !Passage(&axis, &cam_end) || (axis == 0 && fixed_x)) {
    g_v.pass = false;
    return;
  }
  if (!g_v.pass)
    g_v.pass = true, g_v.pass_at = (float)(g_v.cur[axis] - g_v.cam[axis]);
  int d = cam[axis] - g_v.cam[axis], left = cam_end - g_v.cam[axis];
  if (d != 0) {
    float to = d > 0 ? 0.0f : (float)room_for[axis];
    g_v.pass_at += (to - g_v.pass_at) * (abs(d) >= abs(left) ? 1.0f : (float)abs(d) / abs(left));
  }
  t[axis] = cam[axis] + (int)floorf(g_v.pass_at + 0.5f);
}

// Where the view is in this game frame, as the GBA has it
static void Target(int *t) {
  int w = g_config.view_w, h = g_config.view_h;
  if (!w) {  // the whole frame (zoomed out)
    t[0] = t[1] = 0;
    return;
  }
  // Fall into a hole outdoors (module 17): the game has already put Link above
  // the place where he lands in the room, while the area darkens. The view
  // went up with him just before the change of scene
  if (main_module_index == 17 && HdFx_SceneModule() == 9 && g_v.has) {
    t[0] = g_v.cur[0], t[1] = g_v.cur[1];
    return;
  }
  int lx = link_x_coord + g_trans_link_dx, ly = LinkRow() + g_trans_link_dy;
  if (HdWorld_Active()) {
    // continuous world: its own view is around Link, with land on every side
    t[0] = lx - kOutLinkX - w / 2, t[1] = ly - kOutLinkY - h / 2;
    return;
  }
  // the SNES camera as shown: the fast transitions move it their way
  int cx = BG2HOFS_copy2 + g_view_shift_x, cy = BG2VOFS_copy2 + g_view_shift_y;
  int mod = HdFx_SceneModule();
  bool room = mod == 7 || (mod != 9 && mod != 11 && player_is_indoors);
  t[0] = room || w > 256 ? cx + (256 - w) / 2 : Clamp(lx - kOutLinkX - w / 2, cx, cx + 256 - w);
  int mid = ly - kOutLinkY;
  if (room) {
    // while Link goes up or down to another room the view goes with him
    bool moved = g_view_shift_y || g_trans_link_dy;
    if (!moved)
      RoomSync(BG2VOFS_copy2);
    g_v.recover -= Clamp(g_v.recover, -kRecoverSpeed, kRecoverSpeed);
    mid = (moved ? RoomRest(ly, cy) : g_room_view.y + g_v.recover) + kGbaRows / 2;
  }
  t[1] = Clamp(mid - h / 2, cy, cy + 224 - h);
  int cam[2] = { cx, cy }, room_for[2] = { 256 - w, 224 - h };
  PassageStep(t, cam, room_for, room || w > 256);
  g_v.cam[0] = cx, g_v.cam[1] = cy;
}

void HdView_BeforeRender(Ppu *ppu, int width, int height) {
  ppu->bg3Out = NULL;
  bool was = g_v.on;
  g_v.on = Wanted(ppu) && Grow(width * height);
  if (!g_v.on) {
    g_v.has = false, g_v.open = 0, g_v.recover = 0;
    return;
  }
  g_v.fw = width, g_v.fh = height;
  g_v.zoom = HdZoom_On(), g_v.big = HdZoom_Big();
  memset(g_v.bg3, 0, width * height * sizeof(uint32));
  ppu->bg3Out = (uint8 *)g_v.bg3;
  ppu->bg3OutOwner = ppu;
  for (int i = 0; i < countof(ppu->bg3OutHudTop); i++)
    ppu->bg3OutHudTop[i] = kNoHud;

  if (!was)
    g_v.frame = frame_counter;
  int steps = HdFx_GameSteps(&g_v.frame);
  if (!g_v.has || steps) {
    int t[2];
    Target(t);
    for (int i = 0; i < 2; i++) {
      g_v.prev[i] = g_v.has ? g_v.cur[i] : t[i];
      g_v.cur[i] = t[i];
    }
    g_v.has = true;
    // GAME OVER (7-9): letters and menu are laid out for the whole screen
    bool over = main_module_index == 18 && submodule_index >= 6 && submodule_index <= 9;
    g_v.open = over ? IntMin(g_v.open + steps, kOpenFrames) : 0;
  }

  // The map of a dungeon moves the camera, but under the modern one there is
  // the frame kept when it opened (HdInv_MapBackdrop): same part of it
  if (was && main_module_index == 14 && submodule_index == 3)
    return;
  if (!g_config.view_w) {
    g_v.x = g_v.y = 0, g_v.w = width, g_v.h = height;
    return;
  }

  // Between two game frames it moves with the scenery, rounded as it is
  // (ApplyRenderBias), so that Link stays still
  int pos[2], org[2] = { BG2HOFS_copy2 + g_render_bias_x - ppu->extraLeftRight, BG2VOFS_copy2 + g_render_bias_y };
  for (int i = 0; i < 2; i++) {
    int d = g_v.cur[i] - g_v.prev[i];
    pos[i] = g_v.cur[i];
    if (g_interp_alpha < 1.0f && abs(d) <= 24)
      pos[i] -= (int)floorf(d * (1.0f - g_interp_alpha) + 0.5f);
  }
  float o = HdFx_Smooth(0, kOpenFrames, (float)g_v.open);
  int vw = g_config.view_w, vh = g_config.view_h;
  if (g_v.zoom && !g_v.big) {  // still inside the frame: a larger part of it
    int h = IntMin((int)(HdZoom_Rows() + 0.5f), height), w = IntMin((h * vw + vh / 2) / vh, width);
    g_v.w = w, g_v.h = h;
    g_v.x = Clamp(pos[0] - org[0] + (vw - w) / 2, 0, width - w);
    g_v.y = Clamp(pos[1] - org[1] + (vh - h) / 2, 0, height - h);
    return;
  }
  g_v.w = vw + (int)((width - vw) * o + 0.5f);
  g_v.h = vh + (int)((height - vh) * o + 0.5f);
  g_v.x = Clamp((int)(Clamp(pos[0] - org[0], 0, width - vw) * (1 - o) + 0.5f), 0, width - g_v.w);
  g_v.y = Clamp((int)(Clamp(pos[1] - org[1], 0, height - vh) * (1 - o) + 0.5f), 0, height - g_v.h);
}

void HdView_RewindIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_v.has) F(g_v.prev) F(g_v.cur) F(g_v.cam) F(g_v.pass) F(g_v.pass_at)
  F(g_v.recover) F(g_v.frame) F(g_v.open)
#undef F
}

void HdView_AfterRender(Ppu *ppu, int bri) {
  ppu->bg3Out = NULL;
  g_v.bri = bri;
}

// Point of the window's picture -> point of the game's frame under it
static void ToScene(int *x, int *y) {
  if (!g_v.on)
    return;
  if (g_v.big) {
    int w, h;
    HdZoom_Size(&w, &h);
    *x = (*x * 2 + 1) * w / (2 * g_v.fw);
    *y = (*y * 2 + 1) * h / (2 * g_v.fh);
    return;
  }
  *x = g_v.x + (*x * 2 + 1) * g_v.w / (2 * g_v.fw);
  *y = g_v.y + (*y * 2 + 1) * g_v.h / (2 * g_v.fh);
}

void HdView_Rect(int *x, int *y, int *w, int *h) {
  *x = g_v.x, *y = g_v.y, *w = g_v.w, *h = g_v.h;
}

uint8 *HdView_Scene(int *pitch) {
  *pitch = g_v.big ? g_v.frame_pitch : g_v.fw * 4;
  return g_v.big ? g_v.frame_px : (uint8 *)g_v.scene;
}

void HdView_SceneSize(int *w, int *h) {
  *w = g_v.fw, *h = g_v.fh;
  if (g_v.big)
    HdZoom_Size(w, h);
}

static uint32 ScenePixel(int x, int y) {
  int pitch;
  const uint8 *p = HdView_Scene(&pitch);
  return HdFx_VeilPixel(((const uint32 *)(p + y * pitch))[x], x, y);
}

uint8 *HdView_Base(int *pitch) {
  *pitch = g_v.fw * 4;
  return (uint8 *)g_v.base;
}

// Brightness of the screen and dark outside the circle, which the HUD drawn
// after the PPU has to get too (x, y: point of the frame)
static uint32 HudShade(uint32 c, int x, int y, bool iris) {
  if (iris)
    c = HdFx_ScaleRgb(c, HdFx_IrisCover(x, y, g_v.fw, g_v.fh));
  return HdFx_DimRgb(c, g_v.bri);
}

// The HUD on out (part_w x part_h pixels, pitch in pixels), its pixels as
// large as the game's: the part shown of the frame or, zoomed out, a picture
// of its own
static void DrawHud(Ppu *ppu, bool iris, uint32 *out, int out_pitch, int part_w, int part_h) {
  // rows of the map: the HUD goes down with the START menu, in proportion
  int top = kNoHud;
  for (int y = 0; y < g_v.fh; y++)
    if (ppu->bg3OutHudTop[y] != kNoHud)
      top = top == kNoHud ? ppu->bg3OutHudTop[y] : IntMin(top, ppu->bg3OutHudTop[y]);
  // pieces from this column on stay on the right (GAME OVER, wider view)
  int right = !ppu->hudGba ? 152 : ppu->hudGbaCountersW > 96 ? 160 : 129, w = g_config.view_w;
  if (w > 256)  // magic, and the boxes or the counters, on the left
    right = !ppu->hudGba ? 110 : 150;
  for (int y = 0; top != kNoHud && y < g_v.fh; y++) {
    if (ppu->bg3OutHudTop[y] == kNoHud)
      continue;
    int dy = y - top + top * part_h / g_v.fh;
    if ((unsigned)dy >= (unsigned)part_h)
      continue;
    const uint32 *src = g_v.bg3 + y * g_v.fw + (g_v.fw - w) / 2;
    uint32 *dst = out + dy * out_pitch;
    for (int x = 0; x < w; x++) {
      int dx = x < right ? x : x + part_w - w;
      if (src[x] >> 24 == kPpuLayerHud)
        dst[dx] = HudShade(src[x], g_v.x + dx, g_v.y + dy, iris);
    }
  }
  HdHud_Draw((uint8 *)out, out_pitch * 4, part_w, part_h, 1);
}

// Zoomed out with a part of the frame shown: the HUD over the window's picture
// at the usual size of the part, then only what it drew
static void DrawHudApart(bool iris) {
  int w = g_config.view_w, h = g_config.view_h, sw, sh, ox = g_v.x, oy = g_v.y;
  HdView_SceneSize(&sw, &sh);
  if (g_v.big)
    ox = oy = 0;
  else
    sw = g_v.w, sh = g_v.h;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++)
      g_v.hud_base[y * w + x] = g_v.hud[y * w + x] =
          ScenePixel(ox + (x * 2 + 1) * sw / (2 * w), oy + (y * 2 + 1) * sh / (2 * h));
  DrawHud(g_zenv.ppu, iris, g_v.hud, w, w, h);
  for (int i = 0; i < w * h; i++)
    g_v.hud[i] = (g_v.hud[i] ^ g_v.hud_base[i]) & 0xffffff ? g_v.hud[i] | 0xff000000 : 0;
}

void HdView_DimHud(int keep) {
  int w, h;
  if (keep >= 256 || !HdView_Hud(&w, &h))
    return;
  for (int i = 0; i < w * h; i++) {
    uint32 c = g_v.hud[i];
    if (c)
      g_v.hud[i] = (c & 0xff000000) | ((c >> 16 & 255) * keep >> 8) << 16 |
                   ((c >> 8 & 255) * keep >> 8) << 8 | ((c & 255) * keep >> 8);
  }
}

const uint32 *HdView_Hud(int *w, int *h) {
  *w = g_config.view_w, *h = g_config.view_h;
  return g_v.on && g_v.zoom && g_config.view_w ? g_v.hud : NULL;
}

// Zoomed out with a larger picture the interface has one of its own
static void ApartCanvas(uint8 **canvas, int *canvas_pitch) {
  g_v.frame_px = *canvas, g_v.frame_pitch = *canvas_pitch;
  *canvas = (uint8 *)g_v.pic, *canvas_pitch = g_v.fw * 4;
}

void HdView_KeepUi(void) {
  if (!g_v.on)
    return;
  size_t n = (size_t)g_v.fw * g_v.fh * 4;
  memcpy(g_v.kept_base, g_v.base, n);
  if (g_v.big)
    memcpy(g_v.kept_pic, g_v.pic, n);
}

void HdView_ResumeUi(uint8 **canvas, int *canvas_pitch) {
  if (!g_v.on)
    return;
  size_t n = (size_t)g_v.fw * g_v.fh * 4;
  memcpy(g_v.base, g_v.kept_base, n);
  if (g_v.big) {
    ApartCanvas(canvas, canvas_pitch);
    memcpy(g_v.pic, g_v.kept_pic, n);
  }
}

void HdView_BeginUi(uint8 **canvas, int *canvas_pitch) {
  if (!g_v.on)
    return;
  uint8 *pixels = *canvas;
  int pitch = *canvas_pitch;
  int fw = g_v.fw, fh = g_v.fh;
  g_v.fade = 256;
  bool iris = HdFx_IrisCovering();
  if (g_v.big) {
    ApartCanvas(canvas, canvas_pitch);
    pixels = *canvas, pitch = *canvas_pitch;
  } else {
    for (int y = 0; y < fh; y++)
      memcpy(g_v.scene + y * fw, pixels + y * pitch, fw * 4);
  }
  bool hud_ui = g_v.zoom && !g_config.view_w;  // the HUD is laid out for the whole frame
  if (g_v.zoom && !hud_ui)
    DrawHudApart(iris);
  else if (!hud_ui)
    DrawHud(g_zenv.ppu, iris, g_v.scene + g_v.y * fw + g_v.x, fw, g_v.w, g_v.h);
  for (int y = 0; y < fh; y++) {
    uint32 *row = (uint32 *)(pixels + y * pitch), *base = g_v.base + y * fw;
    const uint32 *bg3 = g_v.bg3 + y * fw;
    bool hud = !hud_ui && g_zenv.ppu->bg3OutHudTop[y] != kNoHud;
    for (int x = 0; x < fw; x++) {
      int sx = x, sy = y;
      ToScene(&sx, &sy);
      // (the interface mixes with the scene as it will be shown)
      uint32 c = ScenePixel(sx, sy);
      row[x] = base[x] = c;
      if (hud || bg3[x] >> 24 != kPpuLayerHud)
        continue;
      row[x] = HudShade(bg3[x], g_v.big ? x : sx, g_v.big ? y : sy, iris);
      base[x] = kUiPixel | (~row[x] & 0xffffff);  // always taken by HdView_EndUi
    }
  }
  if (hud_ui)
    HdHud_Draw(pixels, pitch, fw, fh, 1);
  HdFx_DialogGlass(pixels, pitch, fw, fh);
}

// The band of the modern dialogues mixed over the pixel (PxBlend, hd_hud.c)
static bool IsBand(uint32 old, uint32 now) {
  for (int s = 0; s < 24; s += 8) {
    int want = ((old >> s & 255) * (256 - kHdTextBandAlpha) + (kHdTextBandColor >> s & 255) * kHdTextBandAlpha) >> 8;
    if (abs((int)(now >> s & 255) - want) > 1)
      return false;
  }
  return true;
}

void HdView_Cover(int x, int y, int w, int h) {
  if (!g_v.on)
    return;
  for (int yy = IntMax(y, 0); yy < IntMin(y + h, g_v.fh); yy++)
    for (int xx = IntMax(x, 0); xx < IntMin(x + w, g_v.fw); xx++)
      g_v.base[yy * g_v.fw + xx] |= kUiPixel;
}

void HdView_UiFade(float opacity) {
  g_v.fade = Clamp((int)(opacity * 256), 0, 256);
}

// What a menu of opacity fade put over b to make c, premultiplied: the part of
// b that it let through is left out, and the window's picture shows there. Its
// pieces lie one over the other, so a pixel can be less see-through than fade:
// the least opacity that makes c of b
static uint32 FadedUi(uint32 c, uint32 b, int fade) {
  int a = IntMin(fade, 255);
  for (int s = 0; s < 24; s += 8) {
    int cc = c >> s & 255, bb = b >> s & 255;
    if (cc < bb)
      a = IntMax(a, ((bb - cc) * 255 + bb - 1) / bb);
    else if (cc > bb)
      a = IntMax(a, ((cc - bb) * 255 + 254 - bb) / (255 - bb));
  }
  uint32 out = (uint32)a << 24;
  for (int s = 0; s < 24; s += 8)
    out |= (uint32)Clamp((int)(c >> s & 255) - (int)(b >> s & 255) * (255 - a) / 255, 0, a) << s;
  return out;
}

void HdView_EndUi(uint8 *pixels, int pitch) {
  if (!g_v.on)
    return;
  int fw = g_v.fw, fh = g_v.fh, n = fw * fh;
  for (int y = 0; y < fh && !g_v.big; y++)
    memcpy(g_v.pic + y * fw, pixels + y * pitch, fw * 4);
  uint32 band = (uint32)kHdTextBandAlpha << 24;
  for (int s = 0; s < 24; s += 8)
    band |= ((kHdTextBandColor >> s & 255) * kHdTextBandAlpha >> 8) << s;
  for (int i = 0; i < n; i++) {
    uint32 c = g_v.pic[i], b = g_v.base[i];
    // a pixel of the interface counts whatever its colour: darkened under the
    // options menu, the base can become as black as the panel drawn over it
    if (b >> 24 == kUiPixel >> 24)
      g_v.ui[i] = c | 0xff000000;
    else
      g_v.ui[i] = !((c ^ b) & 0xffffff) ? 0 : IsBand(b, c) ? band :
                  g_v.fade < 256 ? FadedUi(c, b, g_v.fade) : c | 0xff000000;
  }
  for (int y = 0; y < fh && !g_v.big; y++)
    memcpy(pixels + y * pitch, g_v.scene + y * fw, fw * 4);
}

const uint32 *HdView_Crop(const uint8 *pixels, int pitch) {
  if (!g_v.on || g_v.big)
    return NULL;
  for (int y = 0; y < g_v.h; y++)
    memcpy(g_v.crop + y * g_v.w, pixels + (g_v.y + y) * pitch + g_v.x * 4, g_v.w * 4);
  return g_v.crop;
}

const uint32 *HdView_Ui(void) {
  return g_v.on ? g_v.ui : NULL;
}

const uint32 *HdView_Frame(void) {
  return g_v.on ? g_v.pic : NULL;
}
