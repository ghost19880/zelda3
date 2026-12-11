#ifndef ZELDA3_HD_CHIME_H_
#define ZELDA3_HD_CHIME_H_

#include "types.h"

// Sounds of our own (hd_chime.c): HdChime_Play starts one, HdChime_Mix adds
// the ones playing to the game's sound
enum {
  kChime_Achievement,
  kChime_MenuOpen,
  kChime_MenuClose,
  kChime_Count
};
void HdChime_Play(int which);
void HdChime_Mix(int16 *buf, int samples, int channels, int freq);

// Sounds of the swords of the Four Sword palace (hd_fspalace.c), made here
// like the GBA's: HdChime_SwordFall plays the breath of a sword that rises;
// HdChime_SwordsFlying keeps the hum of the flying swords on while it is
// called at every frame (it fades out by itself when the game stops calling
// it: the Esc menu, a state loaded, the swords landed)
void HdChime_SwordFall(void);
void HdChime_SwordsFlying(void);
// The end of the Four Sword fight (hd_fspalace.c): the music while the swords
// turn (asked for frame by frame), the swords flying to Link, the flash
void HdChime_FinaleHum(void);
void HdChime_FinaleSwords(void);
void HdChime_FinaleFlash(void);
// A sign cut by the sword, as on GBA (its own sound there)
void HdChime_SignCut(void);
// The continue / save menu opening and closing, as on GBA (sounds of its own
// there)
void HdChime_SaveMenuOpen(void);
void HdChime_SaveMenuClose(void);

#endif  // ZELDA3_HD_CHIME_H_
