# Save states, rewind and run-ahead

All three rest on one mechanism: the machine's whole state can be saved and
restored exactly.

## Using it

- F5 saves and F7 loads the current slot; F6 moves to the next slot (1-9,
  `system.state_slot`). States go to `states/slot1.ki1s` … `slot9.ki1s` and
  `slot1.ki2s` … `slot9.ki2s`, about 6 MB each. They include the disk's
  settings sectors.
- Hold Backspace to rewind (`system.rewind`, on). `system.rewind_mb`
  (default 256) keeps about 50 seconds.
- Run-ahead (`system.run_ahead`, 0-2, default 0). Killer Instinct 2 shows
  the result of an input one frame after it reads it; run-ahead 1 hides that
  frame by emulating one frame ahead each frame. It costs about one extra
  frame of CPU time, and pauses for a moment on frames too heavy to repeat
  (loads, movie decoding) rather than stuttering. Killer Instinct has no
  such lag, so 0 is as the arcade played.
- There is deliberately no "resume where you left off" on launch.

## How it works

- `state.c`. Memory is tracked in 4 KB pages: RAM and the disk's settings
  sectors. Stores mark pages dirty, and a mirror holds every page as it was
  at the last checkpoint, so a checkpoint or a rollback copies only the
  pages a frame touched (about 50 of 2184 in a fight). Rewind keeps a
  history of checkpoints; run-ahead and netplay roll back to the last one.
- Frontend code that writes emulated RAM must call `ram_touch()`, or the
  journal misses the write. Training mode does, and advances no counters on
  run-ahead frames (`training_apply(real)`).
- A state file loads only into a build with the same layout
  (`FILE_VERSION`, core size) and the same boot ROM. Netplay also compares
  `state_compat_id()`, which covers the timing (`TIMING_VERSION`) and the
  translated code.
- Save states compare raw bytes, so `memset` any local struct before
  copying it into a state: padding once made gcc and Zig builds differ.

## Testing

- `make test-state-files` checks state files with synthetic data: round
  trips, truncated and invalid files. No SDL or game files needed.
- Headless: `--rewind-test N` rewinds N frames every N frames, replays and
  checks the state matches; `--runahead N` runs N frames ahead and rolls back
  after each frame; `--save-at F P` and `--load P` save and load state files.
