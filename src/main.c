#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include <SDL.h>
#ifdef _WIN32
#include "platform/win32/volume_control.h"
#include <direct.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include "snes/ppu.h"

#include "types.h"
#include "variables.h"

#include "zelda_rtl.h"
#include "zelda_cpu_infra.h"

#include "config.h"
#include "assets.h"
#include "load_gfx.h"
#include "util.h"
#include "audio.h"
#include "hd_menu.h"
#include "hd_triforce.h"
#include "hd_view.h"
#include "hd_zoom.h"
#include "hd_fx.h"
#include "hd_art.h"
#include "select_file.h"
#include "hd_cheats.h"
#include "hd_achieve.h"
#include "hd_chime.h"

static bool g_run_without_emu = 0;

// Forwards
static bool LoadRom(const char *filename);
static void LoadLinkGraphics();
static void RenderNumber(uint8 *dst, size_t pitch, int n, bool big);
// (marked as the HUD, so the shader leaves it as it is)
enum { kFpsColor = kPpuLayerHud << 24 | 0xffffff, kFpsShadow = kPpuLayerHud << 24 | 0x404040 };
static void HandleInput(int keyCode, int modCode, bool pressed);
static void HandleCommand(uint32 j, bool pressed);
static bool NameTyping_HandleKey(int keyCode, int keyMod);
static int Utf8FirstChar(const char *s);
static int RemapSdlButton(int button);
static void HandleGamepadInput(int button, bool pressed);
static void HandleGamepadAxisInput(int gamepad_id, int axis, int value);
static void OpenOneGamepad(int i);
static void UpdatePadConnected(void);
static void NotePadUsed(SDL_JoystickID id);
static void HandleVolumeAdjustment(int volume_adjustment);
static void ApplyVolume(void);
static void LoadAssets();
static void SwitchDirectory();

enum {
  kDefaultFullscreen = 0,
  kMaxWindowScale = 10,
  kDefaultFreq = 44100,
  kDefaultChannels = 2,
  kDefaultSamples = 2048,
};

static const char kWindowTitle[] = "The Legend of Zelda: A Link to the Past";
static uint32 g_win_flags = SDL_WINDOW_RESIZABLE;
static SDL_Window *g_window;

static uint8 g_paused, g_turbo, g_replay_turbo = true, g_cursor = true;
static bool g_rewind_held;

// The frames for the rewind are kept only with a key or button for it
static bool RewindBound(void) {
  return Config_GetKeyForCmd(kKeys_Rewind) != 0 || Config_GetPadButtonForCmd(kKeys_Rewind) >= 0;
}
static uint8 g_current_window_scale;
static uint8 g_gamepad_buttons;
// Stick turned around (zelda_rtl.h): a full turn within kStickCircleMs, then
// the sword within kStickCircleKeepMs
enum { kStickCircleMs = 600, kStickCircleKeepMs = 400, kStickCircleTurn = 224 };  // 224/256 of a turn
bool g_stick_circle;
uint32 g_stick_circle_at;  // (ticks; also set by the local test tool)

// Before each game frame: a turn not followed by the sword in time is gone
static void StickCircle_Expire(void) {
  if (g_stick_circle && SDL_GetTicks() - g_stick_circle_at > kStickCircleKeepMs)
    g_stick_circle = false;
}

// The stick at angle (256 a turn) out of the dead zone, or back in it (in < 0)
static void StickCircle_Track(int angle) {
  static bool turning;
  static uint8 last;
  static int turn;
  static uint32 start;
  uint32 now = SDL_GetTicks();
  if (angle < 0) {
    turning = false;
    return;
  }
  if (!turning || now - start > kStickCircleMs) {
    turning = true, turn = 0, start = now;
  } else {
    int d = (int8)((uint8)angle - last);
    if ((d > 4 && turn < 0) || (d < -4 && turn > 0))
      turn = 0, start = now;  // the other way round: it starts again
    turn += d;
    if (turn >= kStickCircleTurn || turn <= -kStickCircleTurn) {
      g_stick_circle = true;
      g_stick_circle_at = now;
      turn = 0, start = now;
    }
  }
  last = (uint8)angle;
}

// The same turn made with the D-pad or the keyboard: dirs = bits 4..7 of
// g_input1_state (up, down, left, right), called when they change. They go
// round in steps of 45 or 90 degrees; going from one key to the next all of
// them can be up for a moment, and that does not break the turn. The time
// starts from the first step, not from how long the first direction was held
static void DpadCircle_Track(int dirs) {
  static const int8 kDirs[3][3] = { { 7, 0, 1 }, { 6, -1, 2 }, { 5, 4, 3 } };  // clockwise from up
  static int last = -1, turn;
  static uint32 start;
  uint32 now = SDL_GetTicks();
  int x = (dirs >> 7 & 1) - (dirs >> 6 & 1), y = (dirs >> 5 & 1) - (dirs >> 4 & 1);
  int dir = kDirs[y + 1][x + 1];
  if (dir < 0 || dir == last)
    return;
  int d = last < 0 ? 0 : (int8)((dir - last) * 32);
  last = dir;
  if (d > 64 || d < -64) {
    turn = 0, start = now;  // not a step of a turn: turned back
    return;
  }
  if (turn == 0 || (d > 0) != (turn > 0) || now - start > kStickCircleMs)
    turn = 0, start = now;
  turn += d;
  if (turn >= kStickCircleTurn || turn <= -kStickCircleTurn) {
    g_stick_circle = true;
    g_stick_circle_at = now;
    turn = 0;
  }
}
static int g_input1_state;
static bool g_display_perf;
static int g_curr_fps;
static int g_ppu_render_flags = 0;
static int g_snes_width, g_snes_height;
static int g_sdl_audio_mixer_volume = SDL_MIX_MAXVOLUME;
static struct RendererFuncs g_renderer_funcs;

// The volume heard: none with Mute (the game still makes its sound, so the
// music goes on and the rewind keeps it)
static int OutVolume(void) {
  return g_config.mute ? 0 : g_sdl_audio_mixer_volume;
}
static uint32 g_gamepad_modifiers;
static uint16 g_gamepad_last_cmd[kGamepadBtn_Count];
static bool g_running = true;
static bool g_pause_dimmed, g_pause_redraw;
static int g_display_refresh = 60;

// Frequenza dello schermo su cui si trova la finestra
static void UpdateDisplayRefresh() {
  SDL_DisplayMode mode;
  int display = SDL_GetWindowDisplayIndex(g_window);
  if (SDL_GetCurrentDisplayMode(display < 0 ? 0 : display, &mode) == 0 && mode.refresh_rate > 0)
    g_display_refresh = mode.refresh_rate;
}

static bool HighRefreshActive() {
  return g_config.high_refresh && g_display_refresh > 62;
}

void OpenGLRenderer_MotionCompose(bool on);
void OpenGLRenderer_MotionPresent(int64 cycle, float raster, float fph, bool white);

// Black / white page (LinearFiltering 2 / 3): needs OpenGL and at least
// 100 Hz, so that each 60 Hz picture has more than one refresh, and VSync,
// as its time is counted in refreshes of the screen
static bool MotionClarityActive() {
  return g_config.motion_clarity && Host_IsOpenGL() && g_display_refresh >= 100 && g_config.vsync;
}

void NORETURN Die(const char *error) {
#if defined(NDEBUG) && defined(_WIN32)
  // the launcher sets ZELDA3_LAUNCHER and shows the errors with codes itself
  if (!getenv("ZELDA3_LAUNCHER"))
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, kWindowTitle, error, NULL);
#endif
  fprintf(stderr, "Error: %s\n", error);
  exit(1);
}

void NORETURN DieCode(const char *code, const char *detail, const char *error) {
  fprintf(stderr, "LauncherError: %s%s%s\n", code, detail ? " " : "", detail ? detail : "");
  Die(error);
}

int Host_GetWindowScale(void) {
  return g_current_window_scale;
}

bool Host_CanScaleWindow(void) {
  return (SDL_GetWindowFlags(g_window) & (SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED)) == 0;
}

