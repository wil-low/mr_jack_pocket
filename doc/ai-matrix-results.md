# AI matrix results log

Append-only record of AI strength measurements. One entry per run, newest
at the bottom. Every entry records the **commit hash(es)** of the code under
test, the tool and command, the game count and seed range, and the full
result table — so any future run can be compared against it. The matrix tool
is `tests/ai_matrix.cpp` (`usage: ai_matrix <aiLevel> <oppLevel> <games>
[swap] [seedBase] [minWins] [maxWins]`; seat: swap=1 → AI plays Mr. Jack).
For A/B runs, build one binary per tree (extract the baseline with
`git show <hash>:src/gamebuino/mjp/core.cpp`, copy the unmodified `progmem.h`
alongside, compile `ai_matrix.cpp` against each) and play identical cells and
seeds on both. Threshold-guarded regression runs go through `tests/run.sh`.

---

## 2026-12-19 — V2 A/B: appeal-as-ply → forced truthful transition

**Code:** `d3e600c` (pre-V2 baseline) vs `2ffefe3` (V2). Identical
`ai_matrix.cpp`, `-O2` host builds. V2 demotes the appeal from a
max-node-over-claims to a forced truthful transition ending the line (see
`doc/ai-search-depth.md`).

**Runs:** 14 matchups × 2 seats × 2 batches — 200 games seeds 1000–1199 and
300 games seeds 5000–5299 — 500 games per cell per version. Timeouts: 0 in
every cell, both versions.

### Win rates (wins / 500, percentage)

Against the random baseline (level 0):

| Cell | pre-V2 | V2 | Δ |
|------|--------|----|---|
| L1 vs L0, Investigator | 476 (95.2%) | 484 (96.8%) | +8 |
| L1 vs L0, MrJack | 328 (65.6%) | 350 (70.0%) | +22 |
| L2 vs L0, Investigator | 484 (96.8%) | 494 (98.8%) | +10 |
| L2 vs L0, MrJack | 334 (66.8%) | 427 (85.4%) | **+93** |
| L3 vs L0, Investigator | 492 (98.4%) | 498 (99.6%) | +6 |
| L3 vs L0, MrJack | 386 (77.2%) | 477 (95.4%) | **+91** |
| L4 vs L0, Investigator | 495 (99.0%) | 500 (100%) | +5 |
| L4 vs L0, MrJack | 386 (77.2%) | 495 (99.0%) | **+109** |

Ladders:

| Cell | pre-V2 | V2 | Δ |
|------|--------|----|---|
| L2 vs L1, Investigator | 409 (81.8%) | 448 (89.6%) | +39 |
| L2 vs L1, MrJack | 264 (52.8%) | 355 (71.0%) | +91 |
| L3 vs L1, Investigator | 455 (91.0%) | 493 (98.6%) | +38 |
| L3 vs L1, MrJack | 330 (66.0%) | 440 (88.0%) | +110 |
| L4 vs L1, Investigator | 461 (92.2%) | 494 (98.8%) | +33 |
| L4 vs L1, MrJack | 349 (69.8%) | 472 (94.4%) | +123 |
| L3 vs L2, Investigator | 423 (84.6%) | 462 (92.4%) | +39 |
| L3 vs L2, MrJack | 224 (44.8%) | 258 (51.6%) | +34 |
| L4 vs L2, Investigator | 446 (89.2%) | 473 (94.6%) | +27 |
| L4 vs L2, MrJack | 268 (53.6%) | 375 (75.0%) | +107 |
| L4 vs L3, Investigator | 396 (79.2%) | 459 (91.8%) | +63 |
| L4 vs L3, MrJack | 179 (35.8%) | 338 (67.6%) | **+159** |

Mirrors (Investigator-seat wins of 500 — the seat-share reading of the same
games):

| Cell | pre-V2 | V2 | Δ |
|------|--------|----|---|
| L1 vs L1 | 274 (54.8%) | 283 (56.6%) | +9 (noise) |
| L2 vs L2 | 349 (69.8%) | 335 (67.0%) | −14 (noise) |
| L3 vs L3 | 350 (70.0%) | 390 (78.0%) | +40 (widens, ~2.6σ) |
| L4 vs L4 | 375 (75.0%) | 300 (60.0%) | −75 (shrinks, ~4.8σ) |

σ ≈ 11 per 500-game cell; the MrJack-seat gaps are 8–15σ (decisive). Mirror
movements are consistent across both seed batches but the mechanism is
unclear — treat per-level mirror bias as unstable.

### Wall time (ms per cell, batch1 200g → batch2 300g; pre-V2 → V2)

Expensive cells only; the pattern holds for the cheap ones:

| Cell | batch 1 | batch 2 |
|------|---------|---------|
| L4 vs L0, Investigator | 367 → 226 (−38%) | 554 → 336 (−39%) |
| L4 vs L0, MrJack | 292 → 267 (−9%) | 408 → 368 (−10%) |
| L4 vs L1, Investigator | 482 → 256 (−47%) | 648 → 372 (−43%) |
| L4 vs L1, MrJack | 400 → 334 (−17%) | 551 → 458 (−17%) |
| L4 vs L2, Investigator | 419 → 297 (−29%) | 643 → 431 (−33%) |
| L4 vs L2, MrJack | 360 → 449 (+25%) | 531 → 602 (+13%) |
| L4 vs L3, Investigator | 522 → 368 (−30%) | 782 → 608 (−22%) |
| L4 vs L3, MrJack | 503 → 567 (+13%) | 787 → 907 (+15%) |
| L4 vs L4, Investigator | 691 → 740 (+7%) | 979 → 1062 (+8%) |
| L3 vs L3, Investigator | 328 → 280 (−15%) | 473 → 442 (−7%) |

V2 is faster on most cells (Investigator seats and vs-weak opponents:
−10% to −43%; appeal-spanning picks collapsed to one ply). A few
both-sides-deep cells are 5–25% slower (changed game trajectories +
per-leaf appeal work). Wall time across diverging trajectories is
confounded — per-pick device times still need the `SP=1` sim re-measure.

### Reading

MrJack's seat improves everywhere (vs random 66–77% → 70–99%; ladders up
sharply, L4 vs L3 36% → 68%). Investigator seat gains modestly. Mechanism:
the tree no longer values lines by a claim Jack cannot make, early-pick
leaves see the appeal's flips and turn token, and the phantom next-turn
lookahead (one arbitrary `nextRandom` throw per branch) is gone.

### Verification

`tests/run.sh` on `2ffefe3`: exit 0 — 3,247 checks, 0 failures, all 22
threshold cells pass (thresholds are pre-V2 guards; the `# observed`
comments in `run.sh` are pre-V2 snapshots).

---

## 2026-12-19 — CEM eval-weight tuning (track 1 of the ML assessment)

**Code:** `966e287` (baseline weights: hourglassW 60, distW 8, clusterW
15, groupW 5, paceW 3) vs `da8a4f1` (tuned: 77 / 1 / 14 / 5 / 7). Both
sides played by the same binary — `tests/ai_tune.cpp` (MJP_EVAL_TUNABLE
build) swaps `g_evalTuning` per seat, so every game is a true
candidate-vs-baseline mirror at one level; no NN on device (doc/strategy.md
§ "ML feasibility", track 1).

**Tool:** `tests/tune_weights.py` (CEM, pop 12, elite 3, 15 iters, sampling
seed 12345). Tuning seeds 1000–1127, 256 games/seat; held-out batches
5000+ (512/seat), 9000+ (1024/seat), 20000+ (1024/seat). All level 4 (the
shipped level), both seats, truthful appeal (ai_tune game loop mirrors
ai_matrix). 0 timeouts everywhere.

**Tuning run:** CEM score (candidate W−L summed over seats) 0 → 54,
plateau from iteration 7. Converged elite: hourglassW ≈ 77, distW ≈ 1,
clusterW ≈ 13–14, groupW ≈ 5, paceW ≈ 7. Shipped (rounded):
**77 / 1 / 14 / 5 / 7**; shield table untouched.

**Held-out results (L4 mirror, tuned vs baseline weights):**

| Seed batch | Games | Tuned W−L | Tuned win rate |
|------------|-------|-----------|----------------|
| 5000+      | 1024  | +28       | 51.4%          |
| 9000+      | 2048  | +102      | 52.5%          |
| 20000+     | 2048  | +90       | 52.2%          |
| **pooled** | **5120** | **+220** | **52.1% (z ≈ 3.1)** |

Direction consistent across all three independent batches. (The 20000+
batch also gives the new-weights seat split: Investigator 648 / Mr Jack
376 of 1024 — the known mirror seat bias persists at L4.)

**Transfer to shallower levels** (seeds 5000+, 512 games/seat, tuned vs
baseline wins): L2 508 vs 512, L3 500 vs 512 — neutral. The gains are
depth-4-specific, as expected from weights tuned at that depth; the shipped
game plays level 4, so L4 is the target.

**Findings:**
- `distW` 8 → 1: the detective-proximity "pressure proxy" term is
  near-worthless at L4 — the tuner all but zeroed it (wall-blindness is
  moot at weight 1).
- `paceW` 3 → 7: the early-conversion bonus (hg ≥ 4) was underpriced.
- `hourglassW` 60 → 77: hourglasses carry more relative to the board
  terms than the initial value.
- `clusterW` 15 → 14 (minor); `groupW` unchanged.
- Remaining untuned target: the `EVAL_SUSPECT_SHIELD` table (a second
  pass could tune it through the same harness — the file format already
  carries it).

**run.sh matrix (32 games, seeds 1000+, tuned weights):** all thresholds
pass; observed comments refreshed. Cells re-measured old → new: L1-Inv-vs-L0
29 → 26 (threshold lowered 26 → 23 — the tuned weights target L4 and this
shallow cell moved within noise), L2-Inv-vs-L1 26 → 30, L3-Jack-vs-L2
17 → 14, L4-Jack-vs-L1 16/16 → 16/16. Depth-5 smoke: 5/8 → 8/8 (L5-Jack
vs L1).

### Verification

`tests/run.sh` on `da8a4f1`: exit 0 — 3,247 checks, 0 failures, all 22
threshold cells pass. Sketch build (`make all`): 21,902 B flash (67%),
880 B RAM.


---

## 2026-12-19 — A/B: distance term at weight 0 vs 1 (removal test)

**Question:** can `distW` (detective ring-step proximity) be eliminated to
save the per-leaf computation? The CEM run scaled it 8 → 1, so it looked
"effectively off".

**Code:** `da8a4f1` on both sides — candidate weights `77 / 0 / 14 / 5 / 7`
(distW 0) vs the shipped defaults `77 / 1 / 14 / 5 / 7` (distW 1), same
`ai_tune.cpp` candidate-vs-baseline mirror games, level 4, both seats, 0
timeouts.

**Result (candidate = distW 0):**

| Seed batch | Games | W−L |
|------------|-------|-----|
| 5000+      | 1024  | −34 |
| 9000+      | 2048  | −126 |
| 20000+     | 2048  | −106 |
| **pooled** | **5120** | **−266 (z ≈ −3.7)** |

**Verdict: no.** Weight 0 loses to weight 1 consistently across all three
independent batches — the term carries real signal at weight 1 (alpha-beta
flips close decisions on small leaf-score differences). The earlier
"near-worthless / effectively off" reading of the 8 → 1 scaling was an
overclaim; corrected in `doc/strategy.md`.

**If the goal is speed, not removal:** the term's cost is the inner scan
(9 tiles for Jack's slot + 3 detectives × 12 ring positions per eval, ×n
suspect probes in the Investigator's expected-case eval). A precomputed
`minRingSteps[ringPos][slot]` table (12×9 = 108 B PROGMEM) would cut the
scan to 3 table lookups per eval with **bit-identical scores** — no
re-tuning needed, verifiable against the current eval on the host.


---

## 2026-12-19 — aiDistTerm: precomputed MIN_RING_STEPS (speed, identical eval)

**Change:** follow-up to the distance-term A/B above (removal rejected —
the term stays). `aiDistTerm`'s inner scan (9-tile Jack-slot search + 3
detectives × 12 ring positions per eval) is replaced by a precomputed
`MIN_RING_STEPS[ringPos][slot]` PROGMEM table (12×9 = 108 B, derived from
`RING_LOOK_SLOT`; `0xFF` = no ring position looks at the slot, i.e. slot 4
— contributes 0, same as the scan). One table lookup per detective.
Extends ai-performance plan step 5 (which had replaced the per-position
`ringLook` calls with the RING_LOOK tables).

**Verification (bit-identical eval required):**
- `test_ringLookTable` extended: re-derives all 108 entries from
  RING_LOOK_SLOT + the clockwise-step scan; 3,355 checks, 0 failures.
- End-to-end identity: default-vs-default L4 games on seed batches
  1000+/5000+/9000+/20000+ (both seats, 512 games each) + 5 ai_matrix
  cells — pre/post outputs byte-identical.
- Host speed: 2048-game L4 batch 8.66 s → 6.91 s (**−20%**), identical
  results (1175/873). Investigator-side leaves pay it once per suspect
  probe, so the device win should be at least as large.
- `make all`: 21,930 B flash (+28 B net: +108 B table, −80 B scan code),
  880 B RAM (unchanged).

## 2026-12-19 — No-op Exchange + crossing-rotation pruning (threshold matrix + 500-game A/B)

