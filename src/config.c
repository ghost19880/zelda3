#include "config.h"
#include "types.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <SDL.h>
#include "features.h"
#include "util.h"
#ifdef _WIN32
__declspec(dllimport) int __stdcall MoveFileExA(const char *from, const char *to, unsigned long flags);
#endif

enum {
  kKeyMod_ScanCode = 0x200,
  kKeyMod_Alt = 0x400,
  kKeyMod_Shift = 0x800,
  kKeyMod_Ctrl = 0x1000,
};

Config g_config;

#define REMAP_SDL_KEYCODE(key) ((key) & SDLK_SCANCODE_MASK ? kKeyMod_ScanCode : 0) | (key) & (kKeyMod_ScanCode - 1)
#define _(x) REMAP_SDL_KEYCODE(x)
#define S(x) REMAP_SDL_KEYCODE(x) | kKeyMod_Shift
#define A(x) REMAP_SDL_KEYCODE(x) | kKeyMod_Alt
#define C(x) REMAP_SDL_KEYCODE(x) | kKeyMod_Ctrl
#define N 0
static const uint16 kDefaultKbdControls[kKeys_Total] = {
  0,
  // Controls
  _(SDLK_UP), _(SDLK_DOWN), _(SDLK_LEFT), _(SDLK_RIGHT), _(SDLK_RSHIFT), _(SDLK_RETURN), _(SDLK_x), _(SDLK_z), _(SDLK_s), _(SDLK_a), _(SDLK_c), _(SDLK_v),
  // LoadState
  _(SDLK_F1), _(SDLK_F2), _(SDLK_F3), _(SDLK_F4), _(SDLK_F5), _(SDLK_F6), _(SDLK_F7), _(SDLK_F8), _(SDLK_F9), _(SDLK_F10), N, N, N, N, N, N, N, N, N, N,
  // SaveState
  S(SDLK_F1), S(SDLK_F2), S(SDLK_F3), S(SDLK_F4), S(SDLK_F5), S(SDLK_F6), S(SDLK_F7), S(SDLK_F8), S(SDLK_F9), S(SDLK_F10), N, N, N, N, N, N, N, N, N, N,
  // Replay State
  C(SDLK_F1), C(SDLK_F2), C(SDLK_F3), C(SDLK_F4), C(SDLK_F5), C(SDLK_F6), C(SDLK_F7), C(SDLK_F8), C(SDLK_F9), C(SDLK_F10), N, N, N, N, N, N, N, N, N, N,
  // Load Ref State
  N, N, N, N, N, N, N, N, N, N, N, N, N, N, N, N, N, N, N, N,
  // Replay Ref State
  N, N, N, N, N, N, N, N, N, N, N, N, N, N, N, N, N, N, N, N,
  // CheatLife, CheatKeys, CheatEquipment, CheatWalkThroughWalls
  _(SDLK_w), _(SDLK_o), S(SDLK_w), C(SDLK_e),
  // ClearKeyLog, StopReplay, Fullscreen, Reset, Pause, PauseDimmed, Turbo, ReplayTurbo, WindowBigger, WindowSmaller, DisplayPerf, ToggleRenderer
  _(SDLK_k), _(SDLK_l), A(SDLK_RETURN), C(SDLK_r), S(SDLK_p), _(SDLK_p), _(SDLK_TAB), _(SDLK_t), N, N, _(SDLK_f), _(SDLK_r),
  // VolumeUp, VolumeDown, HdMenu, CheatKillLink, Rewind (M only when no other
  // command has it: RegisterDefaultKeys comes after the ini and a taken key is skipped)
  N, N, _(SDLK_ESCAPE), C(SDLK_k), _(SDLK_m),
  // LT, RT of the controller on the keyboard: Y and U (skipped when taken)
  _(SDLK_y), _(SDLK_u),
  // ZoomIn, ZoomOut: + and -, also on the keypad (= is the key of + where it
  // needs Shift)
  _(SDLK_PLUS), _(SDLK_KP_PLUS), _(SDLK_EQUALS), _(SDLK_MINUS), _(SDLK_KP_MINUS),
};
#undef _
#undef A
#undef C
#undef S
#undef N

typedef struct KeyNameId {
  const char *name;
  uint16 id, size;
} KeyNameId;

#define M(n) {#n, kKeys_##n, kKeys_##n##_Last - kKeys_##n + 1}
#define S(n) {#n, kKeys_##n, 1}
static const KeyNameId kKeyNameId[] = {
  {"Null", kKeys_Null, 65535},
  M(Controls), M(Load), M(Save), M(Replay), M(LoadRef), M(ReplayRef),
  S(CheatLife), S(CheatKeys), S(CheatEquipment), S(CheatWalkThroughWalls),
  S(ClearKeyLog), S(StopReplay), S(Fullscreen), S(Reset),
  S(Pause), S(PauseDimmed), S(Turbo), S(ReplayTurbo), S(WindowBigger), S(WindowSmaller), S(VolumeUp), S(VolumeDown), S(DisplayPerf), S(ToggleRenderer),
  S(HdMenu), S(CheatKillLink), S(Rewind), S(LT), S(RT),
  M(ZoomIn), M(ZoomOut),
};
#undef S
#undef M
typedef struct KeyMapHashEnt {
  uint16 key, cmd, next;
} KeyMapHashEnt;

static uint16 keymap_hash_first[255];
static KeyMapHashEnt *keymap_hash;
static int keymap_hash_size;
static bool has_keynameid[countof(kKeyNameId)];

static bool KeyMapHash_Add(uint16 key, uint16 cmd) {
  if ((keymap_hash_size & 0xff) == 0) {
    if (keymap_hash_size > 10000)
      Die("Too many keys");
    keymap_hash = realloc(keymap_hash, sizeof(KeyMapHashEnt) * (keymap_hash_size + 256));
  }
  int i = keymap_hash_size++;
  KeyMapHashEnt *ent = &keymap_hash[i];
  ent->key = key;
  ent->cmd = cmd;
  ent->next = 0;
  int j = (uint32)key % 255;

  uint16 *cur = &keymap_hash_first[j];
  while (*cur) {
    KeyMapHashEnt *ent = &keymap_hash[*cur - 1];
    if (ent->key == key)
      return false;
    cur = &ent->next;
  }
  *cur = i + 1;
  return true;
}

static int KeyMapHash_Find(uint16 key) {
  int i = keymap_hash_first[key % 255];
  while (i) {
    KeyMapHashEnt *ent = &keymap_hash[i - 1];
    if (ent->key == key)
      return ent->cmd;
    i = ent->next;
  }
  return 0;
}

int FindCmdForSdlKey(SDL_Keycode code, SDL_Keymod mod) {
  if (code & ~(SDLK_SCANCODE_MASK | 0x1ff))
    return 0;
  int key = 0;
  if (code != SDLK_LALT && code != SDLK_RALT)
    key |=  mod & KMOD_ALT ? kKeyMod_Alt : 0;
  if (code != SDLK_LCTRL && code != SDLK_RCTRL)
    key |= mod & KMOD_CTRL ? kKeyMod_Ctrl : 0;
  if (code != SDLK_LSHIFT && code != SDLK_RSHIFT)
    key |= mod & KMOD_SHIFT ? kKeyMod_Shift : 0;
  key |= REMAP_SDL_KEYCODE(code);
  return KeyMapHash_Find(key);
}

