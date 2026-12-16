# Mr. Jack Pocket Tests

Host-side tests for the game logic. The pure game logic lives in
`src/gamebuino/mjp/core.h`/`core.cpp` (no Arduino dependencies) and is
compiled directly by these tests — the same code the sketch runs.

STUB: no tests yet. Planned once `core.cpp` has logic:

- legality / rules regression tests against `doc/rules.md`
- line-of-sight and appeal-for-witnesses tests
- AI strength matrix (mirroring the top_cap project's `tests/run.sh`)

Build/run via `./run.sh`.