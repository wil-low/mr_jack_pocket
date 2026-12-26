# AI Strategy

How the AI plays, as implemented in `ai.cpp`/`ai.h` (split out of
`core.cpp`/`core.h`, plan step 15/16). Ground truth for the rules it must respect is `doc/rules.md`;
the layer split is `doc/architecture.md`; the decision log is
`progress.txt`.

## Contract and seats

`aiChooseMove(state, config, out)` returns **exactly one action for the
current pick** — picks alternate mid-turn (starter / other / other /
starter, `currentPicker`), so a call never owns a whole turn; the UI calls
it per pick and replays the result as key presses. In the default sketch,
the Investigator uses the level-8 candidate policy and Mr Jack uses
`{LEVEL, LEVEL}` (default 4); `CAND=0` restores level 4 for both.

## Move generation

`collectLegalActions` enumerates one entry per distinct
`(action, targetA, targetB)` among the up-faces of the unconsumed tokens —
MoveX 3×2, Joker one pass (Mr Jack only, canonical `targetA = 0`) + one
move per detective, Rotation 9×3 (the two Rotation slots share their
face), Exchange as unordered pairs, Alibi 1 — but the tokens are
**double-sided** (`TOKEN_PAIRING`: one side up per token, at most 4 faces
at once), so the worst up-set is MoveX 2 + MoveX 2 + Exchange 36 +
Rotation 27 = 67 (`AI_MAX_MOVES`, verified exhaustively on the host). Every candidate is re-filtered through `isLegalMove`, so
the §5.1/§5.2 pick structure is enforced in one place.

## Search

`aiSearch` is alpha-beta minimax where **one ply = one pick**. The appeal
after the 4th token is **not a ply**: the shipped game makes no claim
decision there (the claim is always truthful), so the appeal is a forced
transition that ends the line (V2) — the moment the 4th token is consumed
it is applied to the child and the post-appeal position is scored
(terminal check first, rules §7 judges the goals after the appeal), never
searched further. Terminal scores are ply-adjusted
(`±(AI_WIN_SCORE - ply)`), so the AI prefers fast wins and slow losses.
Depth = `config.depth` (or `config.level` when depth is 0), capped at
`AI_MAX_DEPTH 6`.

At the root (`aiChooseMove`) all moves are scored with a full window, exact
ties are collected, and the winner is picked via `nextRandom` — games stay
reproducible from the seed. Speculative leaf appeals use `searchOnly=true`,
skipping odd-turn token throws: post-appeal scoring does not read `tokenUp`
or `rng`, so this removes discarded-branch RNG work without changing scores
or the live seed sequence.

## Evaluation

