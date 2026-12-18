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
MoveX 3×2, Joker one pass (Mr Jack only, canonical `targetA = 0`) + one
move per detective, Rotation 9×3 (the two Rotation slots share their
face), Exchange as unordered pairs, Alibi 1 — but the tokens are
**double-sided** (`TOKEN_PAIRING`: one side up per token, at most 4 faces
at once), so the worst up-set is MoveX 2 + MoveX 2 + Exchange 36 +
Rotation 27 = 67 (`AI_MAX_MOVES`, verified exhaustively on the host). Every candidate is re-filtered through `isLegalMove`, so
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
for him), integers only. The board terms live in `aiEvaluateCore`; the
hourglass term is added by the caller with the hourglass count the seat may
know (`hourglassTerm` — the true total for Mr. Jack, the public
`hourglassesSeen` for the Investigator; that split is what keeps the
Investigator's tree no-peek, see below).

| Term | Weight | Meaning |
|------|--------|---------|
| suspects still face-up | table 30..250 | his shield, **convex**: the marginal grows as the count shrinks — ≤1 suspect is the Investigator's goal (§7), so the last suspects are worth most (`EVAL_SUSPECT_SHIELD`, progmem.h; replaces the old linear ×40, which mispriced the endgame) |
| his hourglass count | × 60 + pacing | his goal; at hg ≥ 4 a bonus `3 × hg × turns-left` rewards converting early (§7/§8) |
| per detective: clockwise ring-steps to the nearest ring position that looks at Jack's tile | × 8 | pressure proxy (wall-blind — kept from step 15) |
| LOS exposure | −15 × min(k, n−k) | k = face-up suspects in the union line of sight. The appeal flips the in-LOS set (not-visible claim) or its complement (visible claim), so the shield loss peaks near k = n/2 — Mr. Jack's tree steers away from it (scatter the suspects), the Investigator's minimisation steers towards it ("half light, half dark") |
| detective grouping | −5 × pairwise ring gap | Mr. Jack prefers the detectives grouped, the Investigator's minimisation prefers them spread |

The last two terms are seat-symmetric board quantities: minimax flips the
incentive, so one term produces the two opposite player strategies (the
forum notes that started this rework — Jack scatters and groups, Sherlock
splits suspects and spreads detectives). The genuinely seat-specific part
is the hidden-information handling below. `ringLook` / `ringSteps` /
`detectiveLos` reuse the same LOS geometry as the rules engine.

## Hidden information

Only Mr. Jack's own search reads `jackIdentity` (`peek`). The
Investigator's tree never peeks: leaves evaluate `aiEvaluateExpected`, the
mean of `aiEvaluateCore` over every still face-up suspect taken as Jack
(probe state copies); zero face-up scores as a lost game. That is why the
two seats play different games from the same state. The appeal claim node
still maximizes over both claims in the Investigator's tree — Mr. Jack
decides, and the tree assumes he decides well.

The hourglass split belongs to the same guarantee: `aiEvaluateExpected`
adds `hourglassTerm(state, hourglassesSeen)` — the public part only. Mr.
Jack's secret Alibi draws live in `state.hourglasses` (the omniscient
state), and the old leaf evaluation read that total directly at every
Investigator leaf — a no-peek leak, fixed in the eval rework (the
Investigator's leaves now see the public count only). Unit-tested via the
`MJP_EVAL_TESTS` hooks (`mjpTestEval`): changing only the secret total
must not move the expected-case score.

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
stack budget". In-game depth stays at 2 despite the cap of 6; LEVEL=3
once completed at 264 B min headroom (below the 300 B target), but after
the Move→1-byte-ID slimming it completes at 355 B — above target, so a
level bump is now a free tuning decision (shipping remains LEVEL=2).

## Known weaknesses (step-16 matrix, see progress.txt)

- **Investigator-seat bias** in mirrors remains but shrank after the eval
  rework: ~18/14 at L1, ~25/7 at L2 toward the Investigator (was 26/6 and
  27/5). The first-pick advantage of the seat is structural.
- Mr. Jack's seat improved with the rework: vs random 24/32 (L1), 30/32
  (L2), 26/32 (L3), 28/32 (L4); vs an equal/weaker Investigator seat he
  wins the ladders too (e.g. L2-Jack 18/32 vs L1).
- Depth-5 Jack went 3/8 vs L1 before the rework, 5/8 after (small sample
  either way: over-commit at depth or noise).
- Heuristic weights are untuned initial values (`EVAL_CLUSTER_W`,
  `EVAL_GROUP_W`, `EVAL_PACE_W`, the shield table); the matrix plays
  appeals truthfully, so the claim-decision node is measured only inside
  the tree. The distance term is still wall-blind (ring steps to the
  position that *could* look at Jack's tile).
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