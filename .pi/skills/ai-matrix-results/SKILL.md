---
name: ai-matrix-results
description: Run and record Mr. Jack Pocket AI strength measurements — the threshold-guarded matrix (tests/run.sh) and commit-vs-commit A/B runs — and write the results into doc/ai-matrix-results.md. Use after any change to AI search, move enumeration, or evaluation, or whenever fresh matrix numbers or an A/B against a past commit are requested.
---

# AI matrix results

Two measurement modes, one recording destination. The matrix tool is
`tests/ai_matrix.cpp`:

```text
usage: ai_matrix <aiLevel> <oppLevel> <games> [swap] [seedBase] [minWins]
seat: default AI = Investigator; swap=1 → AI = Mr. Jack
seeds: seedBase + game index — fixed seeds make every run reproducible
```

Levels: 0 = random baseline, 1–4 = shipped alpha-beta depths, 5 = depth-5
smoke. Host builds need `-O2` (search trees are slow unoptimized).

## Mode 1 — threshold matrix (regression guard)

`cd tests && ./run.sh` builds `/tmp/mjp_tests` (unit tests, must print
`0 failures`) plus `/tmp/mjp_ai_matrix`, then runs every cell with its
win threshold. Any timeout or threshold miss fails the run.

The cell list lives in `tests/run.sh` — the `# observed N/M` comments are
the record of the last measured value per cell. After a run:

1. Compare every cell against its observed comment.
2. Refresh the observed comments to the new numbers and note in the
   header comment what changed and which commits (`hash + hash`) caused
   it. Keep thresholds as-is unless a cell lost its margin — then lower
   the threshold just enough to restore margin and say why.
3. Mirrors (L1v1, L2v2) carry **no threshold** by design: both seats play
   the same games, so the two rows are one number read twice (seat bias,
   not strength). Judge mirrors by termination/no-crash only.

A threshold matrix at 32 games is a guard, not evidence — small drift is
noise. Use Mode 2 when the change could plausibly alter strength.

## Mode 2 — A/B against a past commit

Convention (from the log header): build **one binary per tree**, play
**identical cells and seeds** on both, report deltas with significance.

```sh
# 1. Extract the baseline tree (old hash) into a scratch dir
mkdir -p /tmp/ab_old
for f in ai.cpp core.cpp core.h ai.h progmem.h; do
    git show <oldhash>:src/gamebuino/mjp/$f > /tmp/ab_old/$f
done
cp tests/ai_matrix.cpp /tmp/ab_old/

# 2. One binary per tree, same flags
g++ -O2 -std=c++17 -I /tmp/ab_old \
    /tmp/ab_old/ai_matrix.cpp /tmp/ab_old/core.cpp /tmp/ab_old/ai.cpp \
    -o /tmp/mjp_ab_old
g++ -O2 -std=c++17 -I src/gamebuino/mjp \
    tests/ai_matrix.cpp src/gamebuino/mjp/core.cpp src/gamebuino/mjp/ai.cpp \
    -o /tmp/mjp_ab_new

# 3. Same cells, same seeds, both binaries; diff the win counts
```

- If only `ai.cpp` changed, verify `core.cpp`/`core.h` are byte-identical
  between the trees (`diff <(git show …) file`) and say so in the entry —
  it proves the comparison isolates the AI change.
- Scale: 500 games per cell is the established A/B size (e.g. one batch
  of seeds 1000–1499, or 200 + 300 across two batches). A quick screen
  can use 32–64 games, but label the count.
- Omit `minWins` on A/B runs — they measure, not guard.

## Significance discipline

- Per cell: σ ≈ √(n·p·(1−p)); flag cells beyond ~2σ.
- With ~20 cells inspected, one 2σ outlier is expected by chance —
  **re-run any outlier on a fresh seed batch** before drawing a
  conclusion, and report both batches.
- Sum totals across cells and give the aggregate Δ with a z-score; that
  is the strength-neutral / -regression / +gain verdict.
- Pruning or reordering moves changes alpha-beta cutoffs and root
  tie-break order, so results are **not** expected to be identical even
  when eval is unchanged. Identical-output claims (eval-only or
  speed-only changes) need the stricter identity check used in the
  MIN_RING_STEPS entry: byte-identical game outputs across seed batches
  on both binaries.

## Recording — doc/ai-matrix-results.md

Append-only, newest entry at the bottom. Every entry records:

- **Code:** the commit hash(es) under test and what changed (one or two
  sentences; point at the plan/strategy doc when relevant).
- **Run:** tool and command, game count and seed range, cell count,
  timeouts.
- **Full result table** (old vs new per cell for A/B; observed-vs-previous
  for threshold runs) — never just the deltas.
- **Reading:** verdict with the significance numbers above; call out any
  outlier cell and its retest.
- **Verification:** `make all` flash/RAM figures, test-check count, and
  an explicit note when something was *not* measured (e.g. device/sim
  timing).

State facts only the run supports. "Strength-neutral", "improved",
"within noise" each need the numbers behind them in the same entry.

## Pitfalls

- `tests/run.sh` `set -e`s: a unit-test failure stops the matrix before
  any cell runs — fix tests first.
- Changing AI switches (`make all FAST=1 SP=1 SERIAL=1 LEVEL=n`) or
  `.ino` defines must never leak into host builds; the matrix compiles
  `core.cpp` + `ai.cpp` directly with plain flags.
- `tests/tune_weights.py` (CEM) writes its own runs into the same log —
  follow its entry format when quoting those numbers.
- Commit the log + `run.sh` comment refresh together with (or right
  after) the code change, and stage only the touched files (never
  `git add -A`, per AGENTS.md).