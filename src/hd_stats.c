// How many times each item was used in the game file, and the other counts
// the GBA version keeps for each file. The GBA keeps 32 counters of 16 bits
// in the save data of each of its three files from offset 0x41C, one function
// adding to them up to 9999 (not while the attract mode plays), and after
// them the play time: a 32-bit count of seconds up to 3599999, fed by the
// frames played. Checked in mGBA (an arrow, a bomb, the boomerang, the
// hookshot, the powder, the fire rod, the Super Bomb, a dash, a swing of the
// sword, the red and blue potions, a fairy let out and one saving Link, a
// save), the others from the number each call of the function passes; the
// rupees are counted in the function that adds them to the wallet, only
// when it adds. Here they live in bytes of the save data that neither the
// SNES game nor this one uses (0x492-0x4D7, after the fog of the map at
// 0x410-0x490): saved with the game file, copied and erased with it, in the
// checksum of the file. Files made before have zeros there and start
// counting from 0
#include "hd_stats.h"
#include "variables.h"
#include "config.h"
#include "hd_fx.h"
#include "ending.h"

enum {
  kStatsBase = 0xF492,  // in g_ram, as 0x7EF492
  kStatsMax = 9999,
  kTimeWord = 32,       // the play time, 2 words
  kTimeMax = 3599999,   // 999:59:59, as on GBA
};

static uint8 g_time_frames;  // frames of the second being played, as the GBA
static bool g_rupees_seen;   // g_rupees_last holds the goal of the last frame
static uint16 g_rupees_last;
static uint8 g_last_frame;   // frame_counter of the last frame, to see a rewind

static uint16 *Stats_At(int which) {
  return (uint16 *)(g_ram + kStatsBase) + which;
}

static bool Stats_Valid(int which) {
  return (unsigned)which < kStat_Words && (which < kTimeWord || which > kTimeWord + 1);
}

// n more (rupees)
static void AddN(int which, int n) {
  if (!Stats_Valid(which) || n <= 0 || main_module_index == 20)  // not in the attract mode
    return;
  uint16 *p = Stats_At(which);
  *p = (*p + n > kStatsMax) ? kStatsMax : *p + n;
}

void HdStats_Add(int which) {
  AddN(which, 1);
}

uint16 HdStats_Get(int which) {
  return Stats_Valid(which) ? *Stats_At(which) : 0;
}

uint32 HdStats_PlaySeconds(void) {
  return Stats_At(kTimeWord)[0] | (uint32)Stats_At(kTimeWord)[1] << 16;
}

void HdStats_Frame(void) {
  uint8 step = frame_counter - g_last_frame;
  g_last_frame = frame_counter;
  // a rewind or a jump in the game: the rupees of then are not a gain
  if (!HdFx_GameLoaded() || step != 1)
    g_rupees_seen = false;
  if (!HdFx_GameLoaded() || Credits_PlayTimeHalfDrawn())
    return;
  if (++g_time_frames < 60)
    return;
  g_time_frames = 0;
  uint32 t = HdStats_PlaySeconds();
  if (t < kTimeMax)
    t++;
  Stats_At(kTimeWord)[0] = (uint16)t;
  Stats_At(kTimeWord)[1] = (uint16)(t >> 16);
}

void HdStats_LoadedState(void) {
  g_rupees_seen = false;
}

void HdStats_RupeesBefore(void) {
  // the infinite rupees cheat puts back what was spent: not a gain
  if (g_rupees_seen && link_rupees_goal > g_rupees_last && !g_config.cheats.infinite_rupees)
    AddN(kStat_Rupees, link_rupees_goal - g_rupees_last);
  g_rupees_last = link_rupees_goal;
  g_rupees_seen = true;
}

void HdStats_RupeesAfter(void) {
  g_rupees_last = link_rupees_goal;
}

// Rewind only (zelda_rtl.c Rewind_FrameIO): the second being played, the rupees of the last frame
void HdStats_RewindIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(g_time_frames) F(g_rupees_seen) F(g_rupees_last) F(g_last_frame)
#undef F
}
