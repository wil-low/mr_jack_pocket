# AGENTS.md

Mr. Jack Pocket on Gamebuino: an Arduino/C++ sketch implementing the 2-player
deduction board game. This file routes agents to the right documentation.

## Routing

| Topic | Read |
|-------|------|
| Game rules, setup, turn structure, win conditions | `doc/rules.md` |
| Implementation order, what to build next | `doc/plan.md` |
| Code layout, core/UI split, domain model, AI design, library quirks | `doc/architecture.md` |
| AI search, evaluation, hidden-info handling, known weaknesses | `doc/strategy.md` |
| AI search depth: ply structure, appeal handling, per-ply node counts, V3 pair-window proposal (not implemented) | `doc/ai-search-depth.md` |
| AI strength measurements — append-only log, commit hash per run | `doc/ai-matrix-results.md` |
| AI search performance: host profile, hot spots, optimization steps | `doc/ai-performance-plan.md` |
| AI-turn stalls — device-side cause RESOLVED (GBUC core millis bug, fixed + device-verified); sim cadence/UX findings + history | `doc/ai-turn-stalls-handoff.md` |
| NN policy head (track 2): sizing, distillation plan, step-by-step build order (variant A first) | `doc/ml-plan.md` |
| Build, run, simulate | below, § Build & Verify |

## Repository Map

```
doc/
  rules.md                    the game rules (ground truth for logic)
  plan.md                     step-by-step implementation plan (1..23)
  architecture.md             layer split, domain model, AI, UI flow,
                              library quirks, build/test layout
  strategy.md                 AI search, evaluation, no-peek rule,
                              known weaknesses and tuning notes
  ai-search-depth.md          AI search depth analysis: ply structure,
                              appeal handling, per-ply node counts
  ml-plan.md                  NN policy head (track 2): variant A sizing,
                              search-distillation plan, steps 1..12
  ai-matrix-results.md        append-only AI strength measurement log
                              (commit hash recorded for every run)
assets/                       art assets for the port (PNGs -> progmem
                              bitmaps via tools/png2progmem.py)
tools/png2progmem.py          PNG -> bitmap.h/bitmap_data.cpp converter
src/gamebuino/
  mjp/mjp.ino                 Gamebuino UI: phase state machine, input,
                              rendering
  mjp/core.h, core.cpp        pure game logic: rules, move engine
  mjp/ai.h, ai.cpp            AI move choice: search, evaluation, hooks
  mjp/progmem.h               PROGMEM constants: sprites, menus, help pages
  Makefile                    arduino-cli build (fqbn arduino:avr:uno)
  build/, bin/                generated artifacts, do not edit
tests/                        host-side tests for core logic (run.sh)
tools/mjp_serial_analyze.py  parses sim serial logs: search ms, frames drawn,
                              stack headroom, planned-vs-fired AI steps
.vscode/                      editor config (see Formatting below)
.clang-format                 formatter configuration (not run automatically)
```

The pure game logic lives in `core.h`/`core.cpp` and the AI search in
`ai.h`/`ai.cpp` (no Arduino dependencies), compiled into both the sketch
and the host-side tests; `mjp.ino` holds only the Gamebuino UI layer.

## Formatting

Do **not** run `clang-format` — match the existing style by hand (LLVM-based,
4-space indent, 80-column limit; `.clang-format` is kept for editor
on-save only).

## Build & Verify

Compile after any source change; the sketch must build clean.

```sh
cd src/gamebuino && make all      # compile only → bin/MJP.HEX (no emulator)
make sim                          # build + launch Simbuino4Web simulator
cd tests && ./run.sh              # host-side tests (harness lands with
                                  # plan step 11; green after logic changes)
```

Debug switches (shipped build unchanged): `make all FAST=1 SP=1 SERIAL=1
[LEVEL=n]` — short AI pauses for sim runs, the AI stack-headroom probe, the
playback serial logs, an AI level override; see
`doc/ai-turn-stalls-handoff.md` §5. Changing the switches drops arduino-cli's
cached objects (`build/flags.stamp`) — a reused `build/` silently keeps the
PREVIOUS flags.

The NN policy head (track 2) is NOT compiled into the sketch by default:
`nn.cpp`/`nnfeat.cpp` and the `ai.cpp` wiring sit behind `-DMJP_NN`. Build
it in with `make all NN=1` (pair with `LEVEL=7` to play it); the default
build drops ~7.5 KB flash / 234 B RAM. Host tests always define `MJP_NN`
(tests/run.sh).

## Git

Never use `git add -A` — stage only the specific files you changed.

## Notes

- The design is agreed: `core.h` defines the domain structures (`Tile`,
  `ActionToken`, `Move`, `GameState`, `AIConfig`) and `doc/plan.md` is the
  step-by-step implementation plan. Implement one plan step at a time;
  check `doc/rules.md` before implementing anything rules-related. Facts the
  rules don't pin down are flagged `TODO(confirm)` in plan step 1 — resolve
  them from the physical game and document the resolution.
- Keep game state POD-friendly so AI search levels can snapshot with a plain
  struct assignment; `GameState` is omniscient, the UI layer masks hidden
  information (Mr. Jack's identity and hourglass total).
- AI matrix measurements are append-only in `doc/ai-matrix-results.md`:
  every run records the commit hash of the code under test (A/B runs list
  both trees), the game count and seed range, and the full result table.