`aiEvaluate` is written from **Mr. Jack's point of view** (positive = good
for him), integers only. The board terms live in `aiEvaluateCore`; the
hourglass term is added by the caller with the hourglass count the seat may
know (`hourglassTerm` — the true total for Mr. Jack, the public
`hourglassesSeen` for the Investigator; that split is what keeps the
Investigator's tree no-peek, see below).

| Term | Weight | Meaning |
|------|--------|---------|
| suspects still face-up | table 30..250 | his shield, **convex**: the marginal grows as the count shrinks — ≤1 suspect is the Investigator's goal (§7), so the last suspects are worth most (`EVAL_SUSPECT_SHIELD`, progmem.h; replaces the old linear ×40, which mispriced the endgame) |
| his hourglass count | × 89 + pacing | his goal; at hg ≥ 4 a bonus `1 × hg × turns-left` — the 2026-12-23 re-tune raised the base (hourglassW 77 → 89) and dropped the early-conversion push (paceW 7 → 1) (§7/§8) |
| per detective: clockwise ring-steps to the nearest ring position that looks at Jack's tile | × 2 | pressure proxy — the CEM tuning scaled it 8 → 1 (2026-12-19), the re-tune raised it to 2; a 0-vs-1 A/B (5,120 held-out L4 games) shows removing it loses z ≈ −3.7: the term carries signal at any weight and stays |
| LOS exposure | −19 × min(k, n−k) | k = face-up suspects in the union line of sight. The appeal flips the in-LOS set (not-visible claim) or its complement (visible claim), so the shield loss peaks near k = n/2 — Mr. Jack's tree steers away from it (scatter the suspects), the Investigator's minimisation steers towards it ("half light, half dark") |
| detective grouping | −3 × pairwise ring gap | Mr. Jack prefers the detectives grouped, the Investigator's minimisation prefers them spread |
| §8 continuation visibility | −128 if sole suspect in LOS | only when `continuing` and `n == 1`: both goals are met, so a visible appeal is the Investigator's only remaining win and the sole suspect is Jack publicly. Exposure is dead at `n == 1` (`min(k, n−k) == 0`) and distance is wall-blind, so without this a visible and a wall-blocked sole suspect scored identically (verified: identical evals, 574 vs 574); the penalty is sized above the combined distance+grouping range so visibility dominates them, while appeal-terminal scores still dominate it (`aiContinuingTerm`, `EVAL_CONT_VIS_W`) |

The last two terms are seat-symmetric board quantities: minimax flips the
incentive, so one term produces the two opposite player strategies (the
forum notes that started this rework — Jack scatters and groups, Sherlock
splits suspects and spreads detectives). The genuinely seat-specific part
is the hidden-information handling below. `ringLook` / `ringSteps` /
`detectiveLos` reuse the same LOS geometry as the rules engine.

Mid-turn dual-goal terminal bug (fixed): `gameFinished`/`winner` judge the goals after the appeal (§7/§8), but `aiSearch`/`aiLeafBranchScore` treated a mid-turn `n ≤ 1 && hg ≥ 6` state as terminal, scoring every remaining move `−(AI_WIN_SCORE−ply)` (probe: all 21 root scores identical) and discarding the picks that decide visibility. `aiTerminalState` now excludes dual-goal states with `tokensUsed != 0` (post-appeal states have `tokensUsed == 0`); single-goal mid-turn states stay terminal since the appeal cannot undo them. The first dual-goal appeal always sets `continuing` (even when visible), so the line must reach the appeal before any terminal is scored.

## Hidden information

Only Mr. Jack's own search reads `jackIdentity` (`peek`). The
Investigator's tree never peeks: leaves evaluate `aiEvaluateExpected`, the
mean of `aiEvaluateCore` over every still face-up suspect taken as Jack
(probe state copies); zero face-up scores as a lost game. That is why the
two seats play different games from the same state. The appeal is no
longer a decision node in either tree (V2): it is a forced truthful
transition — the same `isJackVisible` claim the game itself uses. Mr.
Jack's own tree reads that claim (he knows where he is). The
Investigator's tree resolves it **expected-case** (V2.1, 2026-12-22):
whether he is in the line of sight is secret and the flip pattern differs
per claim, so `aiLeafScore` used to apply `isJackVisible` unconditionally
— a no-peek leak (probe: public-identical states with different hidden
identities chose different Investigator moves; the flips encoded his real
slot into the evaluated board). The two possible claim outcomes are the
only ones given the public board — visible (Jack in LOS): flip the
out-of-LOS set, no token; not-visible: flip the in-LOS set, token to him
— so `aiLeafAppealExpected` scores each branch's terminal/eval separately
and weights them by the face-up-suspect count on each side of the LOS
(the same uniform prior `aiEvaluateExpected` uses). Regression test:
`test_noPeekAppeal` (final-pick states, appeal inside the horizon);
the old turn-1 depth-2 test never reached the appeal and passed while
the leak was live.

The hourglass split belongs to the same guarantee: `aiEvaluateExpected`
adds `hourglassTerm(state, hourglassesSeen)` — the public part only. Mr.
Jack's secret Alibi draws live in `state.hourglasses` (the omniscient
state), and the old leaf evaluation read that total directly at every
Investigator leaf — a no-peek leak, fixed in the eval rework (the
Investigator's leaves now see the public count only). Unit-tested via the
`MJP_EVAL_TESTS` hooks (`mjpTestEval`): changing only the secret total
must not move the expected-case score. Terminal checks (`gameFinished`/
`winner`) still read the true total in both trees — agreed 2026-12-22:
the total becomes public once Mr Jack reaches six hourglasses (the goal
ends the game and reveals the count), and below six the two counts can
diver only across the `h6` test, which the public rule permits — the
shipped code already matches that rule.

The Alibi pile was the last hidden object, closed by user decision
(2026-12-23): the remaining deck ORDER is face-down (rules §2.3) and the
search never consults it. `applySearchMove` (ai.cpp) wraps every search-side
apply point and overwrites Mr Jack's draw with its expected value — a flat
**+1 hourglass** (the true next-draw expectation is 0.75..1.0 depending on
his own card — deck values 0,0,1,1,1,1,1,1,2, sum 8; 1 is the agreed
simplification). This applies to **both seats**: Mr Jack's tree sees his own
draws at expectation (its leaves still read the true `hourglasses` — each
draw just adds +1 instead of the exact card), and the Investigator's tree
loses the one path Jack's draws had into it — the terminal `h6` check (the
2026-12-22 exception) now sees the expected count. The Investigator's **own**
draw stays exact at consumption: the card is drawn openly in the real game
and the tile flip is its effect — the single point where either tree "sees"
a card, and only when the Alibi token is consumed, never while the move is
being enumerated or evaluated. The real game (UI path, `applyMove`) is
untouched — exact draw. Regression test: `test_noPeekDeck` (a pile-order
permutation must not move any root score, except the Investigator's own
Alibi move, whose public flip may differ).

## Levels

