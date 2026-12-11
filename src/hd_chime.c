// Sounds of our own, made here note by note (no samples), mixed over the
// game's sound (ZeldaRenderAudio) or alone while the Esc menu holds the game
// (AudioCallback):
// - achievement: short and soft (0.7 seconds), a D major chord that rises in
//   a quick cascade (D4 and F#5 together, then A5, then D6) over a gentle
//   swell, with a faint high sparkle;
// - Esc menu opening and closing: two soft, almost pure "bubbles", rising
//   (G5 to E6) when it opens and falling (E6 to B5) when it closes.
//   Closing, the game's sound starts again: it stays silent under the
//   first bubble and comes back as the second one fades.
#include "hd_chime.h"
#include <math.h>
#include <string.h>

#define kTwoPi 6.283185307179586

typedef struct ChimeNote {
  float start;   // seconds from the beginning of the sound
  float freq;    // Hz
  float amp;     // peak level (1 = full scale)
  float decay;   // seconds for the level to fall to 1/e
} ChimeNote;

// Partial: ratio to the note, level, how much faster it fades
typedef float ChimePartial[3];

typedef struct ChimeSound {
  const ChimeNote *notes;
  int note_count;
  const ChimePartial *partials;
  int partial_count;
  float length;  // seconds
  float attack;  // the swell of each note, seconds
  float fade;    // fade out at the very end, seconds
  float duck;    // > 0: the game's sound is silent until then and comes
                 // back by the end (the menu closing: the game starts
                 // again under it), seconds
} ChimeSound;

static const ChimeNote kAchNotes[] = {
  { 0.000f, 293.66f, 0.18f, 0.26f },   // D4, the warm base
  { 0.000f, 739.99f, 0.24f, 0.22f },   // F#5
  { 0.070f, 880.00f, 0.27f, 0.22f },   // A5
  { 0.140f, 1174.66f, 0.24f, 0.24f },  // D6
  { 0.165f, 3520.00f, 0.032f, 0.10f }, // A7, the sparkle
};

static const ChimeNote kOpenNotes[] = {
  { 0.000f, 783.99f, 0.13f, 0.075f },  // G5
  { 0.080f, 1318.51f, 0.12f, 0.090f }, // E6
};

static const ChimeNote kCloseNotes[] = {
  { 0.000f, 1318.51f, 0.10f, 0.065f }, // E6
  { 0.070f, 987.77f, 0.11f, 0.085f },  // B5
};

// Bell: a little off at the top, the glassy touch
static const ChimePartial kBell[] = {
  { 1.0f, 1.00f, 1.0f },
  { 2.0f, 0.28f, 1.8f },
  { 3.01f, 0.10f, 2.6f },
  { 4.17f, 0.06f, 3.5f },
};

// Bubble: almost a pure tone
static const ChimePartial kBubble[] = {
  { 1.0f, 1.00f, 1.0f },
  { 2.0f, 0.08f, 2.0f },
};

#define COUNT(a) (int)(sizeof(a) / sizeof((a)[0]))
static const ChimeSound kSounds[kChime_Count] = {
  { kAchNotes, COUNT(kAchNotes), kBell, COUNT(kBell), 0.70f, 0.040f, 0.10f, 0 },
  { kOpenNotes, COUNT(kOpenNotes), kBubble, COUNT(kBubble), 0.42f, 0.012f, 0.08f, 0 },
  { kCloseNotes, COUNT(kCloseNotes), kBubble, COUNT(kBubble), 0.38f, 0.012f, 0.08f, 0.16f },
};

// One voice per sound, so they do not cut each other
static volatile int g_requests[kChime_Count];  // HdChime_Play calls (game thread)
static int g_taken[kChime_Count];              // requests seen by the mixer (audio thread)
static double g_pos[kChime_Count] = { -1, -1, -1 };  // seconds into the sound, -1 = none

void HdChime_Play(int which) {
  if (which >= 0 && which < kChime_Count)
    g_requests[which]++;
}

// Level of sound s at time t (seconds), -1..1
static float ChimeAt(const ChimeSound *s, double t) {
  float v = 0;
  for (int i = 0; i < s->note_count; i++) {
    const ChimeNote *n = &s->notes[i];
    double u = t - n->start;
    if (u < 0)
      continue;
    // a soft swell instead of a strike
    float att = u < s->attack ? (float)(u / s->attack) : 1.0f;
    for (int k = 0; k < s->partial_count; k++) {
      float env = att * expf(-(float)u * s->partials[k][2] / n->decay);
      if (env < 1e-4f)
        continue;
      v += n->amp * s->partials[k][1] * env * (float)sin(kTwoPi * n->freq * s->partials[k][0] * u);
    }
  }
  if (t > s->length - s->fade)
    v *= (float)((s->length - t) / s->fade);
  return v;
}

