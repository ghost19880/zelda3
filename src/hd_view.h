// 3:2 as on the GBA and 16:10 for the Steam Deck: the game shows 240 x 160 or
// 320 x 200 pixels of its frame, drawn larger, with texts and menus at their
// usual size over them
#ifndef ZELDA3_HD_VIEW_H_
#define ZELDA3_HD_VIEW_H_

#include "types.h"
#include "snes/ppu.h"
#include "snes/saveload.h"

// The part of the game's frame shown in this draw (zelda_rtl.c): chosen before
// the PPU draws, which then keeps BG3 (HUD, texts, menus) out of the frame
void HdView_BeforeRender(Ppu *ppu, int width, int height);
// bri: brightness (0-15) the finished frame is dimmed to after the PPU
void HdView_AfterRender(Ppu *ppu, int bri);
bool HdView_Active(void);

// The GBA camera in the rooms, kept beside the SNES one: an entrance loaded
// (a starting point when start), a room entered from above or below, Link
// walking (Dungeon_HandleCamera, snes_y: its camera before the step)
void HdView_RoomEntrance(int i, bool start);
void HdView_RoomEdge(void);
void HdView_RoomWalk(uint16 snes_y);
// The point where Link comes back after a fall: kept, and gone back to
void HdView_RoomCache(void);
void HdView_RoomRecover(void);
// Rewind (zelda_rtl.c Rewind_Record): where the view is goes back with the
// game; the same calls save and load
void HdView_RewindIO(SaveLoadFunc *func, void *ctx);

// Around HdMenu_DrawUnder and HdMenu_Draw (main.c). Begin turns pixels into the picture of the
// window (the shown part enlarged, BG3 over it), where HUD and menus are then
// drawn; End takes from it what they drew (HdView_Ui) and puts the game's
// frame back in pixels
// Zoomed out (hd_zoom.c) the frame is larger than the interface, which gets a
// picture of its own: Begin changes pixels and pitch to it
void HdView_BeginUi(uint8 **pixels, int *pitch);
void HdView_EndUi(uint8 *pixels, int pitch);
// Options menu open over the game stopped (main.c StillPicture): the pictures
// of the interface as HdMenu_DrawUnder left them are kept, and given back in
// place of Begin and what follows it
void HdView_KeepUi(void);
void HdView_ResumeUi(uint8 **pixels, int *pitch);
// Between Begin and End: the game's frame and the enlarged picture without
// the interface, which get the darkening and blur of the game too
uint8 *HdView_Scene(int *pitch);
void HdView_SceneSize(int *w, int *h);
uint8 *HdView_Base(int *pitch);
// The same for the HUD when it is a picture of its own (HdView_Hud): keep of 256
void HdView_DimHud(int keep);

// Between Begin and End: the w x h pixels at x, y are of the interface, also
// where they have the colour of the picture under them
void HdView_Cover(int x, int y, int w, int h);
// Between Begin and End: a menu that comes and goes is drawn with this
// opacity (0-1): the game goes on showing through it, with the shader
void HdView_UiFade(float opacity);

// Shown part of the frame
void HdView_Rect(int *x, int *y, int *w, int *h);
// Its pixels, packed (OpenGL); NULL when the whole frame is shown
const uint32 *HdView_Crop(const uint8 *pixels, int pitch);
// What HUD and menus drew, premultiplied, as large as the frame
const uint32 *HdView_Ui(void);
// Zoomed out with the GBA view: the HUD, premultiplied, *w x *h pixels for the
// whole window (under HdView_Ui); NULL when it is in the frame or in the ui
const uint32 *HdView_Hud(int *w, int *h);
// The window's picture with everything drawn (for the sharp text)
const uint32 *HdView_Frame(void);

#endif  // ZELDA3_HD_VIEW_H_
