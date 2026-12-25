// Sharp Triforce (see hd_triforce.h).
//
// The game draws one polyhedron per frame (poly.c) into a 64x64 picture of
// sprite tiles at VRAM 0x5800, with the angles and the distance of that
// moment, and shows it with 16 sprites of 16x16 for each Triforce piece (the
// right one mirrored, ending.c AnimateSceneSprite_DrawTriangle). The crystal
// of the maidens (model 0) is the same picture shown with BG1 tiles
// (dungeon.c Module07_18_RescuedMaiden), added to the screen by colour math:
// the PPU marks those tiles (Ppu.hdMarkBg) as it does the sprites.
//
// Here:
// - the sprites showing that picture are found in the OAM and marked; the
//   PPU draws each line with and without them (Ppu.objHdMark), so the frame
//   has what is behind the Triforce and we learn, pixel by pixel, where the
//   Triforce shows and where something covers it (the title logo);
// - the same polyhedron is projected again with the angles it was drawn with
//   (g_poly_drawn) in floating point;
// - each face takes the colour it has in the game's picture (fades and colour
//   math included), and the overlay is drawn at the window's resolution with
//   antialiased edges (HdTri_Overlay, drawn by opengl.c over the shader).
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "hd_triforce.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "config.h"
#include "poly.h"
#include "hd_fx.h"
#include "hd_hud.h"
#include "snes/ppu.h"

bool g_hdtri_output;

enum {
  kTriMaxInst = 4,
  kTriMaxFaces = 8,
  kTriVramStart = 0x5800,  // where NMI_UpdateIRQGFX puts the picture
  kTriPicture = 64,
};

typedef struct TriInst {
  int x, y;      // top left of the 64x64 picture in the frame
  float dx, dy;  // moved to meet the others exactly (AlignAssembled)
  bool flip;     // mirrored (the right piece)
  int cg;        // where its palette starts in the CGRAM
  int x0, y0, x1, y1;  // frame pixels it covers
} TriInst;

static struct {
  bool on;
  bool plain;  // the game's Triforce stays: only its pixels marked as HUD
  bool bg;     // the crystal of the maidens: background tiles, not sprites
  int bg_pal;  // its palette the last time
  int n;
  TriInst inst[kTriMaxInst];
  int nf;
  int fn[kTriMaxFaces];                  // vertices of each visible face
  float fx[kTriMaxFaces][4], fy[kTriMaxFaces][4];  // in the picture
  float shade[kTriMaxFaces];             // colour index the game gives it, unrounded
  float lo_x, lo_y, hi_x, hi_y;          // the polyhedron's extent with the game's angles
  float align_k;                         // how much of AlignAssembled (EaseAngles)
  uint32 color[kTriMaxInst][kTriMaxFaces];      // as shown
  uint32 pal_rgb[kTriMaxInst][16];               // its sprite palette
  uint8 pic[kTriPicture][kTriPicture];           // the game's picture (colour indexes)
  int bri;
  int w, h;
  uint8 *pass1, *solid, *flags;
  size_t pass1_size, solid_size, flags_size;
  // what HdMenu_DrawUnder and HdMenu_Draw drew over the frame (HdTri_AfterMenu)
  bool menu_on;
  int mx0, my0, mx1, my1;
  uint32 *before;
  uint8 *menu;
  size_t before_size, menu_size;
  // under the options menu and the dimmed pause (HdTri_MenuDimBegin/End):
  // the game's darkening and blur, which the Triforce gets too
  bool staged;
  bool dimmed;  // between HdTri_MenuDimEnd and HdTri_AfterMenu: HdTri_MenuCover marks
  float keep, blur;
  float *acc;
  size_t acc_size;
  int pitch;
  uint32 *out;
  size_t out_size;
} g_tri;

static void *Grow(void *p, size_t *have, size_t need) {
  if (*have >= need)
    return p;
  void *q = realloc(p, need);
  if (q)
    *have = need;
  return q;
}

// The Triforce room (TriforceRoom_HandlePoly) and the intro straighten the
// spinning pieces at once when they are nearly upright: angles set to 0 from
// up to 25 and 24 steps away (about 35 degrees), a jump the 64x64 picture
// hides but the sharp one shows. Here the pieces go on turning from where
// they were and slow down until they stand upright, in kEaseFrames frames.
// The game is not changed: only the angles the sharp one is drawn with
enum { kEaseFrames = 20, kEaseMaxSteps = 40 };
static struct {
  bool prev_valid, on;
  uint8 pa, pb;     // the game's angles the frame before
  int n;            // frames since the straightening
  int upright;      // frames the game has kept the pieces upright
  int frame;        // frame_ctr_dbg of the last draw
  float a0, b0, ta, tb;
} g_ease;

// AlignAssembled only for pieces standing still and upright (or being
// straightened here): while they spin, their extents come within 2 pixels of
// meeting now and then, and the pieces would be moved on and off
enum { kUprightFrames = 4 };
static bool MayAlign(void) {
  return g_ease.on || g_ease.upright >= kUprightFrames;
}

