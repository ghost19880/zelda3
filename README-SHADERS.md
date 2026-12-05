# Shaders GLSL

The game loads GLSL shader presets (`.glslp`, the libretro format) with its
OpenGL renderer. The menu entry is **Grafica (Graphics) → Shader**.

## Choices

- **Nessuno / None** — no shader.
- **Four Swords** — the project's own Four Swords Adventures look
  (`shaders/foursword/foursword.glslp`, 4 passes).
- **CRT MIT** — the CRT shader in `shaders/crt-mit/`, written for this project
  and released under the MIT licence (see the header of `crt-mit.glsl` and
  `shaders/crt-mit/LICENSE`).
- **Personalizzato / Custom** — the user's own `.glsl` or `.glslp`, set with
  `ShaderCustom` in `zelda3.ini`:

  ```ini
  [Graphics]
  # Path of the shader used by "Personalizzato" in the menu
  ShaderCustom = shaders/my-shader.glslp
  ```

  The active shader is stored as `Shader` in the same section. A `Shader`
  path that is not one of the presets is also shown as *Personalizzato*, so
  existing configurations keep working.

No GPL preset is bundled or downloaded. The old `install-shaders.sh` that
cloned `libretro/glsl-shaders` has been removed.

## CRT MIT

`shaders/crt-mit/crt-mit.glslp` is a single pass with:

- **scanlines** on the lines of the game (`CRT_SCANLINE`,
  `CRT_SCANLINE_SHARP`);
- a **phosphor mask** on the output pixels, **slot** or **aperture grille**
  (`CRT_MASK`, `CRT_MASK_TYPE`);
- **gamma** correction, with the effects applied in linear light
  (`CRT_GAMMA`);
- an optional **soft curvature**, with black outside the tube
  (`CRT_CURVATURE`);
- brightness and vignette (`CRT_BRIGHTNESS`, `CRT_VIGNETTE`).

Edit the values in `crt-mit.glslp` with the game off, or copy the preset and
point *Personalizzato* at your copy. The shader has no external textures and
no code taken from GPL shader packs.
