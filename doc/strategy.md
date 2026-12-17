# AI Strategy

How the AI plays, as implemented in `core.cpp` (the AI section, plan step
15/16). Ground truth for the rules it must respect is `doc/rules.md`;
the layer split is `doc/architecture.md`; the decision log is
`progress.txt`.

## Contract and seats

`aiChooseMove(state, config, out)` returns **exactly one action for the
current pick** — picks alternate mid-turn (starter / other / other /
starter, `currentPicker`), so a call never owns a whole turn; the UI calls
it per pick and replays the result as key presses. In game both seats run
`{level 2, depth 2}` (`AI_INVESTIGATOR` / `AI_JACK`): the AI takes whichever
seat the human didn't pick.

## Move generation

`collectLegalActions` enumerates one entry per distinct
`(action, targetA, targetB)` among the up-faces of the unconsumed tokens —
MoveX 3×2, Joker pass + one step, Rotation 9×3 (the two Rotation slots
share their face), Exchange as unordered pairs, Alibi 1 — at most 76
(`AI_MAX_MOVES`). Every candidate is re-filtered through `isLegalMove`, so
the §5.1/§5.2 pick structure is enforced in one place.

## Search

`aiSearch` is alpha-beta minimax where **one ply = one pick**. The appeal
after the 4th token is also a ply, modeled as Mr. Jack's claim decision
node: he maximizes over visible / not-visible, because he is the one
deciding — in both seats' trees. Terminal scores are ply-adjusted
(`±(AI_WIN_SCORE - ply)`), so the AI prefers fast wins and slow losses.
Depth = `config.depth` (or `config.level` when depth is 0), capped at
`AI_MAX_DEPTH 6`.

At the root (`aiChooseMove`) all moves are scored with a full window, exact
ties are collected, and the winner is picked via `nextRandom` — games stay
reproducible from the seed.

## Evaluation

`aiEvaluate` is written from **Mr. Jack's point of view** (positive = good
for him), integers only:

| Term | Weight | Meaning |
|------|--------|---------|
| suspects still face-up | × 40 | his shield (one-suspect goal works against him) |
| his hourglass count | × 60 | his goal |
| per detective: clockwise ring-steps to the nearest ring position that looks at Jack's tile | × 8 | pressure proxy |

`ringLook` / `ringSteps` reuse the same LOS geometry as the rules engine.

## Hidden information

Only Mr. Jack's own search reads `jackIdentity` (`peek`). The
Investigator's tree never peeks: leaves evaluate `aiEvaluateExpected`, the
mean of `aiEvaluate` over every still face-up suspect taken as Jack (probe
state copies); zero face-up scores as a lost game. That is why the two
seats play different games from the same state. The appeal claim node still
maximizes over both claims in the Investigator's tree — Mr. Jack decides,
and the tree assumes he decides well.

## Levels

- `0` = uniform random among legal moves (baseline / automated testing;
  the human distinction is a UI concern, core never knows it).
- `≥ 1` = the alpha-beta search above.

## Budget

Each `aiSearch` frame carries a `Move[76]` scratch (~152 B) on the
ATmega328 stack — the reason in-game depth stays at 2 despite the cap of 6
(plan step 23 re-checks the stack frames).

## Known weaknesses (step-16 matrix, see progress.txt)

- Strong **Investigator-seat bias** in mirrors (~26/6 at L1, ~27/5 at L2
  toward the Investigator).
- Mr. Jack wins ~55–65% vs an equal/weaker Investigator seat but under 60%
  vs random on his own seat.
- Depth-5 Jack went 3/8 vs L1 (small sample: over-commit at depth or noise).
- Heuristic weights are untuned; the matrix plays appeals truthfully, so
  the claim-decision node is measured only inside the tree.
- **Known even-turn faces are never exploited.** The tree does model turn
  transitions — the appeal node applies the deterministic `tokenUp ^= 0xF`
  on even turns (the re-throw on odd turns) and later plies enumerate
  exactly those faces — but one ply = one pick and the appeal is ply 4:
  in-game depth 2 stops before it, and even matrix L4 (depth 4) evaluates
  leaves right after the transition without simulating the new turn's
  picks. Only depth 5+ would plan with the known faces (and depth 5 was
  the over-commit case above). Compounding it, `aiEvaluate` is
  face-blind (suspects, hourglasses, ring distance — never `tokenUp`), so
  face knowledge only matters through simulated future picks, not at
  leaves; and the odd-turn re-throw is a point estimate (each branch
  assumes the single `nextRandom` outcome of the copied rng, not an
  expected case), unlike the exact even-turn flip. Levers if we ever want
  it: deeper search within the stack budget, or a face-aware heuristic
  term.

These are tuning notes for a later pass (step-23 neighborhood), not
blockers: every game terminates within the turn cap, no crashes.