- `0` = uniform random among legal moves (baseline / automated testing;
  the human distinction is a UI concern, core never knows it).
- `≥ 1` = the alpha-beta search above.

## Budget

The recursion frames stay slim (handoff W1): moves are enumerated one at a
time through `forEachLegalAction`, and only the root `aiChooseMove` carries
`Move moves[AI_MAX_MOVES]` (~67 B — moves are 1-byte IDs) plus
`bestIdx[67]`; measured frame
sizes and the worst-case stack chain live in `doc/architecture.md` § "AI
stack budget". In-game depth is 4 despite the cap of 6: post-Move-ID
headroom is 474 B min at LEVEL=2, 355 B at LEVEL=3 and **234 B at LEVEL=4**
(sim `AIBATTLE SP=1` + analyzer) — below the 300 B target, but the user
device-tested LEVEL=4 and accepted it (2026-12-18), so depth 4 ships.

NN policy level (`AI_LEVEL_NN = 7`, ml-plan step 8): the shipped sketch
builds at **29118 B flash (90% of 32 KB)** and **1114 B RAM (54%)** (28888 B
after the real-dataset retrain trimmed the tanh LUT interior to 16 entries) —
within the expected ~21.3 + 6.4 KB, warning-clean at default and at
`LEVEL=7 SP=1` (29174 B / 1116 B) and `LEVEL=7 SP=1 SERIAL=1 FAST=1`
(31426 B / 1511 B, debug probes only). Stack headroom at LEVEL=7 and
per-pick inference time (~1–2 ms expected) are **pending**: they need an
`AIBATTLE SP=1` run with serial logs through
`tools/mjp_serial_analyze.py` (sim not available to the agent; a
no-logs device AIBATTLE at LEVEL=7 covers the functional pass only).

## Known weaknesses (step-16 matrix, see progress.txt)

- **Investigator-seat bias** in mirrors remains but shrank after the eval
  rework: ~18/14 at L1, ~25/7 at L2 toward the Investigator (was 26/6 and
  27/5). The first-pick advantage of the seat is structural. Update
  2026-12-25: at 500-game scale the bias is depth-dependent (L2 ~55% Inv,
  L3 ~43%, L4 ~27%) — at L4 the mirror is Jack-favored (72.6%), and the
  mechanism is measured: the true appeal claim in Jack's tree is worth
  ~44 points, true hourglasses ~8, identity eval ~8, while every
  symmetric-information mirror favors the Investigator 71–87% (see
  doc/ai-matrix-results.md, 2026-12-25 mechanism entry). Bisect (same
day): the flip happens at bc4061a — before it the Investigator's mirror
  strength was inflated by the omniscient-appeal leak (~40% Jack →
  ~55–60% Inv); after it the honest numbers hold at ~72.6% Jack.
  Coefficient equalization was tried 2026-12-25 and REJECTED: a flat
  shield table evens the mirror (~53% Jack) but costs ~25 points of
  direct-play strength (37.6% vs shipped in cross-play); no weight set is
  both strong and even (doc/ai-matrix-results.md, flat-shield entry).
- Mr. Jack's seat improved with the rework: vs random 24/32 (L1), 30/32
  (L2), 26/32 (L3), 28/32 (L4); vs an equal/weaker Investigator seat he
  wins the ladders too (e.g. L2-Jack 18/32 vs L1).
- Depth-5 Jack went 3/8 vs L1 before the rework, 5/8 after (small sample
  either way: over-commit at depth or noise).
- **V2 (appeal = forced truthful transition, 2026-12-19)** — A/B of the
  pre-V2 and V2 cores over 500 games per cell (seeds 1000–1199 +
  5000–5299, identical `ai_matrix.cpp`): Mr. Jack's seat improves
  everywhere — vs random 66–77% → 70–99% (L4: 386 → 495/500), and the
  ladders jump (L4-Jack vs L1 70% → 94%, vs L2 54% → 75%, vs L3 36% →
  68%). The Investigator seat gains more modestly (ladders +27–63 wins
  per 500; vs random ~99% → 100% at L4). Mirrors are mixed: the L4
  mirror bias toward the Investigator shrinks (~75/25 → ~60/40) while the
  L3 mirror widens (~70/30 → ~78/22) — both consistent across the two
  seed batches, but mirrors are the noisiest signal and the mechanism is
  unclear. Mechanism for the gains: the tree no longer values lines by a
  claim Jack cannot make, early-pick leaves now see the appeal's flips
  and turn token, and the phantom next-turn lookahead (one arbitrary
  `nextRandom` throw per branch) is gone. Wall time per cell mostly drops
  (up to ~40% faster; a few both-sides-deep cells are ~5–15% slower —
  confounded by the changed game trajectories, so per-pick device times
  still need the SP=1 re-measure).
