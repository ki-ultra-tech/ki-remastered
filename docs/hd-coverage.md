# HD coverage

A debugging aid for the HD renderer ([hd-art.md](hd-art.md)): it finds the
pixels that still show as the game drew them, at its own resolution, with
HD art on, and says why each one does. It shows what still needs art (an
upscaling run) and what needs code (a routine the renderer doesn't watch
yet). It is for people working on the remaster, in headless runs only.

## Using it

In a headless run with a pack, `KI2_HD_NATIVE` names the frames to check:

    KI2_HD=hd/ki1 KI2_HD_NATIVE=2400-9000/60 \
        ./ultracombo --game ki1 --headless 9000 --script "..."

- `KI2_HD_NATIVE=F1,F2,...` checks those frames; `A-B/N` checks every Nth
  frame from A to B. `KI2_HD_SHOT` takes the same lists.
- Each frame checked writes `native_<F>.png` (640x480: the picture dimmed,
  with the pixels that still show coloured by why) and prints a line:
  `native 03840: 4682 pixels, unwatched 294, shadow 896, layer changed 2789, ...`
- Black pixels aren't counted: there is nothing to redraw.

| Colour | Why | What it needs |
|---|---|---|
| Red | Unwatched: nothing the renderer watches drew it (health bars, fades, KI1's 3D logo) | Code: find the routine (`KI2_CALLS`, `KI2_HOOK_LOG`) and watch it |
| Blue | A sprite or letter that isn't in the pack's index | Extract the sprites again, then upscale |
| Cyan | A sprite or letter whose art isn't in the pack | `tools/upscale.py` |
| Green | A sprite drawn in a way that isn't redrawn in HD | Code |
| Lavender | A shadow that isn't over a backdrop | Code |
| Orange | Something unwatched drew over a sprite | Code |
| Yellow | A backdrop or picture whose art isn't in the pack | `tools/upscale.py --backgrounds-only` if it is in `PACK/todo`; else code to save it there |
| Magenta | A backdrop's or picture's pixel changed after it was drawn (fades, recolouring) | Code |
| White | The edge of HD art | Usually nothing |

A scripted fight with shots every second or two, sorted by the counts,
gives a list of what is left, worst first.

## How it works

`hd_gl_native` (`src/hd_gl.c`) draws the HD frame twice more, offscreen,
with the game's picture swapped for two flat colours far apart. Where the
two come out different, the picture shows through. While it prepares the
frame, `hd_prepare` notes why each pixel would show (`hd_explain`,
`src/hd.c`): the last watched draw there, whether its art is in the pack,
whether something else drew over it, and whether a backdrop's pixel changed
after it was drawn. `hd_gl_prepare` marks layers whose art isn't in the
pack. The frame lists are read in `src/main.c` (`frame_listed`).

## Limits

- Headless runs only, one frame at a time, and slow (three HD frames each).
- It checks the HD renderer only: glow, soft shadows and stage life don't
  count.
- A pixel has one reason, from the last watched thing drawn there, though
  it may have several.

## Testing

- It only reads: `tools/regress.sh` gives the same hash with it on.
- Delete one backdrop's `bg_<hash>.png` from a copy of a pack and check a
  frame of that stage: its pixels turn yellow.
- `native_*.png` are the games' art: never commit them.