**Change:** `70bf11e` + `20d5033` (base `218f5d7`). `forEachLegalAction`
now skips exchange pairs that leave the board unchanged
(`mjpExchangeNoOp`: Empty-side-up tiles compare wallDir only, hidden
suspect ignored, the crossing never interchangeable) and rotations of
the crossing tile (no wall → nothing visible changes). Both keep a
playability fallback (one no-op pair / the crossing's rotations when
they are the only option). Human UI untouched. Rationale: subtrees
over positions identical to the parent's burn CPU for nothing, and
Exchange (36 pairs) is already the worst branch factor.

**Run:** threshold-guarded matrix via `tests/run.sh` — 32 games per
cell (16 for the L4 ladder, 8 for the depth-5 smoke), seedBase 1000,
both seats. Timeouts: 0 in every cell.

| Cell | previous observed | new observed |
|------|-------------------|--------------|
| L1 vs L0, Investigator | 26/32 | 28/32 |
| L1 vs L0, MrJack | 27/32 | 28/32 |
| L2 vs L0, Investigator | 32/32 | 32/32 |
| L2 vs L0, MrJack | 30/32 | 29/32 |
| L3 vs L0, Investigator | 32/32 | 31/32 |
| L3 vs L0, MrJack | 29/32 | 30/32 |
| L4 vs L0, Investigator | 32/32 | 32/32 |
| L4 vs L0, MrJack | 32/32 | 32/32 |
| L1v1 mirror, Inv seat | 21/32 | 20/32 |
| L2v2 mirror, Inv seat | 23/32 | 27/32 |
| L2v1, Investigator | 30/32 | 31/32 |
| L2v1, MrJack | 24/32 | 25/32 |
| L3v1, Investigator | 32/32 | 32/32 |
| L3v1, MrJack | 28/32 | 29/32 |
| L3v2, Investigator | 29/32 | 30/32 |
| L3v2, MrJack | 14/32 | 14/32 |
| L4v1, both seats | 16/16 | 16/16 |
| L5 vs L1 smoke, both seats | 8/8 | 8/8 |

**Reading:** every cell within noise of the previous run and every
threshold keeps its margin (tightest: L3v0-Inv 31 vs 27, L2v0-Jack 29
vs 24). The 2v2 mirror seat bias moved 23/9 → 27/5 — mirror games are
the same games read from the other seat, and at 32 games the spread is
noise, consistent with the step-16 no-threshold treatment of mirrors.
`tests/run.sh` observed comments refreshed.

### A/B vs the last recorded tree (500 games per cell)

**Code:** `218f5d7` (pre-pruning, the tree behind the previous observed
values) vs `20d5033`. Identical `ai_matrix.cpp` and `core.cpp`/`core.h`
(verified byte-identical), `-O2` host builds, one binary per tree,
same cells and seeds. 20 cells × 500 games (seeds 1000–1499) + the
L5v1 smoke at 64 games. Timeouts: 0 everywhere.

| Cell (seat) | 218f5d7 | 20d5033 | Δ |
|-------------|---------|---------|---|
| L1 vs L0 (Inv) | 479 | 479 | 0 |
| L1 vs L0 (Jack) | 349 | 350 | +1 |
| L2 vs L0 (Inv) | 498 | 493 | −5 |
| L2 vs L0 (Jack) | 454 | 439 | **−15** |
| L3 vs L0 (Inv) | 500 | 496 | −4 |
| L3 vs L0 (Jack) | 471 | 476 | +5 |
| L4 vs L0 (Inv) | 500 | 500 | 0 |
| L4 vs L0 (Jack) | 491 | 493 | +2 |
| L1v1 mirror (Inv seat) | 295 | 295 | 0 |
| L2v2 mirror (Inv seat) | 350 | 354 | +4 |
| L2v1 (Inv) | 455 | 456 | +1 |
| L2v1 (Jack) | 393 | 396 | +3 |
| L3v1 (Inv) | 493 | 494 | +1 |
| L3v1 (Jack) | 455 | 455 | 0 |
| L3v2 (Inv) | 468 | 470 | +2 |
| L3v2 (Jack) | 229 | 234 | +5 |
| L4v1 (Inv) | 498 | 498 | 0 |
| L4v1 (Jack) | 468 | 472 | +4 |
| L5v1 smoke (Inv) | 64/64 | 64/64 | 0 |
| L5v1 smoke (Jack) | 63/64 | 63/64 | 0 |

Totals over the 10,000 played games: 7973 → 7977 wins (Δ +4, z ≈ 0.06)
— strength-neutral, as intended: pruning only drops subtrees whose
board is identical to the parent's, so the search gets cheaper without
changing what the tree can prove, modulo cutoff/tie-break drift.

The single cell beyond 2σ, L2 vs L0 MrJack (−15, ≈2.2σ), was re-run on
a fresh seed batch (500 games, seeds 5000–5499): old 445 / new 442
(Δ −3). Across both batches the cell sits at 899 → 881 of 1000
(z ≈ −1.8 over 20 inspected cells) — chance-level, no action taken.

**Verification:** `make all` clean (22,176 B flash, 880 B RAM);
`tests/run.sh` 3,355 checks, 0 failures. No device/sim timing measured
for this change — the CPU saving is structural (fewer enumerated
children), not yet measured end-to-end.

## NN policy level first measurement (ml-plan step 9, 2026-12-19)

**Code:** `6cdce59` (HEAD; NN wiring from `ee6967f`, weights from
`b926450`). Level 7 = `AI_LEVEL_NN` selectable in `tests/ai_matrix.cpp`
(plain level argument; no driver logic change needed). The weights under
test are the step-5 export trained on the **200-game smoke dataset**
(/tmp only, val_top1 ~0.045) — NOT the real ~10k dataset, which is still
pending. This is the go/no-go measurement against shipped L4 strength
for the smoke weights.

**Run:** `/tmp/mjp_ai_matrix` (-O2 host build via tests/run.sh), 500
games per cell, seeds 1000–1499, both seats; plus the 32-game guard
cells now in run.sh. Timeouts: 0 everywhere (1064 NN games + 160 guard
games, no invalid moves/crashes).

| Cell | NN wins / 500 | Reference (L1 or L4 vs same, 500g, same seeds) |
|------|---------------|------------------------------------------------|
| NN(7) vs L0, Investigator | 356 | L1: 479, L4: 500 |
| NN(7) vs L0, MrJack | 117 | L1: 349, L4: 491 |
| NN(7) vs L4, Investigator | 9 | — |
| NN(7) vs L4, MrJack | 1 | — |

32-game guard cells (seeds 1000.., run.sh, no win thresholds — weights
are retrained every expert-iteration round, mirror treatment):

| Cell | Observed |
|------|----------|
| NN vs L0, Inv | 19/32 |
| NN vs L0, Jack | 7/32 |
| NN vs L4, Inv | 0/32 |
| NN vs L4, Jack | 0/32 |
| NNvNN mirror, Inv seat | 24/8 |

**Reading:** NO-GO for the smoke weights vs L4 — 10 wins / 1000 games
(1%), far below the 2σ-noise band of any plausible strength; the net
also loses to the random baseline on the MrJack seat (117/500 = 23%,
vs ~50% expected from a coin flip) while beating it on the Investigator
seat (356/500 = 71%). Both facts are consistent with a 200-game
training set (val_top1 4.5%, ≈ chance+ε): the net has barely learned
beyond the seat's structural bias, and its MrJack-seat play is worse
than random. The wiring itself is validated (step 7 host tests + zero
invalid-move/timeouts across ~1200 games here). Next: real ~10k-game
dataset + retrain (steps 10–11 prereqs), then re-measure this matrix —
the guard cells above are the re-measurement harness.

**Verification:** `make all` clean (29,118 B flash, 1,114 B RAM);
`tests/run.sh` 3,580 + 307 + 6,895 checks, 0 failures; NN guard cells
pass (termination/no-crash only). Device: user ran AIBATTLE LEVEL=7 —
works (functional pass; step 8 headroom/timing unmeasured, skipped).

## Real-dataset retrain (4f714ba) — go/no-go re-measurement

**Code under test:** 4f714ba (weights from /tmp/nn_real10k_300.pt:
10k-game teacher self-play dataset, seeds 1000000.., 198424 rows, 300
epochs batch 256 lr 1e-3 CPU; val_top1 0.061 / top3 0.146 on 1000
held-out games; per-tensor int8 export, degradation 0.057 -> 0.056).
Opponents: L0 / L4 at the same commits (core unchanged since 6cdce59
apart from weights/tables).

**Run:** `/tmp/mjp_ai_matrix`, 500 games per cell, seeds 1000-1499,
both seats. Timeouts/invalid moves: 0 (~2064 games).

| Cell | NN wins / 500 | Smoke weights (4ad3ced, same seeds) |
|------|---------------|-------------------------------------|
| NN(7) vs L0, Investigator | 374 | 356 |
| NN(7) vs L0, MrJack | 135 | 117 |
| NN(7) vs L4, Investigator | 9 | 9 |
| NN(7) vs L4, MrJack | 0 | 1 |

32-game guard cells (run.sh, updated observations): NNvL0 24/8, NNvL4
1/0 + 0/32, mirror 23/9.

**Reading:** still NO-GO vs L4 (9/1000) — 10x the training data moved
val_top1 only 4.5% -> 6.1% and strength barely (MrJack-seat vs random
27% remains below chance). Consistent with the variant-A capacity/
label-entropy ceiling noted in doc/ml-plan.md: expert iteration (step
11) is the improvement path, not more teacher data. Wiring remains
validated (zero invalid moves/timeouts).

**Verification:** `make all` clean (28,888 B flash, 1,114 B RAM);
run.sh 3,580 + 307 + 6,656 checks, 0 failures.

## Expert iteration round 1 (e994746 + b7fa1d7) — go/no-go re-measurement

**Code under test:** e994746 (expert-iteration dataset mode) + b7fa1d7
(weights from /tmp/nn_expert_r1.pt: EXPERT dataset — the NN policy level
plays both sides, depth-4 teacher labels every pick; 10k games, seeds
2000000.., 182121 rows; 300 epochs batch 256 lr 1e-3 GPU; val_top1
0.138 / top3 0.287 on 1000 held-out games; per-tensor int8 export,
degradation 0.134 -> 0.134, drop 0.000). Opponents: L0 / L4 at the same
commits (core unchanged since e994746 apart from weights/tables).

**Run:** `/tmp/mjp_ai_matrix`, 500 games per cell, seeds 1000-1499,
both seats. Timeouts/invalid moves: 0 (2000 games).

| Cell | NN wins / 500 | Real-dataset weights (4f714ba, same seeds) |
|------|---------------|---------------------------------------------|
| NN(7) vs L0, Investigator | 397 | 374 |
| NN(7) vs L0, MrJack | 152 | 135 |
| NN(7) vs L4, Investigator | 10 | 9 |
| NN(7) vs L4, MrJack | 2 | 0 |

32-game guard cells (run.sh, updated observations): NNvL0 26/32 + 13/32,
NNvL4 0/32 + 0/32, mirror 19/13.

**Reading:** still NO-GO vs L4 (12/1000 vs 9/1000 — noise-level change),
but expert-iteration round 1 clearly improved the policy: val_top1
0.061 -> 0.138 (2.2x) on the net's own play distribution, NNvL0
Investigator 74.8% -> 79.4%, MrJack 27% -> 30.4% (still below the 50%
random baseline on that seat). No metric regressed — per step 11 the
loop continues (round 2 dataset generated from the round-1 net).

**Verification:** `make all` clean (28,892 B flash, 1,114 B RAM);
run.sh 3,580 + 307 + 6,660 checks, 0 failures.

## Expert iteration round 2 (nn_expert_r2.pt) — REGRESSION, loop stopped

**Code under test:** round-2 export from /tmp/nn_expert_r2.pt (expert
dataset round 2: the ROUND-1 net plays both sides, teacher labels every
pick; 10k games, seeds 3000000.., 183923 rows; 300 epochs batch 256 lr
1e-3 GPU; val_top1 0.076 / top3 0.229 on its own holdout; per-tensor
int8 export, drop 0.002). NOT adopted — tree reverted to the round-1
weights (b7fa1d7), which remain the best policy net.

**Comparable evidence** (same seeds/opponents as the round-1 entry; the
val numbers sit on different holdout distributions, so the guard cells
carry the decision):

| Metric | Round 1 (b7fa1d7, adopted) | Round 2 (rejected) |
|--------|---------------------------|--------------------|
| val_top1 / top3 (own holdout) | 0.138 / 0.287 | 0.076 / 0.229 (peak ~0.081) |
| final train_loss | 1.85 | 1.94 |
| NNvL0 32g, Inv + Jack (seeds 1000+) | 26 + 13 = 39/64 | 23 + 11 = 34/64 |
| NNvL4 32g (seeds 1000+) | 0 + 0 | 0 + 0 |
| NNvNN mirror 32g | 19/13 | 19/13 |

**Reading:** regression on both comparable metrics — the step-11 stop
rule fires ("stop when a round regresses"). Expert iteration concludes
with the round-1 weights. Interpretation: teacher labels on the weak
round-1 net's own trajectories are HARDER to fit (train_loss rose), i.e.
the weak student's state distribution adds label entropy rather than
signal; the remaining gap to L4 (12/1000) is not closed by more
expert-iteration data at this scale. No 500-game go/no-go was run for
round 2 — the regression is established on the comparable metrics above.

