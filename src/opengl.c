#include "third_party/gl_core/gl_core_3_1.h"
#include <SDL.h>
#include <stdio.h>
#include <stdbool.h>
#include "types.h"
#include "util.h"
#include "glsl_shader.h"
#include "config.h"
#include "hd_menu.h"
#include "hd_fx.h"
#include "hd_triforce.h"
#include "hd_view.h"
#include "hd_zoom.h"

#define CODE(...) #__VA_ARGS__

static SDL_Window *g_window;
static uint8 *g_screen_buffer;
static size_t g_screen_buffer_size;
static int g_draw_width, g_draw_height;
static unsigned int g_program, g_VAO, g_VBO;
static GlTextureWithSize g_texture;
static GlslShader *g_glsl_shader;
static bool g_opengl_es;
static unsigned int g_overlay_texture, g_tri_texture, g_ui_texture, g_veil_texture;

static void GL_APIENTRY MessageCallback(GLenum source,
                GLenum type,
                GLuint id,
                GLenum severity,
                GLsizei length,
                const GLchar *message,
                const void *userParam) {
  if (type == GL_DEBUG_TYPE_OTHER)
    return;

  fprintf(stderr, "GL CALLBACK: %s type = 0x%x, severity = 0x%x, message = %s\n",
          (type == GL_DEBUG_TYPE_ERROR ? "** GL ERROR **" : ""),
          type, severity, message);
  if (type == GL_DEBUG_TYPE_ERROR)
    Die("OpenGL error!\n");
}

// The pictures are BGRA in memory. OpenGL ES has no such format (only an
// extension, with its own rules: some drivers refused it and the screen stayed
// black), so there they are sent as RGBA and the texture swaps red and blue
// when it is read. The alpha stays: it is the layer of each pixel (shaders)
#ifndef GL_TEXTURE_SWIZZLE_R
#define GL_TEXTURE_SWIZZLE_R 0x8E42
#define GL_TEXTURE_SWIZZLE_B 0x8E44
#endif
static void TexImageBgra(int width, int height, const void *pixels, bool same_size) {
  uint format = g_opengl_es ? GL_RGBA : GL_BGRA;
  uint type = g_opengl_es ? GL_UNSIGNED_BYTE : GL_UNSIGNED_INT_8_8_8_8_REV;
  if (same_size) {
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, format, type, pixels);
    return;
  }
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, format, type, pixels);
  if (g_opengl_es) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
  }
}