// The angles to draw with (in steps of 1/256 of a turn) and how far the
// easing has gone (1: not easing)
static float EaseAngles(const PolyDrawn *d, float *a, float *b) {
  *a = d->a, *b = d->b;
  // game frames since the last draw (turbo: several; above 60 Hz also none)
  int steps = frame_ctr_dbg - g_ease.frame;
  steps = steps < 0 ? 1 : IntMin(steps, kEaseFrames);
  g_ease.frame = frame_ctr_dbg;
  if (d->model != 1) {
    g_ease.prev_valid = g_ease.on = false, g_ease.upright = 0;
    return 1;
  }
  // shown already upright (a saved state loaded): nothing to wait for
  if (d->a == 0 && (d->b & 127) == 0)
    g_ease.upright = g_ease.prev_valid ? IntMin(g_ease.upright + steps, kUprightFrames) : kUprightFrames;
  else
    g_ease.upright = 0;
  if (d->a != 0 || d->b != 0) {
    g_ease.on = false;
  } else if (!g_ease.on && g_ease.prev_valid && (g_ease.pa | g_ease.pb)) {
    // upright again: the next whole turn of the tilt, the next half turn of
    // the spin (the pieces look the same turned by half a turn)
    float ta = g_ease.pa >= 128 ? 256 : 0, tb = (float)((g_ease.pb + 127) & ~127);
    if (fabsf(ta - g_ease.pa) <= kEaseMaxSteps && tb - g_ease.pb <= kEaseMaxSteps) {
      g_ease.on = true, g_ease.n = 0;
      g_ease.a0 = g_ease.pa, g_ease.b0 = g_ease.pb, g_ease.ta = ta, g_ease.tb = tb;
    }
  }
  g_ease.prev_valid = true, g_ease.pa = d->a, g_ease.pb = d->b;
  if (!g_ease.on)
    return 1;
  // slowing down evenly: it starts at about the speed the game turned them
  g_ease.n += steps;
  float t = (float)g_ease.n / kEaseFrames;
  if (t >= 1)
    t = 1, g_ease.on = false;
  float e = 1 - (1 - t) * (1 - t);
  *a = g_ease.a0 + (g_ease.ta - g_ease.a0) * e;
  *b = g_ease.b0 + (g_ease.tb - g_ease.b0) * e;
  return e;
}

// The polyhedron's vertices in the picture with angles a, b (steps)
static int ProjectVertices(const PolyDrawn *d, const int8 *vtx, int nv, float a, float b,
                           float px[8], float py[8]) {
  a *= 6.2831853f / 256, b *= 6.2831853f / 256;
  float sa = sinf(a), ca = cosf(a), sb = sinf(b), cb = cosf(b);
  int n = nv < 8 ? nv : 8;
  for (int j = 0; j < n; j++) {
    // as Polyhedral_OperateRotation: x and z swapped
    float x = vtx[j * 3 + 2], y = vtx[j * 3 + 1], z = vtx[j * 3 + 0];
    float f0 = 64 * (cb * z - sb * x);
    float f1 = 64 * (sb * sa * z + ca * y + cb * sa * x);
    float f2 = 64 * (sb * ca * z - sa * y + cb * ca * x) / 256 + d->depth;
    if (f2 < 1)
      f2 = 1;
    px[j] = d->base_x + f0 / f2 + 0.5f;
    py[j] = d->base_y - f1 / f2 + 0.5f;
  }
  return n;
}

// The visible faces of the polyhedron as the game drew it (Poly_RunFrame),
// in floating point. Vertex v of the game lands on pixel v: its centre is
// at v + 0.5
static void ProjectPolyhedron(void) {
  const PolyDrawn *d = &g_poly_drawn;
  const int8 *vtx;
  const uint8 *poly;
  int nv, np;
  Poly_GetModel(d->model, &vtx, &nv, &poly, &np);
  float a, b;
  g_tri.align_k = EaseAngles(d, &a, &b);
  float px[8], py[8];
  // the extent of the polyhedron as the game has it, to put the pieces
  // together (AlignAssembled), and the one drawn
  int n = ProjectVertices(d, vtx, nv, d->a, d->b, px, py);
  g_tri.lo_x = g_tri.lo_y = 1e9f, g_tri.hi_x = g_tri.hi_y = -1e9f;
  for (int j = 0; j < n; j++) {
    g_tri.lo_x = fminf(g_tri.lo_x, px[j]), g_tri.hi_x = fmaxf(g_tri.hi_x, px[j]);
    g_tri.lo_y = fminf(g_tri.lo_y, py[j]), g_tri.hi_y = fmaxf(g_tri.hi_y, py[j]);
  }
  if (g_tri.align_k < 1)
    ProjectVertices(d, vtx, nv, a, b, px, py);
  int shade = d->model ? d->config1 >> 5 : 0;  // Polyhedral_SetForegroundColor
  g_tri.nf = 0;
  for (int f = 0; f < np && g_tri.nf < kTriMaxFaces; f++) {
    int n = *poly++;
    const uint8 *idx = poly;
    poly += n + 1;
    if (n < 3 || n > 4)
      continue;
    float x0 = px[idx[0]], y0 = py[idx[0]], x1 = px[idx[1]], y1 = py[idx[1]];
    float x2 = px[idx[2]], y2 = py[idx[2]];
    // Polyhedral_CalculateCrossProduct: only faces turned to the screen
    float cross = (x1 - x0) * (y2 - y1) - (x2 - x1) * (y1 - y0);
    if (cross <= 0)
      continue;
    int k = g_tri.nf++;
    g_tri.fn[k] = n;
    for (int i = 0; i < n; i++)
      g_tri.fx[k][i] = px[idx[i]], g_tri.fy[k][i] = py[idx[i]];
    // Polyhedral_SetForegroundColor: the game rounds it down to one of the 7
    // shades of the palette, and the face jumps between them while it turns;
    // here it goes smoothly from the middle of one to the middle of the next
    float s = cross * (float)(2 << shade) / 256 - 0.5f;
    g_tri.shade[k] = s < 1 ? 1 : s > 7 ? 7 : s;
  }
}

