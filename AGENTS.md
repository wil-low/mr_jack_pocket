# AGENTS.md

Mr. Jack Pocket on Gamebuino: an Arduino/C++ sketch implementing the 2-player
deduction board game. This file routes agents to the right documentation.

## Routing

| Topic | Read |
|-------|------|
| Game rules, setup, turn structure, win conditions | `doc/rules.md` |
| Build, run, simulate | below, § Build & Verify |

(No `doc/architecture.md`, `doc/strategy.md` etc. yet — add them as the
design solidifies.)

## Repository Map

```
doc/                          documentation
assets/                       art assets for the port (PNGs -> progmem
                              bitmaps via tools/png2progmem.py)
tools/png2progmem.py          PNG -> bitmap.h/bitmap_data.cpp converter
src/gamebuino/
  mjp/mjp.ino                 Gamebuino UI: phase state machine, input,
                              rendering
  mjp/core.h, core.cpp        pure game logic: rules, move engine, AI
  mjp/progmem.h               PROGMEM constants: sprites, menus, help pages
  Makefile                    arduino-cli build (fqbn arduino:avr:uno)
  build/, bin/                generated artifacts, do not edit
.vscode/                      editor config (see Formatting below)
.clang-format                 formatter configuration (not run automatically)
```

The pure game logic lives in `core.h`/`core.cpp` (no Arduino dependencies),
compiled into both the sketch and the host-side tests; `mjp.ino` holds only
the Gamebuino UI layer.

## Formatting

Do **not** run `clang-format` — match the existing style by hand (LLVM-based,
4-space indent, 80-column limit; `.clang-format` is kept for editor
on-save only).

## Build & Verify

Compile after any source change; the sketch must build clean.

```sh
cd src/gamebuino && make all      # compile only → bin/MJP.HEX (no emulator)
make sim                          # build + launch Simbuino4Web simulator
```

## Git

Never use `git add -A` — stage only the specific files you changed.

## Notes

- The project is in an early stage: `core.h`/`core.cpp`/`progmem.h`/`mjp.ino`
  are stubs (structure only, no game logic). Keep new code stub-level until
  the design is agreed — check `doc/rules.md` before implementing anything
  rules-related.
- Keep game state POD-friendly so AI search levels can snapshot with a plain
  struct assignment.