static bool OpenGLRenderer_Init(SDL_Window *window) {
  g_window = window;
  SDL_GLContext context = SDL_GL_CreateContext(window);
  (void)context;

  SDL_GL_SetSwapInterval(g_config.vsync ? 1 : 0);
  ogl_LoadFunctions();
  g_hdtri_output = true;  // the sharp Triforce is drawn over the picture

  if (!g_opengl_es) {
    if (!ogl_IsVersionGEQ(3, 3))
      DieCode("opengl", NULL, "You need OpenGL 3.3");
  } else {
    int majorVersion = 0, minorVersion = 0;
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &majorVersion);
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, &minorVersion);
    if (majorVersion < 3)
      DieCode("opengl", NULL, "You need OpenGL ES 3.0");
    // OpenGL ES converts to sRGB by itself when the window is of that kind, and
    // the picture came out washed out: its colors are already sRGB
    if (SDL_GL_ExtensionSupported("GL_EXT_sRGB_write_control"))
      glDisable(GL_FRAMEBUFFER_SRGB);

  }

  if (kDebugFlag) {
    glEnable(GL_DEBUG_OUTPUT);
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    glDebugMessageCallback(MessageCallback, 0);
  }

  glGenTextures(1, &g_texture.gl_texture);

  static const float kVertices[] = {
    // positions          // texture coords
    -1.0f,  1.0f, 0.0f,   0.0f, 0.0f, // top left
    -1.0f, -1.0f, 0.0f,   0.0f, 1.0f, // bottom left
     1.0f,  1.0f, 0.0f,   1.0f, 0.0f, // top right
     1.0f, -1.0f, 0.0f,   1.0f, 1.0f,  // bottom right
  };

  // create a vertex buffer object
  glGenBuffers(1, &g_VBO);

  // vertex array object
  glGenVertexArrays(1, &g_VAO);
  // 1. bind Vertex Array Object
  glBindVertexArray(g_VAO);
  // 2. copy our vertices array in a buffer for OpenGL to use
  glBindBuffer(GL_ARRAY_BUFFER, g_VBO);
  glBufferData(GL_ARRAY_BUFFER, sizeof(kVertices), kVertices, GL_STATIC_DRAW);
  // position attribute
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)0);
  glEnableVertexAttribArray(0);
  // texture coord attribute
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)(3 * sizeof(float)));
  glEnableVertexAttribArray(1);

  // vertex shader
  const GLchar *vs_code_core = "#version 330 core\n" CODE(
  layout(location = 0) in vec3 aPos;
  layout(location = 1) in vec2 aTexCoord;
  out vec2 TexCoord;
  void main() {
    gl_Position = vec4(aPos, 1.0);
    TexCoord = vec2(aTexCoord.x, aTexCoord.y);
  }
);

  const GLchar *vs_code_es = "#version 300 es\n" CODE(
  layout(location = 0) in vec3 aPos;
  layout(location = 1) in vec2 aTexCoord;
  out vec2 TexCoord;
  void main() {
    gl_Position = vec4(aPos, 1.0);
    TexCoord = vec2(aTexCoord.x, aTexCoord.y);
  }
);

  const GLchar *vs_code = g_opengl_es ? vs_code_es : vs_code_core;
  unsigned int vs = glCreateShader(GL_VERTEX_SHADER);
  glShaderSource(vs, 1, &vs_code, NULL);
  glCompileShader(vs);

  int success;
  char infolog[512];
  glGetShaderiv(vs, GL_COMPILE_STATUS, &success);
  if (!success) {
    glGetShaderInfoLog(vs, 512, NULL, infolog);
    printf("%s\n", infolog);
  }

  // fragment shader
  // The picture is a quad of two triangles. Without linear filtering, at a
  // scale such as 4.5x some screen pixels fall exactly on the edge between
  // two game pixels, and each triangle rounds its interpolated coordinate to
  // a different side: a diagonal seam where the lines of the picture jump by
  // one pixel. A thousandth of a texel decides those ties the same way for
  // both triangles and changes nothing else.
  const GLchar *fs_code_core = "#version 330 core\n" CODE(
  out vec4 FragColor;
  in vec2 TexCoord;
  // texture samplers
  uniform sampler2D texture1;
  void main() {
    FragColor = texture(texture1, TexCoord + 0.001 / vec2(textureSize(texture1, 0)));
  }
);

  const GLchar *fs_code_es = "#version 300 es\n" CODE(
  precision highp float;
  out vec4 FragColor;
  in vec2 TexCoord;
  // texture samplers
  uniform sampler2D texture1;
  void main() {
    FragColor = texture(texture1, TexCoord + 0.001 / vec2(textureSize(texture1, 0)));
  }
);


  const GLchar *fs_code = g_opengl_es ? fs_code_es : fs_code_core;
  unsigned int fs = glCreateShader(GL_FRAGMENT_SHADER);
  glShaderSource(fs, 1, &fs_code, NULL);
  glCompileShader(fs);

  glGetShaderiv(fs, GL_COMPILE_STATUS, &success);
  if (!success) {
    glGetShaderInfoLog(fs, 512, NULL, infolog);
    printf("%s\n", infolog);
  }

  // create program
  int program = g_program = glCreateProgram();
  glAttachShader(program, vs);
  glAttachShader(program, fs);
  glLinkProgram(program);
  glGetProgramiv(program, GL_LINK_STATUS, &success);

  if (!success) {
    glGetProgramInfoLog(program, 512, NULL, infolog);
    printf("%s\n", infolog);
  }

  if (g_config.shader)
    g_glsl_shader = GlslShader_CreateFromFile(g_config.shader, g_opengl_es);
  
  return true;
}

static void OpenGLRenderer_Destroy() {
}

static void OpenGLRenderer_BeginDraw(int width, int height, uint8 **pixels, int *pitch) {
  int size = width * height;

  if (size > g_screen_buffer_size) {
    g_screen_buffer_size = size;
    free(g_screen_buffer);
    g_screen_buffer = malloc(size * 4);
  }

  g_draw_width = width;
  g_draw_height = height;
  *pixels = g_screen_buffer;
  *pitch = width * 4;
}