// How much of a pixel of size 1 / scale around point (x, y) of the picture
// face f covers (0-1): each edge takes away what lies beyond it, so a face
// seen edge-on covers nothing
static float FaceCoverage(int f, float x, float y, int scale) {
  int n = g_tri.fn[f];
  float cov = 1;
  for (int i = 0; i < n; i++) {
    int j = i + 1 == n ? 0 : i + 1;
    float ex = g_tri.fx[f][j] - g_tri.fx[f][i], ey = g_tri.fy[f][j] - g_tri.fy[f][i];
    float len = sqrtf(ex * ex + ey * ey);
    if (len < 1e-4f)
      continue;
    float d = -((x - g_tri.fx[f][i]) * ey - (y - g_tri.fy[f][i]) * ex) / len * scale + 0.5f;
    if (d < 1)
      cov -= 1 - (d < 0 ? 0 : d);
  }
  return cov;
}

// The Triforce put together (intro title, Link holding it, credits): the game
// places the three pieces at whole pixels and turns the right one over pixel
// by pixel, so they meet only roughly (in the Triforce room 6 pixels on one
// side and 8 on the other). When the pieces are within 2 pixels of meeting,
// they are moved to meet exactly: the bottom ones under the top one, by half
// its width to each side. lo/hi: the extent of the polyhedron in the picture
static void AlignAssembled(float lo_x, float lo_y, float hi_x, float hi_y) {
  for (int k = 0; k < g_tri.n; k++)
    g_tri.inst[k].dx = g_tri.inst[k].dy = 0;
  if (g_tri.n != 3)
    return;
  int t = 0;
  for (int k = 1; k < 3; k++)
    if (g_tri.inst[k].y < g_tri.inst[t].y)
      t = k;
  int l = (t + 1) % 3, r = (t + 2) % 3;
  if (g_tri.inst[l].x > g_tri.inst[r].x)
    l ^= r, r ^= l, l ^= r;
  // where each piece's extent starts in the frame
  float bx[3], by[3];
  for (int k = 0; k < 3; k++) {
    const TriInst *in = &g_tri.inst[k];
    bx[k] = in->x + (in->flip ? kTriPicture - hi_x : lo_x), by[k] = in->y + lo_y;
  }
  float w = hi_x - lo_x, h = hi_y - lo_y;
  float want_lx = bx[t] - w / 2, want_rx = bx[t] + w / 2, want_y = by[t] + h;
  if (fabsf(bx[l] - want_lx) > 2 || fabsf(bx[r] - want_rx) > 2 ||
      fabsf(by[l] - want_y) > 2 || fabsf(by[r] - want_y) > 2)
    return;
  g_tri.inst[l].dx = want_lx - bx[l], g_tri.inst[l].dy = want_y - by[l];
  g_tri.inst[r].dx = want_rx - bx[r], g_tri.inst[r].dy = want_y - by[r];
}

// The sprites showing the game's picture (the Triforce pieces), grouped by
// piece and marked
static void FindSprites(Ppu *ppu) {
  int ext = ppu->extraLeftRight;
  int bottom = (ppu->renderFlags & kPpuRenderFlags_Height240) ? 240 : 224;
  for (int i = 0; i < 128; i++) {
    uint16 o0 = ppu->oam[i * 2], o1 = ppu->oam[i * 2 + 1];
    int yy = o0 >> 8;
    int high = ppu->oam[0x100 + (i >> 3)] >> ((i & 7) * 2) & 3;
    if (!(high & 2) || (o1 & 0x8000) || (yy == 0xf0 && !(ppu->objYValid && ppu->objShowF0[i])))
      continue;  // the picture is shown with 16x16 sprites, not flipped up
    int adr = (((o1 & 0x100) ? ppu->objTileAdr2 : ppu->objTileAdr1) + (o1 & 0xff) * 16) & 0x7fff;
    int t = (adr - kTriVramStart) >> 4;
    if (adr < kTriVramStart || t >= 64 || (t & 1) || (t & 0x10))
      continue;
    // tile t of the picture: column t & 7, row (t >> 4 & 3) + (t >> 3 & 1) * 4
    int img_x = (t & 7) * 8, img_y = ((t >> 4 & 3) + (t >> 3 & 1) * 4) * 8;
    int x = (o0 & 0xff) + (high & 1) * 256;
    if (ppu->objXValid)
      x = ppu->objX[i];
    else
      x -= (x >= 256 + ext) * 512;
    x += ext - ppu->objBiasX;
    int y = (ppu->objYValid ? ppu->objY[i] : yy >= bottom ? yy - 256 : yy) - ppu->objBiasY;
    bool flip = (o1 & 0x4000) != 0;
    int ox = flip ? x - (kTriPicture - 16 - img_x) : x - img_x, oy = y - img_y;
    int k = 0;
    while (k < g_tri.n && !(g_tri.inst[k].x == ox && g_tri.inst[k].y == oy && g_tri.inst[k].flip == flip))
      k++;
    if (k == g_tri.n) {
      if (k == kTriMaxInst)
        continue;
      TriInst *in = &g_tri.inst[g_tri.n++];
      in->x = ox, in->y = oy, in->flip = flip, in->cg = 0x80 + (o1 >> 9 & 7) * 16;
    }
    ppu->objHdMark[i] = 1;
  }
}