- **Heuristic weights**: the five scalars were tuned offline 2026-12-19
  (CEM over candidate-vs-baseline mirror games — `tests/ai_tune.cpp` +
  `tests/tune_weights.py`, results in `doc/ai-matrix-results.md`) and
  re-tuned 2026-12-23 after the no-peek appeal fix; shipped values
  hourglassW 89, distW 2, clusterW 19, groupW 3, paceW 1.
  The gains are depth-4-specific (L2/L3 transfer neutral — the shipped
  game plays level 4). The `EVAL_SUSPECT_SHIELD` table is still an untuned
  initial value and is the remaining target for a second pass. The
  distance term was scaled 8 → 1 by the tuning, not removed: a 0-vs-1 A/B
  over 5,120 held-out games shows removing it loses z ≈ −3.7 (see
  `doc/ai-matrix-results.md`), so it stays — wall-blindness and all.
- **The next turn's faces are never planned.** Under V2 the appeal is a
  forced transition that ends the line: the post-appeal position (the new
  turn's thrown/flipped faces included) is scored and nothing beyond it is
  searched — the known even-turn faces (`tokenUp ^= 0xF`, deterministic)
  and the odd-turn re-throw are never enumerated as future picks, at any
  depth. Pre-V2 the appeal consumed a ply: from the 4th pick, depth 4
  still simulated two new-turn picks from those faces (from pick 1 the
  appeal was out of reach, ply 5 > depth 4); depth 5+ could simulate more
  (and depth 5 was the over-commit case above). Compounding it,
  `aiEvaluate` is face-blind (suspects, hourglasses, ring distance — never
  `tokenUp`), so face knowledge only matters through simulated future
  picks, not at leaves; and the odd-turn re-throw was a point estimate
  (each branch assumed the single `nextRandom` outcome of the copied rng,
  not an expected case), unlike the exact even-turn flip. Levers if we
  ever want it: a V1-style free appeal transition that continues the
  search into the new turn (costs ~a full ply of branching on the
  appeal-spanning pick), deeper search within the stack budget, or a
  face-aware heuristic term.

These are tuning notes for a later pass (step-23 neighborhood), not
blockers: every game terminates within the turn cap, no crashes.

## Community strategies vs implementation (2026-12-25)

Analysis of the human-player strategy guides (forum summary + designer
quote) against what `ai.cpp` actually implements — which suggestions are
already in the logic, which are implicit, and which are infeasible
against the current AI. (Human-vs-human advice; several items only matter
against belief-forming opponents, which this AI is not.)

**Already in the logic:**

- *Jack groups the detectives / Sherlock spreads them* — `aiGroupTerm`
  (−3 × pairwise ring gap), seat-symmetric via minimax. The
  "worst spot now, advantage next round" half is lookahead: depth-4
  covers one turn of picks, cross-turn positioning is not planned (see
  the two-turn gap below).
- *Track the public hourglass count* (part of "figure out how risky a
  character card is") — `hourglassTerm` (×89 + pacing) on
  `hourglassesSeen`, and the terminal h6 check reads the true total
  (2026-12-22 agreement). The card-value inference itself is NOT there:
  the secret total is masked and the Alibi pile order is face-down by the
  2026-12-23 no-peek decision — deck beliefs are excluded by design.

**Implicit / partially covered:**

- *Unblock early / test the blocked character* — LOS geometry enters via
  the distance and exposure terms and searched rotations, but there is no
  explicit open-terrain/LOS-coverage term, and nothing rewards information
  gathering: the expected-case search never forms beliefs, so "testing" a
  suspect has no value in the tree.
- *Visibility trade-off (sacrifice the round hourglass / maximal
  visibility)* — the appeal economics are modeled (the forced truthful
  transition applies the token and flip pattern; Jack's tree knows the
  outcome), but the claim is never a decision node, so there is no
  strategic hide-vs-visible choice beyond what the search finds.
- *Scatter suspects / one per street* — the exposure term (−19 ×
  min(k, n−k)) steers the LOS count, not a per-street distribution.
- *Make the Inspector lose time* — touched by the convex shield table
  and the §8 continuation-visibility term; no dedicated stall term.

**Not in the logic — infeasible against this AI:**

- *Keep the same characters in LOS when spotted* and *bluff / overprotect
  to misdirect* — both only work against an opponent who forms beliefs
  about who Jack is. The Investigator uses a uniform prior and never
  updates it; the belief/opponent-model experiment (2026-12-24) lost in
  every A/B variant and was reverted. No-ops against the current AI;
  valid human-vs-human advice. Claim bluffing is also out of scope (the
  appeal is forced-truth, not a decision).

**The real gap — think 8 actions / plan the next turn:** the documented
known weakness: under V2 the appeal ends the line; the post-appeal
position is scored, never searched, and the next turn's faces (even-turn
flip, odd-turn re-throw) are never enumerated. The depth-8 two-turn
teacher is designed and cost-analyzed above (§ "Depth-8 two-turn teacher
idea") but not built. Biggest strategic lever the AI lacks.

**Feasible levers, in order of expected value:** (1) two-turn search /
next-turn faces (biggest, costly, design exists); (2) an explicit
open-terrain or LOS-coverage eval term (cheap, A/B-able); (3) claim-decision
bluffing (needs the appeal as a decision node — a V1-style revert, costly).
Belief-dependent strategies stay infeasible until an opponent model exists,
and the 2026-12-24 A/B says that is expensive.

**Balance note (designer quote vs our numbers):** Bruno Cathala reports the
Inspector at ~52% over 1000+ AI-vs-AI games and ~54% over ~300 human games
— "a very slight advantage." Our L4 mirror is Jack-favored (72.6%), and our
symmetric-information mirrors favor the Inspector 71–87% (2026-12-25
mechanism entry). Neither matches 52/48: our AI is not a balance proxy for
human play — our Jack tree monetizes the visibility information harder than
the reference AI/human sample behind the quote. If balance ever becomes a
goal, the two forces the 52% sits between are the blind-mirror structural
Inspector bias (~79%) and Jack's claim-knowledge advantage (~+44 pts).

## Per-candidate Investigator rollout (default; 2026-12-25, performance gate 2026-12-26)

`AI_LEVEL_CANDIDATE = 8` is the default Investigator policy in the sketch
build. The Makefile enables `MJP_CANDIDATE_ROLLOUT` unless `CAND=0` is given.
Build and test it with:

```sh
cd src/gamebuino && make all SP=1 SERIAL=1 AIBATTLE=1 FAST=1
# Previous depth-4 Investigator behavior:
cd src/gamebuino && make all CAND=0 SP=1 SERIAL=1 AIBATTLE=1 FAST=1
```

Use AI battle for an automated test, or choose Mr Jack as the human side so
the AI Investigator uses level 8. **With four or more suspects, level 8 uses
the ordinary depth-4 search; the expensive candidate rollout is not run at
the opening.** Below four suspects, it ranks root moves with a depth-2
public expected-case search (`peek=false`) and retains 32. For each retained
move and each face-up suspect, it applies the move to a separate probe, sets
that suspect as the hypothetical Jack, and uses `hourglassesSeen` as the
probe's hourglass total. The rest of the current turn is rolled out with
Investigator depth 1 and Jack depth 3. Jack's truthful appeal is applied in
each candidate world, and the Investigator minimizes the uniformly averaged
Jack score. The ranking also uses a public probe, so terminal checks cannot
observe the secret total. Public-belief updates and future-turn rollouts are
not implemented.

The earlier all-game adaptive rollout was stronger in host A/B but caused
the reported 20-second opening on device. The performance-gated version uses
the same opening moves as ordinary depth 4 in the probe seeds; its host
opening time fell from up to 4.7 ms to about 1.1 ms. Its six-batch A/B gave
755 Investigator wins versus 798 baseline wins over 3,000 games (z ≈ −1.27,
within noise), with zero timeouts. This is a performance trade-off, not a
claimed strength improvement. Physical-device timing remains unmeasured;
CAND hostview stack validation remains unresolved; the global-deck probe
died inside its first search. `CAND=0` restores the ordinary level-4 AI;
the default candidate rollout remains subject to the same hostview stack
validation caveat. The UI yield hook is passed through the rollout.

## ML feasibility: 8-bit NN strategy (assessment; track 1 done)

Can a small neural network (8-bit weights and biases) replace or assist
the hand-tuned evaluation? Assessed 2026-12 against the shipped budgets.
Track 1 (offline integer-weight tuning, no NN) is implemented and adopted
— see § Positioning and `doc/ai-matrix-results.md`; the NN options below
remain assessments, no NN code exists. Verdict: **feasible only if the network replaces move
selection, not the leaf evaluation.**

### Platform constraints (the binding facts)

- ATmega328 @ 16 MHz, 2 KB SRAM, 32 KB flash, no FPU; the only integer
  multiply is `mul` (8×8 → 16, ~2 cycles).
- The shipped build already uses ~20.9 KB flash (`progress.txt`), leaving
  ~11 KB of slack — a quantized net must fit in **≤ ~8–10 KB** to be safe.
- Stack is the hard ceiling: 234 B min headroom at LEVEL=4 (see § Budget),
  so inference must run in a non-recursive frame and must not grow the
  `aiSearch` chain (`doc/architecture.md` § "AI stack budget").
- Search is already slow: LEVEL=4 is 2,312 ms mean / 6,781 ms max per pick
  over ~5k–25k nodes (`doc/ai-search-depth.md`). Any per-leaf cost is paid
  thousands of times per pick.

### Why NN-as-leaf-eval fails

`aiEvaluate` is integer add/compare — near-free. Even an 8-bit MLP
(input ~128, hidden 32 → ~4k MACs ≈ ~1 ms per inference on the AVR) at
every leaf would turn a 25k-node pick into ~25 s. Replacing
`aiEvaluate`/`aiEvaluateExpected` with NN inference is not viable.

### What is feasible

- **Root-level policy head**: score the ≤ 67 root candidates directly
  (one inference each → tens of ms per pick) to order moves, or a pure
  policy network (position → distribution over the actions, **one
  inference per turn, ~1 ms**). Both keep the recursion path untouched.
- **Weights in PROGMEM, 1 byte each** (quantized 8-bit) — that is what
  makes the net fit the flash slack; float weights would not. RAM cost is
  activations only (int8), trivial.
- **Training is offline/host-only** (self-play or replay), quantized to
  8-bit, exported as a PROGMEM array — no on-device learning (no storage,
  no speed).
- **No-peek rule still applies**: for the Investigator the net's inputs
  must be public-info only; Mr. Jack's own tree may encode
  `jackIdentity`.

### Positioning

Track 1 is **done** (2026-12-19): the five scalar eval weights were tuned
offline with CEM over candidate-vs-baseline mirror games and adopted
(hourglassW 60→77, distW 8→1, clusterW 15→14, paceW 3→7; held-out
+220 W−L over 5,120 L4 games, z ≈ 3.1 — see `doc/ai-matrix-results.md`).
Re-tuned 2026-12-23 after the no-peek appeal fix (adopted: 89 / 2 / 19 / 3 /
1; held-out +538 W−L over 101,376 L4 games, z ≈ 3.4 — same log). The
harness (`tests/ai_tune.cpp` + `tests/tune_weights.py`) stays in the
repo for the shield-table pass and any future re-tuning. Track 2 (the NN
policy head) remains an option, but the tuning result lowers its expected
value: the cheapest learned-strength levers are already taken, and the
distance-term A/B (weight 1 still worth z ≈ +3.7 over weight 0) is exactly
the kind of small-signal term a policy network would have to relearn.

### Policy-network design estimate (2026-12-19, track 2 sizing)

Estimate for the pure policy head (state → best move, one inference per
pick), 8-bit weights and biases, host-trained. No NN code exists; this is
the sizing baseline for when track 2 is picked up.

**Output: 74 logits** — one per canonical move (`MJP_MOVE_COUNT`;
MoveX 10 + Joker 4 + Rotation 27 + Exchange 36 + Alibi 1). At inference
mask with `isLegalMove` (per-state reachable set is ≤ 67,
`AI_MAX_MOVES`) and argmax; ties via `nextRandom` for seed reproducibility.

**Input** — two encodings, both derived from the `GameState` fields. The
bits below are **explicit slots, not packed bytes**: every listed bit is
its own input element (int8 holding 0 or 1), one byte per slot in the
128-element input vector (`nnfeat.h` / `nnInfer`, `doc/ml-plan.md` step 1)
— no bit-packing. Packed bytes would shrink the vector ~8× and W1 with it,
but force shift/mask unpacking on the AVR and mix field semantics across
byte boundaries; the sizes below assume one slot per bit.

- *Compact bit encoding (~128 inputs)*: 9 tiles × 7 bits (suspect 4 +
  wallDir 2 + suspectUp 1) = 63; detectives 3 × ring pos 4 = 12; turn 4 +
  picker 1; tokenUp 4 + tokensUsed 4 + rotated one-hot 9 (from rotatedSlot 4);
  hourglassesSeen 4 +
  Jack hourglasses 3; suspects-up count 4 + LOS mask 9; jackSeen +
  continuing; jackIdentity 4 (Jack seat only). Totals ~123 slots, pad to
  128 input elements.
- *One-hot encoding (~234 inputs)* — same explicit-slot convention: tiles
  14 × 9 = 126 (suspect one-hot 9
  + wall 4 + up 1); detectives 12 × 3 = 36; turn 8; picker 1; tokenUp 4;
  tokensUsed 4; rotated 9; hgSeen 9; Jack hg 7; count 10; LOS 9; flags 2;
  jackIdentity 9. Trains better on an int8 MLP.

No-peek: for the Investigator seat the UI feeds zeros into the
`jackIdentity`/Jack-hourglass fields — one shared net, the secret block
goes all-zero (or add one explicit seat bit).

**Architecture and PROGMEM storage** (1 byte per weight/bias; single
hidden layer, tanh or ReLU):

| Variant | Input | Hidden | W1 | b1 | W2 (→74) | b2 | Total |
|---------|-------|--------|------|----|----------|----|-------|
| A: compact | 128 | 32 | 4,096 | 32 | 2,368 | 74 | 6,570 B ≈ 6.4 KB |
| B: one-hot | 234 | 24 | 5,616 | 24 | 1,776 | 74 | 7,490 B ≈ 7.3 KB |
| C: tiny | 128 | 16 | 2,048 | 16 | 1,184 | 74 | 3,322 B ≈ 3.2 KB |

Budget check: A and B fit the ~11 KB flash slack but consume most of it;
C leaves room. MACs: A ≈ 6.5k ≈ ~1.5 ms per inference (~32 inferences per
game ≈ 50 ms total — negligible against the 2.3 s mean depth-4 pick).
RAM: activations only, ~130–250 B int8 — must live in `.bss`, not the
stack (234 B headroom at LEVEL=4). Weights stream via `pgm_read_byte`,
no RAM copy.

**Training sketch (host-only)**: play self-play/ladder games with the
shipped depth-4 AI on the host, record (state, root move scores) per pick,
distill the search's root ranking into the policy (softmax cross-entropy
over the 74-move vector, invalid moves masked — better signal than
win/loss labels; a value head could come later). Quantize per-tensor
symmetric int8, export a PROGMEM array with a small converter script
(same pattern as `tools/png2progmem.py`). Full pipeline in § Search
distillation and expert iteration below.

Recommendation: start with **variant A (128 → 32 → 74, ~6.4 KB)**; if it
underperforms, the one-hot input (B) is the upgrade to try before blaming
the architecture. Temper expectations per § Positioning: this competes
with a CEM-tuned depth-4 search, not a weak baseline.

### Search distillation and expert iteration (2026-12-19)

The goal is a net trained on 4-ply (ideally deeper) lookahead that still
predicts only the next move at inference. That works — the lookahead lives
in the **training labels**, not in the network: this is search distillation
/ expert iteration, the same scheme as AlphaZero's policy head (MCTS does
the lookahead at training time, the net imitates the result).

