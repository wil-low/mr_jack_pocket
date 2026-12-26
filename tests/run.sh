#!/bin/sh
# Build and run the host-side tests against the sketch's core logic
# (plan step 11 harness; grown step by step — see tests/test_core.cpp).
# Step 16: also builds the AI strength matrix (tests/ai_matrix.cpp,
# mirroring the top_cap project's pattern) and runs its matchup table.
set -e
cd "$(dirname "$0")"
CXX=${CXX:-g++}
# -DMJP_EVAL_TESTS exposes the AI evaluation terms for unit tests
# (core.h test hooks; never defined in the sketch build).
# -DMJP_NN_DATA exposes the NN root-score capture hook (ml-plan step 2;
# the sketch build never defines it).
# -DMJP_NN compiles the NN policy head (nn.cpp/nnfeat.cpp + the ai.cpp
# wiring). The sketch excludes it by default (`make all NN=1`); every host
# build below defines it so the tests always have the net available.
$CXX -std=c++17 -Wall -Wextra -DMJP_EVAL_TESTS -DMJP_NN_DATA -DMJP_NN \
    -I ../src/gamebuino/mjp \
    test_core.cpp ../src/gamebuino/mjp/core.cpp ../src/gamebuino/mjp/ai.cpp \
    ../src/gamebuino/mjp/nn.cpp ../src/gamebuino/mjp/nnfeat.cpp \
    -o /tmp/mjp_tests
/tmp/mjp_tests

# Opt-in adaptive candidate rollout (CAND=1): exercise both Jack-depth
# regimes and verify that hidden identity and secret hourglasses cannot
# affect the Investigator's root choice. This is separate from the default
# test binary and matrix, so the shipped level-4 path stays unchanged.
$CXX -O2 -std=c++17 -Wall -Wextra -DMJP_EVAL_TESTS \
    -DMJP_CANDIDATE_ROLLOUT -I ../src/gamebuino/mjp \
    test_core.cpp ../src/gamebuino/mjp/core.cpp \
    ../src/gamebuino/mjp/ai.cpp -o /tmp/mjp_candidate_tests
/tmp/mjp_candidate_tests

# NN input encoder (ml-plan step 1): tests/test_nnfeat.cpp.
$CXX -std=c++17 -Wall -Wextra -DMJP_NN -I ../src/gamebuino/mjp \
    test_nnfeat.cpp ../src/gamebuino/mjp/core.cpp ../src/gamebuino/mjp/nnfeat.cpp \
    -o /tmp/mjp_nnfeat_tests
/tmp/mjp_nnfeat_tests

# Device NN inference (ml-plan step 6) + AI wiring (step 7): the sketch's
# nn.cpp + ai.cpp compiled for the host (plain reads, static .bss
# activations) + tests: nn_tables.h stays in sync with nn_weights.h, and
# nnInfer reproduces an independent integer reference forward pass exactly.
# The step-7 section wires aiChooseMove at AI_LEVEL_NN and checks it
# against the reference argmax.
$CXX -std=c++17 -Wall -Wextra -DMJP_NN -I ../src/gamebuino/mjp \
    test_nn.cpp ../src/gamebuino/mjp/nn.cpp ../src/gamebuino/mjp/core.cpp \
    ../src/gamebuino/mjp/nnfeat.cpp ../src/gamebuino/mjp/ai.cpp \
    -o /tmp/mjp_nn_tests
/tmp/mjp_nn_tests

