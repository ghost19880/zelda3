// Menu opzioni in gioco, salvataggi rapidi e altre migliorie "HD".
#ifndef ZELDA3_HD_MENU_H_
#define ZELDA3_HD_MENU_H_

#include "types.h"


// Funzioni fornite da main.c
// Display mode as in the launcher: 0 windowed, 1 borderless fullscreen, 2 fullscreen
int Host_GetDisplayMode(void);
void Host_SetDisplayMode(int mode);
// Audio output on (EnableAudio) and its device reopened at another frequency
bool Host_AudioOn(void);
void Host_SetAudioFreq(int freq);
void Host_SetAudioOutput(bool on, int freq, int samples, int channels);
// Window title with the frames per second (DisplayPerfInTitle)
void Host_SetPerfInTitle(bool on);
void Host_SetVSync(bool on);
int Host_GetVolume();
// Vibrazione dei controller aperti: forza dei due motori (0-1, pesante e
// leggero) e durata; si scala con l'opzione Rumble (spenta = niente). Una
// chiamata nuova prende il posto di quella in corso
void Host_Rumble(float low, float high, int ms);
void Host_AdjustVolume(int step);
bool Host_IsOpenGL();
// A game controller is connected
bool Host_PadConnected(void);
bool Host_TriggersAvailable(void);
bool Host_PadHasTriggers(void);
const char *Host_PadButtonLabel(int button);
// Disegno con uno shader GLSL (per esempio Four Swords)
bool Host_HasShader();
uint32 Host_GetPpuRenderFlags();
void Host_SetPpuRenderFlags(uint32 flags);
// Stretch and linear filtering of g_config applied at once
void Host_ApplyScreenOptions(void);
// Another GLSL shader at once (NULL = none), with OpenGL only
void Host_SetShader(const char *path);
void Host_ClearInputs();
// game paused with the dimmed pause (HdMenu_Draw darkens the game, HUD and texts)
bool Host_PauseDimmed();
// The game is paused (any pause, dimmed or not)
bool Host_Paused();
void Host_Quit();

void HdMenu_ApplyConfig();
bool HdMenu_IsOpen();
// The game options to show: under the Esc menu the game is stopped and takes
// them only at its next frame, so the HUD and the overlays follow the menu
uint32 HdMenu_Features0();
void HdMenu_Open();
void HdMenu_Close();
// After loading a quick save: the continuous world option as in the save
void HdMenu_SetContinuousWorld(bool on);
// Restituiscono true se l'evento e' stato usato dal menu
bool HdMenu_HandleKey(int code, int mod, bool pressed);
bool HdMenu_HandlePadButton(int button, bool pressed);
void HdMenu_HandleStick(uint8 dir_bits);
// Disegna il menu sopra l'immagine del gioco (pixel 0x00RRGGBB)
void HdMenu_Draw(uint8 *pixels, int pitch, int width, int height, int scale);

// Mostra un breve messaggio in basso sullo schermo
void HdMenu_ShowMessage(const char *msg);
// An achievement just unlocked (hd_achieve.c): a card on the left under the
// magic bar with its name, one after the other, with the chime of a secret found
void HdMenu_ShowAchievement(const char *name);
// Rewind key held (main.c): a card says so while the game goes back
void HdMenu_SetRewinding(bool on);
// Suggerimenti dei tasti accesi e disegnabili (solo con le fasce del 16:9 o 16:10)
bool HdMenu_ButtonHintsOn(void);
// Link entra da una porta del mondo esterno: se e' la porta principale di un
// dungeon ne mostra il nome al centro
void HdMenu_ShowDungeonName(void);
// Name of dungeon d (cur_palace_index_x2 / 2), NULL out of range
const char *HdMenu_DungeonName(int d);
// Scritta del dungeon visibile
bool HdMenu_FreezeEnemies(void);
// Dungeon name on the screen (or just removed): the game is paused as for a
// text message, as on GBA (Module07_Dungeon)
bool HdMenu_DungeonNamePause(void);
// The last button pressed was on a pad (not on the keyboard)
bool HdMenu_LastInputPad(void);
// Input del fotogramma con la scritta del dungeon: as on GBA any button pressed
// removes it
int HdMenu_FilterInput(int inputs);

// Da chiamare dopo ogni frame di gioco (con l'audio bloccato)
void HdMenu_AfterFrame(void);

// Testo nitido: rettangolo (in pixel del frame) del riquadro dei dialoghi da
// ridisegnare sopra lo shader, e ingrandimento 4x per pixel art.
bool HdText_GetRect(int frame_w, int frame_h, int *x, int *y, int *w, int *h);
const uint32 *HdText_Scale4x(const uint8 *src, int src_pitch, int x, int y, int w, int h);

#endif  // ZELDA3_HD_MENU_H_