Pipeline:

1. **Teacher**: the shipped depth-4 alpha-beta search on the host
   (`aiSearch` via `aiChooseMove`).
2. **Data generation**: self-play games; at every pick record the state and
   the teacher's **root scores for all ~67 legal moves** — the search
   already computes them, so capturing them is nearly free.
3. **Label**: softmax cross-entropy against the teacher's root-score
   distribution (soft labels, not just the argmax; invalid moves masked).
   The teacher's argmax *is* the depth-4 best move, so the net learns
   "what a 4-ply search would pick here."
4. **Device inference**: one forward pass (~1.5 ms, variant A) replaces
   the search entirely — ~depth-4-class play at ~0.15% of the search time
   per pick (2.3 s mean → 1.5 ms), plus smoother play where the hand eval's
   blind spots (wall-blindness, face-blindness) mislead the tree.

Caveats:

- **Pure distillation caps at the teacher** — the net approximates the
  depth-4 policy, it doesn't exceed it. To go beyond, use **expert
  iteration**: play games *with the net*, generate fresh states from its
  own distribution, retrain (each round the net's play feeds the next
  teacher). This also fixes distribution shift — states the net creates
  differ from pure self-play states.
- **2 full turns (8 picks = depth 8) as labels**: possible on the host but
  expensive (cost roughly doubles-to-triples per ply), and under V2 the
  appeal is a forced transition, so plies and picks don't map 1:1 across
  the appeal. Start with depth-4 labels (cheap, big dataset); if the net
  underperforms, try depth-5/6 labels on a smaller dataset. The shipped
  search caps at `AI_MAX_DEPTH 6` anyway — depth 8 would need a host-only
  deeper config. Full feasibility analysis, cost model and the phantom-turn
  concern: § "Depth-8 two-turn teacher idea" below.
