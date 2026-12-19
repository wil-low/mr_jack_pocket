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
$CXX -O2 -std=c++17 -Wall -Wextra -DMJP_NN -I ../src/gamebuino/mjp \
    ai_matrix.cpp ../src/gamebuino/mjp/core.cpp ../src/gamebuino/mjp/ai.cpp \
    ../src/gamebuino/mjp/nn.cpp ../src/gamebuino/mjp/nnfeat.cpp \
    -o /tmp/mjp_ai_matrix

# usage: ai_matrix <aiLevel> <oppLevel> <games> [swap] [seedBase] [minWins]
# Default seat: AI = Investigator; swap=1: AI = Mr. Jack.
# Level vs the random baseline (level 0), both seats:
# (observed refreshed 2026-12-19 after the no-op Exchange / crossing-
# rotation pruning — 70bf11e + 20d5033; all cells within noise of the
# previous run, every threshold keeps its margin. Earlier refresh: after
# the CEM eval-weight tuning, tests/tune_weights.py.)
/tmp/mjp_ai_matrix 1 0 32 0 1000 23   # observed 28/32
/tmp/mjp_ai_matrix 1 0 32 1 1000 18   # observed 28/32
/tmp/mjp_ai_matrix 2 0 32 0 1000 27   # observed 32/32
/tmp/mjp_ai_matrix 2 0 32 1 1000 24   # observed 29/32
/tmp/mjp_ai_matrix 3 0 32 0 1000 27   # observed 31/32
/tmp/mjp_ai_matrix 3 0 32 1 1000 20   # observed 30/32
/tmp/mjp_ai_matrix 4 0 32 0 1000 27   # observed 32/32
/tmp/mjp_ai_matrix 4 0 32 1 1000 22   # observed 32/32
# Mirrors: the Investigator seat still wins most mirrors (first pick of the
# turn + expected-case eval), but the eval rework (convex shield, LOS
# exposure, grouping, no-peek hourglass fix) cut the old 26/6 and 27/5
# biases — no win-rate threshold, termination + no-crash only (step 16).
/tmp/mjp_ai_matrix 1 1 32 0 1000      # observed 20/32
/tmp/mjp_ai_matrix 1 1 32 1 1000      # observed 12/32 (same games, other seat)
/tmp/mjp_ai_matrix 2 2 32 0 1000      # observed 27/32
/tmp/mjp_ai_matrix 2 2 32 1 1000      # observed  5/32
# Level ladder, both seats:
/tmp/mjp_ai_matrix 2 1 32 0 1000 23   # observed 31/32
/tmp/mjp_ai_matrix 2 1 32 1 1000 12   # observed 25/32
/tmp/mjp_ai_matrix 3 1 32 0 1000 23   # observed 32/32
/tmp/mjp_ai_matrix 3 1 32 1 1000 13   # observed 29/32
/tmp/mjp_ai_matrix 3 2 32 0 1000 20   # observed 30/32
/tmp/mjp_ai_matrix 3 2 32 1 1000 8    # observed 14/32
/tmp/mjp_ai_matrix 4 1 16 0 1000 12   # observed 16/16
/tmp/mjp_ai_matrix 4 1 16 1 1000 7    # observed 16/16
# Depth-5 smoke (termination + no crashes only, 8 games):
/tmp/mjp_ai_matrix 5 1 8 0 1000       # observed  8/8
/tmp/mjp_ai_matrix 5 1 8 1 1000       # observed  8/8 (old eval: 3/8)
# NN policy level (7 = AI_LEVEL_NN, ml-plan steps 7/9): smoke cells only,
# NO win thresholds — weights are retrained every expert-iteration round
# (step 11), so thresholds would churn; termination + no-crash is the
# guard (mirror treatment). Observed values reflect expert-iteration
# round 1 (nn_expert_r1.pt: NN plays, teacher labels, 10k games seeds
# 2000000+, 300ep GPU; val_top1 0.061 -> 0.138).
# 500-game go/no-go: NNvL0 397/500 + 152/500, NNvL4 12/1000 (still NO-GO
# vs L4 — expert iteration continues; see doc/ai-matrix-results.md).
/tmp/mjp_ai_matrix 7 0 32 0 1000      # observed 26/32
/tmp/mjp_ai_matrix 7 0 32 1 1000      # observed 13/32
/tmp/mjp_ai_matrix 7 4 32 0 1000      # observed  0/32
/tmp/mjp_ai_matrix 7 4 32 1 1000      # observed  0/32
/tmp/mjp_ai_matrix 7 7 32 0 1000      # observed 19/13 (mirror, Inv seat)