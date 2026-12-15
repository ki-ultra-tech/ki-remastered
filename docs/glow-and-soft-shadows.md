# Glow and soft shadows

Two options drawn over the game's picture, each off by default, so the
games look as the arcade did until you turn one on:

- **Glow**: a soft bloom round everything the game draws glowing:
  fireballs, Cinder's flames, Glacius's ice and mist, hit sparks, Jago's
  aura, Fulgore's blades, the stages' lamps, torches and fires.
- **Soft shadows**: the fighters' shadows on the floor with soft edges,
  sharper where they touch the feet.

They work over the original sprites and over [HD sprites](../README.md#hd-sprites-experimental),
and change nothing in the emulation: save states, netplay and the
regression hashes are the same with them on or off.

## Using it

Menu → Graphics:

| Row | Setting | Values |
|---|---|---|
| Glow | `video.glow` | `off` (default), `subtle`, `strong` |
| Soft shadows | `video.soft_shadows` | `no` (default), `yes` |

They are kept in `ki1.ini` / `ki2.ini`, and can be given for one session
on the command line, e.g. `--set video.glow=strong`.

## How it works

The game draws everything through its sprite blitter, and the HD renderer
(`hd.c`) already records each draw of the frame being shown: which sprite,
where, how it was drawn, and the framebuffer under it before and after.
With an effect on and no HD art, it records the draws without drawing
anything (`hd_init("")`). `fx.c` reads that list:

- **Glow draws** are the ones the blitter adds to what is under them. The
  light each added (after minus before) makes a glow map, taken out where
  a later solid sprite covers it and halved under see-through ones. Glows
  drawn only in the scoreboard's rows (profile `hud_rows`: KI2's clock)
  are left out.
- **Shadows** are the blitter's darkening draws. Their darkness makes a
  map, and the floor's row is the shadows' top edge. The game's own shadow
  is taken out of the picture (each pixel back to what was under it) and
  drawn again blurred, only where the stage shows.

`fx_gl.c` draws it with OpenGL 2.1: the glow map blurred at three sizes and
added in a screen blend (bright parts don't burn out to white), and the
shadows as two blurs mixed by the distance from the floor's row. `video.c`
draws, in order: the picture, the HD backdrops, the soft shadows, the HD
sprites, the glow.

| Area | Files |
|---|---|
| Reading the draws: glow map, shadows, where the stage shows | `src/fx.c`, `src/fx.h` |
| Drawing them | `src/fx_gl.c` |
| The draw lists it reads, and the shadow darkening | `src/hd.c` (`hd_draws`, `hd_darkening`) |
| Order of drawing | `src/video.c` (`gl_present`) |
| Settings and menu | `src/config.c`, `src/frontend.c` |

## Limits

- Not with a libretro shader preset (the same as HD sprites), or without
  OpenGL.
- It works out what is a glow or a shadow from how the game draws them, so
  a sprite the game darkens for another reason than a shadow is left as it
  is.

## Testing

- `tools/regress.sh` with the effects on must give the same hash as with
  them off (`--set` the options in a wrapper around the program).
- `KI2_HD_SHOT=F1,F2,...` in a headless run writes `hd_<F>.png` with the
  effects (and HD art, if on) at 3840x2160.
- `KI2_FX_DEBUG=1` lists each presented frame's glow draws and which were
  taken as the scoreboard.
- These screenshots are the game's art: never commit them.