- **Data volume**: ~32 labeled picks per game; host depth-4 search is
  ~0.1–0.3 s/pick, so ~10k games ≈ one overnight run (parallelizable) —
  enough for a first model; expert iterations grow coverage from there.
- **No-peek** still applies: Investigator-seat inputs stay public-info-only
  (the zeroed secret block, § Policy-network design estimate).
### Depth-8 two-turn teacher idea (2026-12-19, recorded — NOT built)

Idea (user): a **depth-8 teacher** that searches **two whole turns** (8 picks)
instead of one, used only to generate NN distillation labels on the host.
Recorded here after a feasibility read of `ai.cpp`/`core.cpp`; stopped before
implementation by user decision. Nothing is wired for this today.

**Why host-only is the right scope.** The teacher runs during data generation,
not per-move on the device, so the AVR stack is not a constraint. Depth-8
recursion is ~2x deeper than depth-4; the host stack handles it, the 2 KB AVR
stack would not. Any deeper cap must stay gated to host builds — `AI_MAX_DEPTH
6` in `ai.cpp` exists as that AVR guard.

**What it would take (two changes).** (1) A host-only higher depth cap (compile
flag), sketch unchanged at 6. (2) The substantive one: make the appeal a
**transition into the next turn** when depth budget remains, instead of a
line-terminator. Under V2 `aiLeafScore` applies the appeal and ends the line;
for depth-8 a completed-turn child with depth left must apply the appeal and
recurse into the next turn rather than score inline. `mjpAiRootScores` already
takes a configurable `AIConfig`, so the teacher's depth is a parameter and most
plumbing exists.

