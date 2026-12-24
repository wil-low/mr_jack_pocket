# Mr. Jack Pocket for Gamebuino Classic

A Gamebuino Classic (Arduino/ATmega328) port of **Mr. Jack Pocket**, the 2-player
deduction game by Bruno Catala & Ludovic Maublanc.

Mr. Jack glides through the dark streets of Whitechapel, pursued by Holmes,
Watson and their dog Toby. Over at most 8 turns the Investigator tries to
unmask Mr. Jack among the nine suspects while Mr. Jack collects hourglasses
to stay unseen.

|  |  |  |
|-|-|-|
| ![screenshot](screenshots/MJP.2026-12-20-20-46-06.png) | ![screenshot](screenshots/MJP.2026-12-20-20-46-20.png) | ![screenshot](screenshots/MJP.2026-12-20-20-47-02.png) |
| ![screenshot](screenshots/MJP.2026-12-24-23-07-57.png) | ![screenshot](screenshots/MJP.2026-12-20-20-48-16.png) | ![screenshot](screenshots/MJP.2026-12-20-20-48-24.png) |

- Original game: <https://boardgamegeek.com/boardgame/72287/mr-jack-pocket>
- Rules: [doc/rules.md](doc/rules.md)
- Architecture: [doc/architecture.md](doc/architecture.md)

## Status

Playable. All 23 steps of [doc/plan.md](doc/plan.md) are implemented:

- Full rules engine: 8-turn manhunt, the four double-sided action tokens
  (Move Holmes / Move Watson / Move Toby, Joker, Rotation, Exchange, Alibi),
  line of sight through the street network, appeal for witnesses, and all
  win conditions including the rules §8 special cases.
- Human vs AI or an AI-vs-AI demo mode from the setup menu; the human picks
  a side and the AI takes the other.
- 11 in-game help pages (goal, turns, each action, appeal, win conditions).
- Hidden information is masked in the UI: the core state is omniscient, the
  UI never renders Mr. Jack's identity or his hourglass total to the
  Investigator.
- Games are reproducible from a seed (xorshift32 RNG, seeded AI tie-breaks).

## AI

Alpha-beta minimax where one ply is one action pick (the appeal after the
fourth token is a ply with a Mr. Jack claim node). Both seats ship at level 4
(depth 4). The Investigator's tree never peeks at `jackIdentity`: its leaves
evaluate the expected case over every still face-up suspect, so it plays
without knowing where Mr. Jack is. See [doc/strategy.md](doc/strategy.md).

## Build & Run

Requires [arduino-cli](https://arduino-cli.dev) with the `arduino:avr`
platform and the Gamebuino library.

```sh
cd src/gamebuino
make all      # compile → bin/MJP.HEX
make sim      # build + launch the Simbuino4Web simulator (not included)
```

Copy `bin/MJP.HEX` to the Gamebuino Classic SD card. Current footprint:
22068 bytes flash (68%) and 876 bytes RAM (42%) of the ATmega328.

Debug build switches (shipped build unchanged): `make all FAST=1 SP=1
SERIAL=1 LEVEL=n SEED=1 ARITH=1 AIBATTLE=1` — short AI pauses, the AI stack
headroom probe, serial playback logs, an AI level override, a fixed dev seed,
the arithmetic move decoder, and a headless AI-vs-AI boot; see the Makefile
header.

## Tests

Host-side tests compile the same `core.cpp` the sketch uses — no Arduino
dependencies. See [tests/README.md](tests/README.md).

```sh
cd tests && ./run.sh    # unit checks + AI strength matrix
```

Currently 3247 checks, 0 failures: per-action legality and rules
regressions, line-of-sight fixtures, appeal scoring, win detection, seeded
end-to-end playthroughs, the AI snapshot-replay guarantee, the Investigator
no-peek guarantee, and a fixed-seed AI-vs-random / ladder strength matrix.

## Repository layout

```
doc/          rules, implementation plan, architecture, AI strategy
assets/       art assets (PNGs → PROGMEM bitmaps via tools/png2progmem.py)
src/gamebuino/mjp/
  core.h/.cpp   pure game logic: rules, move engine, LOS/appeal, AI
  mjp.ino       Gamebuino UI: phase state machine, input, rendering
  progmem.h     PROGMEM tables: sprites, menus, help pages
tests/        host-side tests (run.sh)
tools/        png2progmem.py, mjp_serial_analyze.py
```

## Credits

- Original game design: Bruno Catala & Ludovic Maublanc
- Gamebuino port and implementation: see the git history