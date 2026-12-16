#!/bin/sh
# Build and run the host-side tests against the sketch's core logic
# (plan step 11 harness; grown step by step — see tests/test_core.cpp).
# Step 16: also builds the AI strength matrix (tests/ai_matrix.cpp,
# mirroring the top_cap project's pattern) and runs its matchup table.
set -e
cd "$(dirname "$0")"
CXX=${CXX:-g++}
$CXX -std=c++17 -Wall -Wextra -I ../src/gamebuino/mjp \
    test_core.cpp ../src/gamebuino/mjp/core.cpp -o /tmp/mjp_tests
/tmp/mjp_tests

# AI strength matrix (plan step 16). -O2 because the search trees make
# the matrix slow unoptimized. Fixed seeds (seedBase + g, default 1000)
# make every result reproducible; thresholds carry margin below the
# observed wins and only fire on regressions. Any timeout/crash fails.
$CXX -O2 -std=c++17 -Wall -Wextra -I ../src/gamebuino/mjp \
    ai_matrix.cpp ../src/gamebuino/mjp/core.cpp -o /tmp/mjp_ai_matrix

# usage: ai_matrix <aiLevel> <oppLevel> <games> [swap] [seedBase] [minWins]
# Default seat: AI = Investigator; swap=1: AI = Mr. Jack.
# Level vs the random baseline (level 0), both seats:
/tmp/mjp_ai_matrix 1 0 32 0 1000 22   # observed 29/32
/tmp/mjp_ai_matrix 1 0 32 1 1000 12   # observed 19/32
/tmp/mjp_ai_matrix 2 0 32 0 1000 24   # observed 30/32
/tmp/mjp_ai_matrix 2 0 32 1 1000 11   # observed 18/32
/tmp/mjp_ai_matrix 3 0 32 0 1000 24   # observed 31/32
/tmp/mjp_ai_matrix 3 0 32 1 1000 14   # observed 21/32
/tmp/mjp_ai_matrix 4 0 32 0 1000 26   # observed 32/32
/tmp/mjp_ai_matrix 4 0 32 1 1000 20   # observed 27/32
# Mirrors: the Investigator seat wins most mirrors (first pick of the
# turn + expected-case eval) — no win-rate threshold, termination +
# no-crash only (plan step 16).
/tmp/mjp_ai_matrix 1 1 32 0 1000      # observed 26/32
/tmp/mjp_ai_matrix 1 1 32 1 1000      # observed  6/32 (same games, other seat)
/tmp/mjp_ai_matrix 2 2 32 0 1000      # observed 27/32
/tmp/mjp_ai_matrix 2 2 32 1 1000      # observed  5/32
# Level ladder, both seats:
/tmp/mjp_ai_matrix 2 1 32 0 1000 19   # observed 27/32
/tmp/mjp_ai_matrix 2 1 32 1 1000 8    # observed 14/32
/tmp/mjp_ai_matrix 3 1 32 0 1000 22   # observed 30/32
/tmp/mjp_ai_matrix 3 1 32 1 1000 15   # observed 23/32
/tmp/mjp_ai_matrix 3 2 32 0 1000 21   # observed 29/32
/tmp/mjp_ai_matrix 3 2 32 1 1000 9    # observed 16/32
/tmp/mjp_ai_matrix 4 1 16 0 1000 9    # observed 14/16
/tmp/mjp_ai_matrix 4 1 16 1 1000 6    # observed 12/16
# Depth-5 smoke (termination + no crashes only, 8 games):
/tmp/mjp_ai_matrix 5 1 8 0 1000       # observed  8/8
/tmp/mjp_ai_matrix 5 1 8 1 1000       # observed  3/8 (small sample)