void ChangeWindowScale(int scale_step) {
  if (!Host_CanScaleWindow())
    return;
  int screen = SDL_GetWindowDisplayIndex(g_window);
  if (screen < 0) screen = 0;
  int max_scale = kMaxWindowScale;
  SDL_Rect bounds;
  int bt = -1, bl, bb, br;
  // note this takes into effect Windows display scaling, i.e., resolution is divided by scale factor
  if (SDL_GetDisplayUsableBounds(screen, &bounds) == 0) {
    // this call may take a while before it is reported by Windows (or not at all in my testing)
    if (SDL_GetWindowBordersSize(g_window, &bt, &bl, &bb, &br) != 0) {
      // guess based on Windows 10/11 defaults
      bl = br = bb = 1;
      bt = 31;
    }
    // Allow a scale level slightly above the max that fits on screen
    int mw = (bounds.w - bl - br + g_snes_width / 4) / g_snes_width;
    int mh = (bounds.h - bt - bb + g_snes_height / 4) / g_snes_height;
    max_scale = IntMin(mw, mh);
  }
  int new_scale = IntMax(IntMin(g_current_window_scale + scale_step, max_scale), 1);
  g_current_window_scale = new_scale;
  int w = new_scale * g_snes_width;
  int h = new_scale * g_snes_height;

  //SDL_RenderSetLogicalSize(g_renderer, w, h);
  SDL_SetWindowSize(g_window, w, h);
  if (bt >= 0) {
    // Center the window on top of the mouse
    int mx, my;
    SDL_GetGlobalMouseState(&mx, &my);
    int wx = IntMax(IntMin(mx - w / 2, bounds.x + bounds.w - bl - br - w), bounds.x + bl);
    int wy = IntMax(IntMin(my - h / 2, bounds.y + bounds.h - bt - bb - h), bounds.y + bt);
    SDL_SetWindowPosition(g_window, wx, wy);
  } else {
    SDL_SetWindowPosition(g_window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
  }
}

#define RESIZE_BORDER 20
static SDL_HitTestResult HitTestCallback(SDL_Window *win, const SDL_Point *pt, void *data) {
  uint32 flags = SDL_GetWindowFlags(win);
  if ((flags & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0 || (flags & SDL_WINDOW_FULLSCREEN) != 0)
    return SDL_HITTEST_NORMAL;

  if ((SDL_GetModState() & KMOD_CTRL) != 0)
    return SDL_HITTEST_DRAGGABLE;

  int w, h;
  SDL_GetWindowSize(win, &w, &h);

  if (pt->y < RESIZE_BORDER) {
    return (pt->x < RESIZE_BORDER) ? SDL_HITTEST_RESIZE_TOPLEFT :
           (pt->x >= w - RESIZE_BORDER) ? SDL_HITTEST_RESIZE_TOPRIGHT : SDL_HITTEST_RESIZE_TOP;
  } else if (pt->y >= h - RESIZE_BORDER) {
    return (pt->x < RESIZE_BORDER) ? SDL_HITTEST_RESIZE_BOTTOMLEFT :
           (pt->x >= w - RESIZE_BORDER) ? SDL_HITTEST_RESIZE_BOTTOMRIGHT : SDL_HITTEST_RESIZE_BOTTOM;
  } else {
    if (pt->x < RESIZE_BORDER) {
      return SDL_HITTEST_RESIZE_LEFT;
    } else if (pt->x >= w - RESIZE_BORDER) {
      return SDL_HITTEST_RESIZE_RIGHT;
    }
  }
  return SDL_HITTEST_NORMAL;
}

// Zoomed out (hd_zoom.c) a draw can take longer than a game frame: on a slow
// computer some frames are not drawn, the game keeps its speed. Called once
// for each game frame
static bool ZoomSkipsDraw(void) {
  static uint64 last;
  static double late;
  static int skipped;
  uint64 now = SDL_GetPerformanceCounter();
  late += (double)(now - last) / SDL_GetPerformanceFrequency() - 1.0 / 60;
  last = now;
  if (late < 0 || !HdZoom_Big())
    late = 0;
  if (late > 3.0 / 60)
    late = 3.0 / 60;
  if (late > 0.75 / 60 && skipped < 2) {
    skipped++;
    return true;
  }
  skipped = 0;
  return false;
}

// Turbo: one game frame in 16 is drawn (a replay: one in 128)
static bool TurboSkipsDraw(bool is_replay, uint32 frame) {
  return (g_turbo ^ (is_replay & g_replay_turbo)) && (frame & (g_turbo ? 0xf : 0x7f)) != 0;
}

// The game's picture, timed for the frames per second shown
static void DrawGamePicture(uint8 *pixel_buffer, int pitch) {
  if (g_display_perf || g_config.display_perf_title) {
    static float history[64], average;
    static int history_pos;
    uint64 before = SDL_GetPerformanceCounter();
    ZeldaDrawPpuFrame(pixel_buffer, pitch, g_ppu_render_flags);
    uint64 after = SDL_GetPerformanceCounter();
    float v = (double)SDL_GetPerformanceFrequency() / (after - before);
    average += v - history[history_pos];
    history[history_pos] = v;
    history_pos = (history_pos + 1) & 63;
    g_curr_fps = average * (1.0f / 64);
  } else {
    ZeldaDrawPpuFrame(pixel_buffer, pitch, g_ppu_render_flags);
  }
}

// Options menu open: the game under it is stopped, so its picture (HUD and
// texts too, darkened and blurred) is kept, and until something changes it only
// the menu is drawn, over it. Before, at every draw PPU, lights, water and
// blurs made the same picture again: zoomed out the menu went at 18 frames a
// second. Not with the sharp Triforce, which is made with the menu over it
static struct {
  uint32 *pixels;
  size_t cap;
  int w, h;
  float zoom;  // HdZoom_Rows it was drawn with
  bool ok;
} g_still;

static void StillPicture_Keep(const uint8 *pixels, int pitch, int w, int h) {
  g_still.ok = false;
  if (!HdMenu_UnderStill() || HdTri_Shown())
    return;
  size_t n = (size_t)w * h;
  if (n > g_still.cap) {
    free(g_still.pixels);
    g_still.pixels = (uint32 *)malloc(n * 4);
    g_still.cap = g_still.pixels ? n : 0;
    if (!g_still.cap)
      return;
  }
  for (int y = 0; y < h; y++)
    memcpy(g_still.pixels + (size_t)y * w, pixels + y * pitch, w * 4);
  HdView_KeepUi();
  g_still.w = w, g_still.h = h;
  g_still.zoom = HdZoom_Rows();
  g_still.ok = true;
}

// The kept picture in *pixels, which become those of the interface
// (HdView_BeginUi); false when it has to be drawn
static bool StillPicture_Show(uint8 **pixels, int *pitch, int w, int h) {
  if (!g_still.ok || !HdMenu_UnderStill() || w != g_still.w || h != g_still.h || g_still.zoom != HdZoom_Rows())
    return false;
  for (int y = 0; y < h; y++)
    memcpy(*pixels + y * *pitch, g_still.pixels + (size_t)y * w, w * 4);
  HdView_ResumeUi(pixels, pitch);
  return true;
}

static void DrawPpuFrameWithPerf() {
  int render_scale = PpuGetCurrentRenderScale(g_zenv.ppu, g_ppu_render_flags);
  uint8 *pixel_buffer = 0;
  int pitch = 0;
  // the zoom of the continuous world: a picture larger than the game's frame
  static uint64 last_draw;
  uint64 draw_now = SDL_GetPerformanceCounter();
  double since = last_draw ? (double)(draw_now - last_draw) / SDL_GetPerformanceFrequency() : 0;
  last_draw = draw_now;
  int pic_w, pic_h;
  HdZoom_BeforeDraw(since, g_snes_width, g_snes_height, &pic_w, &pic_h);

  pic_w *= render_scale, pic_h *= render_scale;
  g_renderer_funcs.BeginDraw(pic_w, pic_h, &pixel_buffer, &pitch);
  int tri_pitch = pitch;
  const uint8 *tri_frame = pixel_buffer;
  if (!StillPicture_Show(&pixel_buffer, &pitch, pic_w, pic_h)) {
    uint8 *picture = pixel_buffer;
    int picture_pitch = pitch;
    DrawGamePicture(pixel_buffer, pitch);
    // Pausa scurita: funziona con qualunque metodo di output. The darkening is
    // done in HdMenu_DrawUnder (Host_PauseDimmed), after the HUD and the texts
    // and before the options menu
    HdView_BeginUi(&pixel_buffer, &pitch);
    // with the GBA view the menus are a picture of their own, drawn over it
    if (HdView_Active())
      tri_frame = HdView_Scene(&tri_pitch);
    HdTri_BeforeMenu(tri_frame, tri_pitch);  // the sharp Triforce stays under it
    HdMenu_DrawUnder(pixel_buffer, pitch, g_snes_width * render_scale, g_snes_height * render_scale, render_scale);
    StillPicture_Keep(picture, picture_pitch, pic_w, pic_h);
  }
  HdMenu_Draw(pixel_buffer, pitch, g_snes_width * render_scale, g_snes_height * render_scale, render_scale);
  // the frames per second over everything: HUD, texts and menus
  if (g_display_perf) {
    RenderNumber(pixel_buffer + pitch * render_scale, pitch, g_curr_fps, render_scale == 4);
    // with the GBA view or the zoom solid also over a menu fading in or out
    for (int y = 0; HdView_Active() && y < 14; y++)
      for (int x = 0; x < 64; x++) {
        uint32 c = ((uint32 *)(pixel_buffer + y * pitch))[x];
        if (c == kFpsColor || c == kFpsShadow)
          HdView_Cover(x, y, 1, 1);
      }
  }
  HdTri_AfterMenu(tri_frame, tri_pitch);
  HdView_EndUi(pixel_buffer, pitch);
  g_renderer_funcs.EndDraw();
}

static SDL_mutex *g_audio_mutex;
static SDL_AudioDeviceID g_audio_device;  // opened in main, reopened by Host_SetAudioFreq
static uint8 *g_audiobuffer, *g_audiobuffer_cur, *g_audiobuffer_end;
static int g_frames_per_block;
static uint8 g_audio_channels;

// Turbo: l'audio avanza insieme ai frame del gioco (non a richiesta della
// scheda audio), cosi' musica, effetti e attese del chip audio accelerano
// con tutto il resto. Il tono resta normale: i campioni in piu' si saltano.
enum { kTurboRingFrames = 1 << 16 };  // campioni stereo nell'anello (potenza di 2)
static int16 *g_turbo_ring;
static int16 *g_turbo_out;
static int g_turbo_out_len;
static int64 g_turbo_wr;     // campioni scritti dal gioco
static double g_turbo_rd;    // posizione di lettura della scheda audio
static bool g_turbo_audio;

// Rewind: the sound of the game is kept (about 95 seconds at 44.1 kHz) with
// the place in it of each game frame, and while rewinding it is played
// backwards after the frames: about one sample back for each sample out, a
// little faster or slower to stay with them (ReverseAudio_Fill). The sound
// after the frame reached is dropped on release. In turbo the whole sound of
// each frame is kept, not the pieces heard: before, the rewind of a few
// seconds of turbo used up the sound of all the minute and went on silent.
// All with g_audio_mutex taken
enum { kHistFrames = 1 << 22 };  // stereo samples (power of 2)
static int16 *g_hist;
static int64 g_hist_wr;
static double g_hist_rd;
enum { kHistMarks = 4096 };  // more than the frames of the rewind (power of 2)
static int64 g_hist_mark[kHistMarks];  // place in the sound of each game frame
static uint32 g_hist_marks;            // the next one written
static double g_rev_error;             // samples the sound is behind the frames, smoothed
static bool g_audio_reverse, g_reverse_stuck;
static int g_rev_gain = 256;  // 0-256: a short fade when the rewind stops at the oldest frame
static int g_fade_in;         // samples still fading in after the rewind

static void History_Add(const int16 *src, int frames, int ch) {
  if (!g_hist)
    return;
  for (int i = 0; i < frames; i++) {
    uint32 p = (uint32)(g_hist_wr + i) & (kHistFrames - 1);
    g_hist[p * 2] = src[i * ch];
    g_hist[p * 2 + 1] = src[i * ch + (ch > 1)];
  }
  g_hist_wr += frames;
}

static void TurboAudio_Set(bool on);

// The sample being heard: the rest of the block was not played yet
static int64 History_Now(void) {
  return g_hist_wr - (g_audiobuffer_end - g_audiobuffer_cur) / (g_audio_channels * (int)sizeof(int16));
}

static void ReverseAudio_Begin(void) {
  if (!g_hist || !g_audiobuffer || g_audio_reverse)
    return;
  TurboAudio_Set(false);
  g_hist_rd = (double)History_Now();
  g_rev_error = 0;
  g_audiobuffer_cur = g_audiobuffer_end;
  g_rev_gain = 256;
  g_audio_reverse = true;
}

static void ReverseAudio_End(void) {
  if (!g_audio_reverse)
    return;
  g_audio_reverse = false;
  g_hist_wr = (int64)g_hist_rd;  // the sound after this point went with its frames
  g_fade_in = 512;        // the game's sound starts again from the frame reached
}

static void ReverseAudio_Fill(int16 *out, int frames) {
  int ch = g_audio_channels, freq = g_config.audio_freq;
  double lo = g_hist_wr > kHistFrames ? (double)(g_hist_wr - kHistFrames + 2) : 0;
  // the frames and the sound card have their own clocks: the sound follows the
  // place of the frame reached
  double error = g_hist_rd - (double)g_hist_mark[(g_hist_marks - 1) & (kHistMarks - 1)];
  if (!g_reverse_stuck && (error > freq / 2 || error < -freq / 2)) {
    g_hist_rd -= error, g_rev_error = 0;
    g_rev_gain = 0;  // far away (a pause of the computer): from there, fading in
  } else {
    g_rev_error += (error - g_rev_error) * 0.05;
  }
  double rate = 1.0 + g_rev_error / (freq / 2);
  int l = 0, r = 0;
  for (int i = 0; i < frames; i++) {
    bool more = !g_reverse_stuck && g_hist_rd > lo + rate;
    if (more && g_rev_gain < 256)
      g_rev_gain += 2;
    else if (!more && g_rev_gain > 0)
      g_rev_gain -= 2;
    if (more)
      g_hist_rd -= rate;
    int64 at = (int64)g_hist_rd;
    if (g_hist_rd >= lo && at + 1 < g_hist_wr) {
      uint32 p = (uint32)at & (kHistFrames - 1), q = (p + 1) & (kHistFrames - 1);
      double f = g_hist_rd - at;
      l = (int)(g_hist[p * 2] * (1 - f) + g_hist[q * 2] * f);
      r = (int)(g_hist[p * 2 + 1] * (1 - f) + g_hist[q * 2 + 1] * f);
    }
    int g = g_rev_gain * OutVolume() / SDL_MIX_MAXVOLUME;
    int16 *o = out + i * ch;
    o[0] = (int16)(l * g >> 8);
    if (ch > 1) o[1] = (int16)(r * g >> 8);
    for (int c = 2; c < ch; c++) o[c] = 0;
  }
}

// Da chiamare con g_audio_mutex preso
static void TurboAudio_Set(bool on) {
  if (on == g_turbo_audio)
    return;
  if (on && !g_turbo_ring) {
    g_turbo_ring = (int16 *)malloc(kTurboRingFrames * 2 * sizeof(int16));
    if (!g_turbo_ring)
      return;
  }
  g_turbo_audio = on;
  g_turbo_wr = 0, g_turbo_rd = 0;
  g_audiobuffer_cur = g_audiobuffer_end;  // il pezzo lasciato a meta' si scarta
}

// Un frame di audio per ogni frame di gioco (con g_audio_mutex preso)
static void TurboAudio_Frame(void) {
  if (!g_turbo_audio)
    return;
  int ch = g_audio_channels, n = g_frames_per_block;
  int16 *src = (int16 *)g_audiobuffer;
  ZeldaRenderAudio(src, n, ch);
  for (int i = 0; i < n; i++) {
    uint32 p = (uint32)(g_turbo_wr + i) & (kTurboRingFrames - 1);
    g_turbo_ring[p * 2] = src[i * ch];
    g_turbo_ring[p * 2 + 1] = src[i * ch + (ch > 1)];
  }
  g_turbo_wr += n;
  // for the rewind: all of it, one frame of sound for each frame of the game
  History_Add(src, n, ch);
  // Anello pieno (gioco molto piu' veloce del massimo): si salta avanti
  if (g_turbo_wr - (int64)g_turbo_rd > kTurboRingFrames - 2 * n)
    g_turbo_rd = (double)(g_turbo_wr - kTurboRingFrames / 4);
}

// Riempie l'uscita a tono normale, un campione alla volta. Quando il gioco
// ha prodotto molto piu' audio di quanto si ascolta, si salta in avanti agli
// ultimi campioni (l'audio va "a pezzi"), con una breve dissolvenza
// incrociata fra il vecchio punto e il nuovo per non sentire click
static void TurboAudio_Fill(int16 *out, int frames) {
  enum { kFade = 256 };
  int ch = g_audio_channels;
  int64 rd = (int64)g_turbo_rd, old = -1;
  int64 keep = 2 * (int64)g_frames_per_block + frames;
  if (g_turbo_wr - rd > 2 * keep) {
    old = rd;
    rd = g_turbo_wr - keep;
  }
  for (int i = 0; i < frames; i++) {
    int l = 0, r = 0;
    if (rd < g_turbo_wr) {
      uint32 p = (uint32)rd & (kTurboRingFrames - 1);
      l = g_turbo_ring[p * 2], r = g_turbo_ring[p * 2 + 1];
      rd++;
    }
    if (old >= 0 && i < kFade) {
      uint32 p = (uint32)old & (kTurboRingFrames - 1);
      l = (g_turbo_ring[p * 2] * (kFade - i) + l * i) / kFade;
      r = (g_turbo_ring[p * 2 + 1] * (kFade - i) + r * i) / kFade;
      old++;
    }
    int16 *o = out + i * ch;
    o[0] = (int16)l;
    if (ch > 1) o[1] = (int16)r;
    for (int c = 2; c < ch; c++) o[c] = 0;
  }
  g_turbo_rd = (double)rd;
}

// After every game frame with a rewind key: the frame is kept, and the sound
// played from now on is kept too (g_audio_mutex taken)
static void RewindRecord(void) {
  Rewind_Record();
  if (!g_hist && g_audiobuffer)
    g_hist = (int16 *)calloc(kHistFrames * 2, sizeof(int16));
  g_hist_mark[g_hist_marks++ & (kHistMarks - 1)] = g_audiobuffer ? History_Now() : 0;
}

// One frame back, and its place in the sound with it
static bool RewindStep(void) {
  if (!Rewind_Step())
    return false;
  g_hist_marks--;
  return true;
}

// Esc menu open (or the game paused under it): the game's sound holds, only
// our own sounds play (hd_chime.c: the menu opening, an achievement...)
static void MenuAudio_Fill(Uint8 *stream, int len) {
  int frames = len / (g_audio_channels * (int)sizeof(int16));
  SDL_memset(stream, 0, len);
  if (OutVolume() == SDL_MIX_MAXVOLUME) {
    HdChime_Mix((int16 *)stream, frames, g_audio_channels, g_config.audio_freq);
    return;
  }
  int16 tmp[512 * 2];
  int step = 512 * 2 / g_audio_channels;
  for (int done = 0; done < frames; done += step) {
    int n = IntMin(frames - done, step);
    memset(tmp, 0, n * g_audio_channels * sizeof(int16));
    HdChime_Mix(tmp, n, g_audio_channels, g_config.audio_freq);
    SDL_MixAudioFormat(stream + done * g_audio_channels * sizeof(int16), (Uint8 *)tmp, AUDIO_S16,
                       n * g_audio_channels * sizeof(int16), OutVolume());
  }
}

static void SDLCALL AudioCallback(void *userdata, Uint8 *stream, int len) {
  if (SDL_LockMutex(g_audio_mutex)) Die("Mutex lock failed!");
  if (HdMenu_IsOpen() || g_paused) {
    MenuAudio_Fill(stream, len);
    SDL_UnlockMutex(g_audio_mutex);
    return;
  }
  if (g_audio_reverse) {
    ReverseAudio_Fill((int16 *)stream, len / (g_audio_channels * (int)sizeof(int16)));
    SDL_UnlockMutex(g_audio_mutex);
    return;
  }
  if (g_turbo_audio) {
    int frames = len / (g_audio_channels * (int)sizeof(int16));
    if (OutVolume() == SDL_MIX_MAXVOLUME) {
      TurboAudio_Fill((int16 *)stream, frames);
    } else {
      if (g_turbo_out_len < len) {
        int16 *t = (int16 *)realloc(g_turbo_out, len);
        if (t)
          g_turbo_out = t, g_turbo_out_len = len;
      }
      SDL_memset(stream, 0, len);
      if (g_turbo_out_len >= len) {
        TurboAudio_Fill(g_turbo_out, frames);
        SDL_MixAudioFormat(stream, (Uint8 *)g_turbo_out, AUDIO_S16, len, OutVolume());
      }
    }
    SDL_UnlockMutex(g_audio_mutex);
    return;
  }
  int16 *start = (int16 *)stream;
  int total = len / (g_audio_channels * (int)sizeof(int16));
  while (len != 0) {
    if (g_audiobuffer_end - g_audiobuffer_cur == 0) {
      ZeldaRenderAudio((int16*)g_audiobuffer, g_frames_per_block, g_audio_channels);
      History_Add((int16 *)g_audiobuffer, g_frames_per_block, g_audio_channels);
      g_audiobuffer_cur = g_audiobuffer;
      g_audiobuffer_end = g_audiobuffer + g_frames_per_block * g_audio_channels * sizeof(int16);
    }
    int n = IntMin(len, g_audiobuffer_end - g_audiobuffer_cur);
    if (OutVolume() == SDL_MIX_MAXVOLUME) {
      memcpy(stream, g_audiobuffer_cur, n);
    } else {
      SDL_memset(stream, 0, n);
      SDL_MixAudioFormat(stream, g_audiobuffer_cur, AUDIO_S16, n, OutVolume());
    }
    g_audiobuffer_cur += n;
    stream += n;
    len -= n;
  }
  // after the rewind the game's sound fades in (it starts again elsewhere)
  for (int i = 0; i < total && g_fade_in > 0; i++, g_fade_in--) {
    int g = 512 - g_fade_in;
    for (int c = 0; c < g_audio_channels; c++)
      start[i * g_audio_channels + c] = (int16)(start[i * g_audio_channels + c] * g / 512);
  }

  ZeldaDiscardUnusedAudioFrames();
  SDL_UnlockMutex(g_audio_mutex);
}

// State for sdl renderer
static SDL_Renderer *g_renderer;
static SDL_Texture *g_texture;
static SDL_Rect g_sdl_renderer_rect;
static uint8 *g_sdl_pixels;
static int g_sdl_pitch;
static SDL_Texture *g_sdl_overlay;
static int g_sdl_overlay_w, g_sdl_overlay_h;

static bool SdlRenderer_Init(SDL_Window *window) {

  if (g_config.shader)
    fprintf(stderr, "Warning: Shaders are supported only with the OpenGL backend\n");

  SDL_Renderer *renderer = SDL_CreateRenderer(g_window, -1,
                                              g_config.output_method == kOutputMethod_SDLSoftware ? SDL_RENDERER_SOFTWARE :
                                              SDL_RENDERER_ACCELERATED | (g_config.vsync ? SDL_RENDERER_PRESENTVSYNC : 0));
  if (renderer == NULL) {
    printf("Failed to create renderer: %s\n", SDL_GetError());
    return false;
  }
  SDL_RendererInfo renderer_info;
  SDL_GetRendererInfo(renderer, &renderer_info);
  if (kDebugFlag) {
    printf("Supported texture formats:");
    for (int i = 0; i < renderer_info.num_texture_formats; i++)
      printf(" %s", SDL_GetPixelFormatName(renderer_info.texture_formats[i]));
    printf("\n");
  }
  g_renderer = renderer;
  if (!g_config.ignore_aspect_ratio)
    SDL_RenderSetLogicalSize(renderer, g_snes_width, g_snes_height);
  if (g_config.linear_filtering)
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "best");

  int tex_mult = (g_ppu_render_flags & kPpuRenderFlags_4x4Mode7) ? 4 : 1;
  g_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                g_snes_width * tex_mult, g_snes_height * tex_mult);
  if (g_texture == NULL) {
    printf("Failed to create texture: %s\n", SDL_GetError());
    return false;
  }
  return true;
}

