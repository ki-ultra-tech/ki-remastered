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
before. Movies load their next frames ahead; the order of frames is learnt
as they play and kept in the pack (`movies.txt`), so they are sharper from
the second time on.

## How it works

The emulation is untouched. Read-only hooks (`hooks.h`) on the games'
drawing routines record what each frame draws into its framebuffer:

- the sprite blitter: every sprite, with its palette, position, scale and
  drawing mode;
- the backdrop blitter, the stage-video decoder, and the floor's textured,
  flat and shaded polygons;
- the routines that draw whole pictures: movies, the title screen's
  run-length pictures, still screens, the high scores' background, the
  pictures added over movies (the Rare logo) and the bios' letters;
- the routine that copies the character select screen's portraits
  (Killer Instinct): each a small picture in its own colours, its frame
  included, put whole where the cursor is and half over the background
  elsewhere. Their art is made like a backdrop's, and drawn half see-through
  where the game blends them.

When the picture is taken at vblank, the list for the buffer shown goes
with it. At presentation, each item that has art is taken out of the
picture (each pixel back to what was under it) and drawn again from the
pack at full resolution, in the game's order, so what the game drew over it
still covers it. The palette at the time of the draw recolours the art, so
fades, flashes and costumes still show.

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
  before. So do the health bars.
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
- Packs, extracted sprites and HD screenshots are the games' art: never
  commit them.