**Verification:** reverted tree builds clean (28,892 B flash, 1,114 B
RAM); run.sh green 3,580 + 307 + 6,660 checks, NN guard cells reproduce
the round-1 observations (26/13, 0/0, 19/13).

## 2026-12-19 — AI hot-path speed: divmod-free ringGap, shift-free LOS/exposure, jackSlot hoist (speed, identical eval)

**Code:** `9f25f1e` (base `424dfbc`). Three device-side speedups found by
disassembling the `-Os -flto` sketch ELF — the host `-O2` gprof had been
hiding them (x86 strength-reduces the constant division; variable shifts
are one x86 instruction but a loop of adds on AVR):

1. `ringGap`'s `% RING_POSITIONS` -> compare/subtract (`d = b+12-a`;
   one conditional subtract; `min(d, 12-d)`). `-Os` compiled the modulo
   to `__divmodhi4` calls — 2 software 16-bit divisions per `ringGap`,
   6 per `aiGroupTerm`, i.e. per leaf eval. Bit-identical for all 144
   ring-position pairs (checked exhaustively).
2. Variable shifts out of the hottest path: `detectiveLos`'s `1u << slot`
   / `1u << (dir^2)` -> new `SLOT_BIT[9]` PROGMEM table (18 B; host
   `pgm_read_word` fallback added to progmem.h); `aiExposureTerm`'s two
   `1u << s` loops -> running bit variable.
3. `aiDistTerm` split into `aiDistTermSlot(state, jackSlot)` + a scan
   wrapper; `aiEvaluateExpected`'s probe loop passes its loop variable
   (the face-up board view is public — no-peek, plan step 15, unaffected:
   the loop already read `board[s].suspect`, and suspect ids are unique
   on the board), skipping the 9-tile scan per suspect probe. Mr Jack's
   tree and the test hook keep the scan wrapper.

The eval chain (`aiEvaluateCore`/`aiEvaluate`/`aiEvaluateExpected`/
`aiLeafScore`) stays `noinline` — stack budget (W1); no new frames in
the recursion path.

**Run:** `tests/ai_matrix.cpp`, one binary per tree, same flags
(`-O2 -DMJP_NN`). Identity: all 27 run.sh cells + L4 mirror batches on
seed bases 1000/5000/9000/20000 (512 games each, both seats, 4096 games
total) — pre/post outputs byte-identical. Speed: 2048-game L4 mirror,
seeds 1000+, same binary pair.

| measurement | old (`424dfbc`) | new (`9f25f1e`) |
|---|---|---|
| 2048-game L4 batch wall | 6.390 s | 5.983 s (**−6.4%**) |
| 2048-game L4 batch result | 1267/781 | 1267/781 (identical) |
| L4 mirror batches, 4 seed bases × 2 seats (4096 g) | — | byte-identical |
| run.sh cells (27) | observed values | all reproduced, thresholds keep margin |
| host gprof level-2 mirror, 20k games | `aiGroupTerm` 6.31% self, `aiDistTerm` 15.32% self (174M calls) | `aiGroupTerm` 2.40% self; `aiDistTerm` inlined into the eval chain (no separate symbol) |
| device disasm `aiGroupTerm` | 2 `call __divmodhi4` sites | 0 |
| device disasm `visibleSuspects`/`aiExposureTerm` | shift-add loops | `lpm` SLOT_BIT reads / running bit, 0 shift loops |

**Reading:** speed-only change — eval is bit-identical (the strict
identity check above), so strength is unchanged by construction; the
host wall-clock gain (−6.4%) understates the device gain, where the
divmod calls and shift loops cost far more per eval than on x86. No
outlier cells (nothing moved).

**Verification:** `make all` 21,352 B flash (+22 B: +18 B SLOT_BIT table,
net +4 B code), 880 B RAM (unchanged); `tests/run.sh` green — 3,580 +
307 + 6,660 checks, 0 failures. Not measured: device/sim timing and the
SP=1 stack probe (ai-performance plan step 7 — device pass pending).

**Follow-up candidates (not done — need new profile evidence):** the
remaining variable shifts inlined into `visibleSuspects` — `edgeOpenDir`'s
`1u << dir` / `1u << (dir^2)` and `tileStreetMask`'s `1u << wallDir`
(all range 0..3, short loops); `tokenFace`'s `tokenUp >> slot` and
`forEachLegalAction`'s `tokensUsed >> t` (range 0..3). The host profile
cannot price AVR shift loops; a device-side measurement (SERIAL logs)
would decide whether a table pass is worth it.

## 2026-12-22 — No-peek appeal fix: expected-case appeal for the Investigator tree (bc4061a)

**Code:** `bc4061a` (base `a09ef47`). User-reported suspicion confirmed:
`aiLeafScore` applied the forced truthful appeal (V2) with
`isJackVisible` **unconditionally**, so the Investigator's search leaves
evaluated a board whose appeal flips encoded Mr Jack's real slot — a
no-peek leak at every decision whose line completed a turn within the
horizon (always true at levels 3–4). Probe: public-identical states with
different hidden `jackIdentity` chose different Investigator moves
(6/8, 4/7, 3/5 candidates in 10 probed states). Fix: Mr Jack's tree
keeps the omniscient claim; the Investigator's resolves it expected-case
(`aiLeafAppealExpected`) — the two possible claim outcomes (visible:
flip ¬LOS, no token; not-visible: flip LOS, token to Jack) scored
separately and weighted by the face-up-suspect count on each LOS side,
the same uniform prior `aiEvaluateExpected` uses. `core.cpp`/`core.h`
byte-identical between the trees (diff checked) — the A/B isolates the
AI change. Terminal checks keep the true hourglass total in both trees
(user decision: the total becomes public at six hourglasses; below six
the two counts cannot diverge on the h6 test).

**Run:** `tests/ai_matrix.cpp`, one binary per tree, `-O2 -DMJP_NN`
(guard cells) / plain (A/B). Mode 1: full run.sh cell list, 32 games
(seeds 1000+), 0 timeouts. Mode 2: 500 games per cell, seeds 1000–1499,
both seats, no minWins; the three biggest Investigator drops re-run on
fresh seeds 2000–2499.

Threshold matrix (old observed → new, seeds 1000+):

| cell | old | new | threshold |
|---|---|---|---|
| 1v0 Inv / Jack | 28/32, 28/32 | 28/32, 28/32 | unchanged |
| 2v0 Inv / Jack | 32/32, 29/32 | 32/32, 29/32 | unchanged |
| 3v0 Inv / Jack | 31/32, 30/32 | 31/32, 30/32 | unchanged |
| 4v0 Inv / Jack | 32/32, 32/32 | 32/32, 32/32 | unchanged |
| 1v1 mirror (Inv/Jack) | 20/32, 12/32 | 14/32, 18/32 | no threshold |
| 2v2 mirror (Inv/Jack) | 27/32,  5/32 | 18/32, 14/32 | no threshold |
| 2v1 Inv / Jack | 31/32, 25/32 | 28/32, 24/32 | 23/12 kept |
| 3v1 Inv / Jack | 32/32, 29/32 | 29/32, 29/32 | 23/13 kept |
| 3v2 Inv / Jack | 30/32, 14/32 | **16/32**, 21/32 | **20 → 10** (new level, margin restored) |
| 4v1 Inv / Jack (16 g) | 16/16, 16/16 | 16/16, 14/16 | 12/7 kept |
| 5v1 Inv / Jack (8 g) | 8/8, 8/8 | 8/8, 7/8 | no threshold |
| 7v0 Inv / Jack | 26/32, 13/32 | 26/32, 13/32 | no threshold |
| 7v4 Inv / Jack | 0/32, 0/32 | 0/32, 1/32 | no threshold |
| 7v7 mirror | 19/13 | 19/13 | no threshold |

A/B, 500 games per cell, seeds 1000–1499 (old → new, AI-seat wins):

| cell (Inv seat) | old | new | Δ | cell (Jack seat) | old | new | Δ |
|---|---|---|---|---|---|---|---|
| 1v0 | 479 | 471 | −8 | 1v0 | 350 | 350 | 0 |
| 2v0 | 493 | 491 | −2 | 2v0 | 439 | 439 | 0 |
| 3v0 | 496 | 495 | −1 | 3v0 | 476 | 476 | 0 |
| 4v0 | 500 | 489 | −11 | 4v0 | 493 | 493 | 0 |
| 2v1 | 456 | 398 | −58 | 2v1 | 396 | 400 | +4 |
| 3v1 | 494 | 430 | −64 | 3v1 | 455 | 450 | −5 |
| 4v1 | 498 | 416 | −82 | 4v1 | 472 | 476 | +4 |
| 3v2 | 470 | 329 | −141 | 3v2 | 234 | 347 | +113 |
| 4v2 | 492 | 337 | −155 | 4v2 | 365 | 422 | +57 |
| 1v1 mirror | 295 | 238 | −57 | — | — | — | — |
| 2v2 mirror | 354 | 263 | −91 | — | — | — | — |

Fresh-seed confirmation (500 games, seeds 2000–2499, Inv seat):
3v2 469 → 331, 4v2 489 → 324, 3v1 496 → 417 — same magnitude, no
outlier retests needed (every Investigator ladder cell dropped, none
recovered; σ ≈ 10–13 wins at these rates, all drops ≥ 4σ).

**Reading:** the leak fix removes strength the Investigator seat was
cheating with: −500 wins across the five ladder cells (2,500 games,
≈ −20%, all ≥ 4σ) plus small drops vs random (−22/2,000, ≈ −3σ — the
leak only fired when a line completed a turn, rare at low depth). Mr
Jack's seat is unchanged on identical-opponent cells (his tree was never
peek-blocked; cells against the Investigator move only through changed
trajectories, ±113 max at 3v2 where the leaked opponent had been
winning 47%). The old Investigator mirror bias (27/5 at 32 games,
~75/25 at L4) was largely the leak — L1/L2 mirrors are now near even
(14/18, 18/14). Verdict: **not a strength regression — honest
recalibration**; the previous numbers were inflated by hidden information.
run.sh: observed comments refreshed, 3v2-Inv threshold 20 → 10.

**Verification:** `make all` 21,974 B flash (+260 B vs a09ef47's
21,714 B), 858 B RAM (unchanged — the branch `GameState` rides the
stack); tests green (run.sh: unit + NN + full cell list, 0 failures,
0 timeouts). Not measured: SP=1 device stack probe — `aiLeafAppealExpected`
adds one `GameState`-sized frame to the deepest leaf path (the V2
handoff already flagged the appeal call as stack-relevant; the yield
chain does not go through it). Sim timing not measured.

## 2026-12-23 — No-peek Alibi pile: expected +1 draw for Mr Jack in AI search (9189471)

**Code:** 9189471 on top of 09b0e89 (A/B base; `core.cpp`/`core.h` verified
byte-identical between the trees — the comparison isolates the AI change).
`applySearchMove` (ai.cpp) wraps every search-side apply point and
overwrites Mr Jack's Alibi draw with its expected value — a flat +1
hourglass (the pile order is face-down, rules §2.3; user decision: keep it
simple). Before the fix the search read `deck[deckPos]` through `applyMove`,
so Mr Jack's tree knew his next card exactly. Both seats affected: Jack's
leaves now add +1 per draw instead of the exact card; the Investigator's
terminal `h6` check (the 2026-12-22 exception) sees the expected count.
The Investigator's own draw stays exact at consumption (public flip). The
UI path is untouched. See doc/strategy.md "Hidden information".

**Run:** `tests/run.sh` threshold matrix (32-game cells, seeds 1000+,
0 timeouts) + A/B (one binary per tree, `-O2`, identical cells and seeds):
7 cells × 500 games, seeds 1000–1499.

Threshold matrix (old observed → new, seeds 1000+):

| cell | old | new | threshold |
|---|---|---|---|
| 1v0 Inv / Jack | 28/32, 28/32 | 28/32, **26/32** | 23/18 kept |
| 2v0 Inv / Jack | 32/32, 29/32 | 32/32, **27/32** | 27/24 kept |
| 3v0 Inv / Jack | 31/32, 30/32 | 31/32, **29/32** | 27/20 kept |
| 4v0 Inv / Jack | 32/32, 32/32 | 32/32, 32/32 | 27/22 kept |
| 1v1 mirror (Inv/Jack) | 14/32, 18/32 | **16/32, 16/32** | no threshold |
| 2v2 mirror (Inv/Jack) | 18/32, 14/32 | **13/32, 19/32** | no threshold |
| 2v1 Inv / Jack | 28/32, 24/32 | 28/32, 24/32 | 23/12 kept |
| 3v1 Inv / Jack | 29/32, 29/32 | 29/32, **28/32** | 23/13 kept |
| 3v2 Inv / Jack | 16/32, 21/32 | **18/32**, 21/32 | 10/8 kept |
| 4v1 Inv / Jack (16 g) | 16/16, 14/16 | **15/16**, 14/16 | 12/7 kept |
| 5v1 Inv / Jack (8 g) | 8/8, 7/8 | 8/8, 7/8 | no threshold |
| 7v0 Inv / Jack | 26/32, 13/32 | 26/32, 13/32 | no threshold |
| 7v4 Inv / Jack | 0/32, 1/32 | **1/32**, 1/32 | no threshold |
| 7v7 mirror | 19/13 | 19/13 | no threshold |