static void SdlRenderer_Destroy() {
  SDL_DestroyTexture(g_texture);
  SDL_DestroyRenderer(g_renderer);
}

static void SdlRenderer_BeginDraw(int width, int height, uint8 **pixels, int *pitch) {
  // zoomed out the picture is larger than the texture made at the start
  int tw = 0, th = 0;
  if (g_texture)
    SDL_QueryTexture(g_texture, NULL, NULL, &tw, &th);
  if (width > tw || height > th) {
    SDL_Texture *t = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                       IntMax(width, tw), IntMax(height, th));
    if (t) {
      SDL_DestroyTexture(g_texture);
      g_texture = t;
    }
  }
  g_sdl_renderer_rect.w = width;
  g_sdl_renderer_rect.h = height;
  if (SDL_LockTexture(g_texture, &g_sdl_renderer_rect, (void **)pixels, pitch) != 0) {
    printf("Failed to lock texture: %s\n", SDL_GetError());
    return;
  }
  g_sdl_pixels = *pixels;
  g_sdl_pitch = *pitch;
}

// Premultiplied pixels over the whole window
static void SdlDrawOver(SDL_Texture **tex, int *tw, int *th, const uint32 *pixels, int w, int h) {
  if (!*tex || *tw != w || *th != h) {
    if (*tex)
      SDL_DestroyTexture(*tex);
    *tw = w, *th = h;
    *tex = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
  }
  if (!*tex)
    return;
  SDL_UpdateTexture(*tex, NULL, pixels, w * 4);
  SDL_SetTextureBlendMode(*tex, SDL_ComposeCustomBlendMode(
      SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
      SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD));
  SDL_RenderCopy(g_renderer, *tex, NULL, NULL);
}