static void ParseKeyArray(char *value, int cmd, int size) {
  char *s;
  int i = 0;
  for (; i < size && (s = NextDelim(&value, ',')) != NULL; i++, cmd += (cmd != 0)) {
    if (*s == 0)
      continue;
    int key_with_mod = 0;
    for (;;) {
      if (StringStartsWithNoCase(s, "Shift+")) {
        key_with_mod |= kKeyMod_Shift, s += 6;
      } else if (StringStartsWithNoCase(s, "Ctrl+")) {
        key_with_mod |= kKeyMod_Ctrl, s += 5;
      } else if (StringStartsWithNoCase(s, "Alt+")) {
        key_with_mod |= kKeyMod_Alt, s += 4;
      } else {
        break;
      }
    }
    SDL_Keycode key = SDL_GetKeyFromName(s);
    if (key == SDLK_UNKNOWN) {
      fprintf(stderr, "Unknown key: '%s'\n", s);
      continue;
    }
    if (!KeyMapHash_Add(key_with_mod | REMAP_SDL_KEYCODE(key), cmd))
      fprintf(stderr, "Duplicate key: '%s'\n", s);
  }
}

typedef struct GamepadMapEnt {
  uint32 modifiers;
  uint16 cmd, next;
} GamepadMapEnt;

static uint16 joymap_first[kGamepadBtn_Count];
static GamepadMapEnt *joymap_ents;
static int joymap_size;
static bool has_joypad_controls;
static bool has_joypad_hdmenu;
static const char *g_config_filename = "zelda3.ini";

static int CountBits32(uint32 n) {
  int count = 0;
  for (; n != 0; count++)
    n &= (n - 1);
  return count;
}

static void GamepadMap_Add(int button, uint32 modifiers, uint16 cmd) {
  if ((joymap_size & 0xff) == 0) {
    if (joymap_size > 1000)
      Die("Too many joypad keys");
    joymap_ents = realloc(joymap_ents, sizeof(GamepadMapEnt) * (joymap_size + 256));
    if (!joymap_ents) Die("realloc failure");
  }
  uint16 *p = &joymap_first[button];
  // Insert it as early as possible but before after any entry with more modifiers.
  int cb = CountBits32(modifiers);
  while (*p && cb < CountBits32(joymap_ents[*p - 1].modifiers))
    p = &joymap_ents[*p - 1].next;
  int i = joymap_size++;
  GamepadMapEnt *ent = &joymap_ents[i];
  ent->modifiers = modifiers;
  ent->cmd = cmd;
  ent->next = *p;
  *p = i + 1;
}

int FindCmdForGamepadButton(int button, uint32 modifiers) {
  GamepadMapEnt *ent;
  for(int e = joymap_first[button]; e != 0; e = ent->next) {
    ent = &joymap_ents[e - 1];
    if ((modifiers & ent->modifiers) == ent->modifiers)
      return ent->cmd;
  }
  return 0;
}

static int ParseGamepadButtonName(const char **value) {
  const char *s = *value;
  // Longest substring first
  static const char *const kGamepadKeyNames[] = {
    "Back", "Guide", "Start", "L3", "R3",
    "L1", "R1", "DpadUp", "DpadDown", "DpadLeft", "DpadRight", "LT", "RT",
    "Lb", "Rb", "A", "B", "X", "Y"
  };
  static const uint8 kGamepadKeyIds[] = {
    kGamepadBtn_Back, kGamepadBtn_Guide, kGamepadBtn_Start, kGamepadBtn_L3, kGamepadBtn_R3,
    kGamepadBtn_L1, kGamepadBtn_R1, kGamepadBtn_DpadUp, kGamepadBtn_DpadDown, kGamepadBtn_DpadLeft, kGamepadBtn_DpadRight, kGamepadBtn_LT, kGamepadBtn_RT,
    kGamepadBtn_L1, kGamepadBtn_R1, kGamepadBtn_A, kGamepadBtn_B, kGamepadBtn_X, kGamepadBtn_Y,
  };
  for (size_t i = 0; i != countof(kGamepadKeyNames); i++) {
    const char *r = StringStartsWithNoCase(s, kGamepadKeyNames[i]);
    if (r) {
      *value = r;
      return kGamepadKeyIds[i];
    }
  }
  return kGamepadBtn_Invalid;
}

static const uint8 kDefaultGamepadCmds[] = {
  kGamepadBtn_DpadUp, kGamepadBtn_DpadDown, kGamepadBtn_DpadLeft, kGamepadBtn_DpadRight, kGamepadBtn_Back, kGamepadBtn_Start,
  kGamepadBtn_B, kGamepadBtn_A, kGamepadBtn_Y, kGamepadBtn_X, kGamepadBtn_L1, kGamepadBtn_R1,
};

static void ParseGamepadArray(char *value, int cmd, int size) {
  char *s;
  int i = 0;
  for (; i < size && (s = NextDelim(&value, ',')) != NULL; i++, cmd += (cmd != 0)) {
    if (*s == 0)
      continue;
    uint32 modifiers = 0;
    const char *ss = s;
    for (;;) {
      int button = ParseGamepadButtonName(&ss);
      if (button == kGamepadBtn_Invalid) BAD: {
        fprintf(stderr, "Unknown gamepad button: '%s'\n", s);
        break;
      }
      while (*ss == ' ' || *ss == '\t') ss++;
      if (*ss == '+') {
        ss++;
        modifiers |= 1 << button;
      } else if (*ss == 0) {
        GamepadMap_Add(button, modifiers, cmd);
        break;
      } else
        goto BAD;
    }
  }
}

static void RegisterDefaultKeys() {
  for (int i = 1; i < countof(kKeyNameId); i++) {
    if (!has_keynameid[i]) {
      int size = kKeyNameId[i].size, k = kKeyNameId[i].id;
      for (int j = 0; j < size; j++, k++)
        KeyMapHash_Add(kDefaultKbdControls[k], k);
    }
  }
  if (!has_joypad_controls) {
    for (int i = 0; i < countof(kDefaultGamepadCmds); i++)
      GamepadMap_Add(kDefaultGamepadCmds[i], 0, kKeys_Controls + i);
  }
  // Il menu opzioni si apre col clic della levetta destra
  if (!has_joypad_hdmenu)
    GamepadMap_Add(kGamepadBtn_R3, 0, kKeys_HdMenu);
}