// The swords of the Four Sword palace. The GBA has two sounds of its own
// there that the SNES game has nowhere, not even reversed or slowed down
// (compared with all its effects and samples): they are made here from
// scratch, following the GBA's notes, overtones and levels as measured on
// each sound played alone.
// - Sword rising: a breath of air (noise through a band that slides from
//   2.4 to 3.8 kHz) that swells by 24 dB in 0.135 seconds, stays and stops
//   at 0.245; then a thin metallic buzz (2064 Hz and a few overtones, the
//   same as the flash at the end of the fight) that dies away by 0.465
// - Swords flying: a buzzing hum, its overtones up to the 8th only 10-19 dB
//   below the note, in cycles of 0.8 seconds: a dip of 75 ms, then the note
//   starts again at 65 Hz and rises steadily (to 97 Hz), swelling for
//   0.35 seconds; in the last 0.15 seconds the note fades a little while
//   the 2nd and 3rd overtones grow, so it brightens. It goes on while the
//   game asks for it, frame by frame
#define kFallLength 0.465
#define kFlyBeat 0.8
// levels: the GBA's, as measured
#define kFallNoise 0.356f
#define kFallBuzz 0.038f
#define kFlyLevel 0.2f  // 70% of the GBA's: at full level it is too loud to the ear

static volatile int g_fall_requests, g_fly_seq;   // game thread
static int g_fall_taken, g_fly_seen;               // audio thread
static double g_fall_pos = -1;                     // seconds into the breath, -1 = none
static float g_fall_bp[4];                         // band-pass state: x1 x2 y1 y2
static float g_fall_lp[2];                         // low-pass states: 6 kHz, 500 Hz
static uint32 g_noise = 0x1234567;
static double g_fly_pos = -1, g_fly_phase;         // seconds into the hum; its phase (cycles)
static double g_fly_since, g_fly_level;            // seconds since the last frame that asked; fade

void HdChime_SwordFall(void) {
  g_fall_requests++;
}

void HdChime_SwordsFlying(void) {
  g_fly_seq++;
}

// The end of the fight: three more sounds of the GBA's own, made the same
// way from its timing, pitch and swell (all at the GBA's level).
// The GBA tunes them 17 cents below A = 440.
// - Swords turning: two voices a major sixth apart, soft as a triangle (the
//   3rd harmonic 21 dB down), each note struck and dying away. First they
//   fall from G#5/F6 to C3/G#3 through G#, G, D#, C, 12 pairs closer and
//   closer (14 frames apart, then 13, 12... down to 8); then, a pair every
//   8 frames, they go up and down between G2/F4 and D#4/C6. It goes on while
//   the game asks for it, frame by frame
// - Swords flying to Link: three bright rings (the 8th, 13th, 29th and 34th
//   harmonics of 502.85 Hz) of 0.27 seconds, 0.675 seconds apart, each with
//   three low knocks
// - The flash: a breath of noise (sampled at 8 kHz, so nothing much above
//   it) that swells for 70 ms and stops at 0.13 seconds, then a thin buzz
//   (2064 Hz and its overtones, beating at 243 Hz) that dies away by 0.37
static const uint8 kHumIntro[12][2] = {
  { 80, 89 }, { 79, 87 }, { 75, 84 }, { 72, 80 }, { 68, 77 }, { 67, 75 },
  { 63, 72 }, { 60, 68 }, { 56, 65 }, { 55, 63 }, { 51, 60 }, { 48, 56 },
};
static const uint8 kHumIntroFrame[12] = { 0, 14, 27, 39, 50, 60, 69, 77, 85, 93, 101, 109 };
static const uint8 kHumWave[12][2] = {
  { 43, 65 }, { 48, 68 }, { 51, 72 }, { 55, 75 }, { 56, 77 }, { 60, 80 },
  { 63, 84 }, { 60, 80 }, { 56, 77 }, { 55, 75 }, { 51, 72 }, { 48, 68 },
};
#define kHumWaveStart 117
#define kFinaleSwordsLength (2 * 0.675 + 0.27)
#define kFlashLength 0.37