static void SdlRenderer_EndDraw() {
  // Testo nitido: si prepara il riquadro dei dialoghi ingrandito 4x
  int rx, ry, rw, rh;
  const uint32 *overlay_pixels = NULL;
  const uint32 *view_frame = HdView_Frame();
  // as large as the interface: zoomed out the scene is larger
  int pic_w = HdZoom_Big() ? g_snes_width : g_sdl_renderer_rect.w;
  int pic_h = HdZoom_Big() ? g_snes_height : g_sdl_renderer_rect.h;
  if (HdText_GetRect(pic_w, pic_h, &rx, &ry, &rw, &rh))
    overlay_pixels = view_frame ?
        HdText_Scale4x((const uint8 *)view_frame, pic_w * 4, rx, ry, rw, rh) :
        HdText_Scale4x(g_sdl_pixels, g_sdl_pitch, rx, ry, rw, rh);
  bool hd_text = overlay_pixels != NULL;

  HdFx_VeilApply(g_sdl_pixels, g_sdl_pitch);
//  uint64 before = SDL_GetPerformanceCounter();
  SDL_UnlockTexture(g_texture);
//  uint64 after = SDL_GetPerformanceCounter();
//  float v = (double)(after - before) / SDL_GetPerformanceFrequency();
//  printf("%f ms\n", v * 1000);
  SDL_RenderClear(g_renderer);
  if (view_frame) {
    // GBA view: its part of the frame on the whole window, HUD and menus over it
    static SDL_Texture *ui_tex;
    static int ui_w, ui_h;
    static SDL_Texture *hud_tex;
    static int hud_tex_w, hud_tex_h;
    SDL_Rect part = g_sdl_renderer_rect;
    if (!HdZoom_Big())
      HdView_Rect(&part.x, &part.y, &part.w, &part.h);
    SDL_RenderCopy(g_renderer, g_texture, &part, NULL);
    int hud_w, hud_h;
    const uint32 *hud = HdView_Hud(&hud_w, &hud_h);
    if (hud)
      SdlDrawOver(&hud_tex, &hud_tex_w, &hud_tex_h, hud, hud_w, hud_h);
    SdlDrawOver(&ui_tex, &ui_w, &ui_h, HdView_Ui(), pic_w, pic_h);
  } else {
    SDL_RenderCopy(g_renderer, g_texture, &g_sdl_renderer_rect, NULL);
  }
  if (hd_text) {
    if (!g_sdl_overlay || g_sdl_overlay_w != rw * 4 || g_sdl_overlay_h != rh * 4) {
      if (g_sdl_overlay)
        SDL_DestroyTexture(g_sdl_overlay);
      g_sdl_overlay_w = rw * 4, g_sdl_overlay_h = rh * 4;
      g_sdl_overlay = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                        g_sdl_overlay_w, g_sdl_overlay_h);
    }
    if (g_sdl_overlay) {
      SDL_UpdateTexture(g_sdl_overlay, NULL, overlay_pixels, g_sdl_overlay_w * 4);
      SDL_SetTextureBlendMode(g_sdl_overlay, SDL_BLENDMODE_BLEND);
      SDL_Rect dst = { rx, ry, rw, rh };
      if (g_config.ignore_aspect_ratio) {
        int ow, oh;
        SDL_GetRendererOutputSize(g_renderer, &ow, &oh);
        dst.x = rx * ow / pic_w, dst.w = rw * ow / pic_w;
        dst.y = ry * oh / pic_h, dst.h = rh * oh / pic_h;
      }
      SDL_RenderCopy(g_renderer, g_sdl_overlay, NULL, &dst);
    }
  }
  SDL_RenderPresent(g_renderer); // vsyncs to 60 FPS?
}

static const struct RendererFuncs kSdlRendererFuncs  = {
  &SdlRenderer_Init,
  &SdlRenderer_Destroy,
  &SdlRenderer_BeginDraw,
  &SdlRenderer_EndDraw,
};

void OpenGLRenderer_Create(struct RendererFuncs *funcs, bool use_opengl_es);

// Options menu open or pause: 60 turns of the main loop a second, with the time
// of the drawing (and of the wait for the screen) inside each one. It was 16 ms
// more than that, and with VSync the menu went at 30 frames a second
static void WaitStillFrame(void) {
  static uint64 next;
  uint64 freq = SDL_GetPerformanceFrequency(), now = SDL_GetPerformanceCounter();
  next += freq / 60;
  if (now > next + freq / 60)
    next = now;  // the first one, or late: nothing to make up for
  else if (now < next)
    SDL_Delay((uint32)((next - now) * 1000 / freq));
}