static int GetIniSection(const char *s) {
  if (StringEqualsNoCase(s, "[KeyMap]"))
    return 0;
  if (StringEqualsNoCase(s, "[Graphics]"))
    return 1;
  if (StringEqualsNoCase(s, "[Sound]"))
    return 2;
  if (StringEqualsNoCase(s, "[General]"))
    return 3;
  if (StringEqualsNoCase(s, "[Features]"))
    return 4;
  if (StringEqualsNoCase(s, "[GamepadMap]"))
    return 5;
  if (StringEqualsNoCase(s, "[Cheats]"))
    return 6;
  return -1;
}

bool ParseBool(const char *value, bool *result) {
  bool rv = false;
  switch (*value++ | 32) {
  case '0': if (*value == 0) break; return false;
  case 'f': if (StringEqualsNoCase(value, "alse")) break; return false;
  case 'n': if (StringEqualsNoCase(value, "o")) break; return false;
  case 'o':
    rv = (*value | 32) == 'n';
    if (StringEqualsNoCase(value, rv ? "n" : "ff")) break;
    return false;
  case '1': rv = true; if (*value == 0) break; return false;
  case 'y': rv = true; if (StringEqualsNoCase(value, "es")) break; return false;
  case 't': rv = true; if (StringEqualsNoCase(value, "rue")) break; return false;
  default: return false;
  }
  if (result) {
    *result = rv;
    return true;
  }
  return rv;
}

static bool ParseBoolBit(const char *value, uint32 *data, uint32 mask) {
  bool tmp;
  if (!ParseBool(value, &tmp))
    return false;
  *data = *data & ~mask | (tmp ? mask : 0);
  return true;
}

static bool g_fx_heat_key_seen;  // l'ini ha gia' FxHeatAndFlames
// chiavi divise da opzioni piu' vecchie: se mancano prendono il valore di quella
static bool g_blond_link_seen, g_gba_damage_seen, g_stuck_arrows_seen, g_hurricane_spin_seen;
static bool g_item_on_x_seen, g_sharp_triforce_seen;

// Plain on/off options added by the HD port, by section: a bool of g_config
// (offs) or a bit of features0 (bit != 0)
typedef struct PlainOption {
  int8 section;
  const char *name;
  uint16 offs;
  uint32 bit;
} PlainOption;

static const PlainOption kPlainOptions[] = {
#define OPT(s, n, f) { s, n, offsetof(Config, f), 0 }
#define BIT(s, n, b) { s, n, 0, kFeatures0_##b }
  BIT(1, "DimFlashesGba", DimFlashesGba),
  OPT(1, "FxWindowRays", fx_window_rays), OPT(1, "FxItemGlow", fx_item_glow),
  OPT(1, "FxRain", fx_rain), OPT(1, "FxForestFog", fx_fog), OPT(1, "FxWater", fx_water),
  OPT(1, "FxMenuBlur", fx_menu_blur), OPT(1, "FxSpriteShadows", fx_sprite_shadows),
  OPT(1, "FxSoftIris", fx_soft_iris), OPT(1, "FxButtonHints", fx_button_hints),
  OPT(1, "FxWhirlpoolGlow", fx_whirlpool), OPT(1, "FxPitDepth", fx_pit),
  OPT(1, "OfficialArtwork", official_artwork), OPT(1, "TriforceTitle", triforce_title),
  OPT(1, "DynamicLighting", dynamic_light), OPT(1, "HighRefreshInterpolation", high_refresh),
  OPT(1, "HdText", hd_text), OPT(1, "ModernText", modern_text),
  OPT(2, "AlbwMusic", albw_music),
  BIT(4, "SwordAndItemsInteraction", SwordAndItems),
  OPT(4, "ItemOnLR", item_on_lr), OPT(4, "GbaHud", gba_hud),
  BIT(4, "GoldPotion", GoldPotion), BIT(4, "ItemsRefillResources", ItemsRefillResources),
  BIT(4, "IcePalaceGba", IcePalaceGba), BIT(4, "SaveHeartsAndMagic", SaveHeartsAndMagic),
  OPT(4, "FsaItems", fsa_items), OPT(4, "EnchantedRocks", enchanted_rocks), OPT(4, "LakeClearing", lake_clearing),
  OPT(4, "DarkWorldShopsGba", dark_world_shops_gba), OPT(4, "Achievements", achievements),
  OPT(4, "HeroMode", hero_mode), OPT(4, "FourSwordsPalace", four_swords_palace),
  OPT(4, "FourSwordsPalaceItems", four_swords_palace_items),
  BIT(4, "GbaMinorFixes", GbaMinorFixes), BIT(4, "BirdTravelPoint9", BirdTravel9),
  BIT(4, "FastTransitions", FastTransitions), BIT(4, "ContinuousWorld", ContinuousWorld),
  BIT(4, "ModernHud", ModernHud), OPT(4, "ModernItemMenu", modern_items), OPT(4, "ModernDungeonMap", modern_map), BIT(4, "DungeonNames", DungeonNames),
  BIT(4, "ExtendedInventory", ExtendedInventory), BIT(4, "ImprovedWorldMap", ImprovedWorldMap),
  BIT(4, "ImprovedDungeonMap", ImprovedDungeonMap), BIT(4, "ProgressiveMap", ProgressiveMap),
  BIT(4, "BurnAndFreezeInteraction", BurnAndFreeze),
#undef OPT
#undef BIT
};