// Where the pieces go in the frame, once they are all known
static void PlaceInstances(void) {
  // the extent of the polyhedron in the picture (not mirrored)
  float lo_x = 1e9f, lo_y = 1e9f, hi_x = -1e9f, hi_y = -1e9f;
  for (int f = 0; f < g_tri.nf; f++)
    for (int i = 0; i < g_tri.fn[f]; i++) {
      lo_x = fminf(lo_x, g_tri.fx[f][i]), hi_x = fmaxf(hi_x, g_tri.fx[f][i]);
      lo_y = fminf(lo_y, g_tri.fy[f][i]), hi_y = fmaxf(hi_y, g_tri.fy[f][i]);
    }
  if (g_tri.nf == 0)
    lo_x = lo_y = hi_x = hi_y = kTriPicture / 2;
  // while the pieces straighten (EaseAngles) they are put together as they
  // will stand, a little more each frame
  if (!MayAlign()) {
    for (int k = 0; k < g_tri.n; k++)
      g_tri.inst[k].dx = g_tri.inst[k].dy = 0;
  } else if (g_tri.align_k < 1) {
    AlignAssembled(g_tri.lo_x, g_tri.lo_y, g_tri.hi_x, g_tri.hi_y);
    for (int k = 0; k < g_tri.n; k++)
      g_tri.inst[k].dx *= g_tri.align_k, g_tri.inst[k].dy *= g_tri.align_k;
  } else {
    AlignAssembled(lo_x, lo_y, hi_x, hi_y);
  }
  // the frame pixels each piece covers (one more around for the soft edges)
  for (int k = 0; k < g_tri.n; k++) {
    TriInst *in = &g_tri.inst[k];
    float l = in->flip ? kTriPicture - hi_x : lo_x, r = in->flip ? kTriPicture - lo_x : hi_x;
    in->x0 = (int)floorf(in->x + in->dx + l) - 1, in->x1 = (int)ceilf(in->x + in->dx + r) + 1;
    in->y0 = (int)floorf(in->y + in->dy + lo_y) - 1, in->y1 = (int)ceilf(in->y + in->dy + hi_y) + 1;
  }
}

void HdTri_BeforeRender(Ppu *ppu, int frame_w, int frame_h) {
  memset(ppu->objHdMark, 0, sizeof(ppu->objHdMark));
  ppu->hdMarkPass1 = ppu->hdMarkSolid = NULL, ppu->hdMarkHide = false, ppu->hdMarkBg = 0;
  g_tri.on = false, g_tri.n = 0, g_tri.menu_on = false;
  // a polyhedron being drawn (the Triforce of intro, Triforce room and
  // credits, the crystal of the maidens), with the PPU drawing the frame at
  // its size. While the sword comes down and the title waits for the player
  // (Intro_SwordComingDown, Intro_WaitPlayer, and the first frame of
  // Intro_FadeInBg between them) and while the title fades out to the
  // attract mode (Attract_Fade) the game stops drawing it and leaves its
  // last picture, upright, on the screen: the sharp one stays too, taken
  // from RAM after loading a saved state there
  bool intro_still = (main_module_index == 0 && submodule_index >= 6 && submodule_index <= 8) ||
                     (main_module_index == 20 && attract_state == 0);
  if (intro_still && !g_poly_drawn.valid) {
    PolyDrawn *d = &g_poly_drawn;
    d->model = poly_which_model, d->a = poly_a, d->b = poly_b, d->depth = poly_var1;
    d->base_x = poly_base_x, d->base_y = poly_base_y, d->config1 = poly_config1, d->valid = true;
  }
  if (!g_poly_drawn.valid || g_poly_drawn.model > 1 || !(is_nmi_thread_active || intro_still) ||
      !(ppu->renderFlags & kPpuRenderFlags_NewRenderer) ||
      PpuGetCurrentRenderScale(ppu, ppu->renderFlags) != 1)
    return;
  // without the sharp one the game's picture stays, only found (HdTri_AfterRender)
  g_tri.plain = !g_config.sharp_triforce || !g_hdtri_output;
  g_tri.bg = g_poly_drawn.model == 0;
  if (g_tri.bg) {
    // the crystal: BG1 shows the picture with its tiles (dungeon.c
    // Module07_18_RescuedMaiden), found line by line (PpuHdMarkBgLine)
    int adr = kTriVramStart - ppu->bgLayer[0].tileAdr;
    if (ppu->mode != 1 || adr < 0 || (adr & 15) || (adr >> 4) > 0x3ff - 63)
      return;
    ppu->hdMarkBgTile = adr >> 4, ppu->hdMarkBgFound = false;
    if (g_tri.bg_pal == 0)
      g_tri.bg_pal = 7;
    TriInst *in = &g_tri.inst[g_tri.n++];
    memset(in, 0, sizeof(*in));
    in->cg = g_tri.bg_pal * 16;
  } else if (ppu->objSize == 0) {
    FindSprites(ppu);
  }
  if (g_tri.n == 0)
    return;
  ProjectPolyhedron();
  g_tri.w = frame_w, g_tri.h = frame_h;
  g_tri.pitch = (int)ppu->renderPitch;
  g_tri.pass1 = Grow(g_tri.pass1, &g_tri.pass1_size, (size_t)g_tri.pitch * frame_h);
  g_tri.solid = Grow(g_tri.solid, &g_tri.solid_size, (size_t)g_tri.pitch * frame_h);
  g_tri.flags = Grow(g_tri.flags, &g_tri.flags_size, (size_t)frame_w * frame_h);
  if (g_tri.pass1_size < (size_t)g_tri.pitch * frame_h || g_tri.solid_size < (size_t)g_tri.pitch * frame_h ||
      g_tri.flags_size < (size_t)frame_w * frame_h) {
    memset(ppu->objHdMark, 0, sizeof(ppu->objHdMark));
    g_tri.n = 0;
    return;
  }
  memset(g_tri.flags, 0, (size_t)frame_w * frame_h);
  ppu->hdMarkPass1 = g_tri.pass1;
  ppu->hdMarkFlags = g_tri.flags;
  ppu->hdMarkStride = frame_w;
  ppu->hdMarkKeep = g_tri.plain;
  ppu->hdMarkBg = g_tri.bg;  // BG1
  if (g_tri.plain)
    return;
  // the pieces drawn again as full squares: what is in front of them also
  // where the game's picture has no pixel (the sharp edges go past it), in
  // their brightest colour, that the things behind them hardly have
  ppu->hdMarkSolid = g_tri.solid;
  int best = -1;
  for (int i = 1; i < 16; i++) {
    uint16 c = ppu->cgram[g_tri.inst[0].cg + i];
    int lum = (c & 31) + (c >> 5 & 31) + (c >> 10 & 31);
    if (lum > best)
      best = lum, ppu->hdMarkFillIndex = i;
  }
}

