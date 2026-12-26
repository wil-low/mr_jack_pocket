# Implementation Plan — Mr. Jack Pocket

Step-by-step plan from the current stub state to a playable game. Ground
truth: `doc/rules.md`; agreed structures: `core.h`.
Build and verify after every source change (`cd src/gamebuino && make all`).
Keep `GameState` POD-friendly (plain struct assignment snapshots) and watch
the AVR budget (currently 677 of 2048 bytes RAM used).

1. Pin down the ground-truth tables the rules don't fully specify, and write
   them into `progmem.h` as PROGMEM constants with source comments. This
   covers: the 9 tile street masks (4-bit open-side masks in unrotated
   orientation, walls as closed sides, including the Barricade rule), the
   suspect↔tile-kind mapping and each alibi card's hourglass value (0, 1 or
   2), the fixed action-token face pairing (4 tokens × 2 sides drawn from
   {MoveHolmes, MoveWatson, MoveToby, Joker, Rotation, Rotation, Exchange,
   Alibi}), and the 12-position detective ring layout around the 3×3 grid.
   Derive these from the physical board and/or the original Mr. Jack
   components; where a fact cannot be confirmed, pick a documented default
   and mark it `TODO(confirm)` so it can be changed in one place. In
   particular, confirm whether a taken turn token is worth 1 hourglass or
   its face value 1–8 — rules.md §6/§7 imply tokens count toward the six,
   but the per-token worth is not stated.

2. Implement the RNG in `core.cpp`: xorshift32 seeded from the `seed`
   argument, with `uint32_t nextRandom(GameState *state)` advancing
   `state->rng`. All shuffles and any future AI tie-breaks go through it so
   games are reproducible (design decision).

3. Add the small per-turn bookkeeping `GameState` needs (extend the struct
   in `core.h`, keeping it packed): a bitmask of which of the 4 token slots
   have been consumed this turn (rules §5.1/§5.2: one pick, then two, then
   the last), and a 4-bit `rotatedSlot` (with `NO_ROTATED_SLOT` sentinel)
   recording the first rotated slot this turn; two Rotation actions may not
   hit the same tile (rules §5.3), and Exchange updates the recorded slot.
   Both reset at the start of each turn; nothing else in `GameState` changes
   shape.

4. Implement `initGame(GameState *state, uint32_t seed)`: place the 9 tile
   kinds and random rotations on the 9 board slots (all suspect side up),
   apply the rules §2 setup rotations so a wall faces each detective's
   starting area, set `detectives[]` to the Holmes/Watson/Toby ring
   positions, Fisher–Yates shuffle `deck[]` with `nextRandom`, draw Mr.
   Jack's alibi card into `jackIdentity`, set `hourglasses = 0` (his initial
   card's hourglasses do not count, rules §3), `turn = 1`, `deckPos` past
   the drawn card, and fill `tokens[]` from the pairing table from step 1.
   The human's chosen side is a UI concern; the core state is side-agnostic.

5. Implement the street geometry helpers as pure functions over `GameState`
   plus the mask table: rotate a 4-bit mask by a tile's rotation, test
   whether an edge between two adjacent slots is open (both sides' masks
   must show an opening), enumerate the neighbours of a slot, and find walls.
   These underpin line-of-sight and are cheap to unit-test on the host.

6. Implement `isLegalMove(const GameState &state, const Move &move)`: the
   action must be one of the token faces shown this turn (parity-derived:
   odd turns show `front`, even turns `back`) and that token slot must be
   unconsumed; detective moves take 1 or 2 clockwise steps within the ring;
   Joker's Mr. Jack variant allows a pass (`targetB = 0`); Rotation targets
   an on-board slot not already rotated this turn and takes 1–3 clockwise
   turns; Exchange takes two distinct slots; Alibi takes no targets. Also
   encode who may act when (rules §5.1/§5.2 ordering) by checking the
   consumed-token counts against the turn's pick structure.

7. Implement `applyMove(GameState *state, const Move &move)`: validate via
   `isLegalMove`, mutate the board/detectives/token-consumption state, and
   mark the token slot consumed. When all 4 actions are consumed the turn is
   complete and the game waits for the appeal (step 9); `applyMove` must not
   silently advance `turn` past that point.

8. Implement line-of-sight on demand (no caching, design decision):
   `uint16_t visibleSuspects(const GameState &state)` derives each
   detective's inward look direction from its ring position (no facing data
   is stored), then traces down the street while both tiles' open-side masks
   agree, up to three areas per detective, returning a 9-bit suspect mask.
   `isJackVisible` maps `jackIdentity` to its board slot and tests that bit.

9. Implement `appealForWitnesses(GameState *state, bool jackVisible)`: flip
   the not-in-LOS suspect tiles to empty when Jack says visible, or the
   in-LOS tiles when he says not visible (flip = identity, so walls keep
   their orientation automatically); award the current turn token to Mr.
   Jack when he is not visible, adding its hourglass worth per the step-1
   confirmation; then reset the per-turn bookkeeping and advance `turn`,
   ending the game at `turn > MAX_TURNS` if nobody has won yet.

