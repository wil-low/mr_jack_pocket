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