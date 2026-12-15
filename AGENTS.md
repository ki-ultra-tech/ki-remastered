# House rules

These rules are for everyone who changes this repository, people and coding
agents alike. Read them before you start.

- **CLAUDE.md** is the guide to the code: where things are, how they work,
  and how to build and test. Read it too, whatever tool you use.
- **README.md** is the players' manual.
- **docs/** documents each feature, one page per feature.

Where this file and CLAUDE.md cover the same rule, CLAUDE.md gives the
detail and the reasons. When a rule changes, change both.

## Game files and anything made from them

The games' ROMs, disk images, code and art are copyrighted, and this
repository is public.

- Never commit or ship anything made from the game files: ROM or disk data,
  RAM snapshots, translated code (`build/rec/`, `rec_*.c`, `cache/`), audio
  recordings, announcer voice packs (the 2013 game's audio is Microsoft's),
  screenshots and frame dumps, save states, sprite captures,
  extracted backgrounds or floors, art packs (upscaled, AI-generated or
  redrawn art made from the games' art), or any binary built after
  `make recomp`. Docs are no exception: describe what the game does, or draw
  an original diagram.
- The programs we distribute contain no game code. It is built on the
  player's machine at first launch. Release packages come only from
  `make packages`.
- Art packs are made on the player's machine from their own files, like the
  game code. Upscaling models are never committed or bundled: the player
  supplies them, or a tool downloads them on the player's machine. Check
  each model's licence.
- Never `git add -A` or `git add .`: the working folder holds builds with
  game code and test output. Read `git status` and add files by name.

## Names

- The project is KI Remastered. The programs it builds are UltraCombo and
  UltraCombo 2.
- "Killer Instinct" is a trademark. Use it only to say what the programs
  play, never in a product's name.
- No logos, characters or artwork from the games. The project's own artwork
  is original.
- The project's coding agents and the maintainer's own work commit as
  `thefixinhixon <132857351+thefixinhixon@users.noreply.github.com>` (set
  `user.name` and `user.email` in the clone's git config). Outside
  contributors commit under their own GitHub identity.
- Never commit a personal email address. GitHub's noreply address works.

## Emulation stays exact

Save states, rewind, run-ahead and netplay compare raw bytes, so emulation
must be bit-identical with every compiler (gcc, clang, Zig, MinGW, TinyCC)
and whether the game code is linked in or built at first launch.

- After any change that could touch emulation, run the regression test
  (`tools/regress.sh`, see CLAUDE.md) for both games and compare the hashes
  with the reference for the same game and disk. Translated and interpreted
  runs have different hashes; neither may change.
- A change that is meant to alter emulation says so in its pull request,
  records the new hashes, and makes `state_compat_id()` differ.
- Enhancements (shaders, HD art, overlays) only read emulated state, so the
  hashes are the same with them on or off.
- Code outside the emulation that writes emulated RAM calls `ram_touch()`.
  `memset` a local struct before copying it into a state.
- `rec_abi.h`, `rec_gen.h` and `adsp_core.h` are compiled without the C
  library and must work under TinyCC. Bump `REC_ABI_VERSION` when the
  contract between program and module changes, and `RECOMP_VERSION` when
  the generated C changes.
- Anything specific to one game goes in its profile (`game.h`,
  `game_ki1.c`, `game_ki2.c`), never as a constant in shared code. A feature
  that needs a RAM location the profile doesn't know turns itself off.

## Product

- Every enhancement is an option on top of the authentic default. Keep the
  boot and attract intros: they are part of the game.
- Graphics stay on OpenGL; no Vulkan.
- No "resume where you left off" on launch.
- Settings live in the table in `config.c`, and each one can be given on
  the command line (`--set section.key=value`). When a setting that
  `recomplauncher.json` shows is renamed or its values change, change that
  file too.
- Write files only under `data_dir()`.
- Bundled shaders must be permissively licensed. GPL presets are only
  fetched by `make shaders-extra`.

## Documentation

Every feature is documented in `docs/`, one page per feature, named after
the feature: `docs/<feature-name>.md`, in lower case with hyphens (for
example `docs/netplay.md`, `docs/training-mode.md`).

- A pull request that adds a feature adds its page. One that changes a
  feature updates its page, and one that removes a feature removes it.
- List every page in `docs/README.md`.
- A page says what the feature does, how to use it (menu, settings,
  command-line options, environment variables), how it works and where its
  code is, its limits, and how to test it. Keep it short, and link to
  CLAUDE.md or README.md rather than copying long passages.
- Images a page needs go in `docs/<feature-name>/`. Never captures of the
  games.
- Where the feature also appears in README.md or CLAUDE.md, update them in
  the same pull request.

## Pull requests

- Work on a branch and open a draft pull request for the maintainer's
  review. Agents never merge and never push to `main`.
- One change per pull request. Don't reformat or reorganise code you aren't
  changing.
- Say what changed, why, and how it was tested: both games' regression
  hashes, the tests run (`make test`, `ultracombo --test-shaders`), and
  anything that couldn't be checked. Without the game files, say so; never
  guess a hash.
- `make` must build without new warnings.

## Style

- C11, 4-space indent, short functions with short comments that say why.
  Match the code around you.
- British spelling in prose ("licence", "colour").
- Docs are plain and brief: what a feature does and how to use it, without
  selling it.