A/B, 500 games per cell, seeds 1000–1499 (old → new, AI-seat wins):

| cell | old | new | Δ | σ ≈ | Δ/σ |
|---|---|---|---|---|---|
| 1v0 MrJack | 350 | 357 | +7 | 9.8 | +0.7 |
| 2v0 MrJack | 439 | 443 | +4 | 8.4 | +0.5 |
| 3v0 MrJack | 476 | 476 | 0 | 6.5 | 0 |
| 4v0 MrJack | 493 | 494 | +1 | 5.0 | +0.2 |
| 2v0 Inv | 491 | 489 | −2 | 5.6 | −0.4 |
| 4v0 Inv | 489 | 490 | +1 | 5.6 | +0.2 |
| 2v2 mirror (Inv seat) | 263 | 266 | +3 | 11.2 | +0.3 |

**Reading:** strength-neutral — the no-peek purity costs nothing measurable.
No cell exceeds 1σ (max +7 at 1v0 MrJack, 0.7σ); aggregate Mr Jack vs L0:
1758 → 1770 wins / 2,000 (87.9% → 88.5%, z ≈ +0.8); the Investigator
controls move −2/+1; the L2 mirror moves 263 → 266. The 32-game mirror flip
(18 → 13 Inv seat) and the small Jack-v0 drifts are sample noise at n=32
(σ ≈ 2.4–2.8/cell) — the 500-game runs settle them. Interpretation: knowing
the next card exactly never converted into wins — Mr Jack cannot influence
which card comes next, and the search did not exploit the foreknowledge
to time the Alibi draw better. The 2v0-Jack threshold margin is now 3 wins
(27 vs 24); kept — the A/B shows the cell's true rate unchanged (443/500),
so lowering it on 32-game noise would be wrong.

