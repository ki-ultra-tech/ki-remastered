# Game settings

The cabinet's own options, set from the program's menu: the game version,
the CPU difficulty and the board's DIP switches.

## Using it

All in Menu → Game & system:

- **Game version** (`game.version`; for one run, `--game-version V`).
  Killer Instinct has L1.5D and L1.4, when both boot ROMs are there.
  Switching resets the game, like swapping the ROM on the cabinet, and each
  version keeps its own settings and high scores. L1.4 is the original
  release, with the bugs and infinite combos that L1.5D fixed.
- **CPU difficulty** (Extra easy to Extra hard): written to the disk's
  adjustments exactly as the game's operator menu does, so it applies after
  Reset.
- The DIP switches, read at power-on, so they apply after Reset:
  **Free play** (`game.free_play`, on), **Blood level** (`game.blood`:
  `none`, `low`, `medium`, `high`), **Blood colour** (Killer Instinct only,
  `game.blood_colour`: `red` or `white`), **Finishing moves**
  (`game.finishing_moves`) and **Attract-mode sound** (`game.demo_sounds`).
- **Auto-coin** (UltraCombo 2, `system.auto_coin`): with free play off,
  Start inserts the coins it needs.
- **Disk loading**: see [disk-loading.md](disk-loading.md).
- F2 opens the game's own operator test menu; 9 adds a service credit.

## How it works

- `adjust.c` reads and writes the operator adjustments in the disk's
  settings sectors, using the layout in the game profile, and keeps the
  game's checksum valid. The difficulty is stored as 0-4.
- The DIP switches are board state (`hw.dsw`, from `config_dsw()`), kept in
  save states. In netplay the host's apply.
- Each version's settings sectors go to their own file,
  `saves/<boot ROM stem>.settings`.

## Testing

- `KI2_SWITCH_TEST=N:V` switches to version V after N frames; the result
  must equal a fresh start of that version.
- `KI2_DSW=HEX` sets the DIP switches directly; `tools/regress.sh` fixes
  them so a player's settings don't change the hash.
- To find a disk setting, change it in the game's operator menu (the `test`
  button in scripts) and diff the settings files.