static volatile int g_hum_seq, g_fswords_requests, g_flash_requests;  // game thread
static int g_hum_seen, g_fswords_taken, g_flash_taken;                // audio thread
static double g_hum_pos = -1, g_hum_since, g_hum_level, g_hum_phase[2];
static int g_hum_note = -1;
static double g_fswords_pos = -1, g_flash_pos = -1, g_flash_clock;
static uint16 g_flash_lfsr;
static float g_flash_bp[4];                        // band-pass state: x1 x2 y1 y2

void HdChime_FinaleHum(void) {
  g_hum_seq++;
}

void HdChime_FinaleSwords(void) {
  g_fswords_requests++;
}

void HdChime_FinaleFlash(void) {
  g_flash_requests++;
}

static float Noise(void) {
  g_noise = g_noise * 1664525u + 1013904223u;
  return (float)(int32)g_noise * (1.0f / 2147483648.0f);
}

// The thin buzz after the breath of air: harmonics of 121.4 Hz (2064 Hz, its
// overtones and the beats around them), as the GBA's
static float SwordBuzz(double u) {
  static const float kPart[6][2] = {
    { 17, 1.0f }, { 34, 0.18f }, { 36, 0.11f }, { 53, 0.1f }, { 70, 0.3f }, { 104, 0.11f },
  };
  float b = 0;
  for (int i = 0; i < 6; i++)
    b += kPart[i][1] * (float)sin(kTwoPi * 121.4 * kPart[i][0] * u + i * 1.3);
  return b;
}

static float SwordFallAt(double t, int freq) {
  float v = 0;
  if (t < 0.245) {
    // band-pass (RBJ, constant peak, Q 1.5) on white noise, center sliding up
    double f = 2400 + 1400 * t / 0.245;
    double w = kTwoPi * f / freq, alpha = sin(w) / (2 * 1.5);
    double a0 = 1 + alpha;
    float x = Noise();
    float y = (float)((alpha * x - alpha * g_fall_bp[1] + 2 * cos(w) * g_fall_bp[2] - (1 - alpha) * g_fall_bp[3]) / a0);
    g_fall_bp[1] = g_fall_bp[0], g_fall_bp[0] = x, g_fall_bp[3] = g_fall_bp[2], g_fall_bp[2] = y;
    // as the GBA's: softer above 6 kHz, and a little low rumble (one-pole
    // filters at 6 kHz and 500 Hz)
    float k6 = 1 - expf(-(float)(kTwoPi * 6000 / freq)), k05 = 1 - expf(-(float)(kTwoPi * 500 / freq));
    g_fall_lp[0] += k6 * (y - g_fall_lp[0]);
    g_fall_lp[1] += k05 * (x - g_fall_lp[1]);
    y = g_fall_lp[0] + 0.25f * g_fall_lp[1];
    // 24 dB up in 0.135 seconds (even in dB), then full, then cut
    float env = t < 0.135 ? powf(10, -1.2f * (1 - (float)(t / 0.135))) : 1.0f;
    if (t > 0.24)
      env *= (float)((0.245 - t) / 0.005);
    v += kFallNoise * env * y;
  }
  double u = t - 0.245;
  if (u >= 0) {
    float env = u < 0.003 ? (float)(u / 0.003) : u < 0.085 ? 1.0f : expf(-(float)(u - 0.085) / 0.054f);
    if (t > kFallLength - 0.005)
      env *= (float)((kFallLength - t) / 0.005);
    v += kFallBuzz * env * SwordBuzz(u);
  }
  return v;
}

static float SwordsFlyingAt(double t, int freq) {
  // overtones of the hum, against the note (measured in the middle of a cycle)
  static const float kHarm[12] = {
    1.0f, 0.32f, 0.16f, 0.16f, 0.16f, 0.16f, 0.18f, 0.11f, 0.056f, 0.045f, 0.025f, 0.056f,
  };
  double u = fmod(t, kFlyBeat);
  // the dip (falling over 12 ms, then 16 dB down), then the swell, even in dB
  float db = u < 0.012 ? -16 * (float)(u / 0.012) : u < 0.075 ? -16.0f :
             u < 0.35 ? -10 + 10 * (float)((u - 0.075) / 0.275) : 0.0f;
  float env = powf(10, db / 20);
  // the brighter end: the note 7 dB down, the 2nd and 3rd overtones 5 up
  float w = u < 0.64 ? 0.0f : u > 0.76 ? 1.0f : (float)((u - 0.64) / 0.12);
  float g1 = powf(10, -7 * w / 20), g23 = powf(10, 5 * w / 20);
  double f0 = 65.4 + 42 * u;
  g_fly_phase += f0 / freq;
  g_fly_phase -= floor(g_fly_phase);
  float hum = 0;
  for (int h = 1; h <= 30; h++) {
    float a = h <= 12 ? kHarm[h - 1] : 0.03f * 13 / h;
    if (h == 1)
      a *= g1;
    else if (h <= 3)
      a *= g23;
    // each with its own phase, so the waveform has no sharp pulse
    hum += a * (float)sin(kTwoPi * h * g_fly_phase + h * h * 0.9);
  }
  return kFlyLevel * env * hum;
}