static bool HandleIniConfig(int section, const char *key, char *value) {
  for (int i = 0; i < countof(kPlainOptions); i++) {
    const PlainOption *o = &kPlainOptions[i];
    if (section == o->section && StringEqualsNoCase(key, o->name))
      return o->bit ? ParseBoolBit(value, &g_config.features0, o->bit) :
                      ParseBool(value, (bool *)((uint8 *)&g_config + o->offs));
  }
  if (section == 0) {
    for (int i = 0; i < countof(kKeyNameId); i++) {
      if (StringEqualsNoCase(key, kKeyNameId[i].name)) {
        has_keynameid[i] = true;
        ParseKeyArray(value, kKeyNameId[i].id, kKeyNameId[i].size);
        return true;
      }
    }
  } else if (section == 6) {
    // trucchi: tutti spenti se mancano
    static const struct { const char *name; size_t offs; } kCheats[] = {
#define CH(n, f) { n, offsetof(Config, cheats.f) }
      CH("NoClip", no_clip), CH("KillLink", kill_link), CH("Refill", refill),
      CH("GiveKey", give_key), CH("OneHitKill", one_hit_kill),
      CH("InfiniteLife", infinite_life), CH("InfiniteMagic", infinite_magic),
      CH("InfiniteRupees", infinite_rupees), CH("InfiniteBombs", infinite_bombs),
      CH("InfiniteArrows", infinite_arrows),
#undef CH
    };
    for (int i = 0; i < countof(kCheats); i++)
      if (StringEqualsNoCase(key, kCheats[i].name))
        return ParseBool(value, (bool *)((uint8 *)&g_config + kCheats[i].offs));
  } else if (section == 5) {
    for (int i = 0; i < countof(kKeyNameId); i++) {
      if (StringEqualsNoCase(key, kKeyNameId[i].name)) {
        if (i == 1)
          has_joypad_controls = true;
        if (kKeyNameId[i].id == kKeys_HdMenu)
          has_joypad_hdmenu = true;
        ParseGamepadArray(value, kKeyNameId[i].id, kKeyNameId[i].size);
        return true;
      }
    }
  } else if (section == 1) {
    if (StringEqualsNoCase(key, "WindowSize")) {
      char *s;
      if (StringEqualsNoCase(value, "Auto")){
        g_config.window_width  = 0;
        g_config.window_height = 0;
        return true;
      }
      while ((s = NextDelim(&value, 'x')) != NULL) {
        if(g_config.window_width == 0) {
          g_config.window_width = atoi(s);
        } else {
          g_config.window_height = atoi(s);
          return true;
        }
      }
    } else if (StringEqualsNoCase(key, "EnhancedMode7")) {
      return ParseBool(value, &g_config.enhanced_mode7);
    } else if (StringEqualsNoCase(key, "SharpTriforce")) {
      g_sharp_triforce_seen = true;
      return ParseBool(value, &g_config.sharp_triforce);
    } else if (StringEqualsNoCase(key, "NewRenderer")) {
      return ParseBool(value, &g_config.new_renderer);
    } else if (StringEqualsNoCase(key, "IgnoreAspectRatio")) {
      return ParseBool(value, &g_config.ignore_aspect_ratio);
    } else if (StringEqualsNoCase(key, "Fullscreen")) {
      g_config.fullscreen = (uint8)strtol(value, (char**)NULL, 10);
      return true;
    } else if (StringEqualsNoCase(key, "WindowScale")) {
      g_config.window_scale = (uint8)strtol(value, (char**)NULL, 10);
      return true;
    } else if (StringEqualsNoCase(key, "OutputMethod")) {
      g_config.output_method = StringEqualsNoCase(value, "SDL-Software") ? kOutputMethod_SDLSoftware :
                               StringEqualsNoCase(value, "OpenGL") ? kOutputMethod_OpenGL : 
                               StringEqualsNoCase(value, "OpenGL ES") ? kOutputMethod_OpenGL_ES :
                                                                        kOutputMethod_SDL;
      return true;
    } else if (StringEqualsNoCase(key, "LinearFiltering")) {
      // 0 sharp, 1 soft, 2 soft + black frames, 3 soft + CRT beam (white page)
      if ((value[0] == '2' || value[0] == '3') && value[1] == 0) {
        g_config.linear_filtering = true;
        g_config.motion_clarity = value[0] - '1';
        return true;
      }
      g_config.motion_clarity = 0;
      return ParseBool(value, &g_config.linear_filtering);
    } else if (StringEqualsNoCase(key, "NoSpriteLimits")) {
      return ParseBool(value, &g_config.no_sprite_limits);
    } else if (StringEqualsNoCase(key, "LinkGraphics")) {
      g_config.link_graphics = value;
      return true;
    } else if (StringEqualsNoCase(key, "Shader")) {
      if (*value && IsDirectory(value)) {
        // A shader folder (Shader = shaders/foursword): the preset inside it
        // with the folder's name (shaders/foursword/foursword.glslp)
        const char *e = value + strlen(value), *b;
        while (e > value + 1 && (e[-1] == '/' || e[-1] == '\\'))
          e--;
        for (b = e; b > value && b[-1] != '/' && b[-1] != '\\'; b--) {}
        size_t size = (e - value) + (e - b) + 8;
        char *path = (char *)malloc(size);
        if (path) {
          snprintf(path, size, "%.*s/%.*s.glslp", (int)(e - value), value, (int)(e - b), b);
          value = path;
        }
      }
      g_config.shader = *value ? value : NULL;
      return true;
    } else if (StringEqualsNoCase(key, "DimFlashes")) {
      return ParseBoolBit(value, &g_config.features0, kFeatures0_DimFlashes);
    } else if (StringEqualsNoCase(key, "FxHeatAndFlames")) {
      g_fx_heat_key_seen = true;
      return ParseBool(value, &g_config.fx_heat);
    } else if (StringEqualsNoCase(key, "FxEmbers") || StringEqualsNoCase(key, "FxHeatHaze")) {
      // vecchie opzioni separate, ora dentro FxHeatAndFlames (che vince se c'e')
      bool on;
      if (!ParseBool(value, &on))
        return false;
      if (!g_fx_heat_key_seen)
        g_config.fx_heat = on;
      return true;
    } else if (StringEqualsNoCase(key, "BlondLink")) {
      g_blond_link_seen = true;
      return ParseBool(value, &g_config.blond_link);
    }
  } else if (section == 2) {
    if (StringEqualsNoCase(key, "EnableAudio")) {
      return ParseBool(value, &g_config.enable_audio);
    } else if (StringEqualsNoCase(key, "Mute")) {
      return ParseBool(value, &g_config.mute);
    } else if (StringEqualsNoCase(key, "AudioFreq")) {
      g_config.audio_freq = (uint16)strtol(value, (char**)NULL, 10);
      return true;
    } else if (StringEqualsNoCase(key, "AudioChannels")) {
      g_config.audio_channels = (uint8)strtol(value, (char**)NULL, 10);
      return true;
    } else if (StringEqualsNoCase(key, "AudioSamples")) {
      g_config.audio_samples = (uint16)strtol(value, (char**)NULL, 10);
      return true;
    } else if (StringEqualsNoCase(key, "EnableMSU")) {
        if (StringEqualsNoCase(value, "opuz"))
        g_config.enable_msu = kMsuEnabled_Opuz;
      else if (StringEqualsNoCase(value, "deluxe"))
        g_config.enable_msu = kMsuEnabled_MsuDeluxe;
      else if (StringEqualsNoCase(value, "deluxe-opuz"))
        g_config.enable_msu = kMsuEnabled_MsuDeluxe | kMsuEnabled_Opuz;
      else 
        return ParseBool(value, (bool*)&g_config.enable_msu);
      return true;
    } else if (StringEqualsNoCase(key, "MSUPath")) {
      g_config.msu_path = value;
      return true;
    } else if (StringEqualsNoCase(key, "MSUVolume")) {
      // the MSU music only (also the old "100%" form of the value)
      g_config.msuvolume = (uint8)IntMin(IntMax(atoi(value), 0), 100);
      return true;
    } else if (StringEqualsNoCase(key, "Volume")) {
      g_config.volume = (uint8)IntMin(IntMax(atoi(value), 0), 100);
      return true;
    } else if (StringEqualsNoCase(key, "ResumeMSU")) {
      return ParseBool(value, &g_config.resume_msu);
    }
  } else if (section == 3) {
    if (StringEqualsNoCase(key, "Autosave")) {
      g_config.autosave = (bool)strtol(value, (char**)NULL, 10);
      return true;
    } else if (StringEqualsNoCase(key, "ExtendedAspectRatio")) {
      const char* s;
      int h = 224, num = 0, den = 1;
      bool nospr = false, novis = false;
      while ((s = NextDelim(&value, ',')) != NULL) {
        if (s[0] >= '1' && s[0] <= '9')
          snprintf(g_config.aspect_name, sizeof(g_config.aspect_name), "%s", s);
        if (strcmp(s, "extend_y") == 0)
          h = 240, g_config.extend_y = true;
        else if (strcmp(s, "16:9") == 0)
          num = 16, den = 9;
        else if (strcmp(s, "16:10") == 0)
          num = 16, den = 10;
        else if (strcmp(s, "18:9") == 0)
          num = 18, den = 9;  // 448x224: le fasce arrivano al massimo (kPpuExtraLeftRight)
        else if (strcmp(s, "3:2") == 0)
          num = 3, den = 2;  // 336x224, 360x240 con extend_y; of it 240x160 shown (hd_view.c)
        else if (strcmp(s, "4:3") == 0)
          num = 0;
        else if (strcmp(s, "unchanged_sprites") == 0)
          nospr = true;
        else if (strcmp(s, "no_visual_fixes") == 0)
          novis = true;
        else
          return false;
      }
      g_config.unchanged_sprites = nospr, g_config.no_visual_fixes = novis;
      // la larghezza si calcola dopo aver letto tutte le parole: con extend_y in
      // qualunque posizione il rapporto resta quello scelto (16:9 = 426x240)
      g_config.extended_aspect_ratio = num ? (h * num / den - 256) / 2 : 0;
      // of the frame 3:2 shows the part the GBA shows and 16:10 the one that
      // fills the Steam Deck (1280 x 800) with pixels of exactly 4 x 4
      g_config.view_w = num == 3 ? 240 : num == 16 && den == 10 ? 320 : 0;
      g_config.view_h = num == 3 ? 160 : num == 16 && den == 10 ? 200 : 0;
      if (g_config.extended_aspect_ratio && !nospr)
        g_config.features0 |= kFeatures0_ExtendScreen64;
      if (g_config.extended_aspect_ratio && !novis)
        g_config.features0 |= kFeatures0_WidescreenVisualFixes;
      return true;
    } else if (StringEqualsNoCase(key, "DisplayPerfInTitle")) {
      return ParseBool(value, &g_config.display_perf_title);
    } else if (StringEqualsNoCase(key, "DisableFrameDelay")) {
      return ParseBool(value, &g_config.disable_frame_delay);
    } else if (StringEqualsNoCase(key, "VSync")) {
      return ParseBool(value, &g_config.vsync);
    } else if (StringEqualsNoCase(key, "Language")) {
      g_config.language = value;
      return true;
    }
  } else if (section == 4) {
    if (StringEqualsNoCase(key, "ItemSwitchLR")) {
      return ParseBoolBit(value, &g_config.features0, kFeatures0_SwitchLR);
    } else if (StringEqualsNoCase(key, "ItemSwitchLRLimit")) {
      return ParseBoolBit(value, &g_config.features0, kFeatures0_SwitchLRLimit);
    } else if (StringEqualsNoCase(key, "TurnWhileDashing")) {
      return ParseBoolBit(value, &g_config.features0, kFeatures0_TurnWhileDashing);
    } else if (StringEqualsNoCase(key, "MirrorToDarkworld")) {
      return ParseBoolBit(value, &g_config.features0, kFeatures0_MirrorToDarkworld);
    } else if (StringEqualsNoCase(key, "GbaEnemyDamage")) {
      g_gba_damage_seen = true;
      return ParseBool(value, &g_config.gba_damage);
    } else if (StringEqualsNoCase(key, "FlipperDive") || StringEqualsNoCase(key, "CancelBirdTravel")) {
      // now part of SwordAndItemsInteraction (ApplyConfigRules): ignored
      return true;
    } else if (StringEqualsNoCase(key, "ItemOnX")) {
      g_item_on_x_seen = true;
      return ParseBool(value, &g_config.item_on_x);
    } else if (StringEqualsNoCase(key, "HurricaneSpin")) {
      g_hurricane_spin_seen = true;
      return ParseBool(value, &g_config.hurricane_spin);
    } else if (StringEqualsNoCase(key, "StuckArrows")) {
      g_stuck_arrows_seen = true;
      return ParseBool(value, &g_config.stuck_arrows);
    } else if (StringEqualsNoCase(key, "DisableLowHealthBeep")) {
      return ParseBoolBit(value, &g_config.features0, kFeatures0_DisableLowHealthBeep);
    } else if (StringEqualsNoCase(key, "SkipIntroOnKeypress")) {
      return ParseBoolBit(value, &g_config.features0, kFeatures0_SkipIntroOnKeypress);
    } else if (StringEqualsNoCase(key, "ShowMaxItemsInYellow")) {
      return ParseBoolBit(value, &g_config.features0, kFeatures0_ShowMaxItemsInYellow);
    } else if (StringEqualsNoCase(key, "MoreActiveBombs")) {
      return ParseBoolBit(value, &g_config.features0, kFeatures0_MoreActiveBombs);
    } else if (StringEqualsNoCase(key, "CarryMoreRupees")) {
      return ParseBoolBit(value, &g_config.features0, kFeatures0_CarryMoreRupees);
    } else if (StringEqualsNoCase(key, "MiscBugFixes")) {
      return ParseBoolBit(value, &g_config.features0, kFeatures0_MiscBugFixes);
    } else if (StringEqualsNoCase(key, "GameChangingBugFixes")) {
      return ParseBoolBit(value, &g_config.features0, kFeatures0_GameChangingBugFixes);
    } else if (StringEqualsNoCase(key, "TextSpeed")) {
      g_config.text_speed = (uint8)strtol(value, (char**)NULL, 10);
      return true;
    } else if (StringEqualsNoCase(key, "Rumble")) {
      int v = strtol(value, (char**)NULL, 10);
      g_config.rumble = (uint8)(v < 0 ? 0 : v > 3 ? 3 : v);
      return true;
    }
  }
  return false;
}

