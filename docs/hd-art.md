# HD art

The games' art drawn again from upscaled pictures at the display's full
resolution, 4K included: the fighters and their effects, the scoreboard,
the stage backgrounds and floors, the shadows on them, the attract
mode's movies, title and still screens, and Killer Instinct's character
select portraits. Off by default.

The art pack is made on the player's PC from their own game files, with an
upscaler they supply, and stays there. Nothing of the games is downloaded,
committed or shipped.

## Using it

1. Extract every sprite and backdrop from the disk image:
   `ultracombo --game ki1 --extract-sprites sprites-ki1`
2. Upscale them into a pack: `python3 tools/upscale.py sprites-ki1 hd/ki1`
   with an upscaler (`--upscaler` for Real-ESRGAN, or `--model` for an
   OpenModelDB model run with PyTorch). README.md,
   [HD sprites](../README.md#hd-sprites-experimental), has the commands and
   the models that suit each kind of art.
3. Turn it on: `hd_sprites = yes` in `[video]` (`video.hd_sprites`, or
   `--set video.hd_sprites=yes` for one session). The pack is read from
   `hd/ki1` or `hd/ki2` in the data folder.
4. Play once through what you want in HD, then run `upscale.py` again with
   `--backgrounds-only`. Stage videos, floor textures, the attract mode's
   pictures and the select screen's portraits can't be found on the disk
   beforehand: the program saves each one to the pack's `todo` folder the
   first time it's shown.

Anything whose art isn't in the pack, or hasn't loaded yet, is drawn as
before. A whole picture's art starts loading as soon as the game draws it,
before it's shown. Movies load their next frames ahead; the order of
frames is learnt as they play and kept in the pack (`movies.txt`), so they
are sharper from the second time on. A picture that is followed by
different ones at different times, like the select screen's background
and its lightning, has all of them loaded ahead (up to 4 each, 15 frames
in all).

The game smooths its sprites' sides by drawing each run's first and last
pixel part see-through. The upscaled outline has smooth edges of its own,
so `upscale.py` leaves that smoothing out of the art. Packs made before 17
December 2026 have it, as a see-through line just inside each sprite's
edge, dashed down its sides: `upscale.py SPRITES PACK --fix-edges` takes
it out of the art already made, in minutes, without upscaling again. It
lists the sprites mended, and those made since, in `PACK/edges.txt`, so
running it again changes nothing.

### Your own art for a backdrop

A stage's backdrop can be replaced with art of your own: write it over its
`bg_<hash>.png` in the pack (`KI2_SPRITES=DIR` lists the hashes drawn,
`--extract-sprites` writes the originals). The art must have exactly the
original's shape and be at least as big, or it isn't used. Killer
Instinct has three stages with a backdrop; the others are drawn from
stage videos or from layered pictures:

| Stage | Backdrop | Shape | Bands |
|---|---|---|---|
| Night rooftop | 960x320 | 3:1 | rows 0-73 (sky, moon) at two thirds of the speed of rows 74-319 (skyline) |
| Sunset rooftop | 960x240 | 4:1 | one |
| Castle roof at night | 960x204 | 80:17 | rows 0-99 (sky, moon) slower than rows 100-203 (treeline) |

Keep in mind how the game shows it:

- A backdrop wraps round sideways: its right edge is drawn next to its
  left edge, and on some stages that join is on screen in a fight (the
  sunset rooftop shows columns 679 to 959 and then 0 to 120). The two
  edges must continue each other.
- A stage may draw a backdrop in bands that scroll at different speeds.
  The rows either side of a band's edge are shown next to each other at
  different places across, so the sky there should be the same colour all
  along.
- The fight's floor and the building it is on hide most of the lower
  part; the fly-in before each round shows more of it, across the whole
  width.
- Things the game draws into the picture or over it stay where the game
  puts them: the night rooftop's two billboards (at 195,105, 50x34, and
  583,90, 58x39, in 960x320 pixels), and the clouds drifting over the
  night and sunset rooftops and the haze over the canyon's river (one
  picture for all three, so new cloud art changes them all).
- The canyon bridge is drawn in layers, not from a backdrop: its walls
  are one 500x226 picture that slides sideways with the camera and doesn't
  wrap (a fight shows columns from about 7 to 492; rows 180-225 never
  show), under a sky of 100 frames, 320x98 each, that doesn't move. Art
  for the walls must be exactly 500:226, and for each sky frame 320:98.
  Rows 0-36 of the walls are the canyon's rim, drawn over the bottom of
  the sky: there the skyline is taken from the art, the sky showing above
  each column's first pixel that isn't black, so leave the art black above
  its rocks.
- When a fighter is in danger, Killer Instinct flashes the stage red by
  taking green and blue from every pixel drawn before the fighters. The
  same is taken from the art, so a blue sky flashes purple rather than
  red.