// 1: the game's picture shows there, 2: it is covered there (PpuHdMarkFlags)
static uint8 FlagAt(int x, int y) {
  return ((unsigned)x < (unsigned)g_tri.w && (unsigned)y < (unsigned)g_tri.h ? g_tri.flags[y * g_tri.w + x] : 0) & 3;
}

// What was drawn over the frame after the game (HdTri_AfterMenu): 0 nothing,
// 1 the translucent band of the modern dialogues, 2 something opaque, 3
// something opaque drawn after the darkening and blur of the options menu
// (HdTri_MenuDimmed), not blurred with the Triforce
static uint8 MenuAt(int x, int y) {
  if (!g_tri.menu_on || x < g_tri.mx0 || x >= g_tri.mx1 || y < g_tri.my0 || y >= g_tri.my1)
    return 0;
  return g_tri.menu[(y - g_tri.my0) * (g_tri.mx1 - g_tri.mx0) + x - g_tri.mx0];
}

// frame pixels around the pieces reached by the blur of the options menu
// (two passes of radius 3 each way, hd_fx.c BlurRect)
enum { kTriBlurPad = 7 };

static void Bounds(int *x0, int *y0, int *x1, int *y1) {
  *x0 = g_tri.w, *y0 = g_tri.h, *x1 = 0, *y1 = 0;
  for (int k = 0; k < g_tri.n; k++) {
    *x0 = IntMin(*x0, g_tri.inst[k].x0), *y0 = IntMin(*y0, g_tri.inst[k].y0);
    *x1 = IntMax(*x1, g_tri.inst[k].x1), *y1 = IntMax(*y1, g_tri.inst[k].y1);
  }
  *x0 = IntMax(*x0 - kTriBlurPad, 0), *y0 = IntMax(*y0 - kTriBlurPad, 0);
  *x1 = IntMin(*x1 + kTriBlurPad, g_tri.w), *y1 = IntMin(*y1 + kTriBlurPad, g_tri.h);
}

static void MenuSnapshot(const uint8 *pixels, int pitch) {
  int w = g_tri.mx1 - g_tri.mx0, h = g_tri.my1 - g_tri.my0;
  for (int y = 0; y < h; y++)
    memcpy(g_tri.before + y * w, pixels + (g_tri.my0 + y) * pitch + g_tri.mx0 * 4, w * 4);
}

bool HdTri_Shown(void) {
  return g_tri.on && g_tri.n > 0;
}

void HdTri_BeforeMenu(const uint8 *pixels, int pitch) {
  g_tri.menu_on = false, g_tri.staged = false, g_tri.dimmed = false;
  g_tri.keep = 1.0f, g_tri.blur = 0.0f;
  if (!g_tri.on || g_tri.n == 0)
    return;
  Bounds(&g_tri.mx0, &g_tri.my0, &g_tri.mx1, &g_tri.my1);
  int w = g_tri.mx1 - g_tri.mx0, h = g_tri.my1 - g_tri.my0;
  if (w <= 0 || h <= 0)
    return;
  size_t need = (size_t)w * h * 4;
  g_tri.before = Grow(g_tri.before, &g_tri.before_size, need);
  g_tri.menu = Grow(g_tri.menu, &g_tri.menu_size, (size_t)w * h);
  if (g_tri.before_size < need || g_tri.menu_size < (size_t)w * h)
    return;
  MenuSnapshot(pixels, pitch);
  g_tri.menu_on = true;
}

// What texts, HUD and item menu drew over the game (1 or 2)
static void FindDrawn(const uint8 *pixels, int pitch) {
  int w = g_tri.mx1 - g_tri.mx0, h = g_tri.my1 - g_tri.my0;
  for (int y = 0; y < h; y++) {
    const uint32 *row = (const uint32 *)(pixels + (g_tri.my0 + y) * pitch) + g_tri.mx0;
    for (int x = 0; x < w; x++) {
      uint32 old = g_tri.before[y * w + x], now = row[x];
      uint8 m = 0;
      if ((old ^ now) & 0xffffff) {
        // the band: the old pixel mixed with its colour (PxBlend)
        m = 1;
        for (int s = 0; s < 24; s += 8) {
          int want = ((old >> s & 255) * (256 - kHdTextBandAlpha) + (kHdTextBandColor >> s & 255) * kHdTextBandAlpha) >> 8;
          if (abs((int)(now >> s & 255) - want) > 1)
            m = 2;
        }
      }
      g_tri.menu[y * w + x] = m;
    }
  }
}

