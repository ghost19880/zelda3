#pragma once
#include "types.h"

void NMI_UploadSubscreenOverlayFormer();
void NMI_UploadSubscreenOverlayLatter();
void Interrupt_NMI(uint16 joypad_input);
void NMI_ReadJoypads(uint16 joypad_input);
// The game doesn't see these buttons (kJoypadL_*, kJoypadH_*) until they are
// released
void Joypad_IgnoreUntilReleased(uint8 l, uint8 h);
// LT/RT held and pressed in this frame, as kJoypadL_L/kJoypadL_R
extern uint8 joypad_lr2_last, filtered_joypad_lr2;
// The sound_effect_2 of this frame plays at twice its volume (sent with it)
extern bool g_sfx2_loud;
void NMI_DoUpdates();
// With the game stopped under the options menu: Link's tiles and the palette
// waiting for the next NMI uploaded now, so the frame behind shows them
void NMI_UploadWhileStopped(void);
void NMI_UploadTilemap();
void NMI_UploadTilemap_doNothing();
void NMI_UploadBG3Text();
void NMI_UpdateOWScroll();
void NMI_UpdateSubscreenOverlay();
void NMI_HandleArbitraryTileMap(const uint8 *src, int i, int i_end);
void NMI_UpdateBG1Wall();
void NMI_TileMapNothing();
void NMI_UpdateLoadLightWorldMap();
void NMI_UpdateBG2Left();
void NMI_UpdateBGChar3and4();
void NMI_UpdateBGChar5and6();
void NMI_UpdateBGCharHalf();
void NMI_UpdateBGChar0();
void NMI_UpdateBGChar1();
void NMI_UpdateBGChar2();
void NMI_UpdateBGChar3();
void NMI_UpdateObjChar0();
void NMI_UpdateObjChar2();
void NMI_UpdateObjChar3();
void NMI_RunTileMapUpdateDMA(int dst);
void NMI_UploadDarkWorldMap();
void NMI_UploadGameOverText();
void NMI_UpdatePegTiles();
void NMI_UpdateStarTiles();
void HandleStripes14(const uint8 *p);
void NMI_UpdateIRQGFX();