// Disegna il rettangolo con g_program. I vertici si reimpostano ogni volta:
// lo shader GLSL usa lo stesso oggetto dei vertici, cambia i puntatori e alla
// fine disattiva gli attributi (senza questo il disegno uscirebbe nero)
static void DrawQuad() {
  glUseProgram(g_program);
  glBindVertexArray(g_VAO);
  glBindBuffer(GL_ARRAY_BUFFER, g_VBO);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)0);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)(3 * sizeof(float)));
  glEnableVertexAttribArray(1);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

// ---------------------------------------------------------------------------
// Motion clarity (LinearFiltering 2 = black page, 3 = white page).
// White page = a tube TV: the look (composite colour, scanlines, phosphors,
// halation) is made once for every game picture by the look pass; above
// 100 Hz each refresh is then drawn by the beam pass from the last pictures,
// as the Blur Busters CRT Beam Simulator (MIT License, Copyright 2024 Mark
// Rejhon @BlurBusters & Timothy Lottes @NOTimothyLottes,
// https://github.com/blurbusters/crt-beam-simulator): a rolling scan with
// phosphor fade, brighter pixels spread over more refreshes, gamma corrected.
// Black page = the same formula with a global refresh and the photons of one
// refresh: the picture in the first refresh of each 60 Hz cycle, then black.
// Textures: 0 = finished picture (shader, text...), 1..3 = ring of the last
// three for the beam, 4 = picture with the tube look.
static bool g_mc_compose;
static GLuint g_mc_fbo[5], g_mc_tex[5], g_mc_program, g_mc_look_program;
static int g_mc_w, g_mc_h;
static int64 g_mc_cycle = -1000;
static GLint g_mc_u_frame[3], g_mc_u_raster, g_mc_u_fph, g_mc_u_scale, g_mc_u_rolling;
static GLint g_mc_u_src, g_mc_u_view, g_mc_u_game;
static float g_mc_view[4], g_mc_game[2];  // viewport x, y, w, h; game pixels and lines

static GLuint MotionCompile(const char *body, const char *what) {
  static char fs_code[12288];
  snprintf(fs_code, sizeof(fs_code), "%s%s", g_opengl_es ? "#version 300 es\nprecision highp float;\n" : "#version 330 core\n", body);
  const GLchar *vs_code = g_opengl_es ? "#version 300 es\n" CODE(
    layout(location = 0) in vec3 aPos;
    void main() { gl_Position = vec4(aPos, 1.0); }
  ) : "#version 330 core\n" CODE(
    layout(location = 0) in vec3 aPos;
    void main() { gl_Position = vec4(aPos, 1.0); }
  );
  const GLchar *fs_ptr = fs_code;
  GLuint vs = glCreateShader(GL_VERTEX_SHADER), fs = glCreateShader(GL_FRAGMENT_SHADER);
  glShaderSource(vs, 1, &vs_code, NULL);
  glCompileShader(vs);
  glShaderSource(fs, 1, &fs_ptr, NULL);
  glCompileShader(fs);
  int ok;
  char log[1024];
  glGetShaderiv(fs, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    glGetShaderInfoLog(fs, sizeof(log), NULL, log);
    printf("%s shader: %s\n", what, log);
  }
  GLuint program = glCreateProgram();
  glAttachShader(program, vs);
  glAttachShader(program, fs);
  glLinkProgram(program);
  return program;
}

