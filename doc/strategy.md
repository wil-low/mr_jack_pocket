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
`{level 4, depth 4}` (`AI_INVESTIGATOR` / `AI_JACK`): the AI takes whichever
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
two seats play different games from the same state. The appeal is no
longer a decision node in either tree (V2): it is a forced truthful
transition — the same `isJackVisible` claim the game itself uses — so the
flips the Investigator's tree evaluates are exactly the public flips the
game produces.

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
stack budget". In-game depth is 4 despite the cap of 6: post-Move-ID
headroom is 474 B min at LEVEL=2, 355 B at LEVEL=3 and **234 B at LEVEL=4**
(sim `AIBATTLE SP=1` + analyzer) — below the 300 B target, but the user
device-tested LEVEL=4 and accepted it (2026-12-18), so depth 4 ships.

## Known weaknesses (step-16 matrix, see progress.txt)

- **Investigator-seat bias** in mirrors remains but shrank after the eval
  rework: ~18/14 at L1, ~25/7 at L2 toward the Investigator (was 26/6 and
  27/5). The first-pick advantage of the seat is structural.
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
- Heuristic weights are untuned initial values (`EVAL_CLUSTER_W`,
  `EVAL_GROUP_W`, `EVAL_PACE_W`, the shield table). The distance term is
  still wall-blind (ring steps to the position that *could* look at Jack's
  tile).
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