10. Implement win detection per rules §7/§8: `gameFinished` / `winner`
    handle the single-remaining-suspect win, the six-hourglass win, and the
    special cases — both goals met before turn 8 means the game continues
    and the Investigator only wins by seeing Mr. Jack at the end of a
    subsequent turn (derive this from the state: once one suspect remains,
    a later appeal with Jack visible wins for the Investigator); at the end
    of turn 8 with both goals met the visibility decides; unseen until the
    end means Mr. Jack wins. No extra state field should be needed; if a
    test shows otherwise, add one packed bit and document it.

11. Stand up the host-side test harness: make `tests/run.sh` compile
    `core.cpp` with the host compiler (g++/clang, `-std=c++17`, no Arduino
    headers) against a small assert-based runner and report pass/fail,
    mirroring the top_cap project's pattern referenced in `tests/README.md`.
    Every later step adds its tests here before moving on.

12. Write legality and rules regression tests: one test per action kind
    covering legal and illegal moves, token-consumption ordering for odd and
    even turns, the two-Rotation-same-tile prohibition, Joker pass rules,
    and Exchange constraints — each cross-referenced to `doc/rules.md`.

13. Write line-of-sight and appeal tests: fixture boards with known street
    layouts asserting the visible-suspect mask per detective and per ring
    position, wall blocking, the rules §6 worked example, and that
    `appealForWitnesses` flips exactly the right tiles and scores the turn
    token correctly in both visibility branches.

14. Write end-to-end game tests: scripted and randomized (seeded) full
    playthroughs asserting that games terminate within 8 turns, that the
    §8 special situations behave as specified, and that a struct-copy
    snapshot of `GameState` reproduces the same game from any mid-game
    point (AI-snapshot guarantee).

15. Implement the AI skeleton in `core.cpp`: whole-turn move generation
    (enumerate the pick-1/pick-2/pick-1 action sequences consistent with
    rules §5.1/§5.2), minimax with alpha-beta over `AIConfig.depth` plies
    with `AIConfig.level` mapping to depth and heuristics, evaluation from
    the public state (suspects remaining, hourglass distance, detective
    positions), `nextRandom` tie-breaks for reproducibility, and
    `aiChooseMove` returning the chosen `Move`s. Hidden information: the
    AI for the Investigator side must evaluate without peeking at
    `jackIdentity` (expected-case or sampling over remaining suspects); the
    Mr. Jack AI may use it.

16. Add the AI strength matrix to `tests/run.sh` (mirroring top_cap): fixed
    seeds, AI at each level against a random-play baseline and against
    itself, asserting win-rate thresholds and absence of crashes/timeouts.

17. Render the board in `mjp.ino`: convert the `assets/` PNGs via the
    existing `tools/png2progmem.py` pipeline (the Makefile wildcard picks
    them up automatically), draw the 3×3 district from `GameState` (suspect
    vs empty faces, tile rotations), the detectives on the ring with display
    offsets when several share a position (design decision), and the 4
    action tokens showing the parity-correct side.

18. Eyeball checkpoint in the simulator: run `make sim` and visually verify
    the rendered board — tile faces and rotations, detective ring positions
    and shared-position offsets, and the parity-correct action-token sides
    against `GameState`. Fix rendering mismatches before building input on
    top; from here on, every UI milestone gets the same `make sim` eyeball
    pass.

19. Implement the manhunt input flow in the UI: drive the rules §5 pick
    sequence for the current turn (Investigator first on odd turns, Mr. Jack
    first on even), mapping button input to `Move`s validated by
    `isLegalMove`, and applying them via `applyMove`. When the human plays
    Mr. Jack, hide the AI-vs-human distinction from the flow; the core does
    not care who controls which side.

20. Implement the appeal UI: when the turn's fourth action lands, compute
    `isJackVisible`; if the human is Mr. Jack, present the visible / not
    visible choice; if the human is the Investigator (AI is Jack), answer
    truthfully from the core's knowledge. Show the resulting tile flips and
    the turn-token/hourglass update, then eyeball the flip and token change
    in `make sim`.

21. Mask hidden information in the UI (omniscient core, UI filters, design
    decision): when the human is the Investigator never render
    `jackIdentity` or Mr. Jack's hourglass total breakdown beyond what the
    rules make public; when the human is Mr. Jack, never reveal which tiles
    the AI Investigator could infer. Keep all masking in `mjp.ino` — `core.h`
    stays omniscient. Verify the masks with an eyeball playthrough as both
    sides in `make sim`.

22. Finish the UI phases: title screen, setup menu (choose side), game-over
    screen with the winning condition, and help pages in `progmem.h`
    (rules summary, action descriptions, appeal explanation), wired into
    the existing `Phase` state machine in `mjp.ino`.

23. Final memory and robustness pass: re-measure flash/RAM (`make all`),
    check the AI search stack frame (the deep recursion in step 15 is the
    main risk on the ATmega328 — follow the arduino-optimizations skill if
    tight), confirm every `GameState` snapshot path still compiles to plain
    struct assignment, and eyeball full games on both sides in `make sim` until a complete game
    plays through cleanly.