static bool ParseOneConfigFile(const char *filename, int depth) {
  char *filedata = (char*)ReadWholeFile(filename, NULL), *p;
  if (!filedata)
    return false;
  
  int section = -2;
  g_config.memory_buffer = filedata;

  for (int lineno = 1; (p = NextLineStripComments(&filedata)) != NULL; lineno++) {
    if (*p == 0)
      continue; // empty line
    if (*p == '[') {
      section = GetIniSection(p);
      if (section < 0)
        fprintf(stderr, "%s:%d: Invalid .ini section %s\n", filename, lineno, p);
    } else if (*p == '!' && SkipPrefix(p + 1, "include ")) {
      char *tt = p + 8;
      char *new_filename = ReplaceFilenameWithNewPath(filename, NextPossiblyQuotedString(&tt));
      if (depth > 10 || !ParseOneConfigFile(new_filename, depth + 1))
        fprintf(stderr, "Warning: Unable to read %s\n", new_filename);
      free(new_filename);
    } else if (section == -2) {
      fprintf(stderr, "%s:%d: Expecting [section]\n", filename, lineno);
    } else {
      char *v = SplitKeyValue(p);
      if (v == NULL) {
        fprintf(stderr, "%s:%d: Expecting 'key=value'\n", filename, lineno);
        continue;
      }
      if (section >= 0 && !HandleIniConfig(section, p, v))
        fprintf(stderr, "%s:%d: Can't parse '%s'\n", filename, lineno, p);
    }
  }
  return true;
}

