# Game files

Players supply their own copies of MAME's `kinst` and `kinst2` sets. No game
files are in this repository or in any package.

## Using it

- Put the files in `run/`, named as MAME has them. README.md ("Setup",
  "Checking your files") lists them with their checksums.
- A CHD can also sit in a folder named after its set
  (`run/kinst2/kinst2.chd`). A raw image from `chdman extractraw`
  (`kinst2.raw`) works too, and is used if both are there.
- Paths can be set per game in `ki1.ini` / `ki2.ini` (`paths.rom`,
  `paths.disk`, `paths.sound`), or for one run with `--rom`, `--disk` and
  `--sound`. `--settings` names the file for the game's settings and high
  scores.
- `--write-raw PATH` writes the disk out as a raw image and exits.

## How it works

- `find_data()` (`main.c`) looks for each file as given, then in the
  folders of a game a launcher passed, beside the program and in `run/`
  there, in `run/` beside an AppImage, and in `run/` in the data folder.
- At startup `check_files()` compares the boot and sound ROMs with the
  profile's CRC32s, the CHD with MAME's SHA1, and the image's size with the
  disk geometry, and names any file that doesn't match. It warns and never
  refuses.
- The disk (`ide.c`) is a raw file or a CHD read through libchdr
  (`third_party/libchdr/`), and is never written. The games write only the
  first 32 KB: settings, audits and high scores. Those sectors are kept in
  memory, so save states cover them, and saved to
  `saves/<boot ROM stem>.settings`, one file per game version. A write
  anywhere else would be kept for the session only, with a warning; none
  has been seen.
- `ide_image_id()` hashes the disk's contents, so a raw image and a CHD of
  the same disk share built code, save states and netplay.

## Testing

- `tools/regress.sh` takes `DISK=` to pick the raw image or the CHD: both
  must give the same hash.
- `KI2_LOG_IDE=1` logs the disk commands.
