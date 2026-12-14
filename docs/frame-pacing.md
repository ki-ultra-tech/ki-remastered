# Frame pacing

The games run at 58.96 Hz, which few displays match. Frame pacing decides
what times each frame: the display's vsync or the sound card.

## Using it

- Menu → Graphics → Frame pacing, setting `video.pacing`:
  - `auto` (default): vsync on a ~60 Hz display, for perfectly smooth
    motion (the game runs 1.7% fast to match); the sound card, at the
    original speed, on other displays.
  - `vsync`: tear-free on any display. On ~60 Hz as above; on 120 Hz or
    144 Hz the game is timed by the clock at its own speed.
  - `audio`: always the sound card, at 58.96 Hz.
- If vsync doesn't actually wait for the display (a driver setting can force
  it off), the program notices within a few seconds, says "Vsync isn't
  working here" and times by the sound card. The menu then shows Frame
  pacing as "not working"; choosing it again retries vsync.
- `audio.latency_ms` (default 70) sizes the sound buffer: lower means less
  delay and more risk of crackle.
- The performance overlay (F10, `video.performance_overlay`) shows frames
  shown per second, the sound queued and the time spent emulating a frame.
  LOAD is that time as a share of a frame: under 100% the PC keeps up.

## How it works

`frontend.c` reads the display's refresh rate at startup and chooses vsync
or sound-card pacing. While vsync is in use it counts frames shown per
second, and falls back to the sound card when frames come much faster than
the display could show them.

## Testing

`KI2_DISPLAY_HZ=N` pretends the display refreshes at N Hz. Under Xvfb vsync
never waits, so a ~60 Hz setting exercises the fallback.
