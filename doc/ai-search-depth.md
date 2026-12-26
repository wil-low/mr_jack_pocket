# AI search depth through one whole turn

Worked analysis of what the search does during a single turn, for the scenario
"AI plays Mr Jack against a random dummy rival" with the four up faces
**Alibi, Watson, Exchange, Rotation**. Code-only derivation (no instrumentation
was added); every number below is either exact combinatorics over the code in
`core.cpp` or an anchor from measurements already in this repo.

**Design note (V2, implemented 2026-12-19):** the appeal is **not a ply**. The
shipped game makes no claim decision there (`startAppeal` takes
`isJackVisible` — always truthful), so the appeal is a forced transition that
*ends the line*: the moment the 4th token is consumed it is applied to the
child (`aiLeafScore`) and the post-appeal position is scored — terminal check
first (rules §7 judges the goals after the appeal) — never searched further.
This section describes the post-V2 search; the pre-V2 numbers that changed
are flagged.

## Scenario setup

- **Tokens up:** Alibi (1 move), Watson (2 moves), Exchange (36 slot pairs),
  Rotation (9 slots × 3 turns = 27, `rotatedSlot` empty at turn start) →
  **66 legal moves** at a 4-face node. (`AI_MAX_MOVES = 67` in core.cpp is the
  worst up-set overall — one face different from this one.)
- **Turn anatomy** (`currentPicker`, rules §5): 4 picks in the order
  *starter, other, other, starter*, then the Appeal. Even turn = Jack starts
  (**J, I, I, J** + appeal); odd turn = the Investigator starts
  (**I, J, I, J** + appeal). Any face-up token may be played by either player —
  `isLegalMoveDecoded` checks only face-up + unconsumed, Joker-pass-is-Jack's,
  and the same-tile rotation ban; there is no per-player token ownership.
- **The dummy:** level 0 → `aiChooseMove` picks uniformly among the enumerated
  legal moves via `nextRandom`. **Zero search, zero tree nodes** for every dummy
  pick. Inside the AI's tree, however, the dummy's picks are modeled as a
  **perfect minimizer** (minimax), not random — see § Caveats.
- **Depth budget:** shipping `AI_LEVEL 4` (mjp.ino) → `depth = 4`
  (`AI_MAX_DEPTH` is 6). One ply = one pick; the appeal is a forced transition,
  not a ply. Horizon children *and* completed-turn children are scored inline
  by `aiLeafScore` (no extra recursion frame).

## Turn timeline — who decides what

| Event | Real game | Inside Jack's search tree |
|---|---|---|
| Jack's pick | `aiChooseMove`, depth-4 alpha-beta, one action chosen | max node: enumerate in fixed order (MoveX, Joker, Rotation, Exchange, Alibi), fold alpha in place, cutoff stops enumeration |
| Dummy's pick ×2 | uniform random, no search | **min nodes** — the tree assumes the dummy plays optimally against Jack |
| Jack's last pick | depth-4 alpha-beta again | max node |
| Appeal | `startAppeal`: claim = `isJackVisible` — **always truthful, no choice** (mjp.ino) | **forced truthful transition, not a node and not a ply**: applied to the child the moment the 4th token is consumed; the post-appeal position is scored (terminal check first) and the line ends — nothing is searched past it |

