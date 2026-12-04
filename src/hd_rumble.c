// Vibrazione del controller: quando e quanto (hd_rumble.h)
#include <SDL.h>
#include "hd_rumble.h"
#include "hd_menu.h"
#include "config.h"
#include "variables.h"
#include "player.h"
#include "hd_fx.h"
#include "sprite.h"
#include "ancilla.h"

// Strength (at "Strong", Host_Rumble scales it for Medium and Light) and
// duration in ms of each kind. As in FSA a new rumble replaces the running one
// Strengths as they feel at "Medium" (Host_Rumble: Medium = 70% of Strong)
#define MEDIUM(pct) ((pct) / 70.0f)
enum {
  kFsaLevel1 = 500,   // FSA's levels: the full motor for 30, 60, 90 frames
  kFsaLevel2 = 1000,
  kFsaLevel3 = 1500,
  kShort = 200,       // falling rocks and ice: they land often
};
static const struct { float strength; int ms; } kRumble[kRumble_Count] = {
  [kRumble_Link] = { MEDIUM(50), kFsaLevel1 },
  [kRumble_LinkStrong] = { MEDIUM(50), kFsaLevel2 },
  [kRumble_Light] = { MEDIUM(15), kFsaLevel1 },
  // the kinds from a place (HdRumble_At): strength right on Link
  [kRumble_BossIce] = { MEDIUM(30), kShort },
  [kRumble_Rock] = { MEDIUM(70), kShort },
  [kRumble_Bomb] = { MEDIUM(100), kFsaLevel1 },
  [kRumble_SuperBomb] = { MEDIUM(100), kFsaLevel3 },
  [kRumble_BossDefeat] = { MEDIUM(70), 2700 },  // FSA SLK2: 160 frames
  [kRumble_BossQuake] = { MEDIUM(15), 100 },  // renewed while the screen shakes
  [kRumble_DungeonOpen] = { MEDIUM(100), 100 },  // renewed while the screen shakes
  [kRumble_DungeonBoom] = { MEDIUM(100), kFsaLevel1 },
  [kRumble_BirdFreed] = { MEDIUM(30), 250 },
  [kRumble_StatueShake] = { MEDIUM(15), 100 },  // renewed while they shake
  // subtle feedback for the common moments: enemies, items and the mirror
  [kRumble_EnemyHit] = { MEDIUM(15), 120 },
  [kRumble_EnemyDefeat] = { MEDIUM(30), 250 },
  [kRumble_Item] = { MEDIUM(25), 200 },
  [kRumble_Teleport] = { MEDIUM(45), 400 },
  [kRumble_Heartbeat] = { MEDIUM(12), 120 },
  // the sword charge, its completion and the release of the spin attack
  [kRumble_SwordCharge] = { MEDIUM(8), 100 },
  [kRumble_SwordCharged] = { MEDIUM(25), 200 },
  [kRumble_SpinAttack] = { MEDIUM(60), 350 },
};
#undef MEDIUM

// Distance falloff: full within kNear px of Link, nothing from kFar px on
// (about the edge of the 4:3 screen), squared in between so a far blast is a
// faint tap and a near one is strong
enum { kNear = 20, kFar = 168 };
#define kMinStrength 0.05f  // below this the motor barely turns: no rumble

// The running rumble: a weaker one does not cut a stronger one short
static uint32 s_until;
static float s_strength;

static void Play(float strength, int ms) {
  uint32 now = SDL_GetTicks();
  if ((int32)(s_until - now) > 0 && strength < s_strength * 0.9f)
    return;
  s_until = now + ms, s_strength = strength;
  // the GameCube pad has one motor: it ignores the light (right) channel, so
  // this stays the same there; pads with two motors get a softer, richer buzz
  Host_Rumble(strength, strength * 0.35f, ms);
}

static bool CanRumble(int kind) {
  // only while playing: not in the title, file select or attract demo
  return g_config.rumble && (unsigned)kind < kRumble_Count && HdFx_GameLoaded();
}

void HdRumble(int kind) {
  if (CanRumble(kind))
    Play(kRumble[kind].strength, kRumble[kind].ms);
}

void HdRumble_At(int kind, int x, int y) {
  if (!CanRumble(kind))
    return;
  // from Link's middle (his sprite is 16x24 from link_x/y_coord)
  float dx = (float)(x - (link_x_coord + 8)), dy = (float)(y - (link_y_coord + 12));
  float d = SDL_sqrtf(dx * dx + dy * dy);
  if (d >= kFar)
    return;
  float f = d <= kNear ? 1.0f : 1.0f - (d - kNear) / (kFar - kNear);
  f *= f;
  float strength = kRumble[kind].strength * f;
  if (strength < kMinStrength)
    return;
  // far ones are also shorter: down to 40% of the length
  Play(strength, (int)(kRumble[kind].ms * (0.4f + 0.6f * f)));
}

void HdRumble_Sprite(int kind, int k) {
  HdRumble_At(kind, Sprite_GetX(k) + 8, Sprite_GetY(k) + 8);
}

void HdRumble_Ancilla(int kind, int k) {
  HdRumble_At(kind, Ancilla_GetX(k) + 8, Ancilla_GetY(k) + 8);
}

// Boss defeat: most bosses explode in sprite state 4; the Armos Knights and
// the Lanmolas die one by one (state 6), the defeat is the last of them
static void BossDefeatTick(void) {
  static uint8 last[16];
  for (int k = 0; k < 16; k++) {
    uint8 s = sprite_state[k], t = sprite_type[k];
    if (s != last[k]) {
      bool defeat = s == 4;
      if (s == 6 && (t == 0x53 || t == 0x54)) {
        defeat = true;
        for (int j = 0; j < 16; j++)
          if (j != k && sprite_type[j] == t && sprite_state[j] >= 9)
            defeat = false;
      }
      if (defeat)
        HdRumble(kRumble_BossDefeat);
    }
    last[k] = s;
  }
}

void HdRumble_Tick(void) {
  BossDefeatTick();
  static uint8 last_state, last_module, last_hook;
  uint8 st = link_player_handler_state;
  if (g_config.rumble) {
    // end of a ledge jump (states 11-16) on the ground; FSA does not
    // vibrate when the landing is in water
    if (st != last_state && last_state >= 11 && last_state <= 16 && st == kPlayerState_Ground)
      HdRumble(kRumble_Link);
    // fall into a hole: arrival on the floor below (module 17 -> 7)
    if (last_module == 17 && main_module_index == 7)
      HdRumble(kRumble_Link);
    // the Hookshot hooks onto something
    if (related_to_hookshot && !last_hook)
      HdRumble(kRumble_Light);
  }
  last_state = st, last_module = main_module_index, last_hook = related_to_hookshot;
}