static void MotionCreatePrograms() {
  g_mc_program = MotionCompile(CODE(
  out vec4 FragColor;
  uniform sampler2D Prev2;
  uniform sampler2D Prev1;
  uniform sampler2D Curr;
  uniform float RasterPos;   // position of the simulated beam, 0..1
  uniform float FramesPerHz; // native refreshes per simulated CRT refresh
  uniform float Scale;       // photon budget of a full pixel, in refreshes
  uniform float Rolling;     // 1 top to bottom scan, 0 global refresh
  vec3 ToLinear(vec3 c) {
    return mix(c * (1.0 / 12.92), pow(c * (1.0 / 1.055) + 0.055 / 1.055, vec3(2.4)), step(0.04045, c));
  }
  vec3 ToSrgb(vec3 c) {
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
  }
  void main() {
    ivec2 xy = ivec2(gl_FragCoord.xy);
    vec3 l2 = ToLinear(texelFetch(Prev2, xy, 0).rgb) * Scale;
    vec3 l1 = ToLinear(texelFetch(Prev1, xy, 0).rgb) * Scale;
    vec3 lc = ToLinear(texelFetch(Curr, xy, 0).rgb) * Scale;
    float tube_pos = Rolling * (1.0 - gl_FragCoord.y / float(textureSize(Curr, 0).y));
    float tube_frame = tube_pos * FramesPerHz;
    float f_start = RasterPos * FramesPerHz, f_end = f_start + 1.0;
    float s2 = tube_frame - FramesPerHz, s1 = tube_frame, sc = tube_frame + FramesPerHz;
    vec3 v = max(vec3(0.0), min(s2 + l2, vec3(f_end)) - max(s2, f_start)) +
             max(vec3(0.0), min(s1 + l1, vec3(f_end)) - max(s1, f_start)) +
             max(vec3(0.0), min(sc + lc, vec3(f_end)) - max(sc, f_start));
    FragColor = vec4(ToSrgb(clamp(v, 0.0, 1.0)), 1.0);
  }
), "Beam");
  static const char *const kNames[3] = { "Curr", "Prev1", "Prev2" };
  for (int i = 0; i < 3; i++)
    g_mc_u_frame[i] = glGetUniformLocation(g_mc_program, kNames[i]);
  g_mc_u_raster = glGetUniformLocation(g_mc_program, "RasterPos");
  g_mc_u_fph = glGetUniformLocation(g_mc_program, "FramesPerHz");
  g_mc_u_scale = glGetUniformLocation(g_mc_program, "Scale");
  g_mc_u_rolling = glGetUniformLocation(g_mc_program, "Rolling");

  // Tube TV look. The game reached the TV as a composite signal: brightness
  // (luma) slightly soft across, colour (chroma, I and Q) on a much narrower
  // band and smeared to the right by the TV's filter, so colours bleed past
  // the outlines and fine patterns mix. The three beams do not land exactly
  // on the same spot (convergence). Each game line is a beam with a gaussian
  // profile, wider where brighter (as Timothy Lottes' CRT shader), the light
  // goes through an aperture grille of red, green and blue stripes and
  // spreads a little in the glass around the bright areas (halation).
  g_mc_look_program = MotionCompile(CODE(
  out vec4 FragColor;
  uniform sampler2D Src;     // finished picture, with mipmaps for the halation
  uniform vec4 View;         // viewport x, y, width, height in pixels
  uniform vec2 Game;         // game pixels across and game lines
  const mat3 kToYiq = mat3(0.299, 0.596, 0.211, 0.587, -0.274, -0.523, 0.114, -0.322, 0.312);
  const mat3 kToRgb = mat3(1.0, 1.0, 1.0, 0.956, -0.272, -1.106, 0.621, -0.647, 1.703);
  const float kConvX = 0.3;  // red beam this much right, blue left (game pixels)
  const float kConvY = 0.07; // red beam this much up, blue down (game lines)
  vec3 ToLinear(vec3 c) {
    return mix(c * (1.0 / 12.92), pow(c * (1.0 / 1.055) + 0.055 / 1.055, vec3(2.4)), step(0.04045, c));
  }
  vec3 ToSrgb(vec3 c) {
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
  }
  vec3 Sample(float gx, float line) {
    vec2 p = View.xy + vec2(gx / Game.x * View.z, (line + 0.5) / Game.y * View.w);
    p = clamp(p, View.xy, View.xy + View.zw - 1.0);
    return texelFetch(Src, ivec2(p), 0).rgb;
  }
  // Filter weights at o game pixels to the left: x = luma, y = chroma
  vec2 Weights(float o) {
    float luma = exp(-o * o * 1.65);
    float chroma = o >= 0.0 ? exp(-o * 0.55) : exp(-o * o * 1.2);
    return vec2(luma, chroma);
  }
  // One game line around gx as the TV decoded it (gamma encoded RGB)
  vec3 DecodeLine(float gx, float line) {
    vec3 sr = vec3(0.0), sg = vec3(0.0), sb = vec3(0.0);
    vec2 wr = vec2(0.0), wg = vec2(0.0), wb = vec2(0.0);
    for (int i = -3; i <= 7; i++) {
      float o = float(i);
      vec3 yiq = kToYiq * Sample(gx - o, line);
      vec2 w = Weights(o), w_r = Weights(o - kConvX), w_b = Weights(o + kConvX);
      sg += yiq * w.xyy; wg += w;
      sr += yiq * w_r.xyy; wr += w_r;
      sb += yiq * w_b.xyy; wb += w_b;
    }
    return vec3((kToRgb * (sr / wr.xyy)).r, (kToRgb * (sg / wg.xyy)).g, (kToRgb * (sb / wb.xyy)).b);
  }
  void main() {
    vec2 f = gl_FragCoord.xy;
    if (f.x < View.x || f.y < View.y || f.x >= View.x + View.z || f.y >= View.y + View.w) {
      FragColor = vec4(0.0, 0.0, 0.0, 1.0);
      return;
    }
    float gx = (f.x - View.x) / View.z * Game.x;
    float ly = (f.y - View.y) / View.w * Game.y;
    float line_px = View.w / Game.y;  // screen pixels per game line
    float c0 = floor(ly), d = ly - c0 - 0.5;
    vec3 a = ToLinear(clamp(DecodeLine(gx, c0), 0.0, 1.0));
    vec3 col;
    if (line_px < 2.0) {
      col = a;  // too few pixels for scanlines: only the signal
    } else {
      float c1 = clamp(c0 + (d < 0.0 ? -1.0 : 1.0), 0.0, Game.y - 1.0);
      vec3 b = ToLinear(clamp(DecodeLine(gx, c1), 0.0, 1.0));
      vec3 da = abs(vec3(d) - vec3(kConvY, 0.0, -kConvY)), db = 1.0 - da;
      col = a * exp2(mix(vec3(-9.0), vec3(-3.0), sqrt(a)) * da * da) +
            b * exp2(mix(vec3(-9.0), vec3(-3.0), sqrt(b)) * db * db);
      col *= 1.45;
      ivec2 xy = ivec2(f);
      int m = xy.x - (xy.x / 3) * 3;
      vec3 mask = vec3(0.74);
      if (m == 0) mask.r = 1.26; else if (m == 1) mask.g = 1.26; else mask.b = 1.26;
      col *= mix(vec3(1.0), mask, clamp(line_px - 2.0, 0.0, 1.0));
    }
    vec3 glow = ToLinear(textureLod(Src, f / vec2(textureSize(Src, 0)), 4.0).rgb);
    col += glow * 0.1;
    FragColor = vec4(ToSrgb(clamp(col, 0.0, 1.0)), 1.0);
  }
), "TV look");
  g_mc_u_src = glGetUniformLocation(g_mc_look_program, "Src");
  g_mc_u_view = glGetUniformLocation(g_mc_look_program, "View");
  g_mc_u_game = glGetUniformLocation(g_mc_look_program, "Game");
}

