// Palace of the Four Swords (FourSwordsPalace): the extra dungeon of the GBA
// version, in rooms the SNES leaves empty, entered by a new door on the
// Pyramid (hd_fspalace.c). Work in progress: rooms 0x88, 0x78 and 0xDD
#ifndef ZELDA3_HD_FSPALACE_H_
#define ZELDA3_HD_FSPALACE_H_

#include "types.h"

enum {
  kFsPalace_Entrance = 0x85,  // entrance index after the 133 of the SNES
};

// The option, always on while Link is inside the palace
bool FsPalace_On(void);
void FsPalace_DoorwayDrawn(void);
bool FsPalace_LinkInside(void);
// Overworld: the door in the wall of the Pyramid (area 0x5B), drawn by
// Overworld_FourSwordsPalace in overworld.c
enum { kFsPalace_DoorArea = 0x5b, kFsPalace_DoorX = 45, kFsPalace_DoorY = 28 };
// Entrance index for the door at pos (map16 offset in the area), -1 if none
int FsPalace_Entrance(uint16 pos);
// Dungeon_LoadEntrance: sets up the entrance if it is the palace one
bool FsPalace_LoadEntrance(int i);
uint8 FsPalace_EntranceMusic(int i);
// Leaving room 0x88 by its door: back where Link went in, as from a house
bool FsPalace_ExitLikeHouse(void);
// One of the thirteen rooms of the palace, with the option on
bool FsPalace_IsRoom(int room);
// The Magic Mirror takes Link back to the entrance hall, as in the other
// dungeons (rooms, enemies and pots as when he came in)
bool FsPalace_MirrorWorks(void);
// Room data: header, objects and doors, sprites, tile map
const uint8 *FsPalace_Header(int room, const uint8 *p);
const uint8 *FsPalace_RoomLayout(int room, const uint8 *p);
const uint16 *FsPalace_DoorInfo(int room, const uint16 *p);
const uint8 *FsPalace_Sprites(int room, const uint8 *p);
void FsPalace_AfterRoomDraw(void);
// Room tags 0x40 on, which only the GBA has (k: which of the two tags)
void FsPalace_RoomTag(int k);
// Room overlays 0x13 and 0x14, which only the GBA has; NULL for the others
const uint8 *FsPalace_Overlay(int i);
// False where a star tile under a block of the Cane of Somaria is not a switch
bool FsPalace_StarIsSwitch(void);
// What is under the pots of a palace room (p: the SNES list)
const uint8 *FsPalace_Secrets(int room, const uint8 *p);
// Doors that lead to the rooms in the header (GBA door type 0x3A): north and
// south. True if Link went through one (the room index is then set)
bool FsPalace_WarpDoor(bool north);
// True if Link lands out of a warp door as out of a normal door (GBA rooms)
bool FsPalace_WarpDoorLanding(void);
// Pits of the room that hurt Link instead of dropping him a floor (GBA rooms)
bool FsPalace_PitsHurt(int room);
// The passage attributes of those doors, written on the lower layer, also
// on the upper one, where Link walks in the palace
void FsPalace_AfterDoorAttributes(void);
// West and east warp doors: 1 to keep Link in the lower half of the room
int FsPalace_TeleportHalfY(void);
// Graphics: the tile sets the GBA adds (0x15, 0x16) and sprite set 0x2C
const uint8 *FsPalace_AuxTileset(int i, const uint8 *p);
// Sheet 115, the fourth of tile set 0x15, made of tiles of SNES sheets
enum { kFsPalace_Sheet115 = 115, kFsPalace_Sheet116 = 116 };
// kFsSheet115/116[i][2]: this value instead of a number added to the colors
// clears the inside of the tile (ClearInside in hd_fspalace.c)
enum { kFsClearInside = 0x80 };
int FsPalace_DecompSheet(uint8 *dst, int gfx);
void FsPalace_SheetHighColors(uint8 *dst, int gfx);
// The lower layer of the room is over the floor (0xDD): its sprites as well
bool FsPalace_LowerLayerOverFloor(void);
const uint8 *FsPalace_SpriteTileset(int i, const uint8 *p);
// Attributes of tiles 0x140-0x1BF for aux tile set i
const uint8 *FsPalace_AuxAttrs(int i);
// Palette entries 0x29-0x2B and main palettes 17-18 that the GBA adds; p
// for the others
const struct DungPalInfo *FsPalace_PalInfo(int i, const struct DungPalInfo *p);
const uint16 *FsPalace_MainPalette(int i, const uint16 *p);
// Room effects the GBA adds (8: water flowing south). True if handled
bool FsPalace_LayerEffect(int effect);
// The current of effect 8: its speed in pixels a frame (0 elsewhere) and the
// frames between two steps of the animated water tiles
float FsPalace_CurrentSpeed(void);
int FsPalace_TileAnimTime(int t);
// OAM priority of a sprite on floor (0 upper, 1 lower layer)
uint8 FsPalace_SpritePrio(int k, int floor, uint8 prio);
// OAM flags of an effect (smoke, spark) on floor: those of the lower layer go
// over the water and the walls, as on GBA
uint8 FsPalace_EffectFlags(int floor, uint8 flags);
// Torches of the room (Dungeon_LoadAndDrawRoom) and how long a lit one burns
void FsPalace_AddTorches(void);
// Pushable blocks of the palace: entries 100 on of movable_block_datas, as on
// GBA (set up with the others, drawn in Dungeon_LoadAndDrawRoom)
void FsPalace_ApplyMovableBlocks(void);
int FsPalace_NumMovableBlocks(void);
uint8 FsPalace_TorchTime(uint8 t);
// Going from room to room: the palette of the new room shown at once (the
// SNES keeps one palette for all the rooms of a dungeon)
void FsPalace_AfterTransitionPalette(void);
// Bosses of the palace, variants of the SNES ones: properties of a sprite
// that was just set up (SpritePrep_LoadProperties) and the puffs of Arrghus
// drawn as the GBA does (true if drawn)
void FsPalace_SpriteProperties(int k);
bool FsPalace_IsLinkCopy(int k);
bool FsPalace_IntroSwordsFlying(void);
bool FsPalace_LinkCopy(int k);
uint8 FsPalace_LinkCopyDamageClass(int k, uint8 cls);
bool FsPalace_LinkCopyBlocks(int k);
uint8 FsPalace_LinkCopyBladeSize(int k, uint8 size);
// The guardian of the entrance hall, the thief of the SNES (true if it is him)
bool FsPalace_Guard(int k);
// Room 0xE9: the Pikits that stand in for the Like Likes, with their own
// colors in the left half of sprite palette 5 (that the room does not use)
uint8 FsPalace_SpriteAux5(uint8 pal);
bool FsPalace_DrawArrghi(int k);
// Colors of the puffs of Arrghus in room 0xCD: the left half of sprite
// palette 6 as the room loads it
const uint16 *FsPalace_Sp6Colors(const uint16 *p);
// Main sprite palettes 1 and 2 of the room (a few sprites keep the Dark World ones)
void FsPalace_RoomSpritePalettes(void);
bool FsPalace_ArrghiElectric(int k);
// The rest of Arrghus of room 0xCD: speed after landing, swimming states
// 5-7 (true if handled), the puffs' timers and frames, and the Kyamerons
// that vanish once dispersed
void FsPalace_ArrghusSwimSpeed(int k);
bool FsPalace_ArrghusPhase2(int k);
void FsPalace_ArrghiGraphics(int k);
void FsPalace_ArrghiTimers(int k);
void FsPalace_KyameronDispersed(int k);
// Kyameron drawn with the characters of room 0xCD (true if drawn)
bool FsPalace_DrawKyameron(int k);
// Helmasaur King of room 0x69 (sprite_main.c, and the arrows in ancilla.c):
// set up, flags, mask stage from the health, the blasts of the mask that
// grows back (true if handled), Mini Helmasaurs instead of the fireball
// (true if handled), speed, colors of the mask pieces, the eye (true if
// drawn), what Link shoots kept off
struct PrepOamCoordsRet;
void FsPalace_HelmasaurPrep(int k);
void FsPalace_HelmasaurFlags(int k);
uint8 FsPalace_HelmasaurMask(int k, const uint8 *tab);
void FsPalace_HelmasaurBlasts(int k);
bool FsPalace_HelmasaurMaskBack(int k);
bool FsPalace_HelmasaurSpit(int k);
bool FsPalace_HelmasaurFast(int k);
void FsPalace_HelmasaurRanFast(int k);
bool FsPalace_HelmasaurBackFast(int k, bool snes);
uint8 FsPalace_HelmasaurDebrisFlags(uint8 flags);
bool FsPalace_HelmasaurEye(int k, struct PrepOamCoordsRet *info);
bool FsPalace_HelmasaurShielded(int k);
// Mothula of room 0xAD (sprite_main.c, sprite.c): risen (true if he goes
// circling), charge from the top of the arena, wait and time of the beams,
// two beams, the states of the GBA (true if handled), OAM place and shadow
// (true if handled), a copy killed (true if handled), bees flying back
// (true if gone), beams aiming at Link (true: no trail)
bool FsPalace_MothulaRisen(int k);
void FsPalace_MothulaHigh(int k);
uint8 FsPalace_MothulaBeamWait(uint8 t);
uint8 FsPalace_MothulaBeamTime(uint8 t);
bool FsPalace_MothulaTwoBeams(void);
bool FsPalace_Mothula(int k);
bool FsPalace_MothulaOam(void);
bool FsPalace_MothulaShadow(struct PrepOamCoordsRet *info);
bool FsPalace_MothulaCopyKilled(int k);
bool FsPalace_BeeBack(int k);
void FsPalace_FlyerOverWalls(int k);
bool FsPalace_MothulaBeam(int k);
// Blind of room 0xEC (sprite_main.c, dungeon.c): the variant is on, setup
// (true if handled), Link's uncle before the fight (states 8-10, drawn: true
// if handled), colours, heads sent back by the sword (true if handled),
// fireballs of a head (-2: as on the SNES), a head pausing (true: it does not
// move), slower heads, the heads he loses, no damage while they fly about
bool FsPalace_BlindVariant(void);
bool FsPalace_BlindPrep(int k);
void FsPalace_BlindUncle(int k);
bool FsPalace_DrawUncle(int k);
uint8 FsPalace_BlindOamFlags(int k, uint8 flags);
bool FsPalace_BlindHeadHit(int k);
void FsPalace_BlindHeadBack(int k);
int FsPalace_BlindHeadSpit(int k);
bool FsPalace_BlindHeadWaits(int k);
bool FsPalace_BlindHeadSlow(int k, uint8 vel, int8 limit);
bool FsPalace_BlindSpawnHeads(int k);
void FsPalace_BlindFightStarts(void);
void FsPalace_BlindShielded(int k);
bool FsPalace_BlindHeadless(void);
// Boss rooms of the palace: music on entering (true if handled), shutters
// that open once the boss is defeated (-1 elsewhere), no heart container
bool FsPalace_BossMusic(void);
int FsPalace_BossDoorsOpen(void);
bool FsPalace_BossDefeated(void);
// Tag 0x25 with the boss defeated: the jingle, no crystal (true if handled)
bool FsPalace_BossPrize(void);
// The sword that a boss of the palace leaves in the pedestal (sprite 0x62,
// subtype 5)
void FsPalace_Sword(int k);
// Room 0x78: the barrier zaps the sword until the four swords are taken
bool FsPalace_BarrierZaps(bool zaps);
// Item menu inside the palace: the box of its four swords (hud.c)
bool FsPalace_MenuSwords(void);
int FsPalace_SwordsTaken(void);
// A shutter of a boss room closed: its two tags set again
void FsPalace_ShutterClosed(void);
// Sprite drawn under the others (OAM region F), as its GBA priority says
bool FsPalace_SpriteBelow(int k);
// Sprite drawn after all the others (OAM region B): Arrghus with his puffs
bool FsPalace_SpriteLast(int k);

#include "snes/saveload.h"
// Rewind only (zelda_rtl.c Rewind_FrameIO): what is outside the RAM
void FsPalace_RewindIO(SaveLoadFunc *func, void *ctx);

#endif  // ZELDA3_HD_FSPALACE_H_
