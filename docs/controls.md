# Controls

Keyboard and gamepads for both players, every binding changeable, and
hotkeys for the program's own functions.

## Using it

- README.md ("Controls") lists the default keys, pad buttons and hotkeys.
  Menu → Controls rebinds all of them: select one and press the new key or
  button; Backspace unbinds.
- **P1 controller / P2 controller** choose each player's pad: press a button
  on it, or step through with left/right. If the other player had it, the
  two swap. The choice is remembered by the pad's name (`gamepad.p1_pad`,
  `gamepad.p2_pad`), so it holds when pads connect in another order. Empty:
  the first and next pads connected.
- **Left+right = neutral** (`keyboard.socd_cleaning`, on): left and right
  together count as neither, up and down together as up, as on fight sticks.
- **Rumble** (`gamepad.rumble`, on): a player's pad vibrates when their
  character is hit.
- `gamepad.deadzone` sets the left stick's deadzone (0-32767, default
  16000).
- Button labels follow the last controller used (Xbox, PlayStation or
  Switch, as SDL detects it). `gamepad.p1_labels` / `p2_labels` override
  the family (`auto`, `xbox`, `playstation`, `switch`, `positions`). Labels
  only: bindings don't change.
- Pad hotkeys: `gamepad.menu` (Guide; tapping Back+Start also opens the
  menu), `rewind`, `fast_forward`, `quit` and `screenshot`. Holding
  Back+Start for two seconds quits.
- A pad SDL has no layout for is listed in the log and isn't used until its
  line from SDL_GameControllerDB is put in `gamecontrollerdb.txt` beside the
  program.

## How it works

- Bindings are settings in `config.c` (`[keyboard]`, `[hotkeys]` and
  `[gamepad]` in the game's `.ini`). Input, pad assignment and the menu are
  in `frontend.c`. Input is sampled once per emulated frame.
- Rumble watches each human player's health (`game_health()` in
  `training.c`, from the profile's RAM locations), so it does nothing in a
  game whose locations aren't known.
- `controller_labels.c` picks the label family. Labels never affect SDL
  bindings or the emulated inputs.

## Testing

- `make test-controller-labels` checks the label tables, with no SDL
  devices.
- `KI2_VIRTUAL_PADS="Name,Name,?Name"` attaches SDL virtual gamepads at
  startup, in that order (`?`: a plain joystick with no gamepad layout), to
  test assignment without devices.
- Under Xvfb, hold keys for a few frames with `xdotool keydown` / `keyup`:
  quick taps can fall between frames.