static double MidiFreq(int key) {
  return 440 * pow(2, (key - 69 - 0.17) / 12);
}

// Note n of the turning swords: the pair of keys and when it starts (frames)
static int HumNote(int n, const uint8 **keys) {
  if (n < 12) {
    *keys = kHumIntro[n];
    return kHumIntroFrame[n];
  }
  *keys = kHumWave[(n - 12) % 12];
  return kHumWaveStart + (n - 12) * 8;
}

static float HumAt(double t, int freq) {
  const uint8 *keys;
  double frame = t * 60;
  int n = g_hum_note < 0 ? 0 : g_hum_note;
  while (HumNote(n + 1, &keys) <= frame)
    n++;
  g_hum_note = n;
  double u = t - HumNote(n, &keys) / 60.0;  // seconds into the note
  float env = (float)(u < 0.002 ? u / 0.002 : exp(-u / 0.2));
  float v = 0;
  for (int i = 0; i < 2; i++) {
    g_hum_phase[i] += MidiFreq(keys[i]) / freq;
    g_hum_phase[i] -= floor(g_hum_phase[i]);
    double p = kTwoPi * g_hum_phase[i];
    v += (float)(sin(p) + 0.03 * sin(2 * p) + 0.09 * sin(3 * p) + 0.012 * sin(5 * p) + 0.013 * sin(6 * p));
  }
  return 0.2f * env * v;
}

static float FinaleSwordsAt(double t) {
  static const float kPart[4][2] = { { 8, 0.036f }, { 13, 0.021f }, { 29, 0.0072f }, { 34, 0.0045f } };
  double u = fmod(t, 0.675);
  if (u >= 0.27)
    return 0;
  float env = u < 0.003 ? (float)(u / 0.003) : u < 0.21 ? 1.0f : (float)((0.27 - u) / 0.06);
  float v = 0;
  for (int i = 0; i < 4; i++)
    v += kPart[i][1] * (float)sin(kTwoPi * 502.85 * kPart[i][0] * u + i);
  v *= env;
  // a low knock at 0, 0.1 and 0.2 seconds, each softer
  double d = fmod(u, 0.1);
  if (d < 0.02)
    v += (1.0f - 0.3f * (int)(u / 0.1)) * 0.24f * expf(-(float)d / 0.004f) * (float)sin(kTwoPi * 120 * d);
  return v;
}

static float FlashAt(double t, int freq) {
  float v = 0;
  if (t < 0.13) {
    // the noise channel's long sequence, clocked at 8192 Hz
    g_flash_clock += 8192.0 / freq;
    while (g_flash_clock >= 1) {
      g_flash_clock -= 1;
      g_flash_lfsr = (g_flash_lfsr >> 1) ^ (g_flash_lfsr & 1 ? 0x6000 : 0);
    }
    // through a band around 2 kHz (RBJ, constant peak, Q 0.7): little below
    // 500 Hz or above 8 kHz
    double w = kTwoPi * 2000 / freq, alpha = sin(w) / (2 * 0.7), a0 = 1 + alpha;
    float x = g_flash_lfsr & 1 ? 1.0f : -1.0f;
    float y = (float)((alpha * x - alpha * g_flash_bp[1] + 2 * cos(w) * g_flash_bp[2] - (1 - alpha) * g_flash_bp[3]) / a0);
    g_flash_bp[1] = g_flash_bp[0], g_flash_bp[0] = x, g_flash_bp[3] = g_flash_bp[2], g_flash_bp[2] = y;
    float env = t < 0.07 ? 0.25f + 0.75f * (float)(t / 0.07) : t < 0.115 ? 1.0f : (float)((0.13 - t) / 0.015);
    v += 0.193f * env * y;
  }
  double u = t - 0.125;
  if (u >= 0) {
    // harmonics of 121.4 Hz: 2064 Hz, its overtones and the beats around them
    static const float kPart[9][2] = {
      { 17, 1.0f }, { 19, 0.09f }, { 34, 0.5f }, { 36, 0.35f }, { 51, 0.22f },
      { 53, 0.28f }, { 70, 0.2f }, { 104, 0.11f }, { 121, 0.09f },
    };
    float env = u < 0.003 ? (float)(u / 0.003) : u < 0.085 ? 1.0f : expf(-(float)(u - 0.085) / 0.06f);
    if (t > kFlashLength - 0.005)
      env *= (float)((kFlashLength - t) / 0.005);
    float b = 0;
    for (int i = 0; i < 9; i++)
      b += kPart[i][1] * (float)sin(kTwoPi * 121.4 * kPart[i][0] * u + i * 1.3);
    v += 0.032f * env * b / 1.6f;
  }
  return v;
}