void Config_ApplySwordAndItems(void) {
  bool on = (g_config.features0 & kFeatures0_SwordAndItems) != 0;
  g_config.features0 = g_config.features0 & ~kFeatures0_CancelBirdTravel | (on ? kFeatures0_CancelBirdTravel : 0);
}

// Opzioni che funzionano solo insieme a un'altra (come nel launcher):
// - L/R solo sui primi 4 oggetti solo con il cambio con L e R;
// - cambio oggetti con L e R e tasti L e R per gli oggetti non insieme;
// - mappa del mondo in HD e schermo largo solo con la PPU ottimizzata (il
//   vecchio renderer disegna 256 pixel e lascia neri i lati);
// - anche gli effetti HD, la fluidita' oltre i 60 Hz, il
//   mondo continuo e le transizioni rapide: lavorano sull'immagine sapendo da
//   quale strato viene ogni pixel (HUD, sprite, acqua) e spostano la vista,
//   cose che il vecchio renderer non fa;
// - con l'MSU la frequenza e' quella dei suoi file: 48000 per gli opuz,
//   44100 per i pcm.
// Options that need the optimized PPU, turned off without it
static void DropNewRendererOptions(Config *c) {
  c->enhanced_mode7 = c->sharp_triforce = false;
  c->extended_aspect_ratio = 0;
  c->view_w = c->view_h = 0;
  c->features0 &= ~(kFeatures0_ExtendScreen64 | kFeatures0_WidescreenVisualFixes |
                    kFeatures0_ContinuousWorld | kFeatures0_FastTransitions);
  c->high_refresh = c->dynamic_light = false;
  c->fx_heat = c->fx_window_rays = c->fx_item_glow = c->fx_rain = false;
  c->fx_menu_blur = c->fx_sprite_shadows = c->fx_soft_iris = false;
  c->fx_button_hints = c->fx_water = c->fx_whirlpool = c->fx_fog = false;
  c->fx_pit = false;
}

// Some option on now needs the optimized PPU: the old renderer key
// (ToggleRenderer) would leave it half working
bool Config_NeedsNewRenderer(void) {
  Config c = g_config;
  DropNewRendererOptions(&c);
  return memcmp(&c, &g_config, sizeof(c)) != 0;
}

static void ApplyConfigRules(void) {
  // testo nitido e testo moderno sono alternativi: vince il moderno
  if (g_config.modern_text)
    g_config.hd_text = false;
  // opzioni divise: un ini di prima le accende come l'opzione da cui vengono
  if (!g_blond_link_seen)
    g_config.blond_link = g_config.official_artwork;
  // "Sword and items as on GBA" turned on by the Palace of the Four Swords
  // (an ini of before, or the launcher): the palace now has it on only while
  // Link is inside (WantedFeatures), so it goes back off
  if (g_config.four_swords_palace_items) {
    g_config.features0 &= ~kFeatures0_SwordAndItems;
    g_config.four_swords_palace_items = false;
  }
  if (!g_gba_damage_seen)
    g_config.gba_damage = (g_config.features0 & kFeatures0_SwordAndItems) != 0;
  if (!g_hurricane_spin_seen)
    g_config.hurricane_spin = (g_config.features0 & kFeatures0_SwordAndItems) != 0;
  // diving with the flippers and cancelling the bird travel are part of
  // "Sword and items as on GBA"
  Config_ApplySwordAndItems();
  // a missing SharpTriforce follows EnhancedMode7, which drew it before
  if (!g_sharp_triforce_seen)
    g_config.sharp_triforce = g_config.enhanced_mode7;
  if (!g_stuck_arrows_seen)
    g_config.stuck_arrows = (g_config.features0 & kFeatures0_BurnAndFreeze) != 0;
  // un ini di prima: ItemSwitchLR accendeva anche gli oggetti su X, L e R;
  // L e R restano al cambio rapido
  if (!g_item_on_x_seen)
    g_config.item_on_x = (g_config.features0 & kFeatures0_SwitchLR) != 0;
  // items on L and R together with "Switch items": kept, the switching is on
  // LT and RT and works only with a pad that has them or keys for them (ZeldaRunFrame)
  if (!(g_config.features0 & kFeatures0_SwitchLR))
    g_config.features0 &= ~kFeatures0_SwitchLRLimit;
  // modern HUD or GBA HUD, not both: the modern one wins
  if (g_config.features0 & kFeatures0_ModernHud)
    g_config.gba_hud = false;
  // meno flash: GBA o Virtual Console, non tutti e due
  if (g_config.features0 & kFeatures0_DimFlashesGba)
    g_config.features0 &= ~kFeatures0_DimFlashes;
  if (!g_config.new_renderer)
    DropNewRendererOptions(&g_config);
  if (g_config.enable_msu)
    g_config.audio_freq = (g_config.enable_msu & kMsuEnabled_Opuz) ? 48000 : 44100;
}

void ParseConfigFile(const char *filename) {
  g_config.msuvolume = 100;  // default msu volume, 100%
  g_config.volume = 100;
  g_config.vsync = true;  // an ini without VSync keeps it on

  if (filename != NULL || !ParseOneConfigFile("zelda3.user.ini", 0)) {
    if (filename == NULL)
      filename = "zelda3.ini";
    if (!ParseOneConfigFile(filename, 0))
      fprintf(stderr, "Warning: Unable to read config file %s\n", filename);
    g_config_filename = filename;
  } else {
    g_config_filename = "zelda3.user.ini";
  }
  ApplyConfigRules();
  RegisterDefaultKeys();
}

// ---------------------------------------------------------------------------
// Supporto al menu opzioni: lettura/modifica dei tasti e scrittura dell'ini.

const char *Config_GetFilename() {
  return g_config_filename;
}

#define UNREMAP_SDL_KEYCODE(k) (((k) & (kKeyMod_ScanCode - 1)) | ((k) & kKeyMod_ScanCode ? SDLK_SCANCODE_MASK : 0))

// Ids of a command: ZoomIn and ZoomOut have one for each key they can have at
// once (+, = and the keypad's), the others only their own
static int CmdIds(int cmd) {
  return cmd == kKeys_ZoomIn ? kKeys_ZoomIn_Last - kKeys_ZoomIn + 1 :
         cmd == kKeys_ZoomOut ? kKeys_ZoomOut_Last - kKeys_ZoomOut + 1 : 1;
}

static bool IsCmd(int id, int cmd) {
  return id >= cmd && id < cmd + CmdIds(cmd);
}

static bool KeyMapHash_Active(const KeyMapHashEnt *ent) {
  return KeyMapHash_Find(ent->key) == ent->cmd;
}

