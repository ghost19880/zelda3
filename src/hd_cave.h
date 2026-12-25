#ifndef ZELDA3_HD_CAVE_H_
#define ZELDA3_HD_CAVE_H_
#include "types.h"

// Cave between the witch's hut (area 0x16) and the Eastern Palace (area
// 0x1e), with "Map like A Link Between Worlds" (hd_cave.c)
enum {
  kHdCave_Room = 0xf7,
  // map16 added after those of overworld.c (kMap16_GbaExtra)
  // north door closed and open, two each; the rock above the south door (middle,
  // sides); south door open (three) and closed (one); the edge below the north one (behind Link, in front of him, in front and not solid;
  // closed); the grass below it, in front of Link
  kMap16_CaveDoor = 0xeae, kMap16_CaveTop = 0xeb2, kMap16_CaveSouth = 0xeb4, kMap16_CaveLip = 0xeb8, kMap16_CaveGrass = 0xec0, kMap16_CaveEnd = 0xec2,
  // colours: the hole of the north door, the rock it comes from
  kHdCave_DarkColor = 0x28, kHdCave_RockColor = 0x21,
};

const uint8 *HdCave_RoomLayout(int room, const uint8 *p);
const uint16 *HdCave_DoorInfo(int room, const uint16 *p);
void HdCave_AfterRoomDraw(void);
void HdCave_DoorAttributes(void);
void HdCave_LoadRupees(void);
void HdCave_RupeeTaken(int k);
void HdCave_OverrideEntrance(void);
void HdCave_DungeonFrame(void);
bool HdCave_LinkAt(void);
bool HdCave_Bomb(uint16 x, uint16 y);
bool HdCave_TryEnter(void);
bool HdCave_WalkDown(void);
bool HdCave_PrepareExit(void);
void HdCave_AfterExit(void);
int HdCave_StepsOut(void);
void HdCave_OverworldTiles(bool live);
void HdCave_PlayerControl(void);
struct Ppu;
void HdCave_Chars(struct Ppu *ppu);
void HdCave_CharsBeforeRender(struct Ppu *ppu);
void HdCave_CharsAfterRender(struct Ppu *ppu);
void HdCave_MakeMap16(uint16 *table);
uint16 HdCave_Map16Attr(uint16 m16);
uint16 HdCave_DarkColor(uint16 rock);
void HdCave_ColorBeforeLines(struct Ppu *ppu);
void HdCave_ColorAfterLines(struct Ppu *ppu);

#include "snes/saveload.h"
// Rewind only (zelda_rtl.c): per game frame and per draw
void HdCave_RewindIO(SaveLoadFunc *func, void *ctx);
void HdCave_RewindDrawIO(SaveLoadFunc *func, void *ctx);

#endif  // ZELDA3_HD_CAVE_H_