// Textures as big as the window (made again when it changes size)
static void MotionEnsure(int w, int h) {
  if (!g_mc_program)
    MotionCreatePrograms();
  if (!g_mc_fbo[0]) {
    glGenFramebuffers(5, g_mc_fbo);
    glGenTextures(5, g_mc_tex);
  }
  if (w == g_mc_w && h == g_mc_h)
    return;
  g_mc_w = w, g_mc_h = h;
  g_mc_cycle = -1000;  // the ring is filled again with the next picture
  for (int i = 0; i < 5; i++) {
    glBindTexture(GL_TEXTURE_2D, g_mc_tex[i]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    // the finished picture has mipmaps: a cheap wide blur for the halation
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, i == 0 ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, i == 0 ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (i == 0)
      glGenerateMipmap(GL_TEXTURE_2D);
    glBindFramebuffer(GL_FRAMEBUFFER, g_mc_fbo[i]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_mc_tex[i], 0);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
  }
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static void MotionCopy(int from, int to) {
  glBindFramebuffer(GL_READ_FRAMEBUFFER, g_mc_fbo[from]);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_mc_fbo[to]);
  glBlitFramebuffer(0, 0, g_mc_w, g_mc_h, 0, 0, g_mc_w, g_mc_h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static void MotionQuad() {
  glBindVertexArray(g_VAO);
  glBindBuffer(GL_ARRAY_BUFFER, g_VBO);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)0);
  glEnableVertexAttribArray(0);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

// The tube look of the finished picture, into framebuffer fbo (0 = screen)
static void MotionLook(GLuint fbo) {
  glBindTexture(GL_TEXTURE_2D, g_mc_tex[0]);
  glGenerateMipmap(GL_TEXTURE_2D);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glViewport(0, 0, g_mc_w, g_mc_h);
  glDisable(GL_BLEND);
  glUseProgram(g_mc_look_program);
  glActiveTexture(GL_TEXTURE0);
  glUniform1i(g_mc_u_src, 0);
  glUniform4f(g_mc_u_view, g_mc_view[0], g_mc_view[1], g_mc_view[2], g_mc_view[3]);
  glUniform2f(g_mc_u_game, g_mc_game[0], g_mc_game[1]);
  MotionQuad();
  glBindTexture(GL_TEXTURE_2D, 0);
}

// From now on EndDraw only paints the picture for OpenGLRenderer_MotionPresent
void OpenGLRenderer_MotionCompose(bool on) {
  g_mc_compose = on;
}

// One refresh of the screen. cycle = number of the simulated 60 Hz refresh,
// raster = how far its beam has gone (0..1), fph = refreshes per cycle
void OpenGLRenderer_MotionPresent(int64 cycle, float raster, float fph, bool white) {
  int dw, dh;
  SDL_GL_GetDrawableSize(g_window, &dw, &dh);
  if (dw != g_mc_w || dh != g_mc_h || !g_mc_program)
    return;  // no picture painted yet at this size
  int src = white ? 4 : 0;
  if (cycle != g_mc_cycle) {
    if (cycle < g_mc_cycle || cycle > g_mc_cycle + 2) {
      // start or long stop: the last three are all the current picture
      for (int i = 1; i <= 3; i++)
        MotionCopy(src, i);
    } else {
      for (int64 c = g_mc_cycle + 1; c <= cycle; c++)
        MotionCopy(src, 1 + (int)(c % 3));
    }
    g_mc_cycle = cycle;
  }
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, dw, dh);
  glDisable(GL_BLEND);
  glUseProgram(g_mc_program);
  for (int i = 0; i < 3; i++) {
    glActiveTexture(GL_TEXTURE0 + i);
    glBindTexture(GL_TEXTURE_2D, g_mc_tex[1 + (int)((cycle - i + 3000) % 3)]);
    glUniform1i(g_mc_u_frame[i], i);
  }
  glUniform1f(g_mc_u_raster, raster);
  glUniform1f(g_mc_u_fph, fph);
  // GAIN_VS_BLUR as advised: about 0.7 from 240 Hz, 0.5 at 120 Hz
  float gain = fph >= 3.5f ? 0.7f : fph >= 2.25f ? 0.6f : 0.5f;
  glUniform1f(g_mc_u_scale, white ? fph * gain : 1.0f);
  glUniform1f(g_mc_u_rolling, white ? 1.0f : 0.0f);
  MotionQuad();
  for (int i = 2; i >= 0; i--) {
    glActiveTexture(GL_TEXTURE0 + i);
    glBindTexture(GL_TEXTURE_2D, 0);
  }
  SDL_GL_SwapWindow(g_window);
}

// A picture of (rw * scale) x (rh * scale) premultiplied pixels over the
// rectangle rx, ry, rw, rh of the picture shown (fw x fh), after the shader
// (sharp text, Triforce, HUD and menus of the GBA view)
static void DrawOverlay(unsigned int *tex, const uint32 *pixels, int rx, int ry, int rw, int rh, int scale,
                        int fw, int fh, int filter, int viewport_x, int viewport_y, int viewport_width, int viewport_height) {
  if (!*tex)
    glGenTextures(1, tex);
  glBindTexture(GL_TEXTURE_2D, *tex);
  TexImageBgra(rw * scale, rh * scale, pixels, false);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  int x0 = viewport_x + rx * viewport_width / fw;
  int x1 = viewport_x + (rx + rw) * viewport_width / fw;
  int y0 = viewport_y + (fh - ry - rh) * viewport_height / fh;
  int y1 = viewport_y + (fh - ry) * viewport_height / fh;
  glViewport(x0, y0, x1 - x0, y1 - y0);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, *tex);
  // a rectangle partly outside the picture stays inside the window's part
  glScissor(viewport_x, viewport_y, viewport_width, viewport_height);
  glEnable(GL_SCISSOR_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);  // i trasparenti sono neri: colori premoltiplicati
  DrawQuad();
  glDisable(GL_BLEND);
  glDisable(GL_SCISSOR_TEST);
  glBindTexture(GL_TEXTURE_2D, g_texture.gl_texture);
}

