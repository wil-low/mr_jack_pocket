# AI Performance Plan

Profile-driven optimization of the AI search. Ground truth for the hot
spots: the host gprof run of `tests/ai_profile.cpp` (AI-vs-AI mirror
games, built `-O2 -pg`). Execute **one step at a time**; after every
source change build clean (`cd src/gamebuino && make all`) and keep
`tests/run.sh` green. Do not change evaluation semantics or tie-break
order without re-running the strength matrix — search results must stay
reproducible from the seed.

## Baseline (host gprof, `tests/ai_profile.cpp`)

Level-2 mirror, 20,000 games, 48.4s wall / 32.0s sampled:

| Function | % self | calls | note |
|---|---|---|---|
| `aiEvaluateCore` | 67.7% | 363M | the eval chain itself |
| `visibleSuspects` | 12.5% | 364M | called once per `aiEvaluateCore` via `aiExposureTerm` |
| `edgeOpen` | 10.0% | 860M | historical profile; current hot path uses inline `edgeOpenDir` |
| `aiEvaluateExpected` | 1.8% self | 60M | 79% of total time flows through it (calls core per face-up suspect) |
| `isLegalMove` | 1.3% | 241M | re-check inside `forEachLegalAction`'s `TRY_MOVE` |
| `applyMove` | 1.1% | 119M | one POD snapshot per branch |
| search machinery (`aiSearch`, `aiSearchBranch`, `forEachLegalAction`) | ~3% | — | the tree walk itself is cheap |

Key structural facts:

- The Investigator's expected-case eval (`aiEvaluateExpected`) loops over
  every face-up suspect, copies `GameState`, sets `jackIdentity`, and calls
  the **full** `aiEvaluateCore`. Only `aiDistTerm` reads `jackIdentity`;
  shield, exposure and grouping terms are identity-independent yet
  recomputed per suspect.
- `visibleSuspects` depends only on board tiles + detective rings — it is
  identical across all probes of one expected-case eval, and across the
  two appeal-claim children of one appeal node. Completed-turn AI leaves
  now pass that pre-appeal mask through `isJackVisibleWithLos` and
  `appealForWitnessesWithLos`; post-appeal evaluation must recompute it.
- The public `edgeOpen` wrapper has been removed. The LOS hot path uses
  inline `edgeOpenDir` directly; `detectiveLos` already knows the walk
  direction, so no direction-probing wrapper is needed.
- `aiDistTerm` scans all 12 ring positions per detective via `ringLook`.

## Constraints

- Host measurements are x86 `-O2`; the target is AVR `-Os -flto`. Term
  ordering/counts must not change semantics, only work done.
- `GameState` stays POD (plain struct-assignment snapshots); no caches or
  pointers inside it. New memoization lives in locals or explicit
  parameters.
- No new stack frames in the recursion path: keep the `noinline`
  attributes on `aiEvaluateCore`/`aiEvaluate`/`aiEvaluateExpected`/
  `aiLeafScore` (handoff W1 stack budget, `doc/architecture.md`).
- No floats; integer-only eval. Tie-breaks stay seed-reproducible.
- No-peek rule unchanged (plan step 15): the Investigator's tree never
  reads `jackIdentity` outside the expected-case loop.
- `tests/run.sh` thresholds and `doc/strategy.md` notes stay valid; if a
  step changes eval values (it must not), the matrix thresholds are
  re-checked, not loosened.

## Steps

1. **Baseline capture.** Re-run the profile at levels 2 and 4
   (`tests/ai_profile.cpp`, e.g. 20,000 games level 2 / 1,500 games
   level 4), record the flat-profile table and wall time in
   `progress.txt` as the reference for every later step. No source
   changes. Verify: numbers match the table above within noise.

