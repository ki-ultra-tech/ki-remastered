# The KI Remastered plan

What the remaster adds to UltraCombo, how it will work and in what order.
[README.md](README.md) has the short version, and
[CONTRIBUTING.md](CONTRIBUTING.md) says how to help. This is a plan: the
parts marked as done or working are in draft pull requests, and the rest is
still to be built.

## The goal

All-new art for both games, at 4K:

- **9× the original resolution.** The games draw 320×240. Nine times that
  is 2880×2160, which fills the height of a 4K screen with every original
  pixel turned into a 9×9 block of new detail.
- **Sprites first:** fighters, their effects and shadows, and the HUD.
- **Then backgrounds and floors:** the stages' skies and back layers, and
  the texture-mapped floors.

And improvements around it: a macOS version, display options for modern
monitors, better sound, widescreen, and easier online play.

Rules that hold for all of it:

- **The original stays the default.** Everything new is an option on top of
  the authentic picture and sound. The boot and attract intros stay.
- **Read only.** Nothing the remaster adds may change emulated state.
  Netplay, save states, rewind and run-ahead depend on the emulation being
  bit-identical, so `tools/regress.sh` must give the same hashes with every
  remaster feature on or off.
- **OpenGL only,** as for the rest of the program.
- **Nothing made from the game files** goes into this repository or a
  release package: no sprites, no upscaled art, no captures, no audio.
  Art packs are built on the player's machine from their own files.

## Why shaders aren't enough

The Killer Instinct board has no sprite or tile hardware. The game's CPU
draws every frame into a 16-bit framebuffer in RAM, so by the time the
program has a frame, the fighters and the stage are already flattened into
320×240 pixels.

