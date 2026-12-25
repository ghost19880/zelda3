// How many times each item was used in the game file, and the other counts
// the GBA version keeps for each file (hd_stats.c)
#ifndef ZELDA3_HD_STATS_H_
#define ZELDA3_HD_STATS_H_

#include "types.h"

// The counters, in the order of the GBA version: 16-bit words from offset
// 0x492 of the save data (0x7EF492), one block for each game file. The GBA
// keeps them from 0x41C, where this game keeps the fog of the map (messaging.c)
enum {
  kStat_Arrows,       // an arrow shot, normal or silver
  kStat_Boomerang,    // a throw, either boomerang
  kStat_Hookshot,     // a shot
  kStat_Bombs,        // a bomb set down
  kStat_Powder,       // a sprinkle
  kStat_FireRod,      // a shot
  kStat_IceRod,       // a shot
  kStat_Bombos,       // a medallion cast
  kStat_Ether,
  kStat_Quake,
  kStat_Lamp,         // a flame
  kStat_Hammer,       // a blow
  kStat_Flute,        // a tune played
  kStat_Net,          // a swing
  kStat_Book,         // a tablet read, or the prayer at the desert
  kStat_Shovel,       // a dig
  kStat_Somaria,      // a new block
  kStat_Byrna,        // a turn of the spark
  kStat_Cape,         // put on
  kStat_Mirror,       // a warp
  kStat_RedPotion,    // drunk
  kStat_GreenPotion,
  kStat_BluePotion,
  kStat_SuperBomb,    // set off
  kStat_Gloves,       // a lift that needs the gloves (rocks, not pots or bushes)
  kStat_Boots,        // a dash
  kStat_Flippers,     // a stroke while swimming
  kStat_Sword,        // a swing
  kStat_Saves,        // the game saved from the menu (continue or quit)
  kStat_Fairy,        // a fairy let out of a bottle, or one that saves Link from death
  kStat_Rupees,       // rupees gained, also with a full wallet
  kStat_Enemies,      // enemies killed
  // words 32-33: the play time in seconds (32 bits, up to 999:59:59), as on GBA
  kStat_GoldPotion = 34,  // drunk: ours only, after the GBA ones
  kStat_Words,
};

// One more use of the item. Up to 9999, as on GBA
void HdStats_Add(int which);
// The count of the game being played
uint16 HdStats_Get(int which);
// Seconds played in the game file
uint32 HdStats_PlaySeconds(void);

// Once a game frame, after it (HdMenu_AfterFrame): the play time
void HdStats_Frame(void);
// A quick save loaded: the rupees are not a gain
void HdStats_LoadedState(void);
// Hud_RefillLogic, before the rupees are counted up to the goal (and clamped
// to the wallet) and after: the goal gone up in between is what Link gained
void HdStats_RupeesBefore(void);
void HdStats_RupeesAfter(void);

#include "snes/saveload.h"
// Rewind only (zelda_rtl.c Rewind_FrameIO): the second being played, the rupees of the last frame
void HdStats_RewindIO(SaveLoadFunc *func, void *ctx);

#endif  // ZELDA3_HD_STATS_H_