2. **Hoist identity-independent terms out of the expected-case loop.**
   In `aiEvaluateExpected` (core.cpp), compute `aiShieldTerm`,
   `aiExposureTerm` and `aiGroupTerm` once on the real state, then loop
   over face-up suspects computing only `aiDistTerm` (with the probe's
   `jackIdentity`). Sum accordingly; keep the `n == 0` loss case and the
   `hourglassTerm(state, hourglassesSeen)` tail unchanged. Expected win:
   removes ~(n−1)/n of shield+exposure+grouping work per leaf — the bulk
   of the 67.7% `aiEvaluateCore` self time. Verify:
   - `cd tests && ./run.sh` green (the `mjpTestEvalTerms` hook must keep
     matching the per-term values; adjust the hook, not the tests, if
     signatures move).
   - `ai_matrix` level-2 mirror (32 games, seedBase 1000) reproduces the
     pre-step win counts — integer arithmetic, same term order, so games
     must be bit-identical.
   - Re-run `ai_profile` level 2: `aiEvaluateCore` self % must drop
     sharply (target: under ~35%).

3. **Pass the LOS mask instead of recomputing it.** After step 2,
   `visibleSuspects` runs once per `aiEvaluateCore` call. Change
   `aiExposureTerm` to take a precomputed `uint16_t los` (and optionally
   the face-up mask), computed once by its caller: `aiEvaluateExpected`
   (once per leaf), `aiEvaluate` (once per leaf), `mjpTestEvalTerms`.
   Also fold the `countUpSuspects` result so shield and exposure share it
   per leaf. Verify: `run.sh` green; matrix mirror bit-identical; gprof
   shows `visibleSuspects` calls ≈ leaf count, not ≈ core count × probes.

4. **Make `edgeOpenDir`/`detectiveLos` cheap.** The LOS walk already knows
   `dir`; avoid any direction-probing wrapper and consider a precomputed
   neighbour/direction table in `progmem.h` if measurements justify it.
   Keep `edgeOpenDir` semantics unchanged. Verify existing LOS unit tests
   pass unmodified; gprof `detectiveLos`/`visibleSuspects` self time drops;
   matrix bit-identical.

5. **Cut the `aiDistTerm` ring scan.** Replace the per-detective scan of
   all 12 ring positions with a direct slot→ring-position mapping: a
   `progmem.h` table of the 12 ring positions' (slot, dir) pairs built
   once from the same geometry as `ringLook` (add a host test asserting
   the table matches `ringLook` for all 12 positions), then
   `ringSteps(detective, pos)` for the matching positions only. Verify:
   new table-vs-`ringLook` test passes; gprof `aiDistTerm` share drops;
   matrix bit-identical.

6. **Root move ordering (reduce node count, not per-node cost).** Order
   the root `Move[]` list in `aiChooseMove` by a one-ply static child
   score (cheap: `aiLeafScore` of each child, or the identity-independent
   terms only) before the alpha-beta pass, keeping `nextRandom` tie-breaks
   on equal scores. This strengthens cutoffs and shrinks the tree.
   Verify: `ai_matrix` levels 1–4 vs the level-0 baseline keep the
   documented win counts (this step MAY change games — only strength
   thresholds apply); `ai_profile` level 3/4 wall time drops; stack probe
   (`make all SP=1`) unchanged.

7. **Device verification.** `cd src/gamebuino && make all` clean;
   `make sim SERIAL=1 SP=1` human-vs-AI run; `tools/mjp_serial_analyze.py`
   on the log: search ms per AI turn, frames drawn, stack headroom.
   Compare against the pre-step numbers recorded in step 1 /
   `progress.txt`. No regression in stack headroom (the recursion path
   gained no frames).

8. **Deferred ideas (do not start without new profile evidence).**
   Incremental eval (delta-update terms on `applyMove`/undo), transposition
   table, deeper `AI_MAX_DEPTH` once the per-node cost drops. Each needs
   its own profile + matrix run; note the POD-snapshot and stack
   constraints above apply even more.

## Measurement recipe

```sh
cd tests
g++ -O2 -pg -g -std=c++17 -I ../src/gamebuino/mjp ai_profile.cpp \
    ../src/gamebuino/mjp/core.cpp -o /tmp/mjp_profile
cd /tmp && ./mjp_profile 2 20000 && gprof ./mjp_profile gmon.out | head -30
```

Keep `tests/ai_profile.cpp` out of `run.sh` (debug tool, like
`mjp_probe.cpp`); rebuild it per step.