void HdTri_MenuDimBegin(const uint8 *pixels, int pitch) {
  if (!g_tri.menu_on || g_tri.staged)
    return;
  FindDrawn(pixels, pitch);
  g_tri.staged = true;
}

void HdTri_MenuDimEnd(const uint8 *pixels, int pitch, float keep, float blur) {
  if (!g_tri.menu_on || !g_tri.staged)
    return;
  g_tri.keep = keep, g_tri.blur = blur;
  MenuSnapshot(pixels, pitch);
  g_tri.dimmed = true;
}

void HdTri_MenuCover(int x, int y, int w, int h) {
  if (!g_tri.dimmed || x >= g_tri.mx1 || y >= g_tri.my1 || x + w <= g_tri.mx0 || y + h <= g_tri.my0)
    return;
  int mw = g_tri.mx1 - g_tri.mx0;
  for (int yy = IntMax(y, g_tri.my0); yy < IntMin(y + h, g_tri.my1); yy++)
    for (int xx = IntMax(x, g_tri.mx0); xx < IntMin(x + w, g_tri.mx1); xx++)
      g_tri.menu[(yy - g_tri.my0) * mw + xx - g_tri.mx0] = 3;
}

void HdTri_AfterMenu(const uint8 *pixels, int pitch) {
  g_tri.dimmed = false;
  if (!g_tri.menu_on)
    return;
  if (!g_tri.staged) {
    FindDrawn(pixels, pitch);
    return;
  }
  // after the darkening: anything that changed is the options menu, besides
  // what it reported drawing (HdTri_MenuCover): the same pixel as before can
  // be drawn there (the black of the maidens' scene, layer HUD as the menu)
  int w = g_tri.mx1 - g_tri.mx0, h = g_tri.my1 - g_tri.my0;
  for (int y = 0; y < h; y++) {
    const uint32 *row = (const uint32 *)(pixels + (g_tri.my0 + y) * pitch) + g_tri.mx0;
    for (int x = 0; x < w; x++)
      if (g_tri.before[y * w + x] != row[x])
        g_tri.menu[y * w + x] = 3;
  }
}

// Something in front of the pieces there, picture or not
static bool CoveredAt(int x, int y) {
  return (unsigned)x < (unsigned)g_tri.w && (unsigned)y < (unsigned)g_tri.h && (g_tri.flags[y * g_tri.w + x] & 4);
}

void HdTri_AfterRender(Ppu *ppu) {
  if (!ppu->hdMarkPass1)
    return;
  ppu->hdMarkPass1 = ppu->hdMarkSolid = NULL, ppu->hdMarkHide = ppu->hdMarkKeep = false;
  ppu->hdMarkBg = 0;
  if (g_tri.bg) {
    // the crystal where the PPU found it (PpuHdMarkBgLine)
    if (!ppu->hdMarkBgFound)
      g_tri.n = 0;
    g_tri.inst[0].x = ppu->hdMarkBgX, g_tri.inst[0].y = ppu->hdMarkBgY;
    g_tri.bg_pal = ppu->hdMarkBgPal;
    g_tri.inst[0].cg = g_tri.bg_pal * 16;
  }
  if (g_tri.plain) {
    // the game's Triforce: its pixels as the HUD's for the shader, which
    // leaves them as they are (no soft shadows of the dark around it on it,
    // as the sharp one drawn after the shader)
    for (int y = 0; y < g_tri.h; y++) {
      uint32 *row = (uint32 *)(ppu->renderBuffer + y * ppu->renderPitch);
      const uint8 *f = g_tri.flags + y * g_tri.w;
      for (int x = 0; x < g_tri.w; x++)
        if ((f[x] & 3) == 1)
          row[x] = (row[x] & 0xffffff) | (uint32)kPpuLayerHud << 24;
    }
    g_tri.n = 0;
    return;
  }
  if (g_tri.n == 0)
    return;
  PlaceInstances();
  int bri = g_hd_screen_bri;
  // the colour of each face: between the two shades of the sprite palette
  // (1 dark to 7 light) around its unrounded index, so it changes smoothly
  // while it turns. Palette fades come with the palette; what is mixed over
  // it in the game (fades by colour math, curtains, logo) comes per pixel
  // with LogoDelta
  for (int k = 0; k < g_tri.n; k++) {
    const uint16 *pal = ppu->cgram + g_tri.inst[k].cg;
    for (int f = 0; f < g_tri.nf; f++) {
      int i = (int)g_tri.shade[f];
      float t = g_tri.shade[f] - i;
      uint32 c0 = HdFx_Bgr15ToRgb(pal[i]), c1 = HdFx_Bgr15ToRgb(pal[IntMin(i + 1, 7)]), c = 0;
      for (int s = 0; s < 24; s += 8)
        c |= (uint32)((c0 >> s & 255) * (1 - t) + (c1 >> s & 255) * t + 0.5f) << s;
      // the frame is dimmed after the PPU (ZeldaDrawPpuFrame, bri_post)
      g_tri.color[k][f] = bri < 15 ? HdFx_DimRgb(c, bri) & 0xffffff : c;
    }
  }
  for (int k = 0; k < g_tri.n; k++)
    for (int i = 0; i < 16; i++)
      g_tri.pal_rgb[k][i] = HdFx_Bgr15ToRgb(ppu->cgram[g_tri.inst[k].cg + i]);
  // the game's picture, as NMI_UpdateIRQGFX put it in VRAM: tile t has column
  // t & 7 and row (t >> 4 & 3) + (t >> 3 & 1) * 4, 4 bits per pixel
  for (int py = 0; py < kTriPicture; py++)
    for (int px = 0; px < kTriPicture; px++) {
      int col = px >> 3, rw = py >> 3;
      int t = col + ((rw & 3) << 4) + ((rw >> 2) << 3);
      const uint16 *tile = ppu->vram + ((kTriVramStart + t * 16) & 0x7fff);
      uint16 p01 = tile[py & 7], p23 = tile[8 + (py & 7)];
      int bit = 7 - (px & 7);
      g_tri.pic[py][px] = (p01 >> bit & 1) | (p01 >> (bit + 8) & 1) << 1 |
                          (p23 >> bit & 1) << 2 | (p23 >> (bit + 8) & 1) << 3;
    }
  g_tri.bri = bri;
  g_tri.on = true;
}