**Cost — the big unknown, not a number we can derive from code.** Depth-4 = one
turn, ~0.4 ms/pick on host today. Depth-8 = two turns, and the second turn's
search **multiplies over** the first turn's post-appeal leaves — multiplicative,
not additive. The exact factor depends on how hard alpha-beta prunes a tree this
wide; measure it on a ~100-position sample before any large run. A 10k-game
dataset (~198k picks) that takes ~74 s at depth-4 could become hours-to-a-day.

**The phantom-turn concern — the reason V2 ended the line at the appeal.**
- The appeal throws the next turn's tokens via `nextRandom` — genuinely random
  (`appealForWitnesses`: odd turn -> random throw, even turn -> flip
  `tokenUp ^ 0xF`).
- At depth-4 the throw never touches the leaf score (the eval ignores token
  faces), so ending the line at the appeal was safe.
- At depth-8 the search continues into turn 2, and turn 2's legal moves depend
  on the thrown faces — so the throw outcome **changes the teacher's scores**.
- But the NN input (`nnfeat`) encodes only the **current** `tokenUp` (slots
  80..83), never a future throw. Part of the teacher's reasoning is therefore
  **not observable from the NN's input** — the net is asked to predict a value
  that depends on information it cannot see.
- Parity nuance (milder than it sounds): an **odd**-turn start makes turn 2 an
  even turn -> deterministic flip, no RNG. An **even**-turn start makes turn 2
  odd -> random throw. So the blur is real but not uniform across picks.
