# Announcer voice pack

Plays the announcer's combo calls from WAV files you supply, in place of
the game's own lines: for example the announcer of the 2013 Killer Instinct,
taken from your own copy of that game. With the 2013 names, a combo gets the
2013 game's name for its length (Triple, Quad, Solid ... Godlike) instead of
the arcade's (Triple ... Killer). UltraCombo 2 shows combo names without
saying them; with a pack, they are said. Off by default, and the emulation
is the same with it on or off.

## Using it

1. Put the WAV files in `announcer/` in the data folder (beside the program,
   see [launchers.md](launchers.md)), or name another folder in
   `paths.announcer`. File names are below. A line you leave out keeps the
   game's own.
2. Menu → Game & system → **Combo announcer**: Original, Voice pack with
   2013 names, or Voice pack with arcade names. It applies straight away.
   The row is shown in both games.
3. The log (`ki1.log`, `ki2.log`) says what was found:
   `announcer: 19 of 19 lines in ...`.

Settings, in `[audio]` of `ki1.ini` / `ki2.ini` (or `--set`):

| Setting | Values | |
|---|---|---|
| `announcer_pack` | `no` (default), `yes` | use the pack |
| `announcer_names` | `2013` (default), `arcade` | which name a combo gets |
| `announcer_volume` | 0-400 (default 100) | the pack's lines, in percent |

and `[paths] announcer` (empty: `announcer/` in the data folder).

The files can be PCM (8, 16, 24 or 32-bit) or 32-bit float, at any sample
rate, mono or stereo (mixed to mono). Trim any silence before the line so
it comes in on time.

| File | Arcade names: hits | 2013 names: hits |
|---|---|---|
| `triple.wav` | 3 | 3 |
| `super.wav` | 4 | |
| `quad.wav` | | 4 |
| `solid.wav` | | 5 |
| `hyper.wav` | 5 | 6 |
| `brutal.wav` | 6 | 7 |
| `master.wav` | 7 | 8 |
| `blaster.wav` | 9 | 9 |
| `extreme.wav` | | 10-11 |
| `awesome.wav` | 8 | 12-13 |
| `monster.wav` | 10 | 14-15 |
| `insane.wav` | | 16-17 |
| `beastly.wav` | | 18-20 |
| `king.wav` | 11 | 21-23 |
| `crazy.wav` | | 24-26 |
| `killer.wav` | 12 or more | 27-29 |
| `godlike.wav` | | 30 or more |
| `ultra.wav` | an Ultra | an Ultra |
| `combo-breaker.wav` | a combo breaker | a combo breaker |

With 2013 names, a combo whose 2013 file is missing gets the arcade name's
file, and without that the game's own line. The 2013 game's "Basic" (2
hits) isn't used: the arcade games call nothing under 3 hits. The game
stutters "C-C-C-Combo breaker" by calling it four times; the pack plays its
file once, so put the whole line in it.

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
4. Copy the ones you want into `announcer/` under the names above.

Keep the pack to yourself: it is Microsoft's audio. `announcer/` and
`*.wav` are in `.gitignore`.

## How it works

- `announcer.c` reads the pack and decides which line a call gets; `dcs.c`
  plays it. The game profile (`game.h`) has the sound board's numbers for
  the combo calls (`combo_sounds`) and where the game keeps each player's
  combo display and hit count (`combo_display`, `combo_hits`,
  `combo_quiet`, `combo_ultra`, `sound_mute`). A version whose profile has
  no `combo_sounds` gets no pack and no menu row.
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
- Run-ahead: a headless run with `--runahead 2` should give the same audio
  as one without, when the speculative frames' audio is thrown away as the
  program does.