#undef main
int main(int argc, char** argv) {
  argc--, argv++;
  const char *config_file = NULL;
  if (argc >= 2 && strcmp(argv[0], "--config") == 0) {
    config_file = argv[1];
    argc -= 2, argv += 2;
  } else {
    SwitchDirectory();
  }
  ParseConfigFile(config_file);
  LoadAssets();
  LoadLinkGraphics();
  HdArt_Apply();

  ZeldaInitialize();
  g_zenv.ppu->extraLeftRight = UintMin(g_config.extended_aspect_ratio, kPpuExtraLeftRight);
  // le fasce si limitano a kPpuExtraLeftRight anche per la finestra (18:9 con extend_y)
  g_snes_width = (g_zenv.ppu->extraLeftRight * 2 + 256);
  g_snes_height = (g_config.extend_y ? 240 : 224);


  // Delay actually setting those features in ram until any snapshots finish playing.
  g_wanted_zelda_features = g_config.features0;
  HdMenu_ApplyConfig();

  g_ppu_render_flags = g_config.new_renderer * kPpuRenderFlags_NewRenderer |
                       g_config.enhanced_mode7 * kPpuRenderFlags_4x4Mode7 |
                       g_config.extend_y * kPpuRenderFlags_Height240 |
                       g_config.no_sprite_limits * kPpuRenderFlags_NoSpriteLimits;
  ZeldaEnableMsu(g_config.enable_msu);
  ZeldaSetLanguage(g_config.language);

  if (g_config.fullscreen == 1)
    g_win_flags ^= SDL_WINDOW_FULLSCREEN_DESKTOP;
  else if (g_config.fullscreen == 2)
    g_win_flags ^= SDL_WINDOW_FULLSCREEN;

  // Window scale (1=100%, 2=200%, 3=300%, etc.)
  g_current_window_scale = (g_config.window_scale == 0) ? 2 : IntMin(g_config.window_scale, kMaxWindowScale);

  // audio_freq: Use common sampling rates (see user config file. values higher than 48000 are not supported.)
  if (g_config.audio_freq < 11025 || g_config.audio_freq > 48000)
    g_config.audio_freq = kDefaultFreq;

  // Currently, the SPC/DSP implementation only supports up to stereo.
  if (g_config.audio_channels < 1 || g_config.audio_channels > 2)
    g_config.audio_channels = kDefaultChannels;

  // audio_samples: power of 2
  if (g_config.audio_samples <= 0 || ((g_config.audio_samples & (g_config.audio_samples - 1)) != 0))
    g_config.audio_samples = kDefaultSamples;

#ifdef SDL_HINT_WINDOWS_DPI_AWARENESS
  // With the Windows display scale above 100% the picture is drawn in the real
  // pixels of the screen, not drawn smaller and then stretched by Windows
  SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#endif

  // set up SDL
  if(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
    printf("Failed to init SDL: %s\n", SDL_GetError());
    return 1;
  }

  bool custom_size  = g_config.window_width != 0 && g_config.window_height != 0;
  int window_width  = custom_size ? g_config.window_width  : g_current_window_scale * g_snes_width;
  int window_height = custom_size ? g_config.window_height : g_current_window_scale * g_snes_height;

  if (g_config.output_method == kOutputMethod_OpenGL ||
      g_config.output_method == kOutputMethod_OpenGL_ES) {
    g_win_flags |= SDL_WINDOW_OPENGL;
    OpenGLRenderer_Create(&g_renderer_funcs, (g_config.output_method == kOutputMethod_OpenGL_ES));
  } else {
    g_renderer_funcs = kSdlRendererFuncs;
  }

  SDL_Window* window = SDL_CreateWindow(kWindowTitle, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, window_width, window_height, g_win_flags);
  if(window == NULL) {
    printf("Failed to create window: %s\n", SDL_GetError());
    return 1;
  }
  g_window = window;
  // started in fullscreen: no mouse pointer, as when switching to it
  g_cursor = !(g_win_flags & SDL_WINDOW_FULLSCREEN);
  SDL_ShowCursor(g_cursor);
  SDL_SetWindowHitTest(window, HitTestCallback, NULL);
  UpdateDisplayRefresh();

  if (!g_renderer_funcs.Initialize(window))
    return 1;

  SDL_AudioDeviceID device = 0;
  SDL_AudioSpec want = { 0 }, have;
  g_audio_mutex = SDL_CreateMutex();
  if (!g_audio_mutex) Die("No mutex");

  if (g_config.enable_audio) {
    want.freq = g_config.audio_freq;
    want.format = AUDIO_S16;
    want.channels = g_config.audio_channels;
    want.samples = g_config.audio_samples;
    want.callback = &AudioCallback;
    device = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (device == 0) {
      printf("Failed to open audio device: %s\n", SDL_GetError());
      return 1;
    }
    g_audio_channels = have.channels;
    g_frames_per_block = (534 * have.freq) / 32000;
    g_audiobuffer = malloc(g_frames_per_block * have.channels * sizeof(int16));
    g_audio_device = device;
    ApplyVolume();
  }

  if (argc >= 1 && !g_run_without_emu)
    LoadRom(argv[0]);

#if defined(_WIN32)
  _mkdir("saves");
#else
  mkdir("saves", 0755);
#endif

  ZeldaReadSram();
  HdAch_Init();

  for (int i = 0; i < SDL_NumJoysticks(); i++)
    OpenOneGamepad(i);
  UpdatePadConnected();

  SDL_Event event;
  uint32 lastTick = SDL_GetTicks();
  uint32 curTick = 0;
  uint32 frameCtr = 0;
  bool audiopaused = true;

  if (g_config.autosave)
    HandleCommand(kKeys_Load + 0, true);

  while(g_running) {
    while(SDL_PollEvent(&event)) {
      switch(event.type) {
      case SDL_CONTROLLERDEVICEADDED:
        OpenOneGamepad(event.cdevice.which);
        UpdatePadConnected();
        break;
      case SDL_CONTROLLERDEVICEREMOVED:
        UpdatePadConnected();
        break;
      case SDL_CONTROLLERAXISMOTION:
        if (event.caxis.value > 16000 || event.caxis.value < -16000)
          NotePadUsed(event.caxis.which);
        HandleGamepadAxisInput(event.caxis.which, event.caxis.axis, event.caxis.value);
        HdMenu_HandleStick(g_gamepad_buttons);
        break;
      case SDL_CONTROLLERBUTTONDOWN:
      case SDL_CONTROLLERBUTTONUP: {
        int b = RemapSdlButton(event.cbutton.button);
        if (event.type == SDL_CONTROLLERBUTTONDOWN)
          NotePadUsed(event.cbutton.which);
        if (b >= 0)
          HandleGamepadInput(b, event.type == SDL_CONTROLLERBUTTONDOWN);
        break;
      }
      case SDL_MOUSEWHEEL:
        if (SDL_GetModState() & KMOD_CTRL && event.wheel.y != 0)
          ChangeWindowScale(event.wheel.y > 0 ? 1 : -1);
        break;
      case SDL_MOUSEBUTTONDOWN:
        if (event.button.button == SDL_BUTTON_LEFT && event.button.state == SDL_PRESSED && event.button.clicks == 2) {
          if ((g_win_flags & SDL_WINDOW_FULLSCREEN_DESKTOP) == 0 && (g_win_flags & SDL_WINDOW_FULLSCREEN) == 0 && SDL_GetModState() & KMOD_SHIFT) {
            g_win_flags ^= SDL_WINDOW_BORDERLESS;
            SDL_SetWindowBordered(g_window, (g_win_flags & SDL_WINDOW_BORDERLESS) == 0);
          }
        }
        break;
      case SDL_KEYDOWN:
        if (!HdMenu_HandleKey(event.key.keysym.sym, event.key.keysym.mod, true) &&
            !NameTyping_HandleKey(event.key.keysym.sym, event.key.keysym.mod))
          HandleInput(event.key.keysym.sym, event.key.keysym.mod, true);
        break;
      case SDL_TEXTINPUT:
        if (NameFile_TypingActive() && !HdMenu_IsOpen())
          NameFile_TypeChar(Utf8FirstChar(event.text.text));
        break;
      case SDL_KEYUP:
        if (!HdMenu_HandleKey(event.key.keysym.sym, event.key.keysym.mod, false))
          HandleInput(event.key.keysym.sym, event.key.keysym.mod, false);
        break;
      case SDL_QUIT:
        g_running = false;
        break;
      }
    }

    bool menu_open = HdMenu_IsOpen();
    bool rewinding = g_rewind_held && !g_paused && !menu_open;
    HdMenu_SetRewinding(rewinding);
    // col menu opzioni aperto l'audio e' in pausa: e' un menu "sopra" il
    // gioco (niente musica e niente suoni, anche durante la navigazione)
    // The device stays on with the menu open (also over the pause): the game
    // is silent there (AudioCallback), only the menu's own sounds play
    if ((g_paused && !menu_open) != audiopaused) {
      audiopaused = g_paused && !menu_open;
      if (g_audio_device)
        SDL_PauseAudioDevice(g_audio_device, audiopaused);
    }

    // Con il menu opzioni aperto il gioco e' fermo: si ridisegna solo
    // l'ultimo frame con il menu sopra (anche in pausa, altrimenti il menu
    // sarebbe aperto ma invisibile)
    if (menu_open) {
      DrawPpuFrameWithPerf();
      // closed during the pause: the paused frame (dimmed) is drawn again
      g_pause_redraw = true;
      WaitStillFrame();
      continue;
    }

    if (g_paused) {
      // menu closed during the pause: drawn again while its blur fades out
      if (g_pause_redraw || HdFx_MenuBlurAmount() > 0) {
        g_pause_redraw = false;
        DrawPpuFrameWithPerf();
      }
      WaitStillFrame();
      continue;
    }

    // Rewind held: one game frame back for each frame shown, 60 per second
    // (at the oldest frame kept the game stays still); released, the music
    // goes on from there and the game runs as usual
    // When drawing takes longer than a frame, more than one goes back for each
    // drawn: before, the rewind slowed down and its sound with it
    static uint64 rewind_next;  // when the next frame back is due
    if (rewinding) {
      uint64 freq = SDL_GetPerformanceFrequency(), now = SDL_GetPerformanceCounter();
      if (rewind_next == 0 || now > rewind_next + freq / 4)
        rewind_next = now;
      int steps = 0;
      do {
        SDL_LockMutex(g_audio_mutex);
        ReverseAudio_Begin();  // the sound goes backwards with the game
        g_reverse_stuck = !RewindStep();
        SDL_UnlockMutex(g_audio_mutex);
        rewind_next += freq / 60;
        now = SDL_GetPerformanceCounter();
      } while (++steps < 3 && now > rewind_next);
      DrawPpuFrameWithPerf();
      now = SDL_GetPerformanceCounter();
      if (now < rewind_next)
        SDL_Delay((uint32)((rewind_next - now) * 1000 / freq));
      lastTick = SDL_GetTicks();
      continue;
    }
    rewind_next = 0;
    SDL_LockMutex(g_audio_mutex);
    ReverseAudio_End();
    Rewind_End();
    SDL_UnlockMutex(g_audio_mutex);

    // Schermi oltre i 60 Hz: il gioco avanza a 60 frame al secondo in base al
    // tempo reale e ogni aggiornamento dello schermo (sincronizzato col
    // vsync) disegna lo scorrimento interpolato fra gli ultimi due frame.
    if ((frameCtr & 127) == 0)
      UpdateDisplayRefresh();
    // Black / white page: one loop per refresh of the screen (vsync). The
    // simulated CRT refreshes 60 times a second, counted in refreshes
    // (FRAMES_PER_HZ = Hz / 60); a game frame runs at the start of each of its
    // refreshes and the picture is shown in pieces by the motion pass
    if (MotionClarityActive() && !g_turbo) {
      static double refresh;
      static int64 last_cycle = -1;
      uint64 now = SDL_GetPerformanceCounter();
      double freq = (double)SDL_GetPerformanceFrequency();
      double fph = g_display_refresh / 60.0;
      // LCD anti-retention of the Blur Busters simulator: never an even
      // integer, or the black refreshes beat with the LCD polarity inversion
      if (fph == floor(fph) && fmod(fph, 2.0) == 0.0)
        fph += 0.001;
      int64 cycle = (int64)floor(refresh / fph);
      float raster = (float)((refresh - cycle * fph) / fph);
      if (cycle != last_cycle) {
        int frames = (last_cycle < 0 || cycle < last_cycle) ? 1 : (int)IntMin((int)(cycle - last_cycle), 3);
        for (int i = 0; i < frames; i++) {
          int hr_inputs = g_input1_state;
          if (g_input1_state & 0xf0)
            g_gamepad_buttons = 0;
          hr_inputs |= g_gamepad_buttons;
          SDL_LockMutex(g_audio_mutex);
          TurboAudio_Set(false);
          StickCircle_Expire();
          ZeldaRunFrame(hr_inputs);
          if (RewindBound())
            RewindRecord();
          HdMenu_AfterFrame(true);
          SDL_UnlockMutex(g_audio_mutex);
          frameCtr++;
        }
        last_cycle = cycle;
        OpenGLRenderer_MotionCompose(true);
        DrawPpuFrameWithPerf();
        OpenGLRenderer_MotionCompose(false);
      }
      OpenGLRenderer_MotionPresent(cycle, raster, (float)fph, g_config.motion_clarity == 2);
      refresh += 1.0;
      // without a working vsync the game would run too fast
      double spent = (SDL_GetPerformanceCounter() - now) / freq;
      double interval = 1.0 / g_display_refresh;
      if (spent < interval * 0.9)
        SDL_Delay((uint32)((interval * 0.9 - spent) * 1000.0));
      continue;
    }
    if (HighRefreshActive() && !g_turbo) {
      static uint64 last_counter;
      static double acc;
      uint64 now = SDL_GetPerformanceCounter();
      double freq = (double)SDL_GetPerformanceFrequency();
      if (last_counter == 0)
        last_counter = now;
      acc += (now - last_counter) / freq;
      last_counter = now;
      const double kFramePeriod = 1.0 / 60.0;
      if (acc > kFramePeriod * 4)
        acc = kFramePeriod * 4;  // dopo uno scatto non si recupera all'infinito
      int frames = 0;
      while (acc >= kFramePeriod && frames < 3) {
        int hr_inputs = g_input1_state;
        if (g_input1_state & 0xf0)
          g_gamepad_buttons = 0;
        hr_inputs |= g_gamepad_buttons;
        SDL_LockMutex(g_audio_mutex);
        TurboAudio_Set(false);
        StickCircle_Expire();
        ZeldaRunFrame(hr_inputs);
        if (RewindBound())
          RewindRecord();
        HdMenu_AfterFrame(true);
        SDL_UnlockMutex(g_audio_mutex);
        frameCtr++;
        acc -= kFramePeriod;
        frames++;
      }
      g_interp_alpha = (float)(acc / kFramePeriod);
      if (g_interp_alpha > 1.0f) g_interp_alpha = 1.0f;
      DrawPpuFrameWithPerf();
      g_interp_alpha = 1.0f;
      // Se il vsync non e' attivo si evita di occupare la CPU al 100%
      double spent = (SDL_GetPerformanceCounter() - now) / freq;
      double interval = 1.0 / g_display_refresh;
      if (spent < interval * 0.5)
        SDL_Delay((uint32)((interval * 0.5 - spent) * 1000.0));
      continue;
    }

    // Clear gamepad inputs when joypad directional inputs to avoid wonkiness
    int inputs = g_input1_state;
    if (g_input1_state & 0xf0)
      g_gamepad_buttons = 0;
    inputs |= g_gamepad_buttons;

    SDL_LockMutex(g_audio_mutex);
    TurboAudio_Set(g_turbo && g_audiobuffer != NULL);
    StickCircle_Expire();
    bool is_replay = ZeldaRunFrame(inputs);
    if (RewindBound())
      RewindRecord();
    TurboAudio_Frame();
    HdMenu_AfterFrame(!TurboSkipsDraw(is_replay, frameCtr + 1));
    SDL_UnlockMutex(g_audio_mutex);

    frameCtr++;

    if (TurboSkipsDraw(is_replay, frameCtr)) {
      continue;
    }
    if (ZoomSkipsDraw()) {
      lastTick += 17;
      continue;
    }

    DrawPpuFrameWithPerf();

    if (g_config.display_perf_title) {
      char title[60];
      snprintf(title, sizeof(title), "%s | FPS: %d", kWindowTitle, g_curr_fps);
      SDL_SetWindowTitle(g_window, title);
    }

    // if vsync isn't working, delay manually
    curTick = SDL_GetTicks();

    // Without it the game runs as fast as the screen: only a 60 Hz screen
    // with VSync keeps it at 60 by itself. On a faster screen, with VSync off
    // or with the software renderer (never in sync) it ran at 120, 144 or
    // more frames a second, too fast
    bool vsync = g_config.vsync && g_config.output_method != kOutputMethod_SDLSoftware;
    if (!g_config.disable_frame_delay || !vsync || g_display_refresh > 62) {
      static const uint8 delays[3] = { 17, 17, 16 }; // 60 fps
      lastTick += delays[frameCtr % 3];

      if (lastTick > curTick) {
        uint32 delta = lastTick - curTick;
        if (delta > 500) {
          lastTick = curTick - 500;
          delta = 500;
        }
//        printf("Sleeping %d\n", delta);
        SDL_Delay(delta);
      } else if (curTick - lastTick > 500) {
        lastTick = curTick;
      }
    }
  }
  // Finestra chiusa con il menu opzioni aperto: le impostazioni si salvano lo stesso
  HdMenu_Close();
  if (g_config.autosave)
    HandleCommand(kKeys_Save + 0, true);

  // clean sdl
  if (g_config.enable_audio) {
    SDL_PauseAudioDevice(g_audio_device, 1);
    SDL_CloseAudioDevice(g_audio_device);
  }

  SDL_DestroyMutex(g_audio_mutex);
  free(g_audiobuffer);
  free(g_turbo_ring);
  free(g_turbo_out);
  free(g_hist);

  g_renderer_funcs.Destroy();

  SDL_DestroyWindow(window);
  SDL_Quit();
  //SaveConfigFile();
  return 0;
}