static void OpenGLRenderer_EndDraw() {
  int drawable_width, drawable_height;

  SDL_GL_GetDrawableSize(g_window, &drawable_width, &drawable_height);
  // White page below 100 Hz: no beam, only the tube look, at every picture
  bool crt_direct = !g_mc_compose && g_config.motion_clarity == 2;
  bool compose = g_mc_compose || crt_direct;
  if (compose) {
    MotionEnsure(drawable_width, drawable_height);
    glBindFramebuffer(GL_FRAMEBUFFER, g_mc_fbo[0]);
  }
  
  int viewport_width = drawable_width, viewport_height = drawable_height;

  if (!g_config.ignore_aspect_ratio) {
    // with a part of the frame shown its ratio: the 16:10 frame without
    // extend_y is 358 x 224, two pixels short on 1280 x 800
    int ratio_w = g_config.view_w ? g_config.view_w : g_draw_width;
    int ratio_h = g_config.view_w ? g_config.view_h : g_draw_height;
    if (viewport_width * ratio_h < viewport_height * ratio_w)
      viewport_height = viewport_width * ratio_h / ratio_w;  // limit height
    else
      viewport_width = viewport_height * ratio_w / ratio_h;  // limit width
  }

  int viewport_x = (drawable_width - viewport_width) >> 1;
  int viewport_y = (drawable_height - viewport_height) >> 1;
  // the interface, texts and scan lines: as large as the game's frame, also
  // when the picture is larger (zoomed out, hd_zoom.c)
  int ui_w = g_draw_width, ui_h = g_draw_height;
  if (HdZoom_Big()) {
    int fx, fy;
    HdZoom_Frame(&fx, &fy, &ui_w, &ui_h);
  }
  int lines = ui_h, game_scale = 1;
  while (lines > 240)
    lines >>= 1, game_scale <<= 1;  // 4x pictures (HD Mode 7) still have the game's lines
  g_mc_view[0] = (float)viewport_x, g_mc_view[1] = (float)viewport_y;
  g_mc_view[2] = (float)viewport_width, g_mc_view[3] = (float)viewport_height;
  g_mc_game[0] = (float)(ui_w / game_scale), g_mc_game[1] = (float)lines;

  glBindTexture(GL_TEXTURE_2D, g_texture.gl_texture);
  // GBA view (hd_view.c): only the part shown, HUD and menus go over it later
  int part_x = 0, part_y = 0, part_w = g_draw_width, part_h = g_draw_height;
  const void *picture = HdView_Crop(g_screen_buffer, g_draw_width * 4);
  if (picture)
    HdView_Rect(&part_x, &part_y, &part_w, &part_h);
  else
    picture = g_screen_buffer;
  bool same_size = part_w == g_texture.width && part_h == g_texture.height;
  g_texture.width = part_w;
  g_texture.height = part_h;
  TexImageBgra(part_w, part_h, picture, same_size);

  glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);

  // Con il gioco sfocato dietro inventario e menu lo shader non si applica:
  // torna appena la sfocatura finisce. Neanche nella nebbia del bosco
  // While the blur fades in and out the shader picture and the plain one are
  // mixed by the blur amount, so the shader fades instead of switching at once
  float plain = (g_glsl_shader == NULL || HdFx_ForestFogScene()) ? 1.0f : HdFx_MenuBlurAmount();
  if (plain < 1.0f)
    GlslShader_Render(g_glsl_shader, &g_texture, viewport_x, viewport_y, viewport_width, viewport_height);
  if (plain > 0.0f) {
    glViewport(viewport_x, viewport_y, viewport_width, viewport_height);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_texture.gl_texture);
    int filter = g_config.linear_filtering ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    if (plain < 1.0f) {
      glEnable(GL_BLEND);
      glBlendColor(0, 0, 0, plain);
      glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
    }
    // the alpha (the layer of the pixel) stays out of the window: some systems
    // would show what is behind it
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    DrawQuad();
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_BLEND);
  }

  // GBA night: its violet veil over the scene, the paint of the shader too
  const uint32 *veil = HdFx_VeilOverlay(g_screen_buffer, g_draw_width * 4, part_x, part_y, part_w, part_h);
  if (veil)
    DrawOverlay(&g_veil_texture, veil, 0, 0, part_w, part_h, 1, part_w, part_h, GL_NEAREST,
                viewport_x, viewport_y, viewport_width, viewport_height);

  // Sharp Triforce (hd_triforce.c): drawn at about one pixel per screen pixel
  int rx, ry, rw, rh;
  int tri_scale = (viewport_width + part_w - 1) / part_w;
  const uint32 *tri_pixels = HdTri_Overlay(g_draw_width, g_draw_height, tri_scale, &rx, &ry, &rw, &rh);
  if (tri_pixels)
    DrawOverlay(&g_tri_texture, tri_pixels, rx - part_x, ry - part_y, rw, rh, IntMin(IntMax(tri_scale, 1), 8),
                part_w, part_h, GL_LINEAR, viewport_x, viewport_y, viewport_width, viewport_height);

  // HUD, texts and menus over the GBA view
  static unsigned int hud_texture;
  int hud_w, hud_h;
  const uint32 *hud = HdView_Hud(&hud_w, &hud_h);
  if (hud)
    DrawOverlay(&hud_texture, hud, 0, 0, hud_w, hud_h, 1, hud_w, hud_h,
                g_config.linear_filtering ? GL_LINEAR : GL_NEAREST,
                viewport_x, viewport_y, viewport_width, viewport_height);
  if (HdView_Ui())
    DrawOverlay(&g_ui_texture, HdView_Ui(), 0, 0, ui_w, ui_h, 1, ui_w, ui_h,
                g_config.linear_filtering ? GL_LINEAR : GL_NEAREST,
                viewport_x, viewport_y, viewport_width, viewport_height);

  // Testo nitido: il riquadro dei dialoghi viene ridisegnato sopra, ingrandito
  // 4x con un algoritmo per pixel art e senza passare dallo shader.
  const uint32 *overlay_pixels = NULL;
  if (HdText_GetRect(ui_w, ui_h, &rx, &ry, &rw, &rh))
    overlay_pixels = HdText_Scale4x(HdView_Frame() ? (const uint8 *)HdView_Frame() : g_screen_buffer,
                                    ui_w * 4, rx, ry, rw, rh);
  if (overlay_pixels)
    DrawOverlay(&g_overlay_texture, overlay_pixels, rx, ry, rw, rh, 4,
                ui_w, ui_h, GL_LINEAR, viewport_x, viewport_y, viewport_width, viewport_height);

  if (compose) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (g_config.motion_clarity == 2)
      MotionLook(crt_direct ? 0 : g_mc_fbo[4]);  // white page: the tube TV
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!crt_direct)
      return;  // shown by OpenGLRenderer_MotionPresent at each refresh
  }
  SDL_GL_SwapWindow(g_window);
}

static const struct RendererFuncs kOpenGLRendererFuncs = {
  &OpenGLRenderer_Init,
  &OpenGLRenderer_Destroy,
  &OpenGLRenderer_BeginDraw,
  &OpenGLRenderer_EndDraw,
};

// Shader GLSL caricato (per esempio Four Swords)
bool OpenGLRenderer_HasShader(void) {
  return g_glsl_shader != NULL;
}

// The shader changed by the menu: the old one goes, the new one (NULL = none)
// is loaded as at the start
void OpenGLRenderer_SetShader(const char *path) {
  if (g_glsl_shader)
    GlslShader_Destroy(g_glsl_shader);
  g_glsl_shader = path ? GlslShader_CreateFromFile(path, g_opengl_es) : NULL;
}

void OpenGLRenderer_Create(struct RendererFuncs *funcs, bool use_opengl_es) {
  g_opengl_es = use_opengl_es;
  if (!g_opengl_es) {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
  } else {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  }
  *funcs = kOpenGLRendererFuncs;
}

