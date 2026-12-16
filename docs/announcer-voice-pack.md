# Announcer voice pack

Adds combo calls from WAV files you supply, such as the 2013 Killer
Instinct's, taken from your own copy of that game. By default the game's
own lines stay as they are for every combo the arcade names, and the pack
adds the 2013 game's new names for long combos: Insane, Beastly, Crazy and
Godlike, and Holy Shit for any combo of 50 hits or more that isn't an Ultra. It
can also replace every line, or follow the 2013 game's names all the way
(Triple, Quad, Solid ... Godlike). In UltraCombo the name on
screen changes to match, in the game's own lettering. UltraCombo 2 shows
combo names without saying them; with a pack, they are said. A pack can
also say Show no mercy when a fighter is left dazed at the end of a
fight. Off by default, and the emulation is the same with it on or off.

## Using it

1. Put the WAV files in `announcer/` in the data folder (beside the program,
   see [launchers.md](launchers.md)), or name another folder in
   `paths.announcer`. File names are below. A line you leave out keeps the
   game's own.
2. Menu → Game & system → **Combo announcer**. It applies straight away,
   and the row is shown in both games:
   - **Original**: the game's lines only.
   - **Original + 2013 names past 15 hits** (`extended`, `new`): the game's
     lines up to 15 hits, then Insane, Beastly, Crazy and Godlike, three
     hits each, closer together than in the 2013 game so that none of the
     game's names is said again past 15, and Holy Shit from 50. In
     UltraCombo 2 every name comes from the pack.
   - **2013 names, all from pack** (`2013`, `all`), with Holy Shit from 50.
   - **Arcade names, all from pack** (`arcade`, `all`).
3. The log (`ki1.log`, `ki2.log`) says what was found:
   `announcer: 21 of 21 lines in ...`.

Settings, in `[audio]` of `ki1.ini` / `ki2.ini` (or `--set`):

| Setting | Values | |
|---|---|---|
| `announcer_pack` | `no` (default), `yes` | use the pack |
| `announcer_names` | `extended` (default), `arcade`, `2013` | which name a combo gets |
| `announcer_lines` | `new` (default), `all` | `new`: the game's own line wherever it calls the right name, the pack for the rest; `all`: every line the pack has |
| `announcer_volume` | 0-400 (default 100) | the pack's lines, in percent |

and `[paths] announcer` (empty: `announcer/` in the data folder).

The files can be PCM (8, 16, 24 or 32-bit) or 32-bit float, at any sample
rate, mono or stereo (mixed to mono). Each is levelled to the loudness of
the game's own line for the same call (for Insane to Holy Shit, its
Killer, whose place they take), so lines mastered louder (the 2013 game's are four
to eleven times louder) sit with the arcade's; `announcer_volume` adjusts
from there. Levelling never makes a line clip. Trim any silence before the
line so it comes in on time.

| File | `arcade`: hits | `extended`: hits | `2013`: hits |
|---|---|---|---|
| `triple.wav` | 3 | 3 | 3 |
| `super.wav` | 4 | 4 | |
| `quad.wav` | | | 4 |
| `solid.wav` | | | 5 |
| `hyper.wav` | 5 | 5 | 6 |
| `brutal.wav` | 6 | 6 | 7 |
| `master.wav` | 7 | 7 | 8 |
| `blaster.wav` | 9 | 9 | 9 |
| `extreme.wav` | | | 10-11 |
| `awesome.wav` | 8 | 8 | 12-13 |
| `monster.wav` | 10 | 10 | 14-15 |
| `insane.wav` | | 16-18 | 16-17 |
| `beastly.wav` | | 19-21 | 18-20 |
| `king.wav` | 11 | 11 | 21-23 |
| `crazy.wav` | | 22-24 | 24-26 |
| `killer.wav` | 12 or more | 12-15 | 27-29 |
| `godlike.wav` | | 25-49 | 30-49 |
| `holy-shit.wav` | | 50 or more | 50 or more |
| `ultra.wav` | an Ultra | an Ultra | an Ultra |
| `combo-breaker.wav` | a combo breaker | a combo breaker | a combo breaker |

