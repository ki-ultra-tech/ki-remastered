# Training mode

Practice aids that work by writing to the game's RAM: health refills, the
clock stops, player 2 can be held on their last bar, the combo breaker
reward can stay on, and player 2 can be a recorded dummy.

## Using it

- F4 or Menu → Practice turns it on (`system.training`). Health refills a
  moment after each combo ends, and the round clock stops. In Killer
  Instinct this works on each of a fighter's two health bars.
- **Health refill** (`system.training_refill`, on): off keeps the clock
  stopped but lets damage add up.
- **Player 2 health** (`system.training_p2_health`): `full`, `last_bar`
  (their last bar, full) or `low` (last bar, low enough for an Ultra: 20 of
  120), set at the start of a round and after each combo.
- **Combo breaker reward** (`system.training_power`): in Killer Instinct the
  breaker spark stays on both life bars; in Killer Instinct 2 both super
  meters stay full.
- The dummy, in a two-player game: F8 records (your controls drive player 2,
  up to 10 seconds), F8 again stops, F9 plays the recording on a loop, F9
  again stops. Directions are recorded as pressed, so record from the side
  the dummy will be on.
- F3 shows both players' recent inputs in numpad notation, with the frames
  each was held (`system.input_display`).

## How it works

- `training.c`. The RAM locations (health, bars, clock, power meter,
  fighter) come from the game profile, and each value is sanity-checked
  before use, so other code versions are left alone. A game without known
  locations gets no training mode.
- `training_apply()` runs before every emulated frame and writes through
  `ram_touch()`, so states and rewind stay exact. Run-ahead frames advance
  no counters.
- `training_inputs()` rewrites the frame's inputs to record and play the
  dummy.

## Limits

Not available during netplay: it would change the game on one side only.

## Testing

- `KI2_TRAINING=N` turns training mode on in a headless run from frame N.
- To find a new RAM location, run two headless scripts that differ in one
  thing (hits or no hits), dump RAM at several frames (`KI2_DUMP_AT`) and
  compare them; `KI2_POKE=F:OFFSET:VALUE` writes a byte before frame F to
  confirm it. Never commit the dumps.