## How it works

The emulation is untouched. Read-only hooks (`hooks.h`) on the games'
drawing routines record what each frame draws into its framebuffer:

- the sprite blitter: every sprite, with its palette, position, scale and
  drawing mode. A sprite drawn at under half its size (the canyon's
  distant birds, a tenth of theirs) takes one of the several pixels under
  each of the screen's, so every screen pixel that has any of its pixels
  under it counts as the sprite's;
- the backdrop blitter, the stage-video decoder, and the floor's textured,
  flat and shaded polygons. A shaded polygon's colours come from a ramp
  in which each 5-bit colour is repeated for a few shades, so the game's
  floor shows bands; the HD floor softens each step over half of the run
  either side (`RAMP_SOFT` in `src/hd_gl.c`), so the bands go and the
  floor's darker patches keep their shape;
- the routines that soften the floor polygons' edges once they're drawn
  (Killer Instinct, profile `edges`), blending the pixels along each edge
  with their neighbours: the HD floor's edges are straight at full
  resolution, so the pixels they blended are drawn from the layers there,
  not as the game left them;
- the routines that draw whole pictures: movies, the title screen's
  run-length pictures, still screens, the high scores' background, the
  pictures added over movies (the Rare logo) and the bios' letters;
- the routine that copies the character select screen's portraits
  (Killer Instinct): each a small picture in its own colours, its frame
  included, put whole where the cursor is and half over the background
  elsewhere. Their art is made like a backdrop's, and drawn half see-through
  where the game blends them. Killer Instinct keeps drawing the one-player
  ladder's portraits all through the VS screen, under its two movies; a
  movie's frame, or any whole picture, hides in HD what was drawn before
  it where it goes;
- on Killer Instinct's night rooftop, the routine that redraws the two
  billboards inside the sky's backdrop every frame (profile `insets`): an
  advert of 18 pictures, and the fight itself made small. The backdrop
  keeps its art, and the billboards are drawn as layers of their own: the
  advert from its pictures' art, the small fight from the HD picture of
  the frame before (`HD_SCREEN`);
- the routine that adds the clouds drifting over the night rooftop to the
  picture, colour by colour (profile `clouds`), and the haze over the
  canyon's river, which jumps straight into its loop (`clouds_at`): drawn
  added over the HD layers from the cloud picture's art. Until that art is
  in the pack, the pixels a cloud changed are drawn as before;
- on stages drawn in layers (profile `layers`, the canyon), the rim of the
  walls, which the game draws over the sky column by column from each
  column's first pixel that isn't black: in HD both layers are drawn
  across the rim's rows and the walls' art keeps its own skyline (each
  column of the art clear above its first pixel that isn't black, with a
  soft edge), so the edge is the art's, not the game's steps;
- Killer Instinct's danger flash, the routine that takes the same amount
  of each colour from the whole picture every frame while a fighter is in
  danger (profile `fbsub`): it is taken from the art of everything drawn
  so far (backdrops, floor, clouds), so the stage flashes in HD. The
  fighters are drawn after it, and don't flash, as in the game;
- the routine that copies a saved picture over the whole framebuffer on
  Killer Instinct's Game over, Continue and Winner screens (profile
  `fbcopy`): the fight's last frame, darker, under their text. The HD
  picture of that frame is kept from when it was shown and drawn as much
  darker as the game's copy is (`HD_FROZEN`), with the text over it as
  usual.

When the picture is taken at vblank, the list for the buffer shown goes
with it. At presentation, each item that has art is taken out of the
picture (each pixel back to what was under it) and drawn again from the
pack at full resolution, in the game's order, so what the game drew over it
still covers it. The palette at the time of the draw recolours the art, so
fades, flashes and costumes still show.

A whole picture stays in a buffer's list for as long as the buffer shows
it, and goes into the other buffer's list too where the game copies it
across by code that isn't watched (the legal screens). A copy made after
the game began drawing into that buffer is found when the buffer is shown,
so the first showing of Killer Instinct's legal screen is in HD too.

Killer Instinct dissolves from one attract screen to the next: the next
movie's first two frames are blended with a saved copy of the last frame
shown, half and then a quarter of each colour (profile `fade`). The HD
frame of that last picture is kept, as for the Game over screen, and drawn
over the new frame's layers as much as the game takes of it, so the
dissolve is in HD and a pack's own art fades out with it. If the copy
isn't the last frame shown, those frames show as the game draws them.

### Combo names and other chrome