With `new`, only `insane`, `beastly`, `crazy`, `godlike` and `holy-shit`
are used in UltraCombo, since the game has its own recording of every other line;
UltraCombo 2 has recordings only of the Ultra and the combo breaker. A
combo whose file is missing gets the game's own name for it: its own line,
or the pack's file for that name with `all`. The 2013 game's "Basic" (2
hits) isn't used: the arcade games call nothing under 3 hits. The game
stutters "C-C-C-Combo breaker" by calling it four times; the pack plays its
file once, so put the whole line in it.

Holy Shit isn't one of the 2013 game's lines: put in any recording you
have of it. Like the 2013 lines, keep it to yourself if it comes from
another game. During an Ultra the game says Ultra however long the combo,
so Holy Shit is only for other combos.

## Show no mercy

`show-no-mercy.wav` is said when a fighter's last bar runs out and they
are left in danger, dazed, for the winner to finish (the red flash in
UltraCombo), in both games and with any `announcer_names`. It isn't said
when the first bar runs out. If the pack is saying a line just then, it
comes after it. Like Holy Shit, it isn't one of the 2013 game's lines:
use any recording you have, and keep it to yourself. Leave the file out
to go without it.

## Names on screen

In UltraCombo, when the pack says a name the game wouldn't (Insane,
Beastly, Crazy, Godlike and Holy Shit, or with `2013` names such as Solid), the name
the game shows with the hit count is that name too. There is nothing to
set: it follows the announcer setting, for each line the pack has a file
for. Where the pack says the game's own name, the game's picture stays.

The new names are made from the game's own pictures of names, with the
same letters and colours: a name the game has a picture of (Master,
Awesome, King ...) is drawn from that picture, and the others are spelt
with letters cut from them (the E of Killer, the G of King, the H of
Hyper, and so on), with a gap the width of an I between Holy and Shit.
C, D, Y and Z are pieced together from parts of other letters. The game
has no Q or X, so the `2013` names Quad and Extreme keep the game's own
name on screen (Super, Monster).

