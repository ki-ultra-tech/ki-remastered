# Stage life

An option that gives the stages weather and air: snow, rain, embers, dust,
ash, sparks, petals or fireflies, haze round the far ground and mist on the
floor, heat shimmer over the hot stages, lightning in the storms, a strip
light on the blink in the gym, and dust (or snow, or splashes) where a
fighter lands. It is off by default, so the games look as the arcade did until you turn it on.

It works over the original sprites and over [HD sprites](../README.md#hd-sprites-experimental),
with or without [glow and soft shadows](glow-and-soft-shadows.md), and
changes nothing in the emulation: save states, netplay and the regression
hashes are the same with it on or off.

## Using it

Menu → Graphics → **Stage life**:

| Setting | Values |
|---|---|
| `video.stage_life` | `off` (default), `subtle` (half the particles, thinner air), `strong` |

It is kept in `ki1.ini` / `ki2.ini`, and can be given for one session on
the command line, e.g. `--set video.stage_life=strong`. It shows only in a
fight, fading in as it starts and out as it ends: not in the intros, the
attract mode, the character select or the VS screen.

What each stage gets:

| Killer Instinct | |
|---|---|
| The boxing gym (Combo's) | dust in the lamplight, a strip light on the blink, no mist |
| The library | dust in the firelight, warm haze |
| The street | rain, grey mist on the road |
| The temple in the snow (Glacius's) | heavy snow |
| The castle's bridge | dust, mist |
| The canyon at sunset | blowing dust, heat shimmer |
| The desert at night | dust, cold haze |
| The rooftop at night (Orchid's) | rain, and nothing else |
| The rooftop at sunset (Cinder's) | only the dust of landings |
| The golden temple | embers and dust |
| The mountain in the snow | heavy snow, wind |
| The ship's hold | dust, low mist |
| The factory | sparks and dust |
| The ring over lava | embers and ash, heat shimmer |
| The temple over lava (the last fight) | embers and ash, heat shimmer |

| Killer Instinct 2 | |
|---|---|
| The castle's hall | dust in the firelight, warm haze |
| The jungle swamp | rain, mist, lightning |
| The wreck in the snow | snow |
| The wreck in the jungle | fireflies and dust |
| The waterfall | falling petals, mist over the water |
| The dungeon | dust, low mist |
| The burning city | embers and ash |
| The temple's roof | light snow, haze over the mountains |
| The stones at sunset | embers and ash, heat shimmer |
| The ship in a storm | heavy rain, lightning |
| The laboratory | sparks and dust |

Every stage in the tables also gets a puff where a fighter lands, from a
jump or knocked down, bigger the harder it comes down: dust the colour of
the floor under it, snow on the snowy stages (powder and flakes thrown up),
and drops splashing up on the wet ones.

## Depth and parallax

The game already scrolls its stages in depth: its backgrounds are
pre-rendered views of the stage pieced together as the camera moves, or
backdrops scrolled at different speeds per band. Stage life doesn't cut
that art into new layers. It adds layers of air at depths in front of and
behind the fighters, each moving with the game's camera as far as its depth
says:

- the haze round the horizon moves at a quarter of the camera's speed, far
  away;
- particles behind the fighters move slower the further back they are
  (depth z moves 1/z as far, and is 1/z as big and as fast);
- the mist on the floor moves with the fighters;
- particles and a thin mist round the feet in front of the fighters move
  faster than them, larger and softer, as if out of focus.

So when the camera follows the fight across the stage, the near snow
streams past and the far flakes and the haze hang back: the depth reads
even where the stage's own art is one flat picture.

## How it works

`life.c` reads four things from the game's RAM, only reading:

- the stage being fought on: a byte at profile `stage` (KI1 `0x8623a`, KI2
  `0x7f5706`) holding the game's number for it, which picks the stage's
  entry in the profile's `stage_life` table (`game_ki1.c`, `game_ki2.c`).
  Both games set it as they pick the stage for every fight, one- or
  two-player. (KI1's `0x8dc28`, which an earlier version read, holds only
  the last random pick of a two-player fight or a demo, so one-player
  fights got nothing.) KI1 loads its ring over lava as stage 5, the canyon,
  with the byte at `0x34f3a` set; profile `stage_alt` says so, and the
  table has it as 20;
- the camera's position across: a word at profile `camera_x` (KI1
  `0x861c0`, KI2 `0x7f5680`), in 24.8 picture pixels. KI2's grows as the
  view moves right, KI1's shrinks (profile `camera_reversed`). The
  particles and the landings' puffs move with the view; the mist, haze and
  heat shimmer move by the word as the game keeps it, which on KI1 is the
  other way: KI1's backgrounds are pre-rendered views that turn as they
  pan, and in play testing its mist looked better so;
- whether a fight is on: the fighters' blocks (profile `fighter_p1`), as
  training mode reads them;
- where each fighter is: in its block, the same in both games, its feet on
  the picture (16-bit whole pixels, across at profile `fighter_x` = `0x6a`,
  down at `fighter_y` = `0x6e`) and how high it is off the floor (32-bit,
  8.8, `fighter_air` = `0x0c`; 0 on it).

They were found by comparing headless fights on each stage, one- and
two-player, walking and jumping, and checked in the code that picks the stage
(KI1 1.5d and KI2 L1.4; KI1 1.4 not checked). Every particle is a function of the frame
number: where it starts, how it falls, drifts, spins or flickers, all from
a hash of its number. Nothing is kept from frame to frame except the fade
and the landings, so rewind, run-ahead and netplay rollbacks show the air
where it would be. A landing is seen as it happens, on a drawn frame where
a fighter that was off the floor is on it again, and kept by its frame
number, where on the stage, how fast it came down and the floor's colour
round its feet (the stage's own pixels, through the stage mask); its puff
is then a function of the time since, like the rest. Up to eight are kept,
for a little over a second each; a rewind to before one, or a state
loaded, forgets it.

`life_gl.c` draws it with OpenGL 2.1:

- the haze and mist from a tiling noise texture made at start, at two
  sizes drifting with the wind; on a misty stage (the table's `fog`; none uses it now), also
  a bank of mist high over the stage, above the fighters' heads and behind
  them, so it hangs over the scene rather than round the fighters;
- particles as soft quads (round, or long for rain and sparks), blended or
  added (embers, sparks, fireflies glow);
- heat shimmer: what is drawn so far, copied and redrawn rippling between
  the horizon and the floor;
- lightning (table column `lights` = `LIFE_LIGHTNING`): the sky and the
  stage brightened, most at the top, now and then for a few frames;
- a strip light on the blink (`LIFE_FLICKER`): now and then a burst of
  dips a few frames each, the stage darkened, not the fighters or the
  scoreboard (the game draws no light we could dim in the fighters
  without relighting them).

Behind the fighters it draws only where the stage shows, through the
stage mask the glow and soft shadows already work out from the game's
draws (`fx.c`); the first and last columns the game leaves black (KI1) get
nothing. In front of them it fades out over the scoreboard's rows (profile
`hud_rows`). `video.c` draws, in order: the picture, the HD backdrops, the
soft shadows, the air behind the fighters, the HD sprites, the glow, the air
in front of them.

| Area | Files |
|---|---|
| Which stage, the camera, every particle where it is | `src/life.c`, `src/life_frame.h`, `src/life.h` |
| Drawing it | `src/life_gl.c` |
| What each stage gets, the RAM locations | `src/game.h` (`stage_life_t`), `src/game_ki1.c`, `src/game_ki2.c` |
| The stage mask and the floor's row it draws by | `src/fx.c`, `src/fx_gl.c` (`fx_gl_frame`, `fx_gl_stage`) |
| Order of drawing | `src/video.c` (`gl_present`) |
| Settings and menu | `src/config.c`, `src/frontend.c` |

## Limits

- Stages not in the table get nothing. KI1's table has every stage the
  game picks from (its own tables: 0-8, 10-12, 15 and 20, and 14 for the
  last one-player fight) but Cinder's rooftop at sunset (8), which is left
  as it was after play testing; KI2's numbers 2, 9, 10, 13 and 14 weren't
  reached. Adding one is a
  row in the profile. `KI2_LIFE_DEBUG=1` prints, every second of a drawn
  frame, the stage number it reads, whether a fight is on, the camera and
  how far it has faded in, and says when a stage isn't in the table; and
  each landing it sees, with where and how fast.
- Landings are seen only on drawn frames: a headless run sees them only
  if `KI2_HD_SHOT` takes every frame from the jump to the landing. A
  fighter swept off its feet, never off the floor, kicks up nothing.
- The horizon rows, colours and amounts were tuned by eye from 4K
  screenshots of one camera position per stage.
- Not with a libretro shader preset (the same as HD sprites and glow), or
  without OpenGL.

## Testing

- `tools/regress.sh` must give the same hash with it on as off. Run the
  command in the script by hand with `--set video.stage_life=strong` and
  `KI2_HD_SHOT` frames in the fight, so the drawing runs too.
- Test a one-player fight as well as two-player ones: the games pick
  their stages differently for each.
- `KI2_HD_SHOT=F1,F2,...` in a headless run writes `hd_<F>.png` with it at
  3840x2160 (with HD art if `KI2_HD` is given). A shot fades straight to
  full strength.
- To see a landing headless, add a jump to the script (`F:p1up:6`) and shoot
  every frame from a few after it until a second after it lands; the log
  says when it landed with `KI2_LIFE_DEBUG=1`.
- These screenshots are the game's art: never commit them.