# NN dataset generator (ml-plan step 3; expert mode step 11): one
# fixed-width row per pick (encoded input + seat + exact root scores +
# teacher move). Teacher mode: depth-4 teacher on both sides. Expert
# mode (--expert): the NN policy level plays, teacher labels every pick
# (header `source` word records the mode). -O2 (search trees). Smoke
# runs: 2 games each mode, sanity checks inside nn_data.cpp (row count,
# non-empty scores, no invalid moves).
$CXX -O2 -std=c++17 -Wall -Wextra -DMJP_NN_DATA -DMJP_NN -I ../src/gamebuino/mjp \
    nn_data.cpp ../src/gamebuino/mjp/core.cpp ../src/gamebuino/mjp/ai.cpp \
    ../src/gamebuino/mjp/nn.cpp ../src/gamebuino/mjp/nnfeat.cpp \
    -o /tmp/mjp_nn_data
/tmp/mjp_nn_data /tmp/mjp_nn_data_smoke.bin 2 900000
/tmp/mjp_nn_data /tmp/mjp_nn_data_smoke_expert.bin 2 910000 --expert
# Full dataset (parallel shards, one per seed range, then concatenate
# keeping only the first file's 32-byte header — see nn_data.cpp header
# comment):
#   /tmp/mjp_nn_data shard0.bin 2500 1000000
#   /tmp/mjp_nn_data shard1.bin 2500 1002500 ...
# Expert-iteration rounds (step 11) use a separate seed range, e.g.:
#   /tmp/mjp_nn_data /tmp/nn_expert_r1.bin 10000 2000000 --expert

# AI strength matrix (plan step 16). -O2 because the search trees make
# the matrix slow unoptimized. Fixed seeds (seedBase + g, default 1000)
# make every result reproducible; thresholds carry margin below the
# observed wins and only fire on regressions. Any timeout/crash fails.
# 2026-12-26 rotation-slot refactor: 9113bf9 -> c86ab4c;
# non-NN cells unchanged; NN high-bit feature correction changed two cells.
# 2026-12-26 search-only appeal RNG: c86ab4c -> a151036;
# all matrix cells unchanged; speculative draws removed.
$CXX -O2 -std=c++17 -Wall -Wextra -DMJP_NN -I ../src/gamebuino/mjp \
    ai_matrix.cpp ../src/gamebuino/mjp/core.cpp ../src/gamebuino/mjp/ai.cpp \
    ../src/gamebuino/mjp/nn.cpp ../src/gamebuino/mjp/nnfeat.cpp \
    -o /tmp/mjp_ai_matrix

