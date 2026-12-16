# Mr. Jack Pocket Tests

Host-side tests for the game logic. The pure game logic lives in
`src/gamebuino/mjp/core.h`/`core.cpp` (no Arduino dependencies) and is
compiled directly by these tests — the same code the sketch runs.

Build/run via `./run.sh` (g++ -std=c++17, -Wall -Wextra; prints
`N checks, M failures` and exits non-zero on failure).

Sections in `test_core.cpp` are one per implemented plan step,
cross-referenced to `doc/rules.md`:

- step 6: legality tests (token faces, consumption ordering, rotation/
  exchange/joker/alibi constraints)
- step 7: applyMove mutations and rejection-keeps-state
- step 8: line-of-sight fixtures (wall blocking, crossing exception)
- step 9: appealForWitnesses flips + token scoring, both branches
- step 10: win detection incl. §8 special cases
- step 12: legality/rules regression — pick order for all four picks on
  both turn parities (via the Alibi effect), even-turn flipped faces,
  Rotation token pair, Joker exact-one-space + pass, MoveX face ids,
  Exchange constraints, Alibi targets (each cross-referenced to §5)
- step 13: LOS/appeal audit — union-of-looks property, rules §6 worked
  example, flipped-tile LOS (geometry only), fully-flipped appeal; found
  and fixed the entry-side LOS bug (near side faces the detective)

Pending (later steps): end-to-end playthrough tests (step 14) and the
AI strength matrix (step 16, mirroring the top_cap project's
`tests/run.sh`).
