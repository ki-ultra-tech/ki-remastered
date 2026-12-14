# Disk loading

The cabinet loaded each fight, movie and screen from a hard disk, and the
games are timed around it: the VS screen holds while the fight loads, and
the announcer finishes. By default the program's disk takes as long as the
cabinet's did.

## Using it

- Menu → Game & system → Disk loading: **Original drive** (default) or
  **Instant**. Setting: `game.disk_speed = original | instant`.
- It applies at once. In netplay the host's choice applies to both.
- `KI2_DISK=original|instant` overrides the setting, for tests.

## How it works

- `ide.c` charges each read a seek, a command overhead and about 4 MB/s
  per sector. The figures are typical early-1990s drive numbers, not
  measured on a cabinet.
- The choice is board state (`hw.instant_disk`), like the DIP switches: it
  is in save states. Instant emulates exactly as before drive timing
  existed.
- The games' wait for the disk (a dummy read, Cause, a timeout counter) is
  recognised and skipped to the end of the CPU's 256-cycle slice, since the
  disk only changes between slices (`is_irq_poll_loop` in `cpu.c`). Spinning
  through it pushed slower PCs over their frame budget at every load
  (issue #9).

## Limits

Slower isn't safer. At 2 MB/s, Killer Instinct's attract mode fell about
4 seconds behind its music, which runs on the sound board's own clock, and
the logo's spoken "Killer Instinct" before Glacius was cut. MAME's
near-instant drive cuts "Fight On" instead (issues #10, #11).

## Testing

`tools/regress.sh` pins `original`. Changing the timing changes emulation:
record the new hashes, bump `TIMING_VERSION` in `state.c`, and watch Killer
Instinct's attract mode and a VS screen in both games.