With HD sprites on (`video.hd_sprites`), the name is drawn in HD in chrome
made from its pixels, as every combo name is (see
[HD art](hd-art.md#combo-names-and-other-chrome)); without them it is drawn at the game's
resolution. The flash and the shrinking at the end are the game's, over
the new name.

## Getting the 2013 lines from your own copy

The 2013 game's audio belongs to Microsoft. This project doesn't ship any
of it, and don't download copies from the web: take the lines from a copy
you own. The game is free to play on Steam (app 577940) and in the
Microsoft Store, for Windows only.

1. Get the game's sound files.
   - On Windows, install it from Steam and look in its folder.
   - On macOS or Linux, [DepotDownloader](https://github.com/SteamRE/DepotDownloader)
     (GPL-2.0) downloads only the files you name from the Windows version,
     with your own Steam account. Add the game to your Steam library first
     (Play Game on its store page gives you the free licence). Then:

         brew tap steamre/tools && brew install depotdownloader
         echo 'regex:(?i)audio.*\.(wem|bnk|pck)$' > ki-audio.txt
         DepotDownloader -app 577940 -os windows -username YOUR_STEAM_NAME \
             -filelist ki-audio.txt -dir ki2013

     It asks for your password and Steam Guard code, and downloads only the
     audio, not the whole game (about 30 GB).
2. Convert them to WAV with [vgmstream](https://github.com/vgmstream/vgmstream)
   (`brew install vgmstream` on macOS; builds for Windows and Linux on its
   site). The game uses Wwise: `.wem` files are single sounds, `.bnk`
   soundbanks hold many.

       mkdir wav
       find ki2013 -iname '*.wem' -exec sh -c 'vgmstream-cli -o "wav/$(basename "$1" .wem).wav" "$1"' _ {} \;
       find ki2013 -iname '*.bnk' -exec vgmstream-cli -S 0 -o 'wav/?f_?s.wav' {} \;

3. Find the lines by ear. The sounds are numbered, not named, but the
   announcer's combo calls are short and come together. The 2013 game has
   more than one announcer voice: pick one and take all its lines from it.
   [wwiser](https://github.com/bnnm/wwiser) can show which of the game's
   events plays which sound, if you need to narrow it down.
4. Copy the ones you want into `announcer/` under the names above. Where
   the game's files have names, the combo calls are like
   `ANN_GodLikeCombo_CS_01.wav`, with several takes of each.

Keep the pack to yourself: it is Microsoft's audio. `announcer/` and
`*.wav` are in `.gitignore`.

## How it works

- `announcer.c` reads the pack and decides which line a call gets; `dcs.c`
  plays it. The game profile (`game.h`) has the sound board's numbers for
  the combo calls (`combo_sounds`) and where the game keeps each player's
  combo display and hit count (`combo_display`, `combo_hits`,
  `combo_quiet`, `combo_ultra`, `sound_mute`), and how loud its own line
  for each call is (`announcer_loudness`), which each file is levelled to
  as it loads. `danger` is a byte that is nonzero while a fighter is in
  danger: the danger flash's mask in UltraCombo, a flag in UltraCombo 2,
  found by comparing fights ended on the first bar and on the last.
  `announcer_frame()` says Show no mercy in the frame it is set; after a
  state is loaded, `announcer_loaded()` reads it again, so run-ahead,
  rollback and rewind don't take being in danger for going into it. A version whose profile has no `combo_sounds` gets no pack
  and no menu row.
- Levelling (`level_clip()`): a file's loudness is measured as ITU-R
  BS.1770 measures it (K-weighted, in 400 ms blocks every 100 ms, gated at
  -70 LUFS and at 10 LU under the mean), from its first sound to its last,
  and it is scaled to the profile's figure for the call it stands in for:
  its own name's; for Quad, Solid and Extreme the call at the same count
  (Super, Hyper, Monster); for Insane to Holy Shit, and Show no mercy,
  Killer's. A call the game
  has no line for (UltraCombo 2's names) gets the mean of those it has. The
  gain stops short of clipping. The profile's figures were measured the
  same way at the board's output, on a recording with the game's line
  minus one with the pack on and silent files. The game's lines differ by
  up to 3 dB (UltraCombo: Master -34.4 LUFS to Monster and Ultra -31.5;
  UltraCombo 2's are 2 to 3 dB louder), so each file gets its own call's
  figure. Levelled by the 90th percentile of their RMS over 20 ms, as
  before, the 2013 lines came out 1 to 2 dB under the game's by this
  measure: more of their sound is in short bursts, which that percentile
  took for the whole line.
- With `announcer_lines = new`, a call is left alone when the game's own
  line is the name the combo should get, so those lines are exactly the
  game's.
- The game sends the sound board a number for each call. The board always
  gets it, so the emulation doesn't change. When it is a call the pack
  replaces, what you hear comes from a stand-in: a copy of the board made
  just before the call, run without it. The pack's line plays over it.
  Once the stand-in's output matches the real board's again (2048 samples
  in a row), or 4 seconds after the line, with a short fade, you hear the
  real board again. The line is mixed in emulated time, so it lands at the
  same moment at any speed.
- The hit count in RAM is checked against the call before it is used; if
  it doesn't fit (another game version), the call keeps its arcade name.
- UltraCombo 2 has silent names (sound 0) for 3 to 12+ hits and says only
  Ultra and Combo breaker. `announcer_frame()` reads the combo display
  after each frame and says the name in the frame the game would call it,
  unless the game's sound is muted then.
- The names on screen (`words.c`) are a change to what is drawn only. The
  HD renderer (`hd.c`) already sees each of the blitter's draws: when one
  is a picture from the game's bank of names (profile `combo_words`), and
  the pack says another name for that player's hit count
  (`announcer_says_instead()`), it erases the game's picture and draws the
  name in its place, centred where the game's was. The letters are a table
  in the profile (`combo_letters`): for each letter, the parts of which
  picture it is cut from. At the game's resolution the name is written
  into the picture after the frame is drawn (`hd_words_native()`): pixels
  that later draws blended over, such as the flash as the name comes up,
  are blended again over the new name. In HD, `hd_gl.c` loads every
  name's art, the game's own names' too, from `words_art()`, which makes it
  from the name's pixels (`chrome.c`).
- The stand-in and the line are not in save states. They are kept beside
  the last few checkpoints, so run-ahead, rollback and rewind pick them up
  again; loading any other state drops them, and the board's own sound
  carries on.

## Limits

- Checked on Killer Instinct L1.5D and Killer Instinct 2 L1.4. On L1.4 of
  the first game the calls are replaced, and if its RAM differs, combos
  keep their arcade names.
- Only the calls in the table are covered. UltraCombo 2's other combo
  messages, shown with their own text, keep the game's sound.
- In netplay each side hears its own pack; nothing is sent.
- Names on screen only in UltraCombo (the first game's L1.5D, whose bank
  of names is known). In UltraCombo 2 the names stay the game's. Quad and
  Extreme can't be spelt (no Q or X).
- During an Ultra the game's name is left alone.
- Show no mercy is only said, never shown. In the fights tested the loser
  lay on the floor until the win, so it is said as they go down rather
  than as they stand dazed.
- If a replaced call falls on a frame that run-ahead or a rollback runs
  again, from a state older than the last few checkpoints, the game's own
  line can be heard for that call.

## Testing

Never use or commit game audio, 2013 or arcade, for tests. A pack of test
tones does: any WAVs under the right names, such as a different sine for
each line, so each call can be told apart in a recording.

- The regression hash must be the same with the pack on: run the command
  line from `tools/regress.sh` with
  `--set audio.announcer_pack=yes --set paths.announcer=DIR` added, for both
  games and both modes.
- To make the game call a combo, `KI2_POKE` its display before frame F:
  `F:87b61:HITS,F:87b60:89` (Killer Instinct) or `F:7f7071:HITS,F:7f7070:89`
  (Killer Instinct 2), HITS in hex, 63 for a combo breaker. Add
  `F:89f12:1` / `F:7f982a:1` with 13 or more hits for an Ultra. Record with
  `KI2_WAV` (game audio: never commit it) and compare runs with the pack
  off, with silent WAVs and with tones: the pack-off and silent runs differ
  only where the game's lines were, the tone and silent ones only at the
  pack's lines.
- Loudness: with those pokes and `announcer_names = arcade`,
  `announcer_lines = all`, the tone run minus the silent one is each of
  the pack's lines as heard. Measured as `level_clip()` measures, each
  should come out at the profile's figure for its call, within about
  0.1 dB. The profile's figures come from the pack-off run minus the
  silent one, which is the game's own lines: that is game audio, so
  measure it on your own machine only and delete the recordings.
- Show no mercy: empty a fighter's last bar and land a hit. In UltraCombo,
  from the start of a fight, `F:8bd8f:1,F:8bd55:4` leaves player 2 four
  points on the last bar (`8bc8f`, `8bc55` for player 1;
  `F:8bc8f:1,F:8bc55:0` puts player 1 in danger at once); in UltraCombo 2,
  `F:7fc23f:1,F:7fc205:4`. The line should be heard once, about 20 frames
  (UltraCombo) or 10 (UltraCombo 2) after the hit, and not when only the
  first bar empties (`F:8bd55:4`, `F:7fc205:4`). With `--runahead 2` it
  should still start once in the frames that are kept.
- Names on screen: a headless run with `KI2_HD=PACK KI2_HD_SHOT=F,...`
  writes those frames in HD (`hd_<F>.png`) and at the game's resolution
  (`frame_<F>.ppm`); without a pack, `--headless F` writes the last frame
  (`frame_last.ppm`, in the working folder). Poke 10, 13, 16, 19 and 32
  hits (hex) for Insane, Beastly, Crazy, Godlike and Holy Shit (31 is
  still Godlike; 3c with the Ultra flag is still Ultra), and use the second
  player's display (`F:87b63:HITS,F:87b62:89`) as well: the names are
  centred on each player's side. Check the frames as the name comes up
  (the flash, about 20 frames) and as it shrinks away. The regression
  hash must not change with `video.hd_sprites` on or off. These frames are the game's art:
  never commit them.
- Run-ahead: a headless run with `--runahead 2` should give the same audio
  as one without, when the speculative frames' audio is thrown away as the
  program does.
