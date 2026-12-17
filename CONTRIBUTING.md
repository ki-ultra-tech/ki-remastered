# Contributing to KI Remastered

Thank you for helping. KI Remastered is building a full 4K remaster of the
Killer Instinct arcade games that stays true to the original, and it is
built in the open. Bug reports, testing, art-pipeline tuning, docs and code
are all welcome.

## The ground rules

[AGENTS.md](AGENTS.md) has the full house rules, for people and coding
agents alike. The ones that matter most:

1. **No game files, and nothing made from them.** ROMs, disk images, RAM
   dumps, translated code, sprite captures, art packs, upscaled or redrawn
   art, audio recordings and save states never go into the repository, a
   pull request or a release. Everyone supplies their own copies of the
   games.
2. **Emulation stays exact.** Netplay, save states and rewind compare raw
   bytes, so a change must not alter emulation unless that is its purpose
   and it says so. The regression test proves it (see below).
3. **Enhancements are options.** The authentic arcade experience stays the
   default, boot and attract intros included. The remaster only reads what
   the game draws. Graphics stay on OpenGL.
4. **Original artwork only.** No logos, characters or art from the games.
   "Killer Instinct" is a trademark: use it only to say what the programs
   play.
5. **Every feature has a page** in `docs/<feature-name>.md`. A pull request
   that adds or changes a feature adds or updates its page.

## Ways to help

- **Report what differs from the arcade.** Compare with the arcade or MAME:
  timing, sound, input, animation. Say which game and version, what you did
  and what you expected.
- **Test on your hardware.** Windows, Linux, Steam Deck and Mac, gamepads,
  high-refresh and variable-refresh displays.
- **Tune the HD art.** Try upscaling models and settings on your own files,
  and share the models, settings and what you found. Never share the packs
  or the images they make.
- **Write code.** Open areas, with background in [REMASTER.md](REMASTER.md):
  - a packaged macOS app (`.app`, signing, bundled SDL2 and compilers)
  - the CRT beam simulator, variable-refresh pacing, a windowed-sinc
    resampler
  - online play: NAT traversal, replays, spectating
  - widescreen, stage by stage, once HD art has landed
  - more upscaling shaders with permissive licences (ArtCNN, for example)
- **Improve the docs:** the README, `docs/`, or comments in the code.

## Setting up

You need git, a C compiler (gcc or clang), SDL2 and python3:

- **Linux:** your distribution's `gcc` (or `clang`), `libsdl2-dev` (or its
  equivalent) and `python3`.
- **macOS:** Xcode's command-line tools (`xcode-select --install`) and SDL2
  from Homebrew (`brew install sdl2`).
- **Windows:** cross-compiled from Linux with MinGW-w64 (`make windows`);
  README.md, "Windows", has the details.

Fork the repository, then:

    git clone https://github.com/<you>/ki-remastered
    cd ki-remastered
    make
    ./ultracombo

Put your own game files in `run/` (README.md, "Setup", lists them). Many
changes can be made and tested without them, but checking emulation needs
them.

[CLAUDE.md](CLAUDE.md) is the guide to the code: where everything is, how
the translator, the emulation and the renderer fit together, and every
debug switch. Read it before changing anything below the frontend.

## Testing

- `make test` runs the tests that need no game files.
- `./ultracombo --test-shaders` checks that every shader preset compiles.
- **The regression test** runs a fixed 4400-frame boot, coin-up and
  two-player fight headless and prints a state hash:

      tools/regress.sh -g ki1 ./ultracombo DISK_HEAD
      tools/regress.sh -g ki2 ./ultracombo DISK_HEAD

  Run it for both games before and after your change, translated and with
  `KI2_NOREC=1` (interpreted); none of the four hashes may change. CLAUDE.md,
  "Workflows", explains `DISK_HEAD` and the other options. If you don't have
  the game files, say so in your pull request rather than guessing.

## Pull requests

- Branch from `main`, keep each pull request to one change, and open it as
  a draft early if you'd like feedback.
- Say what changed, why, and how you tested it: the regression hashes, the
  tests you ran, and anything you couldn't check.
- `make` must build without new warnings. Match the style of the code
  around you: C11, 4-space indent, short functions, short comments that say
  why, British spelling in prose.
- Read `git status` and add files by name. The working folder holds builds
  that contain game code, so never `git add -A` or `git add .`.
- Commit under your own GitHub identity. Never commit an email address you
  don't want published; GitHub's noreply address works.
- The maintainer reviews and merges. Coding agents open drafts and never
  merge.

By contributing, you agree that your contribution is licensed under the
project's MIT licence ([LICENSE](LICENSE)).

## Reporting a problem

Include the program's version (`ultracombo --version`, or the menu's
title), the game and its version, your system and graphics card, what you
did and what happened, and the game's log (`ki1.log` or `ki2.log`). Never
attach game files, art packs or save states.

## Being part of the project

Be kind and patient, assume good intent, and keep feedback about the work.
Everyone here is volunteering their time.