static void RenderDigit(uint8 *dst, size_t pitch, int digit, uint32 color, bool big) {
  static const uint8 kFont[] = {
    0x1c, 0x36, 0x63, 0x63, 0x63, 0x63, 0x63, 0x63, 0x36, 0x1c,
    0x18, 0x1c, 0x1e, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x7e,
    0x3e, 0x63, 0x60, 0x30, 0x18, 0x0c, 0x06, 0x03, 0x63, 0x7f,
    0x3e, 0x63, 0x60, 0x60, 0x3c, 0x60, 0x60, 0x60, 0x63, 0x3e,
    0x30, 0x38, 0x3c, 0x36, 0x33, 0x7f, 0x30, 0x30, 0x30, 0x78,
    0x7f, 0x03, 0x03, 0x03, 0x3f, 0x60, 0x60, 0x60, 0x63, 0x3e,
    0x1c, 0x06, 0x03, 0x03, 0x3f, 0x63, 0x63, 0x63, 0x63, 0x3e,
    0x7f, 0x63, 0x60, 0x60, 0x30, 0x18, 0x0c, 0x0c, 0x0c, 0x0c,
    0x3e, 0x63, 0x63, 0x63, 0x3e, 0x63, 0x63, 0x63, 0x63, 0x3e,
    0x3e, 0x63, 0x63, 0x63, 0x7e, 0x60, 0x60, 0x60, 0x30, 0x1e,
  };
  const uint8 *p = kFont + digit * 10;
  if (!big) {
    for (int y = 0; y < 10; y++, dst += pitch) {
      int v = *p++;
      for (int x = 0; v; x++, v >>= 1) {
        if (v & 1)
          ((uint32 *)dst)[x] = color;
      }
    }
  } else {
    for (int y = 0; y < 10; y++, dst += pitch * 2) {
      int v = *p++;
      for (int x = 0; v; x++, v >>= 1) {
        if (v & 1) {
          ((uint32 *)dst)[x * 2 + 1] = ((uint32 *)dst)[x * 2] = color;
          ((uint32 *)(dst+pitch))[x * 2 + 1] = ((uint32 *)(dst + pitch))[x * 2] = color;
        }
      }
    }
  }
}

static void RenderNumber(uint8 *dst, size_t pitch, int n, bool big) {
  char buf[32], *s;
  int i;
  sprintf(buf, "%d", n);
  for (s = buf, i = 2 * 4; *s; s++, i += 8 * 4)
    RenderDigit(dst + ((pitch + i + 4) << big), pitch, *s - '0', kFpsShadow, big);
  for (s = buf, i = 2 * 4; *s; s++, i += 8 * 4)
    RenderDigit(dst + (i << big), pitch, *s - '0', kFpsColor, big);
}

static void HandleCommand_Locked(uint32 j, bool pressed);

static uint8 g_zoom_held;  // keys of the zoom held, one bit for each

static void HandleCommand(uint32 j, bool pressed) {
  if (j <= kKeys_Controls_Last) {
    static const uint8 kKbdRemap[] = { 0, 4, 5, 6, 7, 2, 3, 8, 0, 9, 1, 10, 11 };
    int old_dirs = g_input1_state & 0xf0;
    if (pressed)
      g_input1_state |= 1 << kKbdRemap[j];
    else
      g_input1_state &= ~(1 << kKbdRemap[j]);
    if ((g_input1_state & 0xf0) != old_dirs)
      DpadCircle_Track(g_input1_state & 0xf0);
    return;
  }

  if (j == kKeys_Turbo) {
    g_turbo = pressed;
    return;
  }
  if (j >= kKeys_ZoomIn && j <= kKeys_ZoomOut_Last) {  // held: hd_zoom.c
    int bit = 1 << (j - kKeys_ZoomIn);
    g_zoom_held = pressed ? g_zoom_held | bit : g_zoom_held & ~bit;
    int in = (g_zoom_held & 7) != 0, out = (g_zoom_held >> 3) != 0;
    HdZoom_Key(out - in);
    return;
  }
  if (j == kKeys_Rewind) {  // held: the main loop goes back
    g_rewind_held = pressed;
    return;
  }
  if (j == kKeys_LT || j == kKeys_RT) {  // the same input bits as the pad's LT and RT
    int bit = j == kKeys_LT ? 1 << 12 : 1 << 13;
    if (pressed)
      g_input1_state |= bit;
    else
      g_input1_state &= ~bit;
    return;
  }

  // Everything that might access audio state
  // (like SaveLoad and Reset) must have the lock.
  SDL_LockMutex(g_audio_mutex);
  HandleCommand_Locked(j, pressed);
  SDL_UnlockMutex(g_audio_mutex);
}

void ZeldaApuLock() {
  SDL_LockMutex(g_audio_mutex);
}

void ZeldaApuUnlock() {
  SDL_UnlockMutex(g_audio_mutex);
}


static void HandleCommand_Locked(uint32 j, bool pressed) {
  if (!pressed)
    return;
  if (j <= kKeys_Load_Last) {
    SaveLoadSlot(kSaveLoad_Load, j - kKeys_Load);
  } else if (j <= kKeys_Save_Last) {
    SaveLoadSlot(kSaveLoad_Save, j - kKeys_Save);
  } else if (j <= kKeys_Replay_Last) {
    SaveLoadSlot(kSaveLoad_Replay, j - kKeys_Replay);
  } else if (j <= kKeys_LoadRef_Last) {
    SaveLoadSlot(kSaveLoad_Load, 256 + j - kKeys_LoadRef);
  } else if (j <= kKeys_ReplayRef_Last) {
    SaveLoadSlot(kSaveLoad_Replay, 256 + j - kKeys_ReplayRef);
  } else {
    switch (j) {
    // trucchi: i tasti funzionano solo se accesi nel launcher ([Cheats])
    case kKeys_CheatLife: if (g_config.cheats.refill) PatchCommand('w'); break;
    case kKeys_CheatEquipment: if (g_config.cheats.refill) PatchCommand('W'); break;
    case kKeys_CheatKeys: if (g_config.cheats.give_key) PatchCommand('o'); break;
    case kKeys_CheatWalkThroughWalls: if (g_config.cheats.no_clip) PatchCommand('E'); break;
    case kKeys_CheatKillLink: Cheats_RequestKill(); break;
    case kKeys_ClearKeyLog: PatchCommand('k'); break;
    case kKeys_StopReplay: PatchCommand('l'); break;
    case kKeys_Fullscreen:
      // from either fullscreen back to the window (the exclusive one too,
      // chosen in the options menu or with Fullscreen = 2)
      if (g_win_flags & SDL_WINDOW_FULLSCREEN)
        g_win_flags &= ~SDL_WINDOW_FULLSCREEN_DESKTOP;
      else
        g_win_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
      SDL_SetWindowFullscreen(g_window, g_win_flags & SDL_WINDOW_FULLSCREEN_DESKTOP);
      g_cursor = !(g_win_flags & SDL_WINDOW_FULLSCREEN);
      SDL_ShowCursor(g_cursor);
      break;
    case kKeys_Reset:
      ZeldaReset(true);
      break;
    case kKeys_Pause: g_paused = !g_paused; g_pause_dimmed = false; break;
    case kKeys_PauseDimmed:
      // Il frame scurito viene ridisegnato dal ciclo principale, cosi'
      // funziona anche con OpenGL (prima si usava solo il renderer SDL).
      g_paused = !g_paused;
      g_pause_dimmed = g_paused;
      g_pause_redraw = g_paused;
      break;
    case kKeys_ReplayTurbo: g_replay_turbo = !g_replay_turbo; break;
    case kKeys_WindowBigger: ChangeWindowScale(1); break;
    case kKeys_WindowSmaller: ChangeWindowScale(-1); break;
    case kKeys_DisplayPerf: g_display_perf ^= 1; break;
    case kKeys_ToggleRenderer:
      // the old renderer knows nothing of the wide screen, the layers the HD
      // effects read and the moved view: the key does nothing while any of them is on
      if (!(g_ppu_render_flags & kPpuRenderFlags_NewRenderer) || !Config_NeedsNewRenderer())
        g_ppu_render_flags ^= kPpuRenderFlags_NewRenderer;
      break;
    case kKeys_VolumeUp:
    case kKeys_VolumeDown: HandleVolumeAdjustment(j == kKeys_VolumeUp ? 1 : -1); break;
    case kKeys_HdMenu: HdMenu_Open(); break;
    default: assert(0);
    }
  }
}

// The buttons of the pad, LT and RT included
static bool IsGameButton(int cmd) {
  return cmd != 0 && cmd <= kKeys_Controls_Last || cmd == kKeys_LT || cmd == kKeys_RT;
}

static void HandleInput(int keyCode, int keyMod, bool pressed) {
  int j = FindCmdForSdlKey(keyCode, keyMod);
  // A button of the game pressed while Ctrl, Alt or Shift is held (Shift can
  // be a button too) counts as the plain key, unless the combination has a
  // command of its own
  if (j == 0 && pressed && (keyMod & (KMOD_CTRL | KMOD_ALT | KMOD_SHIFT))) {
    int k = FindCmdForSdlKey(keyCode, 0);
    if (IsGameButton(k))
      j = k;
  }
  if (j != 0)
    HandleCommand(j, pressed);
  // Un tasto di gioco lasciato mentre si tiene Ctrl, Alt o Maiusc (per
  // esempio dopo Ctrl+E del no clip) si legge come "Ctrl+tasto" e non
  // corrisponde piu' al tasto premuto: restava premuto e Link continuava a
  // camminare da solo. Al rilascio il tasto senza modificatori si lascia sempre.
  if (!pressed && (keyMod & (KMOD_CTRL | KMOD_ALT | KMOD_SHIFT))) {
    int k = FindCmdForSdlKey(keyCode, 0);
    if (k != j && (IsGameButton(k) || k == kKeys_Turbo || k == kKeys_Rewind ||
                   (k >= kKeys_ZoomIn && k <= kKeys_ZoomOut_Last)))
      HandleCommand(k, false);
  }
}

// Naming Link with a pad connected: the keyboard writes the name instead of
// pressing pad buttons. Keys with Ctrl or Alt and the other commands
// (savestates, window...) keep working; characters arrive as SDL_TEXTINPUT.
static bool NameTyping_HandleKey(int keyCode, int keyMod) {
  if (!NameFile_TypingActive() || HdMenu_IsOpen() || (keyMod & (KMOD_CTRL | KMOD_ALT)))
    return false;
  switch (keyCode) {
  case SDLK_BACKSPACE: NameFile_TypeKey(kNameKey_Back); return true;
  case SDLK_DELETE: NameFile_TypeKey(kNameKey_Delete); return true;
  case SDLK_LEFT: NameFile_TypeKey(kNameKey_Left); return true;
  case SDLK_RIGHT: NameFile_TypeKey(kNameKey_Right); return true;
  case SDLK_RETURN: case SDLK_KP_ENTER: NameFile_TypeKey(kNameKey_Enter); return true;
  }
  if (keyCode >= 32 && keyCode < 127)
    return true;
  int j = FindCmdForSdlKey(keyCode, keyMod);
  return j >= kKeys_Controls && j <= kKeys_Controls_Last;
}

// First character of a UTF-8 string, Latin-1 range only (else -1)
static int Utf8FirstChar(const char *s) {
  const uint8 *p = (const uint8 *)s;
  if (p[0] < 0x80)
    return p[0] ? p[0] : -1;
  if ((p[0] & 0xe0) == 0xc0 && (p[1] & 0xc0) == 0x80) {
    int c = (p[0] & 0x1f) << 6 | (p[1] & 0x3f);
    return c < 0x100 ? c : -1;
  }
  return -1;
}

