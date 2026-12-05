/*
 * crt-mit.glsl - a small CRT shader for zelda3 (libretro GLSL loader).
 *
 * MIT License
 *
 * Copyright (c) 2026 arcadematicas
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 *
 * One pass, no external textures, no GPL code:
 *  - scanlines on the lines of the game (soft, adjustable);
 *  - a phosphor mask on the output pixels: slot or aperture grille;
 *  - gamma correction (the effects are applied in linear light);
 *  - optional soft curvature, with black outside the tube.
 */

#pragma parameter CRT_SCANLINE       "Scanlines"                  0.55 0.00 1.00 0.05
#pragma parameter CRT_SCANLINE_SHARP "Scanline sharpness"         1.60 1.00 4.00 0.10
#pragma parameter CRT_MASK           "Phosphor mask"              0.35 0.00 1.00 0.05
#pragma parameter CRT_MASK_TYPE      "Mask type (0 slot, 1 aperture)" 0.00 0.00 1.00 1.00
#pragma parameter CRT_GAMMA          "Gamma"                      2.20 1.00 3.50 0.05
#pragma parameter CRT_CURVATURE      "Curvature"                  0.04 0.00 0.25 0.01
#pragma parameter CRT_BRIGHTNESS     "Brightness"                 1.00 0.50 2.00 0.05
#pragma parameter CRT_VIGNETTE       "Vignette"                   0.15 0.00 1.00 0.05

#if defined(VERTEX)

#if __VERSION__ >= 130
#define COMPAT_VARYING out
#define COMPAT_ATTRIBUTE in
#else
#define COMPAT_VARYING varying
#define COMPAT_ATTRIBUTE attribute
#endif

COMPAT_ATTRIBUTE vec4 VertexCoord;
COMPAT_ATTRIBUTE vec4 COLOR;
COMPAT_ATTRIBUTE vec4 TexCoord;
COMPAT_VARYING vec4 COL0;
COMPAT_VARYING vec4 TEX0;

uniform mat4 MVPMatrix;

void main()
{
    gl_Position = VertexCoord.x * MVPMatrix[0] + VertexCoord.y * MVPMatrix[1]
                + VertexCoord.z * MVPMatrix[2] + VertexCoord.w * MVPMatrix[3];
    COL0 = COLOR;
    TEX0.xy = TexCoord.xy;
}

#elif defined(FRAGMENT)

#if __VERSION__ >= 130
#define COMPAT_VARYING in
#define COMPAT_TEXTURE texture
out vec4 FragColor;
#else
#define COMPAT_VARYING varying
#define COMPAT_TEXTURE texture2D
#define FragColor gl_FragColor
#endif

#ifdef GL_ES
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
#endif

// The loader defines PARAMETER_UNIFORM and fills these from the .glslp or the
// #pragma defaults above.
#ifdef PARAMETER_UNIFORM
uniform float CRT_SCANLINE;
uniform float CRT_SCANLINE_SHARP;
uniform float CRT_MASK;
uniform float CRT_MASK_TYPE;
uniform float CRT_GAMMA;
uniform float CRT_CURVATURE;
uniform float CRT_BRIGHTNESS;
uniform float CRT_VIGNETTE;
#else
#define CRT_SCANLINE       0.55
#define CRT_SCANLINE_SHARP 1.60
#define CRT_MASK           0.35
#define CRT_MASK_TYPE      0.00
#define CRT_GAMMA          2.20
#define CRT_CURVATURE      0.04
#define CRT_BRIGHTNESS     1.00
#define CRT_VIGNETTE       0.15
#endif

uniform sampler2D Texture;
uniform vec2 OutputSize;
uniform vec2 TextureSize;
uniform vec2 InputSize;
uniform int FrameCount;
COMPAT_VARYING vec4 TEX0;

// Barrel distortion around the centre. 0 = flat.
vec2 Curve(vec2 uv, float amount)
{
    if (amount <= 0.0)
        return uv;
    vec2 c = uv * 2.0 - 1.0;
    c *= 1.0 + amount * dot(c, c);
    return c * 0.5 + 0.5;
}

// Phosphor mask gain for one output pixel.  type 0 = slot, 1 = aperture.
vec3 Mask(vec2 pix, float type)
{
    if (type >= 0.5) {
        // aperture grille: vertical R, G, B stripes
        float m = mod(floor(pix.x), 3.0);
        return m < 1.0 ? vec3(1.00, 0.65, 0.65)
             : m < 2.0 ? vec3(0.65, 1.00, 0.65)
                       : vec3(0.65, 0.65, 1.00);
    }
    // slot mask: RGB cells, staggered every other line
    float m = mod(floor(pix.x) + 3.0 * mod(floor(pix.y), 2.0), 3.0);
    return m < 1.0 ? vec3(1.00, 0.65, 0.65)
         : m < 2.0 ? vec3(0.65, 1.00, 0.65)
                   : vec3(0.65, 0.65, 1.00);
}

void main()
{
    vec2 uv = Curve(TEX0.xy, CRT_CURVATURE);
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
        FragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    vec3 color = COMPAT_TEXTURE(Texture, uv).rgb;

    // Work in linear light so scanlines and mask multiply the light, not the
    // encoded values.
    vec3 lin = pow(max(color, vec3(0.0)), vec3(CRT_GAMMA));

    // Scanlines: one dark band per line of the game.
    float line = uv.y * InputSize.y;
    float scan = pow(clamp(0.5 + 0.5 * cos(6.283185307179586 * line), 0.0, 1.0),
                     CRT_SCANLINE_SHARP);
    lin *= mix(1.0, scan, CRT_SCANLINE);

    // Phosphor mask on the output pixels.
    vec2 pix = floor(uv * OutputSize);
    lin *= mix(vec3(1.0), Mask(pix, CRT_MASK_TYPE), CRT_MASK);

    // Soft vignette.
    vec2 d = uv - 0.5;
    lin *= clamp(1.0 - CRT_VIGNETTE * dot(d, d) * 4.0, 0.0, 1.0);

    lin *= CRT_BRIGHTNESS;
    FragColor = vec4(pow(clamp(lin, 0.0, 1.0), vec3(1.0 / CRT_GAMMA)), 1.0);
}

#endif