**Verification:** `make all` 22,070 B flash (+96 B vs bc4061a's 21,974 B —
the `applySearchMove` helper), 858 B RAM (unchanged — the helper is flat:
no `GameState` copy, no recursion). Tests green: 3,871 unit checks (new
`test_noPeekDeck`: pile-order permutation moves no root score except the
Investigator's own Alibi move), 307 nnfeat, 6,660 NN-inference checks,
nn_data smoke both modes, full cell list with 0 failures / 0 timeouts.
Not measured: SP=1 device stack probe (not re-run — `applySearchMove` adds
no frame of note; the callers already carried the child snapshot); sim
timing not measured.

## 2026-12-23 — Eval-weight re-tune after the no-peek appeal fix: adopt 89 / 2 / 19 / 3 / 1

**Code:** working tree on top of 9189471 (baseline weights 77 / 1 / 14 / 5 /
7, shield table untouched). Motivation: bc4061a (expected-case appeal)
changed the Investigator's tree — re-run the CEM pass to check whether the
shipped constants were still optimal. tests/tune_weights.py PARAMS refreshed
to the current defaults before the run (they were stale from the 2026-12-19
pass — the driver's baseline-anchor sanity check would have compared the
wrong baseline; the anchor now prints 0 = 256W/256L ✓).

**Tool:** tests/tune_weights.py (CEM, pop 12, elite 3, 15 iters, sampling
seed 12345), level 4 (the shipped level), both seats, truthful appeal
(ai_tune game loop mirrors ai_matrix). Tuning seeds 1000+, 256 games/seat.
CEM score 0 → +32 (best iter 4); converged elite means ≈ hourglassW 86,
distW 3.3, clusterW 16.7, groupW 2.9, paceW 2.2 (direction vs shipped:
↑hourglass ↑dist ↑cluster ↓group ↓pace); best single candidate
**89 / 2 / 19 / 3 / 1**.

**Held-out (L4 mirror, candidate vs shipped defaults, both seats, 0
timeouts everywhere):**

| Batch | Games/seat | Games | Δ (W−L) |
|------------|-------|--------|---------|
| 5000+      | 512   | 1,024  | +24     |
| 9000+      | 1,024 | 2,048  | +6      |
| 20000+     | 2,048 | 4,096  | +44     |
| 30000+     | 2,048 | 4,096  | +22     |
| 40000+     | 2,048 | 4,096  | −34     |
| 50000+     | 2,048 | 4,096  | +48     |
| 60000+     | 10,240| 20,480 | +2      |
| 70000+     | 10,240| 20,480 | +164    |
| 80000+     | 10,240| 20,480 | +20     |
| 90000+     | 10,240| 20,480 | +242    |
| **pooled** |       | **101,376** | **+538 (50.27%, z ≈ 3.4)** |

Decision rule (pre-registered before the last two batches were run):
adopt only if the pooled z ≥ 3.0 — fired at 3.38; 9 of 10 batches positive.
The elite-mean rounded variant (86 / 3 / 17 / 3 / 2) on the first four
batches: +32/11,264 (z ≈ 0.6) — no contradiction: at σ ≈ 53 a +0.5% effect
would read +57 ± 53.

**Findings:**
- hourglassW 77 → 89, distW 1 → 2, clusterW 14 → 19, groupW 5 → 3,
  paceW 7 → 1: the re-tune raises the hourglass base and the board terms
  and drops the early-conversion pacing push (paceW 1 ≈ none relative to
  the base).
- Effect size +0.53% — an order of magnitude below the 2026-12-19 pass
  (+220/5,120, z ≈ 3.1): tuning around an already-tuned optimum after a
  no-peek fix yields only a marginal gain, as expected. The appeal fix did
  not reopen a large tuning gap.
- The `EVAL_SUSPECT_SHIELD` table stays the remaining second-pass target.

**Threshold matrix (32 games, seeds 1000+, new weights):** all cells pass.
Drift within noise vs the previous run; shallow Inv cells dipped ≤1.3σ
(2v1-Inv 28 → 25, 4v1-Inv 15 → 13, L4 cells unchanged 32/32 both seats —
the gains are depth-4-specific as before). Thresholds lowered to restore
margin: 2v1-Inv 23 → 20 (observed 25), 4v1-Inv 12 → 10 (observed 13).
Mirrors: L1 16/16, L2 18/14. Depth-5 smoke: 7/8, 7/8. NN cells unchanged
(no win thresholds; nn_data teacher labels now come from the re-tuned eval
via mjpAiRootScores automatically).

### Verification

`make all`: 22,062 B flash (68%, −8 B — constant immediates), 858 B RAM
(unchanged). tests/run.sh: exit 0 — 3,871 unit checks (test_evalTerms
updated to the new constants: exposure −19·spread, grouping −3·gap, pacing
1·hg·turns-left), 307 nnfeat, 6,660 NN-inference checks, nn_data smoke
both modes, full cell list, 0 failures / 0 timeouts. Not measured: SP=1
device stack probe; sim timing; L2/L3 transfer beyond the matrix guard
cells (weights target L4, the shipped level).

## 2026-12-24 — Belief / opponent-model experiment: REVERTED (all variants lose)

**Code:** baseline `8a325c0` vs uncommitted belief experiment (same
`ai_matrix.cpp`, `-O2` host builds; `progmem.h`/`ai.h` identical).
`belief[9]` posterior in `GameState`, updated on Mr Jack's picks by
relative hiding gain, weighted into `aiEvaluateExpected` and
`aiLeafAppealExpected`. Cost if shipped: +994 B flash (22162 → 23156),
+9 B RAM. **Reverted after the A/B — no belief code remains.**

**Runs:** 7 Investigator cells × 2 batches (500 games seeds 1000–1499
+ 500 games seeds 5000–5299 = 1,000/cell, 7,000 total), timeouts 0.
Baseline Investigator wins (pooled): 4,465. Variants measured against
it (pooled Δ):

| Variant | Inv wins / 7000 | Δ vs baseline |
|---------|-----------------|--------------|
| dist+LOS, ×2/÷2, clamp 4–64, path-dependent | 4,360 | −105 |
| LOS-only, ×2/÷2, clamp 4–64 | 4,337 | −128 |
| LOS-only tempered ×3/2, ×2/3, clamp 8–32 | 4,408 | −57 |
| appeal-only weighted (leaf uniform) | 4,443 | −22 |
| frozen belief in search + weighted leaf | 4,386 | −79 |

Per-cell (wins / 1000, baseline → best variant, tempered LOS-only):
4v0 975 → 976, 4v1 809 → 780, 4v2 674 → 666, 4v3 508 → 527,
4v4 275 → 268, 2v2 560 → 548, 3v2 664 → 643. No cell is
significantly better; the aggregate is negative in every variant.

**Reading:** the signal is real (calibration probe: top-1 33.8% vs
~19.2% uniform, L4 vs L4, 4,988 picks) but leaf/appeal weighting does
not convert it into strength — the search models Jack's future picks
under one shared belief, not per-candidate protection. Reverted.
A per-candidate Jack-response (POMDP-style) model is the untested
structural alternative; not built.

**Verification:** reverted tree `make all`: 22162 B flash, 858 B RAM;
host test_core 3871 checks, 0 failures. Not measured: device/sim
timing (host A/B only).

## 2026-12-25 — Threshold matrix rerun after the §8 continuation changes

**Code:** `0043ccb` plus the uncommitted working-tree §8 continuation
visibility/terminal changes (no commit hash for the working tree). The
change adds a −128 visibility term for a continuing, one-suspect state
whose sole suspect is in line of sight, and prevents a mid-turn dual-goal
state from being treated as terminal before the appeal. This entry compares
against the previous `run.sh` observed snapshot; it is not a commit-vs-commit
A/B run.

**Run:** `cd tests && ./run.sh` — 27 matrix cells, seeds 1000+ (32 games per
cell except L4v1 at 16 and L5v1 at 8), both seats where applicable. All
thresholds passed; timeouts: 0 in every cell. The complete output is in
`/tmp/mjp_ai_matrix_2026-12-25.log`.

| Cell (AI seat) | Previous observed | New observed | Δ |
|---|---:|---:|---:|
| L1 vs L0, Investigator | 28/32 | 29/32 | +1 |
| L1 vs L0, MrJack | 28/32 | 28/32 | 0 |
| L2 vs L0, Investigator | 31/32 | 31/32 | 0 |
| L2 vs L0, MrJack | 30/32 | 31/32 | +1 |
| L3 vs L0, Investigator | 32/32 | 32/32 | 0 |
| L3 vs L0, MrJack | 30/32 | 30/32 | 0 |
| L4 vs L0, Investigator | 32/32 | 32/32 | 0 |
| L4 vs L0, MrJack | 32/32 | 32/32 | 0 |
| L1v1 mirror, Investigator seat | 16/32 | 16/32 | 0 |
| L1v1 mirror, MrJack seat | 16/32 | 16/32 | 0 |
| L2v2 mirror, Investigator seat | 18/32 | 16/32 | −2 |
| L2v2 mirror, MrJack seat | 14/32 | 16/32 | +2 |
| L2v1, Investigator | 25/32 | 25/32 | 0 |
| L2v1, MrJack | 24/32 | 23/32 | −1 |
| L3v1, Investigator | 27/32 | 27/32 | 0 |
| L3v1, MrJack | 28/32 | 27/32 | −1 |
| L3v2, Investigator | 21/32 | 20/32 | −1 |
| L3v2, MrJack | 21/32 | 22/32 | +1 |
| L4v1, Investigator (16 games) | 13/16 | 13/16 | 0 |
| L4v1, MrJack (16 games) | 13/16 | 13/16 | 0 |
| L5v1, Investigator (8 games) | 7/8 | 7/8 | 0 |
| L5v1, MrJack (8 games) | 7/8 | 7/8 | 0 |
| L7v0, Investigator | 26/32 | 26/32 | 0 |
| L7v0, MrJack | 13/32 | 13/32 | 0 |
| L7v4, Investigator | 0/32 | 0/32 | 0 |
| L7v4, MrJack | 1/32 | 1/32 | 0 |
| L7v7 mirror, Investigator seat | 19/13 | 19/13 | 0 |

**Reading:** every threshold retains its margin; no threshold was changed.
The largest movement is two wins in the L2 mirror (the two mirror rows are
the same games read from opposite seats), and every other cell moves by at
most one win. At 32 games this is a regression guard, not evidence of a
strength change; in particular, it does not establish the reported AI-battle
Jack bias. No L4 mirror was included in this run.sh cell list. `run.sh`
observed comments were refreshed.

**Verification:** `make -B all` clean — 22,346 B flash (69%), 858 B RAM.
`tests/run.sh`: 3,881 core checks, 307 nnfeat checks, 6,660 NN-inference
checks, both nn_data smoke modes, and the full matrix all passed with 0
failures/timeouts. Not measured: device/sim timing or a larger L4 AI-battle
sample.

## 2026-12-25 — L4 mirror seat-bias measurement + §8 A/B (user-reported Jack bias)

**Question:** the user reports Jack wins much more often in AI battle; the
32-game guard could not confirm or deny it. This run measures the L4 mirror
bias at 500 games per cell on two seed batches, and uses the same binaries
as the A/B for the §8 continuation changes (`0043ccb` → `b95980f`).

**Code:** `0043ccb` (baseline) vs `b95980f` (§8 continuation visibility
term + non-terminal mid-turn dual-goal fix, committed). `core.cpp`,
`core.h` and `progmem.h` verified byte-identical between the trees — the
comparison isolates the AI change. One host binary per tree
(`-O2 -std=c++17`, no `MJP_NN` needed — L4 cells never touch the NN
path; the binaries differ, sha256 recorded below). The L4 mirror driver
plays both seats with level 4; `ai_matrix` reports the AI seat's wins, so
the mirror rows are read twice (seat share).

**Run:** 4 cells × 2 batches (seeds 1000–1499 and 5000–5499), 500 games
each, both seats, both binaries. Timeouts: 0 everywhere.

| Cell (500 g) | 0043ccb Inv seat | b95980f Inv seat | Jack's share |
|---|---:|---:|---:|
| L4v4, seeds 1000+ | 138 | 138 | 362/500 (72.4%) |
| L4v4, seeds 5000+ | 137 | 136 | 363/500 (72.6%), 364/500 new |
| **pooled, 1000 g** | **275** | **274** | **726/1000 (72.6%)** |

Binaries: old `f97e4ebc…`, new `f57f3d4a…` (sha256).

**Reading:**
- **§8 A/B: strength-neutral.** Investigator-seat Δ: 0 (batch 1) and +1
  (batch 2); pooled 275 → 274 of 1,000 (z ≈ 0.03). The change only fires
  in the n == 1, hg ≥ 6 endgame, which these trajectories rarely reach.
- **Jack bias: confirmed and decisive.** Jack wins 72.6% of L4 mirror
games pooled over 1,000 games (σ ≈ 14.1 per batch cell; 726/1000 vs 50%
is z ≈ +15.9). The bias is identical in both trees, so it predates the §8
change and is not caused by it. It matches the earlier L4 mirror
observations (V2 entry: ~75/25 Inv-seat; CEM entry's 20000+ split)
— the bias grew AFTER the no-peek fixes rebalanced the shallow mirrors:
L1/L2 mirrors are even (16/16, 16/32 at 32 games), so the edge belongs to
deep search + Mr Jack's peeking tree, consistent with doc/strategy.md.
This is mirror seat bias, not an opponent-ladder effect: L4 vs weaker
opponents still wins for Jack's seat too, but those cells mix opponent
strength. The user-reported AI-battle asymmetry is this seat bias.

**Verification:** no new test/build run needed for the measurement itself;
the code under test (`b95980f`) was verified green earlier the same day
(3,881 core + 307 nnfeat + 6,660 NN checks; `make -B all` 22,346 B flash,
858 B RAM). Not measured: device/sim timing; the bias mechanism itself
(which eval term or search feature gives Jack's peeking tree the 72.6%
edge at L4) is a separate investigation.

## 2026-12-25 — Mechanism: why Jack's tree holds 72.6% of the L4 mirror

**Question:** follow-up to the entry above — the 72.6% Jack mirror share,
its mechanism. Method: diagnostic builds in /tmp (shipping tree untouched;
`core.*`/`progmem.h` identical to `b95980f` in every variant), each
patching exactly one information channel of the seat asymmetry in
`aiChooseMove`/`aiLeafScore`/`aiEvaluate`, then L4 mirrors (500 games ×
seeds 1000–1499 + 5000–5499, Inv-seat read) — plus the L2/L3 depth
gradient on base/blind/omni. Timeouts: 0 everywhere.

Variants (Jack's tree information policy; the Investigator is always
expected-case unless stated):

| Variant | Patch | Jack's knowledge |
|---|---|---|
| base | none | identity eval + true claim + true hourglasses |
| blind | `peek = false` for both seats | none (expected eval, expected appeal) |
| omni | `peek = true` for both seats | everything, both seats |
| diag_claim | appeal resolved expected-case in Jack's tree too (peek threaded through `aiLeafAppealExpected`) | identity eval + true hg, no claim |
| diag_hg | `aiEvaluate` hourglass term on `hourglassesSeen` | identity eval + true claim, public hg |

**Results (Investigator-seat share of 1,000 mirror games):**

| Variant | L2 | L3 | L4 |
|---|---:|---:|---:|
| base | 54.8% | 42.6% | **27.4%** (Jack 72.6%) |
| blind | 77.9% | 74.9% | 79.0% |
| omni | 74.7% | 86.7% | 71.2% |
| diag_claim | — | — | 71.3% (Jack 28.7%) |
| diag_hg | — | — | 35.7% (Jack 64.3%) |

**Reading:**
- **The true appeal claim is the dominant channel.** Removing only it
  (diag_claim) drops Jack from 72.6% to 28.7% — **−44 points**. The rest
  of his information is worth far less: true hourglass knowledge (diag_hg)
  −8 points, identity-based board evaluation (distance term etc.) ≈ +8
  over blind. Jack's tree steering the appeal flip pattern with known
  visibility — which tiles flip, whether the token goes to him — is what
  the depth-4 search converts into wins.
- **The structural seat bias favors the Investigator.** In every
  symmetric-information mirror (blind and omni, all three depths) the
  Investigator seat wins 71–87%. Jack's information advantage does not
  overcome a deficit — it creates his win rate from a ~25-point
  structural shortfall. The value of the information grows with depth
  (blind-vs-base swing: ~23 pts at L2, ~32 at L3, ~52 at L4).
- **Legitimacy:** Jack knowing whether he is visible is exactly what a
  real Mr. Jack player knows (his own tile); the matrix driver applies
  the truthful claim for both seats. So this is the game's inherent
  hidden-information asymmetry amplified by search, not a no-peek leak
  (the no-peek fixes of 2026-12-22/23 are intact — the Investigator's
  tree never reads `jackIdentity`).
- diag_claim (Jack 28.7%) ≈ omni (Jack 28.8%): once the claim model is
  removed, extra information barely matters — consistent with the claim
  being the whole story.

**Not measured:** L2/L3 decomposition of the channels; the structural
blind-mirror Investigator bias itself (why symmetric play favors him —
separate question); device behavior.

## 2026-12-25 — Bisect: the L4 mirror flip toward Jack happens at bc4061a

**Question:** find the commit where Jack gained the mirror advantage.
Method: every ai.cpp commit with a search/eval logic change (NN wiring,
bit-identical speedups, and the ac8fbf2 clang-format pass excluded — the
reformat verified line-wrap-only) built as its own tree (each commit's own
`ai_matrix.cpp` driver, `-O2`, no defines) and played the L4 mirror,
500 games, seeds 1000–1499, Inv-seat read (Jack's share = oppWins). 0
timeouts everywhere.

| Commit | Change | Inv wins/500 | Jack's share |
|---|---|---:|---:|
| 81c1097 | AI split out of core (V2-era behavior) | 287 | 42.6% |
| da8a4f1 | CEM eval weights 77/1/14/5/7 | 302 | 39.6% |
| 70bf11e | no-op Exchange pruning | 302 | 39.6% |
| 20d5033 | crossing-rotation pruning | 306 | 38.8% |
| **bc4061a** | **no-peek appeal fix (expected-case appeal)** | **137** | **72.6%** |
| 9189471 | no-peek Alibi pile | 138 | 72.4% |
| 85d9974 | eval re-tune 89/2/19/3/1 | 138 | 72.4% |
| b95980f | §8 continuation fix (1000-game, earlier entry) | 274/1000 | 72.6% |

**Reading:** the jump is 306 → 137 (−169 wins, ≈12σ) at bc4061a — the
no-peek appeal fix. Before it, the Investigator's tree resolved the appeal
with the omniscient `isJackVisible` claim, leaking `jackIdentity` into
every completed-turn leaf (the leak documented and fixed in the 2026-12-22
entry); that leak had been inflating the Investigator's mirror strength
from ~40% Jack to ~55–60% Inv. After the fix the Investigator plays
honestly blind, and Jack's legitimate claim knowledge (the +44-point
channel of the mechanism entry) dominates: 72.6% Jack. Everything after
bc4061a is flat — the Alibi-pile fix, the re-tune, and the §8 fix all sit
at 72.4–72.6%.

So the user-reported "Jack wins much more often" is not a new regression:
the mirror has been Jack-favored since the no-peek fixes made the
Investigator honest, and the pre-fix Investigator-favored numbers were
cheating. Consistent with the designer's balance quote (Inspector ~52%):
our honest Jack tree is stronger relative to the Investigator than the
reference AI/human sample behind that number.

**Verification:** all seven trees built clean (no warnings); 3,500 mirror
games, 0 timeouts. Not measured: a second seed batch (the 12σ jump needs
none); L2/L3 mirror per commit.

## 2026-12-25 — Mirror-equalization experiment: flat shield evens the mirror but costs strength — NOT adopted

**Question:** can eval coefficients return the AI battle to roughly even
(designer's ~52% Inspector), keeping the mandatory no-peek fixes? Method:
CEM over the five scalars with the mirror objective (both seats on the
candidate weights, jack ≈ 50%), via a mirror-mode build of
`tests/ai_tune.cpp` (`-DMJP_EVAL_TUNABLE`, /tmp only — nothing committed),
1024 games per evaluation, tuning seeds 1000+, held-out validation on
5000+/20000+/40000+/60000+.

**Results:**

- Convex shield (shipped shape), two CEM passes (narrow + wide ranges,
  pop 12–16, 15 iters): best 68.6–70.1% Jack on tuning seeds, 70.4–73.1%
  on holdout. **No scalar tuning equalizes the convex mirror.**
- Shield-shape probe (elite scalars 145/7/27/1/6, 1024 g): shipped convex
  68.6%, gentle convex 69.2%, step 62.1%, tiny slope (25→33) 58.4%,
  **flat 52.9%**. Flat is invariant to level (constant offset — flat-25
  and flat-85 identical; a constant added to every leaf cannot change
  minimax ordering). Any positive slope restores most of Jack's edge; the
  cliff is exactly at flatness. (A decreasing shield reached 46.4% but is
  semantically backwards — Jack's tree would value states favoring the
  Investigator — rejected.)
- Flat-shield CEM (shield pinned at 25): best scalars 141/6/34/0/2 —
  tuning 50.9%, holdout 52.4/53.1/54.5/53.2% (pooled 53.3% over 4,096
  games). Mirrors the designer's ~52% benchmark.
- **The cost:** the flat-shield candidate loses to the shipped AI in
  direct cross-play 37.6% (2,048 g, seeds 60000+: 23.1% as Investigator,
  52.1% as Mr Jack). Isolating the shape (shipped scalars + flat shield):
  same 37.6% — the shield shape, not the scalars, carries both effects.
  A strength-targeted CEM under the flat shield caps at 38.6% cross-play
  (mirror still ~53%): **no weight set is both strong and even.**
- Sanity: flat candidate still beats random at L4 (31/32 Inv, 29/32 Jack;
  Jack 95/100 at 100 g).

**Reading:** the convex shield's suspect-count pricing is the dominant
eval coefficient of Jack's mirror edge — flattening it cancels the
structural claim-knowledge advantage (+44 pts, mechanism entry above) by
weakening both seats' endgame pricing, not by balancing them. Equal AI
battle is achievable only by giving up ~25 points of direct-play strength.

**Decision (user): keep the shipped convex shield and scalars.** The AI
battle stays Jack-favored (~72.6%); the honest post-no-peek numbers stand.
Nothing in the tree changed — all builds above were /tmp diagnostics.

**Verification:** 0 timeouts in every run (~30k games total). Not
measured: human-play quality of the flat variant beyond the cross-match
(not adopted regardless); L2/L3 mirror under the flat shield.

## 2026-12-25 — Investigator-strengthening prototypes: none adopted

**Code:** baseline AI `b95980f` (current source; HEAD `e2cc353` is
documentation-only). Several uncommitted `/tmp` prototypes were tested;
none changed the repository's AI source.

**Depth screen:** `tests/ai_matrix.cpp`, 500 games per cell, seeds
1000–1499, level 4 mirror and level-5 Investigator vs level-4 Jack. The
level-5 cells produced exactly the same results as the level-4 mirror:

| Cell | Investigator wins | Jack wins | Timeouts |
|------|------------------:|----------:|---------:|
| L4v4, Investigator seat | 138 | 362 | 0 |
| L4v4, MrJack seat | 362 | 138 | 0 |
| L5 Investigator vs L4 Jack | 138 | 362 | 0 |
| L4 Jack vs L5 Investigator | 362 | 138 | 0 |

Under V2 the appeal ends each line, so increasing depth alone cannot add
next-turn search.

**LOS-coverage prototype:** an Investigator-only term proportional to the
number of tiles in the union LOS, with candidate-vs-baseline cross-play
through a scratch `ai_tune` build. 500 games per cell, seeds 1000–1499 and
5000–5499:

| Coverage weight | seeds 1000+ Inv wins | seeds 5000+ Inv wins |
|----------------:|--------------------:|--------------------:|
| baseline (0) | 138 | 136 |
| 2 | 125 | 121 |
| 4 | 129 | 128 |
| 8 | 124 | 118 |

**Immediate Jack-response prototype:** a scratch Investigator leaf model
averaged over every face-up suspect, with each candidate using its own
Jack identity and best immediate response. It used only public hourglass
information. Baseline vs prototype, 500 games per seed batch:

| Tree | seeds 1000+ Inv wins | seeds 5000+ Inv wins | pooled |
|------|--------------------:|--------------------:|-------:|
| baseline | 138 | 136 | 274/1000 |
| response model | 140 | 130 | 270/1000 |

**Public expected-hourglass prototype:** a scratch public counter of Jack's
Alibi actions supplied an expected +1 hourglass per draw to the
Investigator's evaluation. Baseline vs multiplier 1, 500 games per batch:
138 → 140 (seeds 1000+) and 136 → 143 (seeds 5000+); pooled +9/1000 is
not significant. Multipliers 2, 3 and 4 also failed to show a consistent
gain on fresh batches.

**Investigator-only scalar tuning:** CEM tuned the five existing scalars
against the baseline Investigator seat (128 games/seat on seeds 1000+).
The selected vector was approximately `86.7 / 2.1 / 20.7 / 1.5 / 0.1`.
Held-out validation, 500 games per cell:

| Seeds | candidate Inv wins | baseline Inv wins |
|-------|-------------------:|------------------:|
| 5000+ | 132 | 136 |
| 9000+ | 132 | 127 |
| 20000+ | 148 | 137 |
| pooled | 412/1500 | 400/1500 |

The pooled +12/1500 is within noise (z ≈ 0.3), so no weight set was
adopted. All prototype runs had zero timeouts. The remaining structural
options are a full per-candidate opponent model or a two-turn search; both
remain unimplemented. No sketch build or device timing was needed because
no repository AI change was made.

## 2026-12-25 — Opt-in per-candidate Investigator rollout (experimental)

**Code:** baseline AI `b95980f`; the working tree adds `AI_LEVEL_CANDIDATE`
(level 8) and a `MJP_CANDIDATE_ROLLOUT`-gated implementation in `ai.cpp`.
`CAND=1` in the Makefile enables it for device testing.
`core.cpp`, `core.h` and `progmem.h` are unchanged. The default sketch does
not compile the experimental path.

**Design:** for each face-up suspect used as a possible Jack identity, the
Investigator root move is applied to a separate probe state. The rest of the
current turn is rolled out with Jack depth 3 and Investigator depth 1;
Jack's truthful appeal is applied in each candidate world. Terminal scores
are uniformly averaged over candidates, and the Investigator minimizes the
expected Jack score. The actual `jackIdentity` and secret hourglass total are never
read on the Investigator root path. This is a current-turn rollout, not a
full multi-turn POMDP search.

**Run:** `tests/ai_matrix.cpp`, baseline level 4 vs level 4 and experimental
level 8 Investigator vs level 4 Jack, 500 games per cell on seeds 1000+,
5000+, 9000+ and 20000+. Zero timeouts everywhere. The candidate binary was
built with `-O2 -DMJP_CANDIDATE_ROLLOUT`; the baseline used the same host
flags without that define.

| Seed batch | baseline Inv wins / 500 | experimental Inv wins / 500 | Δ |
|------------|-----------------------:|----------------------------:|---:|
| 1000+ | 138 | 224 | +86 |
| 5000+ | 136 | 235 | +99 |
| 9000+ | 127 | 216 | +89 |
| 20000+ | 137 | 232 | +95 |
| **pooled** | **538/2000** | **907/2000** | **+369** |

**Reading:** every batch improves by at least 6σ (σ ≈ 14 per 500-game
cell); the pooled independent-proportion approximation gives z ≈ 12. The
experimental Investigator win rate is 45.35%, versus 26.9% baseline. This is
a substantial strength gain, but it is a bounded current-turn rollout and
is roughly 9× slower than baseline on the host (about 15–17 s versus 1.74 s
per 500-game cell). It is **not shipped**; device timing and a device-safe
bounded implementation remain open.

**Verification:** default `make all`: 22,346 B flash (69%), 858 B RAM,
unchanged. Default `tests/run.sh`: 3,881 core + 307 nnfeat + 6,660 NN
checks and nn_data smoke tests, all green. Experimental host test build:
3,957 checks, 0 failures, including the new early-pick no-peek regression.
Device/sim timing was not measured in the host A/B; the `CAND=1` device
build is provided separately for that test.

## 2026-12-25 — Ship decision: retain rollout code, do not ship

**Decision (user):** the per-candidate rollout is very slow on device and
will **not ship**. Keep the opt-in `CAND=1` implementation in the codebase
for future experiments. The default level-4 AI remains unchanged.

**Build record:** the `CAND=1 SP=1 SERIAL=1 AIBATTLE=1 FAST=1` sketch
compiled successfully at 25,756 B flash (79%) and 1,323 B RAM (64%). The
default sketch build remains 22,346 B flash and 858 B RAM. Device timing
was reported by the user as too slow; no further device benchmark was run.

## 2026-12-26 — Exposure term shape: linear visible-suspect count k — REJECTED

**Code:** baseline `9af5b79` vs uncommitted variant patch (same
`ai_matrix.cpp`, `-O2` host builds; `core.cpp`/`core.h`/`progmem.h`
byte-identical between the trees, verified with `diff`). The variant
replaces `aiExposureTerm`'s `−19 × min(k, n−k)` with `−19 × k`, k =
face-up suspects in the union LOS: Mr Jack's tree minimises k (hide
everyone), the Investigator's minimisation maximises it (gather everyone
into LOS). Analytical concern before the run: the appeal is resolved
exactly at turn-completion leaves (`aiLeafAppealExpected` weights the two
flip patterns by the face-up counts on each side), and the expected shield
loss `2k(n−k)/n` is **zero** at `k = n` — the exact state the proposed
Investigator steering pushes toward, where the truthful visible claim
flips nothing.

**Run:** 10 ladder cells (5 Investigator-seat, 5 Mr. Jack-seat: 4v0, 4v1,
4v2, 4v3, 3v2 per seat) × 2 fresh seed batches (1000–1999, 5000–5999) =
1,000 games per cell per batch, 20,000 games total. Mirror cells 2v2 and
4v4 (Inv-seat reading, both seats in the same binary): batch 1000+
559 → 555 and 272 → 287; batch 5000+ 531 → 528 and 270 → 278. Zero
timeouts everywhere.

| Cell (AI seat) | old b1 | new b1 | old b2 | new b2 | Δ pooled | z |
|--------------|-------:|-------:|-------:|-------:|---------:|---:|
| 4v0-Inv | 975 | 984 | 976 | 973 | +6 | +0.6 |
| 4v1-Inv | 803 | 764 | 804 | 788 | −55 | −2.1 |
| 4v2-Inv | 633 | 616 | 648 | 613 | −52 | −1.7 |
| 4v3-Inv | 454 | 455 | 459 | 453 | −5 | −0.2 |
| 3v2-Inv | 641 | 621 | 647 | 637 | −30 | −1.0 |
| 4v0-Jack | 982 | 985 | 986 | 987 | +4 | +0.5 |
| 4v1-Jack | 939 | 924 | 944 | 927 | −32 | −2.0 |
| 4v2-Jack | 810 | 805 | 799 | 787 | −17 | −0.7 |
| 4v3-Jack | 766 | 748 | 786 | 756 | −48 | −1.8 |
| 3v2-Jack | 672 | 678 | 683 | 664 | −13 | −0.4 |

**Reading:** pooled Δ = −242 / 20,000 AI-seat wins, σ ≈ 78, **z ≈ −3.1**
— a significant regression, and both batches are negative
(batch 1 −86, batch 2 −156). The damage is seat-symmetric (Inv ladder
−136/10,000, Jack ladder −106/10,000) and concentrated in the middle
ladder cells where the appeal is contested; the 4v0 cells are flat.
Consistent with the analysis: the term's mid-horizon steering fights the
exact appeal resolution at the leaves — maximising k rewards boards where
the truthful appeal flips nothing, and minimising k misprices the
Jack-visible state whose truthful visible claim flips n−k suspects.
**REJECTED** — `min(k, n−k)` stays. The untested alternatives from this
discussion remain the k(n−k) expected-flip shape and the visibility-aware
Jack-side loss (`isJackVisible ? n−k : k`, legal only in Jack's tree).

**Verification:** host A/B only; the variant lived in a scratch tree and
was not committed, so no sketch rebuild or matrix rerun was needed.
`core.cpp`/`core.h`/`progmem.h` byte-identical between trees proves the
comparison isolates the eval change. Not measured: device/sim timing.

## 2026-12-26 — Exposure term shape: quadratic k(n−k) — safe, gain NOT proven, not shipped

**Code:** baseline `9af5b79` vs two uncommitted variant patches (same
`ai_matrix.cpp`, `-O2` host builds; `core.cpp`/`core.h`/`progmem.h`
byte-identical between trees). Both replace `aiExposureTerm`'s
`−19 × min(k, n−k)` with `−W × k(n−k)` — proportional to the expected
truthful-appeal shield loss `2k(n−k)/n` (no division). Variant `kn6`
W=6 (peak 54 ≈ shipped peak 57) and variant `kn12` W=12 (peak 108,
≈ 2× shipped). Unlike the linear-k variant rejected above, both
extremes `k = 0` and `k = n` stay penalty-free, so neither tree's
steering fights the exact appeal resolution at the leaves; `n == 1` is
still dead and `aiContinuingTerm` is untouched.

**Run:** 10 ladder cells (4v0, 4v1, 4v2, 4v3, 3v2 × both seats).
kn6: 6 seed batches (1000+, 5000+, 9000+, 20000+, 30000+, 40000+; 2×1000
+ 4×5000 games) = 22,000 games/cell/side. kn12: the first 4 batches =
12,000 games/cell/side. Baseline re-measured on every batch and matched
its deterministic earlier numbers. Mirrors 2v2/4v4 (Inv-seat reading,
seeds 30000+): 546 → 548 and 269 → 270 — termination fine, balance
unchanged. Timeouts: 0 everywhere.

| Cell (AI seat) | old wins | kn6 wins | Δ kn6 | z kn6 | kn12 wins | Δ kn12 | z kn12 |
|--------------|---------:|---------:|------:|------:|----------:|-------:|-------:|
| 4v0-Inv | 21481 | 21474 | −7 | −0.1 | 11708 (of 92446†) | −12 | −0.5 |
| 4v1-Inv | 17502 | 17436 | −66 | −0.6 | 9455† | −84 | −1.3 |
| 4v2-Inv | 13693 | 13748 | +55 | +0.6 | 7614† | +80 | +1.1 |
| 4v3-Inv | 9675 | 9725 | +50 | +0.6 | 5397† | +49 | +0.6 |
| 3v2-Inv | 14497 | 14447 | −50 | −0.5 | 7864† | −51 | −0.7 |
| 4v0-Jack | 21703 | 21696 | −7 | −0.1 | 11843† | +1 | +0.1 |
| 4v1-Jack | 20609 | 20629 | +20 | +0.2 | 1894 (of 12000)† | +11 | +0.8 |
| 4v2-Jack | 17948 | 18121 | +173 | +1.7 | 9824† | +83 | +1.4 |
| 4v3-Jack | 17080 | 17261 | +181 | +1.8 | 9309† | −7 | −0.1 |
| 3v2-Jack | 15194 | 15245 | +51 | +0.5 | 8354† | +119 | +1.7 |

†kn12 columns: 4 batches (12,000 games/cell/side); old totals for those
cells over the same 4 batches; per-cell Δ/z computed on that subset.

**Reading:** neither variant regresses — in stark contrast to the
linear-k shape (−242/20,000, z = −3.1): kn6 pooled **+400 / 220,000
games (+0.18%), z = +1.26**; kn12 pooled +186 / 192,000-ish (4-batch
subset), z = +0.98. The kn6 signal is seat-asymmetric: Jack ladder cells
all positive (4v2 +173, 4v3 +181), Investigator cells flat (−18/110,000).
4v2-Jack reached +2.3σ on the first 4 batches; fresh-seed retest (30000+,
40000+) gave +34/10,000 (z = +0.63) — pooled down to +1.7σ, so no
persisting outlier. **Not shipped:** the pooled gain is below the
adopt-if-z ≥ 3 bar used for the weight re-tune, and the Jack-seat
concentration suggests shape-interaction rather than a proven +0.2%.
The quadratic shape is the strongest exposure-term candidate so far:
directionally consistent with the appeal math, measurably harmless.

**Verification:** host A/B only; variant trees in scratch dirs, not
committed — no sketch rebuild, no matrix rerun needed. Not measured:
device/sim timing. If this is ever reconsidered, run the full threshold
matrix and `make all` before shipping.

## 2026-12-26 — Adaptive candidate rollout: public depth-2 shortlist

**Code:** baseline `2d2ddf67b4ef1c471193c6dd179a28d2263d1d85` versus
`fc06f6e95288b58ca97b28a84baa77b61bc74eb2`. The variant ranks roots with
a depth-2 public expected-case search, retains 12, and uses nested Jack
depth 2 with four or more suspects / depth 3 below four. The ranking and
candidate probes use public hourglass information; `core.cpp`, `core.h`,
and `progmem.h` are byte-identical between the trees. `ai.h` has only a
comment update. The exact `<4`-suspect activation gate was also tested and
is not adopted.

**Run:** `tests/ai_matrix.cpp`, host `-O2`, one Investigator ladder cell:
baseline `4 4` versus adaptive `8 4` (`MJP_CANDIDATE_ROLLOUT`), 500 games
per batch at seed bases 1000, 5000, 9000, 20000, 30000, and 40000. That is
3,000 games per tree, with zero timeouts. Commands were the same matrix
invocation with `[swap]=0` and the indicated seed base.

| Seed base | baseline L4 Inv wins | adaptive L8 Inv wins | Δ | z |
|-----------|---------------------:|--------------------:|----:|---:|
| 1000 | 138 | 185 | +47 | +3.19 |
| 5000 | 136 | 179 | +43 | +2.94 |
| 9000 | 127 | 145 | +18 | +1.28 |
| 20000 | 137 | 180 | +43 | +2.93 |
| 30000 | 139 | 180 | +41 | +2.79 |
| 40000 | 121 | 160 | +39 | +2.75 |
| **pooled** | **798/3000** | **1029/3000** | **+231** | **+6.50** |

**Reading:** the pooled independent-proportion σ is 35.52, so the gain is
z ≈ +6.50. Every batch is positive; the two fresh batches (30000 and
40000) confirm the first four batches rather than relying on one seed
range. The exact `<4` gate gave 502 versus 538 baseline wins with ordinary
depth 4 early (z ≈ −1.30), and 577 versus 538 with depth 2 early (z ≈
+1.38), so neither gate version has a proven strength gain. The adaptive
all-game variant is retained only as an opt-in `CAND=1` experiment; the
default level-4 AI is unchanged.

**Verification:** default `make all`: 22,344 B flash / 858 B RAM. The
`CAND=1 SP=1 SERIAL=1 AIBATTLE=1 FAST=1` build: 25,950 B / 1,323 B.
`tests/run.sh` passed 3,881 default checks, 3,589 candidate-rollout checks,
307 nnfeat checks, and 6,660 NN checks, plus both nn_data smoke tests and
all matrix thresholds. Ordinary level-1–4 mirror outputs were bit-identical
in the 32-game identity checks. Host timing at seed 9000 was 3.79 s for the
adaptive variant versus 16.25 s for the original full rollout per 500 games
(baseline level 4: 1.96 s). Device/sim timing and stack headroom were not
measured; the CAND device build is supplied separately.

## 2026-12-26 — Performance gate: candidate rollout only below four suspects

**Code:** previous adaptive `fc06f6e95288b58ca97b28a84baa77b61bc74eb2`
versus performance-gated `d2edc3493699e738a9a88c2994498ff47c35f7ce`.
The new gate uses ordinary depth-4 search with four or more suspects and
runs the candidate rollout only below four, with a 32-root late shortlist.
The ordinary baseline for the strength comparison is `2d2ddf67b4ef1c471193c6dd179a28d2263d1d85`.
`core.cpp`, `core.h`, and `progmem.h` are unchanged.

**Run:** `tests/ai_matrix.cpp`, host `-O2`, baseline `4 4` versus gated
`8 4` (`MJP_CANDIDATE_ROLLOUT`), 500 games per batch at seed bases 1000,
5000, 9000, 20000, 30000, and 40000: 3,000 games per tree, one Investigator
ladder cell, zero timeouts.

| Seed base | ordinary L4 Inv wins | gated L8 Inv wins | Δ | z |
|-----------|--------------------:|------------------:|----:|---:|
| 1000 | 138 | 131 | −7 | −0.50 |
| 5000 | 136 | 131 | −5 | −0.36 |
| 9000 | 127 | 122 | −5 | −0.37 |
| 20000 | 137 | 122 | −15 | −1.08 |
| 30000 | 139 | 133 | −6 | −0.43 |
| 40000 | 121 | 116 | −5 | −0.37 |
| **pooled** | **798/3000** | **755/3000** | **−43** | **−1.27** |

**Reading:** the opening rollout is removed, addressing the reported
20-second first move. The gated variant is slightly below baseline but
within noise; no strength gain is claimed. A 12-root late shortlist was
rejected because it gave 598 versus 798 wins over the same 3,000 games
(z ≈ −6.13). The 32-root late setting is the performance/strength compromise.

**Opening probe:** at nine suspects, seeds 1000–1004, the previous adaptive
rollout took up to 4.7 ms on the host; the gated path took about 0.1–1.2 ms
and returned the same moves as ordinary depth 4 on those seeds. This is a
host measurement, not a device timing measurement.

**Verification:** `tests/run.sh` passed 3,881 default checks, 3,589
candidate-rollout checks, 307 nnfeat checks, and 6,660 NN checks, plus both
nn_data smoke tests and all matrix thresholds. Default `make all`: 22,344 B
flash / 858 B RAM. `CAND=1 SP=1 SERIAL=1 AIBATTLE=1 FAST=1`: 25,944 B /
1,323 B. Device/sim timing and stack headroom were not measured.

## 2026-12-26 — Explicit face-up count reuse (speed only)

**Code:** baseline `ebc1dd12bc340dd1ff2786090914ca749d0805a1` versus
`13f4f62a7dc226ed2c7ae5808d95de5a1a20587a`. `GameState` remains a plain
POD snapshot; no cached count field was added. `aiSearch` and
`aiLeafBranchScore` compute the public face-up count once per node/leaf and
pass it to `gameFinishedWithCount`, `winnerWithCount`, and evaluation. The
original `gameFinished`/`winner` APIs remain wrappers. The appeal now counts
remaining face-up tiles during its flip loop instead of rescanning.

**Identity runs:** a scratch per-move/per-appeal trace harness, host `-O2`,
compared complete outputs against the baseline. These cells were
byte-identical: `1 0` both seats, `2 1`, `3 2`, `4 1` both seats, and `4 4`
(default levels; 8 games per cell except 4 mirror games, seeds 1000 onward).
CAND `8 4` traces at seed bases 1000 and 5000 (2 games each) were also
byte-identical. Thus no strength A/B is claimed; the threshold matrix stayed
unchanged.

**Scan profile:** host `-O2 -fno-inline -pg`, 100 L4 mirror games, seeds
1000–1099. `-fno-inline` makes core-internal scans visible in the call count;
both trees used the same flags.

| `countUpSuspects()` calls | baseline | new |
|------------------------:|---------:|----:|
| 100-game profile | 7,611,298 | 4,357,530 (**42.7% fewer**) |

**Hostview A/B:** GBUC libretro `tests/hostview`, 4096 frames, fixed seed
(`AIBATTLE=1 FAST=1 SP=1 SERIAL=1 LEVEL=4 SEED=1`). The first 50 AI move
lines were identical; the new binary completed one additional pick in the
same frame budget. Matched-pick measurements:

| Metric | baseline | new |
|-------|---------:|----:|
| Mean search time, matched 50 picks | 535.12 ms | 528.20 ms |
| Maximum search time | 3941 ms | 3894 ms |
| Minimum stack headroom | 185 B | 185 B |
| Impossible frame deltas | 0 | 0 |
| Replay step mismatches | 0 | 0 |

The matched mean search time decreased by about 1.3%; headroom did not
regress. The 185 B minimum remains below the 300 B target, so this is not a
new stack-target pass.

**CAND hostview warning:** the same 4096-frame fixed-seed probe with
`CAND=1 AIBATTLE=1 FAST=1 SP=1 SERIAL=1 SEED=1` was **not a valid pass**.
Baseline showed 3 picks, 63 B minimum headroom, and 1 impossible frame
delta; the new build showed 36 picks, 4 B minimum headroom, and 11
impossible frame deltas. Both have `gb.frameCount` corruption, so their pick
counts and times are not comparable performance measurements. CAND stack
headroom and timing remain open and need a separate safe harness/build.

**Verification:** `tests/run.sh` passed 3,881 default checks, 3,589
candidate-rollout checks, 307 nnfeat checks, and 6,660 NN checks, plus both
nn_data smoke tests and all matrix thresholds. Final default `make all`:
22,374 B flash / 858 B global RAM. The fixed-seed CAND debug build was
25,932 B / 1,323 B. No physical-device timing was measured.

## 2026-12-26 — GameState scalar packing (size/stack only)

**Code:** `13f4f62a7dc226ed2c7ae5808d95de5a1a20587a` versus
`73aab5e1ecbedd15f20e147044f6cf04cdd79611`. Six scalar fields became
4-bit bitfields; board/deck arrays and the existing mask group are unchanged.
No rules, move enumeration, evaluation, or no-peek logic changed.

**Run:** `cd tests && ./run.sh`; 27 matrix invocations with the fixed seed
bases in `run.sh`, zero timeouts. The complete observed-vs-previous table is:

| Cell (AI seat) | Games | Previous | Packed |
|----------------|------:|---------:|-------:|
| L1 vs L0, Investigator | 32 | 29 | 29 |
| L1 vs L0, MrJack | 32 | 28 | 28 |
| L2 vs L0, Investigator | 32 | 31 | 31 |
| L2 vs L0, MrJack | 32 | 31 | 31 |
| L3 vs L0, Investigator | 32 | 32 | 32 |
| L3 vs L0, MrJack | 32 | 30 | 30 |
| L4 vs L0, Investigator | 32 | 32 | 32 |
| L4 vs L0, MrJack | 32 | 32 | 32 |
| L1 mirror, Investigator seat | 32 | 16 | 16 |
| L1 mirror, MrJack seat | 32 | 16 | 16 |
| L2 mirror, Investigator seat | 32 | 16 | 16 |
| L2 mirror, MrJack seat | 32 | 16 | 16 |
| L2 vs L1, Investigator | 32 | 25 | 25 |
| L2 vs L1, MrJack | 32 | 23 | 23 |
| L3 vs L1, Investigator | 32 | 27 | 27 |
| L3 vs L1, MrJack | 32 | 27 | 27 |
| L3 vs L2, Investigator | 32 | 20 | 20 |
| L3 vs L2, MrJack | 32 | 22 | 22 |
| L4 vs L1, Investigator | 16 | 13 | 13 |
| L4 vs L1, MrJack | 16 | 13 | 13 |
| L5 vs L1, Investigator | 8 | 7 | 7 |
| L5 vs L1, MrJack | 8 | 7 | 7 |
| NN vs L0, Investigator | 32 | 26 | 26 |
| NN vs L0, MrJack | 32 | 13 | 13 |
| NN vs L4, Investigator | 32 | 0 | 0 |
| NN vs L4, MrJack | 32 | 1 | 1 |
| NN mirror, Investigator/Jack wins | 32 | 19/13 | 19/13 |

**Identity:** host per-move/per-appeal traces were byte-identical for L1v0
both seats, L2v1, L3v2, L4v1 both seats, and L4 mirror (8 games/cell, seeds
1000 onward), plus CAND L8v4 at seed bases 1000 and 5000 (2 games each).
Thus no strength A/B is claimed; the threshold matrix stayed unchanged.

**Hostview A/B:** GBUC libretro `tests/hostview`, 4096 frames, fixed seed,
`AIBATTLE=1 FAST=1 SP=1 SERIAL=1 LEVEL=4 SEED=1`. Both trees completed 51
picks/5 games with identical AI-pick sequences:

| Metric | Previous | Packed |
|--------|---------:|-------:|
| Minimum stack headroom | 185 B | 200 B |
| Mean stack headroom | 295 B | 306 B |
| Impossible frame deltas | 0 | 0 |
| Replay step mismatches | 0 | 0 |

The 200 B minimum is still below the 300 B target. CAND (`LEVEL=8 CAND=1`)
is **not a pass**: previous had 12 impossible frame deltas/4 B minimum;
packed had 11/12 B. Their pick counts and timings are not comparable while
frame corruption persists.

**Verification:** `tests/run.sh` passed 3,887 default checks, 3,595
candidate-rollout checks, 307 nnfeat checks, and 6,660 NN checks, plus both
nn_data smoke tests and all matrix thresholds. Final shipping `make all`:
22,566 B flash / 855 B global RAM; `avr-nm` reports `gameState` = 30 B and
host `sizeof(GameState)` = 32 B (previous shipping: 22,374 B / 858 B).
Physical-device timing was not measured; CAND stack/timing validation remains
open.

## 2026-12-26 — Global alibiDeck (single-active-game layout)

**Code:** `73aab5e1ecbedd15f20e147044f6cf04cdd79611` versus
`cf8221f3349f512293785f935ecc658baa32304e`. The 9 B `deck` array was removed
from `GameState` and replaced by global `alibiDeck[DECK_SIZE]`. `initGame`
shuffles `alibiDeck`; AI branches share it read-only and change only their
own `deckPos`. This is a single-active-game design: do not call `initGame`
for another game while branches are being searched. Deck-mutation no-peek
tests were removed as requested; the no-peek AI logic itself is unchanged.

**Run:** `cd tests && ./run.sh`; the same 27 matrix invocations and fixed
seed bases as the preceding entry, with zero timeouts. Full observed table
(previous packed → global):

| Cell (AI seat) | Games | Previous | Global |
|----------------|------:|---------:|-------:|
| L1 vs L0, Investigator | 32 | 29 | 29 |
| L1 vs L0, MrJack | 32 | 28 | 28 |
| L2 vs L0, Investigator | 32 | 31 | 31 |
| L2 vs L0, MrJack | 32 | 31 | 31 |
| L3 vs L0, Investigator | 32 | 32 | 32 |
| L3 vs L0, MrJack | 32 | 30 | 30 |
| L4 vs L0, Investigator | 32 | 32 | 32 |
| L4 vs L0, MrJack | 32 | 32 | 32 |
| L1 mirror, Investigator seat | 32 | 16 | 16 |
| L1 mirror, MrJack seat | 32 | 16 | 16 |
| L2 mirror, Investigator seat | 32 | 16 | 16 |
| L2 mirror, MrJack seat | 32 | 16 | 16 |
| L2 vs L1, Investigator | 32 | 25 | 25 |
| L2 vs L1, MrJack | 32 | 23 | 23 |
| L3 vs L1, Investigator | 32 | 27 | 27 |
| L3 vs L1, MrJack | 32 | 27 | 27 |
| L3 vs L2, Investigator | 32 | 20 | 20 |
| L3 vs L2, MrJack | 32 | 22 | 22 |
| L4 vs L1, Investigator | 16 | 13 | 13 |
| L4 vs L1, MrJack | 16 | 13 | 13 |
| L5 vs L1, Investigator | 8 | 7 | 7 |
| L5 vs L1, MrJack | 8 | 7 | 7 |
| NN vs L0, Investigator | 32 | 26 | 26 |
| NN vs L0, MrJack | 32 | 13 | 13 |
| NN vs L4, Investigator | 32 | 0 | 0 |
| NN vs L4, MrJack | 32 | 1 | 1 |
| NN mirror, Investigator/Jack wins | 32 | 19/13 | 19/13 |

**Identity:** host per-move/per-appeal traces were byte-identical for L1v0
both seats, L2v1, L3v2, L4v1 both seats, L4 mirror, and CAND L8v4 at seed
bases 1000 and 5000. This verifies the single-game host behavior, not CAND
device safety.

**Hostview A/B:** GBUC libretro `tests/hostview`, 4096 frames, fixed seed,
`AIBATTLE=1 FAST=1 SP=1 SERIAL=1 LEVEL=4 SEED=1`. The first 51 AI-pick lines
were identical; global completed one additional pick in the frame budget.

| Metric | Previous packed | Global alibiDeck |
|--------|----------------:|-----------------:|
| Minimum stack headroom | 200 B | 236 B |
| Mean stack headroom | 306 B | 332 B |
| Impossible frame deltas | 0 | 0 |
| Replay step mismatches | 0 | 0 |

CAND (`LEVEL=8 CAND=1`) is **not a pass**: previous packed had 11 impossible
frame deltas and 12 B minimum headroom; global died inside the first search
with no completed search. CAND timing/stack validation remains open.

**Verification:** `tests/run.sh` passed 3,698 default checks, 3,595
candidate-rollout checks, 307 nnfeat checks, and 6,660 NN checks, plus both
nn_data smoke tests and all matrix thresholds. Final shipping `make all`:
22,572 B flash / 855 B global RAM; `avr-nm` reports `gameState` = 21 B and
`alibiDeck` = 9 B. Host `sizeof(GameState)` = 24 B. Total global RAM is
unchanged because the 9 B deck moved from each state to one global array.
Physical-device timing was not measured.

## 2026-12-26 — 4-bit rotatedSlot and NN high-bit feature fix

**Code:** `9113bf93bcd6c0fbc27ddc3a292b3d800169f11f` (global-deck
baseline; its code is identical to `cf8221f3349f512293785f935ecc658baa32304e`)
versus `c86ab4cf93c0276d88dd0ac90a859e6078837a72`. `rotatedTiles:9` was
replaced by `rotatedSlot:4` with `NO_ROTATED_SLOT`; Exchange updates the
recorded slot. `rng` remains `uint32_t` xorshift32. The NN encoder retains
the 9-bit one-hot rotation feature, but its bit writer now uses 16-bit values
so slot 8 and the high LOS bit are not truncated; the test decoder was
widened too.

**Run:** `cd tests && ./run.sh`; the same 27 matrix invocations and fixed
seed bases as the preceding entry, with zero timeouts. Full observed table
(previous global-deck run → rotatedSlot):

| Cell (AI seat) | Games | Previous | rotatedSlot |
|----------------|------:|---------:|------------:|
| L1 vs L0, Investigator | 32 | 29 | 29 |
| L1 vs L0, MrJack | 32 | 28 | 28 |
| L2 vs L0, Investigator | 32 | 31 | 31 |
| L2 vs L0, MrJack | 32 | 31 | 31 |
| L3 vs L0, Investigator | 32 | 32 | 32 |
| L3 vs L0, MrJack | 32 | 30 | 30 |
| L4 vs L0, Investigator | 32 | 32 | 32 |
| L4 vs L0, MrJack | 32 | 32 | 32 |
| L1 mirror, Investigator seat | 32 | 16 | 16 |
| L1 mirror, MrJack seat | 32 | 16 | 16 |
| L2 mirror, Investigator seat | 32 | 16 | 16 |
| L2 mirror, MrJack seat | 32 | 16 | 16 |
| L2 vs L1, Investigator | 32 | 25 | 25 |
| L2 vs L1, MrJack | 32 | 23 | 23 |
| L3 vs L1, Investigator | 32 | 27 | 27 |
| L3 vs L1, MrJack | 32 | 27 | 27 |
| L3 vs L2, Investigator | 32 | 20 | 20 |
| L3 vs L2, MrJack | 32 | 22 | 22 |
| L4 vs L1, Investigator | 16 | 13 | 13 |
| L4 vs L1, MrJack | 16 | 13 | 13 |
| L5 vs L1, Investigator | 8 | 7 | 7 |
| L5 vs L1, MrJack | 8 | 7 | 7 |
| NN vs L0, Investigator | 32 | 26 | 26 |
| NN vs L0, MrJack | 32 | 13 | 15 |
| NN vs L4, Investigator | 32 | 0 | 0 |
| NN vs L4, MrJack | 32 | 1 | 1 |
| NN mirror, Investigator/Jack wins | 32 | 19/13 | 21/11 |

**Reading:** all non-NN cells are unchanged. The two NN changes coincide
with the high-bit feature correction; these 32-game smoke cells are not
strength evidence and no thresholds were changed.

**Verification:** `tests/run.sh` passed 3,703 default checks, 3,600
candidate-rollout checks, 307 nnfeat checks, and 6,660 NN checks, plus both
nn_data smoke tests and all matrix thresholds. Shipping `make all`: 22,482 B
flash / 855 B global RAM; CAND: 23,898 B / 855 B; NN-enabled: 30,082 B /
1,089 B. `avr-nm` reports `gameState` = 21 B and host `sizeof(GameState)` =
24 B: the logical 9→4-bit reduction does not reduce the struct size.
Physical-device timing was not measured; CAND hostview validation remains open.

## 2026-12-26 — Search-only appeal RNG suppression

**Code:** `c86ab4cf93c0276d88dd0ac90a859e6078837a72` versus
`a1510363330bf43bae8751e1f01ab70381cda0e5`. `appealForWitnesses` gained an
optional `searchOnly` argument. AI leaf and candidate-rollout snapshots pass
`true`, skipping odd-turn token throws in discarded branches; live calls keep
the default random throw and root tie-break order is unchanged.

**Run:** `cd tests && ./run.sh`; the same 27 matrix invocations and fixed
seed bases as the preceding entry, with zero timeouts. Full observed table
(previous → search-only appeal RNG):

| Cell (AI seat) | Games | Previous | Current |
|----------------|------:|---------:|--------:|
| L1 vs L0, Investigator | 32 | 29 | 29 |
| L1 vs L0, MrJack | 32 | 28 | 28 |
| L2 vs L0, Investigator | 32 | 31 | 31 |
| L2 vs L0, MrJack | 32 | 31 | 31 |
| L3 vs L0, Investigator | 32 | 32 | 32 |
| L3 vs L0, MrJack | 32 | 30 | 30 |
| L4 vs L0, Investigator | 32 | 32 | 32 |
| L4 vs L0, MrJack | 32 | 32 | 32 |
| L1 mirror, Investigator seat | 32 | 16 | 16 |
| L1 mirror, MrJack seat | 32 | 16 | 16 |
| L2 mirror, Investigator seat | 32 | 16 | 16 |
| L2 mirror, MrJack seat | 32 | 16 | 16 |
| L2 vs L1, Investigator | 32 | 25 | 25 |
| L2 vs L1, MrJack | 32 | 23 | 23 |
| L3 vs L1, Investigator | 32 | 27 | 27 |
| L3 vs L1, MrJack | 32 | 27 | 27 |
| L3 vs L2, Investigator | 32 | 20 | 20 |
| L3 vs L2, MrJack | 32 | 22 | 22 |
| L4 vs L1, Investigator | 16 | 13 | 13 |
| L4 vs L1, MrJack | 16 | 13 | 13 |
| L5 vs L1, Investigator | 8 | 7 | 7 |
| L5 vs L1, MrJack | 8 | 7 | 7 |
| NN vs L0, Investigator | 32 | 26 | 26 |
| NN vs L0, MrJack | 32 | 15 | 15 |
| NN vs L4, Investigator | 32 | 0 | 0 |
| NN vs L4, MrJack | 32 | 1 | 1 |
| NN mirror, Investigator/Jack wins | 32 | 21/11 | 21/11 |

**Draw-count A/B:** scratch instrumentation, 32 games seeds 1000–1031,
including setup and appeals:

| Cell | Before average / max | After average / max |
|------|---------------------|--------------------|
| L4 vs L0, Investigator | 3,244.81 / 15,753 | 50.81 / 77 |
| L4 vs L0, MrJack | 24,305.31 / 57,067 | 55.44 / 65 |
| L4 mirror | 42,198 / 168,073 | 61.25 / 77 |

**Reading:** every matrix cell is unchanged. The optimization removes
speculative RNG work, not live game randomness; no strength change is claimed.

**Verification:** `tests/run.sh` passed 3,708 default checks, 3,605
candidate-rollout checks, 307 nnfeat checks, and 6,660 NN checks, plus both
nn_data smoke tests and all matrix thresholds. Shipping `make all`: 22,502 B
flash / 855 B global RAM; CAND: 23,920 B / 855 B; NN-enabled: 30,102 B /
1,089 B. `avr-nm` reports `gameState` = 21 B and host `sizeof(GameState)` =
24 B. Physical-device timing was not measured; CAND hostview validation
remains open.

## 2026-12-26 — LOS-mask reuse in appeal paths

**Code:** `49b48e125c44d7def55d0237ab605a04f3a3ca93` (pre-change) versus
the uncommitted working tree based on that commit. `isJackVisibleWithLos`
and `appealForWitnessesWithLos` accept a precomputed mask; the existing APIs
remain wrappers. AI completed-turn leaves and candidate rollout reuse the
mask for both claim branches. Evaluation and no-peek semantics are unchanged.

**Run:** `cd tests && ./run.sh`; the same 27 matrix invocations and fixed
seed bases as the preceding entry, with zero timeouts. Full observed table
(previous search-only appeal RNG → LOS-mask reuse):

| Cell (AI seat) | Games | Previous | Current |
|----------------|------:|---------:|--------:|
| L1 vs L0, Investigator | 32 | 29 | 29 |
| L1 vs L0, MrJack | 32 | 28 | 28 |
| L2 vs L0, Investigator | 32 | 31 | 31 |
| L2 vs L0, MrJack | 32 | 31 | 31 |
| L3 vs L0, Investigator | 32 | 32 | 32 |
| L3 vs L0, MrJack | 32 | 30 | 30 |
| L4 vs L0, Investigator | 32 | 32 | 32 |
| L4 vs L0, MrJack | 32 | 32 | 32 |
| L1 mirror, Investigator seat | 32 | 16 | 16 |
| L1 mirror, MrJack seat | 32 | 16 | 16 |
| L2 mirror, Investigator seat | 32 | 16 | 16 |
| L2 mirror, MrJack seat | 32 | 16 | 16 |
| L2 vs L1, Investigator | 32 | 25 | 25 |
| L2 vs L1, MrJack | 32 | 23 | 23 |
| L3 vs L1, Investigator | 32 | 27 | 27 |
| L3 vs L1, MrJack | 32 | 27 | 27 |
| L3 vs L2, Investigator | 32 | 20 | 20 |
| L3 vs L2, MrJack | 32 | 22 | 22 |
| L4 vs L1, Investigator | 16 | 13 | 13 |
| L4 vs L1, MrJack | 16 | 13 | 13 |
| L5 vs L1, Investigator | 8 | 7 | 7 |
| L5 vs L1, MrJack | 8 | 7 | 7 |
| NN vs L0, Investigator | 32 | 26 | 26 |
| NN vs L0, MrJack | 32 | 15 | 15 |
| NN vs L4, Investigator | 32 | 0 | 0 |
| NN vs L4, MrJack | 32 | 1 | 1 |
| NN mirror, Investigator/Jack wins | 32 | 21/11 | 21/11 |

**Identity/performance:** baseline/current per-move/per-appeal traces were
byte-identical for 12 matchup/seat cells at seed bases 1000 and 5000 (24
runs), including candidate rollout. Host gprof `visibleSuspects` calls fell
from 93,113,342 to 53,477,836 in the level-4 mirror (1,500 games), and from
75,434,287 to 67,666,807 in the level-2 mirror (20,000 games).

**Reading:** every matrix cell is unchanged. This is a work-reduction
optimization, not a strength-improvement claim.

**Verification:** `tests/run.sh` passed 3,713 default checks, 3,610
candidate-rollout checks, 307 nnfeat checks, and 6,660 NN checks, plus both
nn_data smoke tests and all matrix thresholds. Final builds: default CAND
23,972 B flash / 855 B global RAM; CAND=0 22,558 B / 855 B; NN-enabled
31,630 B / 1,089 B. Device/sim timing and stack headroom were not measured;
CAND hostview validation and the default level-4 headroom target remain open.