// A sign cut by the sword. Another sound the GBA has of its own (nothing in
// the SNES game is like it, not even reversed or slowed down), made the same
// way from the GBA's sound played alone:
// - a dry crack of wood: noise ringing at a few fixed pitches (strongest
//   around 2 and 2.35 kHz, then 1.1-1.7 kHz, 750-850 Hz and 375-440 Hz,
//   weaker up to 4.8 kHz), that swells by 13 dB in 75 ms, stays until 0.1
//   seconds and dies away by 0.11;
// - 57 ms of silence, then the thin metallic buzz of the swords (2064 Hz and
//   its overtones) that comes up in 40 ms and fades evenly to nothing at
//   0.39 seconds
#define kSignCutLength 0.39
// levels: the GBA's, as measured
#define kSignCrackLevel 0.75f
#define kSignCrackFloor 0.1f  // the noise between the rings, against them
#define kSignBuzzLevel 0.071f
// center (Hz), level against the strongest, sharpness (Q)
static const float kSignCrack[15][3] = {
  { 2000, 1.40f, 22 }, { 2344, 0.89f, 12 }, { 1563, 0.56f, 16 }, { 1125, 0.53f, 12 },
  { 375, 0.50f, 3 }, { 844, 0.49f, 4 }, { 438, 0.46f, 3 }, { 750, 0.45f, 4 },
  { 1281, 0.45f, 6 }, { 1688, 0.37f, 18 }, { 2781, 0.31f, 22 }, { 3188, 0.29f, 17 },
  { 4344, 0.25f, 28 }, { 3500, 0.25f, 28 }, { 4813, 0.24f, 26 },
};
static volatile int g_sign_requests;  // game thread
static int g_sign_taken;              // audio thread
static double g_sign_pos = -1;
static float g_sign_bp[15][4];        // band-pass states: x1 x2 y1 y2
static float g_sign_hp, g_sign_lp;    // the floor under the rings: 300 Hz - 9 kHz

void HdChime_SignCut(void) {
  g_sign_requests++;
}

static float SignCutAt(double t, int freq) {
  float v = 0;
  if (t < 0.11) {
    float x = Noise(), y = 0;
    for (int i = 0; i < 15; i++) {
      // RBJ band-pass, constant peak
      double w = kTwoPi * kSignCrack[i][0] / freq, alpha = sin(w) / (2 * kSignCrack[i][2]);
      double a0 = 1 + alpha;
      float *s = g_sign_bp[i];
      float r = (float)((alpha * x - alpha * s[1] + 2 * cos(w) * s[2] - (1 - alpha) * s[3]) / a0);
      s[1] = s[0], s[0] = x, s[3] = s[2], s[2] = r;
      y += kSignCrack[i][1] * r;
    }
    float k9 = 1 - expf(-(float)(kTwoPi * 9000 / freq)), k03 = 1 - expf(-(float)(kTwoPi * 300 / freq));
    g_sign_lp += k9 * (x - g_sign_lp);
    g_sign_hp += k03 * (g_sign_lp - g_sign_hp);
    y += kSignCrackFloor * (g_sign_lp - g_sign_hp);
    // 13 dB up in 75 ms (even in dB), then full, then out by 0.11
    float env = t < 0.075 ? powf(10, -0.65f * (1 - (float)(t / 0.075))) : t < 0.1 ? 1.0f :
                (float)((0.11 - t) / 0.01);
    v += kSignCrackLevel * env * y;
  }
  double u = t - 0.167;
  if (u >= 0) {
    // the swords' buzz, with the overtones it has here
    static const float kPart[8][2] = {
      { 17, 1.0f }, { 19, 0.08f }, { 34, 0.166f }, { 36, 0.106f },
      { 51, 0.073f }, { 53, 0.092f }, { 70, 0.176f }, { 104, 0.094f },
    };
    float env = u < 0.04 ? 0.2f + 0.8f * (float)(u / 0.04) : (float)((kSignCutLength - t) / (kSignCutLength - 0.207));
    float b = 0;
    for (int i = 0; i < 8; i++)
      b += kPart[i][1] * (float)sin(kTwoPi * 121.4 * kPart[i][0] * u + i * 1.3);
    v += kSignBuzzLevel * env * b;
  }
  return v;
}