// Counted only when a pad is added or removed (SDL events), not every frame
static bool g_pad_connected, g_pad_triggers;
// Family of the pad used last, for the names of shoulders and triggers on screen
enum { kPadFamily_Xbox, kPadFamily_PlayStation, kPadFamily_Nintendo };
static int g_pad_family;

static int PadFamily(SDL_GameController *c) {
  switch (SDL_GameControllerGetType(c)) {
  case SDL_CONTROLLER_TYPE_PS3:
  case SDL_CONTROLLER_TYPE_PS4:
#if SDL_VERSION_ATLEAST(2, 0, 14)
  case SDL_CONTROLLER_TYPE_PS5:
#endif
    return kPadFamily_PlayStation;
  case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO:
#if SDL_VERSION_ATLEAST(2, 24, 0)
  case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
  case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
  case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
#endif
    return kPadFamily_Nintendo;
  default:  // Xbox and unknown pads
    return kPadFamily_Xbox;
  }
}

static void NotePadUsed(SDL_JoystickID id) {
  SDL_GameController *c = SDL_GameControllerFromInstanceID(id);
  int family = c ? PadFamily(c) : g_pad_family;
  if (family != g_pad_family)
    HdMenu_UnderChanged();  // the names of the buttons in the item menu
  g_pad_family = family;
}

// A modern pad has the LT and RT triggers in its SDL mapping; a pad shaped like
// the SNES one has only L and R, so its options for LT and RT stay off
static void UpdatePadConnected(void) {
  HdMenu_UnderChanged();
  g_pad_connected = g_pad_triggers = false;
  for (int i = 0; i < SDL_NumJoysticks(); i++) {
    if (!SDL_IsGameController(i))
      continue;
    SDL_GameController *c = SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i));
    if (!g_pad_connected && c)  // until a pad is used: the first one
      g_pad_family = PadFamily(c);
    g_pad_connected = true;
    if (c && SDL_GameControllerHasAxis(c, SDL_CONTROLLER_AXIS_TRIGGERLEFT) &&
        SDL_GameControllerHasAxis(c, SDL_CONTROLLER_AXIS_TRIGGERRIGHT))
      g_pad_triggers = true;
  }
}

bool Host_PadConnected(void) {
  return g_pad_connected;
}

bool Host_PadHasTriggers(void) {
  return g_pad_triggers;
}

// Name of a pad button on screen: shoulders and triggers as written on the
// pad used last (LB/LT, L1/L2, L/ZL); the ini keeps the names of config.c
const char *Host_PadButtonLabel(int button) {
  static const char *const kNames[3][4] = {
    { "LB", "RB", "LT", "RT" }, { "L1", "R1", "L2", "R2" }, { "L", "R", "ZL", "ZR" },
  };
  int i = button == kGamepadBtn_L1 ? 0 : button == kGamepadBtn_R1 ? 1 :
          button == kGamepadBtn_LT ? 2 : button == kGamepadBtn_RT ? 3 : -1;
  return i >= 0 ? kNames[g_pad_family][i] : Config_PadButtonName(button);
}

// LT and RT can be pressed: a pad with triggers is connected or the keyboard
// has a key for one of them (KeyMap LT/RT)
bool Host_TriggersAvailable(void) {
  return g_pad_triggers || Config_GetKeyForCmd(kKeys_LT) != 0 || Config_GetKeyForCmd(kKeys_RT) != 0;
}

static void OpenOneGamepad(int i) {
  if (SDL_IsGameController(i)) {
    SDL_GameController *controller = SDL_GameControllerOpen(i);
    if (!controller)
      fprintf(stderr, "Could not open gamepad %d: %s\n", i, SDL_GetError());
  }
}

static int RemapSdlButton(int button) {
  switch (button) {
  case SDL_CONTROLLER_BUTTON_A: return kGamepadBtn_A;
  case SDL_CONTROLLER_BUTTON_B: return kGamepadBtn_B;
  case SDL_CONTROLLER_BUTTON_X: return kGamepadBtn_X;
  case SDL_CONTROLLER_BUTTON_Y: return kGamepadBtn_Y;
  case SDL_CONTROLLER_BUTTON_BACK: return kGamepadBtn_Back;
  case SDL_CONTROLLER_BUTTON_GUIDE: return kGamepadBtn_Guide;
  case SDL_CONTROLLER_BUTTON_START: return kGamepadBtn_Start;
  case SDL_CONTROLLER_BUTTON_LEFTSTICK: return kGamepadBtn_L3;
  case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return kGamepadBtn_R3;
  case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return kGamepadBtn_L1;
  case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return kGamepadBtn_R1;
  case SDL_CONTROLLER_BUTTON_DPAD_UP: return kGamepadBtn_DpadUp;
  case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return kGamepadBtn_DpadDown;
  case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return kGamepadBtn_DpadLeft;
  case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return kGamepadBtn_DpadRight;
  default: return -1;
  }
}

static void HandleGamepadInput(int button, bool pressed) {
  if (!!(g_gamepad_modifiers & (1 << button)) == pressed)
    return;
  g_gamepad_modifiers ^= 1 << button;
  // LT and RT with no command of their own: L and R that never hold items
  // (input bits 12-13, beyond the SNES pad; NMI_ReadJoypads keeps them apart).
  // Not when LT/RT were moved to another button ([GamepadMap] LT/RT)
  int lr2_bit = button == kGamepadBtn_LT ? 1 << 12 : button == kGamepadBtn_RT ? 1 << 13 : 0;
  if (lr2_bit && Config_GetPadButtonForCmd(button == kGamepadBtn_LT ? kKeys_LT : kKeys_RT) >= 0)
    lr2_bit = 0;
  if (!pressed)
    g_input1_state &= ~lr2_bit;
  if (HdMenu_HandlePadButton(button, pressed)) {
    g_gamepad_last_cmd[button] = 0;
    return;
  }
  if (pressed) {
    g_gamepad_last_cmd[button] = FindCmdForGamepadButton(button, g_gamepad_modifiers);
    // an SNES-style pad (no triggers) has no LT and RT, not even on other buttons
    if (!g_pad_triggers && (g_gamepad_last_cmd[button] == kKeys_LT || g_gamepad_last_cmd[button] == kKeys_RT))
      g_gamepad_last_cmd[button] = 0;
  }
  if (g_gamepad_last_cmd[button] != 0)
    HandleCommand(g_gamepad_last_cmd[button], pressed);
  else if (pressed)
    g_input1_state |= lr2_bit;
}

// The one volume of the game (0-100), the MSU music included: in the
// Windows mixer for the game, or in the SDL mixer
static void ApplyVolume(void) {
#if SYSTEM_VOLUME_MIXER_AVAILABLE
  SetApplicationVolume(g_config.volume);
#else
  g_sdl_audio_mixer_volume = g_config.volume * SDL_MIX_MAXVOLUME / 100;
#endif
}

// Volume keys and the options menu: 5% a step, kept in the ini as the
// launcher shows it
static void HandleVolumeAdjustment(int volume_adjustment) {
  g_config.volume = (uint8)IntMin(IntMax(0, g_config.volume + volume_adjustment * 5), 100);
  ApplyVolume();
  printf("[Volume]=%i\n", g_config.volume);
  IniValue v = { "[Sound]", "Volume" };
  snprintf(v.value, sizeof(v.value), "%d", g_config.volume);
  Config_WriteIniValues(&v, 1);
}

// Approximates atan2(y, x) normalized to the [0,4) range
// with a maximum error of 0.1620 degrees
// normalized_atan(x) ~ (b x + x^2) / (1 + 2 b x + x^2)
static float ApproximateAtan2(float y, float x) {
  uint32 sign_mask = 0x80000000;
  float b = 0.596227f;
  // Extract the sign bits
  uint32 ux_s = sign_mask & *(uint32 *)&x;
  uint32 uy_s = sign_mask & *(uint32 *)&y;
  // Determine the quadrant offset
  float q = (float)((~ux_s & uy_s) >> 29 | ux_s >> 30);
  // Calculate the arctangent in the first quadrant
  float bxy_a = b * x * y;
  if (bxy_a < 0.0f) bxy_a = -bxy_a;  // avoid fabs
  float num = bxy_a + y * y;
  float atan_1q = num / (x * x + bxy_a + num + 0.000001f);
  // Translate it to the proper quadrant
  uint32_t uatan_2q = (ux_s ^ uy_s) | *(uint32 *)&atan_1q;
  return q + *(float *)&uatan_2q;
}

static void HandleGamepadAxisInput(int gamepad_id, int axis, int value) {
  static int last_gamepad_id, last_x, last_y;
  if (axis == SDL_CONTROLLER_AXIS_LEFTX || axis == SDL_CONTROLLER_AXIS_LEFTY) {
    // ignore other gamepads unless they have a big input
    if (last_gamepad_id != gamepad_id) {
      if (value > -16000 && value < 16000)
        return;
      last_gamepad_id = gamepad_id;
      last_x = last_y = 0;
    }
    // -32768 on both axes (full up-left) would overflow x*x + y*y below
    if (value < -32767)
      value = -32767;
    *(axis == SDL_CONTROLLER_AXIS_LEFTX ? &last_x : &last_y) = value;
    int buttons = 0;
    if (last_x * last_x + last_y * last_y >= 10000 * 10000) {
      // in the non deadzone part, divide the circle into eight 45 degree
      // segments rotated by 22.5 degrees that control which direction to move.
      // todo: do this without floats?
      static const uint8 kSegmentToButtons[8] = {
        1 << 4,           // 0 = up
        1 << 4 | 1 << 7,  // 1 = up, right
        1 << 7,           // 2 = right
        1 << 7 | 1 << 5,  // 3 = right, down
        1 << 5,           // 4 = down
        1 << 5 | 1 << 6,  // 5 = down, left
        1 << 6,           // 6 = left
        1 << 6 | 1 << 4,  // 7 = left, up
      };
      uint8 angle = (uint8)(int)(ApproximateAtan2(last_y, last_x) * 64.0f + 0.5f);
      buttons = kSegmentToButtons[(uint8)(angle + 16 + 64) >> 5];
      StickCircle_Track(angle);
    } else {
      StickCircle_Track(-1);
    }
    g_gamepad_buttons = buttons;
  } else if ((axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT)) {
    if (value < 12000 || value >= 16000)  // hysteresis
      HandleGamepadInput(axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? kGamepadBtn_LT : kGamepadBtn_RT, value >= 12000);
  }
}

static bool LoadRom(const char *filename) {
  size_t length = 0;
  uint8 *file = ReadWholeFile(filename, &length);
  if(!file) Die("Failed to read file");
  bool result = EmuInitialize(file, length);
  free(file);
  return result;
}

static bool ParseLinkGraphics(uint8 *file, size_t length) {
  if (length < 27 || memcmp(file, "ZSPR", 4) != 0)
    return false;
  uint32 pixel_offs = DWORD(file[9]);
  uint32 pixel_length = WORD(file[13]);
  uint32 palette_offs = DWORD(file[15]);
  uint32 palette_length = WORD(file[19]);
  if ((uint64)pixel_offs + pixel_length > length ||
      (uint64)palette_offs + palette_length > length ||
      pixel_length != 0x7000)
    return false;
  if (kPalette_ArmorAndGloves_SIZE != 150 || kLinkGraphics_SIZE != 0x7000)
    Die("ParseLinkGraphics: Invalid asset sizes");
  memcpy(kLinkGraphics, file + pixel_offs, 0x7000);
  if (palette_length >= 120)
    memcpy(kPalette_ArmorAndGloves, file + palette_offs, 120);
  if (palette_length >= 124)
    memcpy(kGlovesColor, file + palette_offs + 120, 4);
  return true;
}