Killer Instinct's combo names (Triple to Killer, Ultra, and the names an
[announcer voice pack](announcer-voice-pack.md#names-on-screen) adds) are
chrome letters 13 pixels tall, which upscalers make lumpy and jagged. So
is the game's other small chrome lettering: Breaker!, Time Out and
Ultimate, the round's clock, a combo's hit count, and the high-score
tables' headings and names. None of them use the pack: the first time
each is shown, new chrome is made for it at 8 times the size
(`src/chrome.c`):

- The name's pixels are split into four bands by how bright they are: the
  dark extrusion under and beside the letters, the shaded faces, the faces
  and the highlights. That is the game's own layout of facets.
- Each band's shape is made big with Hyllian's xBR level 2 pixel-art
  scaler (MIT, ported from the GLSL in `shaders/xbr/`), which keeps
  straight edges and sharp corners, and rounded off a little. Lone pixels
  are dropped first.
- Each band is filled with its own chrome colours: the names (and Ultra
  and Breaker!) from the profile (`combo_chrome`: light at the top of the
  letters, darker at the bottom), the others from their own pixels (each
  band's mean colour at a few heights down the letters, so silver stays
  silver). The light facets get a small bevel lit from the top left, and
  a thin dark line goes round the whole picture.

The other chrome pictures are listed by their hash in the profile
(`chrome_sprites`); a picture of another version of the game that isn't
in the list is drawn from the pack. Ready, the words at the end of a round
(Perfect, Humiliation...) and the VS screen's Vs keep the pack's art: their
faces are smoothly shaded, and the bands cut them into flat patches.

That takes a few hundredths of a second on the loader thread; until then
the name is drawn at the game's resolution. The art is recoloured from the
game's palette like the pack's, so a fade still shows.

| Area | Files |
|---|---|
| Watching the drawing routines, their formats, extraction | `src/sprites.c`, `src/sprites.h` |
| The routines' addresses, per game | `src/game.h`, `src/game_ki1.c`, `src/game_ki2.c` |
| Draw lists, erasing, backdrops, stills, the `todo` folder | `src/hd.c`, `src/hd.h` |
| Loading art on a worker thread and drawing it with OpenGL | `src/hd_gl.c` |
| The chrome pictures' art | `src/words.c` (which draws are names or other chrome), `src/chrome.c` (the chrome), `combo_chrome` and `chrome_sprites` in `src/game_ki1.c` |
| Making a pack | `tools/upscale.py`, `tools/sprites.py` |
| Setting | `src/config.c` (`video.hd_sprites`), `src/main.c` |

## Limits

- Not while a libretro shader preset is on.
- Killer Instinct: the logo flying in after the first demo fight is drawn
  by the game's own 3D renderer and stays as before. On the lava stage,
  the haze behind the bridge and shadows over the bridge's planks stay as
  before, as do the fighters' shadows on the canyon's bridge. So do the
  health bars, the castle roof's lightning flash, the castle's walls in
  the fly-in before each round there, and part of the victory movie's
  last frame before the Winner screen. Its dissolves out of a demo fight
  or a high-score table show as the game draws them.
- Killer Instinct 2: the biographies' text, the high-score names and fades
  between screens are drawn as before. Its attract-mode pictures need a
  long upscaling run (about 2,500).
- Upscalers can invent texture or bend fine lettering; remake a picture
  with another model by deleting its PNG and running `upscale.py` again.

## Testing

- `tools/regress.sh` with HD on gives the same hash as with it off.
- Headless: `KI2_HD=PACK` draws from a pack anywhere, `KI2_HD_SHOT=F1,F2,...`
  writes `hd_<F>.png` at 3840x2160, `KI2_HD_WAIT=1` loads all art at once,
  `KI2_HD_STATS=1` prints how much was drawn in HD.
- `KI2_HD_NATIVE=F1,F2,...` shows what still isn't drawn in HD on those
  frames, and why ([hd-coverage.md](hd-coverage.md)).
- The night rooftop (Killer Instinct): `tools/regress-ki1.txt` with the
  second player's start moved from frame 2060 to 2089 picked it in
  testing on the interpreter (`KI2_NOREC=1`); with translated code, 2056
  picked it, 2076 the sunset rooftop, 2068 the castle roof and 2048 the
  canyon bridge. Which
  stage comes up depends on the settings file (its audits), so copy the
  same one before each run. The billboards are on
  screen during the fly-in before the round (from about frame 2576 to
  2660); clouds cross the sky in the fight. With their art in the pack,
  `KI2_HD_NATIVE` shows none of the sky at the game's resolution.
- Killer Instinct's danger flash: `KI2_POKE=2800:8bc8f:1,2800:8bc55:0`
  puts player 1 in danger in a fight that has started by frame 2800 (1.5d).
  Losing a one-player fight that way also brings up Game over and
  Continue; winning one, the Winner screen.
- Packs, extracted sprites and HD screenshots are the games' art: never
  commit them.