static void MixSign(int16 *buf, int samples, int channels, int freq) {
  double dt = 1.0 / freq;
  int req = g_sign_requests;
  if (req != g_sign_taken) {
    g_sign_taken = req, g_sign_pos = 0;
    memset(g_sign_bp, 0, sizeof(g_sign_bp));
    g_sign_hp = g_sign_lp = 0;
  }
  for (int i = 0; i < samples && g_sign_pos >= 0; i++) {
    int x = (int)(SignCutAt(g_sign_pos, freq) * 32767.0f);
    g_sign_pos += dt;
    if (g_sign_pos >= kSignCutLength)
      g_sign_pos = -1;
    for (int c = 0; c < channels; c++) {
      int s = buf[i * channels + c] + x;
      buf[i * channels + c] = (int16)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
    }
  }
}

static void MixFinale(int16 *buf, int samples, int channels, int freq) {
  double dt = 1.0 / freq;
  int seq = g_hum_seq;
  if (seq != g_hum_seen) {
    g_hum_seen = seq, g_hum_since = 0;
    if (g_hum_pos < 0)
      g_hum_pos = 0, g_hum_level = 1, g_hum_note = -1, g_hum_phase[0] = g_hum_phase[1] = 0;
  }
  int req = g_fswords_requests;
  if (req != g_fswords_taken)
    g_fswords_taken = req, g_fswords_pos = 0;
  req = g_flash_requests;
  if (req != g_flash_taken)
    g_flash_taken = req, g_flash_pos = 0, g_flash_clock = 0, g_flash_lfsr = 0x4000;
  if (g_flash_pos == 0)
    memset(g_flash_bp, 0, sizeof(g_flash_bp));
  if (g_hum_pos < 0 && g_fswords_pos < 0 && g_flash_pos < 0)
    return;
  for (int i = 0; i < samples; i++) {
    float v = 0;
    if (g_hum_pos >= 0) {
      // out over 30 ms once no frame asked for it for 100 ms
      g_hum_since += dt;
      if (g_hum_since >= 0.1)
        g_hum_level -= dt / 0.03;
      if (g_hum_level <= 0) {
        g_hum_pos = -1;
      } else {
        v += (float)g_hum_level * HumAt(g_hum_pos, freq);
        g_hum_pos += dt;
      }
    }
    if (g_fswords_pos >= 0) {
      v += FinaleSwordsAt(g_fswords_pos);
      g_fswords_pos += dt;
      if (g_fswords_pos >= kFinaleSwordsLength)
        g_fswords_pos = -1;
    }
    if (g_flash_pos >= 0) {
      v += FlashAt(g_flash_pos, freq);
      g_flash_pos += dt;
      if (g_flash_pos >= kFlashLength)
        g_flash_pos = -1;
    }
    int x = (int)(v * 32767.0f);
    for (int c = 0; c < channels; c++) {
      int s = buf[i * channels + c] + x;
      buf[i * channels + c] = (int16)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
    }
  }
}

static void MixSwords(int16 *buf, int samples, int channels, int freq) {
  double dt = 1.0 / freq;
  int req = g_fall_requests;
  if (req != g_fall_taken) {
    g_fall_taken = req, g_fall_pos = 0;
    memset(g_fall_bp, 0, sizeof(g_fall_bp));
    memset(g_fall_lp, 0, sizeof(g_fall_lp));
  }
  int seq = g_fly_seq;
  if (seq != g_fly_seen) {
    g_fly_seen = seq, g_fly_since = 0;
    if (g_fly_pos < 0)
      g_fly_pos = 0, g_fly_phase = 0, g_fly_level = 0;
  }
  if (g_fall_pos < 0 && g_fly_pos < 0)
    return;
  for (int i = 0; i < samples; i++) {
    float v = 0;
    if (g_fall_pos >= 0) {
      v += SwordFallAt(g_fall_pos, freq);
      g_fall_pos += dt;
      if (g_fall_pos >= kFallLength)
        g_fall_pos = -1;
    }
    if (g_fly_pos >= 0) {
      // in over 80 ms; out over 60 ms once no frame asked for it for 100 ms
      g_fly_since += dt;
      if (g_fly_since < 0.1)
        g_fly_level = g_fly_level + dt / 0.08 > 1 ? 1 : g_fly_level + dt / 0.08;
      else
        g_fly_level -= dt / 0.06;
      if (g_fly_level <= 0) {
        g_fly_pos = -1;
      } else {
        v += (float)g_fly_level * SwordsFlyingAt(g_fly_pos, freq);
        g_fly_pos += dt;
      }
    }
    int x = (int)(v * 32767.0f);
    for (int c = 0; c < channels; c++) {
      int s = buf[i * channels + c] + x;
      buf[i * channels + c] = (int16)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
    }
  }
}