int Config_GetKeyForCmd(int cmd) {
  // La prima voce attiva per quel comando
  for (int i = 0; i < keymap_hash_size; i++)
    if (IsCmd(keymap_hash[i].cmd, cmd) && KeyMapHash_Active(&keymap_hash[i]))
      return keymap_hash[i].key;
  return 0;
}

void Config_KeyName(int key, char *buf, size_t size) {
  if (key == 0) {
    snprintf(buf, size, "-");
    return;
  }
  snprintf(buf, size, "%s%s%s%s",
           key & kKeyMod_Ctrl ? "Ctrl+" : "",
           key & kKeyMod_Alt ? "Alt+" : "",
           key & kKeyMod_Shift ? "Shift+" : "",
           SDL_GetKeyName(UNREMAP_SDL_KEYCODE(key)));
}

void Config_KeyNamesForCmd(int cmd, char *buf, size_t size) {
  char name[48];
  size_t n = 0;
  buf[0] = 0;
  for (int i = 0; i < keymap_hash_size && n < size; i++) {
    if (!IsCmd(keymap_hash[i].cmd, cmd) || !KeyMapHash_Active(&keymap_hash[i]))
      continue;
    Config_KeyName(keymap_hash[i].key, name, sizeof(name));
    n += snprintf(buf + n, size - n, "%s%s", n ? ", " : "", name);
  }
}

// Ricostruisce la tabella dei tasti togliendo le voci del comando drop_cmd
// e quelle che usano il tasto drop_key.
static void KeyMapHash_Rebuild(int drop_cmd, int drop_key) {
  int n = keymap_hash_size;
  KeyMapHashEnt *old = malloc(sizeof(KeyMapHashEnt) * (n + 1));
  memcpy(old, keymap_hash, sizeof(KeyMapHashEnt) * n);
  memset(keymap_hash_first, 0, sizeof(keymap_hash_first));
  keymap_hash_size = 0;
  for (int i = 0; i < n; i++) {
    if (IsCmd(old[i].cmd, drop_cmd) || old[i].key == drop_key)
      continue;
    KeyMapHash_Add(old[i].key, old[i].cmd);
  }
  free(old);
}

// Gives key to cmd only: cmd loses its other keys and other commands lose key
static void KeyMap_Assign(int cmd, int key) {
  KeyMapHash_Rebuild(cmd, key);
  KeyMapHash_Add(key, cmd);
}

int Config_SetKeyForCmd(int cmd, SDL_Keycode code, SDL_Keymod mod, int *key_out) {
  int key = 0;
  if (code != SDLK_LALT && code != SDLK_RALT)
    key |= mod & KMOD_ALT ? kKeyMod_Alt : 0;
  if (code != SDLK_LCTRL && code != SDLK_RCTRL)
    key |= mod & KMOD_CTRL ? kKeyMod_Ctrl : 0;
  if (code != SDLK_LSHIFT && code != SDLK_RSHIFT)
    key |= mod & KMOD_SHIFT ? kKeyMod_Shift : 0;
  key |= REMAP_SDL_KEYCODE(code);
  if (key_out)
    *key_out = key;
  // A key already used by another command is refused (as in the launcher):
  // the caller tells who has it
  int owner = KeyMapHash_Find(key);
  if (owner != 0 && !IsCmd(owner, cmd))
    return owner;
  if (key == Config_GetKeyForCmd(cmd))
    return 0;  // the one it has (the zoom keeps its others)
  KeyMap_Assign(cmd, key);
  return 0;
}

// Name in zelda3.ini of a command ([KeyMap]), for the messages
const char *Config_CmdName(int cmd) {
  for (size_t i = 1; i < countof(kKeyNameId); i++)
    if (cmd >= kKeyNameId[i].id && cmd < kKeyNameId[i].id + kKeyNameId[i].size)
      return kKeyNameId[i].name;
  return "?";
}

// cmd is left with no key
void Config_ClearKeyForCmd(int cmd) {
  KeyMapHash_Rebuild(cmd, -1);
}

int Config_GetPadButtonForCmd(int cmd) {
  for (int b = 0; b < kGamepadBtn_Count; b++) {
    for (int e = joymap_first[b]; e != 0; e = joymap_ents[e - 1].next) {
      if (IsCmd(joymap_ents[e - 1].cmd, cmd) && joymap_ents[e - 1].modifiers == 0)
        return b;
    }
  }
  return -1;
}

const char *Config_PadButtonName(int button) {
  static const char *const kNames[kGamepadBtn_Count] = {
    "A", "B", "X", "Y", "Back", "Guide", "Start", "L3", "R3",
    "L1", "R1", "DpadUp", "DpadDown", "DpadLeft", "DpadRight", "LT", "RT",
  };
  return (button >= 0 && button < kGamepadBtn_Count) ? kNames[button] : "-";
}

// Also the buttons pressed together with others (Back+Rb), written by hand
void Config_PadNamesForCmd(int cmd, char *buf, size_t size) {
  size_t n = 0;
  buf[0] = 0;
  for (int b = 0; b < kGamepadBtn_Count; b++) {
    for (int e = joymap_first[b]; e != 0 && n < size; e = joymap_ents[e - 1].next) {
      if (!IsCmd(joymap_ents[e - 1].cmd, cmd))
        continue;
      n += snprintf(buf + n, size - n, "%s", n ? ", " : "");
      for (int m = 0; m < kGamepadBtn_Count && n < size; m++)
        if (joymap_ents[e - 1].modifiers & (1u << m))
          n += snprintf(buf + n, size - n, "%s+", Config_PadButtonName(m));
      if (n < size)
        n += snprintf(buf + n, size - n, "%s", Config_PadButtonName(b));
    }
  }
}

static bool joymap_lost[kKeys_Total];

// A button of cmd was taken away since the start
bool Config_PadButtonLost(int cmd) {
  return joymap_lost[cmd];
}

static void GamepadMap_Rebuild(int drop_cmd, int drop_button) {
  typedef struct { int button; uint32 modifiers; uint16 cmd; } Ent;
  Ent *list = malloc(sizeof(Ent) * (joymap_size + 1));
  int n = 0;
  for (int b = 0; b < kGamepadBtn_Count; b++) {
    for (int e = joymap_first[b]; e != 0; e = joymap_ents[e - 1].next) {
      GamepadMapEnt *ent = &joymap_ents[e - 1];
      if (IsCmd(ent->cmd, drop_cmd) || (b == drop_button && ent->modifiers == 0)) {
        joymap_lost[ent->cmd] = true;
        continue;
      }
      list[n].button = b, list[n].modifiers = ent->modifiers, list[n].cmd = ent->cmd, n++;
    }
  }
  memset(joymap_first, 0, sizeof(joymap_first));
  joymap_size = 0;
  for (int i = 0; i < n; i++)
    GamepadMap_Add(list[i].button, list[i].modifiers, list[i].cmd);
  free(list);
}

void Config_SetPadButtonForCmd(int cmd, int button) {
  GamepadMap_Rebuild(cmd, button);
  GamepadMap_Add(button, 0, cmd);
}

