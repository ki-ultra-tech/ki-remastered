# Shaders

How the game's 320×240 picture reaches the window: four built-in filters,
or any libretro GLSL preset.

## Using it

- Menu → Graphics → Shader. Built in (`video.filter`): **Sharp** (default,
  crisp pixels evenly sized), **Smooth** (sharpened bicubic),
  **Scanlines** and **CRT**.
- Any libretro `.glslp` preset under `shaders/` (`video.shader`, which
  overrides the filter). Bundled: crt-lottes, crt-hyllian, crt-nobody,
  crt-1tap/2tap, ScaleFX, xBR and Lola Retro. `make shaders-extra` fetches
  GPL presets into `shaders/extra/`; `make shaders-lola` regenerates Lola
  Retro.
- Menu → Graphics → Shader parameters adjusts a preset's
  `#pragma parameter` values live. They are remembered in
  `video.shader_params`.
- `video.scale`: `fit` (largest 4:3, default), `integer` or `stretch`.
- Without OpenGL the program falls back to plain SDL drawing, sharp or
  smooth.

## How it works

- `shaders.c` loads presets and follows RetroArch's GL driver: multi-pass
  chains, lookup textures, earlier frames, pass aliases and the usual
  uniforms. Its opening comment lists what is supported. `video.c` draws the
  picture through the chain with OpenGL (`gl_funcs.h`).
- Shaders only read the finished picture, so they never change emulation.

## Limits

- Lola Retro needs OpenGL 3.3.
- On macOS the program's OpenGL 2.1 context allows only GLSL 1.20, so
  presets that need `#version 130` or later fail there.
- Bundled presets must be permissively licensed (AGENTS.md, "Product").

## Testing

`ultracombo --test-shaders` loads and draws every preset under `shaders/`
and reports each one.