// What frame pixel x, y adds in the game to the Triforce of piece k under it
// (the title logo fading in over it, by colour math): the pixel shown less
// the pixel of the game's picture, per channel. False where the picture has
// no pixel of piece k
static bool LogoDelta(int k, int x, int y, int d[3]) {
  const TriInst *in = &g_tri.inst[k];
  int gx = x - in->x, gy = y - in->y;
  if (in->flip)
    gx = kTriPicture - 1 - gx;
  if ((unsigned)gx >= kTriPicture || (unsigned)gy >= kTriPicture || !g_tri.pic[gy][gx])
    return false;
  uint32 shown = ((const uint32 *)(g_tri.pass1 + y * g_tri.pitch))[x];
  uint32 own = g_tri.pal_rgb[k][g_tri.pic[gy][gx]];
  if (g_tri.bri < 15)
    shown = HdFx_DimRgb(shown, g_tri.bri), own = HdFx_DimRgb(own, g_tri.bri);
  for (int i = 0; i < 3; i++)
    d[i] = (int)(shown >> (16 - 8 * i) & 255) - (int)(own >> (16 - 8 * i) & 255);
  return true;
}

// One box pass of radius r over n values of 4 channels, stride apart
// (outside: transparent), through line
static void TriBoxPass(float *p, int n, int stride, int r, float *line) {
  for (int i = 0; i < n; i++)
    memcpy(line + i * 4, p + (size_t)i * stride * 4, 16);
  float s[4] = { 0, 0, 0, 0 }, norm = 1.0f / (2 * r + 1);
  for (int i = 0; i < r && i < n; i++)
    for (int c = 0; c < 4; c++)
      s[c] += line[i * 4 + c];
  for (int i = 0; i < n; i++) {
    if (i + r < n)
      for (int c = 0; c < 4; c++)
        s[c] += line[(i + r) * 4 + c];
    if (i - r - 1 >= 0)
      for (int c = 0; c < 4; c++)
        s[c] -= line[(i - r - 1) * 4 + c];
    for (int c = 0; c < 4; c++)
      p[(size_t)i * stride * 4 + c] = s[c] * norm;
  }
}

// The overlay as the game under the options menu (HdFx_MenuBlur,
// HdFx_BlurAll): mixed by g_tri.blur with itself blurred by two passes of
// radius 3 frame pixels each way
static void TriBlurOut(int ow, int oh, int scale) {
  size_t n = (size_t)ow * oh;
  size_t need = (n * 4 + (size_t)IntMax(ow, oh) * 4) * sizeof(float);
  g_tri.acc = Grow(g_tri.acc, &g_tri.acc_size, need);
  if (g_tri.acc_size < need)
    return;
  float *acc = g_tri.acc, *line = acc + n * 4;
  for (size_t i = 0; i < n; i++) {
    uint32 c = g_tri.out[i];
    acc[i * 4 + 0] = (float)(c >> 24), acc[i * 4 + 1] = (float)(c >> 16 & 255);
    acc[i * 4 + 2] = (float)(c >> 8 & 255), acc[i * 4 + 3] = (float)(c & 255);
  }
  int r = 3 * scale;
  for (int pass = 0; pass < 2; pass++) {
    for (int y = 0; y < oh; y++)
      TriBoxPass(acc + (size_t)y * ow * 4, ow, 1, r, line);
    for (int x = 0; x < ow; x++)
      TriBoxPass(acc + (size_t)x * 4, oh, ow, r, line);
  }
  float b = g_tri.blur, k = 1.0f - b;
  for (size_t i = 0; i < n; i++) {
    uint32 c = g_tri.out[i], o = 0;
    for (int ch = 0; ch < 4; ch++) {
      float v = (c >> (24 - 8 * ch) & 255) * k + acc[i * 4 + ch] * b;
      o |= (uint32)(v < 0 ? 0 : v > 255 ? 255 : (int)(v + 0.5f)) << (24 - 8 * ch);
    }
    g_tri.out[i] = o;
  }
}

