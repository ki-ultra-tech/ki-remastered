# Netplay

Two players over the internet with rollback: your own inputs respond at
once, the opponent's are predicted and corrected, and both games stay in
sync. Linux and Windows play each other.

## Using it

- Host: Menu → Netplay → Host a game, or `--host [PORT]`. The UDP port
  (`netplay.port`, default 7845) must be reachable: forward it on the
  router, or both use a VPN such as Tailscale or ZeroTier.
- Join: Menu → Netplay → Address, then Join a game, or
  `--join HOST[:PORT]` (`netplay.address`).
- Input delay (`netplay.input_delay`, default 2 frames) trades a little
  responsiveness for fewer corrections: 1-2 for nearby players, 3-4 across
  a continent.
- Both sides need the same program version, game, ROM and disk image,
  checked when connecting. The host's settings sectors, DIP switches and
  disk loading apply. When the other player connects, both games restart at
  the title screen.
- During netplay there is no pause, rewind, state loading or training mode,
  and both sides run at the arcade's 58.96 Hz. The corner shows ping, input
  delay and the last rollback.

## How it works

- `net.c` is portable UDP, IPv4 only. `netplay.c` is the rollback. Each
  side schedules its input `delay` frames ahead and sends every input the
  other side hasn't acknowledged, so lost packets don't matter. Missing
  remote input is predicted by repeating the last one; when the real input
  differs, the machine rolls back through the save-state journal
  (`state.c`) and replays to the present. Both sides report how far ahead
  they are, and the one in front occasionally waits a frame.
- A hash of each confirmed second is compared to catch desyncs.
- On connecting, the sides compare the program version,
  `state_compat_id()` (ROM, state layout, timing, translated code) and
  `ide_image_id()` (the disk's contents). Modules from different compilers
  play together, because they emulate identically.

## Testing

- Headless: `--net-host PORT` and `--net-join HOST:PORT` play each side of a
  `--script` up to the `--headless` frame count. `--net-delay N`,
  `--net-fps F` and `--net-sim LATENCY:JITTER:LOSS%` simulate a poor link.
- `KI2_DESYNC_AT=F` corrupts one side at frame F, to check that the desync
  is caught.
