# Lighting and effects

Three options drawn over the game's picture, each off by default, so the
games look as the arcade did until you turn one on:

- **Glow**: a soft bloom round everything the game draws glowing:
  fireballs, Cinder's flames, Glacius's ice and mist, hit sparks, Jago's
  aura, Fulgore's blades, the stages' lamps, torches and fires.
- **Lighting**: those glows light the stage and the fighters near them, in
  their own colour. A fireball lights the floor under it and the side of a
  fighter that faces it; Cinder lights the floor round his feet.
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
| Lighting | `video.lighting` | `off` (default), `subtle`, `strong` |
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
  a later solid sprite covers it and halved under see-through ones.
- **Lights**: each glow draw's added light, its centre and its colour.
  Draws within 40 pixels of each other are taken as one light (a
  fireball's parts, Cinder's flames), and the eight strongest are kept.
- **Fighters** are the sprites that cast a shadow: the game draws a
  fighter's shadow from the same sprite, so their hashes match.
- **Shadows** are the blitter's darkening draws. Their darkness makes a
  map, and the floor's row is the shadows' top edge. With soft shadows
  on, the game's own shadow is taken out of the picture (each pixel back
  to what was under it) and drawn again blurred.
- Glows drawn only in the scoreboard's rows (profile `hud_rows`, KI2's
  clock) neither glow nor light.

`fx_gl.c` draws it with OpenGL 2.1: the glow map blurred at three sizes and
added in a screen blend (bright parts don't burn out to white); the soft
shadows as two blurs mixed by the distance from the floor's row; the light
as a falloff from each light, on the stage as if it hung above the floor at
its height, on the fighters stronger on the edges facing it. `video.c`
draws, in order: the picture, the HD backdrops, the shadows and the light
on the stage, the HD sprites, the light on the fighters and the glow.

| Area | Files |
|---|---|
| Reading the draws: glow map, lights, masks, shadows | `src/fx.c`, `src/fx.h` |
| Drawing them | `src/fx_gl.c` |
| The draw lists it reads, and the shadow darkening | `src/hd.c` (`hd_draws`, `hd_darkening`) |
| Order of drawing | `src/video.c` (`gl_present`) |
| Settings and menu | `src/config.c`, `src/frontend.c` |

## Limits

- Not with a libretro shader preset (the same as HD sprites), or without
  OpenGL.
- It works out what is a glow, a fighter or a shadow from how the game
  draws them, so a few things look odd: a glowing sprite that is part of
  the stage lights things as a fireball does, and a sprite the game
  darkens for another reason than a shadow is left as it is.
- The light is a falloff from a point, without shadows of its own.
- Projectiles that aren't drawn glowing (some are plain sprites) give no
  light.

## Testing

- `tools/regress.sh` with the effects on must give the same hash as with
  them off (`--set` the options in a wrapper around the program).
- `KI2_HD_SHOT=F1,F2,...` in a headless run writes `hd_<F>.png` with the
  effects (and HD art, if on) at 3840x2160.
- `KI2_FX_DEBUG=1` prints the lights of each presented frame; `=2` also
  lists the glow draws and which were taken as the scoreboard.
- These screenshots are the game's art: never commit them.