// The continue / save menu opening and closing. The GBA has a sound for each
// (the SNES game has none, nor anything like them): two soft voices a sixth
// apart, close to pure tones (a few faint overtones and undertones), each
// note sliding up into tune from half a semitone below in 30 ms. Made from
// scratch following the GBA's notes, times and levels as measured on each
// sound played alone; the voices are held at the GBA's mixing rate (10560 Hz)
// like there, which gives them its faint high shimmer.
// - Opening (0.7 s): E5+B5 twice, then B4+G#5 and G#5+E6, the upper voice of
//   each pair 1 frame after the lower, and an echo of each pair about 0.26 s
//   later, 15 dB lower, until the sound stops
// - Closing (0.28 s): B4+G#5, G#4+E5, G#5+E6, a pair every 4 frames
typedef struct GbaToneNote {
  float start;  // seconds from the beginning of the sound
  float freq;   // Hz, as measured (a little under tune, as there)
  float level;  // the held level (1 = full scale); the strike is 3 dB above
  float len;    // seconds until the note is let go
} GbaToneNote;
#define kGbaToneRate 10560.0
#define kGbaToneRelease 0.018  // seconds for a note let go to fall to 1/e
// The voice: ratio to the note, level. The GBA's wave repeats only every 4
// cycles, a little different each time: so it also has quarters of the note
// (3/4 the strongest), 18-27 dB below
static const double kGbaTonePartials[][2] = {
  { 1, 1 }, { 0.75, 0.12 }, { 3, 0.09 }, { 0.5, 0.063 }, { 1.25, 0.056 },
  { 0.25, 0.045 }, { 2, 0.045 }, { 1.5, 0.018 }, { 1.75, 0.018 },
};
static const GbaToneNote kSaveOpenNotes[] = {
  { 0.000f, 654, 0.133f, 0.130f },   // E5
  { 0.020f, 980, 0.160f, 0.120f },   // B5
  { 0.137f, 654, 0.140f, 0.085f },   // E5
  { 0.155f, 980, 0.150f, 0.070f },   // B5
  { 0.220f, 490, 0.105f, 0.090f },   // B4
  { 0.235f, 822, 0.141f, 0.077f },   // G#5
  { 0.312f, 822, 0.158f, 0.170f },   // G#5
  { 0.320f, 1306, 0.141f, 0.165f },  // E6
  { 0.258f, 654, 0.016f, 0.130f },   // the echo: E5
  { 0.278f, 980, 0.018f, 0.120f },   // B5
  { 0.395f, 654, 0.015f, 0.085f },   // E5
  { 0.413f, 980, 0.016f, 0.070f },   // B5
  { 0.475f, 490, 0.018f, 0.085f },   // B4
  { 0.495f, 822, 0.027f, 0.065f },   // G#5
  { 0.567f, 822, 0.015f, 0.100f },   // G#5
  { 0.595f, 1306, 0.017f, 0.075f },  // E6
};
static const GbaToneNote kSaveCloseNotes[] = {
  { 0.000f, 490, 0.100f, 0.075f },   // B4
  { 0.020f, 822, 0.141f, 0.075f },   // G#5
  { 0.075f, 411, 0.100f, 0.065f },   // G#4
  { 0.090f, 654, 0.141f, 0.065f },   // E5
  { 0.140f, 822, 0.125f, 0.055f },   // G#5
  { 0.155f, 1306, 0.140f, 0.058f },  // E6
};
typedef struct GbaToneSound {
  const GbaToneNote *notes;
  int count;
  float length;  // seconds: the GBA's sound stops there
  float sag;     // seconds for a held note to fall to 1/e (0 = it stays)
} GbaToneSound;
static const GbaToneSound kGbaTones[2] = {
  { kSaveOpenNotes, COUNT(kSaveOpenNotes), 0.71f, 0.19f },
  { kSaveCloseNotes, COUNT(kSaveCloseNotes), 0.30f, 0 },
};
static volatile int g_tone_requests[2];  // game thread
static int g_tone_taken[2];              // audio thread
static double g_tone_pos[2] = { -1, -1 };
static int g_tone_step[2], g_tone_held[2];   // the step of the GBA's mixing rate and its value