- This is exactly the "phantom next turn" V2 was designed to avoid.

**Value is genuinely uncertain.** The extra lookahead could give the teacher
richer cross-turn strategy; the phantom component could blur the training
signal. Empirical question, not settleable by reading code.

**Bounded experiment if revisited.** (1) Implement the host-gated depth-8
teacher (both changes). (2) Measure the real node explosion on ~100 positions
before any large run. (3) If tolerable, generate a small depth-8 dataset (~1k
games), train an NN, compare against the depth-4 teacher's NN on the same
holdout + matrix. (4) Decide on the evidence. Open sub-decision from that day:
accept the phantom blur (net averages it out) vs. avoid random-turn lookahead
(skip cross-turn search when the next turn's faces would be random).

**Status:** recorded 2026-12-19, not built (user decision to stop). Track-2 NN
remains at the round-1 expert-iteration weights (val_top1 0.138, still NO-GO
vs L4) — see doc/ai-matrix-results.md.

## Belief / opponent-model experiment (2026-12-24, REVERTED)

Idea (user): Jack often hides his suspect to earn an hourglass for being
unseen (rules §6), so his picks should shift the Investigator's
probabilities over which face-up suspect is Jack, instead of the uniform
prior `aiEvaluateExpected`/`aiLeafAppealExpected` use. Implemented
experimentally as a `belief[9]` posterior in `GameState` (uniform 16 at
init; updated only on Mr Jack's non-Alibi picks by the candidate's
hiding gain relative to the mean gain of all face-up suspects;
zeroed on appeal / Investigator-Alibi elimination; weighted into both
leaf evaluations). **Not shipped — all variants lost in A/B and the
code was reverted.**

Calibration (host probe, L4 vs L4, seeds 1000–1499): the belief *is*
informative — top-1 hit 33.8% vs ~19.2% uniform (mean face-up 5.21,
mean rank 1.97 vs 3.10 expected), true-suspect weight above the mean.
But using it in the search hurts: the leaf's per-candidate term is
only the small distance term (shared shield/exposure/grouping terms
dominate), and the tree models Jack's future picks under the *same*
belief rather than per-candidate (protecting his true tile) — so the
weighted leaves steer the Investigator toward the believed suspect
while Jack's predicted response is wrong for the other candidates.
Variants (500 games/cell, seeds 1000–1499 + 5000–5299, 7
Investigator cells, 7,000 games): dist+LOS double/halve −105 wins,
LOS-only double/halve −128, LOS-only tempered (×3/2, ×2/3,
clamp 8–32) −57, appeal-only weighting −22, frozen-belief-in-search
−79 — all vs baseline 4,465 Investigator wins. Full table:
`doc/ai-matrix-results.md` (2026-12-24 entry). The untested lever
that would use the signal properly is a per-candidate Jack-response
model (POMDP-style: for each candidate, predict the move that
protects *that* suspect, then choose the Investigator move minimising
the expected loss) — a structural change, not a leaf-weight tweak.
