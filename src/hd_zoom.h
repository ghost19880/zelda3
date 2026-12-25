// Zoom of the continuous world (keys + and -): the view goes away from Link
// up to kZoomMaxRows rows of the world, the same for every aspect ratio
#ifndef ZELDA3_HD_ZOOM_H_
#define ZELDA3_HD_ZOOM_H_

#include "types.h"
#include "snes/ppu.h"

enum { kZoomMaxRows = 1024 };

// Key held (dir 1 = away, -1 = closer) or released (0)
void HdZoom_Key(int dir);
// Before a draw, seconds after the one before: fw x fh = the game's frame, in
// *w, *h the picture to draw (larger than the frame when zoomed out enough)
void HdZoom_BeforeDraw(double seconds, int fw, int fh, int *w, int *h);

// Any zoom in this draw / the picture is larger than the game's frame
bool HdZoom_On(void);
bool HdZoom_Big(void);
void HdZoom_Size(int *w, int *h);
// Rows shown: for the GBA view, while its part is still inside the frame
float HdZoom_Rows(void);
// How far out the larger picture is, 0-1: for what must change little by little
float HdZoom_Amount(void);

// The PPU draws the game's frame, as always, at a point of the picture; the
// rest comes from the area images and the live copies. nx, ny: world point of
// the frame's corner; cx, cy: middle of the view, from that corner
void HdZoom_Place(int nx, int ny, int cx, int cy);
// The frame inside the picture, and in the world
void HdZoom_Frame(int *x, int *y, int *w, int *h);
void HdZoom_FrameWorld(int *x, int *y, int *w, int *h);
// The picture in the world, as last placed; false when it is not larger
bool HdZoom_PictureWorld(int *x, int *y, int *w, int *h);

// From the end of the PPU's lines to the end of the frame the camera is the
// one of the picture: every effect works on it as on a very wide screen
void HdZoom_SceneBegin(Ppu *ppu);
void HdZoom_SceneEnd(Ppu *ppu);
bool HdZoom_InScene(void);
// Columns on each side of the 256 of the game, in what is being drawn
int HdZoom_Ext(const Ppu *ppu);

// Sprites the game's screen does not show whole: their pieces are kept with
// their place in the world, out of the OAM, and drawn from there
typedef struct ZoomPiece {
  int16 x, y;
  uint8 chr, flags;  // as in the OAM
  uint8 big, k;      // 16 x 16; sprite it belongs to
} ZoomPiece;
enum { kZoomMaxPieces = 256 };
typedef struct ZoomPieces {
  int n, area;  // area: Link's when they were kept
  ZoomPiece p[kZoomMaxPieces];
} ZoomPieces;

extern bool g_zoom_rec;            // the sprites taking their step are kept
extern ZoomPieces g_zoom_pieces;   // those of Link's area
extern ZoomPieces *g_zoom_list;    // where they go (hd_world.c: each copy its own)
void HdZoom_StepBegin(void);       // Sprite_Main
bool HdZoom_KeepSprite(int k, bool offscreen);
void HdZoom_AddPiece(int k, uint8 x, uint8 y, uint8 chr, uint8 flags, uint8 ext, bool real_f0);

#endif  // ZELDA3_HD_ZOOM_H_
