#pragma once
#include "types.h"
#include <SDL_keycode.h>

enum {
  kKeys_Null,
  kKeys_Controls,
  kKeys_Controls_Last = kKeys_Controls + 11,
  kKeys_Load,
  kKeys_Load_Last = kKeys_Load + 19,
  kKeys_Save,
  kKeys_Save_Last = kKeys_Save + 19,
  kKeys_Replay,
  kKeys_Replay_Last = kKeys_Replay + 19,
  kKeys_LoadRef,
  kKeys_LoadRef_Last = kKeys_LoadRef + 19,
  kKeys_ReplayRef,
  kKeys_ReplayRef_Last = kKeys_ReplayRef + 19,
  kKeys_CheatLife,
  kKeys_CheatKeys,
  kKeys_CheatEquipment,
  kKeys_CheatWalkThroughWalls,
  kKeys_ClearKeyLog,
  kKeys_StopReplay,
  kKeys_Fullscreen,
  kKeys_Reset,
  kKeys_Pause,
  kKeys_PauseDimmed,
  kKeys_Turbo,
  kKeys_ReplayTurbo,
  kKeys_WindowBigger,
  kKeys_WindowSmaller,
  kKeys_DisplayPerf,
  kKeys_ToggleRenderer,
  kKeys_VolumeUp,
  kKeys_VolumeDown,
  kKeys_HdMenu,
  kKeys_CheatKillLink,
  kKeys_Rewind,
  kKeys_LT,
  kKeys_RT,
  kKeys_ZoomIn,
  kKeys_ZoomIn_Last = kKeys_ZoomIn + 2,
  kKeys_ZoomOut,
  kKeys_ZoomOut_Last = kKeys_ZoomOut + 1,
  kKeys_Total,
};

enum {
  kOutputMethod_SDL,
  kOutputMethod_SDLSoftware,
  kOutputMethod_OpenGL,
  kOutputMethod_OpenGL_ES,
};

typedef struct Config {
  int window_width;
  int window_height;
  bool enhanced_mode7;
  // Triforce and crystals drawn as sharp 3D (hd_triforce.c), split from
  // EnhancedMode7
  bool sharp_triforce;
  bool new_renderer;
  bool ignore_aspect_ratio;
  uint8 fullscreen;
  uint8 window_scale;
  bool enable_audio;
  bool linear_filtering;
  // LinearFiltering 2 / 3: black frames (1) or the Blur Busters CRT beam
  // simulator (2) at every refresh of a screen above 60 Hz (OpenGL only)
  uint8 motion_clarity;
  uint8 output_method;
  uint16 audio_freq;
  uint8 audio_channels;
  uint16 audio_samples;
  bool autosave;
  uint8 extended_aspect_ratio;
  bool extend_y;
  // ExtendedAspectRatio as written in the ini, for the options menu
  char aspect_name[8];
  bool unchanged_sprites, no_visual_fixes;
  // 3:2 and 16:10: size of the part of the game shown (hd_view.c), 240 x 160
  // as on the GBA and 320 x 200; 0 = the whole frame
  int view_w, view_h;
  bool no_sprite_limits;
  bool display_perf_title;
  uint8 enable_msu;
  bool resume_msu;
  bool disable_frame_delay;
  bool vsync;  // wait for the screen refresh (on unless VSync = 0)
  // Volume of the MSU music only, on top of Volume ([Sound] MSUVolume, 0-100)
  uint8 msuvolume;
  // Volume of all the sound, the MSU music included ([Sound] Volume, 0-100)
  uint8 volume;
  // Music as in A Link Between Worlds: Zelda's Lullaby and the Dark World
  // Death Mountain theme with their longer endings (audio.c)
  bool albw_music;
  // Mute ([Sound] Mute): the game runs and makes its sound, nothing is heard
  bool mute;
  uint32 features0;
  // Migliorie HD
  bool hd_text;
  bool modern_text;        // dialoghi con la fascia trasparente e il carattere del contatore
  bool high_refresh;
  bool dynamic_light;
  // Effetti visivi aggiuntivi
  // fx_heat: braci da torce, bracieri, fuoco e lava, calore sopra la lava e
  // animazioni del fondale al chiuso a meta' velocita'
  bool fx_heat, fx_window_rays, fx_item_glow, fx_rain;
  bool fx_menu_blur, fx_sprite_shadows, fx_soft_iris, fx_button_hints, fx_water, fx_whirlpool, fx_fog, fx_pit;
  // aspetto dei disegni ufficiali (hd_art.c): Agahnim rosso, re in rosso,
  // medaglione con la stella della versione giapponese; Link biondo a parte
  bool official_artwork, blond_link;
  // titolo "La Triforza delle Dee" / "Triforce of the Gods" (screens_it.c)
  bool triforce_title;
  // Rocce incantate, come su GBA (sprite.c, GbaRock_*)
  bool enchanted_rocks;
  // radura sotto il lago a sud del castello (overworld.c, Overworld_LakeClearing)
  bool lake_clearing;
  // Dark World shops as on GBA: the shop in the ruined house of the Village of
  // Outcasts, the Fighter's Shield in the shop of the Red Shield (hd_gbashop.c)
  bool dark_world_shops_gba;
  // Palace of the Four Swords, the extra dungeon of the GBA version (hd_fspalace.c)
  bool four_swords_palace;
  // only read from an ini of before: 1 = "Sword and items as on GBA" was
  // turned on by the palace, it goes back off (ApplyConfigRules)
  bool four_swords_palace_items;
  // Achievements (hd_achieve.c), off by default
  bool achievements;
  // Hero Mode: no new heart refills appear (drops, bushes and pots, hearts
  // placed in the rooms; sprite.c) and enemies and traps hit twice as hard
  // (HeroMode_EnemyDamage); falls and the like keep their damage
  bool hero_mode;
  // divise da SwordAndItemsInteraction: danni dei nemici come su GBA (si
  // applicano a inizio partita); divisa da
  // BurnAndFreezeInteraction: frecce che restano piantate nei muri
  bool gba_damage, stuck_arrows;
  // Giravolta Tornado come su GBA, sbloccata dal Retino per Farfalle
  bool hurricane_spin;
  // Items as in Four Swords Adventures, holding the button: the boomerang
  // waits in mid-air, the bow charges a faster arrow, the Fire and Ice Rods
  // keep a stream coming; the hammer blow sends out a shock wave
  bool fsa_items;
  // Oggetti assegnabili al tasto X e ai tasti L e R nel menu degli oggetti
  // (divise da ItemSwitchLR, che ora e' solo il cambio rapido con L e R)
  bool item_on_x, item_on_lr;
  // GBA HUD: the classic HUD laid out as in the GBA version (not with ModernHud)
  bool gba_hud;
  // Modern item menu: the START menu drawn in HD in two pages, Items and
  // Quest (hd_inv.c)
  bool modern_items;
  bool modern_map;
  uint8 text_speed;        // 0 = originale, 1 = veloce, 2 = istantaneo
  uint8 rumble;             // vibrazione del controller: 0 spenta, 1 leggera, 2 media, 3 forte
  // Trucchi (sezione [Cheats], hd_cheats.c): tutti spenti in partenza; quelli
  // a tasto funzionano solo se accesi
  struct {
    bool no_clip, kill_link, refill, give_key;
    bool one_hit_kill, infinite_life, infinite_magic, infinite_rupees, infinite_bombs, infinite_arrows;
  } cheats;

  const char *link_graphics;
  char *memory_buffer;
  const char *shader;
  const char *msu_path;
  const char *language;
} Config;

