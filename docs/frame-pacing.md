# Frame pacing

The games run at 58.96 Hz, which few displays match. Frame pacing decides
what times each frame: the display's vsync or the sound card.

## Using it

- Menu → Graphics → Frame pacing, setting `video.pacing`:
  - `auto` (default): vsync on a ~60 Hz display, for perfectly smooth
    motion at 60 frames a second (the game runs 1.7% fast to match). On a
    display at a multiple of that (120, 180 or 240 Hz) each frame is shown
    for 2, 3 or 4 refreshes, for the same steady 60. The sound card, at the
    original speed, on other displays (144 Hz, 165 Hz).
  - `vsync`: tear-free on any display. On ~60 Hz and its multiples as above;
    on others the game is timed by the clock at its own speed.
  - `audio`: always the sound card, at 58.96 Hz.
- If vsync doesn't actually wait for the display (a driver setting can force
  it off), the program notices within a few seconds, says "Vsync isn't
  working here" and times by the sound card. The menu then shows Frame
  pacing as "not working"; choosing it again retries vsync.
- At 120 Hz and up the same happens if frames come slower than 54 a
  second ("Vsync can't keep 60 frames a second here"): the display isn't
  refreshing as fast as it says (a laptop's low power mode can hold a 120 Hz
  screen at 60), or the PC can't draw the frames in time.
- `audio.latency_ms` (default 70) sizes the sound buffer: lower means less
  delay and more risk of crackle.
- The performance overlay (F10, `video.performance_overlay`) shows frames
  shown per second, the sound queued and the time spent emulating a frame.
  LOAD is that time as a share of a frame: under 100% the PC keeps up.

## How it works

`frontend.c` reads the display's refresh rate at startup (and when the
window moves to another display) and chooses vsync or sound-card pacing. At
a multiple of 60 Hz it emulates a game frame, shows it, then shows it again
for the refreshes in between (`video_repeat` in `video.c`): it keeps a copy
of each finished frame on the GPU, so showing it again is one full-screen
draw, not the HD art drawn twice. Rewinding shows each step for as many
refreshes, so it keeps its speed. While vsync is in use it counts frames
shown per second, and falls back to the sound card when frames come much
faster than the display could show them, or, at 120 Hz and up, slower than
54 a second for two seconds running. Gaps (the menu, pausing) aren't
counted.

## Testing

`KI2_DISPLAY_HZ=N` pretends the display refreshes at N Hz. Under Xvfb vsync
never waits, so a ~60 Hz or 120 Hz setting exercises the fallback. On a real
120 Hz display, the log says "120 Hz display, vsync pacing, each frame shown
2 times" and the performance overlay (F10) shows 60 FPS.