const uint32 *HdTri_Overlay(int fw, int fh, int scale, int *rx, int *ry, int *rw, int *rh) {
  if (!g_tri.on || g_tri.n == 0 || g_tri.nf == 0 || fw != g_tri.w || fh != g_tri.h)
    return NULL;
  if (scale < 1)
    scale = 1;
  if (scale > 8)
    scale = 8;
  int x0 = fw, y0 = fh, x1 = 0, y1 = 0;
  for (int k = 0; k < g_tri.n; k++) {
    x0 = IntMin(x0, g_tri.inst[k].x0), y0 = IntMin(y0, g_tri.inst[k].y0);
    x1 = IntMax(x1, g_tri.inst[k].x1), y1 = IntMax(y1, g_tri.inst[k].y1);
  }
  // blurred under the options menu: room around for what spreads out
  int pad = g_tri.menu_on && g_tri.blur > 0 ? kTriBlurPad : 0;
  x0 = IntMax(x0 - pad, 0), y0 = IntMax(y0 - pad, 0), x1 = IntMin(x1 + pad, fw), y1 = IntMin(y1 + pad, fh);
  if (x1 <= x0 || y1 <= y0)
    return NULL;
  int ow = (x1 - x0) * scale, oh = (y1 - y0) * scale;
  g_tri.out = Grow(g_tri.out, &g_tri.out_size, (size_t)ow * oh * 4);
  if (g_tri.out_size < (size_t)ow * oh * 4)
    return NULL;
  memset(g_tri.out, 0, (size_t)ow * oh * 4);
  float inv = 1.0f / scale;
  for (int k = 0; k < g_tri.n; k++) {
    TriInst *in = &g_tri.inst[k];
    int ax = IntMax(in->x0, x0), bx = IntMin(in->x1, x1);
    int ay = IntMax(in->y0, y0), by = IntMin(in->y1, y1);
    for (int py = ay * scale; py < by * scale; py++) {
      float v = (py + 0.5f) * inv;
      int fy = (int)v;
      uint32 *row = g_tri.out + (size_t)(py - y0 * scale) * ow;
      for (int px = ax * scale; px < bx * scale; px++) {
        float u = (px + 0.5f) * inv;
        int fx = (int)u;
        // covered in the game by something in front of the Triforce, or by
        // what is drawn on the frame after the game (HdTri_AfterMenu)
        uint8 fl = FlagAt(fx, fy), menu = MenuAt(fx, fy);
        if (fl == 2 || CoveredAt(fx, fy) || menu == 2)
          continue;
        uint32 *o = &row[px - x0 * scale];
        float lx = u - in->x - in->dx, ly = v - in->y - in->dy;
        if (in->flip)
          lx = kTriPicture - lx;
        float r = 0, g = 0, b = 0, a = 0;
        for (int f = 0; f < g_tri.nf; f++) {
          float cov = FaceCoverage(f, lx, ly, scale);
          if (cov <= 0)
            continue;
          if (cov > 1)
            cov = 1;
          uint32 c = g_tri.color[k][f];
          r += cov * (c >> 16 & 255), g += cov * (c >> 8 & 255), b += cov * (c & 255);
          a += cov;
        }
        if (a <= 0)
          continue;
        if (a > 1)
          r /= a, g /= a, b /= a, a = 1;
        // pieces do not overlap: the first one that covers the pixel
        if (*o)
          continue;
        // something mixed over the Triforce in the game (the title logo fading
        // in): what it adds there, over the sharp faces. On the edge, where
        // the game's picture has no pixel, what it adds next to it
        int d[3];
        static const int8 kNear[9][2] = { {0,0}, {-1,0}, {1,0}, {0,-1}, {0,1}, {-1,-1}, {1,-1}, {-1,1}, {1,1} };
        int j = 0;
        while (j < 9 && !(FlagAt(fx + kNear[j][0], fy + kNear[j][1]) == 1 &&
                          LogoDelta(k, fx + kNear[j][0], fy + kNear[j][1], d)))
          j++;
        if (j < 9 && (d[0] | d[1] | d[2])) {
          r += a * d[0], g += a * d[1], b += a * d[2];
          float top = a * 255;
          r = r < 0 ? 0 : r > top ? top : r;
          g = g < 0 ? 0 : g > top ? top : g;
          b = b < 0 ? 0 : b > top ? top : b;
        }
        if (menu == 1) {
          // under the translucent band of the modern dialogues, as the game
          r = (r * (256 - kHdTextBandAlpha) + a * (kHdTextBandColor >> 16 & 255) * kHdTextBandAlpha) / 256;
          g = (g * (256 - kHdTextBandAlpha) + a * (kHdTextBandColor >> 8 & 255) * kHdTextBandAlpha) / 256;
          b = (b * (256 - kHdTextBandAlpha) + a * (kHdTextBandColor & 255) * kHdTextBandAlpha) / 256;
        }
        // darkened with the game under the options menu and the dimmed pause
        if (g_tri.menu_on && g_tri.keep < 1.0f)
          r *= g_tri.keep, g *= g_tri.keep, b *= g_tri.keep;
        *o =(uint32)(a * 255 + 0.5f) << 24 | (uint32)(r + 0.5f) << 16 | (uint32)(g + 0.5f) << 8 | (uint32)(b + 0.5f);
      }
    }
  }
  if (g_tri.menu_on && g_tri.staged) {
    if (g_tri.blur > 0)
      TriBlurOut(ow, oh, scale);
    // the options menu, drawn after the blur, covers the blurred Triforce too
    for (int py = 0; py < oh; py++) {
      uint32 *row = g_tri.out + (size_t)py * ow;
      int fy = y0 + py / scale;
      for (int px = 0; px < ow; px++)
        if (row[px] && MenuAt(x0 + px / scale, fy) == 3)
          row[px] = 0;
    }
  }
  *rx = x0, *ry = y0, *rw = x1 - x0, *rh = y1 - y0;
  return g_tri.out;
}

// Rewind only (zelda_rtl.c Rewind_DrawIO): the Triforce slowing down
void HdTri_RewindIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_ease)
#undef F
}