Upscaling shaders ([#1](https://github.com/x2c/KI-Remastered/pull/1): FSR 1,
Super-xBR + FSR, NNEDI3) work on that flattened picture. They smooth edges,
and they are the best look available until new art exists, but they can't
add detail that isn't there. New art needs to know what the game drew:
which sprite, where, mirrored or scaled, and with which palette.

## How

1. **Find the draw routines.** Record which game code writes each pixel of a
   frame, and read the arguments it is given. Done for sprites (below);
   backgrounds and floors are next.
2. **Hook them, read only.** The program translates the game's MIPS code to
   C on the player's machine (`recomp.c`, `rec_build.c`), so it can report
   every jump into a chosen routine with its arguments. The hooks in
   [#2](https://github.com/x2c/KI-Remastered/pull/2) report the same calls
   in the same order whether the game runs translated or on the interpreter.
   Collected over a frame, those calls are a display list.
3. **HD renderer.** Draw each frame from its display list on the GPU at the
   window's resolution, swapping in new art found by a hash of each sprite's
   original bytes, the way Dolphin's and Mesen's HD packs work. Anything
   without new art, or any pixel the list can't explain, comes from the
   normal framebuffer, so a partial pack still looks right.
4. **Art packs, built locally.** Extract every sprite, background and floor
   from the player's disk image, upscale them with an AI model on their own
   GPU, and keep the result on their machine, the way `rec_build.c` already
   builds the game code at first launch.

## What has been found

From the sprite spike in [#3](https://github.com/x2c/KI-Remastered/pull/3):

- **One blitter draws every sprite** in both games: fighters, floor
  shadows, HUD digits and names, glows and fire. It is at `880107a8` in
  Killer Instinct and `88017bc8` in Killer Instinct 2: the same code, with
  its arguments in registers.
- **Backgrounds and floors use other routines.** Killer Instinct draws its
  sky and back layers with row copies and its floor with texture-mapped
  triangles; Killer Instinct 2 has its own versions of both. These need the
  same treatment before the whole screen can be remastered.
- **The sprite format** is documented in `src/sprites.h`: a header, then
  rows from the bottom up as runs of bytes, each byte an index into a
  128-colour palette. Glow sprites use another encoding with 32 colours and
  are added to what's underneath.
- **Palettes change from frame to frame** (stage lighting, fades, alternate
  costumes) while the sprite bytes stay the same. So new art is matched on
  the sprite alone, and has to follow the game's live palette.
- **The decoding is right:** fighter sprites decoded from RAM match the
  framebuffer on 100% of their pixels in Killer Instinct 2, and 95–98% in
  Killer Instinct, where the gap is a palette fade between the two frames.
- **The display list is stable:** translated and interpreted runs gave the
  same draw list on 599 of 600 frames in Killer Instinct 2.
- **The scale of the job:** one regression run drew 540 different sprites
  in Killer Instinct and 351 in Killer Instinct 2, at about 28 draws per
  fight frame. A full game has many more, so extraction has to read the
  disk image rather than record play.

## Art packs

- **Extraction** decodes the sprite format straight from the disk image,
  for complete coverage, rather than keeping whatever appears during play.
- **Upscaling** uses an offline model, such as Real-ESRGAN, one of the
  community models on OpenModelDB, or ArtCNN's larger models, run on the
  player's GPU. Model weights have their own licences: check each, and have
  the builder download a model rather than bundle it where its licence is
  unclear.
- **Palettes.** Upscaled art comes out in full colour, but the game recolours
  sprites through its palette every frame. One way to keep fades, lighting
  and alternate costumes working is to store, beside each upscaled image,
  which palette entry each new pixel came from. This is the main open design
  question for the renderer.
- **Quality.** Each frame of an animation is upscaled on its own, so
  animation can shimmer, and models tend to make the games' pre-rendered 3D
  look plasticky. Expect to compare models, fix their settings, and review
  the most visible characters by hand.
- **Copyright.** Upscaled, redrawn or hand-painted art made from the games'
  characters is derived from the games' art. It never goes into this
  repository or a package; packs are built by and for each player.

## Order of work

| Phase | Work | Needs game files | Status |
|---|---|---|---|
| 0 | Upscaling shaders; check them on real frames | To check | Draft [#1](https://github.com/x2c/KI-Remastered/pull/1) |
| 1 | macOS: native build, then a packaged app; regression hashes on the Mac | To check | Builds and runs from source; first-launch compilers work with [#2](https://github.com/x2c/KI-Remastered/pull/2); app still to do (help wanted) |
| 2 | Display and sound: CRT beam simulator, variable refresh, resampler | No | Help wanted |
| 3 | Find the draw routines: sprites, then backgrounds and floors | Yes | Done for sprites, backdrops, stage videos, floors and shadows, draft [#3](https://github.com/x2c/KI-Remastered/pull/3) |
| 4 | Display list and HD renderer, sprites first | Yes | Working, experimental, draft [#3](https://github.com/x2c/KI-Remastered/pull/3) (on the hooks in [#2](https://github.com/x2c/KI-Remastered/pull/2)) |
| 5 | Local art pack builder: extract, upscale, review | Yes | Extraction from the disk image and upscaling with Real-ESRGAN or OpenModelDB models, draft [#3](https://github.com/x2c/KI-Remastered/pull/3); model choice and review continue |
| 6 | Backgrounds and floors in the HD renderer and packs | Yes | Working, experimental, draft [#3](https://github.com/x2c/KI-Remastered/pull/3); a few animated skies stay native |
| 7 | Widescreen, stage by stage | Yes | Planned |
| Alongside | Online play; music replacement | Partly | Help wanted |

## Other improvements

**macOS.** The program builds and runs from source on Apple Silicon (clang
and Homebrew SDL2), and with #2 all three first-launch compilers (Zig, the
system compiler, TinyCC) build the game code there. Still to do: a Makefile
and package target that makes a `.app`; signing, where the hardened runtime
blocks loading the locally built game module unless the app has the
`disable-library-validation` entitlement; and shaders. macOS gives the
program's OpenGL 2.1 context only GLSL 1.20, so presets that need
`#version 130` or later (xBR, ScaleFX, Lola Retro, Super-xBR + FSR, NNEDI3)
don't compile there yet. FSR works. The HD renderer has to live within the
same limit, or the program has to ask macOS for a 4.1 core context.

**Display.** The CRT beam simulator (Blur Busters and Timothy Lottes, MIT)
removes much of the motion blur on 120 and 240 Hz screens by drawing several
sub-frames per game frame. Variable refresh (G-Sync, FreeSync, ProMotion)
would let the game run at its true 58.96 Hz with no tearing, instead of 1.7%
fast on a 60 Hz vsynced screen. HDR is left out: SDL2 with OpenGL has no
practical path to it.

**Sound.** The DCS board makes mono at 31,250 Hz, which the program
resamples for the sound card; a windowed-sinc resampler would be cleaner.
Music replacement would map the games' sound commands to soundtrack files
the player owns. Because the board mixes music and effects into one output,
the plan is to keep the real board running untouched and run a second,
output-only board that gets every command except music.

**Widescreen.** The games compose a 320-wide picture and likely skip what is
off-screen, so the framebuffer alone gives nothing to widen. With the HD
renderer, the game's clipping and culling bounds can be widened at
translation time, and backgrounds drawn wider from the stage art; stage
edges, camera limits and the HUD then need work stage by stage. A cheaper
stopgap is decorative side fill: bezel art, or a blurred extension of the
picture's edges.

**Online.** Rollback netplay is already there. On top: NAT traversal, so
nobody has to forward ports (a small rendezvous server with a relay as
fallback, which has a running cost); replays, which are just a start state
and the inputs because emulation is deterministic; spectating, by streaming
the confirmed inputs; and training extras such as hitbox display and frame
advantage, which need more RAM locations found with game files.

## Not planned

- **Frame interpolation:** it adds at least a frame of lag and invents
  in-between frames, both wrong for a fighting game.
- **A new graphics API** (Metal or Vulkan): graphics stay on OpenGL, and the
  HD renderer fits within it.
- **AI audio upscaling:** offline only, and it has the same mixing problem as
  music replacement, for little gain.