Leaf scores (Jack's seat, `peek = true`): terminal → ±(10000 − ply),
ply-adjusted so faster wins score better; otherwise `aiEvaluate` = convex
suspect shield (`EVAL_SUSPECT_SHIELD`) + 89/hourglass (+ pacing bonus when
≥ 4) + 2 · (detective ring steps to Jack's LOS views) − 19 · min(k, n−k)
exposure − 3 · detective grouping (the shipped `EVAL_DEF_*` weights,
re-tuned 2026-12-23), reading the **true** `jackIdentity` and
hourglass total. For completed-turn children the leaf is the **post-appeal**
position: flips, the +1 turn token (when the truthful claim is not-visible)
and the turn advance are all in the evaluated state. Root ties break through
`nextRandom`.

## Node counts per ply — Jack's two searches

Unpruned upper bounds, exact combinatorics: depth 4 expands 3 plies and scores
the 4th inline; faces are consumed one per ply, so leaves = products of move
counts over consumption orders. A completed-turn child is scored inline
(appeal applied), so a turn-completing move never spawns a deeper node.

### Jack's pick 1 (even turn; 66 root moves)

Tree = picks 1–4 of this turn; leaves are scored **post-appeal** (V2).

| Search ply | Node | Nodes | Branching |
|---|---|---|---|
| 1 | Jack's pick (root loop) | 66 (+66 ordering scores) | 66 |
| 2 | dummy's pick | 66 | 30–65 (avg ~35) |
| 3 | dummy's pick | 2,326 | 3–63 |
| 4 | Jack's pick → inline post-appeal eval | **46,656 leaves** | 1–36 |
| **Total** | | **≈ 49,100** | |

Same shape and size as pre-V2 — but every leaf now sees the appeal's flips
and hourglass, which pre-V2 leaves missed entirely (the appeal was out of
reach at ply 5). Symmetry note: each root face contributes exactly 11,664
leaves (6 orderings × product of the other three move counts; e.g. Exchange
roots: 36 × 324). Exchange dominates the branching — 36 of 66 moves — which
is exactly why root ordering + the width-2 root window exist.

### Jack's pick 4 (even turn; last face F)

Tree = pick 4 only: the root move completes the turn, so each root move is
scored inline (appeal applied) and the line ends.

- **|F| leaves** (1 / 2 / 27 / 36 for Alibi / Watson / Rotation / Exchange
  last), plus |F| ordering scores. Pre-V2 this tree was the most expensive
  pick of the turn (appeal as ply 2, then two plies into the next turn:
  ≈ 150k–314k unpruned); V2 collapses it to a single ply. The cross-turn
  lookahead it gave up searched a **phantom** next turn anyway (the appeal's
  token throw is one arbitrary `nextRandom` outcome per branch), and the
  post-appeal eval still carries the hourglass total, the turn count (pacing
  term), the flips and the §8 continuation state.

### Odd-turn variant

- Jack's pick 2 (3 faces left): ≈ 14k nodes unpruned (11,664 leaves, now
  post-appeal).
- Jack's pick 3 (2 faces left): **b1 × b2 ≈ 1.9k leaves** for
  {Exchange, Rotation} (36 × 27 + 27 × 36) — the appeal ends the line at
  ply 2. Pre-V2 this was ≈ 190k–260k unpruned (appeal + next-turn lookahead).

## What pruning does to these numbers

Mechanisms in code:

1. `aiOrderRootMoves` — one static child score per root move, best-first
   (depth > 1 only); completed-turn root moves are scored with the appeal
   applied, so ordering stays consistent with the leaf scores.
2. Root loop searches children in a **(best−1, best+1) window**, fail-soft,
   re-searching full-window only on strict improvement (improving moves are
   searched **twice**).
3. Classic alpha-beta inside with early cutoff (`aiSearchBranch` folds
   alpha/beta in place; a cutoff stops the enumeration).
4. Terminal cutoffs (`gameFinished` at every `aiSearch` entry, and after the
   appeal inside `aiLeafScore`).

Anchors from measurements already in this repo — **all pre-V2**:

- Depth 2 (handoff §3, AI {2,2}, 219 picks): biggest pick measured **2,523
  nodes** vs ≈ 4.2k unpruned (~1.7× on the worst pick; mean 385–523 across all
  pick positions).
- LEVEL=4 (mjp.ino comment): per-pick search **2,312 ms mean / 6,781 ms max**.

So realistically expect roughly **5k–25k nodes for pick 1** and the worst
late pick somewhere in the **tens of thousands** after pruning — and V2 makes
the late picks far cheaper than those anchors suggest (they collapse to one
ply). The exact factor is not derivable from code alone — Exchange-heavy
branching clusters eval scores near the window bounds, which weakens cutoffs.
Every 1,024 branch visits (`AI_YIELD_NODES`) and every root move yields a UI
frame, so `tools/mjp_serial_analyze.py`'s per-pick `SEARCH ms` / frames are
the observable proxy. Re-measure after V2 (the 6.8 s max was an
appeal-spanning pick; those are now single-ply).

## Caveats — model vs. actual play

1. **Minimax vs. random dummy (still open):** the depth-4 tree defends
   against optimal dummy moves the random dummy will never make.
   Strength-vs-baseline mismatch, by design.
2. ~~**Appeal-claim mismatch**~~ — **resolved by V2:** the tree no longer
   lets Jack choose his claim; the forced truthful transition is exactly what
   the game plays. Jack's leaf evaluation of end-of-turn positions is honest
   (no phantom +1 hourglass from a not-visible claim he'd be forced not to
   make when he's in LOS).
3. ~~**Depth-4 blind spot**~~ — **resolved by V2:** every leaf that consumes
   the 4th token is evaluated post-appeal, wherever it falls in the tree.
   Early picks now see the flips and the turn token.
4. ~~**RNG inside the tree**~~ — **defused for scoring by V2:** the line ends
   at the appeal, so the appeal's token throw is never searched; the
   heuristic eval ignores token faces, so the arbitrary per-branch throw
   outcome cannot move a leaf score. It would resurface under a V1-style
   continuation into the next turn.

## V3 proposal (considered 2026-12-19, NOT implemented): pair-window search

**Idea.** Extend the search window from the current turn (4 picks) to the
full odd+even pair (8 picks), cutoff after the even turn: the appeal no
longer ends the line and a pick may spend plies past the turn boundary.
Level 4 still means 4 *picks* deep (the appeal stays free, not a ply), so
the window changes *where* plies may go, not how many.

**Why the in-tree RNG is not a problem under this window.** The only
appeal the window searches past is the odd→even one — a new even turn is a
deterministic flip (`appealForWitnesses`: `if (state->turn & 1)` throw,
else `tokenUp ^= 0xF`). The random throw (even→odd) lands exactly on the
cutoff: it is applied only at line-ending leaves, nothing is enumerated
past it (`forEachLegalAction` is the only place the search reads `tokenUp`),
and `aiEvaluate` has zero `tokenUp` references — the throw outcome cannot
move a leaf score and the `rng` advance dies with the child snapshot.
Root tie-breaks run after the search on the real state. Caveat: this holds
*only because* the window never searches past an even-turn completion;
extend it one pick further and the throw re-enters the tree as a
per-branch divergence deciding the next turn's legal moves. Even-turn roots
never cross (their next turn is odd).

**Why node counts are NOT stable — the crossing reset.** "4 picks deep at
picks 1–5, less at 6–8" is true only for picks 1 and 5. Today's ≈49k
four-ply tree is small *because* branching shrinks as tokens are consumed
(66 → ~35 → ~35 → ~20 avg). Crossing into the even turn resets the
shrinkage: the flip leaves 4 unconsumed tokens, so `forEachLegalAction`
enumerates the full ~66 moves again and the crossing plies carry that
branching. With N = N_inturn(k) × B_even(c) (k = in-turn plies, c =
crossing plies), unpruned upper bounds:

| Root pick | Today (V2) | Pair window, depth 4 | Factor |
|---|---|---|---|
| 1 | ≈49k | ≈49k | 1× |
| 2 | ≈14k | ≈780k–920k | ~55× |
| 3 | ≈1.9k | ≈4.4M | ~2300× |
| 4 | 36 | up to ≈2.9M | ~80,000× |

At the measured ~10–20k nodes/s (LEVEL=4 anchors: 2.3 s mean / 6.8 s max,
pruning ~1.7–5×), pick 4 lands around 30–170 s per pick — the stall problem
`ai-turn-stalls-handoff.md` marks resolved would return.

**Budget rule (worked out, not shipped).** To keep every pick ≤ B (unpruned):
`D(p) = min(L, k) + c_max`, where `c_max` is the largest c with
`N_inturn(k) × B_even(c) ≤ B`, `c_max = 0` for even-turn roots, and crossing
is confined to the following even turn. Cost tables (worst case):
N_inturn — k=4: 49.1k; k=3: 14k; k=2: 1.9k; k=1: 36. B_even — c=1: ~66
(worst 67); c=2: ~2.3k; c=3: ~81k; c=4: ~1.6M. At B = 50k, level 4 the
solved rule is:

| Pick | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| D | 4 | 3 | 2 | **2** | 4 | 3 | 2 | 1 |
| split | 4 in | 3 in | 2 in | **1 in + 1 cross** | 4 in | 3 in | 2 in | 1 in |
| nodes | 49.1k | 14k | 2k | **2.4k** | 49.1k | 14k | 2k | 36 |

i.e. picks 1–3 and 5–8 are today's V2 trees exactly; the 50k budget funds a
crossing ply only at k=1 (needs N_inturn ≤ B/67 ≈ 750), so the only change
is that pick 4 sees one ply into the next turn. Budget-vs-benefit: ~170k
adds pick 3 × 1 (≈130–165k, ~3–10 s that pick after pruning); ~1M adds
pick 2 × 1 (≈780–920k, ~10–50 s — likely too slow); crossing beyond one
ply never fits (pick 3 × 2 ≈ 4.4M, pick 2 × 2 ≈ 27M).

**Implementation shape if revisited.** `aiChooseMove` computes k from
`tokensUsed` and passes `D = k + c_max` as the single recursion depth; the
`aiSearchBranch`/root-loop route for `child.tokensUsed == 0xF` applies
`appealForWitnesses` once, then recurses when `ply + 1 < D` else scores
(terminal check first; the appealed state has `tokensUsed == 0`, so
`aiLeafScore`'s existing guard will not re-apply). Host tests count nodes
per pick position and assert ≤ B; SP probe re-run for headroom.

**Decision (2026-12-19): not implemented.** At a 50k budget the window is
nearly a no-op vs V2 (only pick 4 gains a crossing ply), and the budgets
that would make it meaningful (~170k–1M) push late picks into multi-second
search on AVR. Revisit only with a cheaper cost model (e.g. pruning-aware
crossing) or a larger time budget.

## Pick-order collapse proposal (considered 2026-12-19, NOT implemented): ascending token order for the same-player pair

**Idea.** Each turn the second player makes two consecutive picks (picks 2
& 3 of 4; rules §5.1/§5.2 state "order does not matter" for exactly these
two). The search explores both orders as separate branches. Because the
order cannot change the outcome, the tree can collapse them to a single
canonical order — ascending token index — turning that two-ply window's
ordered pairs into unordered pairs (roughly halving its branching).

**Soundness — boards.** Every action pair reachable at picks 2 & 3 either
commutes or is covered by a complementary target:
- two Rotations: distinct tiles (the §5.3 same-tile ban), commute; the
  first-slot field may differ by order but is inert after both tokens are
  spent.
- Rotation + Exchange: the only pair that does NOT commute when they share
  a tile (rotate-then-swap ≠ swap-then-rotate). But every descending board
  is hit by an ascending pair with a complementary rotation target — from
  wallDirs (0,2), `Rotation(0,+1) → Exchange(0,1)` and
  `Exchange(0,1) → Rotation(1,+1)` both reach `(2,1)`; symmetrically
  `(3,0)`.
- everything else commutes: detective moves (MoveX/Joker) are additive
  mod 12; Alibi targets the drawn suspect by identity so its flip rides
  through an Exchange; Rotation+Alibi touch disjoint fields.

**Soundness — `rotatedSlot` is inert here.** The field only does anything
for the §5.3 same-tile ban, which needs two Rotations. `TOKEN_PAIRING`
(progmem.h) puts Rotation on token 2 side A and Exchange on token 2 side B
— the same token — so a token shows Rotation *or* Exchange, never both.
Two Rotations up forces token 2 onto its Rotation face, putting Exchange
down: **2 Rotations ⟹ no Exchange**, and **Exchange ⟹ at most 1 Rotation**
(only token 3 can supply it). In the Rotation+Exchange case there is exactly
one Rotation; once applied its token is consumed and no further Rotation is
ever enumerated, so the field is never read again. `aiEvaluate` never
reads `rotatedSlot` (the only AI-side reader is `forEachLegalAction`,
ai.cpp:411, move generation). The field cannot diverge in any way that
changes a legal-move set.

**Verdict.** Ascending token order for the same-player pair is sound; the
tree shrinks.

**Open if revisited.** (1) apply at every minimax node where the same
player picks twice (root `aiChooseMove` + inside `aiSearch`) or only at the
root; (2) a host A/B of minimax value + root move with vs. without the
restriction as a regression check before wiring it in.

**Decision (2026-12-19): NOT implemented** — recorded only, per user
instruction.

## Change history

- **2026-12-19 — V2 implemented** (core.cpp/core.h): appeal demoted from
  max-node-over-claims to a forced truthful transition ending the line.
  `aiLeafScore` takes `GameState &` and applies the appeal when
  `tokensUsed == 0xF`; `aiSearchBranch` and the `aiChooseMove` root
  loop route completed-turn children there instead of recursing; the appeal
  node block in `aiSearch` is gone (aiSearch never sees
  `tokensUsed == 0xF`). Resolves caveats 2 and 3, defuses 4 for
  scoring, removes the 2× claim branching and the appeal node's `GameState`
  child buffer from the recursion frame. Stack headroom at LEVEL=4 should be
  re-measured (SP=1 sim + analyzer) — the appeal call moved onto the
  deepest path, though the yield-callback chain (the probe's deepest point)
  does not go through `aiLeafScore`.
- **2026-12-19 — V3 pair-window proposal considered, NOT implemented** (see
  section above): window extended to the odd+even pair with cutoff after the
  even turn; in-tree RNG ruled out (crossed appeal is the deterministic flip,
  the throw lands on the cutoff); crossing-reset blow-up at picks 2–4
  (~55×–80,000×) and the 50k-budget depth rule (`D = min(L,k) + c_max`)
  recorded; deferred.
- **2026-12-19 — pick-order collapse proposal considered, NOT implemented**
  (see section above): collapse picks 2 & 3 (the second player's two
  consecutive picks) to ascending token order; verified sound — boards
  covered by complementary rotation targets, and `rotatedSlot` inert
  because `TOKEN_PAIRING` makes two-Rotations and Exchange mutually
  exclusive; recorded only, not implemented.- **2026-12-22 — V2.1 no-peek appeal fix** (`bc4061a`): `aiLeafScore`
  applied the forced truthful appeal with `isJackVisible`
  unconditionally — the Investigator's leaves evaluated appeal flips
  that encoded Mr Jack's real slot (no-peek leak; probe:
  public-identical states with different hidden identities chose
  different moves). Mr Jack's tree keeps the omniscient claim; the
  Investigator's resolves it expected-case (`aiLeafAppealExpected`):
  the two possible claim outcomes (visible: flip ¬LOS, no token;
  not-visible: flip LOS, token to Jack), each scored terminal-then-
  eval, weighted by the face-up-suspect count on each LOS side — the
  same uniform prior `aiEvaluateExpected` uses. Appeal stays out of
  the ply structure (V2 unchanged); the branch copies ride a new
  `noinline` helper frame below `aiLeafScore` (one `GameState`, stack
  re-measure pending). Terminal checks keep the true hourglass total:
  the count becomes public at six (user decision 2026-12-22). Matrix:
  Investigator ladder −20% wins (the leak's inflation), Jack's seat
  flat, mirrors rebalanced (doc/ai-matrix-results.md).