# usage: ai_matrix <aiLevel> <oppLevel> <games> [swap] [seedBase] [minWins]
# Default seat: AI = Investigator; swap=1: AI = Mr. Jack.
# Level vs the random baseline (level 0), both seats:
# (observed refreshed 2026-12-25 on 0043ccb + uncommitted §8
# continuation visibility/terminal changes; all thresholds passed.
# Previous refresh: 2026-12-23 after the eval-weight re-tune —
# 89 / 2 / 19 / 3 / 1, adopted on held-out +538 W-L over 101,376 L4
# games, z ≈ 3.4; see doc/ai-matrix-results.md. Shallow Inv cells
# drifted within noise — thresholds lowered 2v1-Inv 23 -> 20 and
# 4v1-Inv 12 -> 10 to restore margin. Earlier same day: the no-peek
# Alibi-pile fix — 9189471: applySearchMove rewrites Mr Jack's draws
# to the expected +1 hourglass in both seats (the pile order is
# face-down, rules §2.3). A/B 500-game, seeds 1000-1499:
# strength-neutral. Earlier: 2026-12-22 after the no-peek appeal
# fix — bc4061a:
# the Investigator's appeal leaves no longer read jackIdentity, so his
# seat lost the strength the leak had inflated (A/B 500-game, seeds
# 1000-1499 + 2000-2499: ladder cells down 20-160 wins/500, Mr. Jack's
# seat flat, mirrors rebalanced toward Jack; 3v2-Inv threshold lowered
# 20 -> 10 for the new level). Earlier refresh: 2026-12-19 after the
# no-op Exchange / crossing-rotation pruning — 70bf11e + 20d5033.)
/tmp/mjp_ai_matrix 1 0 32 0 1000 23   # observed 29/32
/tmp/mjp_ai_matrix 1 0 32 1 1000 18   # observed 28/32
/tmp/mjp_ai_matrix 2 0 32 0 1000 27   # observed 31/32
/tmp/mjp_ai_matrix 2 0 32 1 1000 24   # observed 31/32
/tmp/mjp_ai_matrix 3 0 32 0 1000 27   # observed 32/32
/tmp/mjp_ai_matrix 3 0 32 1 1000 20   # observed 30/32
/tmp/mjp_ai_matrix 4 0 32 0 1000 27   # observed 32/32
/tmp/mjp_ai_matrix 4 0 32 1 1000 22   # observed 32/32
# Mirrors: no win-rate threshold, termination + no-crash only (step 16).
# The old Investigator mirror bias (26/6, 27/5, ~75/25 at L4) was largely
# the jackIdentity appeal leak: after bc4061a the L1/L2 mirrors are near
# even (14/18, 18/14 at 32 games; 238/262 and 263/237 at 500) — the
# remaining edge belongs to Mr. Jack's peeking tree.
/tmp/mjp_ai_matrix 1 1 32 0 1000      # observed 16/32
/tmp/mjp_ai_matrix 1 1 32 1 1000      # observed 16/32 (same games, other seat)
/tmp/mjp_ai_matrix 2 2 32 0 1000      # observed 16/32
/tmp/mjp_ai_matrix 2 2 32 1 1000      # observed 16/32
# Level ladder, both seats:
/tmp/mjp_ai_matrix 2 1 32 0 1000 20   # observed 25/32
/tmp/mjp_ai_matrix 2 1 32 1 1000 12   # observed 23/32
/tmp/mjp_ai_matrix 3 1 32 0 1000 23   # observed 27/32
/tmp/mjp_ai_matrix 3 1 32 1 1000 13   # observed 27/32
# 3v2-Inv threshold 20 -> 10 (2026-12-22, bc4061a): the leak-free seat
# measures 16/32 here (329/500 + 331/500 over two seed batches vs the
# leaked 470/469) — threshold lowered to restore the margin, not noise.
/tmp/mjp_ai_matrix 3 2 32 0 1000 10   # observed 20/32
/tmp/mjp_ai_matrix 3 2 32 1 1000 8    # observed 22/32
/tmp/mjp_ai_matrix 4 1 16 0 1000 10   # observed 13/16
/tmp/mjp_ai_matrix 4 1 16 1 1000 7    # observed 13/16
# Depth-5 smoke (termination + no crashes only, 8 games):
/tmp/mjp_ai_matrix 5 1 8 0 1000       # observed  7/8
/tmp/mjp_ai_matrix 5 1 8 1 1000       # observed  7/8 (old eval: 3/8)
# NN policy level (7 = AI_LEVEL_NN, ml-plan steps 7/9): smoke cells only,
# NO win thresholds — weights are retrained every expert-iteration round
# (step 11), so thresholds would churn; termination + no-crash is the
# guard (mirror treatment). Observed values reflect expert-iteration
# round 1 (nn_expert_r1.pt: NN plays, teacher labels, 10k games seeds
# 2000000+, 300ep GPU; val_top1 0.061 -> 0.138).
# 500-game go/no-go: NNvL0 397/500 + 152/500, NNvL4 12/1000 (still NO-GO
# vs L4 — expert iteration continues; see doc/ai-matrix-results.md).
/tmp/mjp_ai_matrix 7 0 32 0 1000      # observed 26/32
/tmp/mjp_ai_matrix 7 0 32 1 1000      # observed 15/32
/tmp/mjp_ai_matrix 7 4 32 0 1000      # observed  0/32
/tmp/mjp_ai_matrix 7 4 32 1 1000      # observed  1/32
/tmp/mjp_ai_matrix 7 7 32 0 1000      # observed 21/11 (mirror, Inv seat)