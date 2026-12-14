# Launchers

The program can be started by a front end with a game's path, plays
straight from a MAME folder, keeps everything it writes in one folder, and
takes any setting on the command line.

## Using it

- `ultracombo PATH`: a MAME set's zip (merged, split or non-merged; the
  clone `kinst14.zip` starts L1.4), the CHD (`roms/kinst2/kinst2.chd`) or a
  folder with the files. Started this way the game starts at once, Esc quits
  (F1 opens the menu) and Change game is hidden. README.md ("Starting from a
  launcher") has the set-up for LaunchBox, Playnite, ES-DE, Pegasus,
  Attract-Mode, Steam and RecompLauncher.
- `--data-dir DIR` keeps settings, saves, states, screenshots, logs and the
  built code in DIR, and looks for the game files in `DIR/run`.
- `--set section.key=value` (repeatable), `--fullscreen` and `--windowed`
  apply for one session. The `.ini` keeps its own value unless the player
  changes the setting in the game. `RECOMPLAUNCHER_MODE=bigpicture` starts
  in fullscreen the same way.
- A `quit` hotkey or pad button can be set for launchers that close games
  with their own key. Holding Back+Start for two seconds always quits.

## How it works

- `launch.c` works out the game from the path. Zipped files are found by
  CRC, so renamed files and other sets' layouts work; they are unpacked once
  into `cache/roms/<set>/` under the profile's names (miniz, from libchdr's
  dependencies). The CHD is read where MAME keeps it. `find_data()` then
  looks in those folders first.
- `data_dir()` (`main.c`) is where everything writable goes: `--data-dir` if
  given, else beside the program if that folder is writable, beside an
  AppImage that has `run/` next to it, else the user data folder
  `UltraCombo`. Bundled read-only files come from `base_dir()`.
- `config_override()` (`config.c`) applies `--set` values without saving
  them.
- `recomplauncher.json`, shipped in the packages, tells RecompLauncher how
  to start each game and which settings to show
  ([schema](https://recomplauncher.com/schema/recomplauncher.json)). Change
  it when one of those settings is renamed or its values change.

## Testing

Run a copy of the program from a scratch folder with a zip, a CHD and a
folder as the path, and check that nothing is written outside the data
folder.
