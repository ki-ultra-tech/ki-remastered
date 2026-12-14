# Game picker

One program plays both games: UltraCombo (Killer Instinct) and UltraCombo 2
(Killer Instinct 2). At startup it works out which one to run.

## Using it

- `--game ki1` or `--game ki2` runs that game, for shortcuts.
- Otherwise, with one game installed it starts straight away. With both, a
  picker asks: left/right or a click chooses, Enter or the controller's
  select button starts. The choice is remembered (`last_game.txt` in the
  data folder).
- With neither installed, a welcome screen says where the files go and
  waits for them.
- Menu → Change game goes back to the picker. It is hidden when a launcher
  started the game.

A game counts as installed when the boot ROM of one of its versions is found
(see [game-files.md](game-files.md)).

## How it works

- Everything that differs between the games is in a profile (`game_t` in
  `game.h`, filled in `game_ki1.c` and `game_ki2.c`): names, files, disk
  geometry, I/O addresses, RAM locations. `choose_game()` in `main.c` picks
  the profile at the top of `main()`, before anything reads `game`.
- The picker and welcome windows are `picker.c`.
- Change game is `machine_restart_to_picker()` (`main.c`): it saves the
  settings and the disk's settings sectors, then starts the program again
  without `--game`.
- Each game keeps its own files, named after `game.id`: `ki1.ini` /
  `ki2.ini`, logs, `slotN.ki1s` / `slotN.ki2s`, screenshots. Translated code
  records its game, so a module never runs the other one.

## Testing

- Headless runs never show the picker: they use `--game`, the only game
  installed, or the one used last.
- Under Xvfb (CLAUDE.md, "Workflows"), run a copy of the program from a
  scratch folder with both games' files, and check the picker, the
  remembered choice and Change game.