void HdChime_SaveMenuOpen(void) {
  g_tone_requests[0]++;
}

void HdChime_SaveMenuClose(void) {
  g_tone_requests[1]++;
}

static float GbaToneAt(const GbaToneSound *s, double t) {
  // held at the GBA's mixing rate
  t = floor(t * kGbaToneRate) / kGbaToneRate;
  const double kSlide = 0.03, kBelow = -55.0 / 1200;  // the slide into tune
  float v = 0;
  for (int i = 0; i < s->count; i++) {
    const GbaToneNote *n = &s->notes[i];
    double u = t - n->start;
    if (u < 0)
      continue;
    double env = u < 0.003 ? u / 0.003 : 1.0;           // no click
    env *= 1 + 0.41 * exp(-u / 0.012);                   // the strike
    if (s->sag > 0)
      env *= exp(-(u < n->len ? u : n->len) / s->sag);  // slowly down while held
    if (u > n->len)
      env *= exp(-(u - n->len) / kGbaToneRelease);
    if (t > s->length - 0.01)
      env *= (s->length - t) / 0.01;                     // the stop, without a click
    if (env < 1e-4)
      continue;
    // phase of a pitch rising evenly in cents from kBelow to 0 in kSlide
    double cyc;
    if (u < kSlide)
      cyc = kSlide / (-kBelow * 0.6931471805599453) * (exp2(kBelow * (1 - u / kSlide)) - exp2(kBelow));
    else
      cyc = kSlide / (-kBelow * 0.6931471805599453) * (1 - exp2(kBelow)) + (u - kSlide);
    double ph = kTwoPi * n->freq * cyc, w = 0;
    for (int k = 0; k < COUNT(kGbaTonePartials); k++)
      w += kGbaTonePartials[k][1] * sin(kGbaTonePartials[k][0] * ph + k * 1.1);
    v += n->level * (float)(env * w);
  }
  return v;
}

static void MixGbaTones(int16 *buf, int samples, int channels, int freq) {
  double dt = 1.0 / freq;
  for (int w = 0; w < 2; w++) {
    int req = g_tone_requests[w];
    if (req != g_tone_taken[w])
      g_tone_taken[w] = req, g_tone_pos[w] = 0, g_tone_step[w] = -1;
    const GbaToneSound *s = &kGbaTones[w];
    for (int i = 0; i < samples && g_tone_pos[w] >= 0; i++) {
      // computed once a step of the GBA's mixing rate, held in between
      int k = (int)(g_tone_pos[w] * kGbaToneRate);
      if (k != g_tone_step[w])
        g_tone_step[w] = k, g_tone_held[w] = (int)floorf(GbaToneAt(s, g_tone_pos[w]) * (32768.0f / 512) + 0.5f) * 512;
      int x = g_tone_held[w];
      g_tone_pos[w] += dt;
      if (g_tone_pos[w] >= s->length)
        g_tone_pos[w] = -1;
      for (int c = 0; c < channels; c++) {
        int v = buf[i * channels + c] + x;
        buf[i * channels + c] = (int16)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
      }
    }
  }
}

// Adds the sounds playing to the audio buffer (samples frames of channels at
// freq Hz)
void HdChime_Mix(int16 *buf, int samples, int channels, int freq) {
  if (freq <= 0)
    return;
  MixSwords(buf, samples, channels, freq);
  MixFinale(buf, samples, channels, freq);
  MixSign(buf, samples, channels, freq);
  MixGbaTones(buf, samples, channels, freq);
  double dt = 1.0 / freq;
  for (int w = 0; w < kChime_Count; w++) {
    int req = g_requests[w];
    if (req != g_taken[w])
      g_taken[w] = req, g_pos[w] = 0;
    const ChimeSound *s = &kSounds[w];
    for (int i = 0; i < samples && g_pos[w] >= 0; i++) {
      if (g_pos[w] >= s->length) {
        g_pos[w] = -1;
        break;
      }
      double t = g_pos[w];
      int x = (int)(ChimeAt(s, t) * 32767.0f);
      g_pos[w] += dt;
      // the game's sound under it: silent, then back smoothly
      float g = s->duck <= 0 || t >= s->length ? 1.0f :
                t < s->duck ? 0.0f : (float)((t - s->duck) / (s->length - s->duck));
      for (int c = 0; c < channels; c++) {
        int v = (int)(buf[i * channels + c] * g * g) + x;
        buf[i * channels + c] = (int16)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
      }
    }
  }
}