enum {
  kMsuEnabled_Msu = 1,
  kMsuEnabled_MsuDeluxe = 2,
  kMsuEnabled_Opuz = 4,
};
enum {
  kGamepadBtn_Invalid = -1,
  kGamepadBtn_A,
  kGamepadBtn_B,
  kGamepadBtn_X,
  kGamepadBtn_Y,
  kGamepadBtn_Back,
  kGamepadBtn_Guide,
  kGamepadBtn_Start,
  kGamepadBtn_L3,
  kGamepadBtn_R3,
  kGamepadBtn_L1,
  kGamepadBtn_R1,
  kGamepadBtn_DpadUp,
  kGamepadBtn_DpadDown,
  kGamepadBtn_DpadLeft,
  kGamepadBtn_DpadRight,
  kGamepadBtn_LT,
  kGamepadBtn_RT,
  kGamepadBtn_Count,
};

extern Config g_config;

void ParseConfigFile(const char *filename);
// Flipper dive and bird travel cancel follow SwordAndItemsInteraction
void Config_ApplySwordAndItems(void);
bool Config_NeedsNewRenderer(void);
int FindCmdForSdlKey(SDL_Keycode code, SDL_Keymod mod);
int FindCmdForGamepadButton(int button, uint32 modifiers);

// Funzioni per il menu opzioni (hd_menu.c)
const char *Config_GetFilename();
int Config_GetKeyForCmd(int cmd);
// All the keys / pad buttons of cmd as zelda3.ini writes them, "" = none
void Config_KeyNamesForCmd(int cmd, char *buf, size_t size);
void Config_PadNamesForCmd(int cmd, char *buf, size_t size);
void Config_KeyName(int key, char *buf, size_t size);
// 0 when assigned, otherwise the command that already has the key (*key_out: the key)
int Config_SetKeyForCmd(int cmd, SDL_Keycode code, SDL_Keymod mod, int *key_out);
const char *Config_CmdName(int cmd);
void Config_ClearKeyForCmd(int cmd);
int Config_GetPadButtonForCmd(int cmd);
const char *Config_PadButtonName(int button);
void Config_SetPadButtonForCmd(int cmd, int button);
bool Config_PadButtonLost(int cmd);
void Config_ResetControlsToDefault();

typedef struct IniValue {
  const char *section;  // es. "[Graphics]"
  const char *key;
  char value[160];
} IniValue;
bool Config_WriteIniValues(const IniValue *values, int count);