// The warning shown when the Link sprite cannot be used. The sprite is chosen
// in the launcher, so the warning has its languages: Italian when the game is
// in Italian (as the launcher), English otherwise
static void LinkGraphicsWarning(const char *path, bool missing) {
  bool it = g_config.language && StringEqualsNoCase(g_config.language, "it");
  const char *text = it ?
      (missing ? "Lo sprite non \xc3\xa8 stato trovato. Verificare che non sia stato spostato, rinominato o eliminato.\nVerr\xc3\xa0 usato l'aspetto classico di Link."
               : "Lo sprite non \xc3\xa8 valido.\nVerr\xc3\xa0 usato l'aspetto classico di Link.") :
      (missing ? "The sprite was not found. Check that it has not been moved, renamed or deleted.\nLink's classic look will be used."
               : "The sprite is not valid.\nLink's classic look will be used.");
  char buf[1024];
  snprintf(buf, sizeof(buf), "%s\n(%s)", text, path);
  SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, kWindowTitle, buf, NULL);
}

static void LoadLinkGraphics() {
  if (g_config.link_graphics) {
    fprintf(stderr, "Loading Link Graphics: %s\n", g_config.link_graphics);
    size_t length = 0;
    uint8 *file = ReadWholeFile(g_config.link_graphics, &length);
    // A missing or invalid sprite file is not fatal: a window tells the
    // player, the file is dropped and the normal Link is used, as if no
    // sprite had been chosen.
    if (file == NULL || !ParseLinkGraphics(file, length)) {
      fprintf(stderr, "Unable to load Link Graphics, using the normal Link\n");
      LinkGraphicsWarning(g_config.link_graphics, file == NULL);
      g_config.link_graphics = NULL;
    }
    free(file);
  }
}


const uint8 *g_asset_ptrs[kNumberOfAssets];
uint32 g_asset_sizes[kNumberOfAssets];

static void LoadAssets() {
  size_t length = 0;
  uint8 *data = ReadWholeFile("zelda3_assets.dat", &length);
  if (!data) {
    size_t bps_length, bps_src_length;
    uint8 *bps, *bps_src;
    bps = ReadWholeFile("zelda3_assets.bps", &bps_length);
    if (!bps)
      DieCode("assets_missing", NULL, "Failed to read zelda3_assets.dat. Please see the README for information about how you get this file.");
    bps_src = ReadWholeFile("zelda3.sfc", &bps_src_length);
    if (!bps_src)
      Die("Missing file: zelda3.sfc");
    data = ApplyBps(bps_src, bps_src_length, bps, bps_length, &length);
    if (!data)
      Die("Unable to apply zelda3_assets.bps. Please make sure you got the right version of 'zelda3.sfc'");
  }

  static const char kAssetsSig[] = { kAssets_Sig };

  if (length < 16 + 32 + 32 + 8 + kNumberOfAssets * 4 ||
      memcmp(data, kAssetsSig, 48) != 0 ||
      *(uint32*)(data + 80) != kNumberOfAssets)
    DieCode("assets_invalid", NULL, "Invalid assets file");

  uint32 offset = 88 + kNumberOfAssets * 4 + *(uint32 *)(data + 84);

  for (size_t i = 0; i < kNumberOfAssets; i++) {
    uint32 size = *(uint32 *)(data + 88 + i * 4);
    offset = (offset + 3) & ~3;
    if ((uint64)offset + size > length)
      DieCode("assets_corrupt", NULL, "Assets file corruption");
    g_asset_sizes[i] = size;
    g_asset_ptrs[i] = data + offset;
    offset += size;
  }

  Palette_ApplyDimFlashFloor((g_config.features0 & kFeatures0_DimFlashes) != 0);
}

// Go some steps up and find zelda3.ini
static void SwitchDirectory() {
  char buf[4096];
  if (!getcwd(buf, sizeof(buf) - 32))
    return;
  size_t pos = strlen(buf);

  for (int step = 0; pos != 0 && step < 3; step++) {
    memcpy(buf + pos, "/zelda3.ini", 12);
    FILE *f = fopen(buf, "rb");
    if (f) {
      fclose(f);
      buf[pos] = 0;
      if (step != 0) {
        printf("Found zelda3.ini in %s\n", buf);
        int err = chdir(buf);
        (void)err;
      }
      return;
    }
    pos--;
    while (pos != 0 && buf[pos] != '/' && buf[pos] != '\\')
      pos--;
  }
}

MemBlk FindInAssetArray(int asset, int idx) {
  return FindIndexInMemblk((MemBlk) { g_asset_ptrs[asset], g_asset_sizes[asset] }, idx);
}

// ---------------------------------------------------------------------------
// Funzioni usate dal menu opzioni (hd_menu.c)

int Host_GetDisplayMode(void) {
  if ((g_win_flags & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN_DESKTOP)
    return 1;
  return (g_win_flags & SDL_WINDOW_FULLSCREEN) ? 2 : 0;
}

void Host_SetDisplayMode(int mode) {
  uint32 f = mode == 1 ? SDL_WINDOW_FULLSCREEN_DESKTOP : mode == 2 ? SDL_WINDOW_FULLSCREEN : 0;
  g_win_flags = (g_win_flags & ~SDL_WINDOW_FULLSCREEN_DESKTOP) | f;
  g_config.fullscreen = mode;
  SDL_SetWindowFullscreen(g_window, f);
  g_cursor = (mode == 0);
  SDL_ShowCursor(g_cursor);
}

bool Host_AudioOn(void) {
  return g_audio_device != 0;
}

// The sound output from the options menu, at once: turned on or off, or the
// device opened again with another frequency (MSU needs 44100, OPUZ 48000),
// buffer or number of channels. The game's sound is made for any of them;
// the sound kept for the rewind is dropped (it was in the old format). Left
// paused: the options menu is open, and the main loop resumes it on closing
void Host_SetAudioOutput(bool on, int freq, int samples, int channels) {
  if (on == (g_audio_device != 0) && (!on || (freq == g_config.audio_freq &&
      samples == g_config.audio_samples && channels == g_config.audio_channels)))
    return;
  if (g_audio_device) {
    SDL_PauseAudioDevice(g_audio_device, 1);
    SDL_CloseAudioDevice(g_audio_device);
    g_audio_device = 0;
  }
  g_config.enable_audio = on;
  g_config.audio_freq = freq;
  g_config.audio_samples = samples;
  g_config.audio_channels = channels;
  if (!on)
    return;
  SDL_AudioSpec want = { 0 }, have;
  want.freq = freq;
  want.format = AUDIO_S16;
  want.channels = channels;
  want.samples = samples;
  want.callback = &AudioCallback;
  SDL_AudioDeviceID device = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
  if (!device) {
    printf("Failed to open audio device: %s\n", SDL_GetError());
    g_config.enable_audio = false;
    return;
  }
  SDL_LockMutex(g_audio_mutex);
  g_audio_channels = have.channels;
  g_frames_per_block = (534 * have.freq) / 32000;
  free(g_audiobuffer);
  g_audiobuffer = malloc(g_frames_per_block * have.channels * sizeof(int16));
  g_audiobuffer_cur = g_audiobuffer_end = g_audiobuffer;
  g_hist_wr = 0, g_hist_rd = 0;
  memset(g_hist_mark, 0, sizeof(g_hist_mark));
  g_turbo_wr = 0, g_turbo_rd = 0;
  SDL_UnlockMutex(g_audio_mutex);
  SDL_PauseAudioDevice(device, 1);
  g_audio_device = device;
  ApplyVolume();
}

void Host_SetAudioFreq(int freq) {
  if (g_audio_device)
    Host_SetAudioOutput(true, freq, g_config.audio_samples, g_config.audio_channels);
}

void Host_SetPerfInTitle(bool on) {
  g_config.display_perf_title = on;
  if (!on)
    SDL_SetWindowTitle(g_window, kWindowTitle);
}


// VSync turned on or off from the options menu, at once
void Host_SetVSync(bool on) {
  g_config.vsync = on;
  if (Host_IsOpenGL())
    SDL_GL_SetSwapInterval(on ? 1 : 0);
  else if (g_renderer)
    SDL_RenderSetVSync(g_renderer, on ? 1 : 0);
}

int Host_GetVolume() {
  return g_config.volume;
}

void Host_AdjustVolume(int step) {
  HandleVolumeAdjustment(step);
}

void Host_Rumble(float low, float high, int ms) {
  static const float kScale[4] = { 0, 0.4f, 0.7f, 1.0f };
  float k = kScale[g_config.rumble & 3];
  if (k == 0 || ms <= 0 || g_rewind_frame)
    return;
  low = low < 0 ? 0 : low > 1 ? 1 : low;
  high = high < 0 ? 0 : high > 1 ? 1 : high;
  // tutti i controller aperti (OpenOneGamepad); chi non vibra lo ignora
  for (int i = 0; i < SDL_NumJoysticks(); i++) {
    SDL_GameController *gc = SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i));
    if (gc)
      SDL_GameControllerRumble(gc, (uint16)(low * k * 0xffff), (uint16)(high * k * 0xffff), (uint32)ms);
  }
}

bool Host_IsOpenGL() {
  return g_config.output_method == kOutputMethod_OpenGL || g_config.output_method == kOutputMethod_OpenGL_ES;
}

bool OpenGLRenderer_HasShader(void);
bool Host_HasShader() {
  return Host_IsOpenGL() && OpenGLRenderer_HasShader();
}

uint32 Host_GetPpuRenderFlags() {
  return g_ppu_render_flags;
}

void Host_SetPpuRenderFlags(uint32 flags) {
  g_ppu_render_flags = flags;
}

// Stretch (IgnoreAspectRatio) and linear filtering changed by the menu: OpenGL
// reads them at every frame, SDL needs its logical size and scale mode again
void Host_ApplyScreenOptions(void) {
  if (Host_IsOpenGL() || !g_renderer)
    return;
  bool stretch = g_config.ignore_aspect_ratio;
  SDL_RenderSetLogicalSize(g_renderer, stretch ? 0 : g_snes_width, stretch ? 0 : g_snes_height);
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, g_config.linear_filtering ? "best" : "nearest");
#if SDL_VERSION_ATLEAST(2, 0, 12)
  SDL_ScaleMode mode = g_config.linear_filtering ? SDL_ScaleModeBest : SDL_ScaleModeNearest;
  SDL_SetTextureScaleMode(g_texture, mode);
  if (g_sdl_overlay)
    SDL_SetTextureScaleMode(g_sdl_overlay, mode);
#endif
}

void OpenGLRenderer_SetShader(const char *path);
// Another GLSL shader at once (the menu's Four Swords shader); NULL = none.
// Shaders are drawn by OpenGL only
void Host_SetShader(const char *path) {
  g_config.shader = path;
  if (Host_IsOpenGL())
    OpenGLRenderer_SetShader(path);
}

void Host_ClearInputs() {
  g_input1_state = 0;
  g_gamepad_buttons = 0;
  // released while the menu took the keys
  g_rewind_held = false;
  g_zoom_held = 0;
  HdZoom_Key(0);
}

bool Host_PauseDimmed() {
  return g_paused && g_pause_dimmed;
}

bool Host_Paused() {
  return g_paused;
}

void Host_Quit() {
  g_running = false;
}