void Config_ResetControlsToDefault() {
  for (int i = 0; i < 12; i++) {
    int key = kDefaultKbdControls[kKeys_Controls + i];
    KeyMap_Assign(kKeys_Controls + i, key);
    Config_SetPadButtonForCmd(kKeys_Controls + i, kDefaultGamepadCmds[i]);
  }
  // anche il tasto del menu opzioni (Esc e R3): altrimenti, se era stato
  // spostato su un tasto dei comandi, il menu non si aprirebbe piu'
  int menu_key = kDefaultKbdControls[kKeys_HdMenu];
  KeyMap_Assign(kKeys_HdMenu, menu_key);
  Config_SetPadButtonForCmd(kKeys_HdMenu, kGamepadBtn_R3);
  // rewind: M if no other command has it, otherwise no key; no pad button
  int rewind_key = kDefaultKbdControls[kKeys_Rewind];
  int owner = KeyMapHash_Find(rewind_key);
  if (owner == 0 || owner == kKeys_Rewind)
    KeyMap_Assign(kKeys_Rewind, rewind_key);
  else
    KeyMapHash_Rebuild(kKeys_Rewind, -1);
  GamepadMap_Rebuild(kKeys_Rewind, -1);
  // LT and RT: Y and U, each only if no other command has it
  for (int cmd = kKeys_LT; cmd <= kKeys_RT; cmd++) {
    int key = kDefaultKbdControls[cmd], had = KeyMapHash_Find(key);
    if (had == 0 || had == cmd)
      KeyMap_Assign(cmd, key);
    else
      KeyMapHash_Rebuild(cmd, -1);
  }
  // zoom: + and -, all their keys, each only if no other command has it
  for (int cmd = kKeys_ZoomIn; cmd <= kKeys_ZoomOut; cmd += CmdIds(cmd)) {
    KeyMapHash_Rebuild(cmd, -1);
    for (int id = cmd; IsCmd(id, cmd); id++)
      KeyMapHash_Add(kDefaultKbdControls[id], id);
    GamepadMap_Rebuild(cmd, -1);
  }
}

static bool LineIsKey(const char *line, const char *key) {
  while (*line == ' ' || *line == '\t') line++;
  const char *r = StringStartsWithNoCase(line, key);
  if (!r)
    return false;
  while (*r == ' ' || *r == '\t') r++;
  return *r == '=';
}

static bool LineIsSection(const char *line, char *out, size_t size) {
  while (*line == ' ' || *line == '\t') line++;
  if (*line != '[')
    return false;
  size_t i = 0;
  while (line[i] && line[i] != ']' && i + 2 < size)
    out[i] = line[i], i++;
  out[i] = ']', out[i + 1] = 0;
  return true;
}

typedef struct OutBuf {
  char *data;
  size_t len, cap;
} OutBuf;

static void OutBuf_Add(OutBuf *b, const char *s, size_t n) {
  if (b->len + n + 1 > b->cap) {
    b->cap = (b->cap + n) * 2;
    b->data = realloc(b->data, b->cap);
  }
  memcpy(b->data + b->len, s, n);
  b->len += n;
}

static void OutBuf_AddStr(OutBuf *b, const char *s) {
  OutBuf_Add(b, s, strlen(s));
}

static void OutBuf_AddValue(OutBuf *b, const IniValue *v, const char *nl) {
  OutBuf_AddStr(b, v->key);
  OutBuf_AddStr(b, " = ");
  OutBuf_AddStr(b, v->value);
  OutBuf_AddStr(b, nl);
}

// Scrive le chiavi della sezione non ancora presenti nel file
static void FlushSection(OutBuf *b, const IniValue *values, bool *done, int count, const char *section, const char *nl) {
  for (int k = 0; k < count; k++) {
    if (!done[k] && StringEqualsNoCase(values[k].section, section)) {
      OutBuf_AddValue(b, &values[k], nl);
      done[k] = true;
    }
  }
}

// Aggiorna i valori indicati nel file ini caricato, lasciando intatti
// commenti e righe non toccate. Le chiavi mancanti vengono aggiunte in fondo
// alla loro sezione, le sezioni mancanti in fondo al file.
bool Config_WriteIniValues(const IniValue *values, int count) {
  size_t len = 0;
  char *data = (char *)ReadWholeFile(g_config_filename, &len);
  if (!data)
    return false;
  bool *done = calloc(count, sizeof(bool));
  OutBuf b = { malloc(len + 4096), 0, len + 4096 };
  char section[64] = "";
  const char *nl = strstr(data, "\r\n") ? "\r\n" : "\n";

  char *p = data, *end = data + len;
  while (p < end) {
    char *eol = memchr(p, '\n', end - p);
    char *next = eol ? eol + 1 : end;
    size_t linelen = next - p;
    char line[1024];
    size_t cl = linelen < sizeof(line) - 1 ? linelen : sizeof(line) - 1;
    memcpy(line, p, cl);
    line[cl] = 0;
    char newsec[64];
    if (LineIsSection(line, newsec, sizeof(newsec))) {
      if (section[0])
        FlushSection(&b, values, done, count, section, nl);
      strcpy(section, newsec);
      OutBuf_Add(&b, p, linelen);
    } else {
      int found = -1;
      if (line[0] != '#' && line[0] != ';') {
        for (int k = 0; k < count; k++) {
          if (StringEqualsNoCase(values[k].section, section) && LineIsKey(line, values[k].key)) {
            found = k;
            break;
          }
        }
      }
      if (found >= 0) {
        OutBuf_AddValue(&b, &values[found], nl);
        done[found] = true;
      } else {
        OutBuf_Add(&b, p, linelen);
      }
    }
    p = next;
  }
  if (b.len && b.data[b.len - 1] != '\n')
    OutBuf_AddStr(&b, nl);
  if (section[0])
    FlushSection(&b, values, done, count, section, nl);
  // Sezioni non presenti nel file
  for (int k = 0; k < count; k++) {
    if (done[k])
      continue;
    OutBuf_AddStr(&b, nl);
    OutBuf_AddStr(&b, values[k].section);
    OutBuf_AddStr(&b, nl);
    FlushSection(&b, values, done, count, values[k].section, nl);
  }
  // Si scrive prima un file temporaneo e lo si mette al posto dell'ini solo
  // se la scrittura e' riuscita: l'ini dell'utente non resta mai a meta'
  bool ok = false;
  char tmp[1024];
  snprintf(tmp, sizeof(tmp), "%s.tmp", g_config_filename);
  FILE *f = fopen(tmp, "wb");
  if (f) {
    ok = fwrite(b.data, 1, b.len, f) == b.len;
    ok = (fclose(f) == 0) && ok;
#ifdef _WIN32
    ok = ok && MoveFileExA(tmp, g_config_filename, 1 /* MOVEFILE_REPLACE_EXISTING */);
#else
    ok = ok && rename(tmp, g_config_filename) == 0;
#endif
    if (!ok)
      remove(tmp);
  }
  free(b.data);
  free(done);
  free(data);
  return